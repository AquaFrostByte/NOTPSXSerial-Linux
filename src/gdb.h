// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "cpu.h"

#include <functional>
#include <map>

// Speaks GDB's remote protocol on one side and Unirom's debug mode on the
// other. Based on Skitchin's server in nops, which is based on Nicolas
// "Pixel" Noble's in PCSX-Redux.
class GdbServer {
public:
    GdbServer(Protocol& p, bool manifest) : p_(p), manifest_(manifest) {}

    std::function<void(std::string_view)> send;  // to the connected client

    void clientConnected();
    void clientGone();
    void receive(const uint8_t* data, size_t size);

    // The PS1 reported that it halted (breakpoint, hook or crash).
    void onHalt();

private:
    enum class State { Unknown, Running, Halted };

    void handle(const std::string& packet);
    void query(const std::string& packet);
    void reply(std::string_view data);
    void replyPart(std::string_view document, const std::string& range);

    void ensureHalted();
    void interrupt();
    void resume();
    void step();
    void jumpTo(const std::string& address);
    void readRegisters();
    void writeRegisters(const std::string& hex);
    void readRegister(const std::string& args);
    void writeRegister(const std::string& args);
    void readMemory(const std::string& args);
    void writeMemory(const std::string& args);
    uint32_t instructionAt(uint32_t addr);

    Protocol& p_;
    const bool manifest_;
    Cpu cpu_;
    State state_ = State::Unknown;
    bool stepping_ = false;

    // GDB sets breakpoints by overwriting instructions. Stepping needs to
    // know what was there before.
    std::map<uint32_t, uint32_t> recentWords_;
    std::map<uint32_t, uint32_t> underBreakpoints_;

    std::string in_;
    bool noAck_ = false;
    std::string lastReply_;
};
