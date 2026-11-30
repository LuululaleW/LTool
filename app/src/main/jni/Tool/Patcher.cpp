#include "Patcher.h"
#include "Il2cpp/il2cpp-class.h"
#include "KittyMemory/KittyMemory.h"

using namespace asmjit;

// HARNESS (30 Nov, fix round 2): every mov* used to swallow the asmjit
// error via ASSERR (a no-op in release) and return kErrorOk — a failed
// mov silently vanished and patch() wrote a ret-only patch (proven by
// tests-host/test_patcher: movInt16(-5) returned Ok and assembled 4
// bytes). ASSERR now records the first error in lastError; assemble()
// refuses to emit bytes when one was recorded, so patch() refuses too.
// (LOGE is a no-op without __DEBUG__, so the log line costs nothing in
// release.) movInt16 additionally casts to uint16_t first: -5 is a
// legitimate Int16 patch value (0xFFFB), not an error.
#define ASSERR(error)                                                                                              \
    do                                                                                                             \
    {                                                                                                              \
        asmjit::Error _e = (error);                                                                                \
        if (_e != asmjit::kErrorOk)                                                                                \
        {                                                                                                          \
            if (lastError == asmjit::kErrorOk)                                                                     \
                lastError = _e;                                                                                    \
            LOGE("Patcher asmjit error: %s => %s", #error, asmjit::DebugUtils::errorAsString(_e));                 \
        }                                                                                                          \
    } while (0)

Patcher::Patcher(MethodInfo *method) : target{method ? method->methodPointer : nullptr}
{
    using namespace asmjit;
    // AUDIT: a null method (or one without code) used to leave target null
    // and patch() memcpy'd into nullptr. Also asmjit::CodeHolder::init can
    // fail — its error was ignored and assemble() then produced garbage.
    if (!target)
    {
        LOGE("Patcher: null method or methodPointer, patcher invalid");
        return;
    }
#ifdef __aarch64__
    Error err = code.init(Environment(Arch::kAArch64));
#else
    Error err = code.init(Environment(Arch::kARM));
#endif
    if (err != kErrorOk)
    {
        LOGE("Patcher: asmjit CodeHolder::init failed: %s", DebugUtils::errorAsString(err));
        return;
    }
    code.attach(&assembler);
    valid = true;
}
Error Patcher::ret()
{
#ifdef __aarch64__
    ASSERR(assembler.ret(asmjit::a64::x30));
#else
    ASSERR(assembler.bx(asmjit::a32::lr));
#endif
    return lastError;
}

Error Patcher::movInt16(int16_t value)
{
    // HARNESS: -5 is a legitimate Int16 value (0xFFFB). Passing the
    // signed value straight to movz/movw (unsigned imm16) made asmjit
    // reject it, and the old code swallowed that error.
    const uint16_t u = static_cast<uint16_t>(value);
#ifdef __aarch64__
    ASSERR(assembler.movz(a64::x0, u));
#else
    ASSERR(assembler.movw(a32::r0, u));
#endif
    return lastError;
}

Error Patcher::movUInt16(uint16_t value)
{
#ifdef __aarch64__
    ASSERR(assembler.movz(a64::x0, value));
#else
    ASSERR(assembler.movw(a32::r0, value));
#endif
    return lastError;
}

asmjit::Error Patcher::movInt32(int32_t value)
{
    uint16_t lowerBit = static_cast<uint16_t>(value);
    uint16_t higherBit = static_cast<uint16_t>(value >> 16);
#ifdef __aarch64__
    ASSERR(assembler.mov(a64::w0, lowerBit));
    ASSERR(assembler.movk(a64::w0, higherBit, a64::lsl(16)));
#else
    ASSERR(assembler.movw(a32::r0, lowerBit));
    ASSERR(assembler.movt(a32::r0, higherBit));
#endif
    return lastError;
}
asmjit::Error Patcher::movUInt32(uint32_t value)
{
    uint16_t lowerBit = static_cast<uint16_t>(value);
    uint16_t higherBit = static_cast<uint16_t>(value >> 16);
#ifdef __aarch64__
    ASSERR(assembler.mov(a64::w0, lowerBit));
    ASSERR(assembler.movk(a64::w0, higherBit, a64::lsl(16)));
#else
    ASSERR(assembler.movw(a32::r0, lowerBit));
    ASSERR(assembler.movt(a32::r0, higherBit));
#endif
    return lastError;
}

asmjit::Error Patcher::movInt64(int64_t value)
{
    uint64_t v = static_cast<uint64_t>(value);
    uint16_t c0 = static_cast<uint16_t>(v);
    uint16_t c1 = static_cast<uint16_t>(v >> 16);
    uint16_t c2 = static_cast<uint16_t>(v >> 32);
    uint16_t c3 = static_cast<uint16_t>(v >> 48);
#ifdef __aarch64__
    // movz meng-nol-kan 48 bit atas, lalu movk mengisi tiap chunk.
    ASSERR(assembler.movz(a64::x0, c0));
    ASSERR(assembler.movk(a64::x0, c1, a64::lsl(16)));
    ASSERR(assembler.movk(a64::x0, c2, a64::lsl(32)));
    ASSERR(assembler.movk(a64::x0, c3, a64::lsl(48)));
#else
    // AAPCS: return 64-bit = r0 (low) + r1 (high). Hanya benar untuk
    // return value / argumen 64-bit; arm32 tidak punya register 64-bit.
    uint32_t lo = static_cast<uint32_t>(v & 0xFFFFFFFFu);
    uint32_t hi = static_cast<uint32_t>(v >> 32);
    ASSERR(assembler.movw(a32::r0, static_cast<uint16_t>(lo)));
    ASSERR(assembler.movt(a32::r0, static_cast<uint16_t>(lo >> 16)));
    ASSERR(assembler.movw(a32::r1, static_cast<uint16_t>(hi)));
    ASSERR(assembler.movt(a32::r1, static_cast<uint16_t>(hi >> 16)));
#endif
    return lastError;
}
asmjit::Error Patcher::movUInt64(uint64_t value)
{
    uint16_t c0 = static_cast<uint16_t>(value);
    uint16_t c1 = static_cast<uint16_t>(value >> 16);
    uint16_t c2 = static_cast<uint16_t>(value >> 32);
    uint16_t c3 = static_cast<uint16_t>(value >> 48);
#ifdef __aarch64__
    ASSERR(assembler.movz(a64::x0, c0));
    ASSERR(assembler.movk(a64::x0, c1, a64::lsl(16)));
    ASSERR(assembler.movk(a64::x0, c2, a64::lsl(32)));
    ASSERR(assembler.movk(a64::x0, c3, a64::lsl(48)));
#else
    uint32_t lo = static_cast<uint32_t>(value & 0xFFFFFFFFu);
    uint32_t hi = static_cast<uint32_t>(value >> 32);
    ASSERR(assembler.movw(a32::r0, static_cast<uint16_t>(lo)));
    ASSERR(assembler.movt(a32::r0, static_cast<uint16_t>(lo >> 16)));
    ASSERR(assembler.movw(a32::r1, static_cast<uint16_t>(hi)));
    ASSERR(assembler.movt(a32::r1, static_cast<uint16_t>(hi >> 16)));
#endif
    return lastError;
}

asmjit::Error Patcher::movFloat(float value)
{
    union FloatBits
    {
        float f;
        uint32_t i;
    };
    FloatBits fb{value};

    uint16_t lowerBit = static_cast<uint16_t>(fb.i);
    uint16_t higherBit = static_cast<uint16_t>(fb.i >> 16);
#ifdef __aarch64__
    ASSERR(assembler.mov(a64::w0, lowerBit));
    ASSERR(assembler.movk(a64::w0, higherBit, a64::lsl(16)));
    ASSERR(assembler.fmov(a64::s0, a64::w0));
#else
    ASSERR(assembler.movw(a32::r0, lowerBit));
    ASSERR(assembler.movt(a32::r0, higherBit));
#endif
    return lastError;
}

asmjit::Error Patcher::movBool(bool value)
{
    int b = value ? 1 : 0;
#ifdef __aarch64__
    ASSERR(assembler.mov(a64::x0, b));
#else
    ASSERR(assembler.mov(a32::r0, b));
#endif
    return lastError;
}

asmjit::Error Patcher::movPtr(void *value)
{
#ifdef __aarch64__
    auto val = imm(value);
    ASSERR(assembler.mov(a64::x0, val));
#else
    uint16_t lowerBit = static_cast<uint16_t>((uintptr_t)value);
    uint16_t higherBit = static_cast<uint16_t>((uintptr_t)value >> 16);
    ASSERR(assembler.movw(a32::r0, lowerBit));
    ASSERR(assembler.movt(a32::r0, higherBit));
#endif
    return lastError;
}

std::vector<uint8_t> Patcher::assemble()
{
    std::vector<uint8_t> bytes;
    if (!valid)
    {
        LOGE("Patcher::assemble called on an invalid patcher");
        return bytes;
    }
    // HARNESS: a failed assembler step used to leave a partial buffer
    // (e.g. ret only, mov silently dropped) that patch() then wrote.
    // Refuse to emit anything once an error was recorded.
    if (lastError != asmjit::kErrorOk)
    {
        LOGE("Patcher::assemble refused: asmjit error %s", asmjit::DebugUtils::errorAsString(lastError));
        return bytes;
    }
    for (auto s : code.sections())
    {
        for (auto c : s->buffer())
        {
            LOGD("%02X", c);
            bytes.push_back(static_cast<uint8_t>(c));
        }
    }
    return bytes;
}

std::vector<uint8_t> Patcher::patch()
{
    std::vector<uint8_t> empty;
    if (!valid || !target)
    {
        LOGE("Patcher::patch refused: invalid patcher (null method?)");
        return empty;
    }
    std::vector<uint8_t> bytes = assemble();
    if (bytes.empty())
    {
        LOGE("Patcher::patch refused: nothing assembled");
        return empty;
    }

    // AUDIT: the old order read the original bytes BEFORE changing page
    // protection (read from a possibly read-only/unmapped page -> SIGSEGV)
    // and ignored ProtectAddr's result (memcpy into a still-read-only page
    // -> SIGSEGV). Now: protect first, check the result, then read + write.
    auto rawBytes = bytes.data();
    auto protect = KittyMemory::ProtectAddr(target, bytes.size(), PROT_READ | PROT_WRITE | PROT_EXEC);
    LOGINT(protect);
    if (!protect)
    {
        LOGE("Patcher::patch refused: cannot change protection of %p (%zu bytes)", target, bytes.size());
        return empty;
    }

    std::vector<uint8_t> originalBytes((uint8_t *)target, (uint8_t *)target + bytes.size());
    for (auto b : originalBytes)
    {
        LOGD("%02X", b);
    }

    memcpy(target, (void *)rawBytes, bytes.size());
    return originalBytes;
}
