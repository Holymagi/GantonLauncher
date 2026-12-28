// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

// Small HTTPS GET helper for artwork. It relies on the socket/curl setup owned by Updater, never
// follows redirects, always verifies TLS and never prints URLs, headers or the API key.
namespace http {

struct Request {
    std::string url;
    // Sent as "Authorization: Bearer" and only ever to kBearerPrefix; any other URL is refused.
    std::string bearer;
    std::string* body = nullptr;   // exactly one of body / file receives the response
    FILE* file = nullptr;
    size_t maxBytes = 512 * 1024;
    long timeoutSec = 30;
    const std::atomic<bool>* cancel = nullptr;
    std::atomic<int64_t>* bytesNow = nullptr;
    std::atomic<int64_t>* bytesTotal = nullptr;
};

enum class Fail { None, Blocked, Cancelled, Dns, Tls, Network, TooLarge, Write };

struct Response {
    Fail fail = Fail::None;
    long status = 0;               // HTTP status, 0 when no response arrived
};

inline constexpr const char* kBearerPrefix = "https://www.steamgriddb.com/api/v2/";

Response get(const Request& req);

// Percent-encodes everything except unreserved characters ("3DX+" -> "3DX%2B").
std::string escape(const std::string& s);

// True for plain https URLs on `domain` or one of its subdomains (no user info, no odd characters).
bool isHttpsWithin(const std::string& url, const char* domain);

} // namespace http
