#pragma once

// Disassembler.h — Libtool 1.0-dev (Agent B; Workstream 4, 30 Nov 2026)
//
// Disassembly method IL2CPP memakai Capstone yang sudah ter-link lewat
// libfrida-gum.a saat USE_FRIDA aktif (frida-gum.h me-rename simbol
// Capstone: cs_open -> _frida_cs_open, dst. — pemakaian cs_* biasa
// tetap benar). Capstone adalah sumber UTAMA: Disassemble() dan
// DisassembleBytes() memakai Capstone bila tersedia, dengan detail
// mode (CS_OPT_DETAIL) supaya target branch (B/BL/CBZ/...) terisi.
//
// Bila USE_FRIDA tidak aktif (atau cs_open gagal), JANGAN lagi diam-diam
// jatuh ke ".word" per 4 byte: dipakai dekoder ARM64 minimal
// (Disassembler.cpp, DecodeA64) yang menangani instruksi umum — MOVZ /
// MOVK / MOVN, ADD / SUB (immediate + register), ADR / ADRP, ASR (alias
// SBFM), LDR / STR /
// LDP / STP (immediate), B / BL / B.cond / CBZ / CBNZ / TBZ / TBNZ,
// BR / BLR / RET, ORR / AND / EOR register, CMP, SVC, NOP. Instruksi
// di luar itu TETAP ".word" — tapi hanya untuk instruksi yang memang
// tidak terdekode, bukan untuk semuanya. Batasan dekoder didokumentasikan
// di REDESIGN §14.
//
// DisassembleBytes() murni (tidak membaca memori proses) — dipakai mode
// demo untuk byte contoh dan oleh host test. Disassemble() mem-probe
// keterbacaan dulu (msync) seperti sebelumnya.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Disassembler
{

struct Insn
{
    uint64_t address = 0;   // alamat absolut instruksi
    std::string bytesHex;   // byte instruksi, mis. "20 00 80 52"
    std::string mnemonic;   // mis. "mov", "ret", atau ".word" (tidak terdekode)
    std::string operands;   // mis. "w0, #0x20"
    // Target branch (B/BL/B.cond/CBZ/CBNZ/TBZ/TBNZ) bila diketahui,
    // 0 bila instruksi ini bukan branch / target tidak diketahui.
    bool isBranch = false;
    uint64_t branchTarget = 0;
    // True bila Insn ini berasal dari Capstone (DisassembleCapstone),
    // false bila dari dekoder minimal DecodeA64. Kedua sumber menulis
    // operand ADRP dengan konvensi BERBEDA dan Pseudocode harus tahu
    // sumbernya (cacat uji game nyata 30 Nov 2026, WS6): Capstone
    // menulis alamat halaman ABSOLUT ("adrp x0, #0x15EB000"), decoder
    // minimal menulis offset halaman RELATIF ("adrp x0, #0xC64000").
    // Nilai operand saja tidak bisa membedakan keduanya (keduanya
    // page-aligned dan dalam rentang yang sama), jadi flag ini yang
    // membedakan — jangan dihapus tanpa mengubah handler ADRP di
    // Pseudocode.cpp.
    bool fromCapstone = false;
};

// Disassemble `length` byte mulai dari `address`, maksimal `maxInsn`
// instruksi. Membaca memori proses sendiri (kode method IL2CPP sudah
// readable). Mengembalikan vector kosong hanya bila address == nullptr.
std::vector<Insn> Disassemble(void *address, size_t length = 64, int maxInsn = 24);

// Sama, tapi dari buffer yang sudah ada (tidak membaca memori proses).
// Dipakai mode demo + host test. `baseAddress` = alamat virtual byte
// pertama (untuk ADRP / target branch).
std::vector<Insn> DisassembleBytes(const uint8_t *bytes, size_t length, uint64_t baseAddress,
                                   int maxInsn = 24);

// Byte mentah yang terbaca dari `address` (di-clamp ke halaman yang
// terbaca, seperti Disassemble). Dipakai pane Hex View / Strings.
std::vector<uint8_t> ReadBytes(void *address, size_t length = 64);

// True bila `length` byte mulai dari `address` semuanya terbaca
// (PROT_READ di /proc/self/maps). Dipakai sebelum memcpy dari
// methodPointer (ModMenuGenerator::AddFeature, LuaRunner::restorePatch)
// supaya pointer basi ke code yang sudah di-unload ditolak, bukan
// segfault.
bool IsReadable(const void *address, size_t length);

// Satu baris per instruksi: "0xADDR: BYTES  MNEMONIC OPERANDS".
// Bila vector kosong, mengembalikan "(no instructions)".
std::string Format(const std::vector<Insn> &insns);

// Hex View ala IDA: 16 byte per baris + kolom ASCII.
// "0x00001000: 20 00 80 52 C0 03 5F D6 ........"
std::string FormatHexView(const std::vector<uint8_t> &bytes, uint64_t baseAddress);

struct FoundString
{
    uint64_t address = 0;
    std::string text;
};

// Pindai run ASCII printable (>= minLen) di dalam `bytes`.
// Dipakai pane Strings (tab Opcode). Hanya byte method itu sendiri —
// string yang dirujuk ADRP dari luar method TIDAK ketemu di sini
// (lihat REDESIGN §14).
std::vector<FoundString> FindStrings(const std::vector<uint8_t> &bytes, uint64_t baseAddress,
                                     size_t minLen = 4);

// True bila Capstone tersedia (USE_FRIDA aktif dan cs_open berhasil).
bool Available();

} // namespace Disassembler
