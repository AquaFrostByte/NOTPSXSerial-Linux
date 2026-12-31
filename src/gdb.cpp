// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "gdb.h"

#include "log.h"

#include <charconv>

namespace {

constexpr int GdbRegCount = 72;

// GDB's MIPS numbering to ours; -1 for the FPU the PS1 doesn't have.
int fromGdbReg(uint32_t n) {
    if (n < 32) return Cpu::R0 + static_cast<int>(n);
    switch (n) {
        case 32: return Cpu::SR;
        case 33: return Cpu::LO;
        case 34: return Cpu::HI;
        case 35: return Cpu::BadV;
        case 36: return Cpu::Cause;
        case 37: return Cpu::PC;
    }
    return -1;
}

std::string toHex(const uint8_t* data, size_t size) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; i++) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

// Registers travel in the target's byte order, so low byte first.
std::string regToHex(uint32_t v) {
    uint8_t b[4];
    put32(b, v);
    return toHex(b, 4);
}

Bytes fromHex(std::string_view s) {
    if (s.size() % 2) throw Error("odd number of hex digits");
    Bytes out(s.size() / 2);
    for (size_t i = 0; i < out.size(); i++) {
        auto [end, err] = std::from_chars(&s[i * 2], &s[i * 2] + 2, out[i], 16);
        if (err != std::errc{} || end != &s[i * 2] + 2) throw Error("bad hex digits");
    }
    return out;
}

// GDB may sign-extend addresses to 64 bits; only the low half matters.
uint32_t number(std::string_view s) {
    uint64_t v = 0;
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (err != std::errc{} || end != s.data() + s.size()) throw Error("bad number");
    return static_cast<uint32_t>(v);
}

std::pair<std::string, std::string> split(const std::string& s, char at) {
    size_t i = s.find(at);
    if (i == std::string::npos) throw Error("malformed packet");
    return {s.substr(0, i), s.substr(i + 1)};
}

uint8_t packetSum(std::string_view s) {
    uint8_t sum = 0;
    for (char c : s) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
    return sum;
}

bool isBreak(uint32_t op) { return (op & 0xFC00003F) == 0x0000000D; }

constexpr std::string_view MemoryMap = R"(<?xml version="1.0"?>
<memory-map>
  <!-- Everything here is described as RAM, because we don't really
       have any better option. -->

  <!-- Main memory bloc: let's go with 8MB straight off the bat. -->
  <memory type="ram" start="0x0000000000000000" length="0x800000"/>
  <memory type="ram" start="0xffffffff80000000" length="0x800000"/>
  <memory type="ram" start="0xffffffffa0000000" length="0x800000"/>

  <!-- EXP1 can go up to 8MB too. -->
  <memory type="ram" start="0x000000001f000000" length="0x800000"/>
  <memory type="ram" start="0xffffffff9f000000" length="0x800000"/>
  <memory type="ram" start="0xffffffffbf000000" length="0x800000"/>

  <!-- Scratchpad -->
  <memory type="ram" start="0x000000001f800000" length="0x400"/>
  <memory type="ram" start="0xffffffff9f800000" length="0x400"/>

  <!-- Hardware registers -->
  <memory type="ram" start="0x000000001f801000" length="0x2000"/>
  <memory type="ram" start="0xffffffff9f801000" length="0x2000"/>
  <memory type="ram" start="0xffffffffbf801000" length="0x2000"/>

  <!-- DTL BIOS SRAM -->
  <memory type="ram" start="0x000000001fa00000" length="0x200000"/>
  <memory type="ram" start="0xffffffff9fa00000" length="0x200000"/>
  <memory type="ram" start="0xffffffffbfa00000" length="0x200000"/>

  <!-- BIOS -->
  <memory type="ram" start="0x000000001fc00000" length="0x80000"/>
  <memory type="ram" start="0xffffffff9fc00000" length="0x80000"/>
  <memory type="ram" start="0xffffffffbfc00000" length="0x80000"/>

  <!-- This really is only for 0xfffe0130 -->
  <memory type="ram" start="0xfffffffffffe0000" length="0x200"/>
</memory-map>
)";

std::string targetDescription() {
    std::string x = R"(<?xml version="1.0"?>
<!DOCTYPE feature SYSTEM "gdb-target.dtd">
<target version="1.0">
<architecture>mips:3000</architecture>
<osabi>none</osabi>
<feature name="org.gnu.gdb.mips.cpu">
)";
    for (int i = 0; i < 32; i++) x += std::format("  <reg name=\"r{0}\" bitsize=\"32\" regnum=\"{0}\"/>\n", i);
    x += R"(  <reg name="lo" bitsize="32" regnum="33"/>
  <reg name="hi" bitsize="32" regnum="34"/>
  <reg name="pc" bitsize="32" regnum="37"/>
</feature>
<feature name="org.gnu.gdb.mips.cp0">
  <reg name="status" bitsize="32" regnum="32"/>
  <reg name="badvaddr" bitsize="32" regnum="35"/>
  <reg name="cause" bitsize="32" regnum="36"/>
</feature>
<!-- There's no FPU, but gdb refuses to work without one. -->
<feature name="org.gnu.gdb.mips.fpu">
)";
    for (int i = 0; i < 32; i++)
        x += std::format("  <reg name=\"f{}\" bitsize=\"32\" type=\"ieee_single\" regnum=\"{}\"/>\n", i, 38 + i);
    x += R"(  <reg name="fcsr" bitsize="32" group="float" regnum="70"/>
  <reg name="fir" bitsize="32" group="float" regnum="71"/>
</feature>
</target>
)";
    return x;
}

}  // namespace

void GdbServer::clientConnected() {
    in_.clear();
    noAck_ = false;
}

void GdbServer::clientGone() { clientConnected(); }

void GdbServer::receive(const uint8_t* data, size_t size) {
    in_.append(reinterpret_cast<const char*>(data), size);

    while (!in_.empty()) {
        char c = in_[0];
        if (c == '$') {
            size_t hash = in_.find('#');
            if (hash == std::string::npos || in_.size() < hash + 3) {
                if (in_.size() > 256 * 1024) in_.clear();
                return;  // the rest is still on its way
            }
            std::string packet = in_.substr(1, hash - 1);
            std::string sum = in_.substr(hash + 1, 2);
            in_.erase(0, hash + 3);

            if (!noAck_) {
                bool good = false;
                try {
                    good = number(sum) == packetSum(packet);
                } catch (const Error&) {
                }
                send(good ? "+" : "-");
                if (!good) continue;
            }
            debug("GDB: {}", packet.substr(0, 60));
            try {
                handle(packet);
            } catch (const Error& e) {
                warn("GDB request failed: {}", e.what());
                reply("E01");
            }
            continue;
        }
        in_.erase(0, 1);
        if (c == '\x03') {
            try {
                interrupt();
            } catch (const Error& e) {
                warn("Couldn't halt the PS1: {}", e.what());
            }
        } else if (c == '-' && !lastReply_.empty()) {
            send(lastReply_);
        }
    }
}

void GdbServer::reply(std::string_view data) {
    lastReply_ = std::format("${}#{:02x}", data, packetSum(data));
    send(lastReply_);
}

void GdbServer::replyPart(std::string_view document, const std::string& range) {
    auto [offsetText, lengthText] = split(range, ',');
    size_t offset = number(offsetText), length = number(lengthText);
    if (offset >= document.size()) return reply("l");
    std::string part(document.substr(offset, length));
    reply((offset + part.size() < document.size() ? "m" : "l") + part);
}

void GdbServer::handle(const std::string& packet) {
    if (packet.empty()) return reply("");
    std::string args = packet.substr(1);

    switch (packet[0]) {
        case '!': reply("OK"); break;
        case '?':
            ensureHalted();
            reply("S05");
            break;
        case 'c':
            if (!args.empty()) jumpTo(args);
            resume();
            break;  // the answer comes when it halts again
        case 's':
            if (!args.empty()) jumpTo(args);
            step();
            break;
        case 'D':
            if (state_ == State::Halted) resume();
            reply("OK");
            info("GDB detached, the PS1 is running.");
            break;
        case 'g': readRegisters(); break;
        case 'G': writeRegisters(args); break;
        case 'p': readRegister(args); break;
        case 'P': writeRegister(args); break;
        case 'm': readMemory(args); break;
        case 'M': writeMemory(args); break;
        case 'H': reply(args == "c0" || args == "c-1" || args == "g0" ? "OK" : ""); break;
        case 'k': break;  // no answer expected
        case 'q': query(packet); break;
        case 'Q':
            if (packet == "QStartNoAckMode") {
                reply("OK");
                noAck_ = true;
            } else {
                reply("");
            }
            break;
        case 'v': reply(packet.starts_with("vKill;") ? "OK" : ""); break;
        case 'X':
            // Binary writes. Declining makes GDB fall back to M.
            ensureHalted();
            reply("");
            break;
        default: reply(""); break;
    }
}

void GdbServer::query(const std::string& q) {
    static const std::string target = targetDescription();
    static constexpr std::string_view Features = "qXfer:features:read:target.xml:";
    static constexpr std::string_view Memory = "qXfer:memory-map:read::";

    if (q.starts_with("qSupported"))
        reply(manifest_ ? "PacketSize=4000;qXfer:features:read+;qXfer:memory-map:read+;QStartNoAckMode+"
                        : "PacketSize=4000;QStartNoAckMode+");
    else if (q.starts_with("qAttached"))
        reply("1");
    else if (manifest_ && q.starts_with(Features))
        replyPart(target, q.substr(Features.size()));
    else if (manifest_ && q.starts_with(Memory))
        replyPart(MemoryMap, q.substr(Memory.size()));
    else if (q.starts_with("qRcmd"))
        reply("OK");
    else
        reply("");
}

void GdbServer::ensureHalted() {
    if (state_ == State::Halted) return;
    try {
        p_.challenge("HALT", "HLTD", 2000);
    } catch (const TimeoutError&) {
        // Already sitting in the exception handler, most likely. If it isn't
        // listening at all, the read below fails and says so.
        debug("No answer to HALT, assuming it's halted already");
    }
    cpu_.fetch(p_);
    state_ = State::Halted;
}

void GdbServer::interrupt() {
    if (state_ == State::Halted) return;
    p_.challenge("HALT", "HLTD");
    if (stepping_) {
        p_.challenge("UNHK", "OKAY");
        stepping_ = false;
    }
    cpu_.fetch(p_);
    state_ = State::Halted;
    reply("S02");
}

void GdbServer::onHalt() {
    if (state_ == State::Halted) return;
    if (stepping_) {
        p_.challenge("UNHK", "OKAY");
        stepping_ = false;
    }
    cpu_.fetch(p_);
    bool wasRunning = state_ == State::Running;
    state_ = State::Halted;
    info("The PS1 halted at {:08X}.", cpu_.regs[Cpu::PC]);
    if (wasRunning) reply("S05");
}

void GdbServer::resume() {
    recentWords_.clear();
    p_.challenge("CONT", "OKAY");
    state_ = State::Running;
}

void GdbServer::step() {
    ensureHalted();
    // The CPU has no single-step mode, so run to a hook on the next instruction.
    uint32_t next = cpu_.nextPc(instructionAt(cpu_.regs[Cpu::PC]));
    p_.challenge("HKEX", "OKAY");
    p_.port.write32(next);
    stepping_ = true;
    resume();
}

void GdbServer::jumpTo(const std::string& address) {
    ensureHalted();
    cpu_.regs[Cpu::PC] = number(address);
    cpu_.regs[Cpu::InDelaySlot] = 0;
    cpu_.store(p_);
}

void GdbServer::readRegisters() {
    ensureHalted();
    std::string out;
    for (uint32_t i = 0; i < GdbRegCount; i++) {
        int r = fromGdbReg(i);
        out += regToHex(r < 0 ? 0 : cpu_.regs[static_cast<size_t>(r)]);
    }
    reply(out);
}

void GdbServer::writeRegisters(const std::string& hex) {
    ensureHalted();
    Bytes raw = fromHex(hex);
    for (uint32_t i = 0; i < raw.size() / 4; i++)
        if (int r = fromGdbReg(i); r >= 0) cpu_.regs[static_cast<size_t>(r)] = get32(&raw[i * 4]);
    cpu_.store(p_);
    reply("OK");
}

void GdbServer::readRegister(const std::string& args) {
    ensureHalted();
    int r = fromGdbReg(number(args));
    reply(regToHex(r < 0 ? 0 : cpu_.regs[static_cast<size_t>(r)]));
}

void GdbServer::writeRegister(const std::string& args) {
    auto [reg, value] = split(args, '=');
    Bytes raw = fromHex(value);
    if (raw.size() != 4) throw Error("bad register size");
    ensureHalted();
    if (int r = fromGdbReg(number(reg)); r >= 0) {
        uint32_t v = get32(raw.data());
        // A new PC doesn't belong to the old branch any more.
        if (r == Cpu::PC && v != cpu_.regs[Cpu::PC]) cpu_.regs[Cpu::InDelaySlot] = 0;
        cpu_.regs[static_cast<size_t>(r)] = v;
        cpu_.store(p_);
    }
    reply("OK");
}

void GdbServer::readMemory(const std::string& args) {
    auto [addrText, sizeText] = split(args, ',');
    uint32_t addr = number(addrText);
    uint32_t size = std::min<uint32_t>(number(sizeText), 0x1F00);  // must fit in one packet
    if (size == 0) return reply("");
    Bytes data = p_.readMemory(addr, size);
    if (state_ == State::Halted)
        for (uint32_t i = (0 - addr) & 3; i + 4 <= size; i += 4) recentWords_[addr + i] = get32(&data[i]);
    reply(toHex(data.data(), data.size()));
}

void GdbServer::writeMemory(const std::string& args) {
    auto [where, hex] = split(args, ':');
    auto [addrText, sizeText] = split(where, ',');
    uint32_t addr = number(addrText);
    Bytes data = fromHex(hex);
    if (data.size() != number(sizeText)) throw Error("wrong amount of data");
    if (data.empty()) return reply("OK");

    if (data.size() == 4 && addr % 4 == 0 && isBreak(get32(data.data()))) {
        if (!underBreakpoints_.contains(addr)) underBreakpoints_[addr] = instructionAt(addr);
    } else {
        underBreakpoints_.erase(underBreakpoints_.lower_bound(addr & ~3u),
                                underBreakpoints_.lower_bound(addr + static_cast<uint32_t>(data.size())));
    }
    recentWords_.erase(recentWords_.lower_bound(addr & ~3u),
                       recentWords_.lower_bound(addr + static_cast<uint32_t>(data.size())));
    p_.writeMemory(addr, data);
    reply("OK");
}

uint32_t GdbServer::instructionAt(uint32_t addr) {
    if (auto it = underBreakpoints_.find(addr); it != underBreakpoints_.end()) return it->second;
    if (auto it = recentWords_.find(addr); it != recentWords_.end()) return it->second;
    return get32(p_.readMemory(addr, 4).data());
}
