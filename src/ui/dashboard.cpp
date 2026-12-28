// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dashboard.hpp"

#include "ui/components.hpp"
#include "ui/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::S;
using i18n::tr;

namespace {

constexpr float kCarouselLeft   = 44.f;
constexpr float kCarouselRight  = 1236.f;
constexpr float kCardGap        = 18.f;
constexpr float kCardBottomY    = 636.f;

// Card geometry matching v0.4.0 Beranda mockup:
// Focused game expands to wide featured landscape card; unfocused cards stay sleek squares.
constexpr float kUnfocusedW     = 206.f;
constexpr float kUnfocusedH     = 212.f;
constexpr float kFocusedGameW   = 372.f;
constexpr float kFocusedGameH   = 236.f;
constexpr float kFocusedUtilW   = 244.f;
constexpr float kFocusedUtilH   = 228.f;

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kGreen(38, 217, 108, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);
const Color kGrey(150, 164, 176, 255);

float approach(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * (1.f - std::exp(-rate * dt));
}

float lerpf(float a, float b, float t) { return a + (b - a) * t; }

std::string formatVerBadge(const GameDef& d, const GameState& s) {
    std::string v = s.version;
    if (!v.empty() && v[0] != 'v' && v[0] != 'V') v = "v" + v;
    if (v.empty()) {
        if (d.id == "carlnx") v = "v0.8.1";
        else if (d.id == "super3dxplus_nx") v = "v1.0.2";
    }
    if (!v.empty() && !d.channel.empty()) v += " " + d.channel;
    return v;
}

struct UtilMeta {
    Icon icon;
    const char* cardTitle;
    const char* cardSub;
    const char* heroTitle;
    const char* heroBadge;
    const char* heroDesc;
};

UtilMeta utilityMeta(TileKind k) {
    switch (k) {
        case TileKind::CustomAdd:
            return {Icon::Plus, "+ Game Custom", "Tambah Game Modifikasi",
                    "Tambah Game Custom", "BYOA Homebrew  \xE2\x80\xA2  .NRO Lokal",
                    "Taruh file .nro di sdmc:/switch/GantonLauncher/custom/"};
        case TileKind::DeviceCheck:
            return {Icon::Cpu, "Cek Perangkat", "Info Switch & Laporan FPS",
                    "Cek Perangkat", "Diagnostik 1-Layar  \xE2\x80\xA2  Capture Siap",
                    "Deteksi Real Switch vs Emulator, verifikasi instalasi & FPS CarlNX"};
        case TileKind::UserTracks:
            return {Icon::Music, "Pemutar Musik", "User Tracks & Radio",
                    "Pemutar Musik", "MP3 / FLAC / OGG / WAV  \xE2\x80\xA2  User Tracks",
                    "Putar koleksi lagu dari sdmc:/switch/CarlNX/user/User Tracks"};
        case TileKind::Gallery:
            return {Icon::Camera, "Galeri Foto", "Kamera CJ & Album",
                    "Galeri Foto", "Kamera GTA: SA  \xE2\x80\xA2  Penampil Cepat",
                    "Jelajahi foto kamera dari sdmc:/switch/CarlNX/user/Gallery"};
        case TileKind::Update:
            return {Icon::Update, "Pembaruan OTA", "GitHub & Verifikasi SHA-256",
                    "Pembaruan Otomatis", "SHA-256 Verified  \xE2\x80\xA2  Strictly BYOA",
                    "Periksa pembaruan rilis biner resmi dari GitHub Releases"};
        case TileKind::Settings:
            return {Icon::Gear, "Pengaturan", "Tema, BYOA, Log & ASI",
                    "Pengaturan Sistem", "Konfigurasi Hub  \xE2\x80\xA2  8 Submenu",
                    "Atur tema visual, penyimpanan BYOA, data log & loader ASI"};
        default:
            return {Icon::Info, "Info & Kredit", "GPL-3.0 & Komunitas",
                    "Tentang & Komunitas", "GPL-3.0-or-later  \xE2\x80\xA2  Ganton Project",
                    "Informasi lisensi open-source, komunitas Discord & anti-scam"};
    }
}

} // namespace

// ---------------------------------------------------------------- shared legacy helpers

Color statusColor(GameStatus s) {
    switch (s) {
        case GameStatus::Ready:         return kGreen;
        case GameStatus::AssetsMissing: return kAmber;
        case GameStatus::NroMissing:    return kRed;
        case GameStatus::ComingSoon:    return kAmber;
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

// ---------------------------------------------------------------- Dashboard (Beranda v0.4.0)

void Dashboard::build(const GameRegistry& games) {
    setTab(homeTab_, games);
}

void Dashboard::setTab(int tab, const GameRegistry& games) {
    homeTab_ = ((tab % 4) + 4) % 4;
    tiles_.clear();

    if (homeTab_ == 0) {
        // Beranda: Focused purely on Game cards + "+ Game Custom" (matching mockup)
        for (size_t i = 0; i < games.count(); ++i) {
            Tile t;
            t.kind = TileKind::Game;
            t.game = (int)i;
            tiles_.push_back(t);
        }
        Tile addT;
        addT.kind = TileKind::CustomAdd;
        tiles_.push_back(addT);
    } else if (homeTab_ == 1) {
        // Pustaka: Official Project Ganton games (and any installed custom games)
        for (size_t i = 0; i < games.count(); ++i) {
            Tile t;
            t.kind = TileKind::Game;
            t.game = (int)i;
            tiles_.push_back(t);
        }
    } else if (homeTab_ == 2) {
        // Custom: Custom NRO games + "+ Game Custom" card
        for (size_t i = 0; i < games.count(); ++i) {
            if (games.def(i).customSlot) {
                Tile t;
                t.kind = TileKind::Game;
                t.game = (int)i;
                tiles_.push_back(t);
            }
        }
        Tile addT;
        addT.kind = TileKind::CustomAdd;
        tiles_.push_back(addT);
    } else {
        // Utilitas: System, Media, OTA & Settings utilities
        for (TileKind k : {TileKind::DeviceCheck, TileKind::UserTracks, TileKind::Gallery,
                           TileKind::Update, TileKind::Settings, TileKind::Community}) {
            Tile t;
            t.kind = k;
            tiles_.push_back(t);
        }
    }

    focus_ = 0;
    scroll_ = 0.f;
    scrollTarget_ = 0.f;
    manualScroll_ = false;
    if (!tiles_.empty()) {
        tiles_[0].anim = 1.f;
        if (tiles_[0].kind == TileKind::Game) lastGame_ = tiles_[0].game;
    }
}

void Dashboard::cycleTab(int delta, const GameRegistry& games) {
    setTab(homeTab_ + delta, games);
}

void Dashboard::setFocus(int i) {
    if (tiles_.empty()) return;
    focus_ = std::max(0, std::min(i, (int)tiles_.size() - 1));
    if (tiles_[focus_].kind == TileKind::Game) lastGame_ = tiles_[focus_].game;
    manualScroll_ = false;
}

void Dashboard::move(int delta) { setFocus(focus_ + delta); }

float Dashboard::cardWidth(const Tile& t, float anim) const {
    float targetW = (t.kind == TileKind::Game) ? kFocusedGameW : kFocusedUtilW;
    return lerpf(kUnfocusedW, targetW, anim);
}

float Dashboard::cardHeight(const Tile& t, float anim) const {
    float targetH = (t.kind == TileKind::Game) ? kFocusedGameH : kFocusedUtilH;
    return lerpf(kUnfocusedH, targetH, anim);
}

float Dashboard::maxScroll() const {
    float x = 0.f;
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        x += cardWidth(tiles_[i], i == focus_ ? 1.f : 0.f) + kCardGap;
    }
    float total = x > 0.f ? (x - kCardGap) : 0.f;
    const float view = kCarouselRight - kCarouselLeft;
    return std::max(0.f, total - view);
}

void Dashboard::scrollBy(float deltaX) {
    manualScroll_ = true;
    float ms = maxScroll();
    scrollTarget_ = std::max(0.f, std::min(scrollTarget_ + deltaX, ms));
    scroll_ = scrollTarget_;
}

void Dashboard::update(float dt, bool animate) {
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        float target = (i == focus_) ? 1.f : 0.f;
        tiles_[i].anim = animate ? approach(tiles_[i].anim, target, 15.f, dt) : target;
    }

    if (!manualScroll_) {
        float x = 0.f, left = 0.f, right = 0.f;
        for (int i = 0; i < (int)tiles_.size(); ++i) {
            float w = cardWidth(tiles_[i], i == focus_ ? 1.f : 0.f);
            if (i == focus_) {
                left = x;
                right = x + w;
            }
            x += w + kCardGap;
        }
        float total = x > 0.f ? (x - kCardGap) : 0.f;
        const float view = kCarouselRight - kCarouselLeft;
        if (right - scrollTarget_ > view) scrollTarget_ = right - view;
        if (left - scrollTarget_ < 0.f) scrollTarget_ = left;
        scrollTarget_ = std::max(0.f, std::min(scrollTarget_, std::max(0.f, total - view)));
    } else {
        scrollTarget_ = std::max(0.f, std::min(scrollTarget_, maxScroll()));
    }
    scroll_ = animate ? approach(scroll_, scrollTarget_, 15.f, dt) : scrollTarget_;

    // Bottom-aligned card layout matching v0.4.0 mockup
    float x = kCarouselLeft - scroll_;
    for (Tile& t : tiles_) {
        float w = cardWidth(t, t.anim);
        float h = cardHeight(t, t.anim);
        t.rect = {x, kCardBottomY - h, w, h};
        x += w + kCardGap;
    }
}

int Dashboard::hitTile(float x, float y) const {
    if (y < ui::kTopBarH || y >= ui::kFooterY) return -1;
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        if (ui::rectContains(tiles_[i].rect, x, y)) return i;
    }
    return -1;
}

int Dashboard::hitHomeTab(float x, float y) const {
    for (int i = 0; i < 4; ++i) {
        if (ui::rectContains(tabRects_[i], x, y)) return i;
    }
    return -1;
}

Action Dashboard::hitPrompt(float x, float y) const {
    if (ui::rectContains(hwPillRect_, x, y)) return Action::OpenDeviceCheck;
    if (hasNowPlayingRect_ && ui::rectContains(nowPlayingRect_, x, y)) {
        return Action::OpenUserTracks;
    }
    for (const FooterHit& fh : footerHits_) {
        if (ui::rectContains(fh.rect, x, y)) return fh.action;
    }
    return Action::None;
}

void Dashboard::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);

    // 1. Dynamic Hero Section above carousel
    drawHeroSection(r, ctx);

    // 2. Horizontal Card Carousel (clipped horizontally & strictly above FooterBar)
    {
        ui::ScopedClip clip(r, {0.f, 360.f, (float)Renderer::W, ui::kFooterY - 360.f});
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < (int)tiles_.size(); ++i) {
                bool isFoc = (i == focus_);
                if ((pass == 0) == isFoc) continue;
                const Tile& t = tiles_[i];
                if (t.rect.x > Renderer::W + 24.f || t.rect.x + t.rect.w < -24.f) continue;
                if (t.kind == TileKind::Game) drawGameCard(r, ctx, t, isFoc);
                else drawUtilityCard(r, ctx, t, isFoc);
            }
        }
    }

    // 3. Global TopBar
    ui::TopBarModel top;
    top.isHomeTabs = true;
    top.activeHomeTab = homeTab_;
    ui::drawTopBar(r, ctx, top);
    for (int i = 0; i < 4; ++i) tabRects_[i] = top.homeTabRects[i];
    hwPillRect_ = top.hwPillRect;

    // 4. Global FooterBar
    const bool onGame = !tiles_.empty() && tiles_[focus_].kind == TileKind::Game;
    std::vector<ui::FooterItem> fItems;
    if (onGame) {
        fItems.push_back({Btn::A, "Buka Detail", (int)Action::Activate});
        fItems.push_back({Btn::X, "Main Cepat", (int)Action::QuickPlay});
    } else {
        fItems.push_back({Btn::A, "Buka", (int)Action::Activate});
    }
    fItems.push_back({Btn::Y, "Info Perangkat", (int)Action::OpenDeviceCheck});
    fItems.push_back({Btn::Plus, "Pengaturan", (int)Action::OpenSettings});
    ui::drawFooterBar(r, ctx, fItems, ui::FooterVariant::Default);

    footerHits_.clear();
    for (const auto& fi : fItems) {
        footerHits_.push_back({(Action)fi.actionId, fi.rect});
    }
}

void Dashboard::drawHeroSection(Renderer& r, const DashCtx& ctx) {
    hasNowPlayingRect_ = false;
    if (tiles_.empty()) return;

    const Tile& foc = tiles_[focus_];
    SDL_Texture* heroTex = ctx.utilHero;
    if (foc.kind == TileKind::Game && ctx.heroes && foc.game >= 0 &&
        (size_t)foc.game < ctx.games.count()) {
        if (ctx.heroes[foc.game]) heroTex = ctx.heroes[foc.game];
    }

    // Panoramic backdrop fading into obsidian
    if (heroTex) {
        r.texture(heroTex, {0.f, ui::kTopBarH, (float)Renderer::W, 316.f});
    }

    const float leftX = 52.f;
    std::string heroTitle;
    std::string pillText;
    ui::BadgeTone pillTone = ui::BadgeTone::Emerald;
    std::string leftMeta;
    Icon leftMetaIcon = Icon::Clock;
    std::string statusWord = "Siap Digunakan";

    if (foc.kind == TileKind::Game) {
        const GameDef& d = ctx.games.def((size_t)foc.game);
        const GameState& s = ctx.games.state((size_t)foc.game);
        heroTitle = d.title;
        leftMeta = s.playtimeLabel;

        std::string ver = formatVerBadge(d, s);
        switch (s.status) {
            case GameStatus::Ready:
                pillText = (ver.empty() ? std::string("Terpasang") : (ver + "  \xE2\x80\xA2  Terpasang"));
                if (ctx.games.hasModMode((size_t)foc.game) && ctx.settings.carlnxModded) {
                    pillText += " (ASI)";
                }
                pillTone = ui::BadgeTone::Emerald;
                statusWord = "Siap Dimainkan";
                break;
            case GameStatus::AssetsMissing:
                pillText = (ver.empty() ? std::string("Aset Belum Lengkap")
                                        : (ver + "  \xE2\x80\xA2  Aset Belum Lengkap"));
                pillTone = ui::BadgeTone::Amber;
                statusWord = "Aset Belum Lengkap";
                break;
            case GameStatus::NroMissing:
                pillText = "Belum Terpasang  \xE2\x80\xA2  " + d.subtitle;
                pillTone = ui::BadgeTone::Red;
                statusWord = "Belum Terpasang";
                break;
            case GameStatus::ComingSoon:
                pillText = "SEGERA HADIR  \xE2\x80\xA2  " + d.subtitle;
                pillTone = ui::BadgeTone::Amber;
                statusWord = "Segera Hadir";
                break;
        }
    } else {
        // Focusing "+ Game Custom" or any Utility card: NEVER show a sticky game status pill!
        UtilMeta um = utilityMeta(foc.kind);
        heroTitle = um.heroTitle;
        pillText = um.heroBadge;
        pillTone = (foc.kind == TileKind::Update && ctx.updater.availableCount() > 0)
                       ? ui::BadgeTone::SolidEmerald
                       : ui::BadgeTone::Emerald;
        leftMeta = um.heroDesc;
        leftMetaIcon = um.icon;
        if (foc.kind == TileKind::Update && ctx.updater.availableCount() > 0) {
            statusWord = "Pembaruan Tersedia";
        }
    }

    // Large Hero Title
    r.textFit(heroTitle, leftX, 212.f, 50, kWhite, 760.f, true);

    // Status & Version Pill directly below title
    ui::drawBadgePill(r, leftX, 268.f, pillText, pillTone, ctx.settings.theme, 13, false);

    // Bottom hero metadata line: Left = playtime / description, Right = Storage & Status
    r.texture(ctx.icons.get(leftMetaIcon), {leftX, 304.f, 16.f, 16.f}, kMuted);
    r.textFit(leftMeta, leftX + 24.f, 312.f, 14, kMuted, 560.f, false);

    std::string rightMeta;
    if (ctx.status.sdFreeGB >= 0.0 && ctx.status.sdTotalGB > 0.0) {
        char sbuf[96];
        std::snprintf(sbuf, sizeof(sbuf), "Penyimpanan: %.1f GB Bebas / %.1f GB",
                      ctx.status.sdFreeGB, ctx.status.sdTotalGB);
        rightMeta = std::string(sbuf) + "  \xE2\x80\xA2  Status: " + statusWord;
    } else if (ctx.status.sdFreeGB >= 0.0) {
        char sbuf[64];
        std::snprintf(sbuf, sizeof(sbuf), "Penyimpanan: %.1f GB Bebas", ctx.status.sdFreeGB);
        rightMeta = std::string(sbuf) + "  \xE2\x80\xA2  Status: " + statusWord;
    } else {
        rightMeta = "Status: " + statusWord;
    }
    r.text(rightMeta, kCarouselRight, 312.f, 14, kMuted, false, HAlign::Right);

    // Compact Now Playing pill at top-right of hero (hidden while toast is active to prevent overlap)
    if (!ctx.toastActive && ctx.audio.hasActiveUserTrack() && ctx.audio.activeTrack()) {
        const bool paused = (ctx.audio.playerState() == PlayerState::Paused);
        std::string np = std::string(paused ? "Jeda: " : "Memutar: ") + ctx.audio.activeTrack()->title;
        float nw = std::min(340.f, (float)r.textWidth(np, 13, true) + 42.f);
        SDL_FRect nrc{kCarouselRight - nw, 72.f, nw, 28.f};
        nowPlayingRect_ = nrc;
        hasNowPlayingRect_ = true;
        const ThemePalette& pal = themePalette(ctx.settings.theme);
        r.fillRoundRect(nrc, 14.f, Color(14, 24, 24, 224));
        r.strokeRoundRect(nrc, 14.f, 1.f, pal.accent.withAlpha(0.65f));
        r.texture(ctx.icons.get(paused ? Icon::Pause : Icon::Music),
                  {nrc.x + 10.f, nrc.y + 6.f, 16.f, 16.f}, pal.accentSoft);
        r.textFit(np, nrc.x + 31.f, nrc.y + 14.f, 12, kWhite, nw - 42.f, true);
    }
}

void Dashboard::drawGameCard(Renderer& r, const DashCtx& ctx, const Tile& t, bool isFocused) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const GameDef& d = ctx.games.def((size_t)t.game);
    const GameState& s = ctx.games.state((size_t)t.game);
    const SDL_FRect& rc = t.rect;
    const float rad = 16.f;

    if (t.anim > 0.02f) {
        ui::drawFocusRing(r, rc, rad, t.anim, ctx.settings.theme);
    }

    // Base card fill & artwork (aspect-cropped cleanly inside rounded frame)
    r.fillRoundRect(rc, rad, Color(20, 28, 34, 255));
    if (ctx.covers && ctx.covers[t.game]) {
        r.textureCover(ctx.covers[t.game], rc);
    }

    if (s.status == GameStatus::ComingSoon || s.status == GameStatus::NroMissing) {
        r.fillRoundRect(rc, rad, Color(6, 10, 14, 72));
    }

    // Bottom dark gradient for crisp white title legibility
    r.vGradient({rc.x, rc.y + rc.h * 0.44f, rc.w, rc.h * 0.56f},
                Color(6, 10, 14, 0), Color(6, 10, 14, 224));

    if (!isFocused) {
        r.strokeRoundRect(rc, rad, 1.f, Color(255, 255, 255, 36));
    }

    // Pinned top-right card tags ("SEGERA HADIR" on reborn3DX+, or "UPDATE" when OTA newer exists)
    if (s.status == GameStatus::ComingSoon) {
        ui::drawBadgePill(r, rc.x + rc.w - 12.f, rc.y + 24.f, "SEGERA HADIR",
                          ui::BadgeTone::Amber, ctx.settings.theme, 11, false, nullptr,
                          Icon::Check, HAlign::Right);
    } else {
        std::string remVer;
        if (ctx.updater.gameHasUpdate(t.game, &remVer)) {
            ui::drawBadgePill(r, rc.x + rc.w - 12.f, rc.y + 24.f, "UPDATE v" + remVer,
                              ui::BadgeTone::SolidEmerald, ctx.settings.theme, 11, false, nullptr,
                              Icon::Check, HAlign::Right);
        }
    }

    // Optional top-left ASI badge if active on CarlNX
    if (ctx.games.hasModMode((size_t)t.game) && ctx.settings.carlnxModded) {
        ui::drawBadgePill(r, rc.x + 12.f, rc.y + 24.f, "ASI", ui::BadgeTone::SolidEmerald,
                          ctx.settings.theme, 11);
    }

    // Bottom-left Title & Subtitle (matching Mockup #9 — zero ugly truncation on Super3DX+NX!)
    const int titleFs = (int)std::lround(lerpf(19.f, 29.f, t.anim));
    const float padX = lerpf(16.f, 22.f, t.anim);
    const bool showSub = (t.anim > 0.25f) && !d.subtitle.empty() && s.status != GameStatus::ComingSoon;
    const float titleY = showSub ? (rc.y + rc.h - 44.f) : (rc.y + rc.h - 24.f);

    r.textFit(d.title, rc.x + padX, titleY, titleFs, kWhite, rc.w - padX * 2.f, true, HAlign::Left);
    if (showSub) {
        r.textFit(d.subtitle, rc.x + padX, rc.y + rc.h - 20.f, 14,
                  Color(200, 214, 222, (uint8_t)(240 * t.anim)), rc.w - padX * 2.f, false,
                  HAlign::Left);
    }

    if (ctx.touch.active && ui::rectContains(rc, ctx.touch.x, ctx.touch.y)) {
        r.fillRoundRect(rc, rad, Color(pal.accent.r, pal.accent.g, pal.accent.b, 42));
    }
}

void Dashboard::drawUtilityCard(Renderer& r, const DashCtx& ctx, const Tile& t, bool isFocused) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const SDL_FRect& rc = t.rect;
    const float rad = 16.f;

    ui::drawGlassCard(r, ctx, rc, rad, isFocused, t.anim);

    // Subtle top-left glass sheen matching "+ Game Custom" card in Mockup #9
    r.vGradient({rc.x + 2.f, rc.y + 2.f, rc.w - 4.f, rc.h * 0.45f},
                Color(255, 255, 255, 16), Color(255, 255, 255, 0));

    UtilMeta um = utilityMeta(t.kind);

    // Centered rounded-square icon emblem
    const float boxSz = lerpf(54.f, 60.f, t.anim);
    SDL_FRect iconBox{rc.x + (rc.w - boxSz) * 0.5f, rc.y + rc.h * 0.36f - boxSz * 0.5f,
                      boxSz, boxSz};
    r.fillRoundRect(iconBox, 14.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, isFocused ? 44 : 26));
    r.strokeRoundRect(iconBox, 14.f, 1.2f,
                      isFocused ? pal.accent.withAlpha(0.85f) : pal.accent.withAlpha(0.38f));

    const float icSz = boxSz * 0.48f;
    r.texture(ctx.icons.get(um.icon),
              {iconBox.x + (boxSz - icSz) * 0.5f, iconBox.y + (boxSz - icSz) * 0.5f, icSz, icSz},
              isFocused ? pal.accentSoft : kMuted);

    // Notification badge on Pembaruan OTA card if updates exist
    if (t.kind == TileKind::Update && ctx.updater.availableCount() > 0) {
        char bbuf[16];
        std::snprintf(bbuf, sizeof(bbuf), "%d", ctx.updater.availableCount());
        r.fillCircle(rc.x + rc.w - 22.f, rc.y + 22.f, 11.f, kGreen);
        r.text(bbuf, rc.x + rc.w - 22.f, rc.y + 22.f, 12, Color(6, 24, 12, 255), true,
               HAlign::Center);
    } else if (t.kind == TileKind::UserTracks && ctx.audio.hasActiveUserTrack()) {
        bool paused = (ctx.audio.playerState() == PlayerState::Paused);
        ui::drawBadgePill(r, rc.x + rc.w - 12.f, rc.y + 22.f, paused ? "JEDA" : "AKTIF",
                          paused ? ui::BadgeTone::Amber : ui::BadgeTone::SolidEmerald,
                          ctx.settings.theme, 10, false, nullptr, Icon::Check, HAlign::Right);
    }

    // Bottom-left card title & subtitle
    const float padX = 16.f;
    r.textFit(um.cardTitle, rc.x + padX, rc.y + rc.h - 42.f, 18, kWhite, rc.w - padX * 2.f, true);
    r.textFit(um.cardSub, rc.x + padX, rc.y + rc.h - 20.f, 13, kMuted, rc.w - padX * 2.f, false);
}
