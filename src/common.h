// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

// Anything that should end the current command with a message for the user.
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The other end went quiet.
struct TimeoutError : Error {
    using Error::Error;
};

// Ctrl+C, SIGTERM, or our stdout was closed.
struct Interrupted {};

// Ctrl+C and friends are blocked except while we wait in here, so they always
// arrive at a safe point: the terminal and the port get cleaned up properly.
void installSignalHandlers();
int waitFds(pollfd* fds, nfds_t count, int timeoutMs);
void sleepMs(int ms);

class Deadline {
public:
    explicit Deadline(int ms) : end_(Clock::now() + std::chrono::milliseconds(ms)) {}
    int remainingMs() const {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end_ - Clock::now()).count();
        return left > 0 ? static_cast<int>(left) : 0;
    }
    bool expired() const { return Clock::now() >= end_; }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point end_;
};

// The PS1 is little endian, and so is everything on the wire.
inline uint32_t get32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}
inline void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> (i * 8));
}

Bytes readFile(const std::string& path);
void writeFile(const std::string& path, const Bytes& data);
bool fileExists(const std::string& path);
