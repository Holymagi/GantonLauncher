// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/switch_sys.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <switch.h>
#include <sys/statvfs.h>

namespace sys {

static bool s_psm  = false;
static bool s_nifm = false;
static bool s_pl   = false;
static bool s_hwProbed = false;
static std::string s_cachedHwPill = "Switch \xE2\x80\xA2 Stock";
static std::string s_cachedHosVer = "Unknown";
static int s_cachedHosMajor = 0;
static bool s_cachedEmuOrNoClock = false;

namespace {

const char* shortModelName(SetSysProductModel model) {
    switch (model) {
        case SetSysProductModel_Nx:
        case SetSysProductModel_Copper: return "Switch V1";
        case SetSysProductModel_Iowa:
        case SetSysProductModel_Calcio: return "Switch V2";
        case SetSysProductModel_Hoag:   return "Switch Lite";
        case SetSysProductModel_Aula:   return "Switch OLED";
        default:                        return "Switch";
    }
}

void probeHardwareOnce() {
    if (s_hwProbed) return;
    s_hwProbed = true;

    std::string modelName = "Switch";
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) {
            char fbuf[32];
            std::snprintf(fbuf, sizeof(fbuf), "%u.%u.%u", (unsigned)fw.major, (unsigned)fw.minor,
                          (unsigned)fw.micro);
            s_cachedHosVer = fbuf;
            s_cachedHosMajor = (int)fw.major;
        }
        SetSysProductModel model = SetSysProductModel_Invalid;
        if (R_SUCCEEDED(setsysGetProductModel(&model))) {
            modelName = shortModelName(model);
        }
        setsysExit();
    }

    int cpuMHz = -1, gpuMHz = -1, emcMHz = -1;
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
            cpuMHz = readMod(PcvModuleId_CpuBus);
            gpuMHz = readMod(PcvModuleId_GPU);
            emcMHz = readMod(PcvModuleId_EMC);
            clkrstExit();
        }
    } else if (R_SUCCEEDED(pcvInitialize())) {
        u32 hz = 0;
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_CpuBus, &hz)) && hz > 0) cpuMHz = (int)(hz / 1000000u);
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_GPU, &hz)) && hz > 0)    gpuMHz = (int)(hz / 1000000u);
        if (R_SUCCEEDED(pcvGetClockRate(PcvModule_EMC, &hz)) && hz > 0)    emcMHz = (int)(hz / 1000000u);
        pcvExit();
    }

    // Strict emulator / missing clock rule: if live hardware clock is N/A (<= 0), never label as Real Switch.
    if (cpuMHz <= 0) {
        s_cachedEmuOrNoClock = true;
        s_cachedHwPill = "Emulator \xE2\x80\xA2 Clock N/A";
    } else {
        s_cachedEmuOrNoClock = false;
        bool docked = (appletGetOperationMode() == AppletOperationMode_Console);
        bool oc = (cpuMHz > 1050) || (gpuMHz > (docked ? 775 : 468)) || (emcMHz > 1610);
        s_cachedHwPill = modelName + " \xE2\x80\xA2 " + (oc ? "OC" : "Stock");
    }
}

} // namespace

void init() {
    s_psm  = R_SUCCEEDED(psmInitialize());
    s_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    s_pl   = R_SUCCEEDED(plInitialize(PlServiceType_User));
    probeHardwareOnce();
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

bool checkWifiOnline(std::string* outTechDetail) {
    if (!s_nifm) {
        return true;
    }

    NifmInternetConnectionType type = NifmInternetConnectionType_WiFi;
    NifmInternetConnectionStatus status = NifmInternetConnectionStatus_ConnectingUnknown1;
    u32 strength = 0;
    Result rc = nifmGetInternetConnectionStatus(&type, &strength, &status);
    if (R_FAILED(rc)) {
        if (outTechDetail) {
            char buf[72];
            std::snprintf(buf, sizeof(buf), "nifm 0x%X (Offline / Airplane Mode)", (unsigned)rc);
            *outTechDetail = buf;
        }
        return false;
    }

    if (status == NifmInternetConnectionStatus_Connected) {
        return true;
    }

    u32 ip = 0;
    Result ipRc = nifmGetCurrentIpAddress(&ip);
    if (R_SUCCEEDED(ipRc) && ip != 0) {
        return true;
    }

    if (outTechDetail) {
        char buf[72];
        std::snprintf(buf, sizeof(buf), "nifm status=%d (Wi-Fi not connected)", (int)status);
        *outTechDetail = buf;
    }
    return false;
}

void poll(Status& st) {
    probeHardwareOnce();
    st.hwPill = s_cachedHwPill;
    st.hosVersion = s_cachedHosVer;
    st.hosMajor = s_cachedHosMajor;
    st.isEmuOrNoClock = s_cachedEmuOrNoClock;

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
            bool connected = (status == NifmInternetConnectionStatus_Connected);
            if (!connected) {
                u32 ip = 0;
                connected = R_SUCCEEDED(nifmGetCurrentIpAddress(&ip)) && ip != 0;
            }
            st.wifiConnected = connected;
            st.wifiStrength = strength > 3 ? 3 : strength;
            if (connected && type == NifmInternetConnectionType_Ethernet && st.wifiStrength == 0) {
                st.wifiStrength = 3;
            }
        }
    }

    struct statvfs vfs;
    if (statvfs("sdmc:/", &vfs) == 0) {
        double bsize = (vfs.f_frsize > 0) ? (double)vfs.f_frsize : (double)vfs.f_bsize;
        st.sdFreeGB  = (double)vfs.f_bavail * bsize / (1024.0 * 1024.0 * 1024.0);
        st.sdTotalGB = (double)vfs.f_blocks * bsize / (1024.0 * 1024.0 * 1024.0);
    }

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

KeyboardResult keyboard(const char* header, const char* sub, const std::string& initial, uint32_t maxLen,
                        std::string& out) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return KeyboardResult::Unavailable;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header);
    swkbdConfigSetSubText(&kbd, sub);
    swkbdConfigSetInitialText(&kbd, initial.c_str());
    swkbdConfigSetStringLenMax(&kbd, maxLen);
    std::string buf((size_t)maxLen * 4 + 1, '\0'); // UTF-8
    const Result rc = swkbdShow(&kbd, &buf[0], buf.size());
    swkbdClose(&kbd);
    if (R_FAILED(rc)) {
        // libnx reports "closed with cancel" as its own error code.
        return rc == MAKERESULT(Module_Libnx, LibnxError_LibAppletBadExit) ? KeyboardResult::Cancelled
                                                                          : KeyboardResult::Unavailable;
    }
    out.assign(buf.c_str());
    return KeyboardResult::Ok;
}

bool canChainload() {
    return envHasNextLoad();
}

} // namespace sys
