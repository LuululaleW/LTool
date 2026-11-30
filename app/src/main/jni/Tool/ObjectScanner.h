#pragma once

// ObjectScanner.h — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// OBJECT SCANNER (ala ARTIFEX): cari object game berdasarkan nama
// class, tampilkan daftarnya, lalu dari tiap object bisa:
//   - Inspect (buka di Inspector — nilai live -> saran patch),
//   - jadikan target ESP (Esp::GetConfig().targetClass),
//   - tandai Favorit (pakai favorit ClassesTab yang sama dengan tab
//     Tools, jadi badge Favorites menghitung sumber yang sama).
//
// JUJUR: scanner ini hanya memakai GC::FindObjects(class) — object
// yang belum di-load / sudah di-GC tidak muncul. Jumlah object bisa
// besar; hasil dibatasi 200 baris dan bisa difilter nama class.

#include "Il2cpp/il2cpp-class.h"
#include <string>
#include <vector>

namespace ObjectScanner
{

struct ScannedObject
{
    Il2CppObject *obj = nullptr;
    Il2CppClass *klass = nullptr;
    std::string className; // nama lengkap class
    std::string label;     // tampil di daftar, mis. "Player #3"
};

// Cari semua object dari satu class (nama lengkap, mis. "Player" atau
// "Game.Player"). error diisi bila class tidak ketemu. Maks 200 hasil.
std::vector<ScannedObject> ScanClass(const std::string &className, std::string &error);

// Jumlah object hasil scan terakhir (untuk badge ala ARTIFEX).
size_t LastScanCount();
const std::string &LastScannedClass();

// Panel ImGui: input nama class + Scan + daftar + Inspect / ESP / Favorit.
void DrawObjectScannerPanel();

} // namespace ObjectScanner
