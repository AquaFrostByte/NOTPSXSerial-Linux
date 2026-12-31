// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#include "log.h"

#include "common.h"

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace logging {

bool verbose = false;

static bool colourOn(int fd) {
    static const bool noColour = getenv("NO_COLOR") != nullptr;
    return !noColour && isatty(fd);
}

void write(Level level, std::string_view text) {
    FILE* out = level == Level::Info ? stdout : stderr;
    const char* colour = level == Level::Debug     ? "\033[32m"
                         : level == Level::Warning ? "\033[33m"
                         : level == Level::Error   ? "\033[31m"
                                                   : nullptr;
    if (colour && !colourOn(fileno(out))) colour = nullptr;

    // Keep the two streams in order when both end up on the same terminal.
    if (out == stderr) fflush(stdout);
    if (colour) fputs(colour, out);
    fwrite(text.data(), 1, text.size(), out);
    if (colour) fputs("\033[0m", out);
    fputc('\n', out);
    fflush(out);
}

void stream(const uint8_t* data, size_t size) {
    fwrite(data, 1, size, stdout);
    // e.g. `nops /m | head` finished reading
    if (fflush(stdout) != 0 || ferror(stdout)) throw Interrupted{};
}

}  // namespace logging

Progress::Progress(std::string verb, size_t total) : verb_(std::move(verb)), total_(total) {}

Progress::~Progress() {
    if (drawn_) {
        fputc('\n', stdout);
        fflush(stdout);
    }
}

void Progress::update(size_t done) {
    static const bool tty = isatty(STDOUT_FILENO);
    int percent = total_ ? static_cast<int>(done * 100 / total_) : 100;
    if (!tty || percent == lastPercent_) return;
    lastPercent_ = percent;
    drawn_ = true;
    printf("\r%s %zu of %zu bytes (%d%%)  ", verb_.c_str(), done, total_, percent);
    fflush(stdout);
}
