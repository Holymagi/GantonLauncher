// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/switch_sys.hpp"

#include <ctime>
#include <switch.h>
#include <sys/statvfs.h>

namespace sys {

static bool s_psm  = false;
static bool s_nifm = false;
static bool s_pl   = false;

void init() {
    s_psm  = R_SUCCEEDED(psmInitialize());
    s_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    s_pl   = R_SUCCEEDED(plInitialize(PlServiceType_User));
}

void exit() {
    if (s_pl)   plExit();
    if (s_nifm) nifmExit();
    if (s_psm)  psmExit();
    s_pl = s_nifm = s_psm = false;
}

bool isFullRam() {
    AppletType t = appletGetAppletType();
    return t == AppletType_Application || t == AppletType_SystemApplication;
}

const char* appletTypeName() {
    switch (appletGetAppletType()) {
        case AppletType_Application:       return "Application";
        case AppletType_SystemApplication: return "SystemApplication";
        case AppletType_LibraryApplet:     return "LibraryApplet";
        case AppletType_OverlayApplet:     return "OverlayApplet";
        case AppletType_SystemApplet:      return "SystemApplet";
        default:                           return "Unknown";
    }
}

void poll(Status& st) {
    if (s_psm) {
        u32 pct = 0;
        if (R_SUCCEEDED(psmGetBatteryChargePercentage(&pct))) {
            st.batteryKnown = true;
            st.batteryPct = pct;
        }
        PsmChargerType ct;
        if (R_SUCCEEDED(psmGetChargerType(&ct)))
            st.charging = ct != PsmChargerType_Unconnected;
    }

    st.wifiConnected = false;
    st.wifiStrength = 0;
    if (s_nifm) {
        NifmInternetConnectionType type;
        NifmInternetConnectionStatus status;
        u32 strength = 0;
        if (R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status))) {
            st.wifiConnected = status == NifmInternetConnectionStatus_Connected;
            st.wifiStrength = strength > 3 ? 3 : strength;
        }
    }

    struct statvfs vfs;
    if (statvfs("sdmc:/", &vfs) == 0)
        st.sdFreeGB = (double)vfs.f_bavail * (double)vfs.f_bsize / (1024.0 * 1024.0 * 1024.0);

    u64 ts = 0;
    TimeCalendarTime cal;
    TimeCalendarAdditionalInfo info;
    if (R_SUCCEEDED(timeGetCurrentTime(TimeType_LocalSystemClock, &ts)) &&
        R_SUCCEEDED(timeToCalendarTimeWithMyRule(ts, &cal, &info))) {
        st.hour = cal.hour;
        st.minute = cal.minute;
        st.clockKnown = true;
    } else {
        time_t now = time(nullptr);
        struct tm* lt = localtime(&now);
        if (lt) {
            st.hour = lt->tm_hour;
            st.minute = lt->tm_min;
            st.clockKnown = true;
        }
    }
}

bool sharedFont(int type, const void** data, size_t* size) {
    if (!s_pl) return false;
    PlFontData font;
    if (R_FAILED(plGetSharedFontByType(&font, (PlSharedFontType)type))) return false;
    if (!font.address || font.size == 0) return false;
    *data = font.address;
    *size = font.size;
    return true;
}

bool canChainload() {
    return envHasNextLoad();
}

} // namespace sys
