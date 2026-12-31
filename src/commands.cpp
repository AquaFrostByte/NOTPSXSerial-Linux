// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "commands.h"

#include "cpu.h"
#include "elf.h"
#include "log.h"

#include <cstring>
#include <ctime>
#include <unistd.h>

namespace {

constexpr size_t CardSize = 128 * 1024;

void challenge(Protocol& p, Cmd c) { p.challenge(cmdInfo(c).challenge, cmdInfo(c).reply); }

bool confirm(const std::string& question) {
    warn("{} (y/n)", question);
    uint8_t c = 0;
    pollfd in{STDIN_FILENO, POLLIN, 0};
    while (waitFds(&in, 1, -1) == 0) {}
    return ::read(STDIN_FILENO, &c, 1) == 1 && (c == 'y' || c == 'Y');
}

// "name.ext" -> "name_1767200000.ext"
std::string unusedName(const std::string& path) {
    size_t dot = path.rfind('.');
    if (dot == std::string::npos || path.find('/', dot) != std::string::npos) dot = path.size();
    return path.substr(0, dot) + "_" + std::to_string(time(nullptr)) + path.substr(dot);
}

void sendExe(Protocol& p, Bytes exe) {
    if (isElf(exe)) exe = elfToExe(exe);
    if (exe.size() < 8 || memcmp(exe.data(), "PS-X EXE", 8) != 0)
        warn("This doesn't look like a PS1 .exe (no PS-X EXE header). Sending it anyway.");
    if (exe.size() <= 2048) throw Error("This file is too short to be a PS1 .exe.");
    exe.resize((exe.size() + 2047) / 2048 * 2048);

    challenge(p, Cmd::Exe);
    const uint8_t* body = exe.data() + 2048;
    const size_t size = exe.size() - 2048;
    p.port.write(exe.data(), 2048);   // the header, which Unirom reads and ignores
    p.port.write(&exe[0x10], 4);      // entry point
    p.port.write(&exe[0x18], 4);      // load address
    p.port.write32(static_cast<uint32_t>(size));
    p.port.write32(p.checksum(body, size));
    p.sendBlock(body, size);
    info("Sent {} bytes to {:08X}, running from {:08X}.", size, get32(&exe[0x18]), get32(&exe[0x10]));
}

void sendRom(Protocol& p, const Bytes& rom) {
    auto licensed = [&](size_t at) { return rom.size() >= at + 11 && memcmp(&rom[at], "Licensed by", 11) == 0; };
    if (!licensed(0x04) && !licensed(0x84) &&
        !confirm("This doesn't look like a ROM. Maybe it's an .exe? Are you sure you want to flash it?"))
        throw Error("Nothing was flashed.");

    challenge(p, Cmd::Rom);
    p.port.write32(static_cast<uint32_t>(rom.size()));
    p.port.write32(p.checksum(rom.data(), rom.size()));

    info("Checking the cartridge...");
    std::string window;
    Deadline end(15000);
    while (window != "FITS") {
        uint8_t b;
        if (!p.port.readByte(b, end.remainingMs())) {
            if (end.expired()) throw TimeoutError("Unirom didn't say whether the ROM fits. Nothing was flashed.");
            continue;
        }
        window += static_cast<char>(b);
        if (window.size() > 4) window.erase(0, 1);
        if (window == "NOPE") throw Error("This ROM is too big for the cartridge.");
        if (window == "NONE") throw Error("No flashable cartridge found.");
        if (window == "UNKN") throw Error("Unirom doesn't recognise this cartridge's flash chip.");
    }
    p.sendBlock(rom.data(), rom.size());
    info("ROM sent. Unirom is flashing it now: watch the PS1's screen and don't turn it off.");
}

void dump(Protocol& p, const Options& o) {
    Bytes data = p.readMemory(o.addr, o.size);
    std::string name = o.fileName;
    if (name == "*") {
        name = std::format("DUMP_{:08X}_to_{:08X}.bin", o.addr, o.size);
        if (fileExists(name)) name = unusedName(name);
    } else if (fileExists(name)) {
        warn("Overwriting {}", name);
    }
    writeFile(name, data);
    info("Saved {} bytes to {}", data.size(), name);
}

void hexDump(uint32_t addr, const Bytes& data) {
    std::string out = isatty(STDOUT_FILENO) ? "\033[H\033[2J" : "";
    for (size_t row = 0; row < data.size(); row += 16) {
        std::string hex, text;
        for (size_t i = row; i < std::min(row + 16, data.size()); i++) {
            hex += std::format("{:02X} ", data[i]);
            text += data[i] >= 0x20 && data[i] < 0x7f ? static_cast<char>(data[i]) : '.';
        }
        out += std::format("{:08X}  {:<48} {}\n", addr + row, hex, text);
    }
    logging::stream(reinterpret_cast<const uint8_t*>(out.data()), out.size());
}

[[noreturn]] void watch(Protocol& p, uint32_t addr, uint32_t size) {
    while (true) {
        challenge(p, Cmd::Watch);
        p.port.write32(addr);
        p.port.write32(size);
        Bytes data(size);
        for (size_t got = 0; got < size;) {
            size_t n = p.port.read(&data[got], size - got, p.replyTimeoutMs);
            if (n == 0) throw TimeoutError(std::format("The PS1 stopped sending after {} of {} bytes.", got, size));
            got += n;
        }
        hexDump(addr, data);
        sleepMs(200);  // leave the PS1 some time to do its own work
    }
}

void cardToFile(Protocol& p, const Options& o) {
    challenge(p, Cmd::McDown);
    p.port.write32(o.card);
    info("Unirom is reading memory card {}, this takes a moment...", o.card);
    p.waitReply("MCRD", 120000);
    uint32_t addr = p.read32();
    uint32_t size = p.read32();
    if (size == 0 || size > 8 * CardSize) throw Error(std::format("Unirom reported an impossible card size ({}).", size));

    Bytes data = p.readMemory(addr, size);
    std::string name = o.fileName;
    if (fileExists(name)) {
        name = unusedName(name);
        warn("{} already exists, saving to {} instead", o.fileName, name);
    }
    writeFile(name, data);
    info("Saved the card to {} (raw format, as used by most emulators).", name);
}

void fileToCard(Protocol& p, const Options& o) {
    if (o.fileData.size() != CardSize)
        throw Error(std::format("{} is {} bytes, but a raw memory card image is exactly {}.\n"
                                "Other formats (.gme, .vgs, single saves) have to be converted first.",
                                o.fileName, o.fileData.size(), CardSize));
    challenge(p, Cmd::McUp);
    p.port.write32(o.card);
    p.port.write32(static_cast<uint32_t>(o.fileData.size()));
    p.port.write32(p.checksum(o.fileData.data(), o.fileData.size()));
    p.sendBlock(o.fileData.data(), o.fileData.size());
    info("Card data sent. Unirom is writing it to card {}: watch the PS1's screen, and\n"
         "don't remove the card until it's done.", o.card);
}

void setReg(Protocol& p, const Options& o) {
    int reg = Cpu::findReg(o.text);
    if (reg < 0) throw Error("Unknown register: " + o.text);
    Cpu cpu;
    cpu.fetch(p);
    cpu.regs[static_cast<size_t>(reg)] = o.value;
    cpu.store(p);
    info("{} is now 0x{:08X}. It takes effect on /cont.", o.text, o.value);
}

void wipeMemory(Protocol& p, uint32_t value, uint32_t addr) {
    Bytes fill(0x80200000 - addr);
    for (size_t i = 0; i < fill.size(); i++) fill[i] = static_cast<uint8_t>(value >> (i % 4 * 8));
    challenge(p, Cmd::WipeMem);
    sleepMs(200);
    challenge(p, Cmd::Bin);
    p.port.write32(addr);
    p.port.write32(static_cast<uint32_t>(fill.size()));
    p.port.write32(p.checksum(fill.data(), fill.size()));
    try {
        p.sendBlock(fill.data(), fill.size());
    } catch (const TimeoutError& e) {
        warn("{}\n(Near the end that's expected: the fill overwrites the PS1's own stack.)", e.what());
    }
}

}  // namespace

void runCommand(Protocol& p, Options& o) {
    switch (o.command) {
        case Cmd::Exe: sendExe(p, std::move(o.fileData)); break;
        case Cmd::Rom: sendRom(p, o.fileData); break;
        case Cmd::Bin:
            p.writeMemory(o.addr, o.fileData);
            info("Sent {} bytes to {:08X}.", o.fileData.size(), o.addr);
            break;

        case Cmd::Poke8:
        case Cmd::Poke16:
        case Cmd::Poke32: {
            Bytes b(4);
            put32(b.data(), o.value);
            b.resize(o.command == Cmd::Poke8 ? 1 : o.command == Cmd::Poke16 ? 2 : 4);
            p.writeMemory(o.addr, b);
            info("Wrote {} byte(s) to {:08X}.", b.size(), o.addr);
            break;
        }

        case Cmd::Dump: dump(p, o); break;
        case Cmd::Watch: watch(p, o.addr, o.size);
        case Cmd::McDown: cardToFile(p, o); break;
        case Cmd::McUp: fileToCard(p, o); break;

        case Cmd::Jmp:
        case Cmd::Jal:
        case Cmd::HookRead:
        case Cmd::HookWrite:
        case Cmd::HookExec:
            challenge(p, o.command);
            p.port.write32(o.addr);
            info("{} {:08X}: done.", cmdInfo(o.command).name, o.addr);
            break;

        case Cmd::Ping:
        case Cmd::Debug:
        case Cmd::Halt:
        case Cmd::Cont:
        case Cmd::Unhook:
            challenge(p, o.command);
            info("{}: got {}.", cmdInfo(o.command).name, cmdInfo(o.command).reply);
            break;

        case Cmd::Reset:
            // The PS1 restarts right away, so there's no reply to wait for.
            p.port.write("REST");
            info("Reset sent.");
            break;

        case Cmd::Regs: {
            Cpu cpu;
            cpu.fetch(p);
            cpu.print();
            break;
        }
        case Cmd::SetReg: setReg(p, o); break;
        case Cmd::WipeMem: wipeMemory(p, o.value, o.addr); break;

        case Cmd::Type:
            // The PS1 can only hold a few bytes, so go at about one per frame.
            for (char c : o.text) {
                p.port.write(&c, 1);
                sleepMs(20);
            }
            info("Typed {} characters.", o.text.size());
            break;

        case Cmd::Stdin:
            throw Error("/stdin never did anything in nops either, it's only a placeholder there. Use /type.");

        default: break;
    }
}
