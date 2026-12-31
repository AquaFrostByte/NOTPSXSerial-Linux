// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Part of NOPS for Linux, a native port of NOTPSXSerial (NoPS)
// by JonathanDotCel: https://github.com/JonathanDotCel/NOTPSXSerial

#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace logging {

enum class Level { Debug, Info, Warning, Error };

extern bool verbose;

// Info goes to stdout, everything else to stderr.
void write(Level level, std::string_view text);

// Raw data from the PS1, passed through untouched.
void stream(const uint8_t* data, size_t size);

}  // namespace logging

template <class... A> void debug(std::format_string<A...> f, A&&... a) {
    if (logging::verbose) logging::write(logging::Level::Debug, std::format(f, std::forward<A>(a)...));
}
template <class... A> void info(std::format_string<A...> f, A&&... a) {
    logging::write(logging::Level::Info, std::format(f, std::forward<A>(a)...));
}
template <class... A> void warn(std::format_string<A...> f, A&&... a) {
    logging::write(logging::Level::Warning, std::format(f, std::forward<A>(a)...));
}
template <class... A> void error(std::format_string<A...> f, A&&... a) {
    logging::write(logging::Level::Error, std::format(f, std::forward<A>(a)...));
}

// "Sending 12 of 24 KB (50%)", redrawn in place. Silent if stdout isn't a terminal.
class Progress {
public:
    Progress(std::string verb, size_t total);
    ~Progress();
    void update(size_t done);

private:
    std::string verb_;
    size_t total_;
    int lastPercent_ = -1;
    bool drawn_ = false;
};
