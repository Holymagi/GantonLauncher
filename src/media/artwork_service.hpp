// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "util/worker_thread.hpp"

enum class ArtKind { Cover = 0, Hero = 1 };

enum class ArtErr {
    None, NoKey, BadKey, NotFound, RateLimited, Http, Offline, Dns, Timeout, Tls,
    BadReply, TooLarge, BadImage, NoMemory, EncodeFailed, WriteFailed, Cancelled,
};

struct ArtGame {
    int64_t id = 0;
    std::string name;
    int year = 0;            // 0 = unknown
};

struct ArtItem {
    int64_t id = 0;          // SteamGridDB image id, 0 for local files
    std::string url;         // full-size image
    std::string thumb;
    std::string path;        // local file on SD, empty for SteamGridDB items
    std::string label;       // artist or file name
    int w = 0, h = 0;        // 0 = unknown
};

struct ArtEvent {
    enum class Type { Games, Images, Applied };
    Type type = Type::Games;
    ArtErr err = ArtErr::None;
    int httpCode = 0;
    std::vector<ArtGame> games;
    std::vector<ArtItem> items;
    bool more = false;       // SteamGridDB has further result pages
};

struct ArtThumbRequest {
    uint32_t token = 0;      // echoed back; the screen ignores results it no longer wants
    int index = 0;
    ArtKind kind = ArtKind::Cover;
    ArtItem item;
    int w = 0, h = 0;
    float radius = 0.f;
};

struct ArtThumb {
    uint32_t token = 0;
    int index = 0;
    SDL_Surface* surface = nullptr;  // null = could not be loaded; the receiver frees it
};

// Finds, downloads and applies artwork on one worker thread. Everything downloaded goes to cache/,
// only the picture the user applies is written to covers/ or heroes/. Game folders are never touched.
class ArtworkService {
public:
    static constexpr const char* kKeyPath   = "sdmc:/switch/GantonLauncher/steamgriddb.key";
    static constexpr const char* kLocalDir  = "sdmc:/switch/GantonLauncher/artwork";
    static constexpr const char* kCacheDir  = "sdmc:/switch/GantonLauncher/cache";

    // Applied pictures get their own name, so files the user placed by hand are never overwritten.
    static std::string dirFor(ArtKind kind);
    static std::string pickedPath(ArtKind kind, const std::string& slotId);

    void init(bool networkReady) { networkReady_ = networkReady; }
    void shutdown();

    // ---- API key (own file on SD, never shown, logged or exported) ----
    void loadKey();
    bool hasKey() const { return !key_.empty(); }
    static bool isPlausibleKey(const std::string& key);
    bool saveKey(const std::string& key);
    bool removeKey();

    // ---- Jobs: starting one replaces whatever is running ----
    void search(const std::string& name);
    void listImages(int64_t gameId, ArtKind kind, int page);
    void apply(const ArtItem& item, ArtKind kind, const std::string& slotId);
    void abortJob();   // the job still reports back (Cancelled, or Applied if it was too late)
    void cancelAll();  // drops jobs, previews and their results
    bool poll(ArtEvent& out);
    void applyProgress(int64_t& now, int64_t& total) const;

    // ---- Previews ----
    void setThumbs(std::vector<ArtThumbRequest> reqs);
    void addThumbFirst(ArtThumbRequest req);
    bool takeThumb(ArtThumb& out);

    static std::vector<ArtItem> listLocal();

private:
    enum class JobType { None, Search, Images, Apply };
    struct Job {
        JobType type = JobType::None;
        uint32_t gen = 0;
        std::string key;
        std::string text;    // search term or slot id
        int64_t gameId = 0;
        int page = 0;
        ArtKind kind = ArtKind::Cover;
        ArtItem item;
    };

    void post(Job job);
    bool ensureWorkerLocked();
    void rejectJobLocked(ArtErr err);
    void workerMain();
    void runJob(const Job& job, ArtEvent& ev);
    ArtErr apiGet(const std::string& pathAndQuery, const std::string& key, std::string& body, int& httpCode);
    ArtErr download(const std::string& url, const std::string& dest, size_t maxBytes, long timeoutSec,
                    bool reportProgress, int& httpCode);
    ArtErr runApply(const Job& job, int& httpCode);
    ArtErr installPicture(const std::string& src, ArtKind kind, const std::string& slotId);
    SDL_Surface* loadThumb(const ArtThumbRequest& req, bool& cancelled);

    bool networkReady_ = false;
    std::string key_;                // main thread only; jobs carry their own copy

    WorkerThread worker_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;              // guarded by mutex_, like everything below
    uint32_t gen_ = 0;
    Job job_;
    bool thumbRunning_ = false;
    std::deque<ArtThumbRequest> thumbQueue_;
    std::deque<ArtThumb> thumbDone_;
    std::deque<ArtEvent> events_;

    std::atomic<bool> abort_{false};
    std::atomic<int64_t> bytesNow_{0};
    std::atomic<int64_t> bytesTotal_{0};
};
