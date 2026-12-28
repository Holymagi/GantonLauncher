// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.hpp"

#include "ui/i18n.hpp"
#include "util/fs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <dirent.h>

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
    covers_.assign(games_.count(), nullptr);
    heroes_.assign(games_.count(), nullptr);

    const std::string coverDir = std::string(Settings::kDir) + "/covers/";
    const std::string heroDir  = std::string(Settings::kDir) + "/heroes/";
    for (size_t i = 0; i < games_.count(); ++i) {
        const GameDef& d = games_.def(i);
        SDL_Texture* cov = art::loadUserCover(r.sdl(), coverDir + d.id + ".png", 256);
        if (!cov) cov = art::loadUserCover(r.sdl(), coverDir + d.id + ".jpg", 256);
        if (!cov) cov = art::buildCover(r.sdl(), d.coverStyle, 256);
        covers_[i] = cov;

        SDL_Texture* her = art::loadUserHero(r.sdl(), heroDir + d.id + ".png", 640, 210);
        if (!her) her = art::loadUserHero(r.sdl(), heroDir + d.id + ".jpg", 640, 210);
        if (!her) her = art::buildHero(r.sdl(), d.coverStyle, 640, 210);
        heroes_[i] = her;
    }
    utilHero_ = art::buildHero(r.sdl(), 3, 640, 210);
}

void App::freeArtwork() {
    for (SDL_Texture* t : covers_) {
        if (t) SDL_DestroyTexture(t);
    }
    covers_.clear();
    for (SDL_Texture* t : heroes_) {
        if (t) SDL_DestroyTexture(t);
    }
    heroes_.clear();
    if (utilHero_) {
        SDL_DestroyTexture(utilHero_);
        utilHero_ = nullptr;
    }
}

void App::shutdown() {
    // Strictly ordered teardown before romfsExit() and envSetNextLoad():
    // 1. Stop network worker & sockets
    updater_.shutdown();
    // 2. Halt all audio streams, free Mix_Music handles, and close audio device
    audio_.shutdown();
    // 3. Free Music custom cover, Gallery 16-slot LRU + lightbox textures, and Settings QR textures
    musicScreen_.shutdown();
    galleryScreen_.shutdown();
    settingsScreen_.shutdown();
    // 4. Free dashboard cover, hero & procedural icon textures
    freeArtwork();
    icons_.free();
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
        toast_.show("Tekan (-) sekali lagi untuk keluar ke hbmenu", ToastKind::Info, 3.2f);
        return;
    }
    audio_.fadeOutForLaunch(80);
    running_ = false;
}

void App::beginChainload(const std::string& targetNro, const std::string& label) {
    if (screen_ == ActiveScreen::Gallery) galleryScreen_.onClose();
    audio_.fadeOutForLaunch(140);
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
        toast_.show("Slot " + def.title + " masih dalam pengembangan (Segera Hadir)",
                    ToastKind::Info);
        return;
    }

    LaunchMode mode = (games_.hasModMode((size_t)g) && settings_.carlnxModded)
                          ? LaunchMode::Modded
                          : LaunchMode::Vanilla;
    if (mode == LaunchMode::Modded && !st.modAvailable()) {
        settings_.carlnxModded = false;
        settings_.save();
        toast_.show("Loader ASI belum lengkap di sdmc:/switch/CarlNX-ASI/", ToastKind::Warning);
        return;
    }

    std::string target = games_.launchTarget((size_t)g, mode);
    if (!fsx::isFile(target)) {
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
        std::snprintf(buf, sizeof(buf), "%d game custom (.nro) dimuat dari %s",
                      customCnt, customDir.c_str());
        toast_.show(buf, ToastKind::Success, 3.5f);
    } else {
        toast_.show("Taruh file .nro modifikasi Anda di " + customDir, ToastKind::Info, 4.0f);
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
            toast_.show("Sistem Achievement direncanakan untuk roadmap pasca-v0.4.0",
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
        case DetailCmd::RescanByoa:
            games_.validateAll();
            updater_.syncLocalStates(games_);
            detail_.refreshSessions(games_, sysStatus_);
            toast_.show("Folder BYOA & log sesi berhasil dipindai ulang", ToastKind::Success);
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
            toast_.show("Info perangkat & log CarlNX diperbarui", ToastKind::Success, 2.2f);
            break;
        case DeviceCmd::ExportLog: {
            std::string savedPath;
            if (deviceScreen_.exportReport(savedPath)) {
                toast_.show("Laporan diekspor: " + savedPath, ToastKind::Success, 3.6f);
            } else {
                toast_.show("Gagal mengekspor laporan ke kartu SD", ToastKind::Error);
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

        audio_.update(dt);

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
            switch (screen_) {
                case ActiveScreen::Settings:
                    handleSettingsCmd(r, settingsScreen_.handleButtons(
                                             down, nav, r.sdl(), games_, settings_, updater_,
                                             audio_, fullRam_));
                    break;
                case ActiveScreen::Music:
                    handleMusicCmd(r, musicScreen_.handleButtons(down, nav, settings_, audio_));
                    break;
                case ActiveScreen::Gallery:
                    handleGalleryCmd(galleryScreen_.handleButtons(down, nav, r.sdl()));
                    break;
                case ActiveScreen::DeviceCheck:
                    handleDeviceCmd(deviceScreen_.handleButtons(down));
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
                } else if (!wasDrag && !wasSlider) {
                    handleTap(r, touchLastX_, touchLastY_);
                }
            }
        }

        dash_.update(dt, settings_.transitionAnim);
        toast_.update(dt);

        TouchFeedback tf{touchDown_ && !touchDragging_ && !launching_, touchLastX_, touchLastY_};
        DashCtx ctx{games_, settings_, updater_, audio_, sysStatus_, fullRam_, icons_,
                    covers_.data(), heroes_.data(), utilHero_, time_, uiFps_, tf,
                    toast_.active()};

        r.beginFrame();
        switch (screen_) {
            case ActiveScreen::Home:        dash_.draw(r, ctx); break;
            case ActiveScreen::GameDetail:  detail_.draw(r, ctx); break;
            case ActiveScreen::Music:       musicScreen_.draw(r, ctx); break;
            case ActiveScreen::Gallery:     galleryScreen_.draw(r, ctx); break;
            case ActiveScreen::DeviceCheck: deviceScreen_.draw(r, ctx); break;
            case ActiveScreen::Settings:    settingsScreen_.draw(r, ctx); break;
        }
        if (screenFadeIn_ < 0.99f) {
            r.fillRect({0.f, 0.f, (float)Renderer::W, (float)Renderer::H},
                       Color(9, 14, 17, (uint8_t)((1.f - screenFadeIn_) * 185.f)));
        }
        toast_.draw(r, settings_.theme);
        r.trimCache();

        if (launching_) r.endFrameFade(fade_);
        else r.endFrame();
    }

    return nextNro_;
}
