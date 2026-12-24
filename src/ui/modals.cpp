// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/modals.hpp"

#include "platform/switch_sys.hpp"
#include "ui/i18n.hpp"
#include "util/fs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <switch.h>

using i18n::S;
using i18n::tr;

namespace {

const Color kWhite(255, 255, 255, 255);
const Color kMuted(190, 204, 228, 255);
const Color kGreen(74, 222, 128, 255);
const Color kAmber(251, 191, 36, 255);
const Color kRed(248, 113, 113, 255);
const Color kBlue(96, 165, 250, 255);
const Color kGrey(150, 162, 184, 255);

float approach(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * (1.f - std::exp(-rate * dt));
}

bool pointIn(const SDL_FRect& rc, float x, float y) {
    return x >= rc.x && x < rc.x + rc.w && y >= rc.y && y < rc.y + rc.h;
}

Color toastAccent(ToastKind k) {
    switch (k) {
        case ToastKind::Success: return kGreen;
        case ToastKind::Warning: return kAmber;
        case ToastKind::Error:   return kRed;
        case ToastKind::Info:    return kBlue;
    }
    return kBlue;
}

std::string stripLeadingV(const std::string& v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) return v.substr(1);
    return v;
}

std::string formatBytesMB(int64_t bytes) {
    char buf[32];
    double mb = (double)std::max<int64_t>(0, bytes) / (1024.0 * 1024.0);
    if (mb < 0.1 && bytes > 0) {
        snprintf(buf, sizeof(buf), "%.1f KB", (double)bytes / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%.2f MB", mb);
    }
    return buf;
}

std::string formatSpeed(int64_t bps) {
    if (bps <= 0) return "";
    char buf[32];
    if (bps >= 1024 * 1024) {
        snprintf(buf, sizeof(buf), "%.2f MB/s", (double)bps / (1024.0 * 1024.0));
    } else {
        snprintf(buf, sizeof(buf), "%.0f KB/s", (double)bps / 1024.0);
    }
    return buf;
}

const char* updateErrText(UpdateErr e) {
    switch (e) {
        case UpdateErr::None:             return "";
        case UpdateErr::NoNetwork:        return tr(S::ErrNoNetwork);
        case UpdateErr::HttpError:        return tr(S::ErrHttp);
        case UpdateErr::PolicyBlocked:    return tr(S::ErrPolicy);
        case UpdateErr::BadManifest:      return tr(S::ErrBadManifest);
        case UpdateErr::InvalidChecksum:  return tr(S::ErrInvalidSha);
        case UpdateErr::ChecksumMismatch: return tr(S::ErrShaMismatch);
        case UpdateErr::WriteFailed:      return tr(S::ErrWrite);
        case UpdateErr::Cancelled:        return tr(S::UpdCancelled);
    }
    return tr(S::ErrHttp);
}

// Simple word-wrapped paragraph drawer (clips gracefully after `maxLines`).
void drawWrappedText(Renderer& r, const std::string& text, float x, float yStart, float lineH,
                     int fontSize, Color color, float maxWidth, int maxLines) {
    if (text.empty() || maxLines <= 0) return;

    std::vector<std::string> lines;
    size_t i = 0;
    while (i < text.size() && (int)lines.size() < maxLines) {
        while (i < text.size() && text[i] == ' ') ++i;
        if (i >= text.size()) break;

        std::string cur;
        size_t lineStart = i;
        while (i < text.size() && text[i] != '\n') {
            size_t nextSpace = text.find_first_of(" \n", i);
            if (nextSpace == std::string::npos) nextSpace = text.size();
            std::string word = text.substr(i, nextSpace - i);
            std::string candidate = cur.empty() ? word : (cur + " " + word);

            if (!cur.empty() && r.textWidth(candidate, fontSize, false) > maxWidth) {
                break;
            }
            cur = std::move(candidate);
            i = nextSpace;
            while (i < text.size() && text[i] == ' ') ++i;
        }
        if (i < text.size() && text[i] == '\n') ++i;
        if (cur.empty() && i == lineStart) break;
        lines.push_back(std::move(cur));
    }

    for (size_t li = 0; li < lines.size(); ++li) {
        r.textFit(lines[li], x, yStart + (float)li * lineH, fontSize, color, maxWidth);
    }
}

} // namespace

void Modals::showToast(const std::string& msg, ToastKind kind, float duration) {
    toastMsg_ = msg;
    toastKind_ = kind;
    toastTimer_ = duration;
    toastDur_ = duration > 0.1f ? duration : 0.1f;
}

void Modals::openDataLog(const GameRegistry& games, int gameIdx) {
    if (games.count() == 0) return;
    modal_ = ModalKind::DataLog;
    modalAlpha_ = 0.f;
    logGame_ = std::max(0, std::min(gameIdx, (int)games.count() - 1));
    reloadLog(games);
}

void Modals::openSettings() {
    modal_ = ModalKind::Settings;
    modalAlpha_ = 0.f;
    settingFocus_ = 0;
}

void Modals::openUpdate(Updater& updater, const GameRegistry& games, const Settings& settings) {
    modal_ = ModalKind::Update;
    modalAlpha_ = 0.f;
    updateAutoFocus_ = true;

    if (!updater.hasManifest() && !updater.isBusy()) {
        updater.startCheck(settings.manifestUrl, games);
    }
}

void Modals::close() {
    modal_ = ModalKind::None;
}

void Modals::reloadLog(const GameRegistry& games) {
    logLines_.clear();
    logScroll_ = 0;
    if (logGame_ < 0 || (size_t)logGame_ >= games.count()) return;
    const GameDef& d = games.def((size_t)logGame_);
    if (!d.logFile.empty()) {
        logLines_ = fsx::tailLines(d.logFile, 8192, 40);
        logScroll_ = maxLogScroll();
    }
}

int Modals::maxLogScroll() const {
    return std::max(0, (int)logLines_.size() - kLogVisible);
}

void Modals::cycleGame(const GameRegistry& games, int delta) {
    if (games.count() == 0) return;
    int n = (int)games.count();
    logGame_ = ((logGame_ + delta) % n + n) % n;
    reloadLog(games);
}

ModalCmd Modals::activateSettingRow(int row, const GameRegistry& games, Settings& settings) {
    if (row == 0) {
        settings.lang = (settings.lang == i18n::Lang::ID) ? i18n::Lang::EN : i18n::Lang::ID;
        i18n::setLang(settings.lang);
        if (!settings.save()) showToast(tr(S::SaveFailed), ToastKind::Error);
        return ModalCmd::None;
    }
    if (row == 1) {
        int carl = games.indexOf("carlnx");
        if (!settings.carlnxModded) {
            if (carl >= 0 && games.state((size_t)carl).modAvailable()) {
                settings.carlnxModded = true;
                if (!settings.save()) showToast(tr(S::SaveFailed), ToastKind::Error);
                else showToast(std::string(tr(S::ModeNow)) + tr(S::Modded), ToastKind::Success);
            } else {
                showToast(tr(S::ModUnavailable), ToastKind::Warning);
            }
        } else {
            settings.carlnxModded = false;
            if (!settings.save()) showToast(tr(S::SaveFailed), ToastKind::Error);
            else showToast(std::string(tr(S::ModeNow)) + tr(S::Vanilla), ToastKind::Info);
        }
        return ModalCmd::None;
    }
    if (row == 2) {
        return ModalCmd::ExitHbmenu;
    }
    return ModalCmd::None;
}

ModalCmd Modals::activateUpdateRow(int row, Updater& updater) {
    if (updater.isBusy()) return ModalCmd::None;

    UpdateProgress prog;
    std::vector<UpdateItem> items;
    updater.snapshot(prog, items);
    if (row < 0 || (size_t)row >= items.size()) return ModalCmd::None;

    const UpdateItem& sel = items[(size_t)row];
    if (sel.state == UpdateItemState::RestartRequired) {
        return ModalCmd::RestartSelf;
    }
    if ((sel.state == UpdateItemState::UpdateAvailable ||
         sel.state == UpdateItemState::NotInstalled) &&
        sel.hasRelease && !sel.artifacts.empty()) {
        updater.startInstall(row);
    }
    return ModalCmd::None;
}

void Modals::update(float dt) {
    if (toastTimer_ > 0.f) {
        toastTimer_ -= dt;
        if (toastTimer_ < 0.f) toastTimer_ = 0.f;
    }
    modalAlpha_ = approach(modalAlpha_, modal_ == ModalKind::None ? 0.f : 1.f, 18.f, dt);
}

ModalCmd Modals::handleButtons(uint64_t down, uint64_t nav, GameRegistry& games,
                               Settings& settings, Updater& updater) {
    if (modal_ == ModalKind::None) return ModalCmd::None;

    if (modal_ == ModalKind::Update) {
        UpdateProgress prog;
        std::vector<UpdateItem> items;
        updater.snapshot(prog, items);

        if (prog.busy) {
            // B cancels an in-flight manifest check or binary download cleanly.
            if ((down & HidNpadButton_B) && prog.phase != UpdatePhase::Verifying) {
                updater.requestCancel();
            }
            return ModalCmd::None;
        }

        if (down & (HidNpadButton_B | HidNpadButton_Minus)) {
            close();
            return ModalCmd::None;
        }
        if (!items.empty()) {
            int n = (int)items.size();
            if (nav & HidNpadButton_AnyUp) {
                updateFocus_ = (updateFocus_ + n - 1) % n;
            } else if (nav & HidNpadButton_AnyDown) {
                updateFocus_ = (updateFocus_ + 1) % n;
            }
            if (down & HidNpadButton_A) {
                return activateUpdateRow(updateFocus_, updater);
            }
        }
        if (down & HidNpadButton_X) {
            updateAutoFocus_ = true;
            updater.startCheck(settings.manifestUrl, games);
        }
        return ModalCmd::None;
    }

    if (down & (HidNpadButton_B | HidNpadButton_Minus)) {
        close();
        return ModalCmd::None;
    }

    if (modal_ == ModalKind::DataLog) {
        if (nav & HidNpadButton_AnyUp) {
            logScroll_ = std::max(0, logScroll_ - 1);
        } else if (nav & HidNpadButton_AnyDown) {
            logScroll_ = std::min(maxLogScroll(), logScroll_ + 1);
        }
        if (down & HidNpadButton_L) cycleGame(games, -1);
        else if (down & HidNpadButton_R) cycleGame(games, 1);
        if (down & HidNpadButton_X) {
            games.validateAll();
            updater.syncLocalStates(games);
            reloadLog(games);
            showToast(tr(S::Rescanned), ToastKind::Success);
        }
        return ModalCmd::None;
    }

    if (modal_ == ModalKind::Settings) {
        if (nav & HidNpadButton_AnyUp) {
            settingFocus_ = (settingFocus_ + 2) % 3;
        } else if (nav & HidNpadButton_AnyDown) {
            settingFocus_ = (settingFocus_ + 1) % 3;
        }
        if (down & HidNpadButton_A) {
            return activateSettingRow(settingFocus_, games, settings);
        }
        if ((nav & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) && settingFocus_ < 2) {
            return activateSettingRow(settingFocus_, games, settings);
        }
        if (down & HidNpadButton_Plus) {
            close();
        }
        return ModalCmd::None;
    }

    return ModalCmd::None;
}

ModalCmd Modals::handleTap(float x, float y, GameRegistry& games, Settings& settings,
                           Updater& updater) {
    if (modal_ == ModalKind::None) return ModalCmd::None;

    Action a = hitPrompts(modalPrompts_, x, y);

    if (modal_ == ModalKind::Update) {
        if (a == Action::Cancel) {
            updater.requestCancel();
            return ModalCmd::None;
        }
        if (updater.isBusy()) return ModalCmd::None;

        if (a == Action::Close) {
            close();
            return ModalCmd::None;
        }
        if (a == Action::Refresh) {
            updateAutoFocus_ = true;
            updater.startCheck(settings.manifestUrl, games);
            return ModalCmd::None;
        }
        if (a == Action::Activate) {
            return activateUpdateRow(updateFocus_, updater);
        }
        for (size_t i = 0; i < updateRows_.size(); ++i) {
            if (pointIn(updateRows_[i], x, y)) {
                if ((int)i == updateFocus_) {
                    return activateUpdateRow((int)i, updater);
                }
                updateFocus_ = (int)i;
                return ModalCmd::None;
            }
        }
        if (!pointIn(cardRect_, x, y)) {
            close();
        }
        return ModalCmd::None;
    }

    if (a == Action::Close) {
        close();
        return ModalCmd::None;
    }
    if (modal_ == ModalKind::DataLog && a == Action::Rescan) {
        games.validateAll();
        updater.syncLocalStates(games);
        reloadLog(games);
        showToast(tr(S::Rescanned), ToastKind::Success);
        return ModalCmd::None;
    }
    if (modal_ == ModalKind::Settings) {
        if (a == Action::Activate) {
            return activateSettingRow(settingFocus_, games, settings);
        }
        for (int i = 0; i < 3; ++i) {
            if (pointIn(settingRows_[i], x, y)) {
                settingFocus_ = i;
                return activateSettingRow(i, games, settings);
            }
        }
    }

    if (!pointIn(cardRect_, x, y)) {
        close();
    }
    return ModalCmd::None;
}

void Modals::draw(Renderer& r, const DashCtx& ctx) {
    if (modal_ != ModalKind::None) {
        float a = std::max(0.1f, modalAlpha_);
        r.fillRect({0, 0, (float)Renderer::W, (float)Renderer::H}, Color(2, 8, 22, (uint8_t)(175 * a)));
        if (modal_ == ModalKind::DataLog) drawDataLog(r, ctx, a);
        else if (modal_ == ModalKind::Settings) drawSettings(r, ctx, a);
        else if (modal_ == ModalKind::Update) drawUpdate(r, ctx, a);
    }
    drawToast(r);
}

void Modals::drawDataLog(Renderer& r, const DashCtx& ctx, float alpha) {
    cardRect_ = {70.f, 74.f, 1140.f, 560.f};
    r.fillRoundRect(cardRect_, 18.f, Color(10, 24, 58, (uint8_t)(244 * alpha)));
    r.strokeRoundRect(cardRect_, 18.f, 1.5f, Color(255, 255, 255, (uint8_t)(64 * alpha)));

    if (logGame_ < 0 || (size_t)logGame_ >= ctx.games.count()) return;
    const GameDef& d = ctx.games.def((size_t)logGame_);
    const GameState& st = ctx.games.state((size_t)logGame_);

    // Header
    float hy = cardRect_.y + 38.f;
    r.text(tr(S::DataLog), cardRect_.x + 30.f, hy, 26, kWhite.withAlpha(alpha), true);
    char slotBuf[64];
    snprintf(slotBuf, sizeof(slotBuf), "[L/R]  %s (%d/%zu)", d.title.c_str(), logGame_ + 1,
             ctx.games.count());
    r.text(slotBuf, cardRect_.x + cardRect_.w - 30.f, hy, 18, kMuted.withAlpha(alpha), true,
           HAlign::Right);
    r.fillRect({cardRect_.x + 24.f, cardRect_.y + 68.f, cardRect_.w - 48.f, 1.f},
               Color(255, 255, 255, (uint8_t)(38 * alpha)));

    // Left panel: BYOA Folder Health
    SDL_FRect left{cardRect_.x + 28.f, cardRect_.y + 88.f, 430.f, 396.f};
    r.fillRoundRect(left, 12.f, Color(255, 255, 255, (uint8_t)(16 * alpha)));
    r.strokeRoundRect(left, 12.f, 1.f, Color(255, 255, 255, (uint8_t)(34 * alpha)));

    float lx = left.x + 20.f;
    float ly = left.y + 28.f;
    r.text(tr(S::HealthTitle), lx, ly, 19, kWhite.withAlpha(alpha), true);
    ly += 28.f;
    r.textFit(d.installDir, lx, ly, 14, kMuted.withAlpha(alpha), left.w - 40.f);
    ly += 30.f;

    auto drawCheckRow = [&](const std::string& name, bool ok, bool info, const std::string& note) {
        if (ly > left.y + left.h - 24.f) return;
        Color ic = ok ? kGreen : (info ? kAmber : kRed);
        SDL_FRect ir{lx, ly - 9.f, 18.f, 18.f};
        r.texture(ctx.icons.get(ok ? Icon::Check : Icon::Cross), ir, ic.withAlpha(alpha));
        r.textFit(name, lx + 26.f, ly, 16, kWhite.withAlpha(alpha), left.w - 150.f);
        if (!note.empty()) {
            r.text(note, left.x + left.w - 20.f, ly, 14, ic.withAlpha(alpha), false, HAlign::Right);
        }
        ly += 30.f;
    };

    // NRO & symbols checks
    auto basename = [](const std::string& p) {
        size_t s = p.find_last_of('/');
        return s == std::string::npos ? p : p.substr(s + 1);
    };
    drawCheckRow(basename(d.vanillaNro), st.vanillaPresent, false,
                 st.vanillaPresent ? (st.version.empty() ? "OK" : st.version) : "MISSING");
    if (ctx.games.hasModMode((size_t)logGame_)) {
        drawCheckRow(basename(d.moddedNro), st.moddedPresent, true,
                     st.moddedPresent ? "OK" : "OPTIONAL");
        if (!d.symbolsFile.empty()) {
            drawCheckRow(basename(d.symbolsFile), st.symbolsPresent, true,
                         st.symbolsPresent ? "OK" : "OPTIONAL");
        }
    }

    // Divider before directories
    if (!st.dirs.empty()) {
        ly += 4.f;
        r.fillRect({lx, ly - 10.f, left.w - 40.f, 1.f},
                   Color(255, 255, 255, (uint8_t)(28 * alpha)));
        for (const DirCheck& dc : st.dirs) {
            std::string note;
            if (dc.files >= 0) {
                char fb[32];
                snprintf(fb, sizeof(fb), "%d %s", dc.files, tr(S::Files));
                note = fb;
            } else {
                note = dc.ok ? "OK" : "MISSING";
            }
            drawCheckRow(dc.name, dc.ok, dc.informational, note);
        }
    }

    // Right panel: Log tail viewer
    SDL_FRect right{left.x + left.w + 22.f, left.y, cardRect_.w - 56.f - left.w - 22.f, left.h};
    r.fillRoundRect(right, 12.f, Color(4, 10, 26, (uint8_t)(205 * alpha)));
    r.strokeRoundRect(right, 12.f, 1.f, Color(255, 255, 255, (uint8_t)(34 * alpha)));

    float rx = right.x + 20.f;
    float ry = right.y + 28.f;
    r.text(d.logFile.empty() ? tr(S::NotApplicable) : tr(S::LogTitle), rx, ry, 19,
           kWhite.withAlpha(alpha), true);

    if (d.logFile.empty()) {
        r.text(tr(S::NotApplicable), right.x + right.w * 0.5f, right.y + right.h * 0.52f, 17,
               kMuted.withAlpha(alpha * 0.8f), false, HAlign::Center);
    } else if (logLines_.empty()) {
        r.text(tr(S::NoLog), right.x + right.w * 0.5f, right.y + right.h * 0.48f, 17,
               kMuted.withAlpha(alpha * 0.8f), false, HAlign::Center);
        r.textFit(d.logFile, right.x + right.w * 0.5f, right.y + right.h * 0.56f, 14,
                  kMuted.withAlpha(alpha * 0.55f), right.w - 48.f, false, HAlign::Center);
    } else {
        float lineY = right.y + 62.f;
        const float lineH = 22.f;
        float maxW = right.w - 52.f;
        int end = std::min((int)logLines_.size(), logScroll_ + kLogVisible);
        for (int i = logScroll_; i < end; ++i) {
            Color lc(212, 224, 244, (uint8_t)(240 * alpha));
            if (logLines_[i].find("ERR") != std::string::npos ||
                logLines_[i].find("FAIL") != std::string::npos ||
                logLines_[i].find("error") != std::string::npos) {
                lc = kRed.withAlpha(alpha);
            } else if (logLines_[i].find("WARN") != std::string::npos) {
                lc = kAmber.withAlpha(alpha);
            }
            r.textFit(logLines_[i], rx, lineY, 14, lc, maxW);
            lineY += lineH;
        }

        // Scroll bar
        int total = (int)logLines_.size();
        if (total > kLogVisible) {
            SDL_FRect track{right.x + right.w - 14.f, right.y + 54.f, 4.f, right.h - 72.f};
            r.fillRoundRect(track, 2.f, Color(255, 255, 255, 32));
            float thumbH = std::max(24.f, track.h * ((float)kLogVisible / total));
            float t = (float)logScroll_ / std::max(1, maxLogScroll());
            float thumbY = track.y + (track.h - thumbH) * t;
            r.fillRoundRect({track.x, thumbY, track.w, thumbH}, 2.f,
                            Color(180, 210, 255, 190));
        }
    }

    // Bottom modal prompts
    float py = cardRect_.y + cardRect_.h - 38.f;
    modalPrompts_.clear();
    modalPrompts_.push_back({Btn::X, tr(S::Rescan), Action::Rescan});
    modalPrompts_.push_back({Btn::B, tr(S::Close), Action::Close});
    drawPrompts(r, modalPrompts_, cardRect_.x + cardRect_.w - 28.f, py, true);
    r.text(tr(S::Scroll), cardRect_.x + 28.f, py, 15, kMuted.withAlpha(alpha * 0.8f));
}

void Modals::drawSettings(Renderer& r, const DashCtx& ctx, float alpha) {
    cardRect_ = {280.f, 92.f, 720.f, 526.f};
    r.fillRoundRect(cardRect_, 18.f, Color(10, 24, 58, (uint8_t)(244 * alpha)));
    r.strokeRoundRect(cardRect_, 18.f, 1.5f, Color(255, 255, 255, (uint8_t)(64 * alpha)));

    float hy = cardRect_.y + 38.f;
    r.text(tr(S::Settings), cardRect_.x + 30.f, hy, 26, kWhite.withAlpha(alpha), true);
    r.text("v" GL_VERSION_STR, cardRect_.x + cardRect_.w - 30.f, hy, 16, kMuted.withAlpha(alpha),
           false, HAlign::Right);
    r.fillRect({cardRect_.x + 24.f, cardRect_.y + 68.f, cardRect_.w - 48.f, 1.f},
               Color(255, 255, 255, (uint8_t)(38 * alpha)));

    int carl = ctx.games.indexOf("carlnx");
    bool modReady = carl >= 0 && ctx.games.state((size_t)carl).modAvailable();
    const char* modeStr = ctx.settings.carlnxModded ? tr(S::Modded) : tr(S::Vanilla);
    Color modeColor = ctx.settings.carlnxModded ? kAmber : (modReady ? kGreen : kMuted);

    struct Row {
        const char* label;
        const char* value;
        Color valColor;
    };
    const Row rows[3] = {
        {tr(S::Language), tr(S::LangValue), kBlue},
        {tr(S::LaunchModeLabel), modeStr, modeColor},
        {tr(S::ExitHb), "", kRed},
    };

    float ry = cardRect_.y + 88.f;
    for (int i = 0; i < 3; ++i) {
        bool focused = (i == settingFocus_);
        SDL_FRect rc{cardRect_.x + 28.f, ry, cardRect_.w - 56.f, 54.f};
        settingRows_[i] = rc;
        r.fillRoundRect(rc, 10.f, Color(255, 255, 255, (uint8_t)((focused ? 44 : 18) * alpha)));
        if (focused) {
            r.strokeRoundRect(rc, 10.f, 2.f, Color(255, 255, 255, (uint8_t)(210 * alpha)));
        }
        r.text(rows[i].label, rc.x + 20.f, rc.y + rc.h * 0.5f, 19,
               (i == 2 ? kRed : kWhite).withAlpha(alpha), focused || i == 2);
        if (rows[i].value[0] != '\0') {
            r.text(rows[i].value, rc.x + rc.w - 20.f, rc.y + rc.h * 0.5f, 18,
                   rows[i].valColor.withAlpha(alpha), true, HAlign::Right);
        }
        ry += 66.f;
    }

    // About box
    SDL_FRect about{cardRect_.x + 28.f, ry + 12.f, cardRect_.w - 56.f, 168.f};
    r.fillRoundRect(about, 12.f, Color(4, 10, 26, (uint8_t)(170 * alpha)));
    r.strokeRoundRect(about, 12.f, 1.f, Color(255, 255, 255, (uint8_t)(30 * alpha)));

    float ax = about.x + 20.f;
    float ay = about.y + 26.f;
    r.text(tr(S::About), ax, ay, 18, kWhite.withAlpha(alpha), true);
    r.text(std::string("AppletType: ") + sys::appletTypeName(), about.x + about.w - 20.f, ay, 14,
           (ctx.fullRam ? kGreen : kRed).withAlpha(alpha), true, HAlign::Right);
    ay += 30.f;
    r.textFit(tr(S::About1), ax, ay, 15, kMuted.withAlpha(alpha), about.w - 40.f);
    ay += 26.f;
    r.textFit(tr(S::About2), ax, ay, 15, kMuted.withAlpha(alpha), about.w - 40.f);
    ay += 26.f;
    r.textFit(tr(S::About3), ax, ay, 15, kMuted.withAlpha(alpha), about.w - 40.f);
    ay += 26.f;
    r.textFit(tr(S::About4), ax, ay, 14, Color(150, 175, 215, (uint8_t)(220 * alpha)),
              about.w - 40.f);

    // Bottom modal prompts
    float py = cardRect_.y + cardRect_.h - 38.f;
    modalPrompts_.clear();
    modalPrompts_.push_back({Btn::A, tr(S::Change), Action::Activate});
    modalPrompts_.push_back({Btn::B, tr(S::Close), Action::Close});
    drawPrompts(r, modalPrompts_, cardRect_.x + cardRect_.w - 28.f, py, true);
}

void Modals::drawUpdate(Renderer& r, const DashCtx& ctx, float alpha) {
    cardRect_ = {70.f, 74.f, 1140.f, 560.f};
    r.fillRoundRect(cardRect_, 18.f, Color(10, 24, 58, (uint8_t)(244 * alpha)));
    r.strokeRoundRect(cardRect_, 18.f, 1.5f, Color(255, 255, 255, (uint8_t)(64 * alpha)));

    UpdateProgress prog;
    std::vector<UpdateItem> items;
    ctx.updater.snapshot(prog, items);

    if (!items.empty()) {
        updateFocus_ = std::max(0, std::min(updateFocus_, (int)items.size() - 1));
        if (updateAutoFocus_) {
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].state == UpdateItemState::UpdateAvailable ||
                    items[i].state == UpdateItemState::RestartRequired) {
                    updateFocus_ = (int)i;
                    break;
                }
            }
            updateAutoFocus_ = false;
        }
    } else {
        updateFocus_ = 0;
    }

    // Header
    float hy = cardRect_.y + 38.f;
    r.text(tr(S::UpdateTitle), cardRect_.x + 30.f, hy, 26, kWhite.withAlpha(alpha), true);
    std::string meta = prog.updatedAt.empty()
                           ? std::string("GantonLauncher/") + GL_VERSION_STR + " \xE2\x80\xA2 HTTPS + SHA-256"
                           : prog.updatedAt;
    r.text(meta, cardRect_.x + cardRect_.w - 30.f, hy, 15, kMuted.withAlpha(alpha), false,
           HAlign::Right);
    r.fillRect({cardRect_.x + 24.f, cardRect_.y + 68.f, cardRect_.w - 48.f, 1.f},
               Color(255, 255, 255, (uint8_t)(38 * alpha)));

    // Left panel: Selectable component list
    SDL_FRect left{cardRect_.x + 28.f, cardRect_.y + 88.f, 444.f, 396.f};
    r.fillRoundRect(left, 12.f, Color(255, 255, 255, (uint8_t)(16 * alpha)));
    r.strokeRoundRect(left, 12.f, 1.f, Color(255, 255, 255, (uint8_t)(34 * alpha)));

    updateRows_.clear();
    if (items.empty()) {
        const char* emptyMsg =
            (prog.phase == UpdatePhase::CheckingManifest) ? tr(S::UpdChecking) : tr(S::UpdIdle);
        drawWrappedText(r, emptyMsg, left.x + 24.f, left.y + left.h * 0.46f, 24.f, 16,
                        kMuted.withAlpha(alpha * 0.85f), left.w - 48.f, 3);
    } else {
        updateRows_.assign(items.size(), SDL_FRect{0, 0, 0, 0});
        float ry = left.y + 16.f;
        const float rowH = 82.f;
        const float rowGap = 12.f;

        for (size_t i = 0; i < items.size(); ++i) {
            if (ry + rowH > left.y + left.h - 10.f) break;
            const UpdateItem& it = items[i];
            bool focused = ((int)i == updateFocus_);
            bool downloadingThis = prog.busy && prog.activeItem == (int)i;

            SDL_FRect rc{left.x + 14.f, ry, left.w - 28.f, rowH};
            updateRows_[i] = rc;

            r.fillRoundRect(rc, 10.f,
                            Color(255, 255, 255, (uint8_t)((focused ? 44 : 16) * alpha)));
            if (downloadingThis) {
                r.strokeRoundRect(rc, 10.f, 2.f, kBlue.withAlpha(alpha));
            } else if (focused) {
                r.strokeRoundRect(rc, 10.f, 2.f, Color(255, 255, 255, (uint8_t)(215 * alpha)));
            }

            // State badge pill
            const char* pillTxt = tr(S::ComingSoon);
            Color pillCol = kGrey;
            switch (it.state) {
                case UpdateItemState::UpdateAvailable:
                    pillTxt = tr(S::StateUpdateAvail);
                    pillCol = kGreen;
                    break;
                case UpdateItemState::RestartRequired:
                    pillTxt = tr(S::StateRestart);
                    pillCol = kAmber;
                    break;
                case UpdateItemState::UpToDate:
                    pillTxt = tr(S::StateUpToDate);
                    pillCol = kBlue;
                    break;
                case UpdateItemState::NotInstalled:
                    pillTxt = tr(S::StateNotInstalled);
                    pillCol = kAmber;
                    break;
                case UpdateItemState::NoRelease:
                    pillTxt = tr(S::ComingSoon);
                    pillCol = kGrey;
                    break;
            }

            int pw = r.textWidth(pillTxt, 12, true);
            SDL_FRect pr{rc.x + rc.w - (pw + 18.f) - 14.f, rc.y + 15.f, pw + 18.f, 22.f};
            r.fillRoundRect(pr, 11.f, Color(pillCol.r, pillCol.g, pillCol.b, (uint8_t)(46 * alpha)));
            r.strokeRoundRect(pr, 11.f, 1.f,
                              Color(pillCol.r, pillCol.g, pillCol.b, (uint8_t)(155 * alpha)));
            r.text(pillTxt, pr.x + pr.w * 0.5f, pr.y + 11.f, 12, pillCol.withAlpha(alpha), true,
                   HAlign::Center);

            // Title & version line
            float maxTitleW = pr.x - (rc.x + 16.f) - 10.f;
            r.textFit(it.title, rc.x + 16.f, rc.y + 26.f, 19, kWhite.withAlpha(alpha), maxTitleW,
                      true);

            std::string verLine;
            std::string loc = it.installed
                                  ? (it.localVersion.empty() ? "?" : ("v" + stripLeadingV(it.localVersion)))
                                  : "--";
            if (it.hasRelease && !it.remoteVersion.empty()) {
                std::string rem = "v" + stripLeadingV(it.remoteVersion);
                if (it.installed && loc == rem) verLine = loc;
                else verLine = loc + "  ->  " + rem;
                if (!it.channel.empty()) verLine += "  [" + it.channel + "]";
            } else {
                verLine = loc;
            }
            r.textFit(verLine, rc.x + 16.f, rc.y + 56.f, 14, kMuted.withAlpha(alpha),
                      rc.w - 32.f);

            ry += rowH + rowGap;
        }
    }

    // Right panel: Release Notes + Live Download Progress
    SDL_FRect right{left.x + left.w + 20.f, left.y, cardRect_.w - 56.f - left.w - 20.f, left.h};
    r.fillRoundRect(right, 12.f, Color(4, 10, 26, (uint8_t)(205 * alpha)));
    r.strokeRoundRect(right, 12.f, 1.f, Color(255, 255, 255, (uint8_t)(34 * alpha)));

    float rx = right.x + 22.f;
    float ry = right.y + 28.f;
    r.text(tr(S::ChangelogTitle), rx, ry, 19, kWhite.withAlpha(alpha), true);

    if (!items.empty()) {
        const UpdateItem& sel = items[(size_t)updateFocus_];
        std::string head = sel.title;
        if (sel.hasRelease && !sel.remoteVersion.empty()) {
            head += "  v" + stripLeadingV(sel.remoteVersion);
            if (!sel.channel.empty()) head += " (" + sel.channel + ")";
        }
        Color hc = (sel.state == UpdateItemState::UpdateAvailable) ? kGreen : kBlue;
        r.textFit(head, rx, right.y + 60.f, 17, hc.withAlpha(alpha), right.w - 44.f, true);

        std::string locV = sel.installed
                               ? (sel.localVersion.empty() ? "?" : ("v" + stripLeadingV(sel.localVersion)))
                               : "--";
        std::string remV = (sel.hasRelease && !sel.remoteVersion.empty())
                               ? ("v" + stripLeadingV(sel.remoteVersion))
                               : "--";
        std::string verSummary = std::string(tr(S::LocalVerLabel)) + locV + "   \xE2\x80\xA2   " +
                                 tr(S::RemoteVerLabel) + remV;
        r.textFit(verSummary, rx, right.y + 86.f, 14, kMuted.withAlpha(alpha), right.w - 44.f);

        if (!sel.artifacts.empty()) {
            std::string pkg = tr(S::ArtifactsLabel);
            for (size_t ai = 0; ai < sel.artifacts.size(); ++ai) {
                if (ai > 0) pkg += " + ";
                pkg += sel.artifacts[ai].name;
            }
            r.textFit(pkg, rx, right.y + 112.f, 14, Color(150, 195, 245, (uint8_t)(235 * alpha)),
                      right.w - 44.f);
        }

        r.fillRect({rx, right.y + 130.f, right.w - 44.f, 1.f},
                   Color(255, 255, 255, (uint8_t)(26 * alpha)));

        const std::string& notes =
            (sel.hasRelease && !sel.changelog.empty()) ? sel.changelog : std::string(tr(S::NoChangelog));
        drawWrappedText(r, notes, rx, right.y + 152.f, 23.f, 15,
                        Color(225, 234, 248, (uint8_t)(240 * alpha)), right.w - 44.f, 4);
    } else {
        drawWrappedText(r, tr(S::About3), rx, right.y + 100.f, 24.f, 15,
                        kMuted.withAlpha(alpha * 0.85f), right.w - 44.f, 3);
    }

    // Bottom status & progress inset box inside right panel
    SDL_FRect pbox{right.x + 16.f, right.y + right.h - 134.f, right.w - 32.f, 118.f};
    r.fillRoundRect(pbox, 10.f, Color(2, 7, 18, (uint8_t)(220 * alpha)));
    r.strokeRoundRect(pbox, 10.f, 1.f, Color(255, 255, 255, (uint8_t)(30 * alpha)));

    Color stCol = kBlue;
    std::string stMsg;
    switch (prog.phase) {
        case UpdatePhase::Idle:
            stCol = kBlue;
            stMsg = tr(S::UpdIdle);
            break;
        case UpdatePhase::CheckingManifest:
            stCol = kBlue;
            stMsg = tr(S::UpdChecking);
            break;
        case UpdatePhase::Ready:
            if (ctx.updater.availableCount() > 0) {
                stCol = kGreen;
                stMsg = tr(S::UpdReadyFound);
            } else {
                stCol = kBlue;
                stMsg = tr(S::UpdReadyNone);
            }
            break;
        case UpdatePhase::Downloading: {
            stCol = kBlue;
            char fbuf[48];
            if (prog.fileCount > 1) {
                snprintf(fbuf, sizeof(fbuf), "(%d/%d) ", prog.fileIndex, prog.fileCount);
            } else {
                fbuf[0] = '\0';
            }
            stMsg = std::string(tr(S::UpdDownloading)) + fbuf + prog.currentFile;
            break;
        }
        case UpdatePhase::Verifying:
        case UpdatePhase::Applying:
            stCol = kAmber;
            stMsg = tr(S::UpdVerifying);
            break;
        case UpdatePhase::Completed:
            stCol = kGreen;
            if (ctx.updater.selfUpdated() && prog.activeItem == 0) {
                stMsg = tr(S::UpdSelfDone);
            } else {
                stMsg = std::string(tr(S::UpdDone)) + prog.detail;
            }
            break;
        case UpdatePhase::Cancelled:
            stCol = kAmber;
            stMsg = tr(S::UpdCancelled);
            break;
        case UpdatePhase::Error:
            stCol = kRed;
            stMsg = updateErrText(prog.err);
            break;
    }

    r.fillCircle(pbox.x + 22.f, pbox.y + 26.f, 5.f, stCol.withAlpha(alpha));
    r.textFit(stMsg, pbox.x + 36.f, pbox.y + 26.f, 15, kWhite.withAlpha(alpha), pbox.w - 52.f,
              true);

    // Progress bar track
    SDL_FRect track{pbox.x + 18.f, pbox.y + 52.f, pbox.w - 36.f, 16.f};
    r.fillRoundRect(track, 8.f, Color(255, 255, 255, (uint8_t)(24 * alpha)));

    std::string leftSub;
    std::string rightSub;

    if (prog.phase == UpdatePhase::Downloading && prog.bytesTotal > 0) {
        double frac = std::max(0.0, std::min(1.0, (double)prog.bytesNow / (double)prog.bytesTotal));
        float fw = std::max(14.f, (float)(track.w * frac));
        r.fillRoundRect({track.x, track.y, fw, track.h}, 8.f, kBlue.withAlpha(alpha));

        char pctBuf[64];
        snprintf(pctBuf, sizeof(pctBuf), "%s / %s  (%d%%)", formatBytesMB(prog.bytesNow).c_str(),
                 formatBytesMB(prog.bytesTotal).c_str(), (int)std::lround(frac * 100.0));
        leftSub = pctBuf;
        rightSub = formatSpeed(prog.speedBps);
    } else if (prog.busy) {
        float segW = track.w * 0.28f;
        float pos = 0.5f + 0.5f * std::sin(ctx.time * 3.8f);
        float sx = track.x + (track.w - segW) * pos;
        Color bc = (prog.phase == UpdatePhase::Verifying) ? kAmber : kBlue;
        r.fillRoundRect({sx, track.y, segW, track.h}, 8.f, bc.withAlpha(alpha));

        leftSub = (prog.bytesNow > 0) ? formatBytesMB(prog.bytesNow) : "HTTPS \xE2\x80\xA2 GitHub";
        rightSub = (prog.phase == UpdatePhase::Verifying) ? "mbedtls SHA-256"
                                                          : formatSpeed(prog.speedBps);
    } else {
        if (prog.phase == UpdatePhase::Completed) {
            r.fillRoundRect(track, 8.f, kGreen.withAlpha(alpha * 0.85f));
            leftSub = "SHA-256 OK";
        } else if (prog.phase == UpdatePhase::Error) {
            r.strokeRoundRect(track, 8.f, 1.f, kRed.withAlpha(alpha * 0.7f));
            leftSub = prog.detail;
        } else {
            leftSub = ctx.settings.manifestUrl;
        }
    }

    if (!leftSub.empty()) {
        Color lc = (prog.phase == UpdatePhase::Error) ? kRed : kMuted;
        r.textFit(leftSub, track.x, pbox.y + 92.f, 13, lc.withAlpha(alpha * 0.9f),
                  track.w - (rightSub.empty() ? 0.f : 110.f));
    }
    if (!rightSub.empty()) {
        r.text(rightSub, track.x + track.w, pbox.y + 92.f, 13, kBlue.withAlpha(alpha), true,
               HAlign::Right);
    }

    // Bottom modal prompts
    float py = cardRect_.y + cardRect_.h - 38.f;
    modalPrompts_.clear();
    if (prog.busy) {
        if (prog.phase != UpdatePhase::Verifying) {
            modalPrompts_.push_back({Btn::B, tr(S::Cancel), Action::Cancel});
        }
    } else {
        if (!items.empty()) {
            const UpdateItem& sel = items[(size_t)updateFocus_];
            if (sel.state == UpdateItemState::RestartRequired) {
                modalPrompts_.push_back({Btn::A, tr(S::RestartBtn), Action::Activate});
            } else if (sel.state == UpdateItemState::UpdateAvailable) {
                modalPrompts_.push_back({Btn::A, tr(S::UpdateBtn), Action::Activate});
            } else if (sel.state == UpdateItemState::NotInstalled && sel.hasRelease) {
                modalPrompts_.push_back({Btn::A, tr(S::InstallBtn), Action::Activate});
            }
        }
        modalPrompts_.push_back({Btn::X, tr(S::Refresh), Action::Refresh});
        modalPrompts_.push_back({Btn::B, tr(S::Close), Action::Close});
    }
    drawPrompts(r, modalPrompts_, cardRect_.x + cardRect_.w - 28.f, py, true);
    r.text("GPL-3.0 \xE2\x80\xA2 Strictly BYOA (SHA-256 Verified)", cardRect_.x + 28.f, py, 14,
           kMuted.withAlpha(alpha * 0.75f));
}

void Modals::drawToast(Renderer& r) {
    if (toastTimer_ <= 0.f || toastMsg_.empty()) return;
    float fadeIn = std::min(1.f, (toastDur_ - toastTimer_) / 0.12f);
    float fadeOut = std::min(1.f, toastTimer_ / 0.30f);
    float a = std::max(0.f, std::min(fadeIn, fadeOut));

    Color acc = toastAccent(toastKind_);
    const int fs = 17;
    float tw = (float)r.textWidth(toastMsg_, fs, true);
    float w = std::min(tw + 58.f, 1120.f);
    float h = 44.f;
    float cy = 602.f;
    SDL_FRect rc{(Renderer::W - w) * 0.5f, cy - h * 0.5f, w, h};
    r.fillRoundRect(rc, h * 0.5f, Color(8, 20, 48, (uint8_t)(232 * a)));
    r.strokeRoundRect(rc, h * 0.5f, 1.5f, acc.withAlpha(0.75f * a));
    r.fillCircle(rc.x + 22.f, cy, 5.f, acc.withAlpha(a));
    r.textFit(toastMsg_, rc.x + 38.f, cy, fs, kWhite.withAlpha(a), w - 56.f, true);
}
