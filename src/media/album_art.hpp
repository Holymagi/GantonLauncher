// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>

#include "util/worker_thread.hpp"

enum class CoverSource { None, Embedded, Sidecar, Online };

// Song names and cover art for the music screen. Lookup order: cover embedded in the file, image
// next to it, then (optional) MusicBrainz + Cover Art Archive. All reading, decoding and network
// work happens on two worker threads; the UI only uploads finished 300x300 pictures.
// Downloads live in cache/album_art/. Music folders are only ever read.
class AlbumArtService {
public:
    static constexpr const char* kCacheDir = "sdmc:/switch/GantonLauncher/cache/album_art";
    static constexpr int kSide = 300;

    struct Track {                       // what the UI needs to know about one file
        std::string title, artist, album; // empty until known; title falls back to the file name
        SDL_Texture* cover = nullptr;    // null = show the placeholder
        CoverSource source = CoverSource::None;
        bool searching = false;          // online lookup in progress
    };

    // Result of a refresh the user asked for.
    enum class Refresh { None, Found, NoMatch, NoTags, Offline, Failed };

    void init(bool networkReady) { networkReady_ = networkReady; }
    void requestStop();                  // non-blocking: cancels transfers and waits early
    void shutdown();                     // joins both threads and frees every texture

    // Once per frame. `activePath` is the song being played ("" = none): only that one may be
    // looked up online, and only when `autoOnline` is set.
    void update(SDL_Renderer* ren, const std::string& activePath, bool autoOnline);

    // Never blocks; asks for the file to be read when it is seen for the first time.
    const Track& track(const std::string& path);

    void refresh(const std::string& path);   // manual retry, works even with autoOnline off
    Refresh takeRefreshResult();

    void forgetFolderArt();                  // after a rescan: look at tags and images again
    static int clearCache();                 // deletes downloads only; returns the file count

private:
    enum class Online { Found, NoMatch, NoTags, Offline, Failed, Cancelled };

    struct Entry {
        Track view;
        std::string artist, title, album;    // search terms
        bool queued = false;
        bool loaded = false;                 // tags and local art were looked at
        bool hasArt = false;                 // art exists, even if its texture was dropped
        bool onlineDone = false;             // searched, or known to have no match
        uint32_t retryAtMs = 0;              // after a network problem, 0 = any time
        uint32_t lastUse = 0;
    };
    struct LocalDone {
        std::string path;
        std::string artist, title, album;
        SDL_Surface* cover = nullptr;
        CoverSource source = CoverSource::None;
        bool knownMiss = false;
    };
    struct NetJob {
        std::string path;
        std::string artist, title, album;
        uint32_t id = 0;
        bool manual = false;
    };
    struct NetDone {
        NetJob job;
        Online result = Online::Failed;
        SDL_Surface* cover = nullptr;
    };

    Entry& entry(const std::string& path);
    void queueLocal(const std::string& path, Entry& e);
    void startOnline(const std::string& path, Entry& e, bool manual);
    void setCover(SDL_Renderer* ren, Entry& e, SDL_Surface* s, CoverSource source);
    void dropOldTextures();

    void localMain();
    void netMain();
    static LocalDone readLocal(const std::string& path);

    Online lookUp(const NetJob& job, SDL_Surface*& cover);
    Online musicBrainz(const std::string& pathAndQuery, std::string& body);
    Online coverArt(const std::string& path, std::string& image);
    bool pause(uint32_t ms);                 // false if cancelled meanwhile

    bool networkReady_ = false;

    // Main thread only
    std::unordered_map<std::string, Entry> entries_;
    uint32_t frame_ = 0;
    uint32_t cacheEpoch_ = 0;
    std::string netPath_;                    // song the network thread is busy with
    uint32_t netId_ = 0;                     // its job; results of replaced jobs are recognised by id
    bool netManual_ = false;
    Refresh refreshResult_ = Refresh::None;

    WorkerThread localThread_, netThread_;
    std::mutex mutex_;                       // guards everything below
    std::condition_variable localWake_, netWake_;
    bool stop_ = false;
    std::deque<std::string> localQueue_;
    std::deque<LocalDone> localDone_;
    bool netPending_ = false;
    NetJob netJob_;
    std::deque<NetDone> netDone_;

    std::atomic<bool> netAbort_{false};
    uint32_t lastMbMs_ = 0;                  // network thread only
    static std::atomic<uint32_t> cacheClears_;
};
