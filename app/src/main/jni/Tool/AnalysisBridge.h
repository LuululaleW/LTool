#pragma once

// AnalysisBridge.h — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// JEMBATAN analisis -> generator.
//
// Masalah yang diselesaikan: tab Opcode/pseudocode (Workstream 4) dan
// generator (ModMenuGenerator / Lua) tadinya terputus — user harus
// menyalin offset, hex bytes, dan nama method dari pseudocode ke
// generator secara manual. Modul ini mengisi struktur fitur yang SUDAH
// dipakai generator (ModMenuGenerator::CollectedFeature, lewat
// ModMenuGenerator::AddFeatureFromAnalysis) langsung dari method yang
// sedang dianalisis — tanpa struktur fitur paralel yang baru.
//
// Alur: AnalyzeMethod(method) -> AnalyzedMethod (nama, offset relatif
// terhadap base libil2cpp.so via dladdr, byte asli, saran patch) ->
// tombol "Add to Mod Menu" / "Generate Lua" di DrawAnalysisPanel() ->
// fitur masuk ke ModMenuGenerator::Features() -> tab Generator / Lua
// yang sudah ada menghasilkan main.cpp / script .lua dari daftar itu.
//
// JUJUR (baca sebelum percaya saran): semua saran patch di sini adalah
// HEURISTIK, bukan kepastian. Auto-detect (PatchPresets) hanya membaca
// nama method + return type; saran dari pseudocode hanya membaca
// pola instruksi awal method (mis. "mov w0, #N; ret"). Analisis statis
// tidak bisa menjamin patch benar di semua game — method bisa punya
// efek samping, overload, atau dipanggil dari tempat yang tidak
// terduga. Karena itu setiap saran dilabeli "Saran patch (periksa
// dulu)" di UI dan user SELALU bisa memeriksa daftar fitur di tab
// Generator sebelum generate. (SWEEP-G9: tab Generator TIDAK punya UI
// edit field — jangan klaim field bisa diedit di sana.) Jangan pernah
// mengklaim saran ini sudah terverifikasi di game.
//
// File ini TIDAK memakai ImGui di header (agar logika inti bisa dicek
// host-side tanpa ImGui); fungsi Draw* ada di .cpp.

#include "Il2cpp/il2cpp-class.h"
#include "Tool/Disassembler.h"
#include <string>
#include <vector>

namespace AnalysisBridge
{

// Satu saran patch untuk satu method. Selalu "saran" — lihat catatan
// di atas. presetId adalah id PatchPresets yang stabil ("currency-add",
// "return_true", ...) atau nama kind ("return_int", "nop", ...);
// patchValue angka untuk return_int/return_float ("" bila tak perlu).
struct SuggestedPatch
{
    std::string presetId;   // mis. "currency-add" / "return_int"
    std::string kindName;   // judul tampil, mis. "Add Currency (Coins/Gems)"
    std::string patchValue; // mis. "999999" / "2.0" / "true" / ""
    std::string reason;     // kenapa saran ini muncul (tampil di UI)
    int score = 0;          // 0-100; >= 70 = kuat, 40-69 = mungkin, < 40 = tebakan
    bool fromPseudocode = false; // true = dari pola instruksi, false = dari nama/return type
};

// Hasil analisis satu method: semua yang dibutuhkan generator, sudah
// terisi — offset, lib, byte asli, return type, dan daftar saran.
struct AnalyzedMethod
{
    MethodInfo *method = nullptr;
    std::string className;  // mis. "StoreManager"
    std::string methodName; // mis. "AddCoins"
    std::string libName = "libil2cpp.so";
    std::string offsetHex;   // "0x..." relatif terhadap base lib (atau
                             // absolut bila offsetRelative == false)
    std::string addressHex;  // "0x..." absolut saat analisis (dokumentasi saja)
    bool offsetRelative = true;
    std::string originalHexBytes; // byte asli awal method ("20 00 80 52 ...")
    std::string returnType;       // mis. "System.Int32"
    std::string paramSummary;     // mis. "(System.Int32 amount)"
    std::vector<Disassembler::Insn> insns; // disassembly awal method
    std::vector<SuggestedPatch> suggestions; // terurut skor menurun
    std::string note; // catatan analisis, mis. bila Capstone tak tersedia
};

// ---- Logika inti (tanpa ImGui, bisa dicek host-side) ----

// Analisis lengkap satu method: nama, offset (dladdr), byte asli,
// disassembly, saran dari auto-detect + dari pseudocode.
AnalyzedMethod AnalyzeMethod(MethodInfo *method);

// Saran patch dari POLA instruksi awal method saja (pseudocode).
// Aturan (arm64; arm32 mengikuti pola yang sama bila Capstone
// mengembalikan mnemonic yang setara):
//   - instruksi pertama "ret"                  -> lewati method (nop/ret_only)
//   - "mov w0, #N" / "movz/movk w0, #N" + ret  -> return_int N
//     (bila return type bool: N==1 -> return_true, N==0 -> return_false)
//   - "mov w0, wzr" + ret                      -> return 0 / return_false
//   - "mov x0, xzr" + ret, return string       -> return_string_empty
//   - "fmov s0, #F" + ret, return float        -> return_float F
// Mengembalikan presetId kosong bila tidak ada pola yang dikenali.
// Skor 75: pola terlihat jelas di kode, tapi tetap saran — method
// bisa saja punya cabang lain sebelum ret (cek pseudocode lengkap).
SuggestedPatch SuggestFromPseudocode(const std::vector<Disassembler::Insn> &insns,
                                     const std::string &returnType);

// Nama fitur yang enak dibaca untuk generator, dari saran + method.
// Mis. "Unlimited Coins (StoreManager::AddCoins)".
std::string SuggestedFeatureName(const AnalyzedMethod &analyzed, const SuggestedPatch &suggestion);

// Masukkan saran ini ke generator (ModMenuGenerator::Features()).
// status diisi teks hasil berbahasa Indonesia, mis. "Ditambahkan ke
// Mod Menu: StoreManager::AddCoins -> 999999" atau alasan gagal.
// False bila method null / saran kosong / AddFeature menolak.
bool AddToGenerator(const AnalyzedMethod &analyzed, const SuggestedPatch &suggestion,
                    std::string &status);

// True bila method ini sudah ada di daftar fitur generator.
bool IsInGenerator(MethodInfo *method);

// Ringkasan teks analisis (untuk tombol Copy di panel).
std::string FormatAnalysisSummary(const AnalyzedMethod &analyzed);

// ---- Strings -> method (pendukung generator) ----

// Satu kandidat hasil pencarian string. "Kandidat" — bukan bukti:
// string literal IL2CPP tidak selalu tampak sebagai byte polos di kode
// method (sering lewat metadata), jadi hasil ini hanya titik awal.
struct StringHit
{
    MethodInfo *method = nullptr;
    std::string className;
    std::string methodName;
    std::string matchKind; // "nama method" / "nama class" / "nama field" / "byte mentah"
    std::string detail;    // apa yang cocok, mis. nama field "UserGoldBarsAmount"
};

// Cari string di antara method kandidat (mis. semua method satu class):
// cocok bila (a) nama method mengandung query, (b) nama class
// mengandung query, (c) salah satu nama field class mengandung query,
// (d) byte mentah awal method mengandung query sebagai UTF-8.
// (d) hanya berarti "byte itu ada di kode" — belum tentu string
// literal yang dipakai method itu. Pencarian case-insensitive.
// Mengembalikan maksimal maxResults hit.
std::vector<StringHit> SearchStringInMethods(const std::vector<MethodInfo *> &candidates,
                                             const std::string &query, int maxResults = 50);

// ---- Panel ImGui (dipanggil dari integrasi UI, lihat REDESIGN §15.6) ----

// Panel analisis untuk method yang sedang dibuka di tab Opcode:
// saran patch (berlabel "Saran patch (periksa dulu)") + tombol
// "Add to Mod Menu" dan "Generate Lua" per saran + ringkasan + Copy.
void DrawAnalysisPanel(AnalyzedMethod &analyzed);

// Panel gabungan ala sidebar ARTIFEX (Strings / Inspector / Backups /
// Object Scanner / Tracer / Speed) — satu entry point untuk tab baru
// di Main.cpp. Tiap sub-panel hidup di modulnya sendiri.
void DrawArtifexPanel();

} // namespace AnalysisBridge
