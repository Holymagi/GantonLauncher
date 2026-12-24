// SPDX-License-Identifier: GPL-3.0-or-later
#include "net/sha256.hpp"

#include "util/fs.hpp"

#include <mbedtls/sha256.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace sha256 {

namespace {

std::string parentDir(const std::string& path) {
    size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return {};
    size_t dev = path.find(":/");
    if (dev != std::string::npos && slash <= dev + 1) return {};
    return path.substr(0, slash);
}

} // namespace

bool isValidHex64(const std::string& hex) {
    if (hex.size() != 64) return false;
    for (unsigned char c : hex) {
        if (!std::isxdigit(c)) return false;
    }
    return true;
}

std::string normalizeHex64(const std::string& hex) {
    if (!isValidHex64(hex)) return {};
    std::string out;
    out.reserve(64);
    for (unsigned char c : hex) {
        out += (char)std::tolower(c);
    }
    return out;
}

bool hashFile(const std::string& path, std::string& outHex64) {
    outHex64.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;

    // Heap-allocated chunk buffer to keep HorizonOS worker thread stack usage minimal.
    std::vector<uint8_t> buf(64 * 1024);
    uint8_t digest[32] = {};

    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);

    bool ok = (mbedtls_sha256_starts_ret(&ctx, 0) == 0);
    while (ok) {
        size_t n = fread(buf.data(), 1, buf.size(), f);
        if (n > 0) {
            if (mbedtls_sha256_update_ret(&ctx, buf.data(), n) != 0) {
                ok = false;
                break;
            }
        }
        if (n < buf.size()) {
            if (ferror(f)) ok = false;
            break;
        }
    }

    if (ok && mbedtls_sha256_finish_ret(&ctx, digest) != 0) {
        ok = false;
    }

    mbedtls_sha256_free(&ctx);
    fclose(f);

    if (!ok) return false;

    static const char kHex[] = "0123456789abcdef";
    outHex64.resize(64);
    for (size_t i = 0; i < 32; ++i) {
        outHex64[i * 2 + 0] = kHex[(digest[i] >> 4) & 0xF];
        outHex64[i * 2 + 1] = kHex[digest[i] & 0xF];
    }
    return true;
}

bool verifyFile(const std::string& path, const std::string& expectedHex64,
                std::string* actualHexOut) {
    std::string expected = normalizeHex64(expectedHex64);
    if (expected.empty()) return false;

    std::string actual;
    if (!hashFile(path, actual)) return false;
    if (actualHexOut) *actualHexOut = actual;
    return actual == expected;
}

void cleanupTemps(const std::vector<SwapItem>& items) {
    for (const SwapItem& it : items) {
        if (!it.tmpPath.empty()) remove(it.tmpPath.c_str());
    }
}

SwapErr commitVerifiedUnit(const std::vector<SwapItem>& items, int* failedIndex) {
    if (failedIndex) *failedIndex = -1;
    if (items.empty()) return SwapErr::Ok;

    // 1. Verify EVERY .tmp file's SHA-256 and ensure destination directories exist
    //    before touching any existing target file.
    for (size_t i = 0; i < items.size(); ++i) {
        if (!isValidHex64(items[i].expectedSha)) {
            if (failedIndex) *failedIndex = (int)i;
            cleanupTemps(items);
            return SwapErr::InvalidChecksum;
        }
        if (!fsx::isFile(items[i].tmpPath)) {
            if (failedIndex) *failedIndex = (int)i;
            cleanupTemps(items);
            return SwapErr::MissingTmp;
        }
        if (!verifyFile(items[i].tmpPath, items[i].expectedSha)) {
            if (failedIndex) *failedIndex = (int)i;
            cleanupTemps(items);
            return SwapErr::ChecksumMismatch;
        }
        std::string dir = parentDir(items[i].destPath);
        if (!dir.empty() && !fsx::mkdirs(dir)) {
            if (failedIndex) *failedIndex = (int)i;
            cleanupTemps(items);
            return SwapErr::MkdirFailed;
        }
    }

    // 2. Stage existing targets to <dest>.bak (avoids Switch fsdev rename EEXIST
    //    and enables clean rollback if a multi-file paired swap fails mid-way).
    std::vector<bool> hadDest(items.size(), false);
    for (size_t i = 0; i < items.size(); ++i) {
        std::string bak = items[i].destPath + ".bak";
        remove(bak.c_str());
        if (fsx::exists(items[i].destPath)) {
            if (rename(items[i].destPath.c_str(), bak.c_str()) != 0) {
                for (size_t k = 0; k < i; ++k) {
                    if (hadDest[k]) {
                        remove(items[k].destPath.c_str());
                        std::string kbak = items[k].destPath + ".bak";
                        rename(kbak.c_str(), items[k].destPath.c_str());
                    }
                }
                if (failedIndex) *failedIndex = (int)i;
                cleanupTemps(items);
                return SwapErr::BackupFailed;
            }
            hadDest[i] = true;
        }
    }

    // 3. Move verified <dest>.tmp -> <dest>.
    for (size_t i = 0; i < items.size(); ++i) {
        if (fsx::exists(items[i].destPath)) {
            remove(items[i].destPath.c_str());
        }
        if (rename(items[i].tmpPath.c_str(), items[i].destPath.c_str()) != 0) {
            for (size_t k = 0; k <= i; ++k) {
                remove(items[k].destPath.c_str());
            }
            for (size_t k = 0; k < items.size(); ++k) {
                if (hadDest[k]) {
                    std::string kbak = items[k].destPath + ".bak";
                    rename(kbak.c_str(), items[k].destPath.c_str());
                }
            }
            if (failedIndex) *failedIndex = (int)i;
            cleanupTemps(items);
            return SwapErr::RenameFailed;
        }
    }

    // 4. Commit complete: remove temporary .bak files.
    for (size_t i = 0; i < items.size(); ++i) {
        if (hadDest[i]) {
            std::string bak = items[i].destPath + ".bak";
            remove(bak.c_str());
        }
    }
    return SwapErr::Ok;
}

} // namespace sha256
