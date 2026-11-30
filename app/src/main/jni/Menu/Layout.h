#pragma once

// Layout.h — Libtool 1.0-dev (Workstream 4, 30 Nov 2026)
//
// Helper layout ala ARTIFEX (REDESIGN §14): sidebar navigasi kiri,
// seksi berjudul, slider rapih, banner status, footer info. Yang
// diambil dari ARTIFEX hanya STRUKTUR-nya — warna SELALU mengikuti
// tema premium aktif (Royal Violet dkk.), JANGAN hardcode warna
// ARTIFEX (slate blue-grey). Bila ada konflik antara kerapihan
// ARTIFEX dan aturan palet, palet yang menang.
//
// Warna yang dipakai helper ini berasal dari ImGui style aktif:
// aksen = ImGuiCol_ButtonHovered (aksen tema), teks = ImGuiCol_Text,
// redup = ImGuiCol_TextDisabled. Warna syntax pseudocode (merah
// fungsi, ungu angka) hidup di Pseudocode::Draw, bukan di sini.

#include "Menu/Icons.h"
#include "imgui/imgui.h"

namespace Layout
{

// Item navigasi sidebar: ikon draw-list + label + badge jumlah di
// kanan (badge < 0 = tidak ada badge). `selected` -> latar aksen +
// bar aksen di kiri. Mengembalikan true bila diklik.
bool SidebarItem(Icons::Tab icon, const char *label, int badge, bool selected);

// Seksi berjudul ala ARTIFEX: bar aksen vertikal + judul huruf kapital
// + garis pemisah. Judul ditulis apa adanya (pemanggil memakai huruf
// kapital, mis. "BOX & GEOMETRY").
void SectionHeader(const char *title);

// Slider ala ARTIFEX: slider memenuhi lebar dengan nilai di tengah,
// label di kanan. Mengembalikan true bila nilai berubah (seperti
// ImGui::SliderInt/SliderFloat).
//
// Varian kolom tetap (fix round 3, layout): bila `labelWidth` > 0,
// baris digambar [label | slider | nilai] — label di kolom tetap
// selebar `labelWidth` di kiri, slider mengisi sisa lebar, nilai
// (format `fmt`) rata kanan di kolom nilai tetap di kanan. `labelWidth`
// HARUS >= label terlebar dalam grup (pemanggil menghitungnya sekali
// dari label terpanjang dan memakainya untuk semua baris grup itu);
// `valueWidth` > 0 memaksa lebar kolom nilai yang sama untuk semua
// baris (0 = otomatis dari nilai maksimum format). Tanpa kedua
// parameter (0, 0) perilakunya persis seperti dulu (slider kiri,
// label kanan) — pemanggil lama tidak berubah. Varian kolom tetap
// dipakai slider Background & Warna di Settings, yang dulu lebar
// slidernya beda-beda per baris (lebar label beda) sehingga label
// mulai di x berbeda-beda; nilai juga tidak lagi tertulis di dalam
// slider (di tengah frame, menimpa grab) melainkan di kolomnya sendiri.
bool SliderRowInt(const char *label, int *v, int vMin, int vMax, const char *fmt = "%d",
                  float labelWidth = 0.0f, float valueWidth = 0.0f);
bool SliderRowFloat(const char *label, float *v, float vMin, float vMax, const char *fmt = "%.2f",
                    float labelWidth = 0.0f, float valueWidth = 0.0f);

// Banner status satu baris penuh (mis. "ESP ACTIVATED [ON]"): latar
// aksen bila on, latar redup bila off. Teks di tengah.
void StatusBanner(const char *text, bool on);

// Footer info: garis pemisah + teks kiri (mis. "Unity: 2022.3.62f3"
// atau "Unity: tidak terdeteksi (demo)") + teks kanan (versi menu).
void Footer(const char *left, const char *right);

} // namespace Layout
