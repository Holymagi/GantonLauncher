// SPDX-License-Identifier: GPL-3.0-or-later
#include "util/log.hpp"

#include "util/fs.hpp"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <sys/stat.h>

namespace applog {

namespace {
constexpr long kMaxBytes = 128 * 1024;
std::mutex mutex;
} // namespace

void start() {
    fsx::mkdirs("sdmc:/switch/GantonLauncher");
    struct stat st;
    if (stat(kPath, &st) == 0 && st.st_size > kMaxBytes) fsx::safeRename(kPath, kPrevPath);
    line("---- GantonLauncher v" GL_VERSION_STR " started ----");
}

void line(const char* fmt, ...) {
    char msg[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char when[24] = "";
    const time_t now = time(nullptr);
    struct tm t;
    if (localtime_r(&now, &t)) std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &t);

    std::lock_guard<std::mutex> lock(mutex);
    FILE* f = fopen(kPath, "a");
    if (!f) return;
    std::fprintf(f, "%s  %s\n", when, msg);
    fflush(f);
    fclose(f);
}

} // namespace applog
