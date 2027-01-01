// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cctype>
#include <string>

// Seconds since the game started, from the time stamp at the start of a session log line:
// CarlNX writes "[mm:ss.mmm]", LibertyNX "[ sssss.mmm]". Returns -1 if there is no such stamp.
inline int logStampSec(const std::string& line) {
    if (line.empty() || line[0] != '[') return -1;
    size_t i = 1;
    auto number = [&]() -> long {
        if (i >= line.size() || !std::isdigit((unsigned char)line[i])) return -1;
        long v = 0;
        for (int n = 0; n < 7 && i < line.size() && std::isdigit((unsigned char)line[i]); ++n, ++i)
            v = v * 10 + (line[i] - '0');
        return v;
    };

    while (i < line.size() && line[i] == ' ') ++i;
    long total = number();
    if (total < 0 || i >= line.size()) return -1;
    if (line[i] == ':') {
        ++i;
        const long secs = number();
        if (secs < 0 || secs >= 60) return -1;
        total = total * 60 + secs;
    }
    if (i >= line.size() || line[i] != '.') return -1;
    ++i;
    const size_t fraction = i;
    if (number() < 0 || i - fraction != 3 || i >= line.size() || line[i] != ']') return -1;
    return (int)total;
}
