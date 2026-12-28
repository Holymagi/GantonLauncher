// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio/audio_manager.hpp"
#include "config/games.hpp"
#include "config/settings.hpp"
#include "net/updater.hpp"
#include "platform/switch_sys.hpp"
#include "ui/icons.hpp"
#include "ui/renderer.hpp"
#include "ui/theme.hpp"

#include <string>
#include <vector>

enum class TileKind {
    Game,
    CustomAdd,
    DeviceCheck,
    UserTracks,
    Gallery,
    Update,
    Settings,
    Community,
    ModMode,
    DataLog,
    Achievement,
};

enum class Action {
    None,
    Activate,        // A (open detail on Game, or open utility)
    QuickPlay,       // X on Beranda (fast launch focused game)
    Back,            // B on sub-screens
    OpenDeviceCheck, // Y / Hardware pill / Cek Perangkat
    OpenGallery,     // Galeri Foto
    OpenUserTracks,  // Pemutar Musik
    OpenCommunity,   // Tentang / Komunitas
    CheckUpdate,     // Pembaruan OTA
    ToggleMode,      // Toggle ASI / Vanilla
    OpenSettings,    // + / Pengaturan
    Exit,            // - / Exit
    Close,           // B in legacy modals
    Rescan,          // X rescan
    Refresh,         // Refresh
    Cancel,          // Cancel download
    PlayPause,       // Play/Pause music
    StopMusic,       // Stop music
};

struct TouchFeedback {
    bool active = false;  // true while finger is pressed (not dragging)
    float x = 0.f;
    float y = 0.f;
};

// Colour + label for a game's validation status.
Color statusColor(GameStatus s);
const char* statusLabel(GameStatus s);

struct DashCtx {
    const GameRegistry& games;
    const Settings& settings;
    const Updater& updater;
    const AudioManager& audio;
    const sys::Status& status;
    bool fullRam;
    const IconSet& icons;
    SDL_Texture* const* covers;   // one per game slot
    const uint8_t* coverIsArt;    // per slot: 1 = user artwork (has its own logo), 0 = procedural
    SDL_Texture* hero;            // banner of the focused game / utility
    SDL_Texture* heroPrev;        // banner being faded out (may be null)
    float heroMix;                // 0..1 cross-fade progress towards `hero`
    float time;
    float uiFps;
    TouchFeedback touch;
    bool toastActive = false;
};

struct Tile {
    TileKind kind = TileKind::Game;
    int game = -1;
    float anim = 0.f;             // focus animation 0..1
    SDL_FRect rect{0, 0, 0, 0};
};

class Dashboard {
public:
    void build(const GameRegistry& games);

    int  activeTab() const { return homeTab_; }
    void setTab(int tab, const GameRegistry& games);
    void cycleTab(int delta, const GameRegistry& games);

    int  tileCount() const { return (int)tiles_.size(); }
    const Tile& tile(int i) const { return tiles_[i]; }
    int  focus() const { return focus_; }
    void setFocus(int i);
    void move(int delta);
    int  activeGame() const { return lastGame_; }

    // Horizontal touch drag scrolling across the card carousel.
    void scrollBy(float deltaX);

    void update(float dt, bool animate = true);
    void draw(Renderer& r, const DashCtx& ctx);

    int    hitTile(float x, float y) const;
    int    hitHomeTab(float x, float y) const;
    Action hitPrompt(float x, float y) const;

private:
    float tileSize(float anim) const;
    float maxScroll() const;

    void drawHeroSection(Renderer& r, const DashCtx& ctx);
    void drawGameCard(Renderer& r, const DashCtx& ctx, const Tile& t, bool isFocused);
    void drawUtilityCard(Renderer& r, const DashCtx& ctx, const Tile& t, bool isFocused);

    int homeTab_ = 0; // 0 = Beranda, 1 = Pustaka, 2 = Custom, 3 = Utilitas
    std::vector<Tile> tiles_;
    int focus_ = 0;
    int lastGame_ = 0;
    float scroll_ = 0.f;
    float scrollTarget_ = 0.f;
    bool manualScroll_ = false;

    SDL_FRect tabRects_[4] = {};
    SDL_FRect hwPillRect_{0, 0, 0, 0};
    SDL_FRect nowPlayingRect_{0, 0, 0, 0};
    bool hasNowPlayingRect_ = false;

    struct FooterHit {
        Action action = Action::None;
        SDL_FRect rect{0, 0, 0, 0};
    };
    std::vector<FooterHit> footerHits_;
};
