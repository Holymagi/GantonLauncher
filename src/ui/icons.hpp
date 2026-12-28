// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>
#include <string>

// Procedurally generated, anti-aliased artwork (100% original / BYOA-safe, cached once at boot).

enum class Icon {
    Update, Gamepad, Gear, Log, Trophy, Lock,
    Camera, Music, Community, Cpu,
    Play, Pause, Stop, Prev, Next, Shuffle, Repeat,
    WifiDot, WifiArc1, WifiArc2, WifiArc3,
    Check, Cross,
    // v0.4.0 additions
    Plus, Clock, Folder, SdCard, Info, Palette, Sidebar, Warn, Download, Trash,
    Search,
    Count
};

class IconSet {
public:
    bool build(SDL_Renderer* ren, int size = 128);
    void free();
    SDL_Texture* get(Icon i) const { return tex_[(int)i]; }

private:
    SDL_Texture* tex_[(int)Icon::Count] = {};
};

namespace art {

// Stylised original square/card cover art (BYOA-safe).
// style: 0 = Grove Street sunset & palms, 1 = Wangan neon sunset highway, 2 = urban dusk skyline.
SDL_Texture* buildCover(SDL_Renderer* ren, int style, int size);

// Corner radius of every cover texture, as a fraction of its side.
inline constexpr float kCoverRadius = 0.07f;

// User-supplied cover (sdmc). Center-cropped to a square with rounded corners and otherwise left
// untouched, because real box art carries its own logo. nullptr if missing/invalid.
SDL_Texture* loadUserCover(SDL_Renderer* ren, const std::string& path, int size);

// Wide hero banner size on the Home screen (1920x620 artwork scaled to the 1280px canvas).
inline constexpr int kHeroW = 1280;
inline constexpr int kHeroH = 413;

// Procedural hero banner, smoothly fading into obsidian at the bottom and edges.
// style: 0 = Grove sunset palms & powerlines, 1 = neon coastal highway, 2 = dusk city skyline, 3 = emerald grid.
SDL_Texture* buildHero(SDL_Renderer* ren, int style, int w = 640, int h = 207);

// Optional user-supplied hero banner (`sdmc:/switch/GantonLauncher/heroes/<id>.png|.jpg`).
SDL_Texture* loadUserHero(SDL_Renderer* ren, const std::string& path, int w = kHeroW,
                          int h = kHeroH);

} // namespace art
