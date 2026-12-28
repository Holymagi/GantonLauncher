// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dashboard.hpp"

#include "ui/components.hpp"
#include "ui/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;
using i18n::S;
using i18n::tr;

namespace {

constexpr float kCarouselLeft   = 44.f;
constexpr float kCarouselRight  = 1236.f;
constexpr float kCardGap        = 18.f;
constexpr float kCardBottomY    = 642.f;

// Every tile is a 1:1 square so cover art is never cropped or stretched.
constexpr float kTileSize        = 208.f;
constexpr float kTileFocusedSize = 236.f;

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);
const Color kSoft(198, 210, 218, 255);   // secondary text over artwork
const Color kGreen(38, 217, 108, 255);
const Color kAmber(245, 178, 48, 255);
const Color kRed(244, 92, 92, 255);
const Color kGrey(150, 164, 176, 255);

float approach(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * (1.f - std::exp(-rate * dt));
}

float lerpf(float a, float b, float t) { return a + (b - a) * t; }

std::string formatVerBadge(const GameDef& d, const GameState& s) {
    if (s.version.empty()) return {}; // unknown: never guess a version
    std::string v = s.version;
    if (v[0] != 'v' && v[0] != 'V') v = "v" + v;
    if (!d.channel.empty()) v += " " + d.channel;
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
            return {Icon::Plus, L("Game Custom", "Custom Game"),
                    L("Tambah homebrew", "Add homebrew"),
                    L("Tambah Game Custom", "Add a Custom Game"),
                    L("BYOA Homebrew  \xE2\x80\xA2  .NRO Lokal", "BYOA Homebrew  \xE2\x80\xA2  Local .NRO"),
                    L("Taruh file .nro di sdmc:/switch/GantonLauncher/custom/",
                      "Put .nro files in sdmc:/switch/GantonLauncher/custom/")};
        case TileKind::DeviceCheck:
            return {Icon::Cpu, L("Cek Perangkat", "Device Check"),
                    L("Info Switch & FPS", "Switch info & FPS"),
                    L("Cek Perangkat", "Device Check"),
                    L("Diagnostik 1 Layar", "One-Screen Diagnostics"),
                    L("Deteksi Switch asli atau emulator, verifikasi instalasi & FPS CarlNX",
                      "Detects a real Switch or emulator, verifies the CarlNX install & FPS")};
        case TileKind::UserTracks:
            return {Icon::Music, L("Pemutar Musik", "Music Player"),
                    L("User Tracks & Radio", "User Tracks & Radio"),
                    L("Pemutar Musik", "Music Player"), "MP3 / FLAC / OGG / WAV",
                    L("Putar koleksi lagu dari sdmc:/switch/CarlNX/user/User Tracks",
                      "Play your songs from sdmc:/switch/CarlNX/user/User Tracks")};
        case TileKind::Gallery:
            return {Icon::Camera, L("Galeri Foto", "Photo Gallery"),
                    L("Kamera CJ & Album", "CJ's Camera & Albums"),
                    L("Galeri Foto", "Photo Gallery"),
                    L("Kamera GTA: SA", "GTA: SA Camera"),
                    L("Jelajahi foto kamera dari sdmc:/switch/CarlNX/user/Gallery",
                      "Browse camera photos from sdmc:/switch/CarlNX/user/Gallery")};
        case TileKind::Update:
            return {Icon::Update, L("Pembaruan", "Updates"),
                    L("GitHub & SHA-256", "GitHub & SHA-256"),
                    L("Pembaruan Otomatis", "Automatic Updates"),
                    L("Verifikasi SHA-256  \xE2\x80\xA2  Strictly BYOA",
                      "SHA-256 Verified  \xE2\x80\xA2  Strictly BYOA"),
                    L("Periksa rilis biner resmi dari GitHub Releases",
                      "Check official binary releases on GitHub Releases")};
        case TileKind::Settings:
            return {Icon::Gear, L("Pengaturan", "Settings"),
                    L("Tema, BYOA, Log & ASI", "Theme, BYOA, Logs & ASI"),
                    L("Pengaturan", "Settings"),
                    L("8 Submenu", "8 Sections"),
                    L("Atur bahasa, tema, penyimpanan BYOA, log & loader ASI",
                      "Language, theme, BYOA storage, logs & ASI loader")};
        default:
            return {Icon::Info, L("Info & Kredit", "Info & Credits"),
                    L("GPL-3.0 & Komunitas", "GPL-3.0 & Community"),
                    L("Tentang & Komunitas", "About & Community"), "GPL-3.0-or-later",
                    L("Lisensi open-source, komunitas Discord & anti-penipuan",
                      "Open-source license, Discord community & anti-scam notice")};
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
        case GameStatus::Ready:         return L("Terpasang", "Installed");
        case GameStatus::AssetsMissing: return L("Aset Belum Lengkap", "Assets Incomplete");
        case GameStatus::NroMissing:    return L("Belum Terpasang", "Not Installed");
        case GameStatus::ComingSoon:    return L("Segera Hadir", "Coming Soon");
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

float Dashboard::tileSize(float anim) const { return lerpf(kTileSize, kTileFocusedSize, anim); }

float Dashboard::maxScroll() const {
    float x = 0.f;
    for (int i = 0; i < (int)tiles_.size(); ++i) {
        x += tileSize(i == focus_ ? 1.f : 0.f) + kCardGap;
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
            float w = tileSize(i == focus_ ? 1.f : 0.f);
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
        const float side = tileSize(t.anim);
        t.rect = {x, kCardBottomY - side, side, side};
        x += side + kCardGap;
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
        ui::ScopedClip clip(r, {0.f, 384.f, (float)Renderer::W, ui::kFooterY - 384.f});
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
        fItems.push_back({Btn::A, L("Buka Detail", "Details"), (int)Action::Activate});
        fItems.push_back({Btn::X, L("Main Cepat", "Quick Play"), (int)Action::QuickPlay});
    } else {
        fItems.push_back({Btn::A, L("Buka", "Open"), (int)Action::Activate});
    }
    fItems.push_back({Btn::Y, L("Info Perangkat", "Device Info"), (int)Action::OpenDeviceCheck});
    fItems.push_back({Btn::Plus, L("Pengaturan", "Settings"), (int)Action::OpenSettings});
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
    const ThemePalette& pal = themePalette(ctx.settings.theme);

    // The banner keeps its native 1920x620 shape: full width, no crop, dissolving behind the tiles.
    ui::drawHeroBanner(r, ctx, {0.f, ui::kTopBarH, (float)Renderer::W, (float)art::kHeroH});

    const float leftX = kCarouselLeft;
    constexpr float kTextMaxW = 620.f;
    std::string eyebrow, heroTitle, pillText, meta;
    ui::BadgeTone pillTone = ui::BadgeTone::Emerald;
    Icon metaIcon = Icon::Clock;

    if (foc.kind == TileKind::Game) {
        const GameDef& d = ctx.games.def((size_t)foc.game);
        const GameState& s = ctx.games.state((size_t)foc.game);
        eyebrow = displaySubtitle(d);
        heroTitle = d.title;

        const std::string ver = formatVerBadge(d, s);
        const std::string verPrefix = ver.empty() ? "" : (ver + "  \xE2\x80\xA2  ");
        pillTone = ui::statusTone(s.status);
        pillText = statusLabel(s.status);
        if (s.status == GameStatus::Ready || s.status == GameStatus::AssetsMissing) {
            pillText = verPrefix + pillText;
        }
        if (s.status == GameStatus::Ready && ctx.games.hasModMode((size_t)foc.game) &&
            ctx.settings.carlnxModded) {
            pillText += " (ASI)";
        }

        if (s.status == GameStatus::NroMissing) {
            meta = ctx.games.mainNro((size_t)foc.game);
            metaIcon = Icon::Folder;
        } else if (s.status == GameStatus::ComingSoon) {
            meta = L("Masih dalam pengembangan", "Still in development");
            metaIcon = Icon::Info;
        } else {
            meta = playtimeLabel(s);
        }
    } else {
        // "+ Game Custom" or any utility: never show a sticky game status here.
        const UtilMeta um = utilityMeta(foc.kind);
        eyebrow = "GantonLauncher";
        heroTitle = um.heroTitle;
        pillText = um.heroBadge;
        meta = um.heroDesc;
        metaIcon = um.icon;
        if (foc.kind == TileKind::Update && ctx.updater.availableCount() > 0) {
            pillTone = ui::BadgeTone::SolidEmerald;
            pillText = L("Pembaruan Tersedia", "Updates Available");
        }
    }

    // One left-aligned column: eyebrow, title, status, details.
    r.textFit(eyebrow, leftX + 2.f, 210.f, 15, pal.accentSoft, kTextMaxW, true);
    r.textFit(heroTitle, leftX, 246.f, 46, kWhite, kTextMaxW, true);
    ui::drawBadgePill(r, leftX, 298.f, pillText, pillTone, ctx.settings.theme, 13, false);

    r.texture(ctx.icons.get(metaIcon), {leftX + 1.f, 330.f, 16.f, 16.f}, kSoft);
    int metaW = r.textFit(meta, leftX + 26.f, 338.f, 14, kSoft, kTextMaxW - 26.f, false);

    if (foc.kind == TileKind::Game && ctx.status.sdFreeGB >= 0.0) {
        char sbuf[96];
        if (ctx.status.sdTotalGB > 0.0) {
            std::snprintf(sbuf, sizeof(sbuf), L("%.1f GB Bebas / %.1f GB", "%.1f GB Free / %.1f GB"),
                          ctx.status.sdFreeGB, ctx.status.sdTotalGB);
        } else {
            std::snprintf(sbuf, sizeof(sbuf), L("%.1f GB Bebas", "%.1f GB Free"),
                          ctx.status.sdFreeGB);
        }
        const float sx = leftX + 26.f + metaW + 24.f;
        r.texture(ctx.icons.get(Icon::SdCard), {sx, 330.f, 16.f, 16.f}, kSoft);
        r.text(sbuf, sx + 25.f, 338.f, 14, kSoft, false);
    }

    // Compact Now Playing pill at top-right of hero (hidden while toast is active to prevent overlap)
    if (!ctx.toastActive && ctx.audio.hasActiveUserTrack() && ctx.audio.activeTrack()) {
        const bool paused = (ctx.audio.playerState() == PlayerState::Paused);
        std::string np = std::string(paused ? L("Jeda: ", "Paused: ") : L("Memutar: ", "Playing: ")) + ctx.audio.activeTrack()->title;
        float nw = std::min(340.f, (float)r.textWidth(np, 13, true) + 42.f);
        SDL_FRect nrc{kCarouselRight - nw, 72.f, nw, 28.f};
        nowPlayingRect_ = nrc;
        hasNowPlayingRect_ = true;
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
    const float rad = rc.w * art::kCoverRadius;
    const bool isArt = ctx.coverIsArt && ctx.coverIsArt[t.game];

    if (t.anim > 0.02f) {
        ui::drawFocusRing(r, rc, rad, t.anim, ctx.settings.theme);
    }

    if (ctx.covers && ctx.covers[t.game]) {
        r.texture(ctx.covers[t.game], rc);
    } else {
        r.fillRoundRect(rc, rad, Color(20, 28, 34, 255));
    }

    // Titles that cannot be played yet sit back a little.
    const bool unavailable =
        s.status == GameStatus::ComingSoon || s.status == GameStatus::NroMissing;
    if (unavailable) r.fillRoundRect(rc, rad, Color(6, 10, 14, isFocused ? 56 : 104));

    if (!isFocused) {
        r.strokeRoundRect(rc, rad, 1.f, Color(255, 255, 255, 36));
    }

    // Real cover art carries its own logo, so only generated covers get a caption. Their bottom
    // half is already shaded inside the texture.
    if (!isArt) {
        const std::string sub = displaySubtitle(d);
        const float padX = lerpf(15.f, 18.f, t.anim);
        const int titleFs = isFocused ? 22 : 19;
        const float titleY = rc.y + rc.h - (sub.empty() ? 24.f : 42.f);
        r.textFit(d.title, rc.x + padX, titleY, titleFs, kWhite, rc.w - padX * 2.f, true);
        r.textFit(sub, rc.x + padX, rc.y + rc.h - 20.f, 13, kSoft, rc.w - padX * 2.f, false);
    }

    // Top-right state tag; a ready game stays clean.
    std::string tag, remVer;
    ui::BadgeTone tagTone = ui::BadgeTone::Neutral;
    if (s.status == GameStatus::ComingSoon) {
        tag = tr(S::ComingSoon);
        tagTone = ui::BadgeTone::Amber;
    } else if (ctx.updater.gameHasUpdate(t.game, &remVer)) {
        tag = "UPDATE v" + remVer;
        tagTone = ui::BadgeTone::SolidEmerald;
    } else if (s.status == GameStatus::NroMissing) {
        tag = L("BELUM TERPASANG", "NOT INSTALLED");
    } else if (s.status == GameStatus::AssetsMissing) {
        tag = L("ASET KURANG", "ASSETS MISSING");
        tagTone = ui::BadgeTone::Amber;
    }
    if (!tag.empty()) {
        ui::drawBadgePill(r, rc.x + rc.w - 10.f, rc.y + 22.f, tag, tagTone, ctx.settings.theme, 11,
                          false, nullptr, Icon::Check, HAlign::Right);
    }

    if (ctx.games.hasModMode((size_t)t.game) && ctx.settings.carlnxModded) {
        ui::drawBadgePill(r, rc.x + 10.f, rc.y + 22.f, "ASI", ui::BadgeTone::SolidEmerald,
                          ctx.settings.theme, 11);
    }

    if (ctx.touch.active && ui::rectContains(rc, ctx.touch.x, ctx.touch.y)) {
        r.fillRoundRect(rc, rad, Color(pal.accent.r, pal.accent.g, pal.accent.b, 42));
    }
}

void Dashboard::drawUtilityCard(Renderer& r, const DashCtx& ctx, const Tile& t, bool isFocused) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const SDL_FRect& rc = t.rect;
    const float rad = rc.w * art::kCoverRadius;

    ui::drawGlassCard(r, ctx, rc, rad, isFocused, t.anim);

    const UtilMeta um = utilityMeta(t.kind);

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
        ui::drawBadgePill(r, rc.x + rc.w - 12.f, rc.y + 22.f, paused ? L("JEDA", "PAUSED") : L("AKTIF", "PLAYING"),
                          paused ? ui::BadgeTone::Amber : ui::BadgeTone::SolidEmerald,
                          ctx.settings.theme, 10, false, nullptr, Icon::Check, HAlign::Right);
    }

    // Bottom-left card title & subtitle
    const float padX = lerpf(15.f, 18.f, t.anim);
    r.textFit(um.cardTitle, rc.x + padX, rc.y + rc.h - 42.f, 18, kWhite, rc.w - padX * 2.f, true);
    r.textFit(um.cardSub, rc.x + padX, rc.y + rc.h - 20.f, 13, kMuted, rc.w - padX * 2.f, false);
}
