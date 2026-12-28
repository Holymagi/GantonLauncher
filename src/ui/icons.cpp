// SPDX-License-Identifier: GPL-3.0-or-later
//
// All icons, fallback covers, and panoramic hero banners are generated with
// signed distance functions once at startup and cached as GPU textures.
// Nothing here is derived from any third-party or copyrighted artwork.

#include "ui/icons.hpp"

#include <SDL2/SDL_image.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float kPi = 3.14159265358979f;

struct V2 {
    float x, y;
};

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float len(float x, float y) { return std::sqrt(x * x + y * y); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float sdCircle(V2 p, V2 c, float r) { return len(p.x - c.x, p.y - c.y) - r; }

float sdBox(V2 p, V2 c, V2 h, float r) {
    float qx = std::fabs(p.x - c.x) - (h.x - r);
    float qy = std::fabs(p.y - c.y) - (h.y - r);
    return len(std::fmax(qx, 0.f), std::fmax(qy, 0.f)) + std::fmin(std::fmax(qx, qy), 0.f) - r;
}

float sdSeg(V2 p, V2 a, V2 b, float w) {
    float pax = p.x - a.x, pay = p.y - a.y, bax = b.x - a.x, bay = b.y - a.y;
    float h = clampf((pax * bax + pay * bay) / (bax * bax + bay * bay), 0.f, 1.f);
    return len(pax - bax * h, pay - bay * h) - w;
}

float sdArc(V2 p, V2 c, float r, float w, float a0, float a1) {
    float dx = p.x - c.x, dy = p.y - c.y;
    float a = std::atan2(dy, dx) * 180.f / kPi;
    while (a < a0) a += 360.f;
    while (a >= a0 + 360.f) a -= 360.f;
    if (a <= a1) return std::fabs(len(dx, dy) - r) - w;
    float r0 = a0 * kPi / 180.f, r1 = a1 * kPi / 180.f;
    float e0 = len(p.x - (c.x + r * std::cos(r0)), p.y - (c.y + r * std::sin(r0)));
    float e1 = len(p.x - (c.x + r * std::cos(r1)), p.y - (c.y + r * std::sin(r1)));
    return std::fmin(e0, e1) - w;
}

float sdTri(V2 p, V2 p0, V2 p1, V2 p2) {
    V2 e0{p1.x - p0.x, p1.y - p0.y}, e1{p2.x - p1.x, p2.y - p1.y}, e2{p0.x - p2.x, p0.y - p2.y};
    V2 v0{p.x - p0.x, p.y - p0.y}, v1{p.x - p1.x, p.y - p1.y}, v2{p.x - p2.x, p.y - p2.y};
    auto proj = [](V2 v, V2 e) {
        float h = clampf((v.x * e.x + v.y * e.y) / (e.x * e.x + e.y * e.y), 0.f, 1.f);
        return V2{v.x - e.x * h, v.y - e.y * h};
    };
    V2 q0 = proj(v0, e0), q1 = proj(v1, e1), q2 = proj(v2, e2);
    float s = (e0.x * e2.y - e0.y * e2.x) > 0 ? 1.f : -1.f;
    float dx = std::fmin(std::fmin(q0.x * q0.x + q0.y * q0.y, q1.x * q1.x + q1.y * q1.y),
                         q2.x * q2.x + q2.y * q2.y);
    float dy = std::fmin(std::fmin(s * (v0.x * e0.y - v0.y * e0.x), s * (v1.x * e1.y - v1.y * e1.x)),
                         s * (v2.x * e2.y - v2.y * e2.x));
    return -std::sqrt(dx) * (dy > 0 ? 1.f : -1.f);
}

inline float U(float a, float b) { return std::fmin(a, b); }
inline float Sub(float a, float b) { return std::fmax(a, -b); }

uint32_t hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
inline float rnd(uint32_t seed) { return (hash(seed) & 0xFFFFFF) / 16777215.f; }

SDL_Texture* toTexture(SDL_Renderer* ren, SDL_Surface* s) {
    if (!s) return nullptr;
    SDL_Texture* t = SDL_CreateTextureFromSurface(ren, s);
    SDL_FreeSurface(s);
    if (t) {
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    }
    return t;
}

template <typename F>
SDL_Texture* rasterMask(SDL_Renderer* ren, int size, F sdf) {
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s) return nullptr;
    const float inv = 1.f / size;
    for (int y = 0; y < size; ++y) {
        uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < size; ++x) {
            V2 p{(x + 0.5f) * inv, (y + 0.5f) * inv};
            float d = sdf(p) * size;
            float cov = clampf(0.5f - d, 0.f, 1.f);
            row[x * 4 + 0] = 255;
            row[x * 4 + 1] = 255;
            row[x * 4 + 2] = 255;
            row[x * 4 + 3] = (uint8_t)(cov * 255.f + 0.5f);
        }
    }
    return toTexture(ren, s);
}

struct RGB {
    float r, g, b;
};
constexpr RGB kShadeColor{7, 12, 15};
constexpr float kShadeAmount = 0.86f;
inline RGB mix(RGB a, RGB b, float t) { return {mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)}; }
inline RGB add(RGB a, RGB b, float k) { return {a.r + b.r * k, a.g + b.g * k, a.b + b.b * k}; }
inline float cov(float d, float px) { return clampf(0.5f - d / px, 0.f, 1.f); }

template <typename F>
SDL_Surface* rasterColor(int size, float cornerRadius, F shader) {
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s) return nullptr;
    const float inv = 1.f / size;
    for (int y = 0; y < size; ++y) {
        uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < size; ++x) {
            V2 p{(x + 0.5f) * inv, (y + 0.5f) * inv};
            RGB c = shader(p, inv);
            c = mix(c, kShadeColor, smooth(0.46f, 1.0f, p.y) * kShadeAmount);
            float mask = cov(sdBox(p, {0.5f, 0.5f}, {0.5f, 0.5f}, cornerRadius), inv);
            row[x * 4 + 0] = (uint8_t)clampf(c.r, 0, 255);
            row[x * 4 + 1] = (uint8_t)clampf(c.g, 0, 255);
            row[x * 4 + 2] = (uint8_t)clampf(c.b, 0, 255);
            row[x * 4 + 3] = (uint8_t)(mask * 255.f + 0.5f);
        }
    }
    return s;
}

using art::kCoverRadius;

// Shrinks `src` (consumed) to w x h from the given crop. Halves repeatedly first, because a
// single bilinear step skips source pixels and shimmers when the artwork is much larger.
SDL_Surface* downscale(SDL_Surface* src, SDL_Rect crop, int w, int h) {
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

SDL_Surface* loadRgba(const std::string& path) {
    SDL_Surface* raw = IMG_Load(path.c_str());
    if (!raw) return nullptr;
    SDL_Surface* src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    return src;
}

// ---------------------------------------------------------------- icon SDFs

float iconUpdate(V2 p) {
    V2 c{0.5f, 0.5f};
    const float r = 0.33f, w = 0.042f;
    float d1 = sdArc(p, c, r, w, 200.f, 335.f);
    float d2 = sdArc(p, c, r, w, 20.f, 155.f);
    float d = U(d1, d2);
    d = U(d, sdTri(p, {0.86f, 0.39f}, {0.69f, 0.39f}, {0.80f, 0.23f}));
    d = U(d, sdTri(p, {0.14f, 0.61f}, {0.31f, 0.61f}, {0.20f, 0.77f}));
    return d;
}

float iconGamepad(V2 p) {
    float d = sdBox(p, {0.5f, 0.47f}, {0.38f, 0.19f}, 0.16f);
    d = U(d, sdCircle(p, {0.25f, 0.62f}, 0.14f));
    d = U(d, sdCircle(p, {0.75f, 0.62f}, 0.14f));
    float dp = U(sdBox(p, {0.29f, 0.50f}, {0.095f, 0.032f}, 0.01f),
                 sdBox(p, {0.29f, 0.50f}, {0.032f, 0.095f}, 0.01f));
    d = Sub(d, dp);
    const float o = 0.062f, br = 0.033f;
    V2 bc{0.70f, 0.50f};
    float b = U(U(sdCircle(p, {bc.x, bc.y - o}, br), sdCircle(p, {bc.x, bc.y + o}, br)),
                U(sdCircle(p, {bc.x - o, bc.y}, br), sdCircle(p, {bc.x + o, bc.y}, br)));
    return Sub(d, b);
}

float iconGear(V2 p) {
    V2 c{0.5f, 0.5f};
    float dx = p.x - c.x, dy = p.y - c.y;
    float rho = len(dx, dy);
    float th = std::atan2(dy, dx);
    const float sector = 2.f * kPi / 8.f;
    float a = std::fmod(th + sector * 0.5f + 4.f * kPi, sector) - sector * 0.5f;
    V2 q{rho * std::cos(a), rho * std::sin(a)};
    float tooth = sdBox(q, {0.34f, 0.f}, {0.08f, 0.072f}, 0.02f);
    float d = U(sdCircle(p, c, 0.29f), tooth);
    return Sub(d, sdCircle(p, c, 0.125f));
}

float iconLog(V2 p) {
    float d = sdBox(p, {0.5f, 0.5f}, {0.27f, 0.35f}, 0.06f);
    float lines = 1e9f;
    for (int i = 0; i < 4; ++i) {
        float hw = (i == 3) ? 0.09f : 0.15f;
        float cx = 0.5f - (0.15f - hw);
        lines = U(lines, sdBox(p, {cx, 0.32f + i * 0.12f}, {hw, 0.024f}, 0.012f));
    }
    return Sub(d, lines);
}

float iconTrophy(V2 p) {
    float rim = sdBox(p, {0.5f, 0.24f}, {0.22f, 0.045f}, 0.02f);
    float bowl = std::fmax(sdCircle(p, {0.5f, 0.28f}, 0.21f), 0.24f - p.y);
    float d = U(rim, bowl);
    d = U(d, sdArc(p, {0.29f, 0.34f}, 0.085f, 0.028f, 90.f, 270.f));
    d = U(d, sdArc(p, {0.71f, 0.34f}, 0.085f, 0.028f, -90.f, 90.f));
    d = U(d, sdBox(p, {0.5f, 0.60f}, {0.045f, 0.09f}, 0.01f));
    d = U(d, sdBox(p, {0.5f, 0.73f}, {0.12f, 0.035f}, 0.015f));
    d = U(d, sdBox(p, {0.5f, 0.81f}, {0.2f, 0.05f}, 0.02f));
    return d;
}

float iconLock(V2 p) {
    float body = sdBox(p, {0.5f, 0.64f}, {0.27f, 0.21f}, 0.06f);
    float shackle = sdArc(p, {0.5f, 0.40f}, 0.16f, 0.05f, 180.f, 360.f);
    shackle = U(shackle, sdSeg(p, {0.34f, 0.40f}, {0.34f, 0.50f}, 0.05f));
    shackle = U(shackle, sdSeg(p, {0.66f, 0.40f}, {0.66f, 0.50f}, 0.05f));
    float d = U(body, shackle);
    float hole = U(sdCircle(p, {0.5f, 0.61f}, 0.055f), sdBox(p, {0.5f, 0.69f}, {0.022f, 0.06f}, 0.01f));
    return Sub(d, hole);
}

float iconCamera(V2 p) {
    float body = sdBox(p, {0.5f, 0.55f}, {0.36f, 0.24f}, 0.07f);
    float prism = sdBox(p, {0.5f, 0.29f}, {0.15f, 0.07f}, 0.035f);
    float d = U(body, prism);
    float lensOuter = sdCircle(p, {0.5f, 0.55f}, 0.155f);
    float lensInner = sdCircle(p, {0.5f, 0.55f}, 0.095f);
    float flash = sdCircle(p, {0.74f, 0.42f}, 0.034f);
    d = Sub(d, lensOuter);
    d = U(d, lensInner);
    return Sub(d, flash);
}

float iconMusic(V2 p) {
    float d = sdCircle(p, {0.31f, 0.70f}, 0.105f);
    d = U(d, sdCircle(p, {0.69f, 0.63f}, 0.105f));
    d = U(d, sdSeg(p, {0.39f, 0.69f}, {0.39f, 0.27f}, 0.036f));
    d = U(d, sdSeg(p, {0.77f, 0.62f}, {0.77f, 0.20f}, 0.036f));
    d = U(d, sdSeg(p, {0.39f, 0.27f}, {0.77f, 0.20f}, 0.052f));
    d = U(d, sdSeg(p, {0.39f, 0.39f}, {0.77f, 0.32f}, 0.032f));
    return d;
}

float iconCommunity(V2 p) {
    V2 q{std::fabs(p.x - 0.5f), p.y - 0.24f};
    float lobe = sdCircle(q, {0.16f, 0.18f}, 0.185f);
    float cone = sdTri(p, {0.17f, 0.47f}, {0.83f, 0.47f}, {0.50f, 0.84f});
    float fillMid = sdBox(p, {0.50f, 0.42f}, {0.18f, 0.10f}, 0.02f);
    return U(U(lobe, cone), fillMid);
}

float iconCpu(V2 p) {
    float outer = sdBox(p, {0.5f, 0.5f}, {0.26f, 0.26f}, 0.05f);
    float innerHole = sdBox(p, {0.5f, 0.5f}, {0.17f, 0.17f}, 0.03f);
    float core = sdBox(p, {0.5f, 0.5f}, {0.10f, 0.10f}, 0.02f);
    float d = U(Sub(outer, innerHole), core);
    for (int i = 0; i < 3; ++i) {
        float o = 0.36f + i * 0.14f;
        d = U(d, sdBox(p, {o, 0.18f}, {0.026f, 0.055f}, 0.01f));
        d = U(d, sdBox(p, {o, 0.82f}, {0.026f, 0.055f}, 0.01f));
        d = U(d, sdBox(p, {0.18f, o}, {0.055f, 0.026f}, 0.01f));
        d = U(d, sdBox(p, {0.82f, o}, {0.055f, 0.026f}, 0.01f));
    }
    return d;
}

float iconPlay(V2 p) {
    return sdTri(p, {0.30f, 0.22f}, {0.78f, 0.50f}, {0.30f, 0.78f}) - 0.02f;
}

float iconPause(V2 p) {
    return U(sdBox(p, {0.35f, 0.50f}, {0.09f, 0.28f}, 0.03f),
             sdBox(p, {0.65f, 0.50f}, {0.09f, 0.28f}, 0.03f));
}

float iconStop(V2 p) { return sdBox(p, {0.50f, 0.50f}, {0.25f, 0.25f}, 0.04f); }

float iconPrev(V2 p) {
    float bar = sdBox(p, {0.26f, 0.50f}, {0.045f, 0.26f}, 0.02f);
    float tri = sdTri(p, {0.76f, 0.24f}, {0.76f, 0.76f}, {0.34f, 0.50f}) - 0.015f;
    return U(bar, tri);
}

float iconNext(V2 p) {
    float bar = sdBox(p, {0.74f, 0.50f}, {0.045f, 0.26f}, 0.02f);
    float tri = sdTri(p, {0.24f, 0.24f}, {0.66f, 0.50f}, {0.24f, 0.76f}) - 0.015f;
    return U(bar, tri);
}

float iconShuffle(V2 p) {
    float w = 0.038f;
    float d = sdSeg(p, {0.20f, 0.34f}, {0.38f, 0.34f}, w);
    d = U(d, sdSeg(p, {0.38f, 0.34f}, {0.62f, 0.66f}, w));
    d = U(d, sdSeg(p, {0.62f, 0.66f}, {0.76f, 0.66f}, w));
    d = U(d, sdSeg(p, {0.20f, 0.66f}, {0.38f, 0.66f}, w));
    d = U(d, sdSeg(p, {0.38f, 0.66f}, {0.62f, 0.34f}, w));
    d = U(d, sdSeg(p, {0.62f, 0.34f}, {0.76f, 0.34f}, w));
    d = U(d, sdTri(p, {0.72f, 0.23f}, {0.86f, 0.34f}, {0.72f, 0.45f}));
    d = U(d, sdTri(p, {0.72f, 0.55f}, {0.86f, 0.66f}, {0.72f, 0.77f}));
    return d;
}

float iconRepeat(V2 p) {
    float w = 0.04f;
    float d = sdSeg(p, {0.26f, 0.34f}, {0.70f, 0.34f}, w);
    d = U(d, sdSeg(p, {0.30f, 0.66f}, {0.74f, 0.66f}, w));
    d = U(d, sdArc(p, {0.28f, 0.50f}, 0.16f, w, 120.f, 270.f));
    d = U(d, sdArc(p, {0.72f, 0.50f}, 0.16f, w, -60.f, 90.f));
    d = U(d, sdTri(p, {0.66f, 0.21f}, {0.82f, 0.34f}, {0.66f, 0.47f}));
    d = U(d, sdTri(p, {0.34f, 0.53f}, {0.34f, 0.79f}, {0.18f, 0.66f}));
    return d;
}

const V2 kWifiC{0.5f, 0.82f};
float iconWifiDot(V2 p) { return sdCircle(p, kWifiC, 0.075f); }
float iconWifiArc1(V2 p) { return sdArc(p, kWifiC, 0.23f, 0.055f, 225.f, 315.f); }
float iconWifiArc2(V2 p) { return sdArc(p, kWifiC, 0.43f, 0.055f, 225.f, 315.f); }
float iconWifiArc3(V2 p) { return sdArc(p, kWifiC, 0.63f, 0.055f, 225.f, 315.f); }

float iconCheck(V2 p) {
    return U(sdSeg(p, {0.22f, 0.52f}, {0.42f, 0.72f}, 0.07f),
             sdSeg(p, {0.42f, 0.72f}, {0.80f, 0.30f}, 0.07f));
}

float iconCross(V2 p) {
    return U(sdSeg(p, {0.27f, 0.27f}, {0.73f, 0.73f}, 0.07f),
             sdSeg(p, {0.73f, 0.27f}, {0.27f, 0.73f}, 0.07f));
}

float iconPlus(V2 p) {
    return U(sdSeg(p, {0.50f, 0.22f}, {0.50f, 0.78f}, 0.055f),
             sdSeg(p, {0.22f, 0.50f}, {0.78f, 0.50f}, 0.055f));
}

float iconClock(V2 p) {
    float ring = std::fabs(sdCircle(p, {0.5f, 0.5f}, 0.34f)) - 0.038f;
    float h1 = sdSeg(p, {0.5f, 0.5f}, {0.5f, 0.30f}, 0.036f);
    float h2 = sdSeg(p, {0.5f, 0.5f}, {0.66f, 0.58f}, 0.036f);
    return U(ring, U(h1, h2));
}

float iconFolder(V2 p) {
    float body = sdBox(p, {0.50f, 0.56f}, {0.35f, 0.23f}, 0.05f);
    float tab  = sdBox(p, {0.33f, 0.32f}, {0.16f, 0.07f}, 0.03f);
    float full = U(body, tab);
    float inner = sdBox(p, {0.50f, 0.58f}, {0.28f, 0.16f}, 0.03f);
    return Sub(full, inner);
}

float iconSdCard(V2 p) {
    float body = sdBox(p, {0.50f, 0.50f}, {0.28f, 0.35f}, 0.05f);
    // Cut top-right corner
    float cut = (p.x - p.y) - 0.42f;
    body = std::fmax(body, cut);
    float inner = sdBox(p, {0.50f, 0.53f}, {0.21f, 0.27f}, 0.03f);
    float pins = U(sdBox(p, {0.37f, 0.33f}, {0.024f, 0.07f}, 0.01f),
                   U(sdBox(p, {0.46f, 0.33f}, {0.024f, 0.07f}, 0.01f),
                     sdBox(p, {0.55f, 0.33f}, {0.024f, 0.07f}, 0.01f)));
    return U(Sub(body, inner), pins);
}

float iconInfo(V2 p) {
    float ring = std::fabs(sdCircle(p, {0.5f, 0.5f}, 0.35f)) - 0.038f;
    float dot = sdCircle(p, {0.5f, 0.33f}, 0.048f);
    float stem = sdSeg(p, {0.5f, 0.46f}, {0.5f, 0.69f}, 0.042f);
    return U(ring, U(dot, stem));
}

float iconPalette(V2 p) {
    float outer = sdCircle(p, {0.5f, 0.5f}, 0.36f);
    float thumbCut = sdCircle(p, {0.72f, 0.66f}, 0.14f);
    float d = Sub(outer, thumbCut);
    float holes = U(U(sdCircle(p, {0.34f, 0.42f}, 0.055f),
                      sdCircle(p, {0.48f, 0.30f}, 0.055f)),
                    U(sdCircle(p, {0.65f, 0.38f}, 0.055f),
                      sdCircle(p, {0.36f, 0.62f}, 0.055f)));
    return Sub(d, holes);
}

float iconSidebar(V2 p) {
    float outer = sdBox(p, {0.5f, 0.5f}, {0.35f, 0.28f}, 0.05f);
    float inner = sdBox(p, {0.5f, 0.5f}, {0.29f, 0.22f}, 0.03f);
    float frame = Sub(outer, inner);
    float div = sdSeg(p, {0.38f, 0.26f}, {0.38f, 0.74f}, 0.03f);
    return U(frame, div);
}

float iconWarn(V2 p) {
    float tri = sdTri(p, {0.50f, 0.18f}, {0.84f, 0.78f}, {0.16f, 0.78f}) - 0.03f;
    float stem = sdSeg(p, {0.50f, 0.39f}, {0.50f, 0.58f}, 0.042f);
    float dot = sdCircle(p, {0.50f, 0.70f}, 0.045f);
    return Sub(tri, U(stem, dot));
}

float iconDownload(V2 p) {
    float arrow = U(sdSeg(p, {0.50f, 0.20f}, {0.50f, 0.58f}, 0.042f),
                    sdTri(p, {0.33f, 0.49f}, {0.67f, 0.49f}, {0.50f, 0.68f}));
    float tray = U(sdSeg(p, {0.24f, 0.78f}, {0.76f, 0.78f}, 0.042f),
                   U(sdSeg(p, {0.24f, 0.64f}, {0.24f, 0.78f}, 0.040f),
                     sdSeg(p, {0.76f, 0.64f}, {0.76f, 0.78f}, 0.040f)));
    return U(arrow, tray);
}

float iconTrash(V2 p) {
    float lid = U(sdSeg(p, {0.24f, 0.28f}, {0.76f, 0.28f}, 0.038f),
                  sdBox(p, {0.50f, 0.22f}, {0.11f, 0.04f}, 0.02f));
    float can = sdBox(p, {0.50f, 0.56f}, {0.22f, 0.24f}, 0.04f);
    float hollow = sdBox(p, {0.50f, 0.56f}, {0.16f, 0.18f}, 0.02f);
    float slats = U(sdSeg(p, {0.43f, 0.43f}, {0.43f, 0.69f}, 0.025f),
                    sdSeg(p, {0.57f, 0.43f}, {0.57f, 0.69f}, 0.025f));
    return U(lid, U(Sub(can, hollow), slats));
}

// ---------------------------------------------------------------- cover & hero shaders

float palmSilhouette(V2 p, float bx, float baseY, float scale, float lean, float aspectX) {
    V2 q{p.x * aspectX, p.y};
    float cbx = bx * aspectX;
    float d = 1e9f;
    V2 b{cbx, baseY};
    V2 m{cbx + lean * 0.5f, baseY - 0.36f * scale};
    V2 t{cbx + lean, baseY - 0.70f * scale};
    d = U(d, sdSeg(q, b, m, 0.013f * scale + 0.003f));
    d = U(d, sdSeg(q, m, t, 0.009f * scale + 0.002f));
    for (int i = 0; i < 8; ++i) {
        float a = (-175.f + i * 24.5f) * kPi / 180.f;
        float L = 0.165f * scale;
        V2 e{t.x + std::cos(a) * L, t.y + std::sin(a) * L * 0.56f + 0.055f * scale};
        V2 mm{t.x + std::cos(a) * L * 0.52f, t.y + std::sin(a) * L * 0.38f - 0.012f * scale};
        d = U(d, sdSeg(q, t, mm, 0.011f * scale));
        d = U(d, sdSeg(q, mm, e, 0.007f * scale));
    }
    return d;
}

RGB coverSunset(V2 p, float px) {
    RGB top{24, 52, 58}, mid{196, 114, 72}, hor{252, 186, 102};
    RGB c = p.y < 0.48f ? mix(top, mid, smooth(0.0f, 0.48f, p.y))
                        : mix(mid, hor, smooth(0.48f, 0.66f, p.y));
    float ds = sdCircle(p, {0.58f, 0.58f}, 0.13f);
    c = add(c, {255, 160, 82}, 0.42f * std::exp(-std::fmax(ds, 0.f) * 14.f));
    c = mix(c, {255, 228, 158}, cov(ds, px));
    // Grove houses & lowrider street vibe silhouette
    RGB sil{20, 26, 24};
    int col = (int)(p.x * 18.f);
    float hgt = 0.63f - rnd(col * 7 + 3) * 0.08f;
    if (p.y > hgt) c = mix(c, sil, 0.92f);
    // Stylised green lowrider hood accent
    float carBody = sdBox(p, {0.52f, 0.72f}, {0.28f, 0.07f}, 0.025f);
    float carRoof = sdBox(p, {0.56f, 0.64f}, {0.15f, 0.045f}, 0.02f);
    c = mix(c, {48, 138, 96}, cov(U(carBody, carRoof), px) * 0.90f);
    float hl1 = sdCircle(p, {0.32f, 0.71f}, 0.020f);
    float hl2 = sdCircle(p, {0.37f, 0.71f}, 0.020f);
    c = mix(c, {255, 240, 185}, cov(U(hl1, hl2), px));

    float dp = U(palmSilhouette(p, 0.16f, 1.02f, 0.98f, 0.05f, 1.f),
                 palmSilhouette(p, 0.86f, 1.02f, 0.76f, -0.04f, 1.f));
    c = mix(c, {12, 18, 16}, cov(dp, px));
    return c;
}

RGB coverHighway(V2 p, float px) {
    // Outrun sunset cyan/magenta highway matching Super3DX+NX mockup card
    RGB top{28, 36, 98}, mid{196, 68, 146}, hor{255, 174, 96};
    RGB c = p.y < 0.45f ? mix(top, mid, smooth(0.0f, 0.45f, p.y))
                        : mix(mid, hor, smooth(0.45f, 0.62f, p.y));
    float sun = sdCircle(p, {0.50f, 0.54f}, 0.15f);
    c = mix(c, {255, 216, 122}, cov(sun, px));
    V2 vp{0.5f, 0.58f};
    if (p.y > vp.y) {
        float t = (p.y - vp.y) / (1.f - vp.y);
        c = mix(RGB{22, 24, 52}, RGB{12, 18, 34}, t);
        float halfW = 0.06f + t * 0.60f;
        if (std::fabs(p.x - 0.5f) < halfW) {
            c = mix(RGB{34, 30, 66}, RGB{24, 36, 64}, t);
        }
    }
    // Stylised cyan sports coupe silhouette
    float coupe = U(sdBox(p, {0.52f, 0.72f}, {0.26f, 0.058f}, 0.024f),
                    sdBox(p, {0.49f, 0.66f}, {0.14f, 0.042f}, 0.02f));
    c = mix(c, {64, 188, 232}, cov(coupe, px));
    float tl = sdBox(p, {0.31f, 0.71f}, {0.032f, 0.015f}, 0.006f);
    c = mix(c, {255, 72, 116}, cov(tl, px));
    float dp = U(palmSilhouette(p, 0.14f, 0.95f, 0.85f, 0.06f, 1.f),
                 palmSilhouette(p, 0.88f, 0.95f, 0.82f, -0.05f, 1.f));
    c = mix(c, {18, 12, 34}, cov(dp, px));
    return c;
}

RGB coverUrbanDusk(V2 p, float px) {
    // Moody urban avenue dusk matching reborn3DX+ mockup card
    RGB top{38, 42, 54}, hor{96, 86, 88};
    RGB c = mix(top, hor, smooth(0.0f, 0.62f, p.y));
    int col = (int)(p.x * 14.f);
    float bh = 0.24f + rnd(col * 19 + 7) * 0.30f;
    if (std::fabs(p.x - 0.5f) < 0.14f) bh = 0.58f; // central street canyon
    if (p.y > bh && p.y < 0.66f) {
        c = mix(c, {24, 27, 34}, 0.92f);
    }
    if (p.y >= 0.66f) {
        float t = (p.y - 0.66f) / 0.34f;
        c = mix(RGB{30, 32, 38}, RGB{14, 16, 20}, t);
        float lane = std::fabs(p.x - 0.5f) - (0.004f + t * 0.010f);
        if (lane < 0.f) c = mix(c, {130, 125, 120}, 0.45f);
    }
    (void)px;
    return c;
}

RGB heroScene(V2 p, int style, float aspectX, float px) {
    if (style == 0) {
        // Panoramic Grove Street golden sunset + palms + powerlines
        RGB skyTop{18, 46, 44};
        RGB skyMid{92, 108, 78};
        RGB skyGold{218, 152, 86};
        RGB c = p.y < 0.48f ? mix(skyTop, skyMid, smooth(0.0f, 0.48f, p.y))
                            : mix(skyMid, skyGold, smooth(0.48f, 0.85f, p.y));
        float sunD = len((p.x - 0.52f) * aspectX, p.y - 0.62f);
        c = add(c, {255, 185, 100}, 0.50f * std::exp(-sunD * 3.2f));

        // Subtle neighborhood rooftops along horizon
        int hCol = (int)(p.x * 26.f);
        float roofY = 0.72f - rnd(hCol * 11 + 5) * 0.10f;
        if (p.y > roofY) c = mix(c, {18, 28, 24}, 0.88f);

        // Powerline wires sweeping gently across sky
        for (int w = 0; w < 3; ++w) {
            float sag = 0.055f * std::sin(p.x * kPi);
            float wy = 0.48f + w * 0.032f + sag - p.x * 0.05f;
            if (std::fabs(p.y - wy) < 0.0035f) c = mix(c, {16, 24, 22}, 0.72f);
        }

        // Row of California palms across panorama
        float dp = 1e9f;
        dp = U(dp, palmSilhouette(p, 0.24f, 0.96f, 0.95f, -0.05f, aspectX));
        dp = U(dp, palmSilhouette(p, 0.34f, 0.96f, 1.12f, 0.06f, aspectX));
        dp = U(dp, palmSilhouette(p, 0.44f, 0.98f, 0.72f, 0.03f, aspectX));
        dp = U(dp, palmSilhouette(p, 0.56f, 0.98f, 0.68f, -0.03f, aspectX));
        dp = U(dp, palmSilhouette(p, 0.65f, 0.96f, 1.05f, 0.05f, aspectX));
        dp = U(dp, palmSilhouette(p, 0.78f, 0.96f, 0.88f, -0.06f, aspectX));
        c = mix(c, {13, 21, 19}, cov(dp, px * aspectX) * 0.92f);
        return c;
    }
    if (style == 1) {
        // Wangan Midnight neon sunset panorama
        RGB c = p.y < 0.52f ? mix(RGB{14, 24, 62}, RGB{132, 48, 114}, smooth(0.f, 0.52f, p.y))
                            : mix(RGB{132, 48, 114}, RGB{238, 146, 84}, smooth(0.52f, 0.86f, p.y));
        int col = (int)(p.x * 38.f);
        float bh = 0.36f + rnd(col * 23 + 3) * 0.34f;
        if (p.y > bh) c = mix(c, {14, 18, 32}, 0.88f);
        return c;
    }
    if (style == 2) {
        // Moody urban skyline panorama
        RGB c = mix(RGB{20, 25, 34}, RGB{68, 64, 72}, smooth(0.f, 0.78f, p.y));
        int col = (int)(p.x * 34.f);
        float bh = 0.30f + rnd(col * 29 + 9) * 0.38f;
        if (std::fabs(p.x - 0.52f) < 0.08f) bh = 0.74f;
        if (p.y > bh) c = mix(c, {15, 18, 24}, 0.90f);
        return c;
    }
    // Style 3: Sleek Grove Emerald glass/tech backdrop for Custom & Utilities
    RGB c = mix(RGB{10, 20, 20}, RGB{18, 56, 40}, smooth(0.f, 0.8f, p.x));
    float gx = std::fabs(std::fmod(p.x * 24.f, 1.f) - 0.5f);
    float gy = std::fabs(std::fmod(p.y * 8.f, 1.f) - 0.5f);
    if (gx > 0.47f || gy > 0.46f) c = add(c, {46, 204, 112}, 0.08f);
    return c;
}

// Photo artwork keeps its right-hand subject bright: the scrim sits under the text column on the
// left, and only the lower part dissolves behind the tiles. Procedural scenes fade on both flanks.
void applyHeroObsidianFade(SDL_Surface* dst, bool artwork) {
    if (!dst) return;
    const RGB obs{9, 14, 17};
    for (int y = 0; y < dst->h; ++y) {
        const float v = y / (float)std::max(1, dst->h - 1);
        const float botFade = artwork ? smooth(0.54f, 0.98f, v) : smooth(0.42f, 0.98f, v);
        const float topFade = (1.f - smooth(0.0f, 0.14f, v)) * (artwork ? 0.30f : 0.45f);
        uint8_t* row = (uint8_t*)dst->pixels + y * dst->pitch;
        for (int x = 0; x < dst->w; ++x) {
            const float u = x / (float)std::max(1, dst->w - 1);
            const float leftFade = artwork ? (1.f - smooth(0.10f, 0.56f, u)) * 0.86f
                                           : (1.f - smooth(0.0f, 0.28f, u)) * 0.72f;
            const float rightFade = artwork ? smooth(0.93f, 1.0f, u) * 0.30f
                                            : smooth(0.74f, 1.0f, u) * 0.68f;
            // Multiplying the remaining light keeps overlapping fades free of visible seams.
            const float keep = (1.f - botFade) * (1.f - topFade) * (1.f - leftFade) *
                               (1.f - rightFade);
            const float k = clampf(1.f - keep, 0.f, 1.f);
            row[x * 4 + 0] = (uint8_t)mixf(row[x * 4 + 0], obs.r, k);
            row[x * 4 + 1] = (uint8_t)mixf(row[x * 4 + 1], obs.g, k);
            row[x * 4 + 2] = (uint8_t)mixf(row[x * 4 + 2], obs.b, k);
            row[x * 4 + 3] = (uint8_t)((1.f - botFade) * 255.f + 0.5f);
        }
    }
}

} // namespace

// ---------------------------------------------------------------- IconSet

bool IconSet::build(SDL_Renderer* ren, int size) {
    using Fn = float (*)(V2);
    static const Fn fns[(int)Icon::Count] = {
        iconUpdate, iconGamepad, iconGear, iconLog, iconTrophy, iconLock,
        iconCamera, iconMusic, iconCommunity, iconCpu,
        iconPlay, iconPause, iconStop, iconPrev, iconNext, iconShuffle, iconRepeat,
        iconWifiDot, iconWifiArc1, iconWifiArc2, iconWifiArc3,
        iconCheck, iconCross,
        iconPlus, iconClock, iconFolder, iconSdCard, iconInfo, iconPalette, iconSidebar,
        iconWarn, iconDownload, iconTrash,
    };
    bool ok = true;
    for (int i = 0; i < (int)Icon::Count; ++i) {
        tex_[i] = rasterMask(ren, size, fns[i]);
        ok = ok && tex_[i];
    }
    return ok;
}

void IconSet::free() {
    for (auto& t : tex_) {
        if (t) SDL_DestroyTexture(t);
        t = nullptr;
    }
}

namespace art {

SDL_Texture* buildCover(SDL_Renderer* ren, int style, int size) {
    SDL_Surface* s = nullptr;
    switch (style) {
        case 0: s = rasterColor(size, kCoverRadius, coverSunset); break;
        case 1: s = rasterColor(size, kCoverRadius, coverHighway); break;
        default: s = rasterColor(size, kCoverRadius, coverUrbanDusk); break;
    }
    return toTexture(ren, s);
}

SDL_Texture* loadUserCover(SDL_Renderer* ren, const std::string& path, int size) {
    SDL_Surface* src = loadRgba(path);
    if (!src) return nullptr;
    const int side = std::min(src->w, src->h);
    SDL_Surface* dst =
        downscale(src, {(src->w - side) / 2, (src->h - side) / 2, side, side}, size, size);
    if (!dst) return nullptr;

    const float inv = 1.f / size;
    for (int y = 0; y < size; ++y) {
        uint8_t* row = (uint8_t*)dst->pixels + y * dst->pitch;
        for (int x = 0; x < size; ++x) {
            V2 p{(x + 0.5f) * inv, (y + 0.5f) * inv};
            float m = cov(sdBox(p, {0.5f, 0.5f}, {0.5f, 0.5f}, kCoverRadius), inv);
            row[x * 4 + 3] = (uint8_t)(row[x * 4 + 3] * m);
        }
    }
    return toTexture(ren, dst);
}

SDL_Texture* buildHero(SDL_Renderer* ren, int style, int w, int h) {
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s) return nullptr;
    const float aspectX = (float)w / (float)std::max(1, h);
    const float invH = 1.f / (float)std::max(1, h);
    for (int y = 0; y < h; ++y) {
        uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < w; ++x) {
            V2 p{(x + 0.5f) / (float)w, (y + 0.5f) / (float)h};
            RGB c = heroScene(p, style, aspectX, invH);
            row[x * 4 + 0] = (uint8_t)clampf(c.r, 0.f, 255.f);
            row[x * 4 + 1] = (uint8_t)clampf(c.g, 0.f, 255.f);
            row[x * 4 + 2] = (uint8_t)clampf(c.b, 0.f, 255.f);
            row[x * 4 + 3] = 255;
        }
    }
    applyHeroObsidianFade(s, false);
    return toTexture(ren, s);
}

SDL_Texture* loadUserHero(SDL_Renderer* ren, const std::string& path, int w, int h) {
    SDL_Surface* src = loadRgba(path);
    if (!src) return nullptr;

    const float dstAspect = (float)w / (float)std::max(1, h);
    const float srcAspect = (float)src->w / (float)std::max(1, src->h);
    SDL_Rect sr{0, 0, src->w, src->h};
    if (srcAspect > dstAspect) {
        sr.w = std::max(1, (int)std::lround(src->h * dstAspect));
        sr.x = (src->w - sr.w) / 2;
    } else if (srcAspect < dstAspect) {
        sr.h = std::max(1, (int)std::lround(src->w / dstAspect));
        sr.y = (src->h - sr.h) / 2;
    }
    SDL_Surface* dst = downscale(src, sr, w, h);
    applyHeroObsidianFade(dst, true);
    return dst ? toTexture(ren, dst) : nullptr;
}

} // namespace art
