// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/games.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

enum class UpdatePhase {
    Idle = 0,
    CheckingManifest,
    Ready,
    Downloading,
    Verifying,
    Applying,
    Completed,
    Cancelled,
    Error,
};

enum class UpdateErr {
    None = 0,
    WifiOffline,       // nifm pre-flight: Wi-Fi disconnected / Airplane Mode
    IsolirOrSsl,       // ISP captive portal / isolir redirect / HTML response / SSL or clock mismatch
    DnsError,          // CURLE_COULDNT_RESOLVE_HOST (DNS error or blocked)
    Timeout,           // CURLE_OPERATION_TIMEDOUT / CURLE_COULDNT_CONNECT / CURLE_RECV_ERROR
    GithubHttp,        // Actual HTTP 4xx/5xx returned from genuine GitHub host
    PolicyBlocked,     // non-GitHub Holymagi URL or disallowed BYOA destination path
    BadManifest,       // malformed JSON (non-HTML) or unsupported schema_version
    InvalidChecksum,   // manifest contains placeholder / non-64-hex SHA-256
    ChecksumMismatch,  // downloaded binary SHA-256 did not match manifest
    WriteFailed,       // SD write or atomic .tmp -> dest replacement failed
    Cancelled,         // cancelled via B button
};

enum class UpdateItemState {
    NoRelease = 0,     // manifest `latest` is null (Coming Soon)
    UpToDate,          // installed & local version >= remote version
    UpdateAvailable,   // installed (or launcher) & local version < remote version
    NotInstalled,      // game binary not installed yet, but remote release exists
    RestartRequired,   // GantonLauncher.nro self-updated during this session
};

struct ArtifactSpec {
    std::string name;
    std::string dest;
    std::string url;
    std::string sha256;
    bool optional = false;
};

struct UpdateItem {
    bool isLauncher = false;
    int gameIndex = -1;            // -1 for GantonLauncher self-update
    std::string id;
    std::string title;
    std::string channel;
    std::string localVersion;
    std::string remoteVersion;
    std::string changelog;
    bool installed = false;
    bool hasRelease = false;
    std::string symbolsPath;       // optional paired symbols path (e.g. CarlNX)
    std::vector<ArtifactSpec> artifacts;
    UpdateItemState state = UpdateItemState::NoRelease;
};

struct UpdateProgress {
    UpdatePhase phase = UpdatePhase::Idle;
    UpdateErr err = UpdateErr::None;
    int httpCode = 0;              // populated when err == UpdateErr::GithubHttp
    bool busy = false;
    bool hasManifest = false;
    int activeItem = -1;
    int fileIndex = 0;             // 1-based current artifact
    int fileCount = 0;             // total artifacts in active unit
    int64_t bytesNow = 0;
    int64_t bytesTotal = 0;        // <= 0 when Content-Length unknown
    int64_t speedBps = 0;          // smoothed bytes/sec
    std::string currentFile;       // short filename being fetched
    std::string detail;            // compact technical error code/detail for secondary line
    std::string updatedAt;         // manifest timestamp
};

namespace updater_util {

// Normalizes `argv[0]` from hbmenu / hbloader / emulators:
// - strips optional surrounding quotes
// - normalizes leading `/switch/...` -> `sdmc:/switch/...`
// - falls back to `sdmc:/switch/GantonLauncher/GantonLauncher.nro` if invalid.
std::string normalizeSelfNroPath(const char* argv0);

// Compares two SemVer strings (e.g. "0.8.0" < "0.8.1" -> -1, "v0.3.0" == "0.3.0" -> 0).
// Empty version sorts before any non-empty version.
int semverCompare(const std::string& a, const std::string& b);

// BYOA & security policy validators:
// Only official `https://github.com/Holymagi/` and `https://raw.githubusercontent.com/Holymagi/` URLs.
bool isAllowedGithubUrl(const std::string& url);
// Only `sdmc:/switch/...` paths with `.nro`, `.asi`, or `gta_sa.elf.symbols.txt` (no `..`).
bool isAllowedDestPath(const std::string& dest);

} // namespace updater_util

class Updater {
public:
    static constexpr const char* kDefaultSelfNro =
        "sdmc:/switch/GantonLauncher/GantonLauncher.nro";
    static constexpr const char* kCaBundlePath = "romfs:/certs/cacert.pem";
    static constexpr const char* kUserAgent = "GantonLauncher/" GL_VERSION_STR;

    void init(const std::string& selfNroPath);
    void shutdown();

    const std::string& selfNroPath() const { return selfNroPath_; }
    bool selfUpdated() const { return selfUpdated_.load(std::memory_order_relaxed); }

    // Starts an asynchronous manifest check on the worker thread. Returns false if busy.
    bool startCheck(const std::string& manifestUrl, const GameRegistry& games);

    // Starts an asynchronous download + SHA-256 verify + atomic swap for `itemIndex`.
    bool startInstall(int itemIndex);

    // Requests immediate cancellation of an in-flight check or download (`B` button).
    void requestCancel();

    // Sockets and curl are initialised here once and shared with the artwork downloader.
    bool networkReady() const { return socketOk_ && curlOk_; }

    bool isBusy() const { return busy_.load(std::memory_order_acquire); }
    bool hasManifest() const { return hasManifest_.load(std::memory_order_acquire); }

    // Returns true once after an install completes so the main UI thread can re-run
    // `games.validateAll()` and `syncLocalStates(games)` without cross-thread races.
    bool consumeRevalidate();

    // Updates cached local versions & `UpdateItemState` badges after `games.validateAll()`.
    void syncLocalStates(const GameRegistry& games);

    // Number of installed games (plus GantonLauncher) with `UpdateAvailable` / `RestartRequired`.
    int availableCount() const { return availCount_.load(std::memory_order_relaxed); }

    // True if game slot `gameIdx` is installed and has a newer remote version in the manifest.
    // Populates `outRemoteVer` if non-null.
    bool gameHasUpdate(int gameIdx, std::string* outRemoteVer = nullptr) const;

    // Copies current progress + item list snapshot for 60 FPS UI rendering (never blocks on I/O).
    void snapshot(UpdateProgress& outProg, std::vector<UpdateItem>& outItems) const;

private:
    struct LocalGameSnap {
        int gameIndex = -1;
        std::string id;
        std::string title;
        std::string channel;
        std::string localVersion;
        std::string symbolsFile;
        bool installed = false;
        bool futureSlot = false;
    };

    void joinFinishedWorker();
    void runCheckWorker(std::string manifestUrl, std::vector<LocalGameSnap> localGames);
    void runInstallWorker(UpdateItem item);
    void recomputeStatesLocked();

    static UpdateItemState computeItemState(const UpdateItem& it, bool selfUpdated);

    std::string selfNroPath_ = kDefaultSelfNro;
    bool socketOk_ = false;
    bool curlOk_ = false;
    std::atomic<bool> useRomfsCa_{false};

    std::thread worker_;
    mutable std::mutex mutex_;

    std::vector<UpdateItem> items_;
    std::string currentFile_;
    std::string detail_;
    std::string updatedAt_;

    std::atomic<int> phase_{static_cast<int>(UpdatePhase::Idle)};
    std::atomic<int> err_{static_cast<int>(UpdateErr::None)};
    std::atomic<int> httpCode_{0};
    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<bool> hasManifest_{false};
    std::atomic<bool> selfUpdated_{false};
    std::atomic<bool> needsRevalidate_{false};
    std::atomic<int> availCount_{0};

    std::atomic<int> activeItem_{-1};
    std::atomic<int> fileIndex_{0};
    std::atomic<int> fileCount_{0};
    std::atomic<int64_t> bytesNow_{0};
    std::atomic<int64_t> bytesTotal_{0};
    std::atomic<int64_t> speedBps_{0};
};
