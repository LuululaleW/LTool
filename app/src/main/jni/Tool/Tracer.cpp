// Tracer.cpp — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// Membaca hookerMap yang sudah ada (Main.cpp/Tool.cpp) — TIDAK memasang
// hook baru di sini. Hook dipasang seperti biasa lewat "Trace all" /
// HookerView di tab Tools; panel ini hanya menampilkan hit-nya dan
// menghubungkannya ke generator.

#include "Tool/Tracer.h"

#include "Il2cpp/Il2cpp.h"
#include "Tool/AnalysisBridge.h"
#include "Tool/Backups.h"
#include "Tool/Tool.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <mutex>

extern std::unordered_map<void *, HookerData> hookerMap;
extern std::mutex hookerMtx;

namespace Tracer
{
namespace
{

// E13 (SWEEP §2): class UnityEngine.Time dulu dicari SEKALI seumur sesi
// (static tried) — bila game belum siap saat panggilan pertama, Speed
// mati selamanya. Retry seperti ESP (A4): maks 5x, >= 5 detik antar
// percobaan, jangan cache kegagalan selamanya. ResetTimeClass()
// dipakai tombol "Coba lagi" di panel Speed bila 5 percobaan habis.
Il2CppClass *g_timeClass = nullptr;
int g_timeRetryCount = 0;
float g_timeLastTry = -1.0f;

Il2CppClass *TimeClass()
{
    if (g_timeClass)
        return g_timeClass;
    if (g_timeRetryCount >= 5)
        return nullptr;
    float now = (float)ImGui::GetTime();
    if (g_timeRetryCount > 0 && now - g_timeLastTry < 5.0f)
        return nullptr;
    g_timeRetryCount++;
    g_timeLastTry = now;
    g_timeClass = Il2cpp::FindClass("UnityEngine.Time");
    return g_timeClass;
}

void ResetTimeClass()
{
    g_timeClass = nullptr;
    g_timeRetryCount = 0;
    g_timeLastTry = -1.0f;
}

} // namespace

// E24 (sisi Tracer.cpp): hitung hanya method yang hitCount > 0 —
// GetHits() sudah memfilter itu. Label di Main.cpp:772 harus memakai
// ini, bukan hookerMap.size().
size_t CountTracedMethods()
{
    return GetHits().size();
}

std::vector<TraceHit> GetHits()
{
    std::vector<TraceHit> out;
    std::lock_guard<std::mutex> lock(hookerMtx);
    for (auto &[addr, data] : hookerMap)
    {
        (void)addr;
        if (!data.method || data.hitCount <= 0)
            continue;
        TraceHit h;
        h.method = data.method;
        h.hitCount = data.hitCount;
        h.methodName = data.method->getName() ? data.method->getName() : "?";
        if (auto *k = data.method->getClass())
            h.className = k->getFullName();
        out.push_back(std::move(h));
    }
    std::sort(out.begin(), out.end(),
              [](const TraceHit &a, const TraceHit &b) { return a.hitCount > b.hitCount; });
    return out;
}

void DrawTracerPanel()
{
    // E12 (sisi Tracer.cpp): judul sendiri yang membedakan panel ini
    // dari tab sidebar "Hooked Methods" (Main.cpp — daftar method ter-hook +
    // Quick Restore). Panel ini: daftar HIT + Add to Mod Menu.
    ImGui::Text("Tracer - hit method (panel Analisis)");
    ImGui::TextWrapped("Method yang di-hook dan sudah terpanggil di game (diurutkan paling sering "
                       "dulu). Hook dipasang dari tab Tools (\"Trace all\" / HookerView) - panel "
                       "ini hanya menampilkan hit-nya.");
    auto hits = GetHits();
    if (hits.empty())
    {
        ImGui::TextWrapped("Belum ada method ter-trace yang terpanggil. Hook dulu satu method "
                            "di tab Tools, mainkan gamenya, lalu kembali ke sini.");
        return;
    }
    static std::string statusText;
    // E23: saran yang menunggu dipilih user bila satu method punya >1
    // saran patch — jangan diam-diam pakai saran pertama.
    static AnalysisBridge::AnalyzedMethod pending;
    static bool hasPending = false;
    static int pendingSel = 0;
    for (size_t i = 0; i < hits.size(); i++)
    {
        auto &h = hits[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Text("%s::%s  (%dx terpanggil)", h.className.c_str(), h.methodName.c_str(), h.hitCount);
        ImGui::SameLine();
        if (ImGui::Button("Add to Mod Menu"))
        {
            auto analyzed = AnalysisBridge::AnalyzeMethod(h.method);
            if (analyzed.suggestions.empty())
            {
                hasPending = false;
                statusText = "Method ini tidak punya saran patch - buka di tab Opcode untuk analisis manual.";
            }
            else if (analyzed.suggestions.size() == 1)
            {
                // Satu saran saja: perilaku lama (langsung tambah).
                hasPending = false;
                std::string st;
                if (AnalysisBridge::AddToGenerator(analyzed, analyzed.suggestions.front(), st))
                {
                    Backups::SaveBackupForMethod(h.method);
                    statusText = st;
                }
                else
                {
                    statusText = st;
                }
            }
            else
            {
                pending = analyzed;
                pendingSel = 0;
                hasPending = true;
                statusText = "";
            }
        }
        ImGui::PopID();
    }
    if (hasPending)
    {
        ImGui::Separator();
        ImGui::TextWrapped("Pilih saran patch untuk %s::%s (%zu saran):",
                           pending.className.c_str(), pending.methodName.c_str(),
                           pending.suggestions.size());
        const auto &cur = pending.suggestions[pendingSel];
        std::string comboLabel = cur.kindName;
        if (!cur.patchValue.empty())
        {
            comboLabel += " = ";
            comboLabel += cur.patchValue;
        }
        if (ImGui::BeginCombo("Saran patch", comboLabel.c_str()))
        {
            for (int i = 0; i < (int)pending.suggestions.size(); i++)
            {
                const auto &s = pending.suggestions[i];
                std::string label = s.kindName;
                if (!s.patchValue.empty())
                {
                    label += " = ";
                    label += s.patchValue;
                }
                label += " (skor " + std::to_string(s.score) + ")";
                bool selected = (i == pendingSel);
                if (ImGui::Selectable(label.c_str(), selected))
                    pendingSel = i;
                if (selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        const auto &sel = pending.suggestions[pendingSel];
        if (!sel.reason.empty())
            ImGui::TextWrapped("Alasan: %s", sel.reason.c_str());
        if (ImGui::Button("Tambah saran ini ke Mod Menu"))
        {
            std::string st;
            if (AnalysisBridge::AddToGenerator(pending, sel, st))
            {
                Backups::SaveBackupForMethod(pending.method);
                statusText = st;
            }
            else
            {
                statusText = st;
            }
            hasPending = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Batal"))
            hasPending = false;
    }
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
}

bool IsTimeScaleAvailable() { return TimeClass() != nullptr; }

bool GetTimeScale(float &out)
{
    auto *tc = TimeClass();
    if (!tc)
        return false;
    try
    {
        out = tc->invoke_static_method<float>("get_timeScale");
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool SetTimeScale(float value)
{
    auto *tc = TimeClass();
    if (!tc)
        return false;
    if (value < 0.05f)
        value = 0.05f;
    if (value > 5.0f)
        value = 5.0f;
    try
    {
        tc->invoke_static_method<void>("set_timeScale", value);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void DrawSpeedPanel()
{
    ImGui::TextWrapped("Kecepatan game (UnityEngine.Time.timeScale). Mengubah SEMUA gameplay - "
                       "kembalikan ke 1.0x bila game terasa aneh.");
    static float scale = 1.0f;
    static bool loaded = false;
    static std::string statusText;
    static Il2CppClass *lastTimeClass = nullptr;
    static bool wasUnavailable = true;
    auto *tc = TimeClass();
    if (!tc)
    {
        // E13: pencarian Time di-retry otomatis (maks 5x, >= 5 detik) —
        // beri tahu user di mana posisinya, dan sediakan coba lagi
        // manual bila 5 percobaan sudah habis.
        wasUnavailable = true;
        ImGui::TextWrapped("UnityEngine.Time tidak ada di game ini - Speed tidak tersedia.");
        if (g_timeRetryCount >= 5)
        {
            ImGui::TextWrapped("Pencarian berhenti setelah 5 percobaan (class belum siap saat game dibuka).");
            if (ImGui::Button("Coba lagi cari UnityEngine.Time"))
                ResetTimeClass();
        }
        else
        {
            ImGui::TextWrapped("Mencari UnityEngine.Time... (percobaan %d/5, coba lagi otomatis tiap >=5 detik).",
                                g_timeRetryCount);
        }
        return;
    }
    // E22: sesi/game berganti (pointer class Time berubah, atau panel
    // baru tersedia setelah sempat tidak ada) -> baca ulang scale dari
    // game, jangan pakai nilai statis sesi lama.
    if (wasUnavailable || tc != lastTimeClass)
    {
        lastTimeClass = tc;
        loaded = false;
        wasUnavailable = false;
    }
    if (!loaded)
    {
        float cur = 1.0f;
        if (GetTimeScale(cur))
            scale = cur;
        loaded = true;
    }
    bool sliderActive = false;
    if (ImGui::SliderFloat("Time Scale", &scale, 0.1f, 3.0f, "%.2fx"))
    {
        statusText = SetTimeScale(scale) ? "" : "Gagal mengubah timeScale.";
    }
    sliderActive = ImGui::IsItemActive();
    // E21: preset dulu mengabaikan kegagalan (tanpa return check dan
    // tanpa statusText) — samakan dengan slider.
    if (ImGui::Button("0.5x"))
    {
        scale = 0.5f;
        statusText = SetTimeScale(scale) ? "Time scale: 0.5x" : "Gagal mengubah timeScale.";
    }
    ImGui::SameLine();
    if (ImGui::Button("1.0x (normal)"))
    {
        scale = 1.0f;
        statusText = SetTimeScale(scale) ? "Time scale: 1.0x (normal)" : "Gagal mengubah timeScale.";
    }
    ImGui::SameLine();
    if (ImGui::Button("2.0x"))
    {
        scale = 2.0f;
        statusText = SetTimeScale(scale) ? "Time scale: 2.0x" : "Gagal mengubah timeScale.";
    }
    // E22: "Saat ini" dulu nilai terakhir yang di-set (statis) — kini
    // bacaan live dari game tiap frame. Dikecualikan saat slider sedang
    // digeser, supaya bacaan tidak melawan drag user.
    float live = 0.0f;
    if (GetTimeScale(live) && !sliderActive)
        scale = live;
    ImGui::Text("Saat ini: %.2fx (bacaan live dari game)", scale);
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
}

} // namespace Tracer
