// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/album_art.hpp"

#include "media/audio_tags.hpp"
#include "media/image_file.hpp"
#include "net/http.hpp"
#include "platform/switch_sys.hpp"
#include "ui/icons.hpp"
#include "util/fs.hpp"

#include <jansson.h>

#include <algorithm>
#include <cstdio>
#include <vector>

std::atomic<uint32_t> AlbumArtService::cacheClears_{0};

namespace {

constexpr size_t kMaxTextures = 24;                  // 300x300 RGBA each: at most ~8.6 MB
constexpr size_t kMaxLocalQueue = 24;
constexpr size_t kMaxJson = 2 * 1024 * 1024;
constexpr size_t kMaxImage = 4 * 1024 * 1024;
constexpr int64_t kMaxCacheBytes = 40 * 1024 * 1024;
constexpr uint32_t kRetryAfterProblemMs = 120000;

// MusicBrainz allows one request per second and asks clients to say who they are.
constexpr uint32_t kMbIntervalMs = 1100;
constexpr const char* kContactAgent =
    "GantonLauncher/" GL_VERSION_STR " (https://github.com/Holymagi/GantonLauncher)";
constexpr const char* kMbBase = "https://musicbrainz.org/ws/2/";
constexpr const char* kCaaBase = "https://coverartarchive.org/";
constexpr const char* const kCaaDomains[] = {"coverartarchive.org", "archive.org", nullptr};

class FileReader {
public:
    explicit FileReader(const std::string& path) : f_(fopen(path.c_str(), "rb")) {
        if (!f_ || fseek(f_, 0, SEEK_END) != 0) return;
        size_ = ftell(f_);
    }
    ~FileReader() {
        if (f_) fclose(f_);
    }
    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;

    int64_t size() const { return size_; }
    bool readAt(int64_t off, size_t n, std::string& out) {
        if (!f_ || off < 0 || off > size_ || (int64_t)n > size_ - off) return false;
        out.resize(n);
        return fseek(f_, (long)off, SEEK_SET) == 0 && (n == 0 || fread(&out[0], 1, n, f_) == n);
    }

private:
    FILE* f_ = nullptr;
    int64_t size_ = 0;
};

// One picture per album when the album is known, otherwise one per song.
std::string coverFile(const std::string& artist, const std::string& title, const std::string& album) {
    const std::string who = tags::folded(artist);
    const std::string key = album.empty() ? "t|" + who + "|" + tags::folded(title)
                                          : "a|" + who + "|" + tags::folded(album);
    return std::string(AlbumArtService::kCacheDir) + "/" + tags::hashName(key) + ".jpg";
}

std::string missFile(const std::string& artist, const std::string& title, const std::string& album) {
    const std::string key = tags::folded(artist) + "|" + tags::folded(title) + "|" + tags::folded(album);
    return std::string(AlbumArtService::kCacheDir) + "/" + tags::hashName(key) + ".miss";
}

std::string str(json_t* obj, const char* key) {
    json_t* v = json_object_get(obj, key);
    return json_is_string(v) ? json_string_value(v) : "";
}

bool isMbid(const std::string& s) {
    if (s.size() != 36) return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-';
    });
}

struct Candidate {
    std::string release, group;
    int score = 0;
};

// Search hits also contain bootlegs, karaoke discs and samplers: regular releases come first.
void addRelease(json_t* rel, const std::string& album, std::vector<Candidate>& out) {
    Candidate c;
    c.release = str(rel, "id");
    if (!isMbid(c.release)) return;
    for (const Candidate& o : out) {
        if (o.release == c.release) return;
    }
    json_t* rg = json_object_get(rel, "release-group");
    c.group = str(rg, "id");
    if (!isMbid(c.group)) c.group.clear();

    const std::string status = str(rel, "status"), type = str(rg, "primary-type");
    if (status == "Official") c.score += 40;
    else if (status == "Bootleg") c.score -= 40;
    if (type == "Album") c.score += 12;
    else if (type == "Single" || type == "EP") c.score += 10;
    const size_t extras = json_array_size(json_object_get(rg, "secondary-types")); // Live, Compilation...
    c.score -= extras ? 25 : 0;
    if (!album.empty()) {
        const std::string want = tags::folded(album), got = tags::folded(str(rel, "title"));
        if (got == want) c.score += 60;
        else if (!want.empty() && got.find(want) != std::string::npos) c.score += 25;
    }
    out.push_back(std::move(c));
}

void addCandidates(const std::string& body, const std::string& album, std::vector<Candidate>& out) {
    json_t* root = json_loadb(body.data(), body.size(), 0, nullptr);
    size_t i = 0, k = 0;
    json_t *rec = nullptr, *rel = nullptr;
    json_array_foreach(json_object_get(root, "recordings"), i, rec) {
        json_array_foreach(json_object_get(rec, "releases"), k, rel) {
            if (out.size() < 60) addRelease(rel, album, out);
        }
    }
    json_array_foreach(json_object_get(root, "releases"), k, rel) addRelease(rel, album, out);
    json_decref(root);
}

SDL_Surface* toCover(SDL_Surface* s) {
    if (s) img::roundCorners(s, s->w * art::kCoverRadius);
    return s;
}

// <song>.jpg first, then cover.* / folder.* in the song's own folder.
SDL_Surface* loadSidecar(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    const size_t dot = path.find_last_of('.');
    if (slash == std::string::npos || dot == std::string::npos || dot < slash) return nullptr;
    const std::string dir = path.substr(0, slash + 1);
    for (const std::string& base : {path.substr(0, dot), dir + "cover", dir + "folder"}) {
        for (const char* ext : {".jpg", ".png", ".jpeg"}) {
            const std::string file = base + ext;
            if (!fsx::isFile(file)) continue;
            if (SDL_Surface* s = img::loadCropped(file, AlbumArtService::kSide, AlbumArtService::kSide)) return s;
        }
    }
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------- Main thread

AlbumArtService::Entry& AlbumArtService::entry(const std::string& path) {
    Entry& e = entries_[path];
    if (e.view.title.empty()) {
        const size_t slash = path.find_last_of('/');
        const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
        e.view.title = name.substr(0, name.find_last_of('.'));
    }
    return e;
}

void AlbumArtService::queueLocal(const std::string& path, Entry& e) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    if (localQueue_.size() >= kMaxLocalQueue) { // scrolled past long ago
        const auto it = entries_.find(localQueue_.back());
        if (it != entries_.end()) it->second.queued = false;
        localQueue_.pop_back();
    }
    localQueue_.push_front(path); // what is on screen now matters most
    e.queued = true;
    localThread_.start<&AlbumArtService::localMain>(this);
    localWake_.notify_one();
}

const AlbumArtService::Track& AlbumArtService::track(const std::string& path) {
    Entry& e = entry(path);
    e.lastUse = frame_;
    if (!e.queued && (!e.loaded || (e.hasArt && !e.view.cover))) queueLocal(path, e);
    return e.view;
}

void AlbumArtService::startOnline(const std::string& path, Entry& e, bool manual) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    if (!netPath_.empty() && netPath_ != path) {
        entry(netPath_).view.searching = false;
        netAbort_.store(true); // the previous song is no longer interesting
    }
    netJob_ = {path, e.artist, e.title, e.album, ++netId_, manual};
    netPending_ = true;
    netPath_ = path;
    netManual_ = manual;
    e.view.searching = true;
    netThread_.start<&AlbumArtService::netMain>(this);
    netWake_.notify_one();
}

void AlbumArtService::setCover(SDL_Renderer* ren, Entry& e, SDL_Surface* s, CoverSource source) {
    if (!s) return;
    SDL_Texture* t = SDL_CreateTextureFromSurface(ren, s);
    SDL_FreeSurface(s);
    if (!t) return;
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    if (e.view.cover) SDL_DestroyTexture(e.view.cover);
    e.view.cover = t;
    e.view.source = source;
    e.hasArt = true;
    dropOldTextures();
}

void AlbumArtService::dropOldTextures() {
    for (;;) {
        size_t count = 0;
        Entry* oldest = nullptr;
        for (auto& kv : entries_) {
            Entry& e = kv.second;
            if (!e.view.cover) continue;
            ++count;
            // Anything drawn in this or the previous frame stays.
            if (frame_ - e.lastUse > 1 && (!oldest || e.lastUse < oldest->lastUse)) oldest = &e;
        }
        if (count <= kMaxTextures || !oldest) return;
        SDL_DestroyTexture(oldest->view.cover);
        oldest->view.cover = nullptr;
    }
}

void AlbumArtService::update(SDL_Renderer* ren, const std::string& activePath, bool autoOnline) {
    ++frame_;
    const uint32_t now = SDL_GetTicks();

    if (cacheEpoch_ != cacheClears_.load()) {
        cacheEpoch_ = cacheClears_.load();
        for (auto& kv : entries_) {
            Entry& e = kv.second;
            if (e.view.source == CoverSource::Online || !e.hasArt) {
                e.onlineDone = false;
                e.retryAtMs = 0;
                if (!e.view.cover) e.hasArt = false; // its file is gone
            }
        }
    }

    // One upload per frame is plenty and keeps scrolling smooth.
    LocalDone ld;
    NetDone nd;
    bool haveLocal = false, haveNet = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!localDone_.empty()) {
            ld = std::move(localDone_.front());
            localDone_.pop_front();
            haveLocal = true;
        }
        if (!netDone_.empty()) {
            nd = std::move(netDone_.front());
            netDone_.pop_front();
            haveNet = true;
        }
    }
    if (haveLocal) {
        Entry& e = entry(ld.path);
        e.queued = false;
        e.loaded = true;
        e.hasArt = false;
        e.artist = ld.artist;
        e.title = ld.title;
        e.album = ld.album;
        if (!ld.title.empty()) e.view.title = ld.title;
        e.view.artist = ld.artist;
        e.view.album = ld.album;
        if (ld.knownMiss) e.onlineDone = true;
        if (!ld.cover && e.view.cover) {
            if (e.view.source == CoverSource::Online) {
                e.hasArt = true; // cleared from the cache, but still good for this session
            } else {
                SDL_DestroyTexture(e.view.cover); // the user removed the picture
                e.view.cover = nullptr;
            }
        }
        setCover(ren, e, ld.cover, ld.source);
    }
    if (haveNet) {
        Entry& e = entry(nd.job.path);
        const bool current = nd.job.id == netId_;
        if (current) {
            e.view.searching = false;
            netPath_.clear();
        }
        setCover(ren, e, nd.cover, CoverSource::Online);
        switch (nd.result) {
            case Online::Found:
            case Online::NoMatch:
            case Online::NoTags:
                e.onlineDone = true;
                break;
            case Online::Offline:
            case Online::Failed:
                e.retryAtMs = std::max<uint32_t>(1, now + kRetryAfterProblemMs);
                break;
            case Online::Cancelled:
                break;
        }
        if (current && netManual_) {
            netManual_ = false;
            refreshResult_ = nd.result == Online::Found ? Refresh::Found
                             : nd.result == Online::NoMatch ? Refresh::NoMatch
                             : nd.result == Online::NoTags ? Refresh::NoTags
                             : nd.result == Online::Offline ? Refresh::Offline : Refresh::Failed;
        }
    }

    if (!autoOnline && !netManual_ && !netPath_.empty()) netAbort_.store(true); // switched off
    if (activePath.empty()) return;
    track(activePath); // keeps the playing song's cover in memory
    Entry& a = entries_[activePath];
    const bool due = a.retryAtMs == 0 || (int32_t)(now - a.retryAtMs) >= 0;
    if (autoOnline && a.loaded && !a.queued && !a.hasArt && !a.onlineDone && due && netPath_ != activePath) {
        startOnline(activePath, a, false);
    }
}

void AlbumArtService::refresh(const std::string& path) {
    if (netPath_ == path) { // already searching: just report the result this time
        netManual_ = true;
        return;
    }
    Entry& e = entry(path);
    if (!e.loaded) { // its tags have not been read yet
        if (!e.queued) queueLocal(path, e);
        refreshResult_ = Refresh::Failed;
        return;
    }
    e.onlineDone = false;
    e.retryAtMs = 0;
    startOnline(path, e, true);
}

AlbumArtService::Refresh AlbumArtService::takeRefreshResult() {
    const Refresh r = refreshResult_;
    refreshResult_ = Refresh::None;
    return r;
}

void AlbumArtService::forgetFolderArt() {
    for (auto& kv : entries_) kv.second.loaded = false; // old covers stay until the new ones arrive
}

int AlbumArtService::clearCache() {
    const int n = fsx::cleanDirFiles(kCacheDir);
    ++cacheClears_;
    return n;
}

void AlbumArtService::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
    netAbort_.store(true);
    localQueue_.clear();
    netPending_ = false;
    localWake_.notify_all();
    netWake_.notify_all();
}

void AlbumArtService::shutdown() {
    requestStop();
    if (localThread_.joinable()) localThread_.join();
    if (netThread_.joinable()) netThread_.join();
    for (LocalDone& d : localDone_) SDL_FreeSurface(d.cover);
    for (NetDone& d : netDone_) SDL_FreeSurface(d.cover);
    localDone_.clear();
    netDone_.clear();
    for (auto& kv : entries_) {
        if (kv.second.view.cover) SDL_DestroyTexture(kv.second.view.cover);
    }
    entries_.clear();
}

// ---------------------------------------------------------------- Local thread

void AlbumArtService::localMain() {
    for (;;) {
        std::string path;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            localWake_.wait(lock, [&] { return stop_ || !localQueue_.empty(); });
            if (stop_) return;
            path = std::move(localQueue_.front());
            localQueue_.pop_front();
        }
        LocalDone d = readLocal(path);
        std::lock_guard<std::mutex> lock(mutex_);
        localDone_.push_back(std::move(d));
    }
}

AlbumArtService::LocalDone AlbumArtService::readLocal(const std::string& path) {
    LocalDone d;
    d.path = path;
    tags::Info info;
    {
        FileReader file(path);
        info = tags::read(file);
    }
    if (!info.picture.empty()) {
        d.cover = toCover(img::loadCroppedMem(info.picture, kSide, kSide));
        info.picture = std::string(); // up to 8 MB, no longer needed
        if (d.cover) d.source = CoverSource::Embedded;
    }
    if (!d.cover) {
        d.cover = toCover(loadSidecar(path));
        if (d.cover) d.source = CoverSource::Sidecar;
    }

    if (info.artist.empty()) info.artist = info.albumArtist;
    const size_t slash = path.find_last_of('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    tags::fillFromFileName(name.substr(0, name.find_last_of('.')), info);
    d.artist = info.artist;
    d.title = info.title;
    d.album = info.album;

    if (!d.cover) {
        const std::string a = tags::searchable(d.artist), t = tags::searchable(d.title),
                          al = tags::searchable(d.album);
        const std::string cached = coverFile(a, t, al);
        if (fsx::isFile(cached)) {
            d.cover = toCover(img::loadCropped(cached, kSide, kSide));
            if (d.cover) d.source = CoverSource::Online;
        }
        if (!d.cover) d.knownMiss = fsx::isFile(missFile(a, t, al));
    }
    return d;
}

// ---------------------------------------------------------------- Network thread

void AlbumArtService::netMain() {
    // Keep the downloads bounded. Everything in here can be fetched again.
    if (fsx::dirSizeBounded(kCacheDir, 0, 4000) > kMaxCacheBytes) fsx::cleanDirFiles(kCacheDir);

    for (;;) {
        NetJob job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            netWake_.wait(lock, [&] { return stop_ || netPending_; });
            if (stop_) return;
            job = netJob_;
            netPending_ = false;
            netAbort_.store(false);
        }
        NetDone d;
        d.job = job;
        d.result = lookUp(job, d.cover);
        std::lock_guard<std::mutex> lock(mutex_);
        netDone_.push_back(std::move(d));
    }
}

bool AlbumArtService::pause(uint32_t ms) {
    const uint32_t start = SDL_GetTicks();
    while (SDL_GetTicks() - start < ms) {
        if (netAbort_.load()) return false;
        SDL_Delay(30);
    }
    return !netAbort_.load();
}

AlbumArtService::Online AlbumArtService::musicBrainz(const std::string& pathAndQuery, std::string& body) {
    uint32_t backoffMs = 2000;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const uint32_t since = SDL_GetTicks() - lastMbMs_;
        if (lastMbMs_ != 0 && since < kMbIntervalMs && !pause(kMbIntervalMs - since)) return Online::Cancelled;
        if (!networkReady_ || !sys::checkWifiOnline()) return Online::Offline;

        body.clear();
        http::Request q;
        q.url = kMbBase + pathAndQuery;
        q.userAgent = kContactAgent;
        q.body = &body;
        q.maxBytes = kMaxJson;
        q.timeoutSec = 25;
        q.cancel = &netAbort_;
        const http::Response res = http::get(q);
        lastMbMs_ = std::max<uint32_t>(1, SDL_GetTicks()); // counted from the end of the request

        if (res.fail == http::Fail::Cancelled) return Online::Cancelled;
        if (res.fail == http::Fail::Dns) return Online::Offline;
        if (res.fail == http::Fail::None && res.status == 200) return Online::Found;
        // 503 is how MusicBrainz says "too fast" or "too busy"; dropped connections are retried too.
        const bool retry = res.status == 503 || res.fail == http::Fail::Network;
        if (!retry) return Online::Failed;
        const uint32_t asked = (uint32_t)res.retryAfterSec * 1000;
        if (asked > 30000) return Online::Failed;
        if (attempt < 3 && !pause(std::max(backoffMs, asked))) return Online::Cancelled;
        backoffMs *= 2;
    }
    return Online::Failed;
}

AlbumArtService::Online AlbumArtService::coverArt(const std::string& path, std::string& image) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        image.clear();
        http::Request q;
        q.url = kCaaBase + path;
        q.userAgent = kContactAgent;
        q.redirectDomains = kCaaDomains;
        q.body = &image;
        q.maxBytes = kMaxImage;
        q.timeoutSec = 30;
        q.cancel = &netAbort_;
        const http::Response res = http::get(q);
        if (res.fail == http::Fail::Cancelled) return Online::Cancelled;
        if (res.fail == http::Fail::Dns) return Online::Offline;
        if (res.fail == http::Fail::None && res.status == 200) return Online::Found;
        if (res.fail == http::Fail::None && (res.status == 404 || res.status == 400)) return Online::NoMatch;
        if (res.fail != http::Fail::None && res.fail != http::Fail::Network) return Online::Failed;
        if (attempt == 0 && !pause(1500)) return Online::Cancelled;
    }
    return Online::Failed;
}

AlbumArtService::Online AlbumArtService::lookUp(const NetJob& job, SDL_Surface*& cover) {
    const std::string artist = tags::searchable(job.artist), title = tags::searchable(job.title),
                      album = tags::searchable(job.album);
    const std::string miss = missFile(artist, title, album);
    if (job.manual) remove(miss.c_str());
    // A title alone would mostly find other people's songs, so the artist is required.
    if (artist.empty() || (title.empty() && album.empty())) return Online::NoTags;

    const std::string byArtist = " AND artist:" + tags::phrase(artist);
    std::vector<std::string> queries;
    if (!title.empty()) {
        const std::string q = "recording:" + tags::phrase(title) + byArtist;
        if (!album.empty()) queries.push_back("recording/?query=" + http::escape(q + " AND release:" + tags::phrase(album)));
        else queries.push_back("recording/?query=" + http::escape(q + " AND status:official"));
    }
    if (!album.empty()) queries.push_back("release/?query=" + http::escape("release:" + tags::phrase(album) + byArtist));
    if (!title.empty()) queries.push_back("recording/?query=" + http::escape("recording:" + tags::phrase(title) + byArtist));

    std::vector<std::string> tried;
    std::string body;
    int covers = 0;
    bool trouble = false;
    for (const std::string& query : queries) {
        const Online r = musicBrainz(query + "&fmt=json&limit=5", body);
        if (r != Online::Found) return r;
        std::vector<Candidate> found;
        addCandidates(body, album, found);
        body.clear();
        std::stable_sort(found.begin(), found.end(),
                         [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

        for (size_t i = 0; i < found.size() && i < 4; ++i) {
            for (const std::string& where : {"release/" + found[i].release, "release-group/" + found[i].group}) {
                if (where.back() == '/' || covers >= 8 ||
                    std::find(tried.begin(), tried.end(), where) != tried.end()) {
                    continue;
                }
                tried.push_back(where);
                ++covers;
                std::string image;
                const Online c = coverArt(where + "/front-500", image);
                if (c == Online::Cancelled || c == Online::Offline) return c;
                if (c == Online::Failed) trouble = true;
                if (c != Online::Found) continue;
                SDL_Surface* s = img::loadCroppedMem(image, kSide, kSide);
                if (!s) continue;
                if (fsx::mkdirs(kCacheDir)) img::saveJpeg(s, coverFile(artist, title, album), 90);
                cover = toCover(s);
                return Online::Found;
            }
        }
    }
    if (trouble) return Online::Failed; // not a real "no", so it is not remembered
    if (fsx::mkdirs(kCacheDir)) fsx::atomicWrite(miss, "no cover found\n");
    return Online::NoMatch;
}
