// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

// Size-checked image loading shared by the UI and the artwork worker thread (surfaces only).
namespace img {

// Largest picture we agree to decode: 4096 px per side and ~9.5 megapixels (~38 MB as RGBA).
inline constexpr int kMaxSide = 4096;
inline constexpr int64_t kMaxPixels = 9500000;

enum class Check { Ok, Unreadable, TooLarge };

// Reads only the PNG / JPEG / WebP header, so an oversized file is refused before any allocation.
Check probe(const std::string& path, int& w, int& h);

// Decodes to RGBA32. nullptr if missing, broken or over the limits above.
SDL_Surface* loadRgba(const std::string& path);

// Shrinks `src` (consumed) to w x h from the given crop without shimmering on large sources.
SDL_Surface* downscale(SDL_Surface* src, SDL_Rect crop, int w, int h);

// Centre-crops to the w:h shape and scales to w x h. With `keepSmall`, smaller artwork keeps its
// own resolution instead of being enlarged.
SDL_Surface* loadCropped(const std::string& path, int w, int h, bool keepSmall = false);

// Same for a picture held in memory, such as cover art embedded in a music file.
SDL_Surface* loadCroppedMem(const std::string& bytes, int w, int h);

void roundCorners(SDL_Surface* s, float radiusPx);

// A finished JPEG on the heap.
struct JpegData {
    std::unique_ptr<uint8_t, decltype(&std::free)> bytes{nullptr, &std::free};
    size_t size = 0;
};

enum class Encode { Ok, NoMemory, Failed };

// Flattens transparency onto the launcher's dark background and encodes an RGBA32 surface.
Encode encodeJpeg(SDL_Surface* s, JpegData& out, int quality = 92);

// encodeJpeg() plus an atomic write.
bool saveJpeg(SDL_Surface* s, const std::string& path, int quality = 92);

} // namespace img
