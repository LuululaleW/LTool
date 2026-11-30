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

void DrawTools()
{
    EnsureStates();
    ImGui::TextWrapped("Demo classes — data contoh statis, bukan dari game.");
    ImGui::Separator();
    for (size_t ci = 0; ci < kDemoClasses.size(); ci++)
    {
        ImGui::PushID((int)ci);
        if (ImGui::CollapsingHeader(kDemoClasses[ci].name))
        {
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
};

static DemoEspState g_esp;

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
    if (g_esp.showFov)
    {
        ImVec2 c(size.x * 0.5f, size.y * 0.5f);
        draw->AddCircle(c, 210.0f, IM_COL32(0, 255, 80, 160), 64, 1.5f);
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
        ImU32 col = IM_COL32(0, 255, 80, 255);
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
            DrawEstimatedSkeletonDemo(draw, top, bottom, IM_COL32(0, 220, 255, 255), 1.6f);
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
    std::string offsetHex;
    std::string patchHex;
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
    f.offsetHex = "0x123456";       // offset CONTOH
    f.patchHex = "20008052C0035FD6"; // mov w0, #1; ret (ARM64, contoh)
    f.patchKind = "return_true";
    g_demoFeatures.push_back(f);
    g_generatedReady = false;
}

static std::string BuildDemoMainCpp(const std::string &projectName)
{
    std::string out;
    out += "// SPDX-License-Identifier: GPL-3.0-only\n";
    out += "// CONTOH hasil generate — DEMO MODE (bukan dari game sungguhan).\n";
    out += "// Offset + patch bytes di bawah ini CONTOH (0x123456, mov w0,#1; ret).\n";
    out += "// File asli dibuat ModMenuGenerator dari method yang dipilih di\n";
    out += "// tab Tools saat game sungguhan jalan. Template: LGLTeam\n";
    out += "// Android-Mod-Menu (GPL-3.0) — letakkan file ini ke salinan\n";
    out += "// template itu (butuh Menu/, Includes/, KittyMemory, Dobby).\n\n";
    out += "#include \"Menu/Menu.h\"\n";
    out += "#include \"Includes/Macros.h\"\n";
    out += "#include \"Includes/obfuscate.h\"\n";
    out += "#include \"KittyMemory/MemoryPatch.h\"\n\n";
    out += "std::string Title = \"" + projectName + " (demo)\";\n";
    out += "std::string Heading = \"Demo features\";\n";
    out += "std::string Icon = \"\";\n";
    out += "int IconSize = 100;\n";
    out += "std::string Toast = \"\";\n\n";
    out += "std::vector<std::string> FeatureList = {\n";
    for (auto &f : g_demoFeatures)
        out += "    \"Toggle_" + f.className + "_" + f.methodName + "\",\n";
    out += "};\n\n";
    out += "// offset (contoh) + patch hex (contoh) per fitur:\n";
    for (size_t i = 0; i < g_demoFeatures.size(); i++)
    {
        auto &f = g_demoFeatures[i];
        out += "// [" + std::to_string(i) + "] " + f.displayName + " @ " + f.offsetHex + " : " + f.patchHex +
               " (" + f.patchKind + ")\n";
    }
    out += "\nvoid changeToggle(int featNum, bool enabled) {\n";
    out += "    // (demo) Di build sungguhan: MemoryPatch::createWithHex(\n";
    out += "    //   \"libil2cpp.so\", offset, patchHex)->Modify()/Restore().\n";
    out += "    (void)featNum; (void)enabled;\n}\n";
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

void DrawLuaTab()
{
    EnsureDemoLua();
    static char scriptBuf[4096] =
        "-- Demo Lua (tanpa game: hanya tool.log yang aktif)\n"
        "tool.log(\"hello dari demo Lua\")\n"
        "for i = 1, 3 do tool.log(\"hitung: \" .. i) end\n"
        "-- tool.findClass / tool.call butuh game sungguhan\n";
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
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear output", ImVec2(140, 0)))
        g_demoLuaOut.clear();
    ImGui::SameLine();
    ImGui::TextDisabled("(script hanya di memori — tidak disimpan ke file di demo)");
    ImGui::Separator();
    ImGui::TextUnformatted(g_demoLuaOut.c_str());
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
