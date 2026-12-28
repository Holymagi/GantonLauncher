// SPDX-License-Identifier: GPL-3.0-or-later
#include "net/http.hpp"

#include "net/updater.hpp"
#include "util/fs.hpp"

#include <curl/curl.h>

#include <cctype>
#include <cstring>

namespace http {

namespace {

struct Sink {
    const Request* req = nullptr;
    size_t total = 0;
    bool tooLarge = false;
    bool ioError = false;
};

size_t onBody(char* data, size_t size, size_t nmemb, void* user) {
    Sink* k = static_cast<Sink*>(user);
    const size_t n = size * nmemb;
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

} // namespace

std::string escape(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c < 0x80 && std::isalnum(c)) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

bool isHttpsWithin(const std::string& url, const char* domain) {
    static const char kScheme[] = "https://";
    const size_t start = sizeof(kScheme) - 1;
    if (url.size() > 1024 || url.compare(0, start, kScheme) != 0) return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7f || c == '@' || c == '\\') return false;
    }
    size_t end = url.find_first_of("/:?#", start);
    if (end == std::string::npos || url[end] != '/') return false; // default port, explicit path
    std::string host = url.substr(start, end - start);
    for (char& c : host) c = (char)std::tolower((unsigned char)c);

    const size_t n = std::strlen(domain);
    if (host == domain) return true;
    return host.size() > n + 1 && host.compare(host.size() - n, n, domain) == 0 &&
           host[host.size() - n - 1] == '.';
}

Response get(const Request& req) {
    Response out;
    if ((req.body == nullptr) == (req.file == nullptr)) {
        out.fail = Fail::Write;
        return out;
    }
    // Hard stop: the key may only travel to the SteamGridDB API itself.
    if (!req.bearer.empty() &&
        req.url.compare(0, std::strlen(kBearerPrefix), kBearerPrefix) != 0) {
        out.fail = Fail::Blocked;
        return out;
    }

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

        curl_slist* headers = nullptr;
        if (!req.bearer.empty()) {
            headers = curl_slist_append(headers, ("Authorization: Bearer " + req.bearer).c_str());
            headers = curl_slist_append(headers, "Accept: application/json");
            curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
        }
        curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
        curl_easy_setopt(c, CURLOPT_USERAGENT, Updater::kUserAgent);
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

} // namespace http
