#pragma once

// Disassembler.h — Libtool 1.0-dev (Agent B)
//
// Disassembly method IL2CPP memakai Capstone yang sudah ter-link lewat
// libfrida-gum.a saat USE_FRIDA aktif (frida-gum.h me-rename simbol
// Capstone: cs_open -> _frida_cs_open, dst. — pemakaian cs_* biasa
// tetap benar). Bila USE_FRIDA tidak aktif, tidak ada disassembler:
// Disassemble() mengembalikan entri ".word" per 4 byte dan
// Available() == false, tapi Format() tetap menampilkan alamat + byte
// (hex dump) sehingga tab Opcode tidak pernah kosong.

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
    std::string mnemonic;   // mis. "mov", "ret", atau ".word" (fallback)
    std::string operands;   // mis. "w0, #0x20"
};

// Disassemble `length` byte mulai dari `address`, maksimal `maxInsn`
// instruksi. Membaca memori proses sendiri (kode method IL2CPP sudah
// readable). Mengembalikan vector kosong hanya bila address == nullptr.
std::vector<Insn> Disassemble(void *address, size_t length = 64, int maxInsn = 24);

// Satu baris per instruksi: "0xADDR: BYTES  MNEMONIC OPERANDS".
// Bila vector kosong, mengembalikan "(no instructions)".
std::string Format(const std::vector<Insn> &insns);

// True bila Capstone tersedia (USE_FRIDA aktif dan cs_open berhasil).
bool Available();

} // namespace Disassembler
