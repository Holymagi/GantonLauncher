// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio/audio_manager.hpp"
#include "config/games.hpp"
#include "config/settings.hpp"
#include "media/album_art.hpp"
#include "net/updater.hpp"
#include "platform/switch_sys.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"
#include "ui/icons.hpp"
#include "ui/renderer.hpp"
#include "ui/screen_artwork.hpp"
#include "ui/screen_detail.hpp"
#include "ui/screen_device.hpp"
#include "ui/screen_gallery.hpp"
#include "ui/screen_music.hpp"
#include "ui/screen_settings.hpp"

#include <string>
#include <switch.h>
#include <vector>

enum class ActiveScreen {
    Home = 0,
    GameDetail,
    Music,
    Gallery,
    DeviceCheck,
    Settings,
    Artwork,
};

class App {
public:
    bool init(Renderer& r, const std::string& selfNroPath);
    // Returns path of target .nro to chainload via envSetNextLoad(), or empty string.
    std::string run(Renderer& r);
    void shutdown();

private:
    void rebuildArtwork(Renderer& r);
    void freeArtwork();
    void loadCover(Renderer& r, size_t slot);
    void reloadSlotArtwork(Renderer& r, int slot, ArtKind kind);
    // Hero banners: at most two full-size artwork textures stay in memory (shown + fading out).
    void updateHero(Renderer& r, float dt);
    void updateMusic(Renderer& r, float dt);
    void playUiSound(uint64_t down, uint64_t nav);
    SDL_Texture* heroTexture(Renderer& r, int slot);

    void navigateTo(ActiveScreen next);
    void navigateBack();
    void openMusicScreen(Renderer& r);
    void openGalleryScreen();
    void openDeviceCheckScreen();
    void openSettingsScreen(Renderer& r, SettingsTab tab, int gameSlot = -1);

    void handleDashboardButtons(Renderer& r, uint64_t down, uint64_t nav);
    void handleDetailCmd(Renderer& r, DetailCmd cmd);
    void handleMusicCmd(Renderer& r, MusicCmd cmd);
    void handleGalleryCmd(GalleryCmd cmd);
    void handleDeviceCmd(DeviceCmd cmd);
    void handleSettingsCmd(Renderer& r, SettingsCmd cmd);
    void handleArtworkCmd(Renderer& r, ArtworkCmd cmd);
    void handleTap(Renderer& r, float x, float y);

    void activateFocused(Renderer& r);
    void openGameDetail(int gameIdx);
    void launchGameSlot(int gameIdx);
    void rescanCustomGames(Renderer& r);
    void requestExit();
    void beginChainload(const std::string& targetNro, const std::string& label);

    GameRegistry games_;
    Settings settings_;
    Updater updater_;
    AudioManager audio_;
    AlbumArtService albumArt_;
    sys::Status sysStatus_;
    bool fullRam_ = false;

    IconSet icons_;
    std::vector<SDL_Texture*> covers_;
    std::vector<uint8_t> coverIsArt_;
    static constexpr int kHeroUtility = -1;     // slot id for "+ Custom" and utility tiles
    static constexpr int kHeroStyles = 4;
    std::vector<SDL_Texture*> heroes_;          // user artwork, null until shown
    std::vector<std::string> heroPaths_;        // empty = no user artwork for that slot
    SDL_Texture* heroFallback_[kHeroStyles] = {}; // small procedural banners, shared per style
    int heroCur_ = kHeroUtility;
    int heroWant_ = kHeroUtility;
    SDL_Texture* heroTex_ = nullptr;
    bool logNextFrame_ = false;         // a picture was just replaced
    SDL_Texture* heroPrevTex_ = nullptr;
    float heroMix_ = 1.f;
    float heroSettle_ = 0.f;

    ActiveScreen screen_ = ActiveScreen::Home;
    ActiveScreen prevScreen_ = ActiveScreen::Home;
    float screenFadeIn_ = 1.f;

    Dashboard dash_;
    GameDetailScreen detail_;
    MusicScreen musicScreen_;
    GalleryScreen galleryScreen_;
    DeviceCheckScreen deviceScreen_;
    SettingsScreen settingsScreen_;
    ArtworkScreen artworkScreen_;
    ui::ToastManager toast_;

    PadState pad_ = {};
    PadRepeater rep_ = {};

    // Unified 1280x720 touchscreen state (HID + SDL finger/mouse fallback)
    static constexpr float kDragThresholdPx = 14.f;
    bool touchDown_ = false;
    bool touchDragging_ = false;
    bool touchCapturedBySlider_ = false;
    float touchStartX_ = 0.f, touchStartY_ = 0.f;
    float touchLastX_ = 0.f, touchLastY_ = 0.f;
    bool sdlPointerDown_ = false;
    float sdlPointerX_ = 0.f, sdlPointerY_ = 0.f;

    bool running_ = true;
    bool launching_ = false;
    float fade_ = 0.f;
    std::string nextNro_;

    int confirmGame_ = -1;
    float confirmTimer_ = 0.f;
    float exitConfirmTimer_ = 0.f;
    float sysPollTimer_ = 0.f;
    float time_ = 0.f;
    float uiFps_ = 60.f;
};
