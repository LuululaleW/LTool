#pragma once

// Backups.h — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// BACKUPS: simpan / kembalikan patch yang sudah dibuat, supaya bisa
// diuji ulang tanpa kehilangan byte asli maupun byte patch.
//
// Satu backup = satu fitur generator (displayName, lib, offset,
// originalHex, patchHex, kind, value). Restore menulis byte ASLI
// kembali lewat KittyMemory::MemoryPatch (offset relatif terhadap
// base lib). Daftar tersimpan di memori + file JSON
// "<dataPath>/artifex_backups.json" (SaveToFile/LoadFromFile — hanya
// dipanggil di mode game; di demo FileWriter tidak aman, jadi panel
// demo hanya memakai memori).
//
// JUJUR: restore hanya mengembalikan byte di alamat itu — bila game
// sudah memuat ulang code / method sudah di-hook, restore bisa tidak
// berpengaruh. Selalu cek byte saat ini setelah restore.

#include "Il2cpp/il2cpp-class.h"
#include <string>
#include <vector>

namespace Backups
{

struct PatchBackup
{
    std::string displayName; // "StoreManager::AddCoins"
    std::string libName;     // "libil2cpp.so"
    std::string offsetHex;   // "0x..." relatif terhadap base lib
    std::string originalHex; // byte asli ("20 00 80 52")
    std::string patchHex;    // byte patch
    std::string patchKind;   // mis. "currency-add" / "return_int"
    std::string patchValue;  // mis. "999999"
    std::string savedAt;     // teks waktu simpan (bila tersedia)
};

// Jumlah backup tersimpan (untuk badge ala ARTIFEX "Backups (N)").
size_t Count();
const std::vector<PatchBackup> &List();

// Simpan satu backup (ganti bila displayName+offset sudah ada).
// False bila data kosong (offset/hex kosong).
bool SaveBackup(const PatchBackup &backup);

// Simpan backup untuk satu method dari daftar fitur generator
// (ModMenuGenerator::Features()). Dipanggil otomatis setiap kali
// "Add to Mod Menu" ditekan dari panel analisis — jadi patch yang
// masuk generator selalu punya cadangan byte aslinya.
bool SaveBackupForMethod(MethodInfo *method);

// Simpan SEMUA fitur generator saat ini sebagai backup.
size_t SaveAllGeneratorFeatures();

// Kembalikan byte asli backup ke-index. status diisi hasil.
// False bila index di luar daftar / offset tak bisa diparse / tulis gagal.
bool RestoreBackup(size_t index, std::string &status);

// Hapus satu backup dari daftar (tidak mengubah memori game).
bool DeleteBackup(size_t index);
void Clear();

// Persistensi JSON (mode game saja).
bool SaveToFile();
bool LoadFromFile();

// Panel ImGui: daftar backup + Restore/Delete + "Simpan semua fitur".
void DrawBackupsPanel();

} // namespace Backups
