#pragma once

// Tracer.h — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// TRACER + SPEED (ala ARTIFEX sidebar "Tracer" dan "Speed").
//
// Tracer di sini MEMAKAI data hook yang SUDAH ada (hookerMap di
// Main.cpp/Tool.cpp — method yang di-hook lewat "Trace all" /
// HookerView), bukan memasang hook baru: DrawTracerPanel() membaca
// hitCount per method, mengurutkannya, dan tiap baris bisa langsung
// "Add to Mod Menu" (method yang terpanggil di game = kandidat patch
// yang nyata dieksekusi, bukan sekadar nama).
//
// E12 (SWEEP §2): ada DUA UI bernama "Tracer" — tab sidebar (Main.cpp,
// daftar method ter-hook + Quick Restore) dan sub-tab "Tracer" di
// Analisis (panel ini). Sampai salah satu diganti nama di Main.cpp,
// panel ini memakai judul sendiri "Tracer — hit method (panel
// Analisis)" supaya tidak tertukar. Usulan nama baru ada di laporan
// fix round 2 (sisi Main.cpp milik agen lain).
//
// Speed: baca/tulis UnityEngine.Time.timeScale (getter/setter resmi
// Unity) — slider 0.1x–3.0x + preset. Bila class/method Time tidak
// ada di game ini, panel menampilkan itu (bukan nilai palsu).
//
// JUJUR: tracer hanya melihat method yang SUDAH di-hook; tanpa hook,
// daftar kosong. timeScale mengubah kecepatan SEMUA gameplay (bukan
// hanya satu sistem) — kembalikan ke 1.0x bila game terasa aneh.

#include "Il2cpp/il2cpp-class.h"
#include <cstddef>
#include <string>
#include <vector>

namespace Tracer
{

struct TraceHit
{
    MethodInfo *method = nullptr;
    std::string className;
    std::string methodName;
    int hitCount = 0;
};

// Baca snapshot hit dari hookerMap (diurutkan hit terbanyak dulu).
std::vector<TraceHit> GetHits();

// E24 (sisi Tracer.cpp): jumlah method yang BENAR-BENAR ter-trace =
// yang hitCount > 0, sama seperti daftar yang ditampilkan panel ini.
// hookerMap.size() mentah menghitung juga method yang belum pernah
// terpanggil. Label "Traced method count" di Main.cpp:772 harus memakai
// helper ini, bukan hookerMap.size() (sisi Main.cpp milik agen lain).
size_t CountTracedMethods();

// Panel ImGui: daftar method ter-trace + "Add to Mod Menu" per baris.
void DrawTracerPanel();

// ---- Speed (Time.timeScale) ----
bool IsTimeScaleAvailable();
bool GetTimeScale(float &out);
bool SetTimeScale(float value);
void DrawSpeedPanel();

} // namespace Tracer
