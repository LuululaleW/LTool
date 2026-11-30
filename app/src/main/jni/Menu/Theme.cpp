#include "Menu/Theme.h"

#include <cstdint>

namespace Theme
{
const char *kPresetNames[(int)Preset::Count] = {
    "Graphite Gold",
    "Midnight Emerald",
    "Ember Slate",
};

namespace
{
// Hex helper: 0xRRGGBB (+ optional alpha) -> ImVec4 in linear-ish sRGB space.
ImVec4 Hex(uint32_t rgb, float alpha = 1.0f)
{
    return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, alpha);
}

struct Palette
{
    uint32_t bg;        // window background
    uint32_t panel;     // child / popup / menu background
    uint32_t frame;     // input fields, frames
    uint32_t accent;    // primary accent (buttons, highlights)
    uint32_t accent2;   // secondary accent (gold: titles, favourites)
    uint32_t danger;    // destructive actions
    uint32_t text;      // primary text
    uint32_t muted;     // secondary / disabled text
    uint32_t border;    // window / frame borders
    uint32_t header;    // header / tab base
    uint32_t scrollbar; // scrollbar grab base
};

constexpr Palette kGraphiteGold = {
    0x0D1117, // bg
    0x161B22, // panel
    0x1F2733, // frame
    0x2EE6A8, // accent emerald
    0xFFD479, // accent2 gold
    0xFF5C5C, // danger
    0xE6EDF3, // text
    0x8B949E, // muted
    0x2A3340, // border
    0x1C2530, // header
    0x2EE6A8, // scrollbar
};

constexpr Palette kMidnightEmerald = {
    0x070D16, // bg (deeper blue-black)
    0x0E1A26, // panel
    0x16283A, // frame
    0x2EE6A8, // accent emerald
    0xFFD479, // accent2 gold
    0xFF5C5C, // danger
    0xE6EDF3, // text
    0x7E93A8, // muted
    0x1E3448, // border
    0x122334, // header
    0x2EE6A8, // scrollbar
};

constexpr Palette kEmberSlate = {
    0x141210, // bg (warm slate)
    0x1E1B17, // panel
    0x2B2620, // frame
    0xFFD479, // accent gold-led
    0x2EE6A8, // accent2 emerald
    0xFF6B4A, // danger ember
    0xF2EDE6, // text
    0x9A8F83, // muted
    0x3A322A, // border
    0x282219, // header
    0xFFD479, // scrollbar
};

Palette PaletteFor(Preset preset)
{
    switch (preset)
    {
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

void Apply(ImGuiStyle &style, Preset preset)
{
    const Palette p = PaletteFor(preset);
    ImVec4 *c = style.Colors;

    const ImVec4 accent = Hex(p.accent);
    const ImVec4 accent2 = Hex(p.accent2);
    const ImVec4 danger = Hex(p.danger);
    const ImVec4 text = Hex(p.text);
    const ImVec4 muted = Hex(p.muted);
    const ImVec4 bg = Hex(p.bg);
    const ImVec4 panel = Hex(p.panel);
    const ImVec4 frame = Hex(p.frame);
    const ImVec4 header = Hex(p.header);
    const ImVec4 border = Hex(p.border);

    // Text
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = muted;
    // Windows / panels: flat solid colours, no gradient, no translucency tricks.
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = panel;
    c[ImGuiCol_PopupBg] = panel;
    c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    // Frames (inputs, combos)
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = ImVec4(accent.x, accent.y, accent.z, 0.18f);
    c[ImGuiCol_FrameBgActive] = Hex(p.accent, 0.25f);
    // Title bar: solid, slightly lifted from the window bg.
    c[ImGuiCol_TitleBg] = panel;
    c[ImGuiCol_TitleBgActive] = header;
    c[ImGuiCol_TitleBgCollapsed] = panel;
    c[ImGuiCol_MenuBarBg] = panel;
    // Scrollbar: accent-tinted grab on a dark track, big enough to drag.
    c[ImGuiCol_ScrollbarBg] = Hex(p.bg, 1.0f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(accent.x, accent.y, accent.z, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(accent.x, accent.y, accent.z, 0.80f);
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    // Checkboxes / radio: accent when on.
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = accent2;
    // Buttons: dark frame, accent on hover, stronger accent when pressed.
    c[ImGuiCol_Button] = frame;
    c[ImGuiCol_ButtonHovered] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_ButtonActive] = ImVec4(accent.x, accent.y, accent.z, 0.60f);
    // Headers (collapsing headers, selectable rows): header base, accent when active.
    c[ImGuiCol_Header] = header;
    c[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.25f);
    c[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.45f);
    // Separators / resize grips.
    c[ImGuiCol_Separator] = border;
    c[ImGuiCol_SeparatorHovered] = ImVec4(accent.x, accent.y, accent.z, 0.60f);
    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(accent.x, accent.y, accent.z, 0.60f);
    c[ImGuiCol_ResizeGripActive] = accent;
    // Tabs: inactive = panel, hover = accent tint, active = accent underline feel.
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
    c[ImGuiCol_TableRowBgAlt] = bg;
    c[ImGuiCol_PlotLines] = accent;
    c[ImGuiCol_PlotLinesHovered] = accent2;
    c[ImGuiCol_PlotHistogram] = accent;
    c[ImGuiCol_PlotHistogramHovered] = accent2;
    c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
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
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;

    // Base spacing (scaled later by ApplyTouchSizing / ScaleAllSizes).
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(12.0f, 8.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.ScrollbarSize = 22.0f;
    style.GrabMinSize = 18.0f;

    (void)danger; // used by callers for destructive buttons via PushStyleColor
}

void ApplyTouchSizing(ImGuiStyle &style)
{
    // Guarantee touch-sized controls in final (post-scale) pixels.
    // At the default scale the font is ~40px, so FramePadding.y >= 10 keeps
    // a one-line button at roughly 40 + 2*10 = 60px tall; on smaller scales
    // this floor keeps targets tappable (~44dp equivalent and up).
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
