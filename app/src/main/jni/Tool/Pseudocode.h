#pragma once

// Pseudocode.h — Libtool 1.0-dev (Workstream 4, 30 Nov 2026)
//
// Pseudo-C ala IDA Pro dari hasil Disassembler: assignment, pemanggilan
// fungsi dengan argumen bernama, variabel var_XX (slot stack) / v8, v9
// (nilai sementara), dereferensi *(_QWORD *)(...), string ter-resolve
// sebagai a<Nama> (mis. aUserGoldBarsAmount), target BL sebagai
// sub_XXXXXXX (atau nama bila diketahui).
//
// INI BUKAN DECOMPILER IDA. Ini lifter satu-pass di atas disassembly:
// tiap instruksi diterjemahkan ke satu baris pseudo-C (atau dilipat
// bila nilainya dipakai instruksi berikut, seperti ADRP+ADD). Tidak ada
// analisis data-flow penuh, tidak ada rekonstruksi loop / struct /
// tipe, dan nama fungsi/string hanya yang diberikan pemanggil lewat
// Options (di game nyata: nama method IL2CPP yang dipilih + string
// yang dipindai dari byte method). Jangan klaim lebih dari itu di UI
// maupun dokumen — lihat REDESIGN §14.

#include "Tool/Disassembler.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Pseudocode
{

// Peran warna satu segmen teks (dipetakan ke warna tema di Draw()).
enum class Role
{
    Normal = 0, // teks biasa
    Keyword,    // return / if / goto (aksen tema)
    Function,   // nama sub_XXXXXXX / nama method (merah ala IDA)
    String,     // literal "...." (emas — aksen sekunder tema)
    Symbol,     // aUserGoldBarsAmount (aksen tema)
    Number,     // 0x... (ungu muda)
    Address,    // alamat / label loc_XXXX (abu-abu)
    Comment,    // // ... (abu-abu)
};

struct Segment
{
    std::string text;
    Role role = Role::Normal;
};

struct Line
{
    uint64_t address = 0; // alamat instruksi sumber (0 = label/komentar)
    std::vector<Segment> segments;
    std::string plain; // seluruh baris sebagai teks biasa (untuk Copy)
};

struct Options
{
    // Alamat -> nama fungsi yang diketahui (mis. method IL2CPP).
    // Target BL yang tidak ada di sini jadi "sub_XXXXXXX".
    std::map<uint64_t, std::string> symbols;
    // Alamat absolut -> isi string (dari pemindai string / metadata).
    // ADRP+ADD atau LDR literal yang menghitung alamat ini dirender
    // sebagai a<Nama>.
    std::map<uint64_t, std::string> strings;
    // Nama parameter, urut: x0/w0, x1/w1, ... (boleh kosong).
    // Dipakai sebagai pengganti a1/a2/... di pseudocode.
    std::vector<std::string> paramNames;
    // Tipe return method ("System.Void" -> ret jadi "return;").
    std::string returnType;
    // Nama method (hanya untuk baris komentar pembuka, boleh kosong).
    std::string funcName;
};

// Bangun baris pseudo-C dari hasil Disassemble/DisassembleBytes.
std::vector<Line> Build(const std::vector<Disassembler::Insn> &insns, const Options &opt);

// Seluruh baris sebagai teks biasa (untuk tombol Copy).
std::string ToPlainText(const std::vector<Line> &lines);

// Gambar baris-baris dengan pewarnaan syntax (ImGui). Warna diambil
// dari style aktif (aksen tema) + emas sekunder tema; merah fungsi /
// ungu angka adalah warna syntax ala IDA, bukan warna palet UI.
void Draw(const std::vector<Line> &lines);

// ------------------------------------------------------------------
// Data demo (mode demo + host test): byte ARM64 ASLI untuk 3 method
// demo (GetHealth / AddCoins / IsPremium), konsisten dengan semantik
// demo — AddCoins memanggil dengan string "UserGoldBarsAmount".
// BUKAN byte acak: byte di bawah didekode ulang oleh Disassembler
// (decoder minimal di host, Capstone di device) dan hasilnya harus
// sama dengan pseudocode yang ditampilkan. Method demo lain memakai
// byte generik (mov w0, #1; ret).
// ------------------------------------------------------------------
struct DemoMethodData
{
    std::string name;
    std::vector<uint8_t> bytes;
    uint64_t baseAddress = 0x1000;
    std::map<uint64_t, std::string> strings;
    std::map<uint64_t, std::string> symbols;
    std::vector<std::string> paramNames;
    std::string returnType;
};

// nullptr bila nama tidak dikenal -> pemanggil memakai byte generik.
const DemoMethodData *DemoForMethod(const char *name);

} // namespace Pseudocode
