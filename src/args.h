// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "common.h"

#include <optional>

enum class Cmd {
    None,
    // One of these per run
    Bin, Rom, Exe, Jmp, Jal, Dump, Watch, Poke8, Poke16, Poke32, Reset, Ping,
    Debug, Bridge, Gdb, Halt, Cont, Regs, SetReg, HookRead, HookWrite, HookExec, Unhook,
    McDown, McUp, WipeMem, Stdin, Type,
    // Any number of these
    Monitor, Dest, Fast, Medi, Slow, Ftdi, ReturnToSlow, PsxBaud, PcBaud, PcPreBaud,
    Flat, Gaps, Verbose, NoManifest,
};

struct CmdInfo {
    Cmd id;
    const char* name;
    const char* alias;
    const char* challenge;  // what we send to Unirom...
    const char* reply;      // ...and what it answers if it's happy
    bool isOption;
};

const CmdInfo& cmdInfo(Cmd id);

// The built-in speeds and the four bytes that switch Unirom to them.
struct Speed {
    const char* fourCC;
    uint32_t pcBaud;
};
// Unirom's divider for FAST gives 518400 nominal. The original used 510000 on
// the PC side, but a CH340 can only make 500000 or 521739 there: 510000 rounds
// down to the one that's too slow, 518400 rounds to the one that works.
inline constexpr Speed SpeedSlow{"SLOW", 115200};
inline constexpr Speed SpeedMedi{"MEDI", 414720};
inline constexpr Speed SpeedFast{"FAST", 518400};
inline constexpr uint32_t FtdiBaud = 2000000;

struct Options {
    Cmd command = Cmd::None;

    std::string device;    // /dev/ttyUSB0, or an IP address if tcpPort is set
    uint16_t tcpPort = 0;
    bool deviceFromCache = false;

    uint32_t addr = 0;
    uint32_t size = 0;
    uint32_t value = 0;
    uint32_t card = 0;
    std::string text;      // /type, or the register name for /setreg
    std::string fileName;
    Bytes fileData;

    std::string listenIp;
    uint16_t listenPort = 0;

    std::optional<Speed> speed;
    bool ftdi = false;
    uint32_t psxBaud = 0;
    uint32_t pcBaud = 0;
    uint32_t pcPreBaud = 0;
    bool returnToSlow = false;

    bool flat = false;
    bool gaps = false;
    bool monitor = false;
    bool gdbManifest = true;
};

// Throws Error on bad input. Also reads or updates ./comport.txt.
Options parseArgs(const std::vector<std::string>& args);

void printBanner();
void printUsage();
