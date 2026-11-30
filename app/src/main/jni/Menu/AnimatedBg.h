#pragma once

#include "imgui/imgui.h"
#include <cstdint>

// Animated menu background, ported from the NetView reference
// (~/workspace/user/files/NetView_1_e4bm.java — com.android.support.NetView)
// and improved to the premium bar of REDESIGN §4 (layered elevations,
// restrained accent use) instead of copying the Java look verbatim.
//
// What NetView does on Android that ImGui CAN do here:
//   - Plexus (moving dots + connecting lines), Bubbles (rising bubbles),
//     Hex (pulsing hexagon grid), Clean (radial glow only, no particles),
//     Matrix (falling character rain), Synth (perspective grid + sun,
//     simplified), Lightning (random bolts that fade, simplified).
//   - Colour modes: Rainbow (rotating hue) / Accent (current theme accent)
//     / Custom (a chosen colour).
//   - Border styles: Static / RGB (rotating hue) / Pulse (breathing alpha)
//     / Comet / Gradient / None — see BorderColor(); Comet and Gradient are
//     approximated because an ImGui window border is a single solid colour
//     (see REDESIGN.md §10 for the honest limitation list).
//
// What NetView does that ImGui CANNOT do here (documented, not faked):
//   - Android shadow layers (Paint.setShadowLayer) — replaced by drawing
//     the same shape several times with decreasing alpha.
//   - SweepGradient shaders (rotating rainbow fill) — replaced by
//     per-particle / per-segment hue computed from angle + time.
//   - Touch-reactive particles via NetView.setTouch() — replaced by the
//     ImGui mouse position (io.MousePos), which the Java->native touch
//     bridge feeds (REDESIGN §1, layer B). If no pointer is down / no
//     mouse position is known, particles simply drift (no fake repulsion).
//   - Matrix katakana glyphs — the bundled font is Roboto (no katakana);
//     the rain uses the ASCII subset of NetView's MATRIX_CHARS
//     ("01XZ#$%*+23456789") that Roboto actually contains.
namespace AnimatedBg
{
enum class Style
{
    Plexus = 0,   // NetView.STYLE_PLEXUS
    Matrix = 1,   // NetView.STYLE_MATRIX
    Bubbles = 2,  // NetView.STYLE_BUBBLES
    Clean = 3,    // NetView.STYLE_CLEAN (glow only)
    Hex = 4,      // NetView.STYLE_HEX
    Synth = 5,    // NetView.STYLE_SYNTH
    Lightning = 6, // NetView.STYLE_LIGHTNING
    Count = 7,
};

enum class ColorMode
{
    Rainbow = 0, // NetView.COLOR_RAINBOW — hue rotates with time
    Accent = 1,  // NetView.COLOR_ACCENT — current theme accent colour
    Custom = 2,  // NetView.COLOR_CUSTOM — Config::customColor
    Count = 3,
};

enum class BorderStyle
{
    Static = 0,  // NetView.BORDER_STATIC — theme accent, fixed alpha
    RGB = 1,     // NetView.BORDER_RGB — hue rotates with time
    Pulse = 2,   // NetView.BORDER_PULSE — alpha breathes with time
    Comet = 3,   // NetView.BORDER_COMET — approximated: fast alpha pulse
    Gradient = 4, // NetView.BORDER_GRADIENT — approximated: slow hue drift
    None = 5,    // NetView.BORDER_NONE — transparent border
    Count = 6,
};

extern const char *kStyleNames[(int)Style::Count];
extern const char *kColorModeNames[(int)ColorMode::Count];
extern const char *kBorderStyleNames[(int)BorderStyle::Count];

// Live config. Edited from Settings (see the Main.cpp snippet in the
// final report) and reset to a preset's defaults by ApplyPresetFx() when
// the user picks a theme preset (MenuTheme.applyPreset() behaviour).
struct Config
{
    bool enabled = true;
    Style style = Style::Plexus;
    ColorMode colorMode = ColorMode::Accent;
    ImVec4 customColor = ImVec4(0.0f, 0.898f, 1.0f, 1.0f); // #00E5FF
    BorderStyle border = BorderStyle::Static;
    // MenuTheme scales, kept so the numbers match the reference:
    //   speed   1..10 (NetView: speedMul = speed/5, default 5)
    //   density 0..100 (NetView: numDots = clamp(density*1.2, 25, 150))
    //   glow    0..10 (NetView: glowMul = glow/4, default 5 -> 1.25)
    int speed = 5;
    int density = 50;
    int glow = 5;
    // Background opacity 30..100 (NetView bgAlpha, default 100).
    int bgAlpha = 100;
};

extern Config g_config;

// Apply a theme preset's background defaults (MenuTheme.applyPreset() sets
// bgStyle / colorMode / borderStyle / speed / density / glow per preset).
// Call this from Theme::Apply() when the preset changes; the Custom preset
// deliberately does NOT call it (the user's own choices stay).
// `customColorRgb` is the preset's fx colour for COLOR_CUSTOM presets
// (MenuTheme sets it to the preset accent); ignored for other modes.
void ApplyPresetFx(Style style, ColorMode colorMode, BorderStyle border,
                   int speed, int density, int glow, uint32_t customColorRgb);

// Re-seed particles for the current config / screen size. Called
// automatically when the style, density or screen size changes; call it
// from Settings after the user changes style/density if an immediate
// reset is wanted (otherwise the next frame re-seeds by itself).
void Reset();

// Draw the animated background into the background draw list, covering
// [min, max] (normally the whole screen). `accent` is the current theme
// accent (read by callers from the applied ImGui style, so the background
// always follows the active theme); the app background colour is read from
// the current style (ImGuiCol_DockingEmptyBg). `dt` is the frame delta time
// (clamped internally); `mousePos` is io.MousePos while the pointer is down
// for touch repulsion (pass ImVec2(-1,-1) when unknown / not touching).
// The working accent/background ease toward their targets each frame, so
// a theme switch cross-fades instead of snapping. Safe to call every frame;
// does nothing when g_config.enabled is false.
void Draw(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
          const ImVec4 &accent, float dt, const ImVec2 &mousePos);

// Per-frame window border colour for the current border style, to be
// written into style.Colors[ImGuiCol_Border] each frame (ImGui has no
// animated border slot). `accent` is the theme accent; `alpha` is the
// preset's static border alpha (Theme palette borderAlpha). Returns
// transparent when the border style is None.
ImVec4 BorderColor(float time, const ImVec4 &accent, float alpha);
} // namespace AnimatedBg
