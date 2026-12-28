// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>

namespace sys {

struct Status {
    bool     wifiConnected = false;
    uint32_t wifiStrength  = 0;      // 0..3
    bool     batteryKnown  = false;
    uint32_t batteryPct    = 0;
    bool     charging      = false;
    double   sdFreeGB      = -1.0;   // < 0 = unknown
    double   sdTotalGB     = -1.0;   // < 0 = unknown
    int      hour = 0, minute = 0;
    bool     clockKnown    = false;

    // Cached hardware summary queried once on init / infrequent poll (zero per-frame IPC)
    std::string hwPill     = "Switch \xE2\x80\xA2 Stock";
    std::string hosVersion = "Unknown";
    int         hosMajor   = 0;
    bool        isEmuOrNoClock = false;
};

// Initialise optional system services (psm, nifm, pl). Never fatal.
void init();
void exit();

// True if running as an Application (title takeover / "hold R") = full RAM.
bool isFullRam();
// Human readable applet type for diagnostics.
const char* appletTypeName();

// Polls battery / wifi / SD / clock. Cheap; call ~1 Hz.
void poll(Status& st);

// Pre-flight Wi-Fi / network interface check via libnx `nifmGetInternetConnectionStatus()`.
bool checkWifiOnline(std::string* outTechDetail = nullptr);

// Shared fonts (pl:u). Returns false if unavailable (e.g. some emulators).
bool sharedFont(int type, const void** data, size_t* size);

// System on-screen keyboard. Blocks until the user confirms or cancels.
enum class KeyboardResult { Ok, Cancelled, Unavailable };
KeyboardResult keyboard(const char* header, const char* sub, const std::string& initial, uint32_t maxLen,
                        std::string& out);

// True when launched from hbloader / hbmenu (envSetNextLoad usable).
bool canChainload();

} // namespace sys
