// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "common.h"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
volatile sig_atomic_t g_stop = 0;
sigset_t g_waitMask;

void onSignal(int) { g_stop = 1; }
}  // namespace

void installSignalHandlers() {
    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigset_t block;
    sigemptyset(&block);
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) {
        sigaction(sig, &sa, nullptr);
        sigaddset(&block, sig);
    }
    sigprocmask(SIG_BLOCK, &block, &g_waitMask);
    // Closed sockets and pipes are reported by write() instead.
    signal(SIGPIPE, SIG_IGN);
}

int waitFds(pollfd* fds, nfds_t count, int timeoutMs) {
    timespec ts{timeoutMs / 1000, (timeoutMs % 1000) * 1000000L};
    int ready = ppoll(fds, count, timeoutMs < 0 ? nullptr : &ts, &g_waitMask);
    if (g_stop) throw Interrupted{};
    if (ready < 0) {
        if (errno == EINTR) return 0;
        throw Error(std::string("poll failed: ") + strerror(errno));
    }
    return ready;
}

void sleepMs(int ms) {
    Deadline end(ms);
    while (!end.expired()) waitFds(nullptr, 0, end.remainingMs() + 1);
}

Bytes readFile(const std::string& path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) throw Error("Couldn't open '" + path + "': " + strerror(errno));
    Bytes data;
    uint8_t buf[65536];
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) data.insert(data.end(), buf, buf + n);
    int err = errno;
    close(fd);
    if (n < 0) throw Error("Couldn't read '" + path + "': " + strerror(err));
    return data;
}

void writeFile(const std::string& path, const Bytes& data) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) throw Error("Couldn't create '" + path + "': " + strerror(errno));
    size_t done = 0;
    while (done < data.size()) {
        ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n < 0) {
            int err = errno;
            close(fd);
            throw Error("Couldn't write '" + path + "': " + strerror(err));
        }
        done += static_cast<size_t>(n);
    }
    if (close(fd) != 0) throw Error("Couldn't write '" + path + "': " + strerror(errno));
}

bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}
