// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "common.h"

#include <memory>

// A connection to the PS1: a local serial device, or raw bytes over TCP
// (another nops in /bridge mode, an ESP32, an emulator...).
class Port {
public:
    virtual ~Port() = default;

    // Waits up to timeoutMs for data. Returns 0 if none came.
    // Throws if the device or connection has gone away.
    size_t read(uint8_t* dst, size_t max, int timeoutMs);
    bool readByte(uint8_t& out, int timeoutMs) { return read(&out, 1, timeoutMs) == 1; }

    // Moves waiting data into our buffer; false if there wasn't any.
    bool fill(int timeoutMs);
    size_t buffered() const { return rx_.size() - rxPos_; }

    void write(const void* data, size_t size);
    void write(std::string_view text) { write(text.data(), text.size()); }
    void write32(uint32_t value);

    virtual void drain() {}         // wait until everything has left the PC
    virtual void discardInput();    // drop everything received so far
    virtual bool isSerial() const { return false; }
    virtual void setBaud(uint32_t) {}

    int fd() const { return fd_; }

    // The FTDI cart mod has its own flow control: no CHEK/MORE per chunk.
    bool skipAcks = false;

protected:
    int fd_ = -1;
    std::string name_;

private:
    Bytes rx_;
    size_t rxPos_ = 0;
};

std::unique_ptr<Port> openSerial(const std::string& device, uint32_t baud);
std::unique_ptr<Port> openTcp(const std::string& ip, uint16_t port);
