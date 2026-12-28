// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>

enum class GameStatus { Ready, AssetsMissing, NroMissing, ComingSoon };
enum class LaunchMode { Vanilla, Modded };

struct GameDef {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string installDir;
    std::string vanillaNro;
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
    std::string resolvedModdedNro;
    std::string lastPlayedLabel;  // e.g. "25 Des" or "Belum Pernah"
    std::string playtimeLabel;    // e.g. "22m Dimainkan" / "Belum Dimainkan"
    std::string playtimeShort;    // e.g. "22m" / "--"
    std::vector<DirCheck> dirs;
    std::vector<std::string> missing;

    bool modAvailable() const { return moddedPresent && symbolsPresent; }
};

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

    // Effective .nro to launch for slot i given a mode (mode ignored for non-mod games).
    std::string launchTarget(size_t i, LaunchMode mode) const;
    bool hasModMode(size_t i) const { return !defs_[i].moddedNro.empty(); }

private:
    std::vector<GameDef> defs_;
    std::vector<GameState> states_;
};
