// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_detail.hpp"
#include "ui/i18n.hpp"

#include "diag/device_report.hpp"
#include "media/gallery.hpp"
#include "util/fs.hpp"
#include "util/log_stamp.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

using i18n::L;

namespace {

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);
const Color kEmerald(38, 217, 108, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);

std::string shortDateFromFile(const std::string& path) {
    const time_t when = (time_t)fsx::modifiedTime(path);
    struct tm* lt = when > 0 ? localtime(&when) : nullptr;
    if (!lt) return L("Sesi", "Session");
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d %s", lt->tm_mday, i18n::monthShort(lt->tm_mon));
    return buf;
}

bool parseSessionCardFromLog(const std::string& logPath, const char* tagLabel,
                             bool hostIsEmuOrNoClock, bool carlnxStats, SessionLogCard& outCard) {
    if (logPath.empty() || !fsx::isFile(logPath)) return false;

    std::string raw;
    // Read up to last 64 KiB for fast, non-blocking summary
    std::vector<std::string> lines = fsx::tailLines(logPath, 64 * 1024, 220);
    if (lines.empty()) return false;

    int durSec = -1;
    double fpsSum = 0.0;
    int fpsCnt = 0;
    double lastHeapMB = -1.0;
    int longFrames = 0;
    int poolFull = 0;
    bool cleanExit = false;
    bool crashed = false;
    std::string crashMsg;
    std::string envLabel = hostIsEmuOrNoClock ? "Emulator / Clock N/A" : "Real Switch";

    for (const std::string& ln : lines) {
        durSec = std::max(durSec, logStampSec(ln));
        if (ln.find("env=emulator") != std::string::npos) {
            envLabel = "Emulator";
        }
        size_t fp = ln.find("avg_fps=");
        if (fp != std::string::npos) {
            double v = std::strtod(ln.c_str() + fp + 8, nullptr);
            if (v > 0.1 && v < 240.0) {
                fpsSum += v;
                ++fpsCnt;
            }
        }
        // LibertyNX sums up the whole session in one line when it closes
        size_t af = ln.find("[stats] whole session");
        if (af != std::string::npos) af = ln.find("AVG FPS ", af);
        if (af != std::string::npos) {
            double v = std::strtod(ln.c_str() + af + 8, nullptr);
            if (v > 0.1 && v < 240.0) {
                fpsSum = v;
                fpsCnt = 1;
            }
        }
        size_t hp = ln.find("free_heap=");
        if (hp != std::string::npos) {
            double h = std::strtod(ln.c_str() + hp + 10, nullptr);
            if (h > 0.0) lastHeapMB = h;
        }
        if (ln.find("[LongFrame]") != std::string::npos) ++longFrames;
        if (ln.find("[Pool]") != std::string::npos && ln.find("Full") != std::string::npos) {
            ++poolFull;
        }
        if (ln.find("Clean shutdown completed") != std::string::npos ||
            ln.find("Log flushed and closed cleanly") != std::string::npos ||
            ln.find("] Clean exit") != std::string::npos) {
            cleanExit = true;
        }
        if (ln.find("[CRASH]") != std::string::npos || ln.find("[FATAL]") != std::string::npos) {
            crashed = true;
            if (crashMsg.empty()) crashMsg = ln;
        }
    }

    std::string dateStr = shortDateFromFile(logPath);
    char durBuf[32];
    if (durSec >= 3600) {
        std::snprintf(durBuf, sizeof(durBuf), L("%dj %dm dimainkan", "%dh %dm played"), durSec / 3600,
                      (durSec % 3600) / 60);
    } else if (durSec >= 0) {
        std::snprintf(durBuf, sizeof(durBuf), L("%dm dimainkan", "%dm played"), std::max(1, (durSec + 30) / 60));
    } else {
        std::snprintf(durBuf, sizeof(durBuf), L("Sesi singkat", "Short session"));
    }

    char fpsBuf[40];
    if (fpsCnt > 0) {
        std::snprintf(fpsBuf, sizeof(fpsBuf), L("Rata-rata %.1f FPS", "Average %.1f FPS"), fpsSum / fpsCnt);
    } else {
        std::snprintf(fpsBuf, sizeof(fpsBuf), L("Sampel FPS N/A", "FPS samples N/A"));
    }

    outCard.headline = dateStr + " \xE2\x80\x94 " + durBuf + "  \xE2\x80\xA2  " + fpsBuf +
                       "  \xE2\x80\xA2  " + envLabel;

    char subBuf[160];
    std::string heapStr = "--";
    if (lastHeapMB > 0.0) {
        char hb[32];
        if (lastHeapMB >= 1024.0) {
            std::snprintf(hb, sizeof(hb), "%.2f GB", lastHeapMB / 1024.0);
        } else {
            std::snprintf(hb, sizeof(hb), "%.0f MB", lastHeapMB);
        }
        heapStr = hb;
    }

    if (crashed) {
        std::snprintf(subBuf, sizeof(subBuf),
                      L("%s: CRASH terdeteksi  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  %d [Pool] Full",
                        "%s: CRASH detected  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  %d [Pool] Full"),
                      tagLabel, heapStr.c_str(), poolFull);
        outCard.tone = ui::BadgeTone::Red;
    } else if (cleanExit) {
        std::snprintf(subBuf, sizeof(subBuf),
                      "%s: 0 crash  \xE2\x80\xA2  LongFrame %d  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  %d [Pool] Full",
                      tagLabel, longFrames, heapStr.c_str(), poolFull);
        outCard.tone = ui::BadgeTone::Emerald;
    } else {
        std::snprintf(subBuf, sizeof(subBuf),
                      L("%s: Keluar paksa / belum selesai  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  LongFrame %d",
                        "%s: Force-closed / unfinished  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  LongFrame %d"),
                      tagLabel, heapStr.c_str(), longFrames);
        outCard.tone = ui::BadgeTone::Amber;
    }
    if (!carlnxStats) { // only CarlNX logs heap, long frames and full pools
        std::snprintf(subBuf, sizeof(subBuf), "%s: %s", tagLabel,
                      crashed     ? L("CRASH terdeteksi", "CRASH detected")
                      : cleanExit ? "0 crash"
                                  : L("Keluar paksa / belum selesai", "Force-closed / unfinished"));
    }
    outCard.subline = subBuf;
    return true;
}

std::string stripV(const std::string& v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) return v.substr(1);
    return v;
}

// Footer entries that are not a plain command
constexpr int kFooterActivate = 100;
constexpr int kFooterNextTab = 101;

} // namespace

void GameDetailScreen::open(const GameRegistry& games, int gameIndex,
                            const sys::Status& sysStatus, bool /*fullRam*/) {
    if (games.count() == 0) return;
    gameIdx_ = std::max(0, std::min(gameIndex, (int)games.count() - 1));
    hasMod_ = games.hasModMode((size_t)gameIdx_);
    subTab_ = 0;
    focusZone_ = 0;
    focusCol_ = 0;
    scrollPx_ = 0.f;
    maxScrollPx_ = 0.f;
    refreshSessions(games, sysStatus);
}

void GameDetailScreen::refreshSessions(const GameRegistry& games, const sys::Status& sysStatus) {
    sessions_.clear();
    if (gameIdx_ < 0 || (size_t)gameIdx_ >= games.count()) return;

    const GameDef& d = games.def((size_t)gameIdx_);
    SessionLogCard c1, c2;
    const bool carlnxStats = d.id == "carlnx";
    if (parseSessionCardFromLog(d.logFile, L("Sesi Terakhir", "Last Session"), sysStatus.isEmuOrNoClock,
                                carlnxStats, c1)) {
        sessions_.push_back(std::move(c1));
    }
    if (parseSessionCardFromLog(d.prevLogFile, L("Sesi Sebelumnya",
                                                 "Previous Session"), sysStatus.isEmuOrNoClock,
                                carlnxStats, c2)) {
        sessions_.push_back(std::move(c2));
    }

    int cnt = fsx::countFiles(GalleryViewer::kGalleryDir);
    galleryPhotoCount_ = cnt > 0 ? cnt : 0;
}

bool GameDetailScreen::shouldShowWarning(const DashCtx& ctx, std::string& outMsg) const {
    if (warningDismissed_) return false;
    if (gameIdx_ < 0 || (size_t)gameIdx_ >= ctx.games.count()) return false;

    const GameDef& d = ctx.games.def((size_t)gameIdx_);
    const GameState& st = ctx.games.state((size_t)gameIdx_);

    if (d.requiresFullRam && !ctx.fullRam) {
        outMsg = L("Peringatan: Applet Mode aktif. Tahan tombol R saat membuka game Switch agar Full RAM aktif.",
                   "Warning: Applet Mode is active. Hold R while opening a Switch game to get Full RAM.");
        return true;
    }
    if (ctx.status.isEmuOrNoClock) {
        outMsg = L("Peringatan: Emulator / Clock N/A terdeteksi. Rekomendasi resmi: Real Switch 30 FPS Stock Clock.",
                   "Warning: Emulator / Clock N/A detected. Officially recommended: real Switch, 30 FPS, stock clocks.");
        return true;
    }
    if (st.status == GameStatus::AssetsMissing) {
        outMsg = L("Peringatan: Sebagian folder aset BYOA belum lengkap di ",
                   "Warning: Some BYOA asset folders are incomplete in ") + d.installDir + ".";
        return true;
    }
    if (ctx.status.hosMajor >= 22) {
        outMsg = L("Peringatan: HOS ", "Warning: HOS ") + ctx.status.hosVersion +
                 L(" terdeteksi (FW baru/belum diuji). Performa dapat bervariasi.",
                   " detected (new/untested firmware). Performance may vary.");
        return true;
    }
    return false;
}

DetailCmd GameDetailScreen::handleButtons(uint64_t down, uint64_t nav) {
    if (down & HidNpadButton_B) return DetailCmd::BackToHome;
    if (down & HidNpadButton_Y) return DetailCmd::OpenDeviceCheck;
    if (down & HidNpadButton_Plus) return DetailCmd::OpenSettings;
    if (down & HidNpadButton_X) return DetailCmd::LaunchGame;

    if (down & HidNpadButton_L) {
        subTab_ = (subTab_ + 3) % 4;
        scrollPx_ = 0.f;
    } else if (down & HidNpadButton_R) {
        subTab_ = (subTab_ + 1) % 4;
        scrollPx_ = 0.f;
    }

    // Vertical zone navigation
    if (nav & HidNpadButton_AnyDown) {
        if (focusZone_ == 0) {
            if (warningVisibleLastDraw_) {
                focusZone_ = 1;
                focusCol_ = 0;
            } else {
                focusZone_ = 2;
            }
        } else if (focusZone_ == 1) {
            focusZone_ = 2;
        } else if (focusZone_ == 2) {
            scrollPx_ = std::min(maxScrollPx_, scrollPx_ + 44.f);
        }
    } else if (nav & HidNpadButton_AnyUp) {
        if (focusZone_ == 2) {
            if (scrollPx_ > 2.f) {
                scrollPx_ = std::max(0.f, scrollPx_ - 44.f);
            } else if (warningVisibleLastDraw_) {
                focusZone_ = 1;
                focusCol_ = 0;
            } else {
                focusZone_ = 0;
                focusCol_ = 0;
            }
        } else if (focusZone_ == 1) {
            focusZone_ = 0;
            focusCol_ = 0;
        }
    }

    // Horizontal navigation within active zone
    if (nav & HidNpadButton_AnyRight) {
        if (focusZone_ == 0) focusCol_ = std::min(3, focusCol_ + (focusCol_ == 1 && !hasMod_ ? 2 : 1));
        else if (focusZone_ == 1) focusCol_ = std::min(1, focusCol_ + 1);
    } else if (nav & HidNpadButton_AnyLeft) {
        if (focusZone_ == 0) focusCol_ = std::max(0, focusCol_ - (focusCol_ == 3 && !hasMod_ ? 2 : 1));
        else if (focusZone_ == 1) focusCol_ = std::max(0, focusCol_ - 1);
    }

    if (down & HidNpadButton_A) return activate();
    return DetailCmd::None;
}

// What [A] does right now. `label` is what the footer calls it.
DetailCmd GameDetailScreen::focusedCommand(const char*& label) const {
    label = "";
    if (focusZone_ == 0) {
        if (focusCol_ == 1) {
            label = L("Ganti Artwork", "Change Artwork");
            return DetailCmd::OpenArtwork;
        }
        if (focusCol_ == 2) {
            label = L("Atur Mod ASI", "Mod ASI Options");
            return DetailCmd::ToggleAsiMode;
        }
        if (focusCol_ == 3) {
            label = L("Pengaturan", "Settings");
            return DetailCmd::OpenSettings;
        }
    } else if (focusZone_ == 1) {
        if (focusCol_ == 0) {
            label = L("Cek Perangkat", "Device Check");
            return DetailCmd::OpenDeviceCheck;
        }
        label = L("Tutup Peringatan", "Dismiss Warning");
        return DetailCmd::None;
    } else if (subTab_ == 1) {
        label = L("Buka Galeri", "Open Gallery");
        return DetailCmd::OpenGallery;
    } else if (subTab_ == 2) {
        if (otaManaged_) label = L("Cek Pembaruan", "Check Updates");
        return otaManaged_ ? DetailCmd::OpenUpdater : DetailCmd::None;
    } else if (subTab_ == 3) {
        label = L("Pindai BYOA", "Scan BYOA");
        return DetailCmd::RescanByoa;
    }
    if (curStatus_ == GameStatus::NroMissing && otaManaged_) {
        label = L("Cek Pembaruan", "Check Updates");
        return DetailCmd::OpenUpdater;
    }
    label = curStatus_ == GameStatus::NroMissing   ? L("Cara Pasang", "How to Install")
            : curStatus_ == GameStatus::ComingSoon ? L("Info", "Info")
                                                   : L("Main", "Play");
    return DetailCmd::LaunchGame;
}

DetailCmd GameDetailScreen::activate() {
    if (focusZone_ == 1 && focusCol_ == 1) {
        warningDismissed_ = true;
        focusZone_ = 0;
        focusCol_ = 0;
        return DetailCmd::None;
    }
    const char* label = "";
    return focusedCommand(label);
}

void GameDetailScreen::handleTouchDrag(float dy) {
    scrollPx_ = std::max(0.f, std::min(maxScrollPx_, scrollPx_ - dy));
}

DetailCmd GameDetailScreen::handleTap(float x, float y) {
    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return DetailCmd::BackToHome;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return DetailCmd::OpenDeviceCheck;

    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa == kFooterActivate) return activate();
    if (fa == kFooterNextTab) {
        subTab_ = (subTab_ + 1) % 4;
        scrollPx_ = 0.f;
        return DetailCmd::None;
    }
    if (fa != 0) return (DetailCmd)fa;

    if (ui::rectContains(playBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 0;
        if (curStatus_ == GameStatus::NroMissing && otaManaged_) return DetailCmd::OpenUpdater;
        return DetailCmd::LaunchGame;
    }
    if (ui::rectContains(artBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 1;
        return DetailCmd::OpenArtwork;
    }
    if (ui::rectContains(modBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 2;
        return DetailCmd::ToggleAsiMode;
    }
    if (ui::rectContains(gearBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 3;
        return DetailCmd::OpenSettings;
    }
    if (otaManaged_ && ui::rectContains(otaPillRect_, x, y)) {
        return DetailCmd::OpenUpdater;
    }
    if (warningVisibleLastDraw_) {
        if (ui::rectContains(warnCheckRect_, x, y)) return DetailCmd::OpenDeviceCheck;
        if (ui::rectContains(warnOkRect_, x, y)) {
            warningDismissed_ = true;
            if (focusZone_ == 1) focusZone_ = 0;
            return DetailCmd::None;
        }
    }
    for (size_t i = 0; i < subTabRects_.size(); ++i) {
        if (ui::rectContains(subTabRects_[i], x, y)) {
            subTab_ = (int)i;
            scrollPx_ = 0.f;
            return DetailCmd::None;
        }
    }
    if (ui::rectContains(tabActionBtnRect_, x, y)) {
        if (subTab_ == 1) return DetailCmd::OpenGallery;
        if (subTab_ == 2) return DetailCmd::OpenUpdater;
        if (subTab_ == 3) return DetailCmd::RescanByoa;
    }
    return DetailCmd::None;
}

void GameDetailScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);

    if (gameIdx_ < 0 || (size_t)gameIdx_ >= ctx.games.count()) return;
    const GameDef& d = ctx.games.def((size_t)gameIdx_);
    const GameState& st = ctx.games.state((size_t)gameIdx_);
    curStatus_ = st.status;
    otaManaged_ = d.otaManaged;
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // 1. Wide Hero Banner fading smoothly into dark obsidian
    // The banner is cropped, not squeezed, and biased upwards so faces stay in frame.
    const SDL_FRect heroRc{0.f, ui::kTopBarH, (float)Renderer::W, 236.f};
    ui::drawHeroBanner(r, ctx, heroRc, 0.05f);
    r.vGradient({0.f, heroRc.y + 96.f, (float)Renderer::W, heroRc.h - 96.f},
                Color(9, 14, 17, 0), Color(9, 14, 17, 236));
    r.fillRect({0.f, heroRc.y + heroRc.h - 1.f, (float)Renderer::W, 1.f}, Color(255, 255, 255, 18));

    // Same text column as Home: eyebrow, title, then the status pill on the title line.
    r.textFit(displaySubtitle(d), ui::kPadX + 2.f, 210.f, 15, pal.accentSoft, 620.f, true);
    const int titleW = r.textFit(d.title, ui::kPadX, 246.f, 44, kWhite, 620.f, true);

    std::string stPillTxt = statusLabel(st.status);
    if (!st.version.empty() &&
        (st.status == GameStatus::Ready || st.status == GameStatus::AssetsMissing)) {
        std::string ver = "v" + stripV(st.version);
        if (!d.channel.empty()) ver += " " + d.channel;
        stPillTxt = ver + "  \xE2\x80\xA2  " + stPillTxt;
    }
    if (st.status == GameStatus::Ready && ctx.games.hasModMode((size_t)gameIdx_) &&
        ctx.settings.carlnxModded) {
        stPillTxt += " (ASI)";
    }
    ui::drawBadgePill(r, ui::kPadX + titleW + 18.f, 249.f, stPillTxt, ui::statusTone(st.status),
                      ctx.settings.theme, 13);

    // 2. Action & Metadata Strip (y = 304..354)
    playBtnRect_ = {ui::kPadX, 304.f, 204.f, 48.f};
    if (st.status == GameStatus::ComingSoon) {
        ui::drawSecondaryButton(r, ctx, playBtnRect_, L("SEGERA HADIR", "COMING SOON"),
                                focusZone_ == 0 && focusCol_ == 0, Icon::Lock, Btn::None, 12.f);
    } else if (st.status == GameStatus::NroMissing) {
        ui::drawSecondaryButton(r, ctx, playBtnRect_,
                                d.otaManaged ? L("CEK PEMBARUAN", "CHECK UPDATES")
                                             : L("CARA PASANG", "HOW TO INSTALL"),
                                focusZone_ == 0 && focusCol_ == 0,
                                d.otaManaged ? Icon::Update : Icon::Info, Btn::None, 12.f);
    } else {
        ui::drawPrimaryButton(r, ctx, playBtnRect_, L("MAIN", "PLAY"),
                              focusZone_ == 0 && focusCol_ == 0, Icon::Play, Btn::None, 12.f);
    }

    // Right side: labelled buttons, so none of them has to be guessed from its icon.
    const char* const kArtLabel = "Artwork";
    const char* const kModLabel = "Mod ASI";
    const char* const kSetLabel = L("Pengaturan", "Settings");
    float bx = ui::kRightX;
    auto placeBtn = [&](SDL_FRect& rc, const char* label) {
        const float w = (float)r.textWidth(label, 15, true) + 22.f + 30.f;
        rc = {bx - w, 306.f, w, 44.f};
        bx = rc.x - 12.f;
    };
    placeBtn(gearBtnRect_, kSetLabel);
    modBtnRect_ = {0, 0, 0, 0};
    if (hasMod_) placeBtn(modBtnRect_, kModLabel);
    placeBtn(artBtnRect_, kArtLabel);
    ui::drawSecondaryButton(r, ctx, artBtnRect_, kArtLabel, focusZone_ == 0 && focusCol_ == 1, Icon::Palette,
                            Btn::None, 10.f);
    if (hasMod_) {
        ui::drawSecondaryButton(r, ctx, modBtnRect_, kModLabel, focusZone_ == 0 && focusCol_ == 2, Icon::Gamepad,
                                Btn::None, 10.f);
    }
    ui::drawSecondaryButton(r, ctx, gearBtnRect_, kSetLabel, focusZone_ == 0 && focusCol_ == 3, Icon::Gear,
                            Btn::None, 10.f);

    // 3. Stats row: last played, playtime, firmware and the update status of this game
    UpdateProgress prog;
    std::vector<UpdateItem> items;
    ctx.updater.snapshot(prog, items);
    const UpdateItem* gameUpd = nullptr;
    for (const UpdateItem& it : items) {
        if (!it.isLauncher && it.gameIndex == gameIdx_) {
            gameUpd = &it;
            break;
        }
    }

    std::string otaText = L("BELUM DICEK", "NOT CHECKED");
    ui::BadgeTone otaTone = ui::BadgeTone::Neutral;
    Icon otaIcon = Icon::Update;
    if (!d.otaManaged) {
        otaText = st.status == GameStatus::ComingSoon
                      ? L("SEGERA HADIR", "COMING SOON")
                      : "MANUAL (BYOA)";
        otaTone = ui::BadgeTone::Neutral;
        otaIcon = Icon::Info;
    } else if (prog.phase == UpdatePhase::CheckingManifest) {
        otaText = L("MEMERIKSA...", "CHECKING...");
        otaTone = ui::BadgeTone::Blue;
    } else if (gameUpd) {
        switch (gameUpd->state) {
            case UpdateItemState::UpdateAvailable:
                otaText = L("PEMBARUAN v", "UPDATE v") + stripV(gameUpd->remoteVersion);
                otaTone = ui::BadgeTone::SolidEmerald;
                otaIcon = Icon::Update;
                break;
            case UpdateItemState::UpToDate:
                otaText = L("VERSI TERBARU", "UP TO DATE");
                otaTone = ui::BadgeTone::Emerald;
                otaIcon = Icon::Check;
                break;
            case UpdateItemState::NotInstalled:
                otaText = L("UNDUH v", "DOWNLOAD v") + stripV(gameUpd->remoteVersion);
                otaTone = ui::BadgeTone::Amber;
                otaIcon = Icon::Download;
                break;
            case UpdateItemState::NoRelease:
            case UpdateItemState::RestartRequired:
                otaText = L("SEGERA HADIR", "COMING SOON");
                otaTone = ui::BadgeTone::Neutral;
                otaIcon = Icon::Info;
                break;
        }
    } else if (st.status == GameStatus::Ready) {
        otaText = L("TERPASANG LOKAL", "INSTALLED LOCALLY");
        otaTone = ui::BadgeTone::Emerald;
        otaIcon = Icon::Check;
    }
    struct Stat { const char* head; std::string val; float w; };
    std::vector<Stat> stats = {
        {L("TERAKHIR DIMAINKAN", "LAST PLAYED"), lastPlayedLabel(st), 0.f},
        {L("WAKTU MAIN", "PLAYTIME"), playtimeShort(st), 0.f},
        {"FIRMWARE", "HOS " + ctx.status.hosVersion, 0.f},
    };
    const char* const otaHead = d.otaManaged ? "GANTON OTA" : L("PEMBARUAN", "UPDATES");
    const float otaW = std::max((float)r.textWidth(otaHead, 11, true), ui::measureBadgePill(r, otaText, 12, false, true));
    float statsW = otaW;
    for (Stat& c : stats) {
        c.w = (float)std::max(r.textWidth(c.head, 11, true), r.textWidth(c.val, 16, true));
        statsW += c.w;
    }
    float sx = playBtnRect_.x + playBtnRect_.w + 26.f;
    const float room = artBtnRect_.x - 24.f - sx;
    while (stats.size() > 1 && statsW + 14.f * stats.size() > room) { // large text: least important last
        statsW -= stats.back().w;
        stats.pop_back();
    }
    const float statGap = std::max(10.f, std::min(30.f, (room - statsW) / (float)stats.size()));
    for (const Stat& c : stats) {
        r.text(c.head, sx, 316.f, 11, kDim, true);
        r.text(c.val, sx, 339.f, 16, kWhite, true);
        sx += c.w + statGap;
    }
    r.text(otaHead, sx, 316.f, 11, kDim, true);
    ui::drawBadgePill(r, sx, 339.f, otaText, otaTone, ctx.settings.theme, 12, false, &ctx.icons, otaIcon);
    otaPillRect_ = {sx - 4.f, 306.f, otaW + 8.f, 48.f};

    // 4. Optional Non-Blocking Amber Warning Banner
    float curY = 372.f;
    std::string warnMsg;
    warningVisibleLastDraw_ = shouldShowWarning(ctx, warnMsg);
    warnCheckRect_ = {0, 0, 0, 0};
    warnOkRect_ = {0, 0, 0, 0};
    if (warningVisibleLastDraw_) {
        ui::drawWarningBanner(r, ctx, {ui::kPadX, curY, ui::kRightX - ui::kPadX, 42.f}, warnMsg,
                              L("Cek Perangkat", "Device Check"), focusZone_ == 1 && focusCol_ == 0, warnCheckRect_,
                              "OK", focusZone_ == 1 && focusCol_ == 1, warnOkRect_);
        curY += 54.f;
    } else {
        curY += 6.f;
    }

    // 5. Sub-Tabs ([L] Aktivitas • Galeri • Pembaruan • Info Game [R])
    const std::vector<const char*> kSubTabs = {
        L("Aktivitas", "Activity"), L("Galeri", "Gallery"), L("Pembaruan", "Updates"), L("Info Game", "Game Info")
    };
    ui::drawSubTabBar(r, ctx, Renderer::W * 0.5f, curY + 17.f, kSubTabs, subTab_, subTabRects_);
    curY += 44.f;

    // 6. Sub-Tab Content Area (strictly clipped above FooterBar!)
    tabActionBtnRect_ = {0, 0, 0, 0};
    const SDL_FRect bodyArea{ui::kPadX, curY, ui::kRightX - ui::kPadX, ui::kFooterY - 6.f - curY};
    { // the clip must end before the header and footer are drawn
        ui::ScopedClip clip(r, {bodyArea.x - 12.f, bodyArea.y, bodyArea.w + 24.f, bodyArea.h});

        if (subTab_ == 0) {
            // Aktivitas: "Sesi Terakhir" list parsed from carlnx.log / carlnx.prev.log
            r.text(L("Sesi Terakhir", "Last Session"), bodyArea.x, bodyArea.y + 14.f, 16, kWhite, true);
            const float listTop = bodyArea.y + 32.f;
            const float listH = std::max(40.f, bodyArea.h - 32.f);
            ui::ScopedClip listClip(r, {bodyArea.x - 12.f, listTop - 8.f, bodyArea.w + 24.f, listH + 8.f});

            if (sessions_.empty()) {
                maxScrollPx_ = 0.f;
                SDL_FRect emptyRc{bodyArea.x, listTop + 2.f, bodyArea.w, 64.f};
                ui::drawGlassCard(r, ctx, emptyRc, 11.f, focusZone_ == 2);
                r.text(L("Belum ada rekaman sesi log di kartu SD untuk game ini.",
                         "No session log on the SD card for this game yet."),
                       emptyRc.x + 20.f, emptyRc.y + 23.f, 14, kWhite, true);
                r.textFit(d.logFile.empty() ? L("Log diagnostik tidak digunakan untuk slot ini.",
                                                "This slot does not use a diagnostic log.")
                                            : (L("Path log: ", "Log path: ") + d.logFile),
                          emptyRc.x + 20.f, emptyRc.y + 45.f, 13, kMuted, emptyRc.w - 40.f);
            } else {
                const float cardH = 62.f;
                const float gap = 10.f;
                float totalH = sessions_.size() * (cardH + gap) - gap;
                maxScrollPx_ = std::max(0.f, totalH - listH + 4.f);
                scrollPx_ = std::max(0.f, std::min(scrollPx_, maxScrollPx_));

                float y = listTop - scrollPx_;
                for (size_t i = 0; i < sessions_.size(); ++i) {
                    const SessionLogCard& sc = sessions_[i];
                    SDL_FRect rc{bodyArea.x, y, bodyArea.w, cardH};
                    ui::drawGlassCard(r, ctx, rc, 10.f, focusZone_ == 2 && i == 0);

                    Color barCol = (sc.tone == ui::BadgeTone::Red)
                                       ? kRed
                                       : (sc.tone == ui::BadgeTone::Amber ? kAmber : pal.accent);
                    r.fillRoundRect({rc.x + 2.f, rc.y + 8.f, 4.f, rc.h - 16.f}, 2.f, barCol);

                    r.textFit(sc.headline, rc.x + 18.f, rc.y + 21.f, 15, kWhite, rc.w - 36.f, true);
                    r.textFit(sc.subline, rc.x + 18.f, rc.y + 44.f, 13, kMuted, rc.w - 36.f, false);
                    y += cardH + gap;
                }
            }
        } else if (subTab_ == 1) {
            // Galeri quick panel
            maxScrollPx_ = 0.f;
            SDL_FRect card{bodyArea.x, bodyArea.y + 6.f, bodyArea.w, std::min(126.f, bodyArea.h - 8.f)};
            ui::drawGlassCard(r, ctx, card, 12.f);
            char gbuf[128];
            std::snprintf(gbuf, sizeof(gbuf), L("Galeri Kamera & Screenshot (%d Foto Terdeteksi)",
                                                "Camera & Screenshot Gallery (%d Photos Found)"),
                          galleryPhotoCount_);
            r.text(gbuf, card.x + 22.f, card.y + 32.f, 16, kWhite, true);
            r.text(GalleryViewer::kGalleryDir, card.x + 22.f, card.y + 58.f, 13, kMuted);

            tabActionBtnRect_ = {card.x + card.w - 228.f, card.y + card.h * 0.5f - 21.f, 206.f, 42.f};
            ui::drawPrimaryButton(r, ctx, tabActionBtnRect_, L("Buka Galeri Foto", "Open Photo Gallery"), focusZone_ == 2,
                                  Icon::Camera);
        } else if (subTab_ == 2) {
            // Pembaruan quick panel
            maxScrollPx_ = 0.f;
            SDL_FRect card{bodyArea.x, bodyArea.y + 6.f, bodyArea.w, std::min(132.f, bodyArea.h - 8.f)};
            ui::drawGlassCard(r, ctx, card, 12.f);
            std::string head = d.title + "  \xE2\x80\xA2  " +
                               (gameUpd && !gameUpd->remoteVersion.empty()
                                    ? (L("Rilis Terbaru: v", "Latest release: v") + stripV(gameUpd->remoteVersion))
                                    : L("Saluran OTA GitHub Releases", "GitHub Releases OTA channel"));
            r.textFit(head, card.x + 22.f, card.y + 30.f, 16, kWhite, card.w - 280.f, true);
            std::string notes = !d.otaManaged
                                    ? std::string(L("Judul ini dipasang manual dan tidak dibagikan lewat Ganton OTA.",
                                                    "This title is installed manually and is not distributed through Ganton OTA."))
                                : (gameUpd && !gameUpd->changelog.empty())
                                    ? gameUpd->changelog
                                    : L("Strictly BYOA: hanya memperbarui biner .nro & simbol resmi dengan verifikasi SHA-256.",
                                        "Strictly BYOA: only updates official .nro binaries & symbols, verified with SHA-256.");
            r.textFit(notes, card.x + 22.f, card.y + 58.f, 13, kMuted, card.w - 280.f);

            if (d.otaManaged) {
                tabActionBtnRect_ = {card.x + card.w - 252.f, card.y + card.h * 0.5f - 21.f, 230.f, 42.f};
                ui::drawPrimaryButton(r, ctx, tabActionBtnRect_, L("Pembaruan Otomatis",
                                                                   "Automatic Updates"), focusZone_ == 2,
                                      Icon::Update);
            }
        } else {
            // Info Game & BYOA checklist summary
            maxScrollPx_ = 0.f;
            SDL_FRect card{bodyArea.x, bodyArea.y + 6.f, bodyArea.w, std::min(134.f, bodyArea.h - 8.f)};
            ui::drawGlassCard(r, ctx, card, 12.f);

            LaunchMode lm = (ctx.games.hasModMode((size_t)gameIdx_) && ctx.settings.carlnxModded)
                                ? LaunchMode::Modded
                                : LaunchMode::Vanilla;
            std::string targetNro = ctx.games.launchTarget((size_t)gameIdx_, lm);
            if (targetNro.empty()) targetNro = L("belum ditentukan", "not defined yet");
            r.textFit(L("Target Peluncuran: ", "Launch target: ") + targetNro, card.x + 22.f, card.y + 28.f, 14, kWhite,
                      card.w - 230.f, true);

            float bx = card.x + 22.f;
            float by = card.y + 62.f;
            for (const DirCheck& dc : st.dirs) {
                std::string lbl = dc.name + (dc.ok ? " OK" : L(" HILANG", " MISSING"));
                SDL_FRect pill = ui::drawBadgePill(r, bx, by, lbl,
                                                   dc.ok ? ui::BadgeTone::Emerald
                                                         : (dc.informational ? ui::BadgeTone::Amber
                                                                             : ui::BadgeTone::Red),
                                                   ctx.settings.theme, 11);
                bx += pill.w + 8.f;
                if (bx > card.x + card.w - 260.f) break;
            }

            tabActionBtnRect_ = {card.x + card.w - 208.f, card.y + card.h * 0.5f - 20.f, 186.f, 40.f};
            ui::drawSecondaryButton(r, ctx, tabActionBtnRect_, L("Pindai BYOA", "Scan BYOA"), focusZone_ == 2,
                                    Icon::Folder);
        }
    }

    // 7. Header & footer
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), d.title};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    const char* aLabel = "";
    const DetailCmd aCmd = focusedCommand(aLabel);
    if (aLabel[0]) footerItems_.push_back({Btn::A, aLabel, kFooterActivate});
    footerItems_.push_back({Btn::B, L("Kembali", "Back"), (int)DetailCmd::BackToHome});
    footerItems_.push_back({Btn::L, L("Ganti Tab", "Switch Tab"), kFooterNextTab, {}, Btn::R});
    if (aCmd != DetailCmd::LaunchGame && (st.status == GameStatus::Ready || st.status == GameStatus::AssetsMissing)) {
        footerItems_.push_back({Btn::X, L("Main", "Play"), (int)DetailCmd::LaunchGame});
    }
    footerItems_.push_back({Btn::Y, L("Cek Perangkat", "Device Check"), (int)DetailCmd::OpenDeviceCheck});
    footerItems_.push_back({Btn::Plus, L("Pengaturan", "Settings"), (int)DetailCmd::OpenSettings});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
}
