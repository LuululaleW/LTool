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

#ifdef USE_FRIDA
#include "frida-gum.h"
#endif

namespace Disassembler
{
namespace
{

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

#ifdef USE_FRIDA
    csh handle = 0;
#ifdef __aarch64__
    cs_err err = cs_open(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN, &handle);
#else
    cs_err err = cs_open(CS_ARCH_ARM, CS_MODE_ARM, &handle);
#endif
    if (err != CS_ERR_OK)
        return HexDumpInsn(address, length, maxInsn);

    cs_insn *insns = nullptr;
    size_t count = cs_disasm(handle, static_cast<const uint8_t *>(address), length,
                             reinterpret_cast<uint64_t>(address), 0, &insns);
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
