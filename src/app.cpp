// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.hpp"

#include "ui/i18n.hpp"
#include "util/fs.hpp"
#include "util/log.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <dirent.h>

using i18n::L;
using i18n::S;
using i18n::tr;
using ui::ToastKind;

namespace {

void autoBackupCarlNxSavesQuiet() {
    const std::string srcDir = "sdmc:/switch/CarlNX/user";
    const std::string dstDir = "sdmc:/switch/GantonLauncher/backups/CarlNX_user";
    if (!fsx::isDir(srcDir) || !fsx::mkdirs(dstDir)) return;

    DIR* d = opendir(srcDir.c_str());
    if (!d) return;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string fn = e->d_name;
        if (fn.size() > 2 &&
            (fn.substr(fn.size() - 2) == ".b" ||
             (fn.size() > 4 && fn.substr(fn.size() - 4) == ".ini"))) {
            fsx::copyFileAtomic(srcDir + "/" + fn, dstDir + "/" + fn);
        }
    }
    closedir(d);
}

// Picture for a slot: one chosen in the artwork picker wins over a file placed by hand.
std::string findSlotArt(ArtKind kind, const std::string& slotId) {
    const std::string picked = ArtworkService::pickedPath(kind, slotId);
    if (fsx::isFile(picked)) return picked;
    const std::string base = ArtworkService::dirFor(kind) + "/" + slotId;
    for (const char* ext : {".png", ".jpg"}) {
        if (fsx::isFile(base + ext)) return base + ext;
    }
    return {};
}

} // namespace

bool App::init(Renderer& r, const std::string& selfNroPath) {
    settings_.load();
    if (settings_.theme != ThemeId::GroveGreen && settings_.theme != ThemeId::ViceNeon &&
        settings_.theme != ThemeId::StealthDark) {
        settings_.theme = ThemeId::GroveGreen;
    }

    i18n::setLang(settings_.lang);
    r.setTextScale((float)settings_.textScalePct / 100.f);

    games_.loadDefaults();
    games_.validateAll();

    // Prevent stale ASI mode when ASI binary or symbols are no longer present.
    int carl = games_.indexOf("carlnx");
    if (settings_.carlnxModded && (carl < 0 || !games_.state((size_t)carl).modAvailable())) {
        settings_.carlnxModded = false;
    }

    fullRam_ = sys::isFullRam();
    sys::poll(sysStatus_);

    audio_.init(settings_);

    updater_.init(selfNroPath);
    artworkScreen_.init(updater_.networkReady());
    albumArt_.init(updater_.networkReady());
    musicScreen_.init(&albumArt_);
    if (settings_.autoCheckOta && sysStatus_.wifiConnected) {
        updater_.startCheck(settings_.manifestUrl, games_);
    }

    icons_.build(r.sdl(), 128);
    rebuildArtwork(r);

    dash_.build(games_);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad_);
    padRepeaterInitialize(&rep_, 18, 5);
    hidInitializeTouchScreen();

    if (settings_.autoLaunchLast && !settings_.lastGameId.empty()) {
        int lastIdx = games_.indexOf(settings_.lastGameId);
        if (lastIdx >= 0 && games_.state((size_t)lastIdx).status != GameStatus::ComingSoon) {
            detail_.open(games_, lastIdx, sysStatus_, fullRam_);
            screen_ = ActiveScreen::GameDetail;
        }
    }

    return true;
}

void App::rebuildArtwork(Renderer& r) {
    freeArtwork();
    const size_t n = games_.count();
    covers_.assign(n, nullptr);
    coverIsArt_.assign(n, 0);
    heroes_.assign(n, nullptr);
    heroPaths_.assign(n, std::string());

    for (size_t i = 0; i < n; ++i) {
        loadCover(r, i);
        heroPaths_[i] = findSlotArt(ArtKind::Hero, games_.def(i).id);
        // Procedural banners are slow to draw, so prepare the needed ones at boot.
        if (heroPaths_[i].empty()) heroTexture(r, (int)i);
    }
    heroCur_ = heroWant_ = kHeroUtility;
    heroTex_ = heroTexture(r, kHeroUtility);
}

void App::loadCover(Renderer& r, size_t slot) {
    const GameDef& d = games_.def(slot);
    if (covers_[slot]) SDL_DestroyTexture(covers_[slot]);
    covers_[slot] = nullptr;
    // 320px serves both the 236px focused tile and the 308px album art in the music player.
    const std::string path = findSlotArt(ArtKind::Cover, d.id);
    if (!path.empty()) covers_[slot] = art::loadUserCover(r.sdl(), path, 320);
    coverIsArt_[slot] = covers_[slot] ? 1 : 0;
    if (!covers_[slot]) covers_[slot] = art::buildCover(r.sdl(), d.coverStyle, 256);
}

void App::reloadSlotArtwork(Renderer& r, int slot, ArtKind kind) {
    if (slot < 0 || (size_t)slot >= games_.count()) return;
    if (kind == ArtKind::Cover) {
        loadCover(r, (size_t)slot);
        return;
    }
    // Let go of every pointer to the old banner before its texture is destroyed.
    heroPrevTex_ = nullptr;
    heroMix_ = 1.f;
    if (heroTex_ == heroes_[slot]) heroTex_ = nullptr;
    if (heroes_[slot]) SDL_DestroyTexture(heroes_[slot]);
    heroes_[slot] = nullptr;
    heroPaths_[slot] = findSlotArt(ArtKind::Hero, games_.def((size_t)slot).id);
    if (heroCur_ == slot || !heroTex_) {
        heroCur_ = heroWant_ = slot;
        heroTex_ = heroTexture(r, slot);
    }
}

void App::freeArtwork() {
    auto drop = [](SDL_Texture*& t) {
        if (t) SDL_DestroyTexture(t);
        t = nullptr;
    };
    for (SDL_Texture*& t : covers_) drop(t);
    for (SDL_Texture*& t : heroes_) drop(t);
    for (SDL_Texture*& t : heroFallback_) drop(t);
    covers_.clear();
    coverIsArt_.clear();
    heroes_.clear();
    heroPaths_.clear();
    heroTex_ = nullptr;
    heroPrevTex_ = nullptr;
    heroMix_ = 1.f;
    heroSettle_ = 0.f;
}

SDL_Texture* App::heroTexture(Renderer& r, int slot) {
    int style = kHeroStyles - 1;
    if (slot >= 0 && (size_t)slot < heroes_.size()) {
        if (heroes_[slot]) return heroes_[slot];
        if (!heroPaths_[slot].empty()) {
            // Keep only the banner on screen; anything older makes room for the new one.
            for (size_t i = 0; i < heroes_.size(); ++i) {
                if (!heroes_[i] || heroes_[i] == heroTex_) continue;
                if (heroPrevTex_ == heroes_[i]) heroPrevTex_ = nullptr;
                SDL_DestroyTexture(heroes_[i]);
                heroes_[i] = nullptr;
            }
            heroes_[slot] = art::loadUserHero(r.sdl(), heroPaths_[slot]);
            if (heroes_[slot]) return heroes_[slot];
            heroPaths_[slot].clear(); // unreadable file: do not retry on every focus change
        }
        style = std::max(0, std::min(games_.def((size_t)slot).coverStyle, kHeroStyles - 1));
    }
    if (!heroFallback_[style]) heroFallback_[style] = art::buildHero(r.sdl(), style);
    return heroFallback_[style];
}

void App::updateHero(Renderer& r, float dt) {
    int want = kHeroUtility;
    if (screen_ == ActiveScreen::GameDetail) {
        want = detail_.gameIndex();
    } else if (screen_ == ActiveScreen::Home) {
        if (dash_.tileCount() > 0 && dash_.tile(dash_.focus()).kind == TileKind::Game) {
            want = dash_.tile(dash_.focus()).game;
        }
    } else {
        return; // other screens draw no banner
    }

    const bool animate = settings_.transitionAnim;
    if (want != heroWant_) {
        heroWant_ = want;
        heroSettle_ = 0.f;
    } else {
        heroSettle_ += dt;
    }

    if (want != heroCur_) {
        // While the user is still scrolling, skip decoding banners that would never be seen.
        const bool needsDecode = want >= 0 && (size_t)want < heroes_.size() && !heroes_[want] &&
                                 !heroPaths_[want].empty();
        if (!(needsDecode && screen_ == ActiveScreen::Home && heroSettle_ < 0.09f)) {
            SDL_Texture* next = heroTexture(r, want);
            heroPrevTex_ = (animate && next != heroTex_) ? heroTex_ : nullptr;
            heroMix_ = heroPrevTex_ ? 0.f : 1.f;
            heroTex_ = next;
            heroCur_ = want;
            return;
        }
    }
    if (heroMix_ < 1.f) {
        heroMix_ = std::min(1.f, heroMix_ + dt / 0.22f);
        if (heroMix_ >= 1.f) heroPrevTex_ = nullptr;
    }
}

void App::shutdown() {
    // Strictly ordered teardown before romfsExit() and envSetNextLoad():
    // 1. Cancel and join the artwork and album art workers (they borrow the updater's sockets),
    //    then the updater itself. No thread of ours is left when the next program starts.
    albumArt_.requestStop();
    artworkScreen_.shutdown();
    albumArt_.shutdown();
    updater_.shutdown();
    // 2. Halt music and UI sounds, free their handles and close the audio device
    audio_.shutdown();
    // 3. Free Music custom cover, Gallery 16-slot LRU + lightbox textures, and Settings QR textures
    musicScreen_.shutdown();
    galleryScreen_.shutdown();
    settingsScreen_.shutdown();
    // 4. Free dashboard cover, hero & procedural icon textures
    freeArtwork();
    icons_.free();
}

void App::updateMusic(Renderer& r, float dt) {
    audio_.update(dt);
    const std::string id = audio_.launcherTrackId();
    if (!id.empty() && id != settings_.lastBgmTrack) {
        settings_.lastBgmTrack = id;
        settings_.save();
    }
    const TrackEntry* t = audio_.activeTrack();
    albumArt_.update(r.sdl(), t ? t->path : std::string(), settings_.autoAlbumArt);
}

void App::playUiSound(uint64_t down, uint64_t nav) {
    constexpr uint64_t kMove = HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp |
                               HidNpadButton_AnyDown | HidNpadButton_L | HidNpadButton_R |
                               HidNpadButton_ZL | HidNpadButton_ZR;
    if (down & HidNpadButton_B) audio_.playSfx(Sfx::Back);
    else if (down & (HidNpadButton_A | HidNpadButton_X | HidNpadButton_Y)) audio_.playSfx(Sfx::Confirm);
    else if (nav & kMove) audio_.playSfx(Sfx::Move);
}

void App::navigateTo(ActiveScreen next) {
    if (screen_ == ActiveScreen::Home || screen_ == ActiveScreen::GameDetail) {
        prevScreen_ = screen_;
    }
    screen_ = next;
    screenFadeIn_ = settings_.transitionAnim ? 0.f : 1.f;
}

void App::navigateBack() {
    if (screen_ == ActiveScreen::Gallery) {
        galleryScreen_.onClose();
    } else if (screen_ == ActiveScreen::Artwork) {
        artworkScreen_.onClose();
    }
    if (screen_ != ActiveScreen::Home && screen_ != ActiveScreen::GameDetail) {
        screen_ = prevScreen_;
        if (screen_ == ActiveScreen::GameDetail) {
            detail_.refreshSessions(games_, sysStatus_);
        }
    } else {
        screen_ = ActiveScreen::Home;
    }
    screenFadeIn_ = settings_.transitionAnim ? 0.f : 1.f;
}

void App::openMusicScreen(Renderer& r) {
    musicScreen_.open(r.sdl(), audio_);
    navigateTo(ActiveScreen::Music);
}

void App::openGalleryScreen() {
    galleryScreen_.open();
    navigateTo(ActiveScreen::Gallery);
}

void App::openDeviceCheckScreen() {
    deviceScreen_.open(games_, sysStatus_, fullRam_);
    navigateTo(ActiveScreen::DeviceCheck);
}

void App::openSettingsScreen(Renderer& r, SettingsTab tab, int gameSlot) {
    int slot = (gameSlot >= 0) ? gameSlot
                               : (screen_ == ActiveScreen::GameDetail ? detail_.gameIndex()
                                                                      : dash_.activeGame());
    settingsScreen_.open(tab, slot, r.sdl(), games_, settings_, updater_, audio_);
    navigateTo(ActiveScreen::Settings);
}

void App::openGameDetail(int gameIdx) {
    if (gameIdx < 0 || (size_t)gameIdx >= games_.count()) return;
    detail_.open(games_, gameIdx, sysStatus_, fullRam_);
    prevScreen_ = ActiveScreen::Home;
    screen_ = ActiveScreen::GameDetail;
    screenFadeIn_ = settings_.transitionAnim ? 0.f : 1.f;
}

void App::requestExit() {
    if (settings_.confirmExit && exitConfirmTimer_ <= 0.f) {
        exitConfirmTimer_ = 3.5f;
        toast_.show(L("Tekan (-) sekali lagi untuk keluar ke hbmenu",
                    "Press (-) again to exit to hbmenu"), ToastKind::Info, 3.2f);
        return;
    }
    albumArt_.requestStop();
    audio_.fadeOutForExit(80);
    running_ = false;
}

void App::beginChainload(const std::string& targetNro, const std::string& label) {
    if (screen_ == ActiveScreen::Gallery) galleryScreen_.onClose();
    // Every launch, whatever the game, goes through here and then through shutdown().
    albumArt_.requestStop(); // cancels a running lookup during the fade, so nobody waits for it
    audio_.fadeOutForExit(140);
    toast_.show(std::string(tr(S::Launching)) + label + "...", ToastKind::Success, 2.0f);
    nextNro_ = targetNro;
    launching_ = true;
    fade_ = 0.f;
}

void App::launchGameSlot(int g) {
    if (g < 0 || (size_t)g >= games_.count()) return;
    const GameDef& def = games_.def((size_t)g);
    const GameState& st = games_.state((size_t)g);

    if (st.status == GameStatus::ComingSoon) {
        toast_.show(def.title + L(": Segera Hadir. Slot ini masih dalam pengembangan.",
                                  ": Coming Soon. This slot is still in development."),
                    ToastKind::Info);
        return;
    }

    LaunchMode mode = (games_.hasModMode((size_t)g) && settings_.carlnxModded)
                          ? LaunchMode::Modded
                          : LaunchMode::Vanilla;
    if (mode == LaunchMode::Modded && !st.modAvailable()) {
        settings_.carlnxModded = false;
        settings_.save();
        toast_.show(L("Loader ASI belum lengkap di sdmc:/switch/CarlNX-ASI/",
                    "The ASI loader is incomplete in sdmc:/switch/CarlNX-ASI/"), ToastKind::Warning);
        return;
    }

    std::string target = games_.launchTarget((size_t)g, mode);
    if (st.status == GameStatus::NroMissing && !def.otaManaged && !fsx::isFile(target)) {
        toast_.show(def.title + L(" belum terpasang. Salin ", " is not installed. Copy ") +
                        fileNameOf(target) + L(" ke ", " to ") + def.installDir + "/",
                    ToastKind::Warning, 4.5f);
        return;
    }
    if (target.empty() || !fsx::isFile(target)) {
        toast_.show(std::string(tr(S::NroNotFound)) + target, ToastKind::Error);
        return;
    }
    if (def.requiresFullRam && !fullRam_) {
        toast_.show(tr(S::AppletBlocked), ToastKind::Error, 4.0f);
        return;
    }
    if (!sys::canChainload()) {
        toast_.show(tr(S::NoHbloader), ToastKind::Error);
        return;
    }
    if (st.status == GameStatus::AssetsMissing && !(confirmGame_ == g && confirmTimer_ > 0.f)) {
        confirmGame_ = g;
        confirmTimer_ = 5.0f;
        toast_.show(tr(S::AssetsConfirm), ToastKind::Warning, 4.5f);
        return;
    }

    if (settings_.autoBackupSave && def.id == "carlnx") {
        autoBackupCarlNxSavesQuiet();
    }
    if (settings_.lastGameId != def.id) {
        settings_.lastGameId = def.id;
        settings_.save();
    }
    beginChainload(target, def.title);
}

void App::rescanCustomGames(Renderer& r) {
    const std::string customDir = "sdmc:/switch/GantonLauncher/custom";
    fsx::mkdirs(customDir);
    games_.scanCustomGames();
    games_.validateAll();
    rebuildArtwork(r);
    dash_.build(games_);

    int customCnt = 0;
    for (size_t i = 0; i < games_.count(); ++i) {
        if (games_.def(i).customSlot) ++customCnt;
    }
    if (customCnt > 0) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), L("%d game custom (.nro) dimuat dari %s",
                    "%d custom game(s) (.nro) loaded from %s"),
                      customCnt, customDir.c_str());
        toast_.show(buf, ToastKind::Success, 3.5f);
    } else {
        toast_.show(L("Taruh file .nro Anda di ", "Put your .nro files in ") + customDir, ToastKind::Info, 4.0f);
    }
}

void App::activateFocused(Renderer& r) {
    if (dash_.tileCount() == 0) return;
    const Tile& t = dash_.tile(dash_.focus());

    switch (t.kind) {
        case TileKind::Game:
            openGameDetail(t.game);
            break;
        case TileKind::CustomAdd:
            rescanCustomGames(r);
            break;
        case TileKind::DeviceCheck:
            openDeviceCheckScreen();
            break;
        case TileKind::Gallery:
            openGalleryScreen();
            break;
        case TileKind::UserTracks:
            openMusicScreen(r);
            break;
        case TileKind::Community:
            openSettingsScreen(r, SettingsTab::TentangLisensi);
            break;
        case TileKind::Update:
            openSettingsScreen(r, SettingsTab::PembaruanOtomatis);
            break;
        case TileKind::ModMode:
            openSettingsScreen(r, SettingsTab::ModeModAsi);
            break;
        case TileKind::Settings:
            openSettingsScreen(r, SettingsTab::Umum);
            break;
        case TileKind::DataLog:
            openSettingsScreen(r, SettingsTab::DataLog);
            break;
        case TileKind::Achievement:
            toast_.show(L("Sistem Achievement direncanakan untuk roadmap pasca-v0.4.0",
                    "Achievements are planned for a later release"),
                        ToastKind::Info);
            break;
    }
}

void App::handleDetailCmd(Renderer& r, DetailCmd cmd) {
    switch (cmd) {
        case DetailCmd::None:
            break;
        case DetailCmd::BackToHome:
            screen_ = ActiveScreen::Home;
            screenFadeIn_ = settings_.transitionAnim ? 0.f : 1.f;
            break;
        case DetailCmd::LaunchGame:
            launchGameSlot(detail_.gameIndex());
            break;
        case DetailCmd::OpenDeviceCheck:
            openDeviceCheckScreen();
            break;
        case DetailCmd::OpenSettings:
            openSettingsScreen(r, SettingsTab::Umum, detail_.gameIndex());
            break;
        case DetailCmd::OpenUpdater:
            openSettingsScreen(r, SettingsTab::PembaruanOtomatis, detail_.gameIndex());
            break;
        case DetailCmd::OpenGallery:
            openGalleryScreen();
            break;
        case DetailCmd::ToggleAsiMode:
            openSettingsScreen(r, SettingsTab::ModeModAsi, detail_.gameIndex());
            break;
        case DetailCmd::OpenArtwork:
            artworkScreen_.open(games_, detail_.gameIndex());
            navigateTo(ActiveScreen::Artwork);
            break;
        case DetailCmd::RescanByoa:
            games_.validateAll();
            updater_.syncLocalStates(games_);
            detail_.refreshSessions(games_, sysStatus_);
            toast_.show(L("Folder BYOA & log sesi berhasil dipindai ulang",
                    "BYOA folders & session logs rescanned"), ToastKind::Success);
            break;
    }
}

void App::handleMusicCmd(Renderer& r, MusicCmd cmd) {
    switch (cmd) {
        case MusicCmd::None:
            break;
        case MusicCmd::Back:
            navigateBack();
            break;
        case MusicCmd::OpenAudioSettings:
            openSettingsScreen(r, SettingsTab::AudioMusik);
            break;
        case MusicCmd::OpenDeviceCheck:
            openDeviceCheckScreen();
            break;
        case MusicCmd::ToastInfo:
            toast_.show(musicScreen_.pendingToast(), ToastKind::Info, 2.4f);
            break;
        case MusicCmd::ToastSuccess:
            toast_.show(musicScreen_.pendingToast(), ToastKind::Success, 2.6f);
            break;
        case MusicCmd::ToastWarning:
            toast_.show(musicScreen_.pendingToast(), ToastKind::Warning, 3.0f);
            break;
    }
}

void App::handleGalleryCmd(GalleryCmd cmd) {
    switch (cmd) {
        case GalleryCmd::None:
            break;
        case GalleryCmd::Back:
            navigateBack();
            break;
        case GalleryCmd::OpenDeviceCheck:
            galleryScreen_.onClose();
            openDeviceCheckScreen();
            break;
        case GalleryCmd::ToastInfo:
            toast_.show(galleryScreen_.pendingToast(), ToastKind::Info, 2.4f);
            break;
        case GalleryCmd::ToastSuccess:
            toast_.show(galleryScreen_.pendingToast(), ToastKind::Success, 2.6f);
            break;
    }
}

void App::handleDeviceCmd(DeviceCmd cmd) {
    switch (cmd) {
        case DeviceCmd::None:
            break;
        case DeviceCmd::Back:
            navigateBack();
            break;
        case DeviceCmd::Refresh:
            games_.validateAll();
            deviceScreen_.refresh(games_, sysStatus_, fullRam_);
            toast_.show(L("Info perangkat & log CarlNX diperbarui",
                    "Device info & CarlNX logs refreshed"), ToastKind::Success, 2.2f);
            break;
        case DeviceCmd::ExportLog: {
            std::string savedPath;
            if (deviceScreen_.exportReport(savedPath)) {
                toast_.show(L("Laporan diekspor: ", "Report exported: ") + savedPath, ToastKind::Success, 3.6f);
            } else {
                toast_.show(L("Gagal mengekspor laporan ke kartu SD",
                    "Could not export the report to the SD card"), ToastKind::Error);
            }
            break;
        }
    }
}

void App::handleSettingsCmd(Renderer& r, SettingsCmd cmd) {
    switch (cmd) {
        case SettingsCmd::None:
            break;
        case SettingsCmd::Back:
            navigateBack();
            break;
        case SettingsCmd::RestartSelf:
            if (!sys::canChainload()) {
                toast_.show(tr(S::NoHbloader), ToastKind::Warning);
                return;
            }
            if (!fsx::isFile(updater_.selfNroPath())) {
                toast_.show(std::string(tr(S::NroNotFound)) + updater_.selfNroPath(),
                            ToastKind::Error);
                return;
            }
            beginChainload(updater_.selfNroPath(), "GantonLauncher");
            break;
        case SettingsCmd::OpenMusicPlayer:
            openMusicScreen(r);
            break;
        case SettingsCmd::ToastInfo:
            toast_.show(settingsScreen_.pendingToast(), ToastKind::Info, 2.6f);
            break;
        case SettingsCmd::ToastSuccess:
            toast_.show(settingsScreen_.pendingToast(), ToastKind::Success, 2.8f);
            break;
        case SettingsCmd::ToastWarning:
            toast_.show(settingsScreen_.pendingToast(), ToastKind::Warning, 3.2f);
            break;
        case SettingsCmd::ToastError:
            toast_.show(settingsScreen_.pendingToast(), ToastKind::Error, 3.5f);
            break;
    }
}

void App::handleArtworkCmd(Renderer& r, ArtworkCmd cmd) {
    switch (cmd) {
        case ArtworkCmd::None:
            break;
        case ArtworkCmd::Back:
            navigateBack();
            break;
        case ArtworkCmd::OpenDeviceCheck:
            artworkScreen_.onClose();
            openDeviceCheckScreen();
            break;
        case ArtworkCmd::ArtChanged:
            applog::line("apply 9: reloading the texture for slot %d", artworkScreen_.slot());
            reloadSlotArtwork(r, artworkScreen_.slot(), artworkScreen_.kind());
            applog::line("apply 10: texture replaced, preview closed");
            logNextFrame_ = true;
            toast_.show(artworkScreen_.pendingToast(), ToastKind::Success, 2.8f);
            break;
        case ArtworkCmd::ToastInfo:
            toast_.show(artworkScreen_.pendingToast(), ToastKind::Info, 2.6f);
            break;
        case ArtworkCmd::ToastSuccess:
            toast_.show(artworkScreen_.pendingToast(), ToastKind::Success, 2.8f);
            break;
        case ArtworkCmd::ToastWarning:
            toast_.show(artworkScreen_.pendingToast(), ToastKind::Warning, 3.8f);
            break;
        case ArtworkCmd::ToastError:
            toast_.show(artworkScreen_.pendingToast(), ToastKind::Error, 4.0f);
            break;
    }
}

void App::handleDashboardButtons(Renderer& r, uint64_t down, uint64_t nav) {
    if (nav & HidNpadButton_AnyLeft) {
        dash_.move(-1);
        confirmTimer_ = 0.f;
    } else if (nav & HidNpadButton_AnyRight) {
        dash_.move(1);
        confirmTimer_ = 0.f;
    }

    if (down & HidNpadButton_L) {
        dash_.cycleTab(-1, games_);
        confirmTimer_ = 0.f;
    } else if (down & HidNpadButton_R) {
        dash_.cycleTab(1, games_);
        confirmTimer_ = 0.f;
    }

    if (down & HidNpadButton_A) {
        activateFocused(r);
    } else if (down & HidNpadButton_X) {
        if (dash_.tileCount() > 0 && dash_.tile(dash_.focus()).kind == TileKind::Game) {
            launchGameSlot(dash_.tile(dash_.focus()).game);
        } else {
            openSettingsScreen(r, SettingsTab::PembaruanOtomatis);
        }
    } else if (down & HidNpadButton_Y) {
        openDeviceCheckScreen();
    } else if (down & HidNpadButton_ZL) {
        openMusicScreen(r);
    } else if (down & HidNpadButton_ZR) {
        openGalleryScreen();
    } else if (down & HidNpadButton_Plus) {
        openSettingsScreen(r, SettingsTab::Umum);
    } else if (down & HidNpadButton_Minus) {
        requestExit();
    }
}

void App::handleTap(Renderer& r, float x, float y) {
    if (screen_ == ActiveScreen::Settings) {
        handleSettingsCmd(r, settingsScreen_.handleTap(x, y, r.sdl(), games_, settings_, updater_,
                                                       audio_, fullRam_));
        return;
    }
    if (screen_ == ActiveScreen::Music) {
        handleMusicCmd(r, musicScreen_.handleTap(x, y, settings_, audio_));
        return;
    }
    if (screen_ == ActiveScreen::Gallery) {
        handleGalleryCmd(galleryScreen_.handleTap(x, y, r.sdl()));
        return;
    }
    if (screen_ == ActiveScreen::Artwork) {
        handleArtworkCmd(r, artworkScreen_.handleTap(x, y));
        return;
    }
    if (screen_ == ActiveScreen::DeviceCheck) {
        handleDeviceCmd(deviceScreen_.handleTap(x, y));
        return;
    }
    if (screen_ == ActiveScreen::GameDetail) {
        handleDetailCmd(r, detail_.handleTap(x, y));
        return;
    }

    int tabIdx = dash_.hitHomeTab(x, y);
    if (tabIdx >= 0) {
        if (tabIdx != dash_.activeTab()) {
            dash_.setTab(tabIdx, games_);
            confirmTimer_ = 0.f;
        }
        return;
    }

    Action a = dash_.hitPrompt(x, y);
    switch (a) {
        case Action::Activate:        activateFocused(r); return;
        case Action::QuickPlay:
            if (dash_.tileCount() > 0 && dash_.tile(dash_.focus()).kind == TileKind::Game) {
                launchGameSlot(dash_.tile(dash_.focus()).game);
            }
            return;
        case Action::OpenDeviceCheck: openDeviceCheckScreen(); return;
        case Action::OpenGallery:     openGalleryScreen(); return;
        case Action::OpenUserTracks:  openMusicScreen(r); return;
        case Action::OpenCommunity:   openSettingsScreen(r, SettingsTab::TentangLisensi); return;
        case Action::CheckUpdate:     openSettingsScreen(r, SettingsTab::PembaruanOtomatis); return;
        case Action::ToggleMode:      openSettingsScreen(r, SettingsTab::ModeModAsi); return;
        case Action::OpenSettings:    openSettingsScreen(r, SettingsTab::Umum); return;
        case Action::Exit:            requestExit(); return;
        default: break;
    }

    int ti = dash_.hitTile(x, y);
    if (ti >= 0) {
        if (ti == dash_.focus()) {
            activateFocused(r);
        } else {
            dash_.setFocus(ti);
            confirmTimer_ = 0.f;
        }
    }
}

std::string App::run(Renderer& r) {
    const double freq = (double)SDL_GetPerformanceFrequency();
    uint64_t prev = SDL_GetPerformanceCounter();

    while (appletMainLoop() && running_) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running_ = false;
            } else if (ev.type == SDL_FINGERDOWN) {
                sdlPointerDown_ = true;
                sdlPointerX_ = ev.tfinger.x * (float)Renderer::W;
                sdlPointerY_ = ev.tfinger.y * (float)Renderer::H;
            } else if (ev.type == SDL_FINGERMOTION && sdlPointerDown_) {
                sdlPointerX_ = ev.tfinger.x * (float)Renderer::W;
                sdlPointerY_ = ev.tfinger.y * (float)Renderer::H;
            } else if (ev.type == SDL_FINGERUP) {
                sdlPointerDown_ = false;
                sdlPointerX_ = ev.tfinger.x * (float)Renderer::W;
                sdlPointerY_ = ev.tfinger.y * (float)Renderer::H;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                sdlPointerDown_ = true;
                sdlPointerX_ = (float)ev.button.x;
                sdlPointerY_ = (float)ev.button.y;
            } else if (ev.type == SDL_MOUSEMOTION && sdlPointerDown_) {
                sdlPointerX_ = (float)ev.motion.x;
                sdlPointerY_ = (float)ev.motion.y;
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                sdlPointerDown_ = false;
                sdlPointerX_ = (float)ev.button.x;
                sdlPointerY_ = (float)ev.button.y;
            }
        }

        uint64_t now = SDL_GetPerformanceCounter();
        float rawDt = (float)((now - prev) / freq);
        prev = now;
        if (rawDt > 0.0005f && rawDt < 0.5f) {
            float instFps = std::min(120.f, 1.f / rawDt);
            uiFps_ = uiFps_ * 0.90f + instFps * 0.10f;
        }
        float dt = std::max(0.001f, std::min(rawDt, 0.1f));
        time_ += dt;

        r.setTextScale((float)settings_.textScalePct / 100.f);

        // Revalidate SD state on the main thread after an asynchronous update commits.
        if (updater_.consumeRevalidate()) {
            games_.validateAll();
            int carl = games_.indexOf("carlnx");
            if (settings_.carlnxModded && (carl < 0 || !games_.state((size_t)carl).modAvailable())) {
                settings_.carlnxModded = false;
                settings_.save();
            }
            updater_.syncLocalStates(games_);
            if (screen_ == ActiveScreen::GameDetail) {
                detail_.refreshSessions(games_, sysStatus_);
            } else if (screen_ == ActiveScreen::Settings) {
                settingsScreen_.onExternalRevalidate(games_, settings_);
            } else if (screen_ == ActiveScreen::DeviceCheck) {
                deviceScreen_.refresh(games_, sysStatus_, fullRam_);
            }

            UpdateProgress prog;
            std::vector<UpdateItem> items;
            updater_.snapshot(prog, items);
            if (updater_.selfUpdated() && prog.activeItem == 0) {
                toast_.show(tr(S::UpdSelfDone), ToastKind::Success, 4.5f);
            } else if (!prog.detail.empty()) {
                toast_.show(std::string(tr(S::UpdDone)) + prog.detail, ToastKind::Success, 4.0f);
            }
        }

        sysPollTimer_ += dt;
        if (sysPollTimer_ >= 1.0f) {
            sysPollTimer_ = 0.f;
            sys::poll(sysStatus_);
        }
        if (confirmTimer_ > 0.f) confirmTimer_ = std::max(0.f, confirmTimer_ - dt);
        if (exitConfirmTimer_ > 0.f) exitConfirmTimer_ = std::max(0.f, exitConfirmTimer_ - dt);
        if (screenFadeIn_ < 1.f) {
            screenFadeIn_ = std::min(1.f, screenFadeIn_ + dt / 0.11f);
        }

        updateMusic(r, dt);

        padUpdate(&pad_);
        uint64_t down = padGetButtonsDown(&pad_);
        uint64_t held = padGetButtons(&pad_);
        constexpr uint64_t kDirMask = HidNpadButton_AnyLeft | HidNpadButton_AnyRight |
                                      HidNpadButton_AnyUp | HidNpadButton_AnyDown;
        padRepeaterUpdate(&rep_, held & kDirMask);
        uint64_t nav = down | padRepeaterGetButtons(&rep_);

        if (launching_) {
            fade_ += dt / 0.18f;
            if (fade_ >= 1.f) {
                fade_ = 1.f;
                running_ = false;
            }
        } else {
            playUiSound(down, nav);
            switch (screen_) {
                case ActiveScreen::Settings:
                    handleSettingsCmd(r, settingsScreen_.handleButtons(
                                             down, nav, r.sdl(), games_, settings_, updater_,
                                             audio_, fullRam_));
                    break;
                case ActiveScreen::Music:
                    handleMusicCmd(r, musicScreen_.update());
                    handleMusicCmd(r, musicScreen_.handleButtons(down, nav, settings_, audio_));
                    break;
                case ActiveScreen::Gallery:
                    handleGalleryCmd(galleryScreen_.handleButtons(down, nav, r.sdl()));
                    break;
                case ActiveScreen::DeviceCheck:
                    handleDeviceCmd(deviceScreen_.handleButtons(down));
                    break;
                case ActiveScreen::Artwork:
                    // Results first, so a press always acts on what is currently listed.
                    handleArtworkCmd(r, artworkScreen_.update(dt, r.sdl()));
                    handleArtworkCmd(r, artworkScreen_.handleButtons(down, nav));
                    break;
                case ActiveScreen::GameDetail:
                    handleDetailCmd(r, detail_.handleButtons(down, nav));
                    break;
                case ActiveScreen::Home:
                    handleDashboardButtons(r, down, nav);
                    break;
            }

            // Unified 1280x720 touchscreen state (native libnx HID primary + SDL finger/mouse fallback)
            HidTouchScreenState ts = {};
            bool hwTouch = (hidGetTouchScreenStates(&ts, 1) > 0 && ts.count > 0);
            bool curDown = hwTouch || sdlPointerDown_;
            float tx = hwTouch ? (float)ts.touches[0].x : sdlPointerX_;
            float ty = hwTouch ? (float)ts.touches[0].y : sdlPointerY_;
            tx = std::max(0.f, std::min((float)Renderer::W, tx));
            ty = std::max(0.f, std::min((float)Renderer::H, ty));

            if (curDown) {
                if (!touchDown_) {
                    touchDown_ = true;
                    touchDragging_ = false;
                    touchStartX_ = tx;
                    touchStartY_ = ty;
                    touchLastX_ = tx;
                    touchLastY_ = ty;
                    if (screen_ == ActiveScreen::Settings) {
                        touchCapturedBySlider_ =
                            settingsScreen_.handleTouchDown(tx, ty, settings_, audio_);
                    } else if (screen_ == ActiveScreen::Music) {
                        touchCapturedBySlider_ =
                            musicScreen_.handleTouchDown(tx, ty, settings_, audio_);
                    } else {
                        touchCapturedBySlider_ = false;
                    }
                } else {
                    float stepDx = tx - touchLastX_;
                    float stepDy = ty - touchLastY_;
                    float totDx = tx - touchStartX_;
                    float totDy = ty - touchStartY_;

                    if (!touchDragging_ && !touchCapturedBySlider_ &&
                        (totDx * totDx + totDy * totDy > kDragThresholdPx * kDragThresholdPx)) {
                        touchDragging_ = true;
                    }

                    if (touchCapturedBySlider_ || touchDragging_) {
                        if (screen_ == ActiveScreen::Settings) {
                            settingsScreen_.handleTouchDrag(stepDx, stepDy, tx, ty, settings_,
                                                            audio_);
                        } else if (screen_ == ActiveScreen::Music) {
                            musicScreen_.handleTouchDrag(stepDx, stepDy, tx, ty, settings_, audio_);
                        } else if (screen_ == ActiveScreen::Gallery && touchDragging_) {
                            galleryScreen_.handleTouchDrag(stepDy);
                        } else if (screen_ == ActiveScreen::GameDetail && touchDragging_) {
                            detail_.handleTouchDrag(stepDy);
                        } else if (screen_ == ActiveScreen::Home && touchDragging_) {
                            dash_.scrollBy(-stepDx);
                        }
                    }

                    touchLastX_ = tx;
                    touchLastY_ = ty;
                }
            } else if (touchDown_) {
                float totDx = touchLastX_ - touchStartX_;
                float totDy = touchLastY_ - touchStartY_;
                bool wasDrag = touchDragging_;
                bool wasSlider = touchCapturedBySlider_;

                touchDown_ = false;
                touchDragging_ = false;
                touchCapturedBySlider_ = false;

                if (screen_ == ActiveScreen::Settings && wasSlider) {
                    settingsScreen_.handleTouchUp(settings_);
                } else if (screen_ == ActiveScreen::Music && wasSlider) {
                    musicScreen_.handleTouchUp(settings_);
                } else if (screen_ == ActiveScreen::Gallery && wasDrag) {
                    galleryScreen_.handleTouchUp(totDx, totDy, wasDrag, r.sdl());
                } else if (screen_ == ActiveScreen::Artwork && wasDrag) {
                    artworkScreen_.handleTouchUp(totDx, totDy);
                } else if (!wasDrag && !wasSlider) {
                    audio_.playSfx(Sfx::Confirm);
                    handleTap(r, touchLastX_, touchLastY_);
                }
            }
        }

        dash_.update(dt, settings_.transitionAnim);
        updateHero(r, dt);
        toast_.update(dt);

        TouchFeedback tf{touchDown_ && !touchDragging_ && !launching_, touchLastX_, touchLastY_};
        DashCtx ctx{games_, settings_, updater_, audio_, sysStatus_, fullRam_, icons_,
                    covers_.data(), coverIsArt_.data(), heroTex_, heroPrevTex_, heroMix_,
                    time_, uiFps_, tf,
                    toast_.active()};

        r.beginFrame();
        switch (screen_) {
            case ActiveScreen::Home:        dash_.draw(r, ctx); break;
            case ActiveScreen::GameDetail:  detail_.draw(r, ctx); break;
            case ActiveScreen::Music:       musicScreen_.draw(r, ctx); break;
            case ActiveScreen::Gallery:     galleryScreen_.draw(r, ctx); break;
            case ActiveScreen::DeviceCheck: deviceScreen_.draw(r, ctx); break;
            case ActiveScreen::Settings:    settingsScreen_.draw(r, ctx); break;
            case ActiveScreen::Artwork:     artworkScreen_.draw(r, ctx); break;
        }
        if (screenFadeIn_ < 0.99f) {
            r.fillRect({0.f, 0.f, (float)Renderer::W, (float)Renderer::H},
                       Color(9, 14, 17, (uint8_t)((1.f - screenFadeIn_) * 185.f)));
        }
        toast_.draw(r, settings_.theme);
        r.trimCache();

        if (launching_) r.endFrameFade(fade_);
        else r.endFrame();
        if (logNextFrame_) {
            logNextFrame_ = false;
            applog::line("apply 11: first frame with the new picture shown");
        }
    }

    return nextNro_;
}
