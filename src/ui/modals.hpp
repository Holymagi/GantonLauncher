// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/games.hpp"
#include "config/settings.hpp"
#include "net/updater.hpp"
#include "ui/dashboard.hpp"
#include "ui/renderer.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class ToastKind { Info, Success, Warning, Error };
enum class ModalKind { None, DataLog, Settings, Update };
enum class ModalCmd { None, ExitHbmenu, RestartSelf };

class Modals {
public:
    void showToast(const std::string& msg, ToastKind kind = ToastKind::Info, float duration = 3.2f);

    ModalKind active() const { return modal_; }
    void openDataLog(const GameRegistry& games, int gameIdx);
    void openSettings();
    void openUpdate(Updater& updater, const GameRegistry& games, const Settings& settings);
    void close();

    void update(float dt);

    // Input handlers (returns exit or self-restart command when requested).
    ModalCmd handleButtons(uint64_t down, uint64_t nav, GameRegistry& games, Settings& settings,
                           Updater& updater);
    ModalCmd handleTap(float x, float y, GameRegistry& games, Settings& settings,
                       Updater& updater);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    void reloadLog(const GameRegistry& games);
    int  maxLogScroll() const;
    void cycleGame(const GameRegistry& games, int delta);
    ModalCmd activateSettingRow(int row, const GameRegistry& games, Settings& settings);
    ModalCmd activateUpdateRow(int row, Updater& updater);

    void drawDataLog(Renderer& r, const DashCtx& ctx, float alpha);
    void drawSettings(Renderer& r, const DashCtx& ctx, float alpha);
    void drawUpdate(Renderer& r, const DashCtx& ctx, float alpha);
    void drawToast(Renderer& r);

    ModalKind modal_ = ModalKind::None;
    float modalAlpha_ = 0.f;
    SDL_FRect cardRect_{0, 0, 0, 0};
    std::vector<Prompt> modalPrompts_;

    // Data & Log state
    int logGame_ = 0;
    std::vector<std::string> logLines_;
    int logScroll_ = 0;
    static constexpr int kLogVisible = 14;

    // Settings state
    int settingFocus_ = 0;
    SDL_FRect settingRows_[3] = {};

    // Update modal state
    int updateFocus_ = 0;
    bool updateAutoFocus_ = false;
    std::vector<SDL_FRect> updateRows_;

    // Toast state
    std::string toastMsg_;
    ToastKind toastKind_ = ToastKind::Info;
    float toastTimer_ = 0.f;
    float toastDur_ = 3.2f;
};
