// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "protocol.h"

#include "log.h"

#include <cstdlib>

namespace {

constexpr size_t ChunkSize = 2048;
constexpr int SilenceTimeoutMs = 3000;
constexpr int MaxRetries = 10;

// Printable text as is, everything else as \xNN.
std::string escape(std::string_view raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (c >= 0x20 && c < 0x7f)
            out += static_cast<char>(c);
        else
            out += std::format("\\x{:02X}", c);
    }
    return out;
}

// Turn "no reply" into something the user can act on.
std::string explainSilence(std::string_view sent, std::string_view reply, const std::string& got, int timeoutMs) {
    std::string msg = sent.empty()
        ? std::format("Expected {} from the PS1, but it didn't come within {:.1f} s.", reply, timeoutMs / 1000.0)
        : std::format("Sent {}, but the PS1 didn't answer {} within {:.1f} s.", sent, reply, timeoutMs / 1000.0);

    if (got.empty())
        return msg + "\nNothing was received at all. Check that:\n"
                     "  - the PS1 is on and showing Unirom's menu (or is in debug mode)\n"
                     "  - this is the right port, and TX/RX aren't swapped\n"
                     "  - both ends use the same speed: if the PS1 is already in fast mode, add /fast";

    // Unirom echoes every byte it reads while waiting for a command.
    if (got == sent) {
        if (sent == "PING")
            return msg + "\nIt did echo PING back, so the link works in both directions.\n"
                         "Unirom 8.0.K has no PING in its menu, it only answers in debug mode\n"
                         "(nops /debug, or L1+Square on the PS1). If the PS1 isn't connected at all,\n"
                         "an echo means TX and RX are shorted together.";
        return msg + "\nIt only echoed the command back. The link works, but this Unirom version\n"
                     "doesn't know the command, or not in its current mode.";
    }

    size_t odd = 0;
    for (unsigned char c : got) odd += (c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c >= 0x7f;
    msg += "\nReceived instead: \"" + escape(got) + "\"";
    if (odd * 3 > got.size())
        msg += "\nThat looks garbled, so the two ends are probably at different speeds.\n"
               "Reset the PS1 and try again without /fast, or add /fast if it's in fast mode.";
    return msg;
}

int timeoutFromEnv() {
    const char* s = getenv("NOPS_TIMEOUT_MS");
    int ms = s ? atoi(s) : 0;
    return ms > 0 ? ms : 5000;
}

}  // namespace

Protocol::Protocol(Port& p) : port(p), replyTimeoutMs(timeoutFromEnv()) {}

void Protocol::challenge(std::string_view command, std::string_view reply) {
    challenge(command, reply, replyTimeoutMs);
}

void Protocol::challenge(std::string_view command, std::string_view reply, int timeoutMs) {
    debug("Sending {}, expecting {}", command, reply);
    port.write(command);
    waitReply(reply, timeoutMs, command);
    debug("Got {}", reply);
}

void Protocol::waitReply(std::string_view reply, int timeoutMs, std::string_view sent) {
    version = 1;
    std::string window;  // the last four bytes
    std::string got;     // for the error message
    Deadline end(timeoutMs);

    while (true) {
        uint8_t b;
        if (!port.readByte(b, end.remainingMs())) {
            if (!end.expired()) continue;
            throw TimeoutError(explainSilence(sent, reply, got, timeoutMs));
        }
        if (got.size() < 64) got += static_cast<char>(b);
        window += static_cast<char>(b);
        if (window.size() > 4) window.erase(0, 1);

        // Newer Unirom versions offer a better protocol before the real reply.
        if (window.starts_with("OKV") && window.size() == 4 && version == 1) {
            char offered = window[3];
            if (offered == '2' || offered == '3') {
                version = offered - '0';
                port.write(std::format("UPV{}", version));
                debug("Using protocol V{}", version);
            } else if (offered > '3') {
                warn("This Unirom is much newer than this version of nops (protocol V{}).", offered);
            }
        }

        if (window == reply) return;
        if (window == "UNSP") throw Error("Unirom can't do that while it's in debug mode.");
        if (window == "ONLY") throw Error("Unirom can only do that in debug mode. Use nops /debug, or L1+Square on the PS1.");
        if (window == "HECK") throw Error("Unirom couldn't access the memory card. See the PS1's screen for details.");
    }
}

uint32_t Protocol::read32(int timeoutMs) {
    uint8_t b[4];
    for (uint8_t& x : b)
        if (!port.readByte(x, timeoutMs)) throw TimeoutError("The PS1 stopped in the middle of a message.");
    return get32(b);
}

uint32_t Protocol::checksum(const uint8_t* data, size_t size) const {
    uint32_t sum = version == 3 ? 5381 : 0;
    for (size_t i = 0; i < size; i++) sum = version == 3 ? (sum * 33) ^ data[i] : sum + data[i];
    return sum;
}

void Protocol::sendBlock(const uint8_t* data, size_t size, bool alwaysAck) {
    const bool acks = (version >= 2 || alwaysAck) && !port.skipAcks;
    Progress progress("Sending", size);

    int retries = 0;
    for (size_t pos = 0; pos < size;) {
        size_t n = std::min(ChunkSize, size - pos);
        port.write(data + pos, n);
        port.drain();

        if (acks) {
            auto expect = [&](std::string_view a, std::string_view b) {
                std::string window;
                Deadline end(replyTimeoutMs);
                while (window != a && window != b) {
                    uint8_t c;
                    if (port.readByte(c, end.remainingMs())) {
                        window += static_cast<char>(c);
                        if (window.size() > 4) window.erase(0, 1);
                    } else if (end.expired()) {
                        throw TimeoutError(std::format(
                            "The PS1 stopped answering after {} of {} bytes, so some data was probably lost on the way.\n"
                            "Reset the PS1 before trying again.", pos, size));
                    }
                }
                return window;
            };

            // The per-chunk checksum is a plain sum, whatever the protocol version.
            uint32_t sum = 0;
            for (size_t i = 0; i < n; i++) sum += data[pos + i];

            expect("CHEK", "CHEK");
            port.write32(sum);
            if (expect("MORE", "ERR!") == "ERR!") {
                if (++retries > MaxRetries)
                    throw Error(std::format("The data keeps arriving damaged (gave up after {} retries). Check the cable, "
                                            "or try without /fast.", MaxRetries));
                warn("Chunk at {} arrived damaged, sending it again", pos);
                continue;
            }
        }
        pos += n;
        progress.update(pos);
    }
}

Bytes Protocol::receiveBlock(uint32_t size) {
    Bytes data;
    Progress progress("Receiving", size);
    uint8_t buf[ChunkSize];

    while (data.size() < size) {
        size_t toBoundary = ChunkSize - data.size() % ChunkSize;
        size_t n = port.read(buf, std::min<size_t>(toBoundary, size - data.size()), SilenceTimeoutMs);
        if (n == 0)
            throw TimeoutError(std::format("The PS1 stopped sending after {} of {} bytes.", data.size(), size));
        data.insert(data.end(), buf, buf + n);
        // It pauses here until we're ready for the next chunk.
        if (data.size() % ChunkSize == 0) port.write("MORE");
        progress.update(data.size());
    }

    uint32_t expected = read32(SilenceTimeoutMs);
    uint32_t sum = 0, djb = 5381;
    for (uint8_t b : data) {
        sum += b;
        djb = (djb * 33) ^ b;
    }
    if (expected != sum && expected != djb)
        throw Error(std::format("The data arrived damaged: the PS1's checksum is {:08X}, but it adds up to {:08X} (V2) "
                                "or {:08X} (V3).", expected, sum, djb));
    return data;
}

Bytes Protocol::readMemory(uint32_t addr, uint32_t size) {
    challenge("DUMP", "OKAY");
    port.write32(addr);
    port.write32(size);
    return receiveBlock(size);
}

void Protocol::writeMemory(uint32_t addr, const Bytes& data) {
    challenge("SBIN", "OKAY");
    port.write32(addr);
    port.write32(static_cast<uint32_t>(data.size()));
    port.write32(checksum(data.data(), data.size()));
    sendBlock(data.data(), data.size());
}
