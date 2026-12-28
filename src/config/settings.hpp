// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui/i18n.hpp"
#include "ui/theme.hpp"
#include <string>

struct Settings {
    static constexpr const char* kDefaultManifestUrl =
        "https://raw.githubusercontent.com/Holymagi/GantonLauncher/main/manifest.json";
    static constexpr const char* kDefaultByoaDir  = "sdmc:/switch/CarlNX";
    static constexpr const char* kDefaultAsiDir   = "sdmc:/switch/CarlNX-ASI";
    static constexpr const char* kDefaultTrackDir = "sdmc:/switch/CarlNX/user/User Tracks";

    // Core & Umum
    i18n::Lang lang = i18n::Lang::ID;
    bool carlnxModded = false;
    bool autoLaunchLast = false;
    bool showClockBattery = true;
    bool hdRumble = true;
    bool confirmExit = true;
    std::string lastGameId = "carlnx";

    // Tampilan & Tema
    ThemeId theme = kDefaultTheme;
    bool glassEffects = true;
    int  ambientGlowPct = 60;     // 0 = Mati, 35 = Rendah, 60 = Sedang, 100 = Tinggi
    bool transitionAnim = true;
    int  textScalePct = 100;      // 95 / 100 / 110
    bool saltyOverlay = true;

    // Audio & Musik
    bool bgmEnabled = true;
    int  bgmVolume = 70;          // 0..100
    int  playerVolume = 85;       // 0..100
    int  uiSfxVolume = 80;        // 0..100
    std::string userTracksDir = kDefaultTrackDir;
    std::string lastBgmTrack;     // relative to the launcher's music/ folder
    bool autoAlbumArt = true;     // look up missing covers on MusicBrainz / Cover Art Archive

    // Penyimpanan, BYOA & OTA
    std::string byoaDir = kDefaultByoaDir;
    std::string asiDir  = kDefaultAsiDir;
    bool autoBackupSave = true;
    bool autoCheckOta = true;
    bool releaseChannelBeta = true;
    std::string manifestUrl = kDefaultManifestUrl;

    static constexpr const char* kDir  = "sdmc:/switch/GantonLauncher";
    static constexpr const char* kPath = "sdmc:/switch/GantonLauncher/launcher.ini";

    void load();
    bool save() const;   // atomic (.tmp -> remove -> rename)
    void resetDefaults();
};
