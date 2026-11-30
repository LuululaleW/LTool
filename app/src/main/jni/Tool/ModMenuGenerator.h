#pragma once

// ModMenuGenerator.h — Libtool 1.0-dev
//
// Kumpulkan method yang sudah dipilih (dari PatcherView / Auto-Detect)
// lalu hasilkan main.cpp STANDALONE untuk proyek mod-menu baru —
// bukan libTool. Patch bytes dirakit lewat Patcher::assemble() TANPA
// meng-apply ke game yang sedang jalan; original bytes dibaca dari
// memori method. Offset dihitung terhadap base libil2cpp.so via
// dladdr(methodPointer), jadi main.cpp hasil generate memakai offset
// (bukan alamat absolut) dan tetap benar walau ASLR menggeser base.
//
// SATU SUMBER daftar patch: daftar yang terkumpul di sini
// (ModMenuGenerator::Features(), diisi tab Patcher "Add to Mod Menu")
// dipakai LANGSUNG oleh generator main.cpp DAN generator script Lua
// (LuaRunner::GenerateScriptFromPatches) — tanpa input ulang.
//
// ExportGenerated()/ExportText() menulis ke getExternalFilesDir()
// aplikasi (folder yang bisa dijangkau user) bila Java bridge
// tersedia, kalau tidak jatuh kembali ke getDataPath().
// (SWEEP-G26, 30 Nov 16:49 WIB): SaveGenerated() DIHAPUS — tidak ada
// pemanggil di seluruh tree (grep 30 Nov 2026); jalur tulis yang
// dipakai UI adalah ExportGenerated()/ExportText() di bawah.

#include "Il2cpp/il2cpp-class.h"
#include <cstdint>
#include <jni.h>
#include <string>
#include <vector>

namespace ModMenuGenerator
{

// Target output generator Lua (REDESIGN.md §9.3b + tambahan 30 Nov 11:33 WIB).
enum class LuaTarget
{
    Tool,         // script untuk tool ini (binding tool.*)
    GameGuardian, // script Game Guardian (API gg.*)
};

struct Feature
{
    std::string className;
    std::string methodName;
    std::string libName;     // nama lib target, mis. "libil2cpp.so"
    std::string offsetHex;   // "0x..." relatif terhadap base lib (atau
                             // absolut bila offsetRelative == false)
    std::string addressHex;  // "0x..." alamat absolut saat generate
                             // (hanya dokumentasi — ASLR menggesernya)
    bool offsetRelative = true; // false bila dladdr gagal saat generate
    std::string hexBytes;         // patch bytes, hex dipisah spasi ("C0 03 5F D6")
    std::string originalHexBytes; // byte asli, format yang sama
    std::string returnType;  // mis. "System.Boolean"
    std::string patchKind;   // id preset ("purchase-by-id") atau nama kind ("return_true")
    std::string resolvedKind; // kind yang akhirnya dipakai: "return_true" /
                             // "return_false" / "return_int" / "return_float" /
                             // "return_string_empty" / "nop" / "ret_only"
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
// (SWEEP-G11, 30 Nov 16:49 WIB): mengembalikan true bila fitur masuk
// (baru / diganti), false bila ditolak — alasan penolakan diisi ke
// `reason` bila tidak null, supaya pemanggil (tab Tools / Analisis)
// bisa menampilkan umpan balik, bukan diam. Pemanggil lama yang
// mengabaikan nilai kembali tetap kompilasi (bool yang diabaikan).
bool AddFeature(MethodInfo *method, const char *patchKind, const char *patchValue = "",
                std::string *reason = nullptr);

void RemoveFeature(MethodInfo *method);
void Clear();
const std::vector<CollectedFeature> &Features();

// ---- Jembatan analisis -> generator (Workstream 5, fix round 2) ----
// True bila method ini sudah ada di daftar fitur.
bool HasFeature(MethodInfo *method);

// Terima satu fitur DARI hasil analisis (AnalysisBridge): validasi
// method + preset, panggil AddFeature(), lalu laporkan hasilnya ke
// `status` (bahasa Indonesia). status membedakan "Ditambahkan" vs
// "Diperbarui" (method sudah ada = diganti, sesuai perilaku AddFeature).
// False bila method null / patchKind kosong / AddFeature menolak
// (mis. method tanpa methodPointer). TIDAK mengubah logika generate
// yang sudah ada — hanya pembungkus di atas AddFeature().
bool AddFeatureFromAnalysis(MethodInfo *method, const char *patchKind, const char *patchValue,
                            std::string &status);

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
//
// File hasil generate mengikuti struktur template yang BENAR
// (REDESIGN.md §8): daftar fitur dari GetFeatureList(JNIEnv*,
// jobject) -> jobjectArray, SATU callback Changes(JNIEnv*, jclass,
// jobject, jint, jstring, jint, jlong, jboolean, jstring) dengan
// switch(featNum) memakai macro PATCH_SWITCH template — TANPA
// changeToggle/changeSeekBar, TANPA vector FeatureList global,
// TANPA JNI_OnLoad sendiri (itu milik Menu/Setup.cpp), TANPA
// global Title/Heading/Icon (judul di Menu.cpp::Init(), ikon di
// Menu.cpp::Icon()). Nomor fitur dihitung otomatis dari 0, hanya
// untuk tipe yang dihitung (Category/ButtonLink/RichTextView/
// RichWebView tidak dihitung).
std::string GenerateMainCpp(const std::string &projectName);

// Script .lua dari daftar patch yang SAMA (Features()) —
// toggle menu script (tabel global `menu`) yang memanggil
// tool.patchReturnTrue / patchReturnFalse / patchReturnInt /
// patchReturnFloat / patchReturnNull / patchSkip dan
// tool.restorePatch. Lihat LuaRunner.h untuk API menu-dari-script.
//
// target == GameGuardian: script Game Guardian (API gg.*) — patch
// diterjemahkan ke tulis byte mentah di alamat (base lib + offset)
// lewat gg.setValues, menu lewat gg.choice, feedback gg.toast.
// GG tidak bisa memanggil method IL2CPP by name; batasan jujurnya
// ditulis di header script hasil generate. "" bila tidak ada fitur.
std::string GenerateLuaScript(const std::string &projectName, LuaTarget target = LuaTarget::Tool);

// (SWEEP-G26: GeneratePatchJson() + SaveGenerated() dihapus —
// satu-satunya pemakai patches.json adalah SaveGenerated();
// grep 30 Nov 2026: 0 pemanggil tersisa di seluruh tree.)

// ---- Copy / Export (UI: preview code + tombol Copy dan Export,
// TANPA checkbox pilih fitur — REDESIGN.md §9.4) ----

// Daftarkan JavaVM + Activity APK agar Copy/Export bisa memanggil
// Java (ClipboardHelper). Dipanggil sekali dari Main.cpp —
// mis. di JNI NativeMethods.setActivityContext (lihat snippet di
// laporan rebuild). Tanpa bridge ini CopyToClipboard() false dan
// ExportText() jatuh kembali ke getDataPath(). Mode inject ke game
// (tidak ada Activity) memang tidak punya bridge — itu normal.
void SetJavaBridge(JavaVM *vm, jobject activity);

// Salin teks ke clipboard Android via ClipboardHelper (Java).
// False bila bridge belum terdaftar / clipboard tidak tersedia.
bool CopyToClipboard(const std::string &text);

// Tulis satu file teks ke getExternalFilesDir() aplikasi bila bridge
// tersedia (path bisa dibuka user, mis. lewat file manager), kalau
// tidak ke getDataPath(). outPath diisi path lengkap file yang
// ditulis. False bila tulis gagal.
bool ExportText(const std::string &fileName, const std::string &content, std::string &outPath);

// Export main.cpp + script .lua (keduanya dari Features()) ke
// folder external files. outCppPath/outLuaPath diisi path lengkap.
// False bila tidak ada fitur / tulis gagal.
// (SWEEP-G3, 30 Nov 16:49 WIB): `luaTarget` diteruskan ke
// GenerateLuaScript — sebelumnya ExportGenerated selalu memakai
// target Tool, jadi combo "Game Guardian" diabaikan saat "Export semua".
bool ExportGenerated(const std::string &projectName, std::string &outCppPath, std::string &outLuaPath,
                     LuaTarget luaTarget = LuaTarget::Tool);

// Export hanya script .lua hasil GenerateLuaScript().
// Nama file: ModMenu_<proj>.lua (Tool) atau ModMenu_<proj>_gg.lua
// (Game Guardian).
bool ExportLuaScript(const std::string &projectName, std::string &outPath,
                     LuaTarget target = LuaTarget::Tool);

} // namespace ModMenuGenerator
