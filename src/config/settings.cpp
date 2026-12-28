// SPDX-License-Identifier: GPL-3.0-or-later
#include "config/settings.hpp"

#include "util/fs.hpp"

#include <algorithm>
#include <cstdlib>

namespace {

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

int parseIntClamp(const std::string& s, int def, int lo, int hi) {
    if (s.empty()) return def;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str()) return def;
    return (int)std::max((long)lo, std::min((long)hi, v));
}

bool parseBool(const std::string& s, bool def) {
    if (s.empty()) return def;
    if (s == "1" || s == "true" || s == "on" || s == "yes") return true;
    if (s == "0" || s == "false" || s == "off" || s == "no") return false;
    return def;
}

} // namespace

void Settings::resetDefaults() {
    *this = Settings{};
}

void Settings::load() {
    std::string text;
    if (!fsx::readAll(kPath, text)) return;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        if (key == "lang") lang = (val == "en") ? i18n::Lang::EN : i18n::Lang::ID;
        else if (key == "carlnx_mode") carlnxModded = (val == "asi");
        else if (key == "auto_launch_last") autoLaunchLast = parseBool(val, false);
        else if (key == "show_clock_battery") showClockBattery = parseBool(val, true);
        else if (key == "hd_rumble") hdRumble = parseBool(val, true);
        else if (key == "confirm_exit") confirmExit = parseBool(val, true);
        else if (key == "last_game_id" && !val.empty()) lastGameId = val;
        else if (key == "theme") theme = themeFromKey(val);
        else if (key == "glass_effects") glassEffects = parseBool(val, true);
        else if (key == "ambient_glow_pct") ambientGlowPct = parseIntClamp(val, 60, 0, 100);
        else if (key == "transition_anim") transitionAnim = parseBool(val, true);
        else if (key == "text_scale_pct") textScalePct = parseIntClamp(val, 100, 90, 120);
        else if (key == "salty_overlay") saltyOverlay = parseBool(val, true);
        else if (key == "bgm_enabled") bgmEnabled = parseBool(val, true);
        else if (key == "bgm_volume") bgmVolume = parseIntClamp(val, 70, 0, 100);
        else if (key == "player_volume") playerVolume = parseIntClamp(val, 85, 0, 100);
        else if (key == "ui_sfx_volume") uiSfxVolume = parseIntClamp(val, 80, 0, 100);
        else if (key == "user_tracks_dir" && !val.empty()) userTracksDir = val;
        else if (key == "last_bgm_track") lastBgmTrack = val;
        else if (key == "auto_album_art") autoAlbumArt = parseBool(val, true);
        else if (key == "byoa_dir" && !val.empty()) byoaDir = val;
        else if (key == "asi_dir" && !val.empty()) asiDir = val;
        else if (key == "auto_backup_save") autoBackupSave = parseBool(val, true);
        else if (key == "auto_check_ota") autoCheckOta = parseBool(val, true);
        else if (key == "release_channel") releaseChannelBeta = (val != "stable");
        else if (key == "manifest_url" && !val.empty()) manifestUrl = val;
    }
}

bool Settings::save() const {
    if (!fsx::mkdirs(kDir)) return false;
    std::string out;
    out += "# GantonLauncher v" GL_VERSION_STR " settings (auto-generated)\n";
    out += "[launcher]\n";
    out += std::string("lang=") + (lang == i18n::Lang::EN ? "en" : "id") + "\n";
    out += std::string("carlnx_mode=") + (carlnxModded ? "asi" : "vanilla") + "\n";
    out += std::string("auto_launch_last=") + (autoLaunchLast ? "1" : "0") + "\n";
    out += std::string("show_clock_battery=") + (showClockBattery ? "1" : "0") + "\n";
    out += std::string("hd_rumble=") + (hdRumble ? "1" : "0") + "\n";
    out += std::string("confirm_exit=") + (confirmExit ? "1" : "0") + "\n";
    out += "last_game_id=" + (lastGameId.empty() ? std::string("carlnx") : lastGameId) + "\n";
    out += std::string("theme=") + themeKey(theme) + "\n";
    out += std::string("glass_effects=") + (glassEffects ? "1" : "0") + "\n";
    out += "ambient_glow_pct=" + std::to_string(std::max(0, std::min(100, ambientGlowPct))) + "\n";
    out += std::string("transition_anim=") + (transitionAnim ? "1" : "0") + "\n";
    out += "text_scale_pct=" + std::to_string(std::max(90, std::min(120, textScalePct))) + "\n";
    out += std::string("salty_overlay=") + (saltyOverlay ? "1" : "0") + "\n";
    out += std::string("bgm_enabled=") + (bgmEnabled ? "1" : "0") + "\n";
    out += "bgm_volume=" + std::to_string(std::max(0, std::min(100, bgmVolume))) + "\n";
    out += "player_volume=" + std::to_string(std::max(0, std::min(100, playerVolume))) + "\n";
    out += "ui_sfx_volume=" + std::to_string(std::max(0, std::min(100, uiSfxVolume))) + "\n";
    out += "user_tracks_dir=" + (userTracksDir.empty() ? std::string(kDefaultTrackDir) : userTracksDir) + "\n";
    out += "last_bgm_track=" + lastBgmTrack + "\n";
    out += std::string("auto_album_art=") + (autoAlbumArt ? "1" : "0") + "\n";
    out += "byoa_dir=" + (byoaDir.empty() ? std::string(kDefaultByoaDir) : byoaDir) + "\n";
    out += "asi_dir=" + (asiDir.empty() ? std::string(kDefaultAsiDir) : asiDir) + "\n";
    out += std::string("auto_backup_save=") + (autoBackupSave ? "1" : "0") + "\n";
    out += std::string("auto_check_ota=") + (autoCheckOta ? "1" : "0") + "\n";
    out += std::string("release_channel=") + (releaseChannelBeta ? "beta" : "stable") + "\n";
    out += std::string("manifest_url=") +
           (manifestUrl.empty() ? kDefaultManifestUrl : manifestUrl) + "\n";
    return fsx::atomicWrite(kPath, out);
}
