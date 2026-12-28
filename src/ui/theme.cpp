// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/theme.hpp"
#include "ui/i18n.hpp"

using i18n::L;

namespace {

const ThemePalette kPalettes[(int)ThemeId::Count] = {
    // 0: Ganton Blue
    {
        Color(56, 152, 255, 255),   // accent
        Color(147, 204, 255, 255),  // accentSoft
        Color(96, 176, 255, 255),   // glow
        Color(6, 18, 36, 255),      // onAccent
        Color(9, 13, 20, 255),      // bgBase
        Color(22, 68, 138, 255),    // bgGlow
        Color(16, 24, 36, 204),     // cardBg
        Color(148, 184, 235, 36),   // cardBorder
        Color(12, 19, 30, 244),     // modalBg
    },
    // 1: Grove Emerald (v0.4.0 Default — Obsidian + Soft Emerald Glow)
    {
        Color(38, 217, 108, 255),   // accent (#26D96C)
        Color(126, 242, 168, 255),  // accentSoft
        Color(52, 228, 122, 255),   // glow
        Color(6, 24, 13, 255),      // onAccent (crisp dark text on emerald button)
        Color(9, 14, 17, 255),      // bgBase (deep obsidian)
        Color(16, 88, 52, 255),     // bgGlow (soft Grove Street emerald ambient glow)
        Color(16, 26, 26, 202),     // cardBg (dark glassmorphic card)
        Color(140, 220, 175, 36),   // cardBorder (thin subtle border)
        Color(11, 19, 20, 244),     // modalBg
    },
    // 2: Los Santos Sunset
    {
        Color(245, 158, 42, 255),   // accent
        Color(253, 208, 134, 255),  // accentSoft
        Color(251, 176, 76, 255),   // glow
        Color(28, 14, 4, 255),      // onAccent
        Color(13, 11, 15, 255),     // bgBase
        Color(98, 50, 20, 255),     // bgGlow
        Color(24, 20, 24, 204),     // cardBg
        Color(235, 185, 135, 36),   // cardBorder
        Color(19, 15, 19, 244),     // modalBg
    },
    // 3: Vice Neon (Magenta / Cyan)
    {
        Color(236, 72, 185, 255),   // accent
        Color(103, 232, 249, 255),  // accentSoft (neon cyan)
        Color(244, 114, 208, 255),  // glow
        Color(22, 6, 20, 255),      // onAccent
        Color(11, 10, 19, 255),     // bgBase
        Color(82, 26, 98, 255),     // bgGlow
        Color(20, 18, 34, 204),     // cardBg
        Color(196, 148, 236, 38),   // cardBorder
        Color(16, 14, 28, 244),     // modalBg
    },
    // 4: Obsidian Murni (Pure Obsidian / Monochrome Silver)
    {
        Color(212, 222, 234, 255),  // accent
        Color(232, 238, 246, 255),  // accentSoft
        Color(190, 204, 220, 255),  // glow
        Color(10, 14, 18, 255),     // onAccent
        Color(8, 10, 13, 255),      // bgBase
        Color(32, 38, 48, 255),     // bgGlow
        Color(17, 21, 27, 208),     // cardBg
        Color(200, 212, 226, 34),   // cardBorder
        Color(13, 16, 21, 246),     // modalBg
    },
    // 5: Crimson Red
    {
        Color(239, 68, 84, 255),    // accent
        Color(253, 164, 175, 255),  // accentSoft
        Color(248, 104, 120, 255),  // glow
        Color(28, 6, 10, 255),      // onAccent
        Color(13, 9, 12, 255),      // bgBase
        Color(92, 20, 34, 255),     // bgGlow
        Color(24, 16, 20, 204),     // cardBg
        Color(235, 145, 158, 36),   // cardBorder
        Color(20, 12, 16, 244),     // modalBg
    },
};

} // namespace

const ThemePalette& themePalette(ThemeId id) {
    int idx = (int)id;
    if (idx < 0 || idx >= (int)ThemeId::Count) idx = (int)kDefaultTheme;
    return kPalettes[idx];
}

const char* themeKey(ThemeId id) {
    switch (id) {
        case ThemeId::GantonBlue:      return "ganton_blue";
        case ThemeId::GroveGreen:      return "grove_emerald";
        case ThemeId::LosSantosSunset: return "ls_sunset";
        case ThemeId::ViceNeon:        return "vice_neon";
        case ThemeId::StealthDark:     return "obsidian_murni";
        case ThemeId::CrimsonRed:      return "crimson_red";
        case ThemeId::Count:           break;
    }
    return "grove_emerald";
}

ThemeId themeFromKey(const std::string& key) {
    // v0.4.0 supports 3 official presets; any legacy or unknown value migrates to Grove Emerald.
    if (key == "grove_emerald" || key == "grove_green") return ThemeId::GroveGreen;
    if (key == "vice_neon")                             return ThemeId::ViceNeon;
    if (key == "obsidian_murni" || key == "stealth_dark") return ThemeId::StealthDark;
    return ThemeId::GroveGreen;
}

const char* themeDisplayName(ThemeId id) {
    switch (id) {
        case ThemeId::GantonBlue:      return "Ganton Blue";
        case ThemeId::GroveGreen:      return "Grove Emerald";
        case ThemeId::LosSantosSunset: return "Los Santos Sunset";
        case ThemeId::ViceNeon:        return "Vice Neon";
        case ThemeId::StealthDark:     return L("Obsidian Murni", "Pure Obsidian");
        case ThemeId::CrimsonRed:      return "Crimson Red";
        case ThemeId::Count:           break;
    }
    return "Grove Emerald";
}

ThemeId cycleTheme(ThemeId cur, int delta) {
    // Primary v0.4.0 presets cycle cleanly across the 3 flagship themes when desired,
    // while keeping full enum support.
    static constexpr ThemeId kPresets[3] = {
        ThemeId::GroveGreen,
        ThemeId::ViceNeon,
        ThemeId::StealthDark,
    };
    int curIdx = 0;
    for (int i = 0; i < 3; ++i) {
        if (kPresets[i] == cur) {
            curIdx = i;
            break;
        }
    }
    int next = ((curIdx + delta) % 3 + 3) % 3;
    return kPresets[next];
}
