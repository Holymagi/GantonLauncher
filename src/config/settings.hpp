// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui/i18n.hpp"
#include <string>

struct Settings {
    static constexpr const char* kDefaultManifestUrl =
        "https://raw.githubusercontent.com/Holymagi/GantonLauncher/main/manifest.json";

    i18n::Lang lang = i18n::Lang::ID;
    bool carlnxModded = false;
    std::string manifestUrl = kDefaultManifestUrl;

    static constexpr const char* kDir  = "sdmc:/switch/GantonLauncher";
    static constexpr const char* kPath = "sdmc:/switch/GantonLauncher/launcher.ini";

    void load();
    bool save() const;   // atomic (.tmp -> remove -> rename)
};
