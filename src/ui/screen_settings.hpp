// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio/audio_manager.hpp"
#include "config/games.hpp"
#include "config/settings.hpp"
#include "net/updater.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class SettingsTab : int {
    Umum = 0,
    TampilanTema = 1,
    AudioMusik = 2,
    PenyimpananByoa = 3,
    PembaruanOtomatis = 4,
    DataLog = 5,
    ModeModAsi = 6,
    TentangLisensi = 7,
    Count = 8
};

enum class SettingsCmd {
    None = 0,
    Back,
    RestartSelf,
    OpenMusicPlayer,
    ToastInfo,
    ToastSuccess,
    ToastWarning,
    ToastError,
};

struct AsiScriptItem {
    std::string displayName;   // e.g. "WidescreenFix.asi"
    std::string fullPath;      // actual file on SD (.asi or .asi.off)
    std::string dirPath;
    bool enabled = false;
};

class SettingsScreen {
public:
    void open(SettingsTab initialTab, int activeGameIdx, SDL_Renderer* sdlRen,
              GameRegistry& games, Settings& settings, Updater& updater, AudioManager& audio);
    void shutdown();

    SettingsTab currentTab() const { return tab_; }
    const std::string& pendingToast() const { return toastMsg_; }

    // Called after an async OTA install finishes so Data/OTA/ASI caches refresh cleanly.
    void onExternalRevalidate(GameRegistry& games, const Settings& settings);

    SettingsCmd handleButtons(uint64_t down, uint64_t nav, SDL_Renderer* sdlRen,
                              GameRegistry& games, Settings& settings, Updater& updater,
                              AudioManager& audio, bool fullRam);
    bool handleTouchDown(float x, float y, Settings& settings, AudioManager& audio);
    void handleTouchDrag(float dx, float dy, float curX, float curY, Settings& settings,
                         AudioManager& audio);
    void handleTouchUp(Settings& settings);
    SettingsCmd handleTap(float x, float y, SDL_Renderer* sdlRen, GameRegistry& games,
                          Settings& settings, Updater& updater, AudioManager& audio, bool fullRam);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    SettingsCmd emitToast(const std::string& msg, SettingsCmd kind);
    void selectTab(SettingsTab nextTab, SDL_Renderer* sdlRen, GameRegistry& games,
                   const Settings& settings, Updater& updater, AudioManager& audio);
    void refreshStorageCache(const GameRegistry& games, const Settings& settings);
    void refreshLogCache(const GameRegistry& games);
    void refreshAsiCache(const GameRegistry& games, const Settings& settings);
    void ensureQrTextures(SDL_Renderer* sdlRen);

    int BuiltinSlotCount(const GameRegistry& games) const;
    void cycleSlotGame(const GameRegistry& games, const Settings& settings, int delta);

    SettingsCmd activateUmum(int row, int dir, GameRegistry& games, Settings& settings, bool fullRam);
    SettingsCmd activateTema(int row, int col, int dir, Settings& settings);
    SettingsCmd activateAudio(int row, int col, int dir, Settings& settings, AudioManager& audio);
    SettingsCmd activateStorage(int row, int col, GameRegistry& games, Settings& settings,
                                Updater& updater);
    SettingsCmd activateOta(int row, int col, GameRegistry& games, const Settings& settings,
                            Updater& updater);
    SettingsCmd activateDataLog(int col, GameRegistry& games, Updater& updater);
    SettingsCmd activateAsi(int row, int col, GameRegistry& games, Settings& settings);

    SettingsCmd backupCarlNxSaves();
    SettingsCmd exportGameLog(const GameRegistry& games, bool summaryOnly);

    // Drawing helpers per submenu
    void drawPanelHeader(Renderer& r, const char* title, const std::string& subtitle,
                         const std::string& rightMeta = "");
    void drawGameSlotSwitcher(Renderer& r, const DashCtx& ctx, const GameRegistry& games);

    void drawUmum(Renderer& r, const DashCtx& ctx);
    void drawTema(Renderer& r, const DashCtx& ctx);
    void drawAudio(Renderer& r, const DashCtx& ctx);
    void drawStorage(Renderer& r, const DashCtx& ctx);
    void drawOta(Renderer& r, const DashCtx& ctx);
    void drawDataLog(Renderer& r, const DashCtx& ctx);
    void drawAsi(Renderer& r, const DashCtx& ctx);
    void drawAbout(Renderer& r, const DashCtx& ctx);

    SettingsTab tab_ = SettingsTab::Umum;
    bool inPanel_ = false;
    int rowFocus_ = 0;
    int colFocus_ = 0;
    std::string toastMsg_;

    // Game slot switcher for Data & Log and Mode Mod (ASI)
    int slotGame_ = 0;
    SDL_FRect slotSwitcherRect_{0, 0, 0, 0};

    // Cached Penyimpanan & BYOA metrics (computed only on enter / rescan)
    int64_t byoaBytes_ = 0;
    int64_t saveBytes_ = 0;
    int64_t cacheBytes_ = 0;
    bool asiDetected_ = false;

    // Pembaruan Otomatis selection
    int otaSelectedComponent_ = 0; // index into updater snapshot items

    // Cached Data & Log lines
    std::vector<std::string> logLines_;
    int logScroll_ = 0;

    // Cached Mode Mod (ASI) scripts
    std::string scannedAsiDir_;
    std::vector<AsiScriptItem> asiScripts_;
    int asiScroll_ = 0;

    // Tentang & Lisensi sub-view (0 = Info & Lisensi, 1 = Discord QR, 2 = Donasi Tako)
    int aboutView_ = 0;
    SDL_Texture* discordQrTex_ = nullptr;
    SDL_Texture* donateQrTex_ = nullptr;
    bool qrLoaded_ = false;

    // Audio slider touch scrub state
    int scrubSliderIdx_ = -1; // 0 = BGM, 1 = Player, 2 = UI SFX
    bool scrubDirty_ = false;
    SDL_FRect audioSliderRects_[3] = {};

    // Hit-test rects populated during draw()
    ui::TopBarModel topBar_;
    std::vector<ui::SidebarEntry> sidebarEntries_;
    std::vector<ui::FooterItem> footerItems_;

    struct PanelHit {
        int row = 0;
        int col = 0;
        SDL_FRect rect{0, 0, 0, 0};
    };
    std::vector<PanelHit> panelHits_;
    SDL_FRect aboutTabRects_[3] = {};
};
