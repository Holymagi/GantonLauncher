// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/image_file.hpp"

#include "util/fs.hpp"
#include "util/log.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <new>

#include <jpeglib.h>
#include <jerror.h>

namespace img {

namespace {

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return be16(p) << 16 | be16(p + 2); }
uint32_t le16(const uint8_t* p) { return (uint32_t)p[1] << 8 | p[0]; }
uint32_t le24(const uint8_t* p) { return (uint32_t)p[2] << 16 | le16(p); }

bool jpegSize(SDL_RWops* f, uint32_t& w, uint32_t& h) {
    long pos = 2;
    for (int i = 0; i < 1024; ++i) {
        uint8_t b[9];
        if (SDL_RWseek(f, pos, RW_SEEK_SET) < 0) return false;
        const size_t n = SDL_RWread(f, b, 1, sizeof(b));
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

bool headerSize(SDL_RWops* f, uint32_t& w, uint32_t& h) {
    uint8_t b[30] = {};
    const size_t n = SDL_RWread(f, b, 1, sizeof(b));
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

Check probeStream(SDL_RWops* f, int& w, int& h) {
    uint32_t uw = 0, uh = 0;
    if (!headerSize(f, uw, uh) || uw == 0 || uh == 0) return Check::Unreadable;
    if (uw > (uint32_t)kMaxSide || uh > (uint32_t)kMaxSide || (int64_t)uw * uh > kMaxPixels) {
        return Check::TooLarge;
    }
    w = (int)uw;
    h = (int)uh;
    return Check::Ok;
}

// Closes `f`. The header is checked first, so oversized pictures are never decoded.
SDL_Surface* decodeStream(SDL_RWops* f) {
    if (!f) return nullptr;
    int w = 0, h = 0;
    if (probeStream(f, w, h) != Check::Ok || SDL_RWseek(f, 0, RW_SEEK_SET) != 0) {
        SDL_RWclose(f);
        return nullptr;
    }
    SDL_Surface* raw = IMG_Load_RW(f, 1);
    if (!raw) return nullptr;
    SDL_Surface* src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    return src;
}

// Centre-crops `src` (consumed) to the w:h shape and scales it.
SDL_Surface* cropTo(SDL_Surface* src, int w, int h, bool keepSmall) {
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

// JPEG writing talks to libjpeg directly. IMG_SaveJPG in the devkitPro package was built for an older
// libjpeg: its jpeg_compress_struct is 520 bytes where the library wants 528, so the library reports an
// error on every call, and SDL_image then longjmps through a jmp_buf it never filled in.
struct JpegJob {
    jpeg_compress_struct info;
    jpeg_error_mgr err;
    jpeg_destination_mgr dest;
    jmp_buf escape;
    char message[JMSG_LENGTH_MAX];
};

[[noreturn]] void jpegFail(j_common_ptr info) {
    JpegJob* job = (JpegJob*)info->client_data;
    info->err->format_message(info, job->message);
    longjmp(job->escape, 1);
}

// Everything lives in `job`, so nothing here needs unwinding when libjpeg bails out.
bool runJpeg(JpegJob& job, const SDL_Surface& s, int quality) {
    job.info.err = jpeg_std_error(&job.err);
    job.info.client_data = &job;      // jpeg_create_compress keeps err and client_data
    job.err.error_exit = jpegFail;
    job.err.output_message = [](j_common_ptr) {};
    job.dest.init_destination = [](j_compress_ptr) {};
    job.dest.term_destination = [](j_compress_ptr) {};
    job.dest.empty_output_buffer = [](j_compress_ptr c) -> boolean { // the buffer has a fixed size
        jpegFail((j_common_ptr)c);
    };
    if (setjmp(job.escape) != 0) {
        jpeg_destroy_compress(&job.info);
        return false;
    }
    jpeg_create_compress(&job.info);
    job.info.dest = &job.dest;
    job.info.image_width = (JDIMENSION)s.w;
    job.info.image_height = (JDIMENSION)s.h;
    job.info.input_components = 4;
    job.info.in_color_space = JCS_EXT_RGBX;
    jpeg_set_defaults(&job.info);
    jpeg_set_quality(&job.info, quality, TRUE);
    jpeg_start_compress(&job.info, TRUE);
    while (job.info.next_scanline < job.info.image_height) {
        JSAMPROW row = (JSAMPROW)s.pixels + (size_t)job.info.next_scanline * s.pitch;
        jpeg_write_scanlines(&job.info, &row, 1);
    }
    jpeg_finish_compress(&job.info);
    jpeg_destroy_compress(&job.info);
    return true;
}

} // namespace

Check probe(const std::string& path, int& w, int& h) {
    w = h = 0;
    SDL_RWops* f = SDL_RWFromFile(path.c_str(), "rb");
    if (!f) return Check::Unreadable;
    const Check c = probeStream(f, w, h);
    SDL_RWclose(f);
    return c;
}

SDL_Surface* loadRgba(const std::string& path) {
    return decodeStream(SDL_RWFromFile(path.c_str(), "rb"));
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
    return cropTo(loadRgba(path), w, h, keepSmall);
}

SDL_Surface* loadCroppedMem(const std::string& bytes, int w, int h) {
    if (bytes.empty()) return nullptr;
    return cropTo(decodeStream(SDL_RWFromConstMem(bytes.data(), (int)bytes.size())), w, h, false);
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

Encode encodeJpeg(SDL_Surface* s, JpegData& out, int quality) {
    if (!s || !s->pixels || s->format->format != SDL_PIXELFORMAT_RGBA32) return Encode::Failed;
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

    const size_t cap = (size_t)s->w * s->h * 3 + 65536;
    std::unique_ptr<JpegJob> job(new (std::nothrow) JpegJob());
    out.bytes.reset((uint8_t*)std::malloc(cap));
    if (!job || !out.bytes) {
        out.bytes.reset();
        applog::line("jpeg: no memory for %dx%d", s->w, s->h);
        return Encode::NoMemory;
    }
    job->dest.next_output_byte = out.bytes.get();
    job->dest.free_in_buffer = cap;
    if (!runJpeg(*job, *s, quality)) {
        applog::line("jpeg: encoder failed: %s", job->message);
        out.bytes.reset();
        return Encode::Failed;
    }
    out.size = cap - job->dest.free_in_buffer;
    return Encode::Ok;
}

bool saveJpeg(SDL_Surface* s, const std::string& path, int quality) {
    JpegData jpg;
    if (encodeJpeg(s, jpg, quality) != Encode::Ok) return false;
    const std::string tmp = path + ".tmp";
    if (!fsx::writeFile(tmp, jpg.bytes.get(), jpg.size)) return false;
    if (fsx::safeRename(tmp, path)) return true;
    remove(tmp.c_str());
    return false;
}

} // namespace img
