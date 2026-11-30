// Esp.cpp — Libtool 1.0-dev (Agent D)
//
// ESP generik. Pola dasar dari Tool::GameObjects() (Tool/Tool.cpp) +
// perilaku dari referensi "ESP PROJECT" main.cpp (hook
// DProject.ZombieBase::Update, WorldToScreenPoint, box/skeleton/health
// bar, FOV circle). Perbedaan yang disengaja vs referensi:
//  - jarak = jarak DUNIA kamera->entity (referensi memakai screen-space,
//    itu salah konsep);
//  - target class / HP getter / offset bisa diubah user (referensi
//    hardcode);
//  - skeleton = estimasi dari kotak, dinamai jujur (DrawEstimatedSkeleton).

#include "Tool/Esp.h"
#include "Il2cpp/Il2cpp.h"
#include "Includes/Logger.h"
#include "Tool/Chams.h"
#include "Tool/Keyboard.h"
#include "Tool/Util.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace Esp
{

namespace
{

struct Vec3
{
    float x, y, z;
};

float Vec3Distance(const Vec3 &a, const Vec3 &b)
{
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

Config g_config;
bool g_configLoaded = false;

// --- Persistensi (esp_config.json di getDataPath(), pola Tool::ConfigSave) ---

ImVec4 Vec4FromJson(const nlohmann::ordered_json &j, const ImVec4 &fallback)
{
    try
    {
        if (j.is_array() && j.size() == 4)
        {
            // BUG 6 (30 Nov): nilai JSON di luar [0,1] / NaN (file diedit
            // tangan) dulu lolos mentah ke ColorConvertFloat4ToU32 dan
            // glBlendColor. Sanitise ke [0,1]; komponen non-finite kembali
            // ke fallback supaya tidak ada warna yang bisa crash.
            auto comp = [&fallback](const nlohmann::ordered_json &v, float fb) {
                float f = v.get<float>();
                return std::isfinite(f) ? std::clamp(f, 0.0f, 1.0f) : fb;
            };
            return ImVec4(comp(j[0], fallback.x), comp(j[1], fallback.y),
                          comp(j[2], fallback.z), comp(j[3], fallback.w));
        }
    }
    catch (...)
    {
    }
    return fallback;
}

nlohmann::ordered_json Vec4ToJson(const ImVec4 &v)
{
    return nlohmann::ordered_json{v.x, v.y, v.z, v.w};
}

template <typename T>
T JsonOr(const nlohmann::ordered_json &j, const char *key, const T &fallback)
{
    try
    {
        if (j.contains(key))
            return j.at(key).get<T>();
    }
    catch (...)
    {
    }
    return fallback;
}

} // namespace

Config &GetConfig()
{
    if (!g_configLoaded)
    {
        LoadConfig();
        g_configLoaded = true;
    }
    return g_config;
}

void LoadConfig()
{
    Config fresh; // default bila file tidak ada / rusak
    try
    {
        Util::FileReader file("esp_config.json");
        if (!file.exists())
        {
            g_config = fresh;
            return;
        }
        auto j = nlohmann::ordered_json::parse(file.read());
        fresh.enabled = JsonOr<bool>(j, "enabled", fresh.enabled);
        fresh.box = JsonOr<bool>(j, "box", fresh.box);
        fresh.skeleton = JsonOr<bool>(j, "skeleton", fresh.skeleton);
        fresh.healthBar = JsonOr<bool>(j, "healthBar", fresh.healthBar);
        fresh.snapLines = JsonOr<bool>(j, "snapLines", fresh.snapLines);
        fresh.showName = JsonOr<bool>(j, "showName", fresh.showName);
        fresh.showDistance = JsonOr<bool>(j, "showDistance", fresh.showDistance);
        fresh.showFov = JsonOr<bool>(j, "showFov", fresh.showFov);
        fresh.maxDistance = JsonOr<float>(j, "maxDistance", fresh.maxDistance);
        fresh.fovRadius = JsonOr<float>(j, "fovRadius", fresh.fovRadius);
        fresh.boxHeightRatio = JsonOr<float>(j, "boxHeightRatio", fresh.boxHeightRatio);
        fresh.boxWidthRatio = JsonOr<float>(j, "boxWidthRatio", fresh.boxWidthRatio);
        fresh.headOffset = JsonOr<float>(j, "headOffset", fresh.headOffset);
        fresh.feetOffset = JsonOr<float>(j, "feetOffset", fresh.feetOffset);
        if (j.contains("boxColor"))
            fresh.boxColor = Vec4FromJson(j["boxColor"], fresh.boxColor);
        if (j.contains("lineColor"))
            fresh.lineColor = Vec4FromJson(j["lineColor"], fresh.lineColor);
        if (j.contains("skeletonColor"))
            fresh.skeletonColor = Vec4FromJson(j["skeletonColor"], fresh.skeletonColor);
        if (j.contains("visibleColor"))
            fresh.visibleColor = Vec4FromJson(j["visibleColor"], fresh.visibleColor);
        if (j.contains("hiddenColor"))
            fresh.hiddenColor = Vec4FromJson(j["hiddenColor"], fresh.hiddenColor);
        fresh.colorMode = JsonOr<std::string>(j, "colorMode", fresh.colorMode);
        if (fresh.colorMode != "rainbow")
            fresh.colorMode = "fixed"; // unknown value -> fixed, never crash
        fresh.rainbowSpeed = JsonOr<float>(j, "rainbowSpeed", fresh.rainbowSpeed);
        // BUG 6 (30 Nov): std::clamp(NaN, ...) mengembalikan NaN, dan hue
        // NaN meracuni RainbowColor. Paksa finite dulu, baru clamp.
        if (!std::isfinite(fresh.rainbowSpeed))
            fresh.rainbowSpeed = 1.5f;
        fresh.rainbowSpeed = std::clamp(fresh.rainbowSpeed, 0.5f, 3.0f);
        // BUG 6: angka NaN/inf di JSON (file diedit tangan) membuat rect
        // ESP NaN. Kembalikan ke default bila tidak finite.
        // HARNESS (30 Nov, fix round 2): finite saja tidak cukup — nilai
        // ter-parse tapi ekstrem (maxDistance 1e30, fovRadius -5,
        // boxHeightRatio 1e30, headOffset 1e30) lolos ke Draw dan meracuni
        // rect/teks (UBSan float-cast-overflow di ImFont::RenderText,
        // tests-host/test_rainbow). Clamp ke rentang yang masih masuk
        // akal (slider UI x10 sebagai batas atas); di luar itu pakai
        // default. std::clamp(NaN) mengembalikan NaN, jadi finite dulu.
        auto finiteClamp = [](float v, float lo, float hi, float fb) {
            if (!std::isfinite(v))
                return fb;
            return std::clamp(v, lo, hi);
        };
        fresh.maxDistance = finiteClamp(fresh.maxDistance, 10.0f, 10000.0f, 150.0f);
        fresh.fovRadius = finiteClamp(fresh.fovRadius, 10.0f, 5000.0f, 210.0f);
        fresh.boxHeightRatio = finiteClamp(fresh.boxHeightRatio, 0.1f, 5.0f, 0.78f);
        fresh.boxWidthRatio = finiteClamp(fresh.boxWidthRatio, 0.1f, 5.0f, 0.72f);
        fresh.headOffset = finiteClamp(fresh.headOffset, -5.0f, 10.0f, 1.8f);
        fresh.feetOffset = finiteClamp(fresh.feetOffset, -5.0f, 5.0f, 0.05f);
        // Chams rainbow (BUG 6): tidak ada file config sendiri, jadi ikut
        // esp_config.json. Chams::SetRainbow hanya mengubah statis.
        {
            bool chamsRainbow = JsonOr<bool>(j, "chamsRainbow", false);
            float chamsSpeed = JsonOr<float>(j, "chamsRainbowSpeed", 1.5f);
            if (!std::isfinite(chamsSpeed))
                chamsSpeed = 1.5f;
            Chams::SetRainbow(chamsRainbow, std::clamp(chamsSpeed, 0.5f, 3.0f));
        }
        // Chams (E1, SWEEP §2): mode + 2 warna + nama shader dulu TIDAK
        // PERNAH tersimpan — SaveConfig hanya menulis chamsRainbow,
        // jadi mode 6 / warna custom / shader lain hilang saat restart
        // (mode kembali 0 = Off). Kini ikut esp_config.json, dengan
        // clamp/validasi yang sama seperti key lain: SetMode clamp
        // 0..7, Vec4FromJson clamp [0,1] + finite, SetShaderName
        // menolak string kosong.
        Chams::SetMode(JsonOr<int>(j, "chamsMode", Chams::GetMode()));
        if (j.contains("chamsInWallColor"))
            Chams::GetInWallColor() =
                Vec4FromJson(j["chamsInWallColor"], ImVec4(1.0f, 0.22f, 0.25f, 1.0f));
        if (j.contains("chamsVisibleColor"))
            Chams::GetVisibleColor() =
                Vec4FromJson(j["chamsVisibleColor"], ImVec4(0.25f, 1.0f, 0.45f, 1.0f));
        Chams::SetShaderName(JsonOr<std::string>(j, "chamsShader", Chams::GetShaderName()));
        fresh.targetClass = JsonOr<std::string>(j, "targetClass", fresh.targetClass);
        fresh.healthGetter = JsonOr<std::string>(j, "healthGetter", fresh.healthGetter);
        fresh.maxHealthGetter = JsonOr<std::string>(j, "maxHealthGetter", fresh.maxHealthGetter);
        fresh.updateMethod = JsonOr<std::string>(j, "updateMethod", fresh.updateMethod);
    }
    catch (const std::exception &e)
    {
        // File rusak -> pakai default, jangan crash. File lama tidak dihapus
        // supaya user masih bisa memperbaikinya manual.
        LOGE("Esp::LoadConfig failed (%s), using defaults", e.what());
    }
    g_config = fresh;
}

void SaveConfig()
{
    try
    {
        nlohmann::ordered_json j;
        j["enabled"] = g_config.enabled;
        j["box"] = g_config.box;
        j["skeleton"] = g_config.skeleton;
        j["healthBar"] = g_config.healthBar;
        j["snapLines"] = g_config.snapLines;
        j["showName"] = g_config.showName;
        j["showDistance"] = g_config.showDistance;
        j["showFov"] = g_config.showFov;
        j["maxDistance"] = g_config.maxDistance;
        j["fovRadius"] = g_config.fovRadius;
        j["boxHeightRatio"] = g_config.boxHeightRatio;
        j["boxWidthRatio"] = g_config.boxWidthRatio;
        j["headOffset"] = g_config.headOffset;
        j["feetOffset"] = g_config.feetOffset;
        j["boxColor"] = Vec4ToJson(g_config.boxColor);
        j["lineColor"] = Vec4ToJson(g_config.lineColor);
        j["skeletonColor"] = Vec4ToJson(g_config.skeletonColor);
        j["visibleColor"] = Vec4ToJson(g_config.visibleColor);
        j["hiddenColor"] = Vec4ToJson(g_config.hiddenColor);
        j["colorMode"] = g_config.colorMode;
        j["rainbowSpeed"] = g_config.rainbowSpeed;
        j["chamsRainbow"] = Chams::IsRainbow();
        j["chamsRainbowSpeed"] = Chams::GetRainbowSpeed();
        // E1: bagian Chams ikut tersimpan — "Save ESP config" dulu
        // menyesatkan karena mode/warna/shader Chams tidak tertulis.
        j["chamsMode"] = Chams::GetMode();
        j["chamsInWallColor"] = Vec4ToJson(Chams::GetInWallColor());
        j["chamsVisibleColor"] = Vec4ToJson(Chams::GetVisibleColor());
        j["chamsShader"] = Chams::GetShaderName();
        j["targetClass"] = g_config.targetClass;
        j["healthGetter"] = g_config.healthGetter;
        j["maxHealthGetter"] = g_config.maxHealthGetter;
        j["updateMethod"] = g_config.updateMethod;
        Util::FileWriter file("esp_config.json");
        file.write(j.dump(2, ' ').c_str());
    }
    catch (const std::exception &e)
    {
        LOGE("Esp::SaveConfig failed: %s", e.what());
    }
}

void ResetDefaults()
{
    g_config = Config{};
    SaveConfig();
}

bool IsRainbowMode(const Config &cfg) { return cfg.colorMode == "rainbow"; }

ImVec4 RainbowColor(float timeSeconds, float speed)
{
    // HARNESS (30 Nov, fix round 2): a non-finite time/speed (or a
    // time*speed product that overflows to inf) made hue NaN, and NaN hue
    // into real ImGui::ColorConvertHSVtoRGB is UB — imgui.cpp does
    // `int i = (int)h` on the NaN (UBSan float-cast-overflow, proven by
    // tests-host/test_rainbow). Sanitise first; a garbage input yields hue
    // 0 instead of UB. S/V values below are the palette workstream's
    // (REDESIGN §14) — do not change them here.
    if (!std::isfinite(timeSeconds))
        timeSeconds = 0.0f;
    if (!std::isfinite(speed))
        speed = 1.5f;
    float hue = std::fmod(timeSeconds * speed, 360.0f);
    if (!std::isfinite(hue) || hue < 0.0f)
        hue = 0.0f;
    if (hue >= 360.0f)
        hue = 359.999f;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    // Fix round 2 (REDESIGN §14): was S=1.0, V=1.0 — full-neon spectrum
    // cycling on the overlay. S=0.72, V=0.92 keeps every hue readable
    // against game footage without the eye-searing pure colours.
    ImGui::ColorConvertHSVtoRGB(hue / 360.0f, 0.72f, 0.92f, r, g, b);
    return ImVec4(r, g, b, 1.0f);
}

// --- Pengumpulan entity ---

namespace
{

// Method Unity yang di-resolve sekali (pola static lambda Tool::GameObjects).
struct Resolved
{
    Il2CppClass *cameraClass = nullptr;
    Il2CppClass *gameObjectClass = nullptr;
    Il2CppClass *targetClass = nullptr;
    std::string targetClassName; // nama class yang sudah di-resolve
    MethodInfo *w2s = nullptr;   // Camera.WorldToScreenPoint(Vector3)
    MethodInfo *isAlive = nullptr; // UnityEngine.Object.IsNativeObjectAlive
    bool tried = false;
    int retryCount = 0;        // attempts so far (A4: retry, max 5)
    float lastTryTime = -1.0f; // ImGui::GetTime() of the last attempt
};

Resolved &GetResolved()
{
    static Resolved r;
    // Retry (gap-audit A4, 30 Nov 11:53 WIB): the first attempt can
    // happen before il2cpp has the classes ready. Retry while the
    // essentials (camera class / WorldToScreenPoint) are missing, at
    // most 5 times and at most once per 5 s — never every frame.
    bool needEssential = !r.cameraClass || !r.w2s;
    if (r.tried)
    {
        if (!needEssential || r.retryCount >= 5)
            return r;
        if (ImGui::GetTime() - r.lastTryTime < 5.0f)
            return r;
    }
    r.tried = true;
    r.retryCount++;
    r.lastTryTime = ImGui::GetTime();

    r.cameraClass = Il2cpp::FindClass("UnityEngine.Camera");
    r.gameObjectClass = Il2cpp::FindClass("UnityEngine.GameObject");
    auto unityObject = Il2cpp::FindClass("UnityEngine.Object");
    if (unityObject)
        r.isAlive = unityObject->getMethod("IsNativeObjectAlive");

    // WorldToScreenPoint punya 2 overload di Unity (1 dan 2 param);
    // pilih yang 1 param seperti Tool::GameObjects (dulu pakai index [1]).
    if (r.cameraClass)
    {
        for (auto *m : r.cameraClass->getMethods("WorldToScreenPoint"))
        {
            if (m && m->getParamsInfo().size() == 1)
            {
                r.w2s = m;
                break;
            }
        }
        if (!r.w2s)
            LOGE("Esp: WorldToScreenPoint(Vector3) not found");
    }
    return r;
}

// E16 (SWEEP §2): umpan balik tombol "retry resolve" — percobaan ke
// berapa / apakah kamera sudah ketemu. Memanggil GetResolved() di sini
// aman: retry-nya sendiri sudah di-gate (>= 5 detik, maks 5x).
std::string ResolveStatusText()
{
    auto &r = GetResolved();
    if (r.cameraClass && r.w2s)
        return "Kamera + WorldToScreenPoint ditemukan.";
    if (r.retryCount >= 5)
        return "Resolve gagal setelah 5 percobaan — kamera belum siap / class belum ada.";
    char buf[160];
    snprintf(buf, sizeof(buf),
             "Belum ketemu (percobaan %d/5, coba lagi otomatis tiap >=5 detik).", r.retryCount);
    return buf;
}

Il2CppObject *GetCamera()
{
    auto &r = GetResolved();
    if (!r.cameraClass)
        return nullptr;
    // get_current dulu (seperti Tool::GameObjects); fallback get_main.
    auto *cam = r.cameraClass->invoke_static_method<Il2CppObject *>("get_current");
    if (!cam)
        cam = r.cameraClass->invoke_static_method<Il2CppObject *>("get_main");
    return cam;
}

// Baca HP secara generik berdasarkan return type method. Mengembalikan
// false bila method tidak ada / tipe tidak dikenali.
bool ReadHp(Il2CppObject *obj, const char *methodName, double &out)
{
    if (!obj || !methodName || !*methodName)
        return false;
    MethodInfo *m = obj->klass->getMethod(methodName);
    if (!m || !m->methodPointer)
        return false;
    Il2CppType *ret = m->getReturnType();
    if (!ret)
        return false;
    switch (ret->type)
    {
    case IL2CPP_TYPE_I4:
        out = (double)obj->invoke_method<int32_t>(m);
        return true;
    case IL2CPP_TYPE_U4:
        out = (double)obj->invoke_method<uint32_t>(m);
        return true;
    case IL2CPP_TYPE_I8:
        out = (double)obj->invoke_method<int64_t>(m);
        return true;
    case IL2CPP_TYPE_U8:
        out = (double)obj->invoke_method<uint64_t>(m);
        return true;
    case IL2CPP_TYPE_R4:
        out = (double)obj->invoke_method<float>(m);
        return true;
    case IL2CPP_TYPE_R8:
        out = obj->invoke_method<double>(m);
        return true;
    default:
        return false;
    }
}

std::string ReadObjectName(Il2CppObject *obj)
{
    if (!obj)
        return "";
    // UnityEngine.Object.get_name — ada di semua GameObject/Component.
    MethodInfo *m = obj->klass->getMethod("get_name");
    if (m && m->methodPointer)
    {
        auto *str = obj->invoke_method<Il2CppString *>(m);
        if (str)
            return str->to_string();
    }
    return obj->klass ? obj->klass->getName() : "";
}

// Daftar target di-cache; GC::FindObjects tiap frame terlalu mahal.
std::vector<Il2CppObject *> g_cachedTargets;
double g_lastTargetRefresh = -1000.0;

void RefreshTargetsIfNeeded(const Config &cfg)
{
    double now = ImGui::GetTime();
    if (now - g_lastTargetRefresh < 0.5)
        return;
    g_lastTargetRefresh = now;

    auto &r = GetResolved();
    Il2CppClass *klass = nullptr;
    if (!cfg.targetClass.empty())
    {
        if (r.targetClassName != cfg.targetClass)
        {
            r.targetClass = Il2cpp::FindClass(cfg.targetClass.c_str());
            r.targetClassName = cfg.targetClass;
            if (!r.targetClass)
                LOGE("Esp: target class not found: %s", cfg.targetClass.c_str());
        }
        klass = r.targetClass;
    }
    else
    {
        klass = r.gameObjectClass;
    }
    if (!klass)
    {
        g_cachedTargets.clear();
        return;
    }
    g_cachedTargets = Il2cpp::GC::FindObjects(klass);
}

} // namespace

// Force re-resolution of the cached Unity methods (gap-audit A4):
// GetResolve() retries on its own (max 5x, >=5 s apart) while the
// camera / WorldToScreenPoint are missing; this resets the cache
// immediately (e.g. from the "retry resolve" button in DrawSettings).
// Definisi di level namespace Esp (bukan anonymous namespace) supaya
// cocok dengan deklarasi di Esp.h — definisi di dalam anonymous
// namespace adalah fungsi berbeda dan membuat pemanggilan ambigu.
void ResetResolved()
{
    GetResolved() = Resolved{};
}

std::vector<Entity> Collect()
{
    std::vector<Entity> out;
    const Config &cfg = GetConfig();
    if (!cfg.enabled)
        return out;

    auto &r = GetResolved();
    if (!r.cameraClass || !r.w2s)
        return out;

    Il2CppObject *cam = GetCamera();
    if (!cam)
        return out;

    // Posisi kamera (dunia) — dipakai untuk jarak dunia, BUKAN screen-space.
    Vec3 camPos{0, 0, 0};
    {
        auto *camTransform = cam->invoke_method<Il2CppObject *>("get_transform");
        if (!camTransform)
            return out;
        camPos = camTransform->invoke_method<Vec3>("get_position");
    }
    // HARNESS (30 Nov, fix round 2): posisi game yang non-finite (NaN/inf
    // dari transform yang belum di-init / rusak) lolos semua perbandingan
    // di bawah (NaN <= x selalu false) dan meracuni rect/teks ESP sampai
    // ke UBSan di ImFont::RenderText. Buang entity-nya di sini.
    if (!std::isfinite(camPos.x) || !std::isfinite(camPos.y) || !std::isfinite(camPos.z))
        return out;

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!(display.x > 0) || !(display.y > 0) || !std::isfinite(display.x) || !std::isfinite(display.y))
        return out;

    RefreshTargetsIfNeeded(cfg);

    for (auto *obj : g_cachedTargets)
    {
        if (!obj)
            continue;
        // Lewati objek yang sudah dihancurkan native-nya (pola Tool::GameObjects).
        if (r.isAlive && !r.isAlive->invoke_static<bool>(obj))
            continue;

        auto *transform = obj->invoke_method<Il2CppObject *>("get_transform");
        if (!transform)
            continue;
        Vec3 root = transform->invoke_method<Vec3>("get_position");
        if (root.x == 0.0f && root.y == 0.0f && root.z == 0.0f)
            continue; // posisi belum di-init / objek dummy
        if (!std::isfinite(root.x) || !std::isfinite(root.y) || !std::isfinite(root.z))
            continue; // posisi non-finite (lihat guard camPos di atas)

        Vec3 feetW{root.x, root.y - cfg.feetOffset, root.z};
        Vec3 headW{root.x, root.y + cfg.headOffset, root.z};

        Vec3 sHead = r.w2s->invoke_static<Vec3>(cam, headW);
        Vec3 sFeet = r.w2s->invoke_static<Vec3>(cam, feetW);
        // z = kedalaman di depan kamera; di belakang kamera -> buang.
        if (sHead.z <= 0.1f || sFeet.z <= 0.1f)
            continue;
        if (!std::isfinite(sHead.x) || !std::isfinite(sHead.y) || !std::isfinite(sHead.z) ||
            !std::isfinite(sFeet.x) || !std::isfinite(sFeet.y) || !std::isfinite(sFeet.z))
            continue; // proyeksi non-finite — perbandingan z di atas tidak menangkap NaN

        Entity e;
        e.obj = obj;
        // Unity: origin kiri-bawah. ImGui: origin kiri-atas -> balik Y.
        e.head = ImVec2(sHead.x, display.y - sHead.y);
        e.feet = ImVec2(sFeet.x, display.y - sFeet.y);
        e.worldDistance = Vec3Distance(root, camPos);
        if (!std::isfinite(e.worldDistance) || e.worldDistance > cfg.maxDistance)
            continue;
        // Tinggi layar minimal 5px supaya tidak menggambar titik.
        if (std::fabs(e.feet.y - e.head.y) < 5.0f)
            continue;

        e.name = ReadObjectName(obj);
        if (e.name.empty())
            e.name = obj->klass ? obj->klass->getName() : "?";

        if (cfg.healthBar && !cfg.healthGetter.empty() && !cfg.maxHealthGetter.empty())
        {
            double cur = 0, max = 0;
            if (ReadHp(obj, cfg.healthGetter.c_str(), cur) &&
                ReadHp(obj, cfg.maxHealthGetter.c_str(), max) && max > 0)
            {
                float ratio = (float)(cur / max);
                e.hpRatio = std::clamp(ratio, 0.0f, 1.0f);
            }
        }
        e.valid = true;
        out.push_back(std::move(e));
    }
    return out;
}

// --- Menggambar ---

namespace
{

void DrawBoneLine(ImDrawList *draw, ImVec2 a, ImVec2 b, ImU32 color, float thickness)
{
    // Outline hitam dulu (seperti SkeletonESP::DrawBone di referensi),
    // lalu garis warna — tetap terbaca di atas background terang.
    draw->AddLine(a, b, IM_COL32(0, 0, 0, 100), thickness + 2.0f);
    draw->AddLine(a, b, color, thickness);
}

// HARNESS (30 Nov, fix round 2): ColorConvertFloat4ToU32 on a NaN
// component is UB (IM_F32_TO_INT8_SAT does (int)(NaN*255) —
// float-cast-overflow). Colours are sanitised on load, but Draw must not
// trust them — a caller can mutate GetConfig() directly.
ImVec4 FiniteVec4(const ImVec4 &v, const ImVec4 &fb)
{
    auto comp = [&fb](float x, float f) {
        return std::isfinite(x) ? std::clamp(x, 0.0f, 1.0f) : f;
    };
    return ImVec4(comp(v.x, fb.x), comp(v.y, fb.y), comp(v.z, fb.z), comp(v.w, fb.w));
}

// HARNESS: like FiniteVec4 for a scalar config value — finite first
// (std::clamp(NaN) returns NaN), then clamp to the sane range.
float FiniteClamp(float v, float lo, float hi, float fb)
{
    if (!std::isfinite(v))
        return fb;
    return std::clamp(v, lo, hi);
}

} // namespace

void DrawEstimatedSkeleton(ImDrawList *draw, ImVec2 rectTop, ImVec2 rectBottom, ImU32 color,
                           float distance)
{
    if (!draw)
        return;
    // HARNESS: a non-finite rect (hostile entity coords) would plant NaN
    // vertices through every bone line below.
    if (!std::isfinite(rectTop.x) || !std::isfinite(rectTop.y) || !std::isfinite(rectBottom.x) ||
        !std::isfinite(rectBottom.y))
        return;
    // Proporsi dari SkeletonESP::BuildFromBox (referensi ESP PROJECT).
    // INI ESTIMASI: posisi tulang dihitung dari kotak, bukan dari
    // Animator. Untuk tulang asli, tiap entity butuh
    // Animator.GetBoneTransform(HumanBodyBones.Head/Neck/...).
    const float boxW = rectBottom.x - rectTop.x;
    const float boxH = rectBottom.y - rectTop.y;
    const float cx = rectTop.x + boxW * 0.5f;
    auto P = [&](float wx, float hy) { return ImVec2(cx + boxW * wx, rectTop.y + boxH * hy); };

    const ImVec2 head = P(0.0f, 0.09f);
    const ImVec2 neck = P(0.0f, 0.18f);
    const ImVec2 chest = P(0.0f, 0.30f);
    const ImVec2 hip = P(0.0f, 0.54f);
    const ImVec2 lShoulder = P(-0.34f, 0.25f);
    const ImVec2 lElbow = P(-0.44f, 0.43f);
    const ImVec2 lHand = P(-0.40f, 0.61f);
    const ImVec2 rShoulder = P(0.34f, 0.25f);
    const ImVec2 rElbow = P(0.44f, 0.43f);
    const ImVec2 rHand = P(0.40f, 0.61f);
    const ImVec2 lKnee = P(-0.20f, 0.77f);
    const ImVec2 lFoot = P(-0.22f, 0.98f);
    const ImVec2 rKnee = P(0.20f, 0.77f);
    const ImVec2 rFoot = P(0.22f, 0.98f);

    const float thickness = std::clamp(200.0f / std::max(std::isfinite(distance) ? distance : 1.0f, 1.0f), 0.8f, 3.0f);
    const ImVec2 links[][2] = {{head, neck},   {neck, chest}, {chest, hip},
                               {chest, lShoulder}, {lShoulder, lElbow}, {lElbow, lHand},
                               {chest, rShoulder}, {rShoulder, rElbow}, {rElbow, rHand},
                               {hip, lKnee},    {lKnee, lFoot},
                               {hip, rKnee},    {rKnee, rFoot}};
    for (auto &link : links)
        DrawBoneLine(draw, link[0], link[1], color, thickness);
    draw->AddCircle(head, thickness * 3.5f, color, 24, thickness);
}

void Draw(const std::vector<Entity> &entities)
{
    const Config &cfg = GetConfig();
    if (!cfg.enabled)
        return;

    ImDrawList *draw = ImGui::GetBackgroundDrawList();
    if (!draw)
        return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!(display.x > 0) || !(display.y > 0) || !std::isfinite(display.x) || !std::isfinite(display.y))
        return;

    // HARNESS: sanitize colours before ColorConvertFloat4ToU32 (NaN
    // component = UB, see FiniteVec4) and clamp the FOV radius — a
    // corrupt config value (1e30) used to flow straight into AddCircle.
    const ImU32 lineCol = ImGui::ColorConvertFloat4ToU32(FiniteVec4(cfg.lineColor, ImVec4(0, 1, 0.3f, 1)));
    const ImU32 boxCol = ImGui::ColorConvertFloat4ToU32(FiniteVec4(cfg.boxColor, ImVec4(0, 1, 0.3f, 1)));
    const ImU32 skelCol = ImGui::ColorConvertFloat4ToU32(FiniteVec4(cfg.skeletonColor, ImVec4(0, 0.86f, 1, 1)));
    // Rainbow mode (REDESIGN §9.6): one spectrum color for the whole
    // entity — box, snap line and skeleton all follow the same hue so
    // an entity reads as a single rainbow object. Health bar keeps
    // its own green/amber/red colors (it encodes HP, not identity).
    const bool rainbow = IsRainbowMode(cfg);
    const ImU32 rainbowCol =
        rainbow ? ImGui::ColorConvertFloat4ToU32(RainbowColor((float)ImGui::GetTime(), cfg.rainbowSpeed)) : 0;
    const ImU32 useLineCol = rainbow ? rainbowCol : lineCol;
    const ImU32 useBoxCol = rainbow ? rainbowCol : boxCol;
    const ImU32 useSkelCol = rainbow ? rainbowCol : skelCol;

    if (cfg.showFov)
    {
        const ImVec2 center(display.x * 0.5f, display.y * 0.5f);
        draw->AddCircle(center, FiniteClamp(cfg.fovRadius, 10.0f, 5000.0f, 210.0f), useLineCol, 64, 1.5f);
    }
    const ImU32 black = IM_COL32(0, 0, 0, 255);
    const ImVec2 screenTopCenter(display.x * 0.5f, 0.0f);

    for (const auto &e : entities)
    {
        if (!e.valid)
            continue;
        // HARNESS: Collect() filters non-finite entities, but Draw() is
        // also called with hand-built vectors (demo / tests) — a NaN
        // coordinate or distance used to flow into AddText/AddRect and
        // trip UBSan float-cast-overflow inside real ImGui (RenderText).
        // std::min/max and the comparisons below do NOT catch NaN.
        if (!std::isfinite(e.head.x) || !std::isfinite(e.head.y) || !std::isfinite(e.feet.x) ||
            !std::isfinite(e.feet.y) || !std::isfinite(e.worldDistance))
            continue;

        const float rawTopY = std::min(e.head.y, e.feet.y);
        const float bottomY = std::max(e.head.y, e.feet.y);
        const float rawHeight = bottomY - rawTopY;
        if (rawHeight < 10.0f || rawHeight > display.y * 1.5f)
            continue;

        const float height = rawHeight * FiniteClamp(cfg.boxHeightRatio, 0.1f, 5.0f, 0.78f);
        const float topY = bottomY - height;
        const float width = height * FiniteClamp(cfg.boxWidthRatio, 0.1f, 5.0f, 0.72f);
        const float centerX = (e.head.x + e.feet.x) * 0.5f;
        const ImVec2 rectTop(centerX - width * 0.5f, topY);
        const ImVec2 rectBottom(centerX + width * 0.5f, bottomY);
        const ImVec2 lineTarget(centerX, topY);

        // 1. Snap line dari atas layar ke atas kotak (referensi ESP PROJECT).
        if (cfg.snapLines)
        {
            draw->AddLine(screenTopCenter, lineTarget, black, 3.0f);
            draw->AddLine(screenTopCenter, lineTarget, useLineCol, 1.2f);
        }

        // 2. Box.
        if (cfg.box)
        {
            draw->AddRectFilled(rectTop, rectBottom, IM_COL32(0, 0, 0, 60), 0.0f);
            draw->AddRect(rectTop, rectBottom, black, 0.0f, ImDrawFlags_None, 3.0f);
            draw->AddRect(rectTop, rectBottom, useBoxCol, 0.0f, ImDrawFlags_None, 1.2f);
        }

        // 3. Skeleton (ESTIMASI dari kotak).
        if (cfg.skeleton)
            DrawEstimatedSkeleton(draw, rectTop, rectBottom, useSkelCol, e.worldDistance);

        // 4. Info: nama + jarak, lalu health bar di bawah teks.
        if (cfg.showName || cfg.showDistance)
        {
            std::string label;
            if (cfg.showName)
                label += e.name;
            if (cfg.showDistance)
            {
                if (!label.empty())
                    label += " ";
                char buf[32]{0};
                snprintf(buf, sizeof(buf), "[%.1fM]", e.worldDistance);
                label += buf;
            }
            const float textScale = FiniteClamp(1.0f - (e.worldDistance / 1000.0f), 0.6f, 1.0f, 1.0f);
            const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
            const ImVec2 textPos(centerX - textSize.x * 0.5f * textScale, topY - 18.0f * textScale);
            draw->AddText(nullptr, 14.0f * textScale, ImVec2(textPos.x + 1, textPos.y + 1),
                          IM_COL32(0, 0, 0, 180), label.c_str());
            draw->AddText(nullptr, 14.0f * textScale, textPos, IM_COL32(255, 255, 255, 230),
                          label.c_str());
        }

        if (cfg.healthBar && e.hpRatio >= 0.0f)
        {
            // HARNESS: hpRatio comes from game getters via Collect()
            // (clamped there) but Draw() also takes hand-built entities —
            // clamp here so a ratio > 1 can never draw past the bar rect.
            const float hp = FiniteClamp(e.hpRatio, 0.0f, 1.0f, 0.0f);
            const float barW = width;
            const float barH = 5.0f;
            const ImVec2 barMin(centerX - barW * 0.5f, bottomY + 4.0f);
            const ImVec2 barMax(centerX + barW * 0.5f, bottomY + 4.0f + barH);
            draw->AddRectFilled(barMin, barMax, IM_COL32(40, 40, 40, 200), 2.0f);
            const ImU32 hpCol = hp > 0.6f ? IM_COL32(100, 255, 100, 255)
                                : hp > 0.3f ? IM_COL32(255, 200, 0, 255)
                                            : IM_COL32(255, 80, 80, 255);
            draw->AddRectFilled(ImVec2(barMin.x + 1, barMin.y + 1),
                                ImVec2(barMin.x + 1 + (barW - 2) * hp, barMax.y - 1), hpCol, 2.0f);
        }
    }
}

// --- Panel pengaturan ---

namespace
{

// Tombol edit teks via keyboard in-game (pola filter di ClassesTab::Draw:
// Keyboard::Open, bukan ImGui::InputText yang tidak menerima keyboard).
void TextFieldButton(const char *label, std::string &value)
{
    ImGui::Text("%s", label);
    ImGui::SameLine();
    std::string btn = value.empty() ? "(empty)##" : value + "##";
    btn += label;
    if (ImGui::Button(btn.c_str()))
    {
        // E2: autosave — callback keyboard berjalan di luar DrawSettings,
        // jadi simpan langsung di sini (bukan lewat flag changed).
        Keyboard::Open(value.c_str(), [&value](const std::string &text) {
            value = text;
            SaveConfig();
        });
    }
}

} // namespace

void DrawSettings()
{
    Config &cfg = GetConfig();
    // E2: autosave — tiap perubahan di panel ini langsung disimpan
    // (seperti demo), jadi tidak ada lagi pengaturan yang hilang karena
    // lupa tekan Save. Text field keyboard menyimpan lewat callback-nya
    // sendiri (TextFieldButton); sisanya dikumpulkan di flag ini.
    bool changed = false;

    ImGui::Text("ESP — generic (Unity/IL2CPP)");
    ImGui::TextWrapped("Target kosong = semua GameObject. Isi Target Class "
                       "untuk musuh saja (mis. DProject.ZombieBase). "
                       "Skeleton di sini ESTIMASI dari kotak, bukan tulang asli.");
    ImGui::TextDisabled("ESP default MATI — isi Target Class dulu, lalu aktifkan "
                        "\"Enable ESP\", supaya tidak menggambar semua objek.");
    ImGui::TextDisabled("Pengaturan tersimpan otomatis tiap ada perubahan (autosave).");
    ImGui::Separator();

    changed |= ImGui::Checkbox("Enable ESP", &cfg.enabled);
    changed |= ImGui::Checkbox("Box", &cfg.box);
    changed |= ImGui::Checkbox("Skeleton (estimated)", &cfg.skeleton);
    changed |= ImGui::Checkbox("Health bar", &cfg.healthBar);
    changed |= ImGui::Checkbox("Snap lines (top)", &cfg.snapLines);
    changed |= ImGui::Checkbox("Show name", &cfg.showName);
    changed |= ImGui::Checkbox("Show distance", &cfg.showDistance);
    changed |= ImGui::Checkbox("Show FOV circle", &cfg.showFov);
    ImGui::Separator();

    // E15: rentang slider = rentang clamp LoadConfig. Dulu slider lebih
    // sempit (mis. Max distance 10–1000 vs clamp 10–10000), jadi nilai
    // config yang sah akan ter-clamp diam-diam begitu slider disentuh.
    changed |= ImGui::SliderFloat("Max distance (m)", &cfg.maxDistance, 10.0f, 10000.0f, "%.0f");
    changed |= ImGui::SliderFloat("FOV radius (px)", &cfg.fovRadius, 10.0f, 5000.0f, "%.0f");
    changed |= ImGui::SliderFloat("Head offset (m)", &cfg.headOffset, -5.0f, 10.0f, "%.2f");
    changed |= ImGui::SliderFloat("Feet offset (m)", &cfg.feetOffset, -5.0f, 5.0f, "%.2f");
    changed |= ImGui::SliderFloat("Box height ratio", &cfg.boxHeightRatio, 0.1f, 5.0f, "%.2f");
    changed |= ImGui::SliderFloat("Box width ratio", &cfg.boxWidthRatio, 0.1f, 5.0f, "%.2f");
    ImGui::Separator();

    ImGui::Text("ESP colors");
    {
        const char *modes[] = {"Fixed colors", "Rainbow (spectrum)"};
        int mode = IsRainbowMode(cfg) ? 1 : 0;
        if (ImGui::Combo("Color mode", &mode, modes, 2))
        {
            cfg.colorMode = mode == 1 ? "rainbow" : "fixed";
            changed = true;
        }
    }
    if (IsRainbowMode(cfg))
    {
        if (ImGui::SliderFloat("Rainbow speed", &cfg.rainbowSpeed, 0.5f, 3.0f, "%.1fx"))
        {
            cfg.rainbowSpeed = std::clamp(cfg.rainbowSpeed, 0.5f, 3.0f);
            changed = true;
        }
        // Live preview swatch: the color an entity has right now.
        ImVec4 preview = RainbowColor((float)ImGui::GetTime(), cfg.rainbowSpeed);
        ImGui::ColorButton("##rainbowPreview", preview, ImGuiColorEditFlags_NoPicker, ImVec2(48, 0));
        ImGui::SameLine();
        ImGui::TextDisabled("Box, snap lines, skeleton & FOV circle all follow this hue.");
        ImGui::TextDisabled("Fixed colors below are kept and return when you switch back.");
    }
    else
    {
        changed |= ImGui::ColorEdit4("Box color", (float *)&cfg.boxColor);
        // E14: "Line color" dulu ambigu — warna ini juga dipakai
        // lingkaran FOV (Draw: AddCircle pakai useLineCol). Label baru
        // menyebut keduanya; tidak dipisah jadi dua warna karena satu
        // warna untuk garis + FOV adalah perilaku yang sudah ada.
        changed |= ImGui::ColorEdit4("Line / FOV color", (float *)&cfg.lineColor);
        changed |= ImGui::ColorEdit4("Skeleton color", (float *)&cfg.skeletonColor);
    }
    ImGui::Separator();

    TextFieldButton("Target Class", cfg.targetClass);
    TextFieldButton("Health Getter", cfg.healthGetter);
    TextFieldButton("Max HP Getter", cfg.maxHealthGetter);
    // E4: health bar diam-diam butuh KEDUA getter terisi (Collect:
    // healthGetter DAN maxHealthGetter tidak kosong). Jelaskan di UI
    // supaya user yang hanya mengisi satu tidak mengira bar-nya rusak.
    ImGui::TextDisabled("Health bar hanya muncul bila Health Getter DAN Max HP Getter "
                        "keduanya terisi.");
    // E3: field "Update Method" dihapus dari UI — tidak ada satu pun
    // pemakai updateMethod di luar Esp.cpp/Esp.h (hanya untuk hook di
    // masa depan / generator). Field tetap ada di struct + tersimpan di
    // config, supaya nilai lama tidak hilang bila nanti dipakai.
    ImGui::Separator();

    if (ImGui::Button("Save ESP config"))
        SaveConfig();
    ImGui::SameLine();
    // E16: "Reload config" dulu langsung membuang semua edit di memori
    // tanpa konfirmasi. Kini klik dua kali: klik pertama mempersenjatai,
    // klik kedua baru reload. (Dengan autosave E2, edit yang belum
    // tersimpan praktis tidak ada lagi — konfirmasi ini pengaman bila
    // file diedit dari luar / autosave terlewat.)
    static bool confirmReload = false;
    if (ImGui::Button(confirmReload ? "Yakin reload? Klik lagi" : "Reload config"))
    {
        if (confirmReload)
        {
            confirmReload = false;
            g_configLoaded = false;
            GetConfig();
        }
        else
        {
            confirmReload = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset defaults"))
        ResetDefaults();
    ImGui::SameLine();
    if (ImGui::Button("Coba lagi (retry resolve)"))
        ResetResolved();
    ImGui::TextDisabled("Retry resolve: pakai bila ESP kosong karena class Unity belum siap saat pertama dibuka.");
    // E16: tombol retry dulu tanpa umpan balik — kini tampil percobaan
    // ke berapa / apakah kamera sudah ketemu.
    ImGui::TextDisabled("%s", ResolveStatusText().c_str());
    if (confirmReload)
        ImGui::TextDisabled("Reload membaca ulang esp_config.json dari file — edit yang belum "
                            "tersimpan akan hilang.");

    ImGui::Separator();
    ImGui::Text("Chams (OpenGL, via glDrawElements hook)");
    ImGui::TextWrapped("Chams mewarnai model yang shader-nya cocok. "
                       "Default shader \"unity_SHC\" — ubah bila game memakai "
                       "shader lain. Butuh game OpenGL; tidak aktif otomatis.");
    static bool chamsInstallFailed = false;
    if (ImGui::Button(Chams::IsInstalled() ? "Uninstall Chams" : "Install Chams"))
    {
        if (Chams::IsInstalled())
        {
            Chams::Uninstall();
            chamsInstallFailed = false;
        }
        else if (!Chams::Install())
        {
            LOGE("Esp: Chams install failed (lihat logcat)");
            chamsInstallFailed = true;
        }
        else
        {
            chamsInstallFailed = false;
        }
    }
    ImGui::SameLine();
    ImGui::Text("Status: %s", Chams::IsInstalled() ? "installed" : "not installed");
    if (chamsInstallFailed)
        ImGui::TextDisabled("Install Chams gagal — lihat logcat (simbol GL tidak ketemu / hook gagal).");
    // E5: Install saja tidak menghasilkan apa-apa yang terlihat — mode
    // default 0 = Off, dan UI dulu tidak mengatakannya.
    ImGui::TextWrapped("Setelah Install, pilih mode selain 0 (Off) — mode 0 = Chams "
                       "tidak terlihat di game walau sudah terpasang.");
    if (!Chams::IsInstalled())
        ImGui::TextDisabled("Kontrol Chams di bawah aktif setelah Install.");
    // E5: kontrol mode/warna/shader di-disable saat Chams belum
    // terpasang, supaya user tidak mengonfigurasi lama lalu melihat
    // tidak ada perubahan di game.
    ImGui::BeginDisabled(!Chams::IsInstalled());
    const char *chamModes[] = {"0 Off", "1 Depth", "2 Flat", "3 Wireframe", "4 Outline",
                               "5 Lines+Fill", "6 Wall+Visible", "7 Wall+Wire+Fill"};
    int mode = Chams::GetMode();
    if (ImGui::BeginCombo("Chams mode", chamModes[mode]))
    {
        for (int i = 0; i < 8; i++)
        {
            bool selected = (i == mode);
            if (ImGui::Selectable(chamModes[i], selected))
            {
                Chams::SetMode(i);
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    changed |= ImGui::ColorEdit4("Chams in-wall color", (float *)&Chams::GetInWallColor());
    changed |= ImGui::ColorEdit4("Chams visible color", (float *)&Chams::GetVisibleColor());
    // Chams rainbow (BUG 6, 30 Nov): sebelumnya kedua warna Chams hanya
    // Fixed — tidak ada pilihan Rainbow/RGB seperti warna ESP. Bila aktif,
    // visible mengikuti hue yang berputar, in-wall hue +180° supaya mode
    // 6/7 tetap bisa membedakan tertutup dinding vs terlihat. Warna Fixed
    // di atas disimpan dan kembali saat rainbow dimatikan. Live: dibaca
    // tiap glDrawElements dari Chams.cpp; tersimpan di esp_config.json.
    {
        bool chamsRainbow = Chams::IsRainbow();
        if (ImGui::Checkbox("Chams rainbow", &chamsRainbow))
        {
            Chams::SetRainbow(chamsRainbow, Chams::GetRainbowSpeed());
            changed = true;
        }
    }
    if (Chams::IsRainbow())
    {
        float chamsSpeed = Chams::GetRainbowSpeed();
        if (ImGui::SliderFloat("Chams rainbow speed", &chamsSpeed, 0.5f, 3.0f, "%.1fx"))
        {
            Chams::SetRainbow(true, chamsSpeed);
            changed = true;
        }
        ImVec4 preview = RainbowColor((float)ImGui::GetTime(), Chams::GetRainbowSpeed());
        ImGui::ColorButton("##chamsRainbowPreview", preview, ImGuiColorEditFlags_NoPicker, ImVec2(48, 0));
        ImGui::SameLine();
        ImGui::TextDisabled("Visible mengikuti hue ini, in-wall hue +180°.");
    }
    {
        std::string shaderBtn = "Shader: " + Chams::GetShaderName();
        if (ImGui::Button(shaderBtn.c_str()))
        {
            Keyboard::Open(Chams::GetShaderName().c_str(),
                           [](const std::string &text) {
                               Chams::SetShaderName(text);
                               SaveConfig();
                           });
        }
    }
    ImGui::EndDisabled();
    // E6: daftar shader yang direkam hook glGetUniformLocation dulu
    // tidak pernah ditampilkan — user harus menebak nama shader secara
    // buta. Kini tampil (maks. 50 pertama, bisa dicari, ketuk nama
    // untuk memakai shader itu). Daftar di luar blok disabled: isinya
    // informasi, bukan kontrol yang "tidak berpengaruh" — dan memilih
    // nama dari daftar hanya mengisi string shader (berlaku setelah
    // Install), jadi aman diklik sebelum Install.
    if (ImGui::CollapsingHeader("Shader yang terlihat di game"))
    {
        auto seen = Chams::SeenShaders();
        if (seen.empty())
        {
            ImGui::TextDisabled("Belum ada shader tercatat — Install Chams dulu, lalu mainkan "
                                "gamenya (nama uniform dicatat tiap glGetUniformLocation).");
        }
        else
        {
            std::sort(seen.begin(), seen.end());
            static std::string shaderFilter;
            std::string filterBtn =
                "Cari shader: " + (shaderFilter.empty() ? std::string("(semua)") : shaderFilter);
            if (ImGui::Button(filterBtn.c_str()))
            {
                Keyboard::Open(shaderFilter.c_str(),
                               [](const std::string &text) { shaderFilter = text; });
            }
            if (!shaderFilter.empty())
            {
                ImGui::SameLine();
                if (ImGui::Button("Hapus filter"))
                    shaderFilter.clear();
            }
            int shown = 0;
            for (const auto &name : seen)
            {
                if (!shaderFilter.empty() && name.find(shaderFilter) == std::string::npos)
                    continue;
                if (shown >= 50)
                    break;
                std::string label = name;
                if (name == Chams::GetShaderName())
                    label += " (dipakai)";
                if (ImGui::Selectable(label.c_str()))
                {
                    Chams::SetShaderName(name);
                    changed = true;
                }
                shown++;
            }
            ImGui::TextDisabled("%zu shader tercatat, menampilkan %d (maks. 50). "
                                "Ketuk nama untuk memakai shader itu.",
                                seen.size(), shown);
        }
    }

    // E2: satu titik simpan untuk semua perubahan panel ini.
    if (changed)
        SaveConfig();
}

} // namespace Esp
