// ObjectScanner.cpp — Libtool 1.0-dev (Workstream 5, fix round 2)

#include "Tool/ObjectScanner.h"

#include "Il2cpp/Il2cpp.h"
#include "Tool/Esp.h"
#include "Tool/Inspector.h"
#include "Tool/Tool.h"
#include "imgui/imgui.h"

#include <cstdio>

namespace ObjectScanner
{
namespace
{

std::vector<ScannedObject> g_lastScan;
std::string g_lastClass;

} // namespace

std::vector<ScannedObject> ScanClass(const std::string &className, std::string &error)
{
    std::vector<ScannedObject> out;
    error.clear();
    if (className.empty())
    {
        error = "Isi dulu nama class.";
        return out;
    }
    Il2CppClass *klass = Il2cpp::FindClass(className.c_str());
    if (!klass)
    {
        error = "Class tidak ketemu: " + className +
                " - coba nama lengkap dengan namespace (mis. Game.Player).";
        return out;
    }
    auto objects = Il2cpp::GC::FindObjects(klass);
    std::string full = klass->getFullName();
    for (size_t i = 0; i < objects.size() && out.size() < 200; i++)
    {
        ScannedObject s;
        s.obj = objects[i];
        s.klass = klass;
        s.className = full.empty() ? className : full;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s #%zu", s.className.c_str(), i + 1);
        s.label = buf;
        out.push_back(std::move(s));
    }
    g_lastScan = out;
    g_lastClass = full.empty() ? className : full;
    return out;
}

size_t LastScanCount() { return g_lastScan.size(); }
const std::string &LastScannedClass() { return g_lastClass; }

void DrawObjectScannerPanel()
{
    static char classBuf[128] = "";
    static std::string statusText;
    ImGui::TextWrapped("Cari object berdasarkan nama class. Object yang belum di-load / sudah "
                       "di-GC tidak muncul - scan ulang setelah object itu muncul di game.");
    ImGui::InputText("Nama class", classBuf, sizeof(classBuf));
    if (ImGui::Button("Scan"))
    {
        std::string err;
        auto found = ScanClass(classBuf, err);
        statusText = err.empty() ? (std::to_string(found.size()) + " object ditemukan untuk " + classBuf +
                                    (found.size() >= 200 ? " (dibatasi 200)." : "."))
                                 : err;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Terakhir: %s (%zu)", g_lastClass.empty() ? "-" : g_lastClass.c_str(),
                        g_lastScan.size());
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
    if (g_lastScan.empty())
    {
        ImGui::TextDisabled("Belum ada hasil scan.");
        return;
    }
    auto &tab = Tool::GetFirstTab();
    for (size_t i = 0; i < g_lastScan.size(); i++)
    {
        auto &s = g_lastScan[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Text("%s", s.label.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Inspect"))
        {
            Inspector::SetTarget(s.obj, s.klass);
            statusText = "Object dipilih - buka sub-tab Inspector untuk melihat field live-nya.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Jadikan target ESP"))
        {
            Esp::GetConfig().targetClass = s.className;
            Esp::SaveConfig();
            statusText = "Target ESP diubah ke " + s.className + ".";
        }
        ImGui::SameLine();
        bool fav = tab.IsFavorite(s.klass);
        if (ImGui::Button(fav ? "Un-favorit" : "Favorit"))
        {
            tab.ToggleFavorite(s.klass);
            statusText = fav ? "Dihapus dari favorit." : "Ditambahkan ke favorit.";
        }
        ImGui::PopID();
    }
}

} // namespace ObjectScanner
