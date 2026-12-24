// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace sha256 {

struct SwapItem {
    std::string tmpPath;      // e.g. "sdmc:/switch/CarlNX/gta_sa.nro.tmp"
    std::string destPath;     // e.g. "sdmc:/switch/CarlNX/gta_sa.nro"
    std::string expectedSha;  // 64-char hex SHA-256 digest
};

enum class SwapErr {
    Ok = 0,
    InvalidChecksum,   // expectedSha is not 64 hex chars (e.g. placeholder)
    MissingTmp,        // tmpPath missing or unreadable
    ChecksumMismatch,  // computed SHA-256 != expectedSha
    MkdirFailed,       // parent directory could not be created
    BackupFailed,      // staging existing dest -> dest.bak failed
    RenameFailed,      // rename(tmp, dest) failed (rolled back from .bak)
};

// True iff `hex` is exactly 64 hexadecimal characters [0-9a-fA-F].
bool isValidHex64(const std::string& hex);

// Lowercase 64-char hex, or empty string if invalid.
std::string normalizeHex64(const std::string& hex);

// Stream-computes the lowercase 64-char hex SHA-256 of `path` using mbedtls_sha256.
bool hashFile(const std::string& path, std::string& outHex64);

// Verifies `path` against `expectedHex64` (case-insensitive, rejects non-64-hex).
bool verifyFile(const std::string& path, const std::string& expectedHex64,
                std::string* actualHexOut = nullptr);

// Deletes all `item.tmpPath` files (best-effort cleanup on cancel or error).
void cleanupTemps(const std::vector<SwapItem>& items);

// Verifies SHA-256 of EVERY item's `tmpPath` first; only when ALL pass, performs an
// EEXIST-safe transactional replacement on Switch `sdmc:/` (staging existing files to
// `<dest>.bak` with rollback on failure so paired artifacts like `gta_sa.nro` and
// `gta_sa.elf.symbols.txt` are never left mismatched). Deletes `.tmp` files on error.
SwapErr commitVerifiedUnit(const std::vector<SwapItem>& items, int* failedIndex = nullptr);

} // namespace sha256
