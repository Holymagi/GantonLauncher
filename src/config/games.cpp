// SPDX-License-Identifier: GPL-3.0-or-later
#include "config/games.hpp"

#include "platform/nro_meta.hpp"
#include "ui/i18n.hpp"
#include "util/fs.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

using i18n::L;

namespace {

int parseLastLogUptimeSec(const std::string& logPath) {
    if (logPath.empty() || !fsx::isFile(logPath)) return -1;
    std::vector<std::string> tail = fsx::tailLines(logPath, 4096, 28);
    int best = -1;
    for (const std::string& line : tail) {
        if (line.size() >= 11 && line[0] == '[' && std::isdigit((unsigned char)line[1])) {
            size_t colon = line.find(':', 1);
            size_t dot = (colon != std::string::npos) ? line.find('.', colon + 1) : std::string::npos;
            size_t close = (dot != std::string::npos) ? line.find(']', dot + 1) : std::string::npos;
            if (colon != std::string::npos && dot != std::string::npos &&
                close != std::string::npos && close <= 14) {
                long mins = std::strtol(line.c_str() + 1, nullptr, 10);
                long secs = std::strtol(line.c_str() + colon + 1, nullptr, 10);
                if (mins >= 0 && secs >= 0 && secs < 60) {
                    int tot = (int)(mins * 60 + secs);
                    if (tot > best) best = tot;
                }
            }
        }
    }
    return best;
}

} // namespace

std::string displaySubtitle(const GameDef& d) {
    return d.customSlot ? std::string(L("Game Custom (.nro)", "Custom Game (.nro)")) : d.subtitle;
}

std::string lastPlayedLabel(const GameState& s) {
    if (!s.tracksSessions) return "--";
    struct tm* lt = s.lastPlayed > 0 ? localtime(&s.lastPlayed) : nullptr;
    if (!lt) return s.hasSessions ? L("Tidak Diketahui", "Unknown") : L("Belum Pernah", "Never");
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d %s", lt->tm_mday, i18n::monthShort(lt->tm_mon));
    return buf;
}

std::string playtimeShort(const GameState& s) {
    if (s.playSeconds <= 0) return "--";
    char buf[32];
    if (s.playSeconds >= 3600) {
        const int tenths = (int)((double)s.playSeconds / 360.0 + 0.5);
        std::snprintf(buf, sizeof(buf), L("%d,%d Jam", "%d.%d hr"), tenths / 10, tenths % 10);
    } else {
        std::snprintf(buf, sizeof(buf), L("%d Menit", "%d min"),
                      std::max(1, (s.playSeconds + 30) / 60));
    }
    return buf;
}

std::string playtimeLabel(const GameState& s) {
    if (!s.tracksSessions) return L("Waktu main tidak dicatat", "Playtime not tracked");
    if (s.playSeconds <= 0) return L("Belum Dimainkan", "Not played yet");
    return playtimeShort(s) + L(" Dimainkan", " played");
}

std::string fileNameOf(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

void GameRegistry::loadDefaults() {
    defs_.clear();

    GameDef carl;
    carl.id              = "carlnx";
    carl.title           = "CarlNX";
    carl.subtitle        = "GTA: SA PC v1.0";
    carl.artQuery        = "Grand Theft Auto: San Andreas";
    carl.installDir      = "sdmc:/switch/CarlNX";
    carl.vanillaNro      = "sdmc:/switch/CarlNX/gta_sa.nro";
    // v0.4.0 primary ASI path + seamless v0.3.0 fallback
    carl.asiDir          = "sdmc:/switch/CarlNX-ASI";
    carl.moddedNro       = "sdmc:/switch/CarlNX-ASI/CarlNX-ASI.nro";
    carl.legacyModdedNro = "sdmc:/switch/CarlNX/CarlNX-ASI.nro";
    carl.symbolsFile     = "sdmc:/switch/CarlNX/gta_sa.elf.symbols.txt";
    carl.altSymbolsFile  = "sdmc:/switch/CarlNX-ASI/gta_sa.elf.symbols.txt";
    carl.logFile         = "sdmc:/switch/CarlNX/user/carlnx.log";
    carl.prevLogFile     = "sdmc:/switch/CarlNX/user/carlnx.prev.log";
    carl.channel         = "BETA";
    carl.requiredDirs    = {"anim", "audio", "data", "models", "text"};
    carl.coverStyle      = 0;
    defs_.push_back(carl);

    // Trilogy lineup: classic PC-based Switch ports only (no mobile / Definitive Edition builds).
    GameDef vice;
    vice.id          = "revc";
    vice.title       = "GTA: Vice City";
    vice.subtitle    = "reVC";
    vice.artQuery    = "Grand Theft Auto: Vice City";
    vice.installDir  = "sdmc:/switch/reVC";
    vice.vanillaNro  = "sdmc:/switch/reVC/reVC.nro";
    vice.otaManaged  = false;
    vice.coverStyle  = 1;
    defs_.push_back(vice);

    GameDef gta3;
    gta3.id          = "gta3";
    gta3.title       = "GTA III";
    gta3.subtitle    = "re3";
    gta3.artQuery    = "Grand Theft Auto III";
    gta3.installDir  = "sdmc:/switch/gta3-nx";
    gta3.vanillaNro  = "sdmc:/switch/gta3-nx/gta3-nx.nro";
    gta3.altNro      = "sdmc:/switch/re3/re3.nro";   // classic re3-nx location
    gta3.otaManaged  = false;
    gta3.coverStyle  = 2;
    defs_.push_back(gta3);

    GameDef s3dx;
    s3dx.id          = "super3dxplus_nx";
    s3dx.title       = "Super3DX+NX";
    s3dx.subtitle    = "WMMT 3DX+";
    s3dx.artQuery    = "Wangan Midnight Maximum Tune 3DX+";
    s3dx.installDir  = "sdmc:/switch/Super3DXPlus-NX";
    s3dx.vanillaNro  = "sdmc:/switch/Super3DXPlus-NX/Super3DXPlus-NX.nro";
    s3dx.channel     = "STABLE";
    s3dx.coverStyle  = 1;
    defs_.push_back(s3dx);

    GameDef reborn;
    reborn.id         = "reborn3dxplus";
    reborn.title      = "reborn3DX+";
    reborn.subtitle   = "Project Ganton";
    reborn.artQuery   = "Wangan Midnight Maximum Tune 3DX+";
    reborn.installDir = "sdmc:/switch/reborn3DXPlus";
    reborn.vanillaNro = "sdmc:/switch/reborn3DXPlus/reborn3DXPlus.nro";
    reborn.futureSlot = true;
    reborn.coverStyle = 2;
    defs_.push_back(reborn);

    scanCustomGames();
    states_.assign(defs_.size(), GameState());
}

void GameRegistry::scanCustomGames() {
    // Keep only built-in non-custom entries before rescanning optional custom NROs
    while (!defs_.empty() && defs_.back().customSlot) {
        defs_.pop_back();
    }

    const std::string customDir = "sdmc:/switch/GantonLauncher/custom";
    DIR* d = opendir(customDir.c_str());
    if (!d) return;

    int added = 0;
    while (struct dirent* e = readdir(d)) {
        if (added >= 6) break;
        if (e->d_name[0] == '.') continue;
        std::string fname = e->d_name;
        if (fname.size() <= 4 || fname.substr(fname.size() - 4) != ".nro") continue;
        std::string full = customDir + "/" + fname;
        if (!fsx::isFile(full)) continue;

        std::string stem = fname.substr(0, fname.size() - 4);
        GameDef cg;
        cg.id              = "custom_" + stem;
        cg.title           = stem;
        cg.installDir      = customDir;
        cg.vanillaNro      = full;
        cg.requiresFullRam = false;
        cg.customSlot      = true;
        cg.otaManaged      = false;
        cg.coverStyle      = 3;
        defs_.push_back(cg);
        ++added;
    }
    closedir(d);
    states_.resize(defs_.size());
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

    if (!d.vanillaNro.empty() && fsx::isFile(d.vanillaNro)) {
        st.resolvedNro = d.vanillaNro;
    } else if (!d.altNro.empty() && fsx::isFile(d.altNro)) {
        st.resolvedNro = d.altNro;
    }
    st.vanillaPresent = !st.resolvedNro.empty();
    st.asiDirPresent  = !d.asiDir.empty() && fsx::isDir(d.asiDir);

    // Primary v0.4.0 path (`sdmc:/switch/CarlNX-ASI/CarlNX-ASI.nro`) with v0.3.0 fallback
    if (!d.moddedNro.empty() && fsx::isFile(d.moddedNro)) {
        st.moddedPresent = true;
        st.resolvedModdedNro = d.moddedNro;
    } else if (!d.legacyModdedNro.empty() && fsx::isFile(d.legacyModdedNro)) {
        st.moddedPresent = true;
        st.resolvedModdedNro = d.legacyModdedNro;
    }

    st.symbolsPresent = (!d.symbolsFile.empty() && fsx::isFile(d.symbolsFile)) ||
                        (!d.altSymbolsFile.empty() && fsx::isFile(d.altSymbolsFile));

    if (st.vanillaPresent) st.version = nro::readDisplayVersion(st.resolvedNro);

    for (const std::string& dir : d.requiredDirs) {
        DirCheck c;
        c.name = dir + "/";
        std::string full = d.installDir + "/" + dir;
        c.ok = fsx::isDir(full);
        if (!c.ok) st.missing.push_back(c.name);
        st.dirs.push_back(c);

        if (dir == "audio") {
            DirCheck s;
            s.name = "audio/streams/";
            s.files = fsx::countFiles(full + "/streams");
            s.ok = s.files > 0;
            s.informational = true;
            st.dirs.push_back(s);
        }
    }

    // Last played date & session playtime summary (strictly read-only from session logs)
    st.tracksSessions = !d.logFile.empty();
    const std::string* newest = nullptr;
    for (const std::string* log : {&d.logFile, &d.prevLogFile}) {
        if (!newest && !log->empty() && fsx::isFile(*log)) newest = log;
    }
    st.hasSessions = newest != nullptr;
    if (newest) st.lastPlayed = (time_t)fsx::modifiedTime(*newest);

    const int secA = parseLastLogUptimeSec(d.logFile);
    const int secB = parseLastLogUptimeSec(d.prevLogFile);
    st.playSeconds = (secA > 0 ? secA : 0) + (secB > 0 ? secB : 0);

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
    const GameState& st = states_[i];
    if (mode == LaunchMode::Modded && !d.moddedNro.empty()) {
        if (!st.resolvedModdedNro.empty()) return st.resolvedModdedNro;
        return d.moddedNro;
    }
    return mainNro(i);
}

const std::string& GameRegistry::mainNro(size_t i) const {
    return states_[i].resolvedNro.empty() ? defs_[i].vanillaNro : states_[i].resolvedNro;
}

std::string GameRegistry::activeDir(size_t i) const {
    const std::string& nro = states_[i].resolvedNro;
    if (nro.empty() || nro == defs_[i].vanillaNro) return defs_[i].installDir;
    return nro.substr(0, nro.find_last_of('/'));
}
