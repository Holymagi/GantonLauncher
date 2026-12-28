// SPDX-License-Identifier: GPL-3.0-or-later
#include "diag/device_report.hpp"

#include "util/fs.hpp"

#include <switch.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <sys/statvfs.h>

namespace {

enum {
    kSplExosphereApiVersion = 65000,
    kSplExosphereEmummcType = 65007,
};

void wipeBytes(void* data, size_t size) {
    volatile unsigned char* p = static_cast<volatile unsigned char*>(data);
    while (size--) *p++ = 0;
}

std::string trimStr(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string toUpperAscii(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

// Exact privacy-safe serial classifier matching CarlNX's `switch_boot.c::ClassifySerial`.
// Classifies into "valid", "emu_default", "blanked", or "unrecognised"; caller wipes buffer immediately.
const char* classifySerialPrivacySafe(const char* serial, size_t maxLen) {
    size_t length = 0;
    while (length < maxLen && serial[length] != '\0') ++length;
    if (length == 0) return "blanked";

    size_t digits = 0, zeros = 0;
    for (size_t i = 0; i < length; ++i) {
        if (serial[i] < 0x20 || serial[i] > 0x7E) return "blanked";
        if (serial[i] >= '0' && serial[i] <= '9') {
            ++digits;
            if (serial[i] == '0') ++zeros;
        }
    }
    // Emulator synthetic serials (XAW10000000000, XAW00000000000, XAW70000000000) or Exosphere blanked serials:
    if (digits >= 8 && zeros + 1 >= digits) return "emu_default";
    return digits >= 8 ? "valid" : "unrecognised";
}

// Checks ONLY whether the device nickname matches a known default emulator profile name;
// never retains or exposes user-chosen console nicknames.
std::string matchKnownEmulatorNick(const char* rawNick, size_t maxLen) {
    char tmp[64];
    size_t n = 0;
    while (n < maxLen && n + 1 < sizeof(tmp) && rawNick[n] != '\0') {
        tmp[n] = (char)std::tolower((unsigned char)rawNick[n]);
        ++n;
    }
    tmp[n] = '\0';

    std::string hint;
    if (std::strstr(tmp, "eden") != nullptr)         hint = "Eden";
    else if (std::strstr(tmp, "yuzu") != nullptr)    hint = "Yuzu";
    else if (std::strstr(tmp, "ryujinx") != nullptr ||
             std::strstr(tmp, "ryubing") != nullptr) hint = "Ryujinx";
    else if (std::strstr(tmp, "sudachi") != nullptr) hint = "Sudachi";
    else if (std::strstr(tmp, "citron") != nullptr)  hint = "Citron";
    else if (std::strstr(tmp, "suyu") != nullptr)    hint = "Suyu";

    wipeBytes(tmp, sizeof(tmp));
    return hint;
}

const char* productModelLabel(SetSysProductModel model) {
    switch (model) {
        case SetSysProductModel_Nx:     return "Switch V1 (Erista)";
        case SetSysProductModel_Copper: return "Switch V1 Dev (Erista)";
        case SetSysProductModel_Iowa:   return "Switch V2 (Mariko)";
        case SetSysProductModel_Hoag:   return "Switch Lite";
        case SetSysProductModel_Calcio: return "Switch Mariko Dev";
        case SetSysProductModel_Aula:   return "Switch OLED";
        default:                        return "Switch";
    }
}

bool detectOverclock(int cpuMHz, int gpuMHz, int emcMHz, bool docked) {
    if (cpuMHz <= 0 && gpuMHz <= 0 && emcMHz <= 0) return false;
    // Standard Switch stock frequencies: CPU 1020 MHz, GPU 307-460 MHz (Handheld) / 768 MHz (Docked), EMC 1331-1600 MHz.
    if (cpuMHz > 1050) return true;
    if (gpuMHz > (docked ? 775 : 468)) return true;
    if (emcMHz > 1610) return true;
    return false;
}

void queryLiveClocks(int& outCpuMHz, int& outGpuMHz, int& outEmcMHz) {
    outCpuMHz = outGpuMHz = outEmcMHz = -1;
    if (hosversionAtLeast(8, 0, 0)) {
        if (R_SUCCEEDED(clkrstInitialize())) {
            auto readMod = [](PcvModuleId mod) -> int {
                ClkrstSession sess;
                if (R_FAILED(clkrstOpenSession(&sess, mod, 3))) return -1;
                u32 hz = 0;
                Result rc = clkrstGetClockRate(&sess, &hz);
                clkrstCloseSession(&sess);
                return (R_SUCCEEDED(rc) && hz > 0) ? (int)(hz / 1000000u) : -1;
            };
            outCpuMHz = readMod(PcvModuleId_CpuBus);
            outGpuMHz = readMod(PcvModuleId_GPU);
            outEmcMHz = readMod(PcvModuleId_EMC);
            clkrstExit();
        }
    } else if (R_SUCCEEDED(pcvInitialize())) {
        u32 hz = 0;
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_CpuBus, &hz)) && hz > 0) outCpuMHz = (int)(hz / 1000000u);
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_GPU, &hz)) && hz > 0)    outGpuMHz = (int)(hz / 1000000u);
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_EMC, &hz)) && hz > 0)    outEmcMHz = (int)(hz / 1000000u);
        pcvExit();
    }
}

double fileSizeMB(const std::string& path, bool& outExists) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
        outExists = true;
        return (double)st.st_size / (1024.0 * 1024.0);
    }
    outExists = false;
    return 0.0;
}

// ---------------------------------------------------------------- carlnx_install.log parser

PlatformLogoKind classifyPlatformLogo(const std::string& platformDetected,
                                      const std::string& sourceLabel) {
    std::string combined = toLowerAscii(platformDetected + " " + sourceLabel);
    if (combined.find("steam") != std::string::npos) {
        return PlatformLogoKind::Steam;
    }
    if (combined.find("rockstar") != std::string::npos ||
        combined.find("rgs") != std::string::npos ||
        combined.find("rgl") != std::string::npos) {
        return PlatformLogoKind::Rockstar;
    }
    if (combined.find("pcgames") != std::string::npos ||
        combined.find("pc game") != std::string::npos ||
        combined.find("retail") != std::string::npos ||
        combined.find("dvd") != std::string::npos) {
        return PlatformLogoKind::PcGames;
    }
    return PlatformLogoKind::Unknown;
}

void parseInstallLog(InstallCheckInfo& out) {
    out = InstallCheckInfo{};

    int cnt = fsx::countFiles(InstallCheckInfo::kStreamsDir);
    out.liveStreamsCount = cnt > 0 ? cnt : 0;

    FILE* f = std::fopen(InstallCheckInfo::kInstallLogPath, "rb");
    if (!f) {
        out.logPresent = false;
        out.verdict = InstallVerdict::LogMissing;
        return;
    }

    out.logPresent = true;

    // 1. Parse key=value header lines ONLY until `[DUMP_FILE_MANIFEST]` (instant <0.5ms).
    char lineBuf[1024];
    int headerLines = 0;
    while (headerLines < 200 && std::fgets(lineBuf, sizeof(lineBuf), f)) {
        ++headerLines;
        std::string line = trimStr(lineBuf);
        if (line.empty() || line.rfind("```", 0) == 0) continue;
        if (line == "[DUMP_FILE_MANIFEST]") break;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimStr(line.substr(0, eq));
        std::string v = trimStr(line.substr(eq + 1));

        // Privacy guardrail: NEVER read or store `machine_id_hash`.
        if (k == "machine_id_hash") continue;

        if (k == "installer_version")          out.installerVersion = v;
        else if (k == "build_profile")         out.buildProfile = v;
        else if (k == "platform_detected")     out.platformDetected = v;
        else if (k == "source_label")          out.sourceLabel = v;
        else if (k == "validation_status")     out.validationStatus = v;
        else if (k == "support_eligible")      out.supportEligible = v;
        else if (k == "piracy_flagged")        out.piracyFlagged = v;
        else if (k == "piracy_findings")       out.piracyFindings = v;
        else if (k == "mod_findings")          out.modFindings = v;
        else if (k == "streams_verified")      out.streamsVerified = v;
        else if (k == "audio_size_gb")         out.audioSizeGb = v;
        else if (k == "ps2_effects_installed") out.ps2Effects = v;
        else if (k == "mp3_copied")            out.mp3Copied = v;
        else if (k == "log_signature") {
            if (!v.empty()) {
                out.signaturePresent = true;
                out.signaturePrefix = v.size() > 8 ? (v.substr(0, 8) + "...") : v;
            }
        }
    }

    // 2. Read `log_signature=` from the tail of the file (after `[DUMP_FILE_MANIFEST]`).
    if (!out.signaturePresent) {
        if (std::fseek(f, 0, SEEK_END) == 0) {
            long fsize = std::ftell(f);
            if (fsize > 0) {
                long tailOff = std::max(0L, fsize - 2048L);
                if (std::fseek(f, tailOff, SEEK_SET) == 0) {
                    std::string tail;
                    tail.resize((size_t)(fsize - tailOff));
                    size_t got = std::fread(&tail[0], 1, tail.size(), f);
                    tail.resize(got);

                    size_t pos = tail.rfind("log_signature=");
                    if (pos != std::string::npos) {
                        size_t vstart = pos + std::strlen("log_signature=");
                        size_t vend = tail.find_first_of("\r\n` ", vstart);
                        std::string sig = trimStr(
                            tail.substr(vstart, vend == std::string::npos ? std::string::npos
                                                                          : (vend - vstart)));
                        if (!sig.empty()) {
                            out.signaturePresent = true;
                            out.signaturePrefix = sig.size() > 8 ? (sig.substr(0, 8) + "...") : sig;
                        }
                    }
                }
            }
        }
    }

    std::fclose(f);

    out.logo = classifyPlatformLogo(out.platformDetected, out.sourceLabel);

    std::string valUp = toUpperAscii(out.validationStatus);
    std::string pirUp = toUpperAscii(out.piracyFlagged);
    std::string supUp = toUpperAscii(out.supportEligible);

    if (pirUp == "YES" || valUp.find("PIRAT") != std::string::npos) {
        out.verdict = InstallVerdict::Pirated;
    } else if (valUp == "CLEAN" && (pirUp == "NO" || pirUp.empty()) && supUp == "YES") {
        out.verdict = InstallVerdict::Clean;
    } else {
        out.verdict = InstallVerdict::Modded;
    }
}

// ---------------------------------------------------------------- carlnx.log streaming parser

bool parseDoubleAfter(const std::string& line, const char* token, double& outVal) {
    size_t pos = line.find(token);
    if (pos == std::string::npos) return false;
    const char* start = line.c_str() + pos + std::strlen(token);
    char* end = nullptr;
    double v = std::strtod(start, &end);
    if (end == start) return false;
    outVal = v;
    return true;
}

bool parseUintAfter(const std::string& line, const char* token, uint32_t& outVal) {
    size_t pos = line.find(token);
    if (pos == std::string::npos) return false;
    const char* start = line.c_str() + pos + std::strlen(token);
    char* end = nullptr;
    unsigned long v = std::strtoul(start, &end, 10);
    if (end == start) return false;
    outVal = (uint32_t)v;
    return true;
}

std::string parseTokenAfter(const std::string& line, const char* token) {
    size_t pos = line.find(token);
    if (pos == std::string::npos) return {};
    size_t start = pos + std::strlen(token);
    size_t end = line.find_first_of(" \t\r\n", start);
    return line.substr(start, end == std::string::npos ? std::string::npos : (end - start));
}

void processCarlNxLogLine(const std::string& line, SessionFpsInfo& info, double& fpsSum,
                          double& bootMemFreeMB, bool& sawCleanShutdown, bool& sawCrash) {
    if (line.empty()) return;

    // 1. Parse `[MM:SS.mmm]` uptime prefix
    if (line.size() >= 11 && line[0] == '[' && std::isdigit((unsigned char)line[1])) {
        size_t colon = line.find(':', 1);
        size_t dot = (colon != std::string::npos) ? line.find('.', colon + 1) : std::string::npos;
        size_t close = (dot != std::string::npos) ? line.find(']', dot + 1) : std::string::npos;
        if (colon != std::string::npos && dot != std::string::npos && close != std::string::npos &&
            close <= 14) {
            long mins = std::strtol(line.c_str() + 1, nullptr, 10);
            long secs = std::strtol(line.c_str() + colon + 1, nullptr, 10);
            if (mins >= 0 && secs >= 0 && secs < 60) {
                int tot = (int)(mins * 60 + secs);
                if (tot > info.durationSec) info.durationSec = tot;
            }
        }
    }

    // 2. Header banner: `=== CarlNX v0.8.0 BETA Diagnostic Log ===`
    size_t hdrPos = line.find("=== CarlNX ");
    if (hdrPos != std::string::npos) {
        size_t vStart = hdrPos + 11;
        size_t vEnd = line.find(" Diagnostic Log", vStart);
        if (vEnd != std::string::npos && vEnd > vStart) {
            info.carlnxVersion = trimStr(line.substr(vStart, vEnd - vStart));
        }
    }

    // 3. `[Boot]` lines (`settings.cpp:305` & `switch_boot.c:721`)
    if (line.find("[Boot]") != std::string::npos) {
        std::string ver = parseTokenAfter(line, "version=");
        if (!ver.empty() && info.carlnxVersion.empty()) {
            info.carlnxVersion = (ver[0] == 'v' || ver[0] == 'V') ? ver : ("v" + ver);
        }
        std::string mode = parseTokenAfter(line, "mode=");
        if (mode == "Docked") info.sessionDocked = true;

        double mf = 0.0;
        if (parseDoubleAfter(line, "mem_free=", mf) && mf > 0.0) {
            bootMemFreeMB = mf;
        }

        std::string env = parseTokenAfter(line, "env=");
        if (!env.empty()) info.logEnv = env;

        size_t clkPos = line.find("clocks=cpu:");
        if (clkPos != std::string::npos) {
            int c = -1, g = -1, e = -1;
            if (std::sscanf(line.c_str() + clkPos, "clocks=cpu:%d/gpu:%d/emc:%d", &c, &g, &e) >= 2) {
                info.cpuMHz = c;
                info.gpuMHz = g;
                info.emcMHz = e;
            }
        }
    }

    // 4. `[Telemetry]` lines (`hud.cpp:2264`):
    //    `[Telemetry] avg_fps=30.0 worst_spike=34ms radio=... free_heap=2910.4MB (used=...)`
    if (line.find("[Telemetry]") != std::string::npos) {
        double fps = 0.0;
        if (parseDoubleAfter(line, "avg_fps=", fps) && fps > 0.1 && fps < 300.0) {
            if (info.fpsSamples == 0) {
                info.minFps = info.maxFps = fps;
            } else {
                if (fps < info.minFps) info.minFps = fps;
                if (fps > info.maxFps) info.maxFps = fps;
            }
            fpsSum += fps;
            ++info.fpsSamples;
        }

        uint32_t spike = 0;
        if (parseUintAfter(line, "worst_spike=", spike)) {
            if (spike > info.worstSpikeMs) info.worstSpikeMs = spike;
        }

        double heap = 0.0;
        if (parseDoubleAfter(line, "free_heap=", heap) && heap > 0.0) {
            if (info.lowestFreeHeapMB < 0.0 || heap < info.lowestFreeHeapMB) {
                info.lowestFreeHeapMB = heap;
            }
        }
    } else if (line.find("rate: ") != std::string::npos &&
               line.find(" fps,") != std::string::npos) {
        // Optional `$GTASA_PORT_RATE` fallback
        double fps = 0.0;
        if (parseDoubleAfter(line, "rate: ", fps) && fps > 0.1 && fps < 300.0) {
            if (info.fpsSamples == 0) {
                info.minFps = info.maxFps = fps;
            } else {
                if (fps < info.minFps) info.minFps = fps;
                if (fps > info.maxFps) info.maxFps = fps;
            }
            fpsSum += fps;
            ++info.fpsSamples;
        }
    }

    // 5. `[LongFrame]` stalls (`osw_linux.cpp:2078`): `[LongFrame] 312 ms (area=0): ...`
    size_t lfPos = line.find("[LongFrame] ");
    if (lfPos != std::string::npos) {
        uint32_t ms = 0;
        if (parseUintAfter(line, "[LongFrame] ", ms)) {
            ++info.longFrameCount;
            if (ms > info.worstLongFrameMs) info.worstLongFrameMs = ms;
        }
    }
    if (line.find("[Pool]") != std::string::npos && line.find("Full") != std::string::npos) {
        ++info.poolFullCount;
    }
    if (line.find("alloc failed") != std::string::npos || line.find("malloc failed") != std::string::npos) {
        ++info.failedAllocCount;
    }

    // 6. `[SaltyNX]` status (`switch_saltynx.c:481, 495`)
    if (line.find("[SaltyNX]") != std::string::npos) {
        if (line.find("NX-FPS block ") != std::string::npos) {
            info.salty = SaltyState::Active;
        } else if (line.find("Overlay reporting disabled") != std::string::npos &&
                   info.salty == SaltyState::NotDetected) {
            info.salty = SaltyState::DisabledIni;
        }
    }

    // 7. Clean exit vs Crash / Fatal (`switch_diag.c`, `settings.cpp`, `osw_linux.cpp`)
    if (line.find("[Lifecycle] Clean shutdown completed.") != std::string::npos ||
        line.find("[Lifecycle] Log flushed and closed cleanly.") != std::string::npos) {
        sawCleanShutdown = true;
    }

    size_t fatalPos = line.find("[FATAL] ");
    if (fatalPos != std::string::npos) {
        sawCrash = true;
        if (info.crashSummary.empty()) {
            info.crashSummary = trimStr(line.substr(fatalPos + 8));
        }
    }

    size_t crashPos = line.find("[CRASH] ");
    if (crashPos != std::string::npos) {
        sawCrash = true;
        std::string body = trimStr(line.substr(crashPos + 8));
        if (body.rfind("==== ", 0) == 0 && body.find("==== end ====") == std::string::npos) {
            size_t endEq = body.find(" ====", 5);
            if (endEq != std::string::npos && info.crashSummary.empty()) {
                info.crashSummary = body.substr(5, endEq - 5);
            }
        } else if (body.rfind("error ", 0) == 0) {
            size_t comma = body.find(", esr");
            info.crashSummary = (comma != std::string::npos) ? body.substr(0, comma) : body;
        } else if (body.rfind("PC = ", 0) == 0) {
            std::string pc = body.substr(5);
            if (!info.crashSummary.empty()) info.crashSummary += " @ " + pc;
            else info.crashSummary = "PC = " + pc;
        }
    }
}

void parseCarlNxSessionLog(SessionFpsInfo& out) {
    out = SessionFpsInfo{};

    const char* chosenPath = nullptr;
    struct stat st;
    if (stat(SessionFpsInfo::kLogPath, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        chosenPath = SessionFpsInfo::kLogPath;
        out.usedPrevLog = false;
    } else if (stat(SessionFpsInfo::kPrevLogPath, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        chosenPath = SessionFpsInfo::kPrevLogPath;
        out.usedPrevLog = true;
    } else {
        out.logPresent = false;
        out.exitKind = SessionExitKind::NoLog;
        return;
    }

    FILE* f = std::fopen(chosenPath, "rb");
    if (!f) {
        out.logPresent = false;
        out.exitKind = SessionExitKind::NoLog;
        return;
    }

    out.logPresent = true;

    // Streaming bounded-memory scan (16 KiB read chunk; caps at 32 MiB so huge logs never stall).
    constexpr size_t kChunkSize = 16 * 1024;
    constexpr size_t kMaxScanBytes = 32 * 1024 * 1024;
    char chunk[kChunkSize];
    std::string carry;
    carry.reserve(512);

    double fpsSum = 0.0;
    double bootMemFreeMB = -1.0;
    bool sawCleanShutdown = false;
    bool sawCrash = false;
    size_t totalRead = 0;

    while (totalRead < kMaxScanBytes) {
        size_t got = std::fread(chunk, 1, kChunkSize, f);
        if (got == 0) break;
        totalRead += got;

        size_t start = 0;
        for (size_t i = 0; i < got; ++i) {
            if (chunk[i] == '\n') {
                if (carry.empty()) {
                    std::string line(chunk + start, i - start);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    processCarlNxLogLine(line, out, fpsSum, bootMemFreeMB, sawCleanShutdown, sawCrash);
                } else {
                    carry.append(chunk + start, i - start);
                    if (!carry.empty() && carry.back() == '\r') carry.pop_back();
                    processCarlNxLogLine(carry, out, fpsSum, bootMemFreeMB, sawCleanShutdown, sawCrash);
                    carry.clear();
                }
                start = i + 1;
            }
        }
        if (start < got) {
            if (carry.size() + (got - start) < 2048) {
                carry.append(chunk + start, got - start);
            }
        }
    }
    if (!carry.empty()) {
        if (carry.back() == '\r') carry.pop_back();
        processCarlNxLogLine(carry, out, fpsSum, bootMemFreeMB, sawCleanShutdown, sawCrash);
    }

    std::fclose(f);

    if (out.fpsSamples > 0) {
        out.avgFps = fpsSum / (double)out.fpsSamples;
    }
    if (out.lowestFreeHeapMB < 0.0 && bootMemFreeMB > 0.0) {
        out.lowestFreeHeapMB = bootMemFreeMB;
    }
    out.isOverclocked = detectOverclock(out.cpuMHz, out.gpuMHz, out.emcMHz, out.sessionDocked);

    if (sawCrash) {
        out.exitKind = SessionExitKind::CrashFatal;
    } else if (sawCleanShutdown) {
        out.exitKind = SessionExitKind::CleanExit;
    } else {
        out.exitKind = SessionExitKind::Incomplete;
    }
}

} // namespace

void DeviceReport::collect(const GameRegistry& games, const sys::Status& sysStatus, bool fullRam) {
    // 1. Parse read-only CarlNX logs first so hardware clocks/env can cross-reference if needed.
    parseInstallLog(install);
    parseCarlNxSessionLog(fps);

    // 2. Query live Switch hardware & environment (privacy-safe: wipes serial & nickname immediately).
    sys::Status liveSys = sysStatus;
    sys::poll(liveSys);

    hw = DeviceHwInfo{};
    hw.fullRam = fullRam;
    hw.docked = (appletGetOperationMode() == AppletOperationMode_Console);
    hw.batteryKnown = liveSys.batteryKnown;
    hw.batteryPct = liveSys.batteryPct;
    hw.charging = liveSys.charging;
    hw.wifiOnline = liveSys.wifiConnected;

    struct statvfs vfs;
    if (statvfs("sdmc:/", &vfs) == 0) {
        double bsize = (vfs.f_frsize > 0) ? (double)vfs.f_frsize : (double)vfs.f_bsize;
        hw.sdFreeGB  = (double)vfs.f_bavail * bsize / (1024.0 * 1024.0 * 1024.0);
        hw.sdTotalGB = (double)vfs.f_blocks * bsize / (1024.0 * 1024.0 * 1024.0);
    } else {
        hw.sdFreeGB = sysStatus.sdFreeGB;
    }

    hw.hosVersion = "Unknown";
    hw.skuName = "Switch";
    const char* serialClass = "unavailable";

    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) {
            char fbuf[32];
            std::snprintf(fbuf, sizeof(fbuf), "%u.%u.%u", (unsigned)fw.major, (unsigned)fw.minor,
                          (unsigned)fw.micro);
            hw.hosVersion = fbuf;
        }

        SetSysProductModel model = SetSysProductModel_Invalid;
        if (R_SUCCEEDED(setsysGetProductModel(&model))) {
            hw.skuName = productModelLabel(model);
        }

        SetSysSerialNumber serial;
        std::memset(&serial, 0, sizeof(serial));
        if (R_SUCCEEDED(setsysGetSerialNumber(&serial))) {
            serialClass = classifySerialPrivacySafe(serial.number, sizeof(serial.number));
        }
        wipeBytes(&serial, sizeof(serial));

        SetSysDeviceNickName nick;
        std::memset(&nick, 0, sizeof(nick));
        if (R_SUCCEEDED(setsysGetDeviceNickname(&nick))) {
            hw.emulatorHint = matchKnownEmulatorNick(nick.nickname, sizeof(nick.nickname));
        }
        wipeBytes(&nick, sizeof(nick));

        setsysExit();
    }

    if (R_SUCCEEDED(splInitialize())) {
        u64 exoVer = 0, emummc = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)kSplExosphereApiVersion, &exoVer)) &&
            exoVer != 0) {
            hw.hasAtmosphere = true;
            char abuf[32];
            std::snprintf(abuf, sizeof(abuf), "%u.%u.%u",
                          (unsigned)((exoVer >> 56) & 0xFF),
                          (unsigned)((exoVer >> 48) & 0xFF),
                          (unsigned)((exoVer >> 40) & 0xFF));
            hw.amsVersion = abuf;
            if (R_SUCCEEDED(splGetConfig((SplConfigItem)kSplExosphereEmummcType, &emummc))) {
                hw.mmcType = emummc ? "EmuMMC" : "SysMMC";
            } else {
                hw.mmcType = "SysMMC";
            }
        }
        splExit();
    }

    int liveCpuMHz = -1, liveGpuMHz = -1, liveEmcMHz = -1;
    queryLiveClocks(liveCpuMHz, liveGpuMHz, liveEmcMHz);
    hw.liveClockAvailable = (liveCpuMHz > 0);
    hw.cpuMHz = liveCpuMHz;
    hw.gpuMHz = liveGpuMHz;
    hw.emcMHz = liveEmcMHz;

    // HARD LOCK v0.4.0 Emulator Detection Rule:
    // On real Switch hardware (including Exosphere/Incognito blanked serials), live `clkrst`/`pcv`
    // ALWAYS reports `liveCpuMHz > 0`. Whenever `liveCpuMHz <= 0` ("Clock: N/A"), OR a known
    // emulator profile nickname matched, OR `carlnx.log` recorded `env=emulator`, it MUST ALWAYS
    // classify as Emulator (`EMULATOR / CLOCK N/A`), strictly overriding `hasAtmosphere` and
    // synthetic valid-looking serials (e.g. Eden)!
    if (liveCpuMHz <= 0 || !hw.emulatorHint.empty() || fps.logEnv == "emulator") {
        hw.isEmulator = true;
    } else if (hw.hasAtmosphere || std::strcmp(serialClass, "valid") == 0) {
        hw.isEmulator = false;
        hw.emulatorHint.clear();
    } else {
        hw.isEmulator = true;
    }

    if (!hw.hasAtmosphere) {
        hw.mmcType = hw.isEmulator ? "N/A (Emulator)" : "N/A";
    }

    hw.isOverclocked = detectOverclock(hw.cpuMHz, hw.gpuMHz, hw.emcMHz, hw.docked);

    // 3. Installed CarlNX binaries status (supports primary v0.4.0 CarlNX-ASI/ + v0.3.0 fallback)
    int carlIdx = games.indexOf("carlnx");
    if (carlIdx >= 0) {
        const GameDef& def = games.def((size_t)carlIdx);
        const GameState& st = games.state((size_t)carlIdx);
        hw.gtaNroSizeMB = fileSizeMB(def.vanillaNro, hw.gtaNroInstalled);
        hw.gtaNroVersion = st.version;
        const std::string& asiTarget = !st.resolvedModdedNro.empty() ? st.resolvedModdedNro : def.moddedNro;
        hw.asiNroSizeMB = fileSizeMB(asiTarget, hw.asiNroInstalled);
        hw.asiSymbolsPresent = st.symbolsPresent;
    } else {
        hw.gtaNroSizeMB = fileSizeMB("sdmc:/switch/CarlNX/gta_sa.nro", hw.gtaNroInstalled);
        hw.asiNroSizeMB = fileSizeMB("sdmc:/switch/CarlNX-ASI/CarlNX-ASI.nro", hw.asiNroInstalled);
        if (!hw.asiNroInstalled) {
            hw.asiNroSizeMB = fileSizeMB("sdmc:/switch/CarlNX/CarlNX-ASI.nro", hw.asiNroInstalled);
        }
        hw.asiSymbolsPresent = fsx::isFile("sdmc:/switch/CarlNX/gta_sa.elf.symbols.txt") ||
                               fsx::isFile("sdmc:/switch/CarlNX-ASI/gta_sa.elf.symbols.txt");
    }
}
