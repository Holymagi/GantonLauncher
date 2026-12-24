// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/games.hpp"
#include "config/settings.hpp"
#include "net/updater.hpp"
#include "platform/switch_sys.hpp"
#include "ui/icons.hpp"
#include "ui/renderer.hpp"

#include <string>
#include <vector>

enum class TileKind { Game, Update, ModMode, Settings, DataLog, Achievement };

enum class Action {
    None,
    Activate,      // A on dashboard (play / open tile)
    CheckUpdate,   // X
    ToggleMode,    // Y
    OpenSettings,  // +
    Exit,          // -
    Close,         // B in modals
    Rescan,        // X in Data & Log
    Refresh,       // X in Update modal
    Cancel,        // B during active download
};

struct Prompt {
    Btn btn = Btn::None;
    std::string label;
    Action action = Action::None;
    SDL_FRect rect{0, 0, 0, 0};
};

// Draws a row of pill-shaped button prompts. Fills each prompt's rect for touch hit-testing.
// If rightAlign, `x` is the right edge and prompts are laid out right-to-left.
void drawPrompts(Renderer& r, std::vector<Prompt>& prompts, float x, float yCenter, bool rightAlign);
Action hitPrompts(const std::vector<Prompt>& prompts, float x, float y);

// Colour + label for a game's validation status.
Color statusColor(GameStatus s);
const char* statusLabel(GameStatus s);

struct DashCtx {
    const GameRegistry& games;
    const Settings& settings;
    const Updater& updater;
    const sys::Status& status;
    bool fullRam;
    const IconSet& icons;
    SDL_Texture* const* covers;   // one per game slot
    float time;
};

struct Tile {
    TileKind kind = TileKind::Game;
    int game = -1;
    float anim = 0.f;             // focus animation 0..1
    SDL_FRect rect{0, 0, 0, 0};
};

class Dashboard {
public:
    void build(const GameRegistry& games);

    int  tileCount() const { return (int)tiles_.size(); }
    const Tile& tile(int i) const { return tiles_[i]; }
    int  focus() const { return focus_; }
    void setFocus(int i);
    void move(int delta);
    int  firstActionTile() const;
    int  activeGame() const { return lastGame_; }   // last focused game slot

    void update(float dt);
    void draw(Renderer& r, const DashCtx& ctx);

    int    hitTile(float x, float y) const;
    Action hitPrompt(float x, float y) const;

private:
    float tileScale(const Tile& t, float anim) const;
    void drawTopBar(Renderer& r, const DashCtx& ctx);
    void drawStatusPill(Renderer& r, const DashCtx& ctx);
    void drawGameCard(Renderer& r, const DashCtx& ctx, const Tile& t);
    void drawActionTile(Renderer& r, const DashCtx& ctx, const Tile& t);
    void drawFocusGlow(Renderer& r, const SDL_FRect& rc, float radius, float a);
    void drawHint(Renderer& r, const DashCtx& ctx);
    void drawBottomBar(Renderer& r, const DashCtx& ctx);

    std::vector<Tile> tiles_;
    int focus_ = 0;
    int lastGame_ = 0;
    float scroll_ = 0.f;
    float scrollTarget_ = 0.f;
    std::vector<Prompt> prompts_;
    std::vector<Prompt> promptsRight_;
};
