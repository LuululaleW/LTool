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
    // E7 (SWEEP §2): default MATI. Dulu enabled=true + target kosong =
    // kotak untuk SEMUA GameObject begitu tab dibuka di game (termasuk
    // HUD/UI). User harus mengisi Target Class dulu lalu mengaktifkan
    // sendiri. Config tersimpan tetap dihormati LoadConfig.
    bool enabled = false;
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

    // Warna default ESP — dilembutkan (WS2 palet, REDESIGN §14.8):
    // hijau/cyan murni menusuk di overlay tipis; nilai ini selaras
    // dengan warna lembut Chams (Chams.cpp) dan rainbow S=0.72/V=0.92.
    ImVec4 boxColor = ImVec4(0.10f, 0.95f, 0.35f, 1.0f);
    ImVec4 lineColor = ImVec4(0.10f, 0.95f, 0.35f, 1.0f);
    ImVec4 skeletonColor = ImVec4(0.10f, 0.80f, 1.0f, 1.0f);
    ImVec4 visibleColor = ImVec4(0.10f, 0.95f, 0.30f, 1.0f);
    ImVec4 hiddenColor = ImVec4(1.0f, 0.25f, 0.25f, 1.0f);

    // Color mode (REDESIGN §9.6): "fixed" = the colors above,
    // "rainbow" = box / snap lines / skeleton cycle through the
    // spectrum. Persisted in esp_config.json as "colorMode".
    std::string colorMode = "fixed";
    // Rainbow speed multiplier, 0.5x–3x (default 1.5x). hue =
    // (elapsedSeconds * rainbowSpeed) % 360, so at 1.5x one full
    // spectrum cycle takes 240 s — deliberately slow/ambient; raise
    // the multiplier (or the formula) if a faster cycle is wanted.
    float rainbowSpeed = 1.5f;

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

// Force re-resolution of the cached Unity methods (gap-audit A4):
// GetResolve() retries on its own (max 5x, >=5 s apart) while the
// camera / WorldToScreenPoint are missing; this resets the cache
// immediately (e.g. from the "retry resolve" button in DrawSettings).
void ResetResolved();

// Rainbow color for the current moment: hue = (timeSeconds *
// speed) % 360, full saturation/value, converted HSV -> RGB.
// One color for the whole entity (box + snap line + skeleton use
// the same value so an entity reads as one rainbow object).
// Also used by DrawSettings() for the live preview swatch.
ImVec4 RainbowColor(float timeSeconds, float speed);
bool IsRainbowMode(const Config &cfg);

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
