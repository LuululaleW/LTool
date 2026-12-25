#include "Frida/gumpp/gumpp.hpp"
#include "Native.h"
#include "Tool/ReferenceFeatures.h"
#include "frida-gum.h"
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject *(*il2cpp_gchandle_get_target)(Il2CppGCHandle);

extern bool (*il2cpp_class_is_assignable_from)(Il2CppClass *, Il2CppClass *);

namespace Core
{
bool CanAdaptCoroutineRedirect(MethodInfo *method)
{
    if (!method || !il2cpp_class_is_assignable_from || Il2cpp::GetIsMethodGeneric(method) ||
        Il2cpp::GetIsMethodInflated(method)) return false;
    auto *type = Il2cpp::GetMethodReturnType(method);
    if (!type || type->byref) return false;
    auto *klass = Il2cpp::GetClassFromType(type);
    return klass && Native::Name(klass) == "System.Collections.IEnumerator";
}
namespace
{
struct Event
{
    uint64_t sequence = 0;
    unsigned thread = 0;
    std::array<uint64_t, 8> arguments{}, floatingArguments{};
    uint64_t result = 0;
};
struct Listener final : Gum::InvocationListener
{
    uint64_t id = 0;
    MethodInfo *method = nullptr;
    std::atomic<bool> enabled{true};
    bool overrideResult = false, floating = false, manualOverride = false;
    bool hfaFloats = false;
    int hfaCount = 0;
    std::array<float, 4> hfaValues{};
    Il2CppGCHandle gcStringHandle = 0;
    uint64_t bits = 0;
    std::string mode = "trace";
    std::atomic<uint64_t> hits{0};
    std::mutex mutex;
    std::array<Event, 64> events{};
    size_t used = 0, next = 0;
    ~Listener() override
    {
        if (gcStringHandle && il2cpp_gchandle_free)
            il2cpp_gchandle_free(gcStringHandle);
    }
    void on_enter(Gum::InvocationContext *context) override
    {
        if (!enabled)
            return;
        hits.fetch_add(1, std::memory_order_relaxed);
        auto data = context->get_listener_invocation_data<Event>();
        *data = Event{};
        data->thread = context->get_thread_id();
#if defined(__aarch64__)
        auto cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context());
        for (size_t i = 0; i < 8; ++i)
        {
            data->arguments[i] = cpu->x[i];
            std::memcpy(&data->floatingArguments[i], cpu->q + i * 16, 8);
        }
#else
        auto cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context());
        for (size_t i = 0; i < 4; ++i)
            data->arguments[i] = cpu->r[i];
#endif
    }
    void on_leave(Gum::InvocationContext *context) override
    {
        if (!enabled)
            return;
#if defined(__aarch64__)
        auto cpu = reinterpret_cast<GumArm64CpuContext *>(context->get_cpu_context());
        if (overrideResult && (manualOverride || Shared().mutationsAllowed))
        {
            if (hfaFloats)
            {
                for (int i = 0; i < hfaCount && i < 4; ++i)
                    std::memcpy(cpu->q + i * 16, &hfaValues[i], sizeof(float));
            }
            else if (gcStringHandle && il2cpp_gchandle_get_target)
            {
                Il2CppObject *strObj = il2cpp_gchandle_get_target(gcStringHandle);
                if (strObj)
                    context->replace_return_value_ptr(strObj);
            }
            else if (floating)
            {
                std::memcpy(cpu->q, &bits, sizeof(bits));
            }
            else
            {
                context->replace_return_value_ptr(reinterpret_cast<void *>(bits));
            }
        }
        Event event = *context->get_listener_invocation_data<Event>();
        event.result = cpu->x[0];
        if (floating)
            std::memcpy(&event.result, cpu->q, sizeof(event.result));
#else
        auto cpu = reinterpret_cast<GumArmCpuContext *>(context->get_cpu_context());
        if (overrideResult && (manualOverride || Shared().mutationsAllowed))
        {
            if (gcStringHandle && il2cpp_gchandle_get_target)
            {
                Il2CppObject *strObj = il2cpp_gchandle_get_target(gcStringHandle);
                if (strObj)
                    context->replace_return_value_ptr(strObj);
            }
            else
            {
                context->replace_return_value_ptr(reinterpret_cast<void *>(static_cast<uintptr_t>(bits)));
            }
        }
        Event event = *context->get_listener_invocation_data<Event>();
        event.result = cpu ? cpu->r[0] : 0;
#endif
        event.sequence = hits.load();
        std::lock_guard<std::mutex> lock(mutex);
        events[next] = event;
        next = (next + 1) % events.size();
        used = std::min(used + 1, events.size());
    }
};
struct CoroutineTarget
{
    std::shared_ptr<Il2CppObject> instance;
    std::function<Il2CppObject *(void *)> call;
    bool stat = false;
    bool valueReceiver = false;
};

struct CoroutineRedirect
{
    std::shared_ptr<CoroutineTarget> active;
    std::shared_ptr<Il2CppObject> empty;
    Il2CppClass *returnClass = nullptr;
};

Il2CppObject *InvokeCoroutineRedirect(void *sourceThis)
{
    auto *ctx = gum_interceptor_get_current_invocation();
    auto *redirect = ctx ? static_cast<CoroutineRedirect *>(
        gum_invocation_context_get_replacement_function_data(ctx)) : nullptr;
    if (!redirect) return nullptr;
    static thread_local bool invoking = false;
    if (invoking) return redirect->empty.get();

    auto target = std::atomic_load(&redirect->active);
    if (!target || !Il2cpp::RuntimeThreadApi::Current()) return redirect->empty.get();
    struct InvocationGuard {
        bool &flag;
        explicit InvocationGuard(bool &v) : flag(v) { flag = true; }
        ~InvocationGuard() { flag = false; }
    } guard(invoking);
    try {
        void *receiver = nullptr;
        if (!target->stat) {
            if (target->instance) {
                if (!ReferenceUI::IsUnityObjectAlive(target->instance.get())) return redirect->empty.get();
                receiver = target->valueReceiver ? Il2cpp::GetUnboxedValue(target->instance.get()) : target->instance.get();
            } else {
                receiver = sourceThis;
            }
            if (!receiver) return redirect->empty.get();
        }
        auto *result = target->call(receiver);
        auto *resultClass = result ? Il2cpp::GetObjectClass(result) : nullptr;
        if (resultClass && il2cpp_class_is_assignable_from(redirect->returnClass, resultClass))
            return result;
    } catch (...) {
        // Managed exceptions or an unavailable receiver complete the coroutine.
    }
    return redirect->empty.get();
}

std::shared_ptr<Il2CppObject> EmptyCoroutineIterator(Il2CppClass *expected)
{
    auto *corlib = Il2cpp::GetCorlib();
    auto *arrayClass = corlib ? Il2cpp::GetClass(corlib, "System.Array") : nullptr;
    auto *objectClass = corlib ? Il2cpp::GetClass(corlib, "System.Object") : nullptr;
    auto *getEnumerator = arrayClass ? Il2cpp::GetClassMethod(arrayClass, "GetEnumerator", 0) : nullptr;
    if (!objectClass || !getEnumerator || !getEnumerator->methodPointer)
        throw std::runtime_error("This Unity build cannot create an empty IEnumerator.");
    auto *array = Il2cpp::ArrayNew(objectClass, 0);
    if (!array) throw std::runtime_error("Unity could not allocate an empty array.");
    auto owner = Il2cpp::GC::RetainObject(array);
    Il2CppException *exception = nullptr;
    auto *iterator = Il2cpp::RuntimeInvoke(getEnumerator, array, nullptr, &exception);
    if (exception || !iterator || !il2cpp_class_is_assignable_from(expected, Il2cpp::GetObjectClass(iterator)))
        throw std::runtime_error("Unity could not create an empty IEnumerator.");
    return Il2cpp::GC::RetainObject(iterator);
}

struct ReplacedMethod
{
    uint64_t id = 0;
    MethodInfo *method = nullptr;
    MethodInfo *targetMethod = nullptr;
    std::string mode;
    void *trampoline = nullptr;
    CoroutineRedirect *coroutine = nullptr;
};
void NopStub() {}
Gum::RefPtr<Gum::Interceptor> interceptor;
std::map<uint64_t, std::unique_ptr<Listener>> listeners;
std::map<void *, ReplacedMethod> replacedMethods;
// Frida may still hold a context after revert. Keep the small slot alive and
// release the target/arguments when the last in-flight dispatch drops them.
std::vector<std::unique_ptr<CoroutineRedirect>> coroutineSlots;

void DeactivateCoroutine(CoroutineRedirect *slot)
{
    if (slot) std::atomic_store(&slot->active, std::shared_ptr<CoroutineTarget>{});
}
std::vector<std::unique_ptr<Listener>> retired;
uint64_t nextId = (static_cast<uint64_t>(Clock::now().time_since_epoch().count()) & 0xffffffffULL) << 20 | 1;
uint64_t ResultBits(Il2CppType *type, const Json &value, Listener &listener)
{
    listener.floating = false;
    listener.hfaFloats = false;
    listener.gcStringHandle = 0;
    const char *typeName = Il2cpp::GetTypeName(type);
    std::string tname = typeName ? typeName : "";
    if (type->type == IL2CPP_TYPE_STRING || tname == "System.String")
    {
        if (!value.is_string())
            throw std::runtime_error("Expected string return_value.");
        if (!il2cpp_gchandle_new)
            throw std::runtime_error("GC handle APIs unavailable.");
        auto *str = Il2cpp::NewString(value.get<std::string>().c_str());
        if (!str)
            throw std::runtime_error("Failed to allocate managed string.");
        listener.gcStringHandle = il2cpp_gchandle_new(reinterpret_cast<Il2CppObject *>(str), false);
        return 0;
    }
    if (tname == "UnityEngine.Vector2" || tname == "UnityEngine.Vector3" ||
        tname == "UnityEngine.Vector4" || tname == "UnityEngine.Quaternion")
    {
        int n = tname == "UnityEngine.Vector2" ? 2 : tname == "UnityEngine.Vector3" ? 3 : 4;
        std::array<float, 4> vals{};
        if (value.is_array())
        {
            for (int i = 0; i < n && i < static_cast<int>(value.size()); ++i)
                vals[i] = value[i].get<float>();
        }
        else if (value.is_object())
        {
            vals[0] = value.value("x", 0.0f);
            vals[1] = value.value("y", 0.0f);
            vals[2] = value.value("z", 0.0f);
            vals[3] = value.value("w", 0.0f);
        }
        else
            throw std::runtime_error("Vector/Quaternion return_value must be {x,y,z,w} or array.");
        listener.hfaFloats = true;
        listener.hfaCount = n;
        listener.hfaValues = vals;
        return 0;
    }
    switch (type->type)
    {
    case IL2CPP_TYPE_BOOLEAN:
        if (!value.is_boolean())
            throw std::runtime_error("Expected bool return.");
        return value.get<bool>();
    case IL2CPP_TYPE_R4:
    {
        float v = value.get<float>();
        if (!std::isfinite(v))
            throw std::runtime_error("Invalid float.");
        uint32_t b;
        std::memcpy(&b, &v, 4);
        listener.floating = true;
        return b;
    }
    case IL2CPP_TYPE_R8:
    {
        double v = value.get<double>();
        if (!std::isfinite(v))
            throw std::runtime_error("Invalid double.");
        uint64_t b;
        std::memcpy(&b, &v, 8);
        listener.floating = true;
        return b;
    }
    case IL2CPP_TYPE_I1:
    case IL2CPP_TYPE_U1:
    case IL2CPP_TYPE_I2:
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR:
    case IL2CPP_TYPE_I4:
    case IL2CPP_TYPE_U4:
    case IL2CPP_TYPE_I8:
    case IL2CPP_TYPE_U8:
    case IL2CPP_TYPE_I:
    case IL2CPP_TYPE_U:
        if (value.is_string())
            return static_cast<uint64_t>(std::stoll(value.get<std::string>()));
        if (!value.is_number_integer() && !value.is_number_unsigned())
            throw std::runtime_error("Return value must be integer.");
        return value.is_number_unsigned() ? value.get<uint64_t>()
                                          : static_cast<uint64_t>(value.get<int64_t>());
    default:
        throw std::runtime_error("Unsupported return_value type: " + tname);
    }
}
} // namespace
Json TraceTool(const std::string &name, const Json &args, bool manualOverride)
{
    if (name == "patch_status")
    {
        Json list = Json::array();
        for (const auto &kv : replacedMethods)
            list.push_back({{"patch_id", kv.second.id},
                            {"class", Native::Name(Il2cpp::GetMethodClass(kv.second.method))},
                            {"method", Il2cpp::GetMethodName(kv.second.method)},
                            {"signature", Il2cpp::GetMethodSignature(kv.second.method)},
                            {"address", Native::Hex(reinterpret_cast<uintptr_t>(kv.first))},
                            {"mode", kv.second.mode}});
        for (const auto &kv : listeners)
            if (kv.second->overrideResult)
                list.push_back({{"trace_id", kv.first},
                                {"class", Native::Name(Il2cpp::GetMethodClass(kv.second->method))},
                                {"method", Il2cpp::GetMethodName(kv.second->method)},
                                {"signature", Il2cpp::GetMethodSignature(kv.second->method)},
                                {"address", Native::Hex(reinterpret_cast<uintptr_t>(kv.second->method->methodPointer))},
                                {"mode", "return"},
                                {"hits", kv.second->hits.load()}});
        return {{"activePatches", list.size()}, {"maxPatches", 16}, {"patches", list}};
    }
    if (name == "restore_all")
    {
        size_t count = 0;
        for (auto it = listeners.begin(); it != listeners.end();)
        {
            it->second->enabled = false;
            if (interceptor)
                interceptor->detach(it->second.get());
            retired.push_back(std::move(it->second));
            it = listeners.erase(it);
            ++count;
        }
        for (auto &kv : replacedMethods)
        {
            if (interceptor)
                interceptor->revert(kv.first);
            DeactivateCoroutine(kv.second.coroutine);
            if (kv.second.trampoline)
                gum_free_pages(kv.second.trampoline);
            ++count;
        }
        replacedMethods.clear();
        return {{"restoredCount", count}, {"activePatches", 0}, {"maxPatches", 16}};
    }
    if (name == "restore_method_patch")
    {
        auto method = Native::Method(args, args.value("argument_count", -1));
        size_t removed = 0;
        if (auto rit = replacedMethods.find(method->methodPointer); rit != replacedMethods.end())
        {
            if (interceptor)
                interceptor->revert(method->methodPointer);
            DeactivateCoroutine(rit->second.coroutine);
            if (rit->second.trampoline)
                gum_free_pages(rit->second.trampoline);
            replacedMethods.erase(rit);
            ++removed;
        }
        for (auto it = listeners.begin(); it != listeners.end();)
        {
            if (it->second->method->methodPointer == method->methodPointer)
            {
                it->second->enabled = false;
                if (interceptor)
                    interceptor->detach(it->second.get());
                retired.push_back(std::move(it->second));
                it = listeners.erase(it);
                ++removed;
            }
            else
                ++it;
        }
        if (!removed)
            throw std::runtime_error("No active patch or hook on this method.");
        return {{"restored", true}, {"removed", removed}, {"method", Il2cpp::GetMethodSignature(method)}};
    }
    if (name == "untrace_method")
    {
        auto id = args.at("trace_id").get<uint64_t>();
        auto it = listeners.find(id);
        if (it == listeners.end())
            throw std::runtime_error("Unknown AI trace ID.");
        it->second->enabled = false;
        interceptor->detach(it->second.get());
        retired.push_back(std::move(it->second));
        listeners.erase(it);
        return {{"removed", id}};
    }
    if (name == "trace_status")
    {
        Json out = Json::array();
        for (auto &entry : listeners)
        {
            auto &listener = *entry.second;
            if (args.contains("trace_id") && args["trace_id"].get<uint64_t>() != entry.first)
                continue;
            Json samples = Json::array();
            {
                std::lock_guard<std::mutex> lock(listener.mutex);
                for (size_t i = 0;
                     i <
                     std::min(listener.used,
                              static_cast<size_t>(std::max(
                                  1, std::min(64, args.value("limit", args.contains("trace_id") ? 8 : 2)))));
                     ++i)
                {
                    const auto &e =
                        listener.events[(listener.next + listener.events.size() - listener.used + i) %
                                        listener.events.size()];
                    Json registers = Json::array();
                    for (auto v : e.arguments)
                        registers.push_back(Native::Hex(v));
                    Json floating = Json::array();
                    for (auto v : e.floatingArguments)
                        floating.push_back(Native::Hex(v));
                    samples.push_back({{"v0_v7_low64", floating},
                                       {"sequence", e.sequence},
                                       {"thread", e.thread},
                                       {"x0_x7", registers},
                                       {"result_bits", Native::Hex(e.result)}});
                }
            }
            out.push_back({{"trace_id", entry.first},
                           {"method", Il2cpp::GetMethodSignature(listener.method)},
                           {"hits", listener.hits.load()},
                           {"return_override", listener.overrideResult},
                           {"events", samples}});
        }
        return {{"traces", out},
                {"event_format", "raw AArch64 register snapshots; no object dereference in callbacks"}};
    }
    if (listeners.size() >= 16 || retired.size() >= 128)
        throw std::runtime_error("AI trace limit: 16 active, 128 retired listeners per process.");
    auto method = Native::Method(args, args.value("argument_count", -1));
    if (!method->methodPointer)
        throw std::runtime_error("Method has no native body.");
    if (replacedMethods.count(method->methodPointer))
        throw std::runtime_error("Method already has an active redirect/nop patch; restore it first.");
    for (auto &pair : listeners)
        if (pair.second->method->methodPointer == method->methodPointer)
            throw std::runtime_error("Method already has an AI trace; remove it first.");
    if (!interceptor)
        interceptor = Gum::Interceptor_obtain();
    if (!interceptor)
        throw std::runtime_error("Frida interceptor unavailable.");
    if (name == "patch_method")
    {
        std::string mode = args.value("mode", "return");
        if (mode == "nop")
        {
            if (std::string(Il2cpp::GetTypeName(Il2cpp::GetMethodReturnType(method))) != "System.Void")
                throw std::runtime_error("mode=nop only supports System.Void methods.");
            interceptor->replace(method->methodPointer, reinterpret_cast<void *>(+NopStub), nullptr);
            uint64_t id = nextId++;
            replacedMethods[method->methodPointer] = {id, method, nullptr, "nop"};
            return {{"patch_id", id}, {"mode", "nop"}, {"patched", true}, {"address", Native::Hex(reinterpret_cast<uintptr_t>(method->methodPointer))}};
        }
        if (mode == "redirect")
        {
            Json dstArgs = {{"class", args.at("target_class")}, {"method", args.at("target_method")}};
            if (args.contains("target_image"))
                dstArgs["image"] = args["target_image"];
            if (args.contains("target_signature"))
                dstArgs["signature"] = args["target_signature"];
            auto *target = Native::Method(dstArgs, -1);
            if (!target->methodPointer || target->methodPointer == method->methodPointer)
                throw std::runtime_error("Invalid redirect destination method.");
            if (args.value("adapt_coroutine", false))
            {
                if (!CanAdaptCoroutineRedirect(method) || Il2cpp::GetIsMethodGeneric(target) ||
                    Il2cpp::GetIsMethodInflated(target))
                    throw std::runtime_error("The selected methods cannot use a coroutine adapter.");
                if (coroutineSlots.size() >= 128)
                    throw std::runtime_error("Coroutine redirect limit reached for this game session.");

                auto state = std::make_shared<CoroutineTarget>();
                state->stat = Il2cpp::GetIsMethodStatic(target);
                if (!state->stat)
                {
                    auto *targetClass = target->getClass();
                    state->valueReceiver = Il2cpp::GetClassIsValueType(targetClass);
                    const auto address = args.value("target_instance", std::string());
                    if (!address.empty())
                    {
                        auto ptr = std::stoull(address, nullptr, 0);
                        state->instance = Il2cpp::GC::TryRetainedObject(reinterpret_cast<Il2CppObject *>(ptr));
                        if (!state->instance || !il2cpp_class_is_assignable_from(
                                targetClass, Il2cpp::GetObjectClass(state->instance.get())))
                            throw std::runtime_error("Select a live instance of B.");
                    }
                    else if (Il2cpp::GetIsMethodStatic(method) ||
                             !Il2cpp::IsClassParentOf(method->getClass(), targetClass) ||
                             Il2cpp::GetClassIsValueType(method->getClass()) != state->valueReceiver)
                        throw std::runtime_error("Select a live instance of B.");
                }
                state->call = Native::PrepareRedirectCall(target, args.value("target_arguments", Json::array()));
                auto slot = std::make_unique<CoroutineRedirect>();
                slot->active = std::move(state);
                slot->returnClass = Il2cpp::GetClassFromType(Il2cpp::GetMethodReturnType(method));
                slot->empty = EmptyCoroutineIterator(slot->returnClass);
                auto *registered = slot.get();
                coroutineSlots.push_back(std::move(slot));
                auto *gum = gum_interceptor_obtain();
                if (!gum) {
                    coroutineSlots.pop_back();
                    throw std::runtime_error("Frida interceptor unavailable.");
                }
                const auto status = gum_interceptor_replace_function(gum, method->methodPointer,
                    reinterpret_cast<void *>(+InvokeCoroutineRedirect), registered);
                g_object_unref(gum);
                if (status != GUM_REPLACE_OK) {
                    coroutineSlots.pop_back();
                    throw std::runtime_error("Frida could not install the coroutine adapter.");
                }
                uint64_t id = nextId++;
                replacedMethods[method->methodPointer] = {id, method, target, "redirect", nullptr, registered};
                return {{"patch_id", id}, {"mode", "redirect"}, {"redirected", true},
                        {"target", Il2cpp::GetMethodSignature(target)}, {"adapted_coroutine", true}};
            }
            // Default: A's entry points straight at B, so B runs on A's live registers
            // (this + arguments). When a concrete B instance is supplied, install a
            // trampoline that loads x0 with that object before jumping to B.
            void *dest = target->methodPointer;
            void *tramp = nullptr;
            const auto instanceHex = args.value("target_instance", std::string());
            if (!instanceHex.empty())
            {
                uint64_t instance = 0;
                try { instance = std::stoull(instanceHex, nullptr, 0); } catch (...) { instance = 0; }
                if (instance)
                {
                    tramp = gum_alloc_n_pages(1, GUM_PAGE_RW);
                    if (!tramp)
                        throw std::runtime_error("Could not allocate the redirect trampoline.");
                    const uint32_t code[4] = { 0x58000080u /* LDR x0, #16 */, 0x58000090u /* LDR x16, #16 */,
                                               0xd61f0200u /* BR x16 */, 0u };
                    uint64_t destination = reinterpret_cast<uint64_t>(target->methodPointer);
                    std::memcpy(tramp, code, sizeof(code));
                    std::memcpy(static_cast<char *>(tramp) + 16, &instance, 8);
                    std::memcpy(static_cast<char *>(tramp) + 24, &destination, 8);
                    __builtin___clear_cache(static_cast<char *>(tramp), static_cast<char *>(tramp) + 32);
                    gum_mprotect(tramp, 4096, GUM_PAGE_RX);
                    dest = tramp;
                }
            }
            interceptor->replace(method->methodPointer, dest, nullptr);
            uint64_t id = nextId++;
            replacedMethods[method->methodPointer] = {id, method, target, "redirect", tramp};
            Json out = {{"patch_id", id},
                        {"mode", "redirect"},
                        {"redirected", true},
                        {"target", Il2cpp::GetMethodSignature(target)}};
            if (tramp)
                out["custom_instance"] = true;
            return out;
        }
    }
    auto listener = std::make_unique<Listener>();
    listener->method = method;
    listener->id = nextId++;
    if (name == "hook_method" || name == "patch_method")
    {
        if (!args.contains("return_value"))
            throw std::runtime_error("return_value is required for return override.");
        listener->bits = ResultBits(Il2cpp::GetMethodReturnType(method), args.at("return_value"), *listener);
        listener->overrideResult = true;
        listener->manualOverride = manualOverride || name == "patch_method";
        listener->mode = "return";
    }
    if (!interceptor->attach(method->methodPointer, listener.get(), nullptr))
    {
        interceptor->detach(listener.get());
        throw std::runtime_error("Frida could not attach this method.");
    }
    auto id = listener->id;
    listeners.emplace(id, std::move(listener));
    return {{"trace_id", id},
            {"patched", name == "patch_method"},
            {"address", Native::Hex(reinterpret_cast<uintptr_t>(method->methodPointer))},
            {"behavior", (name == "hook_method" || name == "patch_method")
                             ? "Original runs; return value overridden on exit"
                             : "Observe calls"}};
}
} // namespace Core
