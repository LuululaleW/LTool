#include "Menu/AnimatedBg.h"

#include <cmath>
#include <cstdint>
#include <vector>

// Animated background — ImGui port of NetView (see AnimatedBg.h).
// Premium upgrades over the Java reference (REDESIGN §10, user 30 Nov
// 11:36 WIB — "diperbagus lagi jadi premium, bukan dipakai apa adanya"):
//   1. SMOOTH TRANSITIONS: the effective accent/background colours ease
//      toward their targets (~0.3 s exponential smoothing) instead of
//      jumping instantly when the theme changes; the whole background
//      fades in over ~0.6 s (smoothstep) after a style/density change.
//   2. EASING, NOT STEPS: border pulse / comet use smooth sine curves,
//      particle drift uses sine modulation, lightning fades linearly per
//      second (frame-rate independent) instead of per-frame steps.
//   3. LAYERED LOOK: the background is a vertical gradient (bg top ->
//      near-black bottom, like NetView's rebuildBgColors) + a drifting
//      radial aurora glow under the particles, so it reads as depth,
//      not one flat colour.
//   4. CONSISTENT LANGUAGE: every style shares the same bg gradient,
//      the same aurora, the same colour-resolution rule (Rainbow /
//      Accent / Custom) and the same speed/density/glow scales, so
//      switching styles never changes the visual language.
//   5. CLEAN CODE: no unused NetView baggage (no Handler loop, no
//      SweepGradient, no shadow layers, no clip paths); one particle
//      pool shared by Plexus/Bubbles, time-driven styles need no state.

namespace AnimatedBg
{
const char *kStyleNames[(int)Style::Count] = {
    "Plexus", "Matrix", "Bubbles", "Clean", "Hex", "Synth", "Lightning",
};
const char *kColorModeNames[(int)ColorMode::Count] = {
    "Rainbow", "Accent", "Custom",
};
const char *kBorderStyleNames[(int)BorderStyle::Count] = {
    "Static", "RGB", "Pulse", "Comet", "Gradient", "None",
};

Config g_config;

namespace
{
constexpr float kPi = 3.14159265358979323846f;

float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// Smoothstep easing (0->1 with zero slope at both ends) — used for the
// fade-in so the background never pops in.
float Smooth01(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

ImVec4 Hex(uint32_t rgb, float alpha = 1.0f)
{
    return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                  (rgb & 0xFF) / 255.0f, alpha);
}

ImU32 ToU32(const ImVec4 &c) { return ImGui::ColorConvertFloat4ToU32(c); }

// Small deterministic RNG (xorshift32) — no rand()/srand() globals.
uint32_t g_rngState = 0x9E3779B9u;
uint32_t RandU32()
{
    uint32_t x = g_rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rngState = x;
    return x;
}
float RandFloat() { return (RandU32() & 0xFFFFFFu) / 16777216.0f; } // [0,1)
float RandRange(float lo, float hi) { return lo + RandFloat() * (hi - lo); }

// ---- shared state -------------------------------------------------------
struct Particle
{
    ImVec2 pos;
    ImVec2 vel;
    float size = 3.0f;  // 2..6 (NetView)
    float phase = 0.0f; // sine-modulation phase
};
std::vector<Particle> g_particles;
Style g_initStyle = Style::Plexus;
int g_initDensity = -1;
float g_initW = 0.0f, g_initH = 0.0f;
float g_fadeStart = 0.0f; // ImGui time of the last (re)seed, for fade-in

// Matrix rain columns (NetView: colY / colSpd, one per column).
std::vector<float> g_colY, g_colSpd;
int g_matrixCols = 0;

struct Bolt
{
    std::vector<ImVec2> mainPath;
    std::vector<ImVec2> branchPath;
    float alpha = 255.0f;
    float fadeSpeed = 15.0f; // alpha units per second (x60 at 60 fps)
};
std::vector<Bolt> g_bolts;

// Smoothed colours — eased toward their targets every frame so a theme
// switch cross-fades instead of snapping (NetView snaps instantly).
ImVec4 g_smoothAccent = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
ImVec4 g_smoothBg = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
bool g_smoothInit = false;

int NumDots()
{
    // NetView.setDensity(): numDots = clamp(density * 1.2, 25, 150).
    // BUG 1: density comes from tool_conf.json (never clamped on load)
    // as well as the slider — clamp the input first so a corrupt value
    // can never push the count (or the Hex/Matrix cell math) out of range.
    const float d = Clamp((float)g_config.density, 0.0f, 100.0f);
    int n = (int)(d * 1.2f);
    if (n < 25)
        n = 25;
    if (n > 150)
        n = 150;
    return n;
}
// BUG 1: speed/glow also come from unclamped config values — clamp the
// multipliers so a corrupt value can never make them 0 (dead animation),
// negative (reversed time) or huge (hue/alpha arithmetic blow-up).
float SpeedMul() { return Clamp(g_config.speed / 5.0f, 0.2f, 2.5f); } // NetView: speed/5, 0.2..2
float GlowMul() { return Clamp(g_config.glow / 4.0f, 0.0f, 2.5f); }   // NetView: glow/4, 0..2.5

// NetView.getSpinColor(): hue from the angle around the centre + time,
// S=0.62, V=0.88. Fix round 2 (REDESIGN §14): the reference used S=0.85,
// V=1.0 — full-saturation spectrum. On a dark menu that reads as neon
// green/magenta/cyan bubbles all at once (HP screenshots 14:09 WIB:
// "nabrak, sakit mata"). The muted spectrum below still cycles through
// hues, but no single particle ever hits full neon — the background stays
// behind the menu instead of fighting it.
ImVec4 SpinColor(float x, float y, float cx, float cy, float time)
{
    if (!std::isfinite(time))
        time = 0.0f;
    float angle = std::atan2(y - cy, x - cx) * 180.0f / kPi;
    if (angle < 0.0f)
        angle += 360.0f;
    // BUG 1: fmod() of a non-finite / huge value is NaN, and NaN hue
    // into ColorConvertHSVtoRGB produces NaN colour components that
    // flow into draw-list vertices. Clamp the hue into [0,1).
    float hue = std::fmod(angle + time * 50.0f * SpeedMul(), 360.0f) / 360.0f;
    if (!std::isfinite(hue) || hue < 0.0f)
        hue = 0.0f;
    if (hue >= 1.0f)
        hue = 0.999f;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    ImGui::ColorConvertHSVtoRGB(hue, 0.62f, 0.88f, r, g, b); // §14: was S=0.85, V=1.0
    return ImVec4(r, g, b, 1.0f);
}

// Resolve the working colour for a point, following Config::colorMode.
ImVec4 ColorFor(float x, float y, float cx, float cy, float time)
{
    switch (g_config.colorMode)
    {
    case ColorMode::Rainbow:
        return SpinColor(x, y, cx, cy, time);
    case ColorMode::Custom:
        return g_config.customColor;
    case ColorMode::Accent:
    default:
        return g_smoothAccent;
    }
}

void SeedParticles(const ImVec2 &min, const ImVec2 &max)
{
    // BUG 1: never seed from a degenerate rect — RandRange(min, max)
    // with max < min (or NaN bounds) would plant NaN positions that
    // every later particle draw consumes.
    const float w = max.x - min.x, h = max.y - min.y;
    if (!(w > 0.0f) || !(h > 0.0f) || !std::isfinite(w) || !std::isfinite(h))
        return;
    const int n = NumDots();
    g_particles.assign((size_t)n, Particle());
    for (int i = 0; i < n; i++)
    {
        Particle &p = g_particles[(size_t)i];
        p.pos = ImVec2(RandRange(min.x, max.x), RandRange(min.y, max.y));
        p.vel = ImVec2(RandRange(-1.0f, 1.0f), RandRange(-1.0f, 1.0f));
        p.size = 2.0f + RandFloat() * 4.0f;
        p.phase = RandFloat() * 2.0f * kPi;
    }
    g_initStyle = g_config.style;
    g_initDensity = g_config.density;
    g_initW = max.x - min.x;
    g_initH = max.y - min.y;
    g_fadeStart = (float)ImGui::GetTime();
    g_colY.clear();
    g_colSpd.clear();
    g_matrixCols = 0;
    g_bolts.clear();
}

// Drifting aurora glow (NetView draws one RadialGradient that wanders
// around the centre). ImGui has no radial gradient fill, so the glow is
// approximated by concentric filled circles with quadratically falling
// alpha — the same visual, without a shader.
void DrawAurora(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
                float time, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    const float ax = cx + std::sin(time * 0.35f * SpeedMul()) * w * 0.30f;
    const float ay = cy + std::cos(time * 0.28f * SpeedMul()) * h * 0.30f;
    const ImVec4 aColor = ColorFor(ax, ay, cx, cy, time);
    const float radius = (w > h ? w : h) * 0.65f;
    // BUG 1: degenerate rect (w/h <= 0 or non-finite) would draw a
    // zero/NaN-radius glow. Draw() already guards, but never trust a
    // single choke point for a per-frame draw call.
    if (!(radius > 0.0f) || !std::isfinite(radius))
        return;
    const float aAlpha = 18.0f * Clamp(GlowMul(), 0.2f, 1.5f) * fade; // §14: was 25.0f — the aurora disc (huge magenta halo in the HP screenshots) dominated the screen at glow 5
    if (aAlpha < 0.5f)
        return;
    // 10 rings, alpha ~ (1 - r/R)^2 — smooth falloff, no hard edge.
    const int rings = 10;
    for (int i = rings; i >= 1; i--)
    {
        const float t = (float)i / (float)rings;
        const float a = aAlpha * (1.0f - t) * (1.0f - t);
        draw->AddCircleFilled(ImVec2(ax, ay), radius * t,
                              ToU32(ImVec4(aColor.x, aColor.y, aColor.z, a / 255.0f)), 48);
    }
}

// ---- per-style particle update (NetView.updatePositions) -----------------
void UpdateParticles(const ImVec2 &min, const ImVec2 &max, float time,
                     float dt, const ImVec2 &pointer)
{
    if (g_config.style != Style::Plexus && g_config.style != Style::Bubbles)
        return;
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    const float speedMul = SpeedMul();
    // Touch repulsion radius, scaled to the screen (NetView: fixed 250px
    // in a 1000px space).
    const float repelR = 250.0f * Clamp((w < h ? w : h) / 1000.0f, 0.4f, 1.5f);
    for (size_t i = 0; i < g_particles.size(); i++)
    {
        Particle &p = g_particles[i];
        if (pointer.x >= 0.0f)
        {
            const float dx = p.pos.x - pointer.x, dy = p.pos.y - pointer.y;
            const float distSq = dx * dx + dy * dy;
            if (distSq < repelR * repelR && distSq > 0.01f)
            {
                const float dist = std::sqrt(distSq);
                const float force = (repelR - dist) / repelR;
                p.pos.x += (dx / dist) * force * 20.0f;
                p.pos.y += (dy / dist) * force * 20.0f;
            }
        }
        if (g_config.style == Style::Bubbles)
        {
            p.pos.y -= (0.8f + p.size * 0.6f) * speedMul;
            p.pos.x += std::sin(time * 1.5f + p.phase) * 1.5f * speedMul;
            if (p.pos.y < min.y - 30.0f)
            {
                p.pos.y = max.y + 30.0f;
                p.pos.x = RandRange(min.x, max.x);
            }
            continue;
        }
        const float modX = std::sin(time + p.phase) * 0.8f;
        const float modY = std::cos(time + p.phase) * 0.8f;
        p.pos.x += (p.vel.x + modX) * speedMul;
        p.pos.y += (p.vel.y + modY) * speedMul;
        // Gentle pull toward the centre (NetView gravity 0.0008).
        p.pos.x += (cx - p.pos.x) * 0.0008f;
        p.pos.y += (cy - p.pos.y) * 0.0008f;
        if (p.pos.x < min.x || p.pos.x > max.x)
            p.vel.x = -p.vel.x;
        if (p.pos.y < min.y || p.pos.y > max.y)
            p.vel.y = -p.vel.y;
    }
    (void)dt;
}

void DrawPlexus(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
                float time, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    const float maxDist = 160.0f * Clamp((w < h ? w : h) / 720.0f, 0.6f, 1.4f);
    const float maxDistSq = maxDist * maxDist;
    const size_t n = g_particles.size();
    for (size_t i = 0; i < n; i++)
    {
        const ImVec4 pColor = ColorFor(g_particles[i].pos.x, g_particles[i].pos.y, cx, cy, time);
        for (size_t j = i + 1; j < n; j++)
        {
            const float dx = g_particles[i].pos.x - g_particles[j].pos.x;
            const float dy = g_particles[i].pos.y - g_particles[j].pos.y;
            const float dSq = dx * dx + dy * dy;
            if (dSq >= maxDistSq)
                continue;
            const float dist = std::sqrt(dSq);
            const float t = 1.0f - dist / maxDist;
            const int alpha = (int)(t * t * 150.0f * fade); // §14: was 190 — plexus lines were near-opaque neon
            if (alpha < 2)
                continue;
            draw->AddLine(g_particles[i].pos, g_particles[j].pos,
                          ToU32(ImVec4(pColor.x, pColor.y, pColor.z, alpha / 255.0f)),
                          1.2f + t * 3.0f);
            if (dist < maxDist * 0.4f)
            {
                const ImVec2 mid((g_particles[i].pos.x + g_particles[j].pos.x) * 0.5f,
                                 (g_particles[i].pos.y + g_particles[j].pos.y) * 0.5f);
                draw->AddCircleFilled(mid, 1.5f, IM_COL32(255, 255, 255, alpha));
            }
        }
    }
    for (size_t i = 0; i < n; i++)
    {
        const Particle &p = g_particles[i];
        const float pulse = std::sin(time * 2.4f * SpeedMul() + p.phase) * 0.4f + 1.0f;
        const ImVec4 c = ColorFor(p.pos.x, p.pos.y, cx, cy, time);
        draw->AddCircleFilled(p.pos, p.size * pulse,
                              ToU32(ImVec4(c.x, c.y, c.z, fade)), 16);
    }
}

void DrawBubbles(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
                 float time, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    for (size_t i = 0; i < g_particles.size(); i++)
    {
        const Particle &p = g_particles[i];
        const float r = 2.5f + p.size * 2.8f;
        // §14: fill was 60 + size/4.6*110 (max ~170) + outline +90 (max
        // 255, fully opaque ring) — bubbles rendered as solid neon balls.
        // Now max ~130 fill, outline +55, specular 120: translucent, not solid.
        const int alpha = (int)((50.0f + (p.size / 4.6f) * 80.0f) * fade);
        const ImVec4 c = ColorFor(p.pos.x, p.pos.y, cx, cy, time);
        draw->AddCircleFilled(p.pos, r, ToU32(ImVec4(c.x, c.y, c.z, alpha / 255.0f)), 24);
        draw->AddCircle(p.pos, r,
                        ToU32(ImVec4(c.x, c.y, c.z, Clamp(alpha + 55, 0, 255) / 255.0f)),
                        24, 1.5f);
        if (r > 4.0f)
        {
            // White specular arc + dot, like NetView's highlight.
            draw->PathArcTo(p.pos, r * 0.75f, 200.0f * kPi / 180.0f, 260.0f * kPi / 180.0f, 12);
            draw->PathStroke(IM_COL32(255, 255, 255, (int)(120 * fade)), false, r * 0.15f);
            draw->AddCircleFilled(ImVec2(p.pos.x - r * 0.4f, p.pos.y + r * 0.5f), r * 0.15f,
                                  IM_COL32(255, 255, 255, (int)(120 * fade)), 8);
        }
    }
}

void DrawHex(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
             float time, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    // BUG 1 (Hexagon Sci-Fi crash audit): the old grid math divided by
    // r / hexH with no guard and multiplied cols*rows as `int` — a
    // degenerate rect or an extreme size could divide by zero, overflow
    // the cell count, or spin the growth loop. Every step below is
    // guarded: finite positive rect, r clamped to [16,90], cell count
    // in double (no int overflow), growth loop iteration-bounded, and
    // the drawn grid hard-capped so a pathological size can never
    // queue an unbounded number of polylines in one frame.
    if (!(w > 0.0f) || !(h > 0.0f) || !std::isfinite(w) || !std::isfinite(h))
        return;
    if (!std::isfinite(time))
        time = 0.0f;
    if (!std::isfinite(fade))
        fade = 1.0f;
    // NetView: r = max(16, 52 - numDots * 0.3). Grow r if the grid would
    // exceed ~600 cells, so a tall phone screen stays cheap to draw.
    float r = 52.0f - (float)NumDots() * 0.3f;
    if (r < 16.0f)
        r = 16.0f;
    if (r > 90.0f)
        r = 90.0f;
    for (int guard = 0; guard < 32; guard++)
    {
        const float hexH = std::sqrt(3.0f) * r;
        if (!(hexH > 0.0f))
            return;
        const double cells = ((double)w / ((double)r * 1.5) + 2.0) *
                             ((double)h / (double)hexH + 2.0);
        if (cells <= 600.0 || r >= 90.0f)
            break;
        r *= 1.2f;
        if (r > 90.0f)
            r = 90.0f;
    }
    const float hexH = std::sqrt(3.0f) * r;
    if (!(hexH > 0.0f))
        return;
    // A3 (harness, fix round 2): clamp in double BEFORE casting — a 1e30
    // rect made (int)(w / r) overflow (UBSan float-cast-overflow).
    const double colsD = (double)w / ((double)r * 1.5) + 2.0;
    const double rowsD = (double)h / (double)hexH + 2.0;
    const int cols = colsD > 256.0 ? 256 : (colsD <= 0.0 ? 0 : (int)colsD);
    const int rows = rowsD > 256.0 ? 256 : (rowsD <= 0.0 ? 0 : (int)rowsD);
    if (cols <= 0 || rows <= 0)
        return;
    // Hard cap: real phone screens need at most ~30x60 cells at r=16;
    // anything above this is a degenerate size, draw a prefix, not all.
    const int drawCols = cols > 256 ? 256 : cols;
    const int drawRows = rows > 256 ? 256 : rows;
    ImVec2 hexPts[6];
    for (int c = 0; c < drawCols; c++)
    {
        for (int rw = 0; rw < drawRows; rw++)
        {
            const float hcx = min.x + c * r * 1.5f;
            const float hcy = min.y + rw * hexH + ((c % 2 == 0) ? 0.0f : hexH * 0.5f);
            const float scan = std::sin(time * 2.0f * SpeedMul() - (hcx + hcy) * 0.005f);
            const int alpha = (int)((25.0f + (scan * 0.5f + 0.5f) * 120.0f) * fade); // §14: was 30 + scan*160 (max 190)
            const ImVec4 col = ColorFor(hcx, hcy, cx, cy, time);
            for (int k = 0; k < 6; k++)
            {
                const double ang = kPi / 3.0 * k;
                hexPts[k] = ImVec2(hcx + (float)std::cos(ang) * r * 0.92f,
                                   hcy + (float)std::sin(ang) * r * 0.92f);
            }
            draw->AddPolyline(hexPts, 6, ToU32(ImVec4(col.x, col.y, col.z, alpha / 255.0f)),
                              ImDrawFlags_Closed, 1.5f);
            if (scan > 0.85f)
            {
                draw->AddConvexPolyFilled(hexPts, 6,
                                          ToU32(ImVec4(col.x, col.y, col.z, 80.0f / 255.0f * fade)));
                draw->AddCircleFilled(ImVec2(hcx, hcy), 2.5f,
                                      IM_COL32(255, 255, 255, (int)(150 * fade)), 8);
            }
        }
    }
}

// Matrix rain. NetView draws katakana + digits with a monospace font;
// the bundled font is Roboto (no katakana glyphs), so the rain uses the
// ASCII subset of NetView's MATRIX_CHARS that Roboto actually contains.
// Head character is bright white, the trail fades — same look, honest font.
void DrawMatrix(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
                float time, float fade)
{
    static const char kChars[] = "01XZ#$%*+23456789";
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    if (!(w > 0.0f) || !(h > 0.0f) || !std::isfinite(w) || !std::isfinite(h))
        return;
    const float cell = (40.0f - (float)NumDots() * 0.22f) < 16.0f
                           ? 16.0f
                           : (40.0f - (float)NumDots() * 0.22f);
    if (!(cell > 0.0f) || !std::isfinite(cell))
        return;
    // A2 (harness, fix round 2): clamp in float BEFORE casting — (int)(w/cell)
    // on a 1e30 rect overflows (UBSan float-cast-overflow).
    float colsF = w / cell;
    if (!(colsF > 0.0f))
        colsF = 4.0f;
    if (colsF > 512.0f)
        colsF = 512.0f;
    int cols = colsF < 4.0f ? 4 : (int)colsF;
    // BUG 1: index g_colY/g_colSpd only when their size REALLY equals
    // cols. The old check (g_matrixCols != cols || empty) assumed the
    // vectors could never be shorter than cols while non-empty — true
    // today, but one missed clear in SeedParticles would OOB here.
    if (g_matrixCols != cols || g_colY.empty() ||
        (int)g_colY.size() != cols || (int)g_colSpd.size() != cols)
    {
        g_matrixCols = cols;
        g_colY.assign((size_t)cols, 0.0f);
        g_colSpd.assign((size_t)cols, 0.0f);
        for (int i = 0; i < cols; i++)
        {
            g_colY[(size_t)i] = RandFloat() * h;
            g_colSpd[(size_t)i] = 4.0f + RandFloat() * 8.0f;
        }
    }
    ImFont *font = ImGui::GetFont();
    // BUG 1: GetFont() is null before the first NewFrame / if the font
    // atlas failed to build — AddText on a null font crashes. Matrix is
    // the only style that uses the font directly.
    if (font == nullptr)
        return;
    const float fontSize = cell * 0.9f;
    const ImVec4 base = (g_config.colorMode == ColorMode::Custom)
                            ? g_config.customColor
                            : (g_config.colorMode == ColorMode::Rainbow)
                                  ? SpinColor(cx, min.y, cx, cy, time)
                                  : g_smoothAccent;
    for (int c = 0; c < cols; c++)
    {
        const float x = min.x + c * cell + cell * 0.15f;
        const float head = g_colY[(size_t)c];
        for (int k = 0; k < 14; k++)
        {
            const float y = head - (float)k * cell;
            if (y < min.y - cell || y > max.y + cell)
                continue;
            // A1 (harness, fix round 2): hash MUST be computed in unsigned
            // arithmetic — `c * 73856093` overflowed signed int on a normal
            // 1080x2400 rect (c=30 already exceeds INT_MAX). Row index is
            // clamped first so (int)(y/cell) cannot overflow on huge rects.
            const float rowF = y / cell;
            const float rowClamped =
                !(rowF > -1.0e6f) ? -1.0e6f : (rowF > 1.0e6f ? 1.0e6f : rowF);
            uint32_t hash = ((uint32_t)c * 73856093u) ^
                            ((uint32_t)(int)rowClamped * 19349663u) ^
                            (uint32_t)(k == 0 ? (int)(time * 8.0f) : 0);
            const char ch = kChars[hash % (sizeof(kChars) - 1)];
            char buf[2] = {ch, '\0'};
            if (k == 0)
            {
                draw->AddText(font, fontSize, ImVec2(x, y),
                              IM_COL32(255, 255, 255, (int)(255 * fade)), buf);
            }
            else
            {
                const float a = (1.0f - (float)k / 14.0f) * fade;
                // Trail leans green-ward, like NetView's blend(color, GREEN, 0.4).
                const ImVec4 tc(Lerp(base.x, 0.0f, 0.4f), Lerp(base.y, 1.0f, 0.4f),
                                Lerp(base.z, 0.0f, 0.4f), a);
                draw->AddText(font, fontSize, ImVec2(x, y), ToU32(tc), buf);
            }
        }
        g_colY[(size_t)c] += g_colSpd[(size_t)c] * SpeedMul();
        if (head - 14.0f * cell > max.y)
        {
            g_colY[(size_t)c] = -RandFloat() * 300.0f;
            g_colSpd[(size_t)c] = 4.0f + RandFloat() * 8.0f;
        }
    }
}

void DrawSynth(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
               float time, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float horizon = min.y + h * 0.45f;
    const float cx = min.x + w * 0.5f;
    const ImVec4 centerColor = ColorFor(cx, horizon, cx, min.y + h * 0.5f, time);
    const ImVec4 bg = g_smoothBg;

    // Horizon glow band (vertical gradient strip).
    const int bandA = (int)(110.0f * Clamp(GlowMul(), 0.2f, 1.5f) * fade);
    draw->AddRectFilledMultiColor(
        ImVec2(min.x, horizon - h * 0.18f), ImVec2(max.x, horizon + h * 0.05f),
        IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
        ToU32(ImVec4(centerColor.x, centerColor.y, centerColor.z, bandA / 255.0f)),
        ToU32(ImVec4(centerColor.x, centerColor.y, centerColor.z, bandA / 255.0f)));

    // Sun: warm blend of the accent toward gold (NetView blends 35% #FFD166),
    // with a soft halo and horizontal slits cut in the background colour.
    const float sunR = w * 0.15f;
    const float sunY = horizon - sunR * 0.25f;
    const ImVec4 sunColor(Lerp(centerColor.x, 1.0f, 0.35f),
                          Lerp(centerColor.y, 0.82f, 0.35f),
                          Lerp(centerColor.z, 0.40f, 0.35f), 1.0f);
    for (int i = 6; i >= 1; i--)
    {
        const float t = (float)i / 6.0f;
        draw->AddCircleFilled(ImVec2(cx, sunY), sunR * 1.8f * t,
                              ToU32(ImVec4(sunColor.x, sunColor.y, sunColor.z,
                                          (200.0f * (1.0f - t) * fade) / 255.0f)),
                              48);
    }
    draw->AddCircleFilled(ImVec2(cx, sunY), sunR,
                          ToU32(ImVec4(sunColor.x, sunColor.y, sunColor.z, fade)), 48);
    for (int i = 0; i < 6; i++)
    {
        const float lineY = sunY + sunR * 0.2f + (float)i * sunR * 0.25f;
        draw->AddLine(ImVec2(cx - sunR * 1.5f, lineY), ImVec2(cx + sunR * 1.5f, lineY),
                      ToU32(ImVec4(bg.x, bg.y, bg.z, fade)), 2.0f + (float)i * 1.5f);
    }

    // Mountain silhouette.
    const ImVec2 mtn[] = {
        ImVec2(min.x, horizon),
        ImVec2(min.x + w * 0.15f, horizon - h * 0.10f),
        ImVec2(min.x + w * 0.30f, horizon),
        ImVec2(min.x + w * 0.55f, horizon - h * 0.15f),
        ImVec2(min.x + w * 0.75f, horizon - h * 0.05f),
        ImVec2(max.x, horizon - h * 0.12f),
        ImVec2(max.x, horizon),
    };
    draw->AddPolyline(mtn, 7,
                      ToU32(ImVec4(centerColor.x, centerColor.y, centerColor.z,
                                   200.0f / 255.0f * fade)),
                      0, 2.0f);

    // Perspective grid: verticals converging on the centre, horizontals
    // scrolling toward the viewer (cubic spacing, like NetView).
    const ImVec4 gridCol(centerColor.x, centerColor.y, centerColor.z, 120.0f / 255.0f * fade);
    for (int i = -14; i <= 14; i++)
    {
        draw->AddLine(ImVec2(cx + (float)i * 5.0f, horizon),
                      ImVec2(cx + (float)i * (w / 4.0f), max.y), ToU32(gridCol), 1.8f);
    }
    const float cycle = std::fmod(time * SpeedMul() * 0.7f, 1.0f);
    for (int i = 0; i < 11; i++)
    {
        const float t = std::fmod((float)i / 11.0f + cycle, 1.0f);
        const float tt = t * t * t;
        const float y = horizon + tt * (max.y - horizon);
        const int a = (int)((40.0f + tt * 180.0f) * fade);
        draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y),
                      ToU32(ImVec4(centerColor.x, centerColor.y, centerColor.z, a / 255.0f)),
                      1.0f + tt * 2.5f);
    }
}

Bolt MakeBolt(const ImVec2 &min, const ImVec2 &max)
{
    Bolt bolt;
    float curX = min.x + (max.x - min.x) * 0.05f + RandFloat() * (max.x - min.x) * 0.9f;
    float curY = min.y - 30.0f;
    bolt.mainPath.push_back(ImVec2(curX, curY));
    // Short/medium bolt (ends 25-65% down) or long bolt (through the bottom).
    const float targetY = RandFloat() > 0.45f
                              ? min.y + (max.y - min.y) * (0.25f + RandFloat() * 0.4f)
                              : max.y + 50.0f;
    // A4 (harness, fix round 2): cap the path length — on a 1e30 rect the
    // loop below ran practically forever (stepY 10-35) and hung the UI
    // thread while the vector grew without bound.
    int guard = 0;
    while (curY < targetY && guard < 512)
    {
        guard++;
        const float stepY = 10.0f + RandFloat() * 25.0f;
        const float stepX = (RandFloat() - 0.5f) * 60.0f;
        const float nextX = curX + stepX, nextY = curY + stepY;
        bolt.mainPath.push_back(ImVec2(nextX, nextY));
        if (RandFloat() > 0.65f)
        {
            float bx = curX, by = curY;
            bolt.branchPath.push_back(ImVec2(bx, by));
            const int len = 2 + (int)(RandFloat() * 4.0f);
            for (int b = 0; b < len; b++)
            {
                bx += (RandFloat() - 0.5f) * 55.0f;
                by += 5.0f + RandFloat() * 25.0f;
                bolt.branchPath.push_back(ImVec2(bx, by));
            }
        }
        curX = nextX;
        curY = nextY;
    }
    bolt.fadeSpeed = 12.0f + RandFloat() * 15.0f;
    return bolt;
}

void DrawLightning(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
                   float time, float dt, float fade)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const float cx = min.x + w * 0.5f, cy = min.y + h * 0.5f;
    if (g_bolts.size() < 4 && RandFloat() < 0.08f * SpeedMul())
        g_bolts.push_back(MakeBolt(min, max));

    float maxAlpha = 0.0f;
    for (size_t i = 0; i < g_bolts.size(); i++)
        if (g_bolts[i].alpha > maxAlpha)
            maxAlpha = g_bolts[i].alpha;
    if (maxAlpha > 150.0f)
    {
        const int flash = (int)((maxAlpha - 150.0f) / 4.0f * fade); // §14: was /3.0f — fullscreen white flash peaked at ~35 alpha; now ~26
        draw->AddRectFilled(min, max, IM_COL32(255, 255, 255, flash));
    }

    const ImVec4 boltColor = ColorFor(cx, min.y, cx, cy, time);
    for (int i = (int)g_bolts.size() - 1; i >= 0; i--)
    {
        Bolt &bolt = g_bolts[(size_t)i];
        const int alpha = (int)(bolt.alpha * fade);
        if (alpha > 0 && bolt.branchPath.size() > 1)
        {
            draw->AddPolyline(bolt.branchPath.data(), (int)bolt.branchPath.size(),
                              ToU32(ImVec4(boltColor.x, boltColor.y, boltColor.z,
                                           (alpha * 0.7f) / 255.0f)),
                              0, 2.5f);
        }
        if (alpha > 0 && bolt.mainPath.size() > 1)
        {
            draw->AddPolyline(bolt.mainPath.data(), (int)bolt.mainPath.size(),
                              ToU32(ImVec4(boltColor.x, boltColor.y, boltColor.z,
                                           (alpha * 0.9f) / 255.0f)),
                              0, 5.0f);
            // White core.
            draw->AddPolyline(bolt.mainPath.data(), (int)bolt.mainPath.size(),
                              IM_COL32(255, 255, 255, alpha), 0, 1.8f);
            if (bolt.branchPath.size() > 1)
                draw->AddPolyline(bolt.branchPath.data(), (int)bolt.branchPath.size(),
                                  IM_COL32(255, 255, 255, alpha), 0, 0.8f);
        }
        // Frame-rate independent fade (NetView fades a fixed amount per
        // 16 ms frame; here it is per second).
        bolt.alpha -= bolt.fadeSpeed * SpeedMul() * dt * 60.0f;
        if (bolt.alpha <= 0.0f)
            g_bolts.erase(g_bolts.begin() + i);
    }
}
} // namespace

void ApplyPresetFx(Style style, ColorMode colorMode, BorderStyle border,
                   int speed, int density, int glow, uint32_t customColorRgb)
{
    // BUG 1: enum values are caller-controlled in principle — never let
    // an out-of-range style/colorMode/border into g_config, where the
    // Draw() switch would silently draw nothing (or the Settings combo
    // would index its name array out of range).
    if ((int)style < 0 || (int)style >= (int)Style::Count)
        style = Style::Plexus;
    if ((int)colorMode < 0 || (int)colorMode >= (int)ColorMode::Count)
        colorMode = ColorMode::Accent;
    if ((int)border < 0 || (int)border >= (int)BorderStyle::Count)
        border = BorderStyle::Static;
    g_config.style = style;
    g_config.colorMode = colorMode;
    g_config.border = border;
    g_config.speed = (int)Clamp((float)speed, 1.0f, 10.0f);
    g_config.density = (int)Clamp((float)density, 0.0f, 100.0f);
    g_config.glow = (int)Clamp((float)glow, 0.0f, 10.0f);
    // BUG 2: the preset's fx colour is only meaningful when the preset
    // actually uses COLOR_CUSTOM (Hacker Matrix, Zeus Lightning). The
    // old code overwrote g_config.customColor on EVERY preset pick, so
    // a custom background colour the user had just chosen in Settings
    // vanished the moment they tapped another theme — and switching
    // back to Custom mode showed the preset accent, not their colour.
    if (colorMode == ColorMode::Custom)
        g_config.customColor = Hex(customColorRgb);
    Reset();
}

void Reset()
{
    g_particles.clear();
    g_initDensity = -1;
    g_colY.clear();
    g_colSpd.clear();
    g_matrixCols = 0;
    g_bolts.clear();
}

void Draw(ImDrawList *draw, const ImVec2 &min, const ImVec2 &max,
          const ImVec4 &accent, float dt, const ImVec2 &mousePos)
{
    if (!g_config.enabled || draw == nullptr)
        return;
    const float w = max.x - min.x, h = max.y - min.y;
    // BUG 1: a zero / negative / non-finite rect (first frame, rotated
    // surface, bad DisplaySize) used to flow into SeedParticles and the
    // per-style draws, where w/h feed divisions (Hex grid, Matrix cell).
    if (!(w > 0.0f) || !(h > 0.0f) || !std::isfinite(w) || !std::isfinite(h))
        return;
    // BUG 1: g_config is written from tool_conf.json (range-checked on
    // load) AND from UI combos — normalise here anyway, every frame, so
    // a corrupt value can never survive into a switch or a name array.
    if ((int)g_config.style < 0 || (int)g_config.style >= (int)Style::Count)
        g_config.style = Style::Plexus;
    if ((int)g_config.colorMode < 0 || (int)g_config.colorMode >= (int)ColorMode::Count)
        g_config.colorMode = ColorMode::Accent;
    if ((int)g_config.border < 0 || (int)g_config.border >= (int)BorderStyle::Count)
        g_config.border = BorderStyle::Static;
    if (!std::isfinite(dt) || dt < 0.0f)
        dt = 0.0f;
    if (dt > 0.05f)
        dt = 0.05f; // clamp tab-away / hitch spikes

    const float time = (float)ImGui::GetTime();
    // time feeds fmod() in SpinColor/BorderColor — a non-finite time
    // would poison every hue/alpha computed from it.
    const float safeTime = std::isfinite(time) ? time : 0.0f;

    // Ease the working colours toward their targets — a theme switch
    // cross-fades over ~0.3 s instead of snapping (NetView snaps).
    const ImVec4 targetBg = ImGui::GetStyle().Colors[ImGuiCol_DockingEmptyBg];
    if (!g_smoothInit)
    {
        g_smoothAccent = accent;
        g_smoothBg = targetBg;
        g_smoothInit = true;
    }
    const float k = Clamp(dt * 6.0f, 0.0f, 1.0f);
    g_smoothAccent.x += (accent.x - g_smoothAccent.x) * k;
    g_smoothAccent.y += (accent.y - g_smoothAccent.y) * k;
    g_smoothAccent.z += (accent.z - g_smoothAccent.z) * k;
    g_smoothBg.x += (targetBg.x - g_smoothBg.x) * k;
    g_smoothBg.y += (targetBg.y - g_smoothBg.y) * k;
    g_smoothBg.z += (targetBg.z - g_smoothBg.z) * k;

    if (g_initStyle != g_config.style || g_initDensity != g_config.density ||
        g_initW != w || g_initH != h || g_particles.empty())
        SeedParticles(min, max);

    // Smooth fade-in after a (re)seed.
    const float fade = Smooth01((safeTime - g_fadeStart) / 0.6f);

    // Background gradient: bg top -> near-black bottom, like NetView's
    // rebuildBgColors (top = bg mixed 10% toward black, bottom 85%).
    const ImVec4 top(Lerp(g_smoothBg.x, 0.0f, 0.10f), Lerp(g_smoothBg.y, 0.0f, 0.10f),
                     Lerp(g_smoothBg.z, 0.0f, 0.10f), 1.0f);
    const ImVec4 bottom(Lerp(g_smoothBg.x, 0.0f, 0.85f), Lerp(g_smoothBg.y, 0.0f, 0.85f),
                        Lerp(g_smoothBg.z, 0.0f, 0.85f), 1.0f);
    // BUG 1: bgAlpha comes from unclamped config — clamp to the slider
    // range [30,100] so the alpha byte can never go out of range.
    const float bgAlphaClamped = Clamp((float)g_config.bgAlpha, 30.0f, 100.0f);
    const int a = (int)(255.0f * bgAlphaClamped / 100.0f);
    const ImU32 topU = ToU32(ImVec4(top.x, top.y, top.z, a / 255.0f));
    const ImU32 botU = ToU32(ImVec4(bottom.x, bottom.y, bottom.z, a / 255.0f));
    draw->AddRectFilledMultiColor(min, max, topU, topU, botU, botU);

    UpdateParticles(min, max, safeTime, dt, mousePos);

    switch (g_config.style)
    {
    case Style::Plexus:
        DrawAurora(draw, min, max, safeTime, fade);
        DrawPlexus(draw, min, max, safeTime, fade);
        break;
    case Style::Matrix:
        DrawMatrix(draw, min, max, safeTime, fade);
        break;
    case Style::Bubbles:
        DrawAurora(draw, min, max, safeTime, fade);
        DrawBubbles(draw, min, max, safeTime, fade);
        break;
    case Style::Clean:
        DrawAurora(draw, min, max, safeTime, fade);
        break;
    case Style::Hex:
        DrawHex(draw, min, max, safeTime, fade);
        break;
    case Style::Synth:
        DrawSynth(draw, min, max, safeTime, fade);
        break;
    case Style::Lightning:
        DrawLightning(draw, min, max, safeTime, dt, fade);
        break;
    case Style::Count:
        break;
    }
}

ImVec4 BorderColor(float time, const ImVec4 &accent, float alpha)
{
    // BUG 1: non-finite time / out-of-range alpha would poison the hue
    // (fmod) and the alpha arithmetic below — clamp both first.
    if (!std::isfinite(time))
        time = 0.0f;
    if (!std::isfinite(alpha) || alpha < 0.0f)
        alpha = 0.0f;
    if (alpha > 1.0f)
        alpha = 1.0f;
    // All curves are smooth sines — the border breathes / rotates, it
    // never jumps between two states (NetView's Pulse is already a sine;
    // Comet/Gradient here are smoothed approximations — see REDESIGN §10).
    ImVec4 out(0.0f, 0.0f, 0.0f, 0.0f);
    switch (g_config.border)
    {
    case BorderStyle::RGB: {
        // (fix round 3, warna — border RGB berputar spektrum PENUH:
        // di screenshot HP 18:14 WIB border kuning-hijau (hue ~78)
        // mengelilingi jendela ungu (aksen hue ~255) — delta hue
        // ~177 derajat, komplementer nyaris sempurna, kontras 5,49:1
        // sehingga justru paling mencolok. Melanggar aturan palet
        // §14.1 (satu keluarga hue per preset). Border kini berputar
        // HANYA +-40 derajat di sekitar hue aksen — tetap bergerak
        // ("RGB") tapi tidak pernah keluar dari keluarga hue tema.
        // S=0.50, V=1.0 dipilih terukur (bukan kira-kira): kontras
        // border vs windowBg di semua 12 preset >= 3,03:1 di seluruh
        // putaran (Royal Violet 3,03; Cyber Plexus 3,03; Clean 3,08;
        // sisanya 3,60-11,53) — memenuhi target border §14.3, lebih
        // baik dari RGB lama (terendah 1,81:1). Aksen putih (S=0,
        // Clean Minimalist) tidak berubah oleh drift hue — border
        // tetap putih, sesuai tema.)
        float ah = 0.0f, as = 0.0f, av = 0.0f;
        ImGui::ColorConvertRGBtoHSV(accent.x, accent.y, accent.z, ah, as, av);
        (void)as;
        (void)av;
        const float drift = std::sin(time * 0.5f) * (40.0f / 360.0f);
        float hue = ah + drift;
        if (hue < 0.0f)
            hue += 1.0f;
        if (hue >= 1.0f)
            hue -= 1.0f;
        float r = 0.0f, g = 0.0f, b = 0.0f;
        ImGui::ColorConvertHSVtoRGB(Clamp(hue, 0.0f, 1.0f), 0.50f, 1.0f, r, g, b);
        out = ImVec4(r, g, b, alpha);
        break;
    }
    case BorderStyle::Pulse: {
        const float breathe = std::sin(time * 2.2f * SpeedMul()) * 0.5f + 0.5f;
        out = ImVec4(accent.x, accent.y, accent.z, alpha * (0.35f + 0.65f * breathe));
        break;
    }
    case BorderStyle::Comet: {
        // Fast smooth pulse standing in for the travelling comet head.
        const float s = std::sin(time * 6.0f * SpeedMul()) * 0.5f + 0.5f;
        out = ImVec4(accent.x, accent.y, accent.z, alpha * (0.25f + 0.75f * s * s));
        break;
    }
    case BorderStyle::Gradient: {
        // (fix round 3, warna — sama seperti RGB di atas: drift hue
        // penuh 15 derajat/detik keluar dari keluarga hue tema. Kini
        // drift lambat +-25 derajat di sekitar hue aksen, S=0.50,
        // V=1.0 — kontras vs windowBg >= 3,03:1 di semua preset,
        // karena rentang drift lebih sempit dari RGB.)
        float ah = 0.0f, as = 0.0f, av = 0.0f;
        ImGui::ColorConvertRGBtoHSV(accent.x, accent.y, accent.z, ah, as, av);
        (void)as;
        (void)av;
        const float drift = std::sin(time * 0.25f) * (25.0f / 360.0f);
        float hue = ah + drift;
        if (hue < 0.0f)
            hue += 1.0f;
        if (hue >= 1.0f)
            hue -= 1.0f;
        float r = 0.0f, g = 0.0f, b = 0.0f;
        ImGui::ColorConvertHSVtoRGB(Clamp(hue, 0.0f, 1.0f), 0.50f, 1.0f, r, g, b);
        out = ImVec4(r, g, b, alpha);
        break;
    }
    case BorderStyle::None:
        out = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        break;
    case BorderStyle::Static:
    default:
        out = ImVec4(accent.x, accent.y, accent.z, alpha);
        break;
    }
    // BUG 3 (uji HP 30 Nov: border tidak kelihatan): the old code let
    // Pulse dip to 0.35*alpha and Comet to 0.25*alpha — with a preset
    // alpha of 0.20 that is 0.05..0.07, invisible even at 3px. Every
    // style except None now keeps at least 0.35 effective alpha, so
    // the border stays visible through the whole animation. None stays
    // transparent by design (reference BORDER_NONE, Hacker Matrix).
    if (g_config.border != BorderStyle::None && out.w > 0.01f && out.w < 0.35f)
        out.w = 0.35f;
    if (out.w < 0.0f)
        out.w = 0.0f;
    if (out.w > 1.0f)
        out.w = 1.0f;
    return out;
}
} // namespace AnimatedBg
