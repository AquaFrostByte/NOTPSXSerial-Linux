// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "port.h"

#include "log.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr int WriteTimeoutMs = 5000;
}

bool Port::fill(int timeoutMs) {
    pollfd p{fd_, POLLIN, 0};
    if (waitFds(&p, 1, timeoutMs) == 0) return false;

    uint8_t buf[4096];
    ssize_t n = ::read(fd_, buf, sizeof buf);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return false;
    if (n <= 0) throw Error("Lost the connection to " + name_ + ". Was it unplugged?");

    if (rxPos_ == rx_.size()) {
        rx_.clear();
        rxPos_ = 0;
    }
    rx_.insert(rx_.end(), buf, buf + n);
    return true;
}

size_t Port::read(uint8_t* dst, size_t max, int timeoutMs) {
    if (buffered() == 0 && !fill(timeoutMs)) return 0;
    size_t n = std::min(max, buffered());
    memcpy(dst, rx_.data() + rxPos_, n);
    rxPos_ += n;
    return n;
}

void Port::write(const void* data, size_t size) {
    auto p = static_cast<const uint8_t*>(data);
    while (size > 0) {
        ssize_t n = ::write(fd_, p, size);
        if (n > 0) {
            p += n;
            size -= static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR)
            throw Error("Couldn't write to " + name_ + ": " + strerror(errno));
        pollfd w{fd_, POLLOUT, 0};
        if (waitFds(&w, 1, WriteTimeoutMs) == 0)
            throw TimeoutError(name_ + " stopped accepting data.");
    }
}

void Port::write32(uint32_t value) {
    uint8_t b[4];
    put32(b, value);
    write(b, 4);
}

void Port::discardInput() {
    rx_.clear();
    rxPos_ = 0;
}

namespace {

class TcpPort : public Port {
public:
    TcpPort(const std::string& ip, uint16_t port) {
        name_ = ip + ":" + std::to_string(port);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) throw Error("Not a valid IP address: " + ip);

        fd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd_ < 0) throw Error(std::string("Couldn't create a socket: ") + strerror(errno));
        int err = 0;
        if (connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
            err = errno;
            if (err == EINPROGRESS) {
                pollfd p{fd_, POLLOUT, 0};
                err = ETIMEDOUT;
                socklen_t len = sizeof err;
                if (waitFds(&p, 1, 5000) > 0) getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);
            }
        }
        if (err) {
            close(fd_);
            throw Error("Couldn't connect to " + name_ + ": " + strerror(err));
        }
        int on = 1;
        setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        info("Connected to {}", name_);
    }

    ~TcpPort() override {
        // Closing with unread data would reset the connection, and the other
        // end could lose the last thing we sent. Let it finish first.
        shutdown(fd_, SHUT_WR);
        try {
            Deadline end(300);
            while (!end.expired() && fill(end.remainingMs())) discardInput();
        } catch (...) {
        }
        close(fd_);
    }
};

}  // namespace

std::unique_ptr<Port> openTcp(const std::string& ip, uint16_t port) {
    return std::make_unique<TcpPort>(ip, port);
}
