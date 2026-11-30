#pragma once

// Esp.h — Libtool 1.0-dev (Agent D)
//
// ESP generik untuk game Unity/IL2CPP. Dibangun DI ATAS pola yang sudah
// ada di Tool::GameObjects() (Tool/Tool.cpp): Camera.get_current +
// WorldToScreenPoint + GC::FindObjects, digambar di ImGui background
// draw list. Referensi perilaku: "ESP PROJECT" (main.cpp, ESP khusus
// game zombie) + pola LGLTeam/Android-Mod-Menu (GPL-3.0).
//
// PERBAIKAN terhadap referensi ESP PROJECT:
//  - Jarak dihitung dari RUANG DUNIA (posisi kamera -> posisi entity),
//    BUKAN dari ruang layar seperti referensi (screen-space * 0.1).
//  - Target class, HP getter, dan offset kepala/kaki bisa diubah user
//    (referensi hardcode DProject.ZombieBase / +2.15 / -0.05).
//  - Skeleton di sini ESTIMASI dari kotak (lihat DrawEstimatedSkeleton).
//    Tulang asli butuh Animator + HumanBodyBones, itu pekerjaan lanjutan.

#include "Il2cpp/il2cpp-class.h"
#include "imgui/imgui.h"
#include <string>
#include <vector>

namespace Esp
{

struct Config
{
    bool enabled = true;
    bool box = true;
    bool skeleton = true;   // estimasi dari kotak, bukan tulang asli
    bool healthBar = true;
    bool snapLines = true;
    bool showName = true;
    bool showDistance = true;
    bool showFov = false;

    float maxDistance = 150.0f; // meter (jarak dunia)
    float fovRadius = 210.0f;   // piksel, lingkaran di tengah layar
    float boxHeightRatio = 0.78f; // dari referensi ESP PROJECT (kBaseBoxHeightRatio)
    float boxWidthRatio = 0.72f;  // dari referensi ESP PROJECT (kBaseBoxWidthRatio)
    float headOffset = 1.8f;      // meter di atas posisi root (referensi: 2.15 untuk zombie)
    float feetOffset = 0.05f;     // meter di bawah posisi root (referensi: -0.05)

    ImVec4 boxColor = ImVec4(0.0f, 1.0f, 0.3f, 1.0f);
    ImVec4 lineColor = ImVec4(0.0f, 1.0f, 0.3f, 1.0f);
    ImVec4 skeletonColor = ImVec4(0.0f, 0.86f, 1.0f, 1.0f);
    ImVec4 visibleColor = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
    ImVec4 hiddenColor = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);

    // Kosong = semua GameObject (seperti Tool::GameObjects).
    // Isi nama lengkap class, mis. "DProject.ZombieBase".
    std::string targetClass;
    // Nama method HP di target class, mis. "get_curTotalHP" /
    // "get_totalHP". Kosong = jangan tampilkan health bar.
    std::string healthGetter;
    std::string maxHealthGetter;
    // Nama method Update target (untuk hook di masa depan / generator).
    std::string updateMethod = "Update";
};

struct Entity
{
    Il2CppObject *obj = nullptr;
    ImVec2 head{0, 0}; // posisi layar (koordinat ImGui, y dari atas)
    ImVec2 feet{0, 0};
    float worldDistance = 0.0f; // meter, dari posisi kamera
    float hpRatio = -1.0f;      // -1 = tidak diketahui (bar disembunyikan)
    std::string name;
    bool valid = false;
};

// Config singleton (load malas dari esp_config.json saat pertama dipakai).
Config &GetConfig();
void LoadConfig();
void SaveConfig();
void ResetDefaults();

// Kumpulkan entity untuk frame ini. Polling per frame memakai daftar
// objek yang di-cache dan di-refresh tiap ~0.5 detik (GC::FindObjects
// tiap frame terlalu mahal). Aman dipanggil saat kamera belum ada:
// mengembalikan vector kosong.
std::vector<Entity> Collect();

// Gambar semua entity ke ImGui background draw list. Harus dipanggil
// SETELAH ImGui::NewFrame() di draw_thread (lihat notes-d.txt).
// Tidak menggambar apa-apa bila !GetConfig().enabled.
void Draw(const std::vector<Entity> &entities);

// Skeleton ESTIMASI dari kotak (proporsi dari SkeletonESP::BuildFromBox
// di referensi ESP PROJECT). Nama fungsinya jujur: ini BUKAN tulang
// asli. Tulang asli butuh Animator.GetBoneTransform(HumanBodyBones.*)
// per entity — pekerjaan lanjutan, bukan bagian modul ini.
void DrawEstimatedSkeleton(ImDrawList *draw, ImVec2 rectTop, ImVec2 rectBottom, ImU32 color,
                           float distance);

// Panel pengaturan untuk tab "ESP" di Main.cpp. Termasuk sub-panel
// Chams (Chams::Install/Uninstall) agar semua visual di satu tempat.
void DrawSettings();

} // namespace Esp
