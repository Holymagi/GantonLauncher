// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.hpp"

#include "ui/i18n.hpp"
#include "util/fs.hpp"

#include <algorithm>
#include <cmath>

using i18n::S;
using i18n::tr;

bool App::init(Renderer& r, const std::string& selfNroPath) {
    settings_.load();
    i18n::setLang(settings_.lang);

    games_.loadDefaults();
    games_.validateAll();

    // Prevent stale ASI mode when ASI binary or symbols are no longer present.
    int carl = games_.indexOf("carlnx");
    if (settings_.carlnxModded && (carl < 0 || !games_.state((size_t)carl).modAvailable())) {
        settings_.carlnxModded = false;
    }

    fullRam_ = sys::isFullRam();
    sys::poll(sysStatus_);

    updater_.init(selfNroPath);
    if (sysStatus_.wifiConnected) {
        // Silent non-blocking check so update badges light up automatically when online.
        updater_.startCheck(settings_.manifestUrl, games_);
    }

    icons_.build(r.sdl(), 128);

    covers_.assign(games_.count(), nullptr);
    const std::string coverDir = std::string(Settings::kDir) + "/covers/";
    for (size_t i = 0; i < games_.count(); ++i) {
        const GameDef& d = games_.def(i);
        SDL_Texture* tex = art::loadUserCover(r.sdl(), coverDir + d.id + ".png", 256);
        if (!tex) tex = art::loadUserCover(r.sdl(), coverDir + d.id + ".jpg", 256);
        if (!tex) tex = art::buildCover(r.sdl(), d.coverStyle, 256);
        covers_[i] = tex;
    }

    dash_.build(games_);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad_);
    padRepeaterInitialize(&rep_, 18, 5);
    hidInitializeTouchScreen();

    return true;
}

void App::shutdown() {
    updater_.shutdown();
    for (SDL_Texture* t : covers_) {
        if (t) SDL_DestroyTexture(t);
    }
    covers_.clear();
    icons_.free();
}

void App::openUpdaterModal() {
    modals_.openUpdate(updater_, games_, settings_);
}

void App::handleModalCmd(ModalCmd cmd) {
    if (cmd == ModalCmd::ExitHbmenu) {
        running_ = false;
    } else if (cmd == ModalCmd::RestartSelf) {
        if (!sys::canChainload()) {
            modals_.showToast(tr(S::NoHbloader), ToastKind::Warning);
            return;
        }
        if (!fsx::isFile(updater_.selfNroPath())) {
            modals_.showToast(std::string(tr(S::NroNotFound)) + updater_.selfNroPath(),
                              ToastKind::Error);
            return;
        }
        modals_.close();
        modals_.showToast(std::string(tr(S::Launching)) + "GantonLauncher...", ToastKind::Success,
                          2.0f);
        nextNro_ = updater_.selfNroPath();
        launching_ = true;
        fade_ = 0.f;
    }
}

void App::toggleCarlModMode() {
    int carl = games_.indexOf("carlnx");
    if (carl < 0) {
        modals_.showToast(tr(S::ModOnlyCarl), ToastKind::Warning);
        return;
    }
    if (!settings_.carlnxModded) {
        if (!games_.state((size_t)carl).modAvailable()) {
            modals_.showToast(tr(S::ModUnavailable), ToastKind::Warning);
            return;
        }
        settings_.carlnxModded = true;
        modals_.showToast(std::string(tr(S::ModeNow)) + tr(S::Modded), ToastKind::Success);
    } else {
        settings_.carlnxModded = false;
        modals_.showToast(std::string(tr(S::ModeNow)) + tr(S::Vanilla), ToastKind::Info);
    }
    if (!settings_.save()) modals_.showToast(tr(S::SaveFailed), ToastKind::Error);
}

void App::activateFocused() {
    if (dash_.tileCount() == 0) return;
    const Tile& t = dash_.tile(dash_.focus());

    switch (t.kind) {
        case TileKind::Game: {
            int g = t.game;
            const GameDef& def = games_.def((size_t)g);
            const GameState& st = games_.state((size_t)g);

            if (st.status == GameStatus::ComingSoon) {
                modals_.showToast(tr(S::HintSoon), ToastKind::Info);
                return;
            }

            LaunchMode mode = (games_.hasModMode((size_t)g) && settings_.carlnxModded)
                                  ? LaunchMode::Modded
                                  : LaunchMode::Vanilla;
            if (mode == LaunchMode::Modded && !st.modAvailable()) {
                settings_.carlnxModded = false;
                settings_.save();
                modals_.showToast(tr(S::ModUnavailable), ToastKind::Warning);
                return;
            }

            std::string target = games_.launchTarget((size_t)g, mode);
            if (!fsx::isFile(target)) {
                modals_.showToast(std::string(tr(S::NroNotFound)) + target, ToastKind::Error);
                return;
            }
            if (def.requiresFullRam && !fullRam_) {
                modals_.showToast(tr(S::AppletBlocked), ToastKind::Error, 4.0f);
                return;
            }
            if (!sys::canChainload()) {
                modals_.showToast(tr(S::NoHbloader), ToastKind::Error);
                return;
            }
            if (st.status == GameStatus::AssetsMissing &&
                !(confirmGame_ == g && confirmTimer_ > 0.f)) {
                confirmGame_ = g;
                confirmTimer_ = 5.0f;
                modals_.showToast(tr(S::AssetsConfirm), ToastKind::Warning, 4.5f);
                return;
            }

            modals_.showToast(std::string(tr(S::Launching)) + def.title + "...", ToastKind::Success,
                              2.0f);
            nextNro_ = target;
            launching_ = true;
            fade_ = 0.f;
            break;
        }
        case TileKind::Update:
            openUpdaterModal();
            break;
        case TileKind::ModMode:
            toggleCarlModMode();
            break;
        case TileKind::Settings:
            modals_.openSettings();
            break;
        case TileKind::DataLog:
            modals_.openDataLog(games_, dash_.activeGame());
            break;
        case TileKind::Achievement:
            modals_.showToast(tr(S::AchSoon), ToastKind::Info);
            break;
    }
}

void App::handleDashboardButtons(uint64_t down, uint64_t nav) {
    if (nav & HidNpadButton_AnyLeft) {
        dash_.move(-1);
        confirmTimer_ = 0.f;
    } else if (nav & HidNpadButton_AnyRight) {
        dash_.move(1);
        confirmTimer_ = 0.f;
    }

    if (down & HidNpadButton_L) {
        int fa = dash_.firstActionTile();
        dash_.setFocus(dash_.focus() > fa ? fa : 0);
        confirmTimer_ = 0.f;
    } else if (down & HidNpadButton_R) {
        int fa = dash_.firstActionTile();
        dash_.setFocus(dash_.focus() < fa ? fa : dash_.tileCount() - 1);
        confirmTimer_ = 0.f;
    }

    if (down & HidNpadButton_A) activateFocused();
    else if (down & HidNpadButton_X) openUpdaterModal();
    else if (down & HidNpadButton_Y) toggleCarlModMode();
    else if (down & HidNpadButton_Plus) modals_.openSettings();
    else if (down & HidNpadButton_Minus) running_ = false;
}

void App::handleTap(float x, float y) {
    if (modals_.active() != ModalKind::None) {
        handleModalCmd(modals_.handleTap(x, y, games_, settings_, updater_));
        return;
    }

    Action a = dash_.hitPrompt(x, y);
    switch (a) {
        case Action::Activate:     activateFocused(); return;
        case Action::CheckUpdate:  openUpdaterModal(); return;
        case Action::ToggleMode:   toggleCarlModMode(); return;
        case Action::OpenSettings: modals_.openSettings(); return;
        case Action::Exit:         running_ = false; return;
        default: break;
    }

    int ti = dash_.hitTile(x, y);
    if (ti >= 0) {
        if (ti == dash_.focus()) {
            activateFocused();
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
            if (ev.type == SDL_QUIT) running_ = false;
        }

        uint64_t now = SDL_GetPerformanceCounter();
        float dt = (float)((now - prev) / freq);
        prev = now;
        dt = std::max(0.001f, std::min(dt, 0.1f));
        time_ += dt;

        // Revalidate SD state on the main thread after an asynchronous update commits.
        if (updater_.consumeRevalidate()) {
            games_.validateAll();
            int carl = games_.indexOf("carlnx");
            if (settings_.carlnxModded && (carl < 0 || !games_.state((size_t)carl).modAvailable())) {
                settings_.carlnxModded = false;
                settings_.save();
            }
            updater_.syncLocalStates(games_);

            UpdateProgress prog;
            std::vector<UpdateItem> items;
            updater_.snapshot(prog, items);
            if (updater_.selfUpdated() && prog.activeItem == 0) {
                modals_.showToast(tr(S::UpdSelfDone), ToastKind::Success, 4.5f);
            } else if (!prog.detail.empty()) {
                modals_.showToast(std::string(tr(S::UpdDone)) + prog.detail, ToastKind::Success,
                                  4.0f);
            }
        }

        sysPollTimer_ += dt;
        if (sysPollTimer_ >= 1.0f) {
            sysPollTimer_ = 0.f;
            sys::poll(sysStatus_);
        }
        if (confirmTimer_ > 0.f) {
            confirmTimer_ = std::max(0.f, confirmTimer_ - dt);
        }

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
            if (modals_.active() != ModalKind::None) {
                handleModalCmd(modals_.handleButtons(down, nav, games_, settings_, updater_));
            } else {
                handleDashboardButtons(down, nav);
            }

            // Handheld touchscreen tap detection (press + release within 28 px).
            HidTouchScreenState ts = {};
            if (hidGetTouchScreenStates(&ts, 1) > 0 && ts.count > 0) {
                float tx = (float)ts.touches[0].x;
                float ty = (float)ts.touches[0].y;
                if (!touchDown_) {
                    touchDown_ = true;
                    touchStartX_ = tx;
                    touchStartY_ = ty;
                }
                touchLastX_ = tx;
                touchLastY_ = ty;
            } else if (touchDown_) {
                touchDown_ = false;
                float dx = touchLastX_ - touchStartX_;
                float dy = touchLastY_ - touchStartY_;
                if (dx * dx + dy * dy <= 28.f * 28.f) {
                    handleTap(touchLastX_, touchLastY_);
                }
            }
        }

        dash_.update(dt);
        modals_.update(dt);

        DashCtx ctx{games_, settings_, updater_, sysStatus_, fullRam_, icons_, covers_.data(),
                    time_};
        r.beginFrame();
        dash_.draw(r, ctx);
        modals_.draw(r, ctx);
        r.trimCache();
        if (launching_) r.endFrameFade(fade_);
        else r.endFrame();
    }

    return nextNro_;
}
