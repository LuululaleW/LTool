#include "Frida.h"
// AUDIT (30 Nov 2026): the old include hardcoded the arm64-v8a directory,
// so an armeabi-v7a build picked up the WRONG arch's frida-gum.h (or failed
// to build at all). CMake already adds Frida/${CMAKE_ANDROID_ARCH_ABI} to
// the include path — use the bare header like Disassembler.cpp does.
#include "frida-gum.h"
#include "Frida/gumpp/gumpp.hpp"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-class.h"
#include "Tool/Tool.h"

// extern std::unordered_map<void *, HookerData> hookerMap;
extern int maxLine;
extern std::vector<MethodInfo *> g_Methods;

MethodInfo *binarySearchClosest(const uintptr_t addr)
{
    // AUDIT: g_Methods empty -> right = -1 -> g_Methods[-1] (UB, crash).
    // The old comparison also truncated the pointer difference to int,
    // which is wrong on 64-bit. Return nullptr when nothing is at/below
    // the address; callers already handle a null result.
    if (g_Methods.empty())
        return nullptr;
    int left = 0;
    int right = (int)g_Methods.size() - 1;

    while (left <= right)
    {
        int pivot = (left + right) / 2;
        MethodInfo *candidate = g_Methods[pivot];
        if (!candidate || !candidate->methodPointer)
            return nullptr;
        intptr_t comparison = (intptr_t)(uintptr_t)candidate->methodPointer - (intptr_t)addr;

        if (comparison == 0)
        {
            return candidate;
        }
        else if (comparison > 0)
        {
            right = pivot - 1;
        }
        else
        {
            left = pivot + 1;
        }
    }
    if (right < 0 || right >= (int)g_Methods.size())
        return nullptr;
    return g_Methods[right];
}
namespace Frida
{
    class TraceListener : public Gum::InvocationListener
    {
      private:
        Gum::RefPtr<Gum::Backtracer> backtracer;

      public:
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
            // AUDIT: hookerData can be null (detached listener / stale
            // context) and backtracer can be null when
            // Backtracer_make_accurate() failed in the constructor. Both
            // were dereferenced unchecked on every traced call.
            if (!hookerData || !backtracer)
                return;
            // hookerData->backtraced.clear();
            // hookerData->backtracing = false;
            
            {
                Gum::ReturnAddressArray return_addresses;
                backtracer->generate(context->get_cpu_context(), return_addresses);
                LOGD("========================================");
                std::vector<std::string> result;
                for (int i = 0; i < return_addresses.len; i++)
                {
                    auto addr = return_addresses.items[i];
                    // auto result =
                    //     std::min_element(g_Methods.begin(), g_Methods.end(),
                    //                      [&addr](const auto &a, const auto &b)
                    //                      {
                    //                          // Calculate absolute differences
                    //                          auto diffA = std::abs(static_cast<int>((uintptr_t)a->methodPointer -
                    //                                                                 reinterpret_cast<uintptr_t>(addr)));
                    //                          auto diffB = std::abs(static_cast<int>((uintptr_t)b->methodPointer -
                    //                                                                 reinterpret_cast<uintptr_t>(addr)));

                    //                          // Ensure addr is greater than the address
                    //                          if (addr <= a->methodPointer)
                    //                          {
                    //                              return diffA < diffB;
                    //                          }
                    //                          else
                    //                          {
                    //                              return diffB < diffA;
                    //                          }
                    //                      });
                    auto closestMethod = binarySearchClosest((uintptr_t)addr);
                    if (closestMethod)
                    {
                        intptr_t offset = (intptr_t)addr - (intptr_t)closestMethod->methodPointer;
                        if (offset < 0)
                        {
                            offset = -offset;
                        }
                        if (offset <= 0x1000)
                        {
                            auto closestClass = closestMethod->getClass();
                            std::string className =
                                closestClass ? closestClass->getFullName() : "(null-class)";
                            const char *methodName = closestMethod->getName();
                            char buffer[265];
                            std::snprintf(buffer, sizeof(buffer), "%s::%s+0x%" PRIxPTR, className.c_str(),
                                          methodName ? methodName : "(null)", offset);
                            // LOGD("%s::%s+0x%lx => %p", closestPtr->second->getClass()->getFullName().c_str(),
                            //      closestPtr->second->getName(), gap, (void *)closestPtr->first);

                            result.push_back(buffer);
                        }
                        else
                        {
                            LOGE("Offset too big: %" PRIxPTR, offset);
                            const char *sym = gum_symbol_name_from_address(addr);
                            LOGD("%s => %p", sym ? sym : "(null)", addr);
                        }
                    }
                    else
                    {
                        LOGE("Not found: %p", (void *)addr);
                        const char *sym = gum_symbol_name_from_address(addr);
                        LOGD("%s => %p", sym ? sym : "(null)", addr);
                    }

                    // LOGD("%s => %p", gum_symbol_name_from_address(addr), addr);
                }
                if (!result.empty())
                    hookerData->backtraced.push_back(result);
            }
        }

        virtual void on_enter(Gum::InvocationContext *context)
        {
            auto hookerData = context->get_listener_function_data<HookerData>();
            // AUDIT: runs on the game's thread for every traced call.
            // hookerData / hookerData->method were dereferenced unchecked;
            // a stale listener entry crashed the game mid-call.
            if (!hookerData || !hookerData->method)
                return;
            if (hookerData->backtracing)
            {
                Backtracer(context);
            }

            hookerData->hitCount++;
            hookerData->time = 1.f;

            if (!Il2cpp::GetIsMethodStatic(hookerData->method))
            {
                auto thiz = context->get_nth_argument<Il2CppObject *>(0);
                // int idx = 0;
                if (thiz)
                {
                    auto methodClass = hookerData->method->getClass();
                    if (methodClass)
                        HookerData::collectSet[methodClass].emplace(thiz);
                    // idx++;
                }
                // auto paramsInfo = hookerData->method->getParamsInfo();
                // for (int i = 0; i < paramsInfo.size(); i++)
                // {
                //     auto [name, type] = paramsInfo[i];
                //     auto param = context->get_nth_argument_ptr(idx);
                //     LOGD("%s %s => %p", type->getName(), name, param);
                //     if (strcmp(type->getName(), "System.String") == 0)
                //     {
                //         if (param)
                //         {
                //             auto obj = (Il2CppString *)param;
                //             auto str = obj->to_string();
                //             LOGD("%s %s => %s", type->getName(), name, str.c_str());
                //         }
                //         else
                //         {
                //             LOGE("%s %s => null", type->getName(), name);
                //         }
                //     }
                //     else
                //     {
                //         auto ToString = type->getClass()->getMethod("ToString", 0);
                //         if (ToString)
                //         {
                //             if (type->isValueType() || type->isEnum())
                //             {
                //                 // if (type->isEnum())
                //                 // {
                //                 auto boxed = Il2cpp::GetBoxedValue(type->getClass(), &param);
                //                 auto obj = ToString->invoke_static<Il2CppString *>(boxed);
                //                 auto str = obj->to_string();
                //                 LOGD("%s %s => %s", type->getName(), name, str.c_str());
                //                 // }
                //                 // else
                //                 // {
                //                 //     auto obj = ToString->invoke_static<Il2CppString *>(&param);
                //                 //     auto str = obj->to_string();
                //                 //     LOGD("%s %s => %s", type->getName(), name, str.c_str());
                //                 // }
                //             }
                //             else
                //             {
                //                 auto obj = ToString->invoke_static<Il2CppString *>(param);
                //                 auto str = obj->to_string();
                //                 LOGD("%s %s => %s", type->getName(), name, str.c_str());
                //             }
                //         }
                //         else
                //         {
                //             LOGE("%s %s => %p", type->getName(), name, param);
                //         }
                //     }
                //     idx++;
                // }
            }

            auto name = hookerData->method->getName();
            auto methodClass = hookerData->method->getClass();
            const char *className = (methodClass && methodClass->getName()) ? methodClass->getName() : "(null-class)";
            char buffer[256]{0};
            std::snprintf(buffer, sizeof(buffer), "%p | %s::%s", (void *)hookerData->method->getAbsAddress(), className,
                          name ? name : "(null)");
            if (!HookerData::visited.empty())
            {
                for (auto it = HookerData::visited.rbegin(); it != HookerData::visited.rend(); ++it)
                {
                    if (it->name == buffer)
                    {
                        it->goneTime = 10.f;
                        it->time = 2.f;
                        it->hitCount++;
                        // std::rotate(HookerData::visited.rbegin(), it + 1, HookerData::visited.rend());
                        return;
                    }
                }
                // LOGD("%s", hookerData->method->getName());
            }
            HookerData::visited.push_back({buffer, 2.f, 10.f, 0});
        }

        virtual void on_leave(Gum::InvocationContext *context)
        {
        }
    };

    Gum::RefPtr<Gum::Interceptor> interceptor;
    TraceListener *traceListener;
    std::unordered_map<void *, std::unique_ptr<TraceListener>> traceListeners;
    void Init()
    {
        interceptor = Gum::Interceptor_obtain();
        if (!interceptor)
            LOGE("Frida::Init: Interceptor_obtain returned null, tracing disabled");
        traceListener = new TraceListener();
    }

    bool Trace(MethodInfo *method, HookerData *data)
    {
        // AUDIT: interceptor is null when Init() failed or was never called;
        // method/data/methodPointer were dereferenced unchecked. A failed
        // attach used to leave a half-registered listener behind.
        if (!method || !method->methodPointer || !data || !data->method)
        {
            LOGE("Frida::Trace: null method or data");
            return false;
        }
        if (!interceptor)
        {
            LOGE("Frida::Trace: interceptor not initialised");
            return false;
        }
        // AUDIT: the old code looked up traceListeners by
        // data->method->methodPointer but inserted by method->methodPointer —
        // inconsistent keys when the two differ. One key: methodPointer.
        auto it = traceListeners.find(method->methodPointer);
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
        if (!method || !method->methodPointer || !interceptor)
            return false;
        auto it = traceListeners.find(method->methodPointer);
        if (it == traceListeners.end())
            return false;

        interceptor->detach(it->second.get());
        traceListeners.erase(it);
        return true;
    }

    bool isTraced(MethodInfo *method)
    {
        if (!method || !method->methodPointer)
            return false;
        return traceListeners.find(method->methodPointer) != traceListeners.end();
    }
} // namespace Frida
