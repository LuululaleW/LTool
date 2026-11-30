#pragma once

// ModMenuGenerator.h — Libtool 1.0-dev (Agent B)
//
// Kumpulkan method yang sudah dipilih (dari PatcherView / Auto-Detect)
// lalu hasilkan main.cpp STANDALONE untuk proyek mod-menu baru —
// bukan libTool. Patch bytes dirakit lewat Patcher::assemble() TANPA
// meng-apply ke game yang sedang jalan; original bytes dibaca dari
// memori method. Offset dihitung terhadap base libil2cpp.so via
// dladdr(methodPointer), jadi main.cpp hasil generate memakai offset
// (bukan alamat absolut) dan tetap benar walau ASLR menggeser base.
//
// File hasil ditulis ke getDataPath() oleh SaveGenerated():
//   ModMenu_<project>_main.cpp  dan  ModMenu_<project>_patches.json

#include "Il2cpp/il2cpp-class.h"
#include <cstdint>
#include <string>
#include <vector>

namespace ModMenuGenerator
{

struct Feature
{
    std::string className;
    std::string methodName;
    std::string offsetHex;   // "0x..." relatif terhadap base libil2cpp.so
    std::string returnType;  // mis. "System.Boolean"
    std::string patchKind;   // id preset ("purchase-by-id") atau nama kind ("return_true")
    std::string patchValue;  // mis. "999999" / "2.0" / "true" ("" bila tidak perlu)
    std::string displayName; // "Class::Method" untuk UI
    std::vector<uint8_t> patchBytes;
    std::vector<uint8_t> originalBytes;
};

struct CollectedFeature : Feature
{
    MethodInfo *method = nullptr;
};

// Tambah (atau ganti bila method sudah ada) satu fitur. patchKind
// boleh id preset PatchPresets ("purchase-by-id", "currency-add", ...)
// atau nama kind: "return_true", "return_false", "return_int",
// "return_float", "return_string_empty", "nop", "ret_only".
// patchValue: angka untuk return_int/return_float (kosong = nilai
// default preset). Tidak mengubah game yang sedang jalan.
void AddFeature(MethodInfo *method, const char *patchKind, const char *patchValue = "");

void RemoveFeature(MethodInfo *method);
void Clear();
const std::vector<CollectedFeature> &Features();

// main.cpp standalone bergaya template LGLTeam Android-Mod-Menu
// (GPL-3.0): floating menu overlay Java + JNI, KittyMemory + Dobby,
// string obfuscator (AY obfuscator), offset terhadap base
// libil2cpp.so. BUKAN tiruan struktur internal Libtool (bukan
// EGL-hook Tool.cpp) dan BUKAN menu ImGui. File hasil generate
// membawa header lisensi GPL-3.0 — bila didistribusikan, hasil
// generate turunan template ini harus tetap GPL-3.0. main.cpp hasil
// generate WAJIB diletakkan ke dalam salinan template LGLTeam
// (butuh Menu/, Includes/, KittyMemory, Dobby, xDL, dan Java overlay
// dari template itu) — lihat header comment di file hasil generate.
std::string GenerateMainCpp(const std::string &projectName);

// patches.json: daftar fitur + offset + patch/original bytes (hex).
std::string GeneratePatchJson();

// Tulis main.cpp + patches.json ke getDataPath(). outPath diisi path
// lengkap file main.cpp. False bila tidak ada fitur / tulis gagal.
bool SaveGenerated(const std::string &projectName, std::string &outPath);

} // namespace ModMenuGenerator
