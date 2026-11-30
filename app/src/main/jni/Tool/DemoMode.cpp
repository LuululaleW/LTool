// DemoMode.cpp — Libtool 1.0-dev (mode DEMO / PREVIEW)
//
// Lihat DemoMode.h untuk aturan modul ini. Ringkasnya: TIDAK ADA
// panggilan Il2cpp::*, TIDAK ADA akses file via getDataPath, TIDAK
// ADA patch/call sungguhan. Semua state disimpan di memori (static)
// dan hilang saat aplikasi ditutup.

#include "Tool/DemoMode.h"
#include "Tool/AiAgent.h" // hanya DefaultAgentsMd() (string literal murni)
#include "imgui/imgui.h"
// Header Lua TIDAK punya guard extern "C" (konvensi Lua: C++ harus
// memakai lua.hpp atau membungkus sendiri). Tanpa bungkusan ini,
// pemanggilan luaL_newstate dkk. ter-mangle C++ dan linker gagal
// (undefined symbol) — persis yang terjadi di CI run #4.
// LuaRunner.cpp memakai pola yang sama.
extern "C"
{
#include "../lua/src/lua.h"
#include "../lua/src/lauxlib.h"
#include "../lua/src/lualib.h"
}
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace Demo
{

static bool g_demoMode = false;

// Forward declaration: didefinisikan di bagian Generator di bawah,
// dipakai DrawDemoMethod (tab Tools) untuk tombol "Add to Mod Menu".
void AddDemoFeature(const char *displayName);

bool IsDemoMode()
{
    return g_demoMode;
}

void SetDemoMode(bool v)
{
    g_demoMode = v;
}

// ------------------------------------------------------------------
// Data contoh (statis, jelas-jelas palsu)
// ------------------------------------------------------------------
struct DemoParam
{
    const char *name;
    const char *type;
};

struct DemoMethod
{
    const char *name;
    const char *returnType;
    std::vector<DemoParam> params;
    const char *presetTitle; // judul preset Auto-Detect contoh (nullptr = tidak ada)
    int presetScore;
    const char *exampleResult; // hasil CONTOH yang ditampilkan (dilabeli contoh)
};

struct DemoClass
{
    const char *name;
    std::vector<DemoMethod> methods;
};

static const std::vector<DemoClass> kDemoClasses = {
    {"Demo.GameManager",
     {
         {"GetHealth", "System.Int32", {}, nullptr, 0, "100"},
         {"AddCoins", "System.Void", {{"amount", "System.Int32"}}, nullptr, 0, "(void)"},
         {"IsPremium", "System.Boolean", {}, "Unlock check", 85, "True"},
     }},
    {"Demo.Player",
     {
         {"GetHealth", "System.Int32", {}, "God mode (health)", 80, "100"},
         {"TakeDamage", "System.Void", {{"amount", "System.Int32"}}, "God mode (no damage)", 90, "(void)"},
         {"GetName", "System.String", {}, nullptr, 0, "\"DemoPlayer\""},
     }},
    {"Demo.StoreManager",
     {
         {"PurchaseById", "System.Boolean", {{"productId", "System.String"}}, "Purchase by ID", 100,
          "True"},
         {"GetPrice", "System.Int32", {{"productId", "System.String"}}, "Currency", 60, "100"},
     }},
};

// State UI per method (paralel dengan kDemoClasses).
struct DemoMethodState
{
    char params[4][128]{};
    std::string callNote;   // pesan setelah Call ditekan
    bool patched = false;   // "patch contoh" aktif (hanya penanda visual)
    std::string patchNote;  // pesan setelah Apply ditekan
};

static std::vector<std::vector<DemoMethodState>> g_methodStates;

static void EnsureStates()
{
    if (!g_methodStates.empty())
        return;
    g_methodStates.resize(kDemoClasses.size());
    for (size_t i = 0; i < kDemoClasses.size(); i++)
        g_methodStates[i].resize(kDemoClasses[i].methods.size());
}

// ------------------------------------------------------------------
// Tab Tools
// ------------------------------------------------------------------
static void DrawDemoMethod(int ci, int mi)
{
    const DemoMethod &m = kDemoClasses[ci].methods[mi];
    DemoMethodState &st = g_methodStates[ci][mi];

    char treeLabel[192]{0};
    snprintf(treeLabel, sizeof(treeLabel), "%s : %s", m.name, m.returnType);
    if (st.patched)
    {
        char patchedLabel[256]{0};
        snprintf(patchedLabel, sizeof(patchedLabel), "[PATCHED-contoh] %s", treeLabel);
        snprintf(treeLabel, sizeof(treeLabel), "%s", patchedLabel);
    }
    if (!ImGui::TreeNode(treeLabel))
        return;

    char tabBarId[64]{0};
    snprintf(tabBarId, sizeof(tabBarId), "##demoMethoder_%d_%d", ci, mi);
    if (ImGui::BeginTabBar(tabBarId))
    {
        // --- Caller (simulasi) ---
        if (ImGui::BeginTabItem("Caller"))
        {
            for (size_t p = 0; p < m.params.size() && p < 4; p++)
            {
                char id[64]{0};
                snprintf(id, sizeof(id), "%s##demoParam_%d_%d_%zu", m.params[p].name, ci, mi, p);
                ImGui::InputText(id, st.params[p], sizeof(st.params[p]));
                ImGui::SameLine();
                ImGui::TextDisabled("%s", m.params[p].type);
            }
            if (ImGui::Button("Call"))
            {
                st.callNote = "Demo mode: tidak ada game — call TIDAK dijalankan.\n"
                              "Contoh tampilan hasil (bukan dari game):\n" +
                              std::string(m.name) + "() -> " + m.exampleResult + "  (contoh)";
            }
            if (!st.callNote.empty())
                ImGui::TextWrapped("%s", st.callNote.c_str());
            ImGui::EndTabItem();
        }
        // --- Patcher (simulasi) ---
        if (ImGui::BeginTabItem("Patcher"))
        {
            ImGui::TextDisabled("Demo mode: patch TIDAK diterapkan ke memori.");
            if (m.presetTitle)
            {
                ImGui::Separator();
                ImGui::Text("Auto-Detect (contoh):");
                char label[160]{0};
                snprintf(label, sizeof(label), "%s (%d)", m.presetTitle, m.presetScore);
                if (ImGui::Button(label) && !st.patched)
                {
                    st.patched = true;
                    st.patchNote = std::string("Demo mode: patch '") + m.presetTitle +
                                   "' TIDAK diterapkan (hanya penanda contoh).";
                }
                if (st.patched && ImGui::Button("Restore (contoh)"))
                {
                    st.patched = false;
                    st.patchNote = "Patch contoh dihapus.";
                }
                if (!st.patchNote.empty())
                    ImGui::TextWrapped("%s", st.patchNote.c_str());
            }
            else
            {
                ImGui::Text("Tidak ada preset yang cocok untuk method ini (contoh).");
            }
            ImGui::Separator();
            if (ImGui::Button("Add to Mod Menu"))
            {
                char feat[192]{0};
                snprintf(feat, sizeof(feat), "%s::%s", kDemoClasses[ci].name, m.name);
                AddDemoFeature(feat);
            }
            ImGui::EndTabItem();
        }
        // --- Opcode (byte contoh) ---
        if (ImGui::BeginTabItem("Opcode"))
        {
            ImGui::Text("Capstone: not available in demo - sample bytes only");
            ImGui::TextUnformatted(
                "0x00001000: 20 00 80 52  mov w0, #0x1\n"
                "0x00001004: C0 03 5F D6  ret");
            ImGui::TextDisabled("Byte contoh ARM64 — bukan dari game.");
            if (ImGui::Button("Copy"))
                ImGui::SetClipboardText("0x00001000: 20 00 80 52  mov w0, #0x1\n"
                                        "0x00001004: C0 03 5F D6  ret");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::TreePop();
}

// Class "sistem" = namespace UnityEngine.* / System.* (REDESIGN §9.7).
// Semua class demo ber-namespace Demo.*, jadi fungsi ini selalu false
// untuk daftar demo — hideSystem tidak menyembunyikan apa pun di demo.
// Itu perilaku benar, bukan bug.
static bool DemoIsSystemClass(const char *name)
{
    if (!name)
        return false;
    return std::strncmp(name, "UnityEngine.", 12) == 0 || std::strncmp(name, "System.", 7) == 0;
}

void DrawTools()
{
    EnsureStates();
    ImGui::TextWrapped("Demo classes — data contoh statis, bukan dari game.");
    // Options demo (REDESIGN §9.7): pengaturan tampilan daftar class.
    // State demo lokal — tidak disimpan ke file.
    static bool demoSortAZ = true;
    static bool demoFavOnly = false;
    static bool demoHideSystem = false;
    static bool demoFav[3] = {false, false, false}; // per class demo (GameManager/Player/StoreManager)
    if (ImGui::Button("Options"))
        ImGui::OpenPopup("DemoListOptions");
    if (ImGui::BeginPopup("DemoListOptions"))
    {
        ImGui::Checkbox("Urutkan A-Z", &demoSortAZ);
        ImGui::Checkbox("Hanya favorit", &demoFavOnly);
        ImGui::Checkbox("Sembunyikan class sistem", &demoHideSystem);
        ImGui::EndPopup();
    }
    ImGui::Separator();
    // Urutan tampil: index class demo, diurut A-Z bila demoSortAZ.
    int order[3] = {0, 1, 2};
    if (demoSortAZ)
    {
        // kDemoClasses sudah alfabetis (GameManager < Player < StoreManager),
        // tapi sort tetap dijalankan supaya perilaku sama bila daftar berubah.
        for (int i = 0; i < 3; i++)
            for (int j = i + 1; j < 3; j++)
                if (std::strcmp(kDemoClasses[order[j]].name, kDemoClasses[order[i]].name) < 0)
                {
                    int tmp = order[i];
                    order[i] = order[j];
                    order[j] = tmp;
                }
    }
    for (int oi = 0; oi < 3; oi++)
    {
        const size_t ci = (size_t)order[oi];
        // hideSystem TIDAK menyembunyikan apa pun di demo: semua class
        // demo ber-namespace Demo.* (bukan UnityEngine.* / System.*),
        // jadi tidak ada class sistem untuk disembunyikan. Itu perilaku
        // benar, bukan bug — di game sungguhan filter ini menyembunyikan
        // class seperti UnityEngine.*.
        if (demoHideSystem && DemoIsSystemClass(kDemoClasses[ci].name))
            continue;
        if (demoFavOnly && !demoFav[ci])
            continue;
        ImGui::PushID((int)ci);
        char headerLabel[128]{0};
        snprintf(headerLabel, sizeof(headerLabel), "%s %s", demoFav[ci] ? "★" : "☆",
                 kDemoClasses[ci].name);
        if (ImGui::CollapsingHeader(headerLabel))
        {
            if (ImGui::Button(demoFav[ci] ? "Hapus favorit (contoh)" : "Tandai favorit (contoh)"))
                demoFav[ci] = !demoFav[ci];
            for (size_t mi = 0; mi < kDemoClasses[ci].methods.size(); mi++)
            {
                ImGui::PushID((int)mi);
                DrawDemoMethod((int)ci, (int)mi);
                ImGui::Separator();
                ImGui::PopID();
            }
        }
        ImGui::PopID();
    }
}

// ------------------------------------------------------------------
// Tab ESP + overlay contoh
// ------------------------------------------------------------------
struct DemoEspState
{
    bool enabled = true;
    bool box = true;
    bool skeleton = true;
    bool healthBar = true;
    bool snapLines = true;
    bool showName = true;
    bool showDistance = true;
    bool showFov = false;
    float maxDistance = 150.0f;
    // Warna ESP (REDESIGN §9.6, cermin Esp::Config): "fixed" atau
    // "rainbow". Rainbow: satu warna spektrum untuk seluruh entity.
    std::string colorMode = "fixed";
    float rainbowSpeed = 1.5f; // 0.5x–3.0x
};

static DemoEspState g_esp;

static bool DemoIsRainbowMode() { return g_esp.colorMode == "rainbow"; }

// Cermin Esp::RainbowColor (Esp.cpp): hue berputar dari waktu.
// Satu putaran penuh = 360 / speed detik — di default 1.5x berarti
// ~240 detik (lambat/samar, sengaja ambient).
static ImVec4 DemoRainbowColor(float timeSeconds, float speed)
{
    float hue = std::fmod(timeSeconds * speed, 360.0f);
    if (hue < 0.0f)
        hue += 360.0f;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    ImGui::ColorConvertHSVtoRGB(hue / 360.0f, 1.0f, 1.0f, r, g, b);
    return ImVec4(r, g, b, 1.0f);
}

void DrawEspSettings()
{
    ImGui::TextWrapped("Demo ESP — gambar contoh di layar (bukan entity game).");
    ImGui::Separator();
    ImGui::Checkbox("Enable ESP (contoh)", &g_esp.enabled);
    ImGui::Checkbox("ESP Box", &g_esp.box);
    ImGui::Checkbox("Skeleton ESP (estimasi dari kotak)", &g_esp.skeleton);
    ImGui::Checkbox("Health Bar", &g_esp.healthBar);
    ImGui::Checkbox("Snap Lines", &g_esp.snapLines);
    ImGui::Checkbox("Show Name", &g_esp.showName);
    ImGui::Checkbox("Show Distance", &g_esp.showDistance);
    ImGui::Checkbox("Show FOV circle", &g_esp.showFov);
    ImGui::SliderFloat("Max Distance (contoh)", &g_esp.maxDistance, 10.0f, 1000.0f, "%.0f m");
    ImGui::Separator();
    ImGui::Text("Warna ESP (contoh)");
    {
        const char *modes[] = {"Fixed colors", "Rainbow (spectrum)"};
        int mode = DemoIsRainbowMode() ? 1 : 0;
        if (ImGui::Combo("Color mode", &mode, modes, 2))
            g_esp.colorMode = mode == 1 ? "rainbow" : "fixed";
    }
    if (DemoIsRainbowMode())
    {
        if (ImGui::SliderFloat("Rainbow speed", &g_esp.rainbowSpeed, 0.5f, 3.0f, "%.1fx"))
            g_esp.rainbowSpeed = std::clamp(g_esp.rainbowSpeed, 0.5f, 3.0f);
        // Live preview swatch: warna entity saat ini.
        ImVec4 preview = DemoRainbowColor((float)ImGui::GetTime(), g_esp.rainbowSpeed);
        ImGui::ColorButton("##demoRainbowPreview", preview, ImGuiColorEditFlags_NoPicker, ImVec2(48, 0));
        ImGui::SameLine();
        ImGui::TextDisabled("Box, snap lines & skeleton mengikuti hue ini.");
    }
    ImGui::TextDisabled("Target class / HP getter tidak berlaku di demo.");
}

static void DrawEstimatedSkeletonDemo(ImDrawList *draw, ImVec2 top, ImVec2 bottom, ImU32 color, float thick)
{
    float w = bottom.x - top.x;
    float h = bottom.y - top.y;
    auto P = [&](float fx, float fy) { return ImVec2(top.x + w * fx, top.y + h * fy); };
    ImVec2 head = P(0.5f, 0.09f), neck = P(0.5f, 0.18f), chest = P(0.5f, 0.30f), hip = P(0.5f, 0.54f);
    ImVec2 ls = P(0.16f, 0.25f), le = P(0.06f, 0.43f), lh = P(0.10f, 0.61f);
    ImVec2 rs = P(0.84f, 0.25f), re = P(0.94f, 0.43f), rh = P(0.90f, 0.61f);
    ImVec2 lk = P(0.30f, 0.77f), lf = P(0.28f, 0.98f);
    ImVec2 rk = P(0.70f, 0.77f), rf = P(0.72f, 0.98f);
    const ImVec2 links[][2] = {{head, neck}, {neck, chest}, {chest, hip}, {chest, ls}, {ls, le}, {le, lh},
                               {chest, rs}, {rs, re}, {re, rh}, {hip, lk}, {lk, lf}, {hip, rk}, {rk, rf}};
    for (auto &l : links)
    {
        draw->AddLine(l[0], l[1], IM_COL32(0, 0, 0, 100), thick + 2.0f);
        draw->AddLine(l[0], l[1], color, thick);
    }
    draw->AddCircle(head, thick * 3.5f, color, 24, thick);
}

void DrawEspOverlay()
{
    if (!g_esp.enabled)
        return;
    ImDrawList *draw = ImGui::GetBackgroundDrawList();
    ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0 || size.y <= 0)
        return;

    float t = (float)ImGui::GetTime();
    // Rainbow mode (REDESIGN §9.6, cermin Esp::Draw): satu warna spektrum
    // untuk seluruh entity — box, snap line, skeleton & FOV mengikuti hue
    // yang sama. Health bar tetap hijau/kuning/merah (mewakili HP).
    const bool rainbow = DemoIsRainbowMode();
    const ImU32 rainbowCol =
        rainbow ? ImGui::ColorConvertFloat4ToU32(DemoRainbowColor(t, g_esp.rainbowSpeed)) : 0;
    const ImU32 useCol = rainbow ? rainbowCol : IM_COL32(0, 255, 80, 255);
    const ImU32 useSkelCol = rainbow ? rainbowCol : IM_COL32(0, 220, 255, 255);
    const ImU32 fovCol = rainbow ? rainbowCol : IM_COL32(0, 255, 80, 160);
    if (g_esp.showFov)
    {
        ImVec2 c(size.x * 0.5f, size.y * 0.5f);
        draw->AddCircle(c, 210.0f, fovCol, 64, 1.5f);
    }

    struct Ent
    {
        const char *name;
        float fx, fy, fw, fh; // fraksi layar
        float hp;
        float dist;
    };
    const Ent ents[] = {
        {"DemoZombie", 0.30f, 0.30f, 0.10f, 0.34f, 0.75f, 42.0f},
        {"DemoPlayer", 0.62f, 0.42f, 0.08f, 0.26f, 0.45f, 87.0f},
    };
    ImVec2 topCenter(size.x * 0.5f, 0.0f);
    for (int i = 0; i < 2; i++)
    {
        const Ent &e = ents[i];
        float drift = sinf(t * 0.6f + (float)i * 2.0f) * 12.0f;
        ImVec2 top(size.x * e.fx + drift, size.y * e.fy);
        ImVec2 bottom(top.x + size.x * e.fw, top.y + size.y * e.fh);
        if (e.dist > g_esp.maxDistance)
            continue;
        ImU32 col = useCol;
        ImU32 black = IM_COL32(0, 0, 0, 255);
        if (g_esp.snapLines)
        {
            ImVec2 target(top.x + (bottom.x - top.x) * 0.5f, top.y);
            draw->AddLine(topCenter, target, black, 3.0f);
            draw->AddLine(topCenter, target, col, 1.2f);
        }
        if (g_esp.box)
        {
            draw->AddRectFilled(top, bottom, IM_COL32(0, 0, 0, 60), 0.0f);
            draw->AddRect(top, bottom, black, 0.0f, ImDrawFlags_None, 3.0f);
            draw->AddRect(top, bottom, col, 0.0f, ImDrawFlags_None, 1.2f);
        }
        if (g_esp.skeleton)
            DrawEstimatedSkeletonDemo(draw, top, bottom, useSkelCol, 1.6f);
        // Info: nama + jarak + health bar
        float infoW = 110.0f, infoH = 32.0f;
        float ix = top.x + (bottom.x - top.x) * 0.5f - infoW * 0.5f;
        float iy = top.y - infoH - 8.0f;
        if (iy < 0)
            iy = bottom.y + 8.0f;
        draw->AddRectFilled(ImVec2(ix, iy), ImVec2(ix + infoW, iy + infoH), IM_COL32(20, 20, 20, 200), 6.0f);
        draw->AddRect(ImVec2(ix, iy), ImVec2(ix + infoW, iy + infoH), IM_COL32(255, 255, 255, 40), 6.0f, 0, 1.2f);
        if (g_esp.showName)
            draw->AddText(ImVec2(ix + 6, iy + 6), IM_COL32(255, 255, 255, 230), e.name);
        if (g_esp.showDistance)
        {
            char dist[32]{0};
            snprintf(dist, sizeof(dist), "[%.0fM] (contoh)", e.dist);
            ImVec2 ts = ImGui::CalcTextSize(dist);
            draw->AddText(ImVec2(ix + infoW - ts.x - 6, iy + 6), IM_COL32(180, 180, 255, 230), dist);
        }
        if (g_esp.healthBar)
        {
            float hy = iy + infoH - 7.0f;
            draw->AddRectFilled(ImVec2(ix, hy), ImVec2(ix + infoW, hy + 4.0f), IM_COL32(40, 40, 40, 200), 4.0f);
            ImU32 hc = e.hp > 0.6f ? IM_COL32(100, 255, 100, 255)
                                   : (e.hp > 0.3f ? IM_COL32(255, 200, 0, 255) : IM_COL32(255, 80, 80, 255));
            draw->AddRectFilled(ImVec2(ix + 1, hy + 1), ImVec2(ix + (infoW - 2) * e.hp, hy + 3.0f), hc, 4.0f);
        }
    }
}

// ------------------------------------------------------------------
// Tab Generator (contoh)
// ------------------------------------------------------------------
struct DemoFeature
{
    std::string displayName;
    std::string className;
    std::string methodName;
    std::string libName;      // "libil2cpp.so" (contoh)
    std::string offsetHex;
    std::string patchHex;
    std::string originalHex;  // byte asli (contoh)
    std::string patchKind;
};

static std::vector<DemoFeature> g_demoFeatures;
static std::string g_generatedText;
static bool g_generatedReady = false;

void AddDemoFeature(const char *displayName)
{
    // displayName = "Demo.Class::Method"
    std::string full = displayName ? displayName : "";
    auto sep = full.find("::");
    std::string cls = sep == std::string::npos ? "Demo" : full.substr(0, sep);
    std::string m = sep == std::string::npos ? full : full.substr(sep + 2);
    for (auto &f : g_demoFeatures)
        if (f.displayName == full)
            return; // sudah ada
    DemoFeature f;
    f.displayName = full;
    f.className = cls;
    f.methodName = m;
    f.libName = "libil2cpp.so";
    f.offsetHex = "0x123456";       // offset CONTOH
    f.patchHex = "20008052C0035FD6"; // mov w0, #1; ret (ARM64, contoh)
    f.originalHex = "F50F00F9";      // byte asli (contoh)
    f.patchKind = "return_true";
    g_demoFeatures.push_back(f);
    g_generatedReady = false;
}

static std::string BuildDemoMainCpp(const std::string &projectName)
{
    // CONTOH hasil generate — struktur mengikuti template LGLTeam yang
    // BENAR (REDESIGN.md §8): daftar fitur dari GetFeatureList() +
    // SATU callback Changes(); TANPA JNI_OnLoad sendiri (itu milik
    // Menu/Setup.cpp), TANPA vector FeatureList global, TANPA global
    // Title/Heading/Icon (judul di Menu.cpp::Init(), ikon di
    // Menu.cpp::Icon()). Offset + patch bytes di bawah ini CONTOH.
    std::string out;
    out += "// SPDX-License-Identifier: GPL-3.0-only\n";
    out += "// CONTOH hasil generate — DEMO MODE (bukan dari game sungguhan).\n";
    out += "// Offset + patch bytes di bawah ini CONTOH.\n";
    out += "// File asli dibuat ModMenuGenerator dari method yang dipilih di\n";
    out += "// tab Tools saat game sungguhan jalan. Template: LGLTeam\n";
    out += "// Android-Mod-Menu (GPL-3.0) — letakkan file ini ke salinan\n";
    out += "// template itu (butuh Menu/, Includes/, KittyMemory, Dobby).\n\n";
    out += "#include \"Menu/Menu.hpp\"\n";
    out += "#include \"Menu/Jni.hpp\"\n";
    out += "#include \"Includes/Macros.h\"\n";
    out += "#include \"Includes/obfuscate.h\"\n";
    out += "#include \"KittyMemory/MemoryPatch.hpp\"\n";
    out += "#include \"dobby.h\"\n\n";
    out += "jobjectArray GetFeatureList(JNIEnv *env, jobject context) {\n";
    out += "    const char *features[] = {\n";
    out += "        \"Category_" + projectName + " (demo)\",\n";
    for (auto &f : g_demoFeatures)
        out += "        \"Toggle_" + f.className + "_" + f.methodName + "\", // " + f.displayName + " @ " +
               f.offsetHex + "\n";
    out += "    };\n";
    out += "    const jsize n = (jsize)(sizeof(features) / sizeof(features[0]));\n";
    out += "    jobjectArray ret = env->NewObjectArray(n, env->FindClass(\"java/lang/String\"), nullptr);\n";
    out += "    for (jsize i = 0; i < n; i++)\n";
    out += "        env->SetObjectArrayElement(ret, i, env->NewStringUTF(features[i]));\n";
    out += "    return ret;\n";
    out += "}\n\n";
    out += "void Changes(JNIEnv *env, jclass clazz, jobject obj,\n";
    out += "             jint featNum, jstring featName, jint value,\n";
    out += "             jlong Lvalue, jboolean boolean, jstring text) {\n";
    out += "    switch (featNum) {\n";
    for (size_t i = 0; i < g_demoFeatures.size(); i++)
    {
        auto &f = g_demoFeatures[i];
        out += "    case " + std::to_string(i) + ": // " + f.displayName + " @ " + f.offsetHex +
               " (" + f.patchKind + ")\n";
        out += "        PATCH_SWITCH(OBFUSCATE(\"" + f.libName + "\"), \"" + f.offsetHex + "\", \"" +
               f.patchHex + "\", boolean);\n";
        out += "        break;\n";
    }
    out += "    default: break;\n";
    out += "    }\n";
    out += "}\n";
    return out;
}

// Ubah string hex ("20008052C0035FD6") jadi daftar byte Lua ("0x20, 0x00, ...").
static std::string HexToLuaByteList(const std::string &hex)
{
    std::string out;
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        int hi = hexVal(hex[i]), lo = hexVal(hex[i + 1]);
        if (hi < 0 || lo < 0)
            continue;
        if (!out.empty())
            out += ", ";
        char buf[8]{0};
        snprintf(buf, sizeof(buf), "0x%02X", hi * 16 + lo);
        out += buf;
    }
    return out;
}

// CONTOH script Lua dari patch demo. target: 0 = Tool ini (tool.*),
// 1 = Game Guardian (gg.*). Sama seperti BuildDemoMainCpp, ini hanya
// contoh teks — tidak dijalankan di demo.
static std::string BuildDemoLuaScript(const std::string &projectName, int target)
{
    std::string out;
    out += "-- CONTOH script Lua — DEMO MODE (bukan dari game sungguhan).\n";
    out += "-- Dibuat dari patch demo tab Tools (offset + bytes contoh).\n";
    if (target == 1)
    {
        out += "-- Target: Game Guardian (API gg.*). GG tidak bisa memanggil\n";
        out += "-- method IL2CPP by name — patch ditulis sebagai byte mentah\n";
        out += "-- ke alamat (base lib + offset) lewat gg.setValues.\n\n";
        out += "local libBase = 0\n";
        out += "for _, r in ipairs(gg.getRangesList(\"libil2cpp.so\")) do\n";
        out += "  if r.type:sub(1, 1) == \"r\" then libBase = r.start break end\n";
        out += "end\n";
        out += "if libBase == 0 then gg.toast(\"libil2cpp.so tidak ketemu\") return end\n\n";
        out += "local function writeBytes(addr, bytes)\n";
        out += "  local t = {}\n";
        out += "  for i, b in ipairs(bytes) do\n";
        out += "    t[#t + 1] = { address = addr + i - 1, flags = gg.TYPE_BYTE, value = b }\n";
        out += "  end\n";
        out += "  return gg.setValues(t)\n";
        out += "end\n\n";
        for (auto &f : g_demoFeatures)
        {
            out += "-- " + f.displayName + " @ " + f.offsetHex + " (" + f.patchKind + ")\n";
            out += "local feat_" + f.methodName + "_patch = {" + HexToLuaByteList(f.patchHex) + "}\n";
            out += "local feat_" + f.methodName + "_orig = {" + HexToLuaByteList(f.originalHex) + "}\n";
        }
        out += "\n-- (demo) Menu gg.choice + toggle per fitur mengikuti pola di atas.\n";
        out += "gg.toast(\"ModMenu_" + projectName + " (demo, GG) siap\")\n";
        return out;
    }
    out += "-- Target: tool ini (binding tool.*). Script ini mendefinisikan\n";
    out += "-- tabel global `menu` — toggle memanggil tool.patchReturnTrue /\n";
    out += "-- tool.restorePatch saat dijalankan di tab Lua.\n\n";
    out += "menu = {\n";
    for (auto &f : g_demoFeatures)
    {
        out += "  { type = \"toggle\", label = \"" + f.displayName + "\", value = false,\n";
        out += "    onToggle = function(on)\n";
        out += "      if on then tool.patchReturnTrue(\"" + f.className + "\", \"" + f.methodName + "\")\n";
        out += "      else tool.restorePatch(\"" + f.className + "\", \"" + f.methodName + "\") end\n";
        out += "    end },\n";
    }
    out += "}\n";
    return out;
}

void DrawGeneratorTab()
{
    static char projectName[64] = "MyModMenu";
    ImGui::InputText("Project name", projectName, sizeof(projectName));
    ImGui::Text("Features (contoh): %zu", g_demoFeatures.size());
    for (auto &f : g_demoFeatures)
        ImGui::BulletText("%s @ %s (%s)", f.displayName.c_str(), f.offsetHex.c_str(), f.patchKind.c_str());
    ImGui::TextWrapped("Tambah fitur dari tab Tools (\"Add to Mod Menu\"). "
                       "Generate di sini hanya CONTOH — file tidak ditulis.");
    static int demoLuaTarget = 0;
    const char *demoTargets[] = {"Tool ini (tool.*)", "Game Guardian (gg.*)"};
    ImGui::Combo("Target script Lua", &demoLuaTarget, demoTargets, 2);
    if (ImGui::Button("Generate main.cpp (contoh)"))
    {
        if (g_demoFeatures.empty())
        {
            g_generatedText = "// (demo) Belum ada fitur — tambah dulu dari tab Tools.";
            g_generatedReady = true;
        }
        else
        {
            g_generatedText = BuildDemoMainCpp(projectName);
            g_generatedReady = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Generate Lua Script (contoh)"))
    {
        if (g_demoFeatures.empty())
        {
            g_generatedText = "-- (demo) Belum ada fitur — tambah dulu dari tab Tools.";
            g_generatedReady = true;
        }
        else
        {
            g_generatedText = BuildDemoLuaScript(projectName, demoLuaTarget);
            g_generatedReady = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear features"))
    {
        g_demoFeatures.clear();
        g_generatedReady = false;
    }
    if (g_generatedReady)
    {
        ImGui::Separator();
        ImGui::Text("Hasil generate (contoh):");
        static char genBuf[8192]{0};
        strncpy(genBuf, g_generatedText.c_str(), sizeof(genBuf) - 1);
        ImGui::InputTextMultiline("##demoGenerated", genBuf, sizeof(genBuf),
                                  ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.6f),
                                  ImGuiInputTextFlags_ReadOnly);
        if (ImGui::Button("Copy"))
            ImGui::SetClipboardText(g_generatedText.c_str());
    }
}

// ------------------------------------------------------------------
// Tab Lua (lua_State sendiri — hanya tool.log)
// ------------------------------------------------------------------
static lua_State *g_demoLua = nullptr;
static std::string g_demoLuaOut;
static bool g_demoLuaReady = false;

static int DemoLuaLog(lua_State *ls)
{
    const char *msg = luaL_checkstring(ls, 1);
    g_demoLuaOut += msg;
    g_demoLuaOut += '\n';
    return 0;
}

static void EnsureDemoLua()
{
    if (g_demoLuaReady)
        return;
    g_demoLuaReady = true;
    g_demoLua = luaL_newstate();
    if (!g_demoLua)
    {
        g_demoLuaOut = "Demo Lua: luaL_newstate gagal.\n";
        return;
    }
    luaL_openlibs(g_demoLua);
    lua_newtable(g_demoLua);
    lua_pushcfunction(g_demoLua, DemoLuaLog);
    lua_setfield(g_demoLua, -2, "log");
    lua_setglobal(g_demoLua, "tool");
}

// ---- Menu dari script (tabel global `menu`, cermin LuaRunner) ----
struct DemoMenuItem
{
    std::string type;
    std::string label;
    bool value = false;
    double minValue = 0.0;
    double maxValue = 1.0;
    double sliderValue = 0.0;
    int onToggleRef = -1;
    int onPressRef = -1;
    int onChangeRef = -1;
};
static std::vector<DemoMenuItem> g_demoMenuItems;

static void ClearDemoMenuRefs()
{
    if (!g_demoLua)
    {
        g_demoMenuItems.clear();
        return;
    }
    for (auto &it : g_demoMenuItems)
    {
        if (it.onToggleRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onToggleRef);
        if (it.onPressRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onPressRef);
        if (it.onChangeRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onChangeRef);
    }
    g_demoMenuItems.clear();
}

// Ambil field fungsi dari tabel item di puncak stack; kembalikan
// registry ref (>= 0) atau -1. Mengonsumsi nilai field.
static int RefField(lua_State *ls, const char *field)
{
    lua_getfield(ls, -1, field);
    if (lua_isfunction(ls, -1))
        return luaL_ref(ls, LUA_REGISTRYINDEX);
    lua_pop(ls, 1);
    return -1;
}

static void ParseDemoMenu()
{
    ClearDemoMenuRefs();
    if (!g_demoLua)
        return;
    lua_getglobal(g_demoLua, "menu");
    if (!lua_istable(g_demoLua, -1))
    {
        lua_pop(g_demoLua, 1);
        return;
    }
    lua_pushnil(g_demoLua);
    while (lua_next(g_demoLua, -2) != 0)
    {
        // key di -2, tabel item di -1
        if (lua_istable(g_demoLua, -1))
        {
            DemoMenuItem it;
            lua_getfield(g_demoLua, -1, "type");
            const char *t = lua_tostring(g_demoLua, -1);
            it.type = t ? t : "";
            lua_pop(g_demoLua, 1);
            lua_getfield(g_demoLua, -1, "label");
            const char *lb = lua_tostring(g_demoLua, -1);
            if (!lb)
            {
                lua_pop(g_demoLua, 1);
                lua_getfield(g_demoLua, -1, "name");
                lb = lua_tostring(g_demoLua, -1);
            }
            it.label = lb ? lb : "";
            lua_pop(g_demoLua, 1);
            lua_getfield(g_demoLua, -1, "value");
            if (lua_isboolean(g_demoLua, -1))
                it.value = lua_toboolean(g_demoLua, -1) != 0;
            else if (lua_isnumber(g_demoLua, -1))
                it.sliderValue = lua_tonumber(g_demoLua, -1);
            lua_pop(g_demoLua, 1);
            lua_getfield(g_demoLua, -1, "min");
            if (lua_isnumber(g_demoLua, -1))
                it.minValue = lua_tonumber(g_demoLua, -1);
            lua_pop(g_demoLua, 1);
            lua_getfield(g_demoLua, -1, "max");
            if (lua_isnumber(g_demoLua, -1))
                it.maxValue = lua_tonumber(g_demoLua, -1);
            lua_pop(g_demoLua, 1);
            it.onToggleRef = RefField(g_demoLua, "onToggle");
            it.onPressRef = RefField(g_demoLua, "onPress");
            it.onChangeRef = RefField(g_demoLua, "onChange");
            // alias generik `action` bila handler spesifik tidak ada
            if (it.onToggleRef < 0 && it.onPressRef < 0 && it.onChangeRef < 0)
            {
                int a = RefField(g_demoLua, "action");
                if (it.type == "toggle")
                    it.onToggleRef = a;
                else if (it.type == "button")
                    it.onPressRef = a;
                else if (it.type == "slider")
                    it.onChangeRef = a;
                else if (a >= 0)
                    luaL_unref(g_demoLua, LUA_REGISTRYINDEX, a);
            }
            if (it.type == "toggle" || it.type == "button" || it.type == "slider")
                g_demoMenuItems.push_back(it);
            else
            {
                if (it.onToggleRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onToggleRef);
                if (it.onPressRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onPressRef);
                if (it.onChangeRef >= 0) luaL_unref(g_demoLua, LUA_REGISTRYINDEX, it.onChangeRef);
            }
        }
        lua_pop(g_demoLua, 1); // pop value, lanjut key berikutnya
    }
    lua_pop(g_demoLua, 1); // pop tabel `menu`
}

// Panggil handler Lua (ref registry). pushArgs mendorong argumen ke
// stack setelah fungsi. Error dicatat ke output, tidak crash.
template <typename PushArgs>
static void CallDemoMenuHandler(int ref, PushArgs &&pushArgs)
{
    if (ref < 0 || !g_demoLua)
        return;
    lua_rawgeti(g_demoLua, LUA_REGISTRYINDEX, ref);
    int base = lua_gettop(g_demoLua);
    pushArgs();
    int nargs = lua_gettop(g_demoLua) - base;
    if (lua_pcall(g_demoLua, nargs, 0, 0) != LUA_OK)
    {
        const char *err = lua_tostring(g_demoLua, -1);
        g_demoLuaOut += std::string("Menu handler error: ") + (err ? err : "?") + "\n";
        lua_pop(g_demoLua, 1);
    }
}

void DrawLuaTab()
{
    EnsureDemoLua();
    static char scriptBuf[4096] =
        "-- Demo Lua — script ini mendefinisikan tabel `menu` (tampil di bawah)\n"
        "menu = {\n"
        "  { type = \"toggle\", label = \"God Mode\", value = false,\n"
        "    onToggle = function(on) tool.log(\"God Mode \" .. (on and \"ON\" or \"OFF\")) end },\n"
        "  { type = \"toggle\", label = \"Unlimited Gems\", value = false,\n"
        "    onToggle = function(on) tool.log(\"Unlimited Gems \" .. (on and \"ON\" or \"OFF\")) end },\n"
        "  { type = \"slider\", label = \"Time Scale\", min = 0.5, max = 3.0, value = 1.0,\n"
        "    onChange = function(v) tool.log(\"Time Scale: \" .. v) end },\n"
        "}\n"
        "tool.log(\"hello dari demo Lua\")\n";
    ImGui::TextWrapped("Demo Lua 5.4.7 — hanya tool.log. tool.findClass / "
                       "tool.call / tool.patchReturnTrue butuh game.");
    ImGui::InputTextMultiline("##demoLuaScript", scriptBuf, sizeof(scriptBuf),
                              ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.5f));
    if (ImGui::Button("Run", ImVec2(120, 0)))
    {
        if (!g_demoLua)
        {
            g_demoLuaOut += "Demo Lua belum siap.\n";
        }
        else if (luaL_dostring(g_demoLua, scriptBuf) != LUA_OK)
        {
            const char *err = lua_tostring(g_demoLua, -1);
            g_demoLuaOut += std::string("Lua error: ") + (err ? err : "?") + "\n";
            lua_pop(g_demoLua, 1);
        }
        else
        {
            ParseDemoMenu();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear output", ImVec2(140, 0)))
        g_demoLuaOut.clear();
    ImGui::SameLine();
    ImGui::TextDisabled("(script hanya di memori — tidak disimpan ke file di demo)");
    ImGui::Separator();
    ImGui::TextUnformatted(g_demoLuaOut.c_str());
    if (!g_demoMenuItems.empty())
    {
        ImGui::SeparatorText("Menu dari script");
        for (size_t i = 0; i < g_demoMenuItems.size(); i++)
        {
            auto &it = g_demoMenuItems[i];
            if (it.type == "toggle")
            {
                bool v = it.value;
                if (ImGui::Checkbox(it.label.c_str(), &v))
                {
                    it.value = v;
                    CallDemoMenuHandler(it.onToggleRef, [v]() { lua_pushboolean(g_demoLua, v); });
                }
            }
            else if (it.type == "button")
            {
                if (ImGui::Button(it.label.c_str()))
                    CallDemoMenuHandler(it.onPressRef, []() {});
            }
            else if (it.type == "slider")
            {
                float v = (float)it.sliderValue;
                if (ImGui::SliderFloat(it.label.c_str(), &v, (float)it.minValue, (float)it.maxValue))
                {
                    it.sliderValue = v;
                    CallDemoMenuHandler(it.onChangeRef, [v]() { lua_pushnumber(g_demoLua, v); });
                }
            }
        }
    }
}

// ------------------------------------------------------------------
// Tab AI Agent (contoh)
// ------------------------------------------------------------------
void DrawAiTab()
{
    ImGui::TextWrapped("Demo AI Agent — UI contoh. Discover Models mengisi "
                       "model contoh; Run agent TIDAK dijalankan di demo.");
    static int kind = 0;
    static bool installUnavailable = false;
    const char *providers[] = {"opencode (default)", "Custom OpenAI-compatible", "Local server"};
    ImGui::Combo("Provider", &kind, providers, 3);
    static char baseUrlBuf[256] = "http://127.0.0.1:11434/v1";
    if (kind != 0)
        ImGui::InputText("Base URL", baseUrlBuf, sizeof(baseUrlBuf));
    if (kind != 0)
        ImGui::TextDisabled("API key diatur di pengaturan Android (AiAgentConfig), bukan di sini.");
    static std::vector<AiAgent::ModelInfo> models;
    static int selectedModel = -1;
    if (ImGui::Button("Discover Models"))
    {
        models = {{"anthropic/claude-sonnet-4-5", "anthropic", "anthropic/claude-sonnet-4-5 (contoh)"},
                  {"openai/gpt-5", "openai", "openai/gpt-5 (contoh)"},
                  {"google/gemini-2.5-pro", "google", "google/gemini-2.5-pro (contoh)"}};
        selectedModel = 0;
    }
    if (!models.empty())
    {
        std::vector<const char *> labels;
        for (auto &m : models)
            labels.push_back(m.id.c_str());
        ImGui::Combo("Model", &selectedModel, labels.data(), (int)labels.size());
    }
    else
    {
        ImGui::TextDisabled("No models yet — press Discover Models.");
    }
    ImGui::Separator();
    // --- Thinking + AGENTS.md picker (REDESIGN §9.2, demo) ---
    // Thinking: state demo lokal, default Medium (cermin tab AI asli).
    static int demoThinking = 2;
    const char *demoThinkingLevels[] = {"Off", "Low", "Medium", "High"};
    ImGui::Combo("Thinking", &demoThinking, demoThinkingLevels, 4);
    ImGui::TextDisabled("Reasoning effort (contoh — tidak diteruskan ke mana pun di demo).");
    // AGENTS.md picker ASLI (bukan simulasi): SAF picker via Java bridge,
    // sama seperti tab AI asli. Hasilnya kembali lewat JNI
    // SetAgentsMdPath() dan dibaca di sini dari memori saja
    // (PickedAgentsMdDisplayPath() — tanpa file I/O).
    static std::string demoAgentsMdPath;
    static bool demoPickerUnavailable = false;
    {
        std::string picked = AiAgent::PickedAgentsMdDisplayPath();
        if (!picked.empty())
            demoAgentsMdPath = picked;
    }
    ImGui::Text("AGENTS.md (demo)");
    ImGui::TextWrapped("File: %s", demoAgentsMdPath.empty() ? "(belum dipilih — contoh: agents-md/AGENTS.md)"
                                                             : demoAgentsMdPath.c_str());
    if (ImGui::Button("Pilih AGENTS.md"))
    {
        if (!AiAgent::PickAgentsMdViaJava())
            demoPickerUnavailable = true;
        else
            demoPickerUnavailable = false;
    }
    if (demoPickerUnavailable)
        ImGui::TextWrapped("Picker hanya tersedia saat aplikasi Libtool berjalan sendiri "
                           "(mode inject tidak punya Java bridge).");
    ImGui::Separator();
    // --- Providers demo (ala screenshot OpenCode) ---
    // Provider contoh statis — tidak ada yang disimpan.
    ImGui::SeparatorText("Providers (demo)");
    ImGui::BulletText("HideAi — OpenAI-compatible");
    ImGui::TextDisabled("  https://api.hideai.example/v1");
    ImGui::TextDisabled("  API key: •••• (contoh, key tidak disimpan)");
    {
        // Model picker demo: model ditampilkan sebagai "Provider/model".
        static int demoProviderModelSel = 0;
        const char *demoModelLabels[] = {"HideAi/llama3.1", "HideAi/qwen2.5-coder"};
        ImGui::Combo("Model (demo provider)", &demoProviderModelSel, demoModelLabels, 2);
    }
    if (ImGui::Button("Add a custom provider"))
        ImGui::OpenPopup("DemoAddCustomProvider");
    // Dialog demo: TIDAK MENYIMPAN apa pun — Save hanya menutup dialog.
    if (ImGui::BeginPopupModal("DemoAddCustomProvider", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Demo — tidak disimpan");
        ImGui::TextWrapped("Provider yang ditambahkan di sini hanya contoh dan hilang "
                           "saat dialog ditutup.");
        static char demoProvName[128] = "";
        static int demoProvType = 0;
        static char demoProvUrl[256] = "";
        static char demoProvKey[256] = "";
        static char demoProvModelBuf[128] = "";
        static std::vector<std::string> demoProvModels;
        static std::string demoFetchNote;
        const char *demoProvTypes[] = {"OpenAI-compatible", "Anthropic"};
        ImGui::InputText("Name", demoProvName, sizeof(demoProvName));
        ImGui::Combo("Type", &demoProvType, demoProvTypes, 2);
        ImGui::InputText("Base URL", demoProvUrl, sizeof(demoProvUrl));
        ImGui::InputText("API key", demoProvKey, sizeof(demoProvKey), ImGuiInputTextFlags_Password);
        ImGui::TextDisabled("API key opsional — tidak disimpan di demo.");
        ImGui::Separator();
        ImGui::Text("Models");
        if (ImGui::Button("Fetch from endpoint (demo)"))
        {
            demoProvModels = {"demo-model-a", "demo-model-b"};
            demoFetchNote = "Demo: model contoh diisi (tidak benar-benar fetch).";
        }
        if (!demoFetchNote.empty())
            ImGui::TextDisabled("%s", demoFetchNote.c_str());
        ImGui::InputText("Model id", demoProvModelBuf, sizeof(demoProvModelBuf));
        ImGui::SameLine();
        if (ImGui::Button("+") && demoProvModelBuf[0] != '\0')
        {
            demoProvModels.emplace_back(demoProvModelBuf);
            demoProvModelBuf[0] = '\0';
        }
        for (size_t mi = 0; mi < demoProvModels.size(); mi++)
        {
            ImGui::BulletText("%s", demoProvModels[mi].c_str());
            ImGui::SameLine();
            char delLabel[32]{0};
            snprintf(delLabel, sizeof(delLabel), "x##demoProvModel_%zu", mi);
            if (ImGui::Button(delLabel))
            {
                demoProvModels.erase(demoProvModels.begin() + (long)mi);
                break;
            }
        }
        ImGui::Separator();
        if (ImGui::Button("Cancel", ImVec2(120, 0)))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Save", ImVec2(120, 0)))
            ImGui::CloseCurrentPopup(); // demo: Save HANYA menutup dialog
        ImGui::EndPopup();
    }
    ImGui::Separator();
    // Install opencode ASLI (bukan simulasi): jalan bila lib berada di
    // proses APK sendiri (bridge Java tersedia). Binary mendarat di folder
    // aplikasi; untuk mode inject, salin manual ke folder data game.
    ImGui::Text("opencode (binary AI agent):");
    if (ImGui::Button("Install opencode (download ~270 MB)"))
    {
        if (!InstallOpencodeViaJava())
            installUnavailable = true;
    }
    {
        std::string instStatus = GetOpencodeInstallStatus();
        if (!instStatus.empty())
            ImGui::TextWrapped("Installer: %s", instStatus.c_str());
    }
    if (installUnavailable)
        ImGui::TextWrapped("Install tidak tersedia di proses ini — buka aplikasi Libtool "
                           "sendiri untuk mengunduh (mode inject tidak punya Java bridge).");
    ImGui::TextDisabled("Binary tersimpan di folder aplikasi; untuk mode inject, salin manual "
                        "ke folder data game (lihat DESIGN.md).");
    ImGui::Separator();
    ImGui::Text("AGENTS.md (contoh — hanya di memori di demo)");
    static std::string agentsText;
    static bool agentsLoaded = false;
    if (!agentsLoaded)
    {
        agentsLoaded = true;
        agentsText = AiAgent::DefaultAgentsMd();
    }
    static char agentsBuf[8192]{0};
    static bool agentsCopied = false;
    if (!agentsCopied)
    {
        agentsCopied = true;
        strncpy(agentsBuf, agentsText.c_str(), sizeof(agentsBuf) - 1);
    }
    ImGui::InputTextMultiline("##demoAgentsMd", agentsBuf, sizeof(agentsBuf), ImVec2(-1, 200));
    static bool savedNote = false;
    if (ImGui::Button("Save AGENTS.md"))
        savedNote = true;
    if (savedNote)
        ImGui::TextDisabled("Disimpan di memori (demo) — tidak ditulis ke file.");
    ImGui::Separator();
    ImGui::Text("Ask agent (headless run):");
    static char taskBuf[1024]{0};
    ImGui::InputTextMultiline("##demoAiTask", taskBuf, sizeof(taskBuf), ImVec2(-1, 100));
    if (ImGui::Button("Run agent"))
        ImGui::TextWrapped("Demo mode: agent tidak dijalankan (butuh opencode + game).");
}

} // namespace Demo
