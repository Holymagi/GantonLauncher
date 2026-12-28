// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_detail.hpp"

#include "diag/device_report.hpp"
#include "media/gallery.hpp"
#include "util/fs.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sys/stat.h>

namespace {

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);
const Color kEmerald(38, 217, 108, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);

const char* kMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "Mei", "Jun",
    "Jul", "Agu", "Sep", "Okt", "Nov", "Des"
};

std::string shortDateFromFile(const std::string& path) {
    struct stat st;
    if (path.empty() || stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return "Sesi";
    struct tm* lt = localtime(&st.st_mtime);
    if (!lt) return "Sesi";
    int m = (lt->tm_mon >= 0 && lt->tm_mon < 12) ? lt->tm_mon : 0;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d %s", lt->tm_mday, kMonths[m]);
    return buf;
}

bool parseSessionCardFromLog(const std::string& logPath, const char* tagLabel,
                             bool hostIsEmuOrNoClock, SessionLogCard& outCard) {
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
        if (ln.size() >= 11 && ln[0] == '[' && std::isdigit((unsigned char)ln[1])) {
            size_t c1 = ln.find(':', 1);
            size_t d1 = (c1 != std::string::npos) ? ln.find('.', c1 + 1) : std::string::npos;
            size_t cl = (d1 != std::string::npos) ? ln.find(']', d1 + 1) : std::string::npos;
            if (c1 != std::string::npos && d1 != std::string::npos && cl != std::string::npos &&
                cl <= 14) {
                long mm = std::strtol(ln.c_str() + 1, nullptr, 10);
                long ss = std::strtol(ln.c_str() + c1 + 1, nullptr, 10);
                if (mm >= 0 && ss >= 0 && ss < 60) {
                    int tot = (int)(mm * 60 + ss);
                    if (tot > durSec) durSec = tot;
                }
            }
        }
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
            ln.find("Log flushed and closed cleanly") != std::string::npos) {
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
        std::snprintf(durBuf, sizeof(durBuf), "%dj %dm dimainkan", durSec / 3600,
                      (durSec % 3600) / 60);
    } else if (durSec >= 0) {
        std::snprintf(durBuf, sizeof(durBuf), "%dm dimainkan", std::max(1, (durSec + 30) / 60));
    } else {
        std::snprintf(durBuf, sizeof(durBuf), "Sesi singkat");
    }

    char fpsBuf[40];
    if (fpsCnt > 0) {
        std::snprintf(fpsBuf, sizeof(fpsBuf), "Rata-rata %.1f FPS", fpsSum / fpsCnt);
    } else {
        std::snprintf(fpsBuf, sizeof(fpsBuf), "Sampel FPS N/A");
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
                      "%s: CRASH terdeteksi  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  %d [Pool] Full",
                      tagLabel, heapStr.c_str(), poolFull);
        outCard.tone = ui::BadgeTone::Red;
    } else if (cleanExit) {
        std::snprintf(subBuf, sizeof(subBuf),
                      "%s: 0 crash  \xE2\x80\xA2  LongFrame %d  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  %d [Pool] Full",
                      tagLabel, longFrames, heapStr.c_str(), poolFull);
        outCard.tone = ui::BadgeTone::Emerald;
    } else {
        std::snprintf(subBuf, sizeof(subBuf),
                      "%s: Keluar paksa / belum selesai  \xE2\x80\xA2  free_heap %s  \xE2\x80\xA2  LongFrame %d",
                      tagLabel, heapStr.c_str(), longFrames);
        outCard.tone = ui::BadgeTone::Amber;
    }
    outCard.subline = subBuf;
    return true;
}

std::string stripV(const std::string& v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) return v.substr(1);
    return v;
}

} // namespace

void GameDetailScreen::open(const GameRegistry& games, int gameIndex,
                            const sys::Status& sysStatus, bool /*fullRam*/) {
    if (games.count() == 0) return;
    gameIdx_ = std::max(0, std::min(gameIndex, (int)games.count() - 1));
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
    if (parseSessionCardFromLog(d.logFile, "Sesi Terakhir", sysStatus.isEmuOrNoClock, c1)) {
        sessions_.push_back(std::move(c1));
    }
    if (parseSessionCardFromLog(d.prevLogFile, "Sesi Sebelumnya", sysStatus.isEmuOrNoClock, c2)) {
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
        outMsg = "Peringatan: Applet Mode aktif. Tahan tombol R saat membuka game Switch agar Full RAM aktif.";
        return true;
    }
    if (ctx.status.isEmuOrNoClock) {
        outMsg = "Peringatan: Emulator / Clock N/A terdeteksi. Rekomendasi resmi: Real Switch 30 FPS Stock Clock.";
        return true;
    }
    if (st.status == GameStatus::AssetsMissing) {
        outMsg = "Peringatan: Sebagian folder aset BYOA belum lengkap di " + d.installDir + ".";
        return true;
    }
    if (ctx.status.hosMajor >= 22) {
        outMsg = "Peringatan: HOS " + ctx.status.hosVersion +
                 " terdeteksi (FW baru/belum diuji). Performa dapat bervariasi.";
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
        if (focusZone_ == 0) focusCol_ = std::min(2, focusCol_ + 1);
        else if (focusZone_ == 1) focusCol_ = std::min(1, focusCol_ + 1);
    } else if (nav & HidNpadButton_AnyLeft) {
        if (focusZone_ == 0) focusCol_ = std::max(0, focusCol_ - 1);
        else if (focusZone_ == 1) focusCol_ = std::max(0, focusCol_ - 1);
    }

    if (down & HidNpadButton_A) {
        if (focusZone_ == 0) {
            if (focusCol_ == 0) {
                if (curStatus_ == GameStatus::NroMissing) return DetailCmd::OpenUpdater;
                return DetailCmd::LaunchGame;
            }
            if (focusCol_ == 1) return DetailCmd::ToggleAsiMode;
            if (focusCol_ == 2) return DetailCmd::OpenSettings;
        } else if (focusZone_ == 1) {
            if (focusCol_ == 0) return DetailCmd::OpenDeviceCheck;
            if (focusCol_ == 1) {
                warningDismissed_ = true;
                focusZone_ = 0;
                focusCol_ = 0;
                return DetailCmd::None;
            }
        } else if (focusZone_ == 2) {
            if (subTab_ == 1) return DetailCmd::OpenGallery;
            if (subTab_ == 2) return DetailCmd::OpenUpdater;
            if (subTab_ == 3) return DetailCmd::RescanByoa;
            return DetailCmd::LaunchGame;
        }
    }

    return DetailCmd::None;
}

void GameDetailScreen::handleTouchDrag(float dy) {
    scrollPx_ = std::max(0.f, std::min(maxScrollPx_, scrollPx_ - dy));
}

DetailCmd GameDetailScreen::handleTap(float x, float y) {
    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return DetailCmd::BackToHome;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return DetailCmd::OpenDeviceCheck;

    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa != 0) return (DetailCmd)fa;

    if (ui::rectContains(playBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 0;
        if (curStatus_ == GameStatus::NroMissing) return DetailCmd::OpenUpdater;
        return DetailCmd::LaunchGame;
    }
    if (ui::rectContains(modBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 1;
        return DetailCmd::ToggleAsiMode;
    }
    if (ui::rectContains(gearBtnRect_, x, y)) {
        focusZone_ = 0;
        focusCol_ = 2;
        return DetailCmd::OpenSettings;
    }
    if (ui::rectContains(otaPillRect_, x, y)) {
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
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // 1. Wide Hero Banner fading smoothly into dark obsidian
    SDL_Texture* heroTex = (ctx.heroes && ctx.heroes[gameIdx_]) ? ctx.heroes[gameIdx_] : ctx.utilHero;
    const SDL_FRect heroRc{0.f, ui::kTopBarH, (float)Renderer::W, 236.f};
    if (heroTex) {
        r.texture(heroTex, heroRc);
    }
    r.vGradient({0.f, heroRc.y + 120.f, (float)Renderer::W, 120.f},
                Color(9, 14, 17, 0), Color(9, 14, 17, 250));
    r.fillRect({0.f, heroRc.y + heroRc.h - 1.f, (float)Renderer::W, 1.f}, Color(255, 255, 255, 18));

    // Hero bottom-left Title + Status Badge + Subtitle
    int titleW = r.text(d.title, ui::kPadX, 232.f, 44, kWhite, true);
    std::string verBadge;
    if (!st.version.empty()) {
        verBadge = (st.version[0] == 'v' || st.version[0] == 'V') ? st.version : ("v" + st.version);
        if (!d.channel.empty()) verBadge += " " + d.channel;
    } else if (d.id == "carlnx") {
        verBadge = "v0.8.1 BETA";
    }

    std::string stPillTxt;
    ui::BadgeTone stTone = ui::BadgeTone::Emerald;
    switch (st.status) {
        case GameStatus::Ready:
            stPillTxt = (verBadge.empty() ? "" : (verBadge + "  \xE2\x80\xA2  ")) + "Terpasang";
            if (ctx.games.hasModMode((size_t)gameIdx_) && ctx.settings.carlnxModded) {
                stPillTxt += " (ASI)";
            }
            stTone = ui::BadgeTone::Emerald;
            break;
        case GameStatus::AssetsMissing:
            stPillTxt = (verBadge.empty() ? "" : (verBadge + "  \xE2\x80\xA2  ")) + "Aset Belum Lengkap";
            stTone = ui::BadgeTone::Amber;
            break;
        case GameStatus::NroMissing:
            stPillTxt = "Belum Terpasang";
            stTone = ui::BadgeTone::Red;
            break;
        case GameStatus::ComingSoon:
            stPillTxt = "SEGERA HADIR";
            stTone = ui::BadgeTone::Amber;
            break;
    }
    ui::drawBadgePill(r, ui::kPadX + titleW + 16.f, 234.f, stPillTxt, stTone, ctx.settings.theme, 13);
    r.text(d.subtitle, ui::kPadX, 268.f, 15, kMuted, false);

    // 2. Action & Metadata Strip (y = 304..354)
    playBtnRect_ = {ui::kPadX, 304.f, 204.f, 48.f};
    if (st.status == GameStatus::ComingSoon) {
        ui::drawSecondaryButton(r, ctx, playBtnRect_, "SEGERA HADIR",
                                focusZone_ == 0 && focusCol_ == 0, Icon::Lock, Btn::None, 12.f);
    } else if (st.status == GameStatus::NroMissing) {
        ui::drawSecondaryButton(r, ctx, playBtnRect_, "CEK PEMBARUAN",
                                focusZone_ == 0 && focusCol_ == 0, Icon::Update, Btn::None, 12.f);
    } else {
        ui::drawPrimaryButton(r, ctx, playBtnRect_, "MAIN",
                              focusZone_ == 0 && focusCol_ == 0, Icon::Play, Btn::None, 12.f);
    }

    // 3 Metadata columns: TERAKHIR DIMAINKAN | WAKTU MAIN | FIRMWARE
    auto drawMetaCol = [&](float mx, const char* head, const std::string& val) {
        r.text(head, mx, 316.f, 11, kDim, true);
        r.text(val, mx, 339.f, 16, kWhite, true);
    };
    drawMetaCol(268.f, "TERAKHIR DIMAINKAN", st.lastPlayedLabel);
    drawMetaCol(434.f, "WAKTU MAIN", st.playtimeShort);
    drawMetaCol(558.f, "FIRMWARE", "HOS " + ctx.status.hosVersion);

    // Right side Controller (ASI) & Settings icon buttons
    gearBtnRect_ = {ui::kRightX - 44.f, 306.f, 44.f, 44.f};
    modBtnRect_  = {gearBtnRect_.x - 10.f - 44.f, 306.f, 44.f, 44.f};
    ui::drawIconButton(r, ctx, modBtnRect_, Icon::Gamepad, focusZone_ == 0 && focusCol_ == 1, 10.f);
    ui::drawIconButton(r, ctx, gearBtnRect_, Icon::Gear, focusZone_ == 0 && focusCol_ == 2, 10.f);

    // 3. Per-Game Centered OTA Status Pill (fixes v0.3.0 OTA status context bug)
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

    std::string otaText = "GANTON OTA: SIAP CEK PEMBARUAN";
    ui::BadgeTone otaTone = ui::BadgeTone::Neutral;
    Icon otaIcon = Icon::Update;
    if (prog.phase == UpdatePhase::CheckingManifest) {
        otaText = "GANTON OTA: MEMERIKSA MANIFEST...";
        otaTone = ui::BadgeTone::Blue;
    } else if (gameUpd) {
        switch (gameUpd->state) {
            case UpdateItemState::UpdateAvailable:
                otaText = "GANTON OTA: PEMBARUAN v" + stripV(gameUpd->remoteVersion) + " TERSEDIA";
                otaTone = ui::BadgeTone::SolidEmerald;
                otaIcon = Icon::Update;
                break;
            case UpdateItemState::UpToDate:
                otaText = "GANTON OTA: VERSI TERBARU";
                otaTone = ui::BadgeTone::Emerald;
                otaIcon = Icon::Check;
                break;
            case UpdateItemState::NotInstalled:
                otaText = "GANTON OTA: SIAP DIUNDUH (v" + stripV(gameUpd->remoteVersion) + ")";
                otaTone = ui::BadgeTone::Amber;
                otaIcon = Icon::Download;
                break;
            case UpdateItemState::NoRelease:
            case UpdateItemState::RestartRequired:
                otaText = "GANTON OTA: SEGERA HADIR";
                otaTone = ui::BadgeTone::Neutral;
                otaIcon = Icon::Info;
                break;
        }
    } else if (st.status == GameStatus::Ready) {
        otaText = "GANTON OTA: TERPASANG LOKAL";
        otaTone = ui::BadgeTone::Emerald;
        otaIcon = Icon::Check;
    }
    otaPillRect_ = ui::drawBadgePill(r, Renderer::W * 0.5f, 374.f, otaText, otaTone,
                                     ctx.settings.theme, 12, false, &ctx.icons, otaIcon,
                                     HAlign::Center);

    // 4. Optional Non-Blocking Amber Warning Banner
    float curY = 398.f;
    std::string warnMsg;
    warningVisibleLastDraw_ = shouldShowWarning(ctx, warnMsg);
    warnCheckRect_ = {0, 0, 0, 0};
    warnOkRect_ = {0, 0, 0, 0};
    if (warningVisibleLastDraw_) {
        ui::drawWarningBanner(r, ctx, {ui::kPadX, curY, ui::kRightX - ui::kPadX, 42.f}, warnMsg,
                              "Cek Perangkat", focusZone_ == 1 && focusCol_ == 0, warnCheckRect_,
                              "OK", focusZone_ == 1 && focusCol_ == 1, warnOkRect_);
        curY += 54.f;
    } else {
        curY += 8.f;
    }

    // 5. Sub-Tabs ([L] Aktivitas • Galeri • Pembaruan • Info Game [R])
    static const std::vector<const char*> kSubTabs = {
        "Aktivitas", "Galeri", "Pembaruan", "Info Game"
    };
    ui::drawSubTabBar(r, ctx, Renderer::W * 0.5f, curY + 17.f, kSubTabs, subTab_, subTabRects_);
    curY += 44.f;

    // 6. Sub-Tab Content Area (strictly clipped above FooterBar!)
    tabActionBtnRect_ = {0, 0, 0, 0};
    const SDL_FRect bodyArea{ui::kPadX, curY, ui::kRightX - ui::kPadX, ui::kFooterY - 6.f - curY};
    ui::ScopedClip clip(r, bodyArea);

    if (subTab_ == 0) {
        // Aktivitas: "Sesi Terakhir" list parsed from carlnx.log / carlnx.prev.log
        r.text("Sesi Terakhir", bodyArea.x, bodyArea.y + 14.f, 16, kWhite, true);
        const float listTop = bodyArea.y + 32.f;
        const float listH = std::max(40.f, bodyArea.h - 32.f);
        ui::ScopedClip listClip(r, {bodyArea.x - 4.f, listTop, bodyArea.w + 8.f, listH});

        if (sessions_.empty()) {
            maxScrollPx_ = 0.f;
            SDL_FRect emptyRc{bodyArea.x, listTop + 2.f, bodyArea.w, 64.f};
            ui::drawGlassCard(r, ctx, emptyRc, 11.f, focusZone_ == 2);
            r.text("Belum ada rekaman sesi log di kartu SD untuk game ini.",
                   emptyRc.x + 20.f, emptyRc.y + 23.f, 14, kWhite, true);
            r.textFit(d.logFile.empty() ? "Log diagnostik tidak digunakan untuk slot ini."
                                        : ("Path log: " + d.logFile),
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
        std::snprintf(gbuf, sizeof(gbuf), "Galeri Kamera & Screenshot (%d Foto Terdeteksi)",
                      galleryPhotoCount_);
        r.text(gbuf, card.x + 22.f, card.y + 32.f, 16, kWhite, true);
        r.text(GalleryViewer::kGalleryDir, card.x + 22.f, card.y + 58.f, 13, kMuted);

        tabActionBtnRect_ = {card.x + card.w - 228.f, card.y + card.h * 0.5f - 21.f, 206.f, 42.f};
        ui::drawPrimaryButton(r, ctx, tabActionBtnRect_, "Buka Galeri Foto", focusZone_ == 2,
                              Icon::Camera);
    } else if (subTab_ == 2) {
        // Pembaruan quick panel
        maxScrollPx_ = 0.f;
        SDL_FRect card{bodyArea.x, bodyArea.y + 6.f, bodyArea.w, std::min(132.f, bodyArea.h - 8.f)};
        ui::drawGlassCard(r, ctx, card, 12.f);
        std::string head = d.title + "  \xE2\x80\xA2  " +
                           (gameUpd && !gameUpd->remoteVersion.empty()
                                ? ("Rilis Terbaru: v" + stripV(gameUpd->remoteVersion))
                                : "Saluran OTA GitHub Releases");
        r.textFit(head, card.x + 22.f, card.y + 30.f, 16, kWhite, card.w - 280.f, true);
        std::string notes = (gameUpd && !gameUpd->changelog.empty())
                                ? gameUpd->changelog
                                : "Strictly BYOA: hanya memperbarui biner .nro & simbol resmi dengan verifikasi SHA-256.";
        r.textFit(notes, card.x + 22.f, card.y + 58.f, 13, kMuted, card.w - 280.f);

        tabActionBtnRect_ = {card.x + card.w - 252.f, card.y + card.h * 0.5f - 21.f, 230.f, 42.f};
        ui::drawPrimaryButton(r, ctx, tabActionBtnRect_, "Pembaruan Otomatis", focusZone_ == 2,
                              Icon::Update);
    } else {
        // Info Game & BYOA checklist summary
        maxScrollPx_ = 0.f;
        SDL_FRect card{bodyArea.x, bodyArea.y + 6.f, bodyArea.w, std::min(134.f, bodyArea.h - 8.f)};
        ui::drawGlassCard(r, ctx, card, 12.f);

        LaunchMode lm = (ctx.games.hasModMode((size_t)gameIdx_) && ctx.settings.carlnxModded)
                            ? LaunchMode::Modded
                            : LaunchMode::Vanilla;
        std::string targetNro = ctx.games.launchTarget((size_t)gameIdx_, lm);
        r.textFit("Target Peluncuran: " + targetNro, card.x + 22.f, card.y + 28.f, 14, kWhite,
                  card.w - 230.f, true);

        float bx = card.x + 22.f;
        float by = card.y + 62.f;
        for (const DirCheck& dc : st.dirs) {
            std::string lbl = dc.name + (dc.ok ? " OK" : " HILANG");
            SDL_FRect pill = ui::drawBadgePill(r, bx, by, lbl,
                                               dc.ok ? ui::BadgeTone::Emerald
                                                     : (dc.informational ? ui::BadgeTone::Amber
                                                                         : ui::BadgeTone::Red),
                                               ctx.settings.theme, 11);
            bx += pill.w + 8.f;
            if (bx > card.x + card.w - 260.f) break;
        }

        tabActionBtnRect_ = {card.x + card.w - 208.f, card.y + card.h * 0.5f - 20.f, 186.f, 40.f};
        ui::drawSecondaryButton(r, ctx, tabActionBtnRect_, "Pindai BYOA", focusZone_ == 2,
                                Icon::Folder);
    }

    // 7. Chrome (TopBar + FooterBar rendered after clip closes so they are 100% crisp!)
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {"Beranda", d.title};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    if (st.status == GameStatus::NroMissing) {
        footerItems_.push_back({Btn::A, "Cek Pembaruan", (int)DetailCmd::OpenUpdater});
    } else if (st.status == GameStatus::ComingSoon) {
        footerItems_.push_back({Btn::A, "Pilih", (int)DetailCmd::LaunchGame});
    } else {
        footerItems_.push_back({Btn::A, "Main / Pilih", (int)DetailCmd::LaunchGame});
    }
    footerItems_.push_back({Btn::B, "Kembali", (int)DetailCmd::BackToHome});
    footerItems_.push_back({Btn::Y, "Cek Perangkat", (int)DetailCmd::OpenDeviceCheck});
    footerItems_.push_back({Btn::Plus, "Pengaturan", (int)DetailCmd::OpenSettings});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
}
