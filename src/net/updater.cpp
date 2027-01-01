// SPDX-License-Identifier: GPL-3.0-or-later
#include "net/updater.hpp"

#include "net/sha256.hpp"
#include "platform/switch_sys.hpp"
#include "util/fs.hpp"

#include <curl/curl.h>
#include <jansson.h>
#include <switch.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace updater_util {

namespace {

bool startsWith(const std::string& s, const char* prefix) {
    size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool endsWith(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

struct SemVer {
    bool valid = false;
    int num[3] = {0, 0, 0};
    std::string prerelease;
};

bool isCommitHash(const std::string& s) {
    return s.size() >= 7 && s.size() <= 40 &&
           s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

SemVer parseSemVer(const std::string& raw) {
    SemVer v;
    size_t i = 0;
    while (i < raw.size() && std::isspace((unsigned char)raw[i])) ++i;
    if (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V')) ++i;
    if (i >= raw.size() || !std::isdigit((unsigned char)raw[i])) return v;

    for (int part = 0; part < 3; ++part) {
        if (i >= raw.size() || !std::isdigit((unsigned char)raw[i])) break;
        long val = 0;
        while (i < raw.size() && std::isdigit((unsigned char)raw[i])) {
            val = std::min<long>(99999999L, val * 10 + (raw[i] - '0'));
            ++i;
        }
        v.num[part] = (int)val;
        v.valid = true;
        if (part < 2 && i < raw.size() && raw[i] == '.') {
            ++i;
        } else {
            break;
        }
    }

    while (i < raw.size() && (raw[i] == '.' || std::isdigit((unsigned char)raw[i]))) ++i;

    if (i < raw.size() && raw[i] == '-') {
        ++i;
        size_t end = raw.find_first_of("+ \t\r\n", i);
        v.prerelease = raw.substr(i, end == std::string::npos ? std::string::npos : end - i);
        // "0.1.0-877a78de9" is release 0.1.0 with its git commit, not a pre-release like "-rc1".
        if (isCommitHash(v.prerelease)) v.prerelease.clear();
    }
    return v;
}

} // namespace

std::string normalizeSelfNroPath(const char* argv0) {
    if (!argv0 || !argv0[0]) return Updater::kDefaultSelfNro;

    std::string p(argv0);
    if (p.size() >= 2 && p.front() == '"' && p.back() == '"') {
        p = p.substr(1, p.size() - 2);
    }
    size_t a = p.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return Updater::kDefaultSelfNro;
    size_t b = p.find_last_not_of(" \t\r\n");
    p = p.substr(a, b - a + 1);

    if (startsWith(p, "/switch/")) {
        p = "sdmc:" + p;
    }

    if (!isAllowedDestPath(p) || !endsWith(p, ".nro")) {
        return Updater::kDefaultSelfNro;
    }
    return p;
}

int semverCompare(const std::string& a, const std::string& b) {
    SemVer va = parseSemVer(a);
    SemVer vb = parseSemVer(b);
    if (!va.valid && !vb.valid) return 0;
    if (!va.valid) return -1;
    if (!vb.valid) return 1;

    for (int i = 0; i < 3; ++i) {
        if (va.num[i] < vb.num[i]) return -1;
        if (va.num[i] > vb.num[i]) return 1;
    }

    if (va.prerelease.empty() && vb.prerelease.empty()) return 0;
    if (!va.prerelease.empty() && vb.prerelease.empty()) return -1;
    if (va.prerelease.empty() && !vb.prerelease.empty()) return 1;
    if (va.prerelease < vb.prerelease) return -1;
    if (va.prerelease > vb.prerelease) return 1;
    return 0;
}

bool isAllowedGithubUrl(const std::string& url) {
    if (url.size() > 512) return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7f) return false;
    }
    return startsWith(url, "https://github.com/Holymagi/") ||
           startsWith(url, "https://raw.githubusercontent.com/Holymagi/");
}

bool isAllowedDestPath(const std::string& dest) {
    if (!startsWith(dest, "sdmc:/switch/") || dest.size() > 384) return false;
    for (unsigned char c : dest) {
        if (c < 0x20 || c >= 0x7f || c == '\\') return false;
    }
    const std::string rel = dest.substr(6);
    if (rel.find("//") != std::string::npos) return false;
    if (rel.find("/../") != std::string::npos || endsWith(rel, "/..")) return false;
    if (rel.find("/./") != std::string::npos || endsWith(rel, "/.")) return false;

    size_t slash = dest.find_last_of('/');
    if (slash == std::string::npos || slash + 1 >= dest.size()) return false;
    std::string base = dest.substr(slash + 1);

    // Strictly BYOA: only open-source binaries (.nro, .asi) and CarlNX symbol table.
    if (base.size() > 4 && endsWith(base, ".nro")) return true;
    if (base.size() > 4 && endsWith(base, ".asi")) return true;
    if (base == "gta_sa.elf.symbols.txt") return true;
    return false;
}

} // namespace updater_util

namespace {

using SteadyClock = std::chrono::steady_clock;

constexpr size_t kMaxManifestBytes = 512 * 1024;

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string basenameOf(const std::string& p) {
    size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

std::string parentDirOf(const std::string& p) {
    size_t s = p.find_last_of('/');
    if (s == std::string::npos) return {};
    size_t dev = p.find(":/");
    if (dev != std::string::npos && s <= dev + 1) return {};
    return p.substr(0, s);
}

// Extracts lowercased hostname from an HTTPS URL (returns empty string if malformed).
std::string extractHostLower(const std::string& url) {
    size_t scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    size_t start = scheme + 3;
    size_t end = url.find_first_of("/:?#", start);
    if (end == std::string::npos) end = url.size();
    if (end <= start) return {};
    return toLowerAscii(url.substr(start, end - start));
}

bool hostEndsWith(const std::string& host, const char* suffix) {
    size_t n = std::strlen(suffix);
    return host.size() >= n && host.compare(host.size() - n, n, suffix) == 0;
}

// True iff `url` points to an official GitHub / GitHub CDN hostname (not an ISP isolir portal).
bool isGenuineGithubHost(const std::string& url) {
    std::string h = extractHostLower(url);
    if (h.empty()) return false;
    return h == "github.com" || h == "raw.githubusercontent.com" ||
           hostEndsWith(h, ".github.com") || hostEndsWith(h, ".githubusercontent.com") ||
           hostEndsWith(h, ".githubassets.com");
}

bool looksLikeHtmlResponse(const std::string& contentType, const std::string& bodySample) {
    std::string ct = toLowerAscii(contentType);
    if (ct.find("text/html") != std::string::npos ||
        ct.find("application/xhtml") != std::string::npos) {
        return true;
    }

    size_t i = 0;
    // Skip UTF-8 BOM & leading whitespace.
    if (bodySample.size() >= 3 && (unsigned char)bodySample[0] == 0xEF &&
        (unsigned char)bodySample[1] == 0xBB && (unsigned char)bodySample[2] == 0xBF) {
        i = 3;
    }
    while (i < bodySample.size() && std::isspace((unsigned char)bodySample[i])) ++i;
    if (i >= bodySample.size() || bodySample[i] != '<') return false;

    std::string head = toLowerAscii(bodySample.substr(i, std::min<size_t>(32, bodySample.size() - i)));
    return head.find("<!doctype") == 0 || head.find("<html") == 0 || head.find("<head") == 0 ||
           head.find("<body") == 0 || head.find("<meta") == 0 || head.find("<script") == 0 ||
           head.find("<!--") == 0;
}

const char* jStr(const json_t* obj, const char* key, const char* def = "") {
    if (!obj || !json_is_object(obj)) return def;
    json_t* v = json_object_get(obj, key);
    return (v && json_is_string(v)) ? json_string_value(v) : def;
}

bool jBool(const json_t* obj, const char* key, bool def = false) {
    if (!obj || !json_is_object(obj)) return def;
    json_t* v = json_object_get(obj, key);
    return (v && json_is_boolean(v)) ? json_is_true(v) : def;
}

struct XferCtx {
    std::atomic<bool>* cancel = nullptr;
    std::atomic<int64_t>* bytesNow = nullptr;
    std::atomic<int64_t>* bytesTotal = nullptr;
    std::atomic<int64_t>* speedBps = nullptr;
    SteadyClock::time_point lastSample = SteadyClock::now();
    int64_t lastBytes = 0;
    int64_t smoothedSpeed = 0;
};

int xferInfoCb(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal,
               curl_off_t ulnow) {
    (void)ultotal;
    (void)ulnow;
    XferCtx* ctx = static_cast<XferCtx*>(clientp);
    if (!ctx) return 0;
    if (ctx->cancel && ctx->cancel->load(std::memory_order_relaxed)) {
        return 1; // abort curl_easy_perform immediately
    }
    if (ctx->bytesNow) ctx->bytesNow->store((int64_t)dlnow, std::memory_order_relaxed);
    if (ctx->bytesTotal) ctx->bytesTotal->store((int64_t)dltotal, std::memory_order_relaxed);

    auto now = SteadyClock::now();
    double elapsed = std::chrono::duration<double>(now - ctx->lastSample).count();
    if (elapsed >= 0.18 && dlnow >= ctx->lastBytes) {
        int64_t inst = (int64_t)((double)(dlnow - ctx->lastBytes) / elapsed);
        ctx->smoothedSpeed = ctx->smoothedSpeed == 0
                                 ? inst
                                 : (int64_t)(ctx->smoothedSpeed * 0.6 + inst * 0.4);
        if (ctx->speedBps) ctx->speedBps->store(ctx->smoothedSpeed, std::memory_order_relaxed);
        ctx->lastSample = now;
        ctx->lastBytes = (int64_t)dlnow;
    }
    return 0;
}

struct MemWriteCtx {
    std::string* buf = nullptr;
    size_t maxBytes = kMaxManifestBytes;
};

size_t writeMemCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    MemWriteCtx* ctx = static_cast<MemWriteCtx*>(userdata);
    size_t total = size * nmemb;
    if (!ctx || !ctx->buf) return 0;
    if (ctx->buf->size() + total > ctx->maxBytes) return 0;
    ctx->buf->append(ptr, total);
    return total;
}

struct FileWriteCtx {
    FILE* file = nullptr;
    bool ioError = false;
    std::string headSample;
};

size_t writeFileCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    FileWriteCtx* ctx = static_cast<FileWriteCtx*>(userdata);
    size_t total = size * nmemb;
    if (!ctx || !ctx->file) return 0;
    if (total == 0) return 0;
    if (ctx->headSample.size() < 64) {
        size_t take = std::min<size_t>(64 - ctx->headSample.size(), total);
        ctx->headSample.append(ptr, take);
    }
    size_t written = fwrite(ptr, 1, total, ctx->file);
    if (written != total) ctx->ioError = true;
    return written;
}

void configureCurlCommon(CURL* curl, const std::string& url, XferCtx* xfer, bool useRomfsCa) {
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, Updater::kUserAgent);
    // Worker std::thread safety: never use POSIX signals for DNS/timeouts.
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    // Restrict initial connection and GitHub 302 CDN redirects strictly to HTTPS.
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);

    // Strictly verify TLS peer certificate and hostname.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (useRomfsCa) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, Updater::kCaBundlePath);
    } else {
        curl_easy_setopt(curl, CURLOPT_CAINFO, nullptr);
    }

    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, xfer);
}

UpdateErr classifyCurlError(CURLcode res, long httpCode, const std::string& effectiveUrl,
                            int* outHttpCode) {
    if (outHttpCode) *outHttpCode = 0;
    if (res == CURLE_ABORTED_BY_CALLBACK) return UpdateErr::Cancelled;

    // Redirected away from GitHub/githubusercontent -> ISP captive portal / isolir hijack.
    if (!effectiveUrl.empty() && !isGenuineGithubHost(effectiveUrl)) {
        return UpdateErr::IsolirOrSsl;
    }

    // SSL peer verification failure, clock out of sync, or SSL MITM / captive portal.
    // Note: in libcurl, CURLE_SSL_CACERT is an alias of CURLE_PEER_FAILED_VERIFICATION (60).
    if (res == CURLE_PEER_FAILED_VERIFICATION || res == CURLE_SSL_CACERT_BADFILE ||
        res == CURLE_SSL_CONNECT_ERROR || res == CURLE_SSL_CERTPROBLEM ||
        res == CURLE_SSL_CIPHER || res == CURLE_SSL_ISSUER_ERROR ||
        res == CURLE_SSL_PINNEDPUBKEYNOTMATCH || res == CURLE_SSL_INVALIDCERTSTATUS ||
        res == CURLE_TOO_MANY_REDIRECTS) {
        return UpdateErr::IsolirOrSsl;
    }

    // DNS resolution error / blocked by router, Pi-hole, or Switch DNS config.
    if (res == CURLE_COULDNT_RESOLVE_HOST || res == CURLE_COULDNT_RESOLVE_PROXY) {
        return UpdateErr::DnsError;
    }

    // Connection dropped, no internet route, or operation timed out.
    if (res == CURLE_OPERATION_TIMEDOUT || res == CURLE_COULDNT_CONNECT ||
        res == CURLE_RECV_ERROR || res == CURLE_SEND_ERROR || res == CURLE_GOT_NOTHING) {
        return UpdateErr::Timeout;
    }

    // Genuine HTTP error returned by GitHub (e.g., HTTP 404, 429, 500-504).
    if ((res == CURLE_HTTP_RETURNED_ERROR || httpCode >= 400) && httpCode > 0 &&
        (effectiveUrl.empty() || isGenuineGithubHost(effectiveUrl))) {
        if (outHttpCode) *outHttpCode = (int)httpCode;
        return UpdateErr::GithubHttp;
    }

    return UpdateErr::Timeout;
}

std::string formatTechDetail(CURLcode res, long httpCode, const std::string& effectiveUrl,
                             const std::string& contextName) {
    char buf[160];
    std::string host = extractHostLower(effectiveUrl);
    if (!effectiveUrl.empty() && !isGenuineGithubHost(effectiveUrl)) {
        std::snprintf(buf, sizeof(buf), "%s \xE2\x80\xA2 Redirect -> %s (CURL %d)",
                      contextName.c_str(), host.empty() ? "non-github" : host.c_str(), (int)res);
    } else if (httpCode >= 400) {
        std::snprintf(buf, sizeof(buf), "%s \xE2\x80\xA2 HTTP %ld (CURL %d)", contextName.c_str(),
                      httpCode, (int)res);
    } else {
        std::snprintf(buf, sizeof(buf), "%s \xE2\x80\xA2 CURL %d: %s", contextName.c_str(),
                      (int)res, curl_easy_strerror(res));
    }
    return buf;
}

} // namespace

// ---------------------------------------------------------------- Updater

void Updater::init(const std::string& selfNroPath) {
    selfNroPath_ = updater_util::normalizeSelfNroPath(selfNroPath.c_str());
    useRomfsCa_.store(fsx::isFile(kCaBundlePath), std::memory_order_relaxed);
    socketOk_ = R_SUCCEEDED(socketInitializeDefault());
    if (socketOk_) {
        curlOk_ = (curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    }
}

void Updater::shutdown() {
    cancel_.store(true, std::memory_order_relaxed);
    if (worker_.joinable()) {
        worker_.join();
    }
    if (curlOk_) {
        curl_global_cleanup();
        curlOk_ = false;
    }
    if (socketOk_) {
        socketExit();
        socketOk_ = false;
    }
}

void Updater::joinFinishedWorker() {
    if (!busy_.load(std::memory_order_acquire) && worker_.joinable()) {
        worker_.join();
    }
}

void Updater::requestCancel() {
    if (busy_.load(std::memory_order_acquire)) {
        cancel_.store(true, std::memory_order_relaxed);
    }
}

bool Updater::consumeRevalidate() {
    return needsRevalidate_.exchange(false, std::memory_order_acq_rel);
}

UpdateItemState Updater::computeItemState(const UpdateItem& it, bool selfUpdated) {
    if (!it.hasRelease || it.remoteVersion.empty()) return UpdateItemState::NoRelease;
    if (it.isLauncher) {
        if (selfUpdated) return UpdateItemState::RestartRequired;
        return updater_util::semverCompare(it.localVersion, it.remoteVersion) < 0
                   ? UpdateItemState::UpdateAvailable
                   : UpdateItemState::UpToDate;
    }
    if (!it.installed) return UpdateItemState::NotInstalled;
    if (it.localVersion.empty() ||
        updater_util::semverCompare(it.localVersion, it.remoteVersion) < 0) {
        return UpdateItemState::UpdateAvailable;
    }
    return UpdateItemState::UpToDate;
}

void Updater::recomputeStatesLocked() {
    const bool su = selfUpdated_.load(std::memory_order_relaxed);
    int count = 0;
    for (UpdateItem& it : items_) {
        it.state = computeItemState(it, su);
        if (it.state == UpdateItemState::UpdateAvailable ||
            it.state == UpdateItemState::RestartRequired) {
            ++count;
        }
    }
    availCount_.store(count, std::memory_order_relaxed);
}

void Updater::syncLocalStates(const GameRegistry& games) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (UpdateItem& it : items_) {
        if (it.isLauncher) {
            it.localVersion = GL_VERSION_STR;
            it.installed = true;
            continue;
        }
        if (it.gameIndex >= 0 && (size_t)it.gameIndex < games.count()) {
            const GameState& st = games.state((size_t)it.gameIndex);
            it.installed = st.vanillaPresent;
            it.localVersion = st.version;
        }
    }
    recomputeStatesLocked();
}

bool Updater::gameHasUpdate(int gameIdx, std::string* outRemoteVer) const {
    if (gameIdx < 0) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const UpdateItem& it : items_) {
        if (!it.isLauncher && it.gameIndex == gameIdx) {
            if (it.state == UpdateItemState::UpdateAvailable) {
                if (outRemoteVer) *outRemoteVer = it.remoteVersion;
                return true;
            }
            return false;
        }
    }
    return false;
}

void Updater::snapshot(UpdateProgress& outProg, std::vector<UpdateItem>& outItems) const {
    outProg.phase = static_cast<UpdatePhase>(phase_.load(std::memory_order_relaxed));
    outProg.err = static_cast<UpdateErr>(err_.load(std::memory_order_relaxed));
    outProg.httpCode = httpCode_.load(std::memory_order_relaxed);
    outProg.busy = busy_.load(std::memory_order_acquire);
    outProg.hasManifest = hasManifest_.load(std::memory_order_acquire);
    outProg.activeItem = activeItem_.load(std::memory_order_relaxed);
    outProg.fileIndex = fileIndex_.load(std::memory_order_relaxed);
    outProg.fileCount = fileCount_.load(std::memory_order_relaxed);
    outProg.bytesNow = bytesNow_.load(std::memory_order_relaxed);
    outProg.bytesTotal = bytesTotal_.load(std::memory_order_relaxed);
    outProg.speedBps = speedBps_.load(std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(mutex_);
    outProg.currentFile = currentFile_;
    outProg.detail = detail_;
    outProg.updatedAt = updatedAt_;
    outItems = items_;
}

bool Updater::startCheck(const std::string& manifestUrl, const GameRegistry& games) {
    if (busy_.load(std::memory_order_acquire)) return false;
    joinFinishedWorker();

    std::vector<LocalGameSnap> snaps;
    snaps.reserve(games.count());
    for (size_t i = 0; i < games.count(); ++i) {
        const GameDef& d = games.def(i);
        const GameState& s = games.state(i);
        if (!d.otaManaged) continue; // installed by hand: no official binary to offer
        LocalGameSnap gs;
        gs.gameIndex = (int)i;
        gs.id = d.id;
        gs.title = d.title;
        gs.channel = d.channel;
        gs.localVersion = s.version;
        gs.symbolsFile = d.symbolsFile;
        gs.installed = s.vanillaPresent;
        gs.futureSlot = d.futureSlot;
        snaps.push_back(std::move(gs));
    }

    cancel_.store(false, std::memory_order_relaxed);
    err_.store(static_cast<int>(UpdateErr::None), std::memory_order_relaxed);
    httpCode_.store(0, std::memory_order_relaxed);
    activeItem_.store(-1, std::memory_order_relaxed);
    fileIndex_.store(0, std::memory_order_relaxed);
    fileCount_.store(0, std::memory_order_relaxed);
    bytesNow_.store(0, std::memory_order_relaxed);
    bytesTotal_.store(0, std::memory_order_relaxed);
    speedBps_.store(0, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        currentFile_ = "manifest.json";
        detail_.clear();
    }

    phase_.store(static_cast<int>(UpdatePhase::CheckingManifest), std::memory_order_relaxed);
    busy_.store(true, std::memory_order_release);

    worker_ = std::thread(&Updater::runCheckWorker, this, manifestUrl, std::move(snaps));
    return true;
}

bool Updater::startInstall(int itemIndex) {
    if (busy_.load(std::memory_order_acquire)) return false;
    joinFinishedWorker();

    UpdateItem target;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (itemIndex < 0 || (size_t)itemIndex >= items_.size()) return false;
        target = items_[(size_t)itemIndex];
    }
    if (!target.hasRelease || target.artifacts.empty()) return false;

    cancel_.store(false, std::memory_order_relaxed);
    err_.store(static_cast<int>(UpdateErr::None), std::memory_order_relaxed);
    httpCode_.store(0, std::memory_order_relaxed);
    activeItem_.store(itemIndex, std::memory_order_relaxed);
    fileIndex_.store(1, std::memory_order_relaxed);
    fileCount_.store((int)target.artifacts.size(), std::memory_order_relaxed);
    bytesNow_.store(0, std::memory_order_relaxed);
    bytesTotal_.store(0, std::memory_order_relaxed);
    speedBps_.store(0, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        currentFile_ = target.artifacts[0].name;
        detail_.clear();
    }

    phase_.store(static_cast<int>(UpdatePhase::Downloading), std::memory_order_relaxed);
    busy_.store(true, std::memory_order_release);

    worker_ = std::thread(&Updater::runInstallWorker, this, std::move(target));
    return true;
}

void Updater::runCheckWorker(std::string manifestUrl, std::vector<LocalGameSnap> localGames) {
    auto finishError = [&](UpdateErr e, const std::string& det, int hCode = 0) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            detail_ = det;
        }
        httpCode_.store(hCode, std::memory_order_relaxed);
        err_.store(static_cast<int>(e), std::memory_order_relaxed);
        phase_.store(static_cast<int>(e == UpdateErr::Cancelled ? UpdatePhase::Cancelled
                                                                : UpdatePhase::Error),
                     std::memory_order_relaxed);
        busy_.store(false, std::memory_order_release);
    };

    if (!updater_util::isAllowedGithubUrl(manifestUrl)) {
        finishError(UpdateErr::PolicyBlocked, "manifest_url");
        return;
    }

    // Pre-flight Wi-Fi check via libnx nifm before opening any HTTP connection.
    std::string wifiTech;
    if (!sys::checkWifiOnline(&wifiTech)) {
        finishError(UpdateErr::WifiOffline, wifiTech);
        return;
    }

    if (!socketOk_ || !curlOk_) {
        finishError(UpdateErr::WifiOffline, "socketInitializeDefault failed");
        return;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        finishError(UpdateErr::WifiOffline, "curl_easy_init failed");
        return;
    }

    std::string body;
    body.reserve(8192);
    MemWriteCtx memCtx{&body, kMaxManifestBytes};
    XferCtx xfer{&cancel_, &bytesNow_, &bytesTotal_, &speedBps_};

    bool tryCa = useRomfsCa_.load(std::memory_order_relaxed);
    configureCurlCommon(curl, manifestUrl, &xfer, tryCa);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeMemCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &memCtx);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);

    CURLcode res = curl_easy_perform(curl);
    // If an emulator's HLE stub does not implement sslContextImportServerPki (CURLE_SSL_CACERT_BADFILE),
    // retry once using HorizonOS's built-in SSL trust store while keeping VERIFYPEER=1 and VERIFYHOST=2.
    if (res == CURLE_SSL_CACERT_BADFILE && tryCa && !cancel_.load(std::memory_order_relaxed)) {
        useRomfsCa_.store(false, std::memory_order_relaxed);
        body.clear();
        configureCurlCommon(curl, manifestUrl, &xfer, false);
        res = curl_easy_perform(curl);
    }

    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    const char* effUrlPtr = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrlPtr);
    std::string effectiveUrl = effUrlPtr ? effUrlPtr : "";
    const char* ctPtr = nullptr;
    curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ctPtr);
    std::string contentType = ctPtr ? ctPtr : "";
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        int ghHttp = 0;
        UpdateErr ue = classifyCurlError(res, httpCode, effectiveUrl, &ghHttp);
        finishError(ue, formatTechDetail(res, httpCode, effectiveUrl, "manifest.json"), ghHttp);
        return;
    }

    if (!effectiveUrl.empty() && !isGenuineGithubHost(effectiveUrl)) {
        finishError(UpdateErr::IsolirOrSsl,
                    "manifest.json \xE2\x80\xA2 Captive redirect -> " + extractHostLower(effectiveUrl));
        return;
    }

    if (looksLikeHtmlResponse(contentType, body)) {
        finishError(UpdateErr::IsolirOrSsl,
                    "manifest.json \xE2\x80\xA2 Received HTML page instead of JSON (Captive Portal / Isolir)");
        return;
    }

    json_error_t jerr;
    json_t* root = json_loadb(body.data(), body.size(), 0, &jerr);
    if (!root || !json_is_object(root)) {
        if (root) json_decref(root);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "manifest.json \xE2\x80\xA2 JSON line %d", jerr.line);
        finishError(UpdateErr::BadManifest, buf);
        return;
    }

    json_t* schemaVal = json_object_get(root, "schema_version");
    int schema = (schemaVal && json_is_integer(schemaVal)) ? (int)json_integer_value(schemaVal) : 0;
    if (schema != 1) {
        json_decref(root);
        finishError(UpdateErr::BadManifest, "schema_version != 1");
        return;
    }

    std::string updatedAt = jStr(root, "updated_at", "");
    std::vector<UpdateItem> parsed;

    // 1. Launcher self-update entry
    json_t* jLauncher = json_object_get(root, "launcher");
    if (jLauncher && json_is_object(jLauncher)) {
        std::string ver = jStr(jLauncher, "version", "");
        std::string url = jStr(jLauncher, "nro_url", "");
        std::string sha = jStr(jLauncher, "nro_sha256", "");
        if (!ver.empty() && !url.empty()) {
            if (!updater_util::isAllowedGithubUrl(url) ||
                !updater_util::isAllowedDestPath(selfNroPath_)) {
                json_decref(root);
                finishError(UpdateErr::PolicyBlocked, "launcher.nro_url");
                return;
            }
            UpdateItem self;
            self.isLauncher = true;
            self.gameIndex = -1;
            self.id = "launcher";
            self.title = "GantonLauncher";
            self.channel = "HUB";
            self.localVersion = GL_VERSION_STR;
            self.remoteVersion = ver;
            self.changelog = jStr(jLauncher, "changelog_short",
                                  "GantonLauncher Project Hub (GPL-3.0, Strictly BYOA).");
            self.installed = true;
            self.hasRelease = true;

            ArtifactSpec a;
            a.name = basenameOf(selfNroPath_);
            a.dest = selfNroPath_;
            a.url = url;
            a.sha256 = sha;
            a.optional = false;
            self.artifacts.push_back(std::move(a));
            parsed.push_back(std::move(self));
        }
    }

    // 2. OTA-managed games matched against the local GameRegistry
    json_t* jGames = json_object_get(root, "games");
    for (const LocalGameSnap& lg : localGames) {
        UpdateItem item;
        item.isLauncher = false;
        item.gameIndex = lg.gameIndex;
        item.id = lg.id;
        item.title = lg.title;
        item.channel = lg.channel;
        item.localVersion = lg.localVersion;
        item.installed = lg.installed;
        item.symbolsPath = lg.symbolsFile;
        item.hasRelease = false;

        if (jGames && json_is_array(jGames)) {
            size_t n = json_array_size(jGames);
            for (size_t k = 0; k < n; ++k) {
                json_t* gObj = json_array_get(jGames, k);
                if (!gObj || !json_is_object(gObj)) continue;
                if (lg.id != jStr(gObj, "id", "")) continue;

                json_t* jLatest = json_object_get(gObj, "latest");
                if (jLatest && json_is_object(jLatest)) {
                    item.remoteVersion = jStr(jLatest, "version", "");
                    std::string ch = jStr(jLatest, "channel", "");
                    if (!ch.empty()) item.channel = ch;
                    item.changelog = jStr(jLatest, "changelog_short", "");

                    json_t* jArts = json_object_get(jLatest, "artifacts");
                    if (jArts && json_is_array(jArts)) {
                        size_t an = json_array_size(jArts);
                        for (size_t ai = 0; ai < an; ++ai) {
                            json_t* aObj = json_array_get(jArts, ai);
                            if (!aObj || !json_is_object(aObj)) continue;
                            ArtifactSpec as;
                            as.dest = jStr(aObj, "dest", "");
                            as.name = jStr(aObj, "name", "");
                            if (as.name.empty()) as.name = basenameOf(as.dest);
                            as.url = jStr(aObj, "url", "");
                            as.sha256 = jStr(aObj, "sha256", "");
                            as.optional = jBool(aObj, "optional", false);

                            if (!updater_util::isAllowedGithubUrl(as.url) ||
                                !updater_util::isAllowedDestPath(as.dest)) {
                                json_decref(root);
                                finishError(UpdateErr::PolicyBlocked, as.name);
                                return;
                            }
                            item.artifacts.push_back(std::move(as));
                        }
                    }
                    item.hasRelease = !item.remoteVersion.empty() && !item.artifacts.empty();
                }
                break;
            }
        }
        parsed.push_back(std::move(item));
    }

    json_decref(root);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        items_ = std::move(parsed);
        updatedAt_ = std::move(updatedAt);
        currentFile_.clear();
        detail_.clear();
        recomputeStatesLocked();
    }

    hasManifest_.store(true, std::memory_order_release);
    httpCode_.store(0, std::memory_order_relaxed);
    err_.store(static_cast<int>(UpdateErr::None), std::memory_order_relaxed);
    phase_.store(static_cast<int>(UpdatePhase::Ready), std::memory_order_relaxed);
    busy_.store(false, std::memory_order_release);
}

void Updater::runInstallWorker(UpdateItem item) {
    std::vector<sha256::SwapItem> allTemps;
    allTemps.reserve(item.artifacts.size());
    for (const ArtifactSpec& a : item.artifacts) {
        allTemps.push_back({a.dest + ".tmp", a.dest, a.sha256});
    }

    auto finishError = [&](UpdateErr e, const std::string& det, int hCode = 0) {
        sha256::cleanupTemps(allTemps);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            detail_ = det;
        }
        httpCode_.store(hCode, std::memory_order_relaxed);
        err_.store(static_cast<int>(e), std::memory_order_relaxed);
        phase_.store(static_cast<int>(e == UpdateErr::Cancelled ? UpdatePhase::Cancelled
                                                                : UpdatePhase::Error),
                     std::memory_order_relaxed);
        busy_.store(false, std::memory_order_release);
    };

    // Pre-flight Wi-Fi check via libnx nifm before downloading release binaries.
    std::string wifiTech;
    if (!sys::checkWifiOnline(&wifiTech)) {
        finishError(UpdateErr::WifiOffline, wifiTech);
        return;
    }

    if (!socketOk_ || !curlOk_) {
        finishError(UpdateErr::WifiOffline, "socketInitializeDefault failed");
        return;
    }

    // Upfront policy & SHA-256 format validation before downloading a single byte.
    for (const ArtifactSpec& a : item.artifacts) {
        if (!updater_util::isAllowedGithubUrl(a.url) ||
            !updater_util::isAllowedDestPath(a.dest)) {
            finishError(UpdateErr::PolicyBlocked, a.name);
            return;
        }
        if (!sha256::isValidHex64(a.sha256)) {
            finishError(UpdateErr::InvalidChecksum, a.name);
            return;
        }
    }

    std::vector<sha256::SwapItem> commitItems;
    commitItems.reserve(item.artifacts.size());
    bool optionalSymbolsSkipped404 = false;

    for (size_t i = 0; i < item.artifacts.size(); ++i) {
        if (cancel_.load(std::memory_order_relaxed)) {
            finishError(UpdateErr::Cancelled, "");
            return;
        }

        const ArtifactSpec& art = item.artifacts[i];
        const std::string tmpPath = art.dest + ".tmp";

        fileIndex_.store((int)i + 1, std::memory_order_relaxed);
        bytesNow_.store(0, std::memory_order_relaxed);
        bytesTotal_.store(0, std::memory_order_relaxed);
        speedBps_.store(0, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            currentFile_ = art.name;
        }

        std::string dir = parentDirOf(art.dest);
        if (!dir.empty() && !fsx::mkdirs(dir)) {
            finishError(UpdateErr::WriteFailed, dir);
            return;
        }

        remove(tmpPath.c_str());

        std::vector<char> ioBuf(64 * 1024);
        FILE* f = fopen(tmpPath.c_str(), "wb");
        if (!f) {
            finishError(UpdateErr::WriteFailed, art.name);
            return;
        }
        setvbuf(f, ioBuf.data(), _IOFBF, ioBuf.size());

        CURL* curl = curl_easy_init();
        if (!curl) {
            fclose(f);
            finishError(UpdateErr::WifiOffline, "curl_easy_init failed");
            return;
        }

        FileWriteCtx fctx{f, false, {}};
        XferCtx xfer{&cancel_, &bytesNow_, &bytesTotal_, &speedBps_};
        bool tryCa = useRomfsCa_.load(std::memory_order_relaxed);
        configureCurlCommon(curl, art.url, &xfer, tryCa);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fctx);

        CURLcode res = curl_easy_perform(curl);
        if (res == CURLE_SSL_CACERT_BADFILE && tryCa && !cancel_.load(std::memory_order_relaxed)) {
            useRomfsCa_.store(false, std::memory_order_relaxed);
            std::fseek(f, 0, SEEK_SET);
            fctx.ioError = false;
            fctx.headSample.clear();
            configureCurlCommon(curl, art.url, &xfer, false);
            res = curl_easy_perform(curl);
        }

        long httpCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        const char* effUrlPtr = nullptr;
        curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrlPtr);
        std::string effectiveUrl = effUrlPtr ? effUrlPtr : "";
        const char* ctPtr = nullptr;
        curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ctPtr);
        std::string contentType = ctPtr ? ctPtr : "";
        curl_easy_cleanup(curl);

        bool flushOk = (fflush(f) == 0);
        bool closeOk = (fclose(f) == 0);

        if (res != CURLE_OK) {
            remove(tmpPath.c_str());
            if (art.optional && httpCode == 404 && isGenuineGithubHost(effectiveUrl) &&
                !cancel_.load(std::memory_order_relaxed)) {
                if (!item.symbolsPath.empty() && art.dest == item.symbolsPath) {
                    optionalSymbolsSkipped404 = true;
                }
                continue;
            }
            int ghHttp = 0;
            UpdateErr ue = classifyCurlError(res, httpCode, effectiveUrl, &ghHttp);
            finishError(ue, formatTechDetail(res, httpCode, effectiveUrl, art.name), ghHttp);
            return;
        }

        if (!effectiveUrl.empty() && !isGenuineGithubHost(effectiveUrl)) {
            remove(tmpPath.c_str());
            finishError(UpdateErr::IsolirOrSsl,
                        art.name + " \xE2\x80\xA2 Captive redirect -> " + extractHostLower(effectiveUrl));
            return;
        }

        if (looksLikeHtmlResponse(contentType, fctx.headSample)) {
            remove(tmpPath.c_str());
            finishError(UpdateErr::IsolirOrSsl,
                        art.name + " \xE2\x80\xA2 Received HTML page instead of binary (Captive Portal / Isolir)");
            return;
        }

        if (fctx.ioError || !flushOk || !closeOk) {
            finishError(UpdateErr::WriteFailed, art.name);
            return;
        }

        commitItems.push_back({tmpPath, art.dest, art.sha256});
    }

    if (commitItems.empty()) {
        finishError(UpdateErr::GithubHttp, item.title + " \xE2\x80\xA2 HTTP 404", 404);
        return;
    }

    if (cancel_.load(std::memory_order_relaxed)) {
        finishError(UpdateErr::Cancelled, "");
        return;
    }

    // Stream-verify SHA-256 of ALL downloaded .tmp files and commit transactionally.
    phase_.store(static_cast<int>(UpdatePhase::Verifying), std::memory_order_relaxed);
    speedBps_.store(0, std::memory_order_relaxed);

    int failedIdx = -1;
    sha256::SwapErr sw = sha256::commitVerifiedUnit(commitItems, &failedIdx);
    if (sw != sha256::SwapErr::Ok) {
        std::string badName =
            (failedIdx >= 0 && (size_t)failedIdx < commitItems.size())
                ? basenameOf(commitItems[(size_t)failedIdx].destPath)
                : item.title;
        UpdateErr ue = UpdateErr::WriteFailed;
        if (sw == sha256::SwapErr::InvalidChecksum) ue = UpdateErr::InvalidChecksum;
        else if (sw == sha256::SwapErr::ChecksumMismatch) ue = UpdateErr::ChecksumMismatch;
        finishError(ue, badName);
        return;
    }

    // Paired symbol safety: if a release omitted optional `gta_sa.elf.symbols.txt` (HTTP 404),
    // retire any stale local symbols file so mismatched symbols can never break ASI mods.
    if (optionalSymbolsSkipped404 && !item.symbolsPath.empty() &&
        fsx::exists(item.symbolsPath)) {
        std::string stale = item.symbolsPath + ".stale";
        remove(stale.c_str());
        if (rename(item.symbolsPath.c_str(), stale.c_str()) != 0) {
            remove(item.symbolsPath.c_str());
        }
    }

    if (item.isLauncher) {
        selfUpdated_.store(true, std::memory_order_relaxed);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        int active = activeItem_.load(std::memory_order_relaxed);
        if (active >= 0 && (size_t)active < items_.size()) {
            if (!item.isLauncher) {
                items_[(size_t)active].installed = true;
                items_[(size_t)active].localVersion = item.remoteVersion;
            }
        }
        currentFile_.clear();
        detail_ = item.title + " v" + item.remoteVersion;
        recomputeStatesLocked();
    }

    needsRevalidate_.store(true, std::memory_order_release);
    httpCode_.store(0, std::memory_order_relaxed);
    err_.store(static_cast<int>(UpdateErr::None), std::memory_order_relaxed);
    phase_.store(static_cast<int>(UpdatePhase::Completed), std::memory_order_relaxed);
    busy_.store(false, std::memory_order_release);
}
