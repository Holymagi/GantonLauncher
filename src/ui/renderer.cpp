// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/renderer.hpp"

#include <SDL2/SDL_image.h>
#include <algorithm>
#include <cmath>

namespace {

float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

std::string utf8(uint32_t cp) {
    std::string s;
    if (cp < 0x80) {
        s += (char)cp;
    } else if (cp < 0x800) {
        s += (char)(0xC0 | (cp >> 6));
        s += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        s += (char)(0xE0 | (cp >> 12));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    } else {
        s += (char)(0xF0 | (cp >> 18));
        s += (char)(0x80 | ((cp >> 12) & 0x3F));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    }
    return s;
}

// NintendoExt private-use glyphs.
uint32_t btnCodepoint(Btn b) {
    switch (b) {
        case Btn::A:     return 0xE0E0;
        case Btn::B:     return 0xE0E1;
        case Btn::X:     return 0xE0E2;
        case Btn::Y:     return 0xE0E3;
        case Btn::L:     return 0xE0E4;
        case Btn::R:     return 0xE0E5;
        case Btn::Plus:  return 0xE0EF;
        case Btn::Minus: return 0xE0F0;
        case Btn::None:  break;
    }
    return 0xE0E0;
}

const char* btnAscii(Btn b) {
    switch (b) {
        case Btn::A:     return "[A]";
        case Btn::B:     return "[B]";
        case Btn::X:     return "[X]";
        case Btn::Y:     return "[Y]";
        case Btn::L:     return "[L]";
        case Btn::R:     return "[R]";
        case Btn::Plus:  return "[+]";
        case Btn::Minus: return "[-]";
        case Btn::None:  return "";
    }
    return "[?]";
}

} // namespace

bool Renderer::init(const void* fontData, size_t fontSize, const void* extData, size_t extSize,
                    std::string& err) {
    fontData_ = fontData;
    fontSize_ = fontSize;
    extData_  = extData;
    extSize_  = extSize;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        err = std::string("SDL_Init: ") + SDL_GetError();
        return false;
    }

    // Created exactly once at the fixed 1280x720 canvas; never resized afterwards.
    win_ = SDL_CreateWindow("GantonLauncher", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                            W, H, SDL_WINDOW_SHOWN);
    if (!win_) {
        err = std::string("SDL_CreateWindow: ") + SDL_GetError();
        return false;
    }
    ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren_) {
        err = std::string("SDL_CreateRenderer: ") + SDL_GetError();
        return false;
    }
    SDL_RenderSetLogicalSize(ren_, W, H);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);

    if (TTF_Init() < 0) {
        err = std::string("TTF_Init: ") + TTF_GetError();
        return false;
    }
    ttfOk_ = true;
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);

    if (!font(24, false)) {
        err = std::string("Font load failed: ") + TTF_GetError();
        return false;
    }

    // Button glyphs: only if NintendoExt actually provides them (emulators may not).
    extOk_ = false;
    if (extData_ && extSize_) {
        if (TTF_Font* ef = extFont(24))
            extOk_ = TTF_GlyphIsProvided32(ef, 0xE0E0) != 0;
    }

    // Pre-baked background gradient (scaled up with linear filtering).
    const int bw = 320, bh = 180;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, bw, bh, 32, SDL_PIXELFORMAT_RGBA32);
    if (s) {
        uint8_t* px = (uint8_t*)s->pixels;
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                float u = x / (float)(bw - 1), v = y / (float)(bh - 1);
                float dx = (u - 0.66f) * 1.78f, dy = v - 0.50f;
                float g = std::exp(-(dx * dx + dy * dy) * 1.9f);
                float top = 0.72f + 0.28f * smoothstep(0.0f, 0.30f, v);
                float bot = 1.0f - 0.25f * smoothstep(0.75f, 1.0f, v);
                float k = top * bot;
                float r = (5 + (34 - 5) * g) * k;
                float gg = (16 + (92 - 16) * g) * k;
                float b = (46 + (204 - 46) * g) * k;
                uint8_t* p = px + y * s->pitch + x * 4;
                p[0] = (uint8_t)clampf(r, 0, 255);
                p[1] = (uint8_t)clampf(gg, 0, 255);
                p[2] = (uint8_t)clampf(b, 0, 255);
                p[3] = 255;
            }
        }
        bgTex_ = SDL_CreateTextureFromSurface(ren_, s);
        if (bgTex_) SDL_SetTextureScaleMode(bgTex_, SDL_ScaleModeLinear);
        SDL_FreeSurface(s);
    }
    return true;
}

void Renderer::shutdown() {
    for (auto& kv : textCache_)
        if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    textCache_.clear();
    for (auto& kv : corners_)
        if (kv.second) SDL_DestroyTexture(kv.second);
    corners_.clear();
    if (bgTex_) SDL_DestroyTexture(bgTex_);
    bgTex_ = nullptr;

    for (auto& kv : fonts_) TTF_CloseFont(kv.second);
    fonts_.clear();
    for (auto& kv : extFonts_) TTF_CloseFont(kv.second);
    extFonts_.clear();

    if (ttfOk_) TTF_Quit();
    ttfOk_ = false;
    IMG_Quit();

    if (ren_) SDL_DestroyRenderer(ren_);
    ren_ = nullptr;
    if (win_) SDL_DestroyWindow(win_);
    win_ = nullptr;
    SDL_Quit();
}

void Renderer::beginFrame() {
    ++frame_;
    SDL_SetRenderDrawColor(ren_, 4, 12, 34, 255);
    SDL_RenderClear(ren_);
}

void Renderer::endFrame() { SDL_RenderPresent(ren_); }

void Renderer::endFrameFade(float f) {
    if (f > 0.f) fillRect({0, 0, (float)W, (float)H}, Color(0, 0, 0, (uint8_t)(clampf(f, 0, 1) * 255)));
    SDL_RenderPresent(ren_);
}

// ---------------------------------------------------------------- fonts / text

TTF_Font* Renderer::font(int size, bool bold) {
    int key = size * 2 + (bold ? 1 : 0);
    auto it = fonts_.find(key);
    if (it != fonts_.end()) return it->second;
    SDL_RWops* rw = SDL_RWFromConstMem(fontData_, (int)fontSize_);
    TTF_Font* f = rw ? TTF_OpenFontRW(rw, 1, size) : nullptr;
    if (f) {
        if (bold) TTF_SetFontStyle(f, TTF_STYLE_BOLD);
        TTF_SetFontHinting(f, TTF_HINTING_LIGHT);
    }
    fonts_[key] = f;
    return f;
}

TTF_Font* Renderer::extFont(int size) {
    auto it = extFonts_.find(size);
    if (it != extFonts_.end()) return it->second;
    SDL_RWops* rw = SDL_RWFromConstMem(extData_, (int)extSize_);
    TTF_Font* f = rw ? TTF_OpenFontRW(rw, 1, size) : nullptr;
    extFonts_[size] = f;
    return f;
}

Renderer::TextTex* Renderer::textTex(const std::string& s, int size, bool bold, bool ext) {
    if (s.empty()) return nullptr;
    std::string key;
    key.reserve(s.size() + 8);
    key += ext ? 'E' : (bold ? 'B' : 'R');
    key += std::to_string(size);
    key += '|';
    key += s;

    auto it = textCache_.find(key);
    if (it != textCache_.end()) {
        it->second.lastFrame = frame_;
        return &it->second;
    }

    TTF_Font* f = ext ? extFont(size) : font(size, bold);
    if (!f) return nullptr;
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), SDL_Color{255, 255, 255, 255});
    if (!surf) return nullptr;
    TextTex t;
    t.tex = SDL_CreateTextureFromSurface(ren_, surf);
    t.w = surf->w;
    t.h = surf->h;
    t.lastFrame = frame_;
    SDL_FreeSurface(surf);
    if (!t.tex) return nullptr;
    SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
    auto res = textCache_.emplace(key, t);
    return &res.first->second;
}

void Renderer::trimCache() {
    if (frame_ % 120 != 0 || textCache_.size() < 192) return;
    for (auto it = textCache_.begin(); it != textCache_.end();) {
        if (frame_ - it->second.lastFrame > 600) {
            if (it->second.tex) SDL_DestroyTexture(it->second.tex);
            it = textCache_.erase(it);
        } else {
            ++it;
        }
    }
}

int Renderer::textWidth(const std::string& s, int size, bool bold) {
    TextTex* t = textTex(s, size, bold, false);
    return t ? t->w : 0;
}

int Renderer::text(const std::string& s, float x, float yCenter, int size, Color c, bool bold,
                   HAlign align) {
    TextTex* t = textTex(s, size, bold, false);
    if (!t) return 0;
    float dx = x;
    if (align == HAlign::Center) dx = x - t->w * 0.5f;
    else if (align == HAlign::Right) dx = x - t->w;
    SDL_FRect dst{std::round(dx), std::round(yCenter - t->h * 0.5f), (float)t->w, (float)t->h};
    SDL_SetTextureColorMod(t->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t->tex, c.a);
    SDL_RenderCopyF(ren_, t->tex, nullptr, &dst);
    return t->w;
}

int Renderer::textFit(const std::string& s, float x, float yCenter, int size, Color c,
                      float maxWidth, bool bold, HAlign align) {
    if (textWidth(s, size, bold) <= maxWidth) return text(s, x, yCenter, size, c, bold, align);
    std::string cut = s;
    while (!cut.empty()) {
        // Pop one UTF-8 code point.
        do { cut.pop_back(); } while (!cut.empty() && ((unsigned char)cut.back() & 0xC0) == 0x80);
        std::string tryS = cut + "...";
        if (textWidth(tryS, size, bold) <= maxWidth) return text(tryS, x, yCenter, size, c, bold, align);
    }
    return 0;
}

int Renderer::buttonWidth(Btn b, int size) {
    if (b == Btn::None) return 0;
    if (extOk_) {
        TextTex* t = textTex(utf8(btnCodepoint(b)), size, false, true);
        if (t) return t->w;
    }
    return textWidth(btnAscii(b), (int)(size * 0.8f), true);
}

int Renderer::button(Btn b, float x, float yCenter, int size, Color c) {
    if (b == Btn::None) return 0;
    if (extOk_) {
        TextTex* t = textTex(utf8(btnCodepoint(b)), size, false, true);
        if (t) {
            SDL_FRect dst{std::round(x), std::round(yCenter - t->h * 0.5f), (float)t->w, (float)t->h};
            SDL_SetTextureColorMod(t->tex, c.r, c.g, c.b);
            SDL_SetTextureAlphaMod(t->tex, c.a);
            SDL_RenderCopyF(ren_, t->tex, nullptr, &dst);
            return t->w;
        }
    }
    return text(btnAscii(b), x, yCenter, (int)(size * 0.8f), c, true);
}

// ---------------------------------------------------------------- shapes

void Renderer::fillRect(const SDL_FRect& r, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, c.a);
    SDL_RenderFillRectF(ren_, &r);
}

SDL_Texture* Renderer::cornerTex(int radius, int thickness) {
    radius = std::max(1, radius);
    int key = radius * 256 + std::min(thickness, 255);
    auto it = corners_.find(key);
    if (it != corners_.end()) return it->second;

    int sz = radius * 2;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, sz, sz, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture* tex = nullptr;
    if (s) {
        for (int y = 0; y < sz; ++y) {
            uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
            for (int x = 0; x < sz; ++x) {
                float dx = x + 0.5f - radius, dy = y + 0.5f - radius;
                float d = std::sqrt(dx * dx + dy * dy);
                float cov = clampf(radius - d + 0.5f, 0, 1);
                if (thickness > 0) cov *= 1.f - clampf((radius - thickness) - d + 0.5f, 0, 1);
                row[x * 4 + 0] = 255;
                row[x * 4 + 1] = 255;
                row[x * 4 + 2] = 255;
                row[x * 4 + 3] = (uint8_t)(cov * 255.f + 0.5f);
            }
        }
        tex = SDL_CreateTextureFromSurface(ren_, s);
        if (tex) {
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
        }
        SDL_FreeSurface(s);
    }
    corners_[key] = tex;
    return tex;
}

void Renderer::fillRoundRect(const SDL_FRect& r, float radius, Color c) {
    if (r.w <= 0 || r.h <= 0 || c.a == 0) return;
    radius = std::min(radius, std::min(r.w, r.h) * 0.5f);
    if (radius < 1.f) {
        fillRect(r, c);
        return;
    }
    int R = (int)std::ceil(radius);
    SDL_Texture* t = cornerTex(R, 0);
    if (!t) {
        fillRect(r, c);
        return;
    }
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    float q = radius;
    SDL_Rect s0{0, 0, R, R}, s1{R, 0, R, R}, s2{0, R, R, R}, s3{R, R, R, R};
    SDL_FRect d0{r.x, r.y, q, q}, d1{r.x + r.w - q, r.y, q, q};
    SDL_FRect d2{r.x, r.y + r.h - q, q, q}, d3{r.x + r.w - q, r.y + r.h - q, q, q};
    SDL_RenderCopyF(ren_, t, &s0, &d0);
    SDL_RenderCopyF(ren_, t, &s1, &d1);
    SDL_RenderCopyF(ren_, t, &s2, &d2);
    SDL_RenderCopyF(ren_, t, &s3, &d3);
    fillRect({r.x + q, r.y, r.w - 2 * q, q}, c);
    fillRect({r.x, r.y + q, r.w, r.h - 2 * q}, c);
    fillRect({r.x + q, r.y + r.h - q, r.w - 2 * q, q}, c);
}

void Renderer::strokeRoundRect(const SDL_FRect& r, float radius, float thickness, Color c) {
    if (r.w <= 0 || r.h <= 0 || c.a == 0) return;
    radius = std::min(radius, std::min(r.w, r.h) * 0.5f);
    int R = std::max(1, (int)std::ceil(radius));
    int T = std::max(1, (int)std::round(thickness));
    float th = (float)T;
    if (radius < th) radius = th;
    SDL_Texture* t = cornerTex(R, T);
    if (t) {
        SDL_SetTextureColorMod(t, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(t, c.a);
        float q = radius;
        SDL_Rect s0{0, 0, R, R}, s1{R, 0, R, R}, s2{0, R, R, R}, s3{R, R, R, R};
        SDL_FRect d0{r.x, r.y, q, q}, d1{r.x + r.w - q, r.y, q, q};
        SDL_FRect d2{r.x, r.y + r.h - q, q, q}, d3{r.x + r.w - q, r.y + r.h - q, q, q};
        SDL_RenderCopyF(ren_, t, &s0, &d0);
        SDL_RenderCopyF(ren_, t, &s1, &d1);
        SDL_RenderCopyF(ren_, t, &s2, &d2);
        SDL_RenderCopyF(ren_, t, &s3, &d3);
    }
    float q = radius;
    fillRect({r.x + q, r.y, r.w - 2 * q, th}, c);
    fillRect({r.x + q, r.y + r.h - th, r.w - 2 * q, th}, c);
    fillRect({r.x, r.y + q, th, r.h - 2 * q}, c);
    fillRect({r.x + r.w - th, r.y + q, th, r.h - 2 * q}, c);
}

void Renderer::fillCircle(float cx, float cy, float radius, Color c) {
    int R = std::max(1, (int)std::ceil(radius));
    SDL_Texture* t = cornerTex(R, 0);
    if (!t) return;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    SDL_FRect d{cx - radius, cy - radius, radius * 2, radius * 2};
    SDL_RenderCopyF(ren_, t, nullptr, &d);
}

void Renderer::vGradient(const SDL_FRect& r, Color top, Color bottom) {
    SDL_Vertex v[4];
    SDL_Color ct{top.r, top.g, top.b, top.a}, cb{bottom.r, bottom.g, bottom.b, bottom.a};
    v[0] = {{r.x, r.y}, ct, {0, 0}};
    v[1] = {{r.x + r.w, r.y}, ct, {0, 0}};
    v[2] = {{r.x, r.y + r.h}, cb, {0, 0}};
    v[3] = {{r.x + r.w, r.y + r.h}, cb, {0, 0}};
    const int idx[6] = {0, 1, 2, 2, 1, 3};
    SDL_RenderGeometry(ren_, nullptr, v, 4, idx, 6);
}

void Renderer::texture(SDL_Texture* t, const SDL_FRect& dst, Color mod) {
    if (!t) return;
    SDL_SetTextureColorMod(t, mod.r, mod.g, mod.b);
    SDL_SetTextureAlphaMod(t, mod.a);
    SDL_RenderCopyF(ren_, t, nullptr, &dst);
}

// ---------------------------------------------------------------- background

void Renderer::background(float t) {
    if (bgTex_) {
        SDL_FRect full{0, 0, (float)W, (float)H};
        SDL_SetTextureColorMod(bgTex_, 255, 255, 255);
        SDL_SetTextureAlphaMod(bgTex_, 255);
        SDL_RenderCopyF(ren_, bgTex_, nullptr, &full);
    }

    // Soft light ribbons sweeping diagonally (bottom-left -> top-right).
    struct Ribbon {
        float base, slope, amp, freq, speed, phase, thick, alpha;
        uint8_t r, g, b;
    };
    static const Ribbon ribbons[] = {
        {560.f, -0.22f, 34.f, 0.0042f, 0.35f, 0.0f, 90.f, 0.16f, 110, 170, 255},
        {600.f, -0.26f, 26.f, 0.0055f, 0.27f, 1.7f, 46.f, 0.20f, 140, 195, 255},
        {520.f, -0.18f, 40.f, 0.0033f, 0.22f, 3.1f, 130.f, 0.10f, 80, 140, 240},
        {592.f, -0.25f, 26.f, 0.0055f, 0.27f, 1.75f, 3.f, 0.35f, 200, 225, 255},   // bright crest
    };

    const int N = 48;
    SDL_Vertex verts[(N + 1) * 3];
    int idx[N * 12];
    for (const Ribbon& rb : ribbons) {
        for (int i = 0; i <= N; ++i) {
            float x = -40.f + (W + 80.f) * i / N;
            float yc = rb.base + rb.slope * x + rb.amp * std::sin(x * rb.freq + t * rb.speed + rb.phase) +
                       rb.amp * 0.4f * std::sin(x * rb.freq * 2.3f - t * rb.speed * 0.7f + rb.phase * 1.3f);
            float th = rb.thick * (0.65f + 0.35f * std::sin(x * 0.0035f + t * 0.25f + rb.phase));
            uint8_t a = (uint8_t)(rb.alpha * 255.f);
            SDL_Color edge{rb.r, rb.g, rb.b, 0};
            SDL_Color mid{rb.r, rb.g, rb.b, a};
            verts[i * 3 + 0] = {{x, yc - th}, edge, {0, 0}};
            verts[i * 3 + 1] = {{x, yc}, mid, {0, 0}};
            verts[i * 3 + 2] = {{x, yc + th}, edge, {0, 0}};
        }
        int k = 0;
        for (int i = 0; i < N; ++i) {
            int a0 = i * 3, b0 = (i + 1) * 3;
            // top half
            idx[k++] = a0;     idx[k++] = b0;     idx[k++] = a0 + 1;
            idx[k++] = a0 + 1; idx[k++] = b0;     idx[k++] = b0 + 1;
            // bottom half
            idx[k++] = a0 + 1; idx[k++] = b0 + 1; idx[k++] = a0 + 2;
            idx[k++] = a0 + 2; idx[k++] = b0 + 1; idx[k++] = b0 + 2;
        }
        SDL_RenderGeometry(ren_, nullptr, verts, (N + 1) * 3, idx, k);
    }
}
