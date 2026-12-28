// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui/dashboard.hpp"
#include "ui/icons.hpp"
#include "ui/renderer.hpp"
#include "ui/theme.hpp"

#include <string>
#include <vector>

namespace ui {

// Global layout & safe-area constants (1280x720 fixed canvas)
inline constexpr float kTopBarH    = 56.f;
inline constexpr float kFooterY    = 668.f;
inline constexpr float kFooterH    = 52.f;
inline constexpr float kFooterCY   = 694.f;
inline constexpr float kSafeTop    = 60.f;
inline constexpr float kSafeBottom = 664.f;
inline constexpr float kPadX       = 40.f;
inline constexpr float kRightX     = 1240.f;
inline constexpr float kToastSafeY = 84.f;

inline bool rectContains(const SDL_FRect& r, float x, float y) {
    return r.w > 0.f && r.h > 0.f && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// Nest-safe RAII scissor clip guard that guarantees content NEVER bleeds over TopBar or FooterBar.
class ScopedClip {
public:
    ScopedClip(Renderer& r, SDL_FRect area) : r_(r) {
        if (area.y < kTopBarH) {
            float diff = kTopBarH - area.y;
            area.y = kTopBarH;
            area.h = area.h > diff ? (area.h - diff) : 0.f;
        }
        if (area.y + area.h > kFooterY - 1.f) {
            area.h = (kFooterY - 1.f) - area.y;
        }
        if (area.h < 0.f) area.h = 0.f;

        hadPrev_ = (SDL_RenderIsClipEnabled(r_.sdl()) == SDL_TRUE);
        if (hadPrev_) {
            SDL_RenderGetClipRect(r_.sdl(), &prev_);
            float x0 = area.x > (float)prev_.x ? area.x : (float)prev_.x;
            float y0 = area.y > (float)prev_.y ? area.y : (float)prev_.y;
            float x1 = (area.x + area.w) < (float)(prev_.x + prev_.w)
                           ? (area.x + area.w)
                           : (float)(prev_.x + prev_.w);
            float y1 = (area.y + area.h) < (float)(prev_.y + prev_.h)
                           ? (area.y + area.h)
                           : (float)(prev_.y + prev_.h);
            area = {x0, y0, x1 > x0 ? (x1 - x0) : 0.f, y1 > y0 ? (y1 - y0) : 0.f};
        }
        r_.setClip(area);
    }
    ~ScopedClip() {
        if (hadPrev_) {
            SDL_RenderSetClipRect(r_.sdl(), &prev_);
        } else {
            r_.clearClip();
        }
    }

    ScopedClip(const ScopedClip&) = delete;
    ScopedClip& operator=(const ScopedClip&) = delete;

private:
    Renderer& r_;
    bool hadPrev_ = false;
    SDL_Rect prev_{0, 0, 0, 0};
};

// ---- TopBar ----
struct TopBarModel {
    bool isHomeTabs = false;
    int activeHomeTab = 0; // 0 = Beranda, 1 = Pustaka, 2 = Custom, 3 = Utilitas
    std::vector<std::string> breadcrumbs; // e.g. {"Beranda", "CarlNX"}

    // Populated during drawTopBar() for touch hit-testing
    SDL_FRect homeTabRects[4] = {};
    SDL_FRect breadcrumbBackRect{0, 0, 0, 0};
    SDL_FRect hwPillRect{0, 0, 0, 0};
};

void drawTopBar(Renderer& r, const DashCtx& ctx, TopBarModel& model);

// ---- FooterBar ----
enum class FooterVariant {
    Default,      // "vX.Y.Z • Ganton Project"
    SettingsGpl,  // "GPL-3.0 • vX.Y.Z • Ganton Project"
    DeviceFps,    // "UI: XX FPS • vX.Y.Z • Ganton Project"
};

struct FooterItem {
    Btn btn = Btn::None;
    std::string label;
    int actionId = 0;
    SDL_FRect rect{0, 0, 0, 0};
    Btn btn2 = Btn::None; // second badge for a pair such as [L][R]
};

void drawFooterBar(Renderer& r, const DashCtx& ctx, std::vector<FooterItem>& items,
                   FooterVariant variant = FooterVariant::Default);
int  hitFooterBar(const std::vector<FooterItem>& items, float x, float y);

// ---- Hero banner ----
// Draws the current hero (cross-fading from the previous one) cropped to `rc` without distortion.
// `focalY`: which vertical part survives the crop, 0 = top.
void drawHeroBanner(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, float focalY = 0.f);

// ---- GlassCard & Focus Ring ----
void drawFocusRing(Renderer& r, const SDL_FRect& rc, float radius, float alpha, ThemeId theme);
void drawGlassCard(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, float radius = 14.f,
                   bool focused = false, float focusAlpha = 1.f);

// ---- Badges / Status Pills ----
enum class BadgeTone {
    Emerald,       // translucent emerald glass + bright emerald text/border
    SolidEmerald,  // solid bright emerald fill + dark bold text
    Amber,         // translucent warm amber + amber text/border
    Red,           // translucent crimson + red text/border
    Blue,          // translucent sky blue + blue text/border
    Neutral,       // dark slate glass + soft grey-white text
};

BadgeTone statusTone(GameStatus s); // one colour per game status, shared by all screens

float measureBadgePill(Renderer& r, const std::string& text, int fontSize = 13,
                       bool withDot = false, bool withIcon = false);
SDL_FRect drawBadgePill(Renderer& r, float x, float yCenter, const std::string& text,
                        BadgeTone tone, ThemeId theme = kDefaultTheme, int fontSize = 13,
                        bool withDot = false, const IconSet* icons = nullptr,
                        Icon icon = Icon::Check, HAlign align = HAlign::Left);

// ---- Buttons & Controls ----
void drawPrimaryButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                       const std::string& label, bool focused, Icon leadingIcon = Icon::Count,
                       Btn leadingBtn = Btn::None, float radius = 11.f);

void drawSecondaryButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                         const std::string& label, bool focused, Icon leadingIcon = Icon::Count,
                         Btn leadingBtn = Btn::None, float radius = 11.f);

void drawIconButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, Icon icon,
                    bool focused, float radius = 10.f);

SDL_FRect drawToggleSwitch(Renderer& r, const DashCtx& ctx, float rightX, float yCenter, bool on);

// ---- Sub-Tab Bar ([L] Tab1 • Tab2 • ... [R]) ----
void drawSubTabBar(Renderer& r, const DashCtx& ctx, float centerX, float yCenter,
                   const std::vector<const char*>& tabs, int activeIdx,
                   std::vector<SDL_FRect>& outRects);

// ---- Non-blocking Amber Warning Banner ----
void drawWarningBanner(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                       const std::string& text, const char* btn1Label, bool btn1Focused,
                       SDL_FRect& outBtn1Rect, const char* btn2Label, bool btn2Focused,
                       SDL_FRect& outBtn2Rect);

// ---- Settings Left Split-Screen Sidebar (reusable in Stage 2) ----
struct SidebarEntry {
    Icon icon = Icon::Gear;
    const char* label = "";
    int badgeCount = 0; // >0 draws solid emerald circular count badge (e.g. "1" on Pembaruan Otomatis)
    SDL_FRect rect{0, 0, 0, 0};
};

void drawSettingsSidebar(Renderer& r, const DashCtx& ctx, const char* headerTitle,
                         Icon headerIcon, std::vector<SidebarEntry>& entries, int activeIdx,
                         bool sidebarFocused);

// ---- Top Safe-Zone Toast ----
enum class ToastKind { Info, Success, Warning, Error };

void drawSafeToast(Renderer& r, const std::string& msg, Color accent, float alpha);

class ToastManager {
public:
    void show(const std::string& msg, ToastKind kind = ToastKind::Info, float duration = 3.0f);
    bool active() const { return timer_ > 0.f && !msg_.empty(); }
    void update(float dt);
    void draw(Renderer& r, ThemeId theme) const;

private:
    std::string msg_;
    ToastKind kind_ = ToastKind::Info;
    float timer_ = 0.f;
    float dur_ = 3.0f;
};

} // namespace ui
