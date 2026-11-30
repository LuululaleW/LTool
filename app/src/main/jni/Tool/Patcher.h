#pragma once
#include "asmjit/asmjit.h"
#ifdef __aarch64__
    #include "asmjit/a64.h"
#else
    #include "asmjit/a32.h"
#endif
#include <cstdint>
#include <vector>

struct MethodInfo;

class Patcher
{
  public:
    Patcher(MethodInfo *method);

    asmjit::Error ret();
    asmjit::Error movInt16(int16_t value);
    asmjit::Error movUInt16(uint16_t value);

    asmjit::Error movInt32(int32_t value);
    asmjit::Error movUInt32(uint32_t value);

    // 64-bit: arm64 memakai x0 penuh (movz/movk 4x16-bit); arm32
    // memakai pasangan r0 (low 32-bit) + r1 (high 32-bit) sesuai
    // AAPCS — benar untuk RETURN value 64-bit (dan argumen 64-bit).
    // Bukan "satu register 64-bit": arm32 tidak punya itu.
    asmjit::Error movInt64(int64_t value);
    asmjit::Error movUInt64(uint64_t value);

    asmjit::Error movFloat(float value);

    asmjit::Error movBool(bool value);

    asmjit::Error movPtr(void *value);

    // Merakit byte patch TANPA menulis ke target. patch() memanggil
    // ini lalu memcpy. Satu objek Patcher hanya untuk sekali rakit:
    // jangan panggil assemble() dua kali pada objek yang sama.
    std::vector<uint8_t> assemble();

    std::vector<uint8_t> patch();

    // AUDIT (30 Nov 2026): patch() used to memcpy() into target unchecked.
    // IsValid() is false when the Patcher was built from a null method /
    // null methodPointer or asmjit failed to initialise — patch() then
    // refuses to write and returns an empty vector instead of crashing.
    // HARNESS (30 Nov, fix round 2): any asmjit error recorded while
    // building the patch (see lastError) also refuses the patch —
    // assemble() returns empty, so patch() writes nothing.
    bool IsValid() const { return valid; }
    void *Target() const { return target; }
    asmjit::Error LastError() const { return lastError; }

  private:
    bool valid = false;
    asmjit::Error lastError = asmjit::kErrorOk;
    asmjit::CodeHolder code;
#ifdef __aarch64__
    asmjit::a64::Assembler assembler;
#else
    asmjit::a32::Assembler assembler;
#endif
    void *target;
};
