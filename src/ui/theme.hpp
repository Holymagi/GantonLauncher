// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ui/renderer.hpp"
#include <string>

enum class ThemeId : int {
    GantonBlue = 0,       // Classic Ganton Blue
    GroveGreen = 1,       // Grove Emerald (Default v0.4.0)
    LosSantosSunset = 2,  // Los Santos Amber
    ViceNeon = 3,         // Vice Neon (Magenta / Cyan)
    StealthDark = 4,      // Obsidian Murni (Monochrome Silver)
    CrimsonRed = 5,       // Crimson Red
    Count = 6
};

inline constexpr ThemeId kDefaultTheme = ThemeId::GroveGreen;

struct ThemePalette {
    Color accent;       // Solid primary interactive accent (emerald buttons, active toggles, bars)
    Color accentSoft;   // Readable lighter accent tint (active labels, badges, subtle borders)
    Color glow;         // Outer focus glow & ambient light tint
    Color onAccent;     // High-contrast dark/light text drawn on solid `accent` fills
    Color bgBase;       // Deep obsidian canvas base color
    Color bgGlow;       // Radial ambient glow color blended into cached background texture
    Color cardBg;       // Translucent dark glassmorphic card fill
    Color cardBorder;   // Subtle crisp border for glassmorphic cards
    Color modalBg;      // Surface color for panels / legacy modals
};

const ThemePalette& themePalette(ThemeId id);
const char* themeKey(ThemeId id);
ThemeId themeFromKey(const std::string& key);
const char* themeDisplayName(ThemeId id);
ThemeId cycleTheme(ThemeId cur, int delta);
