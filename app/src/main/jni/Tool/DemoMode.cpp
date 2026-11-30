// DemoMode.cpp — Libtool 1.0-dev (mode DEMO / PREVIEW)
//
// Lihat DemoMode.h untuk aturan modul ini. Ringkasnya: TIDAK ADA
// panggilan Il2cpp::*, TIDAK ADA akses file via getDataPath, TIDAK
// ADA patch/call sungguhan. State ESP demo + UI Tools demo (split,
// urutan, favorit) TERSIMPAN antar-restart lewat SharedPreferences
// (LibtoolPrefs, bridge di Main.cpp); state lain tetap di memori
// (static) dan hilang saat aplikasi ditutup.

#include "Tool/DemoMode.h"
#include "Tool/AiAgent.h" // hanya DefaultAgentsMd() (string literal murni)
#include "Tool/Disassembler.h"
#include "Tool/ModMenuGenerator.h" // hanya CopyToClipboard/ExportText (bridge Java, aman di APK demo)
#include "Tool/Pseudocode.h"
#include "imgui/imgui.h"
#include "nlohmann/json.hpp"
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
#include <fstream>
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
    // Status Copy Opcode demo (persisten — bukan teks 1 frame).
    static std::string demoOpcodeCopyStatus;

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
            // T16 (SWEEP, fix round 2): tombol Call di demo DINONAKTIFKAN
            // tapi tetap terlihat, berlabel "(demo)" — jangan pura-pura
            // berhasil. Penjelasan yang sama tampil terus di bawahnya
            // (bukan hanya sesudah klik).
            ImGui::BeginDisabled(true);
            ImGui::Button("Call (demo)");
            ImGui::EndDisabled();
            ImGui::TextDisabled("Demo: Call tidak dijalankan — tidak ada game.\n"
                                "Contoh tampilan hasil (bukan dari game): %s() -> %s  (contoh)",
                                m.name, m.exampleResult);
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
                // T16: preset Patcher DINONAKTIFKAN di demo (label demo) —
                // mengkliknya dulu mengeset penanda [PATCHED-contoh] yang
                // terlihat seperti patch sungguhan.
                char label[160]{0};
                snprintf(label, sizeof(label), "%s (%d) (demo)", m.presetTitle, m.presetScore);
                ImGui::BeginDisabled(true);
                ImGui::Button(label);
                ImGui::EndDisabled();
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
            // T16: "Add to Mod Menu" DINONAKTIFKAN di demo — di game tombol
            // ini menambah patch NYATA ke generator; di demo tidak ada
            // patch nyata untuk ditambahkan. Fitur contoh untuk tab
            // Generator ditambahkan dari tombol "Tambah fitur contoh"
            // di tab Generator sendiri (bukan dari sini).
            ImGui::BeginDisabled(true);
            ImGui::Button("Add to Mod Menu (demo)");
            ImGui::EndDisabled();
            ImGui::TextDisabled("Demo: tidak ada patch nyata untuk ditambahkan ke generator.");
            ImGui::EndTabItem();
        }
        // --- Opcode (4-pane ala IDA — Workstream 4, REDESIGN §14) ---
        // Byte ARM64 ASLI dari Pseudocode::DemoForMethod (bukan byte
        // acak): didekode ulang oleh Disassembler lalu dilifter jadi
        // pseudo-C. AddCoins menampilkan string "UserGoldBarsAmount".
        if (ImGui::BeginTabItem("Opcode"))
        {
            const Pseudocode::DemoMethodData *demo = Pseudocode::DemoForMethod(m.name);
            static const uint8_t kGenericBytes[] = {0x20, 0x00, 0x80, 0x52, // mov w0, #1
                                                    0xC0, 0x03, 0x5F, 0xD6}; // ret
            const std::vector<uint8_t> demoBytes =
                demo ? demo->bytes
                     : std::vector<uint8_t>(kGenericBytes, kGenericBytes + sizeof(kGenericBytes));
            const uint64_t demoBase = demo ? demo->baseAddress : 0x1000;
            auto insns = Disassembler::DisassembleBytes(demoBytes.data(), demoBytes.size(), demoBase, 32);
            Pseudocode::Options popt;
            if (demo)
            {
                popt.strings = demo->strings;
                popt.symbols = demo->symbols;
                popt.paramNames = demo->paramNames;
                popt.returnType = demo->returnType;
                popt.funcName = demo->name;
            }
            if (ImGui::BeginTabBar("##demoOpcodeViews"))
            {
                if (ImGui::BeginTabItem("Disassembly"))
                {
                    ImGui::Text("Capstone: %s",
                                Disassembler::Available()
                                    ? "OK (via Frida)"
                                    : "tidak tersedia di demo — dekoder ARM64 minimal");
                    ImGui::TextUnformatted(Disassembler::Format(insns).c_str());
                    // G14 (sapu sejenis): Copy lewat bridge Java, bukan
                    // SetClipboardText (no-op di backend Android ini).
                    if (ImGui::Button("Copy"))
                        demoOpcodeCopyStatus =
                            ModMenuGenerator::CopyToClipboard(Disassembler::Format(insns))
                                ? "Disalin."
                                : "Copy gagal (butuh Java bridge).";
                    if (!demoOpcodeCopyStatus.empty())
                        ImGui::TextDisabled("%s", demoOpcodeCopyStatus.c_str());
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Pseudocode"))
                {
                    auto lines = Pseudocode::Build(insns, popt);
                    ImGui::TextDisabled("Pseudo-C perkiraan (contoh demo) — bukan decompiler IDA.");
                    Pseudocode::Draw(lines);
                    if (ImGui::Button("Copy"))
                        demoOpcodeCopyStatus =
                            ModMenuGenerator::CopyToClipboard(Pseudocode::ToPlainText(lines))
                                ? "Disalin."
                                : "Copy gagal (butuh Java bridge).";
                    if (!demoOpcodeCopyStatus.empty())
                        ImGui::TextDisabled("%s", demoOpcodeCopyStatus.c_str());
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Hex View"))
                {
                    std::string hex = Disassembler::FormatHexView(demoBytes, demoBase);
                    ImGui::TextUnformatted(hex.c_str());
                    if (ImGui::Button("Copy"))
                        demoOpcodeCopyStatus = ModMenuGenerator::CopyToClipboard(hex)
                                                   ? "Disalin."
                                                   : "Copy gagal (butuh Java bridge).";
                    if (!demoOpcodeCopyStatus.empty())
                        ImGui::TextDisabled("%s", demoOpcodeCopyStatus.c_str());
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Strings"))
                {
                    auto strings = Disassembler::FindStrings(demoBytes, demoBase);
                    if (demo)
                        for (const auto &[addr, text] : demo->strings)
                            ImGui::Text("0x%012llX: \"%s\" (dirujuk ADRP+ADD)",
                                        (unsigned long long)addr, text.c_str());
                    if (strings.empty() && !demo)
                        ImGui::TextDisabled("Tidak ada string di byte contoh ini.");
                    else if (!demo)
                        for (const auto &s : strings)
                            ImGui::Text("0x%012llX: \"%s\"", (unsigned long long)s.address,
                                        s.text.c_str());
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::TextDisabled("Byte contoh ARM64 — bukan dari game.");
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

// State UI Tools demo — file-scope (bukan lokal DrawTools) supaya bisa
// disimpan/dipulihkan (SaveDemoUiSettings/LoadDemoUiSettings, via
// SharedPreferences). Default: split AKTIF, class pertama terpilih.
static bool g_demoSplit = true;
static int g_demoSelected = 0;
// T26: default Sort A-Z disamakan dengan inject (false — ClassesTab.h:145).
// Nilai tersimpan (bila pernah diubah) tetap menang saat LoadDemoUiSettings.
static bool g_demoSortAZ = false;
static bool g_demoFavOnly = false;
static bool g_demoHideSystem = false;
static bool g_demoFav[3] = {false, false, false}; // per class demo (GameManager/Player/StoreManager)
// T24: detail pane bisa ditutup ("Close detail") seperti inject; memilih
// class lain membukanya lagi.
static bool g_demoDetailClosed = false;
// T25: filter teks demo (substring, case-insensitive) + image contoh.
static char g_demoFilter[128]{0};

static bool DemoNameMatchesFilter(const char *name, const char *filter)
{
    if (!filter || filter[0] == '\0')
        return true;
    if (!name)
        return false;
    std::string n(name), f(filter);
    for (auto &c : n)
        c = (char)std::tolower((unsigned char)c);
    for (auto &c : f)
        c = (char)std::tolower((unsigned char)c);
    return n.find(f) != std::string::npos;
}

void DrawTools()
{
    EnsureStates();
    ImGui::TextWrapped("Demo classes — data contoh statis, bukan dari game.");
    // T25: baris search / Image / All / Trace-all — cermin baris atas tab
    // Tools inject (ClassesTab.cpp:1910-1990), sejauh mungkin di demo.
    ImGui::InputText("Cari class (demo)", g_demoFilter, sizeof(g_demoFilter));
    {
        // Image: demo hanya punya 1 image contoh; combo dinonaktifkan
        // supaya tidak terlihat seperti pemilih sungguhan.
        const char *demoImage = "libil2cpp.so (contoh)";
        static int demoImageSel = 0;
        ImGui::BeginDisabled(true);
        ImGui::Combo("Image (demo)", &demoImageSel, &demoImage, 1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        bool demoAllImages = true;
        ImGui::BeginDisabled(true);
        ImGui::Checkbox("All (demo)", &demoAllImages);
        ImGui::EndDisabled();
        ImGui::SameLine();
        // Trace all: butuh game sungguhan — tombol terlihat tapi mati,
        // dengan penjelasan (jangan pajangan yang diklik diam).
        ImGui::BeginDisabled(true);
        ImGui::Button("Trace all (demo)");
        ImGui::EndDisabled();
        ImGui::TextDisabled("Image/Trace di demo hanya contoh — butuh game sungguhan.");
    }
    // Options demo (REDESIGN §9.7): pengaturan tampilan daftar class.
    // T26: label disamakan ke bahasa Inggris seperti inject ("Sort A-Z /
    // Favorites only / Hide system classes") — satu pengaturan, satu bahasa.
    bool changed = false;
    if (ImGui::Button("Options"))
        ImGui::OpenPopup("DemoListOptions");
    if (ImGui::BeginPopup("DemoListOptions"))
    {
        changed |= ImGui::Checkbox("Split layout (list | detail)", &g_demoSplit);
        changed |= ImGui::Checkbox("Sort A-Z", &g_demoSortAZ);
        changed |= ImGui::Checkbox("Favorites only", &g_demoFavOnly);
        changed |= ImGui::Checkbox("Hide system classes", &g_demoHideSystem);
        ImGui::TextDisabled("System = UnityEngine.*, System.*, dsb.");
        ImGui::TextDisabled("(tidak ada class sistem di demo — semua class Demo.*)");
        if (g_demoFavOnly && !g_demoFav[0] && !g_demoFav[1] && !g_demoFav[2])
            ImGui::TextDisabled("No favorites yet — star a class with the star button first.");
        ImGui::EndPopup();
    }
    ImGui::Separator();
    // Urutan tampil: index class demo, diurut A-Z bila g_demoSortAZ.
    int order[3] = {0, 1, 2};
    if (g_demoSortAZ)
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
    // Daftar class yang lolos filter (dipakai kedua mode tampil).
    // hideSystem TIDAK menyembunyikan apa pun di demo: semua class
    // demo ber-namespace Demo.* (bukan UnityEngine.* / System.*),
    // jadi tidak ada class sistem untuk disembunyikan. Itu perilaku
    // benar, bukan bug — di game sungguhan filter ini menyembunyikan
    // class seperti UnityEngine.*.
    int visible[3];
    int visibleCount = 0;
    for (int oi = 0; oi < 3; oi++)
    {
        const size_t ci = (size_t)order[oi];
        if (g_demoHideSystem && DemoIsSystemClass(kDemoClasses[ci].name))
            continue;
        if (g_demoFavOnly && !g_demoFav[ci])
            continue;
        if (!DemoNameMatchesFilter(kDemoClasses[ci].name, g_demoFilter))
            continue;
        visible[visibleCount++] = (int)ci;
    }
    {
        char countLabel[96]{0};
        snprintf(countLabel, sizeof(countLabel), "%d of 3 classes", visibleCount);
        ImGui::TextDisabled("%s", countLabel);
    }
    if (visibleCount == 0)
    {
        ImGui::TextDisabled("Tidak ada class yang cocok dengan filter.");
        if (changed)
            SaveDemoUiSettings();
        return;
    }
    const float availW = ImGui::GetContentRegionAvail().x;
    if (g_demoSplit && availW >= 480.0f)
    {
        // Split layout (fix round 1, threshold 480px — sama seperti tab
        // Tools di game). T23: rasio disamakan dengan inject
        // (ClassesTab.cpp:1831): portrait (<700px) 42/58, landscape 38/62.
        const float listRatio = availW < 700.0f ? 0.42f : 0.38f;
        const float listW = availW * listRatio;
        ImGui::BeginChild("##demoClassList", ImVec2(listW, 0), ImGuiChildFlags_None);
        for (int vi = 0; vi < visibleCount; vi++)
        {
            const int ci = visible[vi];
            char rowLabel[128]{0};
            snprintf(rowLabel, sizeof(rowLabel), "%s %s", g_demoFav[ci] ? "★" : "☆",
                     kDemoClasses[ci].name);
            if (ImGui::Selectable(rowLabel, g_demoSelected == ci) && g_demoSelected != ci)
            {
                g_demoSelected = ci;
                g_demoDetailClosed = false;
                changed = true;
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##demoClassDetail", ImVec2(0, 0), ImGuiChildFlags_None);
        if (g_demoDetailClosed)
        {
            ImGui::TextDisabled("Select a class on the left to see its methods.");
            ImGui::EndChild();
            if (changed)
                SaveDemoUiSettings();
            return;
        }
        int ci = g_demoSelected;
        if (ci < 0 || ci >= 3)
            ci = visible[0];
        // Class terpilih bisa ter-filter (mis. favOnly): tampilkan yang
        // pertama terlihat saja, tanpa mengubah pilihan tersimpan.
        bool selectedVisible = false;
        for (int vi = 0; vi < visibleCount; vi++)
            if (visible[vi] == ci)
                selectedVisible = true;
        if (!selectedVisible)
            ci = visible[0];
        // T24: header nama class + "Close detail" seperti inject
        // (ClassesTab.cpp:1877-1882).
        if (ImGui::Button("Close detail"))
            g_demoDetailClosed = true;
        ImGui::SameLine();
        ImGui::Text("%s", kDemoClasses[ci].name);
        ImGui::Separator();
        ImGui::PushID(ci);
        if (ImGui::Button(g_demoFav[ci] ? "Hapus favorit (contoh)" : "Tandai favorit (contoh)"))
        {
            g_demoFav[ci] = !g_demoFav[ci];
            changed = true;
        }
        // T25: "Inspect Objects" per class — di demo butuh game sungguhan.
        ImGui::SameLine();
        ImGui::BeginDisabled(true);
        ImGui::Button("Inspect Objects (demo)");
        ImGui::EndDisabled();
        ImGui::TextDisabled("Inspect Objects butuh game sungguhan (tidak ada objek demo).");
        for (size_t mi = 0; mi < kDemoClasses[ci].methods.size(); mi++)
        {
            ImGui::PushID((int)mi);
            DrawDemoMethod(ci, (int)mi);
            ImGui::Separator();
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::EndChild();
    }
    else
    {
        for (int vi = 0; vi < visibleCount; vi++)
        {
            const int ci = visible[vi];
            ImGui::PushID(ci);
            char headerLabel[128]{0};
            snprintf(headerLabel, sizeof(headerLabel), "%s %s", g_demoFav[ci] ? "★" : "☆",
                     kDemoClasses[ci].name);
            if (ImGui::CollapsingHeader(headerLabel))
            {
                if (ImGui::Button(g_demoFav[ci] ? "Hapus favorit (contoh)" : "Tandai favorit (contoh)"))
                {
                    g_demoFav[ci] = !g_demoFav[ci];
                    changed = true;
                }
                for (size_t mi = 0; mi < kDemoClasses[ci].methods.size(); mi++)
                {
                    ImGui::PushID((int)mi);
                    DrawDemoMethod(ci, (int)mi);
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
    }
    if (changed)
        SaveDemoUiSettings();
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
    // E10: radius lingkaran FOV (cermin Esp::Config::fovRadius, default 210px).
    float fovRadius = 210.0f;
    // E18: offset kepala/kaki + rasio kotak (cermin Esp::Config; demo hanya
    // perkiraan layar — lihat DrawEspOverlay).
    float headOffset = 1.8f;
    float feetOffset = 0.05f;
    float boxHeightRatio = 0.78f;
    float boxWidthRatio = 0.72f;
    // E8: warna fixed (cermin Esp::Config — default dilembutkan WS2).
    ImVec4 boxColor = ImVec4(0.10f, 0.95f, 0.35f, 1.0f);
    ImVec4 lineColor = ImVec4(0.10f, 0.95f, 0.35f, 1.0f);
    ImVec4 skeletonColor = ImVec4(0.10f, 0.80f, 1.0f, 1.0f);
    // Warna ESP (REDESIGN §9.6, cermin Esp::Config): "fixed" atau
    // "rainbow". Rainbow: satu warna spektrum untuk seluruh entity.
    std::string colorMode = "fixed";
    float rainbowSpeed = 1.5f; // 0.5x–3.0x
    // E11: panel Chams demo (cermin Esp.cpp:851-915 + Chams.cpp default).
    // "Installed" di demo hanya simulasi — tidak ada hook OpenGL di APK
    // tanpa game; kontrol tersimpan seperti pengaturan demo lain.
    bool chamsInstalled = false; // contoh — tidak mengubah game
    int chamsMode = 0;           // 0 = Off
    ImVec4 chamsInWallColor = ImVec4(1.0f, 0.22f, 0.25f, 1.0f);
    ImVec4 chamsVisibleColor = ImVec4(0.25f, 1.0f, 0.45f, 1.0f);
    std::string chamsShader = "unity_SHC";
    bool chamsRainbow = false;
    float chamsRainbowSpeed = 1.5f;
};

static DemoEspState g_esp;

static bool DemoIsRainbowMode() { return g_esp.colorMode == "rainbow"; }

// Cermin Esp::RainbowColor (Esp.cpp): hue berputar dari waktu.
// Satu putaran penuh = 360 / speed detik — di default 1.5x berarti
// ~240 detik (lambat/samar, sengaja ambient).
static ImVec4 DemoRainbowColor(float timeSeconds, float speed)
{
    // HARNESS (30 Nov, fix round 2): same UB as Esp::RainbowColor — a
    // non-finite time/speed makes hue NaN and NaN hue into real ImGui
    // ColorConvertHSVtoRGB is UB (`int i = (int)h`, UBSan
    // float-cast-overflow, proven by tests-host/test_rainbow).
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
    // E9: S/V disamakan dengan inject (Esp::RainbowColor): S=0.72/V=0.92,
    // bukan 1.0/1.0 yang menyilaukan.
    ImGui::ColorConvertHSVtoRGB(hue / 360.0f, 0.72f, 0.92f, r, g, b);
    return ImVec4(r, g, b, 1.0f);
}

// ------------------------------------------------------------------
// Persistensi demo (fix round 2, follow-up workstream 3)
// ------------------------------------------------------------------
// ESP demo + UI Tools demo tersimpan di SharedPreferences lewat
// LibtoolPrefs (bridge Demo::Save/Load*JsonViaJava di Main.cpp).
// JSON rusak / tipe salah / nilai di luar rentang -> default, tidak
// pernah crash. String kosong dari Load* = belum pernah disimpan.

static float JsonFloat(const nlohmann::ordered_json &j, const char *key, float fallback)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_number()) ? it->get<float>() : fallback;
}

static bool JsonBool(const nlohmann::ordered_json &j, const char *key, bool fallback)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : fallback;
}

static ImVec4 JsonVec4(const nlohmann::ordered_json &j, const char *key, ImVec4 fallback)
{
    auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 4)
        return fallback;
    ImVec4 v = fallback;
    float *c[4] = {&v.x, &v.y, &v.z, &v.w};
    for (int i = 0; i < 4; i++)
        if ((*it)[i].is_number())
            *c[i] = std::clamp((*it)[i].get<float>(), 0.0f, 1.0f);
    return v;
}

static nlohmann::ordered_json Vec4Json(const ImVec4 &v)
{
    nlohmann::ordered_json a = nlohmann::ordered_json::array();
    a.push_back(v.x);
    a.push_back(v.y);
    a.push_back(v.z);
    a.push_back(v.w);
    return a;
}

void SaveEspSettings()
{
    nlohmann::ordered_json j;
    j["enabled"] = g_esp.enabled;
    j["box"] = g_esp.box;
    j["skeleton"] = g_esp.skeleton;
    j["healthBar"] = g_esp.healthBar;
    j["snapLines"] = g_esp.snapLines;
    j["showName"] = g_esp.showName;
    j["showDistance"] = g_esp.showDistance;
    j["showFov"] = g_esp.showFov;
    j["maxDistance"] = g_esp.maxDistance;
    j["fovRadius"] = g_esp.fovRadius;
    j["headOffset"] = g_esp.headOffset;
    j["feetOffset"] = g_esp.feetOffset;
    j["boxHeightRatio"] = g_esp.boxHeightRatio;
    j["boxWidthRatio"] = g_esp.boxWidthRatio;
    j["boxColor"] = Vec4Json(g_esp.boxColor);
    j["lineColor"] = Vec4Json(g_esp.lineColor);
    j["skeletonColor"] = Vec4Json(g_esp.skeletonColor);
    j["colorMode"] = g_esp.colorMode;
    j["rainbowSpeed"] = g_esp.rainbowSpeed;
    j["chamsInstalled"] = g_esp.chamsInstalled;
    j["chamsMode"] = g_esp.chamsMode;
    j["chamsInWallColor"] = Vec4Json(g_esp.chamsInWallColor);
    j["chamsVisibleColor"] = Vec4Json(g_esp.chamsVisibleColor);
    j["chamsShader"] = g_esp.chamsShader;
    j["chamsRainbow"] = g_esp.chamsRainbow;
    j["chamsRainbowSpeed"] = g_esp.chamsRainbowSpeed;
    SaveEspJsonViaJava(j.dump());
}

void LoadEspSettings()
{
    const std::string data = LoadEspJsonViaJava();
    if (data.empty())
        return;
    try
    {
        auto j = nlohmann::ordered_json::parse(data);
        g_esp.enabled = JsonBool(j, "enabled", g_esp.enabled);
        g_esp.box = JsonBool(j, "box", g_esp.box);
        g_esp.skeleton = JsonBool(j, "skeleton", g_esp.skeleton);
        g_esp.healthBar = JsonBool(j, "healthBar", g_esp.healthBar);
        g_esp.snapLines = JsonBool(j, "snapLines", g_esp.snapLines);
        g_esp.showName = JsonBool(j, "showName", g_esp.showName);
        g_esp.showDistance = JsonBool(j, "showDistance", g_esp.showDistance);
        g_esp.showFov = JsonBool(j, "showFov", g_esp.showFov);
        g_esp.maxDistance = std::clamp(JsonFloat(j, "maxDistance", g_esp.maxDistance), 10.0f, 1000.0f);
        g_esp.fovRadius = std::clamp(JsonFloat(j, "fovRadius", g_esp.fovRadius), 50.0f, 800.0f);
        g_esp.headOffset = std::clamp(JsonFloat(j, "headOffset", g_esp.headOffset), 0.0f, 3.0f);
        g_esp.feetOffset = std::clamp(JsonFloat(j, "feetOffset", g_esp.feetOffset), -0.5f, 0.5f);
        g_esp.boxHeightRatio = std::clamp(JsonFloat(j, "boxHeightRatio", g_esp.boxHeightRatio), 0.3f, 1.2f);
        g_esp.boxWidthRatio = std::clamp(JsonFloat(j, "boxWidthRatio", g_esp.boxWidthRatio), 0.3f, 1.5f);
        g_esp.boxColor = JsonVec4(j, "boxColor", g_esp.boxColor);
        g_esp.lineColor = JsonVec4(j, "lineColor", g_esp.lineColor);
        g_esp.skeletonColor = JsonVec4(j, "skeletonColor", g_esp.skeletonColor);
        g_esp.chamsInstalled = JsonBool(j, "chamsInstalled", g_esp.chamsInstalled);
        {
            auto cit = j.find("chamsMode");
            if (cit != j.end() && cit->is_number_integer())
                g_esp.chamsMode = std::clamp(cit->get<int>(), 0, 7);
        }
        g_esp.chamsInWallColor = JsonVec4(j, "chamsInWallColor", g_esp.chamsInWallColor);
        g_esp.chamsVisibleColor = JsonVec4(j, "chamsVisibleColor", g_esp.chamsVisibleColor);
        {
            auto sit = j.find("chamsShader");
            if (sit != j.end() && sit->is_string() && !sit->get<std::string>().empty())
                g_esp.chamsShader = sit->get<std::string>();
        }
        g_esp.chamsRainbow = JsonBool(j, "chamsRainbow", g_esp.chamsRainbow);
        g_esp.chamsRainbowSpeed =
            std::clamp(JsonFloat(j, "chamsRainbowSpeed", g_esp.chamsRainbowSpeed), 0.5f, 3.0f);
        auto it = j.find("colorMode");
        if (it != j.end() && it->is_string())
        {
            const std::string cm = it->get<std::string>();
            if (cm == "rainbow" || cm == "fixed")
                g_esp.colorMode = cm;
        }
        g_esp.rainbowSpeed = std::clamp(JsonFloat(j, "rainbowSpeed", g_esp.rainbowSpeed), 0.5f, 3.0f);
    }
    catch (...)
    {
        // JSON rusak -> pakai default yang sudah ada.
    }
}

void SaveDemoUiSettings()
{
    nlohmann::ordered_json j;
    j["split"] = g_demoSplit;
    j["selected"] = g_demoSelected;
    j["sortAZ"] = g_demoSortAZ;
    j["favOnly"] = g_demoFavOnly;
    j["hideSystem"] = g_demoHideSystem;
    nlohmann::ordered_json fav = nlohmann::ordered_json::array();
    for (int i = 0; i < 3; i++)
        fav.push_back(g_demoFav[i]);
    j["fav"] = fav;
    SaveDemoUiJsonViaJava(j.dump());
}

void LoadDemoUiSettings()
{
    const std::string data = LoadDemoUiJsonViaJava();
    if (data.empty())
        return;
    try
    {
        auto j = nlohmann::ordered_json::parse(data);
        g_demoSplit = JsonBool(j, "split", g_demoSplit);
        auto it = j.find("selected");
        if (it != j.end() && it->is_number_integer())
        {
            const int sel = it->get<int>();
            if (sel >= 0 && sel < 3)
                g_demoSelected = sel;
        }
        g_demoSortAZ = JsonBool(j, "sortAZ", g_demoSortAZ);
        g_demoFavOnly = JsonBool(j, "favOnly", g_demoFavOnly);
        g_demoHideSystem = JsonBool(j, "hideSystem", g_demoHideSystem);
        auto fit = j.find("fav");
        if (fit != j.end() && fit->is_array())
        {
            for (size_t i = 0; i < fit->size() && i < 3; i++)
                if ((*fit)[i].is_boolean())
                    g_demoFav[i] = (*fit)[i].get<bool>();
        }
    }
    catch (...)
    {
        // JSON rusak -> pakai default yang sudah ada.
    }
}

void DrawEspSettings()
{
    ImGui::TextWrapped("Demo ESP — gambar contoh di layar (bukan entity game).");
    ImGui::Separator();
    bool changed = false;
    changed |= ImGui::Checkbox("Enable ESP (contoh)", &g_esp.enabled);
    changed |= ImGui::Checkbox("ESP Box", &g_esp.box);
    changed |= ImGui::Checkbox("Skeleton ESP (estimasi dari kotak)", &g_esp.skeleton);
    changed |= ImGui::Checkbox("Health Bar", &g_esp.healthBar);
    changed |= ImGui::Checkbox("Snap Lines", &g_esp.snapLines);
    changed |= ImGui::Checkbox("Show Name", &g_esp.showName);
    changed |= ImGui::Checkbox("Show Distance", &g_esp.showDistance);
    changed |= ImGui::Checkbox("Show FOV circle", &g_esp.showFov);
    changed |= ImGui::SliderFloat("Max Distance (contoh)", &g_esp.maxDistance, 10.0f, 1000.0f, "%.0f m");
    // E10: radius FOV (cermin Esp.cpp: slider 50–800px).
    changed |= ImGui::SliderFloat("FOV radius (px) (contoh)", &g_esp.fovRadius, 50.0f, 800.0f, "%.0f");
    // E18: offset kepala/kaki + rasio kotak (cermin Esp.cpp).
    changed |= ImGui::SliderFloat("Head offset (m) (contoh)", &g_esp.headOffset, 0.0f, 3.0f, "%.2f");
    changed |= ImGui::SliderFloat("Feet offset (m) (contoh)", &g_esp.feetOffset, -0.5f, 0.5f, "%.2f");
    changed |= ImGui::SliderFloat("Box height ratio (contoh)", &g_esp.boxHeightRatio, 0.3f, 1.2f, "%.2f");
    changed |= ImGui::SliderFloat("Box width ratio (contoh)", &g_esp.boxWidthRatio, 0.3f, 1.5f, "%.2f");
    ImGui::Separator();
    ImGui::Text("Warna ESP (contoh)");
    {
        const char *modes[] = {"Fixed colors", "Rainbow (spectrum)"};
        int mode = DemoIsRainbowMode() ? 1 : 0;
        if (ImGui::Combo("Color mode", &mode, modes, 2))
        {
            g_esp.colorMode = mode == 1 ? "rainbow" : "fixed";
            changed = true;
        }
    }
    if (DemoIsRainbowMode())
    {
        if (ImGui::SliderFloat("Rainbow speed", &g_esp.rainbowSpeed, 0.5f, 3.0f, "%.1fx"))
        {
            g_esp.rainbowSpeed = std::clamp(g_esp.rainbowSpeed, 0.5f, 3.0f);
            changed = true;
        }
        // Live preview swatch: warna entity saat ini.
        ImVec4 preview = DemoRainbowColor((float)ImGui::GetTime(), g_esp.rainbowSpeed);
        ImGui::ColorButton("##demoRainbowPreview", preview, ImGuiColorEditFlags_NoPicker, ImVec2(48, 0));
        ImGui::SameLine();
        ImGui::TextDisabled("Box, snap lines & skeleton mengikuti hue ini.");
    }
    else
    {
        // E8: kontrol warna fixed — sebelumnya hardcode di overlay
        // (hijau/cyan penuh), bukan default inject yang dilembutkan WS2.
        changed |= ImGui::ColorEdit4("Box color (contoh)", (float *)&g_esp.boxColor);
        changed |= ImGui::ColorEdit4("Line color (contoh)", (float *)&g_esp.lineColor);
        changed |= ImGui::ColorEdit4("Skeleton color (contoh)", (float *)&g_esp.skeletonColor);
    }
    ImGui::Separator();
    // E11: panel Chams demo (cermin Esp.cpp:851-915). Install di demo
    // HANYA simulasi — tidak ada hook OpenGL tanpa game; kontrolnya
    // tersimpan seperti pengaturan demo lain, dan mati (disabled) sampai
    // "Install" ditekan, supaya tidak mengajarkan konfigurasi yang
    // seolah langsung berpengaruh.
    ImGui::Text("Chams (contoh — tidak mengubah game)");
    ImGui::TextWrapped("Chams mewarnai model yang shader-nya cocok. Di demo tidak ada "
                       "game OpenGL, jadi Install di sini hanya contoh dan tidak "
                       "mengubah apa pun di layar.");
    if (ImGui::Button(g_esp.chamsInstalled ? "Uninstall Chams (contoh)" : "Install Chams (contoh)"))
    {
        g_esp.chamsInstalled = !g_esp.chamsInstalled;
        changed = true;
    }
    ImGui::SameLine();
    ImGui::Text("Status: %s", g_esp.chamsInstalled ? "installed (contoh)" : "not installed");
    {
        const char *chamModes[] = {"0 Off", "1 Depth", "2 Flat",    "3 Wireframe",
                                   "4 Outline", "5 Lines+Fill", "6 Wall+Visible", "7 Wall+Wire+Fill"};
        int cmode = g_esp.chamsMode;
        ImGui::BeginDisabled(!g_esp.chamsInstalled);
        if (ImGui::BeginCombo("Chams mode (contoh)", chamModes[cmode]))
        {
            for (int i = 0; i < 8; i++)
            {
                bool selected = (i == cmode);
                if (ImGui::Selectable(chamModes[i], selected))
                {
                    g_esp.chamsMode = i;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (g_esp.chamsMode == 0 && g_esp.chamsInstalled)
            ImGui::TextDisabled("Mode 0 = Off — pilih mode lain supaya Chams terlihat di game.");
        changed |= ImGui::ColorEdit4("Chams in-wall color (contoh)", (float *)&g_esp.chamsInWallColor);
        changed |= ImGui::ColorEdit4("Chams visible color (contoh)", (float *)&g_esp.chamsVisibleColor);
        if (ImGui::Checkbox("Chams rainbow (contoh)", &g_esp.chamsRainbow))
            changed = true;
        if (g_esp.chamsRainbow)
        {
            if (ImGui::SliderFloat("Chams rainbow speed (contoh)", &g_esp.chamsRainbowSpeed, 0.5f, 3.0f,
                                   "%.1fx"))
            {
                g_esp.chamsRainbowSpeed = std::clamp(g_esp.chamsRainbowSpeed, 0.5f, 3.0f);
                changed = true;
            }
            ImVec4 preview = DemoRainbowColor((float)ImGui::GetTime(), g_esp.chamsRainbowSpeed);
            ImGui::ColorButton("##demoChamsRainbowPreview", preview, ImGuiColorEditFlags_NoPicker,
                               ImVec2(48, 0));
            ImGui::SameLine();
            ImGui::TextDisabled("Visible mengikuti hue ini, in-wall hue +180°.");
        }
        static char demoChamsShaderBuf[128]{0};
        static bool demoChamsShaderLoaded = false;
        if (!demoChamsShaderLoaded)
        {
            demoChamsShaderLoaded = true;
            strncpy(demoChamsShaderBuf, g_esp.chamsShader.c_str(), sizeof(demoChamsShaderBuf) - 1);
        }
        if (ImGui::InputText("Shader (contoh)", demoChamsShaderBuf, sizeof(demoChamsShaderBuf),
                             ImGuiInputTextFlags_EnterReturnsTrue))
        {
            g_esp.chamsShader = demoChamsShaderBuf;
            changed = true;
        }
        ImGui::EndDisabled();
    }
    ImGui::TextDisabled("Target class / HP getter tidak berlaku di demo.");
    // E19: perbedaan persistensi dijelaskan di tempatnya — demo menyimpan
    // otomatis tiap perubahan (di bawah); di game, pengaturan ESP hanya
    // tersimpan bila menekan "Save ESP config" di tab ESP.
    ImGui::TextDisabled("Demo menyimpan otomatis tiap perubahan; di game tekan "
                        "\"Save ESP config\" supaya tersimpan.");
    if (changed)
        SaveEspSettings();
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
    // E8: warna fixed dari pengaturan user (default = default inject WS2),
    // bukan hardcode hijau/cyan penuh. Line color dipakai snap lines DAN
    // lingkaran FOV (seperti inject, Esp.cpp:652).
    const ImU32 useCol = rainbow ? rainbowCol : ImGui::ColorConvertFloat4ToU32(g_esp.boxColor);
    const ImU32 useLineCol = rainbow ? rainbowCol : ImGui::ColorConvertFloat4ToU32(g_esp.lineColor);
    const ImU32 useSkelCol = rainbow ? rainbowCol : ImGui::ColorConvertFloat4ToU32(g_esp.skeletonColor);
    const ImU32 fovCol = rainbow ? rainbowCol : useLineCol;
    if (g_esp.showFov)
    {
        ImVec2 c(size.x * 0.5f, size.y * 0.5f);
        draw->AddCircle(c, g_esp.fovRadius, fovCol, 64, 1.5f);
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
        // E18: offset + rasio diterapkan sebagai perkiraan layar (demo tidak
        // punya posisi dunia nyata): tinggi/lebar kotak diskala relatif
        // terhadap default inject, head offset menggeser atas kotak,
        // feet offset menggeser bawah kotak.
        float boxW = size.x * e.fw * (g_esp.boxWidthRatio / 0.72f);
        float boxH = size.y * e.fh * (g_esp.boxHeightRatio / 0.78f);
        ImVec2 top(size.x * e.fx + drift - (boxW - size.x * e.fw) * 0.5f,
                   size.y * e.fy - (1.8f - g_esp.headOffset) * 8.0f);
        ImVec2 bottom(top.x + boxW, top.y + boxH + g_esp.feetOffset * 20.0f);
        if (e.dist > g_esp.maxDistance)
            continue;
        ImU32 col = useCol;
        ImU32 black = IM_COL32(0, 0, 0, 255);
        if (g_esp.snapLines)
        {
            ImVec2 target(top.x + (bottom.x - top.x) * 0.5f, top.y);
            draw->AddLine(topCenter, target, black, 3.0f);
            draw->AddLine(topCenter, target, useLineCol, 1.2f);
        }
        if (g_esp.box)
        {
            draw->AddRectFilled(top, bottom, IM_COL32(0, 0, 0, 60), 0.0f);
            draw->AddRect(top, bottom, black, 0.0f, ImDrawFlags_None, 3.0f);
            draw->AddRect(top, bottom, col, 0.0f, ImDrawFlags_None, 1.2f);
        }
        if (g_esp.skeleton)
            DrawEstimatedSkeletonDemo(draw, top, bottom, useSkelCol, 1.6f);
        // E17: panel info HANYA digambar bila ada isinya (nama / jarak /
        // health bar) — seperti inject (showName || showDistance). Bila
        // ketiganya mati, tidak ada kotak gelap kosong yang melayang.
        const bool showInfo = g_esp.showName || g_esp.showDistance || g_esp.healthBar;
        if (!showInfo)
            continue;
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
    std::string patchValue;   // nilai patch (return_int / return_float), "" bila tidak ada
};

static std::vector<DemoFeature> g_demoFeatures;
static std::string g_generatedText;
static bool g_generatedReady = false;
// 0 = main.cpp terakhir di-generate, 1 = script Lua (untuk nama file Export).
static int g_generatedKind = 0;

// G12: offset + byte asli PER METHOD (deterministik dari hash nama method,
// bukan satu nilai 0x123456 untuk semua). FNV-1a 32-bit atas "Class::Method".
static uint32_t DemoNameHash(const std::string &s)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : s)
    {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

static std::string DemoOffsetFor(const std::string &fullName, size_t index)
{
    // Basis 0x120000 + slot per fitur (0x1000) + sisa hash (0..0xF00,
    // kelipatan 0x10) — tiap method demo dapat offset sendiri yang berbeda.
    uint32_t h = DemoNameHash(fullName);
    uint32_t off = 0x120000u + (uint32_t)(index * 0x1000u) + ((h & 0xF0u) << 4);
    char buf[16]{0};
    snprintf(buf, sizeof(buf), "0x%X", off);
    return buf;
}

static std::string DemoOriginalHexFor(const std::string &fullName)
{
    // 4 byte "asli" contoh, diturunkan dari hash nama — berbeda per method.
    uint32_t h = DemoNameHash(fullName);
    char buf[16]{0};
    snprintf(buf, sizeof(buf), "%02X%02X%02X%02X", (h >> 24) & 0xFF, (h >> 16) & 0xFF,
             (h >> 8) & 0xFF, h & 0xFF);
    return buf;
}

// Byte patch ARM64 (little-endian hex) per kind — cermin PatchPresets:
// return_true: mov w0,#1; ret | return_false: mov w0,#0; ret |
// return_int 100: mov w0,#100; ret | return_string_empty: mov x0,#0; ret |
// ret_only: ret.
static std::string DemoPatchHexFor(const std::string &kind)
{
    if (kind == "return_false")
        return "00008052C0035FD6";
    if (kind == "return_int")
        return "800C8052C0035FD6";
    if (kind == "return_string_empty")
        return "000080D2C0035FD6";
    if (kind == "ret_only")
        return "C0035FD6";
    return "20008052C0035FD6"; // return_true
}

// Kind demo dari return type method (dicari di kDemoClasses) — cermin
// pemetaan kind generator asli (ModMenuGenerator::AddFeature).
static std::string DemoKindForMethod(const char *className, const char *methodName, std::string &valueOut)
{
    valueOut.clear();
    for (auto &c : kDemoClasses)
    {
        if (std::strcmp(c.name, className) != 0)
            continue;
        for (auto &m : c.methods)
        {
            if (std::strcmp(m.name, methodName) != 0)
                continue;
            std::string rt = m.returnType ? m.returnType : "";
            if (rt == "System.Boolean")
                return "return_true";
            if (rt == "System.Int32")
            {
                valueOut = "100";
                return "return_int";
            }
            if (rt == "System.String")
                return "return_string_empty";
            if (rt == "System.Void")
                return "ret_only";
            return "return_true";
        }
    }
    return "return_true";
}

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
    // G12: tiap method demo punya offset + byte sendiri (hash nama method),
    // dan patchKind mengikuti return type-nya — bukan 0x123456 + return_true
    // untuk semua.
    f.patchKind = DemoKindForMethod(cls.c_str(), m.c_str(), f.patchValue);
    f.offsetHex = DemoOffsetFor(full, g_demoFeatures.size());
    f.patchHex = DemoPatchHexFor(f.patchKind);
    f.originalHex = DemoOriginalHexFor(full);
    g_demoFeatures.push_back(f);
    g_generatedReady = false;
}

// Tambah SEMUA method demo sebagai fitur contoh (dipakai tombol di tab
// Generator — tab Tools tidak lagi menambah fitur sejak T16, karena
// "Add to Mod Menu" demo dinonaktifkan).
static void AddAllDemoFeatures()
{
    for (auto &c : kDemoClasses)
        for (auto &m : c.methods)
        {
            char feat[192]{0};
            snprintf(feat, sizeof(feat), "%s::%s", c.name, m.name);
            AddDemoFeature(feat);
        }
}

// Panggilan tool.* Lua per kind — cermin ModMenuGenerator::LuaPatchCall.
static std::string DemoLuaPatchCall(const DemoFeature &f)
{
    std::string cls = "\"" + f.className + "\"";
    std::string m = "\"" + f.methodName + "\"";
    if (f.patchKind == "return_true")
        return "tool.patchReturnTrue(" + cls + ", " + m + ")";
    if (f.patchKind == "return_false")
        return "tool.patchReturnFalse(" + cls + ", " + m + ")";
    if (f.patchKind == "return_int")
        return "tool.patchReturnInt(" + cls + ", " + m + ", " + f.patchValue + ")";
    if (f.patchKind == "return_float")
        return "tool.patchReturnFloat(" + cls + ", " + m + ", " + f.patchValue + ")";
    if (f.patchKind == "return_string_empty")
        return "tool.patchReturnNull(" + cls + ", " + m + ")";
    return "tool.patchSkip(" + cls + ", " + m + ")"; // ret_only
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
        // G13: menu GG LENGKAP seperti generator asli
        // (ModMenuGenerator::GenerateLuaScriptGG) — toggle per fitur +
        // loop gg.isVisible/gg.choice, bukan hanya toast. Tag per fitur
        // memakai indeks (feat0, feat1, ...) supaya dua method bernama
        // sama (mis. GetHealth di dua class) tidak bertabrakan.
        for (size_t i = 0; i < g_demoFeatures.size(); i++)
        {
            auto &f = g_demoFeatures[i];
            std::string tag = "feat" + std::to_string(i);
            out += "-- [" + std::to_string(i) + "] " + f.displayName + " @ " + f.offsetHex + " (" +
                   f.patchKind;
            if (!f.patchValue.empty())
                out += " = " + f.patchValue;
            out += ")\n";
            out += "local " + tag + "_patch = {" + HexToLuaByteList(f.patchHex) + "}\n";
            out += "local " + tag + "_orig = {" + HexToLuaByteList(f.originalHex) + "}\n";
            out += "local function " + tag + "_toggle(on)\n";
            out += "  local addr = libBase + " + f.offsetHex + "\n";
            out += "  if on then\n";
            out += "    if not writeBytes(addr, " + tag + "_patch) then\n";
            out += "      gg.toast(\"" + f.displayName + ": gagal tulis patch\")\n";
            out += "      return false\n";
            out += "    end\n";
            out += "    gg.toast(\"" + f.displayName + ": ON\")\n";
            out += "  else\n";
            out += "    if not writeBytes(addr, " + tag + "_orig) then\n";
            out += "      gg.toast(\"" + f.displayName + ": gagal restore\")\n";
            out += "      return false\n";
            out += "    end\n";
            out += "    gg.toast(\"" + f.displayName + ": OFF\")\n";
            out += "  end\n";
            out += "  return true\n";
            out += "end\n\n";
        }
        out += "local items = {\n";
        for (size_t i = 0; i < g_demoFeatures.size(); i++)
            out += "  { label = \"" + g_demoFeatures[i].displayName + "\", toggle = feat" +
                   std::to_string(i) + "_toggle },\n";
        out += "}\n";
        out += "local states = {}\n";
        out += "for i = 1, #items do states[i] = false end\n\n";
        out += "gg.toast(\"ModMenu_" + projectName + " (demo, GG) dimuat: " + std::to_string(g_demoFeatures.size()) +
               " fitur — tekan ikon GG untuk menu\")\n\n";
        out += "while true do\n";
        out += "  if gg.isVisible(true) then\n";
        out += "    gg.setVisible(false)\n";
        out += "    local options = {}\n";
        out += "    for i, it in ipairs(items) do\n";
        out += "      if states[i] then options[i] = \"[ON]  \" .. it.label\n";
        out += "      else options[i] = \"[OFF] \" .. it.label end\n";
        out += "    end\n";
        out += "    options[#options + 1] = \"EXIT\"\n";
        out += "    local c = gg.choice(options, nil, \"ModMenu_" + projectName + " — Game Guardian\")\n";
        out += "    if c == nil or c == #options then\n";
        out += "      gg.toast(\"ModMenu_" + projectName + ": keluar\")\n";
        out += "      break\n";
        out += "    end\n";
        out += "    local want = not states[c]\n";
        out += "    if items[c].toggle(want) then\n";
        out += "      states[c] = want\n";
        out += "    end\n";
        out += "  end\n";
        out += "  gg.sleep(200)\n";
        out += "end\n";
        return out;
    }
    out += "-- Target: tool ini (binding tool.*). Script ini mendefinisikan\n";
    out += "-- tabel global `menu` — toggle memanggil tool.patch* /\n";
    out += "-- tool.restorePatch saat dijalankan di tab Lua.\n\n";
    out += "menu = {\n";
    for (auto &f : g_demoFeatures)
    {
        // G15: panggilan patch mengikuti patchKind per fitur (cermin
        // ModMenuGenerator::LuaPatchCall) + komentar lib/offset/bytes
        // per toggle seperti generator asli — bukan patchReturnTrue
        // untuk semua.
        out += "  { type = \"toggle\", label = \"" + f.displayName + "\", value = false,\n";
        out += "    -- lib " + f.libName + " offset " + f.offsetHex + " bytes " + f.patchHex + "\n";
        out += "    onToggle = function(on)\n";
        out += "      if on then " + DemoLuaPatchCall(f) + "\n";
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
    ImGui::TextWrapped("Generate di sini hanya CONTOH — tambah fitur contoh "
                       "dengan tombol di bawah, lalu Generate.");
    // T16 (lanjutan): karena "Add to Mod Menu" demo dinonaktifkan, fitur
    // contoh ditambahkan dari sini — satu tombol, idempotent.
    if (ImGui::Button("Tambah fitur contoh (semua method demo)"))
        AddAllDemoFeatures();
    static int demoLuaTarget = 0;
    const char *demoTargets[] = {"Tool ini (tool.*)", "Game Guardian (gg.*)"};
    ImGui::Combo("Target script Lua", &demoLuaTarget, demoTargets, 2);
    if (ImGui::Button("Generate main.cpp (contoh)"))
    {
        g_generatedKind = 0;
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
        g_generatedKind = 1;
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
        // G23: penanda bila preview terpotong di 8192 karakter.
        if (g_generatedText.size() >= sizeof(genBuf) - 1)
            ImGui::TextDisabled("… (preview terpotong: %zu karakter, tampil %zu pertama; "
                                "Copy menyalin teks lengkap)",
                                g_generatedText.size(), sizeof(genBuf) - 1);
        ImGui::InputTextMultiline("##demoGenerated", genBuf, sizeof(genBuf),
                                  ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.6f),
                                  ImGuiInputTextFlags_ReadOnly);
        // G14: Copy lewat bridge Java (CopyToClipboard) — SetClipboardText
        // tidak berfungsi di backend Android ini. Status tampil terus
        // (bukan 1 frame).
        static std::string demoCopyStatus;
        if (ImGui::Button("Copy"))
        {
            demoCopyStatus = ModMenuGenerator::CopyToClipboard(g_generatedText)
                                 ? "Disalin ke clipboard."
                                 : "Copy gagal (butuh Java bridge — buka aplikasi Libtool sendiri).";
        }
        if (!demoCopyStatus.empty())
        {
            ImGui::SameLine();
            ImGui::TextWrapped("%s", demoCopyStatus.c_str());
        }
        // G22: Export demo — menulis file contoh ke folder external files
        // aplikasi bila bridge Java tersedia; bila tidak, beri tahu jujur
        // bahwa file tidak ditulis (Copy sebagai alternatif).
        static std::string demoExportStatus;
        ImGui::SameLine();
        if (ImGui::Button("Export (contoh)"))
        {
            std::string fileName = std::string("Demo_") + projectName +
                                   (g_generatedKind == 1 ? ".lua" : "_main.cpp");
            std::string outPath;
            demoExportStatus = ModMenuGenerator::ExportText(fileName, g_generatedText, outPath)
                                   ? ("Tersimpan (contoh): " + outPath)
                                   : "Export gagal — file tidak ditulis (butuh Java bridge). "
                                     "Pakai Copy sebagai alternatif.";
        }
        if (!demoExportStatus.empty())
            ImGui::TextWrapped("%s", demoExportStatus.c_str());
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
            // G25: item `menu` tanpa `type` jadi toggle seperti inject
            // (LuaRunner.cpp:725 — default "toggle"), bukan dibuang.
            if (it.type.empty())
                it.type = "toggle";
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
            // G24: script gagal menghapus menu lama seperti inject
            // (LuaRunner) — panel "Menu dari script" tidak boleh
            // menampilkan menu dari script sebelumnya yang berhasil.
            ClearDemoMenuRefs();
            g_demoLuaOut += "(menu lama dihapus karena script gagal.)\n";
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
    // G16: seksi "Jalankan script dari file" (cermin tab Lua inject,
    // Main.cpp:1002-1017). Picker SAF TIDAK tersedia di demo: jembatan
    // LuaScriptPickerViaJava() adalah fungsi static di Main.cpp dan
    // tidak bisa dipanggil dari modul demo — tombolnya jujur soal itu.
    // Sebagai gantinya path bisa diketik manual lalu dimuat dari file
    // (dibaca langsung, hanya di memori demo).
    ImGui::SeparatorText("Jalankan script dari file (demo)");
    static char demoLuaFilePath[512]{0};
    static bool demoLuaPickerUnavailable = false;
    ImGui::InputText("Path file .lua (demo)", demoLuaFilePath, sizeof(demoLuaFilePath));
    if (ImGui::Button("Pilih file .lua (demo)"))
        demoLuaPickerUnavailable = true;
    if (demoLuaPickerUnavailable)
        ImGui::TextWrapped("Picker file tidak tersedia di demo (jembatan SAF hanya "
                           "ada di tab Lua saat game jalan). Ketik path file .lua "
                           "di atas lalu tekan \"Muat & Run file\".");
    ImGui::SameLine();
    if (ImGui::Button("Muat & Run file"))
    {
        if (demoLuaFilePath[0] == '\0')
        {
            g_demoLuaOut += "Muat file: isi path dulu / pilih file dulu.\n";
        }
        else if (!g_demoLua)
        {
            g_demoLuaOut += "Demo Lua belum siap.\n";
        }
        else
        {
            std::ifstream in(demoLuaFilePath);
            if (!in)
            {
                g_demoLuaOut += std::string("Muat file gagal: tidak bisa membaca ") + demoLuaFilePath +
                                "\n";
                ClearDemoMenuRefs();
            }
            else
            {
                std::string content((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
                if (content.size() >= sizeof(scriptBuf))
                {
                    g_demoLuaOut += "Muat file: script terpotong ke " +
                                    std::to_string(sizeof(scriptBuf) - 1) + " karakter (buffer demo).\n";
                }
                strncpy(scriptBuf, content.c_str(), sizeof(scriptBuf) - 1);
                scriptBuf[sizeof(scriptBuf) - 1] = '\0';
                if (luaL_dostring(g_demoLua, scriptBuf) != LUA_OK)
                {
                    const char *err = lua_tostring(g_demoLua, -1);
                    g_demoLuaOut += std::string("Lua error: ") + (err ? err : "?") + "\n";
                    lua_pop(g_demoLua, 1);
                    ClearDemoMenuRefs();
                    g_demoLuaOut += "(menu lama dihapus karena script gagal.)\n";
                }
                else
                {
                    g_demoLuaOut += std::string("Muat & Run file OK: ") + demoLuaFilePath + "\n";
                    ParseDemoMenu();
                }
            }
        }
    }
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
    // G16: panel "Generate Script dari Patch Tools" (cermin tab Lua inject,
    // Main.cpp:1048-1079) — dari fitur demo tab Generator, bukan dari
    // patch game (tidak ada di demo).
    ImGui::SeparatorText("Generate Script dari Patch Tools (demo)");
    ImGui::Text("Patch: %zu (fitur contoh dari tab Generator)", g_demoFeatures.size());
    static int demoGenTarget = 0;
    const char *demoGenTargets[] = {"Tool ini (tool.*)", "Game Guardian (gg.*)"};
    ImGui::Combo("Target (demo)", &demoGenTarget, demoGenTargets, 2);
    static std::string demoGenPreview, demoGenStatus;
    if (ImGui::Button("Generate Lua Script (demo)"))
    {
        if (g_demoFeatures.empty())
        {
            demoGenPreview.clear();
            demoGenStatus = "Belum ada fitur — tambah dulu di tab Generator.";
        }
        else
        {
            demoGenPreview = BuildDemoLuaScript("DemoModMenu", demoGenTarget);
            demoGenStatus = "Siap (contoh).";
        }
    }
    if (!demoGenPreview.empty())
    {
        ImGui::InputTextMultiline("##demoLuaGenPreview", demoGenPreview.data(),
                                  demoGenPreview.size() + 1, ImVec2(-1, 200),
                                  ImGuiInputTextFlags_ReadOnly);
        if (ImGui::Button("Copy##demoLuaGen"))
            demoGenStatus = ModMenuGenerator::CopyToClipboard(demoGenPreview)
                                ? "Disalin."
                                : "Copy gagal (butuh Java bridge).";
        ImGui::SameLine();
        if (ImGui::Button("Export##demoLuaGen"))
        {
            std::string outPath;
            std::string fileName = demoGenTarget == 1 ? "Demo_DemoModMenu_gg.lua" : "Demo_DemoModMenu.lua";
            demoGenStatus = ModMenuGenerator::ExportText(fileName, demoGenPreview, outPath)
                                ? ("Tersimpan (contoh): " + outPath)
                                : "Export gagal — file tidak ditulis (butuh Java bridge).";
        }
    }
    if (!demoGenStatus.empty())
        ImGui::TextWrapped("%s", demoGenStatus.c_str());
}

// ------------------------------------------------------------------
// Tab AI Agent (contoh)
// ------------------------------------------------------------------
void DrawAiTab()
{
    ImGui::TextWrapped("Demo AI Agent — UI contoh. Discover Models mengisi "
                       "model contoh; Run agent TIDAK dijalankan di demo.");
    // (AUDIT-OPENCODE P0-1, 30 Nov 16:34 WIB): combo Provider lama
    // {"opencode (default)", "Custom OpenAI-compatible", "Local server"}
    // + field Base URL (default 127.0.0.1:11434) + teks "API key diatur
    // di pengaturan Android" DIHAPUS — bertentangan dengan keputusan
    // 12:02 WIB (AI LOCAL DIBATALKAN TOTAL). Seksi Providers di bawah
    // (ala screenshot OpenCode) + dialog demo "Add a custom provider"
    // sudah mencerminkan UI asli; tidak ada lagi "Local server" di sini.
    // A13: urutan seksi disamakan dengan tab AI asli (Main.cpp): Install
    // dulu, Providers, Discover di tengah, baru Model/Thinking/picker/Run.
    // Status installed dicek dari string status installer (awalan
    // "installed:") — cermin label "installed / NOT installed" tab asli.
    static bool installUnavailable = false;
    static std::vector<AiAgent::ModelInfo> models;
    static int selectedModel = -1;
    static char demoModelBuf[256]{0};
    ImGui::Text("opencode (binary AI agent):");
    {
        std::string instStatus0 = GetOpencodeInstallStatus();
        bool demoInstalled = instStatus0.rfind("installed:", 0) == 0;
        ImGui::Text("opencode: %s", demoInstalled ? "installed" : "NOT installed");
        ImGui::SameLine();
        if (ImGui::Button(demoInstalled ? "Re-install" : "Install opencode (download ~270 MB)"))
        {
            if (!InstallOpencodeViaJava())
                installUnavailable = true;
        }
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
    if (ImGui::Button("Discover Models"))
    {
        models = {{"anthropic/claude-sonnet-4-5", "anthropic", "anthropic/claude-sonnet-4-5 (contoh)"},
                  {"openai/gpt-5", "openai", "openai/gpt-5 (contoh)"},
                  {"google/gemini-2.5-pro", "google", "google/gemini-2.5-pro (contoh)"}};
        selectedModel = 0;
        strncpy(demoModelBuf, models[0].id.c_str(), sizeof(demoModelBuf) - 1);
    }
    if (!models.empty())
    {
        // A12: combo menampilkan label DENGAN "(contoh)" (m.label),
        // bukan m.id mentah yang tampak sungguhan.
        std::vector<const char *> labels;
        for (auto &m : models)
            labels.push_back(m.label.c_str());
        if (ImGui::Combo("Model", &selectedModel, labels.data(), (int)labels.size()))
            strncpy(demoModelBuf, models[selectedModel].id.c_str(), sizeof(demoModelBuf) - 1);
    }
    else
    {
        ImGui::TextDisabled("No models yet — press Discover Models.");
    }
    // A13: input manual "Model (ketik)" seperti tab asli (Main.cpp:1319).
    ImGui::InputText("Model (ketik)", demoModelBuf, sizeof(demoModelBuf));
    ImGui::TextDisabled("Pilih dari Discover Models, atau ketik id model langsung (contoh).");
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
    if (ImGui::Button("Pilih file agents.md"))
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
    // A5: seksi editor AGENTS.md terpisah DIHAPUS total (SWEEP §4, §6 #2) —
    // melanggar §9.2 (tidak ada layar editor AGENTS.md terpisah); sisakan
    // picker saja seperti tab asli di atas. Blok Install lama juga sudah
    // dipindah ke atas (A13) — tidak ada duplikat di sini.
    ImGui::Text("Ask agent (headless run):");
    static char taskBuf[1024]{0};
    ImGui::InputTextMultiline("##demoAiTask", taskBuf, sizeof(taskBuf), ImVec2(-1, 100));
    // A4: umpan balik Run agent memakai bool persisten (seperti
    // demoPickerUnavailable) — bukan teks 1 frame di dalam if(Button).
    static bool demoRunNote = false;
    if (ImGui::Button("Run agent"))
        demoRunNote = true;
    if (demoRunNote)
        ImGui::TextWrapped("Demo mode: agent tidak dijalankan (butuh opencode + game).");
}

} // namespace Demo
