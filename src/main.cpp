// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "args.h"
#include "commands.h"
#include "log.h"
#include "monitor.h"

namespace {

void switchSpeed(Port& port, uint32_t baud) {
    port.setBaud(baud);
    info("PC speed: {} baud", baud);
}

// Unirom 8.0.M+: tell it a number instead of FAST or SLOW.
void negotiateBaud(Protocol& p, uint32_t baud) {
    try {
        p.challenge("BAUD", "BPLS");
    } catch (const TimeoutError& e) {
        throw Error(std::string(e.what()) + "\n/psxbaud needs Unirom 8.0.M or newer.");
    }
    // It reads the number in a loop, so repeat it until there's an answer.
    std::string window;
    Deadline end(p.replyTimeoutMs);
    while (!end.expired()) {
        p.port.write32(baud);
        Deadline next(50);
        uint8_t b;
        while (p.port.readByte(b, next.remainingMs())) {
            window += static_cast<char>(b);
            if (window.size() > 4) window.erase(0, 1);
            if (window == "BACP") {
                info("The PS1 is switching to {} baud", baud);
                sleepMs(100);
                return;
            }
            if (window == "NOPE") throw Error(std::format("The PS1 refused to switch to {} baud.", baud));
        }
    }
    throw TimeoutError(std::format("The PS1 never confirmed the switch to {} baud.", baud));
}

std::unique_ptr<Port> connect(const Options& o) {
    if (o.tcpPort) {
        if (o.speed || o.psxBaud || o.pcBaud || o.pcPreBaud)
            warn("Speed options are ignored over TCP: set them where the serial port is.");
        return openTcp(o.device, o.tcpPort);
    }
    if (o.ftdi) {
        auto port = openSerial(o.device, FtdiBaud);
        port->skipAcks = true;
        return port;
    }
    if (o.psxBaud || o.pcBaud || o.pcPreBaud) {
        auto port = openSerial(o.device, o.pcPreBaud ? o.pcPreBaud : SpeedSlow.pcBaud);
        if (o.psxBaud) {
            Protocol p(*port);
            negotiateBaud(p, o.psxBaud);
        }
        // Follow the PS1 unless told otherwise.
        uint32_t after = o.pcBaud ? o.pcBaud : o.psxBaud;
        if (after) switchSpeed(*port, after);
        return port;
    }

    // Always say which speed we want, starting at 115200. If the PS1 is
    // already in fast mode this is noise to it, and we meet it there anyway.
    Speed speed = o.speed.value_or(SpeedSlow);
    auto port = openSerial(o.device, SpeedSlow.pcBaud);
    port->write(speed.fourCC);
    port->drain();
    sleepMs(100);
    switchSpeed(*port, speed.pcBaud);
    return port;
}

void forceCartType(Protocol& p, Cmd c) {
    try {
        p.challenge(cmdInfo(c).challenge, cmdInfo(c).reply, 500);
    } catch (const TimeoutError& e) {
        throw Error(std::string(e.what()) + "\n/flat and /gaps need Unirom 8.0.K or newer.");
    }
    info("{} set", cmdInfo(c).name);
}

int run(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty() || args[0] == "-h" || args[0] == "--help" || args[0] == "/help") {
        printBanner();
        printUsage();
        return 0;
    }

    Options o = parseArgs(args);
    printBanner();
    if (o.deviceFromCache) info("Using {} from comport.txt", o.device + (o.tcpPort ? ":" + std::to_string(o.tcpPort) : ""));

    std::unique_ptr<Port> port = connect(o);
    Protocol p(*port);
    if (o.flat) forceCartType(p, Cmd::Flat);
    if (o.gaps) forceCartType(p, Cmd::Gaps);

    if (o.command == Cmd::Bridge || o.command == Cmd::Gdb) {
        Monitor m(p);
        if (o.command == Cmd::Gdb) {
            p.challenge("DEBG", "OKAY");
            m.enableGdb(o.gdbManifest);
        }
        m.listen(o.listenIp, o.listenPort);
        m.run();
    }

    if (o.command != Cmd::None) {
        try {
            runCommand(p, o);
        } catch (const TimeoutError& e) {
            if (!o.speed || std::string_view(o.speed->fourCC) != "MEDI") throw;
            throw Error(std::string(e.what()) + "\nNote that /medi needs Unirom 8.0.M or newer.");
        }
    }

    // For uploads in fast mode, when the program itself runs at 115200.
    if (o.returnToSlow && port->isSerial()) switchSpeed(*port, SpeedSlow.pcBaud);

    if (o.monitor) Monitor(p).run();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    installSignalHandlers();
    try {
        return run(argc, argv);
    } catch (const Interrupted&) {
        return 130;
    } catch (const std::exception& e) {
        error("\nERROR: {}", e.what());
        return 1;
    }
}
