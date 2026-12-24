// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace fsx {

bool exists(const std::string& path);
bool isDir(const std::string& path);
bool isFile(const std::string& path);

// Number of regular files directly inside `dir`, or -1 if `dir` is missing.
int countFiles(const std::string& dir);

// mkdir -p (each component, EEXIST ignored).
bool mkdirs(const std::string& path);

// Read up to the last `maxBytes` of a text file and return at most `maxLines` lines.
std::vector<std::string> tailLines(const std::string& path, size_t maxBytes, size_t maxLines);

// Read whole (small) file; returns false if missing / too large.
bool readAll(const std::string& path, std::string& out, size_t maxBytes = 64 * 1024);

// Switch-safe replace: write <path>.tmp -> remove(path) -> rename(tmp, path).
// (fsdev rename() fails with EEXIST if the destination exists.)
bool atomicWrite(const std::string& path, const std::string& data);

} // namespace fsx
