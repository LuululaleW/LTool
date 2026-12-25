// app/src/main/jni/NetworkManagerMain.cpp
// C++17 / Standalone non-root libNetworkManager.so / Wasteland Story 27.01.17 ARM64
// Zero LibTool UI — standalone floating "Wasteland Story Menu by Maxleverup2"
// Editions (compile-time stripped):
//   WS_EDITION=0 (Free)      : Click | Setting
//   WS_EDITION=1 (Supporter) : Click | Switch | Backup | Setting
//   WS_EDITION=2 (VIP)       : Click | Switch | DropList | Backup | Setting (pure VIP, NO M.A.X)
//   WS_EDITION=3 (Dev)       : Click | Switch | DropList | Backup | M.A.X | Setting
#ifndef WS_EDITION
#define WS_EDITION 3
#endif
#define WS_HAS_SWITCH     (WS_EDITION >= 1)
#define WS_HAS_BACKUP     (WS_EDITION >= 1)
#define WS_HAS_DROPLIST   (WS_EDITION >= 2)
#define WS_HAS_PROJECTMAX (WS_EDITION >= 3)

#include "Dobby/include/dobby.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/xdl/include/xdl.h"
#include "Includes/CrashLogger.h"
#include "Includes/Logger.h"
#include "Includes/StartupLog.h"
#include "Includes/Utils.h"
#include "Menu/ImGui.h"
#include "Menu/SurfaceOverlay.h"
#include "Tool/AI/Internal.h"
#include "Tool/ImageTools.h"
#include "Tool/Keyboard.h"
#include "Tool/ReferenceFeatures.h"
#include "Tool/Unity.h"
#include "imgui/imgui.h"
#include "json/json.hpp"

#include <GLES3/gl3.h>
#include <algorithm>
#include <android/log.h>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <fstream>
#include <functional>
#include <jni.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <random>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject *(*il2cpp_gchandle_get_target)(Il2CppGCHandle);

JavaVM *g_vm = nullptr;

namespace
{
std::atomic<JavaVM *> gStartupVM{nullptr};
std::atomic<bool> gIl2cppReady{false};
std::atomic<bool> gMainDispatcherInstalled{false};
std::atomic<bool> gIl2cppRetryPending{false};
std::atomic<bool> gIl2CppInitHookInstalled{false};
std::atomic<bool> gIl2CppInitCompleted{false};
std::string gPrivateDir;

using Il2CppInitFn = int32_t (*)(const char *);
using Il2CppInitUtf16Fn = int32_t (*)(const uint16_t *);
Il2CppInitFn gOrigIl2CppInit = nullptr;
Il2CppInitUtf16Fn gOrigIl2CppInitUtf16 = nullptr;
void BootstrapIl2CppOnUnityMain();

int32_t Hook_Il2CppInit(const char *domainName)
{
    CrashLogger::Step("[STEP 08A] Native: il2cpp_init() entered on UnityMain");
    int32_t rc = gOrigIl2CppInit ? gOrigIl2CppInit(domainName) : 0;
    gIl2CppInitCompleted.store(true, std::memory_order_release);
    CrashLogger::Step("[STEP 08B] Native: il2cpp_init() completed on UnityMain");
    BootstrapIl2CppOnUnityMain();
    return rc;
}

int32_t Hook_Il2CppInitUtf16(const uint16_t *domainName)
{
    CrashLogger::Step("[STEP 08A] Native: il2cpp_init_utf16() entered on UnityMain");
    int32_t rc = gOrigIl2CppInitUtf16 ? gOrigIl2CppInitUtf16(domainName) : 0;
    gIl2CppInitCompleted.store(true, std::memory_order_release);
    CrashLogger::Step("[STEP 08B] Native: il2cpp_init_utf16() completed on UnityMain");
    BootstrapIl2CppOnUnityMain();
    return rc;
}

void InstallEarlyIl2CppInitHook()
{
    if (gIl2CppInitHookInstalled.load(std::memory_order_acquire))
        return;
    bool viaDlopen = false;
    void *handle = xdl_open("libil2cpp.so", 0);
    if (!handle)
    {
        handle = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
        if (handle)
            viaDlopen = true;
    }
    if (!handle)
        return;

    auto resolve = [&](const char *symName) -> void * {
        if (viaDlopen)
            return dlsym(handle, symName);
        void *s = xdl_sym(handle, symName, nullptr);
        if (!s)
            s = xdl_dsym(handle, symName, nullptr);
        return s;
    };

    void *pInit = resolve("il2cpp_init");
    void *pInit16 = resolve("il2cpp_init_utf16");
    if (viaDlopen)
        dlclose(handle);
    else
        xdl_close(handle);

    int hooked = 0;
    if (pInit && DobbyHook(pInit, reinterpret_cast<void *>(Hook_Il2CppInit), reinterpret_cast<void **>(&gOrigIl2CppInit)) == 0)
        ++hooked;
    if (pInit16 && DobbyHook(pInit16, reinterpret_cast<void *>(Hook_Il2CppInitUtf16), reinterpret_cast<void **>(&gOrigIl2CppInitUtf16)) == 0)
        ++hooked;

    if (hooked > 0)
    {
        gIl2CppInitHookInstalled.store(true, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Installed early il2cpp_init hooks (count=%d init=%p init16=%p)", hooked, pInit, pInit16);
    }
}

std::string ReadPackageName()
{
    std::ifstream f("/proc/self/cmdline");
    std::string pkg;
    if (f)
        std::getline(f, pkg, '\0');
    auto colon = pkg.find(':');
    if (colon != std::string::npos)
        pkg.resize(colon);
    return pkg;
}

void EnsureDir(const std::string &path)
{
    if (path.empty())
        return;
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i)
    {
        cur.push_back(path[i]);
        if (path[i] == '/' && cur.size() > 1)
            ::mkdir(cur.c_str(), 0770);
    }
    ::mkdir(cur.c_str(), 0770);
}

std::string ResolvePrivateDir()
{
    if (!gPrivateDir.empty())
        return gPrivateDir;
    std::string pkg = ReadPackageName();
    if (pkg.empty())
        pkg = "com.LunariteStudio.WastelandStory";
    gPrivateDir = "/data/user/0/" + pkg + "/files/network_manager";
    EnsureDir(gPrivateDir);
    return gPrivateDir;
}
} // namespace

// Minimal stubs required by SurfaceOverlay.cpp
namespace ImageTools
{
void ResetPreviewContext() {}
} // namespace ImageTools

namespace AI
{
std::string PrivateDirectory()
{
    return ResolvePrivateDir();
}
} // namespace AI

namespace
{
// ============================================================
// RAII GC Pin & Thread-Safe UnityMain Dispatcher
// ============================================================
struct GcPinImpl
{
    Il2CppGCHandle handle = 0;
    explicit GcPinImpl(Il2CppObject *obj)
    {
        if (obj && il2cpp_gchandle_new)
            handle = il2cpp_gchandle_new(obj, false);
    }
    ~GcPinImpl()
    {
        if (handle && il2cpp_gchandle_free)
            il2cpp_gchandle_free(handle);
    }
    Il2CppObject *get() const
    {
        return (handle && il2cpp_gchandle_get_target) ? il2cpp_gchandle_get_target(handle) : nullptr;
    }
};
using GcPin = std::shared_ptr<GcPinImpl>;

std::mutex gMainQueueMtx;
std::deque<std::function<void()>> gMainQueue;

void PostToMain(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lock(gMainQueueMtx);
    if (gMainQueue.size() < 4096)
        gMainQueue.push_back(std::move(fn));
}

// ============================================================
// Persistent Config (Switches + Settings)
// ============================================================
struct MenuConfig
{
#if WS_HAS_SWITCH
    // Switches
    std::atomic<bool> enhancedInsurance{false};
    std::atomic<bool> goldenDisposer{false};
    std::atomic<bool> haftCooldown{false};
    std::atomic<bool> playerBoss{false};
    std::atomic<bool> giantUnit{false};
    std::atomic<bool> peaceMode{false};
    std::atomic<bool> chillMode{false};
#endif

    // Settings
    int langIdx = 0;      // 0=English (default), 1=Japanese, 2=Vietnamese
    int fontScaleIdx = 1; // 0..4 => Smaller(0.5), Small(0.75), Default(1.0), Large(1.25), Larger(1.5)
    int themeIdx = 0;     // 0=Navy Blue (screenshot match), 1=Apple Dark, 2=Amethyst Purple
    float toggleScale = 1.0f; // 0.50 .. 2.00
    bool showToggle = true;
    bool transparentToggle = false;
    std::atomic<bool> christmasEvent{true};
    bool menuVisible = false; // NEVER auto-open on boot (VIP, Supporter & Free!)
};
MenuConfig gCfg;

constexpr std::array<const char *, 3> kLangLabels = {
    "English",
    "日本語 (Japanese)",
    "Tiếng Việt (Vietnamese)",
};
constexpr std::array<float, 5> kFontScaleFactors = {0.50f, 0.75f, 1.00f, 1.25f, 1.50f};
constexpr std::array<const char *, 3> kThemeLabels = {
    "Navy Blue (Default)",
    "Apple Dark",
    "Amethyst Purple",
};

std::string ConfigPath()
{
    return ResolvePrivateDir() + "/ws_menu_config.json";
}

void SaveConfig()
{
    try
    {
        nlohmann::json j;
#if WS_HAS_SWITCH
        j["enhancedInsurance"] = gCfg.enhancedInsurance.load();
        j["goldenDisposer"] = gCfg.goldenDisposer.load();
        j["haftCooldown"] = gCfg.haftCooldown.load();
        j["playerBoss"] = gCfg.playerBoss.load();
        j["giantUnit"] = gCfg.giantUnit.load();
        j["peaceMode"] = gCfg.peaceMode.load();
        j["chillMode"] = gCfg.chillMode.load();
#endif
        j["langIdx"] = gCfg.langIdx;
        j["fontScaleIdx"] = gCfg.fontScaleIdx;
        j["themeIdx"] = gCfg.themeIdx;
        j["toggleScale"] = gCfg.toggleScale;
        j["showToggle"] = gCfg.showToggle;
        j["transparentToggle"] = gCfg.transparentToggle;
        j["christmasEvent"] = gCfg.christmasEvent.load();
        std::string path = ConfigPath();
        std::ofstream out(path, std::ios::trunc);
        if (out)
        {
            out << j.dump(2);
            out.flush();
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Saved config (ed=%d lang=%d)", WS_EDITION, gCfg.langIdx);
        }
    }
    catch (...)
    {
    }
}

void LoadConfig()
{
    try
    {
        std::string path = ConfigPath();
        std::ifstream in(path);
        if (!in)
            return;
        nlohmann::json j;
        in >> j;
#if WS_HAS_SWITCH
        gCfg.enhancedInsurance = j.value("enhancedInsurance", false);
        gCfg.goldenDisposer = j.value("goldenDisposer", false);
        gCfg.haftCooldown = j.value("haftCooldown", false);
        gCfg.playerBoss = j.value("playerBoss", false);
        gCfg.giantUnit = j.value("giantUnit", false);
        gCfg.peaceMode = j.value("peaceMode", false);
        gCfg.chillMode = j.value("chillMode", false);
#endif
        gCfg.langIdx = std::clamp(j.value("langIdx", 0), 0, 2);
        gCfg.fontScaleIdx = std::clamp(j.value("fontScaleIdx", 1), 0, 4);
        gCfg.themeIdx = std::clamp(j.value("themeIdx", 0), 0, 2);
        gCfg.toggleScale = std::clamp(j.value("toggleScale", 1.0f), 0.5f, 2.0f);
        gCfg.showToggle = j.value("showToggle", true);
        gCfg.transparentToggle = j.value("transparentToggle", false);
        bool xmas = j.value("christmasEvent", true);
        gCfg.christmasEvent.store(xmas, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Loaded config (ed=%d lang=%d)", WS_EDITION, gCfg.langIdx);
    }
    catch (...)
    {
    }
}

// ============================================================
// IL2CPP Reflection Helpers
// ============================================================
Il2CppClass *FindClassSmart(const char *name, const char *image = nullptr)
{
    if (!name || !*name)
        return nullptr;
    static std::mutex sClassCacheMtx;
    static std::unordered_map<std::string, Il2CppClass *> sClassCache;
    std::string key = (image && *image) ? (std::string(image) + "::" + name) : std::string(name);
    {
        std::lock_guard<std::mutex> lk(sClassCacheMtx);
        auto it = sClassCache.find(key);
        if (it != sClassCache.end())
            return it->second;
    }
    Il2CppClass *found = nullptr;
    if (image && *image)
    {
        if (auto *img = Il2cpp::GetImage(image))
            found = Il2cpp::GetClass(img, name);
    }
    if (!found)
        found = Il2cpp::FindClass(name);
    if (found)
    {
        std::lock_guard<std::mutex> lk(sClassCacheMtx);
        sClassCache.emplace(std::move(key), found);
    }
    return found;
}

struct MethodCacheKey
{
    Il2CppClass *cls;
    int paramCount;
    std::string name;
    bool operator==(const MethodCacheKey &o) const
    {
        return cls == o.cls && paramCount == o.paramCount && name == o.name;
    }
};
struct MethodCacheKeyHash
{
    size_t operator()(const MethodCacheKey &k) const
    {
        size_t h = std::hash<uintptr_t>()(reinterpret_cast<uintptr_t>(k.cls));
        h ^= std::hash<int>()(k.paramCount) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= std::hash<std::string>()(k.name) + 0x9e3779b9 + (h << 6) + (h >> 2);
        return h;
    }
};
struct FieldCacheKey
{
    Il2CppClass *cls;
    std::string name;
    bool operator==(const FieldCacheKey &o) const { return cls == o.cls && name == o.name; }
};
struct FieldCacheKeyHash
{
    size_t operator()(const FieldCacheKey &k) const
    {
        size_t h = std::hash<uintptr_t>()(reinterpret_cast<uintptr_t>(k.cls));
        h ^= std::hash<std::string>()(k.name) + 0x9e3779b9 + (h << 6) + (h >> 2);
        return h;
    }
};

MethodInfo *FindMethodNG(Il2CppClass *cls, const char *name, int paramCount = -1)
{
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL || !name || !name[0])
        return nullptr;
    static std::mutex sMethMtx;
    static std::unordered_map<MethodCacheKey, MethodInfo *, MethodCacheKeyHash> sMethCache;
    MethodCacheKey key{cls, paramCount, name};
    {
        std::lock_guard<std::mutex> lk(sMethMtx);
        auto it = sMethCache.find(key);
        if (it != sMethCache.end())
            return it->second;
    }

    MethodInfo *found = nullptr;
    for (Il2CppClass *cur = cls; cur && reinterpret_cast<uintptr_t>(cur) >= 0x10000ULL; cur = Il2cpp::GetClassParent(cur))
    {
        void *iter = nullptr;
        while (auto *m = Il2cpp::GetClassMethods(cur, &iter))
        {
            const char *mn = Il2cpp::GetMethodName(m);
            if (!mn || std::strcmp(mn, name) != 0)
                continue;
            if (Il2cpp::GetIsMethodGeneric(m))
                continue;
            if (paramCount >= 0 && static_cast<int>(Il2cpp::GetMethodParamCount(m)) != paramCount)
                continue;
            found = m;
            break;
        }
        if (found) break;
    }
    if (!found)
        found = Il2cpp::GetClassMethod(cls, name, paramCount);

    std::lock_guard<std::mutex> lk(sMethMtx);
    sMethCache.emplace(std::move(key), found);
    return found;
}

FieldInfo *FindFieldDeep(Il2CppClass *cls, const char *name)
{
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL || !name || !name[0])
        return nullptr;
    static std::mutex sFieldMtx;
    static std::unordered_map<FieldCacheKey, FieldInfo *, FieldCacheKeyHash> sFieldCache;
    FieldCacheKey key{cls, name};
    {
        std::lock_guard<std::mutex> lk(sFieldMtx);
        auto it = sFieldCache.find(key);
        if (it != sFieldCache.end())
            return it->second;
    }

    FieldInfo *found = nullptr;
    for (Il2CppClass *cur = cls; cur && reinterpret_cast<uintptr_t>(cur) >= 0x10000ULL; cur = Il2cpp::GetClassParent(cur))
    {
        if (auto *f = Il2cpp::GetClassField(cur, name))
        {
            found = f;
            break;
        }
    }

    std::lock_guard<std::mutex> lk(sFieldMtx);
    sFieldCache.emplace(std::move(key), found);
    return found;
}

Il2CppObject *ReadObjField(Il2CppObject *inst, const char *fieldName)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return nullptr;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return nullptr;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return nullptr;
    bool isStat = (Il2cpp::GetFieldFlags(f) & 0x10) != 0;
    return Il2cpp::GetFieldValueObject(isStat ? nullptr : inst, f);
}

Il2CppObject *ReadStaticObjField(Il2CppClass *cls, const char *fieldName)
{
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return nullptr;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return nullptr;
    return Il2cpp::GetFieldValueObject(nullptr, f);
}

std::string ReadStrField(Il2CppObject *inst, const char *fieldName)
{
    auto *s = reinterpret_cast<Il2CppString *>(ReadObjField(inst, fieldName));
    return (s && reinterpret_cast<uintptr_t>(s) >= 0x10000ULL) ? s->to_string() : std::string{};
}

template <typename T>
bool ReadValField(Il2CppObject *inst, const char *fieldName, T &out)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return false;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    auto *boxed = Il2cpp::GetFieldValueObject(inst, f);
    if (!boxed)
        return false;
    out = Il2cpp::GetUnboxedValue<T>(boxed);
    return true;
}

template <typename T>
bool WriteValField(Il2CppObject *inst, const char *fieldName, T val)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return false;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    Il2cpp::SetFieldValue(inst, f, &val);
    return true;
}

bool WriteStrField(Il2CppObject *inst, const char *fieldName, const std::string &val)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return false;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    void *s = Il2cpp::NewString(val.c_str());
    Il2cpp::SetFieldValue(inst, f, s);
    return true;
}

Il2CppObject *InvokeMethod(Il2CppObject *inst, const char *name, void **args = nullptr, int argc = 0)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return nullptr;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return nullptr;
    auto *m = FindMethodNG(cls, name, argc);
    if (!m)
        return nullptr;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, inst, args, &exc);
    return exc ? nullptr : res;
}

std::string ReadUnityObjectName(Il2CppObject *obj)
{
    if (!obj)
        return {};
    auto *res = InvokeMethod(obj, "get_name", nullptr, 0);
    return res ? reinterpret_cast<Il2CppString *>(res)->to_string() : std::string{};
}

// List manipulation helpers for safe Save/Load sanitization (works on C# List<T>)
void ListRemoveAt(Il2CppObject *list, int32_t idx)
{
    if (!list || idx < 0)
        return;
    void *args[] = {&idx};
    InvokeMethod(list, "RemoveAt", args, 1);
}

void ListRemoveObj(Il2CppObject *list, Il2CppObject *item)
{
    if (!list || !item)
        return;
    void *args[] = {item};
    InvokeMethod(list, "Remove", args, 1);
}

bool IsUnityAlive(Il2CppObject *obj)
{
    if (!obj)
        return false;
    uintptr_t cp = 0;
    if (ReadValField<uintptr_t>(obj, "m_CachedPtr", cp) && cp == 0)
        return false;
    return true;
}

Il2CppObject *FindSingleton(const char *className, const char *image = nullptr)
{
    auto *cls = FindClassSmart(className, image);
    if (!cls)
        return nullptr;
    if (auto *inst = ReadStaticObjField(cls, "instance"))
        return inst;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cls, 8);
    if (!snap.objects.empty())
        return snap.objects[0].get();
    return nullptr;
}

Il2CppObject *GetGameManager() { return FindSingleton("GameManager"); }
Il2CppObject *GetInventory()
{
    if (auto *ui = FindSingleton("UIManager"))
    {
        if (auto *inv = ReadObjField(ui, "Inventory_Common"))
            return inv;
        if (auto *inv = ReadObjField(ui, "MyInv"))
            return inv;
    }
    return FindSingleton("Inventory");
}

Il2CppObject *GetPlayerUnit()
{
    if (auto *gm = GetGameManager())
    {
        if (auto *pu = ReadObjField(gm, "PlayerUnit"))
            return pu;
    }
    if (auto *inv = GetInventory())
    {
        if (auto *cu = ReadObjField(inv, "Current_Inventory_Unit"))
            return cu;
    }
    return nullptr;
}

bool GetObjectPosition(Il2CppObject *compOrGo, float outPos[3])
{
    if (!compOrGo)
        return false;
    auto *tf = InvokeMethod(compOrGo, "get_transform", nullptr, 0);
    if (!tf)
        tf = compOrGo;
    auto *boxed = InvokeMethod(tf, "get_position", nullptr, 0);
    if (!boxed)
        return false;
    auto *p = reinterpret_cast<const float *>(Il2cpp::GetUnboxedValue(boxed));
    if (!p)
        return false;
    outPos[0] = p[0];
    outPos[1] = p[1];
    outPos[2] = p[2];
    return true;
}

int ListGetCount(Il2CppObject *list)
{
    if (!list)
        return 0;
    int32_t sz = 0;
    if (ReadValField<int32_t>(list, "_size", sz) && sz >= 0)
        return sz;
    if (auto *res = InvokeMethod(list, "get_Count", nullptr, 0))
        return Il2cpp::GetUnboxedValue<int32_t>(res);
    return 0;
}

Il2CppObject *ListGetItem(Il2CppObject *list, int32_t idx)
{
    if (!list)
        return nullptr;
    void *args[] = {&idx};
    return InvokeMethod(list, "get_Item", args, 1);
}

std::string ToLowerStr(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string TrimStr(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

bool IsAsciiOnly(const std::string &s)
{
    if (s.empty())
        return false;
    for (unsigned char c : s)
        if (c >= 128)
            return false;
    return true;
}

bool IsAllDigits(const std::string &s)
{
    if (s.empty())
        return false;
    for (unsigned char c : s)
        if (!std::isdigit(c))
            return false;
    return true;
}

std::string CleanPrefixLabel(std::string s)
{
    // Strip {Adjustive} or any {...} tag
    for (;;)
    {
        auto l = s.find('{');
        if (l == std::string::npos)
            break;
        auto r = s.find('}', l);
        if (r == std::string::npos)
            break;
        s.erase(l, r - l + 1);
    }
    // Replace UTF-8 curly apostrophes with ASCII '
    auto rep = [&](const char *from, const char *to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos, std::strlen(from), to);
            pos += std::strlen(to);
        }
    };
    rep("\xE2\x80\x99", "'");
    rep("\xE2\x80\x98", "'");
    return TrimStr(s);
}

using VoidMethodFn = void (*)(void *, const MethodInfo *);

std::atomic<bool> gPlayerLoadedInGame{false};

std::string GetActiveSceneNameOnMain()
{
    auto *smCls = FindClassSmart("UnityEngine.SceneManagement.SceneManager", "UnityEngine.CoreModule.dll");
    if (!smCls)
        smCls = Il2cpp::FindClass("UnityEngine.SceneManagement.SceneManager");
    if (!smCls)
        return {};
    auto *getActive = FindMethodNG(smCls, "GetActiveScene", 0);
    if (!getActive)
        return {};
    Il2CppException *exc = nullptr;
    auto *boxedScene = Il2cpp::RuntimeInvoke(getActive, nullptr, nullptr, &exc);
    if (exc || !boxedScene)
        return {};
    auto *nameObj = InvokeMethod(boxedScene, "get_name", nullptr, 0);
    return nameObj ? reinterpret_cast<Il2CppString *>(nameObj)->to_string() : std::string{};
}

bool IsCharacterLoadedInGameOnMain()
{
    // Wait until GameManager singleton actually exists (never run snapshot scans during boot!)
    auto *gmCls = FindClassSmart("GameManager", "Assembly-CSharp.dll");
    auto *gm = gmCls ? ReadStaticObjField(gmCls, "instance") : nullptr;
    if (!gm)
        return false;

    bool allLoading = false, loadingOn = false;
    if ((ReadValField<bool>(gm, "ALL_Data_Loading", allLoading) && allLoading) ||
        (ReadValField<bool>(gm, "LoadingModeOn", loadingOn) && loadingOn))
        return false;

    std::string sceneLower = ToLowerStr(GetActiveSceneNameOnMain());
    if (!sceneLower.empty())
    {
        if (sceneLower.find("menu") != std::string::npos ||
            sceneLower.find("title") != std::string::npos ||
            sceneLower.find("loading") != std::string::npos ||
            sceneLower.find("intro") != std::string::npos ||
            sceneLower.find("logo") != std::string::npos ||
            sceneLower.find("start") != std::string::npos)
            return false;
    }

    bool goingMM = false;
    if (ReadValField<bool>(gm, "goingMainMenu", goingMM) && goingMM)
        return false;

    auto *pu = ReadObjField(gm, "PlayerUnit");
    if (!IsUnityAlive(pu))
        return false;

    if (auto *go = InvokeMethod(pu, "get_gameObject", nullptr, 0))
    {
        if (auto *act = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
        {
            if (!Il2cpp::GetUnboxedValue<bool>(act))
                return false;
        }
    }

    auto *ud = ReadObjField(pu, "MyUnitData");
    if (!ud)
        return false;

    auto *uiCls = FindClassSmart("UIManager", "Assembly-CSharp.dll");
    if (auto *ui = uiCls ? ReadStaticObjField(uiCls, "instance") : nullptr)
    {
        if (auto *mmObj = ReadObjField(ui, "MainMenu"))
        {
            if (auto *mmGo = InvokeMethod(mmObj, "get_gameObject", nullptr, 0))
            {
                if (auto *mmAct = InvokeMethod(mmGo, "get_activeInHierarchy", nullptr, 0))
                {
                    if (Il2cpp::GetUnboxedValue<bool>(mmAct))
                        return false;
                }
            }
            else if (auto *mmAct = InvokeMethod(mmObj, "get_activeInHierarchy", nullptr, 0))
            {
                if (Il2cpp::GetUnboxedValue<bool>(mmAct))
                    return false;
            }
        }
    }

    return true;
}

#if WS_HAS_SWITCH
// ============================================================
// Switch Logic & Dobby Hooks (Enhanced Insurance + Map Reapply)
// ============================================================
std::atomic<VoidMethodFn> gOrigJoxFail1{nullptr};
std::atomic<VoidMethodFn> gOrigJoxFail2{nullptr};
std::atomic<bool> gJoxHooksInstalled{false};

void DeductTenPercentScrapOnMain()
{
    if (auto *pu = GetPlayerUnit())
    {
        if (auto *ud = ReadObjField(pu, "MyUnitData"))
        {
            double cur = 0.0;
            if (ReadValField<double>(ud, "Current_Water", cur) && cur > 0.0)
            {
                double next = std::floor(cur * 0.90);
                WriteValField<double>(ud, "Current_Water", next);
            }
        }
    }
    if (auto *inv = GetInventory())
    {
        InvokeMethod(inv, "DisplayWater", nullptr, 0);
        InvokeMethod(inv, "AuthScrap", nullptr, 0);
    }
}

void Hook_JoxFailCheck(void *self, const MethodInfo *method)
{
    if (gPlayerLoadedInGame.load(std::memory_order_acquire) &&
        gCfg.enhancedInsurance.load(std::memory_order_acquire))
    {
        DeductTenPercentScrapOnMain();
        return;
    }
    if (auto fn = gOrigJoxFail1.load(std::memory_order_acquire))
        fn(self, method);
}

void Hook_JoxFailCheck2(void *self, const MethodInfo *method)
{
    if (gPlayerLoadedInGame.load(std::memory_order_acquire) &&
        gCfg.enhancedInsurance.load(std::memory_order_acquire))
    {
        DeductTenPercentScrapOnMain();
        return;
    }
    if (auto fn = gOrigJoxFail2.load(std::memory_order_acquire))
        fn(self, method);
}

void InstallJoxHooks()
{
    if (gJoxHooksInstalled.exchange(true))
        return;
    auto *cls = FindClassSmart("JoxScript", "Assembly-CSharp.dll");
    if (!cls)
        return;
    if (auto *m1 = FindMethodNG(cls, "JoxFailCheck", 0); m1 && m1->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m1->methodPointer, reinterpret_cast<void *>(Hook_JoxFailCheck), &tramp) == 0 && tramp)
            gOrigJoxFail1.store(reinterpret_cast<VoidMethodFn>(tramp), std::memory_order_release);
    }
    if (auto *m2 = FindMethodNG(cls, "JoxFailCheck2", 0); m2 && m2->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m2->methodPointer, reinterpret_cast<void *>(Hook_JoxFailCheck2), &tramp) == 0 && tramp)
            gOrigJoxFail2.store(reinterpret_cast<VoidMethodFn>(tramp), std::memory_order_release);
    }
}

void ApplyGoldenDisposer(bool enable)
{
    if (auto *inv = GetInventory())
        WriteValField<float>(inv, "DisassembleScrapRate", enable ? 5.0f : 0.2f);
}

void ApplyHaftCooldown(bool enable)
{
    if (auto *pu = GetPlayerUnit())
    {
        if (auto *ud = ReadObjField(pu, "MyUnitData"))
        {
            WriteValField<float>(ud, "Origin_AbilityCooldown_Ratio", enable ? 0.5f : 1.0f);
            InvokeMethod(pu, "UpdateStat", nullptr, 0);
        }
    }
}

void ApplyPlayerBoss(bool enable)
{
    auto *gm = GetGameManager();
    auto *pu = GetPlayerUnit();
    if (!gm || !pu)
        return;
    auto *ud = ReadObjField(pu, "MyUnitData");
    if (!ud)
        return;
    WriteValField<int32_t>(ud, "MyEnemyClass", enable ? 2 : 0);
    bool displayMsg = false;
    void *saveArgs[] = {&displayMsg};
    InvokeMethod(gm, "Save", saveArgs, 1);
    void *loadArgs[] = {pu};
    InvokeMethod(gm, "Load_Unit_Data", loadArgs, 1);
}

void ApplyGiantUnit(bool enable)
{
    if (auto *pu = GetPlayerUnit())
    {
        if (auto *ud = ReadObjField(pu, "MyUnitData"))
        {
            WriteValField<float>(ud, "Origin_ExtraUnitSize", enable ? 3.0f : 0.0f);
            InvokeMethod(pu, "UpdateStat", nullptr, 0);
        }
    }
}
} // namespace

// ============================================================
// PeaceMode ARM64 ABI-Proof Naked Hooks (visibility=hidden for PIC)
// ============================================================
extern "C" {
__attribute__((visibility("hidden"))) volatile uint32_t gPeaceActiveFlag = 0;
__attribute__((visibility("hidden"))) volatile uintptr_t gPeacePlayerUnitPtr = 0;

// 24 ALL-UNITS / Controller block slots (TakeDamage, Goto_Combat_State, OnHit, player & enemy attacks)
__attribute__((visibility("hidden"))) void *gPeaceOrigAll[24] = {nullptr};
// 5 NON-PLAYER AI block slots (Start_AI, Reboot_AI, AI_Order_AttackTarget, AI_Order_MoveToDestination, AI_Order_GoToMaster)
__attribute__((visibility("hidden"))) void *gPeaceOrigAi[5] = {nullptr};

#if defined(__aarch64__)
#define DEFINE_PEACE_ALL_STUB(IDX)                                          \
    __attribute__((naked)) void Hook_PeaceAll_##IDX()                       \
    {                                                                       \
        __asm__ volatile(                                                   \
            "adrp x16, gPeaceActiveFlag\n"                                  \
            "ldr  w16, [x16, :lo12:gPeaceActiveFlag]\n"                     \
            "cbz  w16, 1f\n"                                                \
            "mov  x0, #0\n"                                                 \
            "fmov d0, xzr\n"                                                \
            "ret\n"                                                         \
            "1:\n"                                                          \
            "adrp x16, gPeaceOrigAll\n"                                     \
            "add  x16, x16, :lo12:gPeaceOrigAll\n"                          \
            "ldr  x16, [x16, #" #IDX "*8]\n"                                \
            "br   x16\n");                                                  \
    }

#define DEFINE_PEACE_AI_STUB(IDX)                                           \
    __attribute__((naked)) void Hook_PeaceAi_##IDX()                        \
    {                                                                       \
        __asm__ volatile(                                                   \
            "adrp x16, gPeaceActiveFlag\n"                                  \
            "ldr  w16, [x16, :lo12:gPeaceActiveFlag]\n"                     \
            "cbz  w16, 1f\n"                                                \
            "adrp x17, gPeacePlayerUnitPtr\n"                               \
            "ldr  x17, [x17, :lo12:gPeacePlayerUnitPtr]\n"                  \
            "cmp  x0, x17\n"                                                \
            "b.eq 1f\n"                                                     \
            "mov  x0, #0\n"                                                 \
            "fmov d0, xzr\n"                                                \
            "ret\n"                                                         \
            "1:\n"                                                          \
            "adrp x16, gPeaceOrigAi\n"                                      \
            "add  x16, x16, :lo12:gPeaceOrigAi\n"                           \
            "ldr  x16, [x16, #" #IDX "*8]\n"                                \
            "br   x16\n");                                                  \
    }

DEFINE_PEACE_ALL_STUB(0)
DEFINE_PEACE_ALL_STUB(1)
DEFINE_PEACE_ALL_STUB(2)
DEFINE_PEACE_ALL_STUB(3)
DEFINE_PEACE_ALL_STUB(4)
DEFINE_PEACE_ALL_STUB(5)
DEFINE_PEACE_ALL_STUB(6)
DEFINE_PEACE_ALL_STUB(7)
DEFINE_PEACE_ALL_STUB(8)
DEFINE_PEACE_ALL_STUB(9)
DEFINE_PEACE_ALL_STUB(10)
DEFINE_PEACE_ALL_STUB(11)
DEFINE_PEACE_ALL_STUB(12)
DEFINE_PEACE_ALL_STUB(13)
DEFINE_PEACE_ALL_STUB(14)
DEFINE_PEACE_ALL_STUB(15)
DEFINE_PEACE_ALL_STUB(16)
DEFINE_PEACE_ALL_STUB(17)
DEFINE_PEACE_ALL_STUB(18)
DEFINE_PEACE_ALL_STUB(19)
DEFINE_PEACE_ALL_STUB(20)
DEFINE_PEACE_ALL_STUB(21)
DEFINE_PEACE_ALL_STUB(22)
DEFINE_PEACE_ALL_STUB(23)

DEFINE_PEACE_AI_STUB(0)
DEFINE_PEACE_AI_STUB(1)
DEFINE_PEACE_AI_STUB(2)
DEFINE_PEACE_AI_STUB(3)
DEFINE_PEACE_AI_STUB(4)
#undef DEFINE_PEACE_ALL_STUB
#undef DEFINE_PEACE_AI_STUB
#endif
} // extern "C"

namespace
{
std::atomic<bool> gPeaceHooksInstalled{false};
std::unordered_set<uintptr_t> gPeaceStoppedUnits;
auto gLastPeaceSweep = std::chrono::steady_clock::time_point{};

void InstallPeaceHooks()
{
    if (gPeaceHooksInstalled.exchange(true))
        return;
#if defined(__aarch64__)
    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    auto *ctrlCls = FindClassSmart("Controller", "Assembly-CSharp.dll");
    if (!unitCls)
        return;

    void *allStubs[24] = {
        reinterpret_cast<void *>(Hook_PeaceAll_0),  reinterpret_cast<void *>(Hook_PeaceAll_1),
        reinterpret_cast<void *>(Hook_PeaceAll_2),  reinterpret_cast<void *>(Hook_PeaceAll_3),
        reinterpret_cast<void *>(Hook_PeaceAll_4),  reinterpret_cast<void *>(Hook_PeaceAll_5),
        reinterpret_cast<void *>(Hook_PeaceAll_6),  reinterpret_cast<void *>(Hook_PeaceAll_7),
        reinterpret_cast<void *>(Hook_PeaceAll_8),  reinterpret_cast<void *>(Hook_PeaceAll_9),
        reinterpret_cast<void *>(Hook_PeaceAll_10), reinterpret_cast<void *>(Hook_PeaceAll_11),
        reinterpret_cast<void *>(Hook_PeaceAll_12), reinterpret_cast<void *>(Hook_PeaceAll_13),
        reinterpret_cast<void *>(Hook_PeaceAll_14), reinterpret_cast<void *>(Hook_PeaceAll_15),
        reinterpret_cast<void *>(Hook_PeaceAll_16), reinterpret_cast<void *>(Hook_PeaceAll_17),
        reinterpret_cast<void *>(Hook_PeaceAll_18), reinterpret_cast<void *>(Hook_PeaceAll_19),
        reinterpret_cast<void *>(Hook_PeaceAll_20), reinterpret_cast<void *>(Hook_PeaceAll_21),
        reinterpret_cast<void *>(Hook_PeaceAll_22), reinterpret_cast<void *>(Hook_PeaceAll_23),
    };
    int allCount = 0;
    std::unordered_set<void *> hookedAddrs;
    auto hookAll = [&](MethodInfo *m) {
        if (allCount >= 24 || !m || !m->methodPointer || Il2cpp::GetIsMethodGeneric(m))
            return;
        if (!hookedAddrs.insert(m->methodPointer).second)
            return;
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, allStubs[allCount], &tramp) == 0 && tramp)
        {
            gPeaceOrigAll[allCount] = tramp;
            ++allCount;
        }
    };

    // 1. Hook all TakeDamage overloads on Unit
    void *iter = nullptr;
    while (auto *m = Il2cpp::GetClassMethods(unitCls, &iter))
    {
        const char *mn = Il2cpp::GetMethodName(m);
        if (mn && std::strcmp(mn, "TakeDamage") == 0)
            hookAll(m);
    }

    // 2. Block Combat state, OnHit, and player/unit attack execution on Unit (ALL units including PlayerUnit)
    static const char *kUnitAllBlock[] = {
        "Goto_Combat_State",
        "OnHit",
        "StrongAttack",
        "Snipe",
        "Deal_Snipe_Damage",
        "DealDamageAround",
        "WaitAndForceAttack",
    };
    for (const char *mn : kUnitAllBlock)
        hookAll(FindMethodNG(unitCls, mn, -1));

    // 3. Block player attack & offensive ability triggers on Controller (keeps movement/tumble/heal/interact working!)
    if (ctrlCls)
    {
        static const char *kCtrlBlock[] = {
            "Mobile_OnAttack",
            "Mobile_OnStrongAttack",
            "Mobile_OnSnipe",
            "Mobile_OnThrow",
            "Try_SnipeAttack",
            "TryToUse_Ability1",
            "TryToUse_Ability2",
            "Mobile_OnCharge",
            "Mobile_OnKinetic",
            "Mobile_OnControl",
            "Mobile_OnDoppel",
            "Mobile_OnThunderStruck",
            "Mobile_OnPrison",
            "Mobile_OnVirus",
        };
        for (const char *mn : kCtrlBlock)
            hookAll(FindMethodNG(ctrlCls, mn, -1));
    }

    // 4. Block AI movement/attack loops for all non-player units
    static const char *kAiMethods[5] = {
        "Start_AI",
        "Reboot_AI",
        "AI_Order_AttackTarget",
        "AI_Order_MoveToDestination",
        "AI_Order_GoToMaster",
    };
    void *aiStubs[5] = {
        reinterpret_cast<void *>(Hook_PeaceAi_0),
        reinterpret_cast<void *>(Hook_PeaceAi_1),
        reinterpret_cast<void *>(Hook_PeaceAi_2),
        reinterpret_cast<void *>(Hook_PeaceAi_3),
        reinterpret_cast<void *>(Hook_PeaceAi_4),
    };
    int aiCount = 0;
    for (int i = 0; i < 5; ++i)
    {
        if (auto *m = FindMethodNG(unitCls, kAiMethods[i], -1); m && m->methodPointer && hookedAddrs.insert(m->methodPointer).second)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, aiStubs[i], &tramp) == 0 && tramp)
            {
                gPeaceOrigAi[i] = tramp;
                ++aiCount;
            }
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "PeaceMode hooks installed: AllBlock=%d AI=%d", allCount, aiCount);
#endif
}

void ApplyPeaceModeOnMain(bool enable, bool forceSweep)
{
    auto *pu = GetPlayerUnit();
    gPeacePlayerUnitPtr = reinterpret_cast<uintptr_t>(pu);
    bool active = enable && gPlayerLoadedInGame.load(std::memory_order_acquire) && pu != nullptr;
    gPeaceActiveFlag = active ? 1u : 0u;

    // Sync Controller attack lock (prevents player attacks & combat entry in PeaceMode, restores on OFF)
    if (auto *ctrl = FindSingleton("Controller"))
    {
        WriteValField<bool>(ctrl, "AttackButtonOff", active);
        if (active)
        {
            WriteValField<bool>(ctrl, "Attack_Button_Clicked", false);
            WriteValField<bool>(ctrl, "StrongAttack_Button_Clicked", false);
            WriteValField<bool>(ctrl, "Snipe_Button_Clicked", false);
            WriteValField<bool>(ctrl, "Throw_Button_Clicked", false);
        }
    }
    if (active && pu)
        InvokeMethod(pu, "StopCombatTimer", nullptr, 0);

    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    if (!unitCls || !pu)
        return;

    auto now = std::chrono::steady_clock::now();
    if (active && !forceSweep && (now - gLastPeaceSweep < std::chrono::milliseconds(950)))
        return;
    gLastPeaceSweep = now;

    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(unitCls, 512);
    if (active)
    {
        for (const auto &sp : snap.objects)
        {
            auto *u = sp.get();
            if (!u || u == pu)
                continue;
            uintptr_t ptr = reinterpret_cast<uintptr_t>(u);
            if (!forceSweep && gPeaceStoppedUnits.count(ptr))
                continue;
            uintptr_t cp = 0;
            if (ReadValField<uintptr_t>(u, "m_CachedPtr", cp) && cp == 0)
                continue;
            if (auto *go = InvokeMethod(u, "get_gameObject", nullptr, 0))
            {
                if (auto *act = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
                {
                    if (!Il2cpp::GetUnboxedValue<bool>(act))
                        continue;
                }
            }
            InvokeMethod(u, "Stop_AI", nullptr, 0);
            InvokeMethod(u, "AI_Order_Idle", nullptr, 0);
            InvokeMethod(u, "StopCombatTimer", nullptr, 0);
            gPeaceStoppedUnits.insert(ptr);
        }
    }
    else
    {
        gPeaceActiveFlag = 0u;
        for (const auto &sp : snap.objects)
        {
            auto *u = sp.get();
            if (!u || u == pu)
                continue;
            uintptr_t cp = 0;
            if (ReadValField<uintptr_t>(u, "m_CachedPtr", cp) && cp == 0)
                continue;
            if (auto *go = InvokeMethod(u, "get_gameObject", nullptr, 0))
            {
                if (auto *act = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
                {
                    if (!Il2cpp::GetUnboxedValue<bool>(act))
                        continue;
                }
            }
            InvokeMethod(u, "Reboot_AI", nullptr, 0);
        }
        gPeaceStoppedUnits.clear();
    }
}

// Chill Mode shared state & forward declarations (implemented after MoaiNpc.h include)
std::atomic<uint32_t> gChillActiveFlag{0};
void ApplyChillModeOnMain(bool enable, bool forceSweep);
namespace TronBike { inline bool IsMounted(); }
bool gLastBikePeaceState = false;

// Track map/scene changes so enabled Switches automatically re-apply when entering a new map
uintptr_t gLastPlayerPtr = 0;
uintptr_t gLastInvPtr = 0;
bool gAppliedBossOnCurrentMap = false;
bool gAppliedGiantOnCurrentMap = false;
auto gLastSwitchPoll = std::chrono::steady_clock::time_point{};

void TickSwitchesOnMain()
{
    auto now = std::chrono::steady_clock::now();
    bool bikeMountedNow = false;
    bikeMountedNow = TronBike::IsMounted();
    bool bikeChanged = (bikeMountedNow != gLastBikePeaceState);
    if (bikeChanged)
        gLastBikePeaceState = bikeMountedNow;
    if (!bikeChanged && (now - gLastSwitchPoll < std::chrono::milliseconds(450)))
        return;
    gLastSwitchPoll = now;

    bool inGame = IsCharacterLoadedInGameOnMain();
    bool prevInGame = gPlayerLoadedInGame.exchange(inGame, std::memory_order_acq_rel);
    if (inGame != prevInGame)
    {
        std::string sc = GetActiveSceneNameOnMain();
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "playerLoadedInGame=%d scene=%s", inGame ? 1 : 0, sc.c_str());
    }
    if (!inGame)
    {
        gPeaceActiveFlag = 0u;
        gPeacePlayerUnitPtr = 0;
        gPeaceStoppedUnits.clear();
        if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
            ApplyChillModeOnMain(false, true);
        gLastPlayerPtr = 0;
        gLastInvPtr = 0;
        gAppliedBossOnCurrentMap = false;
        gAppliedGiantOnCurrentMap = false;
        return;
    }

    auto *inv = GetInventory();
    auto *pu = GetPlayerUnit();
    uintptr_t invPtr = reinterpret_cast<uintptr_t>(inv);
    uintptr_t puPtr = reinterpret_cast<uintptr_t>(pu);
    gPeacePlayerUnitPtr = puPtr;

    if (invPtr != gLastInvPtr)
    {
        gLastInvPtr = invPtr;
        if (inv && gCfg.goldenDisposer.load())
            ApplyGoldenDisposer(true);
    }
    else if (inv && gCfg.goldenDisposer.load())
    {
        float cur = 0.f;
        if (ReadValField<float>(inv, "DisassembleScrapRate", cur) && std::fabs(cur - 5.0f) > 0.01f)
            WriteValField<float>(inv, "DisassembleScrapRate", 5.0f);
    }

    bool playerChanged = (puPtr != gLastPlayerPtr);
    if (playerChanged)
    {
        gLastPlayerPtr = puPtr;
        gAppliedBossOnCurrentMap = false;
        gAppliedGiantOnCurrentMap = false;
        gPeaceStoppedUnits.clear();
    }

    if (pu)
    {
        bool wantPeace = gCfg.peaceMode.load();
        if (TronBike::IsMounted())
            wantPeace = true;
        if (wantPeace)
            ApplyPeaceModeOnMain(true, playerChanged || !prevInGame || (gPeaceActiveFlag == 0u));
        else if (gPeaceActiveFlag != 0u)
            ApplyPeaceModeOnMain(false, true);

        if (gCfg.chillMode.load())
            ApplyChillModeOnMain(true, playerChanged || !prevInGame);
        else if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
            ApplyChillModeOnMain(false, true);

        auto *ud = ReadObjField(pu, "MyUnitData");
        if (ud)
        {
            if (gCfg.haftCooldown.load())
            {
                float cd = 1.0f;
                if (ReadValField<float>(ud, "Origin_AbilityCooldown_Ratio", cd) && std::fabs(cd - 0.5f) > 0.01f)
                    ApplyHaftCooldown(true);
            }
            if (gCfg.playerBoss.load() && !gAppliedBossOnCurrentMap)
            {
                int32_t ec = 0;
                if (ReadValField<int32_t>(ud, "MyEnemyClass", ec) && ec != 2)
                    ApplyPlayerBoss(true);
                gAppliedBossOnCurrentMap = true;
            }
            if (gCfg.giantUnit.load() && !gAppliedGiantOnCurrentMap)
            {
                float sz = 0.f;
                if (ReadValField<float>(ud, "Origin_ExtraUnitSize", sz) && std::fabs(sz - 3.0f) > 0.01f)
                    ApplyGiantUnit(true);
                gAppliedGiantOnCurrentMap = true;
            }
        }
    }
}
#endif // WS_HAS_SWITCH

// ============================================================
// Save/Load Crash Sanitizer (prevents crash when summoning many units -> change map -> relaunch!)
// Strips ephemeral mod-summoned units & null/corrupt HyperUnitData records before serialization.
// ============================================================
std::atomic<VoidMethodFn> gOrigSaveUnitData{nullptr};
std::atomic<bool> gSaveHookInstalled{false};
std::atomic<uint64_t> gModSummonSeq{1};

bool IsEphemeralModSummon(Il2CppObject *u)
{
    if (!IsUnityAlive(u))
        return true;
    std::string goName = ReadUnityObjectName(u);
    if (goName.rfind("WS_MOD_SUMMON_", 0) == 0)
        return true;
    if (auto *ud = ReadObjField(u, "MyUnitData"))
    {
        std::string uid = ReadStrField(ud, "Unique_ID");
        if (uid.rfind("WS_MOD_SUMMON_", 0) == 0)
            return true;
        bool hsDel = false;
        if (ReadValField<bool>(ud, "HyperSave_Delete_Toggle", hsDel) && hsDel)
            return true;
    }
    return false;
}

void MarkUnitNonPersistentSummon(Il2CppObject *u)
{
    if (!IsUnityAlive(u))
        return;
    std::string tag = "WS_MOD_SUMMON_" + std::to_string(gModSummonSeq.fetch_add(1, std::memory_order_relaxed));
    if (auto *go = InvokeMethod(u, "get_gameObject", nullptr, 0); IsUnityAlive(go))
    {
        std::string curName = ReadUnityObjectName(go);
        if (curName.rfind("WS_MOD_SUMMON_", 0) != 0)
        {
            void *na[1] = {Il2cpp::NewString(tag.c_str())};
            InvokeMethod(go, "set_name", na, 1);
        }
    }
    if (auto *ud = ReadObjField(u, "MyUnitData"))
    {
        WriteStrField(ud, "Unique_ID", tag);
        WriteStrField(ud, "Carbon_Copy_Unit_ID", "");
        WriteValField<bool>(ud, "isHyperSave", false);
        WriteValField<bool>(ud, "Follow_Player_Beyond_Scene", false);
        WriteValField<bool>(ud, "FollowPlayer_Beyond_Scene", false);
        WriteValField<bool>(ud, "HyperSave_Delete_Toggle", true);
        WriteValField<int32_t>(ud, "MyHyperSave_ID", -1);
    }
    WriteValField<bool>(u, "StalkDisabled", true);
    InvokeMethod(u, "DisableStalk", nullptr, 0);
    InvokeMethod(u, "MakeThisUnitStopFollowPlayer", nullptr, 0);
    if (auto *gm = GetGameManager())
    {
        if (auto *saveList = ReadObjField(gm, "UnitsToSave"))
            ListRemoveObj(saveList, u);
        if (auto *pu = ReadObjField(gm, "PlayerUnit"); IsUnityAlive(pu))
        {
            if (auto *flw = ReadObjField(pu, "FollowingUnits"))
                ListRemoveObj(flw, u);
        }
    }
}

void SanitizeUnitsBeforeSave(Il2CppObject *gm)
{
    if (!gm) return;
    if (auto *saveList = ReadObjField(gm, "UnitsToSave"))
    {
        int n = ListGetCount(saveList);
        std::unordered_set<std::string> seenIds;
        for (int i = n - 1; i >= 0; --i)
        {
            auto *u = ListGetItem(saveList, i);
            if (!u || IsEphemeralModSummon(u))
            {
                ListRemoveAt(saveList, i);
                continue;
            }
            if (auto *ud = ReadObjField(u, "MyUnitData"))
            {
                std::string uid = ReadStrField(ud, "Unique_ID");
                if (!uid.empty() && !seenIds.insert(uid).second)
                    ListRemoveAt(saveList, i);
            }
        }
    }
    if (auto *pu = ReadObjField(gm, "PlayerUnit"); IsUnityAlive(pu))
    {
        if (auto *flw = ReadObjField(pu, "FollowingUnits"))
        {
            int n = ListGetCount(flw);
            int nonCompCount = 0;
            for (int i = n - 1; i >= 0; --i)
            {
                auto *u = ListGetItem(flw, i);
                if (!u || IsEphemeralModSummon(u))
                {
                    ListRemoveAt(flw, i);
                    continue;
                }
                if (auto *ud = ReadObjField(u, "MyUnitData"))
                {
                    std::string uid = ReadStrField(ud, "Unique_ID");
                    if (uid.empty() || ++nonCompCount > 12)
                        ListRemoveAt(flw, i);
                }
            }
        }
    }
    if (auto *gd = ReadObjField(gm, "MyGameData"))
    {
        if (auto *hdb = ReadObjField(gd, "HyperUnitDatabase"))
        {
            int n = ListGetCount(hdb);
            for (int i = n - 1; i >= 0; --i)
            {
                auto *hd = ListGetItem(hdb, i);
                auto *mud = hd ? ReadObjField(hd, "MyUnitdata") : nullptr;
                if (!hd || !mud)
                {
                    ListRemoveAt(hdb, i);
                    continue;
                }
                std::string uid = ReadStrField(mud, "Unique_ID");
                std::string cc  = ReadStrField(hd, "Carbon_Copy_Unit_ID");
                if (uid.rfind("WS_MOD_SUMMON_", 0) == 0 || (cc.empty() && uid.empty()))
                    ListRemoveAt(hdb, i);
            }
        }
    }
    if (auto *pp = ReadObjField(gm, "MyPlayerProfile"); pp && reinterpret_cast<uintptr_t>(pp) >= 0x10000ULL)
    {
        int32_t hr = 0;
        if (ReadValField<int32_t>(pp, "HackReportedCount", hr) && hr != 0)
            WriteValField<int32_t>(pp, "HackReportedCount", 0);
        if (!ReadStrField(pp, "HackLog_").empty())
            WriteStrField(pp, "HackLog_", "");
    }
}

static void (*gPreSaveVoidCleanupCb)() = nullptr;
#if WS_HAS_PROJECTMAX
static bool (*gPreSaveFusionSuspendCb)() = nullptr;
static void (*gPostSaveFusionResumeCb)() = nullptr;
static bool (*gPreSaveMechaSuspendCb)() = nullptr;
static void (*gPostSaveMechaResumeCb)() = nullptr;
#endif

void Hook_SaveUnitData(void *self, const MethodInfo *method)
{
    if (gPreSaveVoidCleanupCb)
    {
        try { gPreSaveVoidCleanupCb(); } catch (...) {}
    }
#if WS_HAS_PROJECTMAX
    bool suspendedFusionStats = false;
    bool suspendedMechaStats = false;
    if (gPreSaveFusionSuspendCb)
    {
        try { suspendedFusionStats = gPreSaveFusionSuspendCb(); } catch (...) {}
    }
    if (gPreSaveMechaSuspendCb)
    {
        try { suspendedMechaStats = gPreSaveMechaSuspendCb(); } catch (...) {}
    }
#endif
    if (self)
    {
        try { SanitizeUnitsBeforeSave(reinterpret_cast<Il2CppObject *>(self)); } catch (...) {}
    }
    if (auto orig = gOrigSaveUnitData.load(std::memory_order_acquire))
        orig(self, method);
#if WS_HAS_PROJECTMAX
    if (suspendedMechaStats && gPostSaveMechaResumeCb)
    {
        try { gPostSaveMechaResumeCb(); } catch (...) {}
    }
    if (suspendedFusionStats && gPostSaveFusionResumeCb)
    {
        try { gPostSaveFusionResumeCb(); } catch (...) {}
    }
#endif
}

void InstallSaveSanitizerHook()
{
    if (gSaveHookInstalled.exchange(true))
        return;
    auto *gmCls = FindClassSmart("GameManager", "Assembly-CSharp.dll");
    if (!gmCls) return;
    if (auto *m = FindMethodNG(gmCls, "Save_Unit_Data", 0); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SaveUnitData), &tramp) == 0 && tramp)
            gOrigSaveUnitData.store(reinterpret_cast<VoidMethodFn>(tramp), std::memory_order_release);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Save_Unit_Data sanitizer hook=%d", gOrigSaveUnitData.load() ? 1 : 0);
}

// ============================================================
// Java Activity JNI Bridge (All Editions: Backup/Restore + Audio)
// ============================================================
JNIEnv *AcquireEnv(bool &attachedOut)
{
    attachedOut = false;
    if (!g_vm) return nullptr;
    JNIEnv *env = nullptr;
    jint r = g_vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED)
    {
        if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
            attachedOut = true;
        else
            return nullptr;
    }
    return env;
}

void ReleaseEnv(bool attached)
{
    if (attached && g_vm)
        g_vm->DetachCurrentThread();
}

void CallActivityVoidStatic(const char *methodName)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env) return;
    if (jclass cls = env->FindClass("com/LunariteStudio/UnityPlayerActivity"))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()V"))
            env->CallStaticVoidMethod(cls, mid);
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}

std::string CallActivityStringStatic(const char *methodName)
{
    std::string out;
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env) return out;
    if (jclass cls = env->FindClass("com/LunariteStudio/UnityPlayerActivity"))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()Ljava/lang/String;"))
        {
            if (jstring js = static_cast<jstring>(env->CallStaticObjectMethod(cls, mid)))
            {
                const char *utf = env->GetStringUTFChars(js, nullptr);
                if (utf)
                {
                    out = utf;
                    env->ReleaseStringUTFChars(js, utf);
                }
                env->DeleteLocalRef(js);
            }
        }
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
    return out;
}

int CallActivityIntStatic(const char *methodName)
{
    int out = 0;
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env) return out;
    if (jclass cls = env->FindClass("com/LunariteStudio/UnityPlayerActivity"))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()I"))
            out = static_cast<int>(env->CallStaticIntMethod(cls, mid));
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
    return out;
}

#if WS_HAS_PROJECTMAX
#include "Includes/ProjectMaxCompanion.h"
#endif
#include "Includes/Patch270129.h"
#include "Includes/MoaiNpc.h"
#if WS_HAS_PROJECTMAX
#include "Includes/MaxFusionDevice.h"
#endif
#include "Includes/OfflineColaShop.h"
#include "Includes/TronBike.h"
#include "Includes/SpeedGodStatue.h"
#include "Includes/ScraptownChristmas.h"
#include "Includes/DoorToHellVoid.h"
#include "Includes/QuickEMartHorde.h"
#include "Includes/MutantJob.h"
#if WS_EDITION == 3
#include "Includes/MechaGodzilla.h"
#endif

#if WS_HAS_SWITCH
// ============================================================
// Chill Mode (Hide All HUD/Status/Hunger/Thirst + Block Enemy Spawns)
// ============================================================
struct ChillV3 { float x, y, z; };
struct ChillColor { float r, g, b, a; };

std::atomic<bool> gChillHooksInstalled{false};
std::vector<GcPin> gChillHiddenUiGOs;
std::unordered_set<uintptr_t> gChillHiddenUiPtrs;
std::vector<GcPin> gChillHiddenEnemyGOs;
std::unordered_set<uintptr_t> gChillHiddenEnemyPtrs;
auto gLastChillSweep = std::chrono::steady_clock::time_point{};

using ChillVoid0Fn   = void (*)(void *, const MethodInfo *);
using ChillVoid1Fn   = void (*)(void *, void *, const MethodInfo *);
using ChillFloat1Fn  = void (*)(void *, float, const MethodInfo *);
using ChillPtr1Fn    = void *(*)(void *, void *, const MethodInfo *);
using ChillMayhemFn  = void *(*)(void *, void *, ChillV3, const MethodInfo *);
using ChillTwinsFn   = void (*)(void *, ChillV3, void *, const MethodInfo *);
using ChillSummonFn  = void *(*)(void *, void *, ChillV3, void *, const MethodInfo *);
using ChillFt2Fn     = void (*)(void *, void *, ChillV3, const MethodInfo *);
using ChillFt3Fn     = void (*)(void *, void *, ChillV3, float, const MethodInfo *);
using ChillFt4Fn     = void (*)(void *, void *, ChillV3, float, void *, const MethodInfo *);
using ChillFt7Fn     = void (*)(void *, void *, ChillV3, ChillColor, float, void *, float, int32_t, const MethodInfo *);

ChillVoid0Fn  gOrigChillUnHideUI = nullptr;
ChillVoid0Fn  gOrigChillUpdateHunger = nullptr;
ChillVoid0Fn  gOrigChillUpdateGear = nullptr;
ChillVoid0Fn  gOrigChillUpdatePlayersHP = nullptr;
ChillVoid1Fn  gOrigChillDisplayUnitHP = nullptr;
ChillVoid1Fn  gOrigChillUpdateTargetStat = nullptr;
ChillVoid0Fn  gOrigChillActiveBlink = nullptr;
ChillVoid0Fn  gOrigChillStartCCBlink = nullptr;
ChillVoid0Fn  gOrigChillAllyHPBarCheck = nullptr;
ChillVoid0Fn  gOrigChillUpdateAllyHPBar = nullptr;
ChillVoid0Fn  gOrigChillGNCheck = nullptr;
ChillVoid0Fn  gOrigChillToggleName = nullptr;
ChillFloat1Fn gOrigChillIncHunger = nullptr;
ChillFloat1Fn gOrigChillIncThirst = nullptr;
ChillVoid0Fn  gOrigChillTryCombatHT = nullptr;
ChillVoid0Fn  gOrigChillSpawningPoolSpawn = nullptr;
ChillVoid0Fn  gOrigChillResSpawn = nullptr;
ChillVoid1Fn  gOrigChillResTrigger = nullptr;
ChillVoid0Fn  gOrigChillCreateStalk = nullptr;
ChillVoid0Fn  gOrigChillInstallMayhem = nullptr;
ChillPtr1Fn   gOrigChillStalkPlayer = nullptr;
ChillMayhemFn gOrigChillActivateMayhem = nullptr;
ChillVoid1Fn  gOrigChillRandClassEnc = nullptr;
ChillTwinsFn  gOrigChillSummonTwins = nullptr;
ChillVoid0Fn  gOrigChillUnitSpawnerSpawn = nullptr;
ChillVoid0Fn  gOrigChillTpSummon = nullptr;
ChillSummonFn gOrigChillSummonUnit = nullptr;
ChillSummonFn gOrigChillSummonPlayerUnit = nullptr;

constexpr size_t kMaxChillFt2Slots = 8;
ChillFt2Fn gOrigChillFt2[kMaxChillFt2Slots]{};
ChillFt3Fn gOrigChillFt3 = nullptr;
ChillFt4Fn gOrigChillFt4 = nullptr;
ChillFt7Fn gOrigChillFt7 = nullptr;

template <size_t Idx>
void Hook_Chill_Ft2(void *self, void *arg1, ChillV3 pos, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillFt2[Idx]) gOrigChillFt2[Idx](self, arg1, pos, m);
}

void Hook_Chill_Ft3(void *self, void *sd, ChillV3 pos, float dur, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillFt3) gOrigChillFt3(self, sd, pos, dur, m);
}

void Hook_Chill_Ft4(void *self, void *sd, ChillV3 pos, float dur, void *attach, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillFt4) gOrigChillFt4(self, sd, pos, dur, attach, m);
}

void Hook_Chill_Ft7(void *self, void *str, ChillV3 pos, ChillColor col, float scale, void *u, float origV, int32_t ds, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillFt7) gOrigChillFt7(self, str, pos, col, scale, u, origV, ds, m);
}

bool IsChillGoActiveSelf(Il2CppObject *go)
{
    if (!IsUnityAlive(go)) return false;
    auto *res = InvokeMethod(go, "get_activeSelf", nullptr, 0);
    return res ? Il2cpp::GetUnboxedValue<bool>(res) : false;
}

void HideAndRecordChillGO(Il2CppObject *go, std::vector<GcPin> &list, std::unordered_set<uintptr_t> &seen)
{
    if (!IsUnityAlive(go)) return;
    if (!IsChillGoActiveSelf(go)) return;
    bool off = false;
    void *a[1] = {&off};
    InvokeMethod(go, "SetActive", a, 1);
    uintptr_t ptr = reinterpret_cast<uintptr_t>(go);
    if (seen.insert(ptr).second)
        list.push_back(std::make_shared<GcPinImpl>(go));
}

void HideUiFieldChill(Il2CppObject *ui, const char *fieldName)
{
    if (!ui || !IsUnityAlive(ui)) return;
    auto *obj = ReadObjField(ui, fieldName);
    if (!IsUnityAlive(obj)) return;
    Il2CppObject *go = InvokeMethod(obj, "get_gameObject", nullptr, 0);
    if (!go) go = obj;
    HideAndRecordChillGO(go, gChillHiddenUiGOs, gChillHiddenUiPtrs);
}

bool IsHostileEnemyUnitForChill(Il2CppObject *u, Il2CppObject *masterOrPu)
{
    if (!IsUnityAlive(u)) return false;
    auto *pu = GetPlayerUnit();
    if (u == pu || (masterOrPu && masterOrPu == pu))
        return false;
    bool isP = false, isComp = false, isMerch = false;
    ReadValField<bool>(u, "isPlayer", isP);
    ReadValField<bool>(u, "isCompanion", isComp);
    ReadValField<bool>(u, "isMerchant", isMerch);
    if (isP || isComp || isMerch)
        return false;
    if (auto *ud = ReadObjField(u, "MyUnitData"))
    {
        int32_t team = 0;
        ReadValField<int32_t>(ud, "Team", team);
        return team == 1;
    }
    return false;
}

void Hook_Chill_UnHideUI(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
        return;
    if (gOrigChillUnHideUI) gOrigChillUnHideUI(self, method);
}

void Hook_Chill_UpdateHunger(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *ui = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(ui, "Hungry_OB");
        HideUiFieldChill(ui, "Thirst_OB");
        HideUiFieldChill(ui, "Weight_OB");
        return;
    }
    if (gOrigChillUpdateHunger) gOrigChillUpdateHunger(self, method);
}

void Hook_Chill_UpdateGear(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *ui = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(ui, "HelmatStatus");
        HideUiFieldChill(ui, "ArmorStatus");
        HideUiFieldChill(ui, "WeaponStatus");
        return;
    }
    if (gOrigChillUpdateGear) gOrigChillUpdateGear(self, method);
}

void Hook_Chill_UpdatePlayersHP(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        HideUiFieldChill(reinterpret_cast<Il2CppObject *>(self), "HPBar_Player_GameObject");
        return;
    }
    if (gOrigChillUpdatePlayersHP) gOrigChillUpdatePlayersHP(self, method);
}

void Hook_Chill_DisplayUnitHP(void *self, void *target, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *ui = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(ui, "TargetHPBar");
        HideUiFieldChill(ui, "TargetHPBar_Alt");
        return;
    }
    if (gOrigChillDisplayUnitHP) gOrigChillDisplayUnitHP(self, target, method);
}

void Hook_Chill_UpdateTargetStat(void *self, void *target, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *ui = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(ui, "TargetHPBar");
        HideUiFieldChill(ui, "TargetHPBar_Alt");
        return;
    }
    if (gOrigChillUpdateTargetStat) gOrigChillUpdateTargetStat(self, target, method);
}

void Hook_Chill_ActiveBlink(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        HideUiFieldChill(reinterpret_cast<Il2CppObject *>(self), "Blinker");
        return;
    }
    if (gOrigChillActiveBlink) gOrigChillActiveBlink(self, method);
}

void Hook_Chill_StartCCBlink(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        HideUiFieldChill(reinterpret_cast<Il2CppObject *>(self), "HPBarToBlink");
        return;
    }
    if (gOrigChillStartCCBlink) gOrigChillStartCCBlink(self, method);
}

void Hook_Chill_AllyHPBarCheck(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *u = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(u, "MyHPBar");
        HideUiFieldChill(u, "Ally_HPBar_GO");
        return;
    }
    if (gOrigChillAllyHPBarCheck) gOrigChillAllyHPBarCheck(self, method);
}

void Hook_Chill_UpdateAllyHPBar(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *u = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(u, "MyHPBar");
        HideUiFieldChill(u, "Ally_HPBar_GO");
        return;
    }
    if (gOrigChillUpdateAllyHPBar) gOrigChillUpdateAllyHPBar(self, method);
}

void Hook_Chill_GNCheck(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        HideUiFieldChill(reinterpret_cast<Il2CppObject *>(self), "GN_Mark");
        return;
    }
    if (gOrigChillGNCheck) gOrigChillGNCheck(self, method);
}

void Hook_Chill_ToggleName(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
    {
        auto *u = reinterpret_cast<Il2CppObject *>(self);
        HideUiFieldChill(u, "PlayerNameDisplayer");
        HideUiFieldChill(u, "PlayerTitleDisplayer");
        return;
    }
    if (gOrigChillToggleName) gOrigChillToggleName(self, method);
}

void Hook_Chill_IncHunger(void *self, float amt, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillIncHunger) gOrigChillIncHunger(self, amt, method);
}

void Hook_Chill_IncThirst(void *self, float amt, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillIncThirst) gOrigChillIncThirst(self, amt, method);
}

void Hook_Chill_TryCombatHT(void *self, const MethodInfo *method)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillTryCombatHT) gOrigChillTryCombatHT(self, method);
}

void Hook_Chill_SpawningPoolSpawn(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillSpawningPoolSpawn) gOrigChillSpawningPoolSpawn(self, m);
}
void Hook_Chill_ResSpawn(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillResSpawn) gOrigChillResSpawn(self, m);
}
void Hook_Chill_ResTrigger(void *self, void *col, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillResTrigger) gOrigChillResTrigger(self, col, m);
}
void Hook_Chill_CreateStalk(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillCreateStalk) gOrigChillCreateStalk(self, m);
}
void Hook_Chill_InstallMayhem(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillInstallMayhem) gOrigChillInstallMayhem(self, m);
}
void *Hook_Chill_StalkPlayer(void *self, void *res, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return nullptr;
    return gOrigChillStalkPlayer ? gOrigChillStalkPlayer(self, res, m) : nullptr;
}
void *Hook_Chill_ActivateMayhem(void *self, void *res, ChillV3 pos, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return nullptr;
    return gOrigChillActivateMayhem ? gOrigChillActivateMayhem(self, res, pos, m) : nullptr;
}
void Hook_Chill_RandClassEnc(void *self, void *tgt, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillRandClassEnc) gOrigChillRandClassEnc(self, tgt, m);
}
void Hook_Chill_SummonTwins(void *self, ChillV3 pot, void *u, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u) return;
    if (gOrigChillSummonTwins) gOrigChillSummonTwins(self, pot, u, m);
}
void Hook_Chill_UnitSpawnerSpawn(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u && self)
    {
        if (auto *u = ReadObjField(reinterpret_cast<Il2CppObject *>(self), "UnitToSpawn"))
        {
            if (IsHostileEnemyUnitForChill(u, nullptr))
                return;
        }
    }
    if (gOrigChillUnitSpawnerSpawn) gOrigChillUnitSpawnerSpawn(self, m);
}
void Hook_Chill_TpSummon(void *self, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u && self)
    {
        auto *inst = reinterpret_cast<Il2CppObject *>(self);
        auto *u = ReadObjField(inst, "UnitToSummon");
        auto *master = ReadObjField(inst, "Master_To_Defend");
        bool atkP = false;
        ReadValField<bool>(inst, "AttackPlayer", atkP);
        if (atkP || IsHostileEnemyUnitForChill(u, master))
            return;
    }
    if (gOrigChillTpSummon) gOrigChillTpSummon(self, m);
}
void *Hook_Chill_SummonUnit(void *self, void *u, ChillV3 pos, void *master, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u &&
        IsHostileEnemyUnitForChill(reinterpret_cast<Il2CppObject *>(u), reinterpret_cast<Il2CppObject *>(master)))
    {
        return nullptr;
    }
    return gOrigChillSummonUnit ? gOrigChillSummonUnit(self, u, pos, master, m) : nullptr;
}
void *Hook_Chill_SummonPlayerUnit(void *self, void *u, ChillV3 pos, void *master, const MethodInfo *m)
{
    if (gChillActiveFlag.load(std::memory_order_acquire) != 0u)
        return nullptr;
    return gOrigChillSummonPlayerUnit ? gOrigChillSummonPlayerUnit(self, u, pos, master, m) : nullptr;
}

void InstallChillHooks()
{
    if (gChillHooksInstalled.exchange(true))
        return;
#if defined(__aarch64__)
    int ok = 0;
    auto hk = [&](const char *clsName, const char *methName, int argc, void *fn, auto &origOut) {
        auto *cls = FindClassSmart(clsName, "Assembly-CSharp.dll");
        auto *m = cls ? FindMethodNG(cls, methName, argc) : nullptr;
        if (!m || !m->methodPointer) return;
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, fn, &tramp) == 0 && tramp)
        {
            origOut = reinterpret_cast<std::remove_reference_t<decltype(origOut)>>(tramp);
            ++ok;
        }
    };

    hk("UIManager",             "UnHideUI",                  0, reinterpret_cast<void *>(Hook_Chill_UnHideUI),         gOrigChillUnHideUI);
    hk("UIManager",             "UpdateHungerThristStatus",  0, reinterpret_cast<void *>(Hook_Chill_UpdateHunger),     gOrigChillUpdateHunger);
    hk("UIManager",             "UpdateGearStatus",          0, reinterpret_cast<void *>(Hook_Chill_UpdateGear),       gOrigChillUpdateGear);
    hk("UIManager",             "Update_Players_HP",         0, reinterpret_cast<void *>(Hook_Chill_UpdatePlayersHP),  gOrigChillUpdatePlayersHP);
    hk("UIManager",             "DisplayThisUnitHP",         1, reinterpret_cast<void *>(Hook_Chill_DisplayUnitHP),    gOrigChillDisplayUnitHP);
    hk("UIManager",             "Update_Current_Display_TargetStat", 1, reinterpret_cast<void *>(Hook_Chill_UpdateTargetStat), gOrigChillUpdateTargetStat);
    hk("UIManager",             "ActiveBlink",               0, reinterpret_cast<void *>(Hook_Chill_ActiveBlink),      gOrigChillActiveBlink);
    hk("UIManager",             "StartCC_BlinkSystem",       0, reinterpret_cast<void *>(Hook_Chill_StartCCBlink),     gOrigChillStartCCBlink);
    hk("Unit",                  "AllyHPBarCheck",            0, reinterpret_cast<void *>(Hook_Chill_AllyHPBarCheck),   gOrigChillAllyHPBarCheck);
    hk("Unit",                  "UpdateAllyHPBar",           0, reinterpret_cast<void *>(Hook_Chill_UpdateAllyHPBar),  gOrigChillUpdateAllyHPBar);
    hk("Unit",                  "GN_Check",                  0, reinterpret_cast<void *>(Hook_Chill_GNCheck),          gOrigChillGNCheck);
    hk("Unit",                  "ToggleNameDisplayer",       0, reinterpret_cast<void *>(Hook_Chill_ToggleName),       gOrigChillToggleName);
    hk("Unit",                  "IncreaseHunger",            1, reinterpret_cast<void *>(Hook_Chill_IncHunger),        gOrigChillIncHunger);
    hk("Unit",                  "IncreaseThirst",            1, reinterpret_cast<void *>(Hook_Chill_IncThirst),        gOrigChillIncThirst);
    hk("Unit",                  "Try_Combat_Hunger_Thirst",  0, reinterpret_cast<void *>(Hook_Chill_TryCombatHT),      gOrigChillTryCombatHT);
    hk("SpawningPool",          "Spawn",                     0, reinterpret_cast<void *>(Hook_Chill_SpawningPoolSpawn),gOrigChillSpawningPoolSpawn);
    hk("RandomEncounterScript", "Spawn",                     0, reinterpret_cast<void *>(Hook_Chill_ResSpawn),         gOrigChillResSpawn);
    hk("RandomEncounterScript", "OnTriggerEnter2D",          1, reinterpret_cast<void *>(Hook_Chill_ResTrigger),       gOrigChillResTrigger);
    hk("SceneLoader",           "CreateStalkingForce",       0, reinterpret_cast<void *>(Hook_Chill_CreateStalk),      gOrigChillCreateStalk);
    hk("SceneLoader",           "Install_Mayhem",            0, reinterpret_cast<void *>(Hook_Chill_InstallMayhem),    gOrigChillInstallMayhem);
    hk("GameManager",           "StalkPlayer",               1, reinterpret_cast<void *>(Hook_Chill_StalkPlayer),      gOrigChillStalkPlayer);
    hk("GameManager",           "ActivateRES_Mayhem",        2, reinterpret_cast<void *>(Hook_Chill_ActivateMayhem),   gOrigChillActivateMayhem);
    hk("GameManager",           "RandomClassUnit_Encounter", 1, reinterpret_cast<void *>(Hook_Chill_RandClassEnc),     gOrigChillRandClassEnc);
    hk("GameManager",           "SummonEvilTwins",           2, reinterpret_cast<void *>(Hook_Chill_SummonTwins),      gOrigChillSummonTwins);
    hk("UnitSpawner",           "Spawn",                     0, reinterpret_cast<void *>(Hook_Chill_UnitSpawnerSpawn), gOrigChillUnitSpawnerSpawn);
    hk("TeleportSummonScript",  "Summon",                    0, reinterpret_cast<void *>(Hook_Chill_TpSummon),         gOrigChillTpSummon);
    hk("GameManager",           "SummonUnit",                3, reinterpret_cast<void *>(Hook_Chill_SummonUnit),       gOrigChillSummonUnit);
    hk("GameManager",           "Summon_Playerbased_Unit",   2, reinterpret_cast<void *>(Hook_Chill_SummonPlayerUnit), gOrigChillSummonPlayerUnit);

    if (auto *ftmCls = FindClassSmart("FloatingTextManager", "Assembly-CSharp.dll"))
    {
        static const ChillFt2Fn kFt2Hooks[kMaxChillFt2Slots] = {
            Hook_Chill_Ft2<0>, Hook_Chill_Ft2<1>, Hook_Chill_Ft2<2>, Hook_Chill_Ft2<3>,
            Hook_Chill_Ft2<4>, Hook_Chill_Ft2<5>, Hook_Chill_Ft2<6>, Hook_Chill_Ft2<7>
        };
        std::unordered_set<void *> seenFtPtrs;
        size_t ft2Idx = 0;
        void *iter = nullptr;
        while (auto *m = Il2cpp::GetClassMethods(ftmCls, &iter))
        {
            const char *mn = Il2cpp::GetMethodName(m);
            if (!mn || std::strncmp(mn, "DisplayThisText", 15) != 0)
                continue;
            if (!m->methodPointer || !seenFtPtrs.insert(m->methodPointer).second)
                continue;
            uint32_t pc = Il2cpp::GetMethodParamCount(m);
            void *tramp = nullptr;
            if (pc == 2 && ft2Idx < kMaxChillFt2Slots)
            {
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(kFt2Hooks[ft2Idx]), &tramp) == 0 && tramp)
                {
                    gOrigChillFt2[ft2Idx++] = reinterpret_cast<ChillFt2Fn>(tramp);
                    ++ok;
                }
            }
            else if (pc == 3 && !gOrigChillFt3)
            {
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_Chill_Ft3), &tramp) == 0 && tramp)
                {
                    gOrigChillFt3 = reinterpret_cast<ChillFt3Fn>(tramp);
                    ++ok;
                }
            }
            else if (pc == 4 && !gOrigChillFt4)
            {
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_Chill_Ft4), &tramp) == 0 && tramp)
                {
                    gOrigChillFt4 = reinterpret_cast<ChillFt4Fn>(tramp);
                    ++ok;
                }
            }
            else if (pc == 7 && !gOrigChillFt7)
            {
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_Chill_Ft7), &tramp) == 0 && tramp)
                {
                    gOrigChillFt7 = reinterpret_cast<ChillFt7Fn>(tramp);
                    ++ok;
                }
            }
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ChillMode hooks installed=%d", ok);
#endif
}

void ApplyChillModeOnMain(bool enable, bool forceSweep)
{
    bool inGame = IsCharacterLoadedInGameOnMain();
    if (!enable || !inGame)
    {
        bool wasOn = (gChillActiveFlag.exchange(0u, std::memory_order_acq_rel) != 0u);
        MoaiNpc::SetExternalHideHud(false);

        if (wasOn)
        {
            for (const auto &p : gChillHiddenUiGOs)
            {
                auto *go = p ? p->get() : nullptr;
                if (IsUnityAlive(go))
                {
                    bool on = true;
                    void *a[1] = {&on};
                    InvokeMethod(go, "SetActive", a, 1);
                }
            }
            for (const auto &p : gChillHiddenEnemyGOs)
            {
                auto *go = p ? p->get() : nullptr;
                if (IsUnityAlive(go))
                {
                    bool on = true;
                    void *a[1] = {&on};
                    InvokeMethod(go, "SetActive", a, 1);
                }
            }
            if (inGame)
            {
                if (auto *ui = FindSingleton("UIManager"); IsUnityAlive(ui))
                {
                    InvokeMethod(ui, "UnHideUI", nullptr, 0);
                    InvokeMethod(ui, "UpdateHungerThristStatus", nullptr, 0);
                    InvokeMethod(ui, "UpdateGearStatus", nullptr, 0);
                    InvokeMethod(ui, "Update_Players_HP", nullptr, 0);
                }
                if (auto *pu = GetPlayerUnit(); IsUnityAlive(pu))
                {
                    InvokeMethod(pu, "AllyHPBarCheck", nullptr, 0);
                    InvokeMethod(pu, "GN_Check", nullptr, 0);
                    InvokeMethod(pu, "ToggleNameDisplayer", nullptr, 0);
                }
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ChillMode disabled -> restored ui=%zu enemies=%zu",
                                gChillHiddenUiGOs.size(), gChillHiddenEnemyGOs.size());
        }
        gChillHiddenUiGOs.clear();
        gChillHiddenUiPtrs.clear();
        gChillHiddenEnemyGOs.clear();
        gChillHiddenEnemyPtrs.clear();
        return;
    }

    if (forceSweep)
    {
        // Prune destroyed references across scene changes while keeping active-scene tracking clean
        auto prune = [](std::vector<GcPin> &vec, std::unordered_set<uintptr_t> &ptrSet) {
            std::vector<GcPin> kept;
            std::unordered_set<uintptr_t> keptPtrs;
            for (const auto &p : vec)
            {
                auto *o = p ? p->get() : nullptr;
                if (IsUnityAlive(o))
                {
                    keptPtrs.insert(reinterpret_cast<uintptr_t>(o));
                    kept.push_back(p);
                }
            }
            vec.swap(kept);
            ptrSet.swap(keptPtrs);
        };
        prune(gChillHiddenUiGOs, gChillHiddenUiPtrs);
        prune(gChillHiddenEnemyGOs, gChillHiddenEnemyPtrs);
    }

    const bool wasOff = (gChillActiveFlag.exchange(1u, std::memory_order_acq_rel) == 0u);
    MoaiNpc::SetExternalHideHud(true);

    if (auto *ui = FindSingleton("UIManager"); IsUnityAlive(ui))
    {
        if (wasOff || forceSweep)
            InvokeMethod(ui, "HideAllUI", nullptr, 0);
        static const char *const kUiFields[] = {
            "MobileController", "HPBar_Player_GameObject", "Stat_All", "Menu_Button",
            "Interact_Button_Parent", "Interaction_Global_GameObject", "Button_Talk",
            "Hungry_OB", "Thirst_OB", "Weight_OB", "StatusIconParentGO",
            "HelmatStatus", "ArmorStatus", "WeaponStatus",
            "TargetHPBar", "TargetHPBar_Alt", "BossIndicator", "BossHighlighter",
            "EliteIndicator", "EliteHighlighter", "AlertTrackButton",
            "Blinker", "HPBarToBlink", "DangerZoneDisplayerALL",
            "Current_Quest_Displayer", "Quest_Marker", "NewQuest_Alerter",
            "NewQuest_Alerter_QuestUpdated", "FailedQuest_Alerter", "CompletedQuest_Alerter",
            "RegionNameDisplayer_P", "LeftArrow", "RightArrow",
            "UI_Controller1", "UI_Controller2", "PowerAttack_Button", "SwawpButton",
            "Take_Button2", "Button_RemoveMine", "Button_Hack", "AttackBlock",
            "MobileDashAttackCooldownDisplayer",
            "CIAS", "EGD", "MyEXPBar", "MyEXPBar2", "SPR_EXP_Bar", "SPR_EXP_Bar_Lazy",
            "ShinyAchievementNotifier"
        };
        for (const char *fn : kUiFields)
            HideUiFieldChill(ui, fn);
    }

    if (auto *pu = GetPlayerUnit(); IsUnityAlive(pu))
    {
        HideUiFieldChill(pu, "MyHPBar");
        HideUiFieldChill(pu, "Ally_HPBar_GO");
        HideUiFieldChill(pu, "EnergyWeaponBar");
        HideUiFieldChill(pu, "GN_Mark");
        HideUiFieldChill(pu, "PlayerNameDisplayer");
        HideUiFieldChill(pu, "PlayerTitleDisplayer");
    }

    auto now = std::chrono::steady_clock::now();
    if (!wasOff && !forceSweep && (now - gLastChillSweep < std::chrono::milliseconds(850)))
        return;
    gLastChillSweep = now;

    if (auto *ftm = FindSingleton("FloatingTextManager", "Assembly-CSharp.dll"); IsUnityAlive(ftm))
        InvokeMethod(ftm, "RecallALLFloatingTexts", nullptr, 0);

    if (auto *pu = GetPlayerUnit(); IsUnityAlive(pu))
        InvokeMethod(pu, "StopCombatTimer", nullptr, 0);

    if (auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(unitCls, 512);
        auto *pu = GetPlayerUnit();
        for (const auto &sp : snap.objects)
        {
            auto *u = sp.get();
            if (!IsUnityAlive(u)) continue;

            HideUiFieldChill(u, "MyHPBar");
            HideUiFieldChill(u, "Ally_HPBar_GO");
            HideUiFieldChill(u, "EnergyWeaponBar");
            HideUiFieldChill(u, "GN_Mark");
            HideUiFieldChill(u, "PlayerNameDisplayer");
            HideUiFieldChill(u, "PlayerTitleDisplayer");

            if (IsHostileEnemyUnitForChill(u, pu))
            {
                InvokeMethod(u, "Stop_AI", nullptr, 0);
                InvokeMethod(u, "StopCombatTimer", nullptr, 0);
                if (auto *uGo = InvokeMethod(u, "get_gameObject", nullptr, 0))
                    HideAndRecordChillGO(uGo, gChillHiddenEnemyGOs, gChillHiddenEnemyPtrs);
            }
        }
    }
}
#endif // WS_HAS_SWITCH

// ============================================================
// UnitySynchronizationContext::Exec Hook (UnityMain Frame Tick)
// ============================================================
void TickPendingNightmareSpawns();
std::atomic<VoidMethodFn> gOrigSyncExec{nullptr};
std::atomic<bool> gSyncInstalling{false};

void Hook_SyncExec(void *self, const MethodInfo *method)
{
    auto orig = gOrigSyncExec.load(std::memory_order_acquire);
    while (!orig && gSyncInstalling.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
        orig = gOrigSyncExec.load(std::memory_order_acquire);
    }
    if (orig)
        orig(self, method);

    if (!gIl2cppReady.load(std::memory_order_acquire))
    {
        static Il2CppClass *sGmCls = nullptr;
        if (!sGmCls)
            sGmCls = FindClassSmart("GameManager", "Assembly-CSharp.dll");
        if (!sGmCls || !ReadStaticObjField(sGmCls, "instance"))
            return;

        Keyboard::Init();
        CrashLogger::Step("[STEP 12] Native: UnityMain -> GameManager.instance & MainDispatcher ready");
        InstallSaveSanitizerHook();
        Patch270129::gChristmasEventEnabled.store(gCfg.christmasEvent.load(std::memory_order_acquire), std::memory_order_release);
        Patch270129::InstallHooks();
        MoaiNpc::InstallHooks();
        DoorToHellVoid::InstallHooks();
        MutantJob::InstallHooks();
#if WS_HAS_PROJECTMAX
        MaxFusion::InstallHooks();
        Patch270129::gOnUnitDamagedCb = &ProjectMax::OnUnitDamagedForMax;
#if WS_EDITION == 3
        ::gPreSaveMechaSuspendCb = &MechaGodzilla::OnPreSaveSuspendMecha;
        ::gPostSaveMechaResumeCb = &MechaGodzilla::OnPostSaveResumeMecha;
#endif
#endif
        // TronBike::InstallHooks() is deferred lazily into TronBike::TickOnMain() once gameplay starts.
#if WS_HAS_SWITCH
        InstallJoxHooks();
        InstallPeaceHooks();
        InstallChillHooks();
#endif
        CrashLogger::Step("[STEP 13] Native: UnityMain -> SaveSanitizer, Patch270129 & edition hooks installed");
        gIl2cppReady.store(true, std::memory_order_release);
    }

    static bool sLoggedStep15 = false;
    static bool sLoggedStep16 = false;
    if (!sLoggedStep15)
    {
        sLoggedStep15 = true;
        CrashLogger::Step("[STEP 15] Native: UnityMain active -> MainMenu / scene ready");
    }

    constexpr size_t kMaxPerFrame = 16;
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(gMainQueueMtx);
        size_t take = std::min(kMaxPerFrame, gMainQueue.size());
        if (take > 0)
        {
            batch.reserve(take);
            for (size_t i = 0; i < take; ++i)
            {
                batch.push_back(std::move(gMainQueue.front()));
                gMainQueue.pop_front();
            }
        }
    }
    for (auto &fn : batch)
    {
        try { fn(); } catch (...) {}
    }
    try { TickPendingNightmareSpawns(); } catch (...) {}

    if (!sLoggedStep16 && IsCharacterLoadedInGameOnMain())
    {
        sLoggedStep16 = true;
        CrashLogger::Step("[STEP 16] Native: In-game PlayerUnit active");
    }

#if WS_HAS_SWITCH
    try { TickSwitchesOnMain(); } catch (...) {}
#else
    {
        static auto sLastFreeGamePoll = std::chrono::steady_clock::time_point{};
        auto now = std::chrono::steady_clock::now();
        if (now - sLastFreeGamePoll >= std::chrono::milliseconds(450))
        {
            sLastFreeGamePoll = now;
            gPlayerLoadedInGame.store(IsCharacterLoadedInGameOnMain(), std::memory_order_release);
        }
    }
#endif
    Patch270129::gChristmasEventEnabled.store(gCfg.christmasEvent.load(std::memory_order_relaxed), std::memory_order_relaxed);
    try { Patch270129::TickOnMain(); } catch (...) {}
    try { MoaiNpc::TickOnMain(); } catch (...) {}
#if WS_HAS_PROJECTMAX
    try { MaxFusion::TickEarlyRegister(); } catch (...) {}
    try { ProjectMax::TickOnMain(); } catch (...) {}
#endif
    try { OfflineColaShop::TickOnMain(); } catch (...) {}
    try { TronBike::TickOnMain(); } catch (...) {}
    try { SpeedGodStatue::TickOnMain(); } catch (...) {}
    try { ScraptownChristmas::TickOnMain(); } catch (...) {}
    try { DoorToHellVoid::TickOnMain(); } catch (...) {}
#if WS_HAS_SWITCH
    const bool qemChill = (gChillActiveFlag.load(std::memory_order_relaxed) != 0u);
#else
    const bool qemChill = false;
#endif
    try { QuickEMartHorde::TickOnMain(qemChill); } catch (...) {}
    try { MutantJob::TickOnMain(); } catch (...) {}
#if WS_EDITION == 3
    try { MechaGodzilla::TickAllOnMain(); } catch (...) {}
#endif
}

bool InstallMainDispatcher()
{
    if (gMainDispatcherInstalled.load(std::memory_order_acquire))
        return true;
    auto *cls = Il2cpp::FindClass("UnityEngine.UnitySynchronizationContext");
    if (!cls)
    {
        if (auto *coreImg = Il2cpp::GetImage("UnityEngine.CoreModule.dll"))
            cls = Il2cpp::GetClass(coreImg, "UnityEngine.UnitySynchronizationContext");
    }
    if (!cls)
    {
        if (auto *coreImg = Il2cpp::GetImage("UnityEngine.CoreModule"))
            cls = Il2cpp::GetClass(coreImg, "UnityEngine.UnitySynchronizationContext");
    }
    auto *m = cls ? FindMethodNG(cls, "Exec", 0) : nullptr;
    if (!m || !m->methodPointer)
        return false;
    gSyncInstalling.store(true, std::memory_order_release);
    void *tramp = nullptr;
    bool ok = (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SyncExec), &tramp) == 0 && tramp);
    if (ok)
    {
        gOrigSyncExec.store(reinterpret_cast<VoidMethodFn>(tramp), std::memory_order_release);
        gMainDispatcherInstalled.store(true, std::memory_order_release);
        CrashLogger::Step("[STEP 11B] Native: MainDispatcher (UnitySynchronizationContext.Exec) hooked");
    }
    gSyncInstalling.store(false, std::memory_order_release);
    return ok;
}

#if WS_HAS_DROPLIST
// ============================================================
// DropList Data Structures (4 DropLists)
// ============================================================
struct DropItem
{
    std::string id;
    std::string label;
    std::string searchKey;
    GcPin pin;
};

struct DropListState
{
    std::string key;
    std::string title;
    std::string helpDesc;
    std::string actionLabel;
    bool loaded = false;
    bool loading = false;
    bool refreshOnOpen = false;
    bool open = false;
    std::string filter;
    int selectedIdx = 0;
    std::vector<DropItem> items;
    std::function<void(DropListState &)> loadFn;
    std::function<void(const DropItem &)> actionFn;
    std::function<void()> optionsFn;
};

std::mutex gDropListMtx;

bool gSummonEnemy = false;
bool gSummonFollowPlayer = true;
std::vector<DropListState> gDropLists;

void LoadCokeShopItems(DropListState &dd)
{
    dd.items.clear();
    auto *shop = FindSingleton("CokeShop");
    if (!shop) return;
    auto *list = ReadObjField(shop, "ALL_Items");
    if (!list) return;
    int cnt = ListGetCount(list);
    std::unordered_set<std::string> seen;
    for (int i = 0; i < cnt; ++i)
    {
        auto *pkg = ListGetItem(list, i);
        if (!pkg) continue;
        std::string pid = ReadStrField(pkg, "ID");
        if (!pid.empty() && seen.insert(pid).second)
            dd.items.push_back({pid, pid, ToLowerStr(pid), std::make_shared<GcPinImpl>(pkg)});
    }
    if (seen.insert("__ws29_Predator_Shield_PR").second)
    {
        const std::string id = "__ws29_Predator_Shield_PR";
        const std::string lbl = "Predator_Shield_PR [Prestige] - Predator Heavy Shield";
        dd.items.push_back({id, lbl, ToLowerStr(lbl), nullptr});
    }
    if (seen.insert("__ws29_Predator_Shield_PR_Arctic").second)
    {
        const std::string id = "__ws29_Predator_Shield_PR_Arctic";
        const std::string lbl = "Predator_Shield_PR_Arctic [Prestige] - Predator Heavy Shield (Arctic)";
        dd.items.push_back({id, lbl, ToLowerStr(lbl), nullptr});
    }
#if WS_HAS_PROJECTMAX
    if (seen.insert("__ws29_MAX_CellFusion_Core").second)
    {
        const std::string id = "__ws29_MAX_CellFusion_Core";
        const std::string lbl = "MAX_CellFusion_Core [M.A.X] - Cellular Fusion Core";
        dd.items.push_back({id, lbl, ToLowerStr(lbl), nullptr});
    }
#endif
    std::sort(dd.items.begin(), dd.items.end(), [](const DropItem &a, const DropItem &b) {
        return a.searchKey < b.searchKey;
    });
    if (!dd.items.empty())
    {
        dd.loaded = true;
        if (dd.selectedIdx >= static_cast<int>(dd.items.size()))
            dd.selectedIdx = 0;
    }
}

void ActionCokeShop(const DropItem &it)
{
    if (it.id == "__ws29_Predator_Shield_PR" || it.id == "__ws29_Predator_Shield_PR_Arctic")
    {
        bool arctic = (it.id == "__ws29_Predator_Shield_PR_Arctic");
        PostToMain([arctic]() {
            if (!GetPlayerUnit()) return;
            Patch270129::GivePredatorShieldToPlayer(arctic);
        });
        return;
    }
#if WS_HAS_PROJECTMAX
    if (it.id == "__ws29_MAX_CellFusion_Core")
    {
        PostToMain([]() {
            if (!GetPlayerUnit()) return;
            MaxFusion::GiveFusionCoreToPlayer();
        });
        return;
    }
#endif
    auto pin = it.pin;
    PostToMain([pin]() {
        if (!GetPlayerUnit()) return;
        auto *pkg = pin ? pin->get() : nullptr;
        if (!pkg) return;
        if (auto *ue = ReadObjField(pkg, "UE_On_Purchase"))
            InvokeMethod(ue, "Invoke", nullptr, 0);
    });
}

void LoadDeathCards(DropListState &dd)
{
    dd.items.clear();
    auto *cls = FindClassSmart("DeathCard", "Assembly-CSharp.dll");
    if (!cls) return;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cls, 512);
    std::unordered_set<std::string> seen;
    for (const auto &sp : snap.objects)
    {
        auto *card = sp.get();
        if (!card) continue;
        std::string cid = ReadStrField(card, "ID");
        if (!cid.empty() && seen.insert(cid).second)
            dd.items.push_back({cid, cid, ToLowerStr(cid), std::make_shared<GcPinImpl>(card)});
    }
    std::sort(dd.items.begin(), dd.items.end(), [](const DropItem &a, const DropItem &b) {
        return a.searchKey < b.searchKey;
    });
    if (!dd.items.empty())
    {
        dd.loaded = true;
        if (dd.selectedIdx >= static_cast<int>(dd.items.size()))
            dd.selectedIdx = 0;
    }
}

void ActionDeathCard(const DropItem &it)
{
    auto pin = it.pin;
    std::string targetId = it.id;
    PostToMain([pin, targetId]() {
        if (DoorToHellVoid::IsPlayerDeathJobActive() && DoorToHellVoid::GetOwnedDeathCardCountOnMain() >= 10)
            return;
        auto *card = pin ? pin->get() : nullptr;
        auto *pu = GetPlayerUnit();
        if (!card || !pu) return;
        if (auto *cards = ReadObjField(pu, "MyDeathCards"))
        {
            bool exists = false;
            int cnt = ListGetCount(cards);
            for (int i = 0; i < cnt; ++i)
            {
                if (auto *cur = ListGetItem(cards, i))
                {
                    if (ReadStrField(cur, "ID") == targetId)
                    {
                        exists = true;
                        break;
                    }
                }
            }
            if (!exists)
            {
                void *args[] = {card};
                if (!InvokeMethod(cards, "Add", args, 1))
                    InvokeMethod(cards, "AddWithResize", args, 1);
            }
        }
        void *aArgs[] = {pu};
        InvokeMethod(card, "Apply", aArgs, 1);
        InvokeMethod(pu, "UpdateStat", nullptr, 0);
    });
}

void LoadPrefixDatas(DropListState &dd)
{
    dd.items.clear();
    auto *cls = FindClassSmart("PrefixData", "Assembly-CSharp.dll");
    if (!cls) return;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cls, 512);

    static const char *kTags[] = {"All", "Wpn", "Rng", "Mel", "Arm"};
    std::unordered_set<std::string> seen;
    std::unordered_map<std::string, int> counts;
    struct Raw { std::string id, disp, search; GcPin pin; };
    std::vector<Raw> raws;

    for (const auto &sp : snap.objects)
    {
        auto *pd = sp.get();
        if (!pd) continue;
        std::string pid = ReadStrField(pd, "ID");
        if (pid.empty() || !seen.insert(pid).second)
            continue;
        int32_t tgt = -1;
        ReadValField<int32_t>(pd, "MyEnchantTargetType", tgt);
        std::string tag = (tgt >= 0 && tgt <= 4) ? kTags[tgt] : "";

        std::string en;
        if (auto *adj = ReadObjField(pd, "Adjective"))
            en = CleanPrefixLabel(ReadStrField(adj, "text"));

        std::string base = !en.empty() ? en : pid;
        if (IsAsciiOnly(pid) && !en.empty() && ToLowerStr(pid) != ToLowerStr(en))
            base = en + " (" + pid + ")";
        std::string disp = !tag.empty() ? (base + " [" + tag + "]") : base;
        counts[disp]++;
        raws.push_back({pid, disp, ToLowerStr(disp + " " + pid), std::make_shared<GcPinImpl>(pd)});
    }

    std::unordered_map<std::string, int> used;
    for (auto &r : raws)
    {
        std::string disp = r.disp;
        if (counts[disp] > 1)
            disp += " #" + std::to_string(++used[disp]);
        dd.items.push_back({r.id, disp, r.search, r.pin});
    }
    std::sort(dd.items.begin(), dd.items.end(), [](const DropItem &a, const DropItem &b) {
        return ToLowerStr(a.label) < ToLowerStr(b.label);
    });
    if (!dd.items.empty())
    {
        dd.loaded = true;
        if (dd.selectedIdx >= static_cast<int>(dd.items.size()))
            dd.selectedIdx = 0;
    }
}

void ActionHybridBless(const DropItem &it)
{
    auto pin = it.pin;
    PostToMain([pin]() {
        auto *pd = pin ? pin->get() : nullptr;
        auto *inv = GetInventory();
        if (!pd || !inv) return;
        auto *item = ReadObjField(inv, "Current_Focused_Item");
        if (!item) return;

        WriteValField<float>(item, "Current_Durability", 100.0f);
        WriteValField<int32_t>(item, "MyPrefixClass", 4); // Legendary
        if (auto *list = ReadObjField(item, "MyPrefixs"))
        {
            void *args[] = {pd};
            InvokeMethod(list, "AddWithResize", args, 1);
        }

        std::string newName;
        if (auto *nmObj = InvokeMethod(item, "Give_Me_MyName", nullptr, 0))
        {
            newName = reinterpret_cast<Il2CppString *>(nmObj)->to_string();
            if (!newName.empty())
                WriteStrField(item, "CurrentName", newName);
        }

        struct UnityColor { float r, g, b, a; };
        bool hasPrefixColor = false;
        UnityColor prefixColor{1.f, 1.f, 1.f, 1.f};
        if (auto *colObj = InvokeMethod(item, "Give_Me_My_PrefixClass_Color", nullptr, 0))
        {
            if (auto *raw = reinterpret_cast<const UnityColor *>(Il2cpp::GetUnboxedValue(colObj)))
            {
                prefixColor = *raw;
                hasPrefixColor = true;
            }
        }

        if (auto *sel = ReadObjField(inv, "Currently_Selected_ID"))
        {
            InvokeMethod(sel, "Display", nullptr, 0);
            void *sArgs[] = {sel};
            InvokeMethod(inv, "Show_This_ID_Detail", sArgs, 1);
            InvokeMethod(inv, "SelectThisID", sArgs, 1);
        }
        InvokeMethod(inv, "UpdateNewName", nullptr, 0);
        InvokeMethod(inv, "Update_Displayers", nullptr, 0);
        if (auto *ddName = ReadObjField(inv, "DD_Item_Name"))
        {
            if (!newName.empty())
            {
                void *tArgs[] = {Il2cpp::NewString(newName.c_str())};
                InvokeMethod(ddName, "set_text", tArgs, 1);
            }
            if (hasPrefixColor)
            {
                void *cArgs[] = {&prefixColor};
                InvokeMethod(ddName, "set_color", cArgs, 1);
            }
        }
    });
}

void LoadSummonUnits(DropListState &dd)
{
    std::string prevId;
    if (dd.selectedIdx >= 0 && dd.selectedIdx < static_cast<int>(dd.items.size()))
        prevId = dd.items[dd.selectedIdx].id;

    dd.items.clear();
    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    if (!unitCls) return;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(unitCls, 1024);
    auto *pu = GetPlayerUnit();

    struct Entry { DropItem item; bool isOrigin = false; };
    std::unordered_map<std::string, Entry> byKey;

    for (const auto &sp : snap.objects)
    {
        auto *u = sp.get();
        if (!u || u == pu) continue;

        std::string goName = ReadUnityObjectName(u);
        auto stripSuffix = [&](const char *suf) {
            size_t sl = std::strlen(suf);
            if (goName.size() >= sl && goName.compare(goName.size() - sl, sl, suf) == 0)
                goName.resize(goName.size() - sl);
        };
        stripSuffix("(Clone)");
        stripSuffix("(Unit)");
        goName = TrimStr(goName);

        std::string uname, uid;
        if (auto *ud = ReadObjField(u, "MyUnitData"))
        {
            uname = TrimStr(ReadStrField(ud, "UnitName"));
            uid = TrimStr(ReadStrField(ud, "Unique_ID"));
        }

        bool isNum = goName.empty() || IsAllDigits(goName);
        std::string disp;
        if (!isNum && IsAsciiOnly(goName))
            disp = goName;
        else if (IsAsciiOnly(uname))
            disp = uname;
        else if (IsAsciiOnly(uid))
            disp = uid;

        if (disp.empty())
            continue;

        bool isOrigin = goName.find("Origin") != std::string::npos || goName.find("Variant") != std::string::npos;
        std::string key = ToLowerStr(disp);
        auto it = byKey.find(key);
        if (it == byKey.end() || (isOrigin && !it->second.isOrigin))
        {
            byKey[key] = {
                {disp, disp, ToLowerStr(disp + " " + uname + " " + uid + " " + goName), std::make_shared<GcPinImpl>(u)},
                isOrigin
            };
        }
    }

    for (auto &kv : byKey)
        dd.items.push_back(std::move(kv.second.item));
    std::sort(dd.items.begin(), dd.items.end(), [](const DropItem &a, const DropItem &b) {
        return ToLowerStr(a.label) < ToLowerStr(b.label);
    });

    if (!dd.items.empty())
    {
        dd.loaded = true;
        dd.selectedIdx = 0;
        if (!prevId.empty())
        {
            for (int i = 0; i < static_cast<int>(dd.items.size()); ++i)
            {
                if (dd.items[i].id == prevId)
                {
                    dd.selectedIdx = i;
                    break;
                }
            }
        }
    }
}

void ActionSummonUnit(const DropItem &it)
{
    auto pin = it.pin;
    bool asEnemy = gSummonEnemy;
    bool follow = gSummonFollowPlayer;
    PostToMain([pin, asEnemy, follow]() {
#if WS_HAS_SWITCH
        if (asEnemy && gCfg.chillMode.load(std::memory_order_acquire))
            return;
#endif
        auto *u = pin ? pin->get() : nullptr;
        auto *gm = GetGameManager();
        auto *pu = GetPlayerUnit();
        if (!IsUnityAlive(u) || !gm || !IsUnityAlive(pu)) return;
        float pos[3]{};
        if (!GetObjectPosition(pu, pos)) return;

        if (asEnemy)
        {
            void *args[] = {u, pos};
            auto *spawned = InvokeMethod(gm, "Summon_Playerbased_Unit", args, 2);
            if (IsUnityAlive(spawned))
                MarkUnitNonPersistentSummon(spawned);
        }
        else
        {
            // Clone safely via GameManager::SummonUnit(Unit, Vector3, Unit) instead of SummonUnit_Prisioner,
            // so template `u` is never deactivated and no corrupt HyperUnitDatabase save entry is ever created!
            void *sArgs[] = {u, pos, pu};
            auto *spawned = InvokeMethod(gm, "SummonUnit", sArgs, 3);
            if (!IsUnityAlive(spawned)) return;

            if (auto *go = InvokeMethod(spawned, "get_gameObject", nullptr, 0))
            {
                bool activeTrue = true;
                void *aArgs[] = {&activeTrue};
                InvokeMethod(go, "SetActive", aArgs, 1);
            }
            int32_t allyTeam = 0;
            void *tArgs[] = {spawned, &allyTeam};
            InvokeMethod(gm, "SwitchThisUnitTeam_Perma", tArgs, 2);
            if (auto *sud = ReadObjField(spawned, "MyUnitData"))
                WriteValField<int32_t>(sud, "Team", 0);

            if (follow)
            {
                bool beyondScene = false; // Strictly ephemeral: never persist across scenes/save-reload!
                void *fArgs[] = {&beyondScene};
                InvokeMethod(spawned, "MakeThisUnitFollowPlayer", fArgs, 1);
            }
            InvokeMethod(spawned, "Start_AI", nullptr, 0);
            MarkUnitNonPersistentSummon(spawned);
        }
    });
}

void LoadTeleportLocations(DropListState &dd)
{
    std::string prevId;
    if (dd.selectedIdx >= 0 && dd.selectedIdx < static_cast<int>(dd.items.size()))
        prevId = dd.items[dd.selectedIdx].id;

    dd.items.clear();

    struct SceneCatalogEntry
    {
        const char *sceneId;
        const char *title;
        const char *aliases;
    };
    static constexpr SceneCatalogEntry kScenes[] = {
        {"Scene05_Scraptown", "Scraptown", "scraptown scrap town moai home base"},
        {"Scene07_BulletFarm", "Bullet Farm", "bullet farm"},
        {"Scene42_SugarMension", "Sugar Mansion", "sugar mansion mension mr sugar"},
        {"Scene44_Route67", "Route 67", "route 67 router 67 death road"},
        {"Scene34_DoomPlains", "Plains of Doom (Zombieland)", "doom plains plains of doom zombieland zombie land"},
        {"Scene33_ZombieCave", "Zombie Land / Cave", "zombie land zombieland zombie cave"},
        {"Scene35_Necropolis", "Necropolis", "necropolis zombieland zombie"},
        {"Scene36_Hive", "The Hive", "the hive hive zombieland"},
        {"Scene01_Lab", "Lab-01", "lab 01 lab01 tutorial bunker"},
        {"Scene02_LabBasement", "Lab Basement", "lab basement lab01"},
        {"Scene03_UpperLevel", "Bunker-67", "bunker 67 upper level"},
        {"Scene04_Desert", "Bone Desert", "bone desert wasteland"},
        {"Scene06_Shack", "Desert Shack", "shack desert hut"},
        {"Scene08_AirplaneClub", "Airplane Club", "airplane club"},
        {"Scene09_Skullsseum", "Skullseum", "skullseum skulls seum arena"},
        {"Scene10_ Plain Of Bones", "Plain of Bones", "plain of bones"},
        {"Scene11_OldBuilding", "Old Building", "old building"},
        {"Scene12_BattleZone", "Battle Zone", "battle zone combat zone"},
        {"Scene13_MCC_Entrance", "MCC Entrance", "mcc entrance military command center"},
        {"Scene14_MCC", "MCC (Command Center)", "mcc military command center"},
        {"Scene15_MCC2", "MCC Sector 2", "mcc2 military command center 2"},
        {"Scene16_BP1", "Secret Bunker (Battle Zone)", "bp1 hidden bunker battle zone"},
        {"Scene17_VOK", "VOK (Valley of Kings)", "vok valley of kings"},
        {"Scene18_VOK_Cave", "VOK Cave", "vok cave"},
        {"Scene19_VOK_Bunker", "Pyramid / VOK Bunker", "vok bunker pyramid"},
        {"Scene20_SorchedLand", "Scorched Earth / Land", "scorched land scorched earth sorchedland"},
        {"Scene21_HolyMountain", "Holy Mountain", "holy mountain"},
        {"Scene22_HolyTemple", "Holy Temple", "holy temple"},
        {"Scene23_TwinSkullz", "Twin Skulls Inn", "twin skulls inn twin skullz"},
        {"Scene24_HMBunker", "Holy Mountain Bunker", "hm bunker holy mountain bunker"},
        {"Scene25_PZZBunker", "Area 52 Bunker", "pzz bunker area 52 bunker"},
        {"Scene26_AbadBunker", "Abandoned Bunker", "abandoned bunker abad"},
        {"Scene27_Barn", "Barn", "barn"},
        {"Scene28_OF", "Old Farm (OF)", "old farm of"},
        {"Scene29_WW", "Deadwood (Wild West)", "deadwood ww wild west"},
        {"Scene30_AndysGunShop", "Andy's Gun Shop", "andys gun shop andy deadwood"},
        {"Scene31_DSI", "Dancing Skull Inn", "dancing skull inn dsi"},
        {"Scene32_Tarsus", "Tarsus", "tarsus"},
        {"Scene37_BOG", "BOG", "bog"},
        {"Scene38_SAW", "SAW", "saw"},
        {"Scene39_SugarFarm", "Sugar Farm", "sugar farm"},
        {"Scene40_PoopPit", "Poop Pit", "poop pit"},
        {"Scene41_ShackSF", "Sugar Farm Shack", "sugar farm shack sf"},
        {"Scene43_SFBasement", "Sugar Farm Basement", "sugar farm basement sf"},
        {"Scene45_PumpkinField", "Pumpkin Field", "pumpkin field"},
        {"Scene46_QuickEMart", "Quick-E-Mart", "quick e mart quickemart"},
        {"Scene47_WillysHut", "Willy's Hut", "willys hut willy"},
        {"Scene48_DOOMSPHERE", "Doomsphere's Secret Lab", "doomsphere secret lab"},
        {"Scene49_VampireCabin", "Vampire Cabin", "vampire cabin"},
        {"Scene50_SheriffOffice", "Sheriff's Office", "sheriff office sheriffs office"},
        {"Scene51_FondacoBankWW", "Fondaco Bank (Deadwood)", "fondaco bank deadwood ww"},
    };

    std::unordered_map<std::string, std::string> liveNames;
    if (auto *nm = FindSingleton("NodeManager", "Assembly-CSharp.dll"))
    {
        if (auto *allNodes = ReadObjField(nm, "AllNodes"))
        {
            int cnt = ListGetCount(allNodes);
            for (int i = 0; i < cnt; ++i)
            {
                auto *node = ListGetItem(allNodes, i);
                if (!node || !IsUnityAlive(node)) continue;
                std::string sid = TrimStr(ReadStrField(node, "Contained_Scene_ID"));
                if (sid.empty()) continue;
                std::string title;
                if (auto *dn = ReadObjField(node, "DirectedName"))
                    title = TrimStr(ReadStrField(dn, "text"));
                if (title.empty())
                {
                    if (auto *nt = ReadObjField(node, "NodeNameText"))
                    {
                        if (auto *res = InvokeMethod(nt, "get_text", nullptr, 0))
                            title = TrimStr(reinterpret_cast<Il2CppString *>(res)->to_string());
                    }
                }
                if (!title.empty() && IsAsciiOnly(title))
                    liveNames[sid] = title;
                else
                    liveNames.emplace(sid, std::string{});
            }
        }
    }

    std::unordered_set<std::string> added;
    for (const auto &e : kScenes)
    {
        std::string sid = e.sceneId;
        added.insert(sid);
        std::string title = e.title;
        auto itLive = liveNames.find(sid);
        std::string liveAlias = (itLive != liveNames.end()) ? itLive->second : std::string{};
        std::string lbl = title + " [" + sid + "]";
        std::string sk = ToLowerStr(title + " " + sid + " " + e.aliases + " " + liveAlias);
        dd.items.push_back({sid, lbl, sk, nullptr});
    }

    for (const auto &kv : liveNames)
    {
        if (added.count(kv.first)) continue;
        std::string title = kv.second.empty() ? kv.first : kv.second;
        std::string lbl = (title == kv.first) ? kv.first : (title + " [" + kv.first + "]");
        dd.items.push_back({kv.first, lbl, ToLowerStr(lbl), nullptr});
    }

    dd.loaded = true;
    dd.selectedIdx = 0;
    if (!prevId.empty())
    {
        for (int i = 0; i < static_cast<int>(dd.items.size()); ++i)
        {
            if (dd.items[i].id == prevId)
            {
                dd.selectedIdx = i;
                break;
            }
        }
    }
}

void ActionTeleport(const DropItem &it)
{
    std::string sceneId = it.id;
    if (sceneId.empty()) return;
    PostToMain([sceneId]() {
        if (!GetGameManager() || !IsUnityAlive(GetPlayerUnit()))
            return;
        auto *smc = FindSingleton("SceneManager_Custom", "Assembly-CSharp.dll");
        if (!smc || !IsUnityAlive(smc))
            return;
        bool moving = false;
        if (ReadValField<bool>(smc, "SceneMoving", moving) && moving)
            return;

        MoaiNpc::CloseMoaiNativeUI(false);

        int32_t gateIdx = 0;
        if (auto *nm = FindSingleton("NodeManager", "Assembly-CSharp.dll"))
        {
            InvokeMethod(nm, "CloseMap", nullptr, 0);
            if (auto *scIl = Il2cpp::NewString(sceneId.c_str()))
            {
                void *qArgs[] = {scIl};
                if (auto *node = InvokeMethod(nm, "QueryThisNode_WithoutRevealCheck", qArgs, 1))
                {
                    int32_t g = 0;
                    if (ReadValField<int32_t>(node, "GateNum", g) && g >= 0 && g < 16)
                        gateIdx = g;
                }
            }
        }

        Il2CppString *target = Il2cpp::NewString(sceneId.c_str());
        if (!target) return;
        bool isLoad = false;
        void *goArgs[] = {target, &isLoad, &gateIdx};
        InvokeMethod(smc, "GoToScene", goArgs, 3);
    });
}

bool ReadAnyAchBool(Il2CppObject *obj, const char *f1, const char *f2 = nullptr, const char *f3 = nullptr)
{
    if (!obj || reinterpret_cast<uintptr_t>(obj) < 0x10000ULL)
        return false;
    bool v = false;
    if (f1 && ReadValField<bool>(obj, f1, v) && v) return true;
    if (f2 && ReadValField<bool>(obj, f2, v) && v) return true;
    if (f3 && ReadValField<bool>(obj, f3, v) && v) return true;
    return false;
}

Il2CppObject *GetActiveAchievementManager()
{
    if (auto *gm = GetGameManager())
    {
        if (auto *am = ReadObjField(gm, "MyAM"); am && IsUnityAlive(am))
            return am;
    }
    auto *am = FindSingleton("AchievementManager", "Assembly-CSharp.dll");
    return (am && IsUnityAlive(am)) ? am : nullptr;
}

bool IsAchEntryUnlocked(Il2CppObject *am, Il2CppObject *achObj, const std::string &id)
{
    if (achObj && ReadAnyAchBool(achObj, "Unlocked", "IsUnlocked", "unlocked"))
        return true;
    if (achObj)
    {
        for (const char *subF : {"Inserted_Data", "CurrentSave", "MySave", "Save", "AchievementSave"})
        {
            if (auto *sub = ReadObjField(achObj, subF))
            {
                if (ReadAnyAchBool(sub, "Unlocked", "IsUnlocked", "unlocked"))
                    return true;
            }
        }
    }
    if (auto *gm = GetGameManager())
    {
        if (auto *gd = ReadObjField(gm, "myData"))
        {
            if (auto *uList = ReadObjField(gd, "UnlockedAchievements"))
            {
                int un = ListGetCount(uList);
                for (int i = 0; i < un && i < 1024; ++i)
                {
                    if (auto *sv = ListGetItem(uList, i); sv && ReadStrField(sv, "ID") == id)
                    {
                        if (ReadAnyAchBool(sv, "Unlocked", "IsUnlocked", "unlocked"))
                            return true;
                    }
                }
            }
        }
    }
    if (am && IsUnityAlive(am) && !id.empty())
    {
        if (auto *amCls = Il2cpp::GetObjectClass(am))
        {
            if (auto *mQuery = FindMethodNG(amCls, "QueryThisAchievement", 1))
            {
                void *a[1] = {Il2cpp::NewString(id.c_str())};
                Il2CppException *ex = nullptr;
                if (auto *res = Il2cpp::RuntimeInvoke(mQuery, am, a, &ex); !ex && res)
                {
                    Il2CppType *retT = Il2cpp::GetMethodReturnType(mQuery);
                    uint8_t rt = retT ? static_cast<uint8_t>(retT->type) : 0;
                    if (rt == 0x02 && Il2cpp::GetUnboxedValue<bool>(res))
                        return true;
                    if (rt == 0x08 && Il2cpp::GetUnboxedValue<int32_t>(res) != 0)
                        return true;
                    if (rt != 0x02 && rt != 0x08 && ReadAnyAchBool(res, "Unlocked", "IsUnlocked", "unlocked"))
                        return true;
                }
            }
        }
    }
    return false;
}

void LoadAchievements(DropListState &dd)
{
    std::string prevId;
    if (dd.selectedIdx >= 0 && dd.selectedIdx < static_cast<int>(dd.items.size()))
        prevId = dd.items[dd.selectedIdx].id;
    dd.items.clear();

    auto *am = GetActiveAchievementManager();
    if (!am)
        return;

    auto *list = ReadObjField(am, "Achievements");
    if (!list)
        return;

    int cnt = ListGetCount(list);
    std::unordered_set<std::string> seen;
    for (int i = 0; i < cnt && i < 1024; ++i)
    {
        auto *ach = ListGetItem(list, i);
        if (!ach)
            continue;
        std::string id = ReadStrField(ach, "ID");
        if (id.empty())
            id = ReadStrField(ach, "CounterID");
        if (id.empty() || !seen.insert(id).second)
            continue;

        std::string disp = ReadStrField(ach, "Achievement_Name");
        if (disp.empty()) disp = ReadStrField(ach, "Name_String");
        if (disp.empty())
        {
            if (auto *nmObj = InvokeMethod(ach, "GiveMeMyName", nullptr, 0))
                disp = reinterpret_cast<Il2CppString *>(nmObj)->to_string();
        }
        if (disp.empty()) disp = id;

        bool unlocked = IsAchEntryUnlocked(am, ach, id);
        std::string lbl = std::string(unlocked ? "[OK] " : "[  ] ") + disp + " [" + id + "]";
        dd.items.push_back({id, lbl, ToLowerStr(lbl + " " + id), std::make_shared<GcPinImpl>(ach)});
    }

    std::sort(dd.items.begin(), dd.items.end(), [](const DropItem &a, const DropItem &b) {
        return a.searchKey < b.searchKey;
    });
    if (!dd.items.empty())
    {
        dd.loaded = true;
        dd.selectedIdx = 0;
        if (!prevId.empty())
        {
            for (int i = 0; i < static_cast<int>(dd.items.size()); ++i)
            {
                if (dd.items[i].id == prevId)
                {
                    dd.selectedIdx = i;
                    break;
                }
            }
        }
    }
}

bool UnlockOneAchievementOnMain(Il2CppObject *gm, Il2CppObject *am, Il2CppObject *achObj, const std::string &id, bool showPopup)
{
    if (!am || !IsUnityAlive(am) || id.empty())
        return false;

    bool before = IsAchEntryUnlocked(am, achObj, id);

    // 1. Sync SaveDataHolder TimeAttacker flags & any Achievement_Save list entries
    std::string idLow = ToLowerStr(id);
    Il2CppObject *sdhCands[2] = {
        gm ? ReadObjField(gm, "myData") : nullptr,
        ReadObjField(am, "MySDH")
    };
    for (auto *sdh : sdhCands)
    {
        if (!sdh)
            continue;
        if (idLow.find("timeattacker_1") != std::string::npos || idLow.find("timeattacker1") != std::string::npos)
            WriteValField<bool>(sdh, "TimeAttacker_1_Clear_", true);
        if (idLow.find("timeattacker_2") != std::string::npos || idLow.find("timeattacker2") != std::string::npos)
            WriteValField<bool>(sdh, "TimeAttacker_2_Clear_", true);
        if (idLow.find("timeattacker_3") != std::string::npos || idLow.find("timeattacker3") != std::string::npos || idLow.find("timeattack3") != std::string::npos)
            WriteValField<bool>(sdh, "TimeAttacker_3_Clear_", true);
        if (idLow.find("timeattacker_4") != std::string::npos || idLow.find("timeattacker4") != std::string::npos)
            WriteValField<bool>(sdh, "TimeAttacker_4_Clear_", true);
        if (idLow.find("timeattacker_5") != std::string::npos || idLow.find("timeattacker5") != std::string::npos)
            WriteValField<bool>(sdh, "TimeAttacker_5_Clear_", true);

        if (auto *sdhCls = Il2cpp::GetObjectClass(sdh))
        {
            void *iter = nullptr;
            while (FieldInfo *f = Il2cpp::GetClassFields(sdhCls, &iter))
            {
                const char *fn = Il2cpp::GetFieldName(f);
                if (!fn) continue;
                std::string fnLow = ToLowerStr(fn);
                if (fnLow.find("achieve") == std::string::npos && fnLow.find("achi") == std::string::npos)
                    continue;
                auto *lst = ReadObjField(sdh, fn);
                if (!lst) continue;
                auto *lCls = Il2cpp::GetObjectClass(lst);
                if (!lCls || !FindMethodNG(lCls, "get_Count", 0)) continue;
                int ln = ListGetCount(lst);
                for (int i = 0; i < ln && i < 1024; ++i)
                {
                    auto *sv = ListGetItem(lst, i);
                    if (!sv) continue;
                    if (ReadStrField(sv, "ID") == id)
                        WriteValField<bool>(sv, "Unlocked", true);
                }
            }
        }
    }

    // 2. Call native AchievementManager.UnlockAchievement(arg) matching actual overload type (skip if already unlocked to avoid duplicate saves)
    if (auto *amCls = Il2cpp::GetObjectClass(am); amCls && !before)
    {
        Il2CppObject *saveSub = nullptr;
        if (achObj)
        {
            for (const char *subF : {"Inserted_Data", "CurrentSave", "MySave", "Save", "AchievementSave"})
            {
                if ((saveSub = ReadObjField(achObj, subF)))
                    break;
            }
        }
        void *iter = nullptr;
        while (MethodInfo *m = Il2cpp::GetClassMethods(amCls, &iter))
        {
            const char *mn = Il2cpp::GetMethodName(m);
            if (!mn || std::strcmp(mn, "UnlockAchievement") != 0)
                continue;
            uint32_t pc = Il2cpp::GetMethodParamCount(m);
            if (pc != 1)
                continue;
            Il2CppType *pt = Il2cpp::GetMethodParam(m, 0);
            const char *ptn = pt ? Il2cpp::GetTypeName(pt) : nullptr;
            std::string ptStr = ptn ? ptn : "";
            void *arg0 = nullptr;
            if (ptStr.find("String") != std::string::npos || ptStr.find("string") != std::string::npos)
                arg0 = Il2cpp::NewString(id.c_str());
            else if (ptStr.find("Achievement_Save") != std::string::npos)
                arg0 = saveSub;
            else
                arg0 = achObj;

            if (arg0)
            {
                void *args[1] = {arg0};
                Il2CppException *ex = nullptr;
                Il2cpp::RuntimeInvoke(m, am, args, &ex);
                static std::unordered_set<std::string> sLoggedOverloads;
                if (sLoggedOverloads.insert(ptStr).second)
                {
                    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                        "UnlockAchievement: invoked overload(%s) ex=%d",
                                        ptStr.c_str(), ex ? 1 : 0);
                }
            }
        }

        // Also invoke CheckAchievement(id) if available
        if (auto *mChk = FindMethodNG(amCls, "CheckAchievement", 1))
        {
            void *ca[1] = {Il2cpp::NewString(id.c_str())};
            Il2CppException *ex = nullptr;
            Il2cpp::RuntimeInvoke(mChk, am, ca, &ex);
        }
    }

    // Bind Achievement.Inserted_Data to matching Achievement_Save in GameData.UnlockedAchievements if null (required by ReceiveReward)
    if (achObj && !ReadObjField(achObj, "Inserted_Data") && gm)
    {
        if (auto *gd = ReadObjField(gm, "myData"))
        {
            if (auto *uList = ReadObjField(gd, "UnlockedAchievements"))
            {
                int un = ListGetCount(uList);
                for (int i = 0; i < un && i < 1024; ++i)
                {
                    if (auto *sv = ListGetItem(uList, i); sv && ReadStrField(sv, "ID") == id)
                    {
                        if (auto *aCls = Il2cpp::GetObjectClass(achObj))
                        {
                            if (auto *fIns = FindFieldDeep(aCls, "Inserted_Data"))
                                Il2cpp::SetFieldValue(achObj, fIns, sv);
                        }
                        break;
                    }
                }
            }
        }
    }

    // 3. Fallback: ensure runtime Achievement / Save fields are marked unlocked if still false
    if (!IsAchEntryUnlocked(am, achObj, id) && achObj)
    {
        WriteValField<bool>(achObj, "Unlocked", true);
        WriteValField<bool>(achObj, "IsUnlocked", true);
        WriteValField<bool>(achObj, "unlocked", true);
        for (const char *subF : {"Inserted_Data", "CurrentSave", "MySave", "Save", "AchievementSave"})
        {
            if (auto *sub = ReadObjField(achObj, subF))
            {
                WriteValField<bool>(sub, "Unlocked", true);
                WriteValField<bool>(sub, "IsUnlocked", true);
                WriteValField<bool>(sub, "unlocked", true);
            }
        }
    }

    if (showPopup)
    {
        if (auto *ui = FindSingleton("UIManager", "Assembly-CSharp.dll"))
        {
            if (auto *uiCls = Il2cpp::GetObjectClass(ui))
            {
                void *iter = nullptr;
                while (MethodInfo *m = Il2cpp::GetClassMethods(uiCls, &iter))
                {
                    const char *mn = Il2cpp::GetMethodName(m);
                    if (!mn || std::strcmp(mn, "DisplayAchievementUnlock") != 0)
                        continue;
                    if (Il2cpp::GetMethodParamCount(m) != 1)
                        continue;
                    Il2CppType *pt = Il2cpp::GetMethodParam(m, 0);
                    const char *ptn = pt ? Il2cpp::GetTypeName(pt) : nullptr;
                    std::string ptStr = ptn ? ptn : "";
                    void *arg0 = (ptStr.find("String") != std::string::npos || ptStr.find("string") != std::string::npos)
                        ? static_cast<void *>(Il2cpp::NewString(id.c_str()))
                        : static_cast<void *>(achObj);
                    if (arg0)
                    {
                        void *ua[1] = {arg0};
                        Il2CppException *ex = nullptr;
                        Il2cpp::RuntimeInvoke(m, ui, ua, &ex);
                        break;
                    }
                }
            }
        }
    }

    InvokeMethod(am, "UpdateAM", nullptr, 0);
    bool after = IsAchEntryUnlocked(am, achObj, id);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "UnlockAchievement: id=%s before=%d after=%d",
                        id.c_str(), before ? 1 : 0, after ? 1 : 0);
    return after || !before;
}

void RefreshAchievementDropListOnMain()
{
    for (auto &dd : gDropLists)
    {
        if (dd.key != "achievement")
            continue;
        DropListState scratch;
        scratch.key = dd.key;
        {
            std::lock_guard<std::mutex> lk(gDropListMtx);
            scratch.selectedIdx = dd.selectedIdx;
            scratch.items = dd.items;
        }
        LoadAchievements(scratch);
        std::lock_guard<std::mutex> lk(gDropListMtx);
        dd.items = std::move(scratch.items);
        dd.selectedIdx = scratch.selectedIdx;
        dd.loaded = true;
    }
}

void ActionUnlockAchievement(const DropItem &it)
{
    std::string id = it.id;
    auto pin = it.pin;
    PostToMain([id, pin]() {
        auto *gm = GetGameManager();
        auto *am = GetActiveAchievementManager();
        if (!am) return;
        auto *ach = pin ? pin->get() : nullptr;
        UnlockOneAchievementOnMain(gm, am, ach, id, true);
        RefreshAchievementDropListOnMain();
    });
}

void ActionUnlockAllAchievements()
{
    PostToMain([]() {
        auto *gm = GetGameManager();
        auto *am = GetActiveAchievementManager();
        if (!am) return;
        auto *list = ReadObjField(am, "Achievements");
        if (!list) return;
        int cnt = ListGetCount(list);
        int okCount = 0;
        for (int i = 0; i < cnt && i < 1024; ++i)
        {
            auto *ach = ListGetItem(list, i);
            if (!ach) continue;
            std::string id = ReadStrField(ach, "ID");
            if (id.empty()) id = ReadStrField(ach, "CounterID");
            if (id.empty()) continue;
            if (UnlockOneAchievementOnMain(gm, am, ach, id, false))
                ++okCount;
        }
        RefreshAchievementDropListOnMain();
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "UnlockAchievement: UnlockAll processed=%d/%d", okCount, cnt);
    });
}

#endif // WS_HAS_DROPLIST

// ============================================================
// Click Tab Actions (8 Features)
// ============================================================
void ActionFreeBattlePass()
{
    PostToMain([]() {
        if (auto *shop = FindSingleton("CokeShop"))
            InvokeMethod(shop, "OnPurchase_BattlePass", nullptr, 0);
    });
}

void ActionRecreateCharacter()
{
    PostToMain([]() {
        if (!GetPlayerUnit())
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ActionRecreateCharacter: skipped (no PlayerUnit)");
            return;
        }

        auto *ui = FindSingleton("UIManager");
        if (ui)
            InvokeMethod(ui, "Open_Player_Inventory", nullptr, 0);

        auto *inv = GetInventory();
        if (!inv)
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ActionRecreateCharacter: inv=null ui=%p", ui);
            return;
        }

        // Focus the newest item in the player's inventory so Inventory::DoRecreation() has valid selection
        InvokeMethod(inv, "OnSortButtonClick_Newest", nullptr, 0);

        auto hasValidSelection = [&]() -> bool {
            auto *sel = ReadObjField(inv, "Currently_Selected_ID");
            return sel && ReadObjField(sel, "Displayed_Item") != nullptr;
        };

        if (!hasValidSelection())
        {
            if (auto *dispList = ReadObjField(inv, "Item_Displayers_To_Use"))
            {
                int sz = ListGetCount(dispList);
                for (int i = 0; i < sz; ++i)
                {
                    auto *disp = ListGetItem(dispList, i);
                    if (disp && ReadObjField(disp, "Displayed_Item"))
                    {
                        void *a[1] = {disp};
                        InvokeMethod(inv, "OnItemClick", a, 1);
                        if (hasValidSelection())
                            break;
                    }
                }
            }
        }

        auto *sel = ReadObjField(inv, "Currently_Selected_ID");
        auto *item = sel ? ReadObjField(sel, "Displayed_Item") : nullptr;
        auto *unit = ReadObjField(inv, "Current_Inventory_Unit");
        if (!sel || !item || !unit)
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ActionRecreateCharacter: cannot run DoRecreation (empty bag?) inv=%p sel=%p item=%p unit=%p",
                                inv, sel, item, unit);
            return;
        }

        auto *cls = Il2cpp::GetObjectClass(inv);
        auto *m = FindMethodNG(cls, "DoRecreation", 0);
        Il2CppException *exc = nullptr;
        if (m)
            Il2cpp::RuntimeInvoke(m, inv, nullptr, &exc);

        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ActionRecreateCharacter: DoRecreation inv=%p sel=%p item=%p unit=%p exc=%p",
                            inv, sel, item, unit, exc);
    });
}

void ActionDoorToHell()
{
    PostToMain([]() {
        if (DoorToHellVoid::IsPlayerDeathJobActive() && DoorToHellVoid::GetOwnedDeathCardCountOnMain() >= 10)
            return;
        if (auto *ui = FindSingleton("UIManager"))
            InvokeMethod(ui, "OpenDeathCardSelector", nullptr, 0);
    });
}

void ActionUnlockAllCompanion()
{
    PostToMain([]() {
        auto *cem = FindSingleton("ChoiceEventManager");
        auto *cdCls = FindClassSmart("CompanionDisplayer", "Assembly-CSharp.dll");
        if (cem && cdCls)
        {
            auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cdCls, 32);
            std::unordered_set<std::string> done;
            for (const auto &sp : snap.objects)
            {
                auto *cd = sp.get();
                if (!cd) continue;
                auto *comp = ReadObjField(cd, "ThisCompanion");
                auto *ud = comp ? ReadObjField(comp, "MyUnitData") : nullptr;
                std::string cid = ud ? ReadStrField(ud, "Unique_ID") : "";
                if (!cid.empty() && done.insert(cid).second)
                {
                    void *args[] = {Il2cpp::NewString(cid.c_str())};
                    InvokeMethod(cem, "UnlockCompanion", args, 1);
                }
            }
        }
        if (auto *shop = FindSingleton("CokeShop"))
            InvokeMethod(shop, "UnlockDoggy", nullptr, 0);
    });
}

void ActionLearnThisPerk()
{
    PostToMain([]() {
        if (auto *pm = FindSingleton("Perk_CharInfo_Manager"))
            InvokeMethod(pm, "LearnPerk", nullptr, 0);
    });
}

void ActionLearnAbilitySubPerk()
{
    PostToMain([]() {
        if (auto *ap = FindSingleton("AbilityPanel"))
            InvokeMethod(ap, "Learn_AbilitySubPerks", nullptr, 0);
    });
}

struct PendingNightmareSpawn
{
    GcPin gmPin;
    GcPin bossPin;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
static std::deque<PendingNightmareSpawn> gPendingNightmareSpawns;
static std::vector<GcPin> gCachedNightmareBosses;
static MethodInfo *gCachedSummonPlayerBasedM = nullptr;

static void EnsureNightmareBossPool(Il2CppObject *pu)
{
    for (size_t i = 0; i < gCachedNightmareBosses.size(); )
    {
        Il2CppObject *u = gCachedNightmareBosses[i] ? gCachedNightmareBosses[i]->get() : nullptr;
        if (!u || u == pu || !IsUnityAlive(u) || IsEphemeralModSummon(u))
            gCachedNightmareBosses.erase(gCachedNightmareBosses.begin() + static_cast<ptrdiff_t>(i));
        else
            ++i;
    }
    if (gCachedNightmareBosses.size() >= 3)
        return;

    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    if (!unitCls) return;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(unitCls, 1024);

    FieldInfo *fUd = FindFieldDeep(unitCls, "MyUnitData");
    FieldInfo *fEc = nullptr;
    struct BossCand { GcPin pin; bool isOrigin = false; };
    std::unordered_map<std::string, BossCand> byKey;
    std::unordered_set<uintptr_t> seenPtrs;

    for (const auto &sp : snap.objects)
    {
        auto *u = sp.get();
        if (!u || u == pu || !IsUnityAlive(u) || IsEphemeralModSummon(u)) continue;
        if (!seenPtrs.insert(reinterpret_cast<uintptr_t>(u)).second) continue;

        auto *ud = fUd ? Il2cpp::GetFieldValueObject(u, fUd) : ReadObjField(u, "MyUnitData");
        if (!ud) continue;
        if (!fEc)
        {
            if (auto *udCls = Il2cpp::GetObjectClass(ud))
                fEc = FindFieldDeep(udCls, "MyEnemyClass");
        }
        int32_t ec = 0;
        if (fEc)
        {
            if (auto *boxed = Il2cpp::GetFieldValueObject(ud, fEc))
                ec = Il2cpp::GetUnboxedValue<int32_t>(boxed);
        }
        else if (!ReadValField<int32_t>(ud, "MyEnemyClass", ec))
        {
            continue;
        }
        if (ec != 2) continue;

        std::string goName = ReadUnityObjectName(u);
        const bool isClone = (goName.find("(Clone)") != std::string::npos);
        const bool isOrigin = !isClone && (goName.find("Origin") != std::string::npos || goName.find("Variant") != std::string::npos);
        std::string key = ToLowerStr(ReadStrField(ud, "Unique_ID"));
        if (key.empty())
            key = ToLowerStr(goName);

        auto it = byKey.find(key);
        if (it == byKey.end() || (!isClone && !it->second.isOrigin && isOrigin))
            byKey[key] = {std::make_shared<GcPinImpl>(u), isOrigin};
    }

    gCachedNightmareBosses.clear();
    gCachedNightmareBosses.reserve(byKey.size());
    for (auto &kv : byKey)
        gCachedNightmareBosses.push_back(std::move(kv.second.pin));
}

void TickPendingNightmareSpawns()
{
    if (gPendingNightmareSpawns.empty())
        return;
#if WS_HAS_SWITCH
    if (gCfg.chillMode.load(std::memory_order_acquire))
    {
        gPendingNightmareSpawns.clear();
        return;
    }
#endif
    PendingNightmareSpawn job = std::move(gPendingNightmareSpawns.front());
    gPendingNightmareSpawns.pop_front();

    auto *g = job.gmPin ? job.gmPin->get() : nullptr;
    auto *b = job.bossPin ? job.bossPin->get() : nullptr;
    if (!g || !IsUnityAlive(b))
        return;

    if (!gCachedSummonPlayerBasedM)
    {
        if (auto *gmCls = Il2cpp::GetObjectClass(g))
            gCachedSummonPlayerBasedM = FindMethodNG(gmCls, "Summon_Playerbased_Unit", 2);
    }
    if (!gCachedSummonPlayerBasedM)
        return;

    float pos[3] = {job.x, job.y, job.z};
    void *args[2] = {b, pos};
    Il2CppException *exc = nullptr;
    auto *spawned = Il2cpp::RuntimeInvoke(gCachedSummonPlayerBasedM, g, args, &exc);
    if (!exc && spawned && IsUnityAlive(spawned))
        MarkUnitNonPersistentSummon(spawned);
}

void ActionExtremelyNightMare()
{
    PostToMain([]() {
#if WS_HAS_SWITCH
        if (gCfg.chillMode.load(std::memory_order_acquire))
            return;
#endif
        auto *gm = GetGameManager();
        auto *pu = GetPlayerUnit();
        if (!gm || !pu) return;
        float basePos[3]{};
        if (!GetObjectPosition(pu, basePos)) return;

        EnsureNightmareBossPool(pu);
        if (gCachedNightmareBosses.empty()) return;

        static std::mt19937 rng(std::random_device{}());
        std::uniform_int_distribution<size_t> dist(0, gCachedNightmareBosses.size() - 1);
        constexpr int kCount = 10;
        constexpr float kSpacing = 1.0f;
        const float half = (kCount - 1) * 0.5f;
        auto gmPin = std::make_shared<GcPinImpl>(gm);

        for (int i = 0; i < kCount; ++i)
        {
            if (gPendingNightmareSpawns.size() >= 30)
                break;
            gPendingNightmareSpawns.push_back({
                gmPin,
                gCachedNightmareBosses[dist(rng)],
                basePos[0] + (i - half) * kSpacing,
                basePos[1],
                basePos[2]
            });
        }
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ExtremelyNightMare: queued 10 staggered bosses (pool=%zu pending=%zu)",
                            gCachedNightmareBosses.size(), gPendingNightmareSpawns.size());
    });
}

void ActionMayHemInComing()
{
    PostToMain([]() {
#if WS_HAS_SWITCH
        if (gCfg.chillMode.load(std::memory_order_acquire))
            return;
#endif
        auto *gm = GetGameManager();
        auto *pu = GetPlayerUnit();
        if (!gm || !pu) return;
        float pos[3]{};
        if (!GetObjectPosition(pu, pos)) return;
        auto *prefab = ReadObjField(gm, "MeyhemOrigin");
        if (!prefab) return;

        auto *uobjCls = Il2cpp::FindClass("UnityEngine.Object");
        auto *instM = uobjCls ? FindMethodNG(uobjCls, "Instantiate", 1) : nullptr;
        if (!instM) return;
        void *iArgs[] = {prefab};
        Il2CppException *exc = nullptr;
        auto *clone = Il2cpp::RuntimeInvoke(instM, nullptr, iArgs, &exc);
        if (exc || !clone) return;

        if (auto *tf = InvokeMethod(clone, "get_transform", nullptr, 0))
        {
            void *pArgs[] = {pos};
            InvokeMethod(tf, "set_position", pArgs, 1);
        }
        if (auto *msCls = FindClassSmart("MayhemShrine", "Assembly-CSharp.dll"))
        {
            if (auto *typeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(msCls)))
            {
                void *cArgs[] = {typeObj};
                if (auto *comp = InvokeMethod(clone, "GetComponent", cArgs, 1))
                    InvokeMethod(comp, "Install", nullptr, 0);
            }
        }
    });
}

// ============================================================
// UI Drawing ("Wasteland Story Menu by Maxleverup2")
// ============================================================
struct MenuPalette
{
    ImVec4 windowBg;
    ImVec4 headerBg;
    ImVec4 panelBg;
    ImVec4 controlBg;
    ImVec4 controlHover;
    ImVec4 controlActive;
    ImVec4 tabActiveBg;
    ImVec4 tabActiveBorder;
    ImVec4 accent;
    ImVec4 accentHover;
    ImVec4 border;
    ImVec4 divider;
    ImVec4 text;
    ImVec4 textMuted;
    ImVec4 scrollGrab;
};

const MenuPalette &CurrentPalette()
{
    static constexpr MenuPalette kPalettes[3] = {
        // 0: Navy Blue (Default — tranlong404 dark obsidian-navy match)
        {
            ImVec4(0.067f, 0.086f, 0.133f, 0.96f), // windowBg  (#111622)
            ImVec4(0.063f, 0.082f, 0.125f, 0.98f), // headerBg  (#101520)
            ImVec4(0.082f, 0.106f, 0.161f, 0.98f), // panelBg   (#151B29)
            ImVec4(0.114f, 0.145f, 0.212f, 1.00f), // controlBg (#1D2536)
            ImVec4(0.153f, 0.196f, 0.290f, 1.00f), // controlHover (#27324A)
            ImVec4(0.180f, 0.345f, 0.620f, 1.00f), // controlActive (#2E589E)
            ImVec4(0.180f, 0.345f, 0.620f, 1.00f), // tabActiveBg (#2E589E)
            ImVec4(0.310f, 0.510f, 0.850f, 0.90f), // tabActiveBorder
            ImVec4(0.310f, 0.620f, 1.000f, 1.00f), // accent (#4F9EFF)
            ImVec4(0.420f, 0.700f, 1.000f, 1.00f), // accentHover
            ImVec4(0.157f, 0.204f, 0.294f, 0.95f), // border (#28344B)
            ImVec4(0.145f, 0.188f, 0.275f, 0.95f), // divider
            ImVec4(0.902f, 0.925f, 0.965f, 1.00f), // text (#E6ECF6)
            ImVec4(0.510f, 0.569f, 0.667f, 1.00f), // textMuted (#8291AA)
            ImVec4(0.431f, 0.482f, 0.569f, 0.85f), // scrollGrab (#6E7B91)
        },
        // 1: Apple Dark
        {
            ImVec4(0.071f, 0.075f, 0.090f, 0.96f), // windowBg (#121317)
            ImVec4(0.067f, 0.071f, 0.086f, 0.98f), // headerBg
            ImVec4(0.094f, 0.102f, 0.125f, 0.98f), // panelBg (#181A20)
            ImVec4(0.133f, 0.145f, 0.180f, 1.00f), // controlBg (#22252E)
            ImVec4(0.180f, 0.196f, 0.243f, 1.00f), // controlHover
            ImVec4(0.039f, 0.460f, 0.900f, 1.00f), // controlActive
            ImVec4(0.039f, 0.518f, 1.000f, 1.00f), // tabActiveBg (#0A84FF)
            ImVec4(0.280f, 0.640f, 1.000f, 0.90f), // tabActiveBorder
            ImVec4(0.039f, 0.518f, 1.000f, 1.00f), // accent (#0A84FF)
            ImVec4(0.250f, 0.630f, 1.000f, 1.00f), // accentHover
            ImVec4(0.196f, 0.212f, 0.255f, 0.95f), // border
            ImVec4(0.175f, 0.190f, 0.230f, 0.95f), // divider
            ImVec4(0.941f, 0.949f, 0.969f, 1.00f), // text
            ImVec4(0.560f, 0.585f, 0.645f, 1.00f), // textMuted
            ImVec4(0.450f, 0.480f, 0.545f, 0.85f), // scrollGrab
        },
        // 2: Amethyst Purple
        {
            ImVec4(0.075f, 0.067f, 0.110f, 0.96f), // windowBg (#13111C)
            ImVec4(0.070f, 0.062f, 0.104f, 0.98f), // headerBg
            ImVec4(0.102f, 0.090f, 0.149f, 0.98f), // panelBg (#1A1726)
            ImVec4(0.141f, 0.122f, 0.208f, 1.00f), // controlBg (#241F35)
            ImVec4(0.192f, 0.165f, 0.282f, 1.00f), // controlHover
            ImVec4(0.427f, 0.259f, 0.780f, 1.00f), // controlActive
            ImVec4(0.427f, 0.259f, 0.780f, 1.00f), // tabActiveBg (#6D42C7)
            ImVec4(0.655f, 0.545f, 0.980f, 0.90f), // tabActiveBorder
            ImVec4(0.655f, 0.545f, 0.980f, 1.00f), // accent (#A78BFA)
            ImVec4(0.750f, 0.660f, 1.000f, 1.00f), // accentHover
            ImVec4(0.220f, 0.192f, 0.314f, 0.95f), // border
            ImVec4(0.196f, 0.172f, 0.286f, 0.95f), // divider
            ImVec4(0.925f, 0.914f, 0.976f, 1.00f), // text
            ImVec4(0.588f, 0.561f, 0.690f, 1.00f), // textMuted
            ImVec4(0.470f, 0.435f, 0.600f, 0.85f), // scrollGrab
        },
    };
    return kPalettes[std::clamp(gCfg.themeIdx, 0, 2)];
}

void ApplyMenuStyle()
{
    const MenuPalette &pal = CurrentPalette();
    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding = 10.f;
    st.ChildRounding = 8.f;
    st.FrameRounding = 6.f;
    st.PopupRounding = 8.f;
    st.TabRounding = 6.f;
    st.GrabRounding = 5.f;
    st.ScrollbarRounding = 99.f;
    st.ScrollbarSize = 11.f;
    st.GrabMinSize = 18.f;
    st.WindowPadding = ImVec2(12.f, 10.f);
    st.FramePadding = ImVec2(10.f, 7.f);
    st.ItemSpacing = ImVec2(10.f, 9.f);
    st.WindowBorderSize = 1.2f;
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 1.0f;
    st.PopupBorderSize = 1.0f;

    ImVec4 *c = st.Colors;
    c[ImGuiCol_WindowBg] = pal.windowBg;
    c[ImGuiCol_ChildBg] = pal.panelBg;
    c[ImGuiCol_PopupBg] = pal.panelBg;
    c[ImGuiCol_Border] = pal.border;
    c[ImGuiCol_Separator] = pal.divider;
    c[ImGuiCol_Text] = pal.text;
    c[ImGuiCol_TextDisabled] = pal.textMuted;
    c[ImGuiCol_TitleBg] = pal.headerBg;
    c[ImGuiCol_TitleBgActive] = pal.headerBg;
    c[ImGuiCol_TitleBgCollapsed] = pal.headerBg;
    c[ImGuiCol_FrameBg] = pal.controlBg;
    c[ImGuiCol_FrameBgHovered] = pal.controlHover;
    c[ImGuiCol_FrameBgActive] = pal.controlActive;
    c[ImGuiCol_Button] = pal.controlBg;
    c[ImGuiCol_ButtonHovered] = pal.controlHover;
    c[ImGuiCol_ButtonActive] = pal.tabActiveBg;
    c[ImGuiCol_Tab] = pal.controlBg;
    c[ImGuiCol_TabHovered] = pal.controlHover;
    c[ImGuiCol_TabActive] = pal.tabActiveBg;
    c[ImGuiCol_Header] = pal.tabActiveBg;
    c[ImGuiCol_HeaderHovered] = pal.controlHover;
    c[ImGuiCol_HeaderActive] = pal.tabActiveBg;
    c[ImGuiCol_CheckMark] = pal.accent;
    c[ImGuiCol_SliderGrab] = pal.accent;
    c[ImGuiCol_SliderGrabActive] = pal.accentHover;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.f, 0.f, 0.f, 0.08f);
    c[ImGuiCol_ScrollbarGrab] = pal.scrollGrab;
    c[ImGuiCol_ScrollbarGrabHovered] = pal.accent;
    c[ImGuiCol_ScrollbarGrabActive] = pal.accentHover;
}

// ============================================================
// Multi-Language Localization (0 = English [default], 1 = Japanese, 2 = Vietnamese)
// Menu window title ("Wasteland Story Menu by Maxleverup2") + VIP badge stay fixed.
// ============================================================
struct LangPack
{
    const char *toggleHide;
    const char *toggleOpen;

    const char *tabClick;
#if WS_HAS_SWITCH
    const char *tabSwitch;
#endif
#if WS_HAS_DROPLIST
    const char *tabDropList;
#endif
#if WS_HAS_BACKUP
    const char *tabBackup;
#endif
    const char *tabSetting;

    const char *closeBtn;
#if WS_HAS_DROPLIST
    const char *selectPlaceholder;
    const char *searchPlaceholder;
    const char *noMatch;
#endif
#if WS_HAS_SWITCH
    const char *switchMainMenuWarn;
#endif

    // Click labels & descriptions
    const char *clkBpLbl, *clkBpDesc;
    const char *clkRecLbl, *clkRecDesc;
    const char *clkDthLbl, *clkDthDesc;
    const char *clkUacLbl, *clkUacDesc;
    const char *clkLtpLbl, *clkLtpDesc;
    const char *clkLaspLbl, *clkLaspDesc;
    const char *clkEnmLbl, *clkEnmDesc;
    const char *clkMhcLbl, *clkMhcDesc;

#if WS_HAS_SWITCH
    // Switch labels & descriptions
    const char *swInsLbl, *swInsDesc;
    const char *swGoldLbl, *swGoldDesc;
    const char *swCdLbl, *swCdDesc;
    const char *swBossLbl, *swBossDesc;
    const char *swGiantLbl, *swGiantDesc;
    const char *swPeaceLbl, *swPeaceDesc;
    const char *swChillLbl, *swChillDesc;
#endif

#if WS_HAS_DROPLIST
    // DropList titles, action buttons & descriptions
    const char *ddCokeTitle, *ddCokeAct, *ddCokeDesc;
    const char *ddDcTitle, *ddDcAct, *ddDcDesc;
    const char *ddBlessTitle, *ddBlessAct, *ddBlessDesc;
    const char *ddSummonTitle, *ddSummonAct, *ddSummonDesc;
    const char *ddTeleportTitle, *ddTeleportAct, *ddTeleportDesc;
    const char *ddAchTitle, *ddAchAct, *ddAchDesc, *ddAchUnlockAll;
    const char *ddEnemyCb, *ddFollowCb;
#endif

#if WS_HAS_BACKUP
    // Backup tab
    const char *bkBackupBtn;
    const char *bkRestoreBtn;
    const char *bkRestartBtn;
#endif

    // Setting tab
    const char *setLangLbl;
    const char *setFontLbl;
    const char *setThemeLbl;
    const char *setToggleSizeLbl;
    const char *setShowToggleLbl;
    const char *setTransToggleLbl;
    const char *setChristmasLbl;
    const char *setCreditTitle;
    const char *fontScales[5];
#if WS_EDITION == 0
    // Free edition password gate (in-memory only, prompted every launch)
    const char *pwPrompt;
    const char *pwPlaceholder;
    const char *pwUnlockBtn;
    const char *pwWrongErr;
#endif
};

const LangPack kLangPacks[3] = {
    // 0: English (Default)
    {
        "Menu: Hide", "Menu: Open",
        "Click",
#if WS_HAS_SWITCH
        "Switch",
#endif
#if WS_HAS_DROPLIST
        "DropList",
#endif
#if WS_HAS_BACKUP
        "Backup",
#endif
        "Setting",
        "Close",
#if WS_HAS_DROPLIST
        "Select...", "Search...", "No match",
#endif
#if WS_HAS_SWITCH
        "Only available after loading a character into the game (disabled on Main Menu). Saved switches stay checked and apply automatically once loaded.",
#endif
        "FreeBattlePass", "Click to claim BattlePass for free.",
        "RecreateMyCharacter", "Recreate your character for free (loses the newest item in your inventory).",
        "DoorToHell", "Activate the Death God's blessing. You can hold as many DeathCards as you want, as long as you can handle them.",
        "UnlockAllCompanion", "As the name says - unlocks all companions.",
        "LearnThisPerk", "Learn any selected perk in the Character Info window, as long as you have enough skill points.",
        "LearnThisAbilitySubPerk", "Learn any selected ability sub-perk in the Ability window, as long as you have enough skill points.",
        "ExtremelyNightMare", "Immediately summons 10 random Boss units nearby.",
        "MayHemInComing", "Try it and find out.",
#if WS_HAS_SWITCH
        "Enhanced Insurance", "Jox enhancement succeeds 100% of the time, but costs 10% of your total scrap per enhancement.",
        "Golden Disposer", "Receive 5x value when disassembling equipment and items.",
        "HaftCooldown", "Reduces your ability cooldowns by half.",
        "I'm a PlayerBoss", "Turns your character into a Boss. Reload your character to display the Boss Aura.",
        "GiantUnit", "Enlarges your character by multiple times.",
        "PeaceMode", "All other units stand still in place and stop fighting you. You cannot damage them either until this switch is turned off.",
        "Chill Mode", "Hides all game UI buttons, bars, hunger/thirst icons, and status clutter for a clean scenic view. Blocks all enemy spawning while active.",
#endif
#if WS_HAS_DROPLIST
        "Coke Shop Giver", "Add", "Pick and claim any shop pack you want.",
        "DeathCard Giver", "Add", "Pick any DeathCard you want and add it.",
        "Bless my equipment with hybrid enchanment", "Call", "Restores equipment durability to 100 and upgrades it to Legendary Hybrid.",
        "Summon Unit", "Summon", "As the name says - summons any unit.",
        "Teleport", "Warp", "Immediately teleports your character to any location/scene in the game.",
        "Unlock Achievement", "Unlock", "Pick any achievement and unlock it immediately (or tap Unlock All).", "Unlock All",
        "Enemy", "Follow Player",
#endif
#if WS_HAS_BACKUP
        "Backup Data (Download/WastelandStory Backup)",
        "Restore Data (Pick .zip)",
        "Restart Game",
#endif
        "Language", "Font Size", "Theme", "Toggle Size", "Top-Center Toggle", "Transparent Toggle", "Christmas Event (Quest & Town Snow)", "Credit",
        {"Smaller (0.5x)", "Small (0.75x)", "Default (1.0x)", "Large (1.25x)", "Larger (1.5x)"},
#if WS_EDITION == 0
        "Enter password to unlock Free version:", "Password...", "Unlock", "Wrong password! Try again.",
#endif
    },
    // 1: Japanese
    {
        "メニュー: 非表示", "メニュー: 表示",
        "クリック",
#if WS_HAS_SWITCH
        "スイッチ",
#endif
#if WS_HAS_DROPLIST
        "ドロップリスト",
#endif
#if WS_HAS_BACKUP
        "バックアップ",
#endif
        "設定",
        "閉じる",
#if WS_HAS_DROPLIST
        "選択...", "検索...", "一致なし",
#endif
#if WS_HAS_SWITCH
        "キャラクターをロードしてゲーム内に入った後のみ操作できます（メインメニューでは無効）。保存されたスイッチはチェック状態を維持し、ゲーム内で自動適用されます。",
#endif
        "無料バトルパス", "クリックしてバトルパスを無料で受け取ります。",
        "キャラクター再作成", "無料でキャラクターを作り直します（インベントリの最新アイテムを1つ消費します）。",
        "地獄への扉", "死神の祝福を発動します。耐えられる限り、何枚でもデスカードを所持できます。",
        "全仲間アンロック", "名前の通り、すべての仲間を解放します。",
        "このパークを習得", "スキルポイントが足りていれば、キャラクター情報画面の任意のパークを習得できます。",
        "アビリティサブパーク習得", "スキルポイントが足りていれば、アビリティ画面の任意のサブパークを習得できます。",
        "極限ナイトメア", "ランダムなボスを10体即座に召喚します。",
        "メイヘム襲来", "使ってみればわかります。",
#if WS_HAS_SWITCH
        "強化保険", "Jox強化の成功率が100%になりますが、強化するたびに総スクラップの10%を消費します。",
        "ゴールデン分解機", "装備やアイテムを分解したとき、5倍の価値を獲得します。",
        "クールダウン半減", "スキルのクールタイムが半分になります。",
        "プレイヤーボス化", "自分をボス化します。オーラを表示するにはキャラクターを再読み込みしてください。",
        "巨大化ユニット", "キャラクターを数倍に巨大化させます。",
        "ピースモード", "他の全ユニットがその場で静止し、戦闘を行わなくなります。このスイッチをオフにするまで、こちらも攻撃できません。",
        "チルモード", "画面上のボタンやゲージ、空腹・渇きなどのアイコン・UIをすべて非表示にして背景だけの穏やかな画面にします。有効中は敵の出現・召喚もすべて無効化されます。",
#endif
#if WS_HAS_DROPLIST
        "コーラショップ付与", "追加", "欲しいパックを選んで受け取れます。",
        "デスカード付与", "追加", "欲しいデスカードを選んで獲得します。",
        "装備をハイブリッド祝福", "実行", "装備の耐久度を100に修復し、レジェンダリー・ハイブリッドへ強化します。",
        "ユニット召喚", "召喚", "名前の通り、任意のユニットを召喚します。",
        "テレポート", "移動", "選択したマップ・場所へ即座に移動します。",
        "実績アンロック", "解除", "選択した実績を即座に解除します（すべて解除も可能）。", "すべて解除",
        "敵", "プレイヤーに追従",
#endif
#if WS_HAS_BACKUP
        "データバックアップ (Download/WastelandStory Backup)",
        "データ復元 (.zip選択)",
        "ゲーム再起動",
#endif
        "言語", "文字サイズ", "テーマ", "トグルサイズ", "上部中央トグル", "透明トグル", "クリスマスイベント (クエスト・雪演出)", "クレジット",
        {"極小 (0.5x)", "小 (0.75x)", "標準 (1.0x)", "大 (1.25x)", "極大 (1.5x)"},
#if WS_EDITION == 0
        "Free版のパスワードを入力してください:", "パスワード...", "解除", "パスワードが違います！",
#endif
    },
    // 2: Vietnamese
    {
        "Menu: Ẩn", "Menu: Mở",
        "Nhấn",
#if WS_HAS_SWITCH
        "Công tắc",
#endif
#if WS_HAS_DROPLIST
        "Danh sách",
#endif
#if WS_HAS_BACKUP
        "Sao lưu",
#endif
        "Cài đặt",
        "Đóng",
#if WS_HAS_DROPLIST
        "Chọn...", "Tìm kiếm...", "Không tìm thấy",
#endif
#if WS_HAS_SWITCH
        "Chỉ bật/tắt được sau khi load nhân vật vào game (không dùng ngoài Main Menu). Các công tắc đã lưu vẫn giữ dấu tick và tự kích hoạt khi vào game.",
#endif
        "FreeBattlePass", "Ấn để nhận BattlePass",
        "RecreateMyCharacter", "Tạo lại nhân vật miễn phí (sẽ mất đi món đồ mới nhất trong túi).",
        "DoorToHell", "Kích hoạt ban phước của thần chết, bạn có thể có bao nhiêu DeathCard cũng được, miễn là bạn chịu đựng được nó.",
        "UnlockAllCompanion", "Như tên",
        "LearnThisPerk", "Bạn có thể học bất kì kĩ năng nào trong cửa sổ thông số nhân vật, miễn là bạn đủ điểm kĩ năng.",
        "LearnThisAbilitySubPerk", "Bạn có thể học bất kì kĩ năng nhánh nào trong cửa sổ năng lực, miễn là bạn đủ điểm kĩ năng.",
        "ExtremelyNightMare", "Triệu hồi ngẫu nhiên 10 boss ngay lập tức.",
        "MayHemInComing", "Sài đi rồi biết",
#if WS_HAS_SWITCH
        "Enhanced Insurance", "Tỉ lệ cường hóa Jox thành công là 100%, nhưng bạn sẽ mất 10% tổng số vàng mỗi lần cường hóa",
        "Golden Disposer", "Bạn nhận gấp 5 lần giá trị món hàng khi phân giải trang bị và vật phẩm",
        "HaftCooldown", "Hồi chiêu kĩ năng của bạn giảm 1 nửa",
        "I'm a PlayerBoss", "Biến bản thân bạn thành boss, cần load lại nhân vật để hiển thị Aura",
        "GiantUnit", "Khiến bạn phóng to gấp nhiều lần.",
        "PeaceMode", "Mọi Unit khác sẽ đứng yên một chỗ và không chiến đấu với bạn. Bạn cũng không thể đánh chúng cho đến khi tắt công tắc này.",
        "Chill Mode", "Ẩn toàn bộ nút giao diện, thanh máu, biểu tượng đói khát và trạng thái để ngắm cảnh thư giãn. Tự động chặn triệu hồi hoặc xuất hiện kẻ địch khi đang bật.",
#endif
#if WS_HAS_DROPLIST
        "Coke Shop Giver", "Thêm", "Chọn và lấy gói mà bạn muốn",
        "DeathCard Giver", "Thêm", "Chọn thẻ mà bạn muốn và lấy nó",
        "Bless my equipment with hybrid enchanment", "Gọi", "Sửa độ bền trang bị lên 100 và nâng cấp nó lên legendary hybrid",
        "Summon Unit", "Triệu hồi", "Như tên",
        "Dịch chuyển (Teleport)", "Dịch chuyển", "Dịch chuyển nhân vật ngay lập tức đến địa điểm hoặc bản đồ bất kỳ.",
        "Mở khóa Thành tựu", "Mở khóa", "Chọn bất kỳ thành tựu nào để mở khóa ngay lập tức (hoặc bấm Mở khóa tất cả).", "Mở khóa tất cả",
        "Kẻ địch", "Đi theo người chơi",
#endif
#if WS_HAS_BACKUP
        "Sao lưu dữ liệu (Download/WastelandStory Backup)",
        "Khôi phục dữ liệu (Chọn .zip)",
        "Khởi động lại game",
#endif
        "Ngôn ngữ", "Cỡ chữ", "Giao diện", "Kích thước nút toggle", "Nút ẩn/hiện cạnh trên", "Nút ẩn/hiện trong suốt", "Sự kiện Giáng Sinh (Nhiệm vụ & Tuyết)", "Credit",
        {"Rất nhỏ (0.5x)", "Nhỏ (0.75x)", "Mặc định (1.0x)", "Lớn (1.25x)", "Rất lớn (1.5x)"},
#if WS_EDITION == 0
        "Nhập mật khẩu để mở khóa bản Free:", "Mật khẩu...", "Mở khóa", "Sai mật khẩu! Vui lòng nhập lại.",
#endif
    },
};

const LangPack &L()
{
    return kLangPacks[std::clamp(gCfg.langIdx, 0, 2)];
}

#if WS_HAS_DROPLIST
void RequestDropListLoadOnMain(DropListState &dd)
{
    if (!dd.loadFn)
        return;
    {
        std::lock_guard<std::mutex> lk(gDropListMtx);
        if (dd.loading)
            return;
        dd.loading = true;
    }
    DropListState *ptr = &dd;
    PostToMain([ptr]() {
        DropListState scratch;
        scratch.key = ptr->key;
        ptr->loadFn(scratch);
        std::lock_guard<std::mutex> lk(gDropListMtx);
        ptr->items = std::move(scratch.items);
        ptr->loaded = true;
        ptr->loading = false;
        if (ptr->selectedIdx >= static_cast<int>(ptr->items.size()))
            ptr->selectedIdx = ptr->items.empty() ? 0 : static_cast<int>(ptr->items.size()) - 1;
    });
}

void DrawSearchableDropList(DropListState &dd, const char *actionLabel, float winFontScale, float factor)
{
    const LangPack &lp = L();
    {
        std::lock_guard<std::mutex> lk(gDropListMtx);
        if (!dd.loaded && !dd.loading && dd.loadFn)
        {
            dd.loading = true;
            DropListState *ptr = &dd;
            PostToMain([ptr]() {
                DropListState scratch;
                scratch.key = ptr->key;
                ptr->loadFn(scratch);
                std::lock_guard<std::mutex> lk2(gDropListMtx);
                ptr->items = std::move(scratch.items);
                ptr->loaded = true;
                ptr->loading = false;
                if (ptr->selectedIdx >= static_cast<int>(ptr->items.size()))
                    ptr->selectedIdx = ptr->items.empty() ? 0 : static_cast<int>(ptr->items.size()) - 1;
            });
        }
    }

    if (dd.optionsFn)
        dd.optionsFn();

    std::string preview = lp.selectPlaceholder;
    {
        std::lock_guard<std::mutex> lk(gDropListMtx);
        if (dd.selectedIdx >= 0 && dd.selectedIdx < static_cast<int>(dd.items.size()))
            preview = dd.items[dd.selectedIdx].label;
    }
    std::string btnLabel = preview + (dd.open ? "  ^##dd_btn_" : "  v##dd_btn_") + dd.key;

    float availW = ImGui::GetContentRegionAvail().x;
    float minTextW = ImGui::CalcTextSize(actionLabel).x + ImGui::GetStyle().FramePadding.x * 2.f + 18.f;
    float actionW = std::max(std::floor(148.f * std::max(0.75f, factor)), std::ceil(minTextW));
    float spacing = 10.f;
    float btnW = std::max(180.f, availW - actionW - spacing);

    if (ImGui::Button(btnLabel.c_str(), ImVec2(btnW, 0.f)))
    {
        bool nextOpen = !dd.open;
        for (auto &other : gDropLists)
            other.open = false;
        dd.open = nextOpen;
        bool needLoad = false;
        {
            std::lock_guard<std::mutex> lk(gDropListMtx);
            needLoad = dd.open && (dd.refreshOnOpen || dd.items.empty()) && dd.loadFn;
        }
        if (needLoad)
            RequestDropListLoadOnMain(dd);
    }

    const MenuPalette &pal = CurrentPalette();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.controlActive);
    ImGui::PushStyleColor(ImGuiCol_Border, pal.tabActiveBorder);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
    std::string actLabel = std::string(actionLabel) + "##dd_act_" + dd.key;
    if (ImGui::Button(actLabel.c_str(), ImVec2(actionW, 0.f)))
    {
        DropItem chosen;
        bool hasChosen = false;
        {
            std::lock_guard<std::mutex> lk(gDropListMtx);
            if (dd.selectedIdx >= 0 && dd.selectedIdx < static_cast<int>(dd.items.size()) && dd.actionFn)
            {
                chosen = dd.items[dd.selectedIdx];
                hasChosen = true;
            }
        }
        if (hasChosen)
            dd.actionFn(chosen);
    }
    ImGui::PopStyleColor(5);

    if (dd.open)
    {
        bool hasFilter = !dd.filter.empty();
        float clearW = hasFilter ? std::floor(40.f * std::max(0.75f, factor)) : 0.f;
        float searchW = hasFilter ? std::max(120.f, availW - clearW - spacing) : -1.f;
        ImGui::PushItemWidth(searchW);
        std::string fltId = "##dd_flt_" + dd.key;
        Keyboard::InputString(fltId.c_str(), lp.searchPlaceholder, dd.filter, 0, false);
        ImGui::PopItemWidth();
        if (hasFilter)
        {
            ImGui::SameLine();
            std::string clrId = "X##dd_clr_" + dd.key;
            if (ImGui::Button(clrId.c_str(), ImVec2(clearW, 0.f)))
                dd.filter.clear();
        }

        std::string childId = "dd_box_" + dd.key;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.windowBg);
        if (ImGui::BeginChild(childId.c_str(), ImVec2(0.f, 220.f), ImGuiChildFlags_Border))
        {
            ImGui::SetWindowFontScale(winFontScale);
            std::string q = ToLowerStr(dd.filter);
            int shown = 0;
            std::lock_guard<std::mutex> lk(gDropListMtx);
            for (int i = 0; i < static_cast<int>(dd.items.size()); ++i)
            {
                const auto &item = dd.items[i];
                if (q.empty() || item.searchKey.find(q) != std::string::npos)
                {
                    ++shown;
                    std::string selLbl = item.label + "##" + dd.key + "_" + std::to_string(i);
                    if (ImGui::Selectable(selLbl.c_str(), i == dd.selectedIdx))
                    {
                        dd.selectedIdx = i;
                        dd.open = false;
                    }
                }
            }
            if (shown == 0)
                ImGui::TextDisabled("%s", lp.noMatch);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
}
#endif // WS_HAS_DROPLIST

void DrawTopCenterToggler()
{
    if (!gCfg.showToggle)
    {
        gCfg.menuVisible = true;
        return;
    }
    const LangPack &lp = L();
    const bool invis = gCfg.transparentToggle;
    const float tScale = std::clamp(gCfg.toggleScale, 0.5f, 2.0f);
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, 6.f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.f * tScale, 8.f * tScale));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, invis ? 0.f : 1.f);

    ImVec4 bgCol = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    bgCol.w = 0.88f;
    ImGui::PushStyleColor(ImGuiCol_Button, invis ? ImVec4(0, 0, 0, 0) : bgCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, invis ? ImVec4(0, 0, 0, 0) : ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, invis ? ImVec4(0, 0, 0, 0) : ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    ImGui::PushStyleColor(ImGuiCol_Text, invis ? ImVec4(0, 0, 0, 0) : ImGui::GetStyleColorVec4(ImGuiCol_Text));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("##nm_top_toggler", nullptr, flags))
    {
        ImGui::SetWindowFontScale(tScale);
        std::string lbl = std::string(gCfg.menuVisible ? lp.toggleHide : lp.toggleOpen) + "##nm_tgl";
        if (ImGui::Button(lbl.c_str()))
            gCfg.menuVisible = !gCfg.menuVisible;
    }
    ImGui::End();
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(5);
}

#if WS_HAS_DROPLIST
void InitDropLists()
{
    gDropLists.clear();

    DropListState cs;
    cs.key = "cokeshop";
    cs.loadFn = LoadCokeShopItems;
    cs.actionFn = ActionCokeShop;
    gDropLists.push_back(std::move(cs));

    DropListState dc;
    dc.key = "deathcard";
    dc.loadFn = LoadDeathCards;
    dc.actionFn = ActionDeathCard;
    gDropLists.push_back(std::move(dc));

    DropListState hb;
    hb.key = "hybrid_bless";
    hb.loadFn = LoadPrefixDatas;
    hb.actionFn = ActionHybridBless;
    gDropLists.push_back(std::move(hb));

    DropListState su;
    su.key = "summon_unit";
    su.refreshOnOpen = true;
    su.loadFn = LoadSummonUnits;
    su.actionFn = ActionSummonUnit;
    su.optionsFn = []() {
        const LangPack &lp = L();
        std::string eLbl = std::string(lp.ddEnemyCb) + "##su_enemy";
        ImGui::Checkbox(eLbl.c_str(), &gSummonEnemy);
        if (!gSummonEnemy)
        {
            ImGui::SameLine();
            std::string fLbl = std::string(lp.ddFollowCb) + "##su_follow";
            ImGui::Checkbox(fLbl.c_str(), &gSummonFollowPlayer);
        }
    };
    gDropLists.push_back(std::move(su));

    DropListState tp;
    tp.key = "teleport";
    tp.refreshOnOpen = true;
    tp.loadFn = LoadTeleportLocations;
    tp.actionFn = ActionTeleport;
    gDropLists.push_back(std::move(tp));

    DropListState ach;
    ach.key = "achievement";
    ach.refreshOnOpen = true;
    ach.loadFn = LoadAchievements;
    ach.actionFn = ActionUnlockAchievement;
    ach.optionsFn = []() {
        const LangPack &lp = L();
        std::string allLbl = std::string(lp.ddAchUnlockAll) + "##ach_unlock_all";
        if (ImGui::Button(allLbl.c_str()))
            ActionUnlockAllAchievements();
    };
    gDropLists.push_back(std::move(ach));
}
#endif // WS_HAS_DROPLIST

std::string gHelpPopupTitle;
std::string gHelpPopupDesc;
bool gOpenHelpPopupNext = false;

void DrawHelpButton(const char *id, const char *title, const char *desc, float helpW)
{
    const MenuPalette &pal = CurrentPalette();
    float side = (helpW > 0.f) ? helpW : ImGui::GetFrameHeight();
    ImGui::PushStyleColor(ImGuiCol_Button, pal.controlBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.controlHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.tabActiveBg);
    ImGui::PushStyleColor(ImGuiCol_Border, pal.border);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.76f, 0.82f, 0.90f, 1.00f));
    std::string btnLbl = std::string("?##hlp_") + id;
    if (ImGui::Button(btnLbl.c_str(), ImVec2(side, side)))
    {
        gHelpPopupTitle = title ? title : "";
        gHelpPopupDesc = desc ? desc : "";
        gOpenHelpPopupNext = true;
    }
    ImGui::PopStyleColor(5);
}

void DrawHelpPopup(float winFontScale, float factor)
{
    const LangPack &lp = L();
    const MenuPalette &pal = CurrentPalette();
    if (gOpenHelpPopupNext)
    {
        ImGui::OpenPopup("##ws_help_popup");
        gOpenHelpPopupNext = false;
    }
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float minW = std::min(disp.x * 0.72f, std::max(540.f, 620.f * std::max(0.85f, factor)));
    float maxW = std::min(disp.x * 0.86f, std::max(720.f, 820.f * std::max(0.85f, factor)));
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(minW, 0.f), ImVec2(maxW, disp.y * 0.72f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.f, 16.f));
    if (ImGui::BeginPopup("##ws_help_popup", ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::SetWindowFontScale(winFontScale);
        ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
        ImGui::TextWrapped("%s", gHelpPopupTitle.c_str());
        ImGui::PopStyleColor();
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextWrapped("%s", gHelpPopupDesc.c_str());
        ImGui::Spacing();
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        float closeW = std::max(180.f, ImGui::GetContentRegionAvail().x);
        ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.controlActive);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
        std::string closeLbl = std::string(lp.closeBtn) + "##hlp_close";
        if (ImGui::Button(closeLbl.c_str(), ImVec2(closeW, 0.f)))
            ImGui::CloseCurrentPopup();
        ImGui::PopStyleColor(4);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

const char *GetEditionBadgeLabel()
{
#if WS_EDITION == 3
    return "Dev version";
#elif WS_EDITION == 2
    return "VIP version";
#elif WS_EDITION == 1
    return "Supporter version";
#else
    return "Free version";
#endif
}

float DrawHeaderEditionBadge(ImVec2 winPos, float winW, float headerH)
{
    if (winW < 220.f || headerH < 18.f)
        return 0.f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    if (!dl || !font)
        return 0.f;

    const char *badgeText = GetEditionBadgeLabel();
#if WS_EDITION == 3
    const ImU32 fillCol = IM_COL32(34, 197, 94, 255);    // Vivid Emerald (#22C55E)
    const ImU32 rimCol  = IM_COL32(134, 239, 172, 220);  // Soft Mint Rim
    const ImU32 txtCol  = IM_COL32(6, 36, 18, 255);
#elif WS_EDITION == 2
    const ImU32 fillCol = IM_COL32(250, 204, 21, 255);   // Gold (#FACC15)
    const ImU32 rimCol  = IM_COL32(254, 240, 138, 220);  // Warm Gold Rim
    const ImU32 txtCol  = IM_COL32(28, 19, 0, 255);
#elif WS_EDITION == 1
    const ImU32 fillCol = IM_COL32(224, 232, 242, 255);  // Metallic Platinum (#E0E8F2)
    const ImU32 rimCol  = IM_COL32(255, 255, 255, 220);
    const ImU32 txtCol  = IM_COL32(18, 24, 34, 255);
#else
    const ImU32 fillCol = IM_COL32(205, 127, 50, 255);   // Rich Bronze (#CD7F32)
    const ImU32 rimCol  = IM_COL32(246, 190, 132, 220);
    const ImU32 txtCol  = IM_COL32(28, 12, 2, 255);
#endif

    float fontSize = std::clamp(headerH * 0.44f, 15.f, 26.f);
    ImVec2 txtSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, badgeText);
    float padX = std::max(12.f, headerH * 0.25f);
    float badgeW = txtSz.x + padX * 2.f;
    float badgeH = std::clamp(txtSz.y + 10.f, 24.f, headerH - 10.f);
    float x1 = winPos.x + winW - 12.f;
    float x0 = x1 - badgeW;
    float y0 = winPos.y + (headerH - badgeH) * 0.5f;
    float y1 = y0 + badgeH;

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fillCol, 6.f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), rimCol, 6.f, 0, 1.0f);
    dl->AddText(font, fontSize, ImVec2(x0 + (badgeW - txtSz.x) * 0.5f, y0 + (badgeH - txtSz.y) * 0.5f), txtCol, badgeText);
    return badgeW;
}

void DrawResizeGrip(ImVec2 winPos, ImVec2 &winSize, ImVec2 minSize, ImVec2 maxSize)
{
    const MenuPalette &pal = CurrentPalette();
    constexpr float kGripSize = 26.f;
    ImVec2 handlePos(winPos.x + winSize.x - kGripSize, winPos.y + winSize.y - kGripSize);
    ImGui::SetCursorScreenPos(handlePos);
    ImGui::InvisibleButton("##ws_resize_grip", ImVec2(kGripSize, kGripSize));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f))
    {
        ImVec2 delta = ImGui::GetIO().MouseDelta;
        winSize.x = std::clamp(winSize.x + delta.x, minSize.x, maxSize.x);
        winSize.y = std::clamp(winSize.y + delta.y, minSize.y, maxSize.y);
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImU32 lineCol = (hovered || active) ? ImGui::GetColorU32(pal.accent) : ImGui::GetColorU32(pal.textMuted);
    float x1 = winPos.x + winSize.x - 5.f;
    float y1 = winPos.y + winSize.y - 5.f;
    for (int i = 0; i < 3; ++i)
    {
        float d = 5.f + static_cast<float>(i) * 5.f;
        dl->AddLine(ImVec2(x1 - d, y1), ImVec2(x1, y1 - d), lineCol, 1.4f);
    }
}

void BootstrapIl2CppOnUnityMain()
{
    static std::mutex sBootMtx;
    std::lock_guard<std::mutex> lk(sBootMtx);
    if (gMainDispatcherInstalled.load(std::memory_order_acquire))
        return;
    static bool sLogged10 = false;
    if (!sLogged10)
    {
        sLogged10 = true;
        CrashLogger::Step("[STEP 10] Native: UnityMain -> Il2cpp::Init() starting");
    }
    if (!Il2cpp::IsDumperReady())
        Il2cpp::Init();
    static bool sLogged11 = false;
    if (!sLogged11 && Il2cpp::GetAssembly("Assembly-CSharp"))
    {
        sLogged11 = true;
        CrashLogger::Step("[STEP 11] Native: UnityMain -> Assembly-CSharp loaded");
    }
    InstallMainDispatcher();
}

void OnInit()
{
    static bool styleInit = false;
    if (!styleInit)
    {
        ReferenceUI::menuOpen = false;
        ReferenceUI::passthrough = true;
        ReferenceUI::maxFps = 60;
        LoadConfig();
        ApplyMenuStyle();
        gCfg.menuVisible = false; // Always start collapsed on boot until user explicitly taps Menu: Open!
#if WS_HAS_DROPLIST
        InitDropLists();
#endif
        if (ImGui::GetCurrentContext())
        {
            static std::string iniPath = ResolvePrivateDir() + "/imgui.ini";
            ImGui::GetIO().IniFilename = iniPath.c_str();
            ImGui::LoadIniSettingsFromDisk(iniPath.c_str());
        }
        styleInit = true;
    }
}

#if WS_HAS_BACKUP
std::string gBackupStatusCached;
auto gLastBackupPoll = std::chrono::steady_clock::time_point{};
#endif

#ifndef WS_MANDO_SYRINGE_UI_HELPERS
#define WS_MANDO_SYRINGE_UI_HELPERS
static void DrawMandoSyringePixelIcon(ImDrawList *dl, ImVec2 origin, float size)
{
    if (!dl || size < 12.f)
        return;
    // Exact 5x18 Doctor Mando mutant green-serum syringe pixel map matching game sprite ref_Syringe_2.png
    static constexpr const char *kRows[18] = {
        ".AAA.",
        ".BBB.",
        "CCCCC",
        ".DDD.",
        ".EEE.",
        ".EEE.",
        ".AEE.",
        ".EFB.",
        ".AFG.",
        ".GGG.",
        ".AFH.",
        ".GFH.",
        ".FHF.",
        ".FFF.",
        "..A..",
        "..A..",
        "..A..",
        "..A..",
    };
    const float p  = (size * 0.80f) / 18.0f;
    const float cx = origin.x + size * 0.50f;
    const float cy = origin.y + size * 0.50f;
    // Rotate +42 deg cleanly so plunger sits top-right and straight needle points bottom-left without stair-step distortion
    constexpr float kRad = 42.0f * 3.14159265f / 180.0f;
    const float cs = std::cos(kRad);
    const float sn = std::sin(kRad);

    auto drawRotQuad = [&](float lx, float ly, float hw, ImU32 col) {
        auto pt = [&](float ox, float oy) {
            float sx = (lx + ox) * p;
            float sy = (ly + oy) * p;
            return ImVec2(cx + sx * cs - sy * sn, cy + sx * sn + sy * cs);
        };
        dl->AddQuadFilled(pt(-hw, -hw), pt(+hw, -hw), pt(+hw, +hw), pt(-hw, +hw), col);
    };

    auto pixelColor = [](char c) -> ImU32 {
        switch (c)
        {
            case 'A': return IM_COL32(143, 143, 143, 255); // Steel needle & graduated tick marks
            case 'B': return IM_COL32(222, 222, 222, 255); // Plunger cap & serum specular glint
            case 'C': return IM_COL32(196, 196, 196, 255); // Flange grip
            case 'D': return IM_COL32(176, 176, 176, 255); // Collar ring
            case 'E': return IM_COL32(213, 213, 213, 255); // Clear syringe glass
            case 'F': return IM_COL32(75,  154,  26, 255); // Mutant green serum base
            case 'G': return IM_COL32(67,  147,  21, 255); // Deep mutant serum shadow
            case 'H': return IM_COL32(98,  172,  43, 255); // Bright mutant serum highlight
            default:  return IM_COL32(0, 0, 0, 0);
        }
    };

    // Pass 1: Crisp dark pixel border around entire silhouette
    const ImU32 colOutline = IM_COL32(12, 16, 14, 255);
    for (int y = 0; y < 18; ++y)
    {
        for (int x = 0; x < 5; ++x)
        {
            if (kRows[y][x] == '.') continue;
            drawRotQuad(static_cast<float>(x) - 2.0f, static_cast<float>(y) - 8.5f, 0.92f, colOutline);
        }
    }

    // Pass 2: Exact rotated game-sprite pixel cells
    for (int y = 0; y < 18; ++y)
    {
        for (int x = 0; x < 5; ++x)
        {
            char c = kRows[y][x];
            if (c == '.') continue;
            drawRotQuad(static_cast<float>(x) - 2.0f, static_cast<float>(y) - 8.5f, 0.56f, pixelColor(c));
        }
    }
}

static void DrawDangerousTapeBorder(ImDrawList *dl, ImVec2 wPos, ImVec2 wEnd, float tapeW)
{
    if (!dl || tapeW < 4.f) return;
    const ImU32 colYellow = IM_COL32(238, 192, 16, 255);
    const ImU32 colBlack  = IM_COL32(18, 18, 20, 255);
    const ImU32 colTrim   = IM_COL32(10, 10, 12, 255);
    const float stripeW   = tapeW;
    const float pitch     = stripeW * 2.0f;

    auto drawHorizStrip = [&](ImVec2 r0, ImVec2 r1) {
        dl->AddRectFilled(r0, r1, colYellow);
        dl->PushClipRect(r0, r1, true);
        float h = r1.y - r0.y;
        for (float x = r0.x - h - pitch; x < r1.x + h + pitch; x += pitch)
            dl->AddQuadFilled(ImVec2(x, r0.y), ImVec2(x + stripeW, r0.y),
                              ImVec2(x + stripeW - h, r1.y), ImVec2(x - h, r1.y), colBlack);
        dl->PopClipRect();
    };
    auto drawVertStrip = [&](ImVec2 r0, ImVec2 r1) {
        dl->AddRectFilled(r0, r1, colYellow);
        dl->PushClipRect(r0, r1, true);
        float w = r1.x - r0.x;
        for (float y = r0.y - w - pitch; y < r1.y + w + pitch; y += pitch)
            dl->AddQuadFilled(ImVec2(r0.x, y + w), ImVec2(r1.x, y),
                              ImVec2(r1.x, y + stripeW), ImVec2(r0.x, y + w + stripeW), colBlack);
        dl->PopClipRect();
    };

    drawHorizStrip(ImVec2(wPos.x, wPos.y), ImVec2(wEnd.x, wPos.y + tapeW));
    drawHorizStrip(ImVec2(wPos.x, wEnd.y - tapeW), ImVec2(wEnd.x, wEnd.y));
    drawVertStrip(ImVec2(wPos.x, wPos.y + tapeW), ImVec2(wPos.x + tapeW, wEnd.y - tapeW));
    drawVertStrip(ImVec2(wEnd.x - tapeW, wPos.y + tapeW), ImVec2(wEnd.x, wEnd.y - tapeW));

    dl->AddRect(wPos, wEnd, colTrim, 0.f, 0, 2.5f);
    dl->AddRect(ImVec2(wPos.x + tapeW, wPos.y + tapeW), ImVec2(wEnd.x - tapeW, wEnd.y - tapeW), colTrim, 0.f, 0, 2.0f);
}
#endif // WS_MANDO_SYRINGE_UI_HELPERS

#if WS_HAS_PROJECTMAX
static void DrawMutationBuffPickerWindow(float winFontScale, float factor)
{
    int pending = 0, evoLv = 0;
    bool pickerOpen = false;
    auto catalog = ProjectMax::GetMutationCatalogSnapshot(pending, evoLv, pickerOpen);
    if (!pickerOpen)
        return;

    const bool isVi = (gCfg.langIdx == 2);
    const bool isJp = (gCfg.langIdx == 1);
    const bool inGame = gPlayerLoadedInGame.load(std::memory_order_acquire);
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float winW = std::clamp(disp.x * 0.86f, 780.f, 1720.f);
    float winH = std::clamp(disp.y * 0.84f, 540.f, 940.f);
    float pickerFontScale = std::clamp(winFontScale * 1.24f, 0.72f, 2.20f);

    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30.f, 26.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(14.f, 10.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.f, 10.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 2.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.085f, 0.115f, 0.160f, 0.97f));

    bool keepOpen = true;
    ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("###pmax_mut_picker", &keepOpen, winFlags))
    {
        ImGui::SetWindowFontScale(pickerFontScale);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 wPos = ImGui::GetWindowPos();
        ImVec2 wSz = ImGui::GetWindowSize();
        ImVec2 wEnd(wPos.x + wSz.x, wPos.y + wSz.y);

        // 1. Yellow-and-black diagonal Dangerous Tape hazard border around window edges
        dl->PushClipRect(ImVec2(0.f, 0.f), disp, false);
        DrawDangerousTapeBorder(dl, wPos, wEnd, 14.f);
        dl->PopClipRect();

        int ownedCount = 0;
        for (const auto &e : catalog)
            if (e.owned) ++ownedCount;

        // 2. Top Header: Doctor Mando Mutant Syringe Emblem + Crimson Ribbon Banner + Close [X]
        const char *bannerTitle = isVi ? "MA TRẬN ĐỘT BIẾN - M.A.X"
                                       : (isJp ? "MUTATION MATRIX - M.A.X" : "MUTATION MATRIX - M.A.X");
        char subBuf[180];
        if (isVi)
            std::snprintf(subBuf, sizeof(subBuf), "Hấp Thụ: Cấp +%d  |  Đã sở hữu: %d/%zu  |  Lượt chọn: %d",
                          evoLv, ownedCount, catalog.size(), pending);
        else
            std::snprintf(subBuf, sizeof(subBuf), "Gluttonous Lv +%d  |  Owned: %d/%zu  |  Pending: %d",
                          evoLv, ownedCount, catalog.size(), pending);

        ImFont *f = ImGui::GetFont();
        float fsMain = std::clamp(ImGui::GetFontSize() * 1.05f, 18.f, 32.f);
        float fsSub  = std::clamp(ImGui::GetFontSize() * 0.74f, 13.f, 22.f);
        ImVec2 tSz = f->CalcTextSizeA(fsMain, FLT_MAX, 0.f, bannerTitle);
        ImVec2 sSz = f->CalcTextSizeA(fsSub, FLT_MAX, 0.f, subBuf);
        float lineGap = 6.f;
        float blockH = tSz.y + sSz.y + lineGap;

        float hdrH = std::max(std::max(74.f, 78.f * std::max(0.85f, factor)), blockH + 28.f);
        ImVec2 hdrPos = ImGui::GetCursorScreenPos();
        float hdrW = ImGui::GetContentRegionAvail().x;
        float closeBtnSz = std::max(40.f, hdrH - 18.f);

        // Subtle pixel matrix grid inside main panel aligned cleanly below header
        float gridTop = hdrPos.y + hdrH + 10.f;
        for (float gx = wPos.x + 36.f; gx < wEnd.x - 16.f; gx += 36.f)
            dl->AddLine(ImVec2(gx, gridTop), ImVec2(gx, wEnd.y - 16.f), IM_COL32(0, 255, 68, 16), 1.f);
        for (float gy = gridTop; gy < wEnd.y - 16.f; gy += 36.f)
            dl->AddLine(ImVec2(wPos.x + 16.f, gy), ImVec2(wEnd.x - 16.f, gy), IM_COL32(0, 255, 68, 16), 1.f);

        // Dark hazard-trimmed 1:1 square frame for Doctor Mando Syringe emblem on left
        dl->AddRectFilled(hdrPos, ImVec2(hdrPos.x + hdrH, hdrPos.y + hdrH), IM_COL32(16, 22, 30, 255), 4.f);
        dl->AddRect(hdrPos, ImVec2(hdrPos.x + hdrH, hdrPos.y + hdrH), IM_COL32(238, 192, 16, 235), 4.f, 0, 2.f);
        DrawMandoSyringePixelIcon(dl, ImVec2(hdrPos.x + 2.f, hdrPos.y + 2.f), hdrH - 4.f);

        // Crimson ribbon banner in center (sized cleanly to wrap both title + stats with >=10px vertical padding)
        float ribX0 = hdrPos.x + hdrH + 16.f;
        float ribX1 = hdrPos.x + hdrW - closeBtnSz - 24.f;
        float ribY0 = hdrPos.y + 4.f;
        float ribY1 = hdrPos.y + hdrH - 4.f;
        if (ribX1 > ribX0 + 120.f)
        {
            // Left/Right dark-crimson ribbon tails
            dl->AddRectFilled(ImVec2(ribX0 - 12.f, ribY0 + 8.f), ImVec2(ribX0 + 4.f, ribY1 - 4.f), IM_COL32(90, 18, 20, 255), 2.f);
            dl->AddRectFilled(ImVec2(ribX1 - 4.f, ribY0 + 8.f), ImVec2(ribX1 + 12.f, ribY1 - 4.f), IM_COL32(90, 18, 20, 255), 2.f);
            // Main crimson banner block
            dl->AddRectFilled(ImVec2(ribX0, ribY0), ImVec2(ribX1, ribY1), IM_COL32(142, 30, 30, 255), 3.f);
            dl->AddLine(ImVec2(ribX0 + 2.f, ribY0 + 2.f), ImVec2(ribX1 - 2.f, ribY0 + 2.f), IM_COL32(198, 56, 56, 255), 2.f);
            dl->AddRect(ImVec2(ribX0, ribY0), ImVec2(ribX1, ribY1), IM_COL32(12, 14, 18, 255), 3.f, 0, 2.5f);

            float rCx = (ribX0 + ribX1) * 0.5f;
            float rTop = ribY0 + ((ribY1 - ribY0) - blockH) * 0.5f;
            dl->AddText(f, fsMain, ImVec2(rCx - tSz.x * 0.5f + 1.5f, rTop + 1.5f), IM_COL32(10, 4, 4, 230), bannerTitle);
            dl->AddText(f, fsMain, ImVec2(rCx - tSz.x * 0.5f, rTop), IM_COL32(255, 246, 235, 255), bannerTitle);
            dl->AddText(f, fsSub, ImVec2(rCx - sSz.x * 0.5f, rTop + tSz.y + lineGap),
                        (pending > 0) ? IM_COL32(130, 255, 140, 255) : IM_COL32(235, 215, 200, 235), subBuf);
        }

        // Top-right Close [X] button styled in Cyber-Matrix frame
        ImGui::SetCursorScreenPos(ImVec2(hdrPos.x + hdrW - closeBtnSz, hdrPos.y + (hdrH - closeBtnSz) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.18f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.14f, 0.16f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.18f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.05f, 0.95f, 0.30f, 0.90f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
        if (ImGui::Button("X##mut_top_close", ImVec2(closeBtnSz, closeBtnSz)))
            keepOpen = false;
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);

        ImGui::SetCursorScreenPos(ImVec2(hdrPos.x, hdrPos.y + hdrH + 14.f));

        static int selectedIdx = 0;
        if (catalog.empty())
        {
            ImGui::TextDisabled("No mutation catalog loaded.");
        }
        else
        {
            selectedIdx = std::clamp(selectedIdx, 0, static_cast<int>(catalog.size()) - 1);
            float availH = std::max(260.f, ImGui::GetContentRegionAvail().y - 6.f);
            float availW = std::max(520.f, ImGui::GetContentRegionAvail().x);
            float leftW = std::floor(availW * 0.46f);
            float rightW = std::max(270.f, availW - leftW - ImGui::GetStyle().ItemSpacing.x);

            // 3. Left Column: Matrix Buff Slot Cards with Glowing Neon-Green Selection Border!
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.080f, 0.115f, 0.96f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.12f, 0.42f, 0.22f, 0.85f));
            if (ImGui::BeginChild("##pmax_mut_left", ImVec2(leftW, availH), ImGuiChildFlags_Border))
            {
                ImGui::SetWindowFontScale(pickerFontScale);
                ImDrawList *ldl = ImGui::GetWindowDrawList();
                ImFont *lfont = ImGui::GetFont();
                float rowH = std::max(46.f, ImGui::GetFrameHeight() * 1.15f);
                float slotW = std::max(140.f, ImGui::GetContentRegionAvail().x);

                for (int i = 0; i < static_cast<int>(catalog.size()); ++i)
                {
                    const auto &entry = catalog[i];
                    const bool isSel = (selectedIdx == i);
                    const char *nameStr = isVi ? entry.titleVi.c_str() : entry.titleEn.c_str();

                    ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p1(p0.x + slotW, p0.y + rowH);
                    char btnId[48];
                    std::snprintf(btnId, sizeof(btnId), "##mut_card_%d", i);
                    if (ImGui::InvisibleButton(btnId, ImVec2(slotW, rowH)))
                        selectedIdx = i;
                    bool hovered = ImGui::IsItemHovered();

                    // Card fill: dark slate, slightly emerald-tinted if owned, luminous wash if selected
                    ImU32 cardBg = entry.owned
                        ? IM_COL32(20, 46, 34, 255)
                        : (hovered ? IM_COL32(34, 46, 62, 255) : IM_COL32(24, 32, 44, 255));
                    if (isSel)
                        cardBg = entry.owned ? IM_COL32(22, 68, 42, 255) : IM_COL32(24, 52, 36, 255);

                    ldl->AddRectFilled(p0, p1, cardBg, 4.f);

                    if (isSel)
                    {
                        // Outer soft green glow + bright crispy neon-green selection border ("viền xanh để chọn đàng hoàng")!
                        ldl->AddRect(ImVec2(p0.x - 1.5f, p0.y - 1.5f), ImVec2(p1.x + 1.5f, p1.y + 1.5f),
                                     IM_COL32(0, 255, 68, 95), 5.f, 0, 4.5f);
                        ldl->AddRect(p0, p1, IM_COL32(24, 255, 82, 255), 4.f, 0, 2.8f);
                        // Bright vertical cyber marker strip on left edge
                        ldl->AddRectFilled(ImVec2(p0.x + 2.f, p0.y + 4.f), ImVec2(p0.x + 7.f, p1.y - 4.f),
                                           IM_COL32(60, 255, 110, 255), 2.f);
                    }
                    else
                    {
                        ImU32 idleBorder = entry.owned ? IM_COL32(45, 165, 88, 200) : IM_COL32(48, 66, 88, 220);
                        ldl->AddRect(p0, p1, idleBorder, 4.f, 0, 1.5f);
                    }

                    // Tag pill on right: [ĐÃ CÓ] / [OWNED] or > indicator
                    const char *tagTxt = entry.owned ? (isVi ? "ĐÃ CÓ" : "OWNED") : (isSel ? "CHỌN" : "");
                    if (!isVi && isSel && !entry.owned) tagTxt = "PICK";
                    float fsRow = ImGui::GetFontSize();
                    float tagReserve = 0.f;
                    if (tagTxt[0])
                    {
                        ImVec2 tagSz = lfont->CalcTextSizeA(fsRow * 0.80f, FLT_MAX, 0.f, tagTxt);
                        float pw = tagSz.x + 14.f;
                        float ph = tagSz.y + 8.f;
                        float tx1 = p1.x - 10.f;
                        float tx0 = tx1 - pw;
                        float ty0 = p0.y + (rowH - ph) * 0.5f;
                        ImU32 pillBg = entry.owned ? IM_COL32(18, 125, 58, 255) : IM_COL32(0, 150, 52, 255);
                        ldl->AddRectFilled(ImVec2(tx0, ty0), ImVec2(tx1, ty0 + ph), pillBg, 3.f);
                        ldl->AddRect(ImVec2(tx0, ty0), ImVec2(tx1, ty0 + ph), IM_COL32(80, 255, 125, 255), 3.f, 0, 1.2f);
                        ldl->AddText(lfont, fsRow * 0.80f, ImVec2(tx0 + 7.f, ty0 + 4.f), IM_COL32(240, 255, 240, 255), tagTxt);
                        tagReserve = pw + 18.f;
                    }

                    ImU32 txtCol = isSel
                        ? IM_COL32(145, 255, 155, 255)
                        : (entry.owned ? IM_COL32(110, 235, 138, 255) : IM_COL32(225, 234, 245, 255));
                    ImVec2 txtSz = lfont->CalcTextSizeA(fsRow, FLT_MAX, 0.f, nameStr);
                    float txtY = p0.y + (rowH - txtSz.y) * 0.5f;
                    ldl->PushClipRect(ImVec2(p0.x + 14.f, p0.y), ImVec2(p1.x - tagReserve - 6.f, p1.y), true);
                    ldl->AddText(lfont, fsRow, ImVec2(p0.x + 15.f, txtY), txtCol, nameStr);
                    ldl->PopClipRect();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor(2);

            ImGui::SameLine();

            // 4. Right Column: Detail Spec Box + Matrix Racer-Style Footer Action Bar
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.065f, 0.095f, 0.135f, 0.96f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.05f, 0.72f, 0.25f, 0.85f));
            if (ImGui::BeginChild("##pmax_mut_right", ImVec2(rightW, availH), ImGuiChildFlags_Border))
            {
                ImGui::SetWindowFontScale(pickerFontScale);
                const auto &sel = catalog[selectedIdx];
                const char *selTitle = isVi ? sel.titleVi.c_str() : sel.titleEn.c_str();
                const char *selDesc = isVi ? sel.descVi.c_str() : sel.descEn.c_str();

                ImGui::TextColored(ImVec4(0.28f, 1.00f, 0.45f, 1.0f), "%s", selTitle);
                if (sel.owned)
                {
                    ImGui::TextColored(ImVec4(0.35f, 0.98f, 0.55f, 1.0f), "%s",
                                       isVi ? "[ĐÃ SỞ HỮU] Hiệu ứng đang kích hoạt vĩnh viễn" : "[OWNED] Permanently Active");
                }
                else if (pending > 0)
                {
                    ImGui::TextColored(ImVec4(1.00f, 0.88f, 0.28f, 1.0f), "%s",
                                       isVi ? "[SẴN SÀNG] Nhấn Xác Nhận bên dưới để nhận vĩnh viễn" : "[READY] Click Confirm below to unlock permanently");
                }
                else
                {
                    ImGui::TextColored(ImVec4(0.68f, 0.75f, 0.84f, 1.0f), "%s",
                                       isVi ? "Mở khóa 1 lượt chọn mỗi +10 cấp Hấp Thụ (+10, +20, ...)" : "Unlocks 1 pick every +10 Absorption levels (+10, +20, ...)");
                }
                if (!inGame && pending > 0 && !sel.owned)
                {
                    ImGui::TextColored(ImVec4(0.58f, 0.88f, 1.00f, 1.0f), "%s",
                                       isVi ? "Lưu ý: Lựa chọn sẽ tự động gắn lên M.A.X ngay khi vào trận."
                                            : "Note: Selection activates on M.A.X automatically once in gameplay.");
                }

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                float btnH = std::max(50.f, 58.f * std::max(0.85f, factor));
                float descH = std::max(140.f, ImGui::GetContentRegionAvail().y - (btnH + 28.f));
                if (ImGui::BeginChild("##pmax_mut_desc_scroll", ImVec2(0.f, descH), false))
                {
                    ImGui::SetWindowFontScale(pickerFontScale);
                    ImGui::TextWrapped("%s", selDesc);
                }
                ImGui::EndChild();

                ImGui::Separator();
                ImGui::Spacing();
                float btnRowW = ImGui::GetContentRegionAvail().x;
                float gap = ImGui::GetStyle().ItemSpacing.x;
                float confirmW = std::max(150.f, (btnRowW - gap) * 0.64f);
                float closeW = std::max(96.f, btnRowW - gap - confirmW);

                bool canConfirm = (pending > 0 && !sel.owned);
                ImGui::BeginDisabled(!canConfirm);
                ImGui::PushStyleColor(ImGuiCol_Button, canConfirm ? ImVec4(0.06f, 0.55f, 0.20f, 1.0f) : ImVec4(0.14f, 0.18f, 0.22f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.08f, 0.72f, 0.26f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.85f, 0.32f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, canConfirm ? ImVec4(0.15f, 1.00f, 0.35f, 1.0f) : ImVec4(0.25f, 0.30f, 0.36f, 0.8f));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, canConfirm ? 2.5f : 1.0f);
                if (ImGui::Button(isVi ? "XÁC NHẬN CHỌN##mut_ok" : "CONFIRM BUFF##mut_ok", ImVec2(confirmW, btnH)))
                    ProjectMax::RequestSelectMutationBuff(sel.id);
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(4);
                ImGui::EndDisabled();

                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.18f, 0.25f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.28f, 0.38f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.32f, 0.44f, 0.56f, 0.90f));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);
                if (ImGui::Button(isVi ? "Đóng##mut_cls" : "Close##mut_cls", ImVec2(closeW, btnH)))
                    keepOpen = false;
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(3);
            }
            ImGui::EndChild();
            ImGui::PopStyleColor(2);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(5);
    if (!keepOpen)
        ProjectMax::SetMutationPickerOpen(false);
}

static void DrawMutationPendingBanner(float winFontScale, float factor)
{
    (void)factor;
    int pending = 0, evoLv = 0;
    bool pickerOpen = false;
    ProjectMax::GetMutationCatalogSnapshot(pending, evoLv, pickerOpen);
    if (pending <= 0 || pickerOpen || ProjectMax::IsCinematicActive())
        return;

    const bool isVi = (gCfg.langIdx == 2);
    const bool isJp = (gCfg.langIdx == 1);
    const float tScale = std::clamp(gCfg.toggleScale, 0.7f, 1.5f);
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float yPos = gCfg.showToggle ? (46.f * tScale + 12.f) : 12.f;

    float pulse = 0.5f + 0.5f * static_cast<float>(std::sin(ImGui::GetTime() * 4.5));
    ImVec4 bg(0.08f, 0.14f + 0.06f * pulse, 0.18f, 0.96f);
    ImVec4 border(0.05f, 0.85f + 0.15f * pulse, 0.25f + 0.10f * pulse, 1.0f);

    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, yPos), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(20.f, 9.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.5f);
    ImGui::PushStyleColor(ImGuiCol_Button, bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.10f, 0.34f, 0.20f, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.45f, 0.26f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.42f, 1.00f, 0.54f, 1.0f));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("##pmax_mut_pending_banner", nullptr, flags))
    {
        ImGui::SetWindowFontScale(std::clamp(winFontScale * 1.10f, 0.75f, 1.75f));
        char bannerTxt[220];
        if (isVi)
            std::snprintf(bannerTxt, sizeof(bannerTxt),
                          "[!] M.A.X có %d Mutation Buff chưa chọn - Nhấn để chọn ngay!##pmax_pend_btn", pending);
        else if (isJp)
            std::snprintf(bannerTxt, sizeof(bannerTxt),
                          "[!] M.A.X: %d 件のMutation Buff未選択 - タップして選択##pmax_pend_btn", pending);
        else
            std::snprintf(bannerTxt, sizeof(bannerTxt),
                          "[!] M.A.X has %d unspent Mutation Buff(s) - Tap to choose!##pmax_pend_btn", pending);
        if (ImGui::Button(bannerTxt))
            ProjectMax::SetMutationPickerOpen(true);
    }
    ImGui::End();
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(5);
}
#endif // WS_HAS_PROJECTMAX

void DrawThread()
{
    static bool sLoggedStep14 = false;
    if (!sLoggedStep14)
    {
        sLoggedStep14 = true;
        CrashLogger::Step("[STEP 14] Native: DrawThread first ImGui frame OK");
    }

    Keyboard::Update();

    const LangPack &lp = L();
    float factor = kFontScaleFactors[std::clamp(gCfg.fontScaleIdx, 0, 4)];
    float baseScale = (ImGui::GetFont() && ImGui::GetFont()->Scale > 0.05f) ? ImGui::GetFont()->Scale : 1.0f;
    float winFontScale = std::clamp(factor / baseScale, 0.25f, 3.0f);

#if WS_HAS_PROJECTMAX
    const bool anyCinematic = ProjectMax::IsCinematicActive() || MoaiNpc::IsPromoCinematicActive();
    // Cinematic Skill Title Banner: skill name ONLY, pure white, bold, large crisp font in top black bar!
    int cineSkill = ProjectMax::GetCinematicBannerSkill();
    if (cineSkill >= 1 && cineSkill <= 5)
    {
        const bool isVi = (gCfg.langIdx == 2);
        const char *title = "";
        if (cineSkill == 1)
            title = isVi ? "TIẾNG GẦM" : "ABYSSAL ROAR";
        else if (cineSkill == 2)
            title = isVi ? "LOẠN ĐAO TRẢM" : "CHAOTIC CLAW FLURRY";
        else if (cineSkill == 3)
            title = isVi ? "ĐẠI ĐAO TRẢM" : "COLOSSAL CLEAVE";
        else if (cineSkill == 4)
            title = isVi ? "HẤP THỤ THAM LAM" : "GLUTTONOUS ABSORPTION";
        else if (cineSkill == 5)
            title = isVi ? "NHẢY VƯỢT VẬT CẢN" : "OBSTACLE SUPER LEAP";

        ImDrawList *fdl = ImGui::GetForegroundDrawList();
        ImFont *font = ImGui::GetFont();
        ImVec2 disp = ImGui::GetIO().DisplaySize;
        if (fdl && font && disp.x > 100.f && disp.y > 100.f)
        {
            float titleFs = std::clamp(disp.y * 0.072f, 44.f, 88.f);
            ImVec2 tSz = font->CalcTextSizeA(titleFs, FLT_MAX, 0.f, title);
            float tx = (disp.x - tSz.x) * 0.5f;
            float ty = disp.y * 0.022f;

            // Strong drop shadow + multi-pass bold pure white text
            fdl->AddText(font, titleFs, ImVec2(tx + 3.0f, ty + 3.0f), IM_COL32(0, 0, 0, 245), title);
            const ImU32 whiteBold = IM_COL32(255, 255, 255, 255);
            fdl->AddText(font, titleFs, ImVec2(tx - 1.2f, ty),        whiteBold, title);
            fdl->AddText(font, titleFs, ImVec2(tx + 1.2f, ty),        whiteBold, title);
            fdl->AddText(font, titleFs, ImVec2(tx,        ty - 1.0f), whiteBold, title);
            fdl->AddText(font, titleFs, ImVec2(tx,        ty + 1.0f), whiteBold, title);
            fdl->AddText(font, titleFs, ImVec2(tx,        ty),        whiteBold, title);
        }
    }
    if (!anyCinematic)
        DrawTopCenterToggler();
#else
    const bool anyCinematic = MoaiNpc::IsPromoCinematicActive();
    if (!anyCinematic)
        DrawTopCenterToggler();
#endif
    MoaiNpc::DrawImGui(winFontScale, factor);
    TronBike::DrawImGui(winFontScale);
    DoorToHellVoid::DrawImGui(winFontScale);
    MutantJob::DrawImGui(winFontScale, factor, gCfg.langIdx);
#if WS_EDITION == 3
    MechaGodzilla::DrawImGui(winFontScale);
#endif

    if (!gCfg.menuVisible || anyCinematic)
    {
#if WS_HAS_PROJECTMAX
        DrawMutationBuffPickerWindow(winFontScale, factor);
#endif
        return;
    }

    const MenuPalette &pal = CurrentPalette();
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 disp = io.DisplaySize;
    const float minW = std::min(540.f, std::max(280.f, disp.x - 20.f));
    const float minH = std::min(360.f, std::max(220.f, disp.y - 20.f));
    const float maxW = std::max(minW, disp.x - 16.f);
    const float maxH = std::max(minH, disp.y - 16.f);

    static ImVec2 sWinSize(-1.f, -1.f);
    static ImVec2 sWinPos(-1.f, -1.f);
    if (sWinSize.x < 0.f || sWinSize.y < 0.f)
    {
        sWinSize.x = std::clamp(disp.x * 0.68f, 680.f, 980.f);
        sWinSize.y = std::clamp(disp.y * 0.80f, 440.f, 680.f);
    }
    sWinSize.x = std::clamp(sWinSize.x, minW, maxW);
    sWinSize.y = std::clamp(sWinSize.y, minH, maxH);
    if (sWinPos.x < 0.f || sWinPos.y < 0.f)
    {
        sWinPos.x = (disp.x - sWinSize.x) * 0.5f;
        sWinPos.y = (disp.y - sWinSize.y) * 0.5f;
    }
    sWinPos.x = std::clamp(sWinPos.x, 8.f, std::max(8.f, disp.x - sWinSize.x - 8.f));
    sWinPos.y = std::clamp(sWinPos.y, 8.f, std::max(8.f, disp.y - sWinSize.y - 8.f));

    ImGui::SetNextWindowPos(sWinPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(sWinSize, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                ImGuiWindowFlags_NoSavedSettings;
    bool winOpen = ImGui::Begin("##ws_main_menu", nullptr, winFlags);

    if (winOpen)
    {
        ImGui::SetWindowFontScale(winFontScale);
        ImDrawList *wdl = ImGui::GetWindowDrawList();
        ImVec2 winPos = ImGui::GetWindowPos();
        ImVec2 winSz  = ImGui::GetWindowSize();
        const float uiScale = std::max(0.85f, factor);
        const float headerH = std::clamp(48.f * uiScale, 44.f, 64.f);
        const float footerH = std::clamp(30.f * uiScale, 28.f, 40.f);

        // 1. Top Header Bar (title + '-' minimize + right edition pill)
        wdl->AddRectFilled(winPos, ImVec2(winPos.x + winSz.x, winPos.y + headerH),
                           ImGui::GetColorU32(pal.headerBg), ImGui::GetStyle().WindowRounding, ImDrawFlags_RoundCornersTop);
        wdl->AddLine(ImVec2(winPos.x, winPos.y + headerH), ImVec2(winPos.x + winSz.x, winPos.y + headerH),
                     ImGui::GetColorU32(pal.divider), 1.0f);

        float badgeW = DrawHeaderEditionBadge(winPos, winSz.x, headerH);
        const float minBtnSz = std::clamp(headerH - 16.f, 24.f, 34.f);
        const float minBtnX = winPos.x + winSz.x - 12.f - badgeW - 8.f - minBtnSz;
        const float minBtnY = winPos.y + (headerH - minBtnSz) * 0.5f;

        ImGui::SetCursorScreenPos(ImVec2(minBtnX, minBtnY));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.f, 0.f));
        ImGui::PushStyleColor(ImGuiCol_Button, pal.controlBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.controlHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.tabActiveBg);
        if (ImGui::Button("-##ws_hdr_min", ImVec2(minBtnSz, minBtnSz)))
        {
            gCfg.showToggle = true;
            gCfg.menuVisible = false;
            SaveConfig();
        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();

        // Draggable header zone & clipped title
        const float titleX = winPos.x + 14.f;
        const float dragW = std::max(32.f, minBtnX - 8.f - winPos.x);
        ImGui::SetCursorScreenPos(ImVec2(winPos.x, winPos.y));
        ImGui::InvisibleButton("##ws_hdr_drag", ImVec2(dragW, headerH));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f))
        {
            sWinPos.x = std::clamp(sWinPos.x + io.MouseDelta.x, 8.f, std::max(8.f, disp.x - sWinSize.x - 8.f));
            sWinPos.y = std::clamp(sWinPos.y + io.MouseDelta.y, 8.f, std::max(8.f, disp.y - sWinSize.y - 8.f));
        }

        const char *hdrTitle = "Wasteland Story Menu by Maxleverup2";
        ImFont *hdrFont = ImGui::GetFont();
        float hdrFs = ImGui::GetFontSize();
        ImVec2 tSz = hdrFont->CalcTextSizeA(hdrFs, FLT_MAX, 0.f, hdrTitle);
        wdl->PushClipRect(ImVec2(titleX, winPos.y), ImVec2(std::max(titleX + 10.f, minBtnX - 8.f), winPos.y + headerH), true);
        wdl->AddText(hdrFont, hdrFs, ImVec2(titleX, winPos.y + (headerH - tSz.y) * 0.5f),
                     ImGui::GetColorU32(pal.text), hdrTitle);
        wdl->PopClipRect();

        // 2. Two-Column Split Body (Left Sidebar Tabs + Right Scrollable Content Panel)
        const float padX = 12.f;
        const float padY = 10.f;
        const float colGap = 10.f;
        const float innerW = std::max(300.f, winSz.x - padX * 2.f);
        const float bodyH  = std::max(140.f, winSz.y - headerH - footerH - padY * 2.f);
        const float sidebarW = std::clamp(std::floor(innerW * 0.23f), 145.f * uiScale, 235.f * uiScale);
        const float contentW = std::max(220.f, innerW - sidebarW - colGap);

        enum SidebarTab
        {
            TAB_CLICK = 0,
            TAB_SWITCH,
            TAB_DROPLIST,
            TAB_BACKUP,
            TAB_MAX,
            TAB_SETTING
        };
        static int gActiveTab = TAB_CLICK;

        auto isTabAvailable = [](int tab) -> bool {
            switch (tab)
            {
            case TAB_CLICK:
            case TAB_SETTING:
                return true;
#if WS_HAS_SWITCH
            case TAB_SWITCH:
                return true;
#endif
#if WS_HAS_DROPLIST
            case TAB_DROPLIST:
                return true;
#endif
#if WS_HAS_BACKUP
            case TAB_BACKUP:
                return true;
#endif
#if WS_HAS_PROJECTMAX
            case TAB_MAX:
                return true;
#endif
            default:
                return false;
            }
        };
        if (!isTabAvailable(gActiveTab))
            gActiveTab = TAB_CLICK;

#if WS_HAS_PROJECTMAX
        int tabPending = 0, tabEvoLv = 0;
        bool tabMutOpen = false;
        ProjectMax::GetMutationCatalogSnapshot(tabPending, tabEvoLv, tabMutOpen);
#endif

        ImGui::SetCursorScreenPos(ImVec2(winPos.x + padX, winPos.y + headerH + padY));

        // Left Sidebar Panel
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 8.f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.panelBg);
        bool sideOpen = ImGui::BeginChild("##ws_sidebar", ImVec2(sidebarW, bodyH), ImGuiChildFlags_Border);
        if (sideOpen)
        {
            ImGui::SetWindowFontScale(winFontScale);
            const float tabH = std::max(38.f, ImGui::GetFrameHeight() * 1.15f);
            const float tabW = std::max(80.f, ImGui::GetContentRegionAvail().x);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 7.f));

            auto drawSidebarTab = [&](int tabId, const char *label, int badgeCount = 0) {
                const bool active = (gActiveTab == tabId);
                ImGui::PushStyleColor(ImGuiCol_Button, active ? pal.tabActiveBg : pal.controlBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? pal.tabActiveBg : pal.controlHover);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_Border, active ? pal.tabActiveBorder : pal.border);
                ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(1.f, 1.f, 1.f, 1.f) : pal.text);

                ImVec2 bPos = ImGui::GetCursorScreenPos();
                std::string btnId = std::string(label) + "##sb_tab_" + std::to_string(tabId);
                if (ImGui::Button(btnId.c_str(), ImVec2(tabW, tabH)))
                    gActiveTab = tabId;

                if (badgeCount > 0)
                {
                    ImDrawList *sdl = ImGui::GetWindowDrawList();
                    ImFont *sfont = ImGui::GetFont();
                    char bTxt[16];
                    std::snprintf(bTxt, sizeof(bTxt), "!%d", badgeCount);
                    float bfs = std::max(12.f, ImGui::GetFontSize() * 0.78f);
                    ImVec2 bSz = sfont->CalcTextSizeA(bfs, FLT_MAX, 0.f, bTxt);
                    float pw = bSz.x + 10.f;
                    float ph = bSz.y + 4.f;
                    float px1 = bPos.x + tabW - 7.f;
                    float px0 = px1 - pw;
                    float py0 = bPos.y + (tabH - ph) * 0.5f;
                    sdl->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py0 + ph), IM_COL32(34, 197, 94, 255), ph * 0.5f);
                    sdl->AddText(sfont, bfs, ImVec2(px0 + 5.f, py0 + 2.f), IM_COL32(6, 36, 18, 255), bTxt);
                }
                ImGui::PopStyleColor(5);
            };

            drawSidebarTab(TAB_CLICK, lp.tabClick);
#if WS_HAS_SWITCH
            drawSidebarTab(TAB_SWITCH, lp.tabSwitch);
#endif
#if WS_HAS_DROPLIST
            drawSidebarTab(TAB_DROPLIST, lp.tabDropList);
#endif
#if WS_HAS_BACKUP
            drawSidebarTab(TAB_BACKUP, lp.tabBackup);
#endif
#if WS_HAS_PROJECTMAX
            drawSidebarTab(TAB_MAX, "M.A.X", tabPending);
#endif
            drawSidebarTab(TAB_SETTING, lp.tabSetting);
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        // Right Content Panel
        ImGui::SetCursorScreenPos(ImVec2(winPos.x + padX + sidebarW + colGap, winPos.y + headerH + padY));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.f, 12.f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.panelBg);
        bool contentOpen = ImGui::BeginChild("##ws_content", ImVec2(contentW, bodyH), ImGuiChildFlags_Border);
        if (contentOpen)
        {
            ImGui::SetWindowFontScale(winFontScale);
            float helpW = ImGui::GetFrameHeight();
            float rowGap = 10.f;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(rowGap, 10.f));

            if (gActiveTab == TAB_CLICK)
            {
                auto drawClickRow = [&](const char *id, const char *label, const char *desc, const std::function<void()> &fn) {
                    float availW = ImGui::GetContentRegionAvail().x;
                    DrawHelpButton(id, label, desc, helpW);
                    ImGui::SameLine();
                    float btnW = std::max(120.f, availW - helpW - rowGap);
                    std::string btnLbl = std::string(label) + "##clk_" + id;
                    if (ImGui::Button(btnLbl.c_str(), ImVec2(btnW, helpW)))
                        fn();
                };

                drawClickRow("bp", lp.clkBpLbl, lp.clkBpDesc, ActionFreeBattlePass);
                drawClickRow("rec", lp.clkRecLbl, lp.clkRecDesc, ActionRecreateCharacter);
                drawClickRow("dth", lp.clkDthLbl, lp.clkDthDesc, ActionDoorToHell);
                drawClickRow("uac", lp.clkUacLbl, lp.clkUacDesc, ActionUnlockAllCompanion);
                drawClickRow("ltp", lp.clkLtpLbl, lp.clkLtpDesc, ActionLearnThisPerk);
                drawClickRow("lasp", lp.clkLaspLbl, lp.clkLaspDesc, ActionLearnAbilitySubPerk);
                drawClickRow("enm", lp.clkEnmLbl, lp.clkEnmDesc, ActionExtremelyNightMare);
                drawClickRow("mhc", lp.clkMhcLbl, lp.clkMhcDesc, ActionMayHemInComing);
            }
#if WS_HAS_SWITCH
            else if (gActiveTab == TAB_SWITCH)
            {
                bool inGame = gPlayerLoadedInGame.load(std::memory_order_acquire);
                if (!inGame)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.80f, 0.25f, 1.00f));
                    ImGui::TextWrapped("%s", lp.switchMainMenuWarn);
                    ImGui::PopStyleColor();
                    ImGui::Separator();
                }

                auto drawSwitchRow = [&](const char *id, const char *label, const char *desc, bool val, const std::function<void(bool)> &onChange) {
                    DrawHelpButton(id, label, desc, helpW);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!inGame);
                    bool cur = val;
                    std::string cbLbl = std::string(label) + "##sw_" + id;
                    if (ImGui::Checkbox(cbLbl.c_str(), &cur))
                        onChange(cur);
                    ImGui::EndDisabled();
                };

                drawSwitchRow("ins", lp.swInsLbl, lp.swInsDesc, gCfg.enhancedInsurance.load(),
                              [](bool v) {
                                  gCfg.enhancedInsurance.store(v);
                                  SaveConfig();
                              });

                drawSwitchRow("gold", lp.swGoldLbl, lp.swGoldDesc, gCfg.goldenDisposer.load(),
                              [](bool v) {
                                  gCfg.goldenDisposer.store(v);
                                  SaveConfig();
                                  PostToMain([v]() { ApplyGoldenDisposer(v); });
                              });

                drawSwitchRow("cd", lp.swCdLbl, lp.swCdDesc, gCfg.haftCooldown.load(),
                              [](bool v) {
                                  gCfg.haftCooldown.store(v);
                                  SaveConfig();
                                  PostToMain([v]() { ApplyHaftCooldown(v); });
                              });

                drawSwitchRow("boss", lp.swBossLbl, lp.swBossDesc, gCfg.playerBoss.load(),
                              [](bool v) {
                                  gCfg.playerBoss.store(v);
                                  SaveConfig();
                                  PostToMain([v]() {
                                      ApplyPlayerBoss(v);
                                      gAppliedBossOnCurrentMap = v;
                                  });
                              });

                drawSwitchRow("giant", lp.swGiantLbl, lp.swGiantDesc, gCfg.giantUnit.load(),
                              [](bool v) {
                                  gCfg.giantUnit.store(v);
                                  SaveConfig();
                                  PostToMain([v]() {
                                      ApplyGiantUnit(v);
                                      gAppliedGiantOnCurrentMap = v;
                                  });
                              });

                drawSwitchRow("peace", lp.swPeaceLbl, lp.swPeaceDesc, gCfg.peaceMode.load(),
                              [](bool v) {
                                  gCfg.peaceMode.store(v);
                                  SaveConfig();
                                  PostToMain([v]() { ApplyPeaceModeOnMain(v, true); });
                              });

                drawSwitchRow("chill", lp.swChillLbl, lp.swChillDesc, gCfg.chillMode.load(),
                              [](bool v) {
                                  gCfg.chillMode.store(v);
                                  SaveConfig();
                                  PostToMain([v]() { ApplyChillModeOnMain(v, true); });
                              });
            }
#endif // WS_HAS_SWITCH
#if WS_HAS_DROPLIST
            else if (gActiveTab == TAB_DROPLIST)
            {
                // Set Coke input + Set button
                {
                    const bool isVi = (gCfg.langIdx == 2);
                    const bool isJp = (gCfg.langIdx == 1);
                    const char *scTitle = isVi ? "Đặt số lượng Coke" : (isJp ? "コーラ設定" : "Set Coke");
                    const char *scAct   = isVi ? "Đặt" : (isJp ? "設定" : "Set");
                    const char *scDesc  = isVi
                        ? "Nhập một con số rồi nhấn Đặt để thay đổi số Coke hiện có (hỗ trợ số 64-bit ở bản Dev)."
                        : (isJp ? "数字を入力して設定を押すと所持コーラを設定できます。"
                                : "Enter a number and tap Set to change your current Coke count (supports 64-bit QWORD in Dev).");

                    DrawHelpButton("set_coke", scTitle, scDesc, helpW);
                    ImGui::SameLine();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(scTitle);

                    static std::string sSetCokeBuf = "1000";
                    float availW = ImGui::GetContentRegionAvail().x;
                    float minTextW = ImGui::CalcTextSize(scAct).x + ImGui::GetStyle().FramePadding.x * 2.f + 18.f;
                    float actionW = std::max(std::floor(148.f * std::max(0.75f, factor)), std::ceil(minTextW));
                    float inputW = std::max(160.f, availW - actionW - rowGap);

                    ImGui::PushItemWidth(inputW);
                    Keyboard::InputString("##dd_set_coke_in", "0", sSetCokeBuf, 0, false);
                    ImGui::PopItemWidth();
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.controlActive);
                    ImGui::PushStyleColor(ImGuiCol_Border, pal.tabActiveBorder);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string scBtn = std::string(scAct) + "##dd_set_coke_btn";
                    if (ImGui::Button(scBtn.c_str(), ImVec2(actionW, 0.f)))
                    {
                        std::string digits;
                        for (char ch : sSetCokeBuf)
                        {
                            if (ch >= '0' && ch <= '9')
                                digits.push_back(ch);
                        }
                        int64_t val = 0;
                        if (!digits.empty())
                        {
                            errno = 0;
                            char *endp = nullptr;
                            unsigned long long parsed = std::strtoull(digits.c_str(), &endp, 10);
                            if (errno == ERANGE || parsed > static_cast<unsigned long long>(INT64_MAX))
                                val = INT64_MAX;
                            else
                                val = static_cast<int64_t>(parsed);
                        }
                        PostToMain([val]() {
                            OfflineColaShop::SetLocalCola64(val, "SetCoke");
                        });
                    }
                    ImGui::PopStyleColor(5);
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();
                }

                const char *ddTitles[6] = {lp.ddCokeTitle, lp.ddDcTitle, lp.ddBlessTitle, lp.ddSummonTitle, lp.ddTeleportTitle, lp.ddAchTitle};
                const char *ddActs[6] = {lp.ddCokeAct, lp.ddDcAct, lp.ddBlessAct, lp.ddSummonAct, lp.ddTeleportAct, lp.ddAchAct};
                const char *ddDescs[6] = {lp.ddCokeDesc, lp.ddDcDesc, lp.ddBlessDesc, lp.ddSummonDesc, lp.ddTeleportDesc, lp.ddAchDesc};
                for (size_t i = 0; i < gDropLists.size() && i < 6; ++i)
                {
                    if (i > 0)
                    {
                        ImGui::Spacing();
                        ImGui::Separator();
                        ImGui::Spacing();
                    }
                    DrawHelpButton(gDropLists[i].key.c_str(), ddTitles[i], ddDescs[i], helpW);
                    ImGui::SameLine();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(ddTitles[i]);
                    DrawSearchableDropList(gDropLists[i], ddActs[i], winFontScale, factor);
                }
            }
#endif // WS_HAS_DROPLIST
#if WS_HAS_BACKUP
            else if (gActiveTab == TAB_BACKUP)
            {
                float availW = ImGui::GetContentRegionAvail().x;
                std::string bDo = std::string(lp.bkBackupBtn) + "##bk_do";
                std::string bRes = std::string(lp.bkRestoreBtn) + "##bk_res";
                std::string bRst = std::string(lp.bkRestartBtn) + "##bk_rst";
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Border, pal.tabActiveBorder);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                if (ImGui::Button(bDo.c_str(), ImVec2(availW, helpW)))
                    CallActivityVoidStatic("startBackup");
                ImGui::PopStyleColor(4);
                if (ImGui::Button(bRes.c_str(), ImVec2(availW, helpW)))
                    CallActivityVoidStatic("startRestorePicker");
                if (ImGui::Button(bRst.c_str(), ImVec2(availW, helpW)))
                    CallActivityVoidStatic("restartGame");

                auto now = std::chrono::steady_clock::now();
                if (now - gLastBackupPoll > std::chrono::milliseconds(400))
                {
                    gLastBackupPoll = now;
                    gBackupStatusCached = CallActivityStringStatic("getBackupStatus");
                }
                if (!gBackupStatusCached.empty())
                {
                    ImGui::Separator();
                    ImGui::TextWrapped("%s", gBackupStatusCached.c_str());
                }
            }
#endif // WS_HAS_BACKUP
#if WS_HAS_PROJECTMAX
            else if (gActiveTab == TAB_MAX)
            {
                bool inGame = gPlayerLoadedInGame.load(std::memory_order_acquire);
                const bool isVi = (gCfg.langIdx == 2);
                const bool isJp = (gCfg.langIdx == 1);

                int mutPending = 0, mutEvoLv = 0;
                bool mutOpen = false;
                auto mutCatalog = ProjectMax::GetMutationCatalogSnapshot(mutPending, mutEvoLv, mutOpen);
                int mutOwned = 0;
                for (const auto &me : mutCatalog)
                    if (me.owned) ++mutOwned;

                ImGui::TextColored(ImVec4(0.45f, 1.00f, 0.55f, 1.0f),
                                   isVi ? "Hấp Thụ Tham Lam: Cấp +%d  |  Mutation Buff: %d/%zu  |  Đang chờ: %d"
                                        : "Gluttonous Absorption: Lv +%d  |  Mutation Buffs: %d/%zu  |  Pending: %d",
                                   mutEvoLv, mutOwned, mutCatalog.size(), mutPending);
                float mutAvailW = ImGui::GetContentRegionAvail().x;
                float mutBtnW = std::max(140.f, (mutAvailW - rowGap) * 0.5f);
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Border, pal.tabActiveBorder);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                if (ImGui::Button(isVi ? "Mở Bảng Mutation Buff##open_mut" : "Open Mutation Buff Menu##open_mut", ImVec2(mutBtnW, helpW)))
                {
                    ProjectMax::SetMutationPickerOpen(true);
                    gCfg.menuVisible = false;
                }
                ImGui::PopStyleColor(4);
                ImGui::SameLine();
                ImGui::BeginDisabled(!inGame);
                if (ImGui::Button(isVi ? "Test: +10 Cấp Hấp Thụ##dbg_lv10" : "Test: +10 Absorption Levels##dbg_lv10", ImVec2(mutBtnW, helpW)))
                    ProjectMax::RequestDebugGrantLevels(10);
                ImGui::EndDisabled();
                ImGui::Separator();

                // Cellular Fusion Core (Reusable Equippable Trinket for Player-M.A.X Fusion)
                {
                    bool fusedNow = MaxFusion::IsFusionActiveUi();
                    ImGui::TextColored(fusedNow ? ImVec4(0.45f, 1.00f, 0.45f, 1.0f) : ImVec4(0.75f, 0.85f, 0.80f, 1.0f),
                                       isVi ? (fusedNow ? "Trạng thái Dung Hợp: ĐANG DUNG HỢP M.A.X (Đang điều khiển trực tiếp)"
                                                        : "Trạng thái Dung Hợp: Chưa kích hoạt (trang bị vào ô Phụ Kiện)")
                                            : (fusedNow ? "Cellular Fusion: ACTIVE (Controlling Project M.A.X)"
                                                        : "Cellular Fusion: Inactive (equip in any Trinket slot)"));
                    float fAvailW = ImGui::GetContentRegionAvail().x;
                    DrawHelpButton("cell_fusion",
                                   isVi ? "Thiết Bị Dung Hợp Tế Bào" : "Cellular Fusion Core",
                                   isVi ? "Phụ kiện tái sử dụng nhiều lần (Trinket).\n- Trang bị vào ô Phụ Kiện để hợp nhất trực tiếp vào Project M.A.X, điều khiển di chuyển và tung toàn bộ 6 kỹ năng qua các nút kỹ năng ngay trong game.\n- Bỏ trang bị bất cứ lúc nào để tách khỏi M.A.X hoàn toàn."
                                        : "Reusable Trinket item (MAX_CellFusion_Core).\n- Equip in any Trinket slot to fuse directly into Project M.A.X, control movement natively, and cast all 6 M.A.X skills from the in-game HUD buttons.\n- Unequip anytime to cleanly separate back to human form.",
                                   helpW);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!inGame);
                    float giveBtnW = std::max(140.f, fAvailW - helpW - rowGap);
                    if (ImGui::Button(isVi ? "Nhận Thiết Bị Dung Hợp Tế Bào (Phụ Kiện)##give_cell_fusion"
                                           : "Give Cellular Fusion Core (Trinket)##give_cell_fusion",
                                      ImVec2(giveBtnW, helpW)))
                    {
                        PostToMain([]() { MaxFusion::GiveFusionCoreToPlayer(); });
                    }
                    ImGui::EndDisabled();
                    ImGui::Separator();
                }

                bool optCine = ProjectMax::GetCinematicModeOption();
                bool optDummy = ProjectMax::GetSummonDummyOption();

                if (ImGui::Checkbox(isVi ? "Chế độ Cinematic##max_opt_cine" : "Cinematic Mode##max_opt_cine", &optCine))
                    ProjectMax::SetCinematicModeOption(optCine);
                ImGui::SameLine();
                if (ImGui::Checkbox(isVi ? "Triệu hồi Dummy##max_opt_dummy" : "Summon Dummy##max_opt_dummy", &optDummy))
                    ProjectMax::SetSummonDummyOption(optDummy);

                const char *titleNote = (!optCine && !optDummy)
                    ? (isVi ? "Kỹ năng & Khả năng Project M.A.X (ấn để thực hiện ngay trong trận):"
                            : (isJp ? "Project M.A.X スキル (タップで即発動):"
                                    : "Project M.A.X Abilities (tap to trigger directly right now):"))
                    : (optCine
                        ? (isVi ? "Thử nghiệm Project M.A.X (sau 4 giây sẽ ẩn Player, bật Cinematic Mode + viền đen & tên cảnh rồi thi triển):"
                                : (isJp ? "Project M.A.X スキルテスト (4びょうごに Cinematic Mode):"
                                        : "Project M.A.X Showcase (4s delay -> hides Player, enters Cinematic Mode with black bars & banner):"))
                        : (isVi ? "Thử nghiệm Project M.A.X (sau 4 giây tự triệu hồi Dummy & quay toàn cảnh KHÔNG có viền đen trên/dưới):"
                                : (isJp ? "Project M.A.X テスト (4びょうごにDummy召喚・黒帯なし):"
                                        : "Project M.A.X Test (4s delay -> spawns Dummy targets & frames scene WITHOUT black bars):")));

                const char *lblRoar   = optDummy
                    ? (isVi ? "Hống (vs Albino Scorpion)" : "Abyssal Roar (vs Albino Scorpion)")
                    : (isVi ? "Hống (Abyssal Roar)"      : "Abyssal Roar");
                const char *lblFlurry = optDummy
                    ? (isVi ? "Loạn Đao Trảm (vs Roach Queen)" : "Chaotic Blade Flurry (vs Roach Queen)")
                    : (isVi ? "Loạn Đao Trảm"                  : "Chaotic Blade Flurry");
                const char *lblCleave = optDummy
                    ? (isVi ? "Đại Đao Trảm (vs Xiao · Markus · Nata)" : "Colossal Cleave (vs 3 Bosses)")
                    : (isVi ? "Đại Đao Trảm"                            : "Colossal Cleave");
                const char *lblDevour = optDummy
                    ? (isVi ? "Hấp Thụ Tham Lam (Athena -> War Machine)" : "Gluttonous Absorption (Athena -> War Machine)")
                    : (isVi ? "Hấp Thụ Tham Lam"                           : "Gluttonous Absorption");
                const char *lblLeap   = optDummy
                    ? (isVi ? "Nhảy Vượt 2 Vật Cản (2 Barricade)" : "Obstacle Super Leap (2 Barricades)")
                    : (isVi ? "Nhảy Vượt Vật Cản"                 : "Obstacle Super Leap");
                const char *lblReel   = optCine
                    ? (isVi ? "Chạy 5 Scene Cinematic (Quay Clip)" : (isJp ? "Play All 5 Scenes (Cinematic Reel)" : "Play All 5 Scenes (Cinematic Reel)"))
                    : (isVi ? "Chạy 5 Scene Test (Không Viền Đen)" : (isJp ? "Play All 5 Scenes (No Black Bars)" : "Play All 5 Scenes (No Black Bars)"));

                const char *descRoar   = optDummy
                    ? (isVi ? "Triệu hồi Albino Scorpion rồi gầm 3 giây phát sóng âm và âm thanh gầm, gây Hoảng Sợ & Bất Động 5 giây."
                            : "Spawns Albino Scorpion and unleashes a 3s sonic-wave Abyssal Roar with custom SFX inflicting 5s Fear & Immobilize.")
                    : (isVi ? "M.A.X tung Hống ngay lập tức phát sóng âm, gây Hoảng Sợ & Bất Động kẻ địch xung quanh 5 giây."
                            : "Immediately casts Abyssal Roar, unleashing sonic shockwave rings inflicting 5s Fear & Immobilize nearby.");
                const char *descFlurry = optDummy
                    ? (isVi ? "Triệu hồi Roach Queen; M.A.X vung vuốt trái chém 3 sóng vuốt chéo gây Chảy Máu (giữ nguyên góc quay ổn định)."
                            : "Spawns Roach Queen; M.A.X unleashes 3 diagonal left-claw waves inflicting Bleed FX under steady camera framing.")
                    : (isVi ? "M.A.X vung vuốt trái phóng 3 sóng vuốt chéo ngay lập tức gây 8% Máu tối đa Sát Thương Chuẩn + Chảy Máu."
                            : "Immediately unleashes 3 diagonal left-claw waves dealing 8% enemy MaxHP True DMG + Bleed FX.");
                const char *descCleave = optDummy
                    ? (isVi ? "Triệu hồi Xiao, Markus & Nata đang đỡ đòn rồi bổ Đại Đao Trảm hất tung cả 3 lên thật cao."
                            : "Spawns blocking Xiao, Markus & Nata and launches all 3 high skyward with Colossal Cleave.")
                    : (isVi ? "M.A.X bổ Đại Đao Trảm ngay lập tức, phá khiên và hất tung kẻ địch trước mặt thật cao."
                            : "Immediately slams Colossal Cleave, shattering guards and launching nearby enemies high skyward.");
                const char *descDevour = optDummy
                    ? (isVi ? "Triệu hồi Athena ở phía trước và War Machine ở phía sau; M.A.X ăn Athena trước rồi dùng xúc tu vươn ra sau kéo War Machine vòng qua đầu bỏ vào mồm nhai & nuốt."
                            : "Spawns Athena in front & War Machine behind; M.A.X devours Athena first, then reaches behind with tentacles to hoist War Machine into its jaws.")
                    : (isVi ? "M.A.X dùng 4 xúc tu bắt kẻ địch gần nhất (trước hoặc sau lưng) kéo vào mồm nhai và nuốt."
                            : "Immediately grabs the nearest enemy (front or behind) with 4 tentacles, chews and swallows it.");
                const char *descLeap   = optDummy
                    ? (isVi ? "Tạo 2 vật cản kế bên nhau; M.A.X ngồi xuống lấy đà, bật nhảy siêu cao qua mọi vật cản, tiếp đất co khớp phát tiếng bịch nặng rồi đứng thẳng lên."
                            : "Spawns 2 barricades side-by-side; M.A.X squats low, leaps super high over all obstacles, compresses knees with heavy thud on landing, then stands upright.")
                    : (isVi ? "M.A.X thực hiện động tác ngồi xuống lấy đà, bật nhảy siêu cao về phía trước, tiếp đất co khớp phát tiếng bịch rồi đứng thẳng lên."
                            : "M.A.X squats low, leaps super high forward, compresses knees with a heavy thud on touchdown, and stands straight upright.");
                const char *descReel   = isVi
                    ? "Cần bật Triệu hồi Dummy để mở khóa (tắt Chế độ Cinematic vẫn chạy được nhưng bỏ 2 viền đen trên/dưới). Sau 4 giây ẩn Player, chạy liền mạch 5 cảnh: Albino Scorpion -> Roach Queen -> 3 Boss -> Athena & War Machine -> Nhảy Vượt 2 Vật Cản."
                    : "Requires Summon Dummy enabled (works even with Cinematic Mode OFF, running full framing without top/bottom black bars). Plays all 5 scenes continuously.";

                if (!inGame)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.80f, 0.25f, 1.00f));
                    ImGui::TextWrapped("%s", lp.switchMainMenuWarn);
                    ImGui::PopStyleColor();
                    ImGui::Separator();
                }

                ImGui::TextWrapped("%s", titleNote);

                auto drawMaxSkillRow = [&](const char *id, const char *label, const char *desc, int skillId, bool extraDisabled) {
                    float availW = ImGui::GetContentRegionAvail().x;
                    DrawHelpButton(id, label, desc, helpW);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!inGame || extraDisabled);
                    float btnW = std::max(120.f, availW - helpW - rowGap);
                    std::string btnLbl = std::string(label) + "##max_sk_" + id;
                    if (ImGui::Button(btnLbl.c_str(), ImVec2(btnW, helpW)))
                        ProjectMax::ScheduleShowcaseTest(skillId);
                    ImGui::EndDisabled();
                };

                drawMaxSkillRow("roar",   lblRoar,   descRoar,   1, false);
                drawMaxSkillRow("flurry", lblFlurry, descFlurry, 2, false);
                drawMaxSkillRow("cleave", lblCleave, descCleave, 3, false);
                drawMaxSkillRow("devour", lblDevour, descDevour, 4, false);
                drawMaxSkillRow("leap",   lblLeap,   descLeap,   5, false);
                {
                    float availW = ImGui::GetContentRegionAvail().x;
                    DrawHelpButton("nslash",
                                   isVi ? "Test Chém Thường (Vật Lý)" : "Test Normal Slash (Physics)",
                                   isVi ? "Kích hoạt hoạt ảnh chém đại đao thường 3 pha có tích lực xoắn hông, tay trái đối trọng và độ trễ quán tính lưỡi kiếm."
                                        : "Triggers M.A.X's 3-phase physics-weighted normal greatsword cleave with torso torque, counter-balance left arm, and blade inertia.",
                                   helpW);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!inGame);
                    float btnW = std::max(120.f, availW - helpW - rowGap);
                    if (ImGui::Button(isVi ? "Chém Thường (Test Vật Lý)##max_nslash" : "Test Normal Greatsword Slash##max_nslash", ImVec2(btnW, helpW)))
                        ProjectMax::RequestTestNormalSlash();
                    ImGui::EndDisabled();
                }
                {
                    ImGui::Separator();
                    ImGui::Text("Dev Moai NPC (Pts: %d)", MoaiNpc::GetPointsSnapshot());
                    ImGui::BeginDisabled(!inGame);
                    float fullW = ImGui::GetContentRegionAvail().x;
                    if (ImGui::Button(isVi ? "Cinematic: Tượng Moai (Quảng Cáo)##moai_promo_cine" : "Cinematic: Moai Promo Ad Scene##moai_promo_cine", ImVec2(fullW, helpW)))
                    {
                        MoaiNpc::RequestMoaiPromoCinematic();
                        gCfg.menuVisible = false;
                    }
                    ImGui::EndDisabled();
                    float tw = std::max(80.f, (ImGui::GetContentRegionAvail().x - rowGap * 2.f) / 3.f);
                    if (ImGui::Button("Moai +50 Pts##moai_dev_p50", ImVec2(tw, helpW)))
                        MoaiNpc::DevAddPoints(50);
                    ImGui::SameLine();
                    if (ImGui::Button("Moai Reset Day##moai_dev_rst", ImVec2(tw, helpW)))
                        MoaiNpc::DevResetDaily();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!inGame);
                    if (ImGui::Button("Moai Teleport##moai_dev_tp", ImVec2(tw, helpW)))
                        MoaiNpc::DevRequestTeleport();
                    ImGui::EndDisabled();
#if WS_EDITION == 3
                    ImGui::Separator();
                    ImGui::Text("MechaGodzilla MK-01 [DEV] (%s%s)",
                                MechaGodzilla::IsPiloting() ? "PILOT" : "PARKED",
                                MechaGodzilla::IsFlying() ? " | JETPACK FLIGHT" : "");
                    ImGui::BeginDisabled(!inGame);
                    float mw = std::max(80.f, (ImGui::GetContentRegionAvail().x - rowGap) * 0.5f);
                    if (ImGui::Button(MechaGodzilla::IsPiloting() ? "Disembark Mecha##mg_exit" : "Board / Summon Mecha##mg_board", ImVec2(mw, helpW)))
                    {
                        if (MechaGodzilla::IsPiloting()) MechaGodzilla::DevRequestDisembark();
                        else MechaGodzilla::DevRequestBoardOrSummon();
                        gCfg.menuVisible = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Toggle Jetpack Flight##mg_fly", ImVec2(mw, helpW)))
                        MechaGodzilla::DevRequestToggleFlight();
                    if (ImGui::Button("Go Scraptown Front##mg_scrap", ImVec2(mw, helpW)))
                    {
                        MechaGodzilla::DevRequestGotoScrap();
                        gCfg.menuVisible = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Go Route 67##mg_r67", ImVec2(mw, helpW)))
                    {
                        MechaGodzilla::DevRequestGotoRoute67();
                        gCfg.menuVisible = false;
                    }
                    ImGui::EndDisabled();
#endif
                }
                ImGui::Separator();

                bool reelUnlocked = optDummy;
                ImGui::PushStyleColor(ImGuiCol_Button, reelUnlocked ? ImVec4(0.14f, 0.48f, 0.28f, 1.0f) : ImVec4(0.22f, 0.24f, 0.27f, 0.75f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, reelUnlocked ? ImVec4(0.18f, 0.60f, 0.35f, 1.0f) : ImVec4(0.25f, 0.27f, 0.30f, 0.85f));
                drawMaxSkillRow("reel",   lblReel,   descReel,   6, !reelUnlocked);
                ImGui::PopStyleColor(2);

                if (!reelUnlocked)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.74f, 0.36f, 0.95f));
                    ImGui::TextWrapped("%s", isVi
                        ? "Cần bật Triệu hồi Dummy để mở khóa nút chạy 5 scene (tắt Chế độ Cinematic vẫn chạy được không viền đen)."
                        : "Enable Summon Dummy to unlock the 5-Scene Reel (works even with Cinematic Mode OFF, no black bars).");
                    ImGui::PopStyleColor();
                }

                float cd = ProjectMax::GetShowcaseUiCountdown();
                int activeSk = ProjectMax::GetShowcaseUiSkill();
                if (activeSk > 0 && cd > 0.0f)
                {
                    ImGui::Separator();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.35f, 1.00f, 0.55f, 1.00f));
                    if (isVi)
                        ImGui::TextWrapped(optCine
                            ? (optDummy ? "Đếm ngược: %.1f giây -> triệu hồi Dummy + bật Cinematic Mode..."
                                        : "Đếm ngược: %.1f giây -> bật Cinematic Mode...")
                            : "Đếm ngược: %.1f giây -> triệu hồi Dummy (không viền đen)...", cd);
                    else
                        ImGui::TextWrapped(optCine
                            ? (optDummy ? "Countdown: %.1fs -> spawning Dummy targets + Cinematic Mode..."
                                        : "Countdown: %.1fs -> entering Cinematic Mode...")
                            : "Countdown: %.1fs -> spawning Dummy targets (no black bars)...", cd);
                    ImGui::PopStyleColor();
                }
            }
#endif // WS_HAS_PROJECTMAX
            else if (gActiveTab == TAB_SETTING)
            {
                ImGui::TextUnformatted(lp.setLangLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##nm_lang", &gCfg.langIdx, kLangLabels.data(), static_cast<int>(kLangLabels.size())))
                    SaveConfig();

                ImGui::TextUnformatted(lp.setFontLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##nm_font_scale", &gCfg.fontScaleIdx, lp.fontScales, 5))
                    SaveConfig();

                ImGui::TextUnformatted(lp.setThemeLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##nm_theme", &gCfg.themeIdx, kThemeLabels.data(), static_cast<int>(kThemeLabels.size())))
                {
                    ApplyMenuStyle();
                    SaveConfig();
                }

                ImGui::TextUnformatted(lp.setToggleSizeLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::SliderFloat("##nm_tgl_size", &gCfg.toggleScale, 0.50f, 2.00f, "%.2fx"))
                    SaveConfig();

                ImGui::Separator();
                std::string showLbl = std::string(lp.setShowToggleLbl) + "##nm_show_tgl";
                if (ImGui::Checkbox(showLbl.c_str(), &gCfg.showToggle))
                {
                    if (!gCfg.showToggle)
                        gCfg.menuVisible = true;
                    SaveConfig();
                }
                std::string transLbl = std::string(lp.setTransToggleLbl) + "##nm_tr_tgl";
                if (ImGui::Checkbox(transLbl.c_str(), &gCfg.transparentToggle))
                    SaveConfig();
                bool xmasOn = gCfg.christmasEvent.load();
                std::string xmasLbl = std::string(lp.setChristmasLbl) + "##nm_xmas";
                if (ImGui::Checkbox(xmasLbl.c_str(), &xmasOn))
                {
                    gCfg.christmasEvent.store(xmasOn, std::memory_order_release);
                    Patch270129::gChristmasEventEnabled.store(xmasOn, std::memory_order_release);
                    SaveConfig();
                    PostToMain([]() {
                        Patch270129::SyncChristmasEventOnMain(GetGameManager());
                    });
                }

                ImGui::Separator();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.84f, 0.20f, 1.00f));
                ImGui::TextUnformatted(lp.setCreditTitle);
                ImGui::PopStyleColor();
                ImGui::BulletText("Facebook: fb/maxleverup2");
                ImGui::BulletText("Discord:  discord/curiousguy333");
            }

            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        // 3. Bottom Footer Bar (version + edition status on left, subtle resize grip on right)
        float footerY = winPos.y + winSz.y - footerH;
        wdl->AddLine(ImVec2(winPos.x, footerY), ImVec2(winPos.x + winSz.x, footerY),
                     ImGui::GetColorU32(pal.divider), 1.0f);

        char footerTxt[96];
        std::snprintf(footerTxt, sizeof(footerTxt), "Wasteland Story v27.02.08 | %s", GetEditionBadgeLabel());
        float footFs = std::clamp(footerH * 0.52f, 14.f, 24.f);
        ImVec2 fSz = hdrFont->CalcTextSizeA(footFs, FLT_MAX, 0.f, footerTxt);
        wdl->AddText(hdrFont, footFs, ImVec2(winPos.x + padX, footerY + (footerH - fSz.y) * 0.5f),
                     ImGui::GetColorU32(pal.textMuted), footerTxt);

        DrawResizeGrip(winPos, sWinSize, ImVec2(minW, minH), ImVec2(maxW, maxH));
        DrawHelpPopup(winFontScale, factor);
    }
    ImGui::End();
    ImGui::PopStyleVar();
#if WS_HAS_PROJECTMAX
    DrawMutationBuffPickerWindow(winFontScale, factor);
#endif
}

void *StartupWorker(void *)
{
    CrashLogger::Step("[STEP 07] Native: StartupWorker thread started");
    JavaVM *vm = nullptr;
    for (int i = 0; i < 600 && !vm; ++i)
    {
        vm = gStartupVM.load(std::memory_order_acquire);
        if (!vm)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!vm)
        return nullptr;

    // Wait briefly for libil2cpp.so to be mapped by Unity before attaching SurfaceView
    for (int i = 0; i < 300; ++i)
    {
        if (isLibraryLoaded("libil2cpp.so"))
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    CrashLogger::Step("[STEP 08] Native: libil2cpp.so mapped -> calling initModMenu");
    InstallEarlyIl2CppInitHook();
    // Wait until after our ~3.08s custom boot splash so the menu appears cleanly on the title screen
    std::this_thread::sleep_for(std::chrono::milliseconds(3500));

    JNIEnv *env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
    {
        initModMenu(reinterpret_cast<void *>(DrawThread), reinterpret_cast<void *>(OnInit), true);
        bool installed = SurfaceOverlay::Install(env);
        vm->DetachCurrentThread();
        if (installed)
        {
            CrashLogger::Step("[STEP 09] Native: SurfaceOverlay::Install completed");
            return nullptr;
        }
    }
    initModMenu(reinterpret_cast<void *>(DrawThread), reinterpret_cast<void *>(OnInit), false);
    CrashLogger::Step("[STEP 09] Native: Fallback initModMenu completed");
    return nullptr;
}
} // namespace

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, [[maybe_unused]] void *reserved)
{
    g_vm = vm;
    gStartupVM.store(vm, std::memory_order_release);
#if WS_EDITION == 3
    const char *edName = "Dev";
#elif WS_EDITION == 2
    const char *edName = "VIP";
#elif WS_EDITION == 1
    const char *edName = "Supporter";
#else
    const char *edName = "Free";
#endif
    CrashLogger::Init(vm, edName);
    CrashLogger::Step("[STEP 06] Native: JNI_OnLoad entered");
    pthread_t ptid;
    if (pthread_create(&ptid, nullptr, StartupWorker, nullptr) == 0)
        pthread_detach(ptid);
    return JNI_VERSION_1_6;
}
