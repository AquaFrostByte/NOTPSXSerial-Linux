// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "port.h"

#include <string_view>

// The Unirom side of things: four-letter commands, four-letter replies, and
// block transfers with checksums.
class Protocol {
public:
    explicit Protocol(Port& p);

    Port& port;

    // 1: no error correction. 2: a checksum per 2 KB chunk. 3: as 2, but the
    // whole-transfer checksum is DJB2. Unirom offers, we accept.
    int version = 1;

    // Send a command and wait for its reply. Throws if Unirom refuses,
    // answers something else, or doesn't answer.
    void challenge(std::string_view command, std::string_view reply);
    void challenge(std::string_view command, std::string_view reply, int timeoutMs);
    void waitReply(std::string_view reply, int timeoutMs, std::string_view sent = "");

    uint32_t read32(int timeoutMs = 2000);

    uint32_t checksum(const uint8_t* data, size_t size) const;

    // Send data in 2 KB chunks. With protocol 2+ (or alwaysAck), Unirom checks
    // each one and asks again for any that arrived damaged.
    void sendBlock(const uint8_t* data, size_t size, bool alwaysAck = false);
    // Receive data followed by its checksum.
    Bytes receiveBlock(uint32_t size);

    // Whole operations, shared by the commands, the monitor and GDB.
    Bytes readMemory(uint32_t addr, uint32_t size);
    void writeMemory(uint32_t addr, const Bytes& data);

    int replyTimeoutMs;
};
