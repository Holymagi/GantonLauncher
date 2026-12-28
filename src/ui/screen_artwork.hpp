// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "media/artwork_service.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class ArtworkCmd {
    None = 0,
    Back,
    OpenDeviceCheck,
    ArtChanged,      // the picked cover / hero of slot() was replaced or removed; a toast is pending
    ToastInfo,
    ToastSuccess,
    ToastWarning,
    ToastError,
};

// Per-game artwork picker: SteamGridDB (optional API key) or pictures from the SD card.
class ArtworkScreen {
public:
    void init(bool networkReady) { service_.init(networkReady); }
    void open(const GameRegistry& games, int slot);
    void onClose();
    void shutdown();

    int slot() const { return slot_; }
    ArtKind kind() const { return kind_; }
    const std::string& pendingToast() const { return toastMsg_; }

    // Collects worker results and uploads finished previews. Call once per frame while visible.
    ArtworkCmd update(float dt, SDL_Renderer* ren);
    ArtworkCmd handleButtons(uint64_t down, uint64_t nav);
    ArtworkCmd handleTap(float x, float y);
    void handleTouchUp(float totalDx, float totalDy);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    enum class Source { SteamGrid, SdCard };
    enum class View { Grid, Games, Preview };
    enum SideItem { SideCover, SideHero, SideSteamGrid, SideSdCard, SideKey, SideRestore, SideCount };
    enum class EmptyAction { None, EnterKey, Retry, Search, Rescan };

    struct Cell {
        enum State { Waiting, Ready, Failed } state = Waiting;
        SDL_Texture* tex = nullptr;
        SDL_FRect rect{0, 0, 0, 0};
    };

    int cols() const { return kind_ == ArtKind::Cover ? 4 : 2; }
    int rows() const { return kind_ == ArtKind::Cover ? 2 : 3; }
    int perPage() const { return cols() * rows(); }

    ArtworkCmd toast(const std::string& msg, ArtworkCmd kind);
    ArtworkCmd activateSide(int item);
    ArtworkCmd activateEmpty();
    ArtworkCmd enterKey();
    ArtworkCmd enterSearch();
    ArtworkCmd restoreDefault();
    ArtworkCmd applyFocused();
    void reload();                 // restart the listing for the current type and source
    void loadImages();             // SteamGridDB pictures of the chosen game
    void showGames();
    void setFocus(int index);      // clamps, turns pages and fetches further results when needed
    void turnPage(int delta);
    void requestCells();
    void openPreview();
    void closePreview();
    void freeCells();
    EmptyAction emptyAction() const;
    std::string statusHeadline() const;
    std::string statusTip() const;

    void drawSidebar(Renderer& r, const DashCtx& ctx);
    void drawGrid(Renderer& r, const DashCtx& ctx);
    void drawGames(Renderer& r, const DashCtx& ctx);
    void drawStatusCard(Renderer& r, const DashCtx& ctx);
    void drawPreview(Renderer& r, const DashCtx& ctx);

    ArtworkService service_;
    std::string toastMsg_;

    int slot_ = 0;
    std::string slotId_;
    std::string slotTitle_;
    std::string query_;

    ArtKind kind_ = ArtKind::Cover;
    Source source_ = Source::SteamGrid;
    View view_ = View::Grid;
    bool inSidebar_ = false;
    int sideFocus_ = SideCover;

    std::vector<ArtGame> games_;
    int gameIdx_ = -1;             // chosen SteamGridDB match
    int gameFocus_ = 0;
    int gameTop_ = 0;

    std::vector<ArtItem> items_;
    int focus_ = 0;
    int page_ = 0;
    int apiPage_ = 0;
    bool more_ = false;
    std::vector<Cell> cells_;
    uint32_t nextToken_ = 0;
    uint32_t token_ = 0;           // tags previews of the visible page
    uint32_t previewToken_ = 0;
    SDL_Texture* previewTex_ = nullptr;

    bool loading_ = false;
    bool loadingMore_ = false;
    bool applying_ = false;
    ArtErr err_ = ArtErr::None;
    int httpCode_ = 0;
    float removeKeyTimer_ = 0.f;

    ui::TopBarModel topBar_;
    std::vector<ui::FooterItem> footerItems_;
    SDL_FRect sideRects_[SideCount] = {};
    SDL_FRect emptyBtnRect_{0, 0, 0, 0};
    SDL_FRect searchBtnRect_{0, 0, 0, 0};
    SDL_FRect gamesBtnRect_{0, 0, 0, 0};
    SDL_FRect applyBtnRect_{0, 0, 0, 0};
    SDL_FRect previewRect_{0, 0, 0, 0};
    std::vector<SDL_FRect> gameRects_;
};
