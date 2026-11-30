#pragma once

// PatchPresets.h — Libtool 1.0-dev (Agent B)
//
// Auto-deteksi patch dari nama class + nama method + return type +
// jumlah/jenis parameter. Dipakai PatcherView untuk menampilkan panel
// "Auto-Detect": preset yang cocok beserta skor dan alasan singkat,
// lalu user tinggal tekan Apply (atau "Add to Mod Menu").
//
// Deteksi murni heuristik berbasis substring case-insensitive; skor
// 0-100. Skor >= 70 = sangat mungkin, 40-69 = kemungkinan, < 40 =
// tebakan generik (tetap ditampilkan, paling bawah).

#include "Il2cpp/il2cpp-class.h"
#include <cstdint>
#include <string>
#include <vector>

namespace PatchPresets
{

enum class PatchKind
{
    ReturnTrue,       // movBool(true) + ret
    ReturnFalse,      // movBool(false) + ret
    ReturnInt,        // movInt32/64(value) + ret
    ReturnFloat,      // movFloat(value) + ret
    ReturnStringEmpty, // movPtr(nullptr) + ret (string kosong/null, lihat catatan di .cpp)
    Nop,              // ret() saja — method void dilewati
    RetOnly           // ret() saja — alias generik untuk method void
};

struct Preset
{
    const char *id;    // id stabil, dipakai ModMenuGenerator::AddFeature
    const char *title; // judul tampil di UI, mis. "Purchase by ID"
    const char *hint;  // penjelasan singkat cara pakainya
    PatchKind kind;
    int64_t intValue;   // dipakai bila kind == ReturnInt
    double floatValue;  // dipakai bila kind == ReturnFloat
};

struct PresetMatch
{
    const Preset *preset;
    int score; // 0-100
    std::string reason; // alasan singkat, tampil di UI
};

// Deteksi semua preset yang cocok untuk method ini, terurut skor
// menurun. Mengembalikan vector kosong bila tidak ada yang cocok
// (bahkan tebakan generik pun tidak ada — praktisnya tidak terjadi
// untuk method void/bool/int).
std::vector<PresetMatch> Detect(MethodInfo *method);

// Cari preset berdasarkan id (nullptr bila tidak dikenal).
const Preset *FindById(const char *id);

} // namespace PatchPresets
