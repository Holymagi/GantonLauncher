// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Small crash-proof step log on the SD card. Every line is written, flushed and closed before the
// call returns, so after a crash the last line shows how far the launcher got.
// Never pass API keys or image URLs to it.
namespace applog {

inline constexpr const char* kPath     = "sdmc:/switch/GantonLauncher/launcher.log";
inline constexpr const char* kPrevPath = "sdmc:/switch/GantonLauncher/launcher.prev.log";

// Call once at start-up. A log over 128 KB becomes launcher.prev.log, so at most two are kept.
void start();

// Safe from any thread. A missing or full SD card is ignored.
void line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

} // namespace applog
