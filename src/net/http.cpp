// SPDX-License-Identifier: GPL-3.0-or-later
#include "net/http.hpp"

#include "net/updater.hpp"
#include "util/fs.hpp"

#include <curl/curl.h>

#include <cstring>

namespace http {

namespace {

constexpr int kMaxRedirects = 4;

struct Sink {
    const Request* req = nullptr;
    CURL* curl = nullptr;
    size_t total = 0;
    bool tooLarge = false;
    bool ioError = false;
};

size_t onBody(char* data, size_t size, size_t nmemb, void* user) {
    Sink* k = static_cast<Sink*>(user);
    const size_t n = size * nmemb;
    long status = 0;
    curl_easy_getinfo(k->curl, CURLINFO_RESPONSE_CODE, &status);
    if (status >= 300 && status < 400) return n; // a redirect's own page is not the picture
    if (n > k->req->maxBytes - k->total) {
        k->tooLarge = true;
        return 0;
    }
    if (k->req->body) {
        k->req->body->append(data, n);
    } else if (fwrite(data, 1, n, k->req->file) != n) {
        k->ioError = true;
        return 0;
    }
    k->total += n;
    return n;
}

int onProgress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    const Request* q = static_cast<const Request*>(user);
    if (q->cancel && q->cancel->load(std::memory_order_relaxed)) return 1;
    if (q->bytesNow) q->bytesNow->store((int64_t)now, std::memory_order_relaxed);
    if (q->bytesTotal) q->bytesTotal->store((int64_t)total, std::memory_order_relaxed);
    return 0;
}

// One request without following redirects; `next` receives the redirect target, if any.
Response getOnce(const Request& req, const std::string& url, std::string& next) {
    Response out;
    // Some emulators cannot import a CA bundle; fall back to the console's own trust store.
    static std::atomic<bool> useBundle{true};

    CURLcode res = CURLE_OK;
    Sink sink;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const bool bundle = useBundle.load(std::memory_order_relaxed) &&
                            fsx::isFile(Updater::kCaBundlePath);
        CURL* c = curl_easy_init();
        if (!c) {
            out.fail = Fail::Network;
            return out;
        }
        sink = Sink{};
        sink.req = &req;
        sink.curl = c;

        curl_slist* headers = nullptr;
        if (!req.bearer.empty()) {
            headers = curl_slist_append(headers, ("Authorization: Bearer " + req.bearer).c_str());
            headers = curl_slist_append(headers, "Accept: application/json");
            curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
        }
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(c, CURLOPT_USERAGENT,
                         req.userAgent ? req.userAgent : Updater::kUserAgent);
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
        if (bundle) curl_easy_setopt(c, CURLOPT_CAINFO, Updater::kCaBundlePath);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, req.timeoutSec);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 512L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 15L);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, (void*)&req);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onBody);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);

        res = curl_easy_perform(c);
        out.status = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out.status);
        curl_off_t retryAfter = 0;
        curl_easy_getinfo(c, CURLINFO_RETRY_AFTER, &retryAfter);
        out.retryAfterSec = (long)(retryAfter < 0 ? 0 : (retryAfter > 3600 ? 3600 : retryAfter));
        char* target = nullptr;
        next.clear();
        if (curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &target) == CURLE_OK && target) next = target;
        curl_easy_cleanup(c);
        curl_slist_free_all(headers);

        if (res == CURLE_SSL_CACERT_BADFILE && bundle) {
            useBundle.store(false, std::memory_order_relaxed);
            continue;
        }
        break;
    }

    if (res == CURLE_OK) return out;
    if (sink.tooLarge) out.fail = Fail::TooLarge;
    else if (sink.ioError) out.fail = Fail::Write;
    else if (res == CURLE_ABORTED_BY_CALLBACK) out.fail = Fail::Cancelled;
    else if (res == CURLE_COULDNT_RESOLVE_HOST || res == CURLE_COULDNT_RESOLVE_PROXY) out.fail = Fail::Dns;
    else if (res == CURLE_PEER_FAILED_VERIFICATION || res == CURLE_SSL_CACERT_BADFILE ||
             res == CURLE_SSL_CONNECT_ERROR || res == CURLE_SSL_CERTPROBLEM ||
             res == CURLE_SSL_CIPHER || res == CURLE_SSL_ISSUER_ERROR) out.fail = Fail::Tls;
    else out.fail = Fail::Network;
    return out;
}

} // namespace

Response get(const Request& req) {
    Response out;
    if ((req.body == nullptr) == (req.file == nullptr)) {
        out.fail = Fail::Write;
        return out;
    }
    // Hard stop: the key may only travel to the SteamGridDB API itself, and never along a redirect.
    if (!req.bearer.empty() &&
        (req.redirectDomains ||
         req.url.compare(0, std::strlen(kBearerPrefix), kBearerPrefix) != 0)) {
        out.fail = Fail::Blocked;
        return out;
    }

    std::string url = req.url;
    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        std::string next;
        out = getOnce(req, url, next);
        if (out.fail != Fail::None || !req.redirectDomains || next.empty()) return out;
        url = safeRedirect(next, req.redirectDomains);
        if (url.empty()) break;
    }
    out.fail = Fail::Blocked; // left the allowed domains, or went round in circles
    return out;
}

} // namespace http
