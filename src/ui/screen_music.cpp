// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_music.hpp"
#include "ui/i18n.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;

namespace {

constexpr float kRowH = 58.f;
constexpr float kRowGap = 8.f;
constexpr float kRowStride = kRowH + kRowGap;
constexpr float kListY = 166.f;
constexpr const char* kDot = "  \xE2\x80\xA2  ";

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

const char* sourceName(MusicSource s) {
    return s == MusicSource::Launcher ? L("Musik Peluncur", "Launcher Music") : "User Tracks";
}

const char* repeatLabel(RepeatMode m) {
    if (m == RepeatMode::All) return L("Ulang: Semua Lagu", "Repeat: All");
    if (m == RepeatMode::One) return L("Ulang: Satu Lagu", "Repeat: One");
    return L("Ulang: Mati", "Repeat: Off");
}

} // namespace

// ---------------------------------------------------------------- Actions

MusicCmd MusicScreen::emitToast(const std::string& msg, MusicCmd kind) {
    toastMsg_ = msg;
    return kind;
}

void MusicScreen::open(SDL_Renderer* sdlRen, AudioManager& audio) {
    scrub_ = ScrubMode::None;
    volDirty_ = false;
    menuOpen_ = false;
    art_->takeRefreshResult(); // left over from an earlier visit

    if (!audio.stats(MusicSource::UserTracks).folderExists) audio.scan(MusicSource::UserTracks);
    if (!defaultChecked_) {
        defaultChecked_ = true;
        for (const char* file : {"/covers/music.png", "/covers/music.jpg"}) {
            if (!defaultCover_) defaultCover_ = art::loadUserCover(sdlRen, std::string(Settings::kDir) + file, 320);
        }
    }

    if (audio.trackActive()) {
        view_ = audio.source();
        focusActive(audio);
    } else if (!opened_ && audio.tracks(MusicSource::Launcher).empty() &&
               !audio.tracks(MusicSource::UserTracks).empty()) {
        view_ = MusicSource::UserTracks;
    }
    opened_ = true;
    ensureFocusVisible((int)audio.tracks(view_).size());
}

void MusicScreen::shutdown() {
    if (defaultCover_) SDL_DestroyTexture(defaultCover_);
    defaultCover_ = nullptr;
    defaultChecked_ = false;
}

MusicCmd MusicScreen::update() {
    switch (art_->takeRefreshResult()) {
        case AlbumArtService::Refresh::None:
            break;
        case AlbumArtService::Refresh::Found:
            return emitToast(L("Cover album diperbarui", "Album art updated"), MusicCmd::ToastSuccess);
        case AlbumArtService::Refresh::NoMatch:
            return emitToast(L("Cover untuk lagu ini tidak ditemukan", "No cover was found for this song"),
                             MusicCmd::ToastInfo);
        case AlbumArtService::Refresh::NoTags:
            return emitToast(L("Nama artis tidak diketahui. Isi tag lagu atau pakai nama file \"Artis - Judul\"",
                               "The artist is unknown. Add tags or name the file \"Artist - Title\""),
                             MusicCmd::ToastWarning);
        case AlbumArtService::Refresh::Offline:
            return emitToast(L("Tidak ada koneksi internet", "No internet connection"), MusicCmd::ToastWarning);
        case AlbumArtService::Refresh::Failed:
            return emitToast(L("Layanan cover sedang sibuk. Coba lagi nanti",
                               "The cover service is busy. Try again later"), MusicCmd::ToastWarning);
    }
    return MusicCmd::None;
}

void MusicScreen::showSource(MusicSource src, AudioManager& audio) {
    view_ = src;
    if (!audio.stats(src).folderExists) audio.scan(src);
    ensureFocusVisible((int)audio.tracks(src).size());
}

void MusicScreen::ensureFocusVisible(int total) {
    if (total <= 0) {
        focus() = 0;
        scroll() = 0.f;
        return;
    }
    focus() = std::max(0, std::min(focus(), total - 1));
    const float top = focus() * kRowStride;
    const float maxSc = std::max(0.f, total * kRowStride - kRowGap - listViewH_);
    if (top < scroll()) scroll() = top;
    else if (top + kRowH > scroll() + listViewH_) scroll() = top + kRowH - listViewH_;
    scroll() = std::max(0.f, std::min(scroll(), maxSc));
}

void MusicScreen::focusActive(const AudioManager& audio) {
    const int idx = audio.activeIndex(view_);
    if (idx >= 0) focus() = idx;
    ensureFocusVisible((int)audio.tracks(view_).size());
}

// The slider belongs to whatever is audible, or to the list on screen while nothing plays.
bool MusicScreen::userVolume(const AudioManager& audio) const {
    return audio.state() == PlayerState::Stopped ? view_ == MusicSource::UserTracks : audio.userVolumeActive();
}

int MusicScreen::volume(const AudioManager& audio) const {
    return userVolume(audio) ? audio.playerVolume() : audio.bgmVolume();
}

void MusicScreen::setVolume(int pct, Settings& settings, AudioManager& audio) {
    pct = std::max(0, std::min(100, pct));
    if (userVolume(audio)) {
        settings.playerVolume = pct;
        audio.setPlayerVolume(pct);
    } else {
        settings.bgmVolume = pct;
        audio.applyBgmSettings(settings.bgmEnabled, pct);
    }
}

MusicCmd MusicScreen::playRow(int index, AudioManager& audio) {
    const auto& tracks = audio.tracks(view_);
    if (index < 0 || (size_t)index >= tracks.size()) return MusicCmd::None;
    if (audio.activeIndex(view_) == index) {
        audio.togglePlayPause();
        return MusicCmd::None;
    }
    if (!tracks[(size_t)index].playable) {
        return emitToast(L("Format file ini tidak didukung oleh pemutar audio",
                           "The audio player does not support this file format"), MusicCmd::ToastWarning);
    }
    if (!audio.play(view_, index)) {
        return emitToast(L("File audio rusak atau tidak bisa dibaca",
                           "The audio file is damaged or cannot be read"), MusicCmd::ToastWarning);
    }
    return MusicCmd::None;
}

MusicCmd MusicScreen::playPause(AudioManager& audio) {
    if (audio.state() == PlayerState::Stopped && !audio.tracks(view_).empty()) return playRow(focus(), audio);
    audio.togglePlayPause();
    return MusicCmd::None;
}

MusicCmd MusicScreen::step(int dir, AudioManager& audio) {
    if (!audio.trackActive()) return playRow(focus(), audio); // nothing to step from yet
    if (dir < 0) audio.prev();
    else audio.next();
    if (audio.trackActive() && audio.source() == view_) focusActive(audio);
    return MusicCmd::None;
}

MusicCmd MusicScreen::rescan(AudioManager& audio) {
    audio.scan(view_);
    art_->forgetFolderArt();
    const int n = (int)audio.tracks(view_).size();
    ensureFocusVisible(n);
    char buf[128];
    std::snprintf(buf, sizeof(buf), L("%s dipindai: %d lagu", "%s scanned: %d songs"), sourceName(view_), n);
    return emitToast(buf, n > 0 ? MusicCmd::ToastSuccess : MusicCmd::ToastInfo);
}

MusicCmd MusicScreen::shuffleToast(AudioManager& audio) {
    audio.toggleShuffle();
    return emitToast(audio.shuffle() ? L("Mode Acak: Aktif", "Shuffle: On") : L("Mode Acak: Mati", "Shuffle: Off"),
                     MusicCmd::ToastInfo);
}

MusicCmd MusicScreen::repeatToast(AudioManager& audio) {
    audio.cycleRepeat();
    return emitToast(repeatLabel(audio.repeatMode()), MusicCmd::ToastInfo);
}

MusicCmd MusicScreen::activateMenu(int item, Settings& settings, AudioManager& audio) {
    switch (item) {
        case MenuSource:
            menuOpen_ = false;
            showSource(view_ == MusicSource::Launcher ? MusicSource::UserTracks : MusicSource::Launcher, audio);
            return MusicCmd::None;
        case MenuRescan:
            menuOpen_ = false;
            return rescan(audio);
        case MenuRefreshArt: {
            menuOpen_ = false;
            const auto& tracks = audio.tracks(view_);
            const TrackEntry* t = audio.activeTrack();
            if (!t && (size_t)focus() < tracks.size()) t = &tracks[(size_t)focus()];
            if (!t) return emitToast(L("Pilih lagu terlebih dahulu", "Select a song first"), MusicCmd::ToastInfo);
            const CoverSource src = art_->track(t->path).source;
            if (src == CoverSource::Embedded || src == CoverSource::Sidecar) {
                return emitToast(L("Lagu ini sudah memakai cover dari kartu SD Anda",
                                   "This song already uses a cover from your SD card"), MusicCmd::ToastInfo);
            }
            art_->refresh(t->path);
            return emitToast(L("Mencari cover album...", "Looking for album art..."), MusicCmd::ToastInfo);
        }
        case MenuRepeat:
            audio.cycleRepeat();
            return MusicCmd::None;
        case MenuAutoArt:
            settings.autoAlbumArt = !settings.autoAlbumArt;
            settings.save();
            return MusicCmd::None;
        default:
            return MusicCmd::None;
    }
}

// ---------------------------------------------------------------- Input

MusicCmd MusicScreen::handleButtons(uint64_t down, uint64_t nav, Settings& settings, AudioManager& audio) {
    if (menuOpen_) {
        if (down & (HidNpadButton_B | HidNpadButton_Y)) menuOpen_ = false;
        else if (nav & HidNpadButton_AnyUp) menuFocus_ = (menuFocus_ + MenuCount - 1) % MenuCount;
        else if (nav & HidNpadButton_AnyDown) menuFocus_ = (menuFocus_ + 1) % MenuCount;
        else if (down & HidNpadButton_A) return activateMenu(menuFocus_, settings, audio);
        return MusicCmd::None;
    }
    if (down & HidNpadButton_B) return MusicCmd::Back;
    if (down & HidNpadButton_Plus) return MusicCmd::OpenAudioSettings;
    if (down & HidNpadButton_X) return shuffleToast(audio);
    if (down & HidNpadButton_Minus) return repeatToast(audio);
    if (down & HidNpadButton_Y) {
        menuOpen_ = true;
        menuFocus_ = 0;
        return MusicCmd::None;
    }

    const int n = (int)audio.tracks(view_).size();
    if (n > 0) {
        int f = focus();
        if (nav & HidNpadButton_AnyUp) f = (f + n - 1) % n;
        else if (nav & HidNpadButton_AnyDown) f = (f + 1) % n;
        else if (down & HidNpadButton_ZL) f = std::max(0, f - 7); // page through long lists
        else if (down & HidNpadButton_ZR) f = std::min(n - 1, f + 7);
        if (f != focus()) {
            focus() = f;
            ensureFocusVisible(n);
        }
        if (down & HidNpadButton_A) return playRow(focus(), audio);
    } else if (down & HidNpadButton_A) {
        return rescan(audio);
    }

    if (nav & HidNpadButton_AnyLeft) audio.seekRelative(-5.0);
    else if (nav & HidNpadButton_AnyRight) audio.seekRelative(5.0);

    if (down & HidNpadButton_L) return step(-1, audio);
    if (down & HidNpadButton_R) return step(1, audio);
    return MusicCmd::None;
}

void MusicScreen::applyScrub(float x, Settings& settings, AudioManager& audio) {
    if (scrub_ == ScrubMode::Seek && seekBarRect_.w > 2.f) {
        const float t = std::max(0.f, std::min(1.f, (x - seekBarRect_.x) / seekBarRect_.w));
        if (audio.trackActive() && audio.durationSec() > 0.5) audio.seekTo((double)t * audio.durationSec());
    } else if (scrub_ == ScrubMode::Volume && volBarRect_.w > 2.f) {
        const float t = std::max(0.f, std::min(1.f, (x - volBarRect_.x) / volBarRect_.w));
        const int pct = (int)std::lround(t * 100.f);
        if (pct != volume(audio)) {
            setVolume(pct, settings, audio);
            volDirty_ = true;
        }
    }
}

bool MusicScreen::handleTouchDown(float x, float y, Settings& settings, AudioManager& audio) {
    scrub_ = ScrubMode::None;
    volDirty_ = false;
    if (menuOpen_) return false;

    const SDL_FRect seekHit{seekBarRect_.x - 8.f, seekBarRect_.y - 14.f, seekBarRect_.w + 16.f, 34.f};
    const SDL_FRect volHit{volBarRect_.x - 6.f, volBarRect_.y - 12.f, volBarRect_.w + 12.f, 30.f};
    if (ui::rectContains(seekHit, x, y) && audio.trackActive() && audio.durationSec() > 0.5) {
        scrub_ = ScrubMode::Seek;
    } else if (ui::rectContains(volHit, x, y)) {
        scrub_ = ScrubMode::Volume;
    }
    applyScrub(x, settings, audio);
    return scrub_ != ScrubMode::None;
}

void MusicScreen::handleTouchDrag(float /*dx*/, float dy, float curX, float /*curY*/, Settings& settings,
                                  AudioManager& audio) {
    if (scrub_ != ScrubMode::None) {
        applyScrub(curX, settings, audio);
        return;
    }
    const int n = (int)audio.tracks(view_).size();
    if (n > 0 && !menuOpen_) {
        const float maxSc = std::max(0.f, n * kRowStride - kRowGap - listViewH_);
        scroll() = std::max(0.f, std::min(scroll() - dy, maxSc));
    }
}

void MusicScreen::handleTouchUp(Settings& settings) {
    scrub_ = ScrubMode::None;
    if (volDirty_) settings.save();
    volDirty_ = false;
}

MusicCmd MusicScreen::handleTap(float x, float y, Settings& settings, AudioManager& audio) {
    if (menuOpen_) {
        for (int i = 0; i < MenuCount; ++i) {
            if (!ui::rectContains(menuRects_[i], x, y)) continue;
            menuFocus_ = i;
            return activateMenu(i, settings, audio);
        }
        if (!ui::rectContains(menuCard_, x, y)) menuOpen_ = false;
        return MusicCmd::None;
    }

    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return MusicCmd::Back;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return MusicCmd::OpenDeviceCheck;

    switch (ui::hitFooterBar(footerItems_, x, y)) {
        case 1: return playPause(audio);
        case 2: return MusicCmd::Back;
        case 3: return shuffleToast(audio);
        case 4:
            menuOpen_ = true;
            menuFocus_ = 0;
            return MusicCmd::None;
        case 5: return MusicCmd::OpenAudioSettings;
        case 6: return rescan(audio);
        default: break;
    }

    if (ui::rectContains(btnShuffleRect_, x, y)) return shuffleToast(audio);
    if (ui::rectContains(btnPrevRect_, x, y)) return step(-1, audio);
    if (ui::rectContains(btnPlayRect_, x, y)) return playPause(audio);
    if (ui::rectContains(btnNextRect_, x, y)) return step(1, audio);
    if (ui::rectContains(btnRepeatRect_, x, y) || ui::rectContains(hdrRepeatRect_, x, y)) return repeatToast(audio);
    if (ui::rectContains(hdrMenuRect_, x, y)) {
        menuOpen_ = true;
        menuFocus_ = 0;
        return MusicCmd::None;
    }
    if (ui::rectContains(emptyRescanRect_, x, y)) return rescan(audio);
    for (int i = 0; i < 2; ++i) {
        if (ui::rectContains(tabRects_[i], x, y)) {
            if ((MusicSource)i != view_) showSource((MusicSource)i, audio);
            return MusicCmd::None;
        }
    }

    const int volStep = ui::rectContains(volMinusRect_, x, y) ? -10 : (ui::rectContains(volPlusRect_, x, y) ? 10 : 0);
    if (volStep != 0) {
        setVolume(volume(audio) + volStep, settings, audio);
        settings.save();
        return MusicCmd::None;
    }

    for (const QueueRowHit& qh : visibleRowHits_) {
        if (!ui::rectContains(qh.rect, x, y)) continue;
        focus() = qh.index;
        return playRow(qh.index, audio);
    }
    return MusicCmd::None;
}

// ---------------------------------------------------------------- Drawing

void MusicScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    drawNowPlaying(r, ctx);
    drawQueue(r, ctx);

    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), L("Musik", "Music")};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    if (ctx.audio.tracks(view_).empty()) footerItems_.push_back({Btn::A, L("Pindai Ulang", "Rescan"), 6});
    else footerItems_.push_back({Btn::A, L("Putar / Jeda", "Play / Pause"), 1});
    footerItems_.push_back({Btn::B, L("Kembali", "Back"), 2});
    footerItems_.push_back({Btn::X, L("Acak", "Shuffle"), 3});
    footerItems_.push_back({Btn::Y, L("Opsi", "Options"), 4});
    footerItems_.push_back({Btn::Plus, L("Audio", "Audio"), 5});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);

    if (menuOpen_) drawMenu(r, ctx);
}

// Vinyl-style stand-in for songs without a cover.
void MusicScreen::drawPlaceholder(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc) const {
    if (defaultCover_) {
        r.textureCover(defaultCover_, rc);
        return;
    }
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const float cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.5f;
    r.fillRoundRect(rc, rc.w * art::kCoverRadius, Color(20, 31, 36, 255));
    r.fillCircle(cx, cy, rc.w * 0.39f, Color(9, 15, 18, 255));
    if (rc.w > 100.f) {
        r.fillCircle(cx, cy, rc.w * 0.335f, Color(16, 25, 29, 255));
        r.fillCircle(cx, cy, rc.w * 0.325f, Color(9, 15, 18, 255));
        r.fillCircle(cx, cy, rc.w * 0.265f, Color(16, 25, 29, 255));
        r.fillCircle(cx, cy, rc.w * 0.255f, Color(9, 15, 18, 255));
    }
    r.fillCircle(cx, cy, rc.w * 0.185f, Color((uint8_t)(pal.accent.r * 0.34f), (uint8_t)(pal.accent.g * 0.34f),
                                              (uint8_t)(pal.accent.b * 0.34f), 255));
    const float ic = rc.w * 0.2f;
    r.texture(ctx.icons.get(Icon::Music), {cx - ic * 0.5f, cy - ic * 0.5f, ic, ic}, pal.accentSoft);
}

void MusicScreen::drawNowPlaying(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const AudioManager& audio = ctx.audio;
    const auto& tracks = audio.tracks(view_);
    const bool active = audio.trackActive();
    const bool builtIn = audio.builtInActive();
    const TrackEntry* trk = audio.activeTrack();
    if (!trk && !builtIn && (size_t)focus() < tracks.size()) trk = &tracks[(size_t)focus()];

    const float leftCX = 322.f;
    const SDL_FRect artRc{leftCX - 154.f, 92.f, 308.f, 308.f};
    r.fillRoundRect({artRc.x - 4.f, artRc.y + 4.f, artRc.w + 8.f, artRc.h + 8.f}, 20.f, Color(0, 0, 0, 115));

    std::string title = builtIn ? L("Musik Bawaan", "Built-in Track") : L("Belum Ada Lagu Dipilih", "No Song Selected");
    std::string sub = builtIn ? "GantonLauncher" : sourceName(view_);
    std::string pill = "MP3 / FLAC / OGG / WAV / OPUS";
    bool searching = false;
    SDL_Texture* cover = nullptr;
    if (trk) {
        const AlbumArtService::Track& info = art_->track(trk->path);
        cover = info.cover;
        searching = info.searching;
        title = info.title;
        const char* from = sourceName(active ? audio.source() : view_);
        sub = info.artist.empty() ? std::string(from)
                                  : info.artist + kDot + (info.album.empty() ? std::string(from) : info.album);
        pill = AudioManager::formatBadge(trk->fmt);
        if (searching) pill += std::string(kDot) + L("Mencari cover...", "Looking for cover...");
        else if (cover && info.source == CoverSource::Embedded) pill += std::string(kDot) + L("Cover dari tag lagu", "Cover from song tag");
        else if (cover && info.source == CoverSource::Sidecar) pill += std::string(kDot) + L("Cover dari kartu SD", "Cover from SD card");
        else if (cover && info.source == CoverSource::Online) pill += std::string(kDot) + "Cover Art Archive";
    }
    if (cover) r.textureCover(cover, artRc);
    else drawPlaceholder(r, ctx, artRc);
    r.strokeRoundRect(artRc, artRc.w * art::kCoverRadius, 1.2f, Color(255, 255, 255, 42));

    r.textFit(title, leftCX, 430.f, 22, kWhite, 440.f, true, HAlign::Center);
    r.textFit(sub, leftCX, 460.f, 14, kMuted, 420.f, false, HAlign::Center);
    ui::drawBadgePill(r, leftCX, 491.f, pill, searching ? ui::BadgeTone::Neutral : ui::BadgeTone::Emerald,
                      ctx.settings.theme, 11, false, nullptr, Icon::Check, HAlign::Center);

    // Seek bar
    seekBarRect_ = {leftCX - 166.f, 524.f, 332.f, 6.f};
    r.fillRoundRect(seekBarRect_, 3.f, Color(255, 255, 255, 30));
    const bool loaded = active || builtIn;
    const double elap = loaded ? audio.elapsedSec() : 0.0;
    const double dur = loaded ? audio.durationSec() : (trk ? trk->durationSec : -1.0);
    if (loaded) {
        const float frac = dur > 0.5 ? (float)std::max(0.0, std::min(1.0, elap / dur)) : 0.f;
        const float fw = seekBarRect_.w * frac;
        if (fw > 2.f) r.fillRoundRect({seekBarRect_.x, seekBarRect_.y, fw, seekBarRect_.h}, 3.f, pal.accent);
        if (active) r.fillCircle(seekBarRect_.x + fw, seekBarRect_.y + 3.f, 6.5f, pal.accent);
    }
    r.text(loaded ? fmtMmSs(elap, false) : "0:00", seekBarRect_.x, 544.f, 12, kMuted);
    r.text((dur > 0.5) ? fmtMmSs(std::max(0.0, dur - elap), true) : "--:--", seekBarRect_.x + seekBarRect_.w, 544.f, 12,
           kMuted, false, HAlign::Right);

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
    Icon centerIc = (ctx.audio.state() == PlayerState::Playing) ? Icon::Pause : Icon::Play;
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

    // Volume of whatever is audible
    const int vol = volume(audio);
    const float volY = 636.f;
    volMinusRect_ = {leftCX - 98.f, volY - 12.f, 24.f, 24.f};
    volBarRect_   = {leftCX - 66.f, volY - 3.f, 110.f, 6.f};
    volPlusRect_  = {leftCX + 52.f, volY - 12.f, 24.f, 24.f};
    r.text("-", volMinusRect_.x + 12.f, volY, 15, kMuted, true, HAlign::Center);
    r.fillRoundRect(volBarRect_, 3.f, Color(255, 255, 255, 24));
    const float vfw = volBarRect_.w * (vol / 100.f);
    if (vfw > 1.f) r.fillRoundRect({volBarRect_.x, volBarRect_.y, vfw, volBarRect_.h}, 3.f, pal.accent.withAlpha(0.85f));
    r.text("+", volPlusRect_.x + 12.f, volY, 15, kMuted, true, HAlign::Center);
    r.text(std::to_string(vol) + "%", volPlusRect_.x + 30.f, volY, 11, kDim);
}

void MusicScreen::drawQueue(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const AudioManager& audio = ctx.audio;
    const auto& tracks = audio.tracks(view_);
    const TrackStats& st = audio.stats(view_);
    const int n = (int)tracks.size();
    if (n > 0) focus() = std::max(0, std::min(focus(), n - 1));

    visibleRowHits_.clear();
    emptyRescanRect_ = {0, 0, 0, 0};

    const float qX = 648.f;
    const float qW = 580.f;

    // Source tabs
    const float tabW = 238.f;
    for (int i = 0; i < 2; ++i) {
        const MusicSource s = (MusicSource)i;
        const bool on = s == view_;
        tabRects_[i] = {qX + i * (tabW + 8.f), 84.f, tabW, 38.f};
        r.fillRoundRect(tabRects_[i], 19.f, on ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 48) : Color(24, 34, 40, 200));
        r.strokeRoundRect(tabRects_[i], 19.f, on ? 1.4f : 1.f, on ? pal.accent : Color(255, 255, 255, 34));
        std::string label = sourceName(s);
        if (!audio.tracks(s).empty()) label += " (" + std::to_string(audio.tracks(s).size()) + ")";
        r.textFit(label, tabRects_[i].x + tabW * 0.5f, tabRects_[i].y + 19.f, 15, on ? kWhite : kMuted, tabW - 28.f, on,
                  HAlign::Center);
    }

    // Repeat & options
    hdrMenuRect_ = {qX + qW - 36.f, 85.f, 36.f, 36.f};
    hdrRepeatRect_ = {hdrMenuRect_.x - 44.f, 85.f, 36.f, 36.f};
    const bool rep = audio.repeatMode() != RepeatMode::Off;
    r.fillRoundRect(hdrRepeatRect_, 18.f, rep ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 48) : Color(24, 34, 40, 220));
    r.strokeRoundRect(hdrRepeatRect_, 18.f, 1.f, rep ? pal.accent : Color(255, 255, 255, 38));
    r.texture(ctx.icons.get(Icon::Repeat), {hdrRepeatRect_.x + 10.f, hdrRepeatRect_.y + 10.f, 16.f, 16.f},
              rep ? pal.accentSoft : kMuted);
    r.fillRoundRect(hdrMenuRect_, 18.f, Color(24, 34, 40, 220));
    r.strokeRoundRect(hdrMenuRect_, 18.f, 1.f, Color(255, 255, 255, 38));
    for (int i = -1; i <= 1; ++i) r.fillCircle(hdrMenuRect_.x + 18.f + i * 6.f, hdrMenuRect_.y + 18.f, 1.8f, kMuted);

    if (n > 0) {
        char line[96];
        std::snprintf(line, sizeof(line), L("%d Lagu", "%d Songs"), n);
        r.textFit(std::string(line) + kDot + fmtSizeHuman(st.totalBytes) + kDot + st.folder, qX + 4.f, 143.f, 13, kMuted,
                  qW - 8.f);
    }

    const SDL_FRect listArea{qX, kListY, qW, ui::kFooterY - 10.f - kListY};
    listViewH_ = listArea.h;

    if (n == 0) {
        const bool launcher = view_ == MusicSource::Launcher;
        const SDL_FRect card{listArea.x, listArea.y + 34.f, listArea.w, 262.f};
        const float cx = card.x + card.w * 0.5f;
        ui::drawGlassCard(r, ctx, card, 14.f);
        r.texture(ctx.icons.get(Icon::Music), {cx - 22.f, card.y + 26.f, 44.f, 44.f}, pal.accentSoft);
        const char* head = st.folderExists ? L("Folder Musik Masih Kosong", "This Music Folder Is Empty")
                                           : L("Folder Musik Belum Ditemukan", "Music Folder Not Found");
        r.text(head, cx, card.y + 96.f, 17, kWhite, true, HAlign::Center);
        r.textFit(L("Salin lagu MP3, FLAC, OGG, WAV, atau OPUS ke:", "Copy MP3, FLAC, OGG, WAV or OPUS songs to:"), cx,
                  card.y + 124.f, 14, kMuted, card.w - 48.f, false, HAlign::Center);
        r.textFit(st.folder, cx, card.y + 146.f, 14, pal.accentSoft, card.w - 48.f, true, HAlign::Center);
        if (launcher) {
            r.textFit(L("Selama kosong, musik bawaan yang diputar.", "The built-in track plays while it is empty."), cx,
                      card.y + 170.f, 13, kDim, card.w - 48.f, false, HAlign::Center);
        }
        emptyRescanRect_ = {cx - 110.f, card.y + 196.f, 220.f, 44.f};
        ui::drawPrimaryButton(r, ctx, emptyRescanRect_, L("Pindai Ulang", "Rescan"), true, Icon::Update);
        return;
    }

    // Only the visible rows are drawn, so long lists cost nothing extra.
    ui::ScopedClip clip(r, {listArea.x - 6.f, listArea.y - 4.f, listArea.w + 16.f, listArea.h + 4.f});
    const int first = std::max(0, (int)std::floor(scroll() / kRowStride));
    const int last = std::min(n - 1, (int)std::ceil((scroll() + listArea.h) / kRowStride));
    for (int i = first; i <= last; ++i) {
        const SDL_FRect row{listArea.x, listArea.y + i * kRowStride - scroll(), listArea.w - 10.f, kRowH};
        visibleRowHits_.push_back({i, row});

        const TrackEntry& trk = tracks[(size_t)i];
        const AlbumArtService::Track& info = art_->track(trk.path);
        const bool playing = i == audio.activeIndex(view_);
        const bool usable = trk.playable && !trk.failed;
        const bool pressed = ctx.touch.active && !menuOpen_ && ui::rectContains(row, ctx.touch.x, ctx.touch.y);
        if (i == focus() || pressed) {
            r.fillRoundRect(row, 12.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 38));
            ui::drawFocusRing(r, row, 12.f, 0.95f, ctx.settings.theme);
        } else {
            r.fillRoundRect(row, 12.f, playing ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 24) : Color(17, 25, 30, 200));
            r.strokeRoundRect(row, 12.f, playing ? 1.2f : 1.f, playing ? pal.accent.withAlpha(0.60f) : Color(255, 255, 255, 24));
        }

        const SDL_FRect thumb{row.x + 10.f, row.y + 8.f, 42.f, 42.f};
        if (info.cover) r.textureCover(info.cover, thumb, usable ? Color() : Color(120, 120, 120, 255));
        else drawPlaceholder(r, ctx, thumb);
        if (playing) {
            r.fillRoundRect(thumb, 6.f, Color(6, 16, 12, 165));
            r.texture(ctx.icons.get(audio.state() == PlayerState::Paused ? Icon::Pause : Icon::Play),
                      {thumb.x + 11.f, thumb.y + 11.f, 20.f, 20.f}, pal.accentSoft);
        }

        const std::string right = trk.failed ? std::string(L("Tidak terbaca", "Unreadable"))
                                  : !trk.playable ? std::string(L("Tidak didukung", "Unsupported"))
                                  : trk.durationSec > 0.5 ? fmtMmSs(trk.durationSec, false)
                                                          : std::string(AudioManager::formatBadge(trk.fmt));
        const int rw = r.text(right, row.x + row.w - 16.f, row.y + kRowH * 0.5f, 13,
                              playing ? pal.accentSoft : (usable ? kMuted : kDim), playing, HAlign::Right);
        std::string line2 = info.artist;
        if (line2.empty()) line2 = std::string(AudioManager::formatBadge(trk.fmt)) + kDot + fmtSizeHuman(trk.sizeBytes);
        else if (!info.album.empty()) line2 += kDot + info.album;

        const float textX = thumb.x + thumb.w + 14.f;
        const float maxW = (row.x + row.w - 28.f - rw) - textX;
        r.textFit(info.title, textX, row.y + 20.f, 15, usable ? (playing ? pal.accentSoft : kWhite) : kDim, maxW, true);
        r.textFit(line2, textX, row.y + 40.f, 12, kMuted, maxW, false);
    }

    const float maxSc = std::max(0.f, n * kRowStride - kRowGap - listArea.h);
    if (maxSc > 1.f) {
        const SDL_FRect sb{listArea.x + listArea.w - 3.f, listArea.y + 4.f, 3.f, listArea.h - 8.f};
        r.fillRoundRect(sb, 1.5f, Color(255, 255, 255, 24));
        const float th = std::max(26.f, sb.h * (listArea.h / (listArea.h + maxSc)));
        r.fillRoundRect({sb.x, sb.y + (sb.h - th) * (scroll() / maxSc), sb.w, th}, 1.5f, pal.accent.withAlpha(0.85f));
    }
}

void MusicScreen::drawMenu(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const float rowH = 52.f;
    const float w = 500.f;
    const float h = 66.f + MenuCount * rowH + 44.f;
    menuCard_ = {(Renderer::W - w) * 0.5f, (Renderer::H - h) * 0.5f, w, h};

    r.fillRect({0.f, 0.f, (float)Renderer::W, (float)Renderer::H}, Color(4, 8, 10, 170));
    r.fillRoundRect(menuCard_, 18.f, Color(17, 26, 31, 252));
    r.strokeRoundRect(menuCard_, 18.f, 1.2f, Color(255, 255, 255, 44));
    r.text(L("Opsi Musik", "Music Options"), menuCard_.x + 26.f, menuCard_.y + 34.f, 19, kWhite, true);

    const bool launcher = view_ == MusicSource::Launcher;
    struct Item { Icon icon; const char* label; };
    const Item items[MenuCount] = {
        {Icon::Folder, launcher ? L("Buka User Tracks", "Show User Tracks") : L("Buka Musik Peluncur", "Show Launcher Music")},
        {Icon::Update, L("Pindai Ulang Folder Ini", "Rescan This Folder")},
        {Icon::Search, L("Cari Ulang Cover Album", "Search Album Art Again")},
        {Icon::Repeat, repeatLabel(ctx.audio.repeatMode())},
        {Icon::Download, L("Unduh Otomatis Cover Album", "Auto-Download Album Art")},
    };
    for (int i = 0; i < MenuCount; ++i) {
        const SDL_FRect rc{menuCard_.x + 14.f, menuCard_.y + 62.f + i * rowH, w - 28.f, rowH - 6.f};
        menuRects_[i] = rc;
        const bool foc = i == menuFocus_;
        if (foc) {
            r.fillRoundRect(rc, 11.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 40));
            r.strokeRoundRect(rc, 11.f, 1.6f, pal.accent);
        }
        const float cy = rc.y + rc.h * 0.5f;
        r.texture(ctx.icons.get(items[i].icon), {rc.x + 16.f, cy - 10.f, 20.f, 20.f}, foc ? pal.accentSoft : kMuted);
        const float right = i == MenuAutoArt ? 76.f : 16.f;
        r.textFit(items[i].label, rc.x + 50.f, cy, 16, kWhite, rc.w - 50.f - right, foc);
        if (i == MenuAutoArt) ui::drawToggleSwitch(r, ctx, rc.x + rc.w - 16.f, cy, ctx.settings.autoAlbumArt);
    }

    const float fy = menuCard_.y + h - 24.f;
    float x = menuCard_.x + 28.f;
    x += r.button(Btn::A, x, fy, 17, kWhite) + 8.f;
    x += r.text(L("Pilih", "Select"), x, fy, 13, kMuted) + 22.f;
    x += r.button(Btn::B, x, fy, 17, kWhite) + 8.f;
    r.text(L("Tutup", "Close"), x, fy, 13, kMuted);
}
