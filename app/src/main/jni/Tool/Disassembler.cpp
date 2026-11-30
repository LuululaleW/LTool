// Disassembler.cpp — Libtool 1.0-dev (Agent B; Workstream 4, 30 Nov 2026)
//
// Capstone datang dari frida-gum.h. Header itu HANYA di-include di
// bawah #ifdef USE_FRIDA, supaya build tanpa Frida tetap jalan.
// frida-gum.h sudah ada di include path CMake saat USE_FRIDA aktif
// (${CMAKE_SOURCE_DIR}/Frida/${CMAKE_ANDROID_ARCH_ABI}), jadi cukup
// #include "frida-gum.h" — benar untuk arm64-v8a maupun armeabi-v7a,
// tidak seperti Frida.cpp yang meng-hardcode path arm64-v8a.
//
// Jalur utama (USE_FRIDA): Capstone + CS_OPT_DETAIL, target branch
// diisi dari operand detail. Jalur tanpa Capstone: dekoder ARM64
// minimal DecodeA64() di bawah — BUKAN ".word" membabi buta.
// ".word" hanya untuk instruksi yang memang tidak dikenali dekoder.

#include "Disassembler.h"
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

#ifdef USE_FRIDA
#include "frida-gum.h"
#endif

namespace Disassembler
{
namespace
{

// HARNESS (30 Nov, fix round 2): the old probe used msync(), which only
// tests whether the range is MAPPED — a PROT_NONE page (mapped but
// unreadable: guard page, stale methodPointer) passes msync, so
// ReadableLength() returned it as readable and Disassemble()/ReadBytes()
// segfaulted copying from it (ASan SEGV proven by tests-host/
// test_disassembler on a RW page followed by a PROT_NONE page). The real
// question is whether the page is mapped with PROT_READ, which only
// /proc/self/maps knows. Parse it per call (Disassemble is UI-rate, not
// hot). Also guards (base + readable) wrapping near UINTPTR_MAX.
size_t ReadableLength(const void *addr, size_t length)
{
    if (!addr || length == 0)
        return 0;
    const uintptr_t pageSize = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (pageSize == 0)
        return 0;
    FILE *maps = std::fopen("/proc/self/maps", "r");
    if (!maps)
        return 0;
    // Collect [start, end) ranges that are mapped readable.
    std::vector<std::pair<uintptr_t, uintptr_t>> readableRanges;
    char line[512];
    while (std::fgets(line, sizeof(line), maps))
    {
        uintptr_t start = 0, end = 0;
        char perms[8] = {0};
        if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %7s", &start, &end, perms) == 3 && perms[0] == 'r')
            readableRanges.emplace_back(start, end);
    }
    std::fclose(maps);
    const uintptr_t base = (uintptr_t)addr;
    size_t readable = 0;
    while (readable < length)
    {
        // Overflow guard: base + readable must not wrap.
        if (readable > UINTPTR_MAX - base)
            break;
        const uintptr_t page = (base + readable) & ~(pageSize - 1);
        bool pageReadable = false;
        size_t chunk = 0;
        for (const auto &range : readableRanges)
        {
            if (page >= range.first && page < range.second)
            {
                pageReadable = true;
                const uintptr_t chunkEnd = range.second < (page + pageSize) ? range.second : (page + pageSize);
                chunk = (size_t)(chunkEnd - (base + readable));
                break;
            }
        }
        if (!pageReadable)
            break;
        if (chunk > length - readable)
            chunk = length - readable;
        readable += chunk;
    }
    return readable;
}

std::string BytesToHex(const uint8_t *bytes, size_t count)
{
    std::string out;
    char buf[4];
    for (size_t i = 0; i < count; i++)
    {
        std::snprintf(buf, sizeof(buf), "%02X", bytes[i]);
        if (i)
            out += ' ';
        out += buf;
    }
    return out;
}

void WordInsn(Insn &in, uint64_t address, const uint8_t *p)
{
    in.address = address;
    in.bytesHex = BytesToHex(p, 4);
    in.mnemonic = ".word";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X",
                  static_cast<unsigned>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24)));
    in.operands = buf;
    in.isBranch = false;
    in.branchTarget = 0;
}

// ------------------------------------------------------------------
// Dekoder ARM64 minimal (dipakai bila Capstone tidak tersedia).
//
// Cakupan (A64, little-endian, instruksi 4 byte): MOVZ/MOVK/MOVN,
// ADD/SUB/ADDS/SUBS immediate (+ CMP alias), ADR/ADRP, LDR/STR/LDRB/
// STRB/LDRH/STRH/LDRSW immediate (unsigned offset), LDR literal,
// LDP/STP (signed offset, pre/post-index), B/BL/B.cond/CBZ/CBNZ/
// TBZ/TBNZ, BR/BLR/RET, ORR/AND/EOR register (tanpa shift; MOV alias),
// ASR (alias SBFM), SVC, NOP. Operand ditulis gaya Capstone supaya Pseudocode hanya
// perlu satu parser ("x0, #0x40", "x8, [x0, #0x20]", "0xTARGET"
// tanpa '#' untuk target branch — sama seperti op_str Capstone).
//
// BATASAN (jujur, lihat REDESIGN §14): TIDAK ada SIMD/FP (FMOV,
// FADD, ...), TIDAK ada multiply/divide, shift register, bitfield
// umum (UBFM/SBFM/BFM — hanya alias ASR-nya yang ditangani, WS6),
// conditional select (CSEL/CSET), load/store eksklusif
// atau atomik, dan TIDAK ada dekode Thumb/arm32 — dekoder ini A64
// saja. Instruksi di luar cakupan -> ".word" (satu instruksi, bukan
// seluruh method).
// ------------------------------------------------------------------
uint32_t LoadWordLE(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int64_t SignExtend(uint64_t value, int bits)
{
    const uint64_t sign = 1ULL << (bits - 1);
    return (int64_t)((value ^ sign) - sign);
}

const char *CondName(uint32_t cond)
{
    static const char *names[16] = {"eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc",
                                    "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"};
    return names[cond & 0xF];
}

// true bila terdekode (in terisi, ukuran selalu 4); false -> pemanggil
// memakai WordInsn. `pc` = alamat instruksi (untuk target branch).
bool DecodeA64(const uint8_t *p, uint64_t pc, Insn &in)
{
    const uint32_t w = LoadWordLE(p);
    char buf[128];
    in.address = pc;
    in.bytesHex = BytesToHex(p, 4);
    in.isBranch = false;
    in.branchTarget = 0;

    auto reg = [](uint32_t n, bool is64, char *dst, size_t cap) {
        if (n == 31)
            std::snprintf(dst, cap, "%s", is64 ? "sp" : "wsp");
        else
            std::snprintf(dst, cap, "%c%u", is64 ? 'x' : 'w', n);
    };

    // RET / NOP (exact)
    if (w == 0xD65F03C0)
    {
        in.mnemonic = "ret";
        in.operands = "";
        return true;
    }
    if (w == 0xD503201F)
    {
        in.mnemonic = "nop";
        in.operands = "";
        return true;
    }
    // SVC #imm16
    if ((w & 0xFFE0001F) == 0xD4000001)
    {
        in.mnemonic = "svc";
        std::snprintf(buf, sizeof(buf), "#0x%X", (w >> 5) & 0xFFFF);
        in.operands = buf;
        return true;
    }
    // B / BL (imm26 << 2)
    if ((w & 0xFC000000) == 0x14000000 || (w & 0xFC000000) == 0x94000000)
    {
        const bool link = (w & 0x80000000) != 0;
        const int64_t off = SignExtend(w & 0x03FFFFFF, 26) << 2;
        const uint64_t target = pc + (uint64_t)off;
        in.mnemonic = link ? "bl" : "b";
        std::snprintf(buf, sizeof(buf), "0x%llX", (unsigned long long)target);
        in.operands = buf;
        in.isBranch = true;
        in.branchTarget = target;
        return true;
    }
    // B.cond (imm19 << 2)
    if ((w & 0xFF000010) == 0x54000000)
    {
        const int64_t off = SignExtend((w >> 5) & 0x7FFFF, 19) << 2;
        const uint64_t target = pc + (uint64_t)off;
        std::snprintf(buf, sizeof(buf), "b.%s", CondName(w & 0xF));
        in.mnemonic = buf;
        std::snprintf(buf, sizeof(buf), "0x%llX", (unsigned long long)target);
        in.operands = buf;
        in.isBranch = true;
        in.branchTarget = target;
        return true;
    }
    // CBZ / CBNZ (imm19 << 2)
    if ((w & 0x7F000000) == 0x34000000 || (w & 0x7F000000) == 0x35000000)
    {
        const bool nz = (w & 0x01000000) != 0;
        const bool sf = (w & 0x80000000) != 0;
        const int64_t off = SignExtend((w >> 5) & 0x7FFFF, 19) << 2;
        const uint64_t target = pc + (uint64_t)off;
        char rt[8];
        reg(w & 0x1F, sf, rt, sizeof(rt));
        in.mnemonic = nz ? "cbnz" : "cbz";
        std::snprintf(buf, sizeof(buf), "%s, 0x%llX", rt, (unsigned long long)target);
        in.operands = buf;
        in.isBranch = true;
        in.branchTarget = target;
        return true;
    }
    // TBZ / TBNZ (bit + imm14 << 2)
    if ((w & 0x7F000000) == 0x36000000 || (w & 0x7F000000) == 0x37000000)
    {
        const bool nz = (w & 0x01000000) != 0;
        const uint32_t bit = (w >> 19) & 0x1F;
        const int64_t off = SignExtend((w >> 5) & 0x3FFF, 14) << 2;
        const uint64_t target = pc + (uint64_t)off;
        char rt[8];
        reg(w & 0x1F, bit >= 32, rt, sizeof(rt));
        in.mnemonic = nz ? "tbnz" : "tbz";
        std::snprintf(buf, sizeof(buf), "%s, #0x%X, 0x%llX", rt, bit, (unsigned long long)target);
        in.operands = buf;
        in.isBranch = true;
        in.branchTarget = target;
        return true;
    }
    // BR / BLR (Rn)
    if ((w & 0xFFFFFC1F) == 0xD61F0000 || (w & 0xFFFFFC1F) == 0xD63F0000)
    {
        const bool link = (w & 0x00200000) != 0;
        char rn[8];
        reg((w >> 5) & 0x1F, true, rn, sizeof(rn));
        in.mnemonic = link ? "blr" : "br";
        in.operands = rn;
        in.isBranch = true; // target = isi register, tidak diketahui statis
        in.branchTarget = 0;
        return true;
    }
    // ADR / ADRP (immhi:immlo; ADRP memakai offset halaman, ADR absolut)
    if ((w & 0x9F000000) == 0x10000000 || (w & 0x9F000000) == 0x90000000)
    {
        const bool page = (w & 0x80000000) != 0;
        const int64_t imm = SignExtend((((w >> 5) & 0x7FFFF) << 2) | ((w >> 29) & 0x3), 21);
        char rd[8];
        reg(w & 0x1F, true, rd, sizeof(rd));
        in.mnemonic = page ? "adrp" : "adr";
        if (page)
            std::snprintf(buf, sizeof(buf), "%s, #0x%llX", rd, (unsigned long long)(imm << 12));
        else
            std::snprintf(buf, sizeof(buf), "%s, #0x%llX", rd, (unsigned long long)(pc + imm));
        in.operands = buf;
        return true;
    }
    // MOVZ / MOVN / MOVK (imm16, hw)
    if ((w & 0xFF800000) == 0x52800000 || (w & 0xFF800000) == 0xD2800000 ||
        (w & 0xFF800000) == 0x12800000 || (w & 0xFF800000) == 0x92800000 ||
        (w & 0xFF800000) == 0x72800000 || (w & 0xFF800000) == 0xF2800000)
    {
        const bool sf = (w & 0x80000000) != 0;
        const uint32_t opc = (w >> 29) & 0x3;
        const uint32_t hw = (w >> 21) & 0x3;
        const uint32_t imm16 = (w >> 5) & 0xFFFF;
        char rd[8];
        reg(w & 0x1F, sf, rd, sizeof(rd));
        in.mnemonic = opc == 0 ? "movn" : (opc == 2 ? "movz" : "movk");
        if (hw)
            std::snprintf(buf, sizeof(buf), "%s, #0x%X, lsl #%u", rd, imm16, hw * 16);
        else
            std::snprintf(buf, sizeof(buf), "%s, #0x%X", rd, imm16);
        in.operands = buf;
        return true;
    }
    // ADD / SUB / ADDS / SUBS immediate (imm12, sh) — CMP alias bila
    // SUBS dengan Rd == 31.
    if ((w & 0xFF000000) == 0x11000000 || (w & 0xFF000000) == 0x91000000 ||
        (w & 0xFF000000) == 0x51000000 || (w & 0xFF000000) == 0xD1000000 ||
        (w & 0xFF000000) == 0x31000000 || (w & 0xFF000000) == 0xB1000000 ||
        (w & 0xFF000000) == 0x71000000 || (w & 0xFF000000) == 0xF1000000)
    {
        const bool sf = (w & 0x80000000) != 0;
        const bool sub = (w & 0x40000000) != 0;
        const bool setFlags = (w & 0x20000000) != 0;
        const uint32_t imm12 = (w >> 10) & 0xFFF;
        const uint32_t sh = (w >> 22) & 0x1;
        const uint32_t imm = imm12 << (sh ? 12 : 0);
        const uint32_t rn = (w >> 5) & 0x1F;
        const uint32_t rd = w & 0x1F;
        char rdS[8], rnS[8];
        reg(rd, sf, rdS, sizeof(rdS));
        reg(rn, sf, rnS, sizeof(rnS));
        if (setFlags && sub && rd == 31)
        {
            in.mnemonic = "cmp";
            std::snprintf(buf, sizeof(buf), "%s, #0x%X", rnS, imm);
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "%s", sub ? (setFlags ? "subs" : "sub") : (setFlags ? "adds" : "add"));
            in.mnemonic = buf;
            std::snprintf(buf, sizeof(buf), "%s, %s, #0x%X", rdS, rnS, imm);
        }
        in.operands = buf;
        return true;
    }
    // ADD / SUB register (tanpa shift) — hanya bentuk dasar.
    if (((w & 0xFFE00000) == 0x8B000000 || (w & 0xFFE00000) == 0xCB000000 ||
         (w & 0xFFE00000) == 0xAB000000 || (w & 0xFFE00000) == 0xEB000000 ||
         (w & 0xFFE00000) == 0x0B000000 || (w & 0xFFE00000) == 0x4B000000 ||
         (w & 0xFFE00000) == 0x2B000000 || (w & 0xFFE00000) == 0x6B000000) &&
        ((w >> 22) & 0x3) == 0 && ((w >> 10) & 0x3F) == 0)
    {
        const bool sf = (w & 0x80000000) != 0;
        const bool sub = (w & 0x40000000) != 0;
        const bool setFlags = (w & 0x20000000) != 0;
        char rdS[8], rnS[8], rmS[8];
        reg(w & 0x1F, sf, rdS, sizeof(rdS));
        reg((w >> 5) & 0x1F, sf, rnS, sizeof(rnS));
        reg((w >> 16) & 0x1F, sf, rmS, sizeof(rmS));
        if (setFlags && sub && (w & 0x1F) == 31)
        {
            in.mnemonic = "cmp";
            std::snprintf(buf, sizeof(buf), "%s, %s", rnS, rmS);
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "%s", sub ? (setFlags ? "subs" : "sub") : (setFlags ? "adds" : "add"));
            in.mnemonic = buf;
            std::snprintf(buf, sizeof(buf), "%s, %s, %s", rdS, rnS, rmS);
        }
        in.operands = buf;
        return true;
    }
    // ORR / AND / EOR register (tanpa shift) — MOV alias bila ORR Rn==31.
    if (((w & 0xFFE00000) == 0xAA000000 || (w & 0xFFE00000) == 0x8A000000 ||
         (w & 0xFFE00000) == 0xCA000000 || (w & 0xFFE00000) == 0x2A000000 ||
         (w & 0xFFE00000) == 0x0A000000 || (w & 0xFFE00000) == 0x4A000000) &&
        ((w >> 22) & 0x3) == 0 && ((w >> 10) & 0x3F) == 0)
    {
        const bool sf = (w & 0x80000000) != 0;
        const uint32_t opc = (w >> 29) & 0x3;
        const uint32_t rn = (w >> 5) & 0x1F;
        char rdS[8], rnS[8], rmS[8];
        reg(w & 0x1F, sf, rdS, sizeof(rdS));
        reg(rn, sf, rnS, sizeof(rnS));
        reg((w >> 16) & 0x1F, sf, rmS, sizeof(rmS));
        if (opc == 1 && rn == 31)
        {
            in.mnemonic = "mov";
            std::snprintf(buf, sizeof(buf), "%s, %s", rdS, rmS);
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "%s", opc == 0 ? "and" : (opc == 1 ? "orr" : "eor"));
            in.mnemonic = buf;
            std::snprintf(buf, sizeof(buf), "%s, %s, %s", rdS, rnS, rmS);
        }
        in.operands = buf;
        return true;
    }
    // ASR (alias SBFM, WS6 — cacat uji game nyata 30 Nov 2026:
    // `asr x8, x8, #3` = 0x9343FD08 dulu jadi `.word`).
    // SBFM: sf | opc=00 | 100110 | N | immr(shift) | imms | Rn | Rd.
    // Alias ASR bila N == sf dan imms == 63 (64-bit) / 31 (32-bit);
    // SBFM umum (sbfx, ...) BUKAN alias dan tetap jatuh ke `.word`.
    // Operand ditulis gaya Capstone ("x8, x8, #3", desimal — sama
    // seperti op_str Capstone) supaya Pseudocode hanya perlu satu parser.
    if ((w & 0x7F800000) == 0x13000000)
    {
        const bool sf = (w & 0x80000000) != 0;
        const uint32_t n = (w >> 22) & 0x1;
        const uint32_t immr = (w >> 16) & 0x3F;
        const uint32_t imms = (w >> 10) & 0x3F;
        const uint32_t maxImm = sf ? 63 : 31;
        if (n == (sf ? 1u : 0u) && imms == maxImm && immr <= maxImm)
        {
            char rdS[8], rnS[8];
            reg(w & 0x1F, sf, rdS, sizeof(rdS));
            reg((w >> 5) & 0x1F, sf, rnS, sizeof(rnS));
            in.mnemonic = "asr";
            std::snprintf(buf, sizeof(buf), "%s, %s, #%u", rdS, rnS, immr);
            in.operands = buf;
            return true;
        }
    }
    // LDR / STR immediate, unsigned offset (size 00=b, 01=h, 10=w, 11=x)
    if ((w & 0xFFC00000) == 0x39400000 || (w & 0xFFC00000) == 0x39000000 ||
        (w & 0xFFC00000) == 0x79400000 || (w & 0xFFC00000) == 0x79000000 ||
        (w & 0xFFC00000) == 0xB9400000 || (w & 0xFFC00000) == 0xB9000000 ||
        (w & 0xFFC00000) == 0xF9400000 || (w & 0xFFC00000) == 0xF9000000 ||
        (w & 0xFFC00000) == 0xB9800000)
    {
        const uint32_t size = (w >> 30) & 0x3;
        const bool load = (w & 0x00400000) != 0;
        const bool signExt = (w & 0xFFC00000) == 0xB9800000; // LDRSW
        const uint32_t imm12 = (w >> 10) & 0xFFF;
        const uint32_t off = imm12 << size;
        const uint32_t rn = (w >> 5) & 0x1F;
        const uint32_t rt = w & 0x1F;
        const bool is64 = size == 3 || signExt;
        char rtS[8], rnS[8];
        reg(rt, is64, rtS, sizeof(rtS));
        reg(rn, true, rnS, sizeof(rnS));
        const char *base = load ? (size == 0 ? "ldrb" : size == 1 ? "ldrh" : size == 2 ? (signExt ? "ldrsw" : "ldr") : "ldr")
                                : (size == 0 ? "strb" : size == 1 ? "strh" : "str");
        in.mnemonic = base;
        if (off == 0)
            std::snprintf(buf, sizeof(buf), "%s, [%s]", rtS, rnS);
        else
            std::snprintf(buf, sizeof(buf), "%s, [%s, #0x%X]", rtS, rnS, off);
        in.operands = buf;
        return true;
    }
    // LDR literal (x / w)
    if ((w & 0xFF000000) == 0x58000000 || (w & 0xFF000000) == 0x18000000)
    {
        const bool is64 = (w & 0x40000000) != 0;
        const int64_t off = SignExtend((w >> 5) & 0x7FFFF, 19) << 2;
        const uint64_t target = pc + (uint64_t)off;
        char rt[8];
        reg(w & 0x1F, is64, rt, sizeof(rt));
        in.mnemonic = "ldr";
        std::snprintf(buf, sizeof(buf), "%s, #0x%llX", rt, (unsigned long long)target);
        in.operands = buf;
        return true;
    }
    // LDP / STP (signed offset, pre/post-index); imm7 << (2|3).
    // Pola tetap: bit30 == 0, bits29:25 == 10100 (mask 0x7E000000);
    // bit31 = ukuran (0 = 32-bit, 1 = 64-bit), bit22 = L, bits24:23
    // = mode (00 signed offset, 01 post-index, 10 pre-index).
    if ((w & 0x7E000000) == 0x28000000)
    {
        const bool is64 = (w & 0x80000000) != 0;
        const bool load = (w & 0x00400000) != 0;
        const int64_t imm7 = SignExtend((w >> 15) & 0x7F, 7) << (is64 ? 3 : 2);
        const uint32_t rt = w & 0x1F;
        const uint32_t rt2 = (w >> 10) & 0x1F;
        const uint32_t rn = (w >> 5) & 0x1F;
        char rtS[8], rt2S[8], rnS[8];
        reg(rt, is64, rtS, sizeof(rtS));
        reg(rt2, is64, rt2S, sizeof(rt2S));
        reg(rn, true, rnS, sizeof(rnS));
        in.mnemonic = load ? "ldp" : "stp";
        // idx: bits24:23 — 00/10 = signed offset, 01 = post-index,
        // 11 = pre-index.
        const uint32_t idx = (w >> 23) & 0x3;
        if (idx == 1) // post-index: [Rn], #imm
            std::snprintf(buf, sizeof(buf), "%s, %s, [%s], #%s0x%llX", rtS, rt2S, rnS, imm7 < 0 ? "-" : "",
                          (unsigned long long)(imm7 < 0 ? -imm7 : imm7));
        else if (idx == 3) // pre-index: [Rn, #imm]!
            std::snprintf(buf, sizeof(buf), "%s, %s, [%s, #%s0x%llX]!", rtS, rt2S, rnS, imm7 < 0 ? "-" : "",
                          (unsigned long long)(imm7 < 0 ? -imm7 : imm7));
        else // signed offset
            std::snprintf(buf, sizeof(buf), "%s, %s, [%s, #%s0x%llX]", rtS, rt2S, rnS, imm7 < 0 ? "-" : "",
                          (unsigned long long)(imm7 < 0 ? -imm7 : imm7));
        in.operands = buf;
        return true;
    }
    return false;
}

std::vector<Insn> DecodeFallback(const uint8_t *bytes, size_t length, uint64_t base, int maxInsn)
{
    std::vector<Insn> out;
    size_t offset = 0;
    while (offset + 4 <= length && static_cast<int>(out.size()) < maxInsn)
    {
        Insn in;
        if (!DecodeA64(bytes + offset, base + offset, in))
            WordInsn(in, base + offset, bytes + offset);
        out.push_back(std::move(in));
        offset += 4;
    }
    return out;
}

#ifdef USE_FRIDA
std::vector<Insn> DisassembleCapstone(const uint8_t *bytes, size_t length, uint64_t base, int maxInsn)
{
    std::vector<Insn> out;
    csh handle = 0;
#ifdef __aarch64__
    cs_err err = cs_open(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN, &handle);
#else
    // arm32 Unity code is usually Thumb (CS_MODE_THUMB); plain ARM
    // mode mis-decodes it. Try Thumb first, fall back to ARM when it yields
    // nothing — the old code only ever tried ARM.
    cs_err err = cs_open(CS_ARCH_ARM, CS_MODE_THUMB, &handle);
#endif
    if (err != CS_ERR_OK)
        return DecodeFallback(bytes, length, base, maxInsn);

    cs_option(handle, CS_OPT_DETAIL, CS_OPT_ON);
    cs_insn *insns = nullptr;
    size_t count = cs_disasm(handle, bytes, length, base, 0, &insns);
#ifndef __aarch64__
    if (count == 0 || !insns)
    {
        cs_free(insns, count);
        insns = nullptr;
        cs_close(&handle);
        if (cs_open(CS_ARCH_ARM, CS_MODE_ARM, &handle) == CS_ERR_OK)
        {
            cs_option(handle, CS_OPT_DETAIL, CS_OPT_ON);
            count = cs_disasm(handle, bytes, length, base, 0, &insns);
        }
    }
#endif
    if (count == 0 || !insns)
    {
        cs_close(&handle);
        return DecodeFallback(bytes, length, base, maxInsn);
    }
    for (size_t i = 0; i < count && static_cast<int>(out.size()) < maxInsn; i++)
    {
        Insn in;
        in.address = insns[i].address;
        in.bytesHex = BytesToHex(insns[i].bytes, insns[i].size);
        in.mnemonic = insns[i].mnemonic;
        in.operands = insns[i].op_str;
        in.fromCapstone = true; // operand ADRP di sini absolut (lihat Disassembler.h)
        // Target branch dari detail (lebih andal daripada parse op_str).
        const cs_detail *detail = insns[i].detail;
        if (detail)
        {
#ifdef __aarch64__
            const cs_arm64 &arm64 = detail->arm64;
            for (uint8_t k = 0; k < arm64.op_count; k++)
            {
                const cs_arm64_op &op = arm64.operands[k];
                if (op.type == ARM64_OP_IMM &&
                    (in.mnemonic == "b" || in.mnemonic == "bl" || in.mnemonic == "cbz" ||
                     in.mnemonic == "cbnz" || in.mnemonic == "tbz" || in.mnemonic == "tbnz" ||
                     in.mnemonic.rfind("b.", 0) == 0))
                {
                    in.isBranch = true;
                    // WS6 (cacat uji game nyata 30 Nov 2026): TBZ/TBNZ
                    // punya DUA immediate — indeks bit dulu, target
                    // terakhir. Ambil IMM TERAKHIR (jangan break di yang
                    // pertama: target jadi 0 = indeks bit -> `goto ?`
                    // dan label loc_ hilang). B/BL/CBZ/CBNZ/B.cond hanya
                    // punya satu immediate, jadi "terakhir" == "pertama"
                    // dan perilaku mereka tidak berubah.
                    in.branchTarget = (uint64_t)op.imm;
                }
            }
#else
            const cs_arm &arm = detail->arm;
            for (uint8_t k = 0; k < arm.op_count; k++)
            {
                const cs_arm_op &op = arm.operands[k];
                if (op.type == ARM_OP_IMM &&
                    (in.mnemonic == "b" || in.mnemonic == "bl" || in.mnemonic == "cbz" ||
                     in.mnemonic == "cbnz" || in.mnemonic.rfind("b.", 0) == 0))
                {
                    in.isBranch = true;
                    in.branchTarget = (uint64_t)op.imm;
                    break;
                }
            }
#endif
        }
        out.push_back(std::move(in));
    }
    cs_free(insns, count);
    cs_close(&handle);
    return out;
}
#endif // USE_FRIDA

} // namespace

bool Available()
{
#ifdef USE_FRIDA
    csh handle = 0;
#ifdef __aarch64__
    if (cs_open(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN, &handle) != CS_ERR_OK)
        return false;
#else
    if (cs_open(CS_ARCH_ARM, CS_MODE_ARM, &handle) != CS_ERR_OK)
        return false;
#endif
    cs_close(&handle);
    return true;
#else
    return false;
#endif
}

std::vector<Insn> DisassembleBytes(const uint8_t *bytes, size_t length, uint64_t baseAddress, int maxInsn)
{
    if (!bytes || length == 0 || maxInsn <= 0)
        return {};
#ifdef USE_FRIDA
    return DisassembleCapstone(bytes, length, baseAddress, maxInsn);
#else
    return DecodeFallback(bytes, length, baseAddress, maxInsn);
#endif
}

std::vector<uint8_t> ReadBytes(void *address, size_t length)
{
    const size_t readable = ReadableLength(address, length);
    if (readable == 0)
        return {};
    const uint8_t *p = static_cast<const uint8_t *>(address);
    return std::vector<uint8_t>(p, p + readable);
}

bool IsReadable(const void *address, size_t length)
{
    if (!address || length == 0)
        return false;
    return ReadableLength(address, length) >= length;
}

std::vector<Insn> Disassemble(void *address, size_t length, int maxInsn)
{
    std::vector<Insn> out;
    if (!address || length == 0 || maxInsn <= 0)
        return out;

    // AUDIT: never disassemble bytes the process cannot read. Clamp to the
    // readable prefix; if nothing is readable, report it instead of crashing.
    length = ReadableLength(address, length);
    if (length == 0)
    {
        Insn in;
        in.address = reinterpret_cast<uint64_t>(address);
        in.bytesHex = "";
        in.mnemonic = "(unreadable address)";
        in.operands = "";
        out.push_back(std::move(in));
        return out;
    }
    return DisassembleBytes(static_cast<const uint8_t *>(address), length,
                            reinterpret_cast<uint64_t>(address), maxInsn);
}

std::string Format(const std::vector<Insn> &insns)
{
    if (insns.empty())
        return "(no instructions)";
    std::string out;
    char line[512];
    for (const auto &in : insns)
    {
        // Alamat 12 hex digit cukup untuk 64-bit; byte dipad agar
        // mnemonic sejajar.
        std::snprintf(line, sizeof(line), "0x%012llX: %-23s %s %s\n",
                      static_cast<unsigned long long>(in.address), in.bytesHex.c_str(), in.mnemonic.c_str(),
                      in.operands.c_str());
        out += line;
    }
    return out;
}

std::string FormatHexView(const std::vector<uint8_t> &bytes, uint64_t baseAddress)
{
    if (bytes.empty())
        return "(no bytes)";
    std::string out;
    char line[128];
    for (size_t row = 0; row < bytes.size(); row += 16)
    {
        const size_t n = bytes.size() - row < 16 ? bytes.size() - row : 16;
        std::string hex, ascii;
        for (size_t i = 0; i < 16; i++)
        {
            if (i < n)
            {
                char b[4];
                std::snprintf(b, sizeof(b), "%02X ", bytes[row + i]);
                hex += b;
                const uint8_t c = bytes[row + i];
                ascii += (c >= 0x20 && c < 0x7F) ? (char)c : '.';
            }
            else
            {
                hex += "   ";
                ascii += ' ';
            }
        }
        std::snprintf(line, sizeof(line), "0x%012llX: %s |%s|\n",
                      static_cast<unsigned long long>(baseAddress + row), hex.c_str(), ascii.c_str());
        out += line;
    }
    return out;
}

std::vector<FoundString> FindStrings(const std::vector<uint8_t> &bytes, uint64_t baseAddress, size_t minLen)
{
    std::vector<FoundString> out;
    size_t i = 0;
    while (i < bytes.size())
    {
        const uint8_t c = bytes[i];
        if (c >= 0x20 && c < 0x7F)
        {
            size_t j = i;
            while (j < bytes.size() && bytes[j] >= 0x20 && bytes[j] < 0x7F)
                j++;
            if (j - i >= minLen)
                out.push_back({baseAddress + i, std::string((const char *)bytes.data() + i, j - i)});
            i = j;
        }
        else
        {
            i++;
        }
    }
    return out;
}

} // namespace Disassembler
