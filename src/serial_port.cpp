// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

// The serial device itself. This lives in its own file because termios2, the
// kernel interface for arbitrary baud rates, can't be mixed with <termios.h>.

#include "log.h"
#include "port.h"

#include <asm/ioctls.h>
#include <asm/termbits.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

// Two programs reading one serial port steal each other's bytes, which looks
// like a broken cable. Name the other program instead.
std::string findOtherUser(const std::string& device) {
    char* real = realpath(device.c_str(), nullptr);
    if (!real) return "";
    std::string target = real, found;
    free(real);

    DIR* proc = opendir("/proc");
    if (!proc) return "";
    while (dirent* p = readdir(proc)) {
        int pid = atoi(p->d_name);
        if (pid <= 0 || pid == getpid()) continue;
        std::string base = "/proc/" + std::to_string(pid);
        DIR* fds = opendir((base + "/fd").c_str());
        if (!fds) continue;
        while (dirent* f = readdir(fds)) {
            char link[256];
            ssize_t n = readlink((base + "/fd/" + f->d_name).c_str(), link, sizeof link);
            if (n > 0 && target == std::string_view(link, static_cast<size_t>(n))) {
                std::string comm;
                std::getline(std::ifstream(base + "/comm"), comm);
                found = comm + " (pid " + std::to_string(pid) + ")";
                break;
            }
        }
        closedir(fds);
        if (!found.empty()) break;
    }
    closedir(proc);
    return found;
}

class SerialPort : public Port {
public:
    SerialPort(const std::string& device, uint32_t baud) {
        name_ = device;
        fd_ = open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            std::string msg = "Couldn't open " + device + ": " + strerror(errno);
            if (errno == EACCES)
                msg += "\nYour user needs to be in the group that owns it ('uucp' on Arch, 'dialout' on Debian/Ubuntu).";
            if (errno == ENOENT) msg += "\nIs the adapter plugged in? Try: ls /dev/ttyUSB* /dev/ttyACM*";
            throw Error(msg);
        }
        try {
            termios2 t{};
            if (ioctl(fd_, TCGETS2, &t) != 0) throw Error(device + " isn't a serial port.");
            std::string other = findOtherUser(device);
            if (!other.empty())
                throw Error(device + " is already in use by " + other +
                            ".\nClose that first, or check that this is the right port.");
            ioctl(fd_, TIOCEXCL);
            setBaud(baud);
        } catch (...) {
            closePort();
            throw;
        }
        // For SharkLink and Yaroze cables. Makes no difference to 3-wire ones.
        int lines = TIOCM_DTR | TIOCM_RTS;
        ioctl(fd_, TIOCMBIS, &lines);
    }

    ~SerialPort() override {
        drain();
        closePort();
    }

    bool isSerial() const override { return true; }

    void drain() override { ioctl(fd_, TCSBRK, 1); }

    void discardInput() override {
        Port::discardInput();
        ioctl(fd_, TCFLSH, TCIFLUSH);
    }

    // BOTHER lets us ask for any rate at all, not just the standard Bxxx ones.
    // (Mono can't, and quietly fell back to 38400 for /fast.)
    void setBaud(uint32_t baud) override {
        termios2 t{};
        if (ioctl(fd_, TCGETS2, &t) != 0) throw Error("Couldn't read the settings of " + name_ + ": " + strerror(errno));

        t.c_iflag = 0;
        t.c_oflag = 0;
        t.c_lflag = 0;
        t.c_cflag = CS8 | CREAD | CLOCAL | HUPCL | BOTHER | (BOTHER << IBSHIFT);
        t.c_ispeed = baud;
        t.c_ospeed = baud;
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;

        drain();
        if (ioctl(fd_, TCSETSW2, &t) != 0)
            throw Error(name_ + " doesn't support " + std::to_string(baud) + " baud: " + strerror(errno));

        // The call succeeds even if the driver picked something else, so check.
        termios2 got{};
        ioctl(fd_, TCGETS2, &got);
        double off = baud ? (static_cast<double>(got.c_ospeed) - baud) / baud : 1.0;
        if (off > 0.025 || off < -0.025)
            throw Error("Asked " + name_ + " for " + std::to_string(baud) + " baud but the driver chose " +
                        std::to_string(got.c_ospeed) + ".");
        discardInput();
        debug("{} set to {} baud", name_, got.c_ospeed);
    }

private:
    void closePort() {
        ioctl(fd_, TIOCNXCL);
        close(fd_);
    }
};

}  // namespace

std::unique_ptr<Port> openSerial(const std::string& device, uint32_t baud) {
    return std::make_unique<SerialPort>(device, baud);
}
