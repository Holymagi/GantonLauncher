// SPDX-License-Identifier: GPL-3.0-or-later
#include "util/fs.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <switch.h>
#include <sys/stat.h>

namespace fsx {

bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool isDir(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isFile(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

int64_t modifiedTime(const std::string& path) {
    constexpr int64_t kPlausible = 1262304000; // 2010-01-01; anything older is an unset clock
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0;
    if ((int64_t)st.st_mtime >= kPlausible) return (int64_t)st.st_mtime;

    // yuzu and its descendants (Eden, Citron...) fill in {created, accessed, modified} but leave the
    // "valid" flag at 0, so libnx drops the values. The console's own order is {created, modified,
    // accessed}: with the flag missing, the time we want is in the field libnx calls `accessed`.
    FsFileSystem* fs = nullptr;
    char inner[FS_MAX_PATH];
    if (fsdevTranslatePath(path.c_str(), &fs, inner) == -1 || !fs) return 0;
    FsTimeStampRaw ts{};
    if (R_FAILED(fsFsGetFileTimeStampRaw(fs, inner, &ts)) || ts.is_valid) return 0;
    return (int64_t)ts.accessed >= kPlausible ? (int64_t)ts.accessed : 0;
}

int countFiles(const std::string& dir) {
    DIR* d = opendir(dir.c_str());
    if (!d) return -1;
    int n = 0;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        if (isFile(dir + "/" + e->d_name)) ++n;
    }
    closedir(d);
    return n;
}

namespace {

void accumDirSize(const std::string& dir, int depth, int maxDepth, int& budget, int64_t& total) {
    if (depth > maxDepth || budget <= 0) return;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (budget > 0) {
        struct dirent* e = readdir(d);
        if (!e) break;
        if (e->d_name[0] == '.' &&
            (e->d_name[1] == '\0' || (e->d_name[1] == '.' && e->d_name[2] == '\0'))) {
            continue;
        }
        --budget;
        std::string full = dir + "/" + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;
        if (S_ISREG(st.st_mode)) {
            total += (int64_t)st.st_size;
        } else if (S_ISDIR(st.st_mode) && depth < maxDepth) {
            accumDirSize(full, depth + 1, maxDepth, budget, total);
        }
    }
    closedir(d);
}

} // namespace

int64_t dirSizeBounded(const std::string& dir, int maxDepth, int maxEntries) {
    int64_t total = 0;
    int budget = maxEntries;
    accumDirSize(dir, 0, maxDepth, budget, total);
    return total;
}

bool mkdirs(const std::string& path) {
    size_t start = path.find(":/");
    start = (start == std::string::npos) ? 1 : start + 2;
    for (size_t i = start; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            std::string part = path.substr(0, i);
            if (part.empty() || part.back() == ':') continue;
            if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST) {
                if (!isDir(part)) return false;
            }
        }
    }
    return isDir(path);
}

std::vector<std::string> tailLines(const std::string& path, size_t maxBytes, size_t maxLines) {
    std::vector<std::string> lines;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return lines;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long start = size > (long)maxBytes ? size - (long)maxBytes : 0;
    fseek(f, start, SEEK_SET);

    std::string buf;
    buf.resize((size_t)(size - start));
    size_t got = buf.empty() ? 0 : fread(&buf[0], 1, buf.size(), f);
    fclose(f);
    buf.resize(got);

    size_t pos = 0;
    if (start > 0) {
        size_t nl = buf.find('\n');
        pos = (nl == std::string::npos) ? buf.size() : nl + 1;
    }

    while (pos < buf.size()) {
        size_t nl = buf.find('\n', pos);
        if (nl == std::string::npos) nl = buf.size();
        std::string line = buf.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        for (char& c : line) {
            if (c == '\t') c = ' ';
            else if ((unsigned char)c < 0x20) c = '?';
        }
        lines.push_back(std::move(line));
        pos = nl + 1;
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    if (lines.size() > maxLines) lines.erase(lines.begin(), lines.end() - (long)maxLines);
    return lines;
}

bool readAll(const std::string& path, std::string& out, size_t maxBytes) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0 || (size_t)size > maxBytes) {
        fclose(f);
        return false;
    }
    out.resize((size_t)size);
    size_t got = size ? fread(&out[0], 1, (size_t)size, f) : 0;
    fclose(f);
    out.resize(got);
    return true;
}

bool writeFile(const std::string& path, const void* data, size_t size) {
    remove(path.c_str());
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, size, f) == size;
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if (!ok) remove(path.c_str());
    return ok;
}

bool atomicWrite(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".tmp";
    if (!writeFile(tmp, data.data(), data.size())) return false;

    // fsdev: rename() fails with EEXIST if destination exists -> remove first.
    if (remove(path.c_str()) != 0 && errno != ENOENT && exists(path)) {
        remove(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        remove(tmp.c_str());
        return false;
    }
    return true;
}

bool safeRename(const std::string& src, const std::string& dst) {
    if (src == dst) return true;
    if (!exists(src)) return false;
    // Mandatory HorizonOS fsdev guardrail: remove(dst) before rename(src, dst).
    if (exists(dst)) {
        if (remove(dst.c_str()) != 0 && exists(dst)) return false;
    }
    return rename(src.c_str(), dst.c_str()) == 0;
}

bool copyFileAtomic(const std::string& src, const std::string& dst) {
    FILE* in = fopen(src.c_str(), "rb");
    if (!in) return false;

    const std::string tmp = dst + ".tmp";
    remove(tmp.c_str());
    FILE* out = fopen(tmp.c_str(), "wb");
    if (!out) {
        fclose(in);
        return false;
    }

    char buf[16384];
    bool ok = true;
    while (true) {
        size_t got = fread(buf, 1, sizeof(buf), in);
        if (got > 0) {
            if (fwrite(buf, 1, got, out) != got) {
                ok = false;
                break;
            }
        }
        if (got < sizeof(buf)) {
            if (ferror(in)) ok = false;
            break;
        }
    }
    ok = (fflush(out) == 0) && ok;
    ok = (fclose(out) == 0) && ok;
    fclose(in);

    if (!ok) {
        remove(tmp.c_str());
        return false;
    }
    return safeRename(tmp, dst);
}

int cleanDirFiles(const std::string& dir) {
    DIR* d = opendir(dir.c_str());
    if (!d) return 0;
    std::vector<std::string> targets;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string full = dir + "/" + e->d_name;
        if (isFile(full)) targets.push_back(std::move(full));
    }
    closedir(d);

    int removed = 0;
    for (const std::string& p : targets) {
        if (remove(p.c_str()) == 0) ++removed;
    }
    return removed;
}

} // namespace fsx
