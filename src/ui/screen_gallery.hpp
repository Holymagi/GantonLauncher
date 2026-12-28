// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "media/gallery.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class GalleryCmd {
    None = 0,
    Back,
    OpenDeviceCheck,
    ToastInfo,
    ToastSuccess,
};

enum class GalleryFilter : int {
    SemuaFoto = 0,
    Favorit = 1,
    Terbaru = 2,
    KameraCj = 3,
    Screenshot = 4,
    AlbumLosSantos = 5,
    AlbumSanFierro = 6,
    AlbumLasVenturas = 7,
    Count = 8
};

class GalleryScreen {
public:
    void open();
    void onClose();
    void shutdown();

    const std::string& pendingToast() const { return toastMsg_; }

    GalleryCmd handleButtons(uint64_t down, uint64_t nav, SDL_Renderer* sdlRen);
    void handleTouchDrag(float dy);
    void handleTouchUp(float totalDx, float totalDy, bool wasDrag, SDL_Renderer* sdlRen);
    GalleryCmd handleTap(float x, float y, SDL_Renderer* sdlRen);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    GalleryCmd emitToast(const std::string& msg, GalleryCmd kind);
    void rebuildFilteredList();
    void ensureGridFocusVisible();
    float maxGridScrollPx() const;
    void openLightboxAtFiltered(SDL_Renderer* sdlRen, int filteredPos);
    void stepLightbox(SDL_Renderer* sdlRen, int delta);

    GalleryViewer store_;
    std::string toastMsg_;

    GalleryFilter filter_ = GalleryFilter::SemuaFoto;
    bool sidebarVisible_ = true;
    bool inSidebar_ = false;
    bool monthOnly_ = false;       // floating "Bulan | Semua Foto" switcher
    bool oldestFirst_ = false;     // top-right sort order toggle

    std::vector<size_t> filtered_; // indices into store_.photos()
    int gridFocus_ = 0;
    float scrollPx_ = 0.f;
    float gridViewH_ = 496.f;
    float lastCellH_ = 126.f;

    bool lightbox_ = false;
    int lightboxPos_ = 0;          // index into filtered_

    // Hit-test rectangles populated during draw()
    ui::TopBarModel topBar_;
    std::vector<ui::FooterItem> footerItems_;
    SDL_FRect sidebarToggleRect_{0, 0, 0, 0};
    SDL_FRect sidebarItemRects_[(int)GalleryFilter::Count] = {};
    SDL_FRect sortBtnRect_{0, 0, 0, 0};
    SDL_FRect rescanBtnRect_{0, 0, 0, 0};
    SDL_FRect emptyRescanRect_{0, 0, 0, 0};
    SDL_FRect pillMonthRect_{0, 0, 0, 0};
    SDL_FRect pillAllRect_{0, 0, 0, 0};

    SDL_FRect lbPrevRect_{0, 0, 0, 0};
    SDL_FRect lbNextRect_{0, 0, 0, 0};
    SDL_FRect lbImageRect_{0, 0, 0, 0};

    struct CellHit {
        int filteredPos = -1;
        SDL_FRect rect{0, 0, 0, 0};
    };
    std::vector<CellHit> visibleCells_;
};
