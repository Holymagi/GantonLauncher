// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>
#include <string>

// Procedurally generated, anti-aliased artwork (no external asset files).

enum class Icon {
    Update, Gamepad, Gear, Log, Trophy, Lock,
    WifiDot, WifiArc1, WifiArc2, WifiArc3,
    Check, Cross,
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

// Stylised original cover art (BYOA-safe). style: 0 = sunset city, 1 = night highway, 2 = chrome emblem.
SDL_Texture* buildCover(SDL_Renderer* ren, int style, int size);

// User-supplied cover (sdmc). Center-cropped, rounded corners. nullptr if missing/invalid.
SDL_Texture* loadUserCover(SDL_Renderer* ren, const std::string& path, int size);

} // namespace art
