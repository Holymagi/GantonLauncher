// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace i18n {

enum class Lang { ID = 0, EN = 1 };

enum class S {
    FullRam, AppletMode, Free,
    Play, CheckUpdate, VanillaAsi, Settings, ModMode, DataLog, Achievement,
    Exit, Close, Select, Scroll, Rescan, Change,
    GameReady, AssetsMissing, NroMissing, ComingSoon, AchSoon,
    Vanilla, Modded,
    ModeNow, ModUnavailable, ModOnlyCarl, AppletBlocked, NoHbloader,
    NroNotFound, AssetsConfirm, Launching, Rescanned, SaveFailed,
    Language, LangValue, LaunchModeLabel, About, ExitHb,
    About1, About2, About3, About4,
    HealthTitle, LogTitle, NoLog, Files, Missing, NotApplicable,
    HintUpdate, HintMod, HintSettings, HintData, HintAch, HintSoon,
    // Phase 2: Auto-Updater
    UpdateTitle, UpdateBadgeNew, UpdateBadgeUpd,
    Refresh, Cancel, InstallBtn, UpdateBtn, RestartBtn,
    StateUpToDate, StateUpdateAvail, StateNotInstalled, StateRestart,
    UpdIdle, UpdChecking, UpdReadyNone, UpdReadyFound,
    UpdDownloading, UpdVerifying, UpdDone, UpdSelfDone, UpdCancelled,
    ErrNoNetwork, ErrHttp, ErrPolicy, ErrBadManifest, ErrInvalidSha, ErrShaMismatch, ErrWrite,
    ChangelogTitle, NoChangelog, ArtifactsLabel, LocalVerLabel, RemoteVerLabel,

    // Phase 3: Themes & Menu BGM Settings
    ThemeLabel,
    ThemeGantonBlue, ThemeGroveGreen, ThemeLsSunset, ThemeViceNeon, ThemeStealthDark, ThemeCrimsonRed,
    MenuBgmLabel, MenuBgmVolLabel, On, Off, ViewCreditsRow, OpenLabel,

    // Phase 3: Dashboard Tiles & Hints
    GalleryTile, UserTracksTile, CommunityTile, CommunityShort, DeviceCheckPill,
    HintGallery, HintUserTracks, HintCommunity, HintDeviceCheck,
    NowPlayingPill, PausedBadge,

    // Phase 3: GTA SA Camera Gallery Viewer
    GalleryTitle, PhotosUnit, GalleryMissingDir, GalleryEmptyDir, GalleryTip,
    GalleryPrev, GalleryNext, GalleryOpen, GalleryBackGrid,

    // Phase 3: User Tracks Scanner & Music Player
    UserTracksTitle, TracksUnit, OtherFormats,
    UserTracksMissing, UserTracksEmpty,
    CompatLauncher, CompatCarlNx,
    PlayPauseBtn, StopBtn, PrevBtn, NextBtn, ShuffleBtn, RepeatOff, RepeatAll, RepeatOne,
    VolumeLabel, NoTrackActive, UnplayableTrack, SeekHint,

    // Phase 3: Community (Discord), Donate (Tako) & Complete Credits
    CommunityModalTitle, TabDiscord, TabDonate, TabCredits,
    ScanWithPhone, DiscordHeading, DiscordBody,
    AntiScamTitle, AntiScamNotice, AntiScamSub,
    DonateHeading, DonateBody, DonateDisclaimerTitle, DonateDisclaimerBody,
    CreditsHeading,
    CredLeadRole, CredLeadVal,
    CredCommRole, CredCommVal,
    CredMusicRole, CredMusicVal,
    CredLibsRole, CredLibsVal1, CredLibsVal2,
    CredLegalRole, CredLegalVal1, CredLegalVal2, CredLegalVal3,

    // Phase 3: Feature 8 Smart Network, Wi-Fi, Isolir & SSL Diagnostics
    ErrWifiOffline,
    ErrIsolirOrSsl,
    ErrDnsBlocked,
    ErrTimeoutRoute,
    ErrGithubHttpFmt,

    // Phase 3 Addition: Device, Emulator, Install Check & CarlNX FPS Report
    DeviceCheckRow,
    DeviceModalTitle,
    DeviceCaptureHint,
    DevRealSwitch,
    DevRealSwitchSub,
    DevEmuDetected,
    DevEmuWarnNote,
    DevHosLabel,
    DevCfwLabel,
    DevClocksLabel,
    DevMemModeLabel,
    DevMemFullRam,
    DevMemApplet,
    DevDisplayPowerLabel,
    DevCharging,
    DevStorageLabel,
    DevNetworkLabel,
    DevWifiOnline,
    DevWifiOffline,
    DevInstalledLabel,
    DevNotInstalledLabel,
    DevMissingLabel,
    DevPrivacyBadge,

    InstCardTitle,
    InstCleanBanner,
    InstPiratedBanner,
    InstModdedBanner,
    InstMissingBanner,
    InstMissingExplain,
    InstValSupportLabel,
    InstStreamsLabel,
    InstPs2Mp3Label,
    InstFindingsLabel,
    InstSigLabel,
    InstSigPresent,
    InstSigMissing,
    InstCleanNone,

    FpsCardTitle,
    FpsExitClean,
    FpsExitCrash,
    FpsExitIncomplete,
    FpsExitNoLog,
    FpsBuildLabel,
    FpsDurationLabel,
    FpsClocksLabel,
    FpsHeapLabel,
    FpsSaltyActive,
    FpsSaltyOff,
    FpsSaltyNone,
    FpsNoLogMsg,
    FpsNoSamplesNote,
    FpsCleanNote,
    DevRefreshedToast,

    Count
};

void setLang(Lang l);
Lang lang();
const char* tr(S s);

// Side-by-side literal pair, resolved at call time so a language switch takes effect on the
// next frame. Never cache the result in a `static` table or a long-lived member.
__attribute__((format_arg(1), format_arg(2)))
inline const char* L(const char* id, const char* en) { return lang() == Lang::EN ? en : id; }

// Abbreviated month name for tm_mon (0..11) in the active language.
const char* monthShort(int mon);

} // namespace i18n
