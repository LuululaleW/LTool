#pragma once

#include "imgui/imgui.h"
#include "Menu/AnimatedBg.h"
#include <cstdint>

// Dark premium themes for the Libtool menu.
// No generic purple-blue gradients, no heavy glassmorphism:
// flat solid panels, one accent colour per preset, gold as secondary accent.
// NOTE (1.0-dev): ImGui styles only take solid colours, so the "gradients"
// in REDESIGN §4 are simulated with elevation steps — window / panel /
// raised card / input each get a different solid tint (see Theme.cpp).
//
// Ported presets (30 Nov 11:36 WIB, REDESIGN §10): the seven presets from
// MenuTheme (com.android.support.MenuTheme) are ported faithfully for
// accent / text / fx colour / bg base, then IMPROVED to the premium bar
// instead of copied flat (user 11:36 WIB — "diperbagus lagi jadi premium"):
// every ported preset gets layered elevations (bg -> window -> panel ->
// raised -> input, derived from its bg base) + a tinted header + the same
// restrained gold secondary accent, so all twelve presets speak one
// visual language instead of seven different ones. See Theme.cpp and
// REDESIGN §10 for the exact per-preset mapping.
namespace Theme
{
enum class Preset
{
    // WARNING: preset indices shifted in 1.0-dev — RoyalViolet is now 0
    // (default) and GraphiteGold moved 0 -> 1. A saved config with
    // "themePreset":0 from an older build will now load Royal Violet
    // instead of Graphite Gold. That is intentional for 1.0-dev
    // (REDESIGN §4: Royal Violet is the new default); the old preset is
    // still selectable in Settings as index 1.
    RoyalViolet = 0,    // default: #0E0A18 bg, violet accent, gold sparingly
    GraphiteGold = 1,   // #0D1117 bg, emerald accent, gold secondary
    MidnightEmerald = 2, // deeper blue-black bg, emerald-led
    EmberSlate = 3,      // warm slate bg, gold-led with ember danger
    // Ported from MenuTheme.applyPreset() (indices 4..10, same order as
    // MenuTheme.PRESET_NAMES). New presets are appended after the old
    // ones, so saved indices 0..3 keep meaning what they meant.
    CyberPlexus = 4,     // MenuTheme preset 1: cyan #00E5FF, Midnight Blue
    HackerMatrix = 5,    // MenuTheme preset 2: green #00E676, Pitch Black
    NeonBubbles = 6,     // MenuTheme preset 3: pink #F50057, Midnight Blue
    CleanMinimalist = 7, // MenuTheme preset 4: white #FFFFFF, Pitch Black
    HexagonSciFi = 8,    // MenuTheme preset 5: yellow #FFEA00, Pitch Black
    RetroSynthwave = 9,  // MenuTheme preset 6: purple #D500F9, Deep Purple
    ZeusLightning = 10,  // MenuTheme preset 7: cyan #00E5FF, Midnight Blue
    Custom = 11,         // user-picked accent + bg base (see below)
    Count = 12,
};

extern const char *kPresetNames[(int)Preset::Count];

// MenuTheme colour choices, for the Custom preset and the Settings combos:
//   10 accent colours (MenuTheme.COLOR_VALUES, same order as COLOR_NAMES)
//   4 bg bases (MenuTheme.BG_NAMES; values are MenuTheme.bgColor()).
extern const char *kAccentColorNames[10];
extern const uint32_t kAccentColorValues[10]; // 0xRRGGBB
extern const char *kBgBaseNames[4];
extern const uint32_t kBgBaseValues[4]; // 0xRRGGBB, app bg per base

// Custom-preset choices (used only when Preset::Custom is applied).
// Defaults: Cyan accent + Midnight Blue base (MenuTheme defaults).
void SetCustomAccent(uint32_t rgb); // 0xRRGGBB
uint32_t GetCustomAccent();
void SetCustomBgBase(int index); // 0..3, index into kBgBaseNames
int GetCustomBgBase();

// Last preset passed to Apply() (for the per-frame animated border in
// ImGui.cpp, which needs the preset's static border alpha).
Preset CurrentPreset();
float BorderAlphaFor(Preset preset);

// Apply colours + rounding + spacing for a preset to a style object.
// Does NOT touch font scale; callers scale afterwards (see ApplyTouchSizing).
// Also applies the preset's animated-background defaults to AnimatedBg
// (style / colour mode / border / speed / density / glow — the
// MenuTheme.applyPreset() behaviour), EXCEPT for Preset::Custom, which
// leaves the background settings exactly as the user set them.
// Every field of the preset is applied — a preset change visibly changes
// the whole menu (text, panels, buttons, tabs, scrollbar, border).
void Apply(ImGuiStyle &style, Preset preset);

// Touch-friendly sizing, applied AFTER any ScaleAllSizes() call so the
// values below are in final (scaled) pixels:
//   - min button/frame height ~44dp at default scale
//   - large scrollbar, generous frame padding and item spacing.
void ApplyTouchSizing(ImGuiStyle &style);

// Convenience: apply a preset to the current style.
inline void ApplyTheme(Preset preset)
{
    Apply(ImGui::GetStyle(), preset);
}
} // namespace Theme
