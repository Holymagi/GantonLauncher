// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_device.hpp"
#include "ui/i18n.hpp"

#include "util/fs.hpp"

#include <switch.h>

#include <algorithm>
#include <cstdio>

using i18n::L;

namespace {

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kDim(118, 134, 146, 255);
const Color kEmerald(38, 217, 108, 255);
const Color kEmeraldSoft(126, 242, 168, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);
const Color kBlue(72, 172, 248, 255);

std::string stripLeadingV(const std::string& v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) return v.substr(1);
    return v;
}

} // namespace

void DeviceCheckScreen::open(const GameRegistry& games, const sys::Status& sysStatus,
                             bool fullRam) {
    refresh(games, sysStatus, fullRam);
}

void DeviceCheckScreen::refresh(const GameRegistry& games, const sys::Status& sysStatus,
                                bool fullRam) {
    report_.collect(games, sysStatus, fullRam);
}

bool DeviceCheckScreen::exportReport(std::string& outSavedPath) const {
    const std::string dir = "sdmc:/switch/GantonLauncher/downloads";
    if (!fsx::mkdirs(dir)) return false;

    const DeviceHwInfo& hw = report_.hw;
    const InstallCheckInfo& inst = report_.install;
    const SessionFpsInfo& fps = report_.fps;

    std::string out;
    out.reserve(4096);
    out += "=== GantonLauncher v" GL_VERSION_STR " Diagnostic Report (Privacy-Safe) ===\n";
    out += std::string("Environment : ") +
           ((hw.isEmulator || !hw.liveClockAvailable)
                ? ("EMULATOR / CLOCK N/A" +
                   (hw.emulatorHint.empty() ? std::string() : (" (" + hw.emulatorHint + ")")))
                : ("REAL SWITCH - " + hw.skuName)) +
           "\n";
    out += "HorizonOS   : " + hw.hosVersion + "\n";
    out += "CFW / MMC   : " +
           (hw.hasAtmosphere ? ("Atmosphere " + hw.amsVersion + " (" + hw.mmcType + ")")
                             : hw.mmcType) +
           "\n";
    if (hw.liveClockAvailable) {
        char cbuf[96];
        std::snprintf(cbuf, sizeof(cbuf), "%d / %d / %d MHz (%s)\n", hw.cpuMHz,
                      hw.gpuMHz > 0 ? hw.gpuMHz : 0, hw.emcMHz > 0 ? hw.emcMHz : 0,
                      hw.isOverclocked ? "OC" : "Stock");
        out += std::string("Live Clocks : ") + cbuf;
    } else {
        out += "Live Clocks : N/A\n";
    }
    out += std::string("Memory Mode : ") + (hw.fullRam ? "FULL RAM (Title Takeover)" : "APPLET MODE") + "\n";
    out += std::string("CarlNX NRO  : ") +
           (hw.gtaNroInstalled ? ("Installed (" + hw.gtaNroVersion + ")") : "Missing") + "\n";
    out += std::string("ASI Loader  : ") + (hw.asiNroInstalled ? "Installed" : "Not Installed") + "\n";

    out += "\n[Install Verification]\n";
    out += std::string("install_log : ") + (inst.logPresent ? "present" : "missing") + "\n";
    out += "validation  : " + (inst.validationStatus.empty() ? "N/A" : inst.validationStatus) + "\n";
    out += "streams     : " +
           (inst.streamsVerified.empty() ? (std::to_string(inst.liveStreamsCount) + "/16")
                                         : inst.streamsVerified) +
           "\n";

    out += "\n[Last Session FPS & Telemetry]\n";
    if (fps.logPresent) {
        char fbuf[160];
        std::snprintf(fbuf, sizeof(fbuf),
                      "build=%s duration=%ds samples=%d avg=%.1f min=%.1f max=%.1f long_frames=%d pool_full=%d\n",
                      fps.carlnxVersion.c_str(), fps.durationSec, fps.fpsSamples, fps.avgFps,
                      fps.minFps, fps.maxFps, fps.longFrameCount, fps.poolFullCount);
        out += fbuf;
        if (!fps.crashSummary.empty()) {
            out += "crash       : " + fps.crashSummary + "\n";
        }
    } else {
        out += "No carlnx.log recorded yet.\n";
    }

    std::vector<std::string> tail = fsx::tailLines(SessionFpsInfo::kLogPath, 8192, 30);
    if (!tail.empty()) {
        out += "\n[carlnx.log tail]\n";
        for (const std::string& ln : tail) {
            out += ln + "\n";
        }
    }

    outSavedPath = dir + "/cek_perangkat_report.txt";
    return fsx::atomicWrite(outSavedPath, out);
}

DeviceCmd DeviceCheckScreen::handleButtons(uint64_t down) {
    if (down & HidNpadButton_B) return DeviceCmd::Back;
    if (down & HidNpadButton_Y) return DeviceCmd::Refresh;
    if (down & HidNpadButton_X) return DeviceCmd::ExportLog;
    return DeviceCmd::None;
}

DeviceCmd DeviceCheckScreen::handleTap(float x, float y) {
    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return DeviceCmd::Back;
    int fa = ui::hitFooterBar(footerItems_, x, y);
    if (fa != 0) return (DeviceCmd)fa;
    return DeviceCmd::None;
}

void DeviceCheckScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    const DeviceHwInfo& hw = report_.hw;
    const InstallCheckInfo& inst = report_.install;
    const SessionFpsInfo& fps = report_.fps;

    // =========================================================================
    // LEFT COLUMN: INFO PERANGKAT (x = 36..624, y = 74..626)
    // =========================================================================
    const SDL_FRect leftCard{36.f, 74.f, 588.f, 552.f};
    ui::drawGlassCard(r, ctx, leftCard, 14.f);

    r.texture(ctx.icons.get(Icon::Cpu), {leftCard.x + 18.f, leftCard.y + 16.f, 18.f, 18.f}, kMuted);
    r.text(L("INFO PERANGKAT", "DEVICE INFO"), leftCard.x + 42.f, leftCard.y + 25.f, 15, kWhite, true);

    // Environment Verdict Banner (HARD LOCK: liveClockAvailable == false -> NEVER REAL SWITCH!)
    const bool isEmuOrNoClk = hw.isEmulator || !hw.liveClockAvailable;
    const SDL_FRect envBox{leftCard.x + 16.f, leftCard.y + 44.f, leftCard.w - 32.f, 60.f};
    if (!isEmuOrNoClk) {
        r.fillRoundRect(envBox, 10.f, Color(12, 54, 34, 210));
        r.strokeRoundRect(envBox, 10.f, 1.5f, kEmerald.withAlpha(0.85f));
        r.fillCircle(envBox.x + 18.f, envBox.y + 20.f, 4.5f, kEmerald);

        std::string head = "REAL SWITCH  \xE2\x80\xA2  " + hw.skuName;
        r.textFit(head, envBox.x + 31.f, envBox.y + 20.f, 15, kWhite, envBox.w - 44.f, true);
        r.textFit(L("Perangkat keras Switch terverifikasi (Aman dari Exosphere/Incognito)",
                    "Verified Switch hardware (works with Exosphere/Incognito)"),
                  envBox.x + 18.f, envBox.y + 43.f, 12, kEmeraldSoft.withAlpha(0.90f),
                  envBox.w - 34.f);
    } else {
        r.fillRoundRect(envBox, 10.f, Color(58, 40, 14, 218));
        r.strokeRoundRect(envBox, 10.f, 1.5f, kAmber.withAlpha(0.90f));
        r.fillCircle(envBox.x + 18.f, envBox.y + 20.f, 4.5f, kAmber);

        std::string head = "EMULATOR / CLOCK N/A";
        if (!hw.emulatorHint.empty()) head += "  \xE2\x80\xA2  " + hw.emulatorHint;
        r.textFit(head, envBox.x + 31.f, envBox.y + 20.f, 15, Color(254, 218, 138, 255),
                  envBox.w - 44.f, true);
        r.textFit(L("Clock hardware N/A atau Emulator terdeteksi. Dukungan resmi untuk Switch asli.",
                    "Hardware clock N/A or emulator detected. Official support covers real Switch consoles."),
                  envBox.x + 18.f, envBox.y + 43.f, 12, kWhite.withAlpha(0.88f), envBox.w - 34.f);
    }

    // 9 Key-Value Telemetry Rows
    float ry = envBox.y + envBox.h + 10.f;
    const float rowH = 41.f;
    const float rowGap = 6.f;

    auto drawKvRow = [&](const char* lbl, const std::string& val, Color valCol,
                         bool asBadge = false, ui::BadgeTone badgeTone = ui::BadgeTone::SolidEmerald) {
        SDL_FRect rc{leftCard.x + 16.f, ry, leftCard.w - 32.f, rowH};
        r.fillRoundRect(rc, 8.f, Color(255, 255, 255, 11));
        float cy = rc.y + rowH * 0.5f;
        r.text(lbl, rc.x + 14.f, cy, 14, kMuted, false);
        if (asBadge) {
            ui::drawBadgePill(r, rc.x + rc.w - 12.f, cy, val, badgeTone, ctx.settings.theme, 11,
                              false, nullptr, Icon::Check, HAlign::Right);
        } else {
            r.textFit(val, rc.x + rc.w - 14.f, cy, 14, valCol, rc.w * 0.62f, true, HAlign::Right);
        }
        ry += rowH + rowGap;
    };

    // 1. Versi HorizonOS
    drawKvRow(L("Versi HorizonOS", "HorizonOS Version"), hw.hosVersion, kWhite);

    // 2. CFW / Atmosphere
    std::string cfwStr = hw.hasAtmosphere
                             ? ("Atmosphere " + hw.amsVersion + "  \xE2\x80\xA2  " + hw.mmcType)
                             : hw.mmcType;
    drawKvRow("CFW / Atmosphere", cfwStr, hw.hasAtmosphere ? kAmber : kMuted);

    // 3. Clock (CPU/GPU/EMC)
    if (hw.liveClockAvailable) {
        char cbuf[72];
        std::snprintf(cbuf, sizeof(cbuf), "%d / %d / %d MHz (%s)", hw.cpuMHz,
                      hw.gpuMHz > 0 ? hw.gpuMHz : 0, hw.emcMHz > 0 ? hw.emcMHz : 0,
                      hw.isOverclocked ? "OC" : "Stock");
        drawKvRow("Clock (CPU/GPU/EMC)", cbuf, hw.isOverclocked ? kAmber : kWhite);
    } else {
        drawKvRow("Clock (CPU/GPU/EMC)", "N/A", kAmber);
    }

    // 4. Mode Memori
    drawKvRow(L("Mode Memori", "Memory Mode"),
              hw.fullRam ? "FULL RAM (Title Takeover)" : L("APPLET MODE (Tahan R)", "APPLET MODE (Hold R)"),
              kWhite, true,
              hw.fullRam ? ui::BadgeTone::SolidEmerald : ui::BadgeTone::Red);

    // 5. Layar & Daya
    std::string dispStr = hw.docked ? "Docked (1080p)" : "Handheld (720p)";
    if (hw.batteryKnown) {
        char bbuf[40];
        std::snprintf(bbuf, sizeof(bbuf), "  \xE2\x80\xA2  %u%%%s", (unsigned)hw.batteryPct,
                      hw.charging ? L(" (Mengisi)", " (Charging)") : "");
        dispStr += bbuf;
    }
    drawKvRow(L("Layar & Daya", "Display & Power"), dispStr, kWhite);

    // 6. Penyimpanan (sdmc:/)
    std::string sdStr = "N/A";
    if (hw.sdFreeGB >= 0.0 && hw.sdTotalGB > 0.0) {
        char sbuf[64];
        std::snprintf(sbuf, sizeof(sbuf), L("%.1f GB Bebas / %.1f GB",
                                            "%.1f GB Free / %.1f GB"), hw.sdFreeGB, hw.sdTotalGB);
        sdStr = sbuf;
    } else if (hw.sdFreeGB >= 0.0) {
        char sbuf[48];
        std::snprintf(sbuf, sizeof(sbuf), L("%.1f GB Bebas", "%.1f GB Free"), hw.sdFreeGB);
        sdStr = sbuf;
    }
    drawKvRow(L("Penyimpanan (sdmc:/)", "Storage (sdmc:/)"), sdStr, kWhite);

    // 7. Status Jaringan
    drawKvRow(L("Status Jaringan", "Network Status"), hw.wifiOnline ? L("Wi-Fi Terhubung",
                                                   "Wi-Fi Connected") : "Offline",
              hw.wifiOnline ? kEmeraldSoft : kAmber);

    // 8. CarlNX (gta_sa.nro)
    if (hw.gtaNroInstalled) {
        std::string v = hw.gtaNroVersion.empty() ? "v?"
                                                 : ("v" + stripLeadingV(hw.gtaNroVersion));
        drawKvRow("CarlNX (gta_sa.nro)", v + L("  \xE2\x80\xA2  Terpasang",
                                               "  \xE2\x80\xA2  Installed"), kEmeraldSoft);
    } else {
        drawKvRow("CarlNX (gta_sa.nro)", L("Tidak Ditemukan", "Not Found"), kRed);
    }

    // 9. CarlNX-ASI.nro
    if (hw.asiNroInstalled) {
        std::string asiStr = hw.asiSymbolsPresent ? L("Terpasang (+ Simbol)",
                                                      "Installed (+ Symbols)") : L("Terpasang (Tanpa Simbol)",
                                                                               "Installed (No Symbols)");
        drawKvRow("CarlNX-ASI.nro", asiStr, hw.asiSymbolsPresent ? kEmeraldSoft : kAmber);
    } else {
        drawKvRow("CarlNX-ASI.nro", L("Tidak Terpasang", "Not Installed"), kMuted);
    }

    // =========================================================================
    // RIGHT TOP CARD: VERIFIKASI INSTALASI CARLNX (x = 640..1244, y = 74..298)
    // =========================================================================
    const SDL_FRect cardA{640.f, 74.f, 604.f, 224.f};
    ui::drawGlassCard(r, ctx, cardA, 14.f);

    r.text(L("VERIFIKASI INSTALASI CARLNX",
             "CARLNX INSTALL VERIFICATION"), cardA.x + 18.f, cardA.y + 24.f, 15, kWhite, true);
    r.text("carlnx_install.log", cardA.x + cardA.w - 18.f, cardA.y + 24.f, 12, kMuted, false,
           HAlign::Right);

    Color vCol = kAmber;
    Color vBg(56, 38, 14, 210);
    Icon vIcon = Icon::Warn;
    std::string vHead = L("INSTALASI MANUAL / LOG TIDAK ADA", "MANUAL INSTALL / NO LOG");
    std::string vSub  = L("carlnx_install.log tidak ditemukan (verifikasi otomatis dilewati).",
                          "carlnx_install.log not found (automatic verification skipped).");

    switch (inst.verdict) {
        case InstallVerdict::Clean:
            vCol = kEmerald;
            vBg = Color(12, 54, 34, 212);
            vIcon = Icon::Check;
            vHead = L("INSTALASI TERVERIFIKASI", "INSTALL VERIFIED");
            vSub = L("Semua file data game cocok dengan installer otomatis.",
                     "All game data files match the automatic installer.");
            if (!inst.platformDetected.empty()) {
                vSub = L("Sumber: ", "Source: ") + inst.platformDetected +
                       (inst.installerVersion.empty() ? "" : ("  \xE2\x80\xA2  Installer " + inst.installerVersion));
            }
            break;
        case InstallVerdict::Modded:
            vCol = kAmber;
            vBg = Color(58, 40, 14, 215);
            vIcon = Icon::Warn;
            vHead = L("MODIFIKASI TERDETEKSI (DWYOR)", "MODIFICATIONS DETECTED (DWYOR)");
            vSub = (!inst.modFindings.empty() && inst.modFindings != "NONE")
                       ? (L("Temuan: ", "Findings: ") + inst.modFindings)
                       : L("File aset berbeda dari dump bersih PC v1.0.",
                           "Asset files differ from a clean PC v1.0 dump.");
            break;
        case InstallVerdict::Pirated:
            vCol = kRed;
            vBg = Color(78, 18, 24, 220);
            vIcon = Icon::Cross;
            vHead = L("TERDETEKSI BAJAKAN \xE2\x80\x94 TANPA DUKUNGAN", "PIRACY DETECTED \xE2\x80\x94 NO SUPPORT");
            vSub = inst.piracyFindings.empty() ? L("Gunakan salinan asli GTA: SA PC v1.0 (BYOA).",
                                                   "Use a genuine copy of GTA: SA PC v1.0 (BYOA).")
                                               : inst.piracyFindings;
            break;
        case InstallVerdict::LogMissing:
            break;
    }

    const SDL_FRect vBox{cardA.x + 16.f, cardA.y + 44.f, cardA.w - 32.f, 58.f};
    r.fillRoundRect(vBox, 10.f, vBg);
    r.strokeRoundRect(vBox, 10.f, 1.4f, vCol.withAlpha(0.85f));

    SDL_FRect icBox{vBox.x + 12.f, vBox.y + 11.f, 36.f, 36.f};
    r.fillRoundRect(icBox, 8.f, Color(vCol.r, vCol.g, vCol.b, 38));
    r.strokeRoundRect(icBox, 8.f, 1.f, vCol.withAlpha(0.55f));
    r.texture(ctx.icons.get(vIcon), {icBox.x + 9.f, icBox.y + 9.f, 18.f, 18.f}, vCol);

    r.textFit(vHead, icBox.x + 48.f, vBox.y + 19.f, 14, vCol, vBox.w - 72.f, true);
    r.textFit(vSub, icBox.x + 48.f, vBox.y + 40.f, 12, kWhite.withAlpha(0.88f), vBox.w - 72.f);

    // 2 Mini Stat Boxes
    const float cellY = vBox.y + vBox.h + 10.f;
    const float cellW = (cardA.w - 32.f - 12.f) * 0.5f;
    const float cellH = 54.f;

    SDL_FRect cell1{cardA.x + 16.f, cellY, cellW, cellH};
    SDL_FRect cell2{cell1.x + cellW + 12.f, cellY, cellW, cellH};
    r.fillRoundRect(cell1, 9.f, Color(255, 255, 255, 11));
    r.strokeRoundRect(cell1, 9.f, 1.f, Color(255, 255, 255, 24));
    r.fillRoundRect(cell2, 9.f, Color(255, 255, 255, 11));
    r.strokeRoundRect(cell2, 9.f, 1.f, Color(255, 255, 255, 24));

    std::string strmVal;
    Color strmCol = kEmeraldSoft;
    if (inst.logPresent && !inst.streamsVerified.empty()) {
        strmVal = inst.streamsVerified + L(" file", " files");
    } else {
        char sbuf[40];
        std::snprintf(sbuf, sizeof(sbuf), L("%d / 16 file", "%d / 16 files"), inst.liveStreamsCount);
        strmVal = sbuf;
        if (inst.liveStreamsCount < 16) strmCol = (inst.liveStreamsCount > 0) ? kAmber : kRed;
    }
    r.text(L("Cek audio/streams/", "audio/streams/ check"), cell1.x + 14.f, cell1.y + 17.f, 12, kMuted);
    r.textFit(strmVal, cell1.x + 14.f, cell1.y + 37.f, 14, strmCol, cellW - 28.f, true);

    std::string modeVal = L("MANUAL  \xE2\x80\xA2  TANPA LOG", "MANUAL  \xE2\x80\xA2  NO LOG");
    Color modeCol = kAmber;
    if (inst.verdict == InstallVerdict::Clean) {
        modeVal = L("OTOMATIS  \xE2\x80\xA2  VALID", "AUTOMATIC  \xE2\x80\xA2  VALID");
        modeCol = kEmeraldSoft;
    } else if (inst.verdict == InstallVerdict::Modded) {
        modeVal = "MODDED  \xE2\x80\xA2  DWYOR";
        modeCol = kAmber;
    } else if (inst.verdict == InstallVerdict::Pirated) {
        modeVal = L("BAJAKAN  \xE2\x80\xA2  DITOLAK", "PIRATED  \xE2\x80\xA2  REJECTED");
        modeCol = kRed;
    }
    r.text(L("Mode Instalasi", "Install Mode"), cell2.x + 14.f, cell2.y + 17.f, 12, kMuted);
    r.textFit(modeVal, cell2.x + 14.f, cell2.y + 37.f, 14, modeCol, cellW - 28.f, true);

    // Install log path strip
    SDL_FRect pathBox{cardA.x + 16.f, cellY + cellH + 8.f, cardA.w - 32.f, 36.f};
    r.fillRoundRect(pathBox, 8.f, Color(255, 255, 255, 9));
    r.strokeRoundRect(pathBox, 8.f, 1.f, Color(255, 255, 255, 20));
    r.textFit(InstallCheckInfo::kInstallLogPath, pathBox.x + 14.f, pathBox.y + 18.f, 12, kMuted,
              pathBox.w - 28.f);

    // =========================================================================
    // RIGHT BOTTOM CARD: LAPORAN FPS & SESI TERAKHIR CARLNX (x = 640..1244, y = 310..626)
    // =========================================================================
    const SDL_FRect cardB{640.f, 310.f, 604.f, 316.f};
    ui::drawGlassCard(r, ctx, cardB, 14.f);

    r.text(L("LAPORAN FPS & SESI TERAKHIR CARLNX",
             "CARLNX LAST SESSION & FPS REPORT"), cardB.x + 18.f, cardB.y + 23.f, 15, kWhite, true);

    const char* exitLbl = L("BELUM ADA LOG", "NO LOG YET");
    ui::BadgeTone exitTone = ui::BadgeTone::Neutral;
    switch (fps.exitKind) {
        case SessionExitKind::CleanExit:
            exitLbl = L("STABIL \xE2\x80\xA2 0 CRASH", "STABLE \xE2\x80\xA2 0 CRASHES");
            exitTone = ui::BadgeTone::Emerald;
            break;
        case SessionExitKind::Incomplete:
            exitLbl = L("KELUAR PAKSA", "FORCE-CLOSED");
            exitTone = ui::BadgeTone::Amber;
            break;
        case SessionExitKind::CrashFatal:
            exitLbl = "CRASH / FATAL";
            exitTone = ui::BadgeTone::Red;
            break;
        case SessionExitKind::NoLog:
            break;
    }
    ui::drawBadgePill(r, cardB.x + cardB.w - 16.f, cardB.y + 23.f, exitLbl, exitTone,
                      ctx.settings.theme, 11, false, nullptr, Icon::Check, HAlign::Right);

    // Subheader metadata
    std::string durStr = "--";
    if (fps.durationSec >= 0) {
        char dbuf[32];
        int h = fps.durationSec / 3600;
        int m = (fps.durationSec % 3600) / 60;
        int s = fps.durationSec % 60;
        if (h > 0) std::snprintf(dbuf, sizeof(dbuf), L("%dj %dm %dd", "%dh %dm %ds"), h, m, s);
        else std::snprintf(dbuf, sizeof(dbuf), L("%dm %dd", "%dm %ds"), m, s);
        durStr = dbuf;
    }
    std::string verStr = fps.carlnxVersion.empty() ? "--" : fps.carlnxVersion;
    const char* logName = (fps.logPresent && fps.usedPrevLog) ? "carlnx.prev.log" : "carlnx.log";
    std::string subMeta = L("Versi: ", "Version: ") + verStr + L("  \xE2\x80\xA2  Durasi: ",
                                                 "  \xE2\x80\xA2  Duration: ") + durStr +
                          "  \xE2\x80\xA2  " + logName;
    r.textFit(subMeta, cardB.x + 18.f, cardB.y + 45.f, 12, kMuted, cardB.w - 36.f);

    // 4-Box FPS Stat Strip
    const float stY = cardB.y + 62.f;
    const float stGap = 10.f;
    const float stW = (cardB.w - 32.f - 3.f * stGap) / 4.f;
    const float stH = 72.f;

    auto drawFpsBox = [&](int idx, const char* title, const std::string& val, Color vc) {
        SDL_FRect bx{cardB.x + 16.f + idx * (stW + stGap), stY, stW, stH};
        r.fillRoundRect(bx, 10.f, Color(255, 255, 255, 11));
        r.strokeRoundRect(bx, 10.f, 1.f, Color(255, 255, 255, 24));
        r.text(title, bx.x + bx.w * 0.5f, bx.y + 18.f, 11, kMuted, true, HAlign::Center);
        r.textFit(val, bx.x + bx.w * 0.5f, bx.y + 46.f, 22, vc, bx.w - 12.f, true, HAlign::Center);
    };

    char avgB[24] = "--", minB[24] = "--", maxB[24] = "--", lfB[24] = "--";
    if (fps.fpsSamples > 0) {
        std::snprintf(avgB, sizeof(avgB), "%.1f", fps.avgFps);
        std::snprintf(minB, sizeof(minB), "%.1f", fps.minFps);
        std::snprintf(maxB, sizeof(maxB), "%.1f", fps.maxFps);
    }
    if (fps.logPresent) {
        std::snprintf(lfB, sizeof(lfB), "%d", fps.longFrameCount);
    }
    drawFpsBox(0, "AVG FPS", avgB, fps.fpsSamples > 0 ? kEmerald : kMuted);
    drawFpsBox(1, "MIN FPS", minB, fps.fpsSamples > 0 ? kWhite : kMuted);
    drawFpsBox(2, "MAX FPS", maxB, fps.fpsSamples > 0 ? kWhite : kMuted);
    drawFpsBox(3, "LONG FRAMES", lfB,
               !fps.logPresent ? kMuted : (fps.longFrameCount == 0 ? kEmerald : kAmber));

    // Clock Sesi row
    const float clkY = stY + stH + 10.f;
    SDL_FRect clkRow{cardB.x + 16.f, clkY, cardB.w - 32.f, 36.f};
    r.fillRoundRect(clkRow, 8.f, Color(255, 255, 255, 11));
    r.text(L("Clock Sesi", "Session Clocks"), clkRow.x + 14.f, clkRow.y + 18.f, 13, kMuted);
    if (fps.cpuMHz > 0) {
        char scb[64];
        std::snprintf(scb, sizeof(scb), "%d / %d / %d MHz (%s)", fps.cpuMHz,
                      fps.gpuMHz > 0 ? fps.gpuMHz : 0, fps.emcMHz > 0 ? fps.emcMHz : 0,
                      fps.isOverclocked ? "OC" : "Stock");
        r.text(scb, clkRow.x + clkRow.w - 14.f, clkRow.y + 18.f, 13,
               fps.isOverclocked ? kAmber : kWhite, true, HAlign::Right);
    } else {
        r.text("N/A", clkRow.x + clkRow.w - 14.f, clkRow.y + 18.f, 13, kMuted, true, HAlign::Right);
    }

    // Split Free Heap & SaltyNX row
    const float hpY = clkY + 42.f;
    const float halfW = (cardB.w - 32.f - 10.f) * 0.5f;
    SDL_FRect hpBox{cardB.x + 16.f, hpY, halfW, 36.f};
    SDL_FRect slBox{hpBox.x + halfW + 10.f, hpY, halfW, 36.f};
    r.fillRoundRect(hpBox, 8.f, Color(255, 255, 255, 11));
    r.fillRoundRect(slBox, 8.f, Color(255, 255, 255, 11));

    std::string heapTxt = "--";
    if (fps.lowestFreeHeapMB > 0.0) {
        char hbuf[32];
        if (fps.lowestFreeHeapMB >= 1024.0) {
            std::snprintf(hbuf, sizeof(hbuf), "%.2f GB", fps.lowestFreeHeapMB / 1024.0);
        } else {
            std::snprintf(hbuf, sizeof(hbuf), "%.0f MB", fps.lowestFreeHeapMB);
        }
        heapTxt = hbuf;
    }
    r.text(L("Free Heap Terendah", "Lowest Free Heap"), hpBox.x + 12.f, hpBox.y + 18.f, 12, kMuted);
    r.text(heapTxt, hpBox.x + hpBox.w - 12.f, hpBox.y + 18.f, 13, kWhite, true, HAlign::Right);

    const char* slTxt = L("Tidak Ada", "None");
    Color slCol = kMuted;
    if (fps.salty == SaltyState::Active) {
        slTxt = L("Aktif", "Active");
        slCol = kEmeraldSoft;
    } else if (fps.salty == SaltyState::DisabledIni) {
        slTxt = L("Mati (INI)", "Off (INI)");
        slCol = kAmber;
    }
    r.text("SaltyNX / NX-FPS", slBox.x + 12.f, slBox.y + 18.f, 12, kMuted);
    r.text(slTxt, slBox.x + slBox.w - 12.f, slBox.y + 18.f, 13, slCol, true, HAlign::Right);

    // Bottom Session Summary Strip
    const SDL_FRect sumBox{cardB.x + 16.f, hpY + 44.f, cardB.w - 32.f, 38.f};
    if (fps.exitKind == SessionExitKind::CrashFatal) {
        r.fillRoundRect(sumBox, 8.f, Color(78, 18, 24, 215));
        r.strokeRoundRect(sumBox, 8.f, 1.f, kRed.withAlpha(0.85f));
        std::string cmsg = "CRASH: " + (fps.crashSummary.empty() ? "Fatal exception" : fps.crashSummary);
        r.textFit(cmsg, sumBox.x + 14.f, sumBox.y + 19.f, 12, kWhite, sumBox.w - 28.f, true);
    } else if (fps.exitKind == SessionExitKind::CleanExit) {
        r.fillRoundRect(sumBox, 8.f, Color(12, 50, 32, 195));
        r.strokeRoundRect(sumBox, 8.f, 1.f, kEmerald.withAlpha(0.55f));
        r.texture(ctx.icons.get(Icon::Check), {sumBox.x + 12.f, sumBox.y + 12.f, 14.f, 14.f}, kEmerald);
        char cleanBuf[128];
        std::snprintf(cleanBuf, sizeof(cleanBuf),
                      L("Sesi bersih: 0 crash  \xE2\x80\xA2  %d [Pool] Full  \xE2\x80\xA2  failed: %d",
                        "Clean session: 0 crashes  \xE2\x80\xA2  %d [Pool] Full  \xE2\x80\xA2  failed: %d"),
                      fps.poolFullCount, fps.failedAllocCount);
        r.textFit(cleanBuf, sumBox.x + 32.f, sumBox.y + 19.f, 12, kEmeraldSoft, sumBox.w - 44.f, true);
    } else {
        r.fillRoundRect(sumBox, 8.f, Color(255, 255, 255, 10));
        r.strokeRoundRect(sumBox, 8.f, 1.f, Color(255, 255, 255, 22));
        const char* msg = !fps.logPresent ? L("Belum ada sesi CarlNX tercatat di kartu SD.",
                                              "No CarlNX session recorded on the SD card yet.")
                                          : L("Sesi terakhir ditutup paksa atau belum selesai.",
                                              "The last session was force-closed or has not finished.");
        r.textFit(msg, sumBox.x + 14.f, sumBox.y + 19.f, 12,
                  !fps.logPresent ? kMuted : kAmber, sumBox.w - 28.f);
    }

    // =========================================================================
    // CAPTURE TIP + PRIVACY NOTE BAR (y = 647, cleanly above FooterBar)
    // =========================================================================
    const float tipY = 647.f;
    r.texture(ctx.icons.get(Icon::Camera), {38.f, tipY - 8.f, 16.f, 16.f}, pal.accentSoft);
    r.text(L("Tekan tombol Capture di Switch untuk 1 screenshot laporan bug lengkap.",
             "Press the Capture button for a complete one-screenshot bug report."),
           62.f, tipY, 13, kMuted, false);
    r.text(L("Privasi Aman: Tanpa Serial / MAC / IP / Hash Mesin",
             "Privacy-safe: no serial / MAC / IP / machine hash"),
           1242.f, tipY, 13, Color(235, 174, 68, 255), true, HAlign::Right);

    // Chrome
    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), L("Cek Perangkat", "Device Check")};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    footerItems_.push_back({Btn::Y, L("Cek Ulang", "Check Again"), (int)DeviceCmd::Refresh});
    footerItems_.push_back({Btn::X, L("Ekspor Log", "Export Log"), (int)DeviceCmd::ExportLog});
    footerItems_.push_back({Btn::B, L("Kembali", "Back"), (int)DeviceCmd::Back});
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::DeviceFps);
}
