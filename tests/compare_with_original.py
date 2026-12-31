#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Checks that this nops and the original send the PS1 exactly the same bytes.

Usage: compare_with_original.py path/to/original/nops.exe     (needs mono)

Runs both against identical fake consoles over TCP, which avoids Mono's serial
port code. Only the bytes sent are compared, not the screen output.
"""
import os
import random
import struct
import subprocess
import sys
import tempfile
import time

from fake_ps1 import FakePS1
from test_nops import NOPS, make_exe

ORIGINAL = os.path.abspath(sys.argv[1])
rnd = random.Random(7)
FILES = {
    "a.exe": make_exe(size=9000)[0],
    "a.dat": rnd.randbytes(5001),
    "a.mcr": rnd.randbytes(1 << 17),
    "a.rom": b"\0\0\0\0Licensed by Sony" + rnd.randbytes(7000),
}
CASES = [  # mode, protocol offered, arguments
    ("menu", 2, "/exe a.exe"), ("menu", 1, "/exe a.exe"), ("menu", 3, "/exe a.exe"), ("debug", 2, "/exe a.exe"),
    ("menu", 2, "/bin a.dat 0x80050000"), ("menu", 3, "/bin a.dat 0x80050000"), ("debug", 2, "/bin a.dat 0x80050000"),
    ("menu", 2, "/rom a.rom"), ("menu", 3, "/rom a.rom"),
    ("menu", 2, "/dump 0xBFC00000 0x1800 out.bin"), ("debug", 2, "/dump 0xBFC00000 0x1234 out.bin"),
    ("menu", 3, "/dump 0xBFC00000 0x1234 out.bin"),
    ("menu", 2, "/poke8 0x80050000 0x12"), ("menu", 2, "/poke16 0x80050000 0x1234"),
    ("menu", 2, "/poke32 0x80050000 0x12345678"),
    ("menu", 2, "/jmp 0x80050000"), ("menu", 2, "/jal 0x80050000"), ("menu", 2, "/reset"),
    ("menu", 2, "/debug"), ("debug", 2, "/debug"), ("debug", 2, "/ping"),
    ("debug", 2, "/halt"), ("debug", 2, "/cont"), ("debug", 2, "/regs"), ("debug", 2, "/setreg v0 0x1234"),
    ("debug", 2, "/hookwrite 0x80050000"), ("debug", 2, "/hookex 0x80050000"), ("debug", 2, "/unhook"),
    ("menu", 2, "/mcup 0 a.mcr"), ("menu", 2, "/flat /ping /v"), ("menu", 2, "/type hello"),
    ("menu", 2, "/mcdown 0 out.mcr"), ("debug", 2, "/hookread 0x80050000"),
]


def record(program, mode, protocol, args):
    with tempfile.TemporaryDirectory() as folder, FakePS1("tcp", protocol, mode) as ps1:
        for name, data in FILES.items():
            with open(os.path.join(folder, name), "wb") as f:
                f.write(data)
        env = dict(os.environ, NOPS_TIMEOUT_MS="1500", TERM="xterm")
        try:
            subprocess.run([*program, *args.split(), "/dest", ps1.path], cwd=folder, env=env, timeout=15,
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            finished = True
        except subprocess.TimeoutExpired:
            finished = False
        time.sleep(0.3)
        return bytes(ps1.received), finished


bad = 0
for mode, protocol, args in CASES:
    theirs, finished = record(["mono", ORIGINAL], mode, protocol, args)
    ours, _ = record([NOPS], mode, protocol, args)
    if ours == theirs:
        verdict = "same (%d bytes)" % len(ours) + ("" if finished else ", but the original hung")
    elif not finished:
        verdict = "the original hung after %r, we sent %d bytes" % (theirs[:16], len(ours))
    else:
        bad += 1
        at = next((i for i, (a, b) in enumerate(zip(ours, theirs)) if a != b), min(len(ours), len(theirs)))
        verdict = "DIFFERENT at %d: %r / original %r" % (at, ours[at:at + 16], theirs[at:at + 16])
    print("%-5s V%d  %-34s %s" % (mode, protocol, args, verdict), flush=True)
sys.exit(bad > 0)
