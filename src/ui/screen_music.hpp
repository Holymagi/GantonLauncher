// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio/audio_manager.hpp"
#include "config/settings.hpp"
#include "media/album_art.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class MusicCmd {
    None = 0,
    Back,
    OpenAudioSettings,
    OpenDeviceCheck,
    ToastInfo,
    ToastSuccess,
    ToastWarning,
};

class MusicScreen {
public:
    void init(AlbumArtService* art) { art_ = art; }
    void open(SDL_Renderer* sdlRen, AudioManager& audio);
    void shutdown();

    const std::string& pendingToast() const { return toastMsg_; }

    MusicCmd update();   // reports the outcome of a cover refresh
    MusicCmd handleButtons(uint64_t down, uint64_t nav, Settings& settings, AudioManager& audio);
    bool handleTouchDown(float x, float y, Settings& settings, AudioManager& audio);
    void handleTouchDrag(float dx, float dy, float curX, float curY, Settings& settings,
                         AudioManager& audio);
    void handleTouchUp(Settings& settings);
    MusicCmd handleTap(float x, float y, Settings& settings, AudioManager& audio);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    enum MenuItem { MenuSource = 0, MenuRescan, MenuRefreshArt, MenuRepeat, MenuAutoArt, MenuCount };

    int& focus() { return focus_[(int)view_]; }
    float& scroll() { return scroll_[(int)view_]; }

    MusicCmd emitToast(const std::string& msg, MusicCmd kind);
    void showSource(MusicSource src, AudioManager& audio);
    void ensureFocusVisible(int totalTracks);
    void focusActive(const AudioManager& audio);
    void applyScrub(float x, Settings& settings, AudioManager& audio);
    bool userVolume(const AudioManager& audio) const;
    int volume(const AudioManager& audio) const;
    void setVolume(int pct, Settings& settings, AudioManager& audio);
    MusicCmd playRow(int index, AudioManager& audio);
    MusicCmd playPause(AudioManager& audio);
    MusicCmd step(int dir, AudioManager& audio);
    MusicCmd rescan(AudioManager& audio);
    MusicCmd shuffleToast(AudioManager& audio);
    MusicCmd repeatToast(AudioManager& audio);
    MusicCmd activateMenu(int item, Settings& settings, AudioManager& audio);

    void drawNowPlaying(Renderer& r, const DashCtx& ctx);
    void drawQueue(Renderer& r, const DashCtx& ctx);
    void drawMenu(Renderer& r, const DashCtx& ctx);
    void drawPlaceholder(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc) const;

    AlbumArtService* art_ = nullptr;
    SDL_Texture* defaultCover_ = nullptr;    // optional covers/music.png|jpg from the user
    bool defaultChecked_ = false;
    std::string toastMsg_;

    MusicSource view_ = MusicSource::Launcher;
    bool opened_ = false;
    int focus_[2] = {0, 0};
    float scroll_[2] = {0.f, 0.f};
    float listViewH_ = 486.f;

    bool menuOpen_ = false;
    int menuFocus_ = 0;

    enum class ScrubMode { None = 0, Seek, Volume };
    ScrubMode scrub_ = ScrubMode::None;
    bool volDirty_ = false;

    // Hit-test rectangles populated during draw()
    ui::TopBarModel topBar_;
    std::vector<ui::FooterItem> footerItems_;

    SDL_FRect seekBarRect_{0, 0, 0, 0};
    SDL_FRect volBarRect_{0, 0, 0, 0};
    SDL_FRect volMinusRect_{0, 0, 0, 0};
    SDL_FRect volPlusRect_{0, 0, 0, 0};

    SDL_FRect btnShuffleRect_{0, 0, 0, 0};
    SDL_FRect btnPrevRect_{0, 0, 0, 0};
    SDL_FRect btnPlayRect_{0, 0, 0, 0};
    SDL_FRect btnNextRect_{0, 0, 0, 0};
    SDL_FRect btnRepeatRect_{0, 0, 0, 0};

    SDL_FRect tabRects_[2] = {};
    SDL_FRect hdrRepeatRect_{0, 0, 0, 0};
    SDL_FRect hdrMenuRect_{0, 0, 0, 0};
    SDL_FRect emptyRescanRect_{0, 0, 0, 0};
    SDL_FRect menuCard_{0, 0, 0, 0};
    SDL_FRect menuRects_[MenuCount] = {};

    struct QueueRowHit {
        int index = -1;
        SDL_FRect rect{0, 0, 0, 0};
    };
    std::vector<QueueRowHit> visibleRowHits_;
};
