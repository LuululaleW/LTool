#pragma once

// Icons.h — Libtool 1.0-dev (REDESIGN §7)
//
// Custom tab & button icons, drawn as ImGui draw-list primitives —
// one consistent style, no emoji, no icon font, no stock pack:
//   * stroke ~1.8 px at 24 px icon size (scales with `size`)
//   * round caps and joins (a small filled dot under every stroke
//     end / joint, because ImDrawList lines have square ends)
//   * `col`    = main stroke color (theme purple / white)
//   * `accent` = small gold detail — used ONLY on ESP (pupil dot),
//     Generator (star), Lua (star) and AI Agent (center node).
//     Every other icon is drawn in `col` alone.
//   * viewBox 24x24: `pos` is the TOP-LEFT corner of the icon box,
//     `size` is the side length in pixels.
//
// API: one function per icon (see the example in the task brief):
//   void Icons::DrawTools(ImDrawList* dl, ImVec2 pos, float size,
//                         ImU32 col, ImU32 accent);
// plus DrawTabIcon() for the tab bar (dispatches on Tab) and
// StrokeWidth() for callers that draw matching strokes themselves.
//
// CMake: add Menu/Icons.cpp to LOCAL_SRC_FILES in CMakeLists.txt
// (NOT done here — CMakeLists.txt is outside this task's edit list;
// the parent integrates it).
//
// Usage example (Main.cpp tab bar — parent integrates):
//   ImDrawList *dl = ImGui::GetWindowDrawList();
//   ImVec2 p = ImGui::GetCursorScreenPos();
//   Icons::DrawTools(dl, p, 20.0f, IM_COL32(155, 127, 240, 255),
//                    IM_COL32(255, 212, 121, 255));
//   ImGui::Dummy(ImVec2(20.0f, 20.0f)); ImGui::SameLine();
//   ImGui::Text("Tools");

#include "imgui/imgui.h"

namespace Icons
{

// Stroke width for an icon of `size` px (1.8 px at 24 px, linear).
float StrokeWidth(float size);

// Tab icons (REDESIGN §7 set).
void DrawTools(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawDumper(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawEsp(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawGenerator(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawLua(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawAiAgent(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawSettings(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawTracer(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
// J6 (SWEEP): ikon sendiri untuk tab Analisis (dulu memakai ikon Tools).
void DrawAnalisis(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
// E20 (SWEEP): ikon stopwatch untuk tab Speed di sidebar.
void DrawSpeed(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);

// Small button icons (same style).
void DrawSearch(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawPlay(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawPlus(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);
void DrawClose(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);

enum class Tab
{
    Tools,
    Dumper,
    Esp,
    Generator,
    Lua,
    AiAgent,
    Settings,
    Tracer,
    Speed,
    Analisis
};

// Tab-bar dispatcher — one call per tab, keeps Main.cpp short.
void DrawTabIcon(Tab tab, ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent);

} // namespace Icons
