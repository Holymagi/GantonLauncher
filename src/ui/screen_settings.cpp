// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_settings.hpp"
#include "ui/i18n.hpp"

#include "media/album_art.hpp"
#include "util/fs.hpp"

#include <SDL2/SDL_image.h>
#include <switch.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

using i18n::L;

namespace {

constexpr float kPanelX = 352.f;
constexpr float kPanelW = 884.f;
constexpr float kPanelRight = kPanelX + kPanelW; // 1236.f

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);
const Color kEmerald(38, 217, 108, 255);
const Color kEmeraldSoft(126, 242, 168, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);

const char* tabTitle(SettingsTab t) {
    switch (t) {
        case SettingsTab::Umum:              return L("Umum", "General");
        case SettingsTab::TampilanTema:      return L("Tampilan & Tema", "Display & Theme");
        case SettingsTab::AudioMusik:        return L("Audio & Musik", "Audio & Music");
        case SettingsTab::PenyimpananByoa:   return L("Penyimpanan & BYOA", "Storage & BYOA");
        case SettingsTab::PembaruanOtomatis: return L("Pembaruan Otomatis", "Automatic Updates");
        case SettingsTab::DataLog:           return L("Data & Log", "Data & Logs");
        case SettingsTab::ModeModAsi:        return L("Mode Mod (ASI)", "Mod Mode (ASI)");
        case SettingsTab::TentangLisensi:    return L("Tentang & Lisensi", "About & License");
        case SettingsTab::Count:             break;
    }
    return L("Umum", "General");
}

std::string stripV(const std::string& v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) return v.substr(1);
    return v;
}

std::string fmtBytesHuman(int64_t bytes) {
    char buf[40];
    double gb = (double)std::max<int64_t>(0, bytes) / (1024.0 * 1024.0 * 1024.0);
    double mb = (double)std::max<int64_t>(0, bytes) / (1024.0 * 1024.0);
    if (gb >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.1f GB", gb);
    } else if (mb >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.0f MB", mb);
    } else if (bytes > 0) {
        std::snprintf(buf, sizeof(buf), "%.0f KB", (double)bytes / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "0 MB");
    }
    return buf;
}

std::string fmtSpeed(int64_t bps) {
    if (bps <= 0) return "";
    char buf[32];
    if (bps >= 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.2f MB/s", (double)bps / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f KB/s", (double)bps / 1024.0);
    }
    return buf;
}

const char* glowLabel(int pct) {
    if (pct <= 5) return L("Mati (0%)  >", "Off (0%)  >");
    if (pct <= 42) return L("Rendah (35%)  >", "Low (35%)  >");
    if (pct <= 80) return L("Sedang (60%)  >", "Medium (60%)  >");
    return L("Tinggi (100%)  >", "High (100%)  >");
}

int nextGlowPct(int cur, int dir) {
    static constexpr int kLevels[4] = {0, 35, 60, 100};
    int idx = 2;
    for (int i = 0; i < 4; ++i) {
        if (std::abs(cur - kLevels[i]) <= 12) {
            idx = i;
            break;
        }
    }
    idx = ((idx + (dir == 0 ? 1 : dir)) % 4 + 4) % 4;
    return kLevels[idx];
}

const char* textScaleLabel(int pct) {
    if (pct <= 97) return L("Ringkas (95%)  >", "Compact (95%)  >");
    if (pct >= 106) return L("Besar (110%)  >", "Large (110%)  >");
    return L("Normal (100%)  >", "Normal (100%)  >");
}

int nextTextScalePct(int cur, int dir) {
    static constexpr int kScales[3] = {95, 100, 110};
    int idx = 1;
    if (cur <= 97) idx = 0;
    else if (cur >= 106) idx = 2;
    idx = ((idx + (dir == 0 ? 1 : dir)) % 3 + 3) % 3;
    return kScales[idx];
}

SDL_Texture* loadRomfsPng(SDL_Renderer* ren, const char* path) {
    if (!ren || !fsx::isFile(path)) return nullptr;
    SDL_Surface* surf = IMG_Load(path);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
    SDL_FreeSurface(surf);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
    }
    return tex;
}

bool endsWithNoCase(const std::string& s, const char* suffix) {
    size_t sl = std::strlen(suffix);
    if (s.size() < sl) return false;
    size_t off = s.size() - sl;
    for (size_t i = 0; i < sl; ++i) {
        if (std::tolower((unsigned char)s[off + i]) != std::tolower((unsigned char)suffix[i])) {
            return false;
        }
    }
    return true;
}

void drawWrappedLines(Renderer& r, const std::string& text, float x, float yStart, float lineH,
                      int fs, Color col, float maxW, int maxLines, bool bold = false) {
    if (text.empty() || maxLines <= 0) return;
    std::vector<std::string> lines;
    size_t i = 0;
    while (i < text.size() && (int)lines.size() < maxLines) {
        while (i < text.size() && text[i] == ' ') ++i;
        if (i >= text.size()) break;
        std::string cur;
        size_t start = i;
        while (i < text.size() && text[i] != '\n') {
            size_t ns = text.find_first_of(" \n", i);
            if (ns == std::string::npos) ns = text.size();
            std::string w = text.substr(i, ns - i);
            std::string cand = cur.empty() ? w : (cur + " " + w);
            if (!cur.empty() && r.textWidth(cand, fs, bold) > maxW) break;
            cur = std::move(cand);
            i = ns;
            while (i < text.size() && text[i] == ' ') ++i;
        }
        if (i < text.size() && text[i] == '\n') ++i;
        if (cur.empty() && i == start) break;
        lines.push_back(std::move(cur));
    }
    for (size_t li = 0; li < lines.size(); ++li) {
        r.textFit(lines[li], x, yStart + (float)li * lineH, fs, col, maxW, bold);
    }
}

void drawDottedLeader(Renderer& r, float x0, float x1, float y) {
    if (x1 - x0 < 16.f) return;
    r.fillRect({x0, y, x1 - x0, 1.f}, Color(255, 255, 255, 22));
}

} // namespace

// ---------------------------------------------------------------- Lifecycle & Caches

SettingsCmd SettingsScreen::emitToast(const std::string& msg, SettingsCmd kind) {
    toastMsg_ = msg;
    return kind;
}

void SettingsScreen::open(SettingsTab initialTab, int activeGameIdx, SDL_Renderer* sdlRen,
                          GameRegistry& games, Settings& settings, Updater& updater,
                          AudioManager& audio) {
    inPanel_ = false;
    rowFocus_ = 0;
    colFocus_ = 0;
    scrubSliderIdx_ = -1;
    scrubDirty_ = false;

    int maxSlots = BuiltinSlotCount(games);
    slotGame_ = std::max(0, std::min(activeGameIdx, std::max(0, maxSlots - 1)));

    // Default OTA featured card to CarlNX if available
    UpdateProgress prog;
    std::vector<UpdateItem> items;
    updater.snapshot(prog, items);
    otaSelectedComponent_ = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].id == "carlnx" || items[i].state == UpdateItemState::UpdateAvailable) {
            otaSelectedComponent_ = (int)i;
            break;
        }
    }

    selectTab(initialTab, sdlRen, games, settings, updater, audio);
}

void SettingsScreen::shutdown() {
    if (discordQrTex_) {
        SDL_DestroyTexture(discordQrTex_);
        discordQrTex_ = nullptr;
    }
    if (donateQrTex_) {
        SDL_DestroyTexture(donateQrTex_);
        donateQrTex_ = nullptr;
    }
    qrLoaded_ = false;
}

void SettingsScreen::onExternalRevalidate(GameRegistry& games, const Settings& settings) {
    if (tab_ == SettingsTab::PenyimpananByoa) refreshStorageCache(games, settings);
    else if (tab_ == SettingsTab::DataLog) refreshLogCache(games);
    else if (tab_ == SettingsTab::ModeModAsi) refreshAsiCache(games, settings);
}

void SettingsScreen::selectTab(SettingsTab nextTab, SDL_Renderer* sdlRen, GameRegistry& games,
                               const Settings& settings, Updater& updater, AudioManager& audio) {
    tab_ = nextTab;
    rowFocus_ = 0;
    colFocus_ = 0;

    switch (tab_) {
        case SettingsTab::AudioMusik:
            if (!audio.stats(MusicSource::UserTracks).folderExists) audio.scan(MusicSource::UserTracks);
            break;
        case SettingsTab::PenyimpananByoa:
            refreshStorageCache(games, settings);
            break;
        case SettingsTab::PembaruanOtomatis: {
            if (!updater.hasManifest() && !updater.isBusy()) {
                updater.startCheck(settings.manifestUrl, games);
            }
            UpdateProgress prog;
            std::vector<UpdateItem> items;
            updater.snapshot(prog, items);
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].state == UpdateItemState::UpdateAvailable) {
                    otaSelectedComponent_ = (int)i;
                    break;
                }
            }
            break;
        }
        case SettingsTab::DataLog:
            refreshLogCache(games);
            break;
        case SettingsTab::ModeModAsi:
            refreshAsiCache(games, settings);
            break;
        case SettingsTab::TentangLisensi:
            ensureQrTextures(sdlRen);
            break;
        default:
            break;
    }
}

void SettingsScreen::refreshStorageCache(const GameRegistry& games, const Settings& settings) {
    const std::string byoa = settings.byoaDir.empty() ? Settings::kDefaultByoaDir : settings.byoaDir;
    const std::string asi  = settings.asiDir.empty() ? Settings::kDefaultAsiDir : settings.asiDir;
    const std::string saveDir = byoa + "/user";
    const std::string cacheDir = std::string(Settings::kDir) + "/cache";

    byoaBytes_  = fsx::dirSizeBounded(byoa, 3, 2500);
    saveBytes_  = fsx::dirSizeBounded(saveDir, 2, 600) +
                  fsx::dirSizeBounded(std::string(Settings::kDir) + "/backups", 2, 400);
    cacheBytes_ = fsx::dirSizeBounded(cacheDir, 2, 2500);

    int carl = games.indexOf("carlnx");
    bool fallbackMod = (carl >= 0 && games.state((size_t)carl).moddedPresent);
    asiDetected_ = fsx::isDir(asi) || fallbackMod;
}

void SettingsScreen::refreshLogCache(const GameRegistry& games) {
    logLines_.clear();
    logScroll_ = 0;
    if (slotGame_ < 0 || (size_t)slotGame_ >= games.count()) return;
    const GameDef& d = games.def((size_t)slotGame_);
    if (!d.logFile.empty()) {
        logLines_ = fsx::tailLines(d.logFile, 12288, 50);
        logScroll_ = std::max(0, (int)logLines_.size() - 14);
    }
}

void SettingsScreen::refreshAsiCache(const GameRegistry& games, const Settings& settings) {
    asiScripts_.clear();
    asiScroll_ = 0;

    std::string primaryDir = settings.asiDir.empty() ? Settings::kDefaultAsiDir : settings.asiDir;
    scannedAsiDir_ = primaryDir;

    auto scanFolder = [&](const std::string& folder) {
        DIR* d = opendir(folder.c_str());
        if (!d) return;
        while (struct dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::string fn = e->d_name;
            std::string full = folder + "/" + fn;
            if (!fsx::isFile(full)) continue;

            if (endsWithNoCase(fn, ".asi")) {
                AsiScriptItem item;
                item.displayName = fn;
                item.fullPath = full;
                item.dirPath = folder;
                item.enabled = true;
                asiScripts_.push_back(std::move(item));
            } else if (endsWithNoCase(fn, ".asi.off")) {
                AsiScriptItem item;
                item.displayName = fn.substr(0, fn.size() - 4);
                item.fullPath = full;
                item.dirPath = folder;
                item.enabled = false;
                asiScripts_.push_back(std::move(item));
            }
        }
        closedir(d);
    };

    if (slotGame_ == 0) {
        scanFolder(primaryDir);
        if (asiScripts_.empty() && fsx::isDir(primaryDir + "/scripts")) {
            scanFolder(primaryDir + "/scripts");
        }
        // Fallback discovery if v0.3.0 user placed .asi scripts in sdmc:/switch/CarlNX/scripts or root
        if (asiScripts_.empty() && games.count() > 0) {
            const std::string& legacyBase = games.def(0).installDir;
            if (fsx::isDir(legacyBase + "/scripts")) scanFolder(legacyBase + "/scripts");
            if (asiScripts_.empty()) scanFolder(legacyBase);
        }
    }

    std::sort(asiScripts_.begin(), asiScripts_.end(),
              [](const AsiScriptItem& a, const AsiScriptItem& b) {
                  return a.displayName < b.displayName;
              });
}

void SettingsScreen::ensureQrTextures(SDL_Renderer* sdlRen) {
    if (qrLoaded_ || !sdlRen) return;
    qrLoaded_ = true;
    discordQrTex_ = loadRomfsPng(sdlRen, "romfs:/ui/discord_qr.png");
    donateQrTex_  = loadRomfsPng(sdlRen, "romfs:/ui/donate_qr.png");
}

int SettingsScreen::BuiltinSlotCount(const GameRegistry& games) const {
    int cnt = 0;
    for (size_t i = 0; i < games.count(); ++i) {
        if (!games.def(i).customSlot) ++cnt;
    }
    return std::max(1, cnt > 0 ? cnt : (int)games.count());
}

void SettingsScreen::cycleSlotGame(const GameRegistry& games, const Settings& settings, int delta) {
    int n = BuiltinSlotCount(games);
    slotGame_ = ((slotGame_ + delta) % n + n) % n;
    if (tab_ == SettingsTab::DataLog) refreshLogCache(games);
    else if (tab_ == SettingsTab::ModeModAsi) refreshAsiCache(games, settings);
}

// ---------------------------------------------------------------- Actions

SettingsCmd SettingsScreen::backupCarlNxSaves() {
    const std::string srcDir = "sdmc:/switch/CarlNX/user";
    const std::string dstDir = "sdmc:/switch/GantonLauncher/backups/CarlNX_user";
    if (!fsx::isDir(srcDir)) {
        return emitToast(L("Folder save sdmc:/switch/CarlNX/user belum ada",
                           "Save folder sdmc:/switch/CarlNX/user does not exist yet"),
                         SettingsCmd::ToastWarning);
    }
    if (!fsx::mkdirs(dstDir)) {
        return emitToast(L("Gagal membuat folder cadangan di kartu SD",
                           "Could not create the backup folder on the SD card"), SettingsCmd::ToastError);
    }

    DIR* d = opendir(srcDir.c_str());
    if (!d) return emitToast(L("Gagal membuka folder save CarlNX",
                               "Could not open the CarlNX save folder"), SettingsCmd::ToastError);

    int copied = 0;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string fn = e->d_name;
        if (endsWithNoCase(fn, ".b") || endsWithNoCase(fn, ".ini") || endsWithNoCase(fn, ".cfg") ||
            endsWithNoCase(fn, ".set")) {
            if (fsx::copyFileAtomic(srcDir + "/" + fn, dstDir + "/" + fn)) {
                ++copied;
            }
        }
    }
    closedir(d);

    if (copied == 0) {
        return emitToast(L("Belum ada file save (.b / .ini) untuk dicadangkan",
                           "No save files (.b / .ini) to back up yet"),
                         SettingsCmd::ToastInfo);
    }
    char buf[128];
    std::snprintf(buf, sizeof(buf), L("%d file save/profil dicadangkan ke backups/CarlNX_user",
                                      "%d save/profile file(s) backed up to backups/CarlNX_user"), copied);
    return emitToast(buf, SettingsCmd::ToastSuccess);
}

SettingsCmd SettingsScreen::exportGameLog(const GameRegistry& games, bool summaryOnly) {
    if (slotGame_ < 0 || (size_t)slotGame_ >= games.count()) return SettingsCmd::None;
    const GameDef& d = games.def((size_t)slotGame_);
    const GameState& st = games.state((size_t)slotGame_);

    const std::string outDir = "sdmc:/switch/GantonLauncher/downloads";
    if (!fsx::mkdirs(outDir)) {
        return emitToast(L("Gagal membuat folder downloads di sdmc:/switch/GantonLauncher/",
                           "Could not create the downloads folder in sdmc:/switch/GantonLauncher/"),
                         SettingsCmd::ToastError);
    }

    std::string out;
    out += L("=== Ringkasan Data & Log: ",
             "=== Data & Log Summary: ") + d.title + " (GantonLauncher v" GL_VERSION_STR ") ===\n";
    out += L("Direktori : ", "Directory : ") + games.activeDir((size_t)slotGame_) + "\n";
    out += std::string("Binary    : ") + (st.vanillaPresent ? ("OK (" + st.version + ")") : "MISSING") + "\n";
    out += std::string("ASI Mode  : ") + (st.modAvailable() ? "READY" : "OPTIONAL / NOT READY") + "\n";
    for (const DirCheck& dc : st.dirs) {
        out += " - " + dc.name + " : " + (dc.ok ? "OK" : "MISSING") + "\n";
    }

    std::vector<std::string> tail = d.logFile.empty()
                                        ? std::vector<std::string>{}
                                        : fsx::tailLines(d.logFile, summaryOnly ? 4096 : 65536,
                                                         summaryOnly ? 20 : 250);
    if (!tail.empty()) {
        out += "\n--- Tail Log ---\n";
        for (const std::string& ln : tail) out += ln + "\n";
    }

    std::string fname = summaryOnly ? (d.id + "_ringkasan.txt") : (d.id + "_log_export.txt");
    std::string fullOut = outDir + "/" + fname;
    if (!fsx::atomicWrite(fullOut, out)) {
        return emitToast(L("Gagal mengekspor log ke kartu SD",
                           "Could not export the log to the SD card"), SettingsCmd::ToastError);
    }
    return emitToast(summaryOnly ? (L("Ringkasan disimpan: ", "Summary saved: ") + fullOut)
                                 : (L("Log diekspor ke: ", "Log exported to: ") + fullOut),
                     SettingsCmd::ToastSuccess);
}

SettingsCmd SettingsScreen::activateUmum(int row, int /*dir*/, GameRegistry& /*games*/,
                                         Settings& settings, bool fullRam) {
    if (row == 0) {
        settings.lang = (settings.lang == i18n::Lang::ID) ? i18n::Lang::EN : i18n::Lang::ID;
        i18n::setLang(settings.lang);
        settings.save();
        return emitToast(settings.lang == i18n::Lang::ID ? "Bahasa antarmuka: Bahasa Indonesia"
                                                         : "Interface language: English",
                         SettingsCmd::ToastInfo);
    }
    if (row == 1) {
        if (fullRam) {
            return emitToast(L("Aktif: Title Override (Full RAM) terdeteksi",
                               "Active: Title Override (Full RAM) detected"), SettingsCmd::ToastSuccess);
        }
        return emitToast(L("Applet Mode aktif: buka game Switch sambil tahan R untuk Full RAM",
                           "Applet Mode is active: hold R while opening a Switch game for Full RAM"),
                         SettingsCmd::ToastWarning);
    }
    if (row == 2) settings.autoLaunchLast = !settings.autoLaunchLast;
    else if (row == 3) settings.showClockBattery = !settings.showClockBattery;
    else if (row == 4) settings.hdRumble = !settings.hdRumble;
    else if (row == 5) settings.confirmExit = !settings.confirmExit;
    if (!settings.save()) return emitToast(L("Gagal menyimpan launcher.ini",
                                             "Could not save launcher.ini"), SettingsCmd::ToastError);
    return SettingsCmd::None;
}

SettingsCmd SettingsScreen::activateTema(int row, int col, int dir, Settings& settings) {
    static constexpr ThemeId kOfficialPresets[3] = {
        ThemeId::GroveGreen,
        ThemeId::ViceNeon,
        ThemeId::StealthDark,
    };
    if (row == 0) {
        int c = std::max(0, std::min(2, col));
        settings.theme = kOfficialPresets[c];
        settings.save();
        return emitToast(std::string(L("Tema aktif: ", "Active theme: ")) + themeDisplayName(settings.theme),
                         SettingsCmd::ToastSuccess);
    }
    if (row == 1) settings.glassEffects = !settings.glassEffects;
    else if (row == 2) settings.ambientGlowPct = nextGlowPct(settings.ambientGlowPct, dir);
    else if (row == 3) settings.transitionAnim = !settings.transitionAnim;
    else if (row == 4) settings.textScalePct = nextTextScalePct(settings.textScalePct, dir);
    else if (row == 5) settings.saltyOverlay = !settings.saltyOverlay;
    if (!settings.save()) return emitToast(L("Gagal menyimpan launcher.ini",
                                             "Could not save launcher.ini"), SettingsCmd::ToastError);
    return SettingsCmd::None;
}

// Restores the defaults and applies those that take effect outside this screen.
static void applyDefaults(Settings& settings, AudioManager& audio) {
    settings.resetDefaults();
    settings.lastBgmTrack = audio.launcherTrackId(); // a bookmark, not a preference
    i18n::setLang(settings.lang);
    audio.applyBgmSettings(settings.bgmEnabled, settings.bgmVolume);
    audio.setPlayerVolume(settings.playerVolume);
    audio.setSfxVolume(settings.uiSfxVolume);
    audio.setUserTracksDir(settings.userTracksDir);
    audio.scan(MusicSource::UserTracks);
    settings.save();
}

SettingsCmd SettingsScreen::activateAudio(int row, int col, int dir, Settings& settings,
                                          AudioManager& audio) {
    int step = (dir == 0) ? 10 : (dir * 10);
    if (row == 0) {
        settings.bgmEnabled = !settings.bgmEnabled;
        audio.applyBgmSettings(settings.bgmEnabled, settings.bgmVolume);
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 1) {
        int next = settings.bgmVolume + step;
        if (dir == 0 && next > 100) next = 0;
        settings.bgmVolume = std::max(0, std::min(100, next));
        audio.applyBgmSettings(settings.bgmEnabled, settings.bgmVolume);
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 2) {
        int next = settings.playerVolume + step;
        if (dir == 0 && next > 100) next = 0;
        settings.playerVolume = std::max(0, std::min(100, next));
        audio.setPlayerVolume(settings.playerVolume);
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 3) {
        int next = settings.uiSfxVolume + step;
        if (dir == 0 && next > 100) next = 0;
        settings.uiSfxVolume = std::max(0, std::min(100, next));
        audio.setSfxVolume(settings.uiSfxVolume);
        audio.playSfx(Sfx::Confirm); // lets the user hear the new level
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 4) {
        settings.autoAlbumArt = !settings.autoAlbumArt;
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 5) {
        if (col == 0) {
            audio.scan(MusicSource::Launcher);
            audio.scan(MusicSource::UserTracks);
            char buf[128];
            std::snprintf(buf, sizeof(buf), L("Musik Peluncur: %d lagu, User Tracks: %d lagu",
                                              "Launcher Music: %d songs, User Tracks: %d songs"),
                          (int)audio.tracks(MusicSource::Launcher).size(),
                          (int)audio.tracks(MusicSource::UserTracks).size());
            return emitToast(buf, SettingsCmd::ToastSuccess);
        }
        return SettingsCmd::OpenMusicPlayer;
    }
    return SettingsCmd::None;
}

SettingsCmd SettingsScreen::activateStorage(int row, int col, GameRegistry& games,
                                            Settings& settings, Updater& updater) {
    if (row == 0) {
        // Cycle safe standard BYOA path or validate
        settings.byoaDir = Settings::kDefaultByoaDir;
        settings.save();
        refreshStorageCache(games, settings);
        return emitToast(L("Jalur BYOA diverifikasi: ",
                           "BYOA path verified: ") + settings.byoaDir, SettingsCmd::ToastInfo);
    }
    if (row == 1) {
        refreshStorageCache(games, settings);
        return emitToast(asiDetected_ ? L("Direktori Loader ASI terdeteksi", "ASI loader folder detected")
                                      : L("Folder sdmc:/switch/CarlNX-ASI belum ditemukan",
                                          "Folder sdmc:/switch/CarlNX-ASI was not found"),
                         asiDetected_ ? SettingsCmd::ToastSuccess : SettingsCmd::ToastWarning);
    }
    if (row == 2) {
        SettingsCmd c = backupCarlNxSaves();
        refreshStorageCache(games, settings);
        return c;
    }
    if (row == 3) {
        settings.autoBackupSave = !settings.autoBackupSave;
        settings.save();
        return SettingsCmd::None;
    }
    if (row == 4) {
        if (col == 0) {
            games.validateAll();
            updater.syncLocalStates(games);
            refreshStorageCache(games, settings);
            return emitToast(L("Aset BYOA & penyimpanan microSD berhasil dipindai ulang",
                               "BYOA assets & microSD storage rescanned"),
                             SettingsCmd::ToastSuccess);
        }
        // Strictly the two download folders: applied covers/, heroes/ and the user's own pictures
        // are never touched.
        int removed = fsx::cleanDirFiles(std::string(Settings::kDir) + "/cache") + AlbumArtService::clearCache();
        refreshStorageCache(games, settings);
        char buf[96];
        std::snprintf(buf, sizeof(buf), L("Cache dibersihkan (%d file sementara dihapus)",
                                          "Cache cleared (%d temporary file(s) removed)"), removed);
        return emitToast(buf, SettingsCmd::ToastSuccess);
    }
    return SettingsCmd::None;
}

SettingsCmd SettingsScreen::activateOta(int row, int col, GameRegistry& games,
                                        const Settings& settings, Updater& updater) {
    if (updater.isBusy()) return SettingsCmd::None;

    UpdateProgress prog;
    std::vector<UpdateItem> items;
    updater.snapshot(prog, items);

    if (row == 0) {
        Settings& mut = const_cast<Settings&>(settings);
        mut.autoCheckOta = !mut.autoCheckOta;
        mut.save();
        return SettingsCmd::None;
    }
    if (row == 1) {
        Settings& mut = const_cast<Settings&>(settings);
        mut.releaseChannelBeta = !mut.releaseChannelBeta;
        mut.save();
        return emitToast(mut.releaseChannelBeta ? L("Saluran rilis: Beta (Aktif)", "Release channel: Beta (Active)")
                                                : L("Saluran rilis: Stabil (Aktif)",
                                                    "Release channel: Stable (Active)"),
                         SettingsCmd::ToastInfo);
    }
    if (row == 2) {
        if (col == 1 || items.empty()) {
            updater.startCheck(settings.manifestUrl, games);
            return emitToast(L("Memeriksa manifest pembaruan dari GitHub...",
                               "Checking the update manifest on GitHub..."), SettingsCmd::ToastInfo);
        }
        int sel = std::max(0, std::min(otaSelectedComponent_, (int)items.size() - 1));
        const UpdateItem& it = items[(size_t)sel];
        if (it.state == UpdateItemState::RestartRequired) {
            return SettingsCmd::RestartSelf;
        }
        if ((it.state == UpdateItemState::UpdateAvailable ||
             it.state == UpdateItemState::NotInstalled) &&
            it.hasRelease && !it.artifacts.empty()) {
            updater.startInstall(sel);
            return SettingsCmd::None;
        }
        if (it.state == UpdateItemState::UpToDate) {
            return emitToast(it.title + L(" sudah berada pada versi terbaru",
                                          " is already up to date"), SettingsCmd::ToastInfo);
        }
        return emitToast(L("Belum ada paket rilis publik untuk ",
                           "No public release yet for ") + it.title, SettingsCmd::ToastInfo);
    }
    if (row >= 3) {
        int idx = row - 3;
        if (idx >= 0 && (size_t)idx < items.size()) {
            otaSelectedComponent_ = idx;
            rowFocus_ = 2;
            colFocus_ = 0;
        }
    }
    return SettingsCmd::None;
}

SettingsCmd SettingsScreen::activateDataLog(int col, GameRegistry& games, Updater& updater) {
    if (col == 0) {
        games.validateAll();
        updater.syncLocalStates(games);
        refreshLogCache(games);
        return emitToast(L("Kesehatan folder BYOA & log berhasil dipindai ulang",
                           "BYOA folder health & logs rescanned"),
                         SettingsCmd::ToastSuccess);
    }
    if (col == 1) return exportGameLog(games, false);
    if (col == 2) return exportGameLog(games, true);
    return SettingsCmd::None;
}

SettingsCmd SettingsScreen::activateAsi(int row, int col, GameRegistry& games, Settings& settings) {
    if (slotGame_ != 0) {
        return emitToast(L("Loader ASI saat ini khusus untuk slot CarlNX",
                           "The ASI loader is currently available for CarlNX only"), SettingsCmd::ToastInfo);
    }
    int scriptCount = (int)asiScripts_.size();

    if (row == 0) {
        int carl = games.indexOf("carlnx");
        if (!settings.carlnxModded) {
            if (carl < 0 || !games.state((size_t)carl).modAvailable()) {
                return emitToast(
                    L("CarlNX-ASI.nro + gta_sa.elf.symbols.txt belum ditemukan di CarlNX-ASI/",
                      "CarlNX-ASI.nro + gta_sa.elf.symbols.txt not found in CarlNX-ASI/"),
                    SettingsCmd::ToastWarning);
            }
            settings.carlnxModded = true;
            settings.save();
            return emitToast(L("Loader ASI diaktifkan (CarlNX-ASI.nro)",
                               "ASI loader enabled (CarlNX-ASI.nro)"), SettingsCmd::ToastSuccess);
        } else {
            settings.carlnxModded = false;
            settings.save();
            return emitToast(L("Loader ASI dinonaktifkan (kembali ke Vanilla gta_sa.nro)",
                               "ASI loader disabled (back to vanilla gta_sa.nro)"),
                             SettingsCmd::ToastInfo);
        }
    }

    if (row >= 1 && row <= scriptCount) {
        AsiScriptItem& sc = asiScripts_[(size_t)(row - 1)];
        std::string targetPath = sc.enabled ? (sc.dirPath + "/" + sc.displayName + ".off")
                                            : (sc.dirPath + "/" + sc.displayName);
        if (!fsx::safeRename(sc.fullPath, targetPath)) {
            return emitToast(L("Gagal mengubah status ",
                               "Could not change the state of ") + sc.displayName, SettingsCmd::ToastError);
        }
        sc.fullPath = targetPath;
        sc.enabled = !sc.enabled;
        return emitToast(sc.displayName + (sc.enabled ? L(" diaktifkan", " enabled") : L(" dinonaktifkan", " disabled")),
                         SettingsCmd::ToastInfo);
    }

    // Bottom buttons row
    if (col == 0) {
        fsx::mkdirs(settings.asiDir.empty() ? Settings::kDefaultAsiDir : settings.asiDir);
        games.validateAll();
        refreshAsiCache(games, settings);
        char buf[112];
        std::snprintf(buf, sizeof(buf), L("Folder CarlNX-ASI/ dipindai (%zu skrip .asi ditemukan)",
                                          "CarlNX-ASI/ folder scanned (%zu .asi script(s) found)"),
                      asiScripts_.size());
        return emitToast(buf, SettingsCmd::ToastSuccess);
    }
    if (col == 1) {
        int disabled = 0;
        for (AsiScriptItem& sc : asiScripts_) {
            if (sc.enabled) {
                std::string offPath = sc.dirPath + "/" + sc.displayName + ".off";
                if (fsx::safeRename(sc.fullPath, offPath)) {
                    sc.fullPath = offPath;
                    sc.enabled = false;
                    ++disabled;
                }
            }
        }
        settings.carlnxModded = false;
        settings.save();
        char buf[112];
        std::snprintf(buf, sizeof(buf), L("Semua mod ASI dinonaktifkan (%d skrip dimatikan)",
                                          "All ASI mods disabled (%d script(s) turned off)"),
                      disabled);
        return emitToast(buf, SettingsCmd::ToastInfo);
    }
    return SettingsCmd::None;
}

// ---------------------------------------------------------------- Input Handling

SettingsCmd SettingsScreen::handleButtons(uint64_t down, uint64_t nav, SDL_Renderer* sdlRen,
                                          GameRegistry& games, Settings& settings,
                                          Updater& updater, AudioManager& audio, bool fullRam) {
    // Active OTA download cancellation takes priority on Pembaruan Otomatis
    if (tab_ == SettingsTab::PembaruanOtomatis && updater.isBusy()) {
        UpdateProgress prog;
        std::vector<UpdateItem> items;
        updater.snapshot(prog, items);
        if ((down & HidNpadButton_B) && prog.phase != UpdatePhase::Verifying) {
            updater.requestCancel();
            return emitToast(L("Membatalkan pengunduhan...", "Cancelling download..."), SettingsCmd::ToastWarning);
        }
        return SettingsCmd::None;
    }

    // L / R Shoulder switchers on Data & Log, Mode Mod (ASI), and Tentang & Lisensi
    if (down & HidNpadButton_L) {
        if (tab_ == SettingsTab::DataLog || tab_ == SettingsTab::ModeModAsi) {
            cycleSlotGame(games, settings, -1);
            return SettingsCmd::None;
        }
        if (tab_ == SettingsTab::TentangLisensi) {
            aboutView_ = (aboutView_ + 2) % 3;
            return SettingsCmd::None;
        }
    } else if (down & HidNpadButton_R) {
        if (tab_ == SettingsTab::DataLog || tab_ == SettingsTab::ModeModAsi) {
            cycleSlotGame(games, settings, 1);
            return SettingsCmd::None;
        }
        if (tab_ == SettingsTab::TentangLisensi) {
            aboutView_ = (aboutView_ + 1) % 3;
            return SettingsCmd::None;
        }
    }

    // Global per-submenu X / Y shortcuts matching FooterBar prompts
    if (down & HidNpadButton_Y) {
        if (tab_ == SettingsTab::Umum) {
            applyDefaults(settings, audio);
            return emitToast(L("Pengaturan dikembalikan ke default (Grove Emerald)",
                               "Settings restored to defaults (Grove Emerald)"),
                             SettingsCmd::ToastSuccess);
        }
    }
    if (down & HidNpadButton_X) {
        if (tab_ == SettingsTab::TampilanTema) {
            settings.theme = cycleTheme(settings.theme, 1);
            settings.save();
            return emitToast(std::string(L("Pratinjau tema: ", "Theme preview: ")) + themeDisplayName(settings.theme),
                             SettingsCmd::ToastInfo);
        }
        if (tab_ == SettingsTab::AudioMusik) return activateAudio(5, 0, 0, settings, audio);
        if (tab_ == SettingsTab::PenyimpananByoa) return activateStorage(4, 0, games, settings, updater);
        if (tab_ == SettingsTab::PembaruanOtomatis) return activateOta(2, 1, games, settings, updater);
        if (tab_ == SettingsTab::DataLog) return activateDataLog(0, games, updater);
        if (tab_ == SettingsTab::ModeModAsi) return activateAsi((int)asiScripts_.size() + 1, 0, games, settings);
    }

    // 1. SIDEBAR FOCUS MODE
    if (!inPanel_) {
        if (down & HidNpadButton_B) return SettingsCmd::Back;

        if (nav & HidNpadButton_AnyUp) {
            int prev = (((int)tab_ - 1) % (int)SettingsTab::Count + (int)SettingsTab::Count) %
                       (int)SettingsTab::Count;
            selectTab((SettingsTab)prev, sdlRen, games, settings, updater, audio);
        } else if (nav & HidNpadButton_AnyDown) {
            int next = ((int)tab_ + 1) % (int)SettingsTab::Count;
            selectTab((SettingsTab)next, sdlRen, games, settings, updater, audio);
        } else if ((down & HidNpadButton_A) || (nav & HidNpadButton_AnyRight)) {
            inPanel_ = true;
            rowFocus_ = 0;
            colFocus_ = 0;
            if (tab_ == SettingsTab::TampilanTema) {
                colFocus_ = (settings.theme == ThemeId::ViceNeon)
                                ? 1
                                : (settings.theme == ThemeId::StealthDark ? 2 : 0);
            }
        }
        return SettingsCmd::None;
    }

    // 2. RIGHT PANEL FOCUS MODE
    if (down & HidNpadButton_B) {
        inPanel_ = false;
        return SettingsCmd::None;
    }

    switch (tab_) {
        case SettingsTab::Umum: {
            if (nav & HidNpadButton_AnyUp) rowFocus_ = (rowFocus_ + 5) % 6;
            else if (nav & HidNpadButton_AnyDown) rowFocus_ = (rowFocus_ + 1) % 6;
            else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ == 0) return activateUmum(0, -1, games, settings, fullRam);
                inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ == 0) return activateUmum(0, 1, games, settings, fullRam);
            } else if (down & HidNpadButton_A) {
                return activateUmum(rowFocus_, 1, games, settings, fullRam);
            }
            break;
        }
        case SettingsTab::TampilanTema: {
            if (nav & HidNpadButton_AnyUp) rowFocus_ = std::max(0, rowFocus_ - 1);
            else if (nav & HidNpadButton_AnyDown) rowFocus_ = std::min(5, rowFocus_ + 1);
            else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ == 0) {
                    if (colFocus_ > 0) --colFocus_;
                    else inPanel_ = false;
                } else if (rowFocus_ == 2 || rowFocus_ == 4) {
                    return activateTema(rowFocus_, 0, -1, settings);
                } else {
                    inPanel_ = false;
                }
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ == 0) colFocus_ = std::min(2, colFocus_ + 1);
                else if (rowFocus_ == 2 || rowFocus_ == 4) {
                    return activateTema(rowFocus_, 0, 1, settings);
                }
            } else if (down & HidNpadButton_A) {
                return activateTema(rowFocus_, colFocus_, 1, settings);
            }
            break;
        }
        case SettingsTab::AudioMusik: {
            if (nav & HidNpadButton_AnyUp) {
                rowFocus_ = std::max(0, rowFocus_ - 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyDown) {
                rowFocus_ = std::min(5, rowFocus_ + 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ >= 1 && rowFocus_ <= 3) {
                    return activateAudio(rowFocus_, 0, -1, settings, audio);
                }
                if (rowFocus_ == 5 && colFocus_ > 0) --colFocus_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ >= 1 && rowFocus_ <= 3) {
                    return activateAudio(rowFocus_, 0, 1, settings, audio);
                } else if (rowFocus_ == 5) {
                    colFocus_ = std::min(1, colFocus_ + 1);
                }
            } else if (down & HidNpadButton_A) {
                return activateAudio(rowFocus_, colFocus_, 0, settings, audio);
            }
            break;
        }
        case SettingsTab::PenyimpananByoa: {
            if (nav & HidNpadButton_AnyUp) {
                rowFocus_ = std::max(0, rowFocus_ - 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyDown) {
                rowFocus_ = std::min(4, rowFocus_ + 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ == 4 && colFocus_ > 0) --colFocus_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ == 4) colFocus_ = std::min(1, colFocus_ + 1);
            } else if (down & HidNpadButton_A) {
                return activateStorage(rowFocus_, colFocus_, games, settings, updater);
            }
            break;
        }
        case SettingsTab::PembaruanOtomatis: {
            UpdateProgress prog;
            std::vector<UpdateItem> items;
            updater.snapshot(prog, items);
            int maxRow = 2 + (int)items.size();
            if (nav & HidNpadButton_AnyUp) {
                rowFocus_ = std::max(0, rowFocus_ - 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyDown) {
                rowFocus_ = std::min(maxRow, rowFocus_ + 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ == 2 && colFocus_ > 0) --colFocus_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ == 2) colFocus_ = std::min(1, colFocus_ + 1);
            } else if (down & HidNpadButton_A) {
                return activateOta(rowFocus_, colFocus_, games, settings, updater);
            }
            break;
        }
        case SettingsTab::DataLog: {
            int maxLogSc = std::max(0, (int)logLines_.size() - 14);
            if (nav & HidNpadButton_AnyUp) {
                logScroll_ = std::max(0, logScroll_ - 1);
            } else if (nav & HidNpadButton_AnyDown) {
                logScroll_ = std::min(maxLogSc, logScroll_ + 1);
            } else if (nav & HidNpadButton_AnyLeft) {
                if (colFocus_ > 0) --colFocus_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                colFocus_ = std::min(2, colFocus_ + 1);
            } else if (down & HidNpadButton_A) {
                return activateDataLog(colFocus_, games, updater);
            }
            break;
        }
        case SettingsTab::ModeModAsi: {
            int scCnt = (int)asiScripts_.size();
            int btnRow = scCnt + 1;
            if (nav & HidNpadButton_AnyUp) {
                rowFocus_ = std::max(0, rowFocus_ - 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyDown) {
                rowFocus_ = std::min(btnRow, rowFocus_ + 1);
                colFocus_ = 0;
            } else if (nav & HidNpadButton_AnyLeft) {
                if (rowFocus_ == btnRow && colFocus_ > 0) --colFocus_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                if (rowFocus_ == btnRow) colFocus_ = std::min(1, colFocus_ + 1);
            } else if (down & HidNpadButton_A) {
                return activateAsi(rowFocus_, colFocus_, games, settings);
            }
            if (rowFocus_ >= 1 && rowFocus_ <= scCnt) {
                if (rowFocus_ - 1 < asiScroll_) asiScroll_ = rowFocus_ - 1;
                else if (rowFocus_ - 1 >= asiScroll_ + 4) asiScroll_ = rowFocus_ - 4;
            }
            break;
        }
        case SettingsTab::TentangLisensi: {
            if (nav & HidNpadButton_AnyLeft) {
                if (aboutView_ > 0) --aboutView_;
                else inPanel_ = false;
            } else if (nav & HidNpadButton_AnyRight) {
                aboutView_ = std::min(2, aboutView_ + 1);
            } else if (down & HidNpadButton_A) {
                aboutView_ = (aboutView_ + 1) % 3;
            }
            break;
        }
        case SettingsTab::Count:
            break;
    }
    return SettingsCmd::None;
}

bool SettingsScreen::handleTouchDown(float x, float y, Settings& settings, AudioManager& audio) {
    scrubSliderIdx_ = -1;
    scrubDirty_ = false;
    if (tab_ != SettingsTab::AudioMusik) return false;

    for (int i = 0; i < 3; ++i) {
        SDL_FRect pad{audioSliderRects_[i].x - 8.f, audioSliderRects_[i].y - 12.f,
                      audioSliderRects_[i].w + 16.f, audioSliderRects_[i].h + 24.f};
        if (ui::rectContains(pad, x, y) && audioSliderRects_[i].w > 2.f) {
            scrubSliderIdx_ = i;
            inPanel_ = true;
            rowFocus_ = i + 1;
            handleTouchDrag(0.f, 0.f, x, y, settings, audio);
            return true;
        }
    }
    return false;
}

void SettingsScreen::handleTouchDrag(float /*dx*/, float dy, float curX, float /*curY*/,
                                     Settings& settings, AudioManager& audio) {
    if (scrubSliderIdx_ >= 0 && scrubSliderIdx_ < 3) {
        const SDL_FRect& bar = audioSliderRects_[scrubSliderIdx_];
        if (bar.w > 2.f) {
            float t = std::max(0.f, std::min(1.f, (curX - bar.x) / bar.w));
            int pct = (int)std::lround(t * 100.f);
            if (scrubSliderIdx_ == 0 && pct != settings.bgmVolume) {
                settings.bgmVolume = pct;
                audio.applyBgmSettings(settings.bgmEnabled, settings.bgmVolume);
                scrubDirty_ = true;
            } else if (scrubSliderIdx_ == 1 && pct != settings.playerVolume) {
                settings.playerVolume = pct;
                audio.setPlayerVolume(pct);
                scrubDirty_ = true;
            } else if (scrubSliderIdx_ == 2 && pct != settings.uiSfxVolume) {
                settings.uiSfxVolume = pct;
                audio.setSfxVolume(pct);
                audio.playSfx(Sfx::Move);
                scrubDirty_ = true;
            }
        }
        return;
    }

    if (tab_ == SettingsTab::DataLog && !logLines_.empty()) {
        int maxSc = std::max(0, (int)logLines_.size() - 14);
        if (dy < -14.f) logScroll_ = std::min(maxSc, logScroll_ + 1);
        else if (dy > 14.f) logScroll_ = std::max(0, logScroll_ - 1);
    } else if (tab_ == SettingsTab::ModeModAsi && (int)asiScripts_.size() > 4) {
        int maxSc = std::max(0, (int)asiScripts_.size() - 4);
        if (dy < -16.f) asiScroll_ = std::min(maxSc, asiScroll_ + 1);
        else if (dy > 16.f) asiScroll_ = std::max(0, asiScroll_ - 1);
    }
}

void SettingsScreen::handleTouchUp(Settings& settings) {
    if (scrubSliderIdx_ >= 0) {
        scrubSliderIdx_ = -1;
        if (scrubDirty_) {
            scrubDirty_ = false;
            settings.save();
        }
    }
}

SettingsCmd SettingsScreen::handleTap(float x, float y, SDL_Renderer* sdlRen, GameRegistry& games,
                                      Settings& settings, Updater& updater, AudioManager& audio,
                                      bool fullRam) {
    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return SettingsCmd::Back;

    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa == 1) return SettingsCmd::Back;
    if (fa == 2) {
        // Contextual X / Y footer tap
        if (tab_ == SettingsTab::Umum) {
            applyDefaults(settings, audio);
            return emitToast(L("Pengaturan dikembalikan ke default (Grove Emerald)",
                               "Settings restored to defaults (Grove Emerald)"),
                             SettingsCmd::ToastSuccess);
        }
        if (tab_ == SettingsTab::TampilanTema) {
            settings.theme = cycleTheme(settings.theme, 1);
            settings.save();
            return SettingsCmd::None;
        }
        if (tab_ == SettingsTab::AudioMusik) return activateAudio(5, 0, 0, settings, audio);
        if (tab_ == SettingsTab::PenyimpananByoa) return activateStorage(4, 0, games, settings, updater);
        if (tab_ == SettingsTab::PembaruanOtomatis) return activateOta(2, 1, games, settings, updater);
        if (tab_ == SettingsTab::DataLog) return activateDataLog(0, games, updater);
        if (tab_ == SettingsTab::ModeModAsi) return activateAsi((int)asiScripts_.size() + 1, 0, games, settings);
    }

    // Sidebar tap
    for (size_t i = 0; i < sidebarEntries_.size(); ++i) {
        if (ui::rectContains(sidebarEntries_[i].rect, x, y)) {
            inPanel_ = false;
            selectTab((SettingsTab)i, sdlRen, games, settings, updater, audio);
            return SettingsCmd::None;
        }
    }

    // Game slot switcher tap on Data & Log / Mode Mod (ASI)
    if ((tab_ == SettingsTab::DataLog || tab_ == SettingsTab::ModeModAsi) &&
        ui::rectContains(slotSwitcherRect_, x, y)) {
        cycleSlotGame(games, settings, 1);
        return SettingsCmd::None;
    }

    // About sub-tab tap
    if (tab_ == SettingsTab::TentangLisensi) {
        for (int i = 0; i < 3; ++i) {
            if (ui::rectContains(aboutTabRects_[i], x, y)) {
                inPanel_ = true;
                aboutView_ = i;
                return SettingsCmd::None;
            }
        }
    }

    // Panel control hits
    for (const PanelHit& ph : panelHits_) {
        if (ui::rectContains(ph.rect, x, y)) {
            inPanel_ = true;
            rowFocus_ = ph.row;
            colFocus_ = ph.col;
            switch (tab_) {
                case SettingsTab::Umum:
                    return activateUmum(ph.row, 1, games, settings, fullRam);
                case SettingsTab::TampilanTema:
                    return activateTema(ph.row, ph.col, 1, settings);
                case SettingsTab::AudioMusik:
                    return activateAudio(ph.row, ph.col, 0, settings, audio);
                case SettingsTab::PenyimpananByoa:
                    return activateStorage(ph.row, ph.col, games, settings, updater);
                case SettingsTab::PembaruanOtomatis:
                    return activateOta(ph.row, ph.col, games, settings, updater);
                case SettingsTab::DataLog:
                    return activateDataLog(ph.col, games, updater);
                case SettingsTab::ModeModAsi:
                    return activateAsi(ph.row, ph.col, games, settings);
                default:
                    break;
            }
        }
    }
    return SettingsCmd::None;
}

// ---------------------------------------------------------------- Rendering

void SettingsScreen::drawPanelHeader(Renderer& r, const char* title, const std::string& subtitle,
                                     const std::string& rightMeta) {
    r.text(title, kPanelX, 98.f, 24, kWhite, true);
    if (!subtitle.empty()) {
        r.textFit(subtitle, kPanelX, 126.f, 14, kMuted, 580.f);
    }
    if (!rightMeta.empty()) {
        r.text(rightMeta, kPanelRight, 102.f, 13, kMuted, false, HAlign::Right);
    }
}

void SettingsScreen::drawGameSlotSwitcher(Renderer& r, const DashCtx& ctx,
                                          const GameRegistry& games) {
    int total = BuiltinSlotCount(games);
    int idx = std::max(0, std::min(slotGame_, total - 1));
    std::string gTitle = (size_t)idx < games.count() ? games.def((size_t)idx).title : "CarlNX";

    char sbuf[64];
    std::snprintf(sbuf, sizeof(sbuf), "%s (%d/%d)", gTitle.c_str(), idx + 1, total);
    int tw = r.textWidth(sbuf, 14, true);
    float pillW = 14.f + 22.f + 6.f + 22.f + 10.f + tw + 16.f;
    SDL_FRect pill{kPanelRight - pillW, 86.f, pillW, 36.f};
    slotSwitcherRect_ = pill;

    r.fillRoundRect(pill, 10.f, Color(20, 28, 33, 224));
    r.strokeRoundRect(pill, 10.f, 1.f, Color(255, 255, 255, 36));

    auto keyCap = [&](const char* k, float kx) {
        SDL_FRect kc{kx, pill.y + 8.f, 22.f, 20.f};
        r.fillRoundRect(kc, 5.f, Color(255, 255, 255, 16));
        r.strokeRoundRect(kc, 5.f, 1.f, Color(255, 255, 255, 48));
        r.text(k, kc.x + 11.f, pill.y + 18.f, 11, kMuted, true, HAlign::Center);
    };
    keyCap("L", pill.x + 12.f);
    keyCap("R", pill.x + 40.f);
    r.text(sbuf, pill.x + 72.f, pill.y + 18.f, 14, kWhite, true);
    (void)ctx;
}

void SettingsScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    panelHits_.clear();
    slotSwitcherRect_ = {0, 0, 0, 0};

    // 1. Left Split-Screen Settings Sidebar (inactive items 100% borderless; ONLY active highlighted!)
    int otaCount = ctx.updater.availableCount();
    sidebarEntries_ = {
        {Icon::Gear,    L("Umum", "General"),               0, {}},
        {Icon::Palette, L("Tampilan & Tema", "Display & Theme"),    0, {}},
        {Icon::Music,   L("Audio & Musik", "Audio & Music"),      0, {}},
        {Icon::SdCard,  L("Penyimpanan & BYOA", "Storage & BYOA"), 0, {}},
        {Icon::Update,  L("Pembaruan Otomatis", "Automatic Updates"), otaCount, {}},
        {Icon::Log,     L("Data & Log", "Data & Logs"),         0, {}},
        {Icon::Gamepad, L("Mode Mod (ASI)", "Mod Mode (ASI)"),     0, {}},
        {Icon::Info,    L("Tentang & Lisensi", "About & License"),  0, {}},
    };
    ui::drawSettingsSidebar(r, ctx, L("PENGATURAN", "SETTINGS"), Icon::Gear, sidebarEntries_, (int)tab_, !inPanel_);

    // 2. Right Content Panel (strictly clipped above FooterBar!)
    {
        ui::ScopedClip clip(r, {314.f, ui::kTopBarH + 2.f, Renderer::W - 314.f,
                                ui::kFooterY - ui::kTopBarH - 4.f});
        switch (tab_) {
            case SettingsTab::Umum:              drawUmum(r, ctx); break;
            case SettingsTab::TampilanTema:      drawTema(r, ctx); break;
            case SettingsTab::AudioMusik:        drawAudio(r, ctx); break;
            case SettingsTab::PenyimpananByoa:   drawStorage(r, ctx); break;
            case SettingsTab::PembaruanOtomatis: drawOta(r, ctx); break;
            case SettingsTab::DataLog:           drawDataLog(r, ctx); break;
            case SettingsTab::ModeModAsi:        drawAsi(r, ctx); break;
            case SettingsTab::TentangLisensi:    drawAbout(r, ctx); break;
            case SettingsTab::Count:             break;
        }
    }

    // 3. TopBar Breadcrumb ("Beranda > Pengaturan > [Submenu]")
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), L("Pengaturan", "Settings"), tabTitle(tab_)};
    ui::drawTopBar(r, ctx, topBar_);

    // 4. FooterBar ("GPL-3.0 • version • Ganton Project")
    footerItems_.clear();
    if (tab_ == SettingsTab::PembaruanOtomatis && ctx.updater.isBusy()) {
        footerItems_.push_back({Btn::B, L("Batalkan Unduhan", "Cancel Download"), 1});
    } else {
        footerItems_.push_back({Btn::A, tab_ == SettingsTab::TentangLisensi ? L("Ganti Tab",
                                                                                "Switch Tab") : L("Pilih / Ubah",
                                                                                              "Select / Change"), 0});
        footerItems_.push_back({Btn::B, L("Kembali", "Back"), 1});
        if (tab_ == SettingsTab::Umum) {
            footerItems_.push_back({Btn::Y, L("Reset Default", "Reset Defaults"), 2});
        } else if (tab_ == SettingsTab::TampilanTema) {
            footerItems_.push_back({Btn::X, L("Pratinjau", "Preview"), 2});
        } else if (tab_ == SettingsTab::PembaruanOtomatis) {
            footerItems_.push_back({Btn::X, L("Cek Ulang", "Check Again"), 2});
        } else if (tab_ != SettingsTab::TentangLisensi) {
            footerItems_.push_back({Btn::X, L("Pindai Ulang", "Rescan"), 2});
        }
    }
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::SettingsGpl);
}

// ---------------------------------------------------------------- Submenu 1: Umum

void SettingsScreen::drawUmum(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Umum", "General"), L("Pengaturan dasar peluncur & perilaku sistem",
                                 "Basic launcher settings & system behaviour"));

    const SDL_FRect card{kPanelX, 152.f, kPanelW, 348.f};
    ui::drawGlassCard(r, ctx, card, 14.f);

    const char* const kLabels[6] = {
        L("Bahasa Antarmuka", "Interface Language"),
        L("Mode Peluncuran Default", "Default Launch Mode"),
        L("Buka Langsung ke Game Terakhir", "Open Last Game on Start"),
        L("Tampilkan Jam & Baterai", "Show Clock & Battery"),
        L("Getaran Navigasi (HD Rumble)", "Navigation Rumble (HD Rumble)"),
        L("Konfirmasi Sebelum Keluar", "Confirm Before Exit"),
    };

    const float rowH = card.h / 6.f;
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    for (int i = 0; i < 6; ++i) {
        SDL_FRect rowRc{card.x + 4.f, card.y + i * rowH, card.w - 8.f, rowH};
        panelHits_.push_back({i, 0, rowRc});

        bool foc = inPanel_ && rowFocus_ == i;
        if (foc) {
            r.fillRoundRect({rowRc.x + 6.f, rowRc.y + 4.f, rowRc.w - 12.f, rowRc.h - 8.f}, 9.f,
                            Color(pal.accent.r, pal.accent.g, pal.accent.b, 32));
            r.strokeRoundRect({rowRc.x + 6.f, rowRc.y + 4.f, rowRc.w - 12.f, rowRc.h - 8.f}, 9.f,
                              1.4f, pal.accent);
        }
        if (i > 0) {
            r.fillRect({card.x + 20.f, rowRc.y, card.w - 40.f, 1.f}, Color(255, 255, 255, 18));
        }

        float cy = rowRc.y + rowH * 0.5f;
        r.text(kLabels[i], card.x + 24.f, cy, 15, kWhite, foc);

        float rx = card.x + card.w - 24.f;
        if (i == 0) {
            const char* lstr = (ctx.settings.lang == i18n::Lang::EN) ? "English  >"
                                                                     : "Bahasa Indonesia  >";
            r.text(lstr, rx, cy, 15, kMuted, false, HAlign::Right);
        } else if (i == 1) {
            const char* mstr = ctx.fullRam ? "Title Override (Full RAM)  >"
                                           : L("Applet Mode (Tahan R!)  >", "Applet Mode (Hold R!)  >");
            r.text(mstr, rx, cy, 15, ctx.fullRam ? kMuted : kRed, !ctx.fullRam, HAlign::Right);
        } else if (i == 2) {
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.autoLaunchLast);
        } else if (i == 3) {
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.showClockBattery);
        } else if (i == 4) {
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.hdRumble);
        } else if (i == 5) {
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.confirmExit);
        }
    }
}

// ---------------------------------------------------------------- Submenu 2: Tampilan & Tema

void SettingsScreen::drawTema(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Tampilan & Tema", "Display & Theme"), L("Kustomisasi visual, warna aksen & efek kaca",
                                            "Visual style, accent color & glass effects"));
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // Top Card: Preset Warna Aksen (ONLY 3 official presets matching Mockup #6!)
    const SDL_FRect topCard{kPanelX, 152.f, kPanelW, 122.f};
    ui::drawGlassCard(r, ctx, topCard, 14.f);

    r.texture(ctx.icons.get(Icon::Palette), {topCard.x + 22.f, topCard.y + 18.f, 18.f, 18.f}, kMuted);
    r.text(L("Preset Warna Aksen", "Accent Color Presets"), topCard.x + 48.f, topCard.y + 27.f, 16, kWhite, true);

    struct PresetSpec {
        ThemeId id;
        const char* name;
        Color swA;
        Color swB;
    };
    const PresetSpec kPresets[3] = {
        {ThemeId::GroveGreen,  "Grove Emerald",  Color(38, 217, 108, 255), Color(38, 217, 108, 255)},
        {ThemeId::ViceNeon,    "Vice Neon",      Color(236, 72, 185, 255), Color(72, 218, 248, 255)},
        {ThemeId::StealthDark, L("Obsidian Murni",
                                 "Pure Obsidian"), Color(168, 178, 192, 255), Color(118, 128, 142, 255)},
    };

    const float pGap = 16.f;
    const float pW = (topCard.w - 44.f - 2.f * pGap) / 3.f;
    const float pH = 54.f;
    const float pY = topCard.y + 50.f;

    for (int i = 0; i < 3; ++i) {
        SDL_FRect prc{topCard.x + 22.f + i * (pW + pGap), pY, pW, pH};
        panelHits_.push_back({0, i, prc});

        bool active = (ctx.settings.theme == kPresets[i].id);
        bool foc = inPanel_ && rowFocus_ == 0 && colFocus_ == i;

        r.fillRoundRect(prc, 11.f,
                        active ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 38)
                               : Color(255, 255, 255, 13));
        if (foc) {
            ui::drawFocusRing(r, prc, 11.f, 1.f, ctx.settings.theme);
        } else {
            r.strokeRoundRect(prc, 11.f, active ? 1.5f : 1.f,
                              active ? pal.accent.withAlpha(0.85f) : Color(255, 255, 255, 32));
        }

        float cy = prc.y + pH * 0.5f;
        r.fillCircle(prc.x + 24.f, cy, 11.f, kPresets[i].swA);
        if (i == 1) {
            // Vice Neon split cyan accent dot
            r.fillCircle(prc.x + 28.f, cy + 3.f, 6.5f, kPresets[i].swB);
        }
        r.strokeRoundRect({prc.x + 13.f, cy - 11.f, 22.f, 22.f}, 11.f, 1.f,
                          Color(255, 255, 255, 95));

        std::string lbl = kPresets[i].name;
        if (active) lbl += L(" (Aktif)", " (Active)");
        r.textFit(lbl, prc.x + 46.f, cy, 14, kWhite, prc.w - 58.f, active);
    }

    // Bottom Card: Pengaturan Visual (5 rows)
    const SDL_FRect botCard{kPanelX, 290.f, kPanelW, 304.f};
    ui::drawGlassCard(r, ctx, botCard, 14.f);
    r.text(L("Pengaturan Visual", "Visual Settings"), botCard.x + 24.f, botCard.y + 27.f, 16, kWhite, true);

    const char* const kVisLabels[5] = {
        L("Efek Kaca (Glassmorphism)", "Glass Effect (Glassmorphism)"),
        L("Ambient Glow Latar", "Background Ambient Glow"),
        L("Animasi Transisi Layar", "Screen Transition Animations"),
        L("Skala Teks", "Text Size"),
        L("Overlay FPS SaltyNX", "SaltyNX FPS Overlay"),
    };

    const float listTop = botCard.y + 50.f;
    const float rowH = (botCard.h - 54.f) / 5.f;
    for (int i = 0; i < 5; ++i) {
        SDL_FRect rowRc{botCard.x + 4.f, listTop + i * rowH, botCard.w - 8.f, rowH};
        panelHits_.push_back({i + 1, 0, rowRc});

        bool foc = inPanel_ && rowFocus_ == (i + 1);
        if (foc) {
            r.fillRoundRect({rowRc.x + 6.f, rowRc.y + 3.f, rowRc.w - 12.f, rowRc.h - 6.f}, 8.f,
                            Color(pal.accent.r, pal.accent.g, pal.accent.b, 32));
            r.strokeRoundRect({rowRc.x + 6.f, rowRc.y + 3.f, rowRc.w - 12.f, rowRc.h - 6.f}, 8.f,
                              1.4f, pal.accent);
        }
        r.fillRect({botCard.x + 20.f, rowRc.y, botCard.w - 40.f, 1.f}, Color(255, 255, 255, 18));

        float cy = rowRc.y + rowH * 0.5f;
        r.text(kVisLabels[i], botCard.x + 24.f, cy, 15, kWhite, foc);

        float rx = botCard.x + botCard.w - 24.f;
        if (i == 0) ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.glassEffects);
        else if (i == 1) r.text(glowLabel(ctx.settings.ambientGlowPct), rx, cy, 15, kMuted, false, HAlign::Right);
        else if (i == 2) ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.transitionAnim);
        else if (i == 3) r.text(textScaleLabel(ctx.settings.textScalePct), rx, cy, 15, kMuted, false, HAlign::Right);
        else if (i == 4) ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.saltyOverlay);
    }
}

// ---------------------------------------------------------------- Submenu 3: Audio & Musik

void SettingsScreen::drawAudio(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Audio & Musik",
                         "Audio & Music"), L("Volume, musik latar, cover album & folder musik",
                                          "Volume, background music, album art & music folders"));
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    const SDL_FRect topCard{kPanelX, 152.f, kPanelW, 270.f};
    ui::drawGlassCard(r, ctx, topCard, 14.f);

    const char* const kAudLabels[5] = {
        L("Musik Latar di Beranda (Menu BGM)", "Menu Background Music (BGM)"),
        L("Volume Musik Latar (BGM)", "Background Music Volume (BGM)"),
        L("Volume Pemutar User Tracks", "User Tracks Player Volume"),
        L("Volume Efek Suara Navigasi UI", "UI Navigation Sound Volume"),
        L("Unduh Otomatis Cover Album", "Auto-Download Album Art"),
    };

    const float rowH = topCard.h / 5.f;
    for (int i = 0; i < 5; ++i) {
        SDL_FRect rowRc{topCard.x + 4.f, topCard.y + i * rowH, topCard.w - 8.f, rowH};
        panelHits_.push_back({i, 0, rowRc});

        bool foc = inPanel_ && rowFocus_ == i;
        if (foc) {
            r.fillRoundRect({rowRc.x + 6.f, rowRc.y + 4.f, rowRc.w - 12.f, rowRc.h - 8.f}, 9.f,
                            Color(pal.accent.r, pal.accent.g, pal.accent.b, 32));
            r.strokeRoundRect({rowRc.x + 6.f, rowRc.y + 4.f, rowRc.w - 12.f, rowRc.h - 8.f}, 9.f,
                              1.4f, pal.accent);
        }
        if (i > 0) {
            r.fillRect({topCard.x + 20.f, rowRc.y, topCard.w - 40.f, 1.f}, Color(255, 255, 255, 18));
        }

        float cy = rowRc.y + rowH * 0.5f;
        r.text(kAudLabels[i], topCard.x + 24.f, cy, 15, kWhite, foc);

        float rx = topCard.x + topCard.w - 24.f;
        if (i == 0) {
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.bgmEnabled);
        } else if (i == 4) {
            const float note = (float)r.textWidth(kAudLabels[i], 15, foc);
            r.textFit(L("Mengirim nama artis, judul & album ke MusicBrainz", "Sends artist, title & album names to MusicBrainz"),
                      topCard.x + 24.f + note + 18.f, cy, 12, kDim, rx - 64.f - (topCard.x + 24.f + note + 18.f));
            ui::drawToggleSwitch(r, ctx, rx, cy, ctx.settings.autoAlbumArt);
        } else {
            int val = (i == 1) ? ctx.settings.bgmVolume
                               : (i == 2 ? ctx.settings.playerVolume : ctx.settings.uiSfxVolume);
            char pbuf[16];
            std::snprintf(pbuf, sizeof(pbuf), "%d%%", val);
            r.text(pbuf, rx, cy, 14, pal.accentSoft, true, HAlign::Right);

            SDL_FRect bar{rx - 54.f - 190.f, cy - 5.f, 190.f, 10.f};
            audioSliderRects_[i - 1] = bar;
            r.fillRoundRect(bar, 5.f, Color(255, 255, 255, 26));
            float fw = bar.w * (val / 100.f);
            if (fw > 2.f) {
                r.fillRoundRect({bar.x, bar.y, std::max(10.f, fw), bar.h}, 5.f, pal.accent);
            }
            r.fillCircle(bar.x + fw, cy, 7.f, kWhite);
        }
    }

    // Bottom Card: music folders & quick actions
    const SDL_FRect botCard{kPanelX, 436.f, kPanelW, 218.f};
    ui::drawGlassCard(r, ctx, botCard, 14.f);
    r.texture(ctx.icons.get(Icon::Music), {botCard.x + 22.f, botCard.y + 17.f, 20.f, 20.f}, pal.accentSoft);
    r.text(L("Folder Musik", "Music Folders"), botCard.x + 50.f, botCard.y + 27.f, 16, kWhite, true);
    r.text("MP3, FLAC, OGG, WAV, OPUS", botCard.x + botCard.w - 24.f, botCard.y + 27.f, 13, kDim, false, HAlign::Right);

    for (int i = 0; i < 2; ++i) {
        const MusicSource src = (MusicSource)i;
        const float y = botCard.y + 60.f + i * 47.f;
        const int n = (int)ctx.audio.tracks(src).size();
        r.text(i == 0 ? L("Musik Peluncur (musik latar)", "Launcher Music (background music)")
                      : L("User Tracks (radio CarlNX)", "User Tracks (CarlNX radio)"), botCard.x + 24.f, y, 14, kWhite);
        r.textFit(ctx.audio.stats(src).folder, botCard.x + 24.f, y + 20.f, 13, kMuted, botCard.w - 200.f);
        char cnt[48];
        std::snprintf(cnt, sizeof(cnt), L("%d Lagu", "%d Songs"), n);
        ui::drawBadgePill(r, botCard.x + botCard.w - 22.f, y + 9.f, cnt,
                          n > 0 ? ui::BadgeTone::Emerald : ui::BadgeTone::Neutral, ctx.settings.theme, 12, false, nullptr,
                          Icon::Check, HAlign::Right);
    }

    const float btnW = (botCard.w - 48.f - 16.f) * 0.5f;
    SDL_FRect b1{botCard.x + 24.f, botCard.y + 160.f, btnW, 44.f};
    SDL_FRect b2{b1.x + btnW + 16.f, b1.y, btnW, 44.f};
    panelHits_.push_back({5, 0, b1});
    panelHits_.push_back({5, 1, b2});
    ui::drawPrimaryButton(r, ctx, b1, L("Pindai Folder Musik", "Scan Music Folders"),
                          inPanel_ && rowFocus_ == 5 && colFocus_ == 0, Icon::Count, Btn::X);
    ui::drawSecondaryButton(r, ctx, b2, L("Buka Pemutar Musik", "Open Music Player"),
                            inPanel_ && rowFocus_ == 5 && colFocus_ == 1, Icon::Music);
}

// ---------------------------------------------------------------- Submenu 4: Penyimpanan & BYOA

void SettingsScreen::drawStorage(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Penyimpanan & BYOA", "Storage & BYOA"), ctx.settings.byoaDir);
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // Top Card: Penyimpanan microSD (sdmc:/) — Exact match to Mockup #2
    const SDL_FRect topCard{kPanelX, 152.f, kPanelW, 134.f};
    ui::drawGlassCard(r, ctx, topCard, 14.f);

    r.texture(ctx.icons.get(Icon::SdCard), {topCard.x + 22.f, topCard.y + 18.f, 20.f, 20.f}, kMuted);
    r.text(L("Penyimpanan microSD (sdmc:/)",
             "microSD Storage (sdmc:/)"), topCard.x + 48.f, topCard.y + 28.f, 16, kWhite, true);

    double totalGB = ctx.status.sdTotalGB > 0.1 ? ctx.status.sdTotalGB : 64.0;
    double freeGB  = ctx.status.sdFreeGB >= 0.0 ? ctx.status.sdFreeGB : 0.0;
    double usedGB  = std::max(0.0, totalGB - freeGB);
    char sdSub[128];
    std::snprintf(sdSub, sizeof(sdSub), L("%.1f GB / %.1f GB terpakai  \xE2\x80\xA2  %.1f GB tersedia",
                                          "%.1f GB / %.1f GB used  \xE2\x80\xA2  %.1f GB available"),
                  usedGB, totalGB, freeGB);
    r.text(sdSub, topCard.x + 22.f, topCard.y + 54.f, 13, kMuted);

    // Emerald storage bar
    SDL_FRect bar{topCard.x + 22.f, topCard.y + 72.f, topCard.w - 44.f, 10.f};
    r.fillRoundRect(bar, 5.f, Color(255, 255, 255, 22));
    float frac = (float)std::max(0.02, std::min(1.0, usedGB / std::max(0.1, totalGB)));
    r.fillRoundRect({bar.x, bar.y, bar.w * frac, bar.h}, 5.f, pal.accent);

    // 3 size badges below bar
    float bx = topCard.x + 22.f;
    const float by = topCard.y + 106.f;
    SDL_FRect p1 = ui::drawBadgePill(r, bx, by, L("Aset BYOA: ", "BYOA assets: ") + fmtBytesHuman(byoaBytes_),
                                     ui::BadgeTone::Neutral, ctx.settings.theme, 12, false,
                                     &ctx.icons, Icon::Folder);
    bx += p1.w + 10.f;
    SDL_FRect p2 = ui::drawBadgePill(r, bx, by, L("Save & Backup: ", "Saves & Backup: ") + fmtBytesHuman(saveBytes_),
                                     ui::BadgeTone::Neutral, ctx.settings.theme, 12, false,
                                     &ctx.icons, Icon::SdCard);
    bx += p2.w + 10.f;
    ui::drawBadgePill(r, bx, by, "Cache: " + fmtBytesHuman(cacheBytes_),
                      ui::BadgeTone::Neutral, ctx.settings.theme, 12, false,
                      &ctx.icons, Icon::Trash);

    // Bottom Card: BYOA, Loader ASI, Save & Dual Buttons
    const SDL_FRect botCard{kPanelX, 300.f, kPanelW, 348.f};
    ui::drawGlassCard(r, ctx, botCard, 14.f);

    struct PathRow {
        const char* title;
        std::string path;
    };
    const PathRow rows[3] = {
        {L("Direktori Aset BYOA", "BYOA Assets Folder"), ctx.settings.byoaDir},
        {L("Direktori Loader ASI", "ASI Loader Folder"), ctx.settings.asiDir},
        {L("Folder Save & Profil", "Saves & Profile Folder"), ctx.settings.byoaDir + "/user"},
    };

    float y = botCard.y + 10.f;
    const float rH = 62.f;
    for (int i = 0; i < 3; ++i) {
        SDL_FRect rrc{botCard.x + 12.f, y, botCard.w - 24.f, rH};
        bool foc = inPanel_ && rowFocus_ == i;
        if (foc) {
            r.fillRoundRect(rrc, 9.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 28));
            r.strokeRoundRect(rrc, 9.f, 1.3f, pal.accent);
        }
        if (i > 0) {
            r.fillRect({botCard.x + 22.f, y, botCard.w - 44.f, 1.f}, Color(255, 255, 255, 18));
        }

        r.text(rows[i].title, botCard.x + 24.f, y + 21.f, 15, kWhite, true);
        r.textFit(rows[i].path, botCard.x + 24.f, y + 43.f, 13, kMuted, 620.f);

        if (i == 0) {
            SDL_FRect btn{botCard.x + botCard.w - 152.f, y + 14.f, 130.f, 34.f};
            panelHits_.push_back({0, 0, btn});
            ui::drawSecondaryButton(r, ctx, btn, L("Ubah Jalur", "Change Path"), foc, Icon::Folder, Btn::None, 8.f);
        } else if (i == 1) {
            panelHits_.push_back({1, 0, rrc});
            ui::drawBadgePill(r, botCard.x + botCard.w - 22.f, y + rH * 0.5f,
                              asiDetected_ ? L("TERDETEKSI", "DETECTED") : L("BELUM ADA", "MISSING"),
                              asiDetected_ ? ui::BadgeTone::Emerald : ui::BadgeTone::Neutral,
                              ctx.settings.theme, 11, false, nullptr, Icon::Check, HAlign::Right);
        } else if (i == 2) {
            SDL_FRect btn{botCard.x + botCard.w - 178.f, y + 14.f, 156.f, 34.f};
            panelHits_.push_back({2, 0, btn});
            ui::drawSecondaryButton(r, ctx, btn, L("Cadangkan Save",
                                                   "Back Up Saves"), foc, Icon::SdCard, Btn::None, 8.f);
        }
        y += rH;
    }

    // Row 3: Auto-Backup Save Sebelum Launch
    r.fillRect({botCard.x + 22.f, y, botCard.w - 44.f, 1.f}, Color(255, 255, 255, 18));
    SDL_FRect autoRc{botCard.x + 12.f, y + 4.f, botCard.w - 24.f, 48.f};
    panelHits_.push_back({3, 0, autoRc});
    if (inPanel_ && rowFocus_ == 3) {
        r.fillRoundRect(autoRc, 9.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 28));
        r.strokeRoundRect(autoRc, 9.f, 1.3f, pal.accent);
    }
    r.text(L("Auto-Backup Save Sebelum Launch",
             "Auto-Backup Saves Before Launch"), botCard.x + 24.f, autoRc.y + 24.f, 15, kWhite,
           inPanel_ && rowFocus_ == 3);
    ui::drawToggleSwitch(r, ctx, botCard.x + botCard.w - 22.f, autoRc.y + 24.f,
                         ctx.settings.autoBackupSave);

    // Bottom Dual Action Buttons (Primary solid emerald + Secondary dark glass)
    const float btnY = botCard.y + botCard.h - 58.f;
    const float leftBtnW = 468.f;
    const float rightBtnW = botCard.w - 44.f - leftBtnW - 14.f;
    SDL_FRect bRescan{botCard.x + 22.f, btnY, leftBtnW, 44.f};
    SDL_FRect bClean{bRescan.x + leftBtnW + 14.f, btnY, rightBtnW, 44.f};
    panelHits_.push_back({4, 0, bRescan});
    panelHits_.push_back({4, 1, bClean});

    ui::drawPrimaryButton(r, ctx, bRescan, L("Pindai Ulang BYOA", "Rescan BYOA"),
                          inPanel_ && rowFocus_ == 4 && colFocus_ == 0, Icon::Count, Btn::X, 10.f);
    ui::drawSecondaryButton(r, ctx, bClean, L("Bersihkan Cache", "Clear Cache"),
                            inPanel_ && rowFocus_ == 4 && colFocus_ == 1, Icon::Trash, Btn::None,
                            10.f);
}

// ---------------------------------------------------------------- Submenu 5: Pembaruan Otomatis

void SettingsScreen::drawOta(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Pembaruan Otomatis",
                         "Automatic Updates"), "", L("Verifikasi SHA-256  \xE2\x80\xA2  Strictly BYOA",
                         "SHA-256 Verified  \xE2\x80\xA2  Strictly BYOA"));
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    UpdateProgress prog;
    std::vector<UpdateItem> items;
    ctx.updater.snapshot(prog, items);
    if (!items.empty()) {
        otaSelectedComponent_ = std::max(0, std::min(otaSelectedComponent_, (int)items.size() - 1));
    } else {
        otaSelectedComponent_ = 0;
    }

    // 1. Top Controls Card (2 rows: Cek Pembaruan Otomatis + Saluran Rilis)
    const SDL_FRect ctrlCard{kPanelX, 128.f, kPanelW, 96.f};
    ui::drawGlassCard(r, ctx, ctrlCard, 12.f);

    for (int i = 0; i < 2; ++i) {
        SDL_FRect rrc{ctrlCard.x + 6.f, ctrlCard.y + i * 48.f, ctrlCard.w - 12.f, 48.f};
        panelHits_.push_back({i, 0, rrc});
        bool foc = inPanel_ && rowFocus_ == i;
        if (foc) {
            r.fillRoundRect({rrc.x + 4.f, rrc.y + 3.f, rrc.w - 8.f, rrc.h - 6.f}, 8.f,
                            Color(pal.accent.r, pal.accent.g, pal.accent.b, 30));
            r.strokeRoundRect({rrc.x + 4.f, rrc.y + 3.f, rrc.w - 8.f, rrc.h - 6.f}, 8.f, 1.3f,
                              pal.accent);
        }
        if (i == 1) {
            r.fillRect({ctrlCard.x + 20.f, rrc.y, ctrlCard.w - 40.f, 1.f}, Color(255, 255, 255, 18));
        }
        float cy = rrc.y + 24.f;
        if (i == 0) {
            r.text(L("Cek Pembaruan Otomatis",
                     "Check for Updates Automatically"), ctrlCard.x + 22.f, cy, 15, kWhite, foc);
            ui::drawToggleSwitch(r, ctx, ctrlCard.x + ctrlCard.w - 22.f, cy, ctx.settings.autoCheckOta);
        } else {
            r.text(L("Saluran Rilis", "Release Channel"), ctrlCard.x + 22.f, cy, 15, kWhite, foc);
            r.text(ctx.settings.releaseChannelBeta ? L("Beta (Aktif)  >", "Beta (Active)  >") : L("Stabil (Aktif)  >",
                                                                           "Stable (Active)  >"),
                   ctrlCard.x + ctrlCard.w - 22.f, cy, 15, kMuted, false, HAlign::Right);
        }
    }

    // 2. Featured Component Update Card (exact match to Mockup #5 + fixed per-item OTA status!)
    const SDL_FRect featCard{kPanelX, 238.f, kPanelW, 198.f};
    ui::drawGlassCard(r, ctx, featCard, 14.f);

    const UpdateItem* sel = items.empty() ? nullptr : &items[(size_t)otaSelectedComponent_];

    // Monogram emblem box (CNX / LNX / HUB / 3DX / RBN)
    const char* mono = "HUB";
    if (sel) {
        if (sel->id == "carlnx") mono = "CNX";
        else if (sel->id == "gta3") mono = "LNX";
        else if (sel->id == "super3dxplus_nx") mono = "3DX";
        else if (sel->id == "reborn3dxplus") mono = "RBN";
    }
    SDL_FRect badgeBox{featCard.x + 20.f, featCard.y + 18.f, 52.f, 52.f};
    r.fillRoundRect(badgeBox, 13.f, Color(26, 152, 82, 240));
    r.strokeRoundRect(badgeBox, 13.f, 1.f, pal.accentSoft.withAlpha(0.65f));
    r.text(mono, badgeBox.x + 26.f, badgeBox.y + 26.f, 17, kWhite, true, HAlign::Center);

    std::string featTitle = L("Memuat Manifest Rilis GitHub...", "Loading GitHub Release Manifest...");
    std::string featSub   = L("Tekan Cek Ulang untuk menyegarkan status komponen.",
                              "Press Check Again to refresh component status.");
    std::string primaryBtnLbl = L("Cek Sekarang", "Check Now");
    bool primaryActionable = true;

    if (sel) {
        featTitle = sel->title;
        if (!sel->remoteVersion.empty()) {
            featTitle += " v" + stripV(sel->remoteVersion);
            if (!sel->channel.empty()) featTitle += " " + sel->channel;
        } else if (!sel->localVersion.empty()) {
            featTitle += " v" + stripV(sel->localVersion);
        }

        std::string pkgNames;
        for (size_t ai = 0; ai < sel->artifacts.size(); ++ai) {
            if (ai > 0) pkgNames += " + ";
            pkgNames += sel->artifacts[ai].name;
        }

        // Fixed per-component status summary (never misleads when item is NotInstalled / BELUM ADA!)
        switch (sel->state) {
            case UpdateItemState::UpdateAvailable:
                featSub = L("Pembaruan tersedia  \xE2\x80\xA2  Paket BYOA-safe: ",
                            "Update available  \xE2\x80\xA2  BYOA-safe package: ") +
                          (pkgNames.empty() ? std::string(".nro") : pkgNames);
                primaryBtnLbl = L("Perbarui Sekarang", "Update Now");
                break;
            case UpdateItemState::NotInstalled:
                featSub = L("Belum terpasang di SD  \xE2\x80\xA2  Paket BYOA-safe: ",
                            "Not installed on SD  \xE2\x80\xA2  BYOA-safe package: ") +
                          (pkgNames.empty() ? std::string(".nro") : pkgNames);
                primaryBtnLbl = L("Pasang Sekarang", "Install Now");
                break;
            case UpdateItemState::RestartRequired:
                featSub = L("Biner GantonLauncher baru siap dimuat ulang.",
                            "The new GantonLauncher binary is ready to load.");
                primaryBtnLbl = L("Muat Ulang Hub", "Restart Hub");
                break;
            case UpdateItemState::UpToDate:
                featSub = L("Terpasang v", "Installed v") + stripV(sel->localVersion) +
                          L(" (Sudah versi terbaru)  \xE2\x80\xA2  BYOA-safe",
                            " (Up to date)  \xE2\x80\xA2  BYOA-safe");
                primaryBtnLbl = L("Sudah Versi Terbaru", "Up to Date");
                primaryActionable = false;
                break;
            case UpdateItemState::NoRelease:
                featSub = L("Slot ini belum memiliki rilis biner publik (Segera Hadir).",
                            "This slot has no public binary release yet (Coming Soon).");
                primaryBtnLbl = L("Segera Hadir", "Coming Soon");
                primaryActionable = false;
                break;
        }
    }

    r.textFit(featTitle, badgeBox.x + 66.f, featCard.y + 32.f, 19, kWhite, featCard.w - 110.f, true);
    r.textFit(featSub, badgeBox.x + 66.f, featCard.y + 56.f, 13, kMuted, featCard.w - 110.f);

    // Changelog OR Live Download/Verify Progress
    if (prog.busy || prog.phase == UpdatePhase::Error) {
        SDL_FRect pBar{featCard.x + 20.f, featCard.y + 88.f, featCard.w - 40.f, 12.f};
        r.fillRoundRect(pBar, 6.f, Color(255, 255, 255, 24));

        if (prog.phase == UpdatePhase::Error) {
            r.fillRoundRect(pBar, 6.f, kRed.withAlpha(0.75f));
            std::string errLine = L("Gagal memeriksa/mengunduh OTA: ", "Update check/download failed: ") +
                                  (prog.detail.empty() ? std::string(L("Periksa koneksi Wi-Fi / DNS",
                                                                       "Check your Wi-Fi / DNS connection"))
                                                       : prog.detail);
            r.textFit(errLine, pBar.x, pBar.y + 26.f, 13, kRed, pBar.w, true);
        } else if (prog.phase == UpdatePhase::Downloading && prog.bytesTotal > 0) {
            float frac = (float)std::max(0.02, std::min(1.0, (double)prog.bytesNow / (double)prog.bytesTotal));
            r.fillRoundRect({pBar.x, pBar.y, pBar.w * frac, pBar.h}, 6.f, pal.accent);
            char dlBuf[128];
            std::snprintf(dlBuf, sizeof(dlBuf), L("Mengunduh %s (%s / %s)  %s", "Downloading %s (%s / %s)  %s"),
                          prog.currentFile.c_str(), fmtBytesHuman(prog.bytesNow).c_str(),
                          fmtBytesHuman(prog.bytesTotal).c_str(), fmtSpeed(prog.speedBps).c_str());
            r.textFit(dlBuf, pBar.x, pBar.y + 26.f, 13, pal.accentSoft, pBar.w, true);
        } else {
            float seg = pBar.w * 0.30f;
            float pos = 0.5f + 0.5f * std::sin(ctx.time * 4.0f);
            r.fillRoundRect({pBar.x + (pBar.w - seg) * pos, pBar.y, seg, pBar.h}, 6.f,
                            prog.phase == UpdatePhase::Verifying ? kAmber : pal.accent);
            const char* ptxt = (prog.phase == UpdatePhase::Verifying)
                                   ? L("Memverifikasi SHA-256 & menerapkan pembaruan atomik...",
                                       "Verifying SHA-256 & applying the update atomically...")
                                   : L("Menghubungi GitHub Releases...", "Contacting GitHub Releases...");
            r.text(ptxt, pBar.x, pBar.y + 26.f, 13, kWhite, true);
        }
    } else {
        std::string notes = (sel && !sel->changelog.empty())
                                ? ("\xE2\x80\xA2  " + sel->changelog)
                                : L("\xE2\x80\xA2  Pembaruan diverifikasi wajib dengan SHA-256 sebelum mengganti file .nro di kartu SD.",
                                    "\xE2\x80\xA2  Every update must pass SHA-256 verification before replacing a .nro on the SD card.");
        drawWrappedLines(r, notes, featCard.x + 22.f, featCard.y + 92.f, 21.f, 13,
                         kWhite.withAlpha(0.88f), featCard.w - 44.f, 2);
    }

    const float bY = featCard.y + featCard.h - 54.f;
    SDL_FRect bMain{featCard.x + 20.f, bY, 616.f, 40.f};
    SDL_FRect bCheck{bMain.x + bMain.w + 14.f, bY, featCard.w - 40.f - bMain.w - 14.f, 40.f};
    panelHits_.push_back({2, 0, bMain});
    panelHits_.push_back({2, 1, bCheck});

    if (primaryActionable) {
        ui::drawPrimaryButton(r, ctx, bMain, primaryBtnLbl,
                              inPanel_ && rowFocus_ == 2 && colFocus_ == 0, Icon::Count, Btn::None,
                              9.f);
    } else {
        ui::drawSecondaryButton(r, ctx, bMain, primaryBtnLbl,
                                inPanel_ && rowFocus_ == 2 && colFocus_ == 0, Icon::Check,
                                Btn::None, 9.f);
    }
    ui::drawSecondaryButton(r, ctx, bCheck, L("Cek Ulang", "Check Again"),
                            inPanel_ && rowFocus_ == 2 && colFocus_ == 1, Icon::Count, Btn::None,
                            9.f);

    // 3. Komponen Lainnya List
    r.text(L("Komponen Lainnya", "Other Components"), kPanelX, 452.f, 13, kMuted, true);

    const SDL_FRect listCard{kPanelX, 468.f, kPanelW, 184.f};
    ui::drawGlassCard(r, ctx, listCard, 12.f);

    if (items.empty()) {
        r.text(L("Memuat daftar komponen dari manifest...",
                 "Loading the component list from the manifest..."), listCard.x + 22.f,
               listCard.y + listCard.h * 0.5f, 14, kMuted);
    } else {
        // Launcher + the OTA-managed games; the list never scrolls, so every item gets a row.
        const float rH = listCard.h / (float)items.size();
        for (size_t i = 0; i < items.size(); ++i) {
            const UpdateItem& it = items[i];
            SDL_FRect rrc{listCard.x + 6.f, listCard.y + i * rH, listCard.w - 12.f, rH};
            panelHits_.push_back({3 + (int)i, 0, rrc});

            bool foc = inPanel_ && rowFocus_ == (3 + (int)i);
            bool activeComp = ((int)i == otaSelectedComponent_);
            if (foc) {
                r.fillRoundRect({rrc.x + 4.f, rrc.y + 2.f, rrc.w - 8.f, rrc.h - 4.f}, 8.f,
                                Color(pal.accent.r, pal.accent.g, pal.accent.b, 34));
                r.strokeRoundRect({rrc.x + 4.f, rrc.y + 2.f, rrc.w - 8.f, rrc.h - 4.f}, 8.f,
                                  1.3f, pal.accent);
            } else if (activeComp) {
                r.fillRoundRect({rrc.x + 4.f, rrc.y + 2.f, rrc.w - 8.f, rrc.h - 4.f}, 8.f,
                                Color(255, 255, 255, 11));
            }
            if (i > 0) {
                r.fillRect({listCard.x + 20.f, rrc.y, listCard.w - 40.f, 1.f},
                           Color(255, 255, 255, 16));
            }

            float cy = rrc.y + rH * 0.5f;
            std::string name = it.title;
            if (it.isLauncher) name += " v" GL_VERSION_STR " [HUB]";
            else if (!it.localVersion.empty()) name += " (v" + stripV(it.localVersion) + ")";
            r.textFit(name, listCard.x + 22.f, cy, 14, kWhite, 620.f, activeComp || foc);

            const char* bTxt = L("SEGERA HADIR", "COMING SOON");
            ui::BadgeTone bTone = ui::BadgeTone::Amber;
            switch (it.state) {
                case UpdateItemState::UpdateAvailable:
                    bTxt = "UPDATE";
                    bTone = ui::BadgeTone::SolidEmerald;
                    break;
                case UpdateItemState::RestartRequired:
                    bTxt = L("SIAP RESTART", "RESTART READY");
                    bTone = ui::BadgeTone::Amber;
                    break;
                case UpdateItemState::UpToDate:
                    bTxt = L("TERBARU", "UP TO DATE");
                    bTone = ui::BadgeTone::Emerald;
                    break;
                case UpdateItemState::NotInstalled:
                    bTxt = L("BELUM ADA", "MISSING");
                    bTone = ui::BadgeTone::Amber;
                    break;
                case UpdateItemState::NoRelease:
                    bTxt = L("SEGERA HADIR", "COMING SOON");
                    bTone = ui::BadgeTone::Neutral;
                    break;
            }
            ui::drawBadgePill(r, listCard.x + listCard.w - 20.f, cy, bTxt, bTone,
                              ctx.settings.theme, 11, false, nullptr, Icon::Check, HAlign::Right);
        }
    }
}

// ---------------------------------------------------------------- Submenu 6: Data & Log

void SettingsScreen::drawDataLog(Renderer& r, const DashCtx& ctx) {
    if (ctx.games.count() == 0) return;
    int idx = std::max(0, std::min(slotGame_, (int)ctx.games.count() - 1));
    const GameDef& d = ctx.games.def((size_t)idx);
    const GameState& st = ctx.games.state((size_t)idx);
    const std::string installDir = ctx.games.activeDir((size_t)idx);
    const std::string& mainNro = ctx.games.mainNro((size_t)idx);

    drawPanelHeader(r, L("Data & Log", "Data & Logs"), installDir);
    drawGameSlotSwitcher(r, ctx, ctx.games);

    // Left Card: Kesehatan Folder BYOA (exact match to Mockup #4)
    const SDL_FRect leftCard{kPanelX, 152.f, 424.f, 496.f};
    ui::drawGlassCard(r, ctx, leftCard, 14.f);

    r.texture(ctx.icons.get(Icon::Folder), {leftCard.x + 20.f, leftCard.y + 18.f, 20.f, 20.f}, kMuted);
    r.text(L("Kesehatan Folder BYOA", "BYOA Folder Health"), leftCard.x + 48.f, leftCard.y + 28.f, 16, kWhite, true);
    r.textFit(installDir, leftCard.x + 20.f, leftCard.y + 52.f, 13, kMuted, leftCard.w - 40.f);

    float ry = leftCard.y + 82.f;
    const float rStride = 36.f;

    auto drawHealthItem = [&](const std::string& label, const char* statusTxt, ui::BadgeTone tone,
                              bool withCheck) {
        if (ry > leftCard.y + leftCard.h - 74.f) return;
        int lw = r.text(label, leftCard.x + 20.f, ry, 14, kWhite);
        SDL_FRect pill = ui::drawBadgePill(r, leftCard.x + leftCard.w - 20.f, ry, statusTxt, tone,
                                           ctx.settings.theme, 11, false,
                                           withCheck ? &ctx.icons : nullptr, Icon::Check,
                                           HAlign::Right);
        drawDottedLeader(r, leftCard.x + 28.f + lw, pill.x - 10.f, ry);
        ry += rStride;
    };

    drawHealthItem(mainNro.empty() ? std::string(".nro") : fileNameOf(mainNro),
                   st.vanillaPresent ? "OK" : (d.futureSlot ? L("SEGERA", "SOON") : L("HILANG", "MISSING")),
                   st.vanillaPresent ? ui::BadgeTone::Emerald
                                     : (d.futureSlot ? ui::BadgeTone::Neutral : ui::BadgeTone::Red),
                   st.vanillaPresent);

    if (ctx.games.hasModMode((size_t)idx)) {
        drawHealthItem("CarlNX-ASI.nro", st.moddedPresent ? "OK" : L("OPSIONAL", "OPTIONAL"),
                       st.moddedPresent ? ui::BadgeTone::Emerald : ui::BadgeTone::Neutral,
                       st.moddedPresent);
        drawHealthItem("gta_sa.elf.symbols.txt", st.symbolsPresent ? "OK" : L("OPSIONAL", "OPTIONAL"),
                       st.symbolsPresent ? ui::BadgeTone::Emerald : ui::BadgeTone::Neutral,
                       st.symbolsPresent);
    }

    for (const DirCheck& dc : st.dirs) {
        drawHealthItem(dc.name, dc.ok ? "OK" : (dc.informational ? L("OPSIONAL", "OPTIONAL") : L("HILANG", "MISSING")),
                       dc.ok ? ui::BadgeTone::Emerald
                             : (dc.informational ? ui::BadgeTone::Neutral : ui::BadgeTone::Red),
                       dc.ok);
    }

    SDL_FRect bRescan{leftCard.x + 20.f, leftCard.y + leftCard.h - 56.f, leftCard.w - 40.f, 40.f};
    panelHits_.push_back({0, 0, bRescan});
    ui::drawSecondaryButton(r, ctx, bRescan, L("Pindai Ulang", "Rescan"), inPanel_ && colFocus_ == 0,
                            Icon::Count, Btn::X, 9.f);

    // Right Card: carlnx.log (baris terakhir) + Ekspor ke Downloads & Salin Ringkasan
    const SDL_FRect rightCard{leftCard.x + leftCard.w + 18.f, 152.f,
                              kPanelW - leftCard.w - 18.f, 496.f};
    ui::drawGlassCard(r, ctx, rightCard, 14.f);

    r.texture(ctx.icons.get(Icon::Log), {rightCard.x + 20.f, rightCard.y + 18.f, 20.f, 20.f}, kMuted);
    std::string logTitle = d.logFile.empty() ? L("Log Sesi (Tidak Tersedia)", "Session Log (Not Available)")
                                             : (fileNameOf(d.logFile) + L(" (baris terakhir)", " (last lines)"));
    r.textFit(logTitle, rightCard.x + 48.f, rightCard.y + 28.f, 16, kWhite, rightCard.w - 68.f, true);

    const SDL_FRect termBox{rightCard.x + 18.f, rightCard.y + 52.f, rightCard.w - 36.f, 372.f};
    r.fillRoundRect(termBox, 10.f, Color(6, 11, 15, 236));
    r.strokeRoundRect(termBox, 10.f, 1.f, Color(255, 255, 255, 24));

    {
        ui::ScopedClip logClip(r, {termBox.x + 8.f, termBox.y + 8.f, termBox.w - 16.f, termBox.h - 16.f});
        if (d.logFile.empty()) {
            r.text(L("Slot game ini tidak memakai file log diagnostik.",
                     "This game slot does not use a diagnostic log file."),
                   termBox.x + termBox.w * 0.5f, termBox.y + termBox.h * 0.5f, 13, kMuted, false,
                   HAlign::Center);
        } else if (logLines_.empty()) {
            r.text(L("Log belum ditemukan di kartu SD.",
                     "No log found on the SD card yet."), termBox.x + termBox.w * 0.5f,
                   termBox.y + termBox.h * 0.46f, 14, kWhite, true, HAlign::Center);
            r.textFit(d.logFile, termBox.x + termBox.w * 0.5f, termBox.y + termBox.h * 0.55f, 12,
                      kMuted, termBox.w - 32.f, false, HAlign::Center);
        } else {
            const int vis = 14;
            int start = std::max(0, std::min(logScroll_, std::max(0, (int)logLines_.size() - vis)));
            int end = std::min((int)logLines_.size(), start + vis);
            float ly = termBox.y + 22.f;
            for (int i = start; i < end; ++i) {
                Color lc(204, 218, 228, 255);
                if (logLines_[i].find("CRASH") != std::string::npos ||
                    logLines_[i].find("FATAL") != std::string::npos ||
                    logLines_[i].find("ERR") != std::string::npos) {
                    lc = kRed;
                } else if (logLines_[i].find("WARN") != std::string::npos) {
                    lc = kAmber;
                }
                r.textFit(logLines_[i], termBox.x + 14.f, ly, 12, lc, termBox.w - 28.f);
                ly += 24.f;
            }
        }
    }

    const float bY = rightCard.y + rightCard.h - 56.f;
    const float wExport = 232.f;
    const float wCopy = rightCard.w - 36.f - wExport - 12.f;
    SDL_FRect bExport{rightCard.x + 18.f, bY, wExport, 40.f};
    SDL_FRect bCopy{bExport.x + wExport + 12.f, bY, wCopy, 40.f};
    panelHits_.push_back({0, 1, bExport});
    panelHits_.push_back({0, 2, bCopy});

    ui::drawPrimaryButton(r, ctx, bExport, L("Ekspor ke Downloads",
                                             "Export to Downloads"), inPanel_ && colFocus_ == 1,
                          Icon::Download, Btn::None, 9.f);
    ui::drawSecondaryButton(r, ctx, bCopy, L("Salin Ringkasan", "Save Summary"), inPanel_ && colFocus_ == 2,
                            Icon::Log, Btn::None, 9.f);
}

// ---------------------------------------------------------------- Submenu 7: Mode Mod (ASI)

void SettingsScreen::drawAsi(Renderer& r, const DashCtx& ctx) {
    const std::string asiPath =
        (ctx.settings.asiDir.empty() ? std::string(Settings::kDefaultAsiDir) : ctx.settings.asiDir) +
        "/";
    drawPanelHeader(r, L("Mode Mod (ASI)", "Mod Mode (ASI)"), asiPath);
    drawGameSlotSwitcher(r, ctx, ctx.games);

    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // Top Card: Aktifkan Loader ASI (CarlNX-ASI.nro) — Exact match to Mockup #1
    const SDL_FRect topCard{kPanelX, 152.f, kPanelW, 84.f};
    ui::drawGlassCard(r, ctx, topCard, 14.f, inPanel_ && rowFocus_ == 0);
    panelHits_.push_back({0, 0, topCard});

    bool isCarl = (slotGame_ == 0);
    int carlIdx = ctx.games.indexOf("carlnx");
    const std::string resolvedAsi =
        (carlIdx >= 0 && !ctx.games.state((size_t)carlIdx).resolvedModdedNro.empty())
            ? ctx.games.state((size_t)carlIdx).resolvedModdedNro
            : (asiPath + "CarlNX-ASI.nro");

    r.text(isCarl ? L("Aktifkan Loader ASI (CarlNX-ASI.nro)", "Enable ASI Loader (CarlNX-ASI.nro)")
                  : L("Loader ASI Belum Tersedia untuk Game Ini", "ASI Loader Not Available for This Game"),
           topCard.x + 24.f, topCard.y + 28.f, 16, kWhite, true);
    r.textFit(isCarl ? (L("Muat binary & skrip .asi dari ", "Loads the binary & .asi scripts from ") + resolvedAsi)
                     : L("Dukungan loader plugin .asi saat ini khusus untuk CarlNX.",
                         ".asi plugin support is currently limited to CarlNX."),
              topCard.x + 24.f, topCard.y + 54.f, 13, kMuted, topCard.w - 110.f);
    ui::drawToggleSwitch(r, ctx, topCard.x + topCard.w - 24.f, topCard.y + 42.f,
                         isCarl && ctx.settings.carlnxModded);

    // Bottom Card: Daftar Skrip Terpasang + Amber Warning + Dual Action Buttons
    const SDL_FRect botCard{kPanelX, 250.f, kPanelW, 398.f};
    ui::drawGlassCard(r, ctx, botCard, 14.f);

    int activeCnt = 0;
    for (const AsiScriptItem& s : asiScripts_) {
        if (s.enabled) ++activeCnt;
    }
    char headBuf[96];
    std::snprintf(headBuf, sizeof(headBuf), L("Daftar Skrip Terpasang (%d Aktif)",
                                              "Installed Scripts (%d Active)"), activeCnt);
    r.texture(ctx.icons.get(Icon::Folder), {botCard.x + 22.f, botCard.y + 18.f, 20.f, 20.f}, kMuted);
    r.text(headBuf, botCard.x + 50.f, botCard.y + 28.f, 16, kWhite, true);

    const float listTop = botCard.y + 52.f;
    const float listH = 220.f;
    {
        ui::ScopedClip listClip(r, {botCard.x + 6.f, listTop, botCard.w - 12.f, listH});
        if (!isCarl) {
            r.text(L("Gunakan tombol L / R untuk kembali ke slot CarlNX.",
                     "Use L / R to go back to the CarlNX slot."),
                   botCard.x + 24.f, listTop + 42.f, 14, kMuted);
        } else if (asiScripts_.empty()) {
            r.text(L("Belum ada file skrip .asi di ",
                     "No .asi script files yet in ") + asiPath, botCard.x + 24.f, listTop + 36.f, 15,
                   kWhite, true);
            r.text(L("Taruh plugin .asi ARM64 CarlNX-Mods Anda di folder tersebut lalu tekan Pindai.",
                     "Put your ARM64 CarlNX-Mods .asi plugins in that folder, then press Scan."),
                   botCard.x + 24.f, listTop + 64.f, 13, kMuted);
        } else {
            const int vis = 4;
            const float rH = listH / (float)vis;
            int start = std::max(0, std::min(asiScroll_, std::max(0, (int)asiScripts_.size() - vis)));
            int end = std::min((int)asiScripts_.size(), start + vis);

            for (int i = start; i < end; ++i) {
                int slot = i - start;
                SDL_FRect rrc{botCard.x + 12.f, listTop + slot * rH, botCard.w - 24.f, rH};
                panelHits_.push_back({1 + i, 0, rrc});

                bool foc = inPanel_ && rowFocus_ == (1 + i);
                if (foc) {
                    r.fillRoundRect({rrc.x + 4.f, rrc.y + 3.f, rrc.w - 8.f, rrc.h - 6.f}, 8.f,
                                    Color(pal.accent.r, pal.accent.g, pal.accent.b, 32));
                    r.strokeRoundRect({rrc.x + 4.f, rrc.y + 3.f, rrc.w - 8.f, rrc.h - 6.f}, 8.f,
                                      1.3f, pal.accent);
                }
                if (slot > 0) {
                    r.fillRect({botCard.x + 22.f, rrc.y, botCard.w - 44.f, 1.f},
                               Color(255, 255, 255, 18));
                }

                float cy = rrc.y + rH * 0.5f;
                r.textFit(asiScripts_[(size_t)i].displayName, botCard.x + 24.f, cy, 15,
                          asiScripts_[(size_t)i].enabled ? kWhite : kMuted, 680.f, foc);
                ui::drawToggleSwitch(r, ctx, botCard.x + botCard.w - 24.f, cy,
                                     asiScripts_[(size_t)i].enabled);
            }
        }
    }

    // Amber stability warning strip (exact match to Mockup #1)
    const SDL_FRect warnStrip{botCard.x + 20.f, botCard.y + 284.f, botCard.w - 40.f, 38.f};
    r.fillRoundRect(warnStrip, 8.f, Color(58, 40, 14, 204));
    r.strokeRoundRect(warnStrip, 8.f, 1.f, kAmber.withAlpha(0.45f));
    r.texture(ctx.icons.get(Icon::Warn), {warnStrip.x + 14.f, warnStrip.y + 10.f, 18.f, 18.f}, kAmber);
    r.textFit(L("Catatan: Mod .asi dapat memengaruhi kestabilan game atau format save. Cadangkan save sebelum mengaktifkan mod baru.",
                "Note: .asi mods can affect game stability or save formats. Back up your saves before enabling a new mod."),
              warnStrip.x + 40.f, warnStrip.y + 19.f, 13, Color(253, 212, 128, 255),
              warnStrip.w - 52.f, true);

    // Bottom Dual Action Buttons
    int btnRowIdx = (int)asiScripts_.size() + 1;
    const float btnY = botCard.y + botCard.h - 58.f;
    SDL_FRect bScan{botCard.x + 20.f, btnY, 446.f, 44.f};
    SDL_FRect bOff{bScan.x + bScan.w + 14.f, btnY, botCard.w - 40.f - bScan.w - 14.f, 44.f};
    panelHits_.push_back({btnRowIdx, 0, bScan});
    panelHits_.push_back({btnRowIdx, 1, bOff});

    ui::drawPrimaryButton(r, ctx, bScan, L("Pindai Folder CarlNX-ASI/", "Scan CarlNX-ASI/ Folder"),
                          inPanel_ && rowFocus_ == btnRowIdx && colFocus_ == 0,
                          Icon::Count, Btn::X, 10.f);
    ui::drawSecondaryButton(r, ctx, bOff, L("Nonaktifkan Semua", "Disable All"),
                            inPanel_ && rowFocus_ == btnRowIdx && colFocus_ == 1,
                            Icon::Count, Btn::None, 10.f);
}

// ---------------------------------------------------------------- Submenu 8: Tentang & Lisensi

void SettingsScreen::drawAbout(Renderer& r, const DashCtx& ctx) {
    drawPanelHeader(r, L("Tentang & Lisensi", "About & License"),
                    "GantonLauncher v" GL_VERSION_STR "  \xE2\x80\xA2  GNU GPL-3.0-or-later  \xE2\x80\xA2  Strictly BYOA");

    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // Top-right 3-pill switcher: Info & Lisensi | Discord | Donasi Tako
    const char* const kTabs[3] = {L("Info & Lisensi", "Info & License"), "Discord QR", L("Donasi Tako", "Tako Donation")};
    float tx = kPanelRight;
    for (int i = 2; i >= 0; --i) {
        float w = (float)r.textWidth(kTabs[i], 13, i == aboutView_) + 28.f;
        SDL_FRect trc{tx - w, 86.f, w, 34.f};
        aboutTabRects_[i] = trc;
        bool act = (i == aboutView_);
        r.fillRoundRect(trc, 17.f, act ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 44)
                                       : Color(20, 28, 33, 220));
        r.strokeRoundRect(trc, 17.f, 1.f, act ? pal.accent : Color(255, 255, 255, 34));
        r.text(kTabs[i], trc.x + w * 0.5f, trc.y + 17.f, 13, act ? pal.accentSoft : kMuted, act,
               HAlign::Center);
        tx = trc.x - 8.f;
    }

    if (aboutView_ == 0) {
        // View 0: Credits, GPL-3.0, Strictly BYOA & Anti-Scam Notice
        const SDL_FRect c1{kPanelX, 152.f, kPanelW, 138.f};
        ui::drawGlassCard(r, ctx, c1, 14.f);
        r.text("GantonLauncher v" GL_VERSION_STR " (Ganton Project Hub)", c1.x + 24.f, c1.y + 30.f,
               18, kWhite, true);
        ui::drawBadgePill(r, c1.x + c1.w - 22.f, c1.y + 30.f, "GPL-3.0-or-later",
                          ui::BadgeTone::Emerald, ctx.settings.theme, 12, false, nullptr,
                          Icon::Check, HAlign::Right);
        r.text(L("Pengembang Utama: Holymagi (Project Ganton \xE2\x80\x94 CarlNX, Super3DX+NX, GantonLauncher)",
                 "Lead Developer: Holymagi (Project Ganton \xE2\x80\x94 CarlNX, Super3DX+NX, GantonLauncher)"),
               c1.x + 24.f, c1.y + 62.f, 14, pal.accentSoft, true);
        r.text(L("Kebijakan Strictly BYOA: 100% bebas aset game berhak cipta, ROM, NSP, maupun kunci enkripsi.",
                 "Strictly BYOA policy: 100% free of copyrighted game assets, ROMs, NSPs and encryption keys."),
               c1.x + 24.f, c1.y + 90.f, 13, kMuted);
        r.text("Toolchain: devkitPro (devkitA64, libnx), SDL2, SDL2_ttf, SDL2_image, SDL2_mixer, libcurl, mbedTLS, Jansson.",
               c1.x + 24.f, c1.y + 114.f, 12, kDim);

        // Anti-Scam Card
        const SDL_FRect scam{kPanelX, 306.f, kPanelW, 172.f};
        r.fillRoundRect(scam, 14.f, Color(72, 18, 24, 215));
        r.strokeRoundRect(scam, 14.f, 1.6f, kRed.withAlpha(0.85f));
        r.texture(ctx.icons.get(Icon::Warn), {scam.x + 22.f, scam.y + 20.f, 20.f, 20.f}, kAmber);
        r.text(L("PERINGATAN RESMI ANTI-PENIPUAN (ANTI-SCAM NOTICE)",
                 "OFFICIAL ANTI-SCAM NOTICE"), scam.x + 50.f, scam.y + 30.f,
               14, kAmber, true);
        r.text("CARLNX & GANTONLAUNCHER ARE 100% FREE AND NOT FOR SALE.",
               scam.x + 24.f, scam.y + 68.f, 17, kWhite, true);
        r.text("IF YOU PAID FOR THIS PORT OR SD CARD PACK, YOU GOT SCAMMED.",
               scam.x + 24.f, scam.y + 96.f, 16, Color(255, 200, 205, 255), true);
        r.text(L("Seluruh rilis resmi Ganton Project dibagikan 100% gratis & open-source di GitHub Holymagi.",
                 "Every official Ganton Project release is 100% free & open-source on Holymagi's GitHub."),
               scam.x + 24.f, scam.y + 134.f, 13, kWhite.withAlpha(0.88f));

        const SDL_FRect hintCard{kPanelX, 494.f, kPanelW, 114.f};
        ui::drawGlassCard(r, ctx, hintCard, 14.f);
        r.text(L("Komunitas & Dukungan Sukarela",
                 "Community & Voluntary Support"), hintCard.x + 24.f, hintCard.y + 32.f, 16, kWhite, true);
        r.text(L("Tekan tombol L / R (atau A) untuk menampilkan kode QR Discord resmi Project Ganton & Tako.",
                 "Press L / R (or A) to show the official Project Ganton Discord and Tako QR codes."),
               hintCard.x + 24.f, hintCard.y + 62.f, 14, kMuted);
        r.text(L("Kode sumber resmi: https://github.com/Holymagi/GantonLauncher",
                 "Official source code: https://github.com/Holymagi/GantonLauncher"),
               hintCard.x + 24.f, hintCard.y + 88.f, 13, pal.accentSoft);
    } else {
        // View 1 (Discord QR) or View 2 (Donasi Tako QR)
        bool isDiscord = (aboutView_ == 1);
        SDL_Texture* qr = isDiscord ? discordQrTex_ : donateQrTex_;

        const SDL_FRect qrCard{kPanelX, 152.f, 300.f, 456.f};
        ui::drawGlassCard(r, ctx, qrCard, 14.f);

        const float whiteSz = 248.f;
        const float imgSz = 220.f;
        SDL_FRect wBox{qrCard.x + (qrCard.w - whiteSz) * 0.5f, qrCard.y + 26.f, whiteSz, whiteSz};
        r.fillRoundRect(wBox, 12.f, Color(255, 255, 255, 255));
        if (qr) {
            r.texture(qr, {wBox.x + (whiteSz - imgSz) * 0.5f, wBox.y + (whiteSz - imgSz) * 0.5f,
                           imgSz, imgSz});
        } else {
            r.text("QR PNG", wBox.x + whiteSz * 0.5f, wBox.y + whiteSz * 0.5f, 16,
                   Color(20, 20, 20, 255), true, HAlign::Center);
        }
        r.text(L("Pindai dengan Kamera HP",
                 "Scan with Your Phone Camera"), qrCard.x + qrCard.w * 0.5f, wBox.y + whiteSz + 42.f, 15,
               pal.accentSoft, true, HAlign::Center);
        r.text(isDiscord ? L("Discord Resmi Project Ganton",
                             "Official Project Ganton Discord") : L("Dukungan Kopi via Tako",
                                                              "Buy a Coffee via Tako"),
               qrCard.x + qrCard.w * 0.5f, wBox.y + whiteSz + 72.f, 13, kMuted, false,
               HAlign::Center);

        const SDL_FRect infoCard{qrCard.x + qrCard.w + 18.f, 152.f, kPanelW - qrCard.w - 18.f, 456.f};
        ui::drawGlassCard(r, ctx, infoCard, 14.f);

        if (isDiscord) {
            r.text(L("Gabung Komunitas Resmi Project Ganton",
                     "Join the Official Project Ganton Community"), infoCard.x + 24.f, infoCard.y + 38.f,
                   20, kWhite, true);
            drawWrappedLines(
                r,
                L("Diskusikan rilis terbaru CarlNX & Super3DX+NX, laporkan bug dengan 1x screenshot Cek Perangkat, bagikan mod ASI yang kompatibel, dan dapatkan bantuan langsung.",
                  "Discuss the latest CarlNX & Super3DX+NX releases, report bugs with a single Device Check screenshot, share compatible ASI mods and get direct help."),
                infoCard.x + 24.f, infoCard.y + 78.f, 24.f, 14, kMuted, infoCard.w - 48.f, 4);

            SDL_FRect warn{infoCard.x + 22.f, infoCard.y + 216.f, infoCard.w - 44.f, 206.f};
            r.fillRoundRect(warn, 12.f, Color(72, 18, 24, 215));
            r.strokeRoundRect(warn, 12.f, 1.5f, kRed);
            r.text(L("PERINGATAN ANTI-SCAM", "ANTI-SCAM WARNING"), warn.x + 20.f, warn.y + 28.f, 14, kAmber, true);
            drawWrappedLines(
                r,
                "CARLNX IS FREE AND NOT FOR SALE. IF YOU PAID FOR THIS PORT, YOU GOT SCAMMED.",
                warn.x + 20.f, warn.y + 66.f, 24.f, 16, kWhite, warn.w - 40.f, 3, true);
            drawWrappedLines(
                r,
                L("Jangan pernah membeli paket SD card / NSP bajakan dari pelapak. Seluruh biner resmi dirilis 100% gratis di GitHub.",
                  "Never buy SD card bundles or pirated NSPs from resellers. All official binaries are 100% free on GitHub."),
                warn.x + 20.f, warn.y + 146.f, 21.f, 13, Color(255, 210, 215, 255), warn.w - 40.f, 2);
        } else {
            r.text(L("Dukung Pengembangan via Tako",
                     "Support Development via Tako"), infoCard.x + 24.f, infoCard.y + 38.f, 20, kWhite,
                   true);
            drawWrappedLines(
                r,
                L("Pindai kode QR Tako di samping jika Anda ingin mentraktir kopi untuk mendukung riset & pengembangan port native Project Ganton ke depannya.",
                  "Scan the Tako QR code if you would like to buy a coffee and support future research & development of Project Ganton native ports."),
                infoCard.x + 24.f, infoCard.y + 78.f, 24.f, 14, kMuted, infoCard.w - 48.f, 4);

            SDL_FRect gpl{infoCard.x + 22.f, infoCard.y + 216.f, infoCard.w - 44.f, 206.f};
            r.fillRoundRect(gpl, 12.f, Color(12, 50, 32, 200));
            r.strokeRoundRect(gpl, 12.f, 1.5f, pal.accent);
            r.text(L("100% Gratis & Open-Source (GPL-3.0) \xE2\x80\x94 Sukarela",
                     "100% Free & Open-Source (GPL-3.0) \xE2\x80\x94 Voluntary"), gpl.x + 20.f,
                   gpl.y + 30.f, 15, kEmeraldSoft, true);
            drawWrappedLines(
                r,
                L("GantonLauncher & CarlNX adalah proyek 100% Gratis & Open-Source (GPL-3.0). Donasi sepenuhnya sukarela dan tidak pernah mengunci fitur, akses beta, atau rilis apa pun di balik paywall.",
                  "GantonLauncher & CarlNX are 100% Free & Open-Source (GPL-3.0). Donations are entirely voluntary and never lock features, beta access or releases behind a paywall."),
                gpl.x + 20.f, gpl.y + 70.f, 24.f, 14, kWhite, gpl.w - 40.f, 5);
        }
    }
}
