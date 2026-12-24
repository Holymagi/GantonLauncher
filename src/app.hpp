// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/games.hpp"
#include "config/settings.hpp"
#include "net/updater.hpp"
#include "platform/switch_sys.hpp"
#include "ui/dashboard.hpp"
#include "ui/icons.hpp"
#include "ui/modals.hpp"
#include "ui/renderer.hpp"

#include <string>
#include <switch.h>
#include <vector>

class App {
public:
    bool init(Renderer& r, const std::string& selfNroPath);
    // Returns path of target .nro to chainload via envSetNextLoad(), or empty string.
    std::string run(Renderer& r);
    void shutdown();

private:
    void handleDashboardButtons(uint64_t down, uint64_t nav);
    void handleTap(float x, float y);
    void handleModalCmd(ModalCmd cmd);
    void activateFocused();
    void toggleCarlModMode();
    void openUpdaterModal();

    GameRegistry games_;
    Settings settings_;
    Updater updater_;
    sys::Status sysStatus_;
    bool fullRam_ = false;

    IconSet icons_;
    std::vector<SDL_Texture*> covers_;
    Dashboard dash_;
    Modals modals_;

    PadState pad_ = {};
    PadRepeater rep_ = {};

    bool touchDown_ = false;
    float touchStartX_ = 0.f, touchStartY_ = 0.f;
    float touchLastX_ = 0.f, touchLastY_ = 0.f;

    bool running_ = true;
    bool launching_ = false;
    float fade_ = 0.f;
    std::string nextNro_;

    int confirmGame_ = -1;
    float confirmTimer_ = 0.f;
    float sysPollTimer_ = 0.f;
    float time_ = 0.f;
};
