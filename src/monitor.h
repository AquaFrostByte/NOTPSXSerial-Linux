// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include "gdb.h"
#include "pcdrv.h"

// Shows what the PS1 prints, sends what you type, serves PCDRV requests and
// notices when the PS1 halts. Optionally with a TCP client attached: either
// a plain bridge to the serial port, or GDB.
class Monitor {
public:
    explicit Monitor(Protocol& p) : p_(p), pcdrv_(p) {}
    ~Monitor();
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;

    void listen(const std::string& ip, uint16_t port);
    void enableGdb(bool manifest);

    // Runs until Ctrl+C.
    void run();

private:
    void handleSerial();
    void bridgeSerial();
    void handleKeys();
    void acceptClient();
    void handleClient();
    void dropClient(const char* why);
    void sendToClient(const void* data, size_t size);
    void onHalt();

    Protocol& p_;
    PcDrv pcdrv_;
    std::unique_ptr<GdbServer> gdb_;
    Cpu cpu_;
    int listenFd_ = -1;
    int clientFd_ = -1;
    bool keys_ = true;
    bool escaped_ = false;
    std::string window_;
};
