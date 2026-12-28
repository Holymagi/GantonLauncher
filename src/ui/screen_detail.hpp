// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class DetailCmd {
    None = 0,
    BackToHome,
    LaunchGame,
    OpenDeviceCheck,
    OpenSettings,
    OpenUpdater,
    OpenGallery,
    ToggleAsiMode,
    OpenArtwork,
    RescanByoa,
};

struct SessionLogCard {
    std::string headline;   // e.g. "25 Des — 22m dimainkan • Rata-rata 29.9 FPS • Real Switch"
    std::string subline;    // e.g. "Sesi terbaru: 0 crash • free_heap 2.78 GB • LongFrame: 0"
    ui::BadgeTone tone = ui::BadgeTone::Emerald;
};

class GameDetailScreen {
public:
    void open(const GameRegistry& games, int gameIndex, const sys::Status& sysStatus, bool fullRam);

    int gameIndex() const { return gameIdx_; }
    void refreshSessions(const GameRegistry& games, const sys::Status& sysStatus);

    DetailCmd handleButtons(uint64_t down, uint64_t nav);
    DetailCmd handleTap(float x, float y);
    void handleTouchDrag(float dy);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    DetailCmd focusedCommand(const char*& label) const;
    DetailCmd activate();
    bool shouldShowWarning(const DashCtx& ctx, std::string& outMsg) const;

    int gameIdx_ = 0;
    int subTab_ = 0;        // 0 = Aktivitas, 1 = Galeri, 2 = Pembaruan, 3 = Info Game
    GameStatus curStatus_ = GameStatus::NroMissing;
    bool otaManaged_ = true;
    bool hasMod_ = false;   // this game has an ASI build, so the Mod button is shown

    // Focus navigation zones:
    // zone 0: Action row (col 0 = MAIN, col 1 = Artwork, col 2 = Controller/ASI, col 3 = Settings)
    // zone 1: Amber warning banner buttons (col 0 = Cek Perangkat, col 1 = OK) [when visible]
    // zone 2: Sub-tab body button / scrollable session list
    int focusZone_ = 0;
    int focusCol_ = 0;

    bool warningDismissed_ = false;
    bool warningVisibleLastDraw_ = false;

    std::vector<SessionLogCard> sessions_;
    float scrollPx_ = 0.f;
    float maxScrollPx_ = 0.f;
    int galleryPhotoCount_ = 0;

    // Hit-test rectangles populated during draw()
    ui::TopBarModel topBar_;
    std::vector<ui::FooterItem> footerItems_;
    SDL_FRect playBtnRect_{0, 0, 0, 0};
    SDL_FRect artBtnRect_{0, 0, 0, 0};
    SDL_FRect modBtnRect_{0, 0, 0, 0};
    SDL_FRect gearBtnRect_{0, 0, 0, 0};
    SDL_FRect otaPillRect_{0, 0, 0, 0};
    SDL_FRect warnCheckRect_{0, 0, 0, 0};
    SDL_FRect warnOkRect_{0, 0, 0, 0};
    std::vector<SDL_FRect> subTabRects_;
    SDL_FRect tabActionBtnRect_{0, 0, 0, 0};
};
