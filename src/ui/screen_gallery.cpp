// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_gallery.hpp"
#include "ui/i18n.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;

namespace {

constexpr int kCols = 4;
constexpr float kColGap = 16.f;
constexpr float kRowGap = 16.f;
constexpr float kSideW  = 264.f;

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);

const char* filterDisplayName(GalleryFilter f) {
    switch (f) {
        case GalleryFilter::SemuaFoto:        return L("Semua Foto", "All Photos");
        case GalleryFilter::Favorit:          return L("Favorit", "Favorites");
        case GalleryFilter::Terbaru:          return L("Terbaru", "Newest");
        case GalleryFilter::KameraCj:         return L("Kamera CJ", "CJ's Camera");
        case GalleryFilter::Screenshot:       return "Screenshot";
        case GalleryFilter::AlbumLosSantos:   return "Los Santos";
        case GalleryFilter::AlbumSanFierro:   return "San Fierro";
        case GalleryFilter::AlbumLasVenturas: return "Las Venturas";
        case GalleryFilter::Count:            break;
    }
    return L("Semua Foto", "All Photos");
}

Icon filterIcon(GalleryFilter f) {
    switch (f) {
        case GalleryFilter::SemuaFoto:        return Icon::Camera;
        case GalleryFilter::Favorit:          return Icon::Community;
        case GalleryFilter::Terbaru:          return Icon::Clock;
        case GalleryFilter::KameraCj:         return Icon::Camera;
        case GalleryFilter::Screenshot:       return Icon::Sidebar;
        case GalleryFilter::AlbumLosSantos:
        case GalleryFilter::AlbumSanFierro:
        case GalleryFilter::AlbumLasVenturas: return Icon::Folder;
        case GalleryFilter::Count:            break;
    }
    return Icon::Camera;
}

std::string fmtBytes(int64_t bytes) {
    char buf[32];
    if (bytes >= 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", (double)bytes / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f KB", std::max(0.1, (double)bytes / 1024.0));
    }
    return buf;
}

} // namespace

GalleryCmd GalleryScreen::emitToast(const std::string& msg, GalleryCmd kind) {
    toastMsg_ = msg;
    return kind;
}

void GalleryScreen::open() {
    lightbox_ = false;
    store_.rescan();
    inSidebar_ = false;
    rebuildFilteredList();
}

void GalleryScreen::onClose() {
    lightbox_ = false;
    store_.freeLightboxTex();
}

void GalleryScreen::shutdown() {
    lightbox_ = false;
    store_.shutdown();
    filtered_.clear();
}

void GalleryScreen::rebuildFilteredList() {
    filtered_.clear();
    const auto& all = store_.photos();
    const int latestYm = store_.latestYearMonth();

    for (size_t i = 0; i < all.size(); ++i) {
        const PhotoEntry& p = all[i];
        if (monthOnly_ && latestYm > 0 && p.yearMonth != latestYm) continue;

        bool match = true;
        switch (filter_) {
            case GalleryFilter::SemuaFoto:        match = true; break;
            case GalleryFilter::Favorit:          match = p.favorite; break;
            case GalleryFilter::Terbaru:          match = (filtered_.size() < 24); break;
            case GalleryFilter::KameraCj:         match = !p.isScreenshot; break;
            case GalleryFilter::Screenshot:       match = p.isScreenshot; break;
            case GalleryFilter::AlbumLosSantos:   match = (p.albumRegion == 0); break;
            case GalleryFilter::AlbumSanFierro:   match = (p.albumRegion == 1); break;
            case GalleryFilter::AlbumLasVenturas: match = (p.albumRegion == 2); break;
            case GalleryFilter::Count:            break;
        }
        if (match) filtered_.push_back(i);
    }

    if (oldestFirst_ && filtered_.size() > 1) {
        std::reverse(filtered_.begin(), filtered_.end());
    }

    gridFocus_ = std::max(0, std::min(gridFocus_, std::max(0, (int)filtered_.size() - 1)));
    scrollPx_ = std::max(0.f, std::min(scrollPx_, maxGridScrollPx()));
}

float GalleryScreen::maxGridScrollPx() const {
    if (filtered_.empty()) return 0.f;
    int rows = ((int)filtered_.size() + kCols - 1) / kCols;
    float totalH = rows * lastCellH_ + std::max(0, rows - 1) * kRowGap + 56.f; // room for floating pill
    return std::max(0.f, totalH - gridViewH_);
}

void GalleryScreen::ensureGridFocusVisible() {
    if (filtered_.empty()) {
        gridFocus_ = 0;
        scrollPx_ = 0.f;
        return;
    }
    gridFocus_ = std::max(0, std::min(gridFocus_, (int)filtered_.size() - 1));
    int row = gridFocus_ / kCols;
    float stride = lastCellH_ + kRowGap;
    float top = row * stride;
    float bot = top + lastCellH_;
    float safeH = std::max(100.f, gridViewH_ - 54.f);
    if (top < scrollPx_) scrollPx_ = top;
    else if (bot > scrollPx_ + safeH) scrollPx_ = bot - safeH;
    scrollPx_ = std::max(0.f, std::min(scrollPx_, maxGridScrollPx()));
}

void GalleryScreen::openLightboxAtFiltered(SDL_Renderer* sdlRen, int filteredPos) {
    if (!sdlRen || filtered_.empty()) return;
    int n = (int)filtered_.size();
    lightboxPos_ = ((filteredPos % n) + n) % n;
    gridFocus_ = lightboxPos_;
    ensureGridFocusVisible();

    if (store_.loadLightboxTexture(sdlRen, filtered_[(size_t)lightboxPos_])) {
        lightbox_ = true;
    }
}

void GalleryScreen::stepLightbox(SDL_Renderer* sdlRen, int delta) {
    if (filtered_.empty()) return;
    openLightboxAtFiltered(sdlRen, lightboxPos_ + delta);
}

GalleryCmd GalleryScreen::handleButtons(uint64_t down, uint64_t nav, SDL_Renderer* sdlRen) {
    // 1. FULLSCREEN LIGHTBOX MODE
    if (lightbox_) {
        if (down & (HidNpadButton_B | HidNpadButton_Minus)) {
            lightbox_ = false;
            store_.freeLightboxTex();
            return GalleryCmd::None;
        }
        if ((nav & HidNpadButton_AnyLeft) || (down & HidNpadButton_L)) {
            stepLightbox(sdlRen, -1);
        } else if ((nav & HidNpadButton_AnyRight) || (down & HidNpadButton_R)) {
            stepLightbox(sdlRen, 1);
        } else if ((down & HidNpadButton_X) && !filtered_.empty()) {
            size_t pIdx = filtered_[(size_t)lightboxPos_];
            bool fav = store_.toggleFavorite(pIdx);
            return emitToast(fav ? L("Ditambahkan ke Favorit", "Added to Favorites") : L("Dihapus dari Favorit", "Removed from Favorites"),
                             GalleryCmd::ToastInfo);
        }
        return GalleryCmd::None;
    }

    // 2. GLOBAL SHORTCUTS IN GRID / SIDEBAR MODE
    if (down & HidNpadButton_Y) {
        sidebarVisible_ = !sidebarVisible_;
        if (!sidebarVisible_) inSidebar_ = false;
        ensureGridFocusVisible();
        return GalleryCmd::None;
    }
    if (down & HidNpadButton_Plus) {
        store_.rescan();
        rebuildFilteredList();
        char buf[96];
        std::snprintf(buf, sizeof(buf), L("Galeri dipindai ulang (%zu foto ditemukan)",
                                          "Gallery rescanned (%zu photos found)"),
                      store_.photos().size());
        return emitToast(buf, GalleryCmd::ToastSuccess);
    }
    if ((down & HidNpadButton_L) || (down & HidNpadButton_R)) {
        monthOnly_ = !monthOnly_;
        gridFocus_ = 0;
        scrollPx_ = 0.f;
        rebuildFilteredList();
        return GalleryCmd::None;
    }
    if ((down & HidNpadButton_X)) {
        if (!filtered_.empty() && !inSidebar_) {
            size_t pIdx = filtered_[(size_t)gridFocus_];
            bool fav = store_.toggleFavorite(pIdx);
            if (filter_ == GalleryFilter::Favorit && !fav) {
                rebuildFilteredList();
            }
            return emitToast(fav ? L("Foto ditandai Favorit", "Photo marked as Favorite") : L("Tanda Favorit dihapus",
                                                               "Favorite mark removed"),
                             GalleryCmd::ToastInfo);
        } else {
            store_.rescan();
            rebuildFilteredList();
            return emitToast(L("Folder Galeri dipindai ulang", "Gallery folder rescanned"), GalleryCmd::ToastSuccess);
        }
    }

    // 3. SIDEBAR NAVIGATION
    if (inSidebar_ && sidebarVisible_) {
        if (down & HidNpadButton_B) return GalleryCmd::Back;

        if (nav & HidNpadButton_AnyUp) {
            int p = (((int)filter_ - 1) % (int)GalleryFilter::Count + (int)GalleryFilter::Count) %
                    (int)GalleryFilter::Count;
            filter_ = (GalleryFilter)p;
            gridFocus_ = 0;
            scrollPx_ = 0.f;
            rebuildFilteredList();
        } else if (nav & HidNpadButton_AnyDown) {
            int n = ((int)filter_ + 1) % (int)GalleryFilter::Count;
            filter_ = (GalleryFilter)n;
            gridFocus_ = 0;
            scrollPx_ = 0.f;
            rebuildFilteredList();
        } else if ((down & HidNpadButton_A) || (nav & HidNpadButton_AnyRight)) {
            if (!filtered_.empty()) {
                inSidebar_ = false;
            }
        }
        return GalleryCmd::None;
    }

    // 4. 4-COLUMN PHOTO GRID NAVIGATION
    if (down & HidNpadButton_B) return GalleryCmd::Back;

    if (filtered_.empty()) {
        if ((nav & HidNpadButton_AnyLeft) && sidebarVisible_) {
            inSidebar_ = true;
        } else if (down & HidNpadButton_A) {
            store_.rescan();
            rebuildFilteredList();
            return emitToast(L("Folder Galeri dipindai ulang", "Gallery folder rescanned"), GalleryCmd::ToastInfo);
        }
        return GalleryCmd::None;
    }

    int n = (int)filtered_.size();
    if (nav & HidNpadButton_AnyLeft) {
        if ((gridFocus_ % kCols == 0) && sidebarVisible_) {
            inSidebar_ = true;
        } else if (gridFocus_ > 0) {
            --gridFocus_;
            ensureGridFocusVisible();
        }
    } else if (nav & HidNpadButton_AnyRight) {
        if (gridFocus_ + 1 < n) {
            ++gridFocus_;
            ensureGridFocusVisible();
        }
    } else if (nav & HidNpadButton_AnyUp) {
        if (gridFocus_ >= kCols) {
            gridFocus_ -= kCols;
            ensureGridFocusVisible();
        }
    } else if (nav & HidNpadButton_AnyDown) {
        if (gridFocus_ + kCols < n) {
            gridFocus_ += kCols;
        } else {
            gridFocus_ = n - 1;
        }
        ensureGridFocusVisible();
    }

    if (down & HidNpadButton_A) {
        openLightboxAtFiltered(sdlRen, gridFocus_);
    }
    return GalleryCmd::None;
}

void GalleryScreen::handleTouchDrag(float dy) {
    if (lightbox_ || filtered_.empty()) return;
    scrollPx_ = std::max(0.f, std::min(scrollPx_ - dy, maxGridScrollPx()));
}

void GalleryScreen::handleTouchUp(float totalDx, float totalDy, bool wasDrag,
                                  SDL_Renderer* sdlRen) {
    if (wasDrag && lightbox_ && filtered_.size() > 1 && sdlRen) {
        if (std::fabs(totalDx) >= 48.f && std::fabs(totalDx) > std::fabs(totalDy) * 1.15f) {
            stepLightbox(sdlRen, totalDx < 0.f ? 1 : -1);
        }
    }
}

GalleryCmd GalleryScreen::handleTap(float x, float y, SDL_Renderer* sdlRen) {
    if (lightbox_) {
        int fa = ui::hitFooterBar(footerItems_, x, y);
        if (fa == 1) { stepLightbox(sdlRen, -1); return GalleryCmd::None; }
        if (fa == 2) { stepLightbox(sdlRen, 1);  return GalleryCmd::None; }
        if (fa == 3 && !filtered_.empty()) {
            bool fav = store_.toggleFavorite(filtered_[(size_t)lightboxPos_]);
            return emitToast(fav ? L("Ditambahkan ke Favorit", "Added to Favorites") : L("Dihapus dari Favorit", "Removed from Favorites"),
                             GalleryCmd::ToastInfo);
        }
        if (fa == 4) {
            lightbox_ = false;
            store_.freeLightboxTex();
            return GalleryCmd::None;
        }
        if (ui::rectContains(lbPrevRect_, x, y)) { stepLightbox(sdlRen, -1); return GalleryCmd::None; }
        if (ui::rectContains(lbNextRect_, x, y)) { stepLightbox(sdlRen, 1);  return GalleryCmd::None; }
        if (ui::rectContains(topBar_.breadcrumbBackRect, x, y) ||
            (!ui::rectContains(lbImageRect_, x, y) && y > ui::kTopBarH && y < ui::kFooterY)) {
            lightbox_ = false;
            store_.freeLightboxTex();
        }
        return GalleryCmd::None;
    }

    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return GalleryCmd::Back;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return GalleryCmd::OpenDeviceCheck;

    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa == 1 && !filtered_.empty()) {
        openLightboxAtFiltered(sdlRen, gridFocus_);
        return GalleryCmd::None;
    }
    if (fa == 2) return GalleryCmd::Back;
    if (fa == 3) {
        if (!filtered_.empty()) {
            bool fav = store_.toggleFavorite(filtered_[(size_t)gridFocus_]);
            if (filter_ == GalleryFilter::Favorit && !fav) rebuildFilteredList();
            return emitToast(fav ? L("Foto ditandai Favorit", "Photo marked as Favorite") : L("Tanda Favorit dihapus",
                                                               "Favorite mark removed"),
                             GalleryCmd::ToastInfo);
        }
        store_.rescan();
        rebuildFilteredList();
        return emitToast(L("Folder Galeri dipindai ulang", "Gallery folder rescanned"), GalleryCmd::ToastSuccess);
    }
    if (fa == 4) {
        sidebarVisible_ = !sidebarVisible_;
        if (!sidebarVisible_) inSidebar_ = false;
        return GalleryCmd::None;
    }
    if (fa == 5) {
        store_.rescan();
        rebuildFilteredList();
        return emitToast(L("Folder Galeri dipindai ulang", "Gallery folder rescanned"), GalleryCmd::ToastSuccess);
    }

    if (ui::rectContains(sidebarToggleRect_, x, y)) {
        sidebarVisible_ = !sidebarVisible_;
        if (!sidebarVisible_) inSidebar_ = false;
        return GalleryCmd::None;
    }

    if (sidebarVisible_) {
        for (int i = 0; i < (int)GalleryFilter::Count; ++i) {
            if (ui::rectContains(sidebarItemRects_[i], x, y)) {
                filter_ = (GalleryFilter)i;
                inSidebar_ = false;
                gridFocus_ = 0;
                scrollPx_ = 0.f;
                rebuildFilteredList();
                return GalleryCmd::None;
            }
        }
    }

    if (ui::rectContains(sortBtnRect_, x, y)) {
        oldestFirst_ = !oldestFirst_;
        rebuildFilteredList();
        return emitToast(oldestFirst_ ? L("Urutan: Terlama lebih dulu",
                                          "Sort: oldest first") : L("Urutan: Terbaru lebih dulu",
                                                                         "Sort: newest first"),
                         GalleryCmd::ToastInfo);
    }
    if (ui::rectContains(rescanBtnRect_, x, y) || ui::rectContains(emptyRescanRect_, x, y)) {
        store_.rescan();
        rebuildFilteredList();
        return emitToast(L("Folder Galeri dipindai ulang", "Gallery folder rescanned"), GalleryCmd::ToastSuccess);
    }

    // Floating "Bulan | Semua Foto" pill
    if (ui::rectContains(pillMonthRect_, x, y)) {
        if (!monthOnly_) {
            monthOnly_ = true;
            gridFocus_ = 0;
            scrollPx_ = 0.f;
            rebuildFilteredList();
        }
        return GalleryCmd::None;
    }
    if (ui::rectContains(pillAllRect_, x, y)) {
        if (monthOnly_) {
            monthOnly_ = false;
            gridFocus_ = 0;
            scrollPx_ = 0.f;
            rebuildFilteredList();
        }
        return GalleryCmd::None;
    }

    // Thumbnail taps
    for (const CellHit& ch : visibleCells_) {
        if (ui::rectContains(ch.rect, x, y)) {
            inSidebar_ = false;
            if (gridFocus_ == ch.filteredPos) {
                openLightboxAtFiltered(sdlRen, ch.filteredPos);
            } else {
                gridFocus_ = ch.filteredPos;
            }
            return GalleryCmd::None;
        }
    }
    return GalleryCmd::None;
}

void GalleryScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    visibleCells_.clear();
    emptyRescanRect_ = {0, 0, 0, 0};

    // =========================================================================
    // FULLSCREEN LIGHTBOX VIEW
    // =========================================================================
    if (lightbox_ && store_.lightboxTex() && !filtered_.empty()) {
        r.fillRect({0.f, ui::kTopBarH, (float)Renderer::W, ui::kFooterY - ui::kTopBarH},
                   Color(5, 9, 12, 246));

        size_t pIdx = filtered_[(size_t)std::max(0, std::min(lightboxPos_, (int)filtered_.size() - 1))];
        const PhotoEntry& pe = store_.photos()[pIdx];

        const float maxW = 1100.f, maxH = 516.f;
        float iw = (float)std::max(1, store_.lightboxW());
        float ih = (float)std::max(1, store_.lightboxH());
        float sc = std::min(maxW / iw, maxH / ih);
        float dw = std::round(iw * sc);
        float dh = std::round(ih * sc);
        lbImageRect_ = {(Renderer::W - dw) * 0.5f, 344.f - dh * 0.5f, dw, dh};

        r.fillRoundRect({lbImageRect_.x - 4.f, lbImageRect_.y - 4.f, dw + 8.f, dh + 8.f}, 10.f,
                        Color(0, 0, 0, 180));
        r.texture(store_.lightboxTex(), lbImageRect_);
        r.strokeRoundRect({lbImageRect_.x - 1.5f, lbImageRect_.y - 1.5f, dw + 3.f, dh + 3.f}, 8.f,
                          1.5f, pal.accent.withAlpha(0.70f));

        if (pe.favorite) {
            r.fillCircle(lbImageRect_.x + dw - 24.f, lbImageRect_.y + 24.f, 15.f,
                         Color(10, 16, 20, 200));
            r.texture(ctx.icons.get(Icon::Community),
                      {lbImageRect_.x + dw - 33.f, lbImageRect_.y + 15.f, 18.f, 18.f}, kWhite);
        }

        // Metadata caption below lightbox image
        const std::string photoDate = GalleryViewer::dateLabel(pe.mtime);
        char capBuf[320];
        std::snprintf(capBuf, sizeof(capBuf), "%d / %zu  \xE2\x80\xA2  %s  \xE2\x80\xA2  %s  \xE2\x80\xA2  %s",
                      lightboxPos_ + 1, filtered_.size(), pe.filename.c_str(),
                      photoDate.empty() ? "CarlNX" : photoDate.c_str(),
                      fmtBytes(pe.sizeBytes).c_str());
        r.textFit(capBuf, Renderer::W * 0.5f, 636.f, 13, kMuted, 980.f, false, HAlign::Center);

        lbPrevRect_ = {20.f, 314.f, 46.f, 64.f};
        lbNextRect_ = {Renderer::W - 66.f, 314.f, 46.f, 64.f};
        if (filtered_.size() > 1) {
            ui::drawSecondaryButton(r, ctx, lbPrevRect_, "<", false);
            ui::drawSecondaryButton(r, ctx, lbNextRect_, ">", false);
        }

        topBar_.isHomeTabs = false;
        topBar_.breadcrumbs = {L("Beranda", "Home"), L("Galeri", "Gallery"), pe.filename};
        ui::drawTopBar(r, ctx, topBar_);

        footerItems_.clear();
        footerItems_.push_back({Btn::L, L("Sebelumnya", "Previous"), 1});
        footerItems_.push_back({Btn::R, L("Berikutnya", "Next"), 2});
        footerItems_.push_back({Btn::X, pe.favorite ? L("Hapus Favorit", "Unfavorite") : L("Favorit", "Favorites"), 3});
        footerItems_.push_back({Btn::B, L("Kembali ke Grid", "Back to Grid"), 4});
        ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
        return;
    }

    // =========================================================================
    // 1. COLLAPSIBLE LEFT SIDEBAR (Matches SettingsSidebar & Galeri Mockup!)
    // =========================================================================
    for (auto& sr : sidebarItemRects_) sr = {0, 0, 0, 0};

    if (sidebarVisible_) {
        r.fillRect({0.f, ui::kTopBarH, kSideW, ui::kFooterY - ui::kTopBarH},
                   Color(10, 16, 20, 148));
        r.fillRect({kSideW, ui::kTopBarH, 1.f, ui::kFooterY - ui::kTopBarH},
                   Color(255, 255, 255, 20));

        const float headY = ui::kTopBarH + 38.f;
        r.text(L("GALERI", "GALLERY"), 24.f, headY, 12, kMuted, true);

        sidebarToggleRect_ = {kSideW - 50.f, headY - 15.f, 32.f, 30.f};
        ui::drawIconButton(r, ctx, sidebarToggleRect_, Icon::Sidebar, false, 8.f);

        auto drawSideItem = [&](int idx, float y) {
            GalleryFilter gf = (GalleryFilter)idx;
            SDL_FRect rc{16.f, y, kSideW - 32.f, 40.f};
            sidebarItemRects_[idx] = rc;
            bool active = (filter_ == gf);
            bool pressed = ctx.touch.active && ui::rectContains(rc, ctx.touch.x, ctx.touch.y);

            // Inactive items MUST be clean/borderless; ONLY active item gets emerald glass + border!
            if (active) {
                r.fillRoundRect(rc, 10.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 38));
                r.strokeRoundRect(rc, 10.f, inSidebar_ ? 1.8f : 1.2f,
                                  pal.accent.withAlpha(inSidebar_ ? 0.95f : 0.62f));
            } else if (pressed) {
                r.fillRoundRect(rc, 10.f, Color(255, 255, 255, 16));
            }

            float cy = rc.y + 20.f;
            r.texture(ctx.icons.get(filterIcon(gf)), {rc.x + 12.f, cy - 9.f, 18.f, 18.f},
                      active ? pal.accentSoft : kMuted);
            r.text(filterDisplayName(gf), rc.x + 40.f, cy, 14,
                   active ? pal.accentSoft : kWhite.withAlpha(0.86f), active);
        };

        float sy = ui::kTopBarH + 68.f;
        for (int i = 0; i < 5; ++i) {
            drawSideItem(i, sy);
            sy += 44.f;
        }

        // Divider + ALBUM section
        r.fillRect({22.f, sy + 10.f, kSideW - 44.f, 1.f}, Color(255, 255, 255, 18));
        r.text(L("ALBUM", "ALBUMS"), 24.f, sy + 36.f, 12, kMuted, true);
        sy += 56.f;
        for (int i = 5; i < 8; ++i) {
            drawSideItem(i, sy);
            sy += 44.f;
        }
    }

    // =========================================================================
    // 2. RIGHT CONTENT AREA (4-Column Grid + Clean Empty State + Floating Pill)
    // =========================================================================
    const float gridX = sidebarVisible_ ? (kSideW + 28.f) : 40.f;
    const float gridRight = 1242.f;
    const float gridW = gridRight - gridX;

    // Top section title & metadata
    r.text(L("Galeri Foto", "Photo Gallery"), gridX, 94.f, 23, kWhite, true);
    std::string datePrefix = store_.latestDateLabel().empty() ? "CarlNX"
                                                              : store_.latestDateLabel();
    char subMeta[160];
    if (filter_ == GalleryFilter::SemuaFoto) {
        std::snprintf(subMeta, sizeof(subMeta), L("%s  \xE2\x80\xA2  %zu Foto (CarlNX)",
                                                  "%s  \xE2\x80\xA2  %zu Photos (CarlNX)"),
                      datePrefix.c_str(), filtered_.size());
    } else {
        std::snprintf(subMeta, sizeof(subMeta), L("%s  \xE2\x80\xA2  %zu Foto (%s)",
                                                  "%s  \xE2\x80\xA2  %zu Photos (%s)"),
                      datePrefix.c_str(), filtered_.size(), filterDisplayName(filter_));
    }
    r.text(subMeta, gridX, 120.f, 13, kMuted);

    // Top-right controls: [Sidebar] (when collapsed), [Sort], [Pindai]
    rescanBtnRect_ = {gridRight - 96.f, 84.f, 96.f, 34.f};
    ui::drawSecondaryButton(r, ctx, rescanBtnRect_, L("Pindai", "Scan"), false, Icon::Update, Btn::None, 9.f);

    sortBtnRect_ = {rescanBtnRect_.x - 10.f - 96.f, 84.f, 96.f, 34.f};
    ui::drawSecondaryButton(r, ctx, sortBtnRect_, oldestFirst_ ? L("Terlama", "Oldest") : L("Terbaru", "Newest"), false,
                            Icon::Clock, Btn::None, 9.f);

    if (!sidebarVisible_) {
        sidebarToggleRect_ = {sortBtnRect_.x - 10.f - 36.f, 84.f, 36.f, 34.f};
        ui::drawIconButton(r, ctx, sidebarToggleRect_, Icon::Sidebar, false, 9.f);
    }

    const SDL_FRect gridArea{gridX, 146.f, gridW, ui::kFooterY - 8.f - 146.f};
    gridViewH_ = gridArea.h;

    const float cellW = (gridW - (kCols - 1) * kColGap) / (float)kCols;
    const float cellH = std::round(cellW * 0.5625f);
    lastCellH_ = cellH;

    if (!store_.dirExists() || filtered_.empty()) {
        // Clean Glass Empty State centered inside Right Area (NEVER reverts to a legacy pop-up!)
        const float cardW = std::min(560.f, gridW - 40.f);
        SDL_FRect emptyCard{gridX + (gridW - cardW) * 0.5f, 240.f, cardW, 232.f};
        ui::drawGlassCard(r, ctx, emptyCard, 16.f);

        Icon eIcon = (filter_ == GalleryFilter::Favorit) ? Icon::Community : Icon::Camera;
        r.texture(ctx.icons.get(eIcon),
                  {emptyCard.x + cardW * 0.5f - 22.f, emptyCard.y + 28.f, 44.f, 44.f},
                  pal.accentSoft);

        const char* headTxt = L("Folder Galeri CarlNX Masih Kosong (0 Foto)",
                                "The CarlNX Gallery Folder Is Empty (0 Photos)");
        const char* tipTxt  = L("Ambil foto menggunakan Kamera di dalam game CarlNX untuk melihatnya di sini.",
                                "Take photos with the in-game CarlNX camera to see them here.");
        if (!store_.dirExists()) {
            headTxt = L("Folder Galeri Belum Ditemukan di Kartu SD", "Gallery Folder Not Found on the SD Card");
        } else if (!store_.photos().empty()) {
            headTxt = L("Belum Ada Foto pada Kategori / Filter Ini", "No Photos in This Category / Filter");
            tipTxt  = L("Pilih kategori 'Semua Foto' di sidebar kiri atau tandai foto dengan tombol X.",
                        "Choose 'All Photos' in the left sidebar or mark photos with X.");
        }

        r.textFit(headTxt, emptyCard.x + cardW * 0.5f, emptyCard.y + 98.f, 17, kWhite,
                  cardW - 48.f, true, HAlign::Center);
        r.textFit(GalleryViewer::kGalleryDir, emptyCard.x + cardW * 0.5f, emptyCard.y + 126.f, 13,
                  pal.accentSoft, cardW - 48.f, false, HAlign::Center);
        r.textFit(tipTxt, emptyCard.x + cardW * 0.5f, emptyCard.y + 152.f, 13, kMuted,
                  cardW - 48.f, false, HAlign::Center);

        emptyRescanRect_ = {emptyCard.x + (cardW - 208.f) * 0.5f, emptyCard.y + 174.f, 208.f, 40.f};
        ui::drawPrimaryButton(r, ctx, emptyRescanRect_, L("Pindai Ulang", "Rescan"), !inSidebar_, Icon::Update,
                              Btn::None, 10.f);
    } else {
        gridFocus_ = std::max(0, std::min(gridFocus_, (int)filtered_.size() - 1));
        scrollPx_ = std::max(0.f, std::min(scrollPx_, maxGridScrollPx()));

        int decodeBudget = 2; // Max 2 image decodes per frame -> locked 60 FPS!
        const float rowStride = cellH + kRowGap;

        ui::ScopedClip clip(r, {gridArea.x - 6.f, gridArea.y - 6.f, gridArea.w + 12.f,
                                gridArea.h + 6.f});

        int totalRows = ((int)filtered_.size() + kCols - 1) / kCols;
        int firstRow  = std::max(0, (int)std::floor(scrollPx_ / rowStride));
        int lastRow   = std::min(totalRows - 1,
                                 (int)std::ceil((scrollPx_ + gridArea.h) / rowStride));

        for (int row = firstRow; row <= lastRow; ++row) {
            float cy = gridArea.y + row * rowStride - scrollPx_;
            for (int col = 0; col < kCols; ++col) {
                int pos = row * kCols + col;
                if (pos >= (int)filtered_.size()) break;

                size_t pIdx = filtered_[(size_t)pos];
                const PhotoEntry& pe = store_.photos()[pIdx];
                float cx = gridArea.x + col * (cellW + kColGap);
                SDL_FRect cell{cx, cy, cellW, cellH};
                visibleCells_.push_back({pos, cell});

                bool focused = (!inSidebar_ && pos == gridFocus_);
                if (focused) {
                    ui::drawFocusRing(r, cell, 12.f, 1.f, ctx.settings.theme);
                }

                r.fillRoundRect(cell, 11.f, Color(16, 24, 28, 220));
                SDL_Texture* thumb = store_.getOrLoadThumb(r.sdl(), pIdx, decodeBudget);
                if (thumb) {
                    r.texture(thumb, cell);
                } else {
                    r.texture(ctx.icons.get(Icon::Camera),
                              {cx + cellW * 0.5f - 16.f, cy + cellH * 0.5f - 16.f, 32.f, 32.f},
                              Color(255, 255, 255, 48));
                }

                if (!focused) {
                    r.strokeRoundRect(cell, 11.f, 1.f, Color(255, 255, 255, 28));
                }

                // Favorite heart emblem at bottom-right corner matching Galeri mockup
                if (pe.favorite) {
                    r.fillCircle(cell.x + cell.w - 18.f, cell.y + cell.h - 18.f, 11.f,
                                 Color(8, 14, 18, 175));
                    r.texture(ctx.icons.get(Icon::Community),
                              {cell.x + cell.w - 25.f, cell.y + cell.h - 25.f, 14.f, 14.f}, kWhite);
                }
            }
        }
    }

    // Floating "Bulan | Semua Foto" Pill above FooterBar (matching Galeri mockup!)
    const float pillW = 216.f, pillH = 38.f;
    const float gridCX = gridX + gridW * 0.5f;
    SDL_FRect floatPill{gridCX - pillW * 0.5f, ui::kFooterY - 56.f, pillW, pillH};
    r.fillRoundRect(floatPill, pillH * 0.5f, Color(16, 24, 28, 236));
    r.strokeRoundRect(floatPill, pillH * 0.5f, 1.f, Color(255, 255, 255, 38));

    pillMonthRect_ = {floatPill.x + 4.f, floatPill.y + 4.f, 92.f, pillH - 8.f};
    pillAllRect_   = {pillMonthRect_.x + pillMonthRect_.w + 4.f, floatPill.y + 4.f,
                      pillW - 12.f - pillMonthRect_.w, pillH - 8.f};

    if (monthOnly_) {
        r.fillRoundRect(pillMonthRect_, (pillH - 8.f) * 0.5f, Color(30, 148, 82, 225));
    } else {
        r.fillRoundRect(pillAllRect_, (pillH - 8.f) * 0.5f, Color(30, 148, 82, 225));
    }
    r.text(L("Bulan", "Month"), pillMonthRect_.x + pillMonthRect_.w * 0.5f, floatPill.y + pillH * 0.5f, 13,
           monthOnly_ ? kWhite : kMuted, monthOnly_, HAlign::Center);
    r.text(L("Semua Foto", "All Photos"), pillAllRect_.x + pillAllRect_.w * 0.5f, floatPill.y + pillH * 0.5f, 13,
           !monthOnly_ ? kWhite : kMuted, !monthOnly_, HAlign::Center);

    // Global Chrome (TopBar + FooterBar)
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), L("Galeri", "Gallery")};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    footerItems_.push_back({Btn::A, L("Lihat Foto", "View Photo"), 1});
    footerItems_.push_back({Btn::B, L("Kembali", "Back"), 2});
    footerItems_.push_back({Btn::X, L("Favorit", "Favorites"), 3});
    footerItems_.push_back({Btn::Y, "Sidebar", 4});
    footerItems_.push_back({Btn::Plus, L("Pindai Ulang", "Rescan"), 5});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
}
