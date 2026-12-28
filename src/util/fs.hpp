// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fsx {

bool exists(const std::string& path);
bool isDir(const std::string& path);
bool isFile(const std::string& path);

// Last modification as a POSIX time, or 0 when unknown. Also works on emulators that report the time
// without marking it as valid, for which stat() returns 0.
int64_t modifiedTime(const std::string& path);

// Number of regular files directly inside `dir`, or -1 if `dir` is missing.
int countFiles(const std::string& dir);

// Bounded recursive byte size of `dir` (caps traversal depth/entries so UI never stalls).
int64_t dirSizeBounded(const std::string& dir, int maxDepth = 3, int maxEntries = 2500);

// mkdir -p (each component, EEXIST ignored).
bool mkdirs(const std::string& path);

// Read up to the last `maxBytes` of a text file and return at most `maxLines` lines.
std::vector<std::string> tailLines(const std::string& path, size_t maxBytes, size_t maxLines);

// Read whole (small) file; returns false if missing / too large.
bool readAll(const std::string& path, std::string& out, size_t maxBytes = 64 * 1024);

// Switch-safe replace: write <path>.tmp -> remove(path) -> rename(tmp, path).
// (fsdev rename() fails with EEXIST if the destination exists.)
bool atomicWrite(const std::string& path, const std::string& data);

// Writes a new file and checks every step; a partly written file is removed again.
bool writeFile(const std::string& path, const void* data, size_t size);

// Switch-safe rename: ALWAYS calls remove(dst) before rename(src, dst) to prevent EEXIST on sdmc:/.
bool safeRename(const std::string& src, const std::string& dst);

// Switch-safe file copy via <dst>.tmp -> remove(dst) -> rename(tmp, dst).
bool copyFileAtomic(const std::string& src, const std::string& dst);

// Deletes non-essential `.tmp` / cache files directly inside `dir`; returns count removed.
int cleanDirFiles(const std::string& dir);

} // namespace fsx
