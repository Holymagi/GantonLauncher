// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/image_file.hpp"

#include "util/fs.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace img {

namespace {

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return be16(p) << 16 | be16(p + 2); }
uint32_t le16(const uint8_t* p) { return (uint32_t)p[1] << 8 | p[0]; }
uint32_t le24(const uint8_t* p) { return (uint32_t)p[2] << 16 | le16(p); }

bool jpegSize(FILE* f, uint32_t& w, uint32_t& h) {
    long pos = 2;
    for (int i = 0; i < 1024; ++i) {
        uint8_t b[9];
        if (fseek(f, pos, SEEK_SET) != 0) return false;
        const size_t n = fread(b, 1, sizeof(b), f);
        if (n < 4 || b[0] != 0xFF) return false;
        const uint8_t m = b[1];
        if (m == 0xFF) { ++pos; continue; }                                   // fill byte
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { pos += 2; continue; }    // no payload
        if (m == 0xD9 || m == 0xDA) return false;                             // no frame header
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            if (n < 9) return false;
            h = be16(b + 5);
            w = be16(b + 7);
            return true;
        }
        const uint32_t len = be16(b + 2);
        if (len < 2) return false;
        pos += 2 + (long)len;
    }
    return false;
}

bool headerSize(FILE* f, uint32_t& w, uint32_t& h) {
    uint8_t b[30] = {};
    const size_t n = fread(b, 1, sizeof(b), f);
    if (n >= 24 && std::memcmp(b, "\x89PNG\r\n\x1a\n", 8) == 0 && std::memcmp(b + 12, "IHDR", 4) == 0) {
        w = be32(b + 16);
        h = be32(b + 20);
        return true;
    }
    if (n >= 4 && b[0] == 0xFF && b[1] == 0xD8) return jpegSize(f, w, h);
    if (n == 30 && std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0) {
        if (std::memcmp(b + 12, "VP8X", 4) == 0) {
            w = 1 + le24(b + 24);
            h = 1 + le24(b + 27);
            return true;
        }
        if (std::memcmp(b + 12, "VP8L", 4) == 0 && b[20] == 0x2F) {
            const uint32_t bits = le16(b + 21) | le16(b + 23) << 16;
            w = 1 + (bits & 0x3FFF);
            h = 1 + ((bits >> 14) & 0x3FFF);
            return true;
        }
        if (std::memcmp(b + 12, "VP8 ", 4) == 0 && b[23] == 0x9D && b[24] == 0x01 && b[25] == 0x2A) {
            w = le16(b + 26) & 0x3FFF;
            h = le16(b + 28) & 0x3FFF;
            return true;
        }
    }
    return false;
}

} // namespace

Check probe(const std::string& path, int& w, int& h) {
    w = h = 0;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return Check::Unreadable;
    uint32_t uw = 0, uh = 0;
    const bool ok = headerSize(f, uw, uh);
    fclose(f);
    if (!ok || uw == 0 || uh == 0) return Check::Unreadable;
    if (uw > (uint32_t)kMaxSide || uh > (uint32_t)kMaxSide || (int64_t)uw * uh > kMaxPixels) {
        return Check::TooLarge;
    }
    w = (int)uw;
    h = (int)uh;
    return Check::Ok;
}

SDL_Surface* loadRgba(const std::string& path) {
    int w = 0, h = 0;
    if (probe(path, w, h) != Check::Ok) return nullptr;
    SDL_Surface* raw = IMG_Load(path.c_str());
    if (!raw) return nullptr;
    SDL_Surface* src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    return src;
}

SDL_Surface* downscale(SDL_Surface* src, SDL_Rect crop, int w, int h) {
    // Halve repeatedly first: a single bilinear step skips source pixels.
    while (crop.w >= w * 2 && crop.h >= h * 2) {
        SDL_Surface* half = SDL_CreateRGBSurfaceWithFormat(0, crop.w / 2, crop.h / 2, 32,
                                                           SDL_PIXELFORMAT_RGBA32);
        if (!half) break;
        SDL_Rect hr{0, 0, half->w, half->h};
        if (SDL_SoftStretchLinear(src, &crop, half, &hr) != 0) {
            SDL_FreeSurface(half);
            break;
        }
        SDL_FreeSurface(src);
        src = half;
        crop = hr;
    }
    SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (dst) {
        SDL_Rect dr{0, 0, w, h};
        if (SDL_SoftStretchLinear(src, &crop, dst, &dr) != 0) {
            SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
            SDL_BlitScaled(src, &crop, dst, &dr);
        }
    }
    SDL_FreeSurface(src);
    return dst;
}

SDL_Surface* loadCropped(const std::string& path, int w, int h, bool keepSmall) {
    SDL_Surface* src = loadRgba(path);
    if (!src) return nullptr;
    const double want = (double)w / h;
    SDL_Rect crop{0, 0, src->w, src->h};
    if ((double)src->w / src->h > want) {
        crop.w = std::max(1, (int)std::lround(src->h * want));
        crop.x = (src->w - crop.w) / 2;
    } else {
        crop.h = std::max(1, std::min(src->h, (int)std::lround(src->w / want)));
        crop.y = (src->h - crop.h) / 2;
    }
    if (keepSmall && crop.w < w) {
        w = crop.w;
        h = crop.h;
    }
    return downscale(src, crop, w, h);
}

void roundCorners(SDL_Surface* s, float radius) {
    if (!s) return;
    const int rad = (int)std::ceil(radius);
    for (int y = 0; y < s->h; ++y) {
        const float dy = std::max(radius - (y + 0.5f), (y + 0.5f) - (s->h - radius));
        if (dy <= 0.f) continue;
        uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < s->w; ++x) {
            if (x == rad && s->w > rad * 2) x = s->w - rad; // the straight middle needs no work
            const float dx = std::max(radius - (x + 0.5f), (x + 0.5f) - (s->w - radius));
            if (dx <= 0.f) continue;
            const float cover = radius - std::sqrt(dx * dx + dy * dy) + 0.5f;
            row[x * 4 + 3] = (uint8_t)(row[x * 4 + 3] * std::max(0.f, std::min(1.f, cover)));
        }
    }
}

bool saveJpeg(SDL_Surface* s, const std::string& path, int quality) {
    if (!s) return false;
    static constexpr int kBg[3] = {13, 20, 24};
    for (int y = 0; y < s->h; ++y) {
        uint8_t* p = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < s->w; ++x, p += 4) {
            const int a = p[3];
            if (a == 255) continue;
            for (int c = 0; c < 3; ++c) p[c] = (uint8_t)((p[c] * a + kBg[c] * (255 - a) + 127) / 255);
            p[3] = 255;
        }
    }
    // Encode in memory first so a full SD card is caught by atomicWrite's checks.
    std::string out((size_t)s->w * s->h * 3 + 65536, '\0');
    SDL_RWops* rw = SDL_RWFromMem(&out[0], (int)out.size());
    if (!rw) return false;
    const bool ok = IMG_SaveJPG_RW(s, rw, 0, quality) == 0;
    const Sint64 len = SDL_RWtell(rw);
    SDL_RWclose(rw);
    if (!ok || len <= 0 || (size_t)len > out.size()) return false;
    out.resize((size_t)len);
    return fsx::atomicWrite(path, out);
}

} // namespace img
