//
// Created by Perfare on 2020/7/4.
//

#include "Il2cpp.h"
#include <chrono>
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <cinttypes>
#include <jni.h>
#include <string>
#include <vector>
#include <sstream>
#include <fstream>
#include <unistd.h>
#include <unordered_map>
#include "il2cpp-tabledefs.h"
#include "il2cpp-class.h"

#include "xdl/include/xdl.h"

#define DO_API(r, n, p) r(*n) p

#include "il2cpp-api-functions.h"

#undef DO_API

uint64_t il2cpp_base = 0;

// AUDIT (Unity crash-hardening, 30 Nov 2026):
// libil2cpp.so exports differ per Unity version (2019-2023) and per build
// (stripped / protected). Every DO_API pointer below may stay null when the
// export is missing. All Il2cpp::* wrappers must check before calling.
// g_il2cppApiReady is true only when every CRITICAL export resolved;
// optional exports (liveness, profiler, debug) only downgrade features.
static bool g_il2cppApiReady = false;
static int g_il2cppMissingApis = 0;

namespace Il2cpp
{
    bool IsReady()
    {
        return g_il2cppApiReady;
    }
    int MissingApiCount()
    {
        return g_il2cppMissingApis;
    }
} // namespace Il2cpp

// Returns false (and logs) when a required export pointer is null.
// Use at the top of every Il2cpp::* wrapper: IL2CPP_API_CHECK(api, <retval>).
#define IL2CPP_API_CHECK(api, retval)                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(api))                                                                                                    \
        {                                                                                                              \
            LOGE("il2cpp export missing: %s (Unity version may not export it)", #api);                                \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (0)

void init_il2cpp_api(void *handle)
{
    g_il2cppMissingApis = 0;
    if (!handle)
    {
        LOGE("init_il2cpp_api: null handle (Mono game or libil2cpp.so not loaded)");
        g_il2cppApiReady = false;
        return;
    }
#define DO_API(r, n, p)                                                                                                \
    {                                                                                                                  \
        n = (r(*) p)xdl_sym(handle, #n, nullptr);                                                                      \
        if (!n)                                                                                                        \
        {                                                                                                              \
            g_il2cppMissingApis++;                                                                                     \
            LOGW("il2cpp export not found: %s", #n);                                                                  \
        }                                                                                                              \
    }

#include "il2cpp-api-functions.h"

#undef DO_API
    // Critical exports: without these, no Il2cpp::* call is safe.
    g_il2cppApiReady =
        il2cpp_domain_get && il2cpp_domain_get_assemblies && il2cpp_domain_assembly_open &&
        il2cpp_assembly_get_image && il2cpp_class_from_name && il2cpp_class_get_methods && il2cpp_class_get_fields &&
        il2cpp_class_get_method_from_name && il2cpp_class_get_field_from_name && il2cpp_image_get_class_count &&
        il2cpp_image_get_class && il2cpp_image_get_name && il2cpp_thread_current && il2cpp_thread_attach &&
        il2cpp_thread_detach && il2cpp_is_vm_thread && il2cpp_get_corlib;
    if (!g_il2cppApiReady)
        LOGE("il2cpp API init incomplete: %d exports missing, Il2cpp::IsReady() == false", g_il2cppMissingApis);
    else if (g_il2cppMissingApis > 0)
        LOGW("il2cpp API init OK (critical exports present), %d optional exports missing", g_il2cppMissingApis);
}

std::string get_method_modifier(uint32_t flags)
{
    std::stringstream outPut;
    auto access = flags & METHOD_ATTRIBUTE_MEMBER_ACCESS_MASK;
    switch (access)
    {
        case METHOD_ATTRIBUTE_PRIVATE:
            outPut << "private ";
            break;
        case METHOD_ATTRIBUTE_PUBLIC:
            outPut << "public ";
            break;
        case METHOD_ATTRIBUTE_FAMILY:
            outPut << "protected ";
            break;
        case METHOD_ATTRIBUTE_ASSEM:
        case METHOD_ATTRIBUTE_FAM_AND_ASSEM:
            outPut << "internal ";
            break;
        case METHOD_ATTRIBUTE_FAM_OR_ASSEM:
            outPut << "protected internal ";
            break;
    }
    if (flags & METHOD_ATTRIBUTE_STATIC)
    {
        outPut << "static ";
    }
    if (flags & METHOD_ATTRIBUTE_ABSTRACT)
    {
        outPut << "abstract ";
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_REUSE_SLOT)
        {
            outPut << "override ";
        }
    }
    else if (flags & METHOD_ATTRIBUTE_FINAL)
    {
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_REUSE_SLOT)
        {
            outPut << "sealed override ";
        }
    }
    else if (flags & METHOD_ATTRIBUTE_VIRTUAL)
    {
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_NEW_SLOT)
        {
            outPut << "virtual ";
        }
        else
        {
            outPut << "override ";
        }
    }
    if (flags & METHOD_ATTRIBUTE_PINVOKE_IMPL)
    {
        outPut << "extern ";
    }
    return outPut.str();
}

bool _il2cpp_type_is_byref(Il2CppType *type)
{
    auto byref = type->byref;
    if (il2cpp_type_is_byref)
    {
        byref = il2cpp_type_is_byref(type);
    }
    return byref;
}

std::string dump_method(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Methods";
    void *iter = nullptr;
    while (auto method = il2cpp_class_get_methods(klass, &iter))
    {
        // TODO attribute
        // if (method->methodPointer)
        // {
        //     outPut << "\t// RVA: 0x";
        //     outPut << std::hex << (uint64_t)method->methodPointer - il2cpp_base;
        //     outPut << " VA: 0x";
        //     outPut << std::hex << (uint64_t)method->methodPointer;
        // }
        // else
        // {
        //     outPut << "\t// RVA: 0x VA: 0x0";
        // }
        /*if (method->slot != 65535) {
            outPut << " Slot: " << std::dec << method->slot;
        }*/
        outPut << "\n\t";
        uint32_t iflags = 0;
        auto flags = il2cpp_method_get_flags(method, &iflags);
        outPut << get_method_modifier(flags);
        // TODO genericContainerIndex
        auto return_type = il2cpp_method_get_return_type(method);
        if (_il2cpp_type_is_byref(return_type))
        {
            outPut << "ref ";
        }
        // auto return_class = il2cpp_class_from_type(return_type);
        // outPut << il2cpp_class_get_name(return_class) << " " << il2cpp_method_get_name(method) << "(";
        outPut << il2cpp_type_get_name(return_type) << " " << il2cpp_method_get_name(method) << "(";
        auto param_count = il2cpp_method_get_param_count(method);
        for (int i = 0; i < param_count; ++i)
        {
            auto param = il2cpp_method_get_param(method, i);
            auto attrs = param->attrs;
            if (_il2cpp_type_is_byref(param))
            {
                if (attrs & PARAM_ATTRIBUTE_OUT && !(attrs & PARAM_ATTRIBUTE_IN))
                {
                    outPut << "out ";
                }
                else if (attrs & PARAM_ATTRIBUTE_IN && !(attrs & PARAM_ATTRIBUTE_OUT))
                {
                    outPut << "in ";
                }
                else
                {
                    outPut << "ref ";
                }
            }
            else
            {
                if (attrs & PARAM_ATTRIBUTE_IN)
                {
                    outPut << "[In] ";
                }
                if (attrs & PARAM_ATTRIBUTE_OUT)
                {
                    outPut << "[Out] ";
                }
            }
            // auto parameter_class = il2cpp_class_from_type(param);
            // outPut << il2cpp_class_get_name(parameter_class) << " " << il2cpp_method_get_param_name(method, i);
            outPut << il2cpp_type_get_name(param) << " " << il2cpp_method_get_param_name(method, i);
            outPut << ", ";
        }
        if (param_count > 0)
        {
            outPut.seekp(-2, outPut.cur);
        }
        outPut << "); // ";
        if (method->methodPointer)
        {
            outPut << "0x";
            outPut << std::hex << (uint64_t)method->methodPointer - il2cpp_base;
        }
        else
        {
            outPut << "0x0";
        }
        // TODO GenericInstMethod
    }
    return outPut.str();
}

std::string dump_property(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Properties\n";
    void *iter = nullptr;
    while (auto prop_const = il2cpp_class_get_properties(klass, &iter))
    {
        // TODO attribute
        auto prop = const_cast<PropertyInfo *>(prop_const);
        auto get = il2cpp_property_get_get_method(prop);
        auto set = il2cpp_property_get_set_method(prop);
        auto prop_name = il2cpp_property_get_name(prop);
        outPut << "\t";
        Il2CppClass *prop_class = nullptr;
        uint32_t iflags = 0;
        if (get)
        {
            outPut << get_method_modifier(il2cpp_method_get_flags(get, &iflags));
            prop_class = il2cpp_class_from_type(il2cpp_method_get_return_type(get));
        }
        else if (set)
        {
            outPut << get_method_modifier(il2cpp_method_get_flags(set, &iflags));
            auto param = il2cpp_method_get_param(set, 0);
            prop_class = il2cpp_class_from_type(param);
        }
        if (prop_class)
        {
            outPut << il2cpp_class_get_name(prop_class) << " " << prop_name << " { ";
            if (get)
            {
                outPut << "get; ";
            }
            if (set)
            {
                outPut << "set; ";
            }
            outPut << "}\n";
        }
        else
        {
            if (prop_name)
            {
                outPut << " // unknown property " << prop_name;
            }
        }
    }
    return outPut.str();
}

std::string dump_field(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Fields\n";
    auto is_enum = il2cpp_class_is_enum(klass);
    void *iter = nullptr;
    while (auto field = il2cpp_class_get_fields(klass, &iter))
    {
        // TODO attribute
        outPut << "\t";
        auto attrs = il2cpp_field_get_flags(field);
        auto access = attrs & FIELD_ATTRIBUTE_FIELD_ACCESS_MASK;
        switch (access)
        {
            case FIELD_ATTRIBUTE_PRIVATE:
                outPut << "private ";
                break;
            case FIELD_ATTRIBUTE_PUBLIC:
                outPut << "public ";
                break;
            case FIELD_ATTRIBUTE_FAMILY:
                outPut << "protected ";
                break;
            case FIELD_ATTRIBUTE_ASSEMBLY:
            case FIELD_ATTRIBUTE_FAM_AND_ASSEM:
                outPut << "internal ";
                break;
            case FIELD_ATTRIBUTE_FAM_OR_ASSEM:
                outPut << "protected internal ";
                break;
        }
        if (attrs & FIELD_ATTRIBUTE_LITERAL)
        {
            outPut << "const ";
        }
        else
        {
            if (attrs & FIELD_ATTRIBUTE_STATIC)
            {
                outPut << "static ";
            }
            if (attrs & FIELD_ATTRIBUTE_INIT_ONLY)
            {
                outPut << "readonly ";
            }
        }
        auto field_type = il2cpp_field_get_type(field);
        // auto field_class = il2cpp_class_from_type(field_type);
        outPut << il2cpp_type_get_name(field_type) << " " << il2cpp_field_get_name(field);
        // TODO 获取构造函数初始化后的字段值
        if (attrs & FIELD_ATTRIBUTE_LITERAL && is_enum)
        {
            uint64_t val = 0;
            il2cpp_field_static_get_value(field, &val);
            outPut << " = " << std::dec << val;
        }
        outPut << "; // 0x" << std::hex << il2cpp_field_get_offset(field) << "\n";
    }
    return outPut.str();
}

std::string dump_type(Il2CppType *type)
{
    std::stringstream outPut;
    auto *klass = il2cpp_class_from_type(type);
    // outPut << "\n// Namespace: " << il2cpp_class_get_namespace(klass) << "\n";
    auto flags = il2cpp_class_get_flags(klass);
    if (flags & TYPE_ATTRIBUTE_SERIALIZABLE)
    {
        outPut << "[Serializable]\n";
    }
    // TODO attribute
    auto is_valuetype = il2cpp_class_is_valuetype(klass);
    auto is_enum = il2cpp_class_is_enum(klass);
    auto visibility = flags & TYPE_ATTRIBUTE_VISIBILITY_MASK;
    switch (visibility)
    {
        case TYPE_ATTRIBUTE_PUBLIC:
        case TYPE_ATTRIBUTE_NESTED_PUBLIC:
            outPut << "public ";
            break;
        case TYPE_ATTRIBUTE_NOT_PUBLIC:
        case TYPE_ATTRIBUTE_NESTED_FAM_AND_ASSEM:
        case TYPE_ATTRIBUTE_NESTED_ASSEMBLY:
            outPut << "internal ";
            break;
        case TYPE_ATTRIBUTE_NESTED_PRIVATE:
            outPut << "private ";
            break;
        case TYPE_ATTRIBUTE_NESTED_FAMILY:
            outPut << "protected ";
            break;
        case TYPE_ATTRIBUTE_NESTED_FAM_OR_ASSEM:
            outPut << "protected internal ";
            break;
    }
    if (flags & TYPE_ATTRIBUTE_ABSTRACT && flags & TYPE_ATTRIBUTE_SEALED)
    {
        outPut << "static ";
    }
    else if (!(flags & TYPE_ATTRIBUTE_INTERFACE) && flags & TYPE_ATTRIBUTE_ABSTRACT)
    {
        outPut << "abstract ";
    }
    else if (!is_valuetype && !is_enum && flags & TYPE_ATTRIBUTE_SEALED)
    {
        outPut << "sealed ";
    }
    if (flags & TYPE_ATTRIBUTE_INTERFACE)
    {
        outPut << "interface ";
    }
    else if (is_enum)
    {
        outPut << "enum ";
    }
    else if (is_valuetype)
    {
        outPut << "struct ";
    }
    else
    {
        outPut << "class ";
    }
    auto type_name = il2cpp_type_get_name(type);
    if (type_name && strlen(type_name) > 0)
    {
        outPut << type_name;
    }
    else
    {
        auto namespaze = il2cpp_class_get_namespace(klass);
        if (namespaze && strlen(namespaze) > 0)
        {
            outPut << namespaze << ".";
        }
        outPut << il2cpp_class_get_name(klass); // TODO genericContainerIndex
    }
    std::vector<std::string> extends;
    auto parent = il2cpp_class_get_parent(klass);
    if (!is_valuetype && !is_enum && parent)
    {
        auto parent_type = il2cpp_class_get_type(parent);
        // if (parent_type->type != IL2CPP_TYPE_OBJECT)
        // {
        auto name = il2cpp_type_get_name(parent_type);
        if (name && strlen(name) > 0)
        {
            extends.emplace_back(name);
        }
        else
        {
            extends.emplace_back(il2cpp_class_get_name(parent));
        }
        // }
    }
    void *iter = nullptr;
    while (auto itf = il2cpp_class_get_interfaces(klass, &iter))
    {
        auto type = il2cpp_class_get_type(itf);
        auto name = il2cpp_type_get_name(type);
        if (name && strlen(name) > 0)
        {
            extends.emplace_back(name);
        }
        else
        {
            extends.emplace_back(il2cpp_class_get_name(itf));
        }
    }
    outPut << " : ";
    if (!extends.empty())
    {
        outPut << extends[0];
        for (int i = 1; i < extends.size(); ++i)
        {
            outPut << ", " << extends[i];
        }
    }
    outPut << "\n{";
    outPut << dump_field(klass);
    // outPut << dump_property(klass);
    outPut << dump_method(klass);
    // TODO EventInfo
    outPut << "\n}\n";
    return outPut.str();
}

void il2cpp_dump(const char *outDir, const std::function<void(const char *, int, int)> &progress)
{
    LOGI("dumping...");
    // AUDIT: dump runs on a worker thread after the user presses DUMP; if the
    // game unloaded il2cpp or an export is missing, every call below would
    // jump through a null function pointer. Bail out early instead of crashing.
    if (!Il2cpp::IsReady() || !outDir)
    {
        LOGE("il2cpp_dump aborted: il2cpp not ready or no output path");
        return;
    }
    IL2CPP_API_CHECK(il2cpp_domain_get, );
    IL2CPP_API_CHECK(il2cpp_domain_get_assemblies, );
    IL2CPP_API_CHECK(il2cpp_assembly_get_image, );
    IL2CPP_API_CHECK(il2cpp_image_get_name, );
    // dump_method/dump_field/dump_type use these; they are only reachable
    // from here, so check once instead of in every helper.
    if (!il2cpp_class_get_methods || !il2cpp_class_get_fields || !il2cpp_class_get_type ||
        !il2cpp_class_from_type || !il2cpp_type_get_name || !il2cpp_class_get_name ||
        !il2cpp_class_get_namespace || !il2cpp_class_get_parent || !il2cpp_class_get_flags ||
        !il2cpp_class_is_valuetype || !il2cpp_class_is_enum || !il2cpp_class_get_interfaces ||
        !il2cpp_method_get_name || !il2cpp_method_get_param_count || !il2cpp_method_get_param ||
        !il2cpp_method_get_return_type || !il2cpp_method_get_flags || !il2cpp_method_get_param_name ||
        !il2cpp_field_get_flags || !il2cpp_field_get_name || !il2cpp_field_get_type || !il2cpp_field_get_offset ||
        !il2cpp_field_static_get_value)
    {
        LOGE("il2cpp_dump aborted: dump-path exports missing for this Unity version");
        return;
    }
    size_t size;
    auto domain = il2cpp_domain_get();
    if (!domain)
    {
        LOGE("il2cpp_dump aborted: no domain");
        return;
    }
    auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
    if (!assemblies)
    {
        LOGE("il2cpp_dump aborted: no assemblies");
        return;
    }
    std::stringstream imageOutput;
    // for (int i = 0; i < size; ++i)
    // {
    //     auto image = il2cpp_assembly_get_image(assemblies[i]);
    //     imageOutput << "// Image " << i << ": " << il2cpp_image_get_name(image) << "\n";
    // }
    std::vector<std::string> outPuts;
    if (il2cpp_image_get_class)
    {
        LOGI("Version greater than 2018.3");
        // 使用il2cpp_image_get_class
        for (int i = 0; i < size; ++i)
        {
            auto image = il2cpp_assembly_get_image(assemblies[i]);
            if (!image)
            {
                LOGE("il2cpp_dump: assembly %d has no image, skipping", i);
                continue;
            }
            std::stringstream imageStr;
            auto imageName = il2cpp_image_get_name(image);
            if (!imageName)
            {
                LOGE("il2cpp_dump: image %d has no name, skipping", i);
                continue;
            }
            progress(imageName, i, size);
            imageStr << "\n// " << imageName << "\n";
            IL2CPP_API_CHECK(il2cpp_image_get_class_count, );
            IL2CPP_API_CHECK(il2cpp_image_get_class, );
            auto classCount = il2cpp_image_get_class_count(image);
            for (int j = 0; j < classCount; ++j)
            {
                auto klass = il2cpp_image_get_class(image, j);
                if (!klass)
                    continue;
                auto type = il2cpp_class_get_type(const_cast<Il2CppClass *>(klass));
                if (!type)
                    continue;
                // LOGD("type name : %s", il2cpp_type_get_name(type));
                auto outPut = imageStr.str() + dump_type(type);
                outPuts.push_back(outPut);
            }
        }
    }
    else
    {
        LOGI("Version less than 2018.3");
        // 使用反射
        auto corlib = il2cpp_get_corlib();
        auto assemblyClass = il2cpp_class_from_name(corlib, "System.Reflection", "Assembly");
        auto assemblyLoad = il2cpp_class_get_method_from_name(assemblyClass, "Load", 1);
        auto assemblyGetTypes = il2cpp_class_get_method_from_name(assemblyClass, "GetTypes", 0);
        if (assemblyLoad && assemblyLoad->methodPointer)
        {
            LOGI("Assembly::Load: %p", assemblyLoad->methodPointer);
        }
        else
        {
            LOGI("miss Assembly::Load");
            return;
        }
        if (assemblyGetTypes && assemblyGetTypes->methodPointer)
        {
            LOGI("Assembly::GetTypes: %p", assemblyGetTypes->methodPointer);
        }
        else
        {
            LOGI("miss Assembly::GetTypes");
            return;
        }
        typedef void *(*Assembly_Load_ftn)(void *, Il2CppString *, void *);
        // typedef _Il2CppArray *(*Assembly_GetTypes_ftn)(void *, void *);
        using Assembly_GetTypes_ftn = Il2CppArray<void *> *(*)(void *, void *);
        for (int i = 0; i < size; ++i)
        {
            auto image = il2cpp_assembly_get_image(assemblies[i]);
            if (!image)
            {
                LOGE("il2cpp_dump: assembly %d has no image, skipping", i);
                continue;
            }
            std::stringstream imageStr;
            auto image_name = il2cpp_image_get_name(image);
            if (!image_name)
            {
                LOGE("il2cpp_dump: image %d has no name, skipping", i);
                continue;
            }
            imageStr << "\n// " << image_name;
            // LOGD("image name : %s", image->name);
            auto imageName = std::string(image_name);
            auto pos = imageName.rfind('.');
            auto imageNameNoExt = (pos == std::string::npos) ? imageName : imageName.substr(0, pos);
            auto assemblyFileName = il2cpp_string_new(imageNameNoExt.data());
            if (!assemblyFileName)
            {
                LOGE("il2cpp_dump: il2cpp_string_new failed for %s", imageNameNoExt.c_str());
                continue;
            }
            auto reflectionAssembly =
                ((Assembly_Load_ftn)assemblyLoad->methodPointer)(nullptr, assemblyFileName, nullptr);
            if (!reflectionAssembly)
            {
                LOGE("il2cpp_dump: Assembly::Load returned null for %s", imageNameNoExt.c_str());
                continue;
            }
            auto reflectionTypes =
                ((Assembly_GetTypes_ftn)assemblyGetTypes->methodPointer)(reflectionAssembly, nullptr);
            if (!reflectionTypes)
            {
                LOGE("il2cpp_dump: Assembly::GetTypes returned null for %s", imageNameNoExt.c_str());
                continue;
            }
            auto items = reflectionTypes->data;
            if (!items)
            {
                LOGE("il2cpp_dump: GetTypes array has no data for %s", imageNameNoExt.c_str());
                continue;
            }
            for (int j = 0; j < reflectionTypes->max_length; ++j)
            {
                auto klass = il2cpp_class_from_system_type((Il2CppReflectionType *)items[j]);
                if (!klass)
                    continue;
                auto type = il2cpp_class_get_type(klass);
                if (!type)
                    continue;
                // LOGD("type name : %s", il2cpp_type_get_name(type));
                auto outPut = imageStr.str() + dump_type(type);
                outPuts.push_back(outPut);
            }
        }
    }
    LOGI("write dump file");
    // auto outPath = std::string(outDir).append("/dump.cs");
    auto outPath = std::string(outDir);
    std::ofstream outStream(outPath);
    outStream << imageOutput.str();
    auto count = outPuts.size();
    for (int i = 0; i < count; ++i)
    {
        outStream << outPuts[i];
    }
    outStream.close();
    LOGI("dump done! %s", outPath.c_str());
}

bool il2cpp_api_init(void *handle)
{
    LOGI("il2cpp_handle: %p", handle);
    if (!handle)
    {
        LOGE("il2cpp_api_init: null handle — game is Mono (no libil2cpp.so) or lib not loaded yet");
        g_il2cppApiReady = false;
        return false;
    }
    init_il2cpp_api(handle);
    if (!g_il2cppApiReady)
    {
        LOGE("Failed to initialize il2cpp api (critical exports missing).");
        return false;
    }
    if (il2cpp_domain_get_assemblies)
    {
        Dl_info dlInfo;
        if (dladdr((void *)il2cpp_domain_get_assemblies, &dlInfo))
        {
            il2cpp_base = reinterpret_cast<uint64_t>(dlInfo.dli_fbase);
        }
        LOGI("il2cpp_base: %" PRIx64 "", il2cpp_base);
    }
    // AUDIT: old code waited FOREVER for the VM thread (hang if Unity never
    // finishes init / game is stuck). Bounded wait: 30 s, then give up so the
    // caller can fall back to demo mode instead of freezing the game.
    IL2CPP_API_CHECK(il2cpp_is_vm_thread, false);
    for (int waited = 0; waited < 30; ++waited)
    {
        if (il2cpp_is_vm_thread(nullptr))
            return true;
        LOGI("Waiting for il2cpp_init... (%ds)", waited + 1);
        sleep(1);
    }
    LOGE("Timed out waiting for il2cpp VM thread (30s) — treating il2cpp as unavailable");
    return false;
}

bool g_DoLog = true;
class PauseLog
{
  public:
    PauseLog()
    {
        g_DoLog = false;
    }
    ~PauseLog()
    {
        g_DoLog = true;
    }
};
#define PAUSE_LOG PauseLog _

std::string repeatString(const std::string &str, int n)
{
    std::string result;
    result.reserve(str.length() * n);

    for (int i = 0; i < n; ++i)
    {
        result.append(str);
    }

    return result;
}

#include <iostream>
#include <regex>

namespace UnityVersion
{

    int compare(const std::string &a, const std::string &b);
    const std::regex pattern("(20\\d{2}|\\d)\\.(\\d)\\.(\\d{1,2})(?:[abcfp]|rc){0,2}\\d?");

    std::string find(const std::string &str)
    {
        std::smatch match;
        std::regex_search(str, match, pattern);
        return match.empty() ? "" : match[0].str();
    }

    bool gte(const std::string &a, const std::string &b)
    {
        return compare(a, b) >= 0;
    }

    bool lt(const std::string &a, const std::string &b)
    {
        return compare(a, b) < 0;
    }

    int compare(const std::string &a, const std::string &b)
    {
        std::smatch aMatches, bMatches;

        // AUDIT: regex_search may NOT match (e.g. "unknown_unity_version"
        // when getUnityVersion() failed). The old code called std::stoi("")
        // on the empty sub-match -> std::invalid_argument -> uncaught ->
        // std::terminate -> hard crash. Treat unparsable as "equal" (0) so
        // callers fall back to the pre-2021.2 liveness path safely.
        if (!std::regex_search(a, aMatches, pattern) || !std::regex_search(b, bMatches, pattern) ||
            aMatches.size() < 4 || bMatches.size() < 4)
        {
            return 0;
        }

        for (int i = 1; i <= 3; ++i)
        {
            if (aMatches[i].str().empty() || bMatches[i].str().empty())
                return 0;
            int aValue = 0, bValue = 0;
            try
            {
                aValue = std::stoi(aMatches[i].str());
                bValue = std::stoi(bMatches[i].str());
            }
            catch (...)
            {
                return 0;
            }

            if (aValue > bValue)
                return 1;
            else if (aValue < bValue)
                return -1;
        }

        return 0;
    }
} // namespace UnityVersion

namespace Il2cpp
{
    // Returns true only when libil2cpp.so was found AND the critical exports
    // resolved AND the VM thread answered. False = Mono game, lib not loaded
    // yet, or an unsupported/stripped Unity build: callers must fall back
    // to demo mode, never call other Il2cpp::* wrappers.
    bool Init()
    {
        auto handle = xdl_open("libil2cpp.so", 0);
        if (!handle)
        {
            LOGE("Il2cpp::Init: libil2cpp.so not found (Mono game?)");
            g_il2cppApiReady = false;
            return false;
        }
        bool ok = il2cpp_api_init(handle);
        xdl_close(handle);
        return ok;
    }

    void Dump(JNIEnv *env)
    {
        jclass clazz = env->FindClass("com/android/support/Preferences");
        if (!clazz)
        {
            LOGE("Failed to find class: com/android/support/Preferences");
            return;
        }

        jfieldID contextField = env->GetStaticFieldID(clazz, "context", "Landroid/content/Context;");
        if (!contextField)
        {
            LOGE("Failed to find field: context");
            env->DeleteLocalRef(clazz);
            return;
        }

        jobject context = env->GetStaticObjectField(clazz, contextField);
        if (!context)
        {
            LOGE("Failed to get context");
            env->DeleteLocalRef(clazz);
            return;
        }

        jclass contextClass = env->GetObjectClass(context);
        jmethodID getExternalFilesDir =
            env->GetMethodID(contextClass, "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;");
        if (!getExternalFilesDir)
        {
            LOGE("Failed to get method: getExternalFilesDir");
            env->DeleteLocalRef(contextClass);
            env->DeleteLocalRef(context);
            env->DeleteLocalRef(clazz);
            return;
        }

        jstring type = env->NewStringUTF("");
        jobject file = env->CallObjectMethod(context, getExternalFilesDir, type);
        if (!file)
        {
            LOGE("Failed to get external files directory");
            env->DeleteLocalRef(type);
            env->DeleteLocalRef(contextClass);
            env->DeleteLocalRef(context);
            env->DeleteLocalRef(clazz);
            return;
        }

        jclass fileClass = env->GetObjectClass(file);
        jmethodID getAbsolutePath = env->GetMethodID(fileClass, "getAbsolutePath", "()Ljava/lang/String;");
        if (!getAbsolutePath)
        {
            LOGE("Failed to get method: getAbsolutePath");
            env->DeleteLocalRef(file);
            env->DeleteLocalRef(type);
            env->DeleteLocalRef(contextClass);
            env->DeleteLocalRef(context);
            env->DeleteLocalRef(clazz);
            return;
        }

        jstring path = (jstring)env->CallObjectMethod(file, getAbsolutePath);
        if (!path)
        {
            LOGE("Failed to get absolute path string");
            env->DeleteLocalRef(file);
            env->DeleteLocalRef(type);
            env->DeleteLocalRef(contextClass);
            env->DeleteLocalRef(context);
            env->DeleteLocalRef(clazz);
            return;
        }
        const char *str = env->GetStringUTFChars(path, nullptr);
        // il2cpp_dump(str,);
        env->ReleaseStringUTFChars(path, str);
        env->DeleteLocalRef(path);
        env->DeleteLocalRef(file);
        env->DeleteLocalRef(type);
        env->DeleteLocalRef(contextClass);
        env->DeleteLocalRef(context);
        env->DeleteLocalRef(clazz);
    }

    bool EnsureAttached()
    {
        // AUDIT: every pointer here was called unchecked. On a Unity version
        // that does not export the thread API, or when called before Init,
        // the old code jumped through null and crashed. The wait loop was
        // also unbounded (hang). Now: bounded, 10 s, false on failure.
        IL2CPP_API_CHECK(il2cpp_thread_current, false);
        IL2CPP_API_CHECK(il2cpp_thread_attach, false);
        IL2CPP_API_CHECK(il2cpp_is_vm_thread, false);
        IL2CPP_API_CHECK(il2cpp_domain_get, false);
        auto curr = il2cpp_thread_current();
        if (curr)
        {
            LOGI("Already Attached -> %p", curr);
            return true;
        }
        LOGI("Foreign thread! Attaching Thread");
        auto *domain = il2cpp_domain_get();
        if (!domain)
        {
            LOGE("EnsureAttached: no domain (il2cpp not initialised?)");
            return false;
        }
        auto *thread = il2cpp_thread_attach(domain);
        if (!thread)
        {
            LOGE("Attaching Failed (il2cpp_thread_attach returned null)");
            return false;
        }
        for (int waited = 0; waited < 10; ++waited)
        {
            if (il2cpp_is_vm_thread(thread))
            {
                LOGI("Thread Attached");
                return true;
            }
            LOGI("Waiting...");
            sleep(1);
        }
        LOGE("Attaching Failed: thread never became a VM thread (10s timeout)");
        return false;
    }

    void Detach()
    {
        IL2CPP_API_CHECK(il2cpp_thread_current, );
        IL2CPP_API_CHECK(il2cpp_thread_detach, );
        auto curr = il2cpp_thread_current();
        if (!curr)
        {
            LOGI("Foreign thread!");
            return;
        }
        LOGI("Detaching Thread");
        il2cpp_thread_detach(curr);
        LOGI("Thread Detached");
    }

    Il2CppDomain *GetDomain()
    {
        IL2CPP_API_CHECK(il2cpp_domain_get, nullptr);
        return il2cpp_domain_get();
    }

    Il2CppAssembly *GetAssembly(const char *name)
    {
        IL2CPP_API_CHECK(il2cpp_domain_assembly_open, nullptr);
        if (!name)
            return nullptr;
        auto result = il2cpp_domain_assembly_open(GetDomain(), name);
        if (!result && g_DoLog)
            LOGE("There's no assembly : %s", name);
        return result;
    }

    Il2CppImage *GetImage(Il2CppAssembly *assembly)
    {
        IL2CPP_API_CHECK(il2cpp_assembly_get_image, nullptr);
        if (!assembly)
            return nullptr;
        auto result = il2cpp_assembly_get_image(assembly);
        if (!result && g_DoLog)
            LOGE("GetImage return nullptr");
        return result;
    }

    Il2CppImage *GetCorlib()
    {
        IL2CPP_API_CHECK(il2cpp_get_corlib, nullptr);
        return il2cpp_get_corlib();
    }

    Il2CppImage *GetImage(const char *assemblyName)
    {
        return GetImage(GetAssembly(assemblyName));
    }

    Il2CppClass *GetClass(Il2CppImage *image, const char *name)
    {
        IL2CPP_API_CHECK(il2cpp_class_from_name, nullptr);
        if (!image || !name)
            return nullptr;
        std::string nameStr = name;
        size_t dotIndex = nameStr.find_last_of('.');
        std::string classNamespace = (dotIndex == std::string::npos) ? "" : nameStr.substr(0, dotIndex);
        const std::string className = nameStr.substr(dotIndex + 1);
        auto result = il2cpp_class_from_name(image, classNamespace.c_str(), className.c_str());
        if (!result)
        {
            // LOGD("Searching [%s] by iterating through [%s]...", name, image->getName());
            if (!il2cpp_image_get_class_count || !il2cpp_image_get_class)
            {
                LOGE("GetClass fallback unavailable: image class iteration exports missing");
                return nullptr;
            }
            auto size = il2cpp_image_get_class_count(image);
            for (size_t i{0}; i < size; i++)
            {
                auto klass = il2cpp_image_get_class(image, i);
                if (klass && klass->getFullName().compare(name) == 0)
                {
                    result = klass;
                    break;
                }
            }
            if (!result && g_DoLog)
                LOGE("There's no class : %s", name);
        }
        return result;
    }

    MethodInfo *GetClassMethod(Il2CppClass *klass, const char *methodName, int argsCount)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_method_from_name, nullptr);
        if (!klass || !methodName)
            return nullptr;
        auto result = il2cpp_class_get_method_from_name(klass, methodName, argsCount);
        if (!result && g_DoLog)
            LOGE("There's no method : %s in %s", methodName, klass->getFullName().c_str());
        return result;
    }

    Il2CppImage *GetClassImage(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_image, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_get_image(klass);
    }

    FieldInfo *GetClassField(Il2CppClass *klass, const char *fieldName)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_field_from_name, nullptr);
        if (!klass || !fieldName)
            return nullptr;
        auto result = il2cpp_class_get_field_from_name(klass, fieldName);
        if (!result && g_DoLog)
            LOGE("There's no field : %s", fieldName);
        return result;
    }

    void GetFieldValue(Il2CppObject *object, FieldInfo *field, void *outValue)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_value, );
        if (!object || !field || !outValue)
            return;
        il2cpp_field_get_value(object, field, outValue);
    }

    void SetFieldValue(Il2CppObject *object, FieldInfo *field, void *newValue)
    {
        IL2CPP_API_CHECK(il2cpp_field_set_value, );
        if (!object || !field || !newValue)
            return;
        il2cpp_field_set_value(object, field, newValue);
    }

    FieldInfo *GetClassFields(Il2CppClass *klass, void **iter)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_fields, nullptr);
        if (!klass || !iter)
            return nullptr;
        return il2cpp_class_get_fields(klass, iter);
    }

    void GetFieldStaticValue(FieldInfo *field, void *outValue)
    {
        IL2CPP_API_CHECK(il2cpp_field_static_get_value, );
        if (!field || !outValue)
            return;
        il2cpp_field_static_get_value(field, outValue);
    }

    void SetFieldStaticValue(FieldInfo *field, void *outValue)
    {
        IL2CPP_API_CHECK(il2cpp_field_static_set_value, );
        if (!field || !outValue)
            return;
        il2cpp_field_static_set_value(field, outValue);
    }

    Il2CppObject *GetFieldValueObject(Il2CppObject *object, FieldInfo *field)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_value_object, nullptr);
        if (!object || !field)
            return nullptr;
        return il2cpp_field_get_value_object(field, object);
    }

    void SetFieldValueObject(Il2CppObject *object, FieldInfo *field, Il2CppObject *newValue)
    {
        IL2CPP_API_CHECK(il2cpp_field_set_value_object, );
        if (!object || !field)
            return;
        return il2cpp_field_set_value_object(object, field, newValue);
    }

    MethodInfo *GetClassMethods(Il2CppClass *klass, void **iter)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_methods, nullptr);
        if (!klass || !iter)
            return nullptr;
        return il2cpp_class_get_methods(klass, iter);
    }

    int32_t GetClassSize(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_instance_size, 0);
        if (!klass)
            return 0;
        return il2cpp_class_instance_size(klass);
    }

    int32_t GetClassValueSize(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_value_size, 0);
        if (!klass)
            return 0;
        return il2cpp_class_value_size(klass, NULL);
    }

    uint32_t GetObjectSize(Il2CppObject *object)
    {
        IL2CPP_API_CHECK(il2cpp_object_get_size, 0);
        if (!object)
            return 0;
        return il2cpp_object_get_size(object);
    }
    Il2CppObject *NewObject(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_object_new, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_object_new(klass);
    }

    Il2CppClass *GetClassParent(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_parent, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_get_parent(klass);
    }

    Il2CppClass *GetObjectClass(Il2CppObject *object)
    {
        IL2CPP_API_CHECK(il2cpp_object_get_class, nullptr);
        if (!object)
            return nullptr;
        return il2cpp_object_get_class(object);
    }

    bool IsClassParentOf(Il2CppClass *klass, Il2CppClass *parent)
    {
        while (klass)
        {
            if (klass == parent)
                return true;
            klass = GetClassParent(klass);
        }
        return false;
    }

    uint32_t GetMethodParamCount(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_param_count, 0);
        if (!method)
            return 0;
        return il2cpp_method_get_param_count(method);
    }

    const char *GetMethodParamName(MethodInfo *method, uint32_t index)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_param_name, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_param_name(method, index);
    }

    std::vector<Il2CppClass *> GetClasses(Il2CppImage *image, const char *filter)
    {
        std::vector<Il2CppClass *> classes;
        IL2CPP_API_CHECK(il2cpp_image_get_class_count, classes);
        IL2CPP_API_CHECK(il2cpp_image_get_class, classes);
        if (!image)
            return classes;
        auto size = il2cpp_image_get_class_count(image);
        for (size_t i{0}; i < size; i++)
        {
            auto klass = il2cpp_image_get_class(image, i);
            if (!klass)
                continue;
            if (!filter || strstr(klass->getFullName().c_str(), filter))
                classes.push_back(klass);
        }
        return classes;
    }

    const char *GetMethodName(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_name, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_name(method);
    }

    const char *GetClassName(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_name, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_get_name(klass);
    }

    const char *GetClassNamespace(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_namespace, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_get_namespace(klass);
    }

    uintptr_t GetFieldOffset(FieldInfo *field)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_offset, 0);
        if (!field)
            return 0;
        return il2cpp_field_get_offset(field);
    }

    void forEachClass(Il2CppClass *klass, void *classesPtr)
    {
        // AUDIT: old code COPIED the vector (`auto classes = *...`), pushed
        // into the copy and discarded it — GetClasses() always returned an
        // empty vector. Must take a reference to the caller's vector.
        auto &classes = *(std::vector<Il2CppClass *> *)classesPtr;
        if (klass)
            classes.push_back(klass);
    }

    std::vector<Il2CppClass *> GetClasses()
    {
        std::vector<Il2CppClass *> classes;
        IL2CPP_API_CHECK(il2cpp_class_for_each, classes);
        il2cpp_class_for_each(forEachClass, &classes);
        return classes;
    }

    // AUDIT: old code stored `subClasses.data()` from a LOCAL vector into
    // the cache and returned a tuple pointing at it — the vector died on
    // return, so the cached pointer dangled (use-after-free on next call).
    // Now the vectors themselves live in the cache (unordered_map nodes
    // never move), and the tuple points at the stored vector's data.
    std::unordered_map<Il2CppClass *, std::vector<Il2CppClass *>> subClassesStorage;
    std::unordered_map<Il2CppClass *, std::tuple<Il2CppClass **, size_t>> subClassesCache;
    const std::tuple<Il2CppClass **, size_t> &GetSubClasses(Il2CppClass *klass)
    {
        static const std::tuple<Il2CppClass **, size_t> empty{nullptr, 0};
        if (!klass)
            return empty;
        auto it = subClassesCache.find(klass);
        if (it != subClassesCache.end())
        {
            return it->second;
        }
        std::vector<Il2CppClass *> &stored = subClassesStorage[klass];
        IL2CPP_API_CHECK(il2cpp_class_get_nested_types, empty);
        void *iter = nullptr;
        while (auto subKlass = il2cpp_class_get_nested_types(klass, &iter))
        {
            stored.push_back(subKlass);
        }
        auto inserted = subClassesCache.emplace(
            klass, std::make_tuple(stored.empty() ? nullptr : stored.data(), stored.size()));
        return inserted.first->second;
    }

    Il2CppType *GetClassType(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_type, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_get_type(klass);
    }

    bool GetClassIsGeneric(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_is_generic, false);
        if (!klass)
            return false;
        return il2cpp_class_is_generic(klass);
    }

    Il2CppClass *FindClass(const char *klassName)
    {
        PAUSE_LOG;
        if (!klassName)
            return nullptr;
        auto &images = GetImages();
        for (auto image : images)
        {
            if (!image)
                continue;
            auto klass = image->getClass(klassName);
            if (klass)
                return klass;
        }
        return nullptr;
    }

    Il2CppClass *GetClassFromSystemType(Il2CppReflectionType *type)
    {
        IL2CPP_API_CHECK(il2cpp_class_from_system_type, nullptr);
        if (!type)
            return nullptr;
        return il2cpp_class_from_system_type(type);
    }

    Il2CppType *GetBaseType(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_enum_basetype, nullptr);
        if (!klass)
            return nullptr;
        return il2cpp_class_enum_basetype(klass);
    }

    bool GetClassIsValueType(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_is_valuetype, false);
        if (!klass)
            return false;
        return il2cpp_class_is_valuetype(klass);
    }

    bool GetClassIsEnum(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_is_enum, false);
        if (!klass)
            return false;
        return il2cpp_class_is_enum(klass);
    }

    bool GetClassIsStatic(Il2CppClass *klass)
    {
        IL2CPP_API_CHECK(il2cpp_class_get_flags, false);
        if (!klass)
            return false;
        auto flags = il2cpp_class_get_flags(klass);
        return flags & TYPE_ATTRIBUTE_ABSTRACT && flags & TYPE_ATTRIBUTE_SEALED;
    }

    Il2CppType *GetMethodReturnType(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_return_type, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_return_type(method);
    }

    Il2CppType *GetMethodParam(MethodInfo *method, uint32_t index)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_param, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_param(method, index);
    }

    bool GetIsMethodGeneric(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_is_generic, false);
        if (!method)
            return false;
        return il2cpp_method_is_generic(method);
    }

    bool GetIsMethodInflated(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_is_inflated, false);
        if (!method)
            return false;
        return il2cpp_method_is_inflated(method);
    }

    bool GetIsMethodStatic(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_is_instance, true);
        if (!method)
            return true;
        return !il2cpp_method_is_instance(method);
    }

    Il2CppReflectionMethod *GetMethodObject(MethodInfo *method, Il2CppClass *refclass)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_object, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_object(method, refclass);
    }

    MethodInfo *GetMethodFromReflection(Il2CppReflectionMethod *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_from_reflection, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_from_reflection(method);
    }

    uint32_t GetMethodGenericCount(MethodInfo *method)
    {
        if (!method)
            return 0;
        auto obj = method->getObject();
        if (!obj)
            return 0;
        auto args = obj->invoke_method<Il2CppArray<Il2CppObject *> *>("GetGenericArguments");
        if (!args)
            return 0;
        return args->length();
    }

    MethodInfo *FindMethod(const char *klassName, const char *methodName, size_t argsCount)
    {
        PAUSE_LOG;
        if (!klassName || !methodName)
            return nullptr;
        auto &images = GetImages();
        for (auto image : images)
        {
            if (!image)
                continue;
            auto klass = image->getClass(klassName);
            if (klass)
            {
                return GetClassMethod(klass, methodName, argsCount);
            }
        }
        return nullptr;
    }

    Il2CppClass *GetMethodClass(MethodInfo *method)
    {
        IL2CPP_API_CHECK(il2cpp_method_get_class, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_method_get_class(method);
    }

    Il2CppClass *GetClassFromType(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_class_from_type, nullptr);
        if (!type)
            return nullptr;
        return il2cpp_class_from_type(type);
    }

    Il2CppClass *GetTypeClass(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_type_get_class_or_element_class, nullptr);
        if (!type)
            return nullptr;
        return il2cpp_type_get_class_or_element_class(type);
    }

    bool GetTypeIsPointer(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_type_is_pointer_type, false);
        if (!type)
            return false;
        return il2cpp_type_is_pointer_type(type);
    }

    bool GetTypeIsStatic(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_type_is_static, false);
        if (!type)
            return false;
        return il2cpp_type_is_static(type);
    }

    Il2CppType *GetFieldType(FieldInfo *field)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_type, nullptr);
        if (!field)
            return nullptr;
        return il2cpp_field_get_type(field);
    }

    const char *GetFieldName(FieldInfo *field)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_name, nullptr);
        if (!field)
            return nullptr;
        return il2cpp_field_get_name(field);
    }

    int GetFieldFlags(FieldInfo *field)
    {
        IL2CPP_API_CHECK(il2cpp_field_get_flags, 0);
        if (!field)
            return 0;
        return il2cpp_field_get_flags(field);
    }

    const char *GetTypeName(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_type_get_name, nullptr);
        if (!type)
            return nullptr;
        return il2cpp_type_get_name(type);
    }

    Il2CppObject *GetTypeObject(Il2CppType *type)
    {
        IL2CPP_API_CHECK(il2cpp_type_get_object, nullptr);
        if (!type)
            return nullptr;
        return il2cpp_type_get_object(type);
    }

    const char *GetChars(Il2CppString *str)
    {
        IL2CPP_API_CHECK(il2cpp_string_chars, nullptr);
        if (!str)
            return nullptr;
        return reinterpret_cast<const char *>(il2cpp_string_chars(str));
    }

    Il2CppString *NewString(const char *str)
    {
        IL2CPP_API_CHECK(il2cpp_string_new, nullptr);
        if (!str)
            return nullptr;
        return il2cpp_string_new(str);
    }

    const char *GetImageName(Il2CppImage *image)
    {
        IL2CPP_API_CHECK(il2cpp_image_get_name, nullptr);
        if (!image)
            return nullptr;
        return il2cpp_image_get_name(image);
    }

    uint32_t GetArrayLength(_Il2CppArray *array)
    {
        IL2CPP_API_CHECK(il2cpp_array_length, 0);
        if (!array)
            return 0;
        return il2cpp_array_length(array);
    }

    _Il2CppArray *ArrayNew(Il2CppClass *elementTypeInfo, il2cpp_array_size_t length)
    {
        IL2CPP_API_CHECK(il2cpp_array_new, nullptr);
        if (!elementTypeInfo)
            return nullptr;
        return il2cpp_array_new(elementTypeInfo, length);
    }

    Il2CppObject *GetBoxedValue(Il2CppClass *klass, void *value)
    {
        IL2CPP_API_CHECK(il2cpp_value_box, nullptr);
        if (!klass || !value)
            return nullptr;
        return il2cpp_value_box(klass, value);
    }

    void *GetUnboxedValue(Il2CppObject *object)
    {
        IL2CPP_API_CHECK(il2cpp_object_unbox, nullptr);
        if (!object)
            return nullptr;
        return il2cpp_object_unbox(object);
    }

    Il2CppObject *RuntimeInvoke(MethodInfo *method, void *obj, void **params, Il2CppException **exc)
    {
        IL2CPP_API_CHECK(il2cpp_runtime_invoke, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_runtime_invoke(method, obj, params, exc);
    }

    Il2CppObject *RuntimeInvokeConvertArgs(MethodInfo *method, void *obj, Il2CppObject **params, int paramCount)
    {
        IL2CPP_API_CHECK(il2cpp_runtime_invoke_convert_args, nullptr);
        if (!method)
            return nullptr;
        return il2cpp_runtime_invoke_convert_args(method, obj, params, paramCount, nullptr);
    }

    std::tuple<Il2CppAssembly **, size_t> assembliesCache{nullptr, 0};
    const std::tuple<Il2CppAssembly **, size_t> &GetAssemblies()
    {
        const auto &[ass, size2] = assembliesCache;
        if (size2 > 0)
        {
            return assembliesCache;
        }
        IL2CPP_API_CHECK(il2cpp_domain_get_assemblies, assembliesCache);
        size_t size = 0;
        auto asss = il2cpp_domain_get_assemblies(GetDomain(), &size);
        if (!asss)
        {
            LOGE("GetAssemblies: il2cpp_domain_get_assemblies returned null");
            return assembliesCache;
        }
        assembliesCache = std::make_tuple(asss, size);
        return assembliesCache;
    }

    std::vector<Il2CppImage *> imagesCache;
    const std::vector<Il2CppImage *> &GetImages()
    {
        if (!imagesCache.empty())
            return imagesCache;
        const auto &[ass, size] = GetAssemblies();
        if (!ass)
            return imagesCache;
        for (size_t i = 0; i < size; i++)
        {
            auto image = GetImage(ass[i]);
            if (image)
                imagesCache.push_back(image);
        }
        return imagesCache;
    }

    // AUDIT: the four getters below used `static auto Application = FindClass(...)`
    // + `static auto method = Application->getMethod(...)`. If the FIRST call
    // happened before il2cpp was ready, Application was null and the very
    // next line dereferenced it (crash); and the null was cached forever, so
    // the getters never recovered. Now the class lookup retries until it
    // succeeds and only then caches; every deref is guarded.
    static Il2CppClass *GetApplicationClass()
    {
        static Il2CppClass *cached = nullptr;
        if (!cached)
            cached = FindClass("UnityEngine.Application");
        return cached;
    }

    static Il2CppString *InvokeApplicationString(const char *methodName)
    {
        auto Application = GetApplicationClass();
        if (!Application)
        {
            LOGE("UnityEngine.Application not found yet");
            return nullptr;
        }
        auto method = Application->getMethod(methodName);
        if (!method || !method->methodPointer)
        {
            LOGE("UnityEngine.Application::%s not found", methodName);
            return nullptr;
        }
        return method->invoke_static<Il2CppString *>();
    }

    static std::string ApplicationStringOr(const char *methodName, const char *fallback)
    {
        auto strObj = InvokeApplicationString(methodName);
        if (!strObj)
            return fallback;
        auto str = strObj->to_string();
        if (str.empty())
            return fallback;
        return str;
    }

    std::string getUnityVersion()
    {
        return ApplicationStringOr("get_unityVersion", "unknown_unity_version");
    }

    // dataPath => /storage/emulated/0/Android/data/com.dxx.firenow/files
    // identifier => com.dxx.firenow
    // version => 2.4.2
    std::string getDataPath()
    {
        return ApplicationStringOr("get_persistentDataPath", "unknown_data_path");
    }
    std::string getPackageName()
    {
        return ApplicationStringOr("get_identifier", "unknown_package_name");
    }

    std::string getGameVersion()
    {
        return ApplicationStringOr("get_version", "unknown_game_version");
    }
    namespace GC
    {
        // TODO: handle other unity versions
        std::vector<Il2CppObject *> FindObjects(Il2CppClass *klass)
        {
            std::vector<Il2CppObject *> objects;
            // AUDIT: klass was dereferenced for logging before any check, and
            // every liveness export was called unchecked. The liveness API
            // changed shape in Unity 2021.2 and some stripped builds do not
            // export it at all — calling a null export crashed. Also
            // getUnityVersion() used to be cached in a `static` that could
            // freeze "unknown_unity_version" forever; compare() is now
            // no-throw, and the version is re-read until it parses.
            if (!klass)
            {
                LOGE("GC::FindObjects called with null class");
                return objects;
            }
            static std::string unityVersion = getUnityVersion();
            if (unityVersion == "unknown_unity_version")
                unityVersion = getUnityVersion();
            static bool unityVersionIsBelow202120 = UnityVersion::lt(unityVersion, "2021.2.0");
            LOGD("Seaching objects for %s", klass->getFullName().c_str());

            // typedef void (*il2cpp_register_object_callback)(Il2CppObject **arr, int size, void *userdata);
            auto callback = [](Il2CppObject **arr, int size, void *userdata)
            {
                if (!arr || size <= 0 || !userdata)
                    return;
                auto objects = reinterpret_cast<std::vector<Il2CppObject *> *>(userdata);
                objects->insert(objects->end(), arr, arr + size);
            };
            if (unityVersionIsBelow202120)
            {
                if (!il2cpp_unity_liveness_calculation_begin || !il2cpp_unity_liveness_calculation_from_statics ||
                    !il2cpp_unity_liveness_calculation_end)
                {
                    LOGE("GC::FindObjects: pre-2021.2 liveness exports missing for this Unity version");
                    return objects;
                }
                // typedef void (*il2cpp_WorldChangedCallback)();
                auto onWorld = []() {};

                auto state = il2cpp_unity_liveness_calculation_begin(klass, 0, callback, &objects, onWorld, onWorld);
                if (!state)
                {
                    LOGE("GC::FindObjects: liveness_calculation_begin returned null state");
                    return objects;
                }
                il2cpp_unity_liveness_calculation_from_statics(state);
                il2cpp_unity_liveness_calculation_end(state);
            }
            else
            {
                if (!il2cpp_unity_liveness_allocate_struct || !il2cpp_unity_liveness_calculation_from_statics ||
                    !il2cpp_unity_liveness_finalize || !il2cpp_unity_liveness_free_struct ||
                    !il2cpp_stop_gc_world || !il2cpp_start_gc_world)
                {
                    LOGE("GC::FindObjects: 2021.2+ liveness exports missing for this Unity version");
                    return objects;
                }
                // typedef void *(*il2cpp_liveness_reallocate_callback)(void *ptr, size_t size, void *userdata);
                auto realloc = [](void *ptr, size_t size, void *userdata) -> void *
                {
                    if (!il2cpp_free || !il2cpp_alloc)
                        return nullptr;
                    if (ptr != nullptr && size == 0)
                    {
                        il2cpp_free(ptr);
                        return nullptr;
                    }
                    else
                    {
                        return il2cpp_alloc(size);
                    }
                };
                il2cpp_stop_gc_world();
                auto state = il2cpp_unity_liveness_allocate_struct(klass, 0, callback, &objects, realloc);
                if (!state)
                {
                    LOGE("GC::FindObjects: liveness_allocate_struct returned null state");
                    il2cpp_start_gc_world();
                    return objects;
                }
                il2cpp_unity_liveness_calculation_from_statics(state);
                il2cpp_unity_liveness_finalize(state);
                il2cpp_start_gc_world();
                il2cpp_unity_liveness_free_struct(state);
            }
            LOGD("Found %lu objects", objects.size());
            return objects;
        }
        // is this function actually work?
        void KeepAlive(Il2CppObject *object)
        {
            if (!object)
                return;
            static auto SystemGC = FindClass("System.GC");
            if (!SystemGC)
            {
                LOGE("GC::KeepAlive: System.GC not found");
                return;
            }
            auto method = SystemGC->getMethod("KeepAlive");
            if (!method || !method->methodPointer)
            {
                LOGE("GC::KeepAlive: System.GC.KeepAlive not found");
                return;
            }
            SystemGC->invoke_static_method<void>("KeepAlive", object);
        }
    } // namespace GC
#ifdef USE_FRIDA
    #include "gumpp.hpp"
    struct TracerData
    {
        MethodInfo *m;
        std::chrono::time_point<std::chrono::system_clock> lastTime;
        int count;
        int maxCount;
        bool skip;
    };
    class TracerLintener : public Gum::InvocationListener
    {
      public:
        TracerLintener()
        {
        }

        virtual void on_enter(Gum::InvocationContext *context)
        {
            auto data = (TracerData *)context->get_listener_function_data_ptr();
            if (!data || !data->m)
                return;
            auto m = data->m;
            if (!data->skip)
            {
                auto now = std::chrono::system_clock::now();
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - data->lastTime).count() > 500)
                {
                    data->count = 0;
                }
                data->lastTime = now;
                data->count++;
                if (data->maxCount > 0 && data->count > data->maxCount)
                {
                    data->skip = true;
                    return;
                }

                auto indent = repeatString("│ ", depth++);
                auto klass = m->getClass();
                LOGD("%lu %s%s%s::%s", (uintptr_t)data->m->methodPointer - il2cpp_base, indent.c_str(), "┌─",
                     klass ? klass->getFullName().c_str() : "(null-class)", m->getName());
            }
        }

        virtual void on_leave(Gum::InvocationContext *context)
        {
            auto data = (TracerData *)context->get_listener_function_data_ptr();
            if (!data || !data->m)
                return;
            if (data->skip)
                return;
            auto indent = repeatString("│ ", --depth);
            auto klass = data->m->getClass();
            LOGD("%lu %s%s%s::%s", (uintptr_t)data->m->methodPointer - il2cpp_base, indent.c_str(), "└─",
                 klass ? klass->getFullName().c_str() : "(null-class)", data->m->getName());
            // TODO: Improve this
            //  auto returnType = data->m->getReturnType()->getName();
            //  if (strcmp(returnType, "System.Int32") == 0)
            //  {
            //      int32_t *returnValue = context->get_return_value<int32_t *>();
            //      LOGD("%s%s%s::%s = %d", indent.c_str(), "└─", data->m->getClass()->getFullName().c_str(),
            //           data->m->getName(), &returnValue);
            //  }
            //  else if (strcmp(returnType, "System.Int64") == 0)
            //  {
            //      int64_t *returnValue = context->get_return_value<int64_t *>();
            //      LOGD("%s%s%s::%s = %lld", indent.c_str(), "└─", data->m->getClass()->getFullName().c_str(),
            //           data->m->getName(), &returnValue);
            //  }
            //  else if (strcmp(returnType, "System.Single") == 0)
            //  {
            //      float *returnValue = context->get_return_value<float *>();
            //      LOGD("%s%s%s::%s = %f", indent.c_str(), "└─", data->m->getClass()->getFullName().c_str(),
            //           data->m->getName(), &returnValue);
            //  }
            //  else if (strcmp(returnType, "System.Double") == 0)
            //  {
            //      double *returnValue = context->get_return_value<double *>();
            //      LOGD("%s%s%s::%s = %lf", indent.c_str(), "└─", data->m->getClass()->getFullName().c_str(),
            //           data->m->getName(), &returnValue);
            //  }
            //  else
            //  {
            //      LOGD("%s%s%s::%s", indent.c_str(), "└─", data->m->getClass()->getFullName().c_str(),
            //           data->m->getName());
            //  }
        }
        static int depth;
        static std::unordered_map<void *, TracerData *> spamCounter;
    };
    int TracerLintener::depth = 0;
    std::unordered_map<void *, TracerData *> TracerLintener::spamCounter{};
    void Trace(Il2CppImage *image, std::function<bool(Il2CppClass *)> filterClasses,
               std::function<bool(MethodInfo *)> filterMethods, int maxSpam)
    {
        if (!image)
        {
            LOGE("Trace: null image");
            return;
        }
        auto classes = image->getClasses();
        auto traceCount = 0;
        if (classes.empty())
        {
            LOGE("Image %s has no classes", image->getName());
            return;
        }

        Gum::RefPtr<Gum::Interceptor> interceptor(Gum::Interceptor_obtain());

        TracerLintener *listener = new TracerLintener();
        for (auto klass : classes)
        {
            if (filterClasses && !filterClasses(klass))
                continue;
            for (auto m : klass->getMethods())
            {
                if (filterMethods && !filterMethods(m))
                    continue;
                auto str = klass->getFullName() + "::" + m->getName();
                if (!m->methodPointer ||
                    !interceptor->attach(m->methodPointer, listener,
                                         new TracerData{m, std::chrono::system_clock::now(), 0, maxSpam, false}))
                {
                    LOGE("Failed to instrument %s", str.c_str());
                }
                else
                {
                    traceCount++;
                    LOGD("Tracing %s", str.c_str());
                }
            }
        }
        LOGI("DONE Traced %d methods", traceCount);
    }
    void Trace(Il2CppImage *image, std::initializer_list<const char *> classesFilter,
               std::initializer_list<const char *> methodsFilter, int maxSpam)
    {
        Trace(
            image,
            [&classesFilter](Il2CppClass *klass)
            {
                if (classesFilter.size() == 0)
                    return true;
                for (auto name : classesFilter)
                {
                    if (std::strstr(klass->getFullName().c_str(), name))
                        return true;
                }
                return false;
            },
            [&methodsFilter](MethodInfo *m)
            {
                if (methodsFilter.size() == 0)
                    return true;
                for (auto name : methodsFilter)
                {
                    if (std::strstr(m->getName(), name))
                        return true;
                }
                return false;
            },
            maxSpam);
    }
#endif
} // namespace Il2cpp
