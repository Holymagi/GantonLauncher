// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <string_view>

// Pure URL checks with no I/O, so they can also be executed by the compiler in tests.
namespace http {

inline char asciiLower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

// Percent-encodes everything except unreserved characters ("3DX+" -> "3DX%2B").
inline std::string escape(const std::string& s) {
    const char* const kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (char ch : s) {
        const char l = asciiLower(ch);
        if ((l >= 'a' && l <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
            ch == '.' || ch == '~') {
            out += ch;
        } else {
            const unsigned c = (unsigned char)ch;
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

// True for plain https URLs on `domain` or one of its subdomains (no user info, no port, no odd
// characters).
inline bool isHttpsWithin(const std::string& url, std::string_view domain) {
    const std::string_view scheme = "https://";
    if (url.size() > 1024 || url.compare(0, scheme.size(), scheme) != 0) return false;
    for (char ch : url) {
        const unsigned char c = (unsigned char)ch;
        if (c <= 0x20 || c >= 0x7f || c == '@' || c == '\\') return false;
    }
    const size_t end = url.find_first_of("/:?#", scheme.size());
    if (end == std::string::npos || url[end] != '/') return false;
    std::string host = url.substr(scheme.size(), end - scheme.size());
    for (char& c : host) c = asciiLower(c);

    const size_t n = domain.size();
    if (host == domain) return true;
    return host.size() > n + 1 && host.compare(host.size() - n, n, domain) == 0 &&
           host[host.size() - n - 1] == '.';
}

// Next hop of a redirect, or an empty string if it leaves `domains` (null-terminated list).
// Plain http targets are upgraded: nothing is ever fetched unencrypted.
inline std::string safeRedirect(std::string location, const char* const* domains) {
    if (location.compare(0, 7, "http://") == 0) location.insert(4, 1, 's');
    for (; domains && *domains; ++domains) {
        if (isHttpsWithin(location, *domains)) return location;
    }
    return {};
}

} // namespace http
