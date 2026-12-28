// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

enum class ThemeId : int;

struct Color {
    uint8_t r, g, b, a;
    constexpr Color(uint8_t r_ = 255, uint8_t g_ = 255, uint8_t b_ = 255, uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}
    Color withAlpha(float f) const {
        float v = a * (f < 0 ? 0 : (f > 1 ? 1 : f));
        return Color(r, g, b, (uint8_t)(v + 0.5f));
    }
};

enum class HAlign { Left, Center, Right };

// Switch buttons used in prompts.
enum class Btn { None, A, B, X, Y, Plus, Minus, L, R, ZL, ZR };

class Renderer {
public:
    static constexpr int W = 1280;
    static constexpr int H = 720;

    // Font data must stay valid for the renderer's lifetime (shared mem / static buffer).
    bool init(const void* fontData, size_t fontSize, const void* extData, size_t extSize,
              std::string& err);
    void shutdown();

    SDL_Renderer* sdl() const { return ren_; }

    void setTextScale(float scale) {
        textScale_ = (scale < 0.85f) ? 0.85f : (scale > 1.25f ? 1.25f : scale);
    }
    float textScale() const { return textScale_; }

    void beginFrame();
    void endFrame();
    void endFrameFade(float fadeToBlack);   // 0..1 overlay before present

    // Clipping for scrollable panels (strictly above FooterBar).
    void setClip(const SDL_FRect& r);
    void clearClip();

    // ---- Text (y = vertical centre of the line) ----
    int  textWidth(const std::string& s, int size, bool bold = false);
    int  text(const std::string& s, float x, float yCenter, int size, Color c,
              bool bold = false, HAlign align = HAlign::Left);
    // Draw text clipped with "..." to maxWidth.
    int  textFit(const std::string& s, float x, float yCenter, int size, Color c,
                 float maxWidth, bool bold = false, HAlign align = HAlign::Left);

    // Button glyph (NintendoExt) or "[A]" ASCII fallback. Returns drawn width.
    bool hasButtonGlyphs() const { return extOk_; }
    int  buttonWidth(Btn b, int size);
    int  button(Btn b, float x, float yCenter, int size, Color c);

    // ---- Shapes ----
    void fillRect(const SDL_FRect& r, Color c);
    void fillRoundRect(const SDL_FRect& r, float radius, Color c);
    void strokeRoundRect(const SDL_FRect& r, float radius, float thickness, Color c);
    void fillCircle(float cx, float cy, float radius, Color c);
    void vGradient(const SDL_FRect& r, Color top, Color bottom);
    void hGradient(const SDL_FRect& r, Color left, Color right);
    void texture(SDL_Texture* t, const SDL_FRect& dst, Color mod = Color());
    // Aspect-preserving crop-to-fill. `focalY` picks the kept band when the source is taller than
    // `dst`: 0 = top, 0.5 = centre, 1 = bottom.
    void textureCover(SDL_Texture* t, const SDL_FRect& dst, Color mod = Color(),
                      float focalY = 0.5f);

    // Cached obsidian + ambient radial glow background (zero CPU per-pixel work per frame).
    // `glowPct`: 0 = off, 60 = default medium, 100 = high.
    void background(float timeSec, ThemeId theme, int glowPct = 60);

    // Releases cached text textures not used for a while.
    void trimCache();

private:
    void rebuildBgTexture(ThemeId theme, int glowPct);
    int  scaledSize(int size) const;

    TTF_Font* font(int size, bool bold);
    TTF_Font* extFont(int size);
    struct TextTex {
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
        uint32_t lastFrame = 0;
    };
    TextTex* textTex(const std::string& s, int size, bool bold, bool ext);
    SDL_Texture* cornerTex(int radius, int thickness);

    SDL_Window*   win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    bool ttfOk_ = false;

    const void* fontData_ = nullptr;
    size_t fontSize_ = 0;
    const void* extData_ = nullptr;
    size_t extSize_ = 0;
    bool extOk_ = false;
    float textScale_ = 1.0f;

    std::map<int, TTF_Font*> fonts_;      // key: size*2 + bold
    std::map<int, TTF_Font*> extFonts_;
    std::unordered_map<std::string, TextTex> textCache_;
    std::map<int, SDL_Texture*> corners_; // key: radius*256 + thickness
    SDL_Texture* bgTex_ = nullptr;
    int bgThemeIdx_ = -1;
    int bgGlowPct_ = -1;
    uint32_t frame_ = 0;
};
