// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/games.hpp"
#include "platform/switch_sys.hpp"

#include <cstdint>
#include <string>

enum class PlatformLogoKind {
    Unknown = 0,
    Steam,
    Rockstar,
    PcGames,
};

enum class InstallVerdict {
    LogMissing = 0,
    Clean,
    Modded,
    Pirated,
};

enum class SessionExitKind {
    NoLog = 0,
    CleanExit,
    Incomplete,
    CrashFatal,
};

enum class SaltyState {
    NotDetected = 0,
    DisabledIni,
    Active,
};

struct DeviceHwInfo {
    bool isEmulator = false;
    std::string skuName;          // e.g. "Switch OLED", "Switch V1 (Erista)"
    std::string emulatorHint;     // e.g. "Eden", "Yuzu", "Ryujinx", or empty
    std::string hosVersion;       // e.g. "22.1.0"
    bool hasAtmosphere = false;
    std::string amsVersion;       // e.g. "1.8.0"
    std::string mmcType;          // "SysMMC", "EmuMMC", or "N/A"
    int cpuMHz = -1;
    int gpuMHz = -1;
    int emcMHz = -1;
    bool liveClockAvailable = false;
    bool clocksFromLog = false;
    bool isOverclocked = false;
    bool fullRam = false;
    bool docked = false;
    bool batteryKnown = false;
    uint32_t batteryPct = 0;
    bool charging = false;
    double sdFreeGB = -1.0;
    double sdTotalGB = -1.0;
    bool wifiOnline = false;

    bool gtaNroInstalled = false;
    double gtaNroSizeMB = 0.0;
    std::string gtaNroVersion;
    bool asiNroInstalled = false;
    double asiNroSizeMB = 0.0;
    bool asiSymbolsPresent = false;
};

struct InstallCheckInfo {
    static constexpr const char* kInstallLogPath = "sdmc:/switch/CarlNX/user/carlnx_install.log";
    static constexpr const char* kStreamsDir     = "sdmc:/switch/CarlNX/audio/streams";

    bool logPresent = false;
    InstallVerdict verdict = InstallVerdict::LogMissing;
    PlatformLogoKind logo = PlatformLogoKind::Unknown;

    std::string installerVersion;
    std::string buildProfile;
    std::string platformDetected;
    std::string sourceLabel;
    std::string validationStatus;
    std::string supportEligible;
    std::string piracyFlagged;
    std::string piracyFindings;
    std::string modFindings;
    std::string streamsVerified;
    std::string audioSizeGb;
    std::string ps2Effects;
    std::string mp3Copied;
    bool signaturePresent = false;
    std::string signaturePrefix;  // short prefix only (e.g. "a1b2c3d4...")

    int liveStreamsCount = 0;     // fallback live count in audio/streams/ when log missing
};

struct SessionFpsInfo {
    static constexpr const char* kLogPath     = "sdmc:/switch/CarlNX/user/carlnx.log";
    static constexpr const char* kPrevLogPath = "sdmc:/switch/CarlNX/user/carlnx.prev.log";

    bool logPresent = false;
    bool usedPrevLog = false;
    SessionExitKind exitKind = SessionExitKind::NoLog;

    std::string carlnxVersion;    // e.g. "v0.8.0 BETA"
    int durationSec = -1;         // parsed from last [MM:SS.mmm] timestamp

    int fpsSamples = 0;
    double avgFps = 0.0;
    double minFps = 0.0;
    double maxFps = 0.0;

    int longFrameCount = 0;
    uint32_t worstLongFrameMs = 0;
    uint32_t worstSpikeMs = 0;
    int poolFullCount = 0;
    int failedAllocCount = 0;

    int cpuMHz = -1;
    int gpuMHz = -1;
    int emcMHz = -1;
    bool sessionDocked = false;
    bool isOverclocked = false;
    std::string logEnv;           // "hardware" / "emulator" / "unknown"

    double lowestFreeHeapMB = -1.0;
    SaltyState salty = SaltyState::NotDetected;
    std::string crashSummary;     // brief exception / fatal reason when exitKind == CrashFatal
};

struct DeviceReport {
    DeviceHwInfo hw;
    InstallCheckInfo install;
    SessionFpsInfo fps;

    // Collects live Switch hardware telemetry + read-only CarlNX install & FPS logs.
    // 100% privacy-safe: never stores console serial numbers, MAC, IP, or machine_id_hash.
    void collect(const GameRegistry& games, const sys::Status& sysStatus, bool fullRam);
};
