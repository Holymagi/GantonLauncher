// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

enum class GameStatus { Ready, AssetsMissing, NroMissing, ComingSoon };
enum class LaunchMode { Vanilla, Modded };

struct GameDef {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string installDir;
    std::string artQuery;         // game name to look up on SteamGridDB, empty = use the title
    std::string vanillaNro;       // empty = path not known yet (only valid for futureSlot)
    std::string altNro;           // optional second location, used only when vanillaNro is absent
    std::string moddedNro;        // primary v0.4.0 ASI loader path (e.g. sdmc:/switch/CarlNX-ASI/CarlNX-ASI.nro)
    std::string legacyModdedNro;  // fallback v0.3.0 ASI loader path (e.g. sdmc:/switch/CarlNX/CarlNX-ASI.nro)
    std::string asiDir;           // primary ASI directory (sdmc:/switch/CarlNX-ASI)
    std::string symbolsFile;      // required for mod mode
    std::string altSymbolsFile;   // optional symbols file inside CarlNX-ASI/
    std::string logFile;          // optional log viewer source
    std::string prevLogFile;      // optional previous session log
    std::string channel;          // e.g. "BETA"
    std::vector<std::string> requiredDirs;
    bool requiresFullRam = true;
    bool futureSlot = false;      // reserved slot ("Coming Soon" if not installed)
    bool customSlot = false;      // user-added custom NRO slot
    bool otaManaged = true;       // false = user installs the .nro manually (never offered via OTA)
    int coverStyle = 0;           // procedural cover & hero art style
};

struct DirCheck {
    std::string name;
    bool ok = false;
    int files = -1;               // file count where relevant, -1 = n/a
    bool informational = false;
};

struct GameState {
    GameStatus status = GameStatus::NroMissing;
    std::string version;          // NACP display_version of the vanilla .nro
    bool vanillaPresent = false;
    bool moddedPresent = false;
    bool symbolsPresent = false;
    bool asiDirPresent = false;
    std::string resolvedNro;      // the main .nro found on SD (vanillaNro or altNro), empty if none
    std::string resolvedModdedNro;
    bool tracksSessions = false;  // the game writes a session log we can read
    bool hasSessions = false;     // at least one session log exists
    time_t lastPlayed = 0;        // 0 = never, or unknown if hasSessions
    int playSeconds = 0;          // summed from the available session logs
    std::vector<DirCheck> dirs;
    std::vector<std::string> missing;

    bool modAvailable() const { return moddedPresent && symbolsPresent; }
};

// Display strings are derived on demand (never cached) so they follow the active UI language.
std::string displaySubtitle(const GameDef& d);
std::string lastPlayedLabel(const GameState& s);  // "25 Des" / "25 Dec", "Belum Pernah" / "Never"
std::string playtimeLabel(const GameState& s);    // "22 Menit Dimainkan" / "22 min played"
std::string playtimeShort(const GameState& s);    // "22 Menit" / "22 min", "--" when unknown
std::string fileNameOf(const std::string& path);  // last path component, "" for an empty path

class GameRegistry {
public:
    void loadDefaults();
    void scanCustomGames();
    void validateAll();
    void validate(size_t i);

    size_t count() const { return defs_.size(); }
    const GameDef& def(size_t i) const { return defs_[i]; }
    const GameState& state(size_t i) const { return states_[i]; }
    int indexOf(const std::string& id) const;

    // Main .nro / its folder as found on SD; the primary location while nothing is installed.
    const std::string& mainNro(size_t i) const;
    std::string activeDir(size_t i) const;

    // Effective .nro to launch for slot i given a mode (mode ignored for non-mod games).
    std::string launchTarget(size_t i, LaunchMode mode) const;
    bool hasModMode(size_t i) const { return !defs_[i].moddedNro.empty(); }

private:
    std::vector<GameDef> defs_;
    std::vector<GameState> states_;
};
