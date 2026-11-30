#pragma once

#include "imgui/imgui.h"

// Dark premium themes for the Libtool menu.
// No generic purple-blue gradients, no heavy glassmorphism:
// flat solid panels, one accent colour per preset, gold as secondary accent.
namespace Theme
{
enum class Preset
{
    GraphiteGold = 0,   // default: #0D1117 bg, emerald accent, gold secondary
    MidnightEmerald = 1, // deeper blue-black bg, emerald-led
    EmberSlate = 2,      // warm slate bg, gold-led with ember danger
    Count = 3,
};

extern const char *kPresetNames[(int)Preset::Count];

// Apply colours + rounding + spacing for a preset to a style object.
// Does NOT touch font scale; callers scale afterwards (see ApplyTouchSizing).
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
