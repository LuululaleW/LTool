#include "Frida.h"
#include "frida-gum.h"
#include "Frida/gumpp/gumpp.hpp"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-class.h"
#include "Tool/ReferenceFeatures.h"
#include "Tool/Tool.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <dlfcn.h>
#include <map>
#include <memory>

extern std::mutex hookerMtx;
extern int maxLine;
extern std::vector<MethodInfo *> g_Methods;
extern std::unordered_map<void *, HookerData> hookerMap;

MethodInfo *binarySearchClosest(const uintptr_t addr)
{
    if (g_Methods.empty())
        return nullptr;
    int left = 0;
    int right = static_cast<int>(g_Methods.size()) - 1;

    while (left <= right)
    {
        int pivot = left + (right - left) / 2;
        uintptr_t mAddr = reinterpret_cast<uintptr_t>(g_Methods[pivot]->methodPointer);
        if (mAddr == addr)
            return g_Methods[pivot];
        if (mAddr > addr)
            right = pivot - 1;
        else
            left = pivot + 1;
    }
    if (right < 0)
        right = 0;
    return g_Methods[right];
}

namespace Frida
{
    std::string ResolveAddressLabel(uintptr_t addr)
    {
        if (!addr) return "0x0";
        auto closest = binarySearchClosest(addr);
        if (closest && closest->methodPointer)
        {
            uintptr_t base = reinterpret_cast<uintptr_t>(closest->methodPointer);
            if (addr >= base && (addr - base) <= 0x4000)
            {
                char buffer[280]{};
                snprintf(buffer, sizeof(buffer), "%s::%s+0x%" PRIxPTR,
                         closest->getClass()->getFullName().c_str(),
                         closest->getName(), addr - base);
                return buffer;
            }
        }
        Dl_info info{};
        if (dladdr(reinterpret_cast<void *>(addr), &info) && info.dli_fname)
        {
            const char *slash = strrchr(info.dli_fname, '/');
            const char *lib = slash ? slash + 1 : info.dli_fname;
            uintptr_t off = addr - reinterpret_cast<uintptr_t>(info.dli_fbase);
            char buffer[280]{};
            if (info.dli_sname)
                snprintf(buffer, sizeof(buffer), "%s!%s (+0x%" PRIxPTR ")", lib, info.dli_sname, off);
            else
                snprintf(buffer, sizeof(buffer), "%s+0x%" PRIxPTR, lib, off);
            return buffer;
        }
        char hex[32]{};
        snprintf(hex, sizeof(hex), "0x%" PRIxPTR, addr);
        return hex;
    }

    namespace
    {
        struct HookEntry
        {
            uint64_t id = 0;
            void *address = nullptr;
            MethodInfo *method = nullptr;
            HookCallback before;
            HookCallback after;
        };

        struct InvocationState
        {
            bool active = false;
            bool stalking = false;
            bool counted = false;
            MethodInfo *method = nullptr;
            Il2CppObject *savedThis = nullptr;
        };

        thread_local int chainDepth = 0;

        void DispatchChainedMethods(HookerData *hookerData, MethodInfo *methodA, Il2CppObject *thisA,
                                    Gum::InvocationContext *context, bool isLeave)
        {
            if (!hookerData || !methodA || chainDepth > 0) return;
            std::vector<ChainedMethod> pending;
            {
                std::lock_guard<std::mutex> lock(hookerMtx);
                for (const auto &ch : hookerData->chainedMethods)
                {
                    if (ch.target && ch.onLeave == isLeave)
                        pending.push_back(ch);
                }
            }
            if (pending.empty()) return;

            struct ChainGuard { int &d; ~ChainGuard() { --d; } };
            ++chainDepth;
            ChainGuard guard{chainDepth};

            if (!Il2cpp::EnsureAttached()) return;

            const bool aStatic = Il2cpp::GetIsMethodStatic(methodA);
            const uint32_t aParamCount = Il2cpp::GetMethodParamCount(methodA);
            std::vector<uint64_t> aRawScalars;
            std::vector<bool> aIsFloat;
            if (!isLeave && context && aParamCount > 0)
            {
#if defined(__aarch64__)
                auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context());
                if (cpu)
                {
                    uint32_t gp = aStatic ? 0 : 1;
                    uint32_t fp = 0;
                    for (uint32_t p = 0; p < aParamCount && p < 8; ++p)
                    {
                        auto *pt = Il2cpp::GetMethodParam(methodA, p);
                        bool flt = pt && (pt->type == IL2CPP_TYPE_R4 || pt->type == IL2CPP_TYPE_R8);
                        aIsFloat.push_back(flt);
                        uint64_t raw = 0;
                        if (flt && fp < 8)
                        {
                            std::memcpy(&raw, &cpu->q[fp], sizeof(raw));
                            ++fp;
                        }
                        else if (!flt && gp < 8)
                        {
                            raw = cpu->x[gp++];
                        }
                        aRawScalars.push_back(raw);
                    }
                }
#else
                auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context());
                if (cpu)
                {
                    uint32_t gp = aStatic ? 0 : 1;
                    for (uint32_t p = 0; p < aParamCount && p < 8; ++p)
                    {
                        auto *pt = Il2cpp::GetMethodParam(methodA, p);
                        bool flt = pt && (pt->type == IL2CPP_TYPE_R4 || pt->type == IL2CPP_TYPE_R8);
                        aIsFloat.push_back(flt);
                        uint64_t raw = (gp < 4) ? static_cast<uint64_t>(cpu->r[gp++]) : 0;
                        aRawScalars.push_back(raw);
                    }
                }
#endif
            }

            std::vector<size_t> firedIndices;
            for (size_t idx = 0; idx < pending.size(); ++idx)
            {
                const auto &ch = pending[idx];
                MethodInfo *methodB = ch.target;
                if (!methodB || !methodB->methodPointer) continue;

                const bool bStatic = Il2cpp::GetIsMethodStatic(methodB);
                void *receiver = nullptr;
                if (!bStatic)
                {
                    Il2CppClass *bClass = methodB->getClass();
                    // An explicit receiver must never fall back to a different instance.
                    if (ch.instanceOwner && (!ch.customThis || !ReferenceUI::ObjectReadable(ch.customThis))) continue;
                    if (ch.customThis && ReferenceUI::ObjectReadable(ch.customThis))
                    {
                        receiver = ch.customThis;
                    }
                    else if (ch.passThis && !aStatic && thisA && ReferenceUI::ObjectReadable(thisA))
                    {
                        if (!bClass || Il2cpp::IsClassParentOf(thisA->klass, bClass))
                            receiver = thisA;
                    }
                    if (!receiver && bClass)
                    {
                        std::lock_guard<std::mutex> lock(hookerMtx);
                        auto cit = HookerData::collectSet.find(bClass);
                        if (cit != HookerData::collectSet.end() && !cit->second.empty())
                        {
                            Il2CppObject *cand = *cit->second.begin();
                            if (ReferenceUI::ObjectReadable(cand)) receiver = cand;
                        }
                    }
                    if (!receiver) continue;
                }

                const uint32_t bParamCount = Il2cpp::GetMethodParamCount(methodB);
                Il2CppException *exc = nullptr;
                if (bParamCount == 0)
                {
                    Il2cpp::RuntimeInvoke(methodB, receiver, nullptr, &exc);
                }
                else if (ch.arguments && ch.arguments->values.size() == bParamCount &&
                         ch.arguments->valueTypes.size() == bParamCount && bParamCount <= 32)
                {
                    // Arguments are boxed and rooted once when the link is saved.
                    // Reuse them for each A call; do not rebuild or rescan objects.
                    void *argPtrs[32]{};
                    bool ready = true;
                    for (uint32_t p = 0; p < bParamCount; ++p) {
                        auto *value = ch.arguments->values[p].get();
                        if (ch.arguments->valueTypes[p]) {
                            if (!value) { ready = false; break; }
                            argPtrs[p] = Il2cpp::GetUnboxedValue(value);
                        } else argPtrs[p] = value;
                    }
                    if (!ready) continue;
                    Il2cpp::RuntimeInvoke(methodB, receiver, argPtrs, &exc);
                }
                else if (ch.forwardArgs && !isLeave && bParamCount <= aRawScalars.size())
                {
                    uint64_t storage[8]{};
                    void *argPtrs[8]{};
                    bool compatible = true;
                    for (uint32_t p = 0; p < bParamCount && p < 8; ++p)
                    {
                        auto *pt = Il2cpp::GetMethodParam(methodB, p);
                        bool bFlt = pt && (pt->type == IL2CPP_TYPE_R4 || pt->type == IL2CPP_TYPE_R8);
                        if (!pt || bFlt != aIsFloat[p]) { compatible = false; break; }
                        storage[p] = aRawScalars[p];
                        bool isRef = !pt->isValueType() && !pt->isPrimitive() && !pt->isEnum();
                        argPtrs[p] = isRef ? reinterpret_cast<void *>(storage[p]) : &storage[p];
                    }
                    if (compatible)
                        Il2cpp::RuntimeInvoke(methodB, receiver, argPtrs, &exc);
                    else
                        continue;
                }
                else
                {
                    // Skip mismatched non-zero parameter chain without forwarding enabled.
                    continue;
                }

                if (!exc) firedIndices.push_back(idx);
            }

            if (!firedIndices.empty())
            {
                std::lock_guard<std::mutex> lock(hookerMtx);
                for (size_t fi : firedIndices)
                {
                    const auto &pCh = pending[fi];
                    for (auto &live : hookerData->chainedMethods)
                    {
                        if (live.target == pCh.target && live.onLeave == isLeave)
                        {
                            ++live.callCount;
                            break;
                        }
                    }
                }
            }
        }

        struct StalkerSession
        {
            std::mutex mtx;
            std::vector<uintptr_t> targets;
            bool collecting = false;
        };

        std::mutex callbacksMtx;
        std::map<uint64_t, HookEntry> scriptHooks;
        uint64_t nextHookId = 1;
        thread_local int hookDepth = 0;

        StalkerSession &StalkerState()
        {
            static auto *s = new StalkerSession;
            return *s;
        }

        void StalkerCallout(GumCpuContext *cpu, gpointer)
        {
            auto &s = StalkerState();
            if (!s.collecting) return;
#if defined(__aarch64__)
            auto *arm = reinterpret_cast<GumArm64CpuContext *>(cpu);
            uintptr_t pc = static_cast<uintptr_t>(arm->pc);
#else
            uintptr_t pc = 0;
            (void)cpu;
#endif
            if (!pc) return;
            std::lock_guard<std::mutex> lock(s.mtx);
            if (s.targets.size() < 64 &&
                std::find(s.targets.begin(), s.targets.end(), pc) == s.targets.end())
            {
                s.targets.push_back(pc);
            }
        }

        void StalkerTransform(GumStalkerIterator *iterator, GumStalkerWriter *, gpointer)
        {
            const cs_insn *insn = nullptr;
            bool put = false;
            while (gum_stalker_iterator_next(iterator, &insn))
            {
                if (!put && insn && (insn->id == ARM64_INS_BL || insn->id == ARM64_INS_BLR))
                {
                    gum_stalker_iterator_put_callout(iterator, StalkerCallout, nullptr, nullptr);
                    put = true;
                }
                gum_stalker_iterator_keep(iterator);
                if (put && insn && insn->id != ARM64_INS_BL && insn->id != ARM64_INS_BLR)
                    put = false;
            }
        }

        std::vector<HookEntry> SnapshotHooks(void *address)
        {
            std::lock_guard<std::mutex> lock(callbacksMtx);
            std::vector<HookEntry> out;
            for (const auto &kv : scriptHooks)
            {
                if (kv.second.address == address)
                    out.push_back(kv.second);
            }
            return out;
        }

        void FillFromCpu(HookContext &hctx, Gum::InvocationContext *context, bool returning)
        {
            hctx.returning = returning;
#if defined(__aarch64__)
            auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context());
            if (!cpu) return;
            for (int i = 0; i < 9; ++i) hctx.x[i] = cpu->x[i];
            std::memcpy(hctx.q, cpu->q, sizeof(hctx.q));
            hctx.sp = cpu->sp;
            hctx.lr = cpu->lr;
            if (returning)
            {
                hctx.returnX[0] = cpu->x[0];
                hctx.returnX[1] = cpu->x[1];
                std::memcpy(hctx.returnQ, cpu->q, sizeof(hctx.returnQ));
            }
#else
            auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context());
            if (!cpu) return;
            for (int i = 0; i < 8; ++i) hctx.x[i] = cpu->r[i];
            hctx.x[8] = cpu->r8;
            std::memset(hctx.q, 0, sizeof(hctx.q));
            hctx.sp = cpu->sp;
            hctx.lr = cpu->lr;
            if (returning)
            {
                hctx.returnX[0] = cpu->r[0];
                hctx.returnX[1] = cpu->r[1];
                std::memset(hctx.returnQ, 0, sizeof(hctx.returnQ));
            }
#endif
        }
    } // namespace

    static void ApplyArgsToCpu(const HookContext &hctx, Gum::InvocationContext *context)
    {
        if (!hctx.argsModified) return;
#if defined(__aarch64__)
        if (auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context()))
        {
            for (int i = 0; i < 9; ++i) cpu->x[i] = hctx.x[i];
            std::memcpy(cpu->q, hctx.q, sizeof(hctx.q));
        }
#else
        if (auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context()))
        {
            for (int i = 0; i < 8; ++i) cpu->r[i] = static_cast<uint32_t>(hctx.x[i]);
            cpu->r8 = static_cast<uint32_t>(hctx.x[8]);
        }
#endif
    }

    static void ApplyReturnToCpu(const HookContext &hctx, Gum::InvocationContext *context)
    {
        if (!hctx.retModified) return;
        context->replace_return_value_ptr(reinterpret_cast<void *>(hctx.returnX[0]));
#if defined(__aarch64__)
        if (auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context()))
        {
            cpu->x[0] = hctx.returnX[0];
            cpu->x[1] = hctx.returnX[1];
            std::memcpy(cpu->q, hctx.returnQ, sizeof(hctx.returnQ));
        }
#else
        if (auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context()))
        {
            cpu->r[0] = static_cast<uint32_t>(hctx.returnX[0]);
            cpu->r[1] = static_cast<uint32_t>(hctx.returnX[1]);
        }
#endif
    }

    class RawListener : public Gum::InvocationListener
    {
    public:
        struct RawInvocationState
        {
            bool active = false;
            bool counted = false;
        };

        std::atomic<int> inFlight{0};
        std::chrono::steady_clock::time_point detachedAt{};

        virtual void on_enter(Gum::InvocationContext *context)
        {
            auto *state = context->get_listener_invocation_data<RawInvocationState>();
            state->active = false;
            state->counted = false;
            inFlight.fetch_add(1, std::memory_order_relaxed);
            state->counted = true;
            void *addr = context->get_listener_function_data<void>();
            if (!addr || hookDepth >= 64)
                return;

            ++hookDepth;
            state->active = true;
            auto list = SnapshotHooks(addr);
            if (!list.empty())
            {
                HookContext hctx{};
                FillFromCpu(hctx, context, false);
                for (auto &entry : list)
                {
                    if (entry.before)
                        entry.before(hctx);
                }
                ApplyArgsToCpu(hctx, context);
            }
            --hookDepth;
        }

        virtual void on_leave(Gum::InvocationContext *context)
        {
            auto *state = context->get_listener_invocation_data<RawInvocationState>();
            struct LeaveGuard
            {
                std::atomic<int> &cnt;
                RawInvocationState *st;
                ~LeaveGuard()
                {
                    if (st && st->counted)
                    {
                        st->counted = false;
                        cnt.fetch_sub(1, std::memory_order_release);
                    }
                }
            } guard{inFlight, state};

            void *addr = context->get_listener_function_data<void>();
            if (!state->active || !addr || hookDepth >= 64)
                return;

            ++hookDepth;
            auto list = SnapshotHooks(addr);
            if (!list.empty())
            {
                HookContext hctx{};
                FillFromCpu(hctx, context, true);
                for (auto &entry : list)
                {
                    if (entry.after)
                        entry.after(hctx);
                }
                ApplyReturnToCpu(hctx, context);
            }
            --hookDepth;
        }
    };

    class TraceListener : public Gum::InvocationListener
    {
      private:
        Gum::RefPtr<Gum::Backtracer> backtracer;

      public:
        std::atomic<int> inFlight{0};
        std::chrono::steady_clock::time_point detachedAt{};

        TraceListener() : backtracer(Gum::Backtracer_make_accurate())
        {
            if (!backtracer)
            {
                LOGE("Failed to create backtracer");
            }
        }

        void Backtracer(Gum::InvocationContext *context)
        {
            auto hookerData = context->get_listener_function_data<HookerData>();
            if (!backtracer) return;

            Gum::ReturnAddressArray return_addresses{};
            backtracer->generate(context->get_cpu_context(), return_addresses);
            std::vector<std::string> result;
            for (int i = 0; i < return_addresses.len; i++)
            {
                uintptr_t addr = reinterpret_cast<uintptr_t>(return_addresses.items[i]);
                result.push_back(ResolveAddressLabel(addr));
            }
            if (!result.empty())
            {
                hookerData->backtraced.push_back(result);
                std::lock_guard<std::mutex> lock(hookerMtx);
                for (size_t i = 0; i < std::min<size_t>(result.size(), 2); ++i)
                {
                    if (hookerData->calledBy.size() < 64 &&
                        std::find(hookerData->calledBy.begin(), hookerData->calledBy.end(), result[i]) == hookerData->calledBy.end())
                    {
                        hookerData->calledBy.push_back(result[i]);
                    }
                }
            }
        }

        virtual void on_enter(Gum::InvocationContext *context)
        {
            auto *state = context->get_listener_invocation_data<InvocationState>();
            *state = InvocationState{};
            inFlight.fetch_add(1, std::memory_order_relaxed);
            state->counted = true;
            auto hookerData = context->get_listener_function_data<HookerData>();
            if (!hookerData || !hookerData->method) return;
            state->method = hookerData->method;
            state->savedThis = (!Il2cpp::GetIsMethodStatic(hookerData->method))
                                   ? context->get_nth_argument<Il2CppObject *>(0)
                                   : nullptr;

            bool doBacktrace = false;
            bool doStalk = false;
            bool isSilent = false;
            uintptr_t lrAddr = 0;
#if defined(__aarch64__)
            if (auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context()))
                lrAddr = static_cast<uintptr_t>(cpu->lr);
#else
            if (auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context()))
                lrAddr = static_cast<uintptr_t>(cpu->lr);
#endif

            {
                std::lock_guard<std::mutex> lock(hookerMtx);
                hookerData->hitCount++;
                isSilent = hookerData->silent;
                if (!isSilent)
                {
                    doBacktrace = hookerData->backtracing;
                    hookerData->time = 1.f;
                    auto method = hookerData->method;
                    if (hookerData->captureInstances && !Il2cpp::GetIsMethodStatic(method))
                    {
                        auto thiz = context->get_nth_argument<Il2CppObject *>(0);
                        if (thiz)
                        {
                            auto *cls = method->getClass();
                            auto &set = HookerData::collectSet[cls];
                            if (HookerData::collectSet.size() > 128)
                            {
                                for (auto it = HookerData::collectSet.begin(); it != HookerData::collectSet.end();)
                                {
                                    if (it->first != cls && HookerData::collectSet.size() > 96)
                                        it = HookerData::collectSet.erase(it);
                                    else
                                        ++it;
                                }
                            }
                            if (set.size() < 512)
                            {
                                set.emplace(thiz);
                                if (hookerData->captureOnce)
                                    hookerData->captureInstances = false;
                            }
                        }
                    }
                    if (lrAddr && hookerData->calledBy.size() < 64)
                    {
                        auto caller = ResolveAddressLabel(lrAddr);
                        if (std::find(hookerData->calledBy.begin(), hookerData->calledBy.end(), caller) ==
                            hookerData->calledBy.end())
                            hookerData->calledBy.push_back(caller);
                    }
                    if (hookerData->stalkArmed)
                    {
                        hookerData->stalkArmed = false;
                        doStalk = true;
                    }
                }
            }

            if (doBacktrace)
                Backtracer(context);

            if (!isSilent)
            {
                auto method = hookerData->method;
                char buffer[256]{0};
                snprintf(buffer, sizeof buffer, "%p | %s::%s", (void *)method->getAbsAddress(),
                         method->getClass()->getName(), method->getName());
                if (!HookerData::visited.empty())
                {
                    bool updated = false;
                    for (auto it = HookerData::visited.rbegin(); it != HookerData::visited.rend(); ++it)
                    {
                        if (it->name == buffer)
                        {
                            it->goneTime = 10.f;
                            it->time = 2.f;
                            it->hitCount++;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated) HookerData::visited.push_back({buffer, 2.f, 10.f, 0});
                }
                else
                {
                    HookerData::visited.push_back({buffer, 2.f, 10.f, 0});
                }
            }

            if (hookDepth < 64)
            {
                ++hookDepth;
                state->active = true;
                auto list = SnapshotHooks(hookerData->method->methodPointer);
                if (!list.empty())
                {
                    HookContext hctx{};
                    hctx.method = hookerData->method;
                    FillFromCpu(hctx, context, false);
                    for (auto &entry : list)
                    {
                        if (entry.before)
                            entry.before(hctx);
                    }
                    if (hctx.argsModified)
                    {
#if defined(__aarch64__)
                        if (auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context()))
                        {
                            for (int i = 0; i < 9; ++i) cpu->x[i] = hctx.x[i];
                            std::memcpy(cpu->q, hctx.q, sizeof(hctx.q));
                        }
#else
                        if (auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context()))
                        {
                            for (int i = 0; i < 8; ++i) cpu->r[i] = static_cast<uint32_t>(hctx.x[i]);
                            cpu->r8 = static_cast<uint32_t>(hctx.x[8]);
                        }
#endif
                    }
                }
                --hookDepth;
            }

            if (doStalk && gum_stalker_is_supported())
            {
                static GumStalker *stalker = gum_stalker_new();
                if (stalker)
                {
                    auto &s = StalkerState();
                    {
                        std::lock_guard<std::mutex> lock(s.mtx);
                        s.targets.clear();
                        s.collecting = true;
                    }
                    GumStalkerTransformer *transformer = gum_stalker_transformer_make_from_callback(
                        StalkerTransform, nullptr, nullptr);
                    if (transformer)
                    {
                        state->stalking = true;
                        gum_stalker_follow_me(stalker, transformer, nullptr);
                        g_object_unref(transformer);
                    }
                }
            }

            DispatchChainedMethods(hookerData, hookerData->method, state->savedThis, context, false);
        }

        virtual void on_leave(Gum::InvocationContext *context)
        {
            auto *state = context->get_listener_invocation_data<InvocationState>();
            struct LeaveGuard
            {
                std::atomic<int> &cnt;
                InvocationState *st;
                ~LeaveGuard()
                {
                    if (st && st->counted)
                    {
                        st->counted = false;
                        cnt.fetch_sub(1, std::memory_order_release);
                    }
                }
            } guard{inFlight, state};

            auto hookerData = context->get_listener_function_data<HookerData>();

            if (state->stalking)
            {
                state->stalking = false;
                static GumStalker *stalker = gum_stalker_new();
                if (stalker && gum_stalker_is_following_me(stalker))
                    gum_stalker_unfollow_me(stalker);
                auto &s = StalkerState();
                std::vector<uintptr_t> captured;
                {
                    std::lock_guard<std::mutex> lock(s.mtx);
                    s.collecting = false;
                    captured.swap(s.targets);
                }
                if (hookerData && !captured.empty())
                {
                    std::vector<std::string> resolved;
                    resolved.reserve(captured.size());
                    for (uintptr_t pc : captured)
                        resolved.push_back(ResolveAddressLabel(pc));
                    std::lock_guard<std::mutex> lock(hookerMtx);
                    hookerData->stalkedCalls = std::move(resolved);
                }
            }

            DispatchChainedMethods(hookerData, hookerData->method, state->savedThis, context, true);

            if (!state->active || !hookerData || !hookerData->method || hookDepth >= 64)
                return;

            auto list = SnapshotHooks(hookerData->method->methodPointer);
            if (list.empty()) return;

            ++hookDepth;
            HookContext hctx{};
            hctx.method = hookerData->method;
            FillFromCpu(hctx, context, true);
            for (auto &entry : list)
            {
                if (entry.after)
                    entry.after(hctx);
            }
            if (hctx.retModified)
            {
                context->replace_return_value_ptr(reinterpret_cast<void *>(hctx.returnX[0]));
#if defined(__aarch64__)
                if (auto *cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context()))
                {
                    cpu->x[0] = hctx.returnX[0];
                    cpu->x[1] = hctx.returnX[1];
                    std::memcpy(cpu->q, hctx.returnQ, sizeof(hctx.returnQ));
                }
#else
                if (auto *cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context()))
                {
                    cpu->r[0] = static_cast<uint32_t>(hctx.returnX[0]);
                    cpu->r[1] = static_cast<uint32_t>(hctx.returnX[1]);
                }
#endif
            }
            --hookDepth;
        }
    };

    Gum::RefPtr<Gum::Interceptor> interceptor;
    TraceListener *traceListener = nullptr;
    std::unordered_map<void *, std::unique_ptr<TraceListener>> traceListeners;
    std::unordered_map<void *, std::unique_ptr<RawListener>> rawListeners;
    std::mutex retiredListenersMtx;
    std::vector<std::unique_ptr<RawListener>> retiredRawListeners;
    std::vector<std::unique_ptr<TraceListener>> retiredTraceListeners;

    void SweepRetiredListenersLocked(std::chrono::steady_clock::time_point now)
    {
        retiredRawListeners.erase(
            std::remove_if(retiredRawListeners.begin(), retiredRawListeners.end(),
                           [now](const std::unique_ptr<RawListener> &l) {
                               return !l || (l->inFlight.load(std::memory_order_acquire) <= 0 &&
                                             (now - l->detachedAt) > std::chrono::seconds(5));
                           }),
            retiredRawListeners.end());
        retiredTraceListeners.erase(
            std::remove_if(retiredTraceListeners.begin(), retiredTraceListeners.end(),
                           [now](const std::unique_ptr<TraceListener> &l) {
                               return !l || (l->inFlight.load(std::memory_order_acquire) <= 0 &&
                                             (now - l->detachedAt) > std::chrono::seconds(5));
                           }),
            retiredTraceListeners.end());
    }

    void RetireRawListener(std::unique_ptr<RawListener> l)
    {
        if (!l) return;
        auto now = std::chrono::steady_clock::now();
        l->detachedAt = now;
        std::lock_guard<std::mutex> lock(retiredListenersMtx);
        SweepRetiredListenersLocked(now);
        retiredRawListeners.push_back(std::move(l));
    }

    void RetireTraceListener(std::unique_ptr<TraceListener> l)
    {
        if (!l) return;
        auto now = std::chrono::steady_clock::now();
        l->detachedAt = now;
        std::lock_guard<std::mutex> lock(retiredListenersMtx);
        SweepRetiredListenersLocked(now);
        retiredTraceListeners.push_back(std::move(l));
    }

    void Init()
    {
        if (!interceptor)
            interceptor = Gum::Interceptor_obtain();
        if (!traceListener)
            traceListener = new TraceListener();
    }

    bool Trace(MethodInfo *method, HookerData *data)
    {
        if (!method || !method->methodPointer || !interceptor) return false;
        auto it = traceListeners.find(data->method->methodPointer);
        if (it != traceListeners.end())
        {
            LOGE("Already hooked %s", data->method->getName());
            return false;
        }
        traceListeners[method->methodPointer] = std::make_unique<TraceListener>();
        bool result = interceptor->attach(method->methodPointer, traceListeners[method->methodPointer].get(), data);
        if (!result)
        {
            traceListeners.erase(method->methodPointer);
        }
        return result;
    }

    bool Untrace(MethodInfo *method)
    {
        if (!method || !method->methodPointer || !interceptor) return false;
        auto it = traceListeners.find(method->methodPointer);
        if (it == traceListeners.end())
            return false;

        std::unique_ptr<TraceListener> retired = std::move(it->second);
        traceListeners.erase(it);
        if (retired)
        {
            interceptor->detach(retired.get());
            RetireTraceListener(std::move(retired));
        }
        return true;
    }

    bool isTraced(MethodInfo *method)
    {
        return method && traceListeners.find(method->methodPointer) != traceListeners.end();
    }

    uint64_t InstallHook(MethodInfo *method, HookCallback before, HookCallback after, bool silent)
    {
        if (!method || !method->methodPointer) return 0;
        if (!isTraced(method))
        {
            HookerData *dataPtr = nullptr;
            {
                std::lock_guard<std::mutex> lock(hookerMtx);
                auto &hd = hookerMap[method->methodPointer];
                hd.method = method;
                hd.silent = silent;
                hd.scriptOwned = true;
                hd.hitCount = 0;
                dataPtr = &hd;
            }
            if (!Trace(method, dataPtr))
            {
                std::lock_guard<std::mutex> lock(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return 0;
            }
        }
        std::lock_guard<std::mutex> lock(callbacksMtx);
        uint64_t id = nextHookId++;
        scriptHooks[id] = HookEntry{id, method->methodPointer, method, std::move(before), std::move(after)};
        return id;
    }

    uint64_t InstallRawHook(uintptr_t address, HookCallback before, HookCallback after)
    {
        if (address < 0x10000)
            return 0;
        if (!interceptor)
            Init();
        if (!interceptor)
            return 0;
        void *target = reinterpret_cast<void *>(address);
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            if (rawListeners.find(target) == rawListeners.end())
            {
                auto listener = std::make_unique<RawListener>();
                RawListener *rawPtr = listener.get();
                if (!interceptor->attach(target, rawPtr, target))
                    return 0;
                rawListeners[target] = std::move(listener);
            }
        }
        std::lock_guard<std::mutex> lock(callbacksMtx);
        uint64_t id = nextHookId++;
        scriptHooks[id] = HookEntry{id, target, nullptr, std::move(before), std::move(after)};
        return id;
    }

    bool RemoveHook(uint64_t id)
    {
        void *addr = nullptr;
        MethodInfo *method = nullptr;
        bool remaining = false;
        {
            std::lock_guard<std::mutex> lock(callbacksMtx);
            auto it = scriptHooks.find(id);
            if (it == scriptHooks.end()) return false;
            addr = it->second.address;
            method = it->second.method;
            scriptHooks.erase(it);
            for (const auto &kv : scriptHooks)
            {
                if (kv.second.address == addr) { remaining = true; break; }
            }
        }
        if (!remaining)
        {
            if (method)
            {
                bool shouldUntrace = false;
                {
                    std::lock_guard<std::mutex> lock(hookerMtx);
                    auto hit = hookerMap.find(addr);
                    if (hit != hookerMap.end() && hit->second.scriptOwned)
                        shouldUntrace = true;
                }
                if (shouldUntrace)
                {
                    Untrace(method);
                    std::lock_guard<std::mutex> lock(hookerMtx);
                    auto hit = hookerMap.find(addr);
                    if (hit != hookerMap.end())
                    {
                        hit->second.scriptOwned = false;
                        hit->second.silent = true;
                        hit->second.chainedMethods.clear();
                    }
                }
            }
            else if (addr)
            {
                std::unique_ptr<RawListener> toDetach;
                {
                    std::lock_guard<std::mutex> lock(hookerMtx);
                    auto rit = rawListeners.find(addr);
                    if (rit != rawListeners.end())
                    {
                        toDetach = std::move(rit->second);
                        rawListeners.erase(rit);
                    }
                }
                if (toDetach)
                {
                    if (interceptor)
                        interceptor->detach(toDetach.get());
                    RetireRawListener(std::move(toDetach));
                }
            }
        }
        return true;
    }

    void ClearMethodHooks(MethodInfo *method)
    {
        if (!method) return;
        std::vector<uint64_t> ids;
        {
            std::lock_guard<std::mutex> lock(callbacksMtx);
            for (const auto &kv : scriptHooks)
                if (kv.second.address == method->methodPointer)
                    ids.push_back(kv.first);
        }
        for (uint64_t id : ids) RemoveHook(id);
    }

    void ClearAllScriptHooks()
    {
        std::vector<uint64_t> ids;
        {
            std::lock_guard<std::mutex> lock(callbacksMtx);
            for (const auto &kv : scriptHooks)
                ids.push_back(kv.first);
        }
        for (uint64_t id : ids) RemoveHook(id);
        std::vector<std::unique_ptr<RawListener>> stray;
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            for (auto &kv : rawListeners)
                stray.push_back(std::move(kv.second));
            rawListeners.clear();
        }
        if (interceptor)
        {
            for (auto &l : stray)
                if (l) interceptor->detach(l.get());
        }
        for (auto &l : stray)
            if (l) RetireRawListener(std::move(l));
    }

    size_t MethodHookCount(MethodInfo *method)
    {
        if (!method) return 0;
        std::lock_guard<std::mutex> lock(callbacksMtx);
        size_t n = 0;
        for (const auto &kv : scriptHooks)
            if (kv.second.address == method->methodPointer) ++n;
        return n;
    }
} // namespace Frida
