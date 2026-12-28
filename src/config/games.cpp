// SPDX-License-Identifier: GPL-3.0-or-later
#include "config/games.hpp"

#include "platform/nro_meta.hpp"
#include "util/fs.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

namespace {

const char* kIdMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "Mei", "Jun",
    "Jul", "Agu", "Sep", "Okt", "Nov", "Des"
};

std::string formatIndonesianDate(time_t t) {
    if (t <= 0) return "Belum Pernah";
    struct tm* lt = localtime(&t);
    if (!lt) return "Belum Pernah";
    int m = (lt->tm_mon >= 0 && lt->tm_mon < 12) ? lt->tm_mon : 0;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d %s", lt->tm_mday, kIdMonths[m]);
    return buf;
}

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

void formatPlaytimeStrings(int totalSec, std::string& outFull, std::string& outShort) {
    if (totalSec <= 0) {
        outFull = "Belum Dimainkan";
        outShort = "--";
        return;
    }
    char bShort[32], bFull[64];
    if (totalSec >= 3600) {
        double hrs = (double)totalSec / 3600.0;
        int whole = (int)hrs;
        int tenth = (int)((hrs - whole) * 10.0 + 0.5);
        if (tenth >= 10) { ++whole; tenth = 0; }
        std::snprintf(bShort, sizeof(bShort), "%d,%d Jam", whole, tenth);
        std::snprintf(bFull, sizeof(bFull), "%d,%d Jam Dimainkan", whole, tenth);
    } else {
        int mins = std::max(1, (totalSec + 30) / 60);
        std::snprintf(bShort, sizeof(bShort), "%d Menit", mins);
        std::snprintf(bFull, sizeof(bFull), "%d Menit Dimainkan", mins);
    }
    outShort = bShort;
    outFull = bFull;
}

} // namespace

void GameRegistry::loadDefaults() {
    defs_.clear();

    GameDef carl;
    carl.id              = "carlnx";
    carl.title           = "CarlNX";
    carl.subtitle        = "GTA: SA PC v1.0";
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
    reborn.subtitle   = "Project Ganton";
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
        cg.subtitle        = "Game Custom (.nro)";
        cg.installDir      = customDir;
        cg.vanillaNro      = full;
        cg.requiresFullRam = false;
        cg.customSlot      = true;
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

    st.vanillaPresent = fsx::isFile(d.vanillaNro);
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

    if (st.vanillaPresent) st.version = nro::readDisplayVersion(d.vanillaNro);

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
    time_t lastMtime = 0;
    struct stat lst;
    if (!d.logFile.empty() && stat(d.logFile.c_str(), &lst) == 0 && S_ISREG(lst.st_mode)) {
        lastMtime = lst.st_mtime;
    } else if (!d.prevLogFile.empty() && stat(d.prevLogFile.c_str(), &lst) == 0 &&
               S_ISREG(lst.st_mode)) {
        lastMtime = lst.st_mtime;
    }
    st.lastPlayedLabel = formatIndonesianDate(lastMtime);

    int secA = parseLastLogUptimeSec(d.logFile);
    int secB = parseLastLogUptimeSec(d.prevLogFile);
    int totalSec = (secA > 0 ? secA : 0) + (secB > 0 ? secB : 0);
    formatPlaytimeStrings(totalSec, st.playtimeLabel, st.playtimeShort);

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
    return d.vanillaNro;
}
