// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "pcdrv.h"

#include "log.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <strings.h>
#include <unistd.h>

namespace {
// More than this can't fit in a PS1 (or a dev unit), so it's a garbled request.
constexpr uint32_t MaxTransfer = 8 * 1024 * 1024;
}  // namespace

PcDrv::~PcDrv() {
    for (File& f : files_)
        if (f.fd >= 0) ::close(f.fd);
}

void PcDrv::handleRequest() {
    uint32_t function = p_.read32();
    if (function < 0x101 || function > 0x107) {
        warn("PCDRV: unknown function 0x{:X}", function);
        return;
    }
    p_.port.write("OKAY");
    switch (function) {
        case 0x101: {
            uint8_t zero = 0;
            p_.port.write(&zero, 1);
            info("PCDRV: init");
            break;
        }
        case 0x102: create(); break;
        case 0x103: open(); break;
        case 0x104: close(); break;
        case 0x105: read(); break;
        case 0x106: write(); break;
        case 0x107: seek(); break;
    }
}

void PcDrv::reply(uint32_t value) {
    p_.port.write("OKAY");
    p_.port.write32(value);
}

void PcDrv::refuse(const std::string& why) {
    warn("PCDRV: {}", why);
    p_.port.write("NOPE");
}

PcDrv::File* PcDrv::find(uint32_t handle) {
    if (handle == 0 || handle > files_.size() || files_[handle - 1].fd < 0) return nullptr;
    return &files_[handle - 1];
}

std::string PcDrv::readName() {
    std::string name;
    uint8_t c;
    while (true) {
        if (!p_.port.readByte(c, 2000)) throw TimeoutError("The PS1 stopped in the middle of a file name.");
        if (c == 0) return name;
        name += static_cast<char>(c);
        if (name.size() > 4096) throw Error("The PS1 sent an endless file name.");
    }
}

void PcDrv::create() {
    std::string name = readName();
    uint32_t attributes = p_.read32();
    info("PCDRV: create {}", name);
    if (attributes & 16) return refuse("can't create directories");
    openAndReply(name, true, ReadWrite);
}

void PcDrv::open() {
    std::string name = readName();
    uint32_t mode = p_.read32();
    info("PCDRV: open {}", name);
    openAndReply(name, false, mode);
}

void PcDrv::openAndReply(const std::string& name, bool createIt, uint32_t mode) {
    if (name.empty() || name.size() > 255) return refuse("bad file name");

    // Opening a file twice gives the same handle.
    for (size_t i = 0; i < files_.size(); i++) {
        if (files_[i].fd >= 0 && strcasecmp(files_[i].name.c_str(), name.c_str()) == 0) {
            if (!createIt) files_[i].mode = mode;
            return reply(static_cast<uint32_t>(i + 1));
        }
    }

    // PS1 programs often use DOS paths.
    std::string path = name;
    if (!fileExists(path)) std::replace(path.begin(), path.end(), '\\', '/');

    // Like the original, creating a file that exists keeps its contents.
    int flags = O_CLOEXEC | O_RDWR | (createIt ? O_CREAT : 0);
    int fd = ::open(path.c_str(), flags, 0666);
    if (fd < 0 && errno == EACCES && mode == ReadOnly) fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return refuse("couldn't open " + path + ": " + strerror(errno));

    files_.push_back({name, fd, mode});
    reply(static_cast<uint32_t>(files_.size()));
}

// The remaining calls share one format: three numbers, not all of them used.

void PcDrv::close() {
    uint32_t handle = p_.read32();
    p_.read32();
    p_.read32();
    File* f = find(handle);
    info("PCDRV: close {}", f ? f->name : "(nothing open)");
    if (f) {
        ::close(f->fd);
        f->fd = -1;
    }
    reply(f ? handle : 0);
}

void PcDrv::read() {
    uint32_t handle = p_.read32();
    uint32_t size = p_.read32();
    uint32_t addr = p_.read32();
    File* f = find(handle);
    if (!f) return refuse(std::format("read from unknown handle {}", handle));
    if (size > MaxTransfer) return refuse(std::format("read of {} bytes from {}", size, f->name));
    info("PCDRV: read {} bytes from {} to {:08X}", size, f->name, addr);

    // The PS1 always gets as much as it asked for, with zeros past the end.
    Bytes data(size);
    size_t got = 0;
    while (got < size) {
        ssize_t n = ::read(f->fd, &data[got], size - got);
        if (n < 0) return refuse("couldn't read " + f->name + ": " + strerror(errno));
        if (n == 0) break;
        got += static_cast<size_t>(n);
    }
    if (got < size) debug("Only {} bytes were left in the file", got);

    reply(size);
    p_.port.write32(p_.checksum(data.data(), size));
    p_.sendBlock(data.data(), size, true);
}

void PcDrv::write() {
    uint32_t handle = p_.read32();
    uint32_t size = p_.read32();
    uint32_t addr = p_.read32();
    File* f = find(handle);
    if (!f) return refuse(std::format("write to unknown handle {}", handle));
    if (f->mode == ReadOnly) return refuse(f->name + " was opened read-only");
    if (size > MaxTransfer) return refuse(std::format("write of {} bytes to {}", size, f->name));
    info("PCDRV: write {} bytes from {:08X} to {}", size, addr, f->name);

    p_.port.write("OKAY");
    Bytes data;
    try {
        data = p_.receiveBlock(size);
    } catch (const Error& e) {
        return refuse(e.what());
    }
    for (size_t done = 0; done < size;) {
        ssize_t n = ::write(f->fd, &data[done], size - done);
        if (n < 0) return refuse("couldn't write " + f->name + ": " + strerror(errno));
        done += static_cast<size_t>(n);
    }
    reply(size);
}

void PcDrv::seek() {
    uint32_t handle = p_.read32();
    int32_t offset = static_cast<int32_t>(p_.read32());
    uint32_t origin = p_.read32();
    File* f = find(handle);
    if (!f) return refuse(std::format("seek in unknown handle {}", handle));
    if (origin > 2) return refuse("bad seek origin");
    info("PCDRV: seek to {} in {} (from {})", offset, f->name, origin == 0 ? "start" : origin == 1 ? "current" : "end");

    off_t pos = lseek(f->fd, offset, static_cast<int>(origin));  // 0, 1, 2 mean the same on both sides
    if (pos < 0) return refuse("couldn't seek in " + f->name + ": " + strerror(errno));
    reply(static_cast<uint32_t>(pos));
}
