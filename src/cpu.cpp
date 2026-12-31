// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "cpu.h"

#include "log.h"

namespace {

constexpr uint32_t TcbPointer = 0x80000110;

constexpr const char* Names[] = {
    "stat", "badv",
    "r0", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
    "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra",
    "rapc", "hi", "lo", "sr", "caus",
};

uint32_t tcbAddress(Protocol& p) {
    Bytes ptr = p.readMemory(TcbPointer, 4);
    return get32(ptr.data());
}

}  // namespace

void Cpu::fetch(Protocol& p) {
    Bytes raw = p.readMemory(tcbAddress(p), RegCount * 4);
    for (size_t i = 0; i < RegCount; i++) regs[i] = get32(&raw[i * 4]);
}

void Cpu::store(Protocol& p) {
    uint32_t addr = tcbAddress(p);
    Bytes raw(RegCount * 4);
    for (size_t i = 0; i < RegCount; i++) put32(&raw[i * 4], regs[i]);
    p.writeMemory(addr, raw);
}

void Cpu::print() const {
    std::string out;
    int column = 0;
    for (int i = 0; i <= Cause; i++) {
        out += std::format("  {:>4} = 0x{:08X}", Names[i], regs[i]);
        if (++column == 4 || i == BadV || i == RA) {
            out += '\n';
            column = 0;
        }
    }
    info("{}", out);

    static constexpr const char* Causes[] = {
        "Interrupt", nullptr, nullptr, nullptr,
        "AdEL - bad address on load or instruction fetch", "AdES - bad address on store",
        "IBE - bus error on instruction fetch", "DBE - bus error on load or store",
        "Syscall", "Breakpoint", "Reserved instruction", "Coprocessor unavailable", "Arithmetic overflow",
    };
    uint32_t code = (regs[Cause] >> 2) & 0x1F;
    const char* text = code < std::size(Causes) ? Causes[code] : nullptr;
    info("  Cause: {} ({}){}\n", text ? text : "unknown", code, regs[InDelaySlot] ? ", in a branch delay slot" : "");
}

int Cpu::findReg(std::string name) {
    for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (name.starts_with("$")) name.erase(0, 1);
    if (name == "pc") return PC;
    for (size_t i = 0; i < std::size(Names); i++)
        if (name == Names[i]) return static_cast<int>(i);
    return -1;
}

uint32_t Cpu::nextPc(uint32_t op) const {
    const uint32_t pc = regs[PC];
    const uint32_t rs = regs[R0 + (op >> 21 & 31)];
    const uint32_t rt = regs[R0 + (op >> 16 & 31)];
    const uint32_t target = pc + 4 + (static_cast<uint32_t>(static_cast<int16_t>(op)) << 2);
    auto branch = [&](bool taken) { return taken ? target : pc + 8; };

    switch (op >> 26) {
        case 0x00:  // SPECIAL
            if ((op & 0x3E) == 0x08) return rs;  // jr, jalr
            break;
        case 0x01:  // bltz(al), bgez(al)
            return branch((op >> 16 & 1) ? static_cast<int32_t>(rs) >= 0 : static_cast<int32_t>(rs) < 0);
        case 0x02:  // j
        case 0x03:  // jal
            return ((pc + 4) & 0xF0000000) | (op & 0x03FFFFFF) << 2;
        case 0x04: return branch(rs == rt);
        case 0x05: return branch(rs != rt);
        case 0x06: return branch(static_cast<int32_t>(rs) <= 0);
        case 0x07: return branch(static_cast<int32_t>(rs) > 0);
    }
    return pc + (regs[InDelaySlot] ? 8 : 4);
}
