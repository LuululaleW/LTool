#include "Menu/Theme.h"

#include <cstdint>

namespace Theme
{
const char *kPresetNames[(int)Preset::Count] = {
    "Royal Violet",
    "Graphite Gold",
    "Midnight Emerald",
    "Ember Slate",
    "Cyber Plexus",
    "Hacker Matrix",
    "Neon Bubbles",
    "Clean Minimalist",
    "Hexagon Sci-Fi",
    "Retro Synthwave",
    "Zeus Lightning",
    "Custom",
};

// MenuTheme.COLOR_NAMES / COLOR_VALUES, same order (MenuTheme_0_mwea.java).
const char *kAccentColorNames[10] = {
    "Cyan", "Blue", "Purple", "Pink", "Red", "Orange", "Yellow", "Green", "White", "Slate",
};
const uint32_t kAccentColorValues[10] = {
    0x00E5FF, 0x2979FF, 0xD500F9, 0xF50057, 0xFF1744,
    0xFF9100, 0xFFEA00, 0x00E676, 0xFFFFFF, 0x78909C,
};
// NOTE (fix round 2, REDESIGN §14): index 9 was Black #000000 in the
// MenuTheme reference — as an accent it is INVISIBLE on every dark
// preset (border / scrollbar / accent wash all vanish). Replaced by
// Slate #78909C (muted blue-grey, still dark, but visible). Deliberate
// deviation from the reference; revert to 0x000000/"Black" if the user
// explicitly wants a no-accent choice.

// MenuTheme.BG_NAMES; values are MenuTheme.bgColor() per base.
const char *kBgBaseNames[4] = {
    "Midnight Blue", "Deep Purple", "Crimson Dark", "Pitch Black",
};
const uint32_t kBgBaseValues[4] = {
    0x0A0F18, // bgBase 0 — Midnight Blue
    0x100A1A, // bgBase 1 — Deep Purple
    0x150005, // bgBase 2 — Crimson Dark
    0x000000, // bgBase 3 — Pitch Black
};

// Custom-preset choices (MenuTheme defaults: Cyan accent, Midnight Blue).
uint32_t g_customAccent = 0x00E5FF;
int g_customBgBase = 0;

void SetCustomAccent(uint32_t rgb) { g_customAccent = rgb & 0xFFFFFFu; }
uint32_t GetCustomAccent() { return g_customAccent; }
void SetCustomBgBase(int index)
{
    if (index < 0)
        index = 0;
    if (index > 3)
        index = 3;
    g_customBgBase = index;
}
int GetCustomBgBase() { return g_customBgBase; }

Preset g_currentPreset = Preset::RoyalViolet;
Preset CurrentPreset() { return g_currentPreset; }

namespace
{
// Clamp helpers for the colour math below. A float->uint32_t cast of a
// value outside [0,255] is UB, and an out-of-range `amt` would silently
// produce it — so every derivation clamps its input AND its channels.
// (BUG 1: with accent #FFFFFF (Clean) / #FFEA00 (Hexagon) on a #000000
// bg, the unclamped helpers were one bad caller away from UB values
// being used as sizes/alphas downstream.)
float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
uint32_t ClampChan(float v)
{
    if (!(v > 0.0f))
        return 0;
    if (v >= 255.0f)
        return 255;
    return (uint32_t)v;
}

// Hex helper: 0xRRGGBB (+ optional alpha) -> ImVec4 in linear-ish sRGB space.
ImVec4 Hex(uint32_t rgb, float alpha = 1.0f)
{
    return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, alpha);
}

// Colour derivation for the ported presets (premium upgrade, REDESIGN §10):
// the reference only stores ONE accent + ONE bg per preset (flat). The
// layered elevations are derived from the bg base so every preset has
// the same depth language as Royal Violet instead of one flat colour.
uint32_t Lighten(uint32_t rgb, float amt) // mix toward white
{
    amt = Clamp01(amt);
    const uint32_t r = ClampChan(((rgb >> 16) & 0xFF) + (255 - ((rgb >> 16) & 0xFF)) * amt);
    const uint32_t g = ClampChan(((rgb >> 8) & 0xFF) + (255 - ((rgb >> 8) & 0xFF)) * amt);
    const uint32_t b = ClampChan((rgb & 0xFF) + (255 - (rgb & 0xFF)) * amt);
    return (r << 16) | (g << 8) | b;
}
uint32_t Darken(uint32_t rgb, float amt) // mix toward black
{
    amt = Clamp01(amt);
    const uint32_t r = ClampChan(((rgb >> 16) & 0xFF) * (1.0f - amt));
    const uint32_t g = ClampChan(((rgb >> 8) & 0xFF) * (1.0f - amt));
    const uint32_t b = ClampChan((rgb & 0xFF) * (1.0f - amt));
    return (r << 16) | (g << 8) | b;
}
uint32_t Mix(uint32_t a, uint32_t b, float t) // a -> b by t
{
    t = Clamp01(t);
    const uint32_t r = ClampChan(((a >> 16) & 0xFF) + (((b >> 16) & 0xFF) - ((a >> 16) & 0xFF)) * t);
    const uint32_t g = ClampChan(((a >> 8) & 0xFF) + (((b >> 8) & 0xFF) - ((a >> 8) & 0xFF)) * t);
    const uint32_t bl = ClampChan((a & 0xFF) + ((b & 0xFF) - (a & 0xFF)) * t);
    return (r << 16) | (g << 8) | bl;
}

struct Palette
{
    uint32_t bg;        // app background (behind the window; DockingEmptyBg)
    uint32_t windowBg;  // window background (top of the window gradient)
    uint32_t panel;     // child / popup / menu background
    uint32_t raised;    // raised card / button base (one elevation above panel)
    uint32_t frame;     // input fields, frames
    uint32_t accent;    // primary accent (buttons, highlights)
    uint32_t accentDeep;// deep accent (pressed / active states)
    uint32_t lavender;  // bright accent for check marks / small highlights
    uint32_t accent2;   // secondary accent (gold: titles, favourites)
    uint32_t danger;    // destructive actions
    uint32_t text;      // primary text
    uint32_t textSecondary; // secondary text
    uint32_t textDim;   // dimmed text (captions, disabled)
    uint32_t textFaint; // faintest text (hints)
    uint32_t muted;     // legacy alias for secondary text (kept for compat)
    uint32_t border;    // window / frame borders
    float borderAlpha;  // border opacity (Royal Violet uses 0.65; BUG 3 — 0.20 was invisible on HP)
    uint32_t header;    // header / tab base
    uint32_t scrollbar; // scrollbar grab base
};

// Compact form of a MenuTheme preset: only what applyPreset() actually
// stores (accent / text / fx colour / bg base / bg style / colour mode /
// border / speed / density / glow), plus the hand-derived deep/bright
// accent and 4-level text hierarchy. The full Palette is derived from
// it by FromRef() so the preset is layered, not flat.
struct RefPalette
{
    uint32_t bg;       // MenuTheme.bgColor() for the preset's bgBase
    uint32_t accent;   // MenuTheme accent
    uint32_t accentDeep;
    uint32_t bright;   // bright accent (check marks) — derived from accent
    uint32_t text;     // MenuTheme textColor
    uint32_t textSecondary;
    uint32_t textDim;
    uint32_t textFaint;
    uint32_t accent2;  // secondary accent: gold #FFD479, kept uniform
    uint32_t danger;
    float borderAlpha;
    AnimatedBg::Style style;         // MenuTheme bgStyle
    AnimatedBg::ColorMode colorMode; // MenuTheme colorMode
    AnimatedBg::BorderStyle border;  // MenuTheme borderStyle
    int speed;   // MenuTheme speed 1..10
    int density; // MenuTheme density 0..100
    int glow;    // MenuTheme glow 0..10
    uint32_t customColor; // fx colour for COLOR_CUSTOM presets (= accent)
};

// Derive the layered palette from a reference preset. Elevations are
// fixed steps up from the bg base (window +10%, panel +16%, raised +26%,
// frame +5% toward white); the header is the bg tinted 22% toward the
// accent, so every preset's header carries its own colour identity.
Palette FromRef(const RefPalette &r)
{
    Palette p{};
    p.bg = r.bg;
    p.windowBg = Lighten(r.bg, 0.10f);
    p.panel = Lighten(r.bg, 0.16f);
    p.raised = Lighten(r.bg, 0.26f);
    p.frame = Lighten(r.bg, 0.05f);
    p.accent = r.accent;
    p.accentDeep = r.accentDeep;
    p.lavender = r.bright;
    p.accent2 = r.accent2;
    p.danger = r.danger;
    p.text = r.text;
    p.textSecondary = r.textSecondary;
    p.textDim = r.textDim;
    p.textFaint = r.textFaint;
    p.muted = r.textSecondary;
    p.border = r.accent;
    p.borderAlpha = r.borderAlpha;
    p.header = Mix(r.bg, r.accent, 0.22f);
    p.scrollbar = r.accent;
    return p;
}

// REDESIGN §4 — Royal Violet (default in 1.0-dev). ImGui styles only take
// solid colours, so the §4 gradients are simulated with elevation steps:
//   app bg #0E0A18 -> window #1D1629 -> panel #221B31 -> raised #282036
//   -> input #171226 (deepest, recessed). Header bar #2A2050, section
//   header violet #6D4FC2 (used as HeaderActive / TabActive tint base via
//   `header`). Gold #FFD479 is used sparingly (accent2): tab-active
//   underline feel via TabActive + gold text highlights, never as a
//   main fill. Border is violet at 0.65 alpha (fix round 2, §14: was 0.60;
//   BUG 3 — was a 0.20 hairline, invisible on HP).
constexpr Palette kRoyalViolet = {
    0x0E0A18, // bg (app background)
    0x1D1629, // windowBg (top of window gradient #1D1629 -> #171222)
    0x221B31, // panel (top of panel gradient #221B31 -> #1E1829)
    0x282036, // raised (raised card)
    0x171226, // frame (input)
    0x9B7FF0, // accent violet
    0x7B5CD6, // accentDeep (deep violet)
    0xB9A5F5, // lavender
    0xFFD479, // accent2 gold (used sparingly)
    0xFF5C5C, // danger
    0xF2EEFB, // text primary
    0xB7AEC9, // text secondary
    0x8A8098, // text dim
    0x7E7391, // text faint (fix round 2, §14: was #5D5470, 2.47:1 on
              // windowBg — below the 3.0 floor for hint text; now 3.96:1)
    0xB7AEC9, // muted (= secondary)
    0x9B7FF0, // border (violet hairline)
    0.65f,    // borderAlpha (fix round 2, §14: was 0.60 — border vs
              // windowBg 2.84:1, just under the 3.0 UI target; now 3.10:1.
              // BUG 3: was 0.20 — with a 1px border the default theme's
              // border was effectively invisible on HP)
    0x2A2050, // header (header bar gradient top #2A2050 -> #1E1736)
    0x9B7FF0, // scrollbar
};

constexpr Palette kGraphiteGold = {
    0x0D1117, // bg
    0x11161D, // windowBg (fix round 2, §14: was = bg #0D1117 — no
              // elevation split, window indistinguishable from app bg)
    0x161B22, // panel
    0x1F2733, // raised
    0x12161D, // frame (fix round 2, §14: was = raised #1F2733 — input
              // fields indistinguishable from raised cards; now recessed)
    0x2EE6A8, // accent emerald
    0x1FBF8A, // accentDeep
    0x7DF0C8, // lavender (bright emerald tint for this preset)
    0xFFD479, // accent2 gold
    0xFF5C5C, // danger
    0xE6EDF3, // text
    0x8B949E, // textSecondary
    0x7B848F, // textDim (fix round 2, §14: was #6E7781, 4.16:1 -> 4.79:1)
    0x6B7480, // textFaint (fix round 2, §14: was #484F58, 2.28:1 -> 3.84:1)
    0x8B949E, // muted
    0x5A6B80, // border (fix round 2, §14: was #2A3340, 1.48:1 vs
              // windowBg — effectively invisible; now 3.33:1)
    1.0f,     // borderAlpha
    0x1C2530, // header
    0x2EE6A8, // scrollbar
};

constexpr Palette kMidnightEmerald = {
    0x070D16, // bg (deeper blue-black)
    0x0A121D, // windowBg (fix round 2, §14: was = bg — no elevation split)
    0x0E1A26, // panel
    0x16283A, // raised
    0x0C1826, // frame (fix round 2, §14: was = raised — now recessed)
    0x2EE6A8, // accent emerald
    0x1FBF8A, // accentDeep
    0x7DF0C8, // lavender
    0xFFD479, // accent2 gold
    0xFF5C5C, // danger
    0xE6EDF3, // text
    0x7E93A8, // textSecondary
    0x6E8296, // textDim (fix round 2, §14: was #5F7285, 3.93:1 -> 4.74:1)
    0x63768A, // textFaint (fix round 2, §14: was #3D4E60, 2.28:1 -> 4.02:1)
    0x7E93A8, // muted
    0x546B84, // border (fix round 2, §14: was #1E3448, 1.52:1 -> 3.41:1)
    1.0f,     // borderAlpha
    0x122334, // header
    0x2EE6A8, // scrollbar
};

constexpr Palette kEmberSlate = {
    0x141210, // bg (warm slate)
    0x1A1712, // windowBg (fix round 2, §14: was = bg — no elevation split)
    0x1E1B17, // panel
    0x2B2620, // raised
    0x191512, // frame (fix round 2, §14: was = raised — now recessed)
    0xFFD479, // accent gold-led
    0xE8A93C, // accentDeep (deep gold)
    0xFFE1A1, // lavender (bright gold tint for this preset)
    0x2EE6A8, // accent2 emerald
    0xFF6B4A, // danger ember
    0xF2EDE6, // text
    0x9A8F83, // textSecondary
    0x94866F, // textDim (fix round 2, §14: was #77695C, 3.52:1 -> 5.02:1)
    0x7A6C5C, // textFaint (fix round 2, §14: was #54493E, 2.14:1 -> 3.51:1)
    0x9A8F83, // muted
    0x7A6A58, // border (fix round 2, §14: was #3A322A, 1.49:1 -> 3.43:1)
    1.0f,     // borderAlpha
    0x282219, // header
    0xFFD479, // scrollbar
};

// The seven MenuTheme presets, values copied EXACTLY from
// MenuTheme.applyPreset() (MenuTheme_0_mwea.java). Only accent / text /
// bg base / style / colour mode / border / speed / density / glow come
// from the reference; accentDeep / bright / text hierarchy / elevations
// are derived (see FromRef) as the premium upgrade — the reference
// stores a single flat colour per preset, which is exactly what the
// user asked NOT to ship ("jangan basic banget", 30 Nov 10:38 WIB).
// Order matches Preset::CyberPlexus..ZeusLightning.
constexpr RefPalette kRefPresets[7] = {
    // 1. Cyber Plexus — accent #00E5FF (COLOR_VALUES[0]), text WHITE,
    //    fx #00E5FF, PLEXUS, COLOR_ACCENT, BORDER_STATIC, 5/50/5, bgBase 0.
    //    Fix round 2 (§14): faint #4E6172 -> #71859A (2.34:1 -> 3.95:1),
    //    borderAlpha 0.35 -> 0.55 (border 2.41:1 -> 3.95:1).
    {0x0A0F18, 0x00E5FF, 0x00A8C4, 0x7DF3FF, 0xFFFFFF, 0xB9C9D6, 0x7E93A8, 0x71859A,
     0xFFD479, 0xFF5C5C, 0.55f, AnimatedBg::Style::Plexus, AnimatedBg::ColorMode::Accent,
     AnimatedBg::BorderStyle::Static, 5, 50, 5, 0x00E5FF},
    // 2. Hacker Matrix — accent #00E676 (COLOR_VALUES[7]), text #00E676
    //    (green text, faithful to the reference), fx #00E676, MATRIX,
    //    COLOR_CUSTOM, BORDER_NONE, 7/80/8, bgBase 3 (Pitch Black).
    //    Fix round 2 (§14): dim #007A40 -> #009E58 (3.23:1 -> 5.05:1),
    //    faint #004D28 -> #007A44 (1.75:1 -> 3.24:1). Border stays
    //    BORDER_NONE by design (borderAlpha 0.0).
    {0x000000, 0x00E676, 0x00A854, 0x7DFFB0, 0x00E676, 0x00B45E, 0x009E58, 0x007A44,
     0xFFD479, 0xFF1744, 0.0f, AnimatedBg::Style::Matrix, AnimatedBg::ColorMode::Custom,
     AnimatedBg::BorderStyle::None, 7, 80, 8, 0x00E676},
    // 3. Neon Bubbles — accent #F50057 (COLOR_VALUES[3]), text WHITE,
    //    fx #F50057, BUBBLES, BORDER_STATIC, 4/30/4, bgBase 0.
    //    Fix round 2 (§14): colour mode RAINBOW -> ACCENT. The reference
    //    mode cycled the full spectrum (saturated green/magenta/cyan
    //    bubbles at once on a dark blue bg) — exactly the "nabrak, sakit
    //    mata" in the HP screenshots. Bubbles now follow the pink accent
    //    (single hue family). dim #9A7E8C -> #A88C9A (4.10 -> 4.92),
    //    faint #5F4A55 -> #8A6E7D (1.86 -> 3.29), borderAlpha 0.35 -> 0.75
    //    (pink is dark in luminance terms; border 1.32:1 -> 2.42:1).
    {0x0A0F18, 0xF50057, 0xB3003F, 0xFF7DAD, 0xFFFFFF, 0xD8B9C6, 0xA88C9A, 0x8A6E7D,
     0xFFD479, 0xFF5C5C, 0.75f, AnimatedBg::Style::Bubbles, AnimatedBg::ColorMode::Accent,
     AnimatedBg::BorderStyle::Static, 4, 30, 4, 0xF50057},
    // 4. Clean Minimalist — accent #FFFFFF (COLOR_VALUES[8]), text WHITE,
    //    fx #FFFFFF, CLEAN, COLOR_ACCENT, BORDER_STATIC, 5/50/5, bgBase 3.
    //    Fix round 2 (§14): faint #555555 -> #7A7A7A (2.36:1 -> 4.10:1),
    //    borderAlpha 0.35 -> 0.55 (border 3.25:1 -> 6.09:1).
    {0x000000, 0xFFFFFF, 0xC9C9C9, 0xFFFFFF, 0xFFFFFF, 0xC9C9C9, 0x8A8A8A, 0x7A7A7A,
     0xFFD479, 0xFF5C5C, 0.55f, AnimatedBg::Style::Clean, AnimatedBg::ColorMode::Accent,
     AnimatedBg::BorderStyle::Static, 5, 50, 5, 0xFFFFFF},
    // 5. Hexagon Sci-Fi — accent #FFEA00 (COLOR_VALUES[6]), text WHITE,
    //    fx #FFEA00, HEX, COLOR_ACCENT, BORDER_STATIC, 5/50/5, bgBase 3.
    //    Fix round 2 (§14): faint #5F5A3E -> #837C58 (2.53:1 -> 4.18:1),
    //    borderAlpha 0.35 -> 0.55 (border 2.82:1 -> 5.10:1).
    {0x000000, 0xFFEA00, 0xBFA800, 0xFFF77D, 0xFFFFFF, 0xD8D2A8, 0x9A9268, 0x837C58,
     0xFFD479, 0xFF5C5C, 0.55f, AnimatedBg::Style::Hex, AnimatedBg::ColorMode::Accent,
     AnimatedBg::BorderStyle::Static, 5, 50, 5, 0xFFEA00},
    // 6. Retro Synthwave — accent #D500F9 (COLOR_VALUES[2]), text WHITE,
    //    fx #D500F9, SYNTH, BORDER_GRADIENT, 5/50/5,
    //    bgBase 1 (Deep Purple). titleStyle 1 in the reference (title
    //    styling is not ported — ImGui has no title-style slot).
    //    Fix round 2 (§14): colour mode RAINBOW -> ACCENT (same reason
    //    as Neon Bubbles — full-spectrum synth grid + purple accent
    //    clashed). dim #9678AC -> #A486B8 (4.11 -> 4.92),
    //    faint #5A4666 -> #866A96 (1.84 -> 3.33), borderAlpha 0.50 -> 0.75
    //    (border 1.76:1 -> 2.63:1; purple is luminance-dark, see §14).
    {0x100A1A, 0xD500F9, 0x9D00B8, 0xE87DFF, 0xFFFFFF, 0xD2B9E0, 0xA486B8, 0x866A96,
     0xFFD479, 0xFF5C5C, 0.75f, AnimatedBg::Style::Synth, AnimatedBg::ColorMode::Accent,
     AnimatedBg::BorderStyle::Gradient, 5, 50, 5, 0xD500F9},
    // 7. Zeus Lightning — accent #00E5FF (COLOR_VALUES[0]), text WHITE,
    //    fx #00E5FF, LIGHTNING, COLOR_CUSTOM, BORDER_PULSE, 6/50/10,
    //    bgBase 0. titleStyle 2 in the reference (not ported, see above).
    //    Fix round 2 (§14): faint #4E6172 -> #71859A (2.34:1 -> 3.95:1),
    //    borderAlpha 0.50 -> 0.65 (border 3.49:1 -> 4.90:1).
    {0x0A0F18, 0x00E5FF, 0x00A8C4, 0x7DF3FF, 0xFFFFFF, 0xB9C9D6, 0x7E93A8, 0x71859A,
     0xFFD479, 0xFF5C5C, 0.65f, AnimatedBg::Style::Lightning, AnimatedBg::ColorMode::Custom,
     AnimatedBg::BorderStyle::Pulse, 6, 50, 10, 0x00E5FF},
};

const RefPalette *RefFor(Preset preset)
{
    const int i = (int)preset;
    if (i >= (int)Preset::CyberPlexus && i <= (int)Preset::ZeusLightning)
        return &kRefPresets[i - (int)Preset::CyberPlexus];
    return nullptr;
}

Palette PaletteFor(Preset preset)
{
    // BUG 1: Apply() receives (Preset)selectedTheme — an int cast from
    // the Settings combo / tool_conf.json. An out-of-range value must
    // never index anything or fall through to an arbitrary preset:
    // fall back to the Royal Violet default.
    const int pi = (int)preset;
    if (pi < 0 || pi >= (int)Preset::Count)
        return kRoyalViolet;
    if (const RefPalette *ref = RefFor(preset))
        return FromRef(*ref);
    if (preset == Preset::Custom)
    {
        // Built from the user's own accent + bg base, layered the same
        // way as the ported presets (never one flat colour).
        const uint32_t accent = g_customAccent;
        // g_customBgBase is clamped by its setter, but clamp again here
        // so no future writer can index kBgBaseValues out of range.
        int bgIdx = g_customBgBase;
        if (bgIdx < 0)
            bgIdx = 0;
        if (bgIdx > 3)
            bgIdx = 3;
        const uint32_t bg = kBgBaseValues[bgIdx];
        const RefPalette c{bg, accent, Darken(accent, 0.25f), Lighten(accent, 0.45f),
                           0xF2EEFB, 0xB7AEC9, 0x9A90A8, 0x7E7391,
                           0xFFD479, 0xFF5C5C, 0.55f,
                           AnimatedBg::Style::Plexus, AnimatedBg::ColorMode::Accent,
                           AnimatedBg::BorderStyle::Static, 5, 50, 5, accent};
        return FromRef(c);
    }
    switch (preset)
    {
    case Preset::RoyalViolet:
        return kRoyalViolet;
    case Preset::MidnightEmerald:
        return kMidnightEmerald;
    case Preset::EmberSlate:
        return kEmberSlate;
    case Preset::GraphiteGold:
    default:
        return kGraphiteGold;
    }
}
} // namespace

float BorderAlphaFor(Preset preset)
{
    return PaletteFor(preset).borderAlpha;
}

void Apply(ImGuiStyle &style, Preset preset)
{
    g_currentPreset = preset;
    const Palette p = PaletteFor(preset);

    // Animated background follows the preset (MenuTheme.applyPreset()
    // behaviour). The four original presets predate AnimatedBg, so they
    // get the neutral Plexus/Accent/Static defaults; the Custom preset
    // deliberately leaves the background exactly as the user set it.
    if (preset != Preset::Custom)
    {
        if (const RefPalette *ref = RefFor(preset))
        {
            AnimatedBg::ApplyPresetFx(ref->style, ref->colorMode, ref->border,
                                      ref->speed, ref->density, ref->glow,
                                      ref->customColor);
        }
        else
        {
            AnimatedBg::ApplyPresetFx(AnimatedBg::Style::Plexus,
                                      AnimatedBg::ColorMode::Accent,
                                      AnimatedBg::BorderStyle::Static,
                                      5, 50, 5, p.accent);
        }
    }

    ImVec4 *c = style.Colors;

    const ImVec4 accent = Hex(p.accent);
    const ImVec4 accentDeep = Hex(p.accentDeep);
    const ImVec4 lavender = Hex(p.lavender);
    const ImVec4 accent2 = Hex(p.accent2);
    const ImVec4 danger = Hex(p.danger);
    const ImVec4 text = Hex(p.text);
    const ImVec4 textSecondary = Hex(p.textSecondary);
    const ImVec4 textDim = Hex(p.textDim);
    const ImVec4 bg = Hex(p.bg);
    const ImVec4 windowBg = Hex(p.windowBg);
    const ImVec4 panel = Hex(p.panel);
    const ImVec4 raised = Hex(p.raised);
    const ImVec4 frame = Hex(p.frame);
    const ImVec4 header = Hex(p.header);
    const ImVec4 border = Hex(p.border, p.borderAlpha);

    // Text — 4-level hierarchy (REDESIGN §4): primary / secondary /
    // dim / faint. Disabled text uses the dim level, not greyed-out noise.
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = textDim;
    // Windows / panels: solid colours per elevation step (gradient
    // simulation — see palette comment). App bg stays behind the window.
    c[ImGuiCol_WindowBg] = windowBg;
    c[ImGuiCol_ChildBg] = panel;
    c[ImGuiCol_PopupBg] = panel;
    c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    // Frames (inputs, combos) — recessed: darkest solid of the set.
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = ImVec4(accent.x, accent.y, accent.z, 0.18f);
    c[ImGuiCol_FrameBgActive] = Hex(p.accent, 0.25f);
    // Title bar: solid, slightly lifted from the window bg.
    c[ImGuiCol_TitleBg] = panel;
    c[ImGuiCol_TitleBgActive] = header;
    c[ImGuiCol_TitleBgCollapsed] = panel;
    c[ImGuiCol_MenuBarBg] = panel;
    // Scrollbar: accent-tinted grab on a dark track, big enough to drag.
    // (fix round 3, layout+warna: grab 0.55 -> 0.70 — di screenshot HP
    // konten yang terpotong di bawah ("Render..." setengah kelihatan)
    // nyaris tanpa indikasi scroll; grab yang lebih tegas menandai bahwa
    // tab bisa di-scroll. Hover/active tidak berubah.)
    c[ImGuiCol_ScrollbarBg] = Hex(p.bg, 1.0f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(accent.x, accent.y, accent.z, 0.70f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(accent.x, accent.y, accent.z, 0.80f);
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    // Checkboxes / radio: bright accent when on.
    c[ImGuiCol_CheckMark] = lavender;
    // (fix round 3, layout+warna — nilai slider tertulis DI DALAM frame
    // slider oleh ImGui, tepat di atas grab: teks terang di atas grab
    // aksen terang hanya 1,00-2,75:1 di 10 dari 12 preset (terukur
    // programatik, WCAG — lihat laporan workstream) — di screenshot HP
    // "5 / 10" separuh hilang di atas grab lavender. Grab digelapkan 50%
    // (teks/grab kini 3,58-11,27:1 di semua preset) supaya nilai tetap
    // terbaca di semua slider mentah (ESP / Tracer / demo); slider
    // Settings memindahkan nilai ke luar frame lewat Layout::SliderRowInt,
    // jadi ini jaring pengaman, bukan satu-satunya perbaikan. Grab aktif
    // lebih gelap lagi (60%) = state tekan. Trade-off yang dicatat:
    // grab/frame turun ke ~1,5:1 di Neon Bubbles + Retro Synthwave —
    // handle tetap terbaca sebagai blok di dalam frame yang kini
    // ber-border (FrameBorderSize di bawah), dan posisinya tetap jelas
    // dari letak bloknya.)
    c[ImGuiCol_SliderGrab] = Hex(Darken(p.accent, 0.50f));
    c[ImGuiCol_SliderGrabActive] = Hex(Darken(p.accent, 0.60f));
    // Buttons: raised card base, accent wash on hover, deep accent pressed.
    // Gold (accent2) is NOT a button fill — it stays a sparing highlight.
    // Fix round 2 (§14): hover/active washes thinned (0.35 -> 0.30,
    // 0.60 -> 0.50) — with bright accents (white #FFFFFF, yellow #FFEA00)
    // the old washes lifted the button so far toward the accent that the
    // theme text on top fell to ~3.0:1 (Clean Minimalist, Hacker Matrix).
    // Now >= 3.39:1 on every preset, hover feedback still visible.
    c[ImGuiCol_Button] = raised;
    c[ImGuiCol_ButtonHovered] = ImVec4(accent.x, accent.y, accent.z, 0.30f);
    c[ImGuiCol_ButtonActive] = ImVec4(accentDeep.x, accentDeep.y, accentDeep.z, 0.50f);
    // Headers (collapsing headers, selectable rows): header base, accent when active.
    // Fix round 2 (§14): same thinning (0.25 -> 0.20 hover, 0.45 -> 0.35
    // active) — green Matrix text on a green active header was 2.7:1.
    c[ImGuiCol_Header] = header;
    c[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.20f);
    c[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    // Separators / resize grips.
    c[ImGuiCol_Separator] = border;
    c[ImGuiCol_SeparatorHovered] = ImVec4(accent.x, accent.y, accent.z, 0.60f);
    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(accent.x, accent.y, accent.z, 0.60f);
    c[ImGuiCol_ResizeGripActive] = accent;
    // Tabs: inactive = panel, hover = accent tint, active = header lift.
    // (ImGui has no tab-underline colour slot; the gold "active underline"
    // from §4 is rendered by callers as a thin gold line under the tab
    // bar, not by the style — see Main.cpp tab-bar snippet in the report.)
    c[ImGuiCol_Tab] = panel;
    c[ImGuiCol_TabHovered] = ImVec4(accent.x, accent.y, accent.z, 0.30f);
    c[ImGuiCol_TabActive] = header;
    c[ImGuiCol_TabUnfocused] = panel;
    c[ImGuiCol_TabUnfocusedActive] = header;
    c[ImGuiCol_DockingPreview] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_DockingEmptyBg] = bg;
    // Tables / plots.
    c[ImGuiCol_TableHeaderBg] = header;
    c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = border;
    c[ImGuiCol_TableRowBg] = panel;
    c[ImGuiCol_TableRowBgAlt] = windowBg;
    c[ImGuiCol_PlotLines] = accent;
    c[ImGuiCol_PlotLinesHovered] = accent2;
    c[ImGuiCol_PlotHistogram] = accent;
    c[ImGuiCol_PlotHistogramHovered] = accent2;
    c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.30f); // fix round 2 (§14): was 0.35
    c[ImGuiCol_DragDropTarget] = accent2;
    c[ImGuiCol_NavHighlight] = accent;
    c[ImGuiCol_NavWindowingHighlight] = ImVec4(accent.x, accent.y, accent.z, 0.70f);
    c[ImGuiCol_NavWindowingDimBg] = ImVec4(0, 0, 0, 0.55f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
    // Keep danger available to callers via PushStyleColor; no global red tint.

    // Rounding: soft but not bubbly.
    style.WindowRounding = 8.0f;
    style.ChildRounding = 8.0f;
    style.FrameRounding = 8.0f;
    style.PopupRounding = 8.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 8.0f;
    style.TabRounding = 6.0f;
    // Border thickness (BUG 3, uji HP 30 Nov 14:09 WIB: border 1px
    // tidak kelihatan di layar HP). ScaleAllSizes() does NOT scale
    // border sizes (imgui.cpp), so these are final pixels: 3px window
    // border + an explicit same-colour rect drawn in Main.cpp
    // (draw_thread, right after Begin) double the effective opacity.
    style.WindowBorderSize = 3.0f;
    style.ChildBorderSize = 2.0f;
    style.PopupBorderSize = 2.0f;
    // (fix round 3, layout+warna: frame 0.0 -> 2.0 — kontras frame vs
    // windowBg terukur hanya 1,00-1,15:1 di SEMUA 12 preset, jadi field
    // input / combo / slider praktis tidak punya tepi yang terlihat: di
    // screenshot HP field "Model (ketik)" nyaris tak kelihatan dan frame
    // combo "Medium / Thinking" hanya samar. Border 2px warna aksen
    // (sama dengan Child/Popup, dan rasio border vs windowBg sudah
    // >= 3,0:1 di §14.3 kecuali dua pengecualian yang didokumentasikan)
    // memberi tiap kontrol tepi yang jelas tanpa mengubah warna isi.
    // Hacker Matrix tetap tanpa border (borderAlpha 0.0 — by design).)
    style.FrameBorderSize = 2.0f;
    style.TabBorderSize = 0.0f;

    // Base spacing (scaled later by ApplyTouchSizing / ScaleAllSizes).
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(12.0f, 8.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.ScrollbarSize = 22.0f;
    style.GrabMinSize = 18.0f;

    (void)danger; // used by callers for destructive buttons via PushStyleColor
    (void)textSecondary; // 2nd text level: callers use it via PushStyleColor
}

void ApplyTouchSizing(ImGuiStyle &style)
{
    // Guarantee touch-sized controls in final (post-scale) pixels.
    // Font is now sized from the screen width (ImGui.cpp: ~28-44px), so
    // FramePadding.y >= 10 keeps a one-line button at roughly
    // font + 2*10 px tall; on smaller scales this floor keeps targets
    // tappable (~44dp equivalent and up). This runs AFTER ScaleAllSizes,
    // so it only raises values that scaling shrank too far — it must not
    // re-apply a second blanket 2x scale (REDESIGN §2).
    if (style.FramePadding.y < 10.0f)
        style.FramePadding.y = 10.0f;
    if (style.FramePadding.x < 12.0f)
        style.FramePadding.x = 12.0f;
    if (style.ScrollbarSize < 24.0f)
        style.ScrollbarSize = 24.0f;
    if (style.GrabMinSize < 20.0f)
        style.GrabMinSize = 20.0f;
    if (style.ItemSpacing.y < 8.0f)
        style.ItemSpacing.y = 8.0f;
}
} // namespace Theme
