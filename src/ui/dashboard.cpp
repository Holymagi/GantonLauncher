// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dashboard.hpp"

#include "ui/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::S;
using i18n::tr;

namespace {

constexpr float kLeft    = 45.f;
constexpr float kRight   = 1235.f;
constexpr float kBase    = 156.f;
constexpr float kGap     = 18.f;
constexpr float kCenterY = 382.f;
constexpr float kRadius  = 15.f;
constexpr float kTopH    = 88.f;
constexpr float kBottomY = 648.f;

const Color kWhite(255, 255, 255, 255);
const Color kGreen(74, 222, 128, 255);
const Color kAmber(251, 191, 36, 255);
const Color kRed(248, 113, 113, 255);
const Color kGrey(160, 170, 190, 255);

float approach(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * (1.f - std::exp(-rate * dt));
}

float lerpf(float a, float b, float t) { return a + (b - a) * t; }

SDL_FRect inflate(const SDL_FRect& r, float d) { return {r.x - d, r.y - d, r.w + 2 * d, r.h + 2 * d}; }

std::string versionLabel(const GameDef& d, const GameState& s) {
    std::string out = d.title;
    if (!s.version.empty()) {
        out += ' ';
        if (s.version[0] != 'v' && s.version[0] != 'V') out += 'v';
        out += s.version;
        if (!d.channel.empty()) out += " " + d.channel;
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------- shared helpers

Color statusColor(GameStatus s) {
    switch (s) {
        case GameStatus::Ready:         return kGreen;
        case GameStatus::AssetsMissing: return kAmber;
        case GameStatus::NroMissing:    return kRed;
        case GameStatus::ComingSoon:    return kGrey;
    }
    return kGrey;
}

const char* statusLabel(GameStatus s) {
    switch (s) {
        case GameStatus::Ready:         return tr(S::GameReady);
        case GameStatus::AssetsMissing: return tr(S::AssetsMissing);
        case GameStatus::NroMissing:    return tr(S::NroMissing);
        case GameStatus::ComingSoon:    return tr(S::ComingSoon);
    }
    return "";
}

void drawPrompts(Renderer& r, std::vector<Prompt>& prompts, float x, float yCenter, bool rightAlign) {
    const float h = 38.f, pad = 14.f, gap = 12.f, inner = 8.f;
    const int glyph = r.hasButtonGlyphs() ? 26 : 22;
    const int fs = 17;

    auto widthOf = [&](const Prompt& p) {
        float w = pad * 2 + r.textWidth(p.label, fs, true);
        if (p.btn != Btn::None) w += r.buttonWidth(p.btn, glyph) + inner;
        return w;
    };

    float cx = x;
    for (size_t i = 0; i < prompts.size(); ++i) {
        Prompt& p = prompts[rightAlign ? prompts.size() - 1 - i : i];
        float w = widthOf(p);
        float px = rightAlign ? cx - w : cx;
        p.rect = {px, yCenter - h * 0.5f, w, h};
        r.fillRoundRect(p.rect, h * 0.5f, Color(255, 255, 255, 22));
        r.strokeRoundRect(p.rect, h * 0.5f, 1.f, Color(255, 255, 255, 50));
        float tx = px + pad;
        if (p.btn != Btn::None) tx += r.button(p.btn, tx, yCenter, glyph, Color(225, 232, 245, 255)) + inner;
        r.text(p.label, tx, yCenter, fs, kWhite, true);
        cx = rightAlign ? px - gap : px + w + gap;
    }
}

Action hitPrompts(const std::vector<Prompt>& prompts, float x, float y) {
    for (const Prompt& p : prompts) {
        if (x >= p.rect.x && x < p.rect.x + p.rect.w && y >= p.rect.y && y < p.rect.y + p.rect.h)
            return p.action;
    }
    return Action::None;
}

// ---------------------------------------------------------------- Dashboard

void Dashboard::build(const GameRegistry& games) {
    tiles_.clear();
    for (size_t i = 0; i < games.count(); ++i) {
        Tile t;
        t.kind = TileKind::Game;
        t.game = (int)i;
        tiles_.push_back(t);
    }
    for (TileKind k : {TileKind::Update, TileKind::ModMode, TileKind::Settings, TileKind::DataLog,
                       TileKind::Achievement}) {
        Tile t;
        t.kind = k;
        tiles_.push_back(t);
    }
    focus_ = 0;
    lastGame_ = 0;
    tiles_[0].anim = 1.f;
}

int Dashboard::firstActionTile() const {
    for (int i = 0; i < (int)tiles_.size(); ++i)
        if (tiles_[i].kind != TileKind::Game) return i;
    return 0;
}

void Dashboard::setFocus(int i) {
    if (tiles_.empty()) return;
    focus_ = std::max(0, std::min(i, (int)tiles_.size() - 1));
    if (tiles_[focus_].kind == TileKind::Game) lastGame_ = tiles_[focus_].game;
}

void Dashboard::move(int delta) { setFocus(focus_ + delta); }

float Dashboard::tileScale(const Tile& t, float anim) const {
    return 1.f + (t.kind == TileKind::Game ? 0.32f : 0.10f) * anim;
}

void Dashboard::update(float dt) {
    for (int i = 0; i < (int)tiles_.size(); ++i)
        tiles_[i].anim = approach(tiles_[i].anim, i == focus_ ? 1.f : 0.f, 14.f, dt);

    // Scroll target computed from the *final* layout so the focused tile is fully visible.
    float x = 0.f, left = 0.f, right = 0.f, total = 0.f;
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        float w = kBase * tileScale(tiles_[i], i == focus_ ? 1.f : 0.f);
        if (i == focus_) {
            left = x;
            right = x + w;
        }
        x += w + kGap;
    }
    total = x - kGap;
    const float view = kRight - kLeft;
    if (right - scrollTarget_ > view) scrollTarget_ = right - view;
    if (left - scrollTarget_ < 0.f) scrollTarget_ = left;
    scrollTarget_ = std::max(0.f, std::min(scrollTarget_, std::max(0.f, total - view)));
    scroll_ = approach(scroll_, scrollTarget_, 12.f, dt);

    // Lay out current (animated) rects.
    x = kLeft - scroll_;
    for (Tile& t : tiles_) {
        float s = tileScale(t, t.anim);
        float w = kBase * s;
        t.rect = {x, kCenterY - w * 0.5f, w, w};
        x += w + kGap;
    }
}

int Dashboard::hitTile(float x, float y) const {
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        const SDL_FRect& r = tiles_[i].rect;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

Action Dashboard::hitPrompt(float x, float y) const {
    Action a = hitPrompts(prompts_, x, y);
    return a != Action::None ? a : hitPrompts(promptsRight_, x, y);
}

void Dashboard::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time);
    drawTopBar(r, ctx);
    drawStatusPill(r, ctx);

    // Unfocused first, focused last (glow on top).
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < (int)tiles_.size(); ++i) {
            if ((pass == 0) == (i == focus_)) continue;
            const Tile& t = tiles_[i];
            if (t.rect.x > Renderer::W + 20 || t.rect.x + t.rect.w < -20) continue;
            if (t.kind == TileKind::Game) drawGameCard(r, ctx, t);
            else drawActionTile(r, ctx, t);
        }
    }

    drawHint(r, ctx);
    drawBottomBar(r, ctx);
}

void Dashboard::drawTopBar(Renderer& r, const DashCtx& ctx) {
    r.vGradient({0, 0, (float)Renderer::W, kTopH}, Color(3, 10, 30, 190), Color(3, 10, 30, 70));
    r.fillRect({0, kTopH, (float)Renderer::W, 1}, Color(255, 255, 255, 30));

    const float cy = kTopH * 0.5f;
    int tw = r.text("GANTON LAUNCHER", kLeft, cy, 28, kWhite, true);

    // Full RAM / Applet pill
    std::string pill = ctx.fullRam ? std::string("[") + tr(S::FullRam) + "]" : tr(S::AppletMode);
    Color pc = ctx.fullRam ? kGreen : kRed;
    int pw = r.textWidth(pill, 15, true);
    SDL_FRect pr{kLeft + tw + 16.f, cy - 15.f, pw + 22.f, 30.f};
    r.fillRoundRect(pr, 6.f, Color(pc.r, pc.g, pc.b, 45));
    r.strokeRoundRect(pr, 6.f, 1.f, Color(pc.r, pc.g, pc.b, 120));
    r.text(pill, pr.x + 11.f, cy, 15, pc, true);

    // Right side, laid out right-to-left: clock, battery, SD free, Wi-Fi
    const sys::Status& st = ctx.status;
    float x = kRight;
    char buf[64];

    if (st.clockKnown) {
        snprintf(buf, sizeof(buf), "%02d:%02d", st.hour, st.minute);
        x -= r.text(buf, x, cy, 24, kWhite, false, HAlign::Right) + 34.f;
    }

    if (st.batteryKnown) {
        snprintf(buf, sizeof(buf), "%u%%", (unsigned)st.batteryPct);
        x -= r.text(buf, x, cy, 22, kWhite, false, HAlign::Right) + 10.f;
        SDL_FRect body{x - 34.f, cy - 9.f, 30.f, 18.f};
        r.strokeRoundRect(body, 4.f, 2.f, Color(255, 255, 255, 230));
        r.fillRect({x - 4.f, cy - 4.f, 3.f, 8.f}, Color(255, 255, 255, 230));
        float fillW = (body.w - 6.f) * std::min(100u, st.batteryPct) / 100.f;
        Color fc = st.charging ? kGreen : (st.batteryPct <= 15 ? kRed : kWhite);
        r.fillRoundRect({body.x + 3.f, body.y + 3.f, fillW, body.h - 6.f}, 1.5f, fc);
        x -= 34.f + 30.f;
    }

    if (st.sdFreeGB >= 0.0) {
        snprintf(buf, sizeof(buf), "%.1f GB %s", st.sdFreeGB, tr(S::Free));
        x -= r.text(buf, x, cy, 22, kWhite, false, HAlign::Right) + 14.f;
    }

    // Wi-Fi: arcs lit according to strength.
    SDL_FRect wr{x - 30.f, cy - 17.f, 30.f, 30.f};
    Color on(255, 255, 255, 235), off(255, 255, 255, 60);
    bool c = st.wifiConnected;
    r.texture(ctx.icons.get(Icon::WifiDot), wr, c ? on : off);
    r.texture(ctx.icons.get(Icon::WifiArc1), wr, c && st.wifiStrength >= 1 ? on : off);
    r.texture(ctx.icons.get(Icon::WifiArc2), wr, c && st.wifiStrength >= 2 ? on : off);
    r.texture(ctx.icons.get(Icon::WifiArc3), wr, c && st.wifiStrength >= 3 ? on : off);
}

void Dashboard::drawStatusPill(Renderer& r, const DashCtx& ctx) {
    if (ctx.games.count() == 0) return;
    int g = lastGame_;
    const GameDef& d = ctx.games.def(g);
    const GameState& s = ctx.games.state(g);

    Color sc = statusColor(s.status);
    std::string label = statusLabel(s.status);
    std::string rest = std::string(" \xE2\x80\xA2 ") + versionLabel(d, s);
    if (ctx.games.hasModMode(g) && ctx.settings.carlnxModded) rest += " \xE2\x80\xA2 ASI";

    const int fs = 18;
    const float cy = 250.f, h = 38.f;
    float w1 = (float)r.textWidth(label, fs, true);
    float w2 = (float)r.textWidth(rest, fs, false);
    SDL_FRect pr{kLeft, cy - h * 0.5f, 18.f + 10.f + 10.f + w1 + w2 + 18.f, h};
    r.fillRoundRect(pr, h * 0.5f, Color(10, 26, 66, 170));
    r.strokeRoundRect(pr, h * 0.5f, 1.f, Color(255, 255, 255, 50));
    r.fillCircle(pr.x + 23.f, cy, 5.f, sc);
    float tx = pr.x + 38.f;
    tx += r.text(label, tx, cy, fs, sc, true);
    r.text(rest, tx, cy, fs, Color(235, 240, 250, 255), false);
}

void Dashboard::drawFocusGlow(Renderer& r, const SDL_FRect& rc, float radius, float a) {
    if (a <= 0.01f) return;
    for (int i = 4; i >= 1; --i) {
        float d = 4.f + i * 3.f;
        r.strokeRoundRect(inflate(rc, d), radius + d, 3.f, Color(170, 210, 255, (uint8_t)(34.f * a / i)));
    }
    r.strokeRoundRect(inflate(rc, 5.f), radius + 5.f, 4.f, Color(255, 255, 255, (uint8_t)(235.f * a)));
}

void Dashboard::drawGameCard(Renderer& r, const DashCtx& ctx, const Tile& t) {
    const GameDef& d = ctx.games.def(t.game);
    const GameState& s = ctx.games.state(t.game);
    const SDL_FRect& rc = t.rect;
    float scale = rc.w / kBase;
    float rad = kRadius * scale;

    drawFocusGlow(r, rc, rad, t.anim);

    if (ctx.covers && ctx.covers[t.game]) r.texture(ctx.covers[t.game], rc);
    else r.fillRoundRect(rc, rad, Color(30, 40, 70, 255));

    if (s.status == GameStatus::NroMissing || s.status == GameStatus::ComingSoon)
        r.fillRoundRect(rc, rad, Color(0, 0, 0, 80));

    // Title + subtitle
    int fs = 20 + (int)std::lround(8.f * t.anim);
    float cx = rc.x + rc.w * 0.5f;
    float titleY = rc.y + rc.h - lerpf(26.f, 52.f, t.anim);
    r.textFit(d.title, cx, titleY, fs, kWhite, rc.w - 14.f, true, HAlign::Center);
    if (t.anim > 0.05f)
        r.textFit(d.subtitle, cx, rc.y + rc.h - 24.f, 15, Color(215, 222, 235, 255).withAlpha(t.anim),
                  rc.w - 14.f, false, HAlign::Center);

    // Small mode badge for mod-capable games when ASI is selected.
    float leftBadgeEnd = rc.x + 10.f;
    if (ctx.games.hasModMode(t.game) && ctx.settings.carlnxModded) {
        int bw = r.textWidth("ASI", 13, true);
        SDL_FRect br{rc.x + 10.f, rc.y + 10.f, bw + 14.f, 22.f};
        r.fillRoundRect(br, 11.f, Color(251, 191, 36, 220));
        r.text("ASI", br.x + 7.f, br.y + 11.f, 13, Color(30, 20, 0, 255), true);
        leftBadgeEnd = br.x + br.w + 6.f;
    }

    // Update-available badge when manifest reports a newer version for an installed game.
    std::string remVer;
    if (ctx.updater.gameHasUpdate(t.game, &remVer)) {
        std::string uTxt = std::string(tr(S::UpdateBadgeUpd)) + " v" + remVer;
        float maxBw = (rc.x + rc.w - 10.f) - leftBadgeEnd - 14.f;
        if (r.textWidth(uTxt, 12, true) > maxBw) {
            uTxt = "v" + remVer;
        }
        int uw = std::min((int)std::max(28.f, maxBw), r.textWidth(uTxt, 12, true));
        SDL_FRect ur{rc.x + rc.w - (uw + 14.f) - 10.f, rc.y + 10.f, uw + 14.f, 22.f};
        r.fillRoundRect(ur, 11.f, Color(34, 197, 94, 232));
        r.strokeRoundRect(ur, 11.f, 1.f, Color(255, 255, 255, 160));
        r.textFit(uTxt, ur.x + ur.w * 0.5f, ur.y + 11.f, 12, Color(6, 24, 12, 255), uw + 2.f,
                  true, HAlign::Center);
    }
}

void Dashboard::drawActionTile(Renderer& r, const DashCtx& ctx, const Tile& t) {
    const SDL_FRect& rc = t.rect;
    float scale = rc.w / kBase;
    float rad = kRadius * scale;
    const float a = t.anim;
    const bool locked = t.kind == TileKind::Achievement;

    drawFocusGlow(r, rc, rad, a);
    r.fillRoundRect(rc, rad, Color(255, 255, 255, (uint8_t)(34 + 26 * a)));
    r.strokeRoundRect(rc, rad, 1.5f, Color(255, 255, 255, (uint8_t)(60 + 80 * a)));

    Icon icon = Icon::Update;
    const char* label = "";
    switch (t.kind) {
        case TileKind::Update:      icon = Icon::Update;  label = tr(S::CheckUpdate); break;
        case TileKind::ModMode:     icon = Icon::Gamepad; label = tr(S::ModMode);     break;
        case TileKind::Settings:    icon = Icon::Gear;    label = tr(S::Settings);    break;
        case TileKind::DataLog:     icon = Icon::Log;     label = tr(S::DataLog);     break;
        case TileKind::Achievement: icon = Icon::Trophy;  label = tr(S::Achievement); break;
        case TileKind::Game: break;
    }

    float is = 64.f * scale;
    float cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.42f;
    SDL_FRect ir{cx - is * 0.5f, cy - is * 0.5f, is, is};
    r.texture(ctx.icons.get(icon), ir, Color(235, 240, 250, locked ? 170 : 245));
    if (locked) {
        float ls = is * 0.46f;
        float lx = ir.x + ir.w - ls * 0.55f, ly = ir.y + ir.h - ls * 0.75f;
        r.fillCircle(lx + ls * 0.5f, ly + ls * 0.55f, ls * 0.62f, Color(20, 40, 90, 230));
        r.texture(ctx.icons.get(Icon::Lock), {lx, ly, ls, ls}, Color(255, 255, 255, 245));
    }

    int fs = 16 + (int)std::lround(2.f * a);
    r.textFit(label, cx, rc.y + rc.h * 0.80f, fs, kWhite, rc.w - 12.f, true, HAlign::Center);

    // Extras
    if (t.kind == TileKind::Update) {
        int upd = ctx.updater.availableCount();
        if (ctx.updater.isBusy()) {
            int bw = r.textWidth("...", 12, true);
            SDL_FRect br{rc.x + rc.w - (bw + 16.f) - 8.f, rc.y + 8.f, bw + 16.f, 20.f};
            r.fillRoundRect(br, 10.f, Color(59, 130, 246, 220));
            r.text("...", br.x + br.w * 0.5f, br.y + 10.f, 12, kWhite, true, HAlign::Center);
        } else if (upd > 0) {
            char bbuf[32];
            snprintf(bbuf, sizeof(bbuf), "%s %d", tr(S::UpdateBadgeNew), upd);
            float pulse = 0.86f + 0.14f * std::sin(ctx.time * 4.5f);
            int bw = r.textWidth(bbuf, 12, true);
            SDL_FRect br{rc.x + rc.w - (bw + 16.f) - 8.f, rc.y + 8.f, bw + 16.f, 20.f};
            r.fillRoundRect(br, 10.f, Color(34, 197, 94, (uint8_t)(235 * pulse)));
            r.strokeRoundRect(br, 10.f, 1.f, Color(255, 255, 255, (uint8_t)(175 * pulse)));
            r.text(bbuf, br.x + br.w * 0.5f, br.y + 10.f, 12, Color(6, 24, 12, 255), true,
                   HAlign::Center);
        }
    } else if (t.kind == TileKind::ModMode) {
        bool asi = ctx.settings.carlnxModded;
        const char* m = asi ? "ASI" : "VANILLA";
        Color mc = asi ? kAmber : Color(190, 205, 230, 255);
        r.text(m, rc.x + rc.w - 10.f, rc.y + 16.f, 12, mc, true, HAlign::Right);
    } else if (locked) {
        r.text("v1.2.1", rc.x + rc.w - 10.f, rc.y + 16.f, 12, Color(190, 205, 230, 220), true, HAlign::Right);
    }
}

void Dashboard::drawHint(Renderer& r, const DashCtx& ctx) {
    if (tiles_.empty()) return;
    const Tile& t = tiles_[focus_];
    std::string hint;
    switch (t.kind) {
        case TileKind::Game: {
            const GameState& s = ctx.games.state(t.game);
            const GameDef& d = ctx.games.def(t.game);
            if (s.status == GameStatus::ComingSoon) {
                hint = tr(S::HintSoon);
            } else {
                LaunchMode m = ctx.settings.carlnxModded ? LaunchMode::Modded : LaunchMode::Vanilla;
                hint = ctx.games.launchTarget(t.game, ctx.games.hasModMode(t.game) ? m : LaunchMode::Vanilla);
                if (!s.missing.empty()) {
                    hint += "   \xE2\x80\xA2   ";
                    hint += tr(S::Missing);
                    for (size_t i = 0; i < s.missing.size(); ++i) hint += (i ? ", " : "") + s.missing[i];
                }
                (void)d;
            }
            break;
        }
        case TileKind::Update:      hint = tr(S::HintUpdate); break;
        case TileKind::ModMode:     hint = tr(S::HintMod); break;
        case TileKind::Settings:    hint = tr(S::HintSettings); break;
        case TileKind::DataLog:     hint = tr(S::HintData); break;
        case TileKind::Achievement: hint = tr(S::HintAch); break;
    }
    r.textFit(hint, kLeft, 548.f, 17, Color(225, 232, 245, 170), kRight - kLeft);
}

void Dashboard::drawBottomBar(Renderer& r, const DashCtx& ctx) {
    r.vGradient({0, kBottomY, (float)Renderer::W, Renderer::H - kBottomY}, Color(3, 10, 30, 70),
                Color(3, 10, 30, 190));
    r.fillRect({0, kBottomY, (float)Renderer::W, 1}, Color(255, 255, 255, 30));

    bool onGame = !tiles_.empty() && tiles_[focus_].kind == TileKind::Game;
    prompts_.clear();
    prompts_.push_back({Btn::A, onGame ? tr(S::Play) : tr(S::Select), Action::Activate});
    prompts_.push_back({Btn::X, tr(S::CheckUpdate), Action::CheckUpdate});
    prompts_.push_back({Btn::Y, tr(S::VanillaAsi), Action::ToggleMode});
    prompts_.push_back({Btn::Plus, tr(S::Settings), Action::OpenSettings});

    promptsRight_.clear();
    promptsRight_.push_back({Btn::Minus, tr(S::Exit), Action::Exit});

    const float cy = 686.f;
    drawPrompts(r, prompts_, kLeft, cy, false);
    drawPrompts(r, promptsRight_, kRight, cy, true);

    float vx = promptsRight_.empty() ? kRight : promptsRight_[0].rect.x - 16.f;
    r.text("v" GL_VERSION_STR, vx, cy, 14, Color(200, 210, 230, 120), false, HAlign::Right);
    (void)ctx;
}
