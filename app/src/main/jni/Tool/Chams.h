#pragma once

// Chams.h — Libtool 1.0-dev (Agent D)
//
// Porting + perbaikan dari "ESP PROJECT" Chams.h (208 baris). Di referensi
// itu Chams adalah DEAD CODE: Chams.h tidak pernah di-include main.cpp,
// RenderHook() tidak pernah dipanggil, `handle` (untuk dlsym) tidak pernah
// di-assign, dan perbandingan nama shader memakai `c_str() ==` (membandingkan
// POINTER, bukan isi string). Semua itu diperbaiki di sini:
//
//  - Install() resolve alamat GL via dlopen("libGLESv3.so") (fallback
//    libGLESv2.so, lalu RTLD_DEFAULT) — tidak ada lagi handle kosong.
//  - Nama shader dibandingkan sebagai std::string.
//  - State GL yang diubah (depth range, blend func/color, line width,
//    blend/depth-test enable) di-snapshot di awal hook dan di-restore
//    di akhir — referensi selalu mematikan GL_BLEND di akhir.
//  - Nama shader BISA diubah user (referensi hardcode "unity_SHC").
//  - Tidak aktif otomatis: Install() hanya dipanggil dari UI (panel ESP).
//
// Mode (nomor SAMA dengan referensi supaya preset lama tetap bermakna):
//   0 Off | 1 Depth | 2 Flat | 3 Wireframe | 4 Outline | 5 Lines+Fill |
//   6 Wall+Visible | 7 Wall+Wire+Fill
//
// CATATAN: chams bekerja pada level OpenGL (glDrawElements) dan hanya
// menandai draw call yang shader-nya cocok + count >= 2000 segitiga.
// Butuh game OpenGL nyata untuk verifikasi; di VM ini tidak bisa diuji.

#include "imgui/imgui.h"
#include <string>
#include <vector>

namespace Chams
{

// Pasang hook glGetUniformLocation + glDrawElements (Dobby). Idempotent:
// memanggil dua kali aman. False bila alamat GL tidak ketemu / hook gagal.
bool Install();

// Lepas kedua hook (DobbyDestroy). Aman dipanggil saat belum terpasang.
void Uninstall();

bool IsInstalled();

// 0 = off (pass-through). Di luar 0..7 di-clamp.
int GetMode();
void SetMode(int mode);

// Nama uniform shader yang ditandai, default "unity_SHC" (referensi).
const std::string &GetShaderName();
void SetShaderName(const std::string &name);

// Warna (bisa diedit dari panel ESP).
ImVec4 &GetInWallColor();  // warna saat tertutup dinding (mode 6/7)
ImVec4 &GetVisibleColor(); // warna saat terlihat langsung

// Rainbow (BUG 6, 30 Nov): bila aktif, warna visible mengikuti hue yang
// berputar dan in-wall hue + 180° supaya keduanya tetap bisa dibedakan
// (mode 6/7). Kecepatan 0.5x–3x seperti ESP. Warna Fixed di atas disimpan
// dan kembali saat rainbow dimatikan. Live: dibaca tiap glDrawElements.
void SetRainbow(bool on, float speed);
bool IsRainbow();
float GetRainbowSpeed();

// Jumlah maksimum nama shader yang dicatat (untuk dump, anti-bocor memori).
// Daftar nama shader yang pernah terlihat (hanya pencatatan, tidak memengaruhi
// render). Kosongkan bila tidak diperlukan.
const std::vector<std::string> &SeenShaders();

} // namespace Chams
