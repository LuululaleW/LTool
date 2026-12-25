#pragma once
#include "Il2cpp/il2cpp-class.h"
#include "Tool/Tool.h"
#include <cstdint>
#include <functional>

namespace Frida
{
    struct TraceData
    {
        MethodInfo *method = nullptr;
        std::string msg;
    };

    struct HookContext
    {
        uint64_t x[9]{};
        uint64_t q[16]{}; // q0..q7 (128-bit pairs: q[2*i] = low, q[2*i+1] = high)
        uint64_t sp = 0;
        uint64_t lr = 0;
        bool returning = false;
        bool argsModified = false;
        bool retModified = false;
        uint64_t returnX[2]{};
        uint64_t returnQ[8]{};
        MethodInfo *method = nullptr;
    };

    using HookCallback = std::function<void(HookContext &)>;

    void Init();
    bool Trace(MethodInfo *method, HookerData *data);
    bool Untrace(MethodInfo *method);
    bool isTraced(MethodInfo *method);

    uint64_t InstallHook(MethodInfo *method, HookCallback before, HookCallback after, bool silent = true);
    uint64_t InstallRawHook(uintptr_t address, HookCallback before, HookCallback after);
    bool RemoveHook(uint64_t id);
    void ClearMethodHooks(MethodInfo *method);
    void ClearAllScriptHooks();
    size_t MethodHookCount(MethodInfo *method);
    std::string ResolveAddressLabel(uintptr_t addr);
} // namespace Frida
