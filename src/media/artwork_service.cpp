// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/artwork_service.hpp"

#include "config/settings.hpp"
#include "media/image_file.hpp"
#include "net/http.hpp"
#include "platform/switch_sys.hpp"
#include "ui/icons.hpp"
#include "util/fs.hpp"
#include "util/log.hpp"

#include <jansson.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <memory>

namespace {

constexpr const char* kImageDomain = "steamgriddb.com";
constexpr size_t kMaxJson  = 1024 * 1024;
constexpr size_t kMaxThumb = 3 * 1024 * 1024;
constexpr size_t kMaxFull  = 24 * 1024 * 1024;
constexpr int64_t kMaxCacheBytes = 48 * 1024 * 1024;
constexpr int kPageSize = 50;
constexpr int kMaxPages = 6;         // at most 300 pictures per game and type
constexpr size_t kMaxLocalFiles = 300;
constexpr int kCoverSide = 512;

std::string trimmed(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string str(json_t* obj, const char* key) {
    json_t* v = json_object_get(obj, key);
    return json_is_string(v) ? json_string_value(v) : "";
}

int64_t num(json_t* obj, const char* key) {
    json_t* v = json_object_get(obj, key);
    return json_is_integer(v) ? (int64_t)json_integer_value(v) : 0;
}

ArtErr fromHttp(const http::Response& res, int& httpCode) {
    httpCode = (int)res.status;
    switch (res.fail) {
        case http::Fail::None:      break;
        case http::Fail::Cancelled: return ArtErr::Cancelled;
        case http::Fail::Dns:       return ArtErr::Dns;
        case http::Fail::Tls:       return ArtErr::Tls;
        case http::Fail::Network:   return ArtErr::Timeout;
        case http::Fail::TooLarge:  return ArtErr::TooLarge;
        case http::Fail::Write:     return ArtErr::WriteFailed;
        case http::Fail::Blocked:   return ArtErr::BadReply;
    }
    if (res.status == 200) return ArtErr::None;
    if (res.status == 401 || res.status == 403) return ArtErr::BadKey;
    if (res.status == 404) return ArtErr::NotFound;
    if (res.status == 429) return ArtErr::RateLimited;
    return ArtErr::Http;
}

// Returns the "data" array owned by `root` (caller decrefs root), or nullptr.
json_t* parseData(const std::string& body, json_t*& root) {
    root = json_loadb(body.data(), body.size(), 0, nullptr);
    json_t* data = json_is_object(root) ? json_object_get(root, "data") : nullptr;
    return json_is_array(data) ? data : nullptr;
}

} // namespace

// ---------------------------------------------------------------- Paths & key

std::string ArtworkService::dirFor(ArtKind kind) {
    return std::string(Settings::kDir) + (kind == ArtKind::Cover ? "/covers" : "/heroes");
}

std::string ArtworkService::pickedPath(ArtKind kind, const std::string& slotId) {
    return dirFor(kind) + "/" + slotId + ".picked.jpg";
}

bool ArtworkService::isPlausibleKey(const std::string& key) {
    if (key.size() < 16 || key.size() > 128) return false;
    return std::all_of(key.begin(), key.end(), [](unsigned char c) {
        return c < 0x80 && (std::isalnum(c) || c == '-' || c == '_');
    });
}

void ArtworkService::loadKey() {
    key_.clear();
    std::string raw;
    if (!fsx::readAll(kKeyPath, raw, 1024)) return;
    if (raw.compare(0, 3, "\xEF\xBB\xBF") == 0) raw.erase(0, 3); // Notepad may add a BOM
    raw = trimmed(raw);
    if (isPlausibleKey(raw)) key_ = raw;
}

bool ArtworkService::saveKey(const std::string& key) {
    const std::string k = trimmed(key);
    if (!isPlausibleKey(k) || !fsx::mkdirs(Settings::kDir)) return false;
    if (!fsx::atomicWrite(kKeyPath, k + "\n")) return false;
    key_ = k;
    return true;
}

bool ArtworkService::removeKey() {
    key_.clear();
    remove(kKeyPath);
    return !fsx::exists(kKeyPath);
}

// ---------------------------------------------------------------- Main-thread side

bool ArtworkService::ensureWorkerLocked() {
    if (worker_.start<&ArtworkService::workerMain>(this)) return true;
    applog::line("artwork: could not start the worker thread");
    return false;
}

// Reports the waiting job as finished without running it.
void ArtworkService::rejectJobLocked(ArtErr err) {
    ArtEvent ev;
    ev.type = job_.type == JobType::Apply ? ArtEvent::Type::Applied
              : job_.type == JobType::Images ? ArtEvent::Type::Images : ArtEvent::Type::Games;
    ev.err = err;
    events_.push_back(std::move(ev));
    job_ = Job{};
}

void ArtworkService::post(Job job) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    job.gen = ++gen_;
    job_ = std::move(job);
    events_.clear();
    abort_.store(true);
    bytesNow_.store(0);
    bytesTotal_.store(0);
    if (ensureWorkerLocked()) wake_.notify_one();
    else rejectJobLocked(ArtErr::NoMemory);
}

void ArtworkService::search(const std::string& name) {
    Job j;
    j.type = JobType::Search;
    j.key = key_;
    j.text = name;
    post(std::move(j));
}

void ArtworkService::listImages(int64_t gameId, ArtKind kind, int page) {
    Job j;
    j.type = JobType::Images;
    j.key = key_;
    j.gameId = gameId;
    j.kind = kind;
    j.page = page;
    post(std::move(j));
}

void ArtworkService::apply(const ArtItem& item, ArtKind kind, const std::string& slotId) {
    Job j;                       // carries no key: image hosts must never see it
    j.type = JobType::Apply;
    j.item = item;
    j.kind = kind;
    j.text = slotId;
    post(std::move(j));
}

void ArtworkService::abortJob() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (job_.type != JobType::None) {
        rejectJobLocked(ArtErr::Cancelled); // not picked up yet
        return;
    }
    abort_.store(true);
}

void ArtworkService::cancelAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++gen_;
    job_ = Job{};
    thumbQueue_.clear();
    for (ArtThumb& t : thumbDone_) SDL_FreeSurface(t.surface);
    thumbDone_.clear();
    events_.clear();
    abort_.store(true);
}

void ArtworkService::shutdown() {
    cancelAll();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        wake_.notify_one();
    }
    if (worker_.joinable()) worker_.join();
    cancelAll(); // frees a preview that finished while we were joining
    key_.clear();
}

bool ArtworkService::poll(ArtEvent& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

void ArtworkService::applyProgress(int64_t& now, int64_t& total) const {
    now = bytesNow_.load(std::memory_order_relaxed);
    total = bytesTotal_.load(std::memory_order_relaxed);
}

void ArtworkService::setThumbs(std::vector<ArtThumbRequest> reqs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    thumbQueue_.assign(std::make_move_iterator(reqs.begin()), std::make_move_iterator(reqs.end()));
    if (thumbRunning_) abort_.store(true);
    if (thumbQueue_.empty()) return;
    ensureWorkerLocked();
    wake_.notify_one();
}

void ArtworkService::addThumbFirst(ArtThumbRequest req) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    thumbQueue_.push_front(std::move(req));
    ensureWorkerLocked();
    wake_.notify_one();
}

bool ArtworkService::takeThumb(ArtThumb& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (thumbDone_.empty()) return false;
    out = thumbDone_.front();
    thumbDone_.pop_front();
    return true;
}

std::vector<ArtItem> ArtworkService::listLocal() {
    std::vector<ArtItem> out;
    fsx::mkdirs(kLocalDir);
    DIR* d = opendir(kLocalDir);
    if (!d) return out;
    while (struct dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        const size_t dot = name.find_last_of('.');
        if (dot == std::string::npos) continue;
        std::string ext = name.substr(dot + 1);
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != "png" && ext != "jpg" && ext != "jpeg" && ext != "webp") continue;
        ArtItem it;
        it.path = std::string(kLocalDir) + "/" + name;
        if (!fsx::isFile(it.path)) continue;
        it.label = name;
        out.push_back(std::move(it));
        if (out.size() >= kMaxLocalFiles) break;
    }
    closedir(d);
    std::sort(out.begin(), out.end(),
              [](const ArtItem& a, const ArtItem& b) { return a.label < b.label; });
    return out;
}

// ---------------------------------------------------------------- Worker thread

void ArtworkService::workerMain() {
    // Keep cache/ bounded. It only ever holds files that can be downloaded again.
    if (fsx::dirSizeBounded(kCacheDir, 0, 2500) > kMaxCacheBytes) fsx::cleanDirFiles(kCacheDir);

    for (;;) {
        Job job;
        ArtThumbRequest req;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [&] {
                return stop_ || job_.type != JobType::None || !thumbQueue_.empty();
            });
            if (stop_) return;
            if (job_.type != JobType::None) {
                job = std::move(job_);
                job_ = Job{};
            } else {
                req = std::move(thumbQueue_.front());
                thumbQueue_.pop_front();
                thumbRunning_ = true;
            }
            abort_.store(false);
        }

        if (job.type != JobType::None) {
            ArtEvent ev;
            runJob(job, ev);
            std::lock_guard<std::mutex> lock(mutex_);
            if (job.gen == gen_) events_.push_back(std::move(ev));
            continue;
        }

        bool cancelled = false;
        SDL_Surface* s = loadThumb(req, cancelled);
        std::lock_guard<std::mutex> lock(mutex_);
        thumbRunning_ = false;
        if (cancelled) {
            // Interrupted by a job, not by a page change: the picture is still wanted.
            const bool samePage = !thumbQueue_.empty() ? thumbQueue_.front().token == req.token
                                                       : job_.type != JobType::None;
            if (samePage && !stop_) thumbQueue_.push_front(std::move(req));
        } else {
            thumbDone_.push_back({req.token, req.index, s});
        }
    }
}

ArtErr ArtworkService::apiGet(const std::string& pathAndQuery, const std::string& key,
                              std::string& body, int& httpCode) {
    if (key.empty()) return ArtErr::NoKey;
    if (!networkReady_ || !sys::checkWifiOnline()) return ArtErr::Offline;
    http::Request q;
    q.url = http::kBearerPrefix + pathAndQuery;
    q.bearer = key;
    q.body = &body;
    q.maxBytes = kMaxJson;
    q.timeoutSec = 25;
    q.cancel = &abort_;
    return fromHttp(http::get(q), httpCode);
}

ArtErr ArtworkService::download(const std::string& url, const std::string& dest, size_t maxBytes,
                                long timeoutSec, bool reportProgress, int& httpCode) {
    if (!http::isHttpsWithin(url, kImageDomain)) return ArtErr::BadReply;
    if (!networkReady_ || !sys::checkWifiOnline()) return ArtErr::Offline;
    if (!fsx::mkdirs(kCacheDir)) return ArtErr::WriteFailed;

    const std::string tmp = dest + ".tmp";
    remove(tmp.c_str());
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return ArtErr::WriteFailed;

    http::Request q;             // deliberately no bearer
    q.url = url;
    q.file = f;
    q.maxBytes = maxBytes;
    q.timeoutSec = timeoutSec;
    q.cancel = &abort_;
    if (reportProgress) {
        q.bytesNow = &bytesNow_;
        q.bytesTotal = &bytesTotal_;
    }
    ArtErr err = fromHttp(http::get(q), httpCode);
    if (err == ArtErr::BadKey) err = ArtErr::Http; // no key was involved here
    if (fclose(f) != 0 && err == ArtErr::None) err = ArtErr::WriteFailed;
    if (err == ArtErr::None && !fsx::safeRename(tmp, dest)) err = ArtErr::WriteFailed;
    if (err != ArtErr::None) remove(tmp.c_str());
    return err;
}

void ArtworkService::runJob(const Job& job, ArtEvent& ev) {
    std::string body;
    json_t* root = nullptr;

    if (job.type == JobType::Apply) {
        ev.type = ArtEvent::Type::Applied;
        ev.err = runApply(job, ev.httpCode);
        return;
    }

    if (job.type == JobType::Search) {
        ev.type = ArtEvent::Type::Games;
        std::string term = job.text;
        std::replace(term.begin(), term.end(), '/', ' '); // an encoded slash would split the path
        ev.err = apiGet("search/autocomplete/" + http::escape(term), job.key, body, ev.httpCode);
        if (ev.err == ArtErr::NotFound) ev.err = ArtErr::None;
        if (ev.err != ArtErr::None || body.empty()) return;
        json_t* data = parseData(body, root);
        // A 404 body has no "data"; that simply means no matching game.
        if (!data && ev.httpCode == 200) ev.err = ArtErr::BadReply;
        for (size_t i = 0; data && i < json_array_size(data) && ev.games.size() < 40; ++i) {
            json_t* g = json_array_get(data, i);
            ArtGame out;
            out.id = num(g, "id");
            out.name = str(g, "name");
            const time_t released = (time_t)num(g, "release_date");
            if (released > 0) {
                struct tm t;
                if (gmtime_r(&released, &t)) out.year = t.tm_year + 1900;
            }
            if (out.id > 0 && !out.name.empty()) ev.games.push_back(std::move(out));
        }
        json_decref(root);
        return;
    }

    ev.type = ArtEvent::Type::Images;
    const bool cover = job.kind == ArtKind::Cover;
    char path[320];
    std::snprintf(path, sizeof(path),
                  "%s/game/%lld?dimensions=%s&mimes=image/png,image/jpeg&types=static&nsfw=false"
                  "&humor=any&epilepsy=false&limit=%d&page=%d",
                  cover ? "grids" : "heroes", (long long)job.gameId,
                  cover ? "512x512,1024x1024" : "1920x620,3840x1240,1600x650", kPageSize, job.page);
    ev.err = apiGet(path, job.key, body, ev.httpCode);
    if (ev.err == ArtErr::NotFound) ev.err = ArtErr::None;
    if (ev.err != ArtErr::None || body.empty()) return;
    json_t* data = parseData(body, root);
    if (!data && ev.httpCode == 200) ev.err = ArtErr::BadReply;
    for (size_t i = 0; data && i < json_array_size(data) && i < (size_t)kPageSize; ++i) {
        json_t* g = json_array_get(data, i);
        ArtItem out;
        out.id = num(g, "id");
        out.url = str(g, "url");
        out.thumb = str(g, "thumb");
        out.label = str(json_object_get(g, "author"), "name");
        out.w = (int)num(g, "width");
        out.h = (int)num(g, "height");
        if (out.id <= 0 || !http::isHttpsWithin(out.url, kImageDomain) ||
            !http::isHttpsWithin(out.thumb, kImageDomain)) {
            continue;
        }
        ev.items.push_back(std::move(out));
    }
    ev.more = data && job.page + 1 < kMaxPages && (int64_t)(job.page + 1) * kPageSize < num(root, "total");
    json_decref(root);
}

ArtErr ArtworkService::runApply(const Job& job, int& httpCode) {
    const bool local = !job.item.path.empty();
    std::string src = job.item.path;
    applog::line("apply 2: worker started (%s)", local ? "SD card" : "SteamGridDB");
    if (!local) {
        src = std::string(kCacheDir) + "/sgdb_full.img";
        const ArtErr err = download(job.item.url, src, kMaxFull, 180, true, httpCode);
        applog::line("apply 2: download result %d, HTTP %d", (int)err, httpCode);
        if (err != ArtErr::None) return err;
    }
    const ArtErr err = installPicture(src, job.kind, job.text);
    if (!local) remove(src.c_str());
    applog::line("apply 7: worker done, result %d", (int)err);
    return err;
}

// Worker thread: works on surfaces and files only. Textures are made by the main thread afterwards.
ArtErr ArtworkService::installPicture(const std::string& src, ArtKind kind, const std::string& slotId) {
    int w = 0, h = 0;
    const img::Check check = img::probe(src, w, h);
    if (check == img::Check::TooLarge) return ArtErr::TooLarge;
    if (check != img::Check::Ok) return ArtErr::BadImage;

    const bool cover = kind == ArtKind::Cover;
    applog::line("apply 3: decoding %dx%d", w, h);
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> s(
        img::loadCropped(src, cover ? kCoverSide : art::kHeroW, cover ? kCoverSide : art::kHeroH, true),
        &SDL_FreeSurface);
    if (!s) return ArtErr::BadImage;
    if (abort_.load()) return ArtErr::Cancelled;

    applog::line("apply 4: encoding %dx%d as JPEG", s->w, s->h);
    img::JpegData jpg;
    const img::Encode enc = img::encodeJpeg(s.get(), jpg);
    if (enc == img::Encode::NoMemory) return ArtErr::NoMemory;
    if (enc != img::Encode::Ok) return ArtErr::EncodeFailed;
    s.reset();
    if (abort_.load()) return ArtErr::Cancelled;

    const std::string dest = pickedPath(kind, slotId), tmp = dest + ".tmp";
    applog::line("apply 5: writing %zu bytes to %s", jpg.size, tmp.c_str());
    if (!fsx::mkdirs(dirFor(kind)) || !fsx::writeFile(tmp, jpg.bytes.get(), jpg.size)) {
        applog::line("apply 5: write failed: %s", std::strerror(errno));
        return ArtErr::WriteFailed;
    }
    applog::line("apply 6: renaming to %s", dest.c_str());
    if (!fsx::safeRename(tmp, dest)) {
        applog::line("apply 6: rename failed: %s", std::strerror(errno));
        remove(tmp.c_str());
        return ArtErr::WriteFailed;
    }
    return ArtErr::None;
}

SDL_Surface* ArtworkService::loadThumb(const ArtThumbRequest& req, bool& cancelled) {
    std::string src = req.item.path;
    const bool remote = src.empty();
    if (remote) {
        char name[64];
        std::snprintf(name, sizeof(name), "/sgdb_%s_%lld.img",
                      req.kind == ArtKind::Cover ? "grid" : "hero", (long long)req.item.id);
        src = std::string(kCacheDir) + name;
        if (!fsx::isFile(src)) {
            int code = 0;
            const ArtErr err = download(req.item.thumb, src, kMaxThumb, 30, false, code);
            cancelled = err == ArtErr::Cancelled;
            if (err != ArtErr::None) return nullptr;
        }
    }
    SDL_Surface* s = img::loadCropped(src, req.w, req.h);
    if (s && req.radius > 0.f) img::roundCorners(s, req.radius);
    if (!s && remote) remove(src.c_str()); // broken cache entry: fetch it again next time
    return s;
}
