// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "net/url_rules.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

// Small HTTPS GET helper for artwork. It relies on the socket/curl setup owned by Updater, always
// verifies TLS and never prints URLs, headers or the API key. Redirects are refused unless the
// caller lists the domains they may lead to.
namespace http {

struct Request {
    std::string url;
    // Sent as "Authorization: Bearer" and only ever to kBearerPrefix; any other URL is refused.
    std::string bearer;
    std::string* body = nullptr;   // exactly one of body / file receives the response
    FILE* file = nullptr;
    size_t maxBytes = 512 * 1024;
    // Null-terminated list of domains a redirect may lead to. Never combined with `bearer`.
    const char* const* redirectDomains = nullptr;
    const char* userAgent = nullptr;   // nullptr = the launcher's normal one
    long timeoutSec = 30;
    const std::atomic<bool>* cancel = nullptr;
    std::atomic<int64_t>* bytesNow = nullptr;
    std::atomic<int64_t>* bytesTotal = nullptr;
};

enum class Fail { None, Blocked, Cancelled, Dns, Tls, Network, TooLarge, Write };

struct Response {
    Fail fail = Fail::None;
    long status = 0;               // HTTP status, 0 when no response arrived
    long retryAfterSec = 0;        // Retry-After header, 0 when absent
};

inline constexpr const char* kBearerPrefix = "https://www.steamgriddb.com/api/v2/";

Response get(const Request& req);

} // namespace http
