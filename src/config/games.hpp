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
    std::string moddedNro;     // empty = no mod mode
    std::string symbolsFile;   // required for mod mode
    std::string logFile;       // optional log viewer source
    std::string channel;       // e.g. "BETA"
    std::vector<std::string> requiredDirs;
    bool requiresFullRam = true;
    bool futureSlot = false;   // reserved slot ("Coming Soon" if not installed)
    int coverStyle = 0;        // procedural cover art style
};

struct DirCheck {
    std::string name;
    bool ok = false;
    int files = -1;            // file count where relevant, -1 = n/a
    bool informational = false;
};

struct GameState {
    GameStatus status = GameStatus::NroMissing;
    std::string version;       // NACP display_version of the vanilla .nro
    bool vanillaPresent = false;
    bool moddedPresent = false;
    bool symbolsPresent = false;
    std::vector<DirCheck> dirs;
    std::vector<std::string> missing;

    bool modAvailable() const { return moddedPresent && symbolsPresent; }
};

class GameRegistry {
public:
    void loadDefaults();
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
