// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/gallery.hpp"

#include "config/settings.hpp"
#include "util/fs.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

namespace {

const char* kMonthsId[12] = {
    "Jan", "Feb", "Mar", "Apr", "Mei", "Jun",
    "Jul", "Agu", "Sep", "Okt", "Nov", "Des"
};

std::string toLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string trimLine(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool isSupportedImage(const std::string& name, std::string& outExt) {
    if (name.empty() || name[0] == '.') return false;
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return false;
    outExt = toLower(name.substr(dot + 1));
    return outExt == "jpg" || outExt == "jpeg" || outExt == "png" || outExt == "bmp";
}

// Natural descending string compare so `gallery24.jpg` sorts before `gallery3.jpg`.
int naturalCompare(const std::string& a, const std::string& b) {
    size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size()) {
        unsigned char ca = (unsigned char)a[ia];
        unsigned char cb = (unsigned char)b[ib];
        if (std::isdigit(ca) && std::isdigit(cb)) {
            size_t za = ia;
            while (za < a.size() && a[za] == '0') ++za;
            size_t ea = za;
            while (ea < a.size() && std::isdigit((unsigned char)a[ea])) ++ea;

            size_t zb = ib;
            while (zb < b.size() && b[zb] == '0') ++zb;
            size_t eb = zb;
            while (eb < b.size() && std::isdigit((unsigned char)b[eb])) ++eb;

            size_t lenA = ea - za, lenB = eb - zb;
            if (lenA != lenB) return lenA < lenB ? -1 : 1;
            int cmp = a.compare(za, lenA, b, zb, lenB);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
            ia = ea;
            ib = eb;
        } else {
            int la = std::tolower(ca), lb = std::tolower(cb);
            if (la != lb) return la < lb ? -1 : 1;
            ++ia;
            ++ib;
        }
    }
    if (ia == a.size() && ib == b.size()) return 0;
    return ia == a.size() ? -1 : 1;
}

void formatPhotoTime(time_t t, std::string& outDate, std::string& outClock, int& outYm) {
    outDate.clear();
    outClock.clear();
    outYm = 0;
    if (t <= 0) return;
    struct tm* lt = std::localtime(&t);
    if (!lt || lt->tm_year < 80) return;

    int yr = lt->tm_year + 1900;
    int mo = (lt->tm_mon >= 0 && lt->tm_mon < 12) ? lt->tm_mon : 0;
    outYm = yr * 100 + (mo + 1);

    char dbuf[32], tbuf[16];
    std::snprintf(dbuf, sizeof(dbuf), "%d %s %d", lt->tm_mday, kMonthsId[mo], yr);
    std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", lt->tm_hour, lt->tm_min);
    outDate = dbuf;
    outClock = tbuf;
}

int classifyAlbumRegion(const std::string& lowName) {
    if (lowName.find("sf") != std::string::npos || lowName.find("fierro") != std::string::npos) {
        return 1;
    }
    if (lowName.find("lv") != std::string::npos || lowName.find("venturas") != std::string::npos) {
        return 2;
    }
    if (lowName.find("ls") != std::string::npos || lowName.find("santos") != std::string::npos) {
        return 0;
    }
    // Deterministic hash bucket across the 3 San Andreas regions for untagged galleryN.jpg files
    uint32_t h = 2166136261u;
    for (unsigned char c : lowName) {
        h ^= c;
        h *= 16777619u;
    }
    return (int)(h % 3u);
}

} // namespace

void GalleryViewer::loadFavoritesSet() {
    favNames_.clear();
    std::string raw;
    if (!fsx::readAll(kFavoritesPath, raw, 256 * 1024)) return;

    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        if (nl == std::string::npos) nl = raw.size();
        std::string item = trimLine(raw.substr(pos, nl - pos));
        pos = nl + 1;
        if (!item.empty() && item[0] != '#') {
            favNames_.insert(item);
        }
    }
}

bool GalleryViewer::saveFavoritesSet() const {
    if (!fsx::mkdirs(Settings::kDir)) return false;
    std::string out = "# GantonLauncher gallery favorites (read-only overlay)\n";
    std::vector<std::string> sorted(favNames_.begin(), favNames_.end());
    std::sort(sorted.begin(), sorted.end());
    for (const std::string& fn : sorted) {
        out += fn + "\n";
    }
    return fsx::atomicWrite(kFavoritesPath, out);
}

void GalleryViewer::scanFolder(const std::string& dir, int forcedAlbum) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;

    while (struct dirent* e = readdir(d)) {
        std::string fname = e->d_name;
        if (fname.empty() || fname[0] == '.') continue;

        std::string full = dir + "/" + fname;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;

        if (S_ISDIR(st.st_mode) && forcedAlbum < 0) {
            // Support optional album subfolders inside Gallery/
            std::string lowDir = toLower(fname);
            int subAlbum = 0;
            if (lowDir.find("fierro") != std::string::npos || lowDir == "sf") subAlbum = 1;
            else if (lowDir.find("venturas") != std::string::npos || lowDir == "lv") subAlbum = 2;
            scanFolder(full, subAlbum);
            continue;
        }

        if (!S_ISREG(st.st_mode)) continue;
        std::string ext;
        if (!isSupportedImage(fname, ext)) continue;

        std::string low = toLower(fname);
        PhotoEntry p;
        p.path = full;
        p.filename = fname;
        p.sizeBytes = (int64_t)st.st_size;
        p.mtime = (int64_t)st.st_mtime;
        formatPhotoTime(st.st_mtime, p.dateLabel, p.timeLabel, p.yearMonth);
        p.isScreenshot = (ext == "png" || ext == "bmp" ||
                          low.find("screen") != std::string::npos ||
                          low.find("capture") != std::string::npos);
        p.albumRegion = (forcedAlbum >= 0) ? forcedAlbum : classifyAlbumRegion(low);
        p.favorite = (favNames_.find(fname) != favNames_.end());
        photos_.push_back(std::move(p));
    }
    closedir(d);
}

void GalleryViewer::rescan() {
    freeLightboxTex();
    clearThumbs();
    photos_.clear();
    latestYearMonth_ = 0;
    latestDateLabel_.clear();

    loadFavoritesSet();

    dirExists_ = fsx::isDir(kGalleryDir);
    if (!dirExists_) return;

    scanFolder(kGalleryDir, -1);

    std::sort(photos_.begin(), photos_.end(), [](const PhotoEntry& a, const PhotoEntry& b) {
        if (a.mtime > 0 && b.mtime > 0 && a.mtime != b.mtime) {
            return a.mtime > b.mtime;
        }
        int cmp = naturalCompare(a.filename, b.filename);
        if (cmp != 0) return cmp > 0;
        return a.filename > b.filename;
    });

    for (const PhotoEntry& p : photos_) {
        if (p.yearMonth > latestYearMonth_) latestYearMonth_ = p.yearMonth;
        if (latestDateLabel_.empty() && !p.dateLabel.empty()) latestDateLabel_ = p.dateLabel;
    }
}

void GalleryViewer::shutdown() {
    freeLightboxTex();
    clearThumbs();
    photos_.clear();
    favNames_.clear();
}

bool GalleryViewer::toggleFavorite(size_t photoIdx) {
    if (photoIdx >= photos_.size()) return false;
    PhotoEntry& pe = photos_[photoIdx];
    pe.favorite = !pe.favorite;
    if (pe.favorite) favNames_.insert(pe.filename);
    else favNames_.erase(pe.filename);
    saveFavoritesSet();
    return pe.favorite;
}

void GalleryViewer::freeLightboxTex() {
    if (fullTex_) {
        SDL_DestroyTexture(fullTex_);
        fullTex_ = nullptr;
    }
    fullTexW_ = 0;
    fullTexH_ = 0;
}

void GalleryViewer::clearThumbs() {
    for (auto& kv : thumbCache_) {
        if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    }
    thumbCache_.clear();
    lruOrder_.clear();
}

SDL_Texture* GalleryViewer::getOrLoadThumb(SDL_Renderer* sdlRen, size_t photoIdx, int& budget) {
    if (!sdlRen || photoIdx >= photos_.size()) return nullptr;
    PhotoEntry& pe = photos_[photoIdx];

    auto it = thumbCache_.find(pe.path);
    if (it != thumbCache_.end()) {
        lruOrder_.erase(it->second.lruIt);
        lruOrder_.push_front(pe.path);
        it->second.lruIt = lruOrder_.begin();
        return it->second.tex;
    }

    if (budget <= 0) return nullptr;
    --budget;

    SDL_Surface* raw = IMG_Load(pe.path.c_str());
    if (!raw) return nullptr;
    pe.origW = raw->w;
    pe.origH = raw->h;

    SDL_Surface* src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    if (!src) return nullptr;

    SDL_Surface* dst =
        SDL_CreateRGBSurfaceWithFormat(0, kThumbW, kThumbH, 32, SDL_PIXELFORMAT_RGBA32);
    if (!dst) {
        SDL_FreeSurface(src);
        return nullptr;
    }

    const float targetAspect = (float)kThumbW / (float)kThumbH;
    const float srcAspect = (src->h > 0) ? ((float)src->w / (float)src->h) : targetAspect;
    SDL_Rect sr{0, 0, src->w, src->h};
    if (srcAspect > targetAspect) {
        sr.w = std::max(1, (int)std::lround(src->h * targetAspect));
        sr.x = (src->w - sr.w) / 2;
    } else {
        sr.h = std::max(1, (int)std::lround(src->w / targetAspect));
        sr.y = (src->h - sr.h) / 2;
    }
    SDL_Rect dr{0, 0, kThumbW, kThumbH};
    if (SDL_SoftStretchLinear(src, &sr, dst, &dr) != 0) {
        SDL_BlitScaled(src, &sr, dst, &dr);
    }
    SDL_FreeSurface(src);

    // Smooth 11px anti-aliased rounded corners matching v0.4.0 Gallery mockup thumbnails
    const float r = 11.f;
    for (int y = 0; y < kThumbH; ++y) {
        uint8_t* row = (uint8_t*)dst->pixels + y * dst->pitch;
        for (int x = 0; x < kThumbW; ++x) {
            float dx = 0.f, dy = 0.f;
            if (x < r) dx = r - (x + 0.5f);
            else if (x >= kThumbW - r) dx = (x + 0.5f) - (kThumbW - r);
            if (y < r) dy = r - (y + 0.5f);
            else if (y >= kThumbH - r) dy = (y + 0.5f) - (kThumbH - r);
            if (dx > 0.f && dy > 0.f) {
                float dist = std::sqrt(dx * dx + dy * dy);
                float cov = std::max(0.f, std::min(1.f, r - dist + 0.5f));
                row[x * 4 + 3] = (uint8_t)(row[x * 4 + 3] * cov);
            }
        }
    }

    SDL_Texture* tex = SDL_CreateTextureFromSurface(sdlRen, dst);
    SDL_FreeSurface(dst);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);

    while (thumbCache_.size() >= kMaxThumbCache && !lruOrder_.empty()) {
        std::string victim = lruOrder_.back();
        lruOrder_.pop_back();
        auto vit = thumbCache_.find(victim);
        if (vit != thumbCache_.end()) {
            if (vit->second.tex) SDL_DestroyTexture(vit->second.tex);
            thumbCache_.erase(vit);
        }
    }

    lruOrder_.push_front(pe.path);
    ThumbNode node;
    node.tex = tex;
    node.w = kThumbW;
    node.h = kThumbH;
    node.lruIt = lruOrder_.begin();
    thumbCache_.emplace(pe.path, node);
    return tex;
}

bool GalleryViewer::loadLightboxTexture(SDL_Renderer* sdlRen, size_t photoIdx) {
    if (!sdlRen || photoIdx >= photos_.size()) return false;
    freeLightboxTex();

    PhotoEntry& pe = photos_[photoIdx];
    SDL_Surface* raw = IMG_Load(pe.path.c_str());
    if (!raw) return false;
    pe.origW = raw->w;
    pe.origH = raw->h;

    SDL_Surface* upload = raw;
    bool ownsUpload = false;

    // Strict Switch VRAM guardrail: cap fullscreen lightbox texture at 1280x720.
    if (raw->w > 1280 || raw->h > 720) {
        float sx = 1280.f / (float)raw->w;
        float sy = 720.f / (float)raw->h;
        float sc = std::min(sx, sy);
        int dw = std::max(1, (int)std::lround(raw->w * sc));
        int dh = std::max(1, (int)std::lround(raw->h * sc));

        SDL_Surface* rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
        if (rgba) {
            SDL_Surface* scaled =
                SDL_CreateRGBSurfaceWithFormat(0, dw, dh, 32, SDL_PIXELFORMAT_RGBA32);
            if (scaled) {
                SDL_Rect sr{0, 0, rgba->w, rgba->h};
                SDL_Rect dr{0, 0, dw, dh};
                if (SDL_SoftStretchLinear(rgba, &sr, scaled, &dr) != 0) {
                    SDL_BlitScaled(rgba, &sr, scaled, &dr);
                }
                upload = scaled;
                ownsUpload = true;
            }
            SDL_FreeSurface(rgba);
        }
    }

    fullTex_ = SDL_CreateTextureFromSurface(sdlRen, upload);
    if (fullTex_) {
        fullTexW_ = upload->w;
        fullTexH_ = upload->h;
        SDL_SetTextureBlendMode(fullTex_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(fullTex_, SDL_ScaleModeLinear);
    }
    if (ownsUpload && upload != raw) SDL_FreeSurface(upload);
    SDL_FreeSurface(raw);
    return fullTex_ != nullptr;
}
