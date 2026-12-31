// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "protocol.h"

// PCDRV: lets a program on the PS1 open files on the PC. Paths are relative
// to the folder nops was started in.
class PcDrv {
public:
    explicit PcDrv(Protocol& p) : p_(p) {}
    ~PcDrv();
    PcDrv(const PcDrv&) = delete;
    PcDrv& operator=(const PcDrv&) = delete;

    // Call after reading the 0x00 'p' escape from the PS1.
    void handleRequest();

private:
    enum Mode : uint32_t { ReadOnly, WriteOnly, ReadWrite };
    struct File {
        std::string name;
        int fd;  // -1 once closed; handles aren't reused
        uint32_t mode;
    };

    void create();
    void open();
    void close();
    void read();
    void write();
    void seek();

    std::string readName();
    void openAndReply(const std::string& name, bool create, uint32_t mode);
    File* find(uint32_t handle);
    void reply(uint32_t value);
    void refuse(const std::string& why);

    Protocol& p_;
    std::vector<File> files_;  // handle = index + 1
};
