// Disassembler.cpp — Libtool 1.0-dev (Agent B)
//
// Capstone datang dari frida-gum.h. Header itu HANYA di-include di
// bawah #ifdef USE_FRIDA, supaya build tanpa Frida tetap jalan.
// frida-gum.h sudah ada di include path CMake saat USE_FRIDA aktif
// (${CMAKE_SOURCE_DIR}/Frida/${CMAKE_ANDROID_ARCH_ABI}), jadi cukup
// #include "frida-gum.h" — benar untuk arm64-v8a maupun armeabi-v7a,
// tidak seperti Frida.cpp yang meng-hardcode path arm64-v8a.

#include "Disassembler.h"
#include <cstdio>
#include <sys/mman.h>
#include <unistd.h>

#ifdef USE_FRIDA
#include "frida-gum.h"
#endif

namespace Disassembler
{
namespace
{

// AUDIT (30 Nov 2026): Disassemble() used to hand an arbitrary methodPointer
// straight to Capstone, which reads the bytes. A stale/bogus address (method
// from a different Unity version, unloaded code) segfaulted the draw thread.
// Probe the mapping with msync() first and clamp the length to the readable
// pages; unreadable input yields "(unreadable address)" instead of a crash.
size_t ReadableLength(const void *addr, size_t length)
{
    if (!addr || length == 0)
        return 0;
    const uintptr_t pageSize = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (pageSize == 0)
        return 0;
    const uintptr_t base = (uintptr_t)addr;
    size_t readable = 0;
    while (readable < length)
    {
        const uintptr_t page = (base + readable) & ~(pageSize - 1);
        if (msync((void *)page, pageSize, MS_ASYNC) != 0)
            break;
        size_t chunk = pageSize - ((base + readable) & (pageSize - 1));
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

// Fallback tanpa Capstone: satu entri ".word" per 4 byte (sisa byte
// terakhir bila length bukan kelipatan 4). Format() tetap menampilkan
// alamat + byte, jadi UI tidak kosong.
std::vector<Insn> HexDumpInsn(void *address, size_t length, int maxInsn)
{
    std::vector<Insn> out;
    const uint8_t *p = static_cast<const uint8_t *>(address);
    uint64_t base = reinterpret_cast<uint64_t>(address);
    size_t offset = 0;
    while (offset < length && static_cast<int>(out.size()) < maxInsn)
    {
        size_t chunk = length - offset >= 4 ? 4 : length - offset;
        Insn in;
        in.address = base + offset;
        in.bytesHex = BytesToHex(p + offset, chunk);
        in.mnemonic = ".word";
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%08X",
                      chunk == 4 ? static_cast<unsigned>(p[offset] | (p[offset + 1] << 8) |
                                                         (p[offset + 2] << 16) | (p[offset + 3] << 24))
                                 : 0u);
        in.operands = buf;
        out.push_back(std::move(in));
        offset += chunk;
    }
    return out;
}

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

#ifdef USE_FRIDA
    csh handle = 0;
#ifdef __aarch64__
    cs_err err = cs_open(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN, &handle);
#else
    // AUDIT: arm32 Unity code is usually Thumb (CS_MODE_THUMB); plain ARM
    // mode mis-decodes it. Try Thumb first, fall back to ARM when it yields
    // nothing — the old code only ever tried ARM.
    cs_err err = cs_open(CS_ARCH_ARM, CS_MODE_THUMB, &handle);
#endif
    if (err != CS_ERR_OK)
        return HexDumpInsn(address, length, maxInsn);

    cs_insn *insns = nullptr;
    size_t count = cs_disasm(handle, static_cast<const uint8_t *>(address), length,
                             reinterpret_cast<uint64_t>(address), 0, &insns);
#ifndef __aarch64__
    if (count == 0 || !insns)
    {
        // Retry as plain ARM before giving up and hex-dumping.
        cs_free(insns, count);
        insns = nullptr;
        cs_close(&handle);
        if (cs_open(CS_ARCH_ARM, CS_MODE_ARM, &handle) == CS_ERR_OK)
        {
            count = cs_disasm(handle, static_cast<const uint8_t *>(address), length,
                              reinterpret_cast<uint64_t>(address), 0, &insns);
        }
    }
#endif
    if (count == 0 || !insns)
    {
        cs_close(&handle);
        return HexDumpInsn(address, length, maxInsn);
    }
    for (size_t i = 0; i < count && static_cast<int>(out.size()) < maxInsn; i++)
    {
        Insn in;
        in.address = insns[i].address;
        in.bytesHex = BytesToHex(insns[i].bytes, insns[i].size);
        in.mnemonic = insns[i].mnemonic ? insns[i].mnemonic : "";
        in.operands = insns[i].op_str ? insns[i].op_str : "";
        out.push_back(std::move(in));
    }
    cs_free(insns, count);
    cs_close(&handle);
    return out;
#else
    return HexDumpInsn(address, length, maxInsn);
#endif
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

} // namespace Disassembler
