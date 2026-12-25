//
// Created by Perfare on 2020/7/4.
//

#include "Il2cpp.h"
#include "ObjectSearchPlan.h"
#include "RawObjectBatch.h"
#include <thread>
#include "Includes/StartupLog.h"
#include <stdexcept>
#include <mutex>
#include <set>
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
#include "Includes/Utils.h"
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <iomanip>
#include <sys/mman.h>
#include <codecvt>
#include <locale>
#include <algorithm>
#include "il2cpp-tabledefs.h"
#include "il2cpp-class.h"

#include "xdl/include/xdl.h"

#define DO_API(r, n, p) r(*n) p

#include "il2cpp-api-functions.h"

#undef DO_API

uint64_t il2cpp_base = 0;
static bool g_initialized = false;
static bool il2cpp_via_dlopen = false;
static bool g_DoLog = true;

static std::string GetPackageName();

namespace {
std::unordered_map<std::string, std::string> LoadSymbolOverrides()
{
    std::unordered_map<std::string, std::string> overrides;
    auto pkg = GetPackageName();
    if (pkg.empty()) return overrides;
    const std::string candidates[] = {
        "/data/data/" + pkg + "/files/il2cpp_symbols.txt",
        "/data/user/0/" + pkg + "/files/il2cpp_symbols.txt",
        "/sdcard/Android/data/" + pkg + "/files/il2cpp_symbols.txt"
    };
    auto trim = [](std::string &s) {
        size_t start = s.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) { s.clear(); return; }
        size_t end = s.find_last_not_of(" \t\r\n");
        s = s.substr(start, end - start + 1);
    };
    for (const auto &path : candidates)
    {
        std::ifstream file(path);
        if (!file.is_open()) continue;
        std::string line;
        for (int count = 0; count < 512 && std::getline(file, line); ++count)
        {
            trim(line);
            if (line.empty() || line[0] == '#') continue;
            size_t sep = line.find('=');
            if (sep == std::string::npos) sep = line.find(':');
            if (sep == std::string::npos) continue;
            std::string key = line.substr(0, sep);
            std::string val = line.substr(sep + 1);
            trim(key); trim(val);
            if (!key.empty() && !val.empty()) overrides[key] = val;
        }
        if (!overrides.empty())
        {
            STARTUP_LOG("Loaded %zu IL2CPP symbol overrides from %s", overrides.size(), path.c_str());
            break;
        }
    }
    return overrides;
}

uint64_t FindModuleBase(const char *libName)
{
    std::ifstream maps("/proc/self/maps");
    if (!maps.is_open()) return 0;
    std::string line;
    for (int count = 0; count < 8192 && std::getline(maps, line); ++count)
    {
        if (line.find(libName) == std::string::npos) continue;
        size_t dash = line.find('-');
        if (dash == std::string::npos || dash == 0) continue;
        try {
            return std::stoull(line.substr(0, dash), nullptr, 16);
        } catch (...) {
            return 0;
        }
    }
    return 0;
}

void *ResolveIl2cppSymbol(void *handle, const char *name,
                          const std::unordered_map<std::string, std::string> &overrides)
{
    auto it = overrides.find(name);
    if (it != overrides.end())
    {
        const std::string &spec = it->second;
        if (spec.rfind("0x", 0) == 0 || spec.rfind("0X", 0) == 0)
        {
            if (il2cpp_base)
            {
                try {
                    size_t end = 0;
                    uint64_t off = std::stoull(spec, &end, 16);
                    if (end == spec.size() && off)
                        return reinterpret_cast<void *>(il2cpp_base + off);
                } catch (...) {}
            }
        }
        else
        {
            void *sym = il2cpp_via_dlopen ? dlsym(handle, spec.c_str())
                                          : xdl_sym(handle, spec.c_str(), nullptr);
            if (!sym && !il2cpp_via_dlopen) sym = xdl_dsym(handle, spec.c_str(), nullptr);
            if (sym) return sym;
        }
    }
    void *sym = il2cpp_via_dlopen ? dlsym(handle, name) : xdl_sym(handle, name, nullptr);
    if (!sym && !il2cpp_via_dlopen) sym = xdl_dsym(handle, name, nullptr);
    return sym;
}
} // namespace

void init_il2cpp_api(void *handle){
    if (!il2cpp_base)
    {
        void *domSym = il2cpp_via_dlopen ? dlsym(handle, "il2cpp_domain_get")
                                         : xdl_sym(handle, "il2cpp_domain_get", nullptr);
        Dl_info info{};
        if (domSym && dladdr(domSym, &info) && info.dli_fbase)
            il2cpp_base = reinterpret_cast<uint64_t>(info.dli_fbase);
        else
            il2cpp_base = FindModuleBase(targetLibName);
    }
    auto overrides = LoadSymbolOverrides();
#define DO_API(r, n, p)                                                                                                \
    {                                                                                                                  \
        n = (r(*) p)ResolveIl2cppSymbol(handle, #n, overrides);                                                        \
    }

#include "il2cpp-api-functions.h"

#undef DO_API
}

namespace Il2cpp {
std::string GetMethodModifier(uint32_t flags)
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
} // namespace Il2cpp

bool _il2cpp_type_is_byref(Il2CppType *type)
{
    auto byref = type->byref;
    if (il2cpp_type_is_byref)
    {
        byref = il2cpp_type_is_byref(type);
    }
    return byref;
}

// ============================================================================
// C# Type Name Translation
// ============================================================================

namespace Il2cpp {
std::string GetCsTypeName(Il2CppClass* klass) {
    if (!klass) return "void";

    const Il2CppType* type = (const Il2CppType*)il2cpp_class_get_type(klass);
    if (type) {
        switch (type->type) {
            case IL2CPP_TYPE_SZARRAY: {
                Il2CppClass* elementClass = (Il2CppClass*)il2cpp_class_get_element_class(klass);
                return GetCsTypeName(elementClass) + "[]";
            }
            case IL2CPP_TYPE_ARRAY: {
                Il2CppClass* elementClass = (Il2CppClass*)il2cpp_class_get_element_class(klass);
                std::string rankStr = "[";
                int rank = il2cpp_class_get_rank(klass);
                for (int i = 1; i < rank; i++) rankStr += ",";
                rankStr += "]";
                return GetCsTypeName(elementClass) + rankStr;
            }
            case IL2CPP_TYPE_PTR: {
                Il2CppClass* elementClass = (Il2CppClass*)il2cpp_class_get_element_class(klass);
                return GetCsTypeName(elementClass) + "*";
            }
            default:
                break;
        }
    }

    const char* name = il2cpp_class_get_name(klass);
    if (!name) return "unknown";

    std::string typeName = name;

    if (typeName == "Single") return "float";
    if (typeName == "Int32") return "int";
    if (typeName == "Int64") return "long";
    if (typeName == "Boolean") return "bool";
    if (typeName == "String") return "string";
    if (typeName == "Void") return "void";
    if (typeName == "Object") return "object";
    if (typeName == "Byte") return "byte";
    if (typeName == "SByte") return "sbyte";
    if (typeName == "UInt32") return "uint";
    if (typeName == "UInt64") return "ulong";
    if (typeName == "Char") return "char";
    if (typeName == "Double") return "double";
    if (typeName == "Decimal") return "decimal";
    if (typeName == "Int16") return "short";
    if (typeName == "UInt16") return "ushort";

    return typeName;
}

std::string GetCsTypeNameFromType(Il2CppType* type) {
    if (!type) return "void";
    Il2CppClass* klass = il2cpp_class_from_type(type);
    return GetCsTypeName(klass);
}

std::string GetMethodSignature(MethodInfo* method) {
    std::stringstream outPut;
    uint32_t iflags = 0;
    auto flags = il2cpp_method_get_flags(method, &iflags);
    outPut << GetMethodModifier(flags);

    auto return_type = il2cpp_method_get_return_type(method);
    if (_il2cpp_type_is_byref(return_type))
    {
        outPut << "ref ";
    }

    Il2CppClass* return_class = (Il2CppClass*)il2cpp_class_from_type(return_type);
    outPut << GetCsTypeName(return_class) << " " << il2cpp_method_get_name(method) << "(";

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

        Il2CppClass* param_class = (Il2CppClass*)il2cpp_class_from_type(param);
        outPut << GetCsTypeName(param_class) << " ";
        const char* param_name = il2cpp_method_get_param_name(method, i);
        outPut << (param_name ? param_name : "param" + std::to_string(i));
        outPut << ", ";
    }
    if (param_count > 0)
    {
        outPut.seekp(-2, outPut.cur);
    }
    outPut << ")";
    return outPut.str();
}
} // namespace Il2cpp

std::string dump_method_cs(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Methods";
    void *iter = nullptr;
    while (auto method = il2cpp_class_get_methods(klass, &iter))
    {
        outPut << "\n\t// Offset: 0x";
        outPut << std::hex << (uint64_t)method->methodPointer - il2cpp_base;
        outPut << "\n\t";
        outPut << Il2cpp::GetMethodSignature(method) << " { }\n";
    }
    return outPut.str();
}

std::string dump_property_cs(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Properties\n";
    void *iter = nullptr;
    while (auto prop_const = il2cpp_class_get_properties(klass, &iter))
    {
        auto prop = const_cast<PropertyInfo *>(prop_const);
        auto get = il2cpp_property_get_get_method(prop);
        auto set = il2cpp_property_get_set_method(prop);
        auto prop_name = il2cpp_property_get_name(prop);
        outPut << "\t";
        Il2CppClass *prop_class = nullptr;
        uint32_t iflags = 0;
        if (get)
        {
            outPut << Il2cpp::GetMethodModifier(il2cpp_method_get_flags(get, &iflags));
            auto retType = il2cpp_method_get_return_type(get);
            prop_class = (Il2CppClass*)il2cpp_class_from_type(retType);
        }
        else if (set)
        {
            outPut << Il2cpp::GetMethodModifier(il2cpp_method_get_flags(set, &iflags));
            auto param = il2cpp_method_get_param(set, 0);
            prop_class = (Il2CppClass*)il2cpp_class_from_type(param);
        }
        if (prop_class)
        {
            outPut << Il2cpp::GetCsTypeName(prop_class) << " " << prop_name << " { ";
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

std::string dump_field_cs(Il2CppClass *klass)
{
    std::stringstream outPut;
    outPut << "\n\t// Fields\n";
    auto is_enum = il2cpp_class_is_enum(klass);
    void *iter = nullptr;
    while (auto field = il2cpp_class_get_fields(klass, &iter))
    {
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
        Il2CppClass* field_class = (Il2CppClass*)il2cpp_class_from_type(field_type);
        outPut << Il2cpp::GetCsTypeName(field_class) << " " << il2cpp_field_get_name(field);
        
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

std::string dump_type_cs(Il2CppType *type)
{
    std::stringstream outPut;
    auto *klass = il2cpp_class_from_type(type);
    
    outPut << "\n// Namespace: " << il2cpp_class_get_namespace(klass) << "\n";
    auto flags = il2cpp_class_get_flags(klass);
    if (flags & TYPE_ATTRIBUTE_SERIALIZABLE)
    {
        outPut << "[Serializable]\n";
    }
    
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
    
    outPut << Il2cpp::GetCsTypeName(klass);
    
    std::vector<std::string> extends;
    auto parent = il2cpp_class_get_parent(klass);
    if (!is_valuetype && !is_enum && parent)
    {
        auto parent_type = il2cpp_class_get_type(parent);
        if (parent_type->type != IL2CPP_TYPE_OBJECT)
        {
            extends.emplace_back(Il2cpp::GetCsTypeName(parent));
        }
    }
    void *iter = nullptr;
    while (auto itf = il2cpp_class_get_interfaces(klass, &iter))
    {
        extends.emplace_back(Il2cpp::GetCsTypeName(itf));
    }
    
    if (!extends.empty())
    {
        outPut << " : " << extends[0];
        for (size_t i = 1; i < extends.size(); ++i)
        {
            outPut << ", " << extends[i];
        }
    }
    
    outPut << "\n{";
    outPut << dump_field_cs(klass);
    outPut << dump_property_cs(klass);
    outPut << dump_method_cs(klass);
    outPut << "\n}\n";
    return outPut.str();
}

// ============================================================================
// Package Name Helper
// ============================================================================

static std::string GetPackageName() {
    static char packageName[256] = {0};
    if (packageName[0] == 0) {
        FILE* fp = fopen("/proc/self/cmdline", "r");
        if (fp) {
            fread(packageName, sizeof(packageName) - 1, 1, fp);
            fclose(fp);
        }
    }
    return packageName;
}

// ============================================================================
// Il2cpp Namespace Implementation
// ============================================================================

namespace Il2cpp
{
    void Init()
    {
        // MuMu libnb loads APK-embedded guest libs into anonymous arenas
        // outside the guest linker solist, so xdl cannot see them; the
        // NativeBridge loader table answers plain dlopen/dlsym instead.
        auto handle = xdl_open(targetLibName, 0);
        il2cpp_via_dlopen = false;
        LOGI("il2cpp xdl_open: %p", handle);
        if (!handle) {
            handle = dlopen(targetLibName, RTLD_NOW | RTLD_NOLOAD);
            if (!handle) {
                LOGI("il2cpp dlopen NOLOAD failed: %s", dlerror());
            } else {
                il2cpp_via_dlopen = true;
                LOGI("il2cpp resolved through dlopen/dlsym");
            }
        }
        if (!handle) {
            LOGI("libil2cpp.so not loaded in this process; IL2CPP disabled");
            g_initialized = false;
            return;
        }
        init_il2cpp_api(handle);
        LOGI("il2cpp_domain_get=%p il2cpp_image_get_class=%p",
             (void *)il2cpp_domain_get, (void *)il2cpp_image_get_class);

        // Get base address
        void *sym = il2cpp_via_dlopen ? dlsym(handle, "il2cpp_domain_get")
                                      : xdl_sym(handle, "il2cpp_domain_get", nullptr);
        if (sym) {
            Dl_info info;
            if (dladdr(sym, &info)) {
                il2cpp_base = (uint64_t)info.dli_fbase;
                LOGI("il2cpp_base: %p", (void*)il2cpp_base);
            }
        }

        if (il2cpp_via_dlopen) dlclose(handle); else xdl_close(handle);
        g_initialized = (il2cpp_domain_get != nullptr && il2cpp_image_get_class != nullptr);
    }

    bool EnsureAttached()
    {
        if (!g_initialized || !il2cpp_thread_current || !il2cpp_thread_attach || !il2cpp_thread_detach || !il2cpp_domain_get)
            return false;
        // Never call il2cpp_domain_get() before UnityMain has run il2cpp_init() and populated assemblies,
        // otherwise il2cpp_domain_get() lazily calls GC_malloc on this foreign thread and breaks UnityMain's Boehm GC!
        if (il2cpp_domain_get_assemblies) {
            size_t asmCount = 0;
            auto *asms = il2cpp_domain_get_assemblies(nullptr, &asmCount);
            if (!asms || asmCount == 0)
                return false;
        }
        if (il2cpp_domain_assembly_open && !il2cpp_domain_assembly_open(nullptr, "Assembly-CSharp"))
            return false;
        if (il2cpp_get_corlib && !il2cpp_get_corlib())
            return false;
        if (il2cpp_gc_get_heap_size && il2cpp_gc_get_heap_size() <= 0)
            return false;
        if (il2cpp_gc_get_used_size && il2cpp_gc_get_used_size() <= 0)
            return false;
        auto curr = il2cpp_thread_current();
        if (curr) return true;
        auto domain = il2cpp_domain_get();
        if (!domain) return false;
        auto *thread = il2cpp_thread_attach(domain);
        if (!thread)
        {
            LOGE("Attaching Failed");
            return false;
        }
        // Match the reference's registration check, but fail instead of waiting forever.
        if (il2cpp_is_vm_thread) {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!il2cpp_is_vm_thread(thread)) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    il2cpp_thread_detach(thread);
                    STARTUP_LOG("IL2CPP VM-thread registration timed out");
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        static thread_local bool logged = false;
        if (!logged) { STARTUP_LOG("IL2CPP thread registered with scoped detach support"); logged = true; }
        return true;
    }

    Il2CppThread *RuntimeThreadApi::Current() {
        return g_initialized && il2cpp_thread_current ? il2cpp_thread_current() : nullptr;
    }
    void *&RuntimeThreadApi::Owner() { static thread_local void *value = nullptr; return value; }
    bool RuntimeThreadApi::AttachReady() { return EnsureAttached(); }
    void RuntimeThreadApi::Detach(Il2CppThread *thread) { if (thread && il2cpp_thread_detach) il2cpp_thread_detach(thread); }
    std::recursive_mutex &RenderRuntimeMutex() { static auto *mutex = new std::recursive_mutex; return *mutex; }

    void Detach()
    {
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
        return il2cpp_domain_get ? il2cpp_domain_get() : nullptr;
    }

    Il2CppAssembly *GetAssembly(const char *name)
    {
        if (!name || !*name || !il2cpp_domain_assembly_open)
            return nullptr;
        auto *domain = GetDomain();
        if (!domain)
            return nullptr;
        auto result = il2cpp_domain_assembly_open(domain, name);
        if (!result && g_DoLog)
            LOGE("There's no assembly : %s", name);
        return result;
    }

    Il2CppImage *GetImage(Il2CppAssembly *assembly)
    {
        if (!assembly || !il2cpp_assembly_get_image)
            return nullptr;
        auto result = il2cpp_assembly_get_image(assembly);
        if (!result && g_DoLog)
            LOGE("GetImage return nullptr");
        return result;
    }

    Il2CppImage *GetCorlib()
    {
        return il2cpp_get_corlib ? il2cpp_get_corlib() : nullptr;
    }

    Il2CppImage *GetImage(const char *assemblyName)
    {
        return GetImage(GetAssembly(assemblyName));
    }

    Il2CppClass *GetClass(Il2CppImage *image, const char *name)
    {
        if (!g_initialized || !il2cpp_class_from_name || !image || !name || !*name)
            return nullptr;
        std::string nameStr = name;
        size_t dotIndex = nameStr.find_last_of('.');
        std::string classNamespace = (dotIndex == std::string::npos) ? "" : nameStr.substr(0, dotIndex);
        const std::string className = nameStr.substr(dotIndex + 1);
        auto result = il2cpp_class_from_name(image, classNamespace.c_str(), className.c_str());
        if (!result)
        {
            auto size = il2cpp_image_get_class_count(image);
            for (size_t i{0}; i < size; i++)
            {
                auto klass = il2cpp_image_get_class(image, i);
                if (!klass) continue;
                auto type = il2cpp_class_get_type(klass);
                const char* typeName = type ? il2cpp_type_get_name(type) : nullptr;
                if ((typeName && std::string(typeName) == nameStr) || klass->getFullName() == nameStr)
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
        if (!g_initialized || !klass || !methodName || !il2cpp_class_get_method_from_name)
            return nullptr;
        auto result = il2cpp_class_get_method_from_name(klass, methodName, argsCount);
        if (!result && g_DoLog)
            LOGE("There's no method : %s in %s", methodName, il2cpp_class_get_name(klass));
        return result;
    }

    Il2CppImage *GetClassImage(Il2CppClass *klass)
    {
        return il2cpp_class_get_image(klass);
    }

    FieldInfo *GetClassField(Il2CppClass *klass, const char *fieldName)
    {
        auto result = il2cpp_class_get_field_from_name(klass, fieldName);
        if (!result && g_DoLog)
            LOGE("There's no field : %s", fieldName);
        return result;
    }

    void GetFieldValue(Il2CppObject *object, FieldInfo *field, void *outValue)
    {
        il2cpp_field_get_value(object, field, outValue);
    }

    void SetFieldValue(Il2CppObject *object, FieldInfo *field, void *newValue)
    {
        il2cpp_field_set_value(object, field, newValue);
    }

    FieldInfo *GetClassFields(Il2CppClass *klass, void **iter)
    {
        return il2cpp_class_get_fields(klass, iter);
    }

    PropertyInfo *GetClassProperties(Il2CppClass *klass, void **iter)
    {
        return il2cpp_class_get_properties ? il2cpp_class_get_properties(klass, iter) : nullptr;
    }

    const char *GetPropertyName(PropertyInfo *prop)
    {
        return (prop && il2cpp_property_get_name) ? il2cpp_property_get_name(prop) : nullptr;
    }

    MethodInfo *GetPropertyGetMethod(PropertyInfo *prop)
    {
        return (prop && il2cpp_property_get_get_method) ? il2cpp_property_get_get_method(prop) : nullptr;
    }

    MethodInfo *GetPropertySetMethod(PropertyInfo *prop)
    {
        return (prop && il2cpp_property_get_set_method) ? il2cpp_property_get_set_method(prop) : nullptr;
    }

    void GetFieldStaticValue(FieldInfo *field, void *outValue)
    {
        il2cpp_field_static_get_value(field, outValue);
    }

    void SetFieldStaticValue(FieldInfo *field, void *outValue)
    {
        il2cpp_field_static_set_value(field, outValue);
    }

    Il2CppObject *GetFieldValueObject(Il2CppObject *object, FieldInfo *field)
    {
        return il2cpp_field_get_value_object(field, object);
    }

    void SetFieldValueObject(Il2CppObject *object, FieldInfo *field, Il2CppObject *newValue)
    {
        return il2cpp_field_set_value_object(object, field, newValue);
    }

    MethodInfo *GetClassMethods(Il2CppClass *klass, void **iter)
    {
        return il2cpp_class_get_methods(klass, iter);
    }

    int32_t GetClassSize(Il2CppClass *klass)
    {
        return il2cpp_class_instance_size(klass);
    }

    int32_t GetClassValueSize(Il2CppClass *klass)
    {
        return il2cpp_class_value_size(klass, NULL);
    }

    uint32_t GetObjectSize(Il2CppObject *object)
    {
        return il2cpp_object_get_size(object);
    }
    
    Il2CppObject *NewObject(Il2CppClass *klass)
    {
        return il2cpp_object_new(klass);
    }

    Il2CppClass *GetClassParent(Il2CppClass *klass)
    {
        return il2cpp_class_get_parent(klass);
    }

    Il2CppClass *GetObjectClass(Il2CppObject *object)
    {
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
        return il2cpp_method_get_param_count(method);
    }

    const char *GetMethodParamName(MethodInfo *method, uint32_t index)
    {
        return il2cpp_method_get_param_name(method, index);
    }

    std::vector<Il2CppClass *> GetClasses(Il2CppImage *image, const char *filter)
    {
        std::vector<Il2CppClass *> classes;
        if (!image || !il2cpp_image_get_class_count || !il2cpp_image_get_class)
            return classes;
        auto size = il2cpp_image_get_class_count(image);
        classes.reserve(size);
        for (size_t i{0}; i < size; i++)
        {
            auto klass = il2cpp_image_get_class(image, i);
            if (!klass)
                continue;
            if (!filter)
            {
                classes.push_back(klass);
                continue;
            }
            auto type = il2cpp_class_get_type ? il2cpp_class_get_type(klass) : nullptr;
            const char *typeName = (type && il2cpp_type_get_name) ? il2cpp_type_get_name(type) : nullptr;
            if (typeName && strstr(typeName, filter))
                classes.push_back(klass);
        }
        return classes;
    }

    const char *GetMethodName(MethodInfo *method)
    {
        return il2cpp_method_get_name(method);
    }

    const char *GetClassName(Il2CppClass *klass)
    {
        return il2cpp_class_get_name(klass);
    }

    const char *GetClassNamespace(Il2CppClass *klass)
    {
        return il2cpp_class_get_namespace(klass);
    }

    uintptr_t GetFieldOffset(FieldInfo *field)
    {
        return il2cpp_field_get_offset(field);
    }

    void forEachClass(Il2CppClass *klass, void *classesPtr)
    {
        if (!klass || !classesPtr) return;
        auto &classes = *static_cast<std::vector<Il2CppClass *> *>(classesPtr);
        classes.push_back(klass);
    }

    std::vector<Il2CppClass *> GetClasses()
    {
        std::vector<Il2CppClass *> classes;
        if (il2cpp_class_for_each)
            il2cpp_class_for_each(forEachClass, &classes);
        return classes;
    }

    std::unordered_map<Il2CppClass *, std::tuple<Il2CppClass **, size_t>> subClassesCache;
    const std::tuple<Il2CppClass **, size_t> &GetSubClasses(Il2CppClass *klass)
    {
        auto it = subClassesCache.find(klass);
        if (it != subClassesCache.end())
        {
            return it->second;
        }
        std::vector<Il2CppClass *> subClasses{};
        void *iter = nullptr;
        while (auto subKlass = il2cpp_class_get_nested_types(klass, &iter))
        {
            subClasses.push_back(subKlass);
        }
        subClassesCache.insert(std::make_pair(klass, std::make_tuple(subClasses.data(), subClasses.size())));
        return subClassesCache.at(klass);
    }

    Il2CppType *GetClassType(Il2CppClass *klass)
    {
        return il2cpp_class_get_type(klass);
    }

    bool GetClassIsGeneric(Il2CppClass *klass)
    {
        return il2cpp_class_is_generic(klass);
    }

    Il2CppClass *FindClass(const char *klassName)
    {
        if (!g_initialized || !il2cpp_domain_get || !klassName || !*klassName)
            return nullptr;
        static std::mutex sFindClassMtx;
        static std::unordered_map<std::string, Il2CppClass *> sFindClassCache;
        {
            std::lock_guard<std::mutex> lk(sFindClassMtx);
            auto it = sFindClassCache.find(klassName);
            if (it != sFindClassCache.end())
                return it->second;
        }
        auto images = GetImages();
        for (auto image : images)
        {
            auto klass = GetClass(image, klassName);
            if (klass)
            {
                std::lock_guard<std::mutex> lk(sFindClassMtx);
                sFindClassCache.emplace(klassName, klass);
                return klass;
            }
        }
        return nullptr;
    }

    Il2CppClass *GetClassFromSystemType(Il2CppReflectionType *type)
    {
        return il2cpp_class_from_system_type(type);
    }

    Il2CppType *GetBaseType(Il2CppClass *klass)
    {
        return il2cpp_class_enum_basetype(klass);
    }

    bool GetClassIsValueType(Il2CppClass *klass)
    {
        return il2cpp_class_is_valuetype(klass);
    }

    bool GetClassIsEnum(Il2CppClass *klass)
    {
        return il2cpp_class_is_enum(klass);
    }

    bool GetClassIsStatic(Il2CppClass *klass)
    {
        auto flags = il2cpp_class_get_flags(klass);
        return flags & TYPE_ATTRIBUTE_ABSTRACT && flags & TYPE_ATTRIBUTE_SEALED;
    }

    Il2CppType *GetMethodReturnType(MethodInfo *method)
    {
        return il2cpp_method_get_return_type(method);
    }

    Il2CppType *GetMethodParam(MethodInfo *method, uint32_t index)
    {
        return il2cpp_method_get_param(method, index);
    }

    bool GetIsMethodGeneric(MethodInfo *method)
    {
        return il2cpp_method_is_generic(method);
    }

    bool GetIsMethodInflated(MethodInfo *method)
    {
        return il2cpp_method_is_inflated(method);
    }

    bool GetIsMethodStatic(MethodInfo *method)
    {
        return !il2cpp_method_is_instance(method);
    }

    Il2CppReflectionMethod *GetMethodObject(MethodInfo *method, Il2CppClass *refclass)
    {
        return il2cpp_method_get_object(method, refclass);
    }

    MethodInfo *GetMethodFromReflection(Il2CppReflectionMethod *method)
    {
        return il2cpp_method_get_from_reflection(method);
    }

    uint32_t GetMethodGenericCount(MethodInfo *method)
    {
        auto obj = method->getObject();
        auto args = obj->invoke_method<Il2CppArray<Il2CppObject *> *>("GetGenericArguments");
        return args->length();
    }

    MethodInfo *FindMethod(const char *klassName, const char *methodName, size_t argsCount)
    {
        auto images = GetImages();
        for (auto image : images)
        {
            auto klass = GetClass(image, klassName);
            if (klass)
            {
                return GetClassMethod(klass, methodName, argsCount);
            }
        }
        return nullptr;
    }

    Il2CppClass *GetMethodClass(MethodInfo *method)
    {
        return il2cpp_method_get_class(method);
    }

    Il2CppClass *GetClassFromType(Il2CppType *type)
    {
        return il2cpp_class_from_type(type);
    }

    Il2CppClass *GetTypeClass(Il2CppType *type)
    {
        return il2cpp_type_get_class_or_element_class(type);
    }

    bool GetTypeIsPointer(Il2CppType *type)
    {
        return il2cpp_type_is_pointer_type(type);
    }

    bool GetTypeIsStatic(Il2CppType *type)
    {
        return il2cpp_type_is_static(type);
    }

    Il2CppType *GetFieldType(FieldInfo *field)
    {
        return il2cpp_field_get_type(field);
    }

    const char *GetFieldName(FieldInfo *field)
    {
        return il2cpp_field_get_name(field);
    }

    int GetFieldFlags(FieldInfo *field)
    {
        return il2cpp_field_get_flags(field);
    }

    const char *GetTypeName(Il2CppType *type)
    {
        return il2cpp_type_get_name(type);
    }

    Il2CppObject *GetTypeObject(Il2CppType *type)
    {
        return il2cpp_type_get_object(type);
    }

    const char *GetChars(Il2CppString *str)
    {
        return reinterpret_cast<const char *>(il2cpp_string_chars(str));
    }

    Il2CppString *NewString(const char *str)
    {
        return il2cpp_string_new(str);
    }

    const char *GetImageName(Il2CppImage *image)
    {
        return il2cpp_image_get_name(image);
    }

    size_t GetImageClassCount(Il2CppImage *image)
    {
        if (!image || !il2cpp_image_get_class_count)
            return 0;
        return il2cpp_image_get_class_count(image);
    }

    uint32_t GetArrayLength(_Il2CppArray *array)
    {
        return il2cpp_array_length(array);
    }

    _Il2CppArray *ArrayNew(Il2CppClass *elementTypeInfo, il2cpp_array_size_t length)
    {
        return il2cpp_array_new(elementTypeInfo, length);
    }

    Il2CppObject *GetBoxedValue(Il2CppClass *klass, void *value)
    {
        return il2cpp_value_box(klass, value);
    }

    void *GetUnboxedValue(Il2CppObject *object)
    {
        return il2cpp_object_unbox(object);
    }

    Il2CppObject *RuntimeInvoke(MethodInfo *method, void *obj, void **params, Il2CppException **exc)
    {
        return il2cpp_runtime_invoke(method, obj, params, exc);
    }

    Il2CppObject *RuntimeInvokeConvertArgs(MethodInfo *method, void *obj, Il2CppObject **params, int paramCount, Il2CppException **exception)
    {
        return il2cpp_runtime_invoke_convert_args(method, obj, params, paramCount, exception);
    }

    void *ResolveIcall(const char *name)
    {
        if (!name || !il2cpp_resolve_icall) return nullptr;
        return reinterpret_cast<void *>(il2cpp_resolve_icall(name));
    }

    namespace {
    std::recursive_mutex &CatalogMutex()
    {
        static auto *mtx = new std::recursive_mutex();
        return *mtx;
    }

    Il2CppAssembly **QueryDomainAssemblies(size_t &outSize)
    {
        outSize = 0;
        if (!il2cpp_domain_get_assemblies)
            return nullptr;
        auto *domain = GetDomain();
        if (!domain)
            return nullptr;
        return il2cpp_domain_get_assemblies(domain, &outSize);
    }
    } // namespace

    std::tuple<Il2CppAssembly **, size_t> assembliesCache{nullptr, 0};
    const std::tuple<Il2CppAssembly **, size_t> &GetAssemblies(bool refresh)
    {
        std::lock_guard<std::recursive_mutex> lock(CatalogMutex());
        size_t liveSize = 0;
        Il2CppAssembly **liveAsss = QueryDomainAssemblies(liveSize);
        const auto &[cachedPtr, cachedSize] = assembliesCache;
        if (refresh || cachedSize == 0 || liveSize != cachedSize || liveAsss != cachedPtr)
        {
            assembliesCache = std::make_tuple(liveAsss, liveSize);
        }
        return assembliesCache;
    }

    std::vector<Il2CppImage *> imagesCache;
    static Il2CppAssembly **gLastImagesAssPtr = nullptr;
    static size_t gLastImagesAssCount = 0;

    std::vector<Il2CppImage *> GetImages(bool refresh)
    {
        std::lock_guard<std::recursive_mutex> lock(CatalogMutex());
        size_t liveSize = 0;
        Il2CppAssembly **liveAsss = QueryDomainAssemblies(liveSize);
        const bool incompletePrev = imagesCache.size() < gLastImagesAssCount;
        if (refresh || imagesCache.empty() || incompletePrev ||
            liveAsss != gLastImagesAssPtr || liveSize != gLastImagesAssCount)
        {
            std::vector<Il2CppImage *> fresh;
            fresh.reserve(liveSize + 1);
            std::unordered_set<Il2CppImage *> seen;
            seen.reserve(liveSize + 1);
            auto appendImage = [&](Il2CppImage *img) {
                if (img && seen.insert(img).second)
                    fresh.push_back(img);
            };
            if (liveAsss && liveSize > 0)
            {
                for (size_t i = 0; i < liveSize; i++)
                {
                    if (!liveAsss[i])
                        continue;
                    appendImage(GetImage(liveAsss[i]));
                }
            }
            if (auto *corlib = GetCorlib())
                appendImage(corlib);
            imagesCache.swap(fresh);
            gLastImagesAssPtr = liveAsss;
            gLastImagesAssCount = liveSize;
            assembliesCache = std::make_tuple(liveAsss, liveSize);
        }
        return imagesCache;
    }

    size_t GetLiveAssemblyCount()
    {
        size_t liveSize = 0;
        (void)QueryDomainAssemblies(liveSize);
        return liveSize;
    }

    bool HasAssemblyCatalogChanged(Il2CppAssembly **&lastPtr, size_t &lastCount)
    {
        size_t liveSize = 0;
        Il2CppAssembly **livePtr = QueryDomainAssemblies(liveSize);
        if (livePtr != lastPtr || liveSize != lastCount)
        {
            lastPtr = livePtr;
            lastCount = liveSize;
            return true;
        }
        return false;
    }

    std::string GetDumpPath() {
        std::string packageName = GetPackageName();
        std::string archSuffix = (sizeof(void*) == 8) ? "_64bit" : "_32bit";
        std::string fileName = packageName + archSuffix + ".cs";
        return "/storage/emulated/0/Android/data/" + packageName + "/files/" + fileName;
    }

    bool IsDumperReady() {
        return g_initialized && il2cpp_image_get_class != nullptr;
    }

    std::string getUnityVersion()
    {
        if (!IsDumperReady()) return "N/A";
        static auto Application = FindClass("UnityEngine.Application");
        if (!Application) return "unknown_unity_version";
        static auto get_unityVersion = GetClassMethod(Application, "get_unityVersion", 0);
        if (!get_unityVersion) return "unknown_unity_version";
        
        auto unityVersion = (Il2CppString*)il2cpp_runtime_invoke(get_unityVersion, nullptr, nullptr, nullptr);
        if (unityVersion)
        {
            static auto str = unityVersion->to_string();
            return str;
        }
        else
        {
            LOGE("Failed to get unityVersion");
            return "unknown_unity_version";
        }
    }

    std::string getDataPath()
    {
        if (!IsDumperReady()) {
            std::string pkg = GetPackageName();
            return pkg.empty() ? std::string("/data/local/tmp") : ("/data/user/0/" + pkg + "/files");
        }
        static auto Application = FindClass("UnityEngine.Application");
        if (!Application) return "unknown_data_path";
        static auto get_persistentDataPath = GetClassMethod(Application, "get_persistentDataPath", 0);
        if (!get_persistentDataPath) return "unknown_data_path";
        
        auto dataPath = (Il2CppString*)il2cpp_runtime_invoke(get_persistentDataPath, nullptr, nullptr, nullptr);
        if (dataPath)
        {
            static auto str = dataPath->to_string();
            return str;
        }
        else
        {
            LOGE("Failed to get dataPath");
            return "unknown_data_path";
        }
    }

    std::string getPackageName()
    {
        if (!IsDumperReady()) {
            std::string pkg = GetPackageName();
            return pkg.empty() ? "unknown_package_name" : pkg;
        }
        static auto Application = FindClass("UnityEngine.Application");
        if (!Application) return "unknown_package_name";
        static auto get_identifier = GetClassMethod(Application, "get_identifier", 0);
        if (!get_identifier) return "unknown_package_name";
        
        auto identifier = (Il2CppString*)il2cpp_runtime_invoke(get_identifier, nullptr, nullptr, nullptr);
        if (identifier)
        {
            static auto str = identifier->to_string();
            return str;
        }
        else
        {
            LOGE("Failed to get packageName");
            return "unknown_package_name";
        }
    }

    std::string getGameVersion()
    {
        if (!IsDumperReady()) return "N/A";
        static auto Application = FindClass("UnityEngine.Application");
        if (!Application) return "unknown_game_version";
        static auto get_version = GetClassMethod(Application, "get_version", 0);
        if (!get_version) return "unknown_game_version";
        
        auto version = (Il2CppString*)il2cpp_runtime_invoke(get_version, nullptr, nullptr, nullptr);
        if (version)
        {
            static auto str = version->to_string();
            return str;
        }
        else
        {
            LOGE("Failed to get game version");
            return "unknown_game_version";
        }
    }

    bool Dump(ProgressCallback callback) {
        if (!g_initialized) {
            LOGE("Il2Cpp not initialized");
            return false;
        }

        if (!il2cpp_domain_get || !il2cpp_domain_get_assemblies) {
            LOGE("Required IL2CPP functions not available");
            return false;
        }

        Dl_info dlInfo;
        if (dladdr((void*)il2cpp_domain_get, &dlInfo)) {
            il2cpp_base = reinterpret_cast<uint64_t>(dlInfo.dli_fbase);
        }

        auto domain = il2cpp_domain_get();
        if (!domain) {
            LOGE("Failed to get IL2CPP domain");
            return false;
        }

        std::unique_lock<std::recursive_mutex> rtLock(RenderRuntimeMutex());
        RuntimeThreadLease rtLease;
        if (!rtLease) {
            LOGE("Failed to attach thread for IL2CPP dump");
            return false;
        }

        size_t size = 0;
        auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
        if (!assemblies || size == 0) {
            LOGE("No assemblies found");
            return false;
        }

        std::string outputPath = GetDumpPath();
        
        std::stringstream headerOutput;
        headerOutput << "// IL2CPP Dumped\n";
        headerOutput << "// Package: " << GetPackageName() << "\n";
        headerOutput << "// Date: " << __DATE__ << " " << __TIME__ << "\n\n";

        std::stringstream imageOutput;
        for (size_t i = 0; i < size; ++i) {
            Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
            imageOutput << "// Image " << i << ": " << il2cpp_image_get_name(image) << "\n";
        }

        std::vector<std::string> outputs;
        int totalClasses = 0;
        
        if (il2cpp_image_get_class) {
            for (size_t i = 0; i < size; ++i) {
                Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
                totalClasses += il2cpp_image_get_class_count(image);
            }
        }

        int processedClasses = 0;
        
        if (il2cpp_image_get_class) {
            for (size_t i = 0; i < size; ++i) {
                Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
                std::string imageName = il2cpp_image_get_name(image);
                
                if (callback) {
                    DumpProgress progress;
                    progress.currentAssembly = imageName;
                    progress.totalAssemblies = size;
                    progress.currentAssemblyIndex = i;
                    progress.totalClasses = totalClasses;
                    progress.currentClassIndex = processedClasses;
                    progress.progress = totalClasses > 0 ? (float)processedClasses / (float)totalClasses : 0.0f;
                    callback(progress);
                }
                
                uint32_t classCount = il2cpp_image_get_class_count(image);
                for (uint32_t j = 0; j < classCount; ++j) {
                    Il2CppClass* klass = il2cpp_image_get_class(image, j);
                    const Il2CppType* type = (const Il2CppType*)il2cpp_class_get_type((Il2CppClass*)klass);
                    std::string out = dump_type_cs((Il2CppType*)type);
                    outputs.push_back(out);
                    processedClasses++;
                }
            }
        }

        std::ofstream outStream(outputPath);
        if (!outStream.is_open()) {
            LOGE("Failed to open output file: %s", outputPath.c_str());
            return false;
        }

        outStream << headerOutput.str();
        outStream << imageOutput.str();
        
        auto count = outputs.size();
        for (size_t i = 0; i < count; ++i) {
            outStream << outputs[i];
        }
        
        outStream.close();
        
        if (callback) {
            DumpProgress progress;
            progress.progress = 1.0f;
            progress.currentClassIndex = totalClasses;
            progress.totalClasses = totalClasses;
            callback(progress);
        }
        
        LOGI("Dump completed: %s", outputPath.c_str());
        return true;
    }

    bool Dump(const std::string& outputPath, ProgressCallback callback) {
        if (!g_initialized) {
            LOGE("Il2Cpp not initialized");
            return false;
        }

        if (!il2cpp_domain_get || !il2cpp_domain_get_assemblies) {
            LOGE("Required IL2CPP functions not available");
            return false;
        }

        Dl_info dlInfo;
        if (dladdr((void*)il2cpp_domain_get, &dlInfo)) {
            il2cpp_base = reinterpret_cast<uint64_t>(dlInfo.dli_fbase);
        }

        auto domain = il2cpp_domain_get();
        if (!domain) {
            LOGE("Failed to get IL2CPP domain");
            return false;
        }

        std::unique_lock<std::recursive_mutex> rtLock(RenderRuntimeMutex());
        RuntimeThreadLease rtLease;
        if (!rtLease) {
            LOGE("Failed to attach thread for IL2CPP dump");
            return false;
        }

        size_t size = 0;
        auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
        if (!assemblies || size == 0) {
            LOGE("No assemblies found");
            return false;
        }

        std::stringstream headerOutput;
        headerOutput << "// IL2CPP Dumper\n";
        headerOutput << "// Package: " << GetPackageName() << "\n";
        headerOutput << "// Date: " << __DATE__ << " " << __TIME__ << "\n\n";

        std::stringstream imageOutput;
        for (size_t i = 0; i < size; ++i) {
            Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
            imageOutput << "// Image " << i << ": " << il2cpp_image_get_name(image) << "\n";
        }

        std::vector<std::string> outputs;
        int totalClasses = 0;
        
        if (il2cpp_image_get_class) {
            for (size_t i = 0; i < size; ++i) {
                Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
                totalClasses += il2cpp_image_get_class_count(image);
            }
        }

        int processedClasses = 0;
        
        if (il2cpp_image_get_class) {
            for (size_t i = 0; i < size; ++i) {
                Il2CppImage* image = il2cpp_assembly_get_image(assemblies[i]);
                std::string imageName = il2cpp_image_get_name(image);
                
                if (callback) {
                    DumpProgress progress;
                    progress.currentAssembly = imageName;
                    progress.totalAssemblies = size;
                    progress.currentAssemblyIndex = i;
                    progress.totalClasses = totalClasses;
                    progress.currentClassIndex = processedClasses;
                    progress.progress = totalClasses > 0 ? (float)processedClasses / (float)totalClasses : 0.0f;
                    callback(progress);
                }
                
                uint32_t classCount = il2cpp_image_get_class_count(image);
                for (uint32_t j = 0; j < classCount; ++j) {
                    Il2CppClass* klass = il2cpp_image_get_class(image, j);
                    const Il2CppType* type = (const Il2CppType*)il2cpp_class_get_type((Il2CppClass*)klass);
                    std::string out = dump_type_cs((Il2CppType*)type);
                    outputs.push_back(out);
                    processedClasses++;
                }
            }
        }

        std::ofstream outStream(outputPath);
        if (!outStream.is_open()) {
            LOGE("Failed to open output file: %s", outputPath.c_str());
            return false;
        }

        outStream << headerOutput.str();
        outStream << imageOutput.str();
        
        auto count = outputs.size();
        for (size_t i = 0; i < count; ++i) {
            outStream << outputs[i];
        }
        
        outStream.close();
        
        if (callback) {
            DumpProgress progress;
            progress.progress = 1.0f;
            progress.currentClassIndex = totalClasses;
            progress.totalClasses = totalClasses;
            callback(progress);
        }
        
        LOGI("Dump completed: %s", outputPath.c_str());
        return true;
    }

    bool DumpJson(const std::string& outputPath, ProgressCallback callback) {
        if (!g_initialized || !il2cpp_domain_get || !il2cpp_domain_get_assemblies || !il2cpp_image_get_class) {
            LOGE("Il2Cpp JSON dump unavailable");
            return false;
        }
        auto domain = il2cpp_domain_get();
        if (!domain) return false;
        std::unique_lock<std::recursive_mutex> rtLock(RenderRuntimeMutex());
        RuntimeThreadLease rtLease;
        if (!rtLease) return false;
        size_t size = 0;
        auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
        if (!assemblies || size == 0) return false;

        nlohmann::ordered_json root;
        root["package"] = GetPackageName();
        root["unityVersion"] = getUnityVersion();
        root["gameVersion"] = getGameVersion();
        root["il2cppBase"] = il2cpp_base;
        nlohmann::ordered_json imagesJson = nlohmann::ordered_json::array();
        nlohmann::ordered_json classesJson = nlohmann::ordered_json::array();

        int totalClasses = 0;
        for (size_t i = 0; i < size; ++i) {
            Il2CppImage *image = il2cpp_assembly_get_image(assemblies[i]);
            if (image) {
                totalClasses += il2cpp_image_get_class_count(image);
                imagesJson.push_back(il2cpp_image_get_name(image));
            }
        }
        root["assemblies"] = imagesJson;

        int processed = 0;
        for (size_t i = 0; i < size; ++i) {
            Il2CppImage *image = il2cpp_assembly_get_image(assemblies[i]);
            if (!image) continue;
            std::string imageName = il2cpp_image_get_name(image);
            uint32_t classCount = il2cpp_image_get_class_count(image);
            if (callback) {
                DumpProgress p{};
                p.currentAssembly = imageName;
                p.totalAssemblies = static_cast<int>(size);
                p.currentAssemblyIndex = static_cast<int>(i);
                p.totalClasses = totalClasses;
                p.currentClassIndex = processed;
                p.progress = totalClasses > 0 ? static_cast<float>(processed) / static_cast<float>(totalClasses) : 0.f;
                callback(p);
            }
            for (uint32_t j = 0; j < classCount; ++j) {
                Il2CppClass *klass = il2cpp_image_get_class(image, j);
                if (!klass) continue;
                nlohmann::ordered_json cls;
                cls["assembly"] = imageName;
                cls["namespace"] = il2cpp_class_get_namespace(klass) ? il2cpp_class_get_namespace(klass) : "";
                cls["name"] = il2cpp_class_get_name(klass) ? il2cpp_class_get_name(klass) : "";
                auto *parent = il2cpp_class_get_parent(klass);
                if (parent && il2cpp_class_get_name(parent)) {
                    const char *pns = il2cpp_class_get_namespace(parent);
                    cls["parent"] = (pns && *pns) ? (std::string(pns) + "." + il2cpp_class_get_name(parent)) : std::string(il2cpp_class_get_name(parent));
                }
                cls["flags"] = il2cpp_class_get_flags ? il2cpp_class_get_flags(klass) : 0;

                nlohmann::ordered_json fieldsJson = nlohmann::ordered_json::array();
                void *fiter = nullptr;
                while (auto *field = il2cpp_class_get_fields(klass, &fiter)) {
                    auto *ftype = il2cpp_field_get_type(field);
                    fieldsJson.push_back({
                        {"name", il2cpp_field_get_name(field) ? il2cpp_field_get_name(field) : ""},
                        {"type", ftype && il2cpp_type_get_name(ftype) ? il2cpp_type_get_name(ftype) : ""},
                        {"offset", il2cpp_field_get_offset(field)},
                        {"flags", il2cpp_field_get_flags(field)}
                    });
                }
                cls["fields"] = fieldsJson;

                nlohmann::ordered_json propsJson = nlohmann::ordered_json::array();
                void *piter = nullptr;
                if (il2cpp_class_get_properties) {
                    while (auto *prop = il2cpp_class_get_properties(klass, &piter)) {
                        auto *getM = il2cpp_property_get_get_method ? il2cpp_property_get_get_method(prop) : nullptr;
                        auto *setM = il2cpp_property_get_set_method ? il2cpp_property_get_set_method(prop) : nullptr;
                        const char *pname = il2cpp_property_get_name ? il2cpp_property_get_name(prop) : "";
                        propsJson.push_back({
                            {"name", pname ? pname : ""},
                            {"hasGet", getM != nullptr},
                            {"hasSet", setM != nullptr}
                        });
                    }
                }
                cls["properties"] = propsJson;

                nlohmann::ordered_json methodsJson = nlohmann::ordered_json::array();
                void *miter = nullptr;
                while (auto *m = il2cpp_class_get_methods(klass, &miter)) {
                    auto *rtype = il2cpp_method_get_return_type(m);
                    uint32_t mflags = 0;
                    uint32_t iflags = il2cpp_method_get_flags ? il2cpp_method_get_flags(m, &mflags) : 0;
                    (void)mflags;
                    uintptr_t va = reinterpret_cast<uintptr_t>(m->methodPointer);
                    uintptr_t rva = (va && il2cpp_base && va >= il2cpp_base) ? (va - il2cpp_base) : 0;
                    nlohmann::ordered_json paramsJson = nlohmann::ordered_json::array();
                    uint32_t pcount = il2cpp_method_get_param_count(m);
                    for (uint32_t p = 0; p < pcount; ++p) {
                        auto *pt = il2cpp_method_get_param(m, p);
                        const char *pn = il2cpp_method_get_param_name(m, p);
                        paramsJson.push_back({
                            {"name", pn ? pn : ("param" + std::to_string(p))},
                            {"type", pt && il2cpp_type_get_name(pt) ? il2cpp_type_get_name(pt) : ""}
                        });
                    }
                    methodsJson.push_back({
                        {"name", il2cpp_method_get_name(m) ? il2cpp_method_get_name(m) : ""},
                        {"returnType", rtype && il2cpp_type_get_name(rtype) ? il2cpp_type_get_name(rtype) : ""},
                        {"rva", rva},
                        {"flags", iflags},
                        {"params", paramsJson}
                    });
                }
                cls["methods"] = methodsJson;
                classesJson.push_back(std::move(cls));
                ++processed;
            }
        }
        root["classes"] = std::move(classesJson);

        std::string tmpPath = outputPath + ".tmp";
        std::ofstream outStream(tmpPath, std::ios::binary | std::ios::trunc);
        if (!outStream.is_open()) return false;
        outStream << root.dump(2);
        outStream.close();
        if (!outStream || rename(tmpPath.c_str(), outputPath.c_str()) != 0) {
            remove(tmpPath.c_str());
            return false;
        }
        if (callback) {
            DumpProgress p{};
            p.progress = 1.f;
            p.currentClassIndex = totalClasses;
            p.totalClasses = totalClasses;
            callback(p);
        }
        LOGI("JSON Dump completed: %s", outputPath.c_str());
        return true;
    }

    namespace GC
    {
        namespace {
        struct RetainedObjects {
            std::mutex mutex;
            std::map<Il2CppObject *, std::weak_ptr<Il2CppObject>> objects;
        };
        RetainedObjects &Retained() { static auto *value = new RetainedObjects; return *value; }
        }
        std::shared_ptr<Il2CppObject> TryRetainedObject(Il2CppObject *object) {
            if (!object) return {};
            auto &state = Retained();
            std::lock_guard<std::mutex> lock(state.mutex);
            auto found = state.objects.find(object);
            if (found == state.objects.end()) return {};
            auto owner = found->second.lock();
            if (!owner) state.objects.erase(found);
            return owner;
        }
        namespace {
        std::shared_ptr<Il2CppObject> PublishOwner(const std::shared_ptr<Il2CppObject> &owner) {
            std::shared_ptr<Il2CppObject> existing;
            {
                auto &state = Retained();
                std::lock_guard<std::mutex> lock(state.mutex);
                auto &slot = state.objects[owner.get()];
                existing = slot.lock();
                if (!existing) slot = owner;
            }
            return existing ? existing : owner;
        }
        std::shared_ptr<Il2CppObject> NewOwner(Il2CppObject *object) {
            auto handle = il2cpp_gchandle_new(object, false);
            if (!handle) throw std::runtime_error("Could not retain managed object.");
            return std::shared_ptr<Il2CppObject>(object, [handle](Il2CppObject *) { il2cpp_gchandle_free(handle); });
        }
        }
        void PruneRetained() {
            auto &state = Retained();
            std::lock_guard<std::mutex> lock(state.mutex);
            for (auto it = state.objects.begin(); it != state.objects.end();)
                if (it->second.expired()) it = state.objects.erase(it); else ++it;
        }
        size_t RetainedCount() {
            auto &state = Retained();
            std::lock_guard<std::mutex> lock(state.mutex);
            size_t alive = 0;
            for (auto it = state.objects.begin(); it != state.objects.end();) {
                if (it->second.expired()) it = state.objects.erase(it);
                else { ++alive; ++it; }
            }
            return alive;
        }
        void CollectHint() {
            PruneRetained();
            if (il2cpp_gc_collect_a_little) il2cpp_gc_collect_a_little();
            else if (il2cpp_gc_collect) il2cpp_gc_collect(0);
        }
        int64_t UsedHeapBytes() {
            return il2cpp_gc_get_used_size ? il2cpp_gc_get_used_size() : 0;
        }
        int64_t TotalHeapBytes() {
            return il2cpp_gc_get_heap_size ? il2cpp_gc_get_heap_size() : 0;
        }
        std::shared_ptr<Il2CppObject> RetainObject(Il2CppObject *object) {
            if (!object) return {};
            if (auto owner = TryRetainedObject(object)) return owner;
            if (!il2cpp_gchandle_new || !il2cpp_gchandle_free) throw std::runtime_error("GC handle APIs unavailable.");
            return PublishOwner(NewOwner(object));
        }
        ObjectSnapshot FindObjectsSnapshot(Il2CppClass *klass, size_t limit)
        {
            if (!klass || !EnsureAttached()) throw std::runtime_error("Object finder could not attach to IL2CPP.");
            if (!il2cpp_gchandle_new || !il2cpp_gchandle_free || !il2cpp_unity_liveness_calculation_from_statics)
                throw std::runtime_error("Liveness or GC-handle APIs unavailable.");
            constexpr size_t kStackCap = 4096;
            constexpr size_t kMaxOverflowCap = (1u << 20); // 1,048,576 pointers = 8 MiB virtual
            struct OverflowGuard {
                Il2CppObject **ptr = nullptr;
                size_t bytes = 0;
                ~OverflowGuard() {
                    if (ptr && bytes > 0) munmap(ptr, bytes);
                }
            } overflowGuard;
            struct Capture {
                ObjectSnapshot snapshot;
                Detail::RawObjectBatch<Il2CppObject, kStackCap> batch;
                Il2CppObject **overflow = nullptr;
                size_t overflowCap = 0;
                size_t overflowSize = 0;
                size_t limit = 0;
                size_t totalCaptured = 0;
            } capture;
            capture.limit = limit;
            if (limit == 0 || limit > kStackCap) {
                capture.overflowCap = (limit == 0) ? kMaxOverflowCap : std::min<size_t>(limit - kStackCap, kMaxOverflowCap);
                size_t bytes = capture.overflowCap * sizeof(Il2CppObject *);
                void *mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (mapped == MAP_FAILED) throw std::runtime_error("Object overflow buffer allocation failed.");
                overflowGuard.ptr = static_cast<Il2CppObject **>(mapped);
                overflowGuard.bytes = bytes;
                capture.overflow = overflowGuard.ptr;
            }
            auto visit = [](Il2CppObject **objects, int count, void *data) {
                auto &capture = *static_cast<Capture *>(data);
                if (!objects || count <= 0) return;
                for (int i = 0; i < count; ++i) {
                    if (!objects[i]) continue;
                    if (capture.limit > 0 && capture.totalCaptured >= capture.limit) {
                        capture.snapshot.truncated = true;
                        return;
                    }
                    if (capture.batch.size < kStackCap) {
                        capture.batch.objects[capture.batch.size++] = objects[i];
                        ++capture.totalCaptured;
                    } else if (capture.overflow && capture.overflowSize < capture.overflowCap) {
                        capture.overflow[capture.overflowSize++] = objects[i];
                        ++capture.totalCaptured;
                    } else {
                        capture.snapshot.truncated = true;
                        return;
                    }
                }
            };
            auto reallocate = [](void *pointer, size_t bytes, void *) -> void * {
                if (!bytes) { std::free(pointer); return nullptr; }
                return std::realloc(pointer, bytes);
            };
            auto worldChanged = []() {};
            void *state = nullptr;
            bool legacy = il2cpp_unity_liveness_calculation_begin && il2cpp_unity_liveness_calculation_end;
            bool stopped = false;
            auto finish = [&] {
                if (legacy) {
                    if (state) { auto value = state; state = nullptr; il2cpp_unity_liveness_calculation_end(value); }
                } else {
                    if (stopped) { stopped = false; il2cpp_start_gc_world(); }
                    if (state) { auto value = state; state = nullptr; il2cpp_unity_liveness_free_struct(value); }
                }
            };
            STARTUP_LOG("GC037 traversal begin class=%s thread=%ld", GetClassName(klass), static_cast<long>(gettid()));
            try {
                if (legacy) {
                    capture.snapshot.backend = "legacy begin/end";
                    state = il2cpp_unity_liveness_calculation_begin(klass, 0, visit, &capture, worldChanged, worldChanged);
                    if (!state) throw std::runtime_error("Legacy liveness allocation failed.");
                    il2cpp_unity_liveness_calculation_from_statics(state);
                } else {
                    if (!il2cpp_unity_liveness_allocate_struct || !il2cpp_unity_liveness_finalize ||
                        !il2cpp_unity_liveness_free_struct || !il2cpp_stop_gc_world || !il2cpp_start_gc_world)
                        throw std::runtime_error("No supported Unity liveness API set is available.");
                    capture.snapshot.backend = "modern allocate/finalize";
                    il2cpp_stop_gc_world(); stopped = true;
                    state = il2cpp_unity_liveness_allocate_struct(klass, 0, visit, &capture, reallocate);
                    if (!state) throw std::runtime_error("Modern liveness allocation failed.");
                    il2cpp_unity_liveness_calculation_from_statics(state);
                    il2cpp_unity_liveness_finalize(state);
                }
                finish();
            } catch (...) { finish(); throw; }
            STARTUP_LOG("GC037 world resumed class=%s captured=%zu", GetClassName(klass), capture.totalCaptured);
            // The raw pointer arrays hold candidates until pinning completes right below.
            // Do not allocate GC handles or take registry locks in the traversal callback.
            PruneRetained();
            capture.snapshot.objects.reserve(capture.batch.size + capture.overflowSize);
            for (unsigned i = 0; i < capture.batch.size; ++i)
                capture.snapshot.objects.push_back(RetainObject(capture.batch.objects[i]));
            for (size_t i = 0; i < capture.overflowSize; ++i)
                capture.snapshot.objects.push_back(RetainObject(capture.overflow[i]));
            STARTUP_LOG("Object scan class=%s backend=%s count=%zu truncated=%d", GetClassName(klass),
                        capture.snapshot.backend.c_str(), capture.snapshot.objects.size(), capture.snapshot.truncated);
            return std::move(capture.snapshot);
        }
        ObjectSnapshot FindObjectsForTypeSnapshot(Il2CppClass *klass, size_t limit) {
            if (!klass || !EnsureAttached()) throw std::runtime_error("Object search could not attach to IL2CPP.");
            if (!il2cpp_class_is_interface) throw std::runtime_error("Interface metadata API unavailable.");
            bool isInterface = il2cpp_class_is_interface(klass);
            if (!isInterface) return FindObjectsSnapshot(klass, limit);
            if (!il2cpp_class_is_assignable_from) throw std::runtime_error("Interface assignability API unavailable.");
            ObjectSnapshot result;
            result.backend = "interface aggregate";
            size_t searched = 0;
            auto enumerate = [&](auto visit) {
                std::set<Il2CppClass *> seen;
                for (auto image : GetImages()) for (auto candidate : image->getClasses())
                    if (seen.insert(candidate).second && !visit(candidate)) return;
            };
            Detail::VisitSearchClasses(klass, true, enumerate,
                [](auto requested, auto candidate) { return il2cpp_class_is_assignable_from(requested, candidate); },
                [&](auto candidate) {
                    if (limit > 0 && result.objects.size() >= limit) { result.truncated = true; return false; }
                    STARTUP_LOG("Interface scan requested=%s candidate=%s index=%zu", GetClassName(klass), GetClassName(candidate), searched);
                    size_t remaining = (limit == 0) ? 0 : (limit - result.objects.size());
                    auto part = FindObjectsSnapshot(candidate, remaining);
                    if (!searched++) result.backend += " / " + part.backend;
                    result.objects.insert(result.objects.end(), part.objects.begin(), part.objects.end());
                    result.truncated = result.truncated || part.truncated;
                    if (limit > 0 && result.objects.size() >= limit) return false;
                    return !part.truncated;
                });
            STARTUP_LOG("Object scan class=%s backend=%s classes=%zu count=%zu truncated=%d", GetClassName(klass),
                        result.backend.c_str(), searched, result.objects.size(), result.truncated);
            return result;
        }
        ObjectSnapshot FindUnityObjectsSnapshot(Il2CppClass *klass, size_t limit)
        {
            ObjectSnapshot snapshot;
            snapshot.backend = "unity FindObjectsOfTypeAll";
            if (!klass || !EnsureAttached()) throw std::runtime_error("Object finder could not attach to IL2CPP.");
            auto resources = FindClass("UnityEngine.Resources");
            MethodInfo *method = nullptr;
            void *iter = nullptr;
            if (resources)
                while (auto candidate = GetClassMethods(resources, &iter))
                    if (std::string(GetMethodName(candidate)) == "FindObjectsOfTypeAll" &&
                        GetMethodParamCount(candidate) == 1 && !GetIsMethodGeneric(candidate))
                    {
                        method = candidate;
                        break;
                    }
            if (!method) throw std::runtime_error("Unity Resources.FindObjectsOfTypeAll unavailable.");
            void *params[] = {GetTypeObject(GetClassType(klass))};
            Il2CppException *exception = nullptr;
            auto result = RuntimeInvoke(method, nullptr, params, &exception);
            if (exception) throw std::runtime_error("Unity object lookup raised a managed exception.");
            auto array = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(result);
            if (!array) return snapshot;
            auto data = reinterpret_cast<Il2CppObject **>(reinterpret_cast<unsigned char *>(array) + sizeof(_Il2CppArray));
            size_t count = array->length();
            snapshot.truncated = (limit > 0 && count > limit);
            if (limit > 0 && count > limit) count = limit;
            PruneRetained();
            for (size_t i = 0; i < count; ++i)
                if (data[i]) snapshot.objects.push_back(RetainObject(data[i]));
            STARTUP_LOG("Object scan class=%s backend=%s count=%zu truncated=%d", GetClassName(klass),
                        snapshot.backend.c_str(), snapshot.objects.size(), snapshot.truncated);
            return snapshot;
        }
        StringSnapshot FindStringsSnapshot(const std::string &needle, bool caseSensitive, bool hideEmpty,
                                           bool uniqueText, bool writableOnly, bool scanSceneRoots,
                                           size_t maxResults, size_t scanLimit,
                                           const std::vector<Il2CppObject *> &priorityRoots)
        {
            StringSnapshot result;
            if (!EnsureAttached()) throw std::runtime_error("String finder could not attach to IL2CPP.");
            if (!il2cpp_gchandle_new || !il2cpp_gchandle_free || !il2cpp_unity_liveness_calculation_from_statics ||
                !il2cpp_string_length || !il2cpp_string_chars || !il2cpp_object_get_class)
                throw std::runtime_error("String / liveness / GC-handle APIs unavailable.");

            auto *StringKlass = FindClass("System.String");
            if (!StringKlass) throw std::runtime_error("System.String class not found.");
            auto *ObjectKlass = FindClass("System.Object");
            if (!ObjectKlass) throw std::runtime_error("System.Object class not found.");
            STARTUP_LOG("Strings: collecting live roots");

            // Collect live Unity script/data object roots before pausing the GC world (bounded to prevent RAM spikes).
            std::vector<std::shared_ptr<Il2CppObject>> sceneRoots;
            if (scanSceneRoots && il2cpp_unity_liveness_calculation_from_root)
            {
                auto appendRoots = [&](const char *className, size_t rootCap) {
                    try {
                        if (auto *rootCls = FindClass(className)) {
                            auto snap = FindUnityObjectsSnapshot(rootCls, rootCap);
                            for (auto &obj : snap.objects) {
                                if (obj) sceneRoots.push_back(std::move(obj));
                            }
                        }
                    } catch (...) {}
                };
                appendRoots("TMPro.TMP_Text", 2048);
                appendRoots("UnityEngine.UI.Text", 1024);
                appendRoots("UnityEngine.MonoBehaviour", 4096);
                appendRoots("UnityEngine.ScriptableObject", 512);
            }

            struct Capture {
                Il2CppClass *stringKlass = nullptr;
                std::vector<Il2CppObject *> raw;
                size_t limit = 65536;
                bool truncated = false;
            } cap;
            cap.stringKlass = StringKlass;
            cap.limit = std::clamp<size_t>(scanLimit, 256, 131072);
            cap.raw.reserve(cap.limit);

            auto visit = [](Il2CppObject **objects, int count, void *data) {
                auto &c = *static_cast<Capture *>(data);
                if (!objects || count <= 0) return;
                for (int i = 0; i < count; ++i) {
                    Il2CppObject *obj = objects[i];
                    if (!obj) continue;
                    if (c.raw.size() >= c.limit) { c.truncated = true; return; }
                    c.raw.push_back(obj);
                }
            };
            auto reallocate = [](void *pointer, size_t bytes, void *) -> void * {
                if (!bytes) { std::free(pointer); return nullptr; }
                return std::realloc(pointer, bytes);
            };
            auto worldChanged = []() {};

            // Keep GC paused briefly across finish -> filtering so raw string pointers cannot be collected before RetainObject.
            struct GcDisableGuard {
                bool reenable = false;
                GcDisableGuard() {
                    if (il2cpp_gc_disable && il2cpp_gc_enable && (!il2cpp_gc_is_disabled || !il2cpp_gc_is_disabled())) {
                        il2cpp_gc_disable();
                        reenable = true;
                    }
                }
                ~GcDisableGuard() {
                    if (reenable && il2cpp_gc_enable) il2cpp_gc_enable();
                }
            } gcGuard;

            void *state = nullptr;
            bool legacy = il2cpp_unity_liveness_calculation_begin && il2cpp_unity_liveness_calculation_end;
            bool stopped = false;
            auto finish = [&] {
                if (legacy) {
                    if (state) { auto value = state; state = nullptr; il2cpp_unity_liveness_calculation_end(value); }
                } else {
                    if (stopped) { stopped = false; il2cpp_start_gc_world(); }
                    if (state) { auto value = state; state = nullptr; il2cpp_unity_liveness_free_struct(value); }
                }
            };

            try {
                if (legacy) {
                    result.backend = sceneRoots.empty() ? "statics" : "statics + scene roots";
                    state = il2cpp_unity_liveness_calculation_begin(ObjectKlass, 0, visit, &cap, worldChanged, worldChanged);
                    if (!state) throw std::runtime_error("Legacy liveness allocation failed.");
                    il2cpp_unity_liveness_calculation_from_statics(state);
                    for (const auto &root : sceneRoots) {
                        if (cap.truncated) break;
                        il2cpp_unity_liveness_calculation_from_root(root.get(), state);
                    }
                } else {
                    if (!il2cpp_unity_liveness_allocate_struct || !il2cpp_unity_liveness_finalize ||
                        !il2cpp_unity_liveness_free_struct || !il2cpp_stop_gc_world || !il2cpp_start_gc_world)
                        throw std::runtime_error("No supported Unity liveness API set is available.");
                    result.backend = sceneRoots.empty() ? "statics" : "statics + scene roots";
                    il2cpp_stop_gc_world(); stopped = true;
                    // Some Unity builds dereference a null filter class.
                    state = il2cpp_unity_liveness_allocate_struct(ObjectKlass, 0, visit, &cap, reallocate);
                    if (!state) throw std::runtime_error("Modern liveness allocation failed.");
                    il2cpp_unity_liveness_calculation_from_statics(state);
                    for (const auto &root : sceneRoots) {
                        if (cap.truncated) break;
                        il2cpp_unity_liveness_calculation_from_root(root.get(), state);
                    }
                    il2cpp_unity_liveness_finalize(state);
                }
                finish();
            } catch (...) { finish(); throw; }

            STARTUP_LOG("Strings: traversing references on %zu live objects", cap.raw.size());
            // Unity liveness omits leaf objects without managed references,
            // including System.String. Walk typed reference fields/arrays on its
            // live objects instead of filtering the liveness callback to strings.
            // No property getters or game methods are invoked by this traversal.
            // Prioritize UI/scene roots. The static heap can exhaust the visit
            // budget on asset/localization objects before reaching visible text.
            std::vector<Il2CppObject *> liveObjects = std::move(cap.raw);
            std::unordered_set<Il2CppObject *> visited;
            std::unordered_set<Il2CppClass *> visitedStatics;
            std::unordered_map<Il2CppClass *, std::vector<FieldInfo *>> referenceFields;
            cap.raw.clear();
            cap.raw.reserve(cap.limit);
            auto hasReferences = [](Il2CppClass *cls) {
                return cls && (!il2cpp_class_is_valuetype(cls) ||
                    (il2cpp_class_has_references && il2cpp_class_has_references(cls)));
            };
            // Callback objects may repeat. Mark each only when processing so
            // initial roots do not suppress discovery of their children.
            std::unordered_set<Il2CppObject *> processed;
            auto traverse = [&](std::vector<Il2CppObject *> &queue, size_t budget) {
                auto enqueue = [&](Il2CppObject *obj) {
                    if (!obj || !visited.insert(obj).second) return;
                    if (il2cpp_object_get_class(obj) == StringKlass) {
                        if (cap.raw.size() < cap.limit) cap.raw.push_back(obj);
                        else cap.truncated = true;
                    } else if (queue.size() < cap.limit * 2) queue.push_back(obj);
                    else cap.truncated = true;
                };
                size_t done = 0;
                for (size_t q = 0; q < queue.size(); ++q) {
                    if (done >= budget) { cap.truncated = true; break; }
                    auto *obj = queue[q];
                    if (!obj || !processed.insert(obj).second) continue;
                    ++done;
                    auto *cls = il2cpp_object_get_class(obj);
                    if (cls == StringKlass) { enqueue(obj); continue; }
                    if (il2cpp_class_get_rank && il2cpp_class_get_rank(cls) > 0) {
                        auto *element = il2cpp_class_get_element_class(cls);
                        if (!hasReferences(element)) continue;
                        auto *array = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(obj);
                        size_t count = il2cpp_array_length(array);
                        size_t bounded = std::min(count, cap.limit);
                        if (count > bounded) cap.truncated = true;
                        bool valueType = il2cpp_class_is_valuetype(element);
                        int stride = valueType ? il2cpp_array_element_size(cls) : sizeof(void *);
                        if (stride <= 0) continue;
                        auto *data = reinterpret_cast<unsigned char *>(array->data);
                        for (size_t i = 0; i < bounded; ++i) {
                            Il2CppObject *child = nullptr;
                            if (valueType) child = il2cpp_value_box(element, data + i * stride);
                            else std::memcpy(&child, data + i * stride, sizeof(child));
                            enqueue(child);
                        }
                        continue;
                    }
                    auto found = referenceFields.find(cls);
                    if (found == referenceFields.end()) {
                        std::vector<FieldInfo *> fields;
                        for (auto *base = cls; base; base = GetClassParent(base)) {
                            void *iter = nullptr;
                            while (auto *field = GetClassFields(base, &iter)) {
                                if (GetFieldFlags(field) & 0x40) continue; // literal
                                if (static_cast<intptr_t>(GetFieldOffset(field)) < 0) continue; // thread static
                                auto *type = GetFieldType(field);
                                int kind = il2cpp_type_get_type(type);
                                if (kind != IL2CPP_TYPE_STRING && kind != IL2CPP_TYPE_CLASS &&
                                    kind != IL2CPP_TYPE_OBJECT && kind != IL2CPP_TYPE_SZARRAY &&
                                    kind != IL2CPP_TYPE_ARRAY && kind != IL2CPP_TYPE_GENERICINST &&
                                    kind != IL2CPP_TYPE_VALUETYPE) continue;
                                if (hasReferences(il2cpp_class_from_type(type))) fields.push_back(field);
                            }
                        }
                        found = referenceFields.emplace(cls, std::move(fields)).first;
                    }
                    bool readStatics = visitedStatics.insert(cls).second;
                    for (auto *field : found->second) {
                        bool isStatic = (GetFieldFlags(field) & 0x10) != 0;
                        if (isStatic && !readStatics) continue;
                        // Boxing preserves reference-valued structs (dictionary
                        // entries, tuples); primitive/pointer fields are excluded.
                        enqueue(GetFieldValueObject(isStatic ? nullptr : obj, field));
                    }
                }
            };
            // BFS appends children at the queue tail, so caller roots need their
            // own traversal phase and budget instead of a head seed.
            std::vector<Il2CppObject *> prioQueue(priorityRoots.begin(), priorityRoots.end());
            traverse(prioQueue, cap.limit);
            std::vector<Il2CppObject *> queue;
            queue.reserve(sceneRoots.size() + liveObjects.size());
            for (const auto &root : sceneRoots) queue.push_back(root.get());
            queue.insert(queue.end(), liveObjects.begin(), liveObjects.end());
            traverse(queue, cap.limit);
            // Release traversal scratch containers & scene-root GC handles immediately before string filtering.
            sceneRoots.clear(); sceneRoots.shrink_to_fit();
            queue.clear(); queue.shrink_to_fit();
            liveObjects.clear(); liveObjects.shrink_to_fit();
            visited.clear();
            processed.clear();
            referenceFields.clear();
            PruneRetained();
            result.backend += " + reference fields/arrays";
            STARTUP_LOG("Strings: captured %zu string references", cap.raw.size());

            // Load writable regions once from /proc/self/maps to classify [RW] vs [RO] without per-row syscalls.
            struct MemRange { uintptr_t lo, hi; };
            std::vector<MemRange> writableRanges;
            {
                std::ifstream maps("/proc/self/maps");
                std::string line;
                while (std::getline(maps, line)) {
                    unsigned long long lo = 0, hi = 0;
                    char perms[8]{};
                    if (sscanf(line.c_str(), "%llx-%llx %7s", &lo, &hi, perms) == 3 && perms[0] == 'r' && perms[1] == 'w')
                        writableRanges.push_back({static_cast<uintptr_t>(lo), static_cast<uintptr_t>(hi)});
                }
            }
            auto isRangeWritable = [&writableRanges](const void *addr, size_t len) -> bool {
                if (!addr || !len) return false;
                uintptr_t s = reinterpret_cast<uintptr_t>(addr);
                uintptr_t e = s + len;
                if (e < s) return false;
                for (const auto &r : writableRanges)
                    if (s >= r.lo && e <= r.hi) return true;
                return false;
            };

            auto toLowerStr = [](std::string s) {
                for (auto &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return s;
            };

            std::string normalizedNeedle = caseSensitive ? needle : toLowerStr(needle);
            std::unordered_set<uintptr_t> seenPtrs;
            seenPtrs.reserve(cap.raw.size());
            std::unordered_map<std::string, size_t> seenTextIdx;
            if (uniqueText) seenTextIdx.reserve(cap.raw.size());

            PruneRetained();
            result.rawVisited = cap.raw.size();
            result.truncated = cap.truncated;

            for (Il2CppObject *obj : cap.raw) {
                uintptr_t ptr = reinterpret_cast<uintptr_t>(obj);
                if (!seenPtrs.insert(ptr).second) continue;
                if (il2cpp_object_get_class(obj) != StringKlass) continue;
                auto *s = reinterpret_cast<Il2CppString *>(obj);
                int32_t u16Len = il2cpp_string_length(s);
                if (u16Len < 0 || u16Len > 65536) continue;
                const char *chars = GetChars(s);
                if (!chars) continue;
                if (hideEmpty && u16Len == 0) continue;

                std::string text = s->to_string();
                ++result.uniqueStrings;

                bool matched = normalizedNeedle.empty();
                if (!matched) {
                    std::string hay = caseSensitive ? text : toLowerStr(text);
                    matched = (hay.find(normalizedNeedle) != std::string::npos);
                }
                if (!matched) continue;

                const void *lenPtr = reinterpret_cast<const int32_t *>(reinterpret_cast<const char16_t *>(chars)) - 1;
                size_t spanBytes = sizeof(int32_t) + (static_cast<size_t>(u16Len) + 1) * sizeof(char16_t);
                bool canWrite = isRangeWritable(lenPtr, spanBytes);
                if (writableOnly && !canWrite) continue;

                if (uniqueText) {
                    auto it = seenTextIdx.find(text);
                    if (it != seenTextIdx.end()) {
                        // Prefer upgrading a read-only copy to a writable heap instance when found later.
                        auto &existing = result.entries[it->second];
                        if (!existing.writable && canWrite) {
                            existing.owner = RetainObject(obj);
                            existing.object = obj;
                            existing.maxU16Len = u16Len;
                            existing.writable = true;
                        }
                        continue;
                    }
                    if (result.entries.size() >= maxResults) { result.truncated = true; continue; }
                    seenTextIdx[text] = result.entries.size();
                    result.entries.push_back({RetainObject(obj), obj, std::move(text), u16Len, canWrite});
                } else {
                    if (result.entries.size() >= maxResults) { result.truncated = true; break; }
                    result.entries.push_back({RetainObject(obj), obj, std::move(text), u16Len, canWrite});
                }
            }
            return result;
        }
        std::vector<Il2CppObject *> FindObjects(Il2CppClass *klass)
        {
            auto snapshot = FindObjectsForTypeSnapshot(klass, 0);
            std::vector<Il2CppObject *> objects;
            for (const auto &object : snapshot.objects) objects.push_back(object.get());
            return objects;
        }

        void KeepAlive(Il2CppObject *object)
        {
            static auto SystemGC = FindClass("System.GC");
            if (SystemGC) {
                auto keepAlive = GetClassMethod(SystemGC, "KeepAlive", 1);
                if (keepAlive) {
                    void* params[] = { object };
                    il2cpp_runtime_invoke(keepAlive, nullptr, params, nullptr);
                }
            }
        }
    } // namespace GC

} // namespace Il2cpp
