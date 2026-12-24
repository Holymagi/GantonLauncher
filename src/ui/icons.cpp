// SPDX-License-Identifier: GPL-3.0-or-later
//
// All icons and fallback covers are drawn with signed distance functions at
// startup. Nothing here is derived from any third-party or copyrighted artwork.

#include "ui/icons.hpp"

#include <SDL2/SDL_image.h>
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

// Arc from a0 to a1 degrees (screen space, y down, clockwise), round caps.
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

// Rasterise a white mask from an SDF in normalised [0,1]^2 space.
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
// Bottom shade baked into every cover so white titles stay legible.
constexpr RGB kShadeColor{4, 8, 20};
constexpr float kShadeAmount = 0.82f;
inline RGB mix(RGB a, RGB b, float t) { return {mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)}; }
inline RGB add(RGB a, RGB b, float k) { return {a.r + b.r * k, a.g + b.g * k, a.b + b.b * k}; }
inline float cov(float d, float px) { return clampf(0.5f - d / px, 0.f, 1.f); }

// Rasterise a colour image with rounded-corner alpha.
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
            c = mix(c, kShadeColor, smooth(0.45f, 1.0f, p.y) * kShadeAmount);
            float mask = cov(sdBox(p, {0.5f, 0.5f}, {0.5f, 0.5f}, cornerRadius), inv);
            row[x * 4 + 0] = (uint8_t)clampf(c.r, 0, 255);
            row[x * 4 + 1] = (uint8_t)clampf(c.g, 0, 255);
            row[x * 4 + 2] = (uint8_t)clampf(c.b, 0, 255);
            row[x * 4 + 3] = (uint8_t)(mask * 255.f + 0.5f);
        }
    }
    return s;
}

constexpr float kCoverRadius = 0.09f;

// ---------------------------------------------------------------- icon SDFs

float iconUpdate(V2 p) {
    V2 c{0.5f, 0.5f};
    const float r = 0.34f, w = 0.045f;
    float d = sdArc(p, c, r, w, 20.f, 300.f);
    // Arrow head at the 300 deg end, pointing along clockwise travel.
    float a = 300.f * kPi / 180.f;
    V2 P{c.x + r * std::cos(a), c.y + r * std::sin(a)};
    V2 T{-std::sin(a), std::cos(a)}, N{std::cos(a), std::sin(a)};
    V2 tip{P.x + T.x * 0.13f, P.y + T.y * 0.13f};
    V2 b0{P.x + N.x * 0.11f - T.x * 0.02f, P.y + N.y * 0.11f - T.y * 0.02f};
    V2 b1{P.x - N.x * 0.11f - T.x * 0.02f, P.y - N.y * 0.11f - T.y * 0.02f};
    d = U(d, sdTri(p, tip, b0, b1));
    // Download arrow in the middle.
    d = U(d, sdSeg(p, {0.5f, 0.32f}, {0.5f, 0.56f}, 0.04f));
    d = U(d, sdTri(p, {0.37f, 0.52f}, {0.63f, 0.52f}, {0.5f, 0.67f}));
    return d;
}

float iconGamepad(V2 p) {
    float d = sdBox(p, {0.5f, 0.47f}, {0.38f, 0.19f}, 0.16f);
    d = U(d, sdCircle(p, {0.25f, 0.62f}, 0.14f));
    d = U(d, sdCircle(p, {0.75f, 0.62f}, 0.14f));
    // D-pad
    float dp = U(sdBox(p, {0.29f, 0.50f}, {0.095f, 0.032f}, 0.01f),
                 sdBox(p, {0.29f, 0.50f}, {0.032f, 0.095f}, 0.01f));
    d = Sub(d, dp);
    // Face buttons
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
    return Sub(d, sdCircle(p, c, 0.115f));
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

const V2 kWifiC{0.5f, 0.82f};
float iconWifiDot(V2 p) { return sdCircle(p, kWifiC, 0.075f); }
float iconWifiArc1(V2 p) { return sdArc(p, kWifiC, 0.23f, 0.055f, 225.f, 315.f); }
float iconWifiArc2(V2 p) { return sdArc(p, kWifiC, 0.43f, 0.055f, 225.f, 315.f); }
float iconWifiArc3(V2 p) { return sdArc(p, kWifiC, 0.63f, 0.055f, 225.f, 315.f); }

float iconCheck(V2 p) {
    return U(sdSeg(p, {0.22f, 0.52f}, {0.42f, 0.72f}, 0.07f), sdSeg(p, {0.42f, 0.72f}, {0.80f, 0.30f}, 0.07f));
}

float iconCross(V2 p) {
    return U(sdSeg(p, {0.27f, 0.27f}, {0.73f, 0.73f}, 0.07f), sdSeg(p, {0.73f, 0.27f}, {0.27f, 0.73f}, 0.07f));
}

// ---------------------------------------------------------------- cover shaders

RGB coverSunset(V2 p, float px) {
    // Sky
    RGB top{52, 30, 98}, mid{226, 104, 78}, hor{255, 176, 96};
    RGB c = p.y < 0.5f ? mix(top, mid, smooth(0.0f, 0.5f, p.y)) : mix(mid, hor, smooth(0.5f, 0.64f, p.y));
    // Sun + glow
    float ds = sdCircle(p, {0.56f, 0.60f}, 0.13f);
    c = add(c, {255, 140, 70}, 0.45f * std::exp(-std::fmax(ds, 0.f) * 14.f));
    c = mix(c, {255, 222, 150}, cov(ds, px));
    // Skyline silhouette
    RGB sil{34, 18, 44};
    int col = (int)(p.x * 22.f);
    float hgt = 0.60f - rnd(col * 7 + 3) * 0.08f;
    if (p.x > 0.30f && p.x < 0.80f) hgt -= 0.06f + rnd(col * 13 + 1) * 0.10f;
    if (p.y > hgt) c = mix(c, sil, 0.92f);
    if (p.y > 0.66f) c = mix(c, {22, 12, 30}, 1.f);
    // Palm trees
    auto palm = [&](float bx, float scale, float lean) {
        float d = 1e9f;
        V2 b{bx, 1.02f};
        V2 m{bx + lean * 0.5f, 1.02f - 0.35f * scale};
        V2 t{bx + lean, 1.02f - 0.68f * scale};
        d = U(d, sdSeg(p, b, m, 0.014f * scale + 0.004f));
        d = U(d, sdSeg(p, m, t, 0.011f * scale + 0.003f));
        for (int i = 0; i < 7; ++i) {
            float a = (-170.f + i * 27.f) * kPi / 180.f;
            float L = 0.17f * scale;
            V2 e{t.x + std::cos(a) * L, t.y + std::sin(a) * L * 0.55f + 0.06f * scale};
            V2 mm{t.x + std::cos(a) * L * 0.5f, t.y + std::sin(a) * L * 0.4f - 0.01f};
            d = U(d, sdSeg(p, t, mm, 0.012f * scale));
            d = U(d, sdSeg(p, mm, e, 0.008f * scale));
        }
        return d;
    };
    float dp = U(palm(0.18f, 1.0f, 0.05f), palm(0.86f, 0.72f, -0.04f));
    c = mix(c, {14, 8, 20}, cov(dp, px));
    return c;
}

RGB coverHighway(V2 p, float px) {
    RGB c = mix(RGB{6, 10, 28}, RGB{30, 46, 104}, smooth(0.0f, 0.55f, p.y));
    // City blocks with lit windows
    int col = (int)(p.x * 16.f);
    float top = 0.18f + rnd(col * 31 + 5) * 0.25f;
    if (p.y > top && p.y < 0.56f) {
        c = mix(c, {14, 18, 36}, 0.95f);
        int wx = (int)(p.x * 90.f), wy = (int)(p.y * 70.f);
        float fx = p.x * 90.f - wx, fy = p.y * 70.f - wy;
        if (fx > 0.25f && fx < 0.75f && fy > 0.2f && fy < 0.7f && rnd(wx * 977 + wy * 131) > 0.62f)
            c = mix(c, {255, 206, 130}, 0.75f);
    }
    // Road
    V2 vp{0.5f, 0.56f};
    if (p.y > vp.y) {
        float t = (p.y - vp.y) / (1.f - vp.y);
        float halfW = 0.04f + t * 0.62f;
        if (std::fabs(p.x - 0.5f) < halfW) {
            c = mix(RGB{24, 26, 38}, RGB{40, 42, 56}, t);
            // Dashed centre line
            float lane = std::fabs(p.x - 0.5f) - (0.002f + t * 0.012f);
            float dash = std::fmod(std::pow(t, 0.5f) * 14.f, 1.f);
            if (lane < 0 && dash < 0.5f) c = mix(c, {230, 230, 200}, 0.8f);
        } else {
            c = mix(c, {10, 12, 22}, 0.9f);
        }
    }
    // Light trails (tail lights / headlights)
    float dr = sdSeg(p, {0.10f, 1.02f}, {0.47f, 0.57f}, 0.004f);
    float db = sdSeg(p, {0.92f, 1.02f}, {0.53f, 0.57f}, 0.004f);
    float dr2 = sdSeg(p, {0.25f, 1.02f}, {0.48f, 0.57f}, 0.002f);
    c = add(c, {255, 50, 70}, 0.9f * std::exp(-std::fmax(dr, 0.f) * 60.f));
    c = add(c, {80, 150, 255}, 0.9f * std::exp(-std::fmax(db, 0.f) * 60.f));
    c = add(c, {255, 120, 60}, 0.6f * std::exp(-std::fmax(dr2, 0.f) * 80.f));
    (void)px;
    return c;
}

RGB coverChrome(V2 p, float px) {
    float r = len(p.x - 0.5f, p.y - 0.45f);
    RGB c = mix(RGB{52, 56, 66}, RGB{12, 13, 17}, smooth(0.0f, 0.75f, r));
    // Diagonal speed streaks
    for (int i = 0; i < 5; ++i) {
        float k = -0.3f + i * 0.33f + rnd(i * 17) * 0.1f;
        float d = std::fabs(p.x - p.y * 0.55f - k);
        c = add(c, {160, 170, 190}, 0.10f * std::exp(-d * d * 9000.f));
    }
    // Shield outline
    float shield = U(sdBox(p, {0.5f, 0.38f}, {0.24f, 0.14f}, 0.03f),
                     sdTri(p, {0.26f, 0.46f}, {0.74f, 0.46f}, {0.5f, 0.78f}));
    float ring = std::fabs(shield) - 0.016f;
    // Stylised "R"
    float w = 0.028f;
    float R = sdSeg(p, {0.43f, 0.32f}, {0.43f, 0.62f}, w);
    R = U(R, sdSeg(p, {0.43f, 0.32f}, {0.51f, 0.32f}, w));
    R = U(R, sdSeg(p, {0.43f, 0.48f}, {0.51f, 0.48f}, w));
    R = U(R, sdArc(p, {0.51f, 0.40f}, 0.08f, w, -90.f, 90.f));
    R = U(R, sdSeg(p, {0.50f, 0.48f}, {0.60f, 0.62f}, w));
    RGB silver = mix(RGB{235, 238, 245}, RGB{120, 126, 140}, smooth(0.25f, 0.75f, p.y));
    c = mix(c, silver, cov(U(ring, R), px));
    return c;
}

} // namespace

// ---------------------------------------------------------------- IconSet

bool IconSet::build(SDL_Renderer* ren, int size) {
    using Fn = float (*)(V2);
    static const Fn fns[(int)Icon::Count] = {
        iconUpdate, iconGamepad, iconGear, iconLog, iconTrophy, iconLock,
        iconWifiDot, iconWifiArc1, iconWifiArc2, iconWifiArc3,
        iconCheck, iconCross,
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
        default: s = rasterColor(size, kCoverRadius, coverChrome); break;
    }
    return toTexture(ren, s);
}

SDL_Texture* loadUserCover(SDL_Renderer* ren, const std::string& path, int size) {
    SDL_Surface* raw = IMG_Load(path.c_str());
    if (!raw) return nullptr;
    SDL_Surface* src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    if (!src) return nullptr;

    SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (!dst) {
        SDL_FreeSurface(src);
        return nullptr;
    }
    // Centre crop to square.
    int side = src->w < src->h ? src->w : src->h;
    SDL_Rect sr{(src->w - side) / 2, (src->h - side) / 2, side, side};
    SDL_Rect dr{0, 0, size, size};
    if (SDL_SoftStretchLinear(src, &sr, dst, &dr) != 0) SDL_BlitScaled(src, &sr, dst, &dr);
    SDL_FreeSurface(src);

    // Rounded-corner alpha mask.
    const float inv = 1.f / size;
    for (int y = 0; y < size; ++y) {
        uint8_t* row = (uint8_t*)dst->pixels + y * dst->pitch;
        for (int x = 0; x < size; ++x) {
            V2 p{(x + 0.5f) * inv, (y + 0.5f) * inv};
            float m = cov(sdBox(p, {0.5f, 0.5f}, {0.5f, 0.5f}, kCoverRadius), inv);
            float sh = smooth(0.45f, 1.0f, p.y) * kShadeAmount;
            row[x * 4 + 0] = (uint8_t)mixf(row[x * 4 + 0], kShadeColor.r, sh);
            row[x * 4 + 1] = (uint8_t)mixf(row[x * 4 + 1], kShadeColor.g, sh);
            row[x * 4 + 2] = (uint8_t)mixf(row[x * 4 + 2], kShadeColor.b, sh);
            row[x * 4 + 3] = (uint8_t)(row[x * 4 + 3] * m);
        }
    }
    return toTexture(ren, dst);
}

} // namespace art
