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
    Count
};

void setLang(Lang l);
Lang lang();
const char* tr(S s);

} // namespace i18n
