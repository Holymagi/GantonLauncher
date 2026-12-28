// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>
#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct PhotoEntry {
    std::string path;
    std::string filename;
    int yearMonth = 0;        // YYYY * 100 + MM (for Bulan | Semua Foto filter)
    int64_t sizeBytes = 0;
    int64_t mtime = 0;
    int origW = 0;
    int origH = 0;
    bool isScreenshot = false; // true = screenshot/PNG/widescreen, false = Kamera CJ snapshot
    int albumRegion = 0;       // 0 = Los Santos, 1 = San Fierro, 2 = Las Venturas
    bool favorite = false;
};

// Strictly read-only Gallery scanner + 16-slot LRU thumbnail cache + VRAM-safe lightbox loader.
// Favorites are stored non-destructively in `sdmc:/switch/GantonLauncher/gallery_favorites.txt`.
class GalleryViewer {
public:
    static constexpr const char* kGalleryDir = "sdmc:/switch/CarlNX/user/Gallery";
    static constexpr const char* kFavoritesPath =
        "sdmc:/switch/GantonLauncher/gallery_favorites.txt";
    static constexpr size_t kMaxThumbCache = 16; // Strict VRAM budget: max 16 downscaled thumbs
    static constexpr int kThumbW = 280;
    static constexpr int kThumbH = 158;

    void rescan();
    void shutdown();

    bool dirExists() const { return dirExists_; }
    const std::vector<PhotoEntry>& photos() const { return photos_; }
    int latestYearMonth() const { return latestYearMonth_; }
    std::string latestDateLabel() const { return dateLabel(latestTime_); }
    // "25 Des 2026" / "25 Dec 2026" in the active UI language, empty when unknown.
    static std::string dateLabel(int64_t mtime);

    // Toggles favorite flag on `photoIdx` and persists atomically to launcher config folder.
    bool toggleFavorite(size_t photoIdx);

    // Returns cached 16:9 rounded thumbnail texture, or decodes at most `budget` new images per frame.
    SDL_Texture* getOrLoadThumb(SDL_Renderer* sdlRen, size_t photoIdx, int& budget);
    void clearThumbs();

    // Single active fullscreen lightbox texture (capped at 1280x720 in VRAM).
    bool loadLightboxTexture(SDL_Renderer* sdlRen, size_t photoIdx);
    void freeLightboxTex();
    SDL_Texture* lightboxTex() const { return fullTex_; }
    int lightboxW() const { return fullTexW_; }
    int lightboxH() const { return fullTexH_; }

private:
    void loadFavoritesSet();
    bool saveFavoritesSet() const;
    void scanFolder(const std::string& dir, int forcedAlbum);

    struct ThumbNode {
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
        std::list<std::string>::iterator lruIt;
    };

    bool dirExists_ = false;
    std::vector<PhotoEntry> photos_;
    std::unordered_set<std::string> favNames_;
    int latestYearMonth_ = 0;
    int64_t latestTime_ = 0;

    std::list<std::string> lruOrder_;
    std::unordered_map<std::string, ThumbNode> thumbCache_;

    SDL_Texture* fullTex_ = nullptr;
    int fullTexW_ = 0;
    int fullTexH_ = 0;
};
