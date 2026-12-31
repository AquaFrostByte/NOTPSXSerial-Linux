# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""A PS1 running Unirom, seen from its serial port.

Modelled on the disassembly of Unirom 8.0.K (unirom_b.exe), not on what nops
expects. Notably:
  - both the menu and the debug stub echo every byte while waiting for commands
  - the menu has no PING; debug mode has no memory cards and refuses SROM
  - FAST/SLOW set the UART divider to 4/18, and at the wrong speed everything
    turns to garbage, in both directions
"""
import fcntl
import os
import select
import socket
import struct
import threading
import time
import tty

TCGETS2 = 0x802C542A
UART_CLOCK = 33868800 / 16
TCB = 0x8000E1EC
OKAY = b"OKAY"


def ch340_rate(baud):
    """The rate a CH340 really runs at (see ch341_get_divisor in the kernel)."""
    div = max(1, int(12e6 / baud))
    return min(12e6 / div, 12e6 / (div + 1), key=lambda r: abs(r - baud))


class Stopped(Exception):
    pass


class FakePS1:
    def __init__(self, transport="pty", protocol=2, mode="menu", baud_command=False):
        self.ram = bytearray(2 << 20)
        self.bios = bytearray(os.urandom(1 << 19))
        self.scratchpad = bytearray(1024)
        self.cards = [bytearray(os.urandom(1 << 17)), None]
        self.mode = mode                  # menu, debug or program
        self.offered = protocol           # what we offer: 1, 2 or 3
        self.accepted = 1                 # what the PC agreed to
        self.baud_command = baud_command  # 8.0.M's BAUD and MEDI
        self.rate = UART_CLOCK / 18

        # What happened, for the tests to look at
        self.received = bytearray()
        self.started = None               # (entry, load address, size)
        self.called = []
        self.resets = 0
        self.flashed = None
        self.cart_flags = []
        self.typed = bytearray()
        self.garbled = 0
        self.errors = []

        # Things to go wrong
        self.corrupt = {}                 # chunk number -> times to damage it
        self.lose_at = None               # swallow the byte at this position of a block
        self.mute = set()                 # commands to ignore
        self.rom_reply = b"FITS"
        self.program = None               # called when an .exe starts

        self.halted = False
        self.hook = None
        self.next_pc = None
        self.w32(0x80000110, TCB)
        self.w32(TCB + 4 * 34, 0x80030000)

        self._stop = threading.Event()
        self._sock = self._listener = None
        if transport == "pty":
            self._fd, slave = os.openpty()
            tty.setraw(slave)
            self.path = os.ttyname(slave)
            os.close(slave)
        else:
            self._fd = None
            self._listener = socket.create_server(("127.0.0.1", 0))
            self._listener.settimeout(0.05)
            self.path = "127.0.0.1:%d" % self._listener.getsockname()[1]
        self._thread = threading.Thread(target=self._main, daemon=True)
        self._thread.start()

    def close(self):
        if self._stop.is_set():
            return
        self._stop.set()
        self._thread.join(5)
        for f in (self._sock, self._listener):
            if f:
                f.close()
        if self._listener is None:
            os.close(self._fd)

    __enter__ = lambda self: self
    __exit__ = lambda self, *_: self.close()

    # --- memory ---

    def _mem(self, addr):
        a = addr & 0x1FFFFFFF
        if a < 0x800000:
            return self.ram, a & 0x1FFFFF
        if 0x1F800000 <= a < 0x1F800400:
            return self.scratchpad, a - 0x1F800000
        if 0x1FC00000 <= a < 0x1FC80000:
            return self.bios, a - 0x1FC00000
        raise ValueError("bus error at %08X" % addr)

    def peek(self, addr, size):
        m, o = self._mem(addr)
        return bytes(m[o:o + size])

    def poke(self, addr, data):
        m, o = self._mem(addr)
        m[o:o + len(data)] = data

    def r32(self, addr):
        return struct.unpack("<I", self.peek(addr, 4))[0]

    def w32(self, addr, value):
        self.poke(addr, struct.pack("<I", value & 0xFFFFFFFF))

    # --- the wire ---

    def _pc_rate(self):
        if self._listener:
            return None
        raw = fcntl.ioctl(self._fd, TCGETS2, bytes(44))
        return struct.unpack_from("<I", raw, 40)[0]

    def _speeds_match(self):
        baud = self._pc_rate()
        if baud is None:
            return True
        return baud > 0 and abs(ch340_rate(baud) / self.rate - 1) < 0.035

    def _accept(self):
        while True:
            if self._stop.is_set():
                raise Stopped
            try:
                self._sock, _ = self._listener.accept()
                self._fd = self._sock.fileno()
                return
            except TimeoutError:
                pass

    def getc(self, timeout=None):
        """One byte, or None after `timeout` seconds without any."""
        end = None if timeout is None else time.monotonic() + timeout
        while True:
            if self._stop.is_set():
                raise Stopped
            if self._listener and self._sock is None:
                self._accept()
            if not select.select([self._fd], [], [], 0 if timeout == 0 else 0.02)[0]:
                if end is not None and time.monotonic() >= end:
                    return None
                continue
            try:
                b = os.read(self._fd, 1)
            except OSError:           # nobody has the pty open right now
                if timeout == 0:
                    return None
                time.sleep(0.005)
                continue
            if not b:
                self._sock.close()
                self._sock = None
                continue
            if not self._speeds_match():
                self.garbled += 1
                b = bytes([b[0] ^ 0xB5])
            self.received += b
            return b[0]

    def puts(self, data):
        if not self._speeds_match():
            data = bytes(c ^ 0x5C for c in data)
        while data:
            try:
                data = data[os.write(self._fd, data):]
            except OSError:
                return

    def get32(self):
        return struct.unpack("<I", bytes(self.getc() for _ in range(4)))[0]

    def put32(self, v):
        self.puts(struct.pack("<I", v & 0xFFFFFFFF))

    def checksum(self, data):
        if self.accepted == 3:
            h = 5381
            for b in data:
                h = ((h * 33) ^ b) & 0xFFFFFFFF
            return h
        return sum(data) & 0xFFFFFFFF

    # --- Unirom's building blocks ---

    def handshake(self):
        """OKVx, wait a while for UPVx, OKAY. The debug stub waits forever."""
        if self.offered > 1:
            self.puts(b"OKV%d" % self.offered)
            window = b""
            end = time.monotonic() + 0.7
            while self.mode == "debug" or time.monotonic() < end:
                c = self.getc(0.05)
                if c is not None:
                    window = (window + bytes([c]))[-4:]
                if window == b"UPV%d" % self.offered:
                    self.accepted = self.offered
                    break
        self.puts(OKAY)

    def receive_block(self, addr, size, check):
        data, chunk, index, seen = bytearray(), bytearray(), 0, 0
        while len(data) < size:
            c = self.getc(0.7)
            if c is None:
                return False
            seen += 1
            if self.lose_at == seen:
                continue
            chunk.append(c)
            if len(chunk) < 2048 and len(data) + len(chunk) < size:
                continue
            if self.accepted >= 2 or self.mode != "menu":
                if self.corrupt.get(index, 0) > 0:
                    self.corrupt[index] -= 1
                    chunk[len(chunk) // 2] ^= 0x10
                self.puts(b"CHEK")
                if self.get32() != sum(chunk):
                    self.puts(b"ERR!")
                    chunk = bytearray()
                    continue
                self.puts(b"MORE")
            data += chunk
            chunk = bytearray()
            index += 1
        if check and check != self.checksum(data):
            self.errors.append("block checksum mismatch")
            return False
        self.poke(addr, data)
        return True

    def send_block(self, addr, size):
        data = self.peek(addr, size)
        for i in range(0, size, 2048):
            part = data[i:i + 2048]
            self.puts(part)
            if len(part) == 2048 and self.get32() != 0x45524F4D:
                self.errors.append("expected MORE")
        self.put32(self.checksum(data))

    # --- command loop ---

    def _main(self):
        window = b""
        try:
            while True:
                if self.mode == "debug" and not self.halted and self.next_pc is not None:
                    self._execute()
                    c = self.getc(0)
                    if c is None:
                        continue
                else:
                    c = self.getc()
                if self.mode == "program":
                    self.typed.append(c)
                    continue
                self.puts(bytes([c]))
                window = (window + bytes([c]))[-4:]
                if len(window) == 4 and window not in self.mute:
                    self._command(window)
        except Stopped:
            pass
        except Exception as e:            # don't let the test hang silently
            self.errors.append(repr(e))
            raise

    def _set_rate(self, divider):
        time.sleep(0.01)                  # let the echo out
        self.rate = UART_CLOCK / divider

    def _command(self, cmd):
        debug = self.mode == "debug"
        if cmd == b"FAST":
            self._set_rate(4)
        elif cmd == b"SLOW":
            self._set_rate(18)
        elif cmd == b"MEDI" and self.baud_command:
            self._set_rate(5)
        elif cmd == b"BAUD" and self.baud_command:
            self.puts(b"BPLS")
            baud = self.get32()
            self.puts(b"BACP")
            self._set_rate(2073600 // baud)
        elif cmd == b"REST":
            if debug:
                self.puts(OKAY)
            self.resets += 1
            self.mode, self.halted, self.next_pc, self.hook = "menu", False, None, None
            self.accepted = 1
            self._set_rate(18)
        elif cmd == b"DEBG":
            if debug:
                self.puts(OKAY)
            else:
                self.handshake()
                self.mode = "debug"
        elif cmd == b"HALT":
            self.mode = "debug"
            self._halt(9)
        elif cmd == b"SBIN":
            self.handshake()
            addr, size, check = self.get32(), self.get32(), self.get32()
            self.receive_block(addr, size, check)
        elif cmd == b"DUMP":
            self.handshake()
            addr, size = self.get32(), self.get32()
            self.send_block(addr, size)
        elif cmd == b"HEXD":
            self.puts(OKAY) if debug else self.handshake()
            addr, size = self.get32(), self.get32()
            self.puts(self.peek(addr, size))
        elif cmd in (b"JUMP", b"CALL"):
            self.puts(OKAY) if debug else self.handshake()
            self.called.append((cmd.decode(), self.get32()))
        elif cmd == b"SEXE":
            self._exe()
        elif cmd == b"SROM":
            self.puts(b"UNSP") if debug else self._rom()
        elif cmd == b"PING":
            if debug:
                self.puts(b"PONG")
        elif cmd in (b"HKRD", b"HKWR", b"HKEX", b"UNHK", b"CONT"):
            if not debug:
                self.puts(b"ONLY")
                return
            self.puts(OKAY)
            if cmd == b"CONT":
                self._load_registers()
                self.halted = False
            elif cmd == b"UNHK":
                self.hook = None
            else:
                self.hook = (cmd.decode(), self.get32())
        elif cmd in (b"FLAT", b"GAPS") and not debug:
            self.cart_flags.append(cmd.decode())
            self.puts(b"OKFL" if cmd == b"FLAT" else b"OKGP")
        elif cmd == b"MCDN" and not debug:
            self.handshake()
            card = self.cards[self.get32()]
            if card is None:
                self.puts(b"HECK")
                return
            self.poke(0x80080000, card)
            self.puts(b"MCRD")
            self.put32(0x80080000)
            self.put32(0x20000)
        elif cmd == b"MCUP" and not debug:
            self.handshake()
            slot, size, check = self.get32(), self.get32(), self.get32()
            if self.receive_block(0x80080000, size, check):
                self.cards[slot] = bytearray(self.peek(0x80080000, size))
            else:
                self.puts(b"HECK")

    def _exe(self):
        self.handshake()
        header = bytes(self.getc() for _ in range(2048))
        entry, addr, size, check = (self.get32() for _ in range(4))
        if header[:8] != b"PS-X EXE":
            self.errors.append("bad .exe header")
        if self.receive_block(addr, size, check):
            self.started = (entry, addr, size)
            if self.mode == "menu":
                self.mode = "program"
            if self.program:
                self.program(self)

    def _rom(self):
        self.handshake()
        size, check = self.get32(), self.get32()
        self.puts(self.rom_reply)
        if self.rom_reply == b"FITS" and self.receive_block(0x80080000, size, check):
            self.flashed = self.peek(0x80080000, size)

    # --- PCDRV, as the debug stub's break handler does it ---

    def pcdrv(self, function, a1=0, a2=0, a3=0, name=None):
        """Returns (v0, v1) like the real calls."""
        self.puts(b"\0p")
        self.put32(function)
        if self.get32() != struct.unpack("<I", OKAY)[0]:
            return -1, None
        if name is not None:
            self.puts(name.encode() + b"\0")
            self.put32(a2)
        else:
            for v in (a1, a2, a3):
                self.put32(v)
            if function == 0x106:
                if self.get32() != struct.unpack("<I", OKAY)[0]:
                    return -1, None
                self.send_block(a3, a2)
        if self.get32() != struct.unpack("<I", OKAY)[0]:
            return -1, None
        v1 = self.get32()
        if function == 0x105:
            self.receive_block(a3, a2, self.get32())
        return 0, v1

    # --- a very small MIPS CPU, enough to test breakpoints and stepping ---

    def set_pc(self, pc):
        """Start executing at pc (in debug mode, until something halts it)."""
        self.regs = [0] * 32
        self.pc, self.next_pc, self.branch_at = pc, pc + 4, None

    def _halt(self, cause):
        if not self.halted:
            if self.next_pc is not None:
                in_slot = self.branch_at is not None
                for i, v in enumerate(self.regs):
                    self.w32(TCB + 8 + 4 * i, v)
                self.w32(TCB + 4 * 34, self.branch_at if in_slot else self.pc)
                self.w32(TCB + 4 * 39, int(in_slot))
            self.w32(TCB + 4 * 38, cause << 2)
        self.halted = True
        self.puts(b"HLTD")

    def _load_registers(self):
        if self.next_pc is None:
            return
        self.regs = [0] + [self.r32(TCB + 12 + 4 * i) for i in range(31)]
        self.pc = self.r32(TCB + 4 * 34)
        self.next_pc, self.branch_at = self.pc + 4, None

    def _execute(self):
        for _ in range(200):
            if self.hook == ("HKEX", self.pc):
                return self._halt(9)
            op = self.r32(self.pc)
            code, fn = op >> 26, op & 63
            rs, rt, rd = op >> 21 & 31, op >> 16 & 31, op >> 11 & 31
            imm = (op & 0xFFFF) - (op << 1 & 0x10000)
            r, link, target, taken = self.regs, None, None, False
            s, t = (v - (v << 1 & 0x100000000) for v in (r[rs], r[rt]))
            if code == 0 and fn == 0x0D:
                return self._halt(9)
            if code == 0 and fn == 0x00:
                r[rd] = r[rt] << (op >> 6 & 31)
            elif code == 0 and fn == 0x21:
                r[rd] = r[rs] + r[rt]
            elif code == 0 and fn in (8, 9):
                target, taken, link = r[rs], True, rd if fn == 9 else None
            elif code == 1:
                target, taken = self.pc + 4 + imm * 4, (s >= 0 if rt & 1 else s < 0)
                link = 31 if rt & 16 else None
            elif code in (2, 3):
                target, taken = (self.pc + 4 & 0xF0000000) | (op & 0x3FFFFFF) << 2, True
                link = 31 if code == 3 else None
            elif code in (4, 5, 6, 7):
                taken = (s == t, s != t, s <= 0, s > 0)[code - 4]
                target = self.pc + 4 + imm * 4
            elif code == 9:
                r[rt] = r[rs] + imm
            elif code == 13:
                r[rt] = r[rs] | op & 0xFFFF
            elif code == 15:
                r[rt] = (op & 0xFFFF) << 16
            elif code == 35:
                r[rt] = self.r32(r[rs] + imm & 0xFFFFFFFF)
            elif code == 43:
                self.w32(r[rs] + imm & 0xFFFFFFFF, r[rt])
            else:
                raise ValueError("can't execute %08X at %08X" % (op, self.pc))
            if link is not None:
                r[link] = self.pc + 8
            r[:] = [0] + [v & 0xFFFFFFFF for v in r[1:]]
            here = self.pc
            self.pc = self.next_pc
            self.next_pc = target if taken else self.pc + 4
            self.branch_at = here if target is not None else None


if __name__ == "__main__":
    # For playing around by hand: prints the device to use with nops /dest.
    with FakePS1() as ps1:
        print(ps1.path, flush=True)
        try:
            threading.Event().wait()
        except KeyboardInterrupt:
            pass
