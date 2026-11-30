// Backups.cpp — Libtool 1.0-dev (Workstream 5, fix round 2)

#include "Tool/Backups.h"

#include "Il2cpp/Il2cpp.h"
#include "KittyMemory/MemoryPatch.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include "nlohmann/json.hpp"

#include <cstdio>
#include <cstdlib>

namespace Backups
{
namespace
{

std::vector<PatchBackup> g_backups;

bool ParseOffsetHex(const std::string &hex, uintptr_t &out)
{
    if (hex.empty())
        return false;
    char *end = nullptr;
    unsigned long long v = std::strtoull(hex.c_str(), &end, 0);
    if (end == hex.c_str() || *end != '\0' || v == 0)
        return false;
    out = static_cast<uintptr_t>(v);
    return true;
}

// CATATAN: Util::FileWriter/FileReader MENAMBAH getDataPath() sendiri
// ke nama file yang diberikan (lihat Tool/Util.cpp) — jadi di sini
// hanya nama file polos, tanpa path.
std::string BackupsFilePath() { return "artifex_backups.json"; }

} // namespace

size_t Count() { return g_backups.size(); }
const std::vector<PatchBackup> &List() { return g_backups; }

bool SaveBackup(const PatchBackup &backup)
{
    if (backup.offsetHex.empty() || backup.originalHex.empty() || backup.displayName.empty())
        return false;
    for (auto &old : g_backups)
    {
        if (old.displayName == backup.displayName && old.offsetHex == backup.offsetHex)
        {
            old = backup;
            return true;
        }
    }
    g_backups.push_back(backup);
    return true;
}

bool SaveBackupForMethod(MethodInfo *method)
{
    if (!method)
        return false;
    for (auto &f : ModMenuGenerator::Features())
    {
        if (f.method == method)
        {
            PatchBackup b;
            b.displayName = f.displayName;
            b.libName = f.libName;
            b.offsetHex = f.offsetHex;
            b.originalHex = f.originalHexBytes;
            b.patchHex = f.hexBytes;
            b.patchKind = f.patchKind;
            b.patchValue = f.patchValue;
            return SaveBackup(b);
        }
    }
    return false;
}

size_t SaveAllGeneratorFeatures()
{
    size_t n = 0;
    for (auto &f : ModMenuGenerator::Features())
    {
        PatchBackup b;
        b.displayName = f.displayName;
        b.libName = f.libName;
        b.offsetHex = f.offsetHex;
        b.originalHex = f.originalHexBytes;
        b.patchHex = f.hexBytes;
        b.patchKind = f.patchKind;
        b.patchValue = f.patchValue;
        if (SaveBackup(b))
            n++;
    }
    return n;
}

bool RestoreBackup(size_t index, std::string &status)
{
    if (index >= g_backups.size())
    {
        status = "Backup tidak ada (index di luar daftar).";
        return false;
    }
    const PatchBackup &b = g_backups[index];
    uintptr_t offset = 0;
    if (!ParseOffsetHex(b.offsetHex, offset))
    {
        status = "Offset backup tidak bisa diparse: " + b.offsetHex +
                 " - kemungkinan backup ini menyimpan alamat absolut (dladdr gagal saat dibuat). "
                 "Restore dibatalkan supaya tidak menulis ke alamat salah.";
        return false;
    }
    // createWithHex(lib, offsetRelatif, hex) menulis byte ke base(lib)+offset.
    MemoryPatch patch = MemoryPatch::createWithHex(b.libName.c_str(), offset, b.originalHex);
    if (!patch.isValid())
    {
        status = "MemoryPatch tidak valid untuk " + b.displayName + " - lib mungkin belum termuat.";
        return false;
    }
    if (!patch.Modify())
    {
        status = "Gagal menulis byte asli kembali untuk " + b.displayName + ".";
        return false;
    }
    // Verifikasi: baca kembali byte saat ini.
    std::string now = patch.get_CurrBytes();
    status = "Dipulihkan: " + b.displayName + " (" + b.offsetHex + "). Byte sekarang: " + now +
             " - bandingkan dengan byte asli " + b.originalHex + ".";
    return true;
}

bool DeleteBackup(size_t index)
{
    if (index >= g_backups.size())
        return false;
    g_backups.erase(g_backups.begin() + static_cast<long>(index));
    return true;
}

void Clear() { g_backups.clear(); }

bool SaveToFile()
{
    nlohmann::ordered_json j = nlohmann::ordered_json::array();
    for (auto &b : g_backups)
    {
        nlohmann::ordered_json item;
        item["displayName"] = b.displayName;
        item["libName"] = b.libName;
        item["offsetHex"] = b.offsetHex;
        item["originalHex"] = b.originalHex;
        item["patchHex"] = b.patchHex;
        item["patchKind"] = b.patchKind;
        item["patchValue"] = b.patchValue;
        item["savedAt"] = b.savedAt;
        j.push_back(item);
    }
    Util::FileWriter w(BackupsFilePath());
    w.open();
    w.write(j.dump(2).c_str());
    return true;
}

bool LoadFromFile()
{
    Util::FileReader r(BackupsFilePath());
    if (!r.exists())
        return false;
    std::string text = r.read();
    if (text.empty())
        return false;
    try
    {
        auto j = nlohmann::ordered_json::parse(text);
        g_backups.clear();
        for (auto &item : j)
        {
            PatchBackup b;
            b.displayName = item.value("displayName", "");
            b.libName = item.value("libName", "libil2cpp.so");
            b.offsetHex = item.value("offsetHex", "");
            b.originalHex = item.value("originalHex", "");
            b.patchHex = item.value("patchHex", "");
            b.patchKind = item.value("patchKind", "");
            b.patchValue = item.value("patchValue", "");
            b.savedAt = item.value("savedAt", "");
            if (!b.displayName.empty())
                g_backups.push_back(std::move(b));
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void DrawBackupsPanel()
{
    ImGui::TextWrapped("Backups (%zu) - cadangan byte asli tiap patch di generator.", g_backups.size());
    ImGui::TextWrapped("Restore menulis byte ASLI kembali ke alamat patch. Bila game sudah "
                       "memuat ulang code / method sudah di-hook, restore bisa tidak berpengaruh - "
                       "cek byte saat ini setelah restore.");
    static std::string statusText;
    if (ImGui::Button("Simpan semua fitur generator"))
    {
        size_t n = SaveAllGeneratorFeatures();
        statusText = "Disimpan " + std::to_string(n) + " backup dari daftar generator.";
    }
    ImGui::SameLine();
    if (ImGui::Button("Simpan ke file"))
    {
        statusText = SaveToFile() ? "Backup tersimpan ke artifex_backups.json."
                                  : "Gagal menyimpan ke file (butuh mode game).";
    }
    ImGui::SameLine();
    if (ImGui::Button("Muat dari file"))
    {
        statusText = LoadFromFile() ? "Backup dimuat dari file."
                                    : "Tidak ada file backup / file rusak.";
    }
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
    if (g_backups.empty())
    {
        ImGui::TextWrapped("Belum ada backup. Backup dibuat otomatis tiap kali \"Add to Mod Menu\" "
                            "ditekan dari panel analisis / Strings / Inspector.");
        return;
    }
    for (size_t i = 0; i < g_backups.size(); i++)
    {
        auto &b = g_backups[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ImGui::Text("%s", b.displayName.c_str());
        ImGui::TextDisabled("%s @ %s  [%s = %s]", b.libName.c_str(), b.offsetHex.c_str(),
                            b.patchKind.c_str(), b.patchValue.c_str());
        ImGui::TextDisabled("Asli: %s   Patch: %s", b.originalHex.c_str(), b.patchHex.c_str());
        if (ImGui::Button("Restore (kembalikan byte asli)"))
        {
            std::string st;
            RestoreBackup(i, st);
            statusText = st;
        }
        ImGui::SameLine();
        if (ImGui::Button("Hapus backup"))
            DeleteBackup(i);
        ImGui::PopID();
    }
}

} // namespace Backups
