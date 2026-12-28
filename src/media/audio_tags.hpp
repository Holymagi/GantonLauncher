// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>

// Title / artist / album and embedded cover art from ID3v2, FLAC, Ogg Vorbis, Opus and WAV files.
// Every length is checked against the file size and the limits below before anything is read, so
// damaged files only ever yield empty results. The code is free of I/O calls: `Reader` provides
//     int64_t size() const;
//     bool readAt(int64_t offset, size_t n, std::string& out);   // exactly n bytes, or false
// which also lets the compiler execute the parsers in tests.
namespace tags {

inline constexpr int64_t kMaxPicture = 8 * 1024 * 1024;    // encoded cover, still JPEG / PNG
inline constexpr int64_t kMaxText = 4096;
inline constexpr int64_t kMaxComment = 12 * 1024 * 1024;   // Ogg covers are Base64 inside comments

struct Info {
    std::string title, artist, album;
    std::string albumArtist;
    std::string picture;          // encoded image file, empty = none
    bool frontCover = false;      // `picture` is marked as the front cover
};

// ---------------------------------------------------------------- Helpers

inline uint32_t u8(const std::string& s, size_t i) { return i < s.size() ? (unsigned char)s[i] : 0u; }
inline uint32_t be16(const std::string& s, size_t i) { return u8(s, i) << 8 | u8(s, i + 1); }
inline uint32_t be24(const std::string& s, size_t i) { return be16(s, i) << 8 | u8(s, i + 2); }
inline uint32_t be32(const std::string& s, size_t i) { return be16(s, i) << 16 | be16(s, i + 2); }
inline uint32_t le32(const std::string& s, size_t i) {
    return u8(s, i) | u8(s, i + 1) << 8 | u8(s, i + 2) << 16 | u8(s, i + 3) << 24;
}
inline uint32_t syncsafe32(const std::string& s, size_t i) {
    return (u8(s, i) & 127) << 21 | (u8(s, i + 1) & 127) << 14 | (u8(s, i + 2) & 127) << 7 |
           (u8(s, i + 3) & 127);
}

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline std::string lowered(std::string s) {
    for (char& c : s) c = lower(c);
    return s;
}

inline std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xC0 | cp >> 6);
        out += (char)(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | cp >> 12);
        out += (char)(0x80 | (cp >> 6 & 63));
        out += (char)(0x80 | (cp & 63));
    } else {
        out += (char)(0xF0 | cp >> 18);
        out += (char)(0x80 | (cp >> 12 & 63));
        out += (char)(0x80 | (cp >> 6 & 63));
        out += (char)(0x80 | (cp & 63));
    }
}

// First string of an ID3 text frame as UTF-8. Encodings: 0 Latin-1, 1 UTF-16+BOM, 2 UTF-16BE, 3 UTF-8.
inline std::string id3Text(const std::string& s, size_t pos, uint32_t enc) {
    std::string out;
    if (enc == 0 || enc == 3) {
        for (; pos < s.size() && s[pos] != '\0'; ++pos) {
            if (enc == 3) out += s[pos];
            else appendUtf8(out, u8(s, pos));
        }
        return trimmed(out);
    }
    bool little = false;
    if (enc == 1 && be16(s, pos) == 0xFFFE) little = true;
    if (be16(s, pos) == 0xFFFE || be16(s, pos) == 0xFEFF) pos += 2;
    auto unit = [&](size_t i) { return little ? u8(s, i) | u8(s, i + 1) << 8 : be16(s, i); };
    for (; pos + 1 < s.size(); pos += 2) {
        uint32_t c = unit(pos);
        if (c == 0) break;
        if (c >= 0xD800 && c < 0xDC00 && pos + 3 < s.size()) {
            const uint32_t d = unit(pos + 2);
            if (d >= 0xDC00 && d < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                pos += 2;
            }
        }
        if (c < 0xD800 || c > 0xDFFF) appendUtf8(out, c);
    }
    return trimmed(out);
}

inline bool isImageAt(const std::string& s, size_t i) {
    if (u8(s, i) == 0xFF && u8(s, i + 1) == 0xD8 && u8(s, i + 2) == 0xFF) return true;
    return s.compare(i, 4, "\x89PNG") == 0 ||
           (s.compare(i, 4, "RIFF") == 0 && i + 12 <= s.size() && s.compare(i + 8, 4, "WEBP") == 0);
}

// Keeps the front cover if the file has several pictures, otherwise the first one.
inline void offerPicture(Info& out, std::string data, bool front) {
    if (data.empty() || (int64_t)data.size() > kMaxPicture) return;
    if (!out.picture.empty() && (out.frontCover || !front)) return;
    out.picture = std::move(data);
    out.frontCover = front;
}

struct MemReader {
    const std::string& data;
    int64_t size() const { return (int64_t)data.size(); }
    bool readAt(int64_t off, size_t n, std::string& out) {
        if (off < 0 || off > size() || (int64_t)n > size() - off) return false;
        out = data.substr((size_t)off, n);
        return true;
    }
};

// ---------------------------------------------------------------- ID3v2.2 / 2.3 / 2.4

inline std::string undoUnsync(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        out += s[i];
        if (u8(s, i) == 0xFF && i + 1 < s.size() && s[i + 1] == '\0') ++i;
    }
    return out;
}

inline bool isFrameId(const std::string& s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (i >= s.size() || !((s[i] >= 'A' && s[i] <= 'Z') || isDigit(s[i]))) return false;
    }
    return true;
}

template <class Reader>
inline bool frameEndsCleanly(Reader& r, int64_t next, int64_t end) {
    std::string h;
    if (next == end) return true;
    if (next > end || !r.readAt(next, 4, h)) return next + 4 > end && next <= end;
    return u8(h, 0) == 0 || isFrameId(h, 4);
}

inline void readApic(const std::string& d, int ver, Info& out) {
    size_t p = 1; // text encoding byte
    if (ver == 2) {
        p += 3; // "JPG" / "PNG"
    } else {
        while (p < d.size() && d[p] != '\0') ++p;
        ++p;
    }
    const bool front = u8(d, p) == 3;
    ++p;
    if (p >= d.size()) return;
    // Descriptions are often written with the wrong terminator, so look for the image itself.
    const size_t stop = d.size() < p + 1024 ? d.size() : p + 1024;
    size_t at = p;
    while (at < stop && !isImageAt(d, at)) ++at;
    if (at < stop) offerPicture(out, d.substr(at), front);
}

template <class Reader>
inline void readId3Frames(Reader& r, int64_t pos, int64_t end, int ver, Info& out) {
    const int64_t head = ver == 2 ? 6 : 10;
    std::string h, d;
    for (int i = 0; i < 2048 && pos + head <= end; ++i) {
        if (!r.readAt(pos, (size_t)head, h) || !isFrameId(h, ver == 2 ? 3 : 4)) return;
        int64_t size = ver == 2 ? be24(h, 3) : be32(h, 4);
        if (ver == 4) {
            const int64_t safe = syncsafe32(h, 4);
            const bool plain = ((be32(h, 4) & 0x80808080u) != 0) ||
                               (safe != size && !frameEndsCleanly(r, pos + head + safe, end) &&
                                frameEndsCleanly(r, pos + head + size, end)); // old iTunes bug
            if (!plain) size = safe;
        }
        const int64_t body = pos + head;
        if (size > end - body) return;
        pos = body + size;

        const std::string id = h.substr(0, ver == 2 ? 3 : 4);
        std::string* text = nullptr;
        if (id == "TIT2" || id == "TT2") text = &out.title;
        else if (id == "TPE1" || id == "TP1") text = &out.artist;
        else if (id == "TALB" || id == "TAL") text = &out.album;
        else if (id == "TPE2" || id == "TP2") text = &out.albumArtist;
        const bool pic = id == "APIC" || id == "PIC";
        if ((!text && !pic) || size < 2) continue;

        const uint32_t flags = ver == 2 ? 0 : u8(h, 9);
        const uint32_t packed = ver == 3 ? 0xC0 : (ver == 4 ? 0x0C : 0); // compressed or encrypted
        if (flags & packed) continue;
        int64_t extra = 0;
        if (ver == 3 && (flags & 0x20)) extra = 1;
        if (ver == 4) extra = ((flags & 0x40) ? 1 : 0) + ((flags & 0x01) ? 4 : 0);
        if (size <= extra + 1) continue;
        size -= extra;
        if (pic ? size > kMaxPicture + 2048 : size > kMaxText) continue;
        if (!r.readAt(body + extra, (size_t)size, d)) return;
        if (ver == 4 && (flags & 0x02)) d = undoUnsync(d);
        if (text) {
            if (text->empty()) *text = id3Text(d, 1, u8(d, 0));
        } else {
            readApic(d, ver, out);
        }
    }
}

// Reads the tag at `base` and returns its total size, 0 if there is none.
template <class Reader>
inline int64_t readId3(Reader& r, int64_t base, Info& out) {
    std::string h;
    if (!r.readAt(base, 10, h) || h.compare(0, 3, "ID3") != 0) return 0;
    if (be32(h, 6) & 0x80808080u) return 0;
    const int ver = (int)u8(h, 3);
    const uint32_t flags = u8(h, 5);
    const int64_t len = syncsafe32(h, 6);
    const int64_t total = 10 + len + (ver == 4 && (flags & 0x10) ? 10 : 0);
    int64_t pos = base + 10;
    int64_t end = pos + len;
    if (end > r.size()) end = r.size();
    if (ver < 2 || ver > 4 || (ver == 2 && (flags & 0x40))) return total;

    auto skipExtended = [&](auto& src, int64_t p) {
        std::string e;
        if (ver == 2 || !(flags & 0x40) || !src.readAt(p, 4, e)) return p;
        return p + (ver == 3 ? 4 + (int64_t)be32(e, 0) : (int64_t)syncsafe32(e, 0));
    };
    if ((flags & 0x80) && ver < 4) {
        std::string raw;
        if (end - pos > kMaxComment || !r.readAt(pos, (size_t)(end - pos), raw)) return total;
        raw = undoUnsync(raw);
        MemReader m{raw};
        readId3Frames(m, skipExtended(m, 0), m.size(), ver, out);
    } else {
        readId3Frames(r, skipExtended(r, pos), end, ver, out);
    }
    return total;
}

// ---------------------------------------------------------------- FLAC, Vorbis comments

inline std::string fromBase64(const std::string& s, size_t pos) {
    std::string out;
    out.reserve((s.size() - pos) / 4 * 3);
    uint32_t acc = 0;
    int bits = 0;
    for (; pos < s.size(); ++pos) {
        const char c = s[pos];
        uint32_t v = 0;
        if (c >= 'A' && c <= 'Z') v = (uint32_t)(c - 'A');
        else if (c >= 'a' && c <= 'z') v = (uint32_t)(c - 'a') + 26;
        else if (isDigit(c)) v = (uint32_t)(c - '0') + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') break;
        else continue;
        acc = (acc << 6 | v) & 0xFFFFFF;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += (char)(acc >> bits & 255);
        }
    }
    return out;
}

inline void readFlacPicture(const std::string& d, Info& out) {
    size_t p = 4;
    for (int i = 0; i < 2; ++i) { // MIME type, description
        const size_t n = be32(d, p);
        if (d.size() < p + 4 || n > d.size() - p - 4) return;
        p += 4 + n;
    }
    p += 16; // width, height, depth, colours
    if (d.size() < p + 4) return;
    const size_t n = be32(d, p);
    p += 4;
    if (n > d.size() - p || !isImageAt(d, p)) return;
    offerPicture(out, d.substr(p, n), be32(d, 0) == 3);
}

inline void readVorbisComment(const std::string& d, size_t p, Info& out) {
    if (d.size() < p + 8 || le32(d, p) > d.size() - p - 8) return;
    p += 4 + le32(d, p);
    const uint32_t count = le32(d, p);
    p += 4;
    for (uint32_t i = 0; i < count && i < 4096; ++i) {
        if (p + 4 > d.size()) return;
        const size_t n = le32(d, p);
        p += 4;
        if (n > d.size() - p) return;
        const size_t next = p + n;
        size_t eq = p;
        while (eq < next && d[eq] != '=' && eq - p < 32) ++eq;
        if (eq < next && d[eq] == '=') {
            const std::string key = lowered(d.substr(p, eq - p));
            std::string* text = nullptr;
            if (key == "title") text = &out.title;
            else if (key == "artist") text = &out.artist;
            else if (key == "album") text = &out.album;
            else if (key == "albumartist" || key == "album artist") text = &out.albumArtist;
            else if (key == "metadata_block_picture") readFlacPicture(fromBase64(d.substr(eq + 1, next - eq - 1), 0), out);
            if (text && text->empty() && (int64_t)(next - eq) <= kMaxText) {
                *text = trimmed(d.substr(eq + 1, next - eq - 1));
            }
        }
        p = next;
    }
}

template <class Reader>
inline void readFlac(Reader& r, int64_t pos, Info& out) {
    std::string h, d;
    pos += 4;
    for (int i = 0; i < 256 && r.readAt(pos, 4, h); ++i) {
        const uint32_t type = u8(h, 0) & 127;
        const int64_t size = be24(h, 1);
        pos += 4;
        if (size > r.size() - pos || type == 127) return;
        if (type == 4 && size <= kMaxComment && r.readAt(pos, (size_t)size, d)) {
            readVorbisComment(d, 0, out);
        } else if (type == 6 && size <= kMaxPicture + 2048 && r.readAt(pos, (size_t)size, d)) {
            readFlacPicture(d, out);
        }
        if (u8(h, 0) & 128) return;
        pos += size;
    }
}

// The comments are the second packet of the first logical stream (Vorbis and Opus alike).
template <class Reader>
inline void readOgg(Reader& r, Info& out) {
    std::string h, seg, body, packet;
    int64_t pos = 0;
    uint32_t serial = 0;
    int index = 0;
    for (int page = 0; page < 4096; ++page) {
        if (!r.readAt(pos, 27, h) || h.compare(0, 4, "OggS") != 0) return;
        const size_t segs = u8(h, 26);
        if (!r.readAt(pos + 27, segs, seg)) return;
        size_t bytes = 0;
        for (size_t i = 0; i < segs; ++i) bytes += u8(seg, i);
        pos += 27 + (int64_t)segs;
        if (page == 0) serial = le32(h, 14);
        if (le32(h, 14) == serial) {
            if (!r.readAt(pos, bytes, body)) return;
            size_t off = 0;
            for (size_t i = 0; i < segs; ++i) {
                const size_t n = u8(seg, i);
                if (index == 1) packet.append(body, off, n);
                off += n;
                if (n == 255) continue;
                if (index++ == 1) {
                    if (packet.compare(0, 7, "\x03" "vorbis") == 0) readVorbisComment(packet, 7, out);
                    else if (packet.compare(0, 8, "OpusTags") == 0) readVorbisComment(packet, 8, out);
                    return;
                }
            }
            if ((int64_t)packet.size() > kMaxComment) return;
        }
        pos += (int64_t)bytes;
    }
}

// WAV: an embedded ID3 chunk, else the plain LIST/INFO texts.
template <class Reader>
inline void readWav(Reader& r, Info& out) {
    std::string h, d;
    int64_t pos = 12;
    for (int i = 0; i < 64 && r.readAt(pos, 8, h); ++i) {
        const int64_t size = le32(h, 4);
        pos += 8;
        const std::string id = lowered(h.substr(0, 4));
        if (id == "id3 ") {
            readId3(r, pos, out);
        } else if (id == "list" && size >= 4 && size <= 65536 && r.readAt(pos, (size_t)size, d) &&
                   d.compare(0, 4, "INFO") == 0) {
            for (size_t p = 4; p + 8 <= d.size();) {
                const std::string key = d.substr(p, 4);
                const size_t n = le32(d, p + 4);
                p += 8;
                if (n > d.size() - p) break;
                std::string* text = key == "INAM" ? &out.title
                                    : key == "IART" ? &out.artist
                                    : key == "IPRD" ? &out.album : nullptr;
                if (text && text->empty()) *text = id3Text(d.substr(p, n), 0, 3);
                p += n + (n & 1);
            }
        }
        pos += size + (size & 1);
    }
}

// Goes by content, not by file extension.
template <class Reader>
inline Info read(Reader& r) {
    Info out;
    std::string h;
    const int64_t after = readId3(r, 0, out);
    if (!r.readAt(after, 4, h)) return out;
    if (h == "fLaC") readFlac(r, after, out);
    else if (h == "OggS" && after == 0) readOgg(r, out);
    else if (h == "RIFF" && after == 0) readWav(r, out);
    return out;
}

// ---------------------------------------------------------------- Names for searching

inline bool containsAny(const std::string& low, const char* const* words) {
    for (; *words; ++words) {
        if (low.find(*words) != std::string::npos) return true;
    }
    return false;
}

// Removes "(Official Video)", "[320kbps]", "(feat. X)" and similar additions, and tidies spaces.
inline std::string cleanName(const std::string& s) {
    const char* const noise[] = {"official", "video", "audio", "lyric", "visuali", "remaster", "feat.",
                                 "feat ", "ft.", "karaoke", "kbps", "explicit", "prod.", nullptr};
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char close = s[i] == '(' ? ')' : (s[i] == '[' ? ']' : '\0');
        if (close) {
            const size_t e = s.find(close, i + 1);
            if (e != std::string::npos &&
                (close == ']' || containsAny(lowered(s.substr(i + 1, e - i - 1)), noise))) {
                i = e;
                out += ' ';
                continue;
            }
        }
        out += s[i];
    }
    const std::string low = lowered(out);
    for (const char* word : {" feat. ", " feat ", " ft. ", " featuring "}) {
        const size_t at = low.find(word);
        if (at != std::string::npos && at > 0 && at < out.size()) out.resize(at);
    }
    std::string tidy;
    for (char c : out) {
        if (c == ' ' && (tidy.empty() || tidy.back() == ' ')) continue;
        tidy += c;
    }
    return trimmed(tidy);
}

// "03 - ", "03. ", "3) " and "03 " in front of a name; "50 Cent", "99 Problems" and "1979" stay.
inline std::string withoutTrackNumber(const std::string& s) {
    size_t n = 0;
    while (n < s.size() && isDigit(s[n])) ++n;
    if (n == 0 || n > 3 || n == s.size()) return s;
    size_t p = n;
    while (p < s.size() && s[p] == ' ') ++p;
    if (p < s.size() && (s[p] == '.' || s[p] == ')' || s[p] == '-')) ++p;
    else if (s[0] != '0' || p == n) return s;
    const std::string rest = trimmed(s.substr(p));
    return rest.empty() ? s : rest;
}

// Fills missing fields from an "Artist - Title" style file name (without extension).
inline void fillFromFileName(std::string name, Info& out) {
    if (name.find(' ') == std::string::npos) {
        for (char& c : name) {
            if (c == '_') c = ' ';
        }
    }
    for (size_t at = name.find("\xE2\x80\x93"); at != std::string::npos; at = name.find("\xE2\x80\x93")) {
        name.replace(at, 3, "-"); // en dash
    }
    name = withoutTrackNumber(trimmed(name));
    const size_t first = name.find(" - ");
    if (first == std::string::npos) {
        if (out.title.empty()) out.title = name;
        return;
    }
    if (out.title.empty()) {
        const size_t last = name.rfind(" - ");
        std::string t = trimmed(name.substr(last + 3));
        out.title = t.empty() ? name : withoutTrackNumber(t);
    }
    if (out.artist.empty()) out.artist = trimmed(name.substr(0, first));
}

// "" for placeholders that would only produce wrong matches.
inline std::string searchable(const std::string& s) {
    const std::string c = cleanName(s);
    const std::string low = lowered(c);
    for (const char* junk : {"unknown", "unknown artist", "unknown album", "various artists", "various",
                             "untitled", "<unknown>", "n/a"}) {
        if (low == junk) return {};
    }
    return c;
}

// Text inside a quoted MusicBrainz search phrase.
inline std::string phrase(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// Lower-case key that ignores punctuation and spacing (bytes of non-Latin scripts are kept).
inline std::string folded(const std::string& s) {
    std::string out;
    for (char c : s) {
        const char l = lower(c);
        if ((l >= 'a' && l <= 'z') || isDigit(l) || (unsigned char)l >= 0x80) out += l;
    }
    return out;
}

inline std::string hashName(const std::string& s) {
    uint64_t h = 14695981039346656037ull; // FNV-1a
    for (char c : s) h = (h ^ (unsigned char)c) * 1099511628211ull;
    std::string out;
    for (int i = 60; i >= 0; i -= 4) out += "0123456789abcdef"[h >> i & 15];
    return out;
}

} // namespace tags
