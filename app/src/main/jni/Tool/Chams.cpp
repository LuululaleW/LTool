// Chams.cpp — Libtool 1.0-dev (Agent D)
//
// Porting dari "ESP PROJECT" Chams.h. Logika filter + tiap mode dipertahankan
// (nomor mode sama), tapi diperbaiki:
//  - `handle` referensi tidak pernah di-assign -> dlopen di sini.
//  - Perbandingan shader `c_str() == c_str()` (pointer!) -> std::string.
//  - Daftar shader tak berbatas -> unordered_set + cap 4096.
//  - Cleanup referensi selalu glDisable(GL_BLEND) -> snapshot & restore
//    state GL yang benar-benar diubah.
//  - GL state function dipakai langsung dari lib GLESv3 yang sudah di-link
//    proyek (CMake: GLESv3); hanya ALAMAT hook yang di-resolve via dlsym.

#include "Tool/Chams.h"
#include "Dobby/include/dobby.h"
#include "Includes/Logger.h"
#include "Includes/obfuscate.h"
#include <GLES3/gl3.h>
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <mutex>
#include <unordered_set>

namespace Chams
{
namespace
{

// --- State modul ---
bool s_installed = false;
int s_mode = 0; // 0 = off
std::string s_shaderName = "unity_SHC";
ImVec4 s_inWallColor = ImVec4(1.0f, 0.22f, 0.25f, 1.0f);  // merah lembut (referensi: merah murni 1,0,0 — menusuk mata)
ImVec4 s_visibleColor = ImVec4(0.25f, 1.0f, 0.45f, 1.0f); // hijau lembut (referensi: hijau murni 0,1,0)
// Fix round 2 (REDESIGN §14): pure red/green at full saturation are the
// harshest pair on a game screen; the softened pair keeps the red =
// behind-wall / green = visible meaning instantly readable.

// Rainbow (BUG 6, 30 Nov): hue berputar untuk visible, hue + 180° untuk
// in-wall. Speed 0.5x–3x, default 1.5x (sama seperti ESP).
bool s_rainbow = false;
float s_rainbowSpeed = 1.5f;

// Batas bawah jumlah segitiga supaya UI/HUD kecil tidak ikut diwarnai
// (sama seperti referensi: count < 2000 dilewati).
constexpr int kMinTriangles = 2000;
// Cap pencatatan nama shader (referensi: vector tanpa batas).
constexpr size_t kMaxSeenShaders = 4096;

void *s_libGles = nullptr;
void *s_glDrawElementsAddr = nullptr;
void *s_glGetUniformLocationAddr = nullptr;

std::unordered_set<std::string> s_seenShaders;
std::mutex s_seenMtx;

// --- Pointer fungsi asli (diisi DobbyHook) ---
GLint (*old_glGetUniformLocation)(GLuint program, const GLchar *name) = nullptr;
void (*old_glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *indices) = nullptr;

// --- Hook ---

GLint new_glGetUniformLocation(GLuint program, const GLchar *name)
{
    if (name)
    {
        std::lock_guard<std::mutex> lock(s_seenMtx);
        if (s_seenShaders.size() < kMaxSeenShaders)
            s_seenShaders.emplace(name);
    }
    // HARNESS (30 Nov, fix round 2): Uninstall() used to null this
    // pointer while another thread could still be inside the hook — a
    // call through null. Guard it (see Uninstall below, which no longer
    // nulls the old pointers, but the guard stays as defence in depth).
    if (!old_glGetUniformLocation)
        return -1;
    return old_glGetUniformLocation(program, name);
}

void new_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    // Pass-through cepat: chams mati, bukan segitiga, atau draw kecil.
    // HARNESS: the old code called old_glDrawElements unconditionally
    // even when the `!old_glDrawElements` guard above had just fired —
    // a call through null. If there is no original to call, there is
    // nothing to draw: return.
    if (!old_glDrawElements)
        return;
    if (s_mode == 0 || mode != GL_TRIANGLES || count < kMinTriangles)
        return old_glDrawElements(mode, count, type, indices);

    GLboolean blend = GL_FALSE;
    glGetBooleanv(GL_BLEND, &blend);
    if (blend)
        return old_glDrawElements(mode, count, type, indices);

    GLboolean depthTest = GL_FALSE;
    glGetBooleanv(GL_DEPTH_TEST, &depthTest);
    if (!depthTest)
        return old_glDrawElements(mode, count, type, indices);

    GLint currProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &currProgram);
    if (currProgram == 0 || !old_glGetUniformLocation)
        return old_glDrawElements(mode, count, type, indices);

    // Shader cocok? (perbandingan STRING — referensi membandingkan pointer
    // c_str(), yang hampir selalu salah.)
    if (old_glGetUniformLocation((GLuint)currProgram, s_shaderName.c_str()) == -1)
        return old_glDrawElements(mode, count, type, indices);

    // Snapshot state yang akan diubah, supaya game tidak rusak setelah kita
    // menggambar. Referensi tidak melakukan ini (selalu glDisable BLEND).
    GLfloat depthRange[2] = {0.0f, 1.0f};
    GLfloat blendColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    GLfloat lineWidth = 1.0f;
    glGetFloatv(GL_DEPTH_RANGE, depthRange);
    glGetFloatv(GL_BLEND_COLOR, blendColor);
    glGetFloatv(GL_LINE_WIDTH, &lineWidth);

    const float vr0 = s_visibleColor.x, vg0 = s_visibleColor.y, vb0 = s_visibleColor.z;
    const float ir0 = s_inWallColor.x, ig0 = s_inWallColor.y, ib0 = s_inWallColor.z;
    // Rainbow (BUG 6): satu hue untuk visible, hue + 180° untuk in-wall
    // supaya keduanya tetap bisa dibedakan saat mode 6/7. Warna Fixed
    // tidak diubah — kembali saat rainbow dimatikan.
    float vr = vr0, vg = vg0, vb = vb0;
    float ir = ir0, ig = ig0, ib = ib0;
    if (s_rainbow)
    {
        // HARNESS (30 Nov, fix round 2): fmod() of a non-finite product
        // is NaN, and NaN hue into ColorConvertHSVtoRGB is UB (`int i =
        // (int)h`, UBSan float-cast-overflow). s_rainbowSpeed is already
        // finite-clamped by SetRainbow, but GetTime() is an external
        // input — guard the hue itself. S/V below are the palette
        // workstream's (REDESIGN §14) — do not change them here.
        float hue = std::fmod((float)ImGui::GetTime() * s_rainbowSpeed, 360.0f);
        if (!std::isfinite(hue) || hue < 0.0f)
            hue = 0.0f;
        if (hue >= 360.0f)
            hue = 359.999f;
        // Fix round 2 (REDESIGN §14): was S=1.0, V=1.0 (full neon);
        // S=0.72, V=0.92 — same hue logic, muted spectrum.
        ImGui::ColorConvertHSVtoRGB(hue / 360.0f, 0.72f, 0.92f, vr, vg, vb);
        ImGui::ColorConvertHSVtoRGB(std::fmod(hue + 180.0f, 360.0f) / 360.0f, 0.72f, 0.92f, ir, ig, ib);
    }

    switch (s_mode)
    {
    case 1: // Depth — gambar lebih dekat (tembus depth sebagian).
        glDepthRangef(1.0f, 0.5f);
        old_glDrawElements(mode, count, type, indices);
        break;

    case 2: // Flat — timpa warna solid.
        old_glDrawElements(mode, count, type, indices);
        glDepthRangef(1.0f, 0.5f);
        glBlendColor(vr, vg, vb, 1.0f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_CONSTANT_COLOR);
        old_glDrawElements(mode, count, type, indices);
        break;

    case 3: // Wireframe.
        old_glDrawElements(mode, count, type, indices);
        glDepthRangef(1.0f, 0.5f);
        glBlendColor(vr, vg, vb, 1.0f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_CONSTANT_COLOR, GL_CONSTANT_ALPHA);
        glLineWidth(1.0f);
        old_glDrawElements(GL_LINES, count, type, indices);
        break;

    case 4: // Outline — garis hitam tebal + wireframe warna.
        old_glDrawElements(mode, count, type, indices);
        glDepthRangef(1.0f, 0.0f);
        glLineWidth(10.0f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_CONSTANT_COLOR, GL_CONSTANT_ALPHA);
        glBlendColor(0.0f, 0.0f, 0.0f, 1.0f);
        old_glDrawElements(mode, count, type, indices);
        glDepthRangef(1.0f, 0.5f);
        glBlendColor(vr, vg, vb, 1.0f);
        old_glDrawElements(GL_LINES, count, type, indices);
        break;

    case 5: // Lines + fill.
        glEnable(GL_BLEND);
        glBlendFunc(GL_CONSTANT_COLOR, GL_CONSTANT_ALPHA);
        glLineWidth(10.0f);
        glBlendColor(vr, vg, vb, 1.0f);
        glDepthRangef(0.5f, 1.0f);
        old_glDrawElements(GL_LINES, count, type, indices);
        glBlendFunc(GL_ONE_MINUS_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA);
        glBlendColor(0.0f, 0.0f, 0.0f, 1.0f);
        glDepthRangef(1.0f, 0.5f);
        old_glDrawElements(mode, count, type, indices);
        break;

    case 6: // Wall + Visible — in-wall merah, terlihat hijau (mode utama).
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_CONSTANT_COLOR);
        glBlendColor(ir, ig, ib, 1.0f);
        old_glDrawElements(mode, count, type, indices);
        glEnable(GL_DEPTH_TEST);
        glDepthRangef(0.5f, 1.0f);
        glBlendColor(vr, vg, vb, 1.0f);
        old_glDrawElements(mode, count, type, indices);
        break;

    case 7: // Wall + Wire + Fill.
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_CONSTANT_COLOR);
        glBlendColor(ir, ig, ib, 1.0f);
        old_glDrawElements(mode, count, type, indices);
        glEnable(GL_DEPTH_TEST);
        glDepthRangef(0.5f, 1.0f);
        glBlendColor(vr, vg, vb, 1.0f);
        glLineWidth(10.0f);
        old_glDrawElements(GL_LINES, count, type, indices);
        glBlendFunc(GL_ONE_MINUS_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA);
        glDepthRangef(0.49f, 1.0f);
        glBlendColor(0.0f, 0.0f, 0.0f, 1.0f);
        old_glDrawElements(mode, count, type, indices);
        break;

    default:
        old_glDrawElements(mode, count, type, indices);
        break;
    }

    // Restore state GL ke kondisi sebelum hook (perbaikan vs referensi).
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(lineWidth);
    glBlendColor(blendColor[0], blendColor[1], blendColor[2], blendColor[3]);
    glDepthRangef(depthRange[0], depthRange[1]);
    if (blend)
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    if (depthTest)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
}

void *ResolveGlSymbol(const char *name)
{
    if (s_libGles)
    {
        void *sym = dlsym(s_libGles, name);
        if (sym)
            return sym;
    }
    return dlsym(RTLD_DEFAULT, name);
}

} // namespace

bool Install()
{
    if (s_installed)
        return true;

    // Referensi: `handle` tidak pernah di-assign. Di sini dlopen eksplisit.
    s_libGles = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
    if (!s_libGles)
        s_libGles = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);

    s_glGetUniformLocationAddr = ResolveGlSymbol(OBFUSCATE("glGetUniformLocation"));
    s_glDrawElementsAddr = ResolveGlSymbol(OBFUSCATE("glDrawElements"));
    if (!s_glGetUniformLocationAddr || !s_glDrawElementsAddr)
    {
        LOGE("Chams: failed to resolve GL symbols (%p / %p)", s_glGetUniformLocationAddr,
             s_glDrawElementsAddr);
        return false;
    }

    if (DobbyHook(s_glGetUniformLocationAddr, (void *)new_glGetUniformLocation,
                  (void **)&old_glGetUniformLocation) != 0)
    {
        LOGE("Chams: DobbyHook glGetUniformLocation failed");
        return false;
    }
    if (DobbyHook(s_glDrawElementsAddr, (void *)new_glDrawElements, (void **)&old_glDrawElements) != 0)
    {
        LOGE("Chams: DobbyHook glDrawElements failed");
        DobbyDestroy(s_glGetUniformLocationAddr);
        return false;
    }

    s_installed = true;
    LOGI("Chams installed (shader=%s)", s_shaderName.c_str());
    return true;
}

void Uninstall()
{
    if (!s_installed)
        return;
    if (s_glDrawElementsAddr)
        DobbyDestroy(s_glDrawElementsAddr);
    if (s_glGetUniformLocationAddr)
        DobbyDestroy(s_glGetUniformLocationAddr);
    s_glDrawElementsAddr = nullptr;
    s_glGetUniformLocationAddr = nullptr;
    // HARNESS (30 Nov, fix round 2): the old code nulled
    // old_glDrawElements / old_glGetUniformLocation here. Those pointers
    // are the REAL GL function addresses — they stay valid after
    // DobbyDestroy, and a thread already inside new_glDrawElements /
    // new_glGetUniformLocation would call through null (proven by
    // tests-host/test_chams). Keep them; a later Install() overwrites
    // them with fresh DobbyHook results anyway.
    s_installed = false;
    LOGI("Chams uninstalled");
}

bool IsInstalled()
{
    return s_installed;
}

int GetMode()
{
    return s_mode;
}

void SetMode(int mode)
{
    s_mode = std::clamp(mode, 0, 7);
}

const std::string &GetShaderName()
{
    return s_shaderName;
}

void SetShaderName(const std::string &name)
{
    if (!name.empty())
        s_shaderName = name;
}

ImVec4 &GetInWallColor()
{
    return s_inWallColor;
}

ImVec4 &GetVisibleColor()
{
    return s_visibleColor;
}

void SetRainbow(bool on, float speed)
{
    s_rainbow = on;
    // BUG 6: clamp(NaN) mengembalikan NaN — paksa finite dulu.
    if (!std::isfinite(speed))
        speed = 1.5f;
    s_rainbowSpeed = std::clamp(speed, 0.5f, 3.0f);
}

bool IsRainbow()
{
    return s_rainbow;
}

float GetRainbowSpeed()
{
    return s_rainbowSpeed;
}

const std::vector<std::string> &SeenShaders()
{
    // Salinan snapshot (vector statis dirotasi tiap panggilan).
    static std::vector<std::string> snapshot;
    std::lock_guard<std::mutex> lock(s_seenMtx);
    snapshot.assign(s_seenShaders.begin(), s_seenShaders.end());
    return snapshot;
}

} // namespace Chams
