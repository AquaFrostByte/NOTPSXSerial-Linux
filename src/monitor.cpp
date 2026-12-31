// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "monitor.h"

#include "log.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

namespace {

// Get key presses one at a time and unechoed, and put everything back after.
class RawKeyboard {
public:
    RawKeyboard() {
        if (tcgetattr(STDIN_FILENO, &saved_) != 0) return;
        termios raw = saved_;
        raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        active_ = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
    }
    ~RawKeyboard() {
        if (active_) tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
    }
    RawKeyboard(const RawKeyboard&) = delete;
    RawKeyboard& operator=(const RawKeyboard&) = delete;

private:
    termios saved_{};
    bool active_ = false;
};

// Reading the terminal from the background (nops /m &) would get us stopped.
bool inBackground() {
    pid_t foreground = tcgetpgrp(STDIN_FILENO);
    return foreground != -1 && foreground != getpgrp();
}

}  // namespace

Monitor::~Monitor() {
    if (clientFd_ >= 0) close(clientFd_);
    if (listenFd_ >= 0) close(listenFd_);
}

void Monitor::listen(const std::string& ip, uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);

    listenFd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    int on = 1;
    setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (listenFd_ < 0 || bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 ||
        ::listen(listenFd_, 1) != 0)
        throw Error(std::format("Couldn't listen on {}:{}: {}", ip, port, strerror(errno)));
    info("Waiting for connections on {}:{}", ip, port);
}

void Monitor::enableGdb(bool manifest) {
    gdb_ = std::make_unique<GdbServer>(p_, manifest);
    gdb_->send = [this](std::string_view s) { sendToClient(s.data(), s.size()); };
    keys_ = false;
}

void Monitor::run() {
    if (gdb_)
        info("GDB server running. Ctrl+C to quit.\n");
    else
        info("Monitor running: what the PS1 prints appears below, what you type is sent to it.\nCtrl+C to quit.\n");

    if (inBackground()) keys_ = false;
    std::unique_ptr<RawKeyboard> keyboard;
    if (keys_) keyboard = std::make_unique<RawKeyboard>();

    while (true) {
        // poll() skips negative descriptors, so unused ones can stay in here.
        pollfd fds[] = {
            {p_.port.fd(), POLLIN, 0},
            {keys_ ? STDIN_FILENO : -1, POLLIN, 0},
            {clientFd_, POLLIN, 0},
            {clientFd_ < 0 ? listenFd_ : -1, POLLIN, 0},
        };
        waitFds(fds, 4, p_.port.buffered() ? 0 : -1);

        if (fds[0].revents) p_.port.fill(0);
        if (p_.port.buffered()) handleSerial();
        if (fds[1].revents) handleKeys();
        if (fds[2].revents && clientFd_ >= 0) handleClient();
        if (fds[3].revents) acceptClient();
    }
}

void Monitor::handleSerial() {
    // A bridge client gets everything untouched. It may be another nops
    // that handles PCDRV and halts itself, or that's in the middle of a dump.
    if (!gdb_ && clientFd_ >= 0) return bridgeSerial();

    Bytes text;
    auto show = [&] {
        if (!text.empty()) logging::stream(text.data(), text.size());
        text.clear();
    };

    uint8_t b;
    while (p_.port.buffered() && p_.port.readByte(b, 0)) {
        // 0x00 introduces a request; a literal zero is sent twice.
        if (escaped_) {
            escaped_ = false;
            if (b == 0) text.push_back(0);
            if (b == 'p') {
                show();
                try {
                    pcdrv_.handleRequest();
                } catch (const TimeoutError& e) {
                    warn("PCDRV request abandoned: {}", e.what());
                }
            }
            continue;
        }
        if (b == 0) {
            escaped_ = true;
            continue;
        }
        text.push_back(b);
        window_ += static_cast<char>(b);
        if (window_.size() > 4) window_.erase(0, 1);
        if (window_ == "HLTD") {
            window_.clear();
            show();
            onHalt();
        }
    }
    show();
}

void Monitor::bridgeSerial() {
    uint8_t buf[4096];
    size_t n = p_.port.read(buf, sizeof buf, 0);
    sendToClient(buf, n);
    // It may be binary, which the terminal wouldn't enjoy.
    for (size_t i = 0; i < n; i++)
        if ((buf[i] < 0x20 && buf[i] != '\n' && buf[i] != '\r' && buf[i] != '\t') || buf[i] >= 0x7f) buf[i] = '.';
    logging::stream(buf, n);
}

void Monitor::onHalt() {
    if (gdb_) {
        try {
            gdb_->onHalt();
        } catch (const Error& e) {
            warn("The PS1 halted, but its state couldn't be read: {}", e.what());
        }
        return;
    }
    info("");
    warn("The PS1 has halted (crash, breakpoint or hook). nops /cont tries to continue.");
    try {
        cpu_.fetch(p_);
        cpu_.print();
    } catch (const Error& e) {
        warn("Couldn't read its registers: {}", e.what());
    }
}

void Monitor::handleKeys() {
    uint8_t buf[256];
    ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
    if (n <= 0) {
        keys_ = false;  // end of a pipe, or no terminal: just keep listening
        return;
    }
    p_.port.write(buf, static_cast<size_t>(n));
    logging::stream(buf, static_cast<size_t>(n));
}

void Monitor::acceptClient() {
    sockaddr_in from{};
    socklen_t len = sizeof from;
    int fd = accept4(listenFd_, reinterpret_cast<sockaddr*>(&from), &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    char ip[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
    info("{} connected from {}", gdb_ ? "GDB" : "Client", ip);
    clientFd_ = fd;
    if (gdb_) gdb_->clientConnected();
}

void Monitor::dropClient(const char* why) {
    if (clientFd_ < 0) return;
    close(clientFd_);
    clientFd_ = -1;
    if (gdb_) gdb_->clientGone();
    info("\n{}, waiting for the next connection.", why);
}

void Monitor::handleClient() {
    uint8_t buf[4096];
    ssize_t n = recv(clientFd_, buf, sizeof buf, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) return dropClient("Client disconnected");
    if (gdb_)
        gdb_->receive(buf, static_cast<size_t>(n));
    else
        p_.port.write(buf, static_cast<size_t>(n));
}

void Monitor::sendToClient(const void* data, size_t size) {
    auto p = static_cast<const uint8_t*>(data);
    while (size > 0 && clientFd_ >= 0) {
        ssize_t n = ::send(clientFd_, p, size, MSG_NOSIGNAL);
        if (n > 0) {
            p += n;
            size -= static_cast<size_t>(n);
            continue;
        }
        pollfd w{clientFd_, POLLOUT, 0};
        if (n < 0 && errno == EAGAIN && waitFds(&w, 1, 5000) > 0) continue;
        dropClient("Lost the client");
    }
}
