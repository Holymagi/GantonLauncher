// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/components.hpp"
#include "ui/bar_layout.hpp"
#include "ui/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;

namespace ui {

namespace {

const Color kWhite(245, 250, 252, 255);
const Color kTextMuted(162, 178, 188, 255);
const Color kTextDim(118, 134, 146, 255);
const Color kEmerald(38, 217, 108, 255);
const Color kEmeraldSoft(126, 242, 168, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);
const Color kBlue(56, 165, 248, 255);

SDL_FRect inflateRect(const SDL_FRect& r, float d) {
    return {r.x - d, r.y - d, r.w + 2.f * d, r.h + 2.f * d};
}

// Switch-authentic color-coded circular button badge for FooterBar
void drawColorButtonBadge(Renderer& r, Btn b, float x, float yCenter) {
    Color bg(148, 163, 184, 255);
    const char* txt = "?";
    switch (b) {
        case Btn::A:     bg = Color(46, 213, 115, 255);  txt = "A";  break;
        case Btn::B:     bg = Color(235, 87, 87, 255);   txt = "B";  break;
        case Btn::X:     bg = Color(56, 161, 243, 255);  txt = "X";  break;
        case Btn::Y:     bg = Color(242, 185, 59, 255);  txt = "Y";  break;
        case Btn::Plus:  bg = Color(148, 163, 184, 235); txt = "+";  break;
        case Btn::Minus: bg = Color(148, 163, 184, 235); txt = "-";  break;
        case Btn::L:     bg = Color(72, 86, 100, 235);   txt = "L";  break;
        case Btn::R:     bg = Color(72, 86, 100, 235);   txt = "R";  break;
        case Btn::ZL:    bg = Color(72, 86, 100, 235);   txt = "ZL"; break;
        case Btn::ZR:    bg = Color(72, 86, 100, 235);   txt = "ZR"; break;
        case Btn::None:  return;
    }
    const float rad = 10.5f;
    r.fillCircle(x + rad, yCenter, rad, bg);
    r.text(txt, x + rad, yCenter, 12, Color(10, 16, 18, 255), true, HAlign::Center);
}

void drawShoulderKeycap(Renderer& r, const char* label, float x, float yCenter) {
    SDL_FRect cap{x, yCenter - 10.f, 24.f, 20.f};
    r.fillRoundRect(cap, 5.f, Color(255, 255, 255, 18));
    r.strokeRoundRect(cap, 5.f, 1.f, Color(255, 255, 255, 52));
    r.text(label, cap.x + cap.w * 0.5f, yCenter, 11, kTextMuted, true, HAlign::Center);
}

// Selected (tinted + thin border) or pressed state of one entry in a segmented tab bar.
void drawTabPill(Renderer& r, const SDL_FRect& rc, const ThemePalette& pal, bool active,
                 bool pressed) {
    if (!active && !pressed) return;
    const float rad = rc.h * 0.5f;
    r.fillRoundRect(rc, rad, Color(pal.accent.r, pal.accent.g, pal.accent.b, active ? 46 : 28));
    if (active) r.strokeRoundRect(rc, rad, 1.f, pal.accent.withAlpha(0.55f));
}

// Largest font size (down to 11) at which `label` fits, so longer translations never overflow.
int fitFontSize(Renderer& r, const std::string& label, int size, float maxW) {
    while (size > 11 && (float)r.textWidth(label, size, true) > maxW) --size;
    return size;
}

void drawMiniJoyconGlyph(Renderer& r, float x, float yCenter, Color col) {
    SDL_FRect left{x, yCenter - 6.5f, 6.f, 13.f};
    SDL_FRect right{x + 8.f, yCenter - 6.5f, 6.f, 13.f};
    r.strokeRoundRect(left, 2.5f, 1.2f, col);
    r.strokeRoundRect(right, 2.5f, 1.2f, col);
    r.fillCircle(x + 3.f, yCenter - 2.f, 1.1f, col);
    r.fillCircle(x + 11.f, yCenter + 2.f, 1.1f, col);
}

} // namespace

// ---------------------------------------------------------------- TopBar

void drawTopBar(Renderer& r, const DashCtx& ctx, TopBarModel& model) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    r.clearClip(); // the header is outside every content area, so a clip still open would hide it

    r.fillRect({0.f, 0.f, (float)Renderer::W, kTopBarH}, Color(8, 13, 17, 236));
    r.fillRect({0.f, kTopBarH - 1.f, (float)Renderer::W, 1.f}, Color(255, 255, 255, 20));

    const float cy = kTopBarH * 0.5f;

    // 1. Left: "GantonLauncher" + "v0.4.0" + emerald status dot
    int brandW = r.text("GantonLauncher", kPadX, cy, 20, kWhite, true);
    std::string verStr = std::string("v") + GL_VERSION_STR;
    int verW = r.text(verStr, kPadX + brandW + 8.f, cy + 1.f, 14, kTextMuted, false);
    r.fillCircle(kPadX + brandW + 8.f + verW + 7.f, cy - 4.f, 3.5f, pal.accent);
    const float brandEnd = kPadX + brandW + 8.f + verW + 11.f;

    // 2. Right: Clock, Battery %, Wi-Fi, and Hardware Status Pill
    const sys::Status& st = ctx.status;
    float x = kRightX;
    char buf[64];

    if (ctx.settings.showClockBattery && st.clockKnown) {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", st.hour, st.minute);
        x -= r.text(buf, x, cy, 16, kWhite, true, HAlign::Right) + 18.f;
    }

    if (ctx.settings.showClockBattery && st.batteryKnown) {
        std::snprintf(buf, sizeof(buf), "%u%%", (unsigned)st.batteryPct);
        x -= r.text(buf, x, cy, 13, kTextMuted, false, HAlign::Right) + 7.f;

        SDL_FRect body{x - 25.f, cy - 6.5f, 22.f, 13.f};
        r.strokeRoundRect(body, 3.f, 1.4f, Color(220, 232, 240, 210));
        r.fillRect({x - 3.f, cy - 3.f, 2.5f, 6.f}, Color(220, 232, 240, 210));
        float fillW = (body.w - 4.f) * std::min(100u, st.batteryPct) / 100.f;
        Color fc = st.charging ? kEmerald : (st.batteryPct <= 15 ? kRed : kWhite);
        r.fillRoundRect({body.x + 2.f, body.y + 2.f, fillW, body.h - 4.f}, 1.5f, fc);
        x -= 25.f + 14.f;
    }

    // Wi-Fi icon
    SDL_FRect wr{x - 20.f, cy - 11.f, 20.f, 20.f};
    Color wOn = kWhite, wOff(255, 255, 255, 52);
    bool wc = st.wifiConnected;
    r.texture(ctx.icons.get(Icon::WifiDot),  wr, wc ? wOn : wOff);
    r.texture(ctx.icons.get(Icon::WifiArc1), wr, wc && st.wifiStrength >= 1 ? wOn : wOff);
    r.texture(ctx.icons.get(Icon::WifiArc2), wr, wc && st.wifiStrength >= 2 ? wOn : wOff);
    r.texture(ctx.icons.get(Icon::WifiArc3), wr, wc && st.wifiStrength >= 3 ? wOn : wOff);
    x -= 20.f + 14.f;

    // Hardware Status Pill (e.g. "Switch V2 • Stock", "Emulator • Clock N/A", or "Applet Mode")
    std::string hwText = !ctx.fullRam ? L("Applet Mode (Tahan R)", "Applet Mode (Hold R)") : st.hwPill;
    Color hwCol = !ctx.fullRam ? kRed : (st.isEmuOrNoClock ? kAmber : kTextMuted);
    Color hwBorder = !ctx.fullRam ? kRed.withAlpha(0.65f)
                                  : (st.isEmuOrNoClock ? kAmber.withAlpha(0.55f)
                                                       : Color(255, 255, 255, 34));
    const float kHwMaxW = 190.f;
    const float hwTw = std::min(kHwMaxW, (float)r.textWidth(hwText, 12, !ctx.fullRam || st.isEmuOrNoClock));
    float hwW = 14.f + 14.f + 7.f + hwTw + 14.f;
    SDL_FRect hwRc{x - hwW, cy - 14.f, hwW, 28.f};
    model.hwPillRect = hwRc;

    bool hwPressed = ctx.touch.active && rectContains(hwRc, ctx.touch.x, ctx.touch.y);
    r.fillRoundRect(hwRc, 14.f, hwPressed ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 56)
                                          : Color(20, 28, 33, 220));
    r.strokeRoundRect(hwRc, 14.f, 1.f, hwBorder);
    drawMiniJoyconGlyph(r, hwRc.x + 12.f, cy, hwCol);
    r.textFit(hwText, hwRc.x + 33.f, cy, 12, !ctx.fullRam ? kRed : (st.isEmuOrNoClock ? kAmber : kWhite), kHwMaxW,
              !ctx.fullRam || st.isEmuOrNoClock);

    // 3. Center: Home L/R tabs or breadcrumbs. Centred on the screen when there is room, otherwise
    //    moved (and, if need be, tightened) to stay clear of the brand and the status pill.
    const float kBarGap = 16.f;
    const float zoneL = brandEnd + kBarGap, zoneR = hwRc.x - kBarGap;
    model.breadcrumbBackRect = {0, 0, 0, 0};
    for (auto& trc : model.homeTabRects) trc = {0, 0, 0, 0};

    if (model.isHomeTabs) {
        const char* const kTabs[4] = {L("Beranda", "Home"), L("Pustaka", "Library"), "Custom", L("Utilitas", "Utilities")};
        const float kKeycapW = 36.f; // [L] or [R] with its gap
        struct Fit { int fs; float pad; };
        static constexpr Fit kFits[] = {{14, 18.f}, {14, 14.f}, {14, 10.f}, {13, 10.f}, {12, 8.f}, {11, 6.f}};
        int fs = 14;
        float widths[4] = {};
        float pillW = 0.f;
        for (const Fit& f : kFits) {
            fs = f.fs;
            pillW = 12.f;
            for (int i = 0; i < 4; ++i) {
                widths[i] = (float)r.textWidth(kTabs[i], fs, true) + f.pad * 2.f;
                pillW += widths[i];
            }
            if (pillW + kKeycapW * 2.f <= zoneR - zoneL) break;
        }
        const float pillH = 34.f;
        const float px = placeBetween(pillW + kKeycapW * 2.f, Renderer::W * 0.5f, zoneL, zoneR) + kKeycapW;
        SDL_FRect pill{px, cy - pillH * 0.5f, pillW, pillH};
        r.fillRoundRect(pill, pillH * 0.5f, Color(20, 28, 33, 215));
        r.strokeRoundRect(pill, pillH * 0.5f, 1.f, Color(255, 255, 255, 30));

        drawShoulderKeycap(r, "L", pill.x - 36.f, cy);
        drawShoulderKeycap(r, "R", pill.x + pill.w + 12.f, cy);

        float tx = pill.x + 6.f;
        for (int i = 0; i < 4; ++i) {
            SDL_FRect tabRc{tx, pill.y + 4.f, widths[i], pillH - 8.f};
            model.homeTabRects[i] = tabRc;
            bool active = (i == model.activeHomeTab);
            bool pressed = ctx.touch.active && rectContains(tabRc, ctx.touch.x, ctx.touch.y);
            drawTabPill(r, tabRc, pal, active, pressed);
            r.text(kTabs[i], tabRc.x + tabRc.w * 0.5f, cy, fs,
                   active ? pal.accentSoft : kTextMuted, active, HAlign::Center);
            tx += widths[i];
        }
    } else if (!model.breadcrumbs.empty()) {
        const int fs = 14;
        const float segGap = 10.f;
        const float kCrumbMaxW = 260.f; // long photo file names must not reach the side chrome
        const int chevW = r.textWidth(">", 13, false);
        std::vector<float> crumbW(model.breadcrumbs.size());
        float pillW = 32.f;
        for (size_t i = 0; i < crumbW.size(); ++i) {
            const bool last = (i + 1 == crumbW.size());
            crumbW[i] = std::min(kCrumbMaxW, (float)r.textWidth(model.breadcrumbs[i], fs, last));
            pillW += crumbW[i] + (last ? 0.f : segGap * 2.f + chevW);
        }
        if (pillW > zoneR - zoneL) { // shorten the longest entry
            float& longest = *std::max_element(crumbW.begin(), crumbW.end());
            const float cutW = std::min(pillW - (zoneR - zoneL), std::max(0.f, longest - 48.f));
            longest -= cutW;
            pillW -= cutW;
        }
        const float pillH = 32.f;
        SDL_FRect pill{placeBetween(pillW, Renderer::W * 0.5f, zoneL, zoneR), cy - pillH * 0.5f, pillW, pillH};
        r.fillRoundRect(pill, pillH * 0.5f, Color(20, 28, 33, 222));
        r.strokeRoundRect(pill, pillH * 0.5f, 1.f, Color(255, 255, 255, 34));

        float tx = pill.x + 16.f;
        for (size_t i = 0; i < model.breadcrumbs.size(); ++i) {
            bool last = (i + 1 == model.breadcrumbs.size());
            int sw = r.textFit(model.breadcrumbs[i], tx, cy, fs, last ? kWhite : kTextMuted,
                               crumbW[i], last);
            if (i == 0 && model.breadcrumbs.size() > 1) {
                model.breadcrumbBackRect = {pill.x, pill.y, (tx - pill.x) + sw + segGap, pillH};
            }
            tx += sw;
            if (!last) {
                tx += segGap;
                tx += r.text(">", tx, cy, 13, kTextDim, false);
                tx += segGap;
            }
        }
    }
}

// ---------------------------------------------------------------- FooterBar

void drawFooterBar(Renderer& r, const DashCtx& ctx, std::vector<FooterItem>& items,
                   FooterVariant variant) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    r.clearClip(); // see drawTopBar()

    r.fillRect({0.f, kFooterY, (float)Renderer::W, kFooterH}, Color(8, 12, 16, 244));
    r.fillRect({0.f, kFooterY, (float)Renderer::W, 1.f}, Color(255, 255, 255, 22));

    float cx = kPadX;
    for (FooterItem& it : items) {
        int lw = r.textWidth(it.label, 14, false);
        const float badgeW = (it.btn != Btn::None ? 29.f : 0.f) + (it.btn2 != Btn::None ? 25.f : 0.f);
        float totalW = badgeW + lw + 12.f;
        it.rect = {cx - 6.f, kFooterCY - 18.f, totalW, 36.f};

        bool pressed = ctx.touch.active && rectContains(it.rect, ctx.touch.x, ctx.touch.y);
        if (pressed) {
            r.fillRoundRect(it.rect, 18.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 55));
        }

        float tx = cx;
        if (it.btn != Btn::None) {
            drawColorButtonBadge(r, it.btn, tx, kFooterCY);
            if (it.btn2 != Btn::None) drawColorButtonBadge(r, it.btn2, tx + 25.f, kFooterCY);
        }
        tx += badgeW;
        r.text(it.label, tx, kFooterCY, 14, kWhite, false);
        cx += badgeW + lw + 28.f;
    }

    char rightBuf[96];
    switch (variant) {
        case FooterVariant::SettingsGpl:
            std::snprintf(rightBuf, sizeof(rightBuf),
                          "GPL-3.0  \xE2\x80\xA2  v%s  \xE2\x80\xA2  Ganton Project",
                          GL_VERSION_STR);
            break;
        case FooterVariant::DeviceFps:
            std::snprintf(rightBuf, sizeof(rightBuf),
                          "UI: %.0f FPS  \xE2\x80\xA2  v%s  \xE2\x80\xA2  Ganton Project",
                          std::max(1.f, ctx.uiFps), GL_VERSION_STR);
            break;
        case FooterVariant::Default:
        default:
            std::snprintf(rightBuf, sizeof(rightBuf), "v%s  \xE2\x80\xA2  Ganton Project",
                          GL_VERSION_STR);
            break;
    }
    // The hints matter more than the version line, so it gives way in a crowded footer.
    if (kRightX - r.textWidth(rightBuf, 13, false) >= cx) {
        r.text(rightBuf, kRightX, kFooterCY, 13, kTextDim, false, HAlign::Right);
    }
}

int hitFooterBar(const std::vector<FooterItem>& items, float x, float y) {
    for (const FooterItem& it : items) {
        if (rectContains(it.rect, x, y)) return it.actionId;
    }
    return 0;
}

// ---------------------------------------------------------------- Hero banner

void drawHeroBanner(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, float focalY) {
    const float mix = std::max(0.f, std::min(1.f, ctx.heroMix));
    if (ctx.heroPrev && mix < 1.f) {
        // Hold the old banner while the new one covers it, then let go: no dip to black.
        const float prevA = std::min(1.f, 2.f * (1.f - mix));
        r.textureCover(ctx.heroPrev, rc, Color(255, 255, 255, (uint8_t)(255.f * prevA)), focalY);
        r.textureCover(ctx.hero, rc, Color(255, 255, 255, (uint8_t)(255.f * mix)), focalY);
    } else {
        r.textureCover(ctx.hero, rc, Color(255, 255, 255, 255), focalY);
    }
}

// ---------------------------------------------------------------- Cards & Focus

void drawFocusRing(Renderer& r, const SDL_FRect& rc, float radius, float alpha, ThemeId theme) {
    if (alpha <= 0.01f) return;
    const ThemePalette& pal = themePalette(theme);
    // Soft halo in adjacent 2px bands (quadratic falloff), then a gap-free accent border.
    constexpr int kBands = 4;
    for (int i = kBands; i >= 1; --i) {
        const float d = 3.f + i * 2.f;
        const float k = 1.f - (float)(i - 1) / kBands;
        r.strokeRoundRect(inflateRect(rc, d), radius + d, 2.f,
                          Color(pal.glow.r, pal.glow.g, pal.glow.b, (uint8_t)(64.f * k * k * alpha)));
    }
    r.strokeRoundRect(inflateRect(rc, 3.f), radius + 3.f, 3.f, pal.accent.withAlpha(alpha));
}

void drawGlassCard(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, float radius,
                   bool focused, float focusAlpha) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    Color fill = ctx.settings.glassEffects
                     ? pal.cardBg
                     : Color(pal.modalBg.r, pal.modalBg.g, pal.modalBg.b, 245);
    r.fillRoundRect(rc, radius, fill);
    if (focused && focusAlpha > 0.01f) {
        drawFocusRing(r, rc, radius, focusAlpha, ctx.settings.theme);
    } else {
        r.strokeRoundRect(rc, radius, 1.f, pal.cardBorder);
    }
}

// ---------------------------------------------------------------- Badges / Pills

BadgeTone statusTone(GameStatus s) {
    switch (s) {
        case GameStatus::Ready:         return BadgeTone::Emerald;
        case GameStatus::AssetsMissing: return BadgeTone::Amber;
        case GameStatus::NroMissing:    return BadgeTone::Red;
        case GameStatus::ComingSoon:    return BadgeTone::Amber;
    }
    return BadgeTone::Neutral;
}

float measureBadgePill(Renderer& r, const std::string& text, int fontSize, bool withDot,
                       bool withIcon) {
    float w = (float)r.textWidth(text, fontSize, true) + 22.f;
    if (withDot) w += 13.f;
    if (withIcon) w += 17.f;
    return w;
}

SDL_FRect drawBadgePill(Renderer& r, float x, float yCenter, const std::string& text,
                        BadgeTone tone, ThemeId theme, int fontSize, bool withDot,
                        const IconSet* icons, Icon icon, HAlign align) {
    const ThemePalette& pal = themePalette(theme);
    const bool hasIcon = (icons != nullptr);
    const float h = (float)fontSize + 13.f;
    const float w = measureBadgePill(r, text, fontSize, withDot, hasIcon);

    float px = x;
    if (align == HAlign::Center) px = x - w * 0.5f;
    else if (align == HAlign::Right) px = x - w;

    SDL_FRect rc{px, yCenter - h * 0.5f, w, h};

    Color bg(255, 255, 255, 20), bd(255, 255, 255, 45), fg = kWhite;
    switch (tone) {
        case BadgeTone::Emerald:
            bg = Color(pal.accent.r, pal.accent.g, pal.accent.b, 36);
            bd = pal.accent.withAlpha(0.58f);
            fg = pal.accentSoft;
            break;
        case BadgeTone::SolidEmerald:
            bg = pal.accent;
            bd = pal.accent;
            fg = pal.onAccent;
            break;
        case BadgeTone::Amber:
            bg = Color(98, 66, 18, 205);
            bd = kAmber.withAlpha(0.65f);
            fg = Color(253, 210, 118, 255);
            break;
        case BadgeTone::Red:
            bg = Color(96, 22, 28, 210);
            bd = kRed.withAlpha(0.68f);
            fg = Color(254, 178, 178, 255);
            break;
        case BadgeTone::Blue:
            bg = Color(20, 56, 92, 205);
            bd = kBlue.withAlpha(0.62f);
            fg = Color(168, 220, 255, 255);
            break;
        case BadgeTone::Neutral:
            bg = Color(26, 35, 42, 210);
            bd = Color(255, 255, 255, 38);
            fg = kTextMuted;
            break;
    }

    r.fillRoundRect(rc, h * 0.5f, bg);
    if (tone != BadgeTone::SolidEmerald) {
        r.strokeRoundRect(rc, h * 0.5f, 1.f, bd);
    }

    float tx = rc.x + 11.f;
    if (withDot) {
        r.fillCircle(tx + 3.5f, yCenter, 3.5f, fg);
        tx += 13.f;
    }
    if (hasIcon) {
        r.texture(icons->get(icon), {tx, yCenter - 6.5f, 13.f, 13.f}, fg);
        tx += 17.f;
    }
    r.text(text, tx, yCenter, fontSize, fg, true);
    return rc;
}

// ---------------------------------------------------------------- Buttons & Controls

void drawPrimaryButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                       const std::string& label, bool focused, Icon leadingIcon, Btn leadingBtn,
                       float radius) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    bool pressed = ctx.touch.active && rectContains(rc, ctx.touch.x, ctx.touch.y);
    if (focused) {
        drawFocusRing(r, rc, radius, 1.f, ctx.settings.theme);
    }
    Color fill = pressed ? pal.accentSoft : pal.accent;
    r.fillRoundRect(rc, radius, fill);

    const float leadW = (leadingIcon != Icon::Count ? 24.f : 0.f) +
                        (leadingBtn != Btn::None ? 24.f : 0.f);
    const int fs = fitFontSize(r, label, 16, rc.w - 20.f - leadW);
    const float contentW = (float)r.textWidth(label, fs, true) + leadW;

    float tx = rc.x + (rc.w - contentW) * 0.5f;
    float cy = rc.y + rc.h * 0.5f;
    if (leadingBtn != Btn::None) {
        r.strokeRoundRect({tx, cy - 9.f, 18.f, 18.f}, 9.f, 1.5f, pal.onAccent);
        const char* bch = (leadingBtn == Btn::X) ? "X" : (leadingBtn == Btn::Y ? "Y" : "A");
        r.text(bch, tx + 9.f, cy, 11, pal.onAccent, true, HAlign::Center);
        tx += 24.f;
    }
    if (leadingIcon != Icon::Count) {
        r.texture(ctx.icons.get(leadingIcon), {tx, cy - 9.f, 18.f, 18.f}, pal.onAccent);
        tx += 24.f;
    }
    r.text(label, tx, cy, fs, pal.onAccent, true);
}

void drawSecondaryButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                         const std::string& label, bool focused, Icon leadingIcon, Btn leadingBtn,
                         float radius) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    bool pressed = ctx.touch.active && rectContains(rc, ctx.touch.x, ctx.touch.y);
    Color fill = pressed ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 55)
                         : Color(24, 34, 40, 224);
    r.fillRoundRect(rc, radius, fill);
    if (focused) {
        r.fillRoundRect(rc, radius, Color(pal.accent.r, pal.accent.g, pal.accent.b, 58));
        drawFocusRing(r, rc, radius, 1.f, ctx.settings.theme);
    } else {
        r.strokeRoundRect(rc, radius, 1.f, Color(255, 255, 255, 42));
    }

    const float leadW = (leadingIcon != Icon::Count ? 22.f : 0.f) +
                        (leadingBtn != Btn::None ? 22.f : 0.f);
    const int fs = fitFontSize(r, label, rc.h < 32.f ? 13 : 15, rc.w - 16.f - leadW);
    const float contentW = (float)r.textWidth(label, fs, true) + leadW;

    float tx = rc.x + (rc.w - contentW) * 0.5f;
    float cy = rc.y + rc.h * 0.5f;
    if (leadingBtn != Btn::None) {
        r.strokeRoundRect({tx, cy - 8.5f, 17.f, 17.f}, 8.5f, 1.3f, kTextMuted);
        const char* bch = (leadingBtn == Btn::X) ? "X" : (leadingBtn == Btn::Y ? "Y" : "A");
        r.text(bch, tx + 8.5f, cy, 10, kTextMuted, true, HAlign::Center);
        tx += 22.f;
    }
    if (leadingIcon != Icon::Count) {
        r.texture(ctx.icons.get(leadingIcon), {tx, cy - 8.f, 16.f, 16.f}, kWhite);
        tx += 22.f;
    }
    r.text(label, tx, cy, fs, kWhite, true);
}

void drawIconButton(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc, Icon icon,
                    bool focused, float radius) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    bool pressed = ctx.touch.active && rectContains(rc, ctx.touch.x, ctx.touch.y);
    r.fillRoundRect(rc, radius,
                    pressed ? Color(pal.accent.r, pal.accent.g, pal.accent.b, 65)
                            : Color(24, 34, 40, 224));
    if (focused) {
        drawFocusRing(r, rc, radius, 1.f, ctx.settings.theme);
    } else {
        r.strokeRoundRect(rc, radius, 1.f, Color(255, 255, 255, 42));
    }
    float isz = std::min(rc.w, rc.h) * 0.48f;
    r.texture(ctx.icons.get(icon),
              {rc.x + (rc.w - isz) * 0.5f, rc.y + (rc.h - isz) * 0.5f, isz, isz},
              focused ? pal.accentSoft : kTextMuted);
}

SDL_FRect drawToggleSwitch(Renderer& r, const DashCtx& ctx, float rightX, float yCenter, bool on) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const float w = 46.f, h = 26.f;
    SDL_FRect rc{rightX - w, yCenter - h * 0.5f, w, h};
    r.fillRoundRect(rc, h * 0.5f, on ? pal.accent : Color(56, 68, 78, 235));
    if (!on) r.strokeRoundRect(rc, h * 0.5f, 1.f, Color(255, 255, 255, 36));
    float knobX = on ? (rc.x + rc.w - 13.f) : (rc.x + 13.f);
    r.fillCircle(knobX, yCenter, 10.f, kWhite);
    return rc;
}

// ---------------------------------------------------------------- Sub-Tab Bar & Warning Banner

void drawSubTabBar(Renderer& r, const DashCtx& ctx, float centerX, float yCenter,
                   const std::vector<const char*>& tabs, int activeIdx,
                   std::vector<SDL_FRect>& outRects) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    outRects.assign(tabs.size(), SDL_FRect{0, 0, 0, 0});
    if (tabs.empty()) return;

    const float pad = 18.f;
    std::vector<float> widths(tabs.size(), 0.f);
    float pillW = 12.f;
    for (size_t i = 0; i < tabs.size(); ++i) {
        widths[i] = (float)r.textWidth(tabs[i], 14, true) + pad * 2.f;
        pillW += widths[i];
    }

    const float pillH = 34.f;
    SDL_FRect pill{centerX - pillW * 0.5f, yCenter - pillH * 0.5f, pillW, pillH};
    r.fillRoundRect(pill, pillH * 0.5f, Color(18, 26, 31, 224));
    r.strokeRoundRect(pill, pillH * 0.5f, 1.f, Color(255, 255, 255, 30));

    drawShoulderKeycap(r, "L", pill.x - 36.f, yCenter);
    drawShoulderKeycap(r, "R", pill.x + pill.w + 12.f, yCenter);

    float tx = pill.x + 6.f;
    for (size_t i = 0; i < tabs.size(); ++i) {
        SDL_FRect trc{tx, pill.y + 4.f, widths[i], pillH - 8.f};
        outRects[i] = trc;
        bool active = ((int)i == activeIdx);
        drawTabPill(r, trc, pal, active,
                    ctx.touch.active && rectContains(trc, ctx.touch.x, ctx.touch.y));
        r.text(tabs[i], trc.x + trc.w * 0.5f, yCenter, 14,
               active ? pal.accentSoft : kTextMuted, active, HAlign::Center);
        tx += widths[i];
    }
}

void drawWarningBanner(Renderer& r, const DashCtx& ctx, const SDL_FRect& rc,
                       const std::string& text, const char* btn1Label, bool btn1Focused,
                       SDL_FRect& outBtn1Rect, const char* btn2Label, bool btn2Focused,
                       SDL_FRect& outBtn2Rect) {
    r.fillRoundRect(rc, 10.f, Color(56, 38, 12, 204));
    r.strokeRoundRect(rc, 10.f, 1.f, Color(245, 178, 48, 120));

    const float cy = rc.y + rc.h * 0.5f;
    r.texture(ctx.icons.get(Icon::Warn), {rc.x + 14.f, cy - 9.f, 18.f, 18.f}, kAmber);

    float rightLim = rc.x + rc.w - 12.f;
    outBtn2Rect = {0, 0, 0, 0};
    outBtn1Rect = {0, 0, 0, 0};

    if (btn2Label && btn2Label[0]) {
        float w2 = (float)r.textWidth(btn2Label, 13, true) + 24.f;
        outBtn2Rect = {rightLim - w2, cy - 14.f, w2, 28.f};
        drawSecondaryButton(r, ctx, outBtn2Rect, btn2Label, btn2Focused, Icon::Count, Btn::None, 7.f);
        rightLim = outBtn2Rect.x - 8.f;
    }
    if (btn1Label && btn1Label[0]) {
        float w1 = (float)r.textWidth(btn1Label, 13, true) + 26.f;
        outBtn1Rect = {rightLim - w1, cy - 14.f, w1, 28.f};
        drawSecondaryButton(r, ctx, outBtn1Rect, btn1Label, btn1Focused, Icon::Count, Btn::None, 7.f);
        rightLim = outBtn1Rect.x - 14.f;
    }

    r.textFit(text, rc.x + 40.f, cy, 14, Color(253, 214, 132, 255), rightLim - (rc.x + 40.f), true);
}

// ---------------------------------------------------------------- SettingsSidebar

void drawSettingsSidebar(Renderer& r, const DashCtx& ctx, const char* headerTitle,
                         Icon headerIcon, std::vector<SidebarEntry>& entries, int activeIdx,
                         bool sidebarFocused) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const float sideW = 312.f;

    // Clean vertical divider line
    r.fillRect({0.f, kTopBarH, sideW, kFooterY - kTopBarH}, Color(10, 16, 20, 145));
    r.fillRect({sideW, kTopBarH, 1.f, kFooterY - kTopBarH}, Color(255, 255, 255, 20));

    // Header row ("PENGATURAN" + small square icon badge)
    const float headY = kTopBarH + 42.f;
    r.text(headerTitle, 28.f, headY, 13, kTextMuted, true);
    SDL_FRect gearBox{sideW - 56.f, headY - 16.f, 32.f, 32.f};
    r.fillRoundRect(gearBox, 8.f, Color(255, 255, 255, 16));
    r.strokeRoundRect(gearBox, 8.f, 1.f, Color(255, 255, 255, 32));
    r.texture(ctx.icons.get(headerIcon), {gearBox.x + 7.f, gearBox.y + 7.f, 18.f, 18.f}, kTextMuted);

    // Menu items: inactive items are 100% clean/borderless; ONLY active item gets emerald glass pill + border!
    float y = kTopBarH + 76.f;
    const float rowH = 46.f;
    const float rowGap = 6.f;

    for (size_t i = 0; i < entries.size(); ++i) {
        SidebarEntry& e = entries[i];
        SDL_FRect rc{18.f, y, sideW - 36.f, rowH};
        e.rect = rc;
        bool active = ((int)i == activeIdx);
        bool pressed = ctx.touch.active && rectContains(rc, ctx.touch.x, ctx.touch.y);

        if (active) {
            r.fillRoundRect(rc, 11.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 38));
            r.strokeRoundRect(rc, 11.f, sidebarFocused ? 1.8f : 1.2f,
                              pal.accent.withAlpha(sidebarFocused ? 0.95f : 0.60f));
        } else if (pressed) {
            r.fillRoundRect(rc, 11.f, Color(255, 255, 255, 18));
        }

        float cy = rc.y + rowH * 0.5f;
        Color fg = active ? pal.accentSoft : kTextMuted;
        r.texture(ctx.icons.get(e.icon), {rc.x + 14.f, cy - 10.f, 20.f, 20.f}, fg);

        float maxLabelW = rc.w - 54.f - (e.badgeCount > 0 ? 32.f : 0.f);
        r.textFit(e.label, rc.x + 44.f, cy, 15, active ? pal.accentSoft : kWhite.withAlpha(0.86f),
                  maxLabelW, active);

        if (e.badgeCount > 0) {
            char bbuf[16];
            std::snprintf(bbuf, sizeof(bbuf), "%d", e.badgeCount);
            float cx = rc.x + rc.w - 22.f;
            r.fillCircle(cx, cy, 10.5f, kEmerald);
            r.text(bbuf, cx, cy, 12, Color(6, 24, 12, 255), true, HAlign::Center);
        }

        y += rowH + rowGap;
    }
}

// ---------------------------------------------------------------- Top Safe-Zone Toast

void drawSafeToast(Renderer& r, const std::string& msg, Color accent, float alpha) {
    if (alpha <= 0.01f || msg.empty()) return;
    const int fs = 14;
    float tw = (float)r.textWidth(msg, fs, true);
    float w = std::min(tw + 52.f, 700.f);
    float h = 36.f;
    SDL_FRect rc{(Renderer::W - w) * 0.5f, kToastSafeY - h * 0.5f, w, h};
    r.fillRoundRect(rc, h * 0.5f, Color(10, 18, 20, (uint8_t)(244 * alpha)));
    r.strokeRoundRect(rc, h * 0.5f, 1.5f, accent.withAlpha(0.88f * alpha));
    r.fillCircle(rc.x + 19.f, kToastSafeY, 4.5f, accent.withAlpha(alpha));
    r.textFit(msg, rc.x + 33.f, kToastSafeY, fs, kWhite.withAlpha(alpha), w - 46.f, true);
}

void ToastManager::show(const std::string& msg, ToastKind kind, float duration) {
    msg_ = msg;
    kind_ = kind;
    timer_ = duration;
    dur_ = duration > 0.1f ? duration : 0.1f;
}

void ToastManager::update(float dt) {
    if (timer_ > 0.f) {
        timer_ -= dt;
        if (timer_ < 0.f) timer_ = 0.f;
    }
}

void ToastManager::draw(Renderer& r, ThemeId theme) const {
    if (timer_ <= 0.f || msg_.empty()) return;
    float fadeIn = std::min(1.f, (dur_ - timer_) / 0.12f);
    float fadeOut = std::min(1.f, timer_ / 0.28f);
    float a = std::max(0.f, std::min(fadeIn, fadeOut));

    Color acc = themePalette(theme).accent;
    switch (kind_) {
        case ToastKind::Success: acc = kEmerald; break;
        case ToastKind::Warning: acc = kAmber;   break;
        case ToastKind::Error:   acc = kRed;     break;
        case ToastKind::Info:    break;
    }
    drawSafeToast(r, msg_, acc, a);
}

} // namespace ui
