// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "protocol.h"

#include <array>

// The PS1's registers as the kernel saved them (its "thread control block")
// when the machine last halted.
class Cpu {
public:
    // Order matters: this is the layout in the PS1's memory.
    enum Reg {
        Stat, BadV,
        R0, AT, V0, V1, A0, A1, A2, A3, T0, T1, T2, T3, T4, T5, T6, T7,
        S0, S1, S2, S3, S4, S5, S6, S7, T8, T9, K0, K1, GP, SP, FP, RA,
        PC, HI, LO, SR, Cause,
        InDelaySlot,  // Unirom puts the branch delay flag here
        RegCount = 48
    };

    std::array<uint32_t, RegCount> regs{};

    void fetch(Protocol& p);
    void store(Protocol& p);

    void print() const;

    // Accepts the names shown by print(), plus "pc".
    static int findReg(std::string name);

    // Where execution goes after the instruction at PC. Branches and jumps
    // count as one step together with their delay slot.
    uint32_t nextPc(uint32_t opcode) const;
};
