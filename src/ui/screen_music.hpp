// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio/audio_manager.hpp"
#include "config/settings.hpp"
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
    void open(SDL_Renderer* sdlRen, AudioManager& audio);
    void shutdown();

    const std::string& pendingToast() const { return toastMsg_; }

    MusicCmd handleButtons(uint64_t down, uint64_t nav, Settings& settings, AudioManager& audio);
    bool handleTouchDown(float x, float y, Settings& settings, AudioManager& audio);
    void handleTouchDrag(float dx, float dy, float curX, float curY, Settings& settings,
                         AudioManager& audio);
    void handleTouchUp(Settings& settings);
    MusicCmd handleTap(float x, float y, Settings& settings, AudioManager& audio);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    MusicCmd emitToast(const std::string& msg, MusicCmd kind);
    void ensureFocusVisible(int totalTracks);
    void applyScrub(float x, Settings& settings, AudioManager& audio);
    void loadOptionalCustomCover(SDL_Renderer* sdlRen, const std::string& scannedDir);

    SDL_Texture* customAlbumTex_ = nullptr;
    bool coverChecked_ = false;
    std::string toastMsg_;

    int trackFocus_ = 0;
    float scrollPx_ = 0.f;
    float listViewH_ = 486.f;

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

    SDL_FRect hdrRepeatRect_{0, 0, 0, 0};
    SDL_FRect hdrRescanRect_{0, 0, 0, 0};
    SDL_FRect emptyRescanRect_{0, 0, 0, 0};

    struct QueueRowHit {
        int index = -1;
        SDL_FRect rect{0, 0, 0, 0};
    };
    std::vector<QueueRowHit> visibleRowHits_;
};
