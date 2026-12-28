// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_music.hpp"
#include "ui/i18n.hpp"

#include "util/fs.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;

namespace {

constexpr float kRowH = 58.f;
constexpr float kRowGap = 8.f;
constexpr float kRowStride = kRowH + kRowGap;

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);

std::string fmtMmSs(double sec, bool negativePrefix = false) {
    if (sec < 0.0) return "--:--";
    int total = (int)std::floor(sec + 0.2);
    int m = total / 60;
    int s = total % 60;
    char buf[24];
    if (negativePrefix) std::snprintf(buf, sizeof(buf), "-%d:%02d", m, s);
    else std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

std::string fmtSizeHuman(int64_t bytes) {
    char buf[32];
    double gb = (double)std::max<int64_t>(0, bytes) / (1024.0 * 1024.0 * 1024.0);
    double mb = (double)std::max<int64_t>(0, bytes) / (1024.0 * 1024.0);
    if (gb >= 1.0) std::snprintf(buf, sizeof(buf), "%.1f GB", gb);
    else std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
    return buf;
}

// Lightweight O(1) "Artist - Title" splitter for cleaner presentation on 300+ User Tracks
void splitArtistTitle(const std::string& rawTitle, std::string& outTitle, std::string& outArtist) {
    size_t sep = rawTitle.find(" - ");
    if (sep != std::string::npos && sep > 0 && sep + 3 < rawTitle.size()) {
        outArtist = rawTitle.substr(0, sep);
        outTitle  = rawTitle.substr(sep + 3);
    } else {
        outTitle = rawTitle;
        outArtist.clear();
    }
}

} // namespace

MusicCmd MusicScreen::emitToast(const std::string& msg, MusicCmd kind) {
    toastMsg_ = msg;
    return kind;
}

void MusicScreen::open(SDL_Renderer* sdlRen, AudioManager& audio) {
    scrub_ = ScrubMode::None;
    volDirty_ = false;
    if (!audio.stats().folderExists && audio.tracks().empty()) {
        audio.scanUserTracks();
    }
    loadOptionalCustomCover(sdlRen, audio.stats().scannedPath);

    int total = (int)audio.tracks().size();
    if (audio.activeTrackIndex() >= 0 && audio.activeTrackIndex() < total) {
        trackFocus_ = audio.activeTrackIndex();
    } else {
        trackFocus_ = std::max(0, std::min(trackFocus_, std::max(0, total - 1)));
    }
    ensureFocusVisible(total);
}

void MusicScreen::shutdown() {
    if (customAlbumTex_) {
        SDL_DestroyTexture(customAlbumTex_);
        customAlbumTex_ = nullptr;
    }
    coverChecked_ = false;
}

void MusicScreen::loadOptionalCustomCover(SDL_Renderer* sdlRen, const std::string& scannedDir) {
    if (coverChecked_ || !sdlRen) return;
    coverChecked_ = true;

    const std::string glMusicPng = std::string(Settings::kDir) + "/covers/music.png";
    const std::string glMusicJpg = std::string(Settings::kDir) + "/covers/music.jpg";
    customAlbumTex_ = art::loadUserCover(sdlRen, glMusicPng, 320);
    if (!customAlbumTex_) customAlbumTex_ = art::loadUserCover(sdlRen, glMusicJpg, 320);
    if (!customAlbumTex_ && !scannedDir.empty()) {
        customAlbumTex_ = art::loadUserCover(sdlRen, scannedDir + "/cover.jpg", 320);
        if (!customAlbumTex_) {
            customAlbumTex_ = art::loadUserCover(sdlRen, scannedDir + "/cover.png", 320);
        }
    }
}

void MusicScreen::ensureFocusVisible(int totalTracks) {
    if (totalTracks <= 0) {
        trackFocus_ = 0;
        scrollPx_ = 0.f;
        return;
    }
    trackFocus_ = std::max(0, std::min(trackFocus_, totalTracks - 1));
    float top = trackFocus_ * kRowStride;
    float bot = top + kRowH;
    float maxSc = std::max(0.f, totalTracks * kRowStride - kRowGap - listViewH_);
    if (top < scrollPx_) scrollPx_ = top;
    else if (bot > scrollPx_ + listViewH_) scrollPx_ = bot - listViewH_;
    scrollPx_ = std::max(0.f, std::min(scrollPx_, maxSc));
}

void MusicScreen::applyScrub(float x, Settings& settings, AudioManager& audio) {
    if (scrub_ == ScrubMode::Seek && seekBarRect_.w > 2.f) {
        if (audio.hasActiveUserTrack() && audio.durationSec() > 0.5) {
            float t = std::max(0.f, std::min(1.f, (x - seekBarRect_.x) / seekBarRect_.w));
            audio.seekTo((double)t * audio.durationSec());
        }
    } else if (scrub_ == ScrubMode::Volume && volBarRect_.w > 2.f) {
        float t = std::max(0.f, std::min(1.f, (x - volBarRect_.x) / volBarRect_.w));
        int pct = (int)std::lround(t * 100.f);
        if (pct != audio.playerVolume()) {
            audio.setPlayerVolume(pct);
            settings.playerVolume = pct;
            volDirty_ = true;
        }
    }
}

MusicCmd MusicScreen::handleButtons(uint64_t down, uint64_t nav, Settings& settings,
                                    AudioManager& audio) {
    if (down & HidNpadButton_B) return MusicCmd::Back;
    if (down & HidNpadButton_Plus) return MusicCmd::OpenAudioSettings;

    const auto& tracks = audio.tracks();
    int n = (int)tracks.size();

    if (n > 0) {
        if (nav & HidNpadButton_AnyUp) {
            trackFocus_ = (trackFocus_ + n - 1) % n;
            ensureFocusVisible(n);
        } else if (nav & HidNpadButton_AnyDown) {
            trackFocus_ = (trackFocus_ + 1) % n;
            ensureFocusVisible(n);
        }

        // Fast page scroll for 300+ song folders via ZL / ZR
        if (down & HidNpadButton_ZL) {
            trackFocus_ = std::max(0, trackFocus_ - 7);
            ensureFocusVisible(n);
        } else if (down & HidNpadButton_ZR) {
            trackFocus_ = std::min(n - 1, trackFocus_ + 7);
            ensureFocusVisible(n);
        }

        if (down & HidNpadButton_A) {
            if (audio.activeTrackIndex() == trackFocus_ &&
                audio.playerState() != PlayerState::Stopped) {
                audio.togglePlayPause();
            } else if (!tracks[(size_t)trackFocus_].playable) {
                return emitToast(L("Format file ini tidak didukung oleh pemutar audio",
                                   "The audio player does not support this file format"),
                                 MusicCmd::ToastWarning);
            } else {
                audio.playTrack(trackFocus_);
            }
        }
    } else if (down & HidNpadButton_A) {
        audio.scanUserTracks();
        ensureFocusVisible((int)audio.tracks().size());
        char buf[96];
        std::snprintf(buf, sizeof(buf), L("Folder User Tracks dipindai (%d lagu)",
                                          "User Tracks folder scanned (%d tracks)"),
                      (int)audio.tracks().size());
        return emitToast(buf, MusicCmd::ToastInfo);
    }

    // D-Pad Left / Right seeks -5s / +5s on active track
    if (nav & HidNpadButton_AnyLeft) {
        if (audio.hasActiveUserTrack()) audio.seekRelative(-5.0);
    } else if (nav & HidNpadButton_AnyRight) {
        if (audio.hasActiveUserTrack()) audio.seekRelative(5.0);
    }

    // L / R Shoulder buttons: Previous / Next Track
    if (down & HidNpadButton_L) {
        audio.prevTrack();
        if (audio.activeTrackIndex() >= 0) {
            trackFocus_ = audio.activeTrackIndex();
            ensureFocusVisible(n);
        }
    } else if (down & HidNpadButton_R) {
        audio.nextTrack(true);
        if (audio.activeTrackIndex() >= 0) {
            trackFocus_ = audio.activeTrackIndex();
            ensureFocusVisible(n);
        }
    }

    // X = Acak (Shuffle) matching FooterBar mockup
    if (down & HidNpadButton_X) {
        audio.toggleShuffle();
        return emitToast(audio.shuffle() ? L("Mode Acak (Shuffle): Aktif", "Shuffle: On")
                                         : L("Mode Acak (Shuffle): Mati", "Shuffle: Off"),
                         MusicCmd::ToastInfo);
    }

    // Y = Pindai Ulang / Daftar Putar
    if (down & HidNpadButton_Y) {
        audio.scanUserTracks();
        ensureFocusVisible((int)audio.tracks().size());
        char buf[96];
        std::snprintf(buf, sizeof(buf), L("Daftar putar diperbarui (%d lagu)", "Playlist refreshed (%d tracks)"),
                      (int)audio.tracks().size());
        return emitToast(buf, MusicCmd::ToastSuccess);
    }

    // Minus cycles Repeat mode cleanly without leaving screen
    if (down & HidNpadButton_Minus) {
        audio.cycleRepeat();
        const char* rstr = L("Ulang: Mati", "Repeat: Off");
        if (audio.repeatMode() == RepeatMode::All) rstr = L("Ulang: Semua Lagu", "Repeat: All");
        else if (audio.repeatMode() == RepeatMode::One) rstr = L("Ulang: Satu Lagu", "Repeat: One");
        return emitToast(rstr, MusicCmd::ToastInfo);
    }

    (void)settings;
    return MusicCmd::None;
}

bool MusicScreen::handleTouchDown(float x, float y, Settings& settings, AudioManager& audio) {
    scrub_ = ScrubMode::None;
    volDirty_ = false;

    SDL_FRect seekHit{seekBarRect_.x - 8.f, seekBarRect_.y - 14.f, seekBarRect_.w + 16.f, 34.f};
    if (ui::rectContains(seekHit, x, y) && audio.hasActiveUserTrack() &&
        audio.durationSec() > 0.5) {
        scrub_ = ScrubMode::Seek;
        applyScrub(x, settings, audio);
        return true;
    }

    SDL_FRect volHit{volBarRect_.x - 6.f, volBarRect_.y - 12.f, volBarRect_.w + 12.f, 30.f};
    if (ui::rectContains(volHit, x, y)) {
        scrub_ = ScrubMode::Volume;
        applyScrub(x, settings, audio);
        return true;
    }
    return false;
}

void MusicScreen::handleTouchDrag(float /*dx*/, float dy, float curX, float /*curY*/,
                                  Settings& settings, AudioManager& audio) {
    if (scrub_ != ScrubMode::None) {
        applyScrub(curX, settings, audio);
        return;
    }
    int n = (int)audio.tracks().size();
    if (n > 0) {
        float maxSc = std::max(0.f, n * kRowStride - kRowGap - listViewH_);
        scrollPx_ = std::max(0.f, std::min(scrollPx_ - dy, maxSc));
    }
}

void MusicScreen::handleTouchUp(Settings& settings) {
    if (scrub_ != ScrubMode::None) {
        scrub_ = ScrubMode::None;
        if (volDirty_) {
            volDirty_ = false;
            settings.save();
        }
    }
}

MusicCmd MusicScreen::handleTap(float x, float y, Settings& settings, AudioManager& audio) {
    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return MusicCmd::Back;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return MusicCmd::OpenDeviceCheck;

    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa == 1) {
        audio.togglePlayPause();
        return MusicCmd::None;
    }
    if (fa == 2) return MusicCmd::Back;
    if (fa == 3) {
        audio.toggleShuffle();
        return emitToast(audio.shuffle() ? L("Mode Acak: Aktif", "Shuffle: On") : L("Mode Acak: Mati",
                                                                  "Shuffle: Off"),
                         MusicCmd::ToastInfo);
    }
    if (fa == 4) {
        audio.scanUserTracks();
        ensureFocusVisible((int)audio.tracks().size());
        return emitToast(L("Daftar putar User Tracks diperbarui",
                           "User Tracks playlist refreshed"), MusicCmd::ToastSuccess);
    }
    if (fa == 5) return MusicCmd::OpenAudioSettings;

    // Transport buttons
    if (ui::rectContains(btnShuffleRect_, x, y)) {
        audio.toggleShuffle();
        return MusicCmd::None;
    }
    if (ui::rectContains(btnPrevRect_, x, y)) {
        audio.prevTrack();
        if (audio.activeTrackIndex() >= 0) {
            trackFocus_ = audio.activeTrackIndex();
            ensureFocusVisible((int)audio.tracks().size());
        }
        return MusicCmd::None;
    }
    if (ui::rectContains(btnPlayRect_, x, y)) {
        if (audio.playerState() != PlayerState::Stopped) {
            audio.togglePlayPause();
        } else if (trackFocus_ >= 0 && (size_t)trackFocus_ < audio.tracks().size()) {
            if (audio.tracks()[(size_t)trackFocus_].playable) audio.playTrack(trackFocus_);
        }
        return MusicCmd::None;
    }
    if (ui::rectContains(btnNextRect_, x, y)) {
        audio.nextTrack(true);
        if (audio.activeTrackIndex() >= 0) {
            trackFocus_ = audio.activeTrackIndex();
            ensureFocusVisible((int)audio.tracks().size());
        }
        return MusicCmd::None;
    }
    if (ui::rectContains(btnRepeatRect_, x, y) || ui::rectContains(hdrRepeatRect_, x, y)) {
        audio.cycleRepeat();
        return MusicCmd::None;
    }
    if (ui::rectContains(hdrRescanRect_, x, y) || ui::rectContains(emptyRescanRect_, x, y)) {
        audio.scanUserTracks();
        ensureFocusVisible((int)audio.tracks().size());
        return emitToast(L("Folder User Tracks dipindai ulang",
                           "User Tracks folder rescanned"), MusicCmd::ToastSuccess);
    }

    // Volume - / + taps
    if (ui::rectContains(volMinusRect_, x, y)) {
        int v = std::max(0, audio.playerVolume() - 10);
        audio.setPlayerVolume(v);
        settings.playerVolume = v;
        settings.save();
        return MusicCmd::None;
    }
    if (ui::rectContains(volPlusRect_, x, y)) {
        int v = std::min(100, audio.playerVolume() + 10);
        audio.setPlayerVolume(v);
        settings.playerVolume = v;
        settings.save();
        return MusicCmd::None;
    }

    // Visible queue rows
    for (const QueueRowHit& qh : visibleRowHits_) {
        if (ui::rectContains(qh.rect, x, y)) {
            trackFocus_ = qh.index;
            if (audio.activeTrackIndex() == qh.index &&
                audio.playerState() != PlayerState::Stopped) {
                audio.togglePlayPause();
            } else if ((size_t)qh.index < audio.tracks().size()) {
                if (audio.tracks()[(size_t)qh.index].playable) {
                    audio.playTrack(qh.index);
                } else {
                    return emitToast(L("Format audio tidak didukung",
                                       "Unsupported audio format"), MusicCmd::ToastWarning);
                }
            }
            return MusicCmd::None;
        }
    }
    return MusicCmd::None;
}

void MusicScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    visibleRowHits_.clear();
    emptyRescanRect_ = {0, 0, 0, 0};

    const auto& tracks = ctx.audio.tracks();
    const UserTracksStats& st = ctx.audio.stats();
    const int n = (int)tracks.size();
    if (n > 0) trackFocus_ = std::max(0, std::min(trackFocus_, n - 1));

    const UserTrackEntry* activeTrk = ctx.audio.activeTrack();
    const bool hasActive = ctx.audio.hasActiveUserTrack() && activeTrk != nullptr;
    const UserTrackEntry* displayTrk =
        hasActive ? activeTrk : ((n > 0 && trackFocus_ < n) ? &tracks[(size_t)trackFocus_] : nullptr);

    // =========================================================================
    // LEFT PANEL: NOW PLAYING (Centered around cx = 322, Apple Music Split-Screen)
    // =========================================================================
    const float leftCX = 322.f;
    const SDL_FRect artRc{leftCX - 154.f, 96.f, 308.f, 308.f};

    // Soft ambient shadow halo behind album art
    r.fillRoundRect({artRc.x - 4.f, artRc.y + 4.f, artRc.w + 8.f, artRc.h + 8.f}, 20.f,
                    Color(0, 0, 0, 115));

    SDL_Texture* artTex = customAlbumTex_ ? customAlbumTex_ : (ctx.covers ? ctx.covers[0] : nullptr);
    if (artTex) {
        r.textureCover(artTex, artRc);
    } else {
        r.fillRoundRect(artRc, 18.f, Color(20, 32, 34, 255));
    }
    r.strokeRoundRect(artRc, artRc.w * art::kCoverRadius, 1.2f, Color(255, 255, 255, 42));

    // Title, Source & Audio Format Badge
    std::string dispTitle = L("Belum Ada Lagu Dipilih", "No Track Selected");
    std::string dispSource = "User Tracks  \xE2\x80\xA2  CarlNX";
    std::string fmtPillTxt = "MP3 / FLAC / OGG / WAV";

    if (displayTrk) {
        std::string cleanT, cleanA;
        splitArtistTitle(displayTrk->title, cleanT, cleanA);
        dispTitle = cleanT;
        dispSource = cleanA.empty() ? "Los Santos Radio  \xE2\x80\xA2  User Tracks"
                                    : (cleanA + "  \xE2\x80\xA2  User Tracks");
        fmtPillTxt = std::string(AudioManager::formatBadge(displayTrk->fmt)) + "  \xE2\x80\xA2  48 kHz";
    }

    r.textFit(dispTitle, leftCX, 434.f, 22, kWhite, 440.f, true, HAlign::Center);
    r.textFit(dispSource, leftCX, 462.f, 14, kMuted, 420.f, false, HAlign::Center);
    ui::drawBadgePill(r, leftCX, 492.f, fmtPillTxt, ui::BadgeTone::Emerald, ctx.settings.theme, 11,
                      false, nullptr, Icon::Check, HAlign::Center);

    // Seekable Accent Progress Bar + Elapsed / Remaining Timestamps
    seekBarRect_ = {leftCX - 166.f, 524.f, 332.f, 6.f};
    r.fillRoundRect(seekBarRect_, 3.f, Color(255, 255, 255, 30));

    double elap = hasActive ? ctx.audio.elapsedSec() : 0.0;
    double dur  = hasActive ? ctx.audio.durationSec()
                            : (displayTrk ? displayTrk->durationSec : -1.0);
    float frac = (hasActive && dur > 0.5)
                     ? (float)std::max(0.0, std::min(1.0, elap / dur))
                     : 0.f;
    if (hasActive) {
        float fw = seekBarRect_.w * frac;
        if (fw > 2.f) {
            r.fillRoundRect({seekBarRect_.x, seekBarRect_.y, fw, seekBarRect_.h}, 3.f, pal.accent);
        }
        r.fillCircle(seekBarRect_.x + fw, seekBarRect_.y + 3.f, 6.5f, pal.accent);
    }

    r.text(hasActive ? fmtMmSs(elap, false) : "0:00", seekBarRect_.x, 544.f, 12, kMuted);
    std::string remTxt = (dur > 0.5) ? fmtMmSs(std::max(0.0, dur - elap), true) : "--:--";
    r.text(remTxt, seekBarRect_.x + seekBarRect_.w, 544.f, 12, kMuted, false, HAlign::Right);

    // Transport Controls Row (Shuffle | Prev | Big Solid Accent Play/Pause Circle | Next | Repeat)
    const float trY = 586.f;
    btnShuffleRect_ = {leftCX - 108.f, trY - 16.f, 32.f, 32.f};
    btnPrevRect_    = {leftCX - 62.f,  trY - 16.f, 32.f, 32.f};
    btnPlayRect_    = {leftCX - 23.f,  trY - 23.f, 46.f, 46.f};
    btnNextRect_    = {leftCX + 30.f,  trY - 16.f, 32.f, 32.f};
    btnRepeatRect_  = {leftCX + 76.f,  trY - 16.f, 32.f, 32.f};

    r.texture(ctx.icons.get(Icon::Shuffle),
              {btnShuffleRect_.x + 5.f, btnShuffleRect_.y + 5.f, 22.f, 22.f},
              ctx.audio.shuffle() ? pal.accentSoft : kMuted);

    r.texture(ctx.icons.get(Icon::Prev),
              {btnPrevRect_.x + 4.f, btnPrevRect_.y + 4.f, 24.f, 24.f}, kWhite);

    // Prominent circular emerald Play/Pause button matching mockup
    bool playPressed = ctx.touch.active && ui::rectContains(btnPlayRect_, ctx.touch.x, ctx.touch.y);
    r.fillCircle(leftCX, trY, 23.f, playPressed ? pal.accentSoft : pal.accent);
    Icon centerIc = (ctx.audio.playerState() == PlayerState::Playing) ? Icon::Pause : Icon::Play;
    r.texture(ctx.icons.get(centerIc), {leftCX - 11.f, trY - 11.f, 22.f, 22.f}, pal.onAccent);

    r.texture(ctx.icons.get(Icon::Next),
              {btnNextRect_.x + 4.f, btnNextRect_.y + 4.f, 24.f, 24.f}, kWhite);

    bool repOn = (ctx.audio.repeatMode() != RepeatMode::Off);
    r.texture(ctx.icons.get(Icon::Repeat),
              {btnRepeatRect_.x + 5.f, btnRepeatRect_.y + 5.f, 22.f, 22.f},
              repOn ? pal.accentSoft : kMuted);
    if (ctx.audio.repeatMode() == RepeatMode::One) {
        r.text("1", btnRepeatRect_.x + 27.f, btnRepeatRect_.y + 7.f, 10, pal.accentSoft, true,
               HAlign::Center);
    }

    // Subtle compact Volume Control strip below transport
    const float volY = 636.f;
    volMinusRect_ = {leftCX - 98.f, volY - 12.f, 24.f, 24.f};
    volBarRect_   = {leftCX - 66.f, volY - 3.f, 110.f, 6.f};
    volPlusRect_  = {leftCX + 52.f, volY - 12.f, 24.f, 24.f};

    r.text("-", volMinusRect_.x + 12.f, volY, 15, kMuted, true, HAlign::Center);
    r.fillRoundRect(volBarRect_, 3.f, Color(255, 255, 255, 24));
    float vfw = volBarRect_.w * (ctx.audio.playerVolume() / 100.f);
    if (vfw > 1.f) {
        r.fillRoundRect({volBarRect_.x, volBarRect_.y, vfw, volBarRect_.h}, 3.f,
                        pal.accent.withAlpha(0.85f));
    }
    r.text("+", volPlusRect_.x + 12.f, volY, 15, kMuted, true, HAlign::Center);

    char vbuf[16];
    std::snprintf(vbuf, sizeof(vbuf), "%d%%", ctx.audio.playerVolume());
    r.text(vbuf, volPlusRect_.x + 30.f, volY, 11, kDim);

    // =========================================================================
    // RIGHT PANEL: BERIKUTNYA QUEUE (Visible-Range Clipped for 300+ Tracks!)
    // =========================================================================
    const float qX = 648.f;
    const float qW = 580.f;

    r.text(L("Berikutnya", "Up Next"), qX, 108.f, 21, kWhite, true);
    char subStats[160];
    std::snprintf(subStats, sizeof(subStats),
                  L("Diputar dari: User Tracks (%d Lagu  \xE2\x80\xA2  %s)",
                    "Playing from: User Tracks (%d Tracks  \xE2\x80\xA2  %s)"),
                  st.totalFiles, fmtSizeHuman(st.totalBytes).c_str());
    r.textFit(subStats, qX, 134.f, 13, kMuted, qW - 96.f);

    // Top-right circular glass action buttons (Repeat & Rescan) matching mockup
    hdrRescanRect_ = {qX + qW - 34.f, 102.f, 34.f, 34.f};
    hdrRepeatRect_ = {hdrRescanRect_.x - 10.f - 34.f, 102.f, 34.f, 34.f};

    r.fillRoundRect(hdrRepeatRect_, 17.f,
                    repOn ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 48)
                          : Color(24, 34, 40, 220));
    r.strokeRoundRect(hdrRepeatRect_, 17.f, 1.f,
                      repOn ? pal.accent : Color(255, 255, 255, 38));
    r.texture(ctx.icons.get(Icon::Repeat),
              {hdrRepeatRect_.x + 9.f, hdrRepeatRect_.y + 9.f, 16.f, 16.f},
              repOn ? pal.accentSoft : kMuted);

    r.fillRoundRect(hdrRescanRect_, 17.f, Color(24, 34, 40, 220));
    r.strokeRoundRect(hdrRescanRect_, 17.f, 1.f, Color(255, 255, 255, 38));
    r.text("...", hdrRescanRect_.x + 17.f, hdrRescanRect_.y + 15.f, 14, kMuted, true,
           HAlign::Center);

    const SDL_FRect listArea{qX, 156.f, qW, ui::kFooterY - 10.f - 156.f};
    listViewH_ = listArea.h;

    if (!st.folderExists || tracks.empty()) {
        SDL_FRect emptyCard{listArea.x, listArea.y + 44.f, listArea.w, 232.f};
        ui::drawGlassCard(r, ctx, emptyCard, 14.f);
        r.texture(ctx.icons.get(Icon::Music),
                  {emptyCard.x + emptyCard.w * 0.5f - 22.f, emptyCard.y + 30.f, 44.f, 44.f},
                  pal.accentSoft);
        r.text(!st.folderExists ? L("Folder User Tracks Belum Ditemukan", "User Tracks Folder Not Found")
                                : L("Belum Ada File Audio di User Tracks (0 Lagu)",
                                    "No Audio Files in User Tracks (0 Tracks)"),
               emptyCard.x + emptyCard.w * 0.5f, emptyCard.y + 102.f, 16, kWhite, true,
               HAlign::Center);
        r.textFit(st.scannedPath, emptyCard.x + emptyCard.w * 0.5f, emptyCard.y + 130.f, 13,
                  kMuted, emptyCard.w - 48.f, false, HAlign::Center);

        emptyRescanRect_ = {emptyCard.x + (emptyCard.w - 220.f) * 0.5f, emptyCard.y + 162.f,
                            220.f, 42.f};
        ui::drawPrimaryButton(r, ctx, emptyRescanRect_, L("Pindai Ulang Folder",
                                                          "Rescan Folder"), true, Icon::Update);
    } else {
        // Strict visible-range rendering + ScopedClip above FooterBar -> locked 60 FPS on 300+ songs!
        ui::ScopedClip clip(r, {listArea.x - 6.f, listArea.y - 4.f, listArea.w + 16.f,
                                listArea.h + 4.f});

        int firstIdx = std::max(0, (int)std::floor(scrollPx_ / kRowStride));
        int lastIdx  = std::min(n - 1, (int)std::ceil((scrollPx_ + listArea.h) / kRowStride));

        for (int i = firstIdx; i <= lastIdx; ++i) {
            float ry = listArea.y + i * kRowStride - scrollPx_;
            SDL_FRect row{listArea.x, ry, listArea.w - 10.f, kRowH};
            visibleRowHits_.push_back({i, row});

            const UserTrackEntry& trk = tracks[(size_t)i];
            bool focused = (i == trackFocus_);
            bool playingThis = (i == ctx.audio.activeTrackIndex() &&
                                ctx.audio.playerState() != PlayerState::Stopped);
            bool pressed = ctx.touch.active && ui::rectContains(row, ctx.touch.x, ctx.touch.y);

            if (focused || pressed) {
                r.fillRoundRect(row, 12.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 38));
                ui::drawFocusRing(r, row, 12.f, 0.95f, ctx.settings.theme);
            } else if (playingThis) {
                r.fillRoundRect(row, 12.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 24));
                r.strokeRoundRect(row, 12.f, 1.2f, pal.accent.withAlpha(0.60f));
            } else {
                r.fillRoundRect(row, 12.f, Color(17, 25, 30, 200));
                r.strokeRoundRect(row, 12.f, 1.f, Color(255, 255, 255, 24));
            }

            // Mini square rounded thumbnail inside row
            SDL_FRect thumbRc{row.x + 10.f, row.y + 8.f, 42.f, 42.f};
            SDL_Texture* miniTex =
                (ctx.covers && ctx.games.count() > 0)
                    ? ctx.covers[(size_t)i % std::min<size_t>(3, ctx.games.count())]
                    : nullptr;
            if (miniTex) {
                r.textureCover(miniTex, thumbRc);
            } else {
                r.fillRoundRect(thumbRc, 8.f, Color(30, 42, 48, 255));
            }
            if (playingThis) {
                r.fillRoundRect(thumbRc, 8.f, Color(6, 16, 12, 165));
                Icon pic = (ctx.audio.playerState() == PlayerState::Paused) ? Icon::Pause : Icon::Play;
                r.texture(ctx.icons.get(pic), {thumbRc.x + 11.f, thumbRc.y + 11.f, 20.f, 20.f},
                          pal.accentSoft);
            }

            // Right duration (if already probed) or lightweight format + MB badge
            std::string rightTxt = (trk.durationSec > 0.5)
                                       ? fmtMmSs(trk.durationSec, false)
                                       : AudioManager::formatBadge(trk.fmt);
            int rw = r.text(rightTxt, row.x + row.w - 16.f, row.y + kRowH * 0.5f, 13,
                            playingThis ? pal.accentSoft : kMuted, playingThis, HAlign::Right);

            // Cleanly truncated Title & Subtitle
            std::string tClean, aClean;
            splitArtistTitle(trk.title, tClean, aClean);
            std::string subLine = aClean.empty()
                                      ? (std::string(AudioManager::formatBadge(trk.fmt)) +
                                         "  \xE2\x80\xA2  " + fmtSizeHuman(trk.sizeBytes))
                                      : (aClean + "  \xE2\x80\xA2  " +
                                         AudioManager::formatBadge(trk.fmt));

            float textX = thumbRc.x + thumbRc.w + 14.f;
            float maxTextW = (row.x + row.w - 28.f - rw) - textX;
            r.textFit(tClean, textX, row.y + 20.f, 15,
                      trk.playable ? (playingThis ? pal.accentSoft : kWhite) : kDim,
                      maxTextW, true);
            r.textFit(subLine, textX, row.y + 40.f, 12, kMuted, maxTextW, false);
        }

        float maxSc = std::max(0.f, n * kRowStride - kRowGap - listArea.h);
        if (maxSc > 1.f) {
            SDL_FRect sb{listArea.x + listArea.w - 3.f, listArea.y + 4.f, 3.f, listArea.h - 8.f};
            r.fillRoundRect(sb, 1.5f, Color(255, 255, 255, 24));
            float th = std::max(26.f, sb.h * (listArea.h / (listArea.h + maxSc)));
            float ty = sb.y + (sb.h - th) * (scrollPx_ / maxSc);
            r.fillRoundRect({sb.x, ty, sb.w, th}, 1.5f, pal.accent.withAlpha(0.85f));
        }
    }

    // Global Chrome (TopBar + FooterBar)
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), L("Musik", "Music")};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    footerItems_.push_back({Btn::A, L("Putar / Jeda", "Play / Pause"), 1});
    footerItems_.push_back({Btn::B, L("Kembali", "Back"), 2});
    footerItems_.push_back({Btn::X, L("Acak", "Shuffle"), 3});
    footerItems_.push_back({Btn::Y, L("Daftar Putar", "Playlist"), 4});
    footerItems_.push_back({Btn::Plus, L("Folder Musik", "Music Folder"), 5});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
}
