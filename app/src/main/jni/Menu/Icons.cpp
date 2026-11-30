// Icons.cpp — Libtool 1.0-dev (REDESIGN §7)
//
// Custom icons as ImGui draw-list primitives. See Icons.h for the
// style contract (stroke ~1.8 px @ 24 px, round caps/joins, gold
// accent only as a small dot/star on ESP / Generator / Lua / AI).
//
// All geometry is authored in a 24x24 viewBox and mapped to
// (pos, size) by At(). Angles are radians, 0 = +x, positive =
// clockwise (ImGui y grows downwards).

#include "Menu/Icons.h"

#include <cmath>
#include <vector>

namespace Icons
{
namespace
{

// IM_PI lives in imgui_internal.h (not included here) — local constant.
constexpr float kPi = 3.14159265358979323846f;

// Map a viewBox point (0..24) into screen space.
ImVec2 At(ImVec2 pos, float size, float x, float y)
{
    float s = size / 24.0f;
    return ImVec2(pos.x + x * s, pos.y + y * s);
}

// Line with round caps (ImDrawList lines have square ends — a filled
// dot of radius th/2 at each end fakes a round cap).
void Line(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 col, float th)
{
    dl->AddLine(a, b, col, th);
    dl->AddCircleFilled(a, th * 0.5f, col, 8);
    dl->AddCircleFilled(b, th * 0.5f, col, 8);
}

// Polyline with round joins (filled dot at every vertex).
void Poly(ImDrawList *dl, const ImVec2 *pts, int n, ImU32 col, float th, bool closed = false)
{
    if (n < 2)
        return;
    dl->AddPolyline(pts, n, col, closed ? ImDrawFlags_Closed : ImDrawFlags_None, th);
    for (int i = 0; i < n; i++)
        dl->AddCircleFilled(pts[i], th * 0.5f, col, 8);
}

// Ellipse (or arc of one) as a polyline. Angles in radians, 0 = +x,
// positive = clockwise. a0..a1 going the short way unless the caller
// passes a range that wraps.
void EllipseArc(ImDrawList *dl, ImVec2 pos, float size, ImVec2 c, float rx, float ry, float a0, float a1,
                ImU32 col, float th, bool closed = false)
{
    const int segs = 28;
    std::vector<ImVec2> pts;
    pts.reserve(segs + 1);
    for (int i = 0; i <= segs; i++)
    {
        float a = a0 + (a1 - a0) * (float)i / (float)segs;
        pts.push_back(At(pos, size, c.x + rx * std::cos(a), c.y + ry * std::sin(a)));
    }
    Poly(dl, pts.data(), (int)pts.size(), col, th, closed);
}

// 4-point sparkle (plus with equal arms) — the "star" accent.
void Sparkle(ImDrawList *dl, ImVec2 pos, float size, ImVec2 c, float r, ImU32 col, float th)
{
    Line(dl, At(pos, size, c.x, c.y - r), At(pos, size, c.x, c.y + r), col, th);
    Line(dl, At(pos, size, c.x - r, c.y), At(pos, size, c.x + r, c.y), col, th);
}

} // namespace

float StrokeWidth(float size) { return 1.8f * size / 24.0f; }

// --- Tab icons ----------------------------------------------------

void DrawTools(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    // Open-end wrench: jaw = ~300 deg arc open to the top-right,
    // handle = diagonal line. Jaw center (9,9) r 5, opening at -45 deg.
    const float th = StrokeWidth(size);
    const float aGap = -kPi / 4.0f; // opening direction (top-right)
    const float a0 = aGap + 0.55f;    // jaw lips stop just short of the gap
    const float a1 = aGap + 2.0f * kPi - 0.55f;
    EllipseArc(dl, pos, size, ImVec2(9.0f, 9.0f), 5.0f, 5.0f, a0, a1, col, th);
    Line(dl, At(pos, size, 12.4f, 12.4f), At(pos, size, 20.0f, 20.0f), col, th);
}

void DrawDumper(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    // Stacked database: top ellipse + two lower arcs + side walls.
    const float th = StrokeWidth(size);
    EllipseArc(dl, pos, size, ImVec2(12.0f, 6.0f), 7.0f, 2.6f, 0.0f, 2.0f * kPi, col, th, true);
    // Lower half of the middle / bottom ellipses (0..PI sweeps +y = down).
    EllipseArc(dl, pos, size, ImVec2(12.0f, 12.0f), 7.0f, 2.6f, 0.0f, kPi, col, th);
    EllipseArc(dl, pos, size, ImVec2(12.0f, 18.0f), 7.0f, 2.6f, 0.0f, kPi, col, th);
    Line(dl, At(pos, size, 5.0f, 6.0f), At(pos, size, 5.0f, 18.0f), col, th);
    Line(dl, At(pos, size, 19.0f, 6.0f), At(pos, size, 19.0f, 18.0f), col, th);
}

void DrawEsp(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    // Eye: two cubic beziers (almond) + iris ring + gold pupil dot.
    const float th = StrokeWidth(size);
    dl->AddBezierCubic(At(pos, size, 3.0f, 12.0f), At(pos, size, 7.5f, 5.0f), At(pos, size, 16.5f, 5.0f),
                       At(pos, size, 21.0f, 12.0f), col, th, 24);
    dl->AddBezierCubic(At(pos, size, 21.0f, 12.0f), At(pos, size, 16.5f, 19.0f), At(pos, size, 7.5f, 19.0f),
                       At(pos, size, 3.0f, 12.0f), col, th, 24);
    dl->AddCircleFilled(At(pos, size, 3.0f, 12.0f), th * 0.5f, col, 8);
    dl->AddCircleFilled(At(pos, size, 21.0f, 12.0f), th * 0.5f, col, 8);
    dl->AddCircle(At(pos, size, 12.0f, 12.0f), 3.4f * size / 24.0f, col, 24, th);
    dl->AddCircleFilled(At(pos, size, 12.0f, 12.0f), 1.1f * size / 24.0f, accent, 12);
}

void DrawGenerator(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    // Magic wand: diagonal stick + gold 4-point star at the tip,
    // one small sparkle mid-way in the main color.
    const float th = StrokeWidth(size);
    Line(dl, At(pos, size, 4.5f, 19.5f), At(pos, size, 15.5f, 8.5f), col, th);
    Sparkle(dl, pos, size, ImVec2(18.5f, 5.5f), 3.2f, accent, th);
    Sparkle(dl, pos, size, ImVec2(7.5f, 9.0f), 1.8f, col, th * 0.8f);
}

void DrawLua(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    // Crescent moon: outer arc (left side) + inner arc back, closed
    // outline; gold 4-point star to the upper right.
    const float th = StrokeWidth(size);
    // Outer arc: center (10.5,12) r 7, from 115 deg to 245 deg
    // (through 180 deg = the left side). Inner arc: center (14.8,12)
    // r 6.2, back from 245 deg to 115 deg.
    const float a0 = 115.0f * kPi / 180.0f;
    const float a1 = 245.0f * kPi / 180.0f;
    std::vector<ImVec2> pts;
    const int segs = 20;
    for (int i = 0; i <= segs; i++)
    {
        float a = a0 + (a1 - a0) * (float)i / (float)segs;
        pts.push_back(At(pos, size, 10.5f + 7.0f * std::cos(a), 12.0f + 7.0f * std::sin(a)));
    }
    for (int i = 0; i <= segs; i++)
    {
        float a = a1 + (a0 - a1) * (float)i / (float)segs;
        pts.push_back(At(pos, size, 14.8f + 6.2f * std::cos(a), 12.0f + 6.2f * std::sin(a)));
    }
    Poly(dl, pts.data(), (int)pts.size(), col, th, true);
    Sparkle(dl, pos, size, ImVec2(18.5f, 6.0f), 2.6f, accent, th);
}

void DrawAiAgent(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    // Chip: rounded square + inner square + 3 pins per side
    // + gold node dot in the center.
    const float th = StrokeWidth(size);
    const float s = size / 24.0f;
    dl->AddRect(At(pos, size, 6.0f, 6.0f), At(pos, size, 18.0f, 18.0f), col, 2.0f * s, ImDrawFlags_None, th);
    dl->AddRect(At(pos, size, 9.5f, 9.5f), At(pos, size, 14.5f, 14.5f), col, 1.0f * s, ImDrawFlags_None, th);
    for (float p : {9.0f, 12.0f, 15.0f})
    {
        Line(dl, At(pos, size, p, 6.0f), At(pos, size, p, 3.5f), col, th);
        Line(dl, At(pos, size, p, 18.0f), At(pos, size, p, 20.5f), col, th);
        Line(dl, At(pos, size, 6.0f, p), At(pos, size, 3.5f, p), col, th);
        Line(dl, At(pos, size, 18.0f, p), At(pos, size, 20.5f, p), col, th);
    }
    dl->AddCircleFilled(At(pos, size, 12.0f, 12.0f), 1.1f * s, accent, 12);
}

void DrawSettings(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    // Gear: outer ring + inner ring + 8 teeth (radial lines).
    const float th = StrokeWidth(size);
    const float s = size / 24.0f;
    dl->AddCircle(At(pos, size, 12.0f, 12.0f), 6.4f * s, col, 32, th);
    dl->AddCircle(At(pos, size, 12.0f, 12.0f), 2.8f * s, col, 24, th);
    for (int i = 0; i < 8; i++)
    {
        float a = (float)i * kPi / 4.0f;
        float ca = std::cos(a), sa = std::sin(a);
        Line(dl, At(pos, size, 12.0f + 6.4f * ca, 12.0f + 6.4f * sa),
             At(pos, size, 12.0f + 8.6f * ca, 12.0f + 8.6f * sa), col, th);
    }
}

void DrawTracer(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    // Pulse / heartbeat line with round joins.
    const float th = StrokeWidth(size);
    const ImVec2 pts[] = {At(pos, size, 3.0f, 12.0f), At(pos, size, 8.0f, 12.0f),
                          At(pos, size, 10.5f, 6.0f), At(pos, size, 13.0f, 18.0f),
                          At(pos, size, 15.5f, 9.0f), At(pos, size, 17.5f, 12.0f),
                          At(pos, size, 21.0f, 12.0f)};
    Poly(dl, pts, 7, col, th);
}

// J6 (SWEEP): bar chart — tiga batang naik + titik aksen emas.
void DrawAnalisis(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    const float th = StrokeWidth(size);
    Line(dl, At(pos, size, 5.0f, 19.0f), At(pos, size, 5.0f, 14.0f), col, th);
    Line(dl, At(pos, size, 12.0f, 19.0f), At(pos, size, 12.0f, 9.0f), col, th);
    Line(dl, At(pos, size, 19.0f, 19.0f), At(pos, size, 19.0f, 5.0f), col, th);
    dl->AddCircleFilled(At(pos, size, 19.0f, 5.0f), th * 0.9f, accent, 8);
}

// E20 (SWEEP): stopwatch — lingkaran + jarum + tombol atas.
void DrawSpeed(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    const float th = StrokeWidth(size);
    const ImVec2 c = At(pos, size, 12.0f, 13.5f);
    const float r = 8.0f * size / 24.0f;
    dl->AddCircle(c, r, col, 24, th);
    Line(dl, c, At(pos, size, 12.0f, 7.5f), col, th);
    Line(dl, c, At(pos, size, 16.5f, 16.0f), col, th);
    Line(dl, At(pos, size, 10.0f, 3.5f), At(pos, size, 14.0f, 3.5f), col, th);
}

// --- Small button icons -------------------------------------------

void DrawSearch(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    const float th = StrokeWidth(size);
    dl->AddCircle(At(pos, size, 10.5f, 10.5f), 6.0f * size / 24.0f, col, 28, th);
    Line(dl, At(pos, size, 15.0f, 15.0f), At(pos, size, 20.0f, 20.0f), col, th);
}

void DrawPlay(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    const float th = StrokeWidth(size);
    const ImVec2 pts[] = {At(pos, size, 8.0f, 5.5f), At(pos, size, 8.0f, 18.5f), At(pos, size, 19.0f, 12.0f)};
    Poly(dl, pts, 3, col, th, true);
}

void DrawPlus(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    const float th = StrokeWidth(size);
    Line(dl, At(pos, size, 12.0f, 5.5f), At(pos, size, 12.0f, 18.5f), col, th);
    Line(dl, At(pos, size, 5.5f, 12.0f), At(pos, size, 18.5f, 12.0f), col, th);
}

void DrawClose(ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 /*accent*/)
{
    const float th = StrokeWidth(size);
    Line(dl, At(pos, size, 7.0f, 7.0f), At(pos, size, 17.0f, 17.0f), col, th);
    Line(dl, At(pos, size, 17.0f, 7.0f), At(pos, size, 7.0f, 17.0f), col, th);
}

void DrawTabIcon(Tab tab, ImDrawList *dl, ImVec2 pos, float size, ImU32 col, ImU32 accent)
{
    switch (tab)
    {
    case Tab::Tools: DrawTools(dl, pos, size, col, accent); break;
    case Tab::Dumper: DrawDumper(dl, pos, size, col, accent); break;
    case Tab::Esp: DrawEsp(dl, pos, size, col, accent); break;
    case Tab::Generator: DrawGenerator(dl, pos, size, col, accent); break;
    case Tab::Lua: DrawLua(dl, pos, size, col, accent); break;
    case Tab::AiAgent: DrawAiAgent(dl, pos, size, col, accent); break;
    case Tab::Settings: DrawSettings(dl, pos, size, col, accent); break;
    case Tab::Tracer: DrawTracer(dl, pos, size, col, accent); break;
    case Tab::Speed: DrawSpeed(dl, pos, size, col, accent); break;
    case Tab::Analisis: DrawAnalisis(dl, pos, size, col, accent); break;
    }
}

} // namespace Icons
