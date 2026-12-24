// SPDX-License-Identifier: GPL-3.0-or-later
#include "config/games.hpp"

#include "platform/nro_meta.hpp"
#include "util/fs.hpp"

// Phase 1: compiled-in registry mirroring manifest.example.json.
// (Remote / local JSON manifest arrives with the Phase 2 updater.)
void GameRegistry::loadDefaults() {
    defs_.clear();

    GameDef carl;
    carl.id           = "carlnx";
    carl.title        = "CarlNX";
    carl.subtitle     = "GTA: SA PC v1.0";
    carl.installDir   = "sdmc:/switch/CarlNX";
    carl.vanillaNro   = "sdmc:/switch/CarlNX/gta_sa.nro";
    carl.moddedNro    = "sdmc:/switch/CarlNX/CarlNX-ASI.nro";
    carl.symbolsFile  = "sdmc:/switch/CarlNX/gta_sa.elf.symbols.txt";
    carl.logFile      = "sdmc:/switch/CarlNX/user/carlnx.log";
    carl.channel      = "BETA";
    carl.requiredDirs = {"anim", "audio", "data", "models", "text"};
    carl.coverStyle   = 0;
    defs_.push_back(carl);

    GameDef s3dx;
    s3dx.id          = "super3dxplus_nx";
    s3dx.title       = "Super3DX+NX";
    s3dx.subtitle    = "WMMT 3DX+";
    s3dx.installDir  = "sdmc:/switch/Super3DXPlus-NX";
    s3dx.vanillaNro  = "sdmc:/switch/Super3DXPlus-NX/Super3DXPlus-NX.nro";
    s3dx.channel     = "STABLE";
    s3dx.coverStyle  = 1;
    defs_.push_back(s3dx);

    GameDef reborn;
    reborn.id         = "reborn3dxplus";
    reborn.title      = "reborn3DX+";
    reborn.subtitle   = "Coming Soon";
    reborn.installDir = "sdmc:/switch/reborn3DXPlus";
    reborn.vanillaNro = "sdmc:/switch/reborn3DXPlus/reborn3DXPlus.nro";
    reborn.futureSlot = true;
    reborn.coverStyle = 2;
    defs_.push_back(reborn);

    states_.assign(defs_.size(), GameState());
}

int GameRegistry::indexOf(const std::string& id) const {
    for (size_t i = 0; i < defs_.size(); ++i)
        if (defs_[i].id == id) return (int)i;
    return -1;
}

void GameRegistry::validateAll() {
    for (size_t i = 0; i < defs_.size(); ++i) validate(i);
}

void GameRegistry::validate(size_t i) {
    const GameDef& d = defs_[i];
    GameState st;

    st.vanillaPresent = fsx::isFile(d.vanillaNro);
    st.moddedPresent  = !d.moddedNro.empty() && fsx::isFile(d.moddedNro);
    st.symbolsPresent = !d.symbolsFile.empty() && fsx::isFile(d.symbolsFile);

    if (st.vanillaPresent) st.version = nro::readDisplayVersion(d.vanillaNro);

    for (const std::string& dir : d.requiredDirs) {
        DirCheck c;
        c.name = dir + "/";
        std::string full = d.installDir + "/" + dir;
        c.ok = fsx::isDir(full);
        if (!c.ok) st.missing.push_back(c.name);
        st.dirs.push_back(c);

        if (dir == "audio") {
            // Informational: number of radio / cutscene streams present.
            DirCheck s;
            s.name = "audio/streams/";
            s.files = fsx::countFiles(full + "/streams");
            s.ok = s.files > 0;
            s.informational = true;
            st.dirs.push_back(s);
        }
    }

    if (!st.vanillaPresent) {
        st.status = d.futureSlot ? GameStatus::ComingSoon : GameStatus::NroMissing;
    } else if (!st.missing.empty()) {
        st.status = GameStatus::AssetsMissing;
    } else {
        st.status = GameStatus::Ready;
    }

    states_[i] = st;
}

std::string GameRegistry::launchTarget(size_t i, LaunchMode mode) const {
    const GameDef& d = defs_[i];
    if (mode == LaunchMode::Modded && !d.moddedNro.empty()) return d.moddedNro;
    return d.vanillaNro;
}
