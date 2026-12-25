// Android-LibTool-New/app/src/main/jni/Includes/OfflineColaShop.h
// C++17 / OfflineColaShop.h / Android ARM64 IL2CPP / com.LunariteStudio.WastelandStory (All editions offline Cola Shop)
#pragma once

#include <algorithm>
#include <android/log.h>
#include <atomic>
#include <climits>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace OfflineColaShop
{

struct EncryptedI64
{
    uint64_t enc = 0;
    uint64_t key = 0x5F3759DF9E3779B9ULL;
    uint64_t mirror = ~0xA5A55A5A3C3CC3C3ULL;

    static inline uint64_t RotL(uint64_t x, unsigned r) { return (x << r) | (x >> (64U - r)); }
    static inline uint64_t RotR(uint64_t x, unsigned r) { return (x >> r) | (x << (64U - r)); }
    static inline uint64_t MixKey(uint64_t k)
    {
        k += 0x9E3779B97F4A7C15ULL;
        k = (k ^ (k >> 30)) * 0xBF58476D1CE4E5B9ULL;
        k = (k ^ (k >> 27)) * 0x94D049BB133111EBULL;
        return k ^ (k >> 31);
    }

    EncryptedI64() { Set(0); }

    void Set(int64_t plain)
    {
        uint64_t u = (plain < 0) ? 0ULL : static_cast<uint64_t>(plain);
        key = MixKey(key ^ reinterpret_cast<uintptr_t>(this) ^ 0xD1B54A32D192ED03ULL);
        enc = RotL(u ^ key, 17U) ^ 0xC6A4A7935BD1E995ULL;
        mirror = ~(enc ^ key ^ 0xA5A55A5A3C3CC3C3ULL);
    }

    int64_t Get() const
    {
        if (mirror != ~(enc ^ key ^ 0xA5A55A5A3C3CC3C3ULL))
            return 0LL; // RAM tamper detected
        uint64_t u = RotR(enc ^ 0xC6A4A7935BD1E995ULL, 17U) ^ key;
        if (u > static_cast<uint64_t>(INT64_MAX))
            return 0LL;
        return static_cast<int64_t>(u);
    }
};

struct LocalColaState
{
    EncryptedI64 cola;         // 64-bit encrypted QWORD in RAM
    int64_t totalColaUsed = 0; // 64-bit signed QWORD
    int64_t vipExp = 0;        // 64-bit signed QWORD
    int32_t vipLevel = 0;
    std::vector<std::string> purchasedIds;
};

static std::mutex gMtx;
static LocalColaState gState;
static bool gStateLoaded = false;
static std::atomic<bool> gHooksInstalled{false};
static uintptr_t gLastSyncedGmPtr = 0;
static uintptr_t gLastSyncedProfilePtr = 0;
static int64_t gLastSyncedCola = -1;
static thread_local bool gInLuckyBag = false;

using Void0Fn         = void (*)(void *, const MethodInfo *);
using Void1Fn         = void (*)(void *, void *, const MethodInfo *);
using Int0Fn          = int32_t (*)(void *, const MethodInfo *);
using Bool0Fn         = bool (*)(void *, const MethodInfo *);
using Bool1Fn         = bool (*)(void *, void *, const MethodInfo *);
using DoemzhzmFn      = void (*)(void *, int32_t, bool, void *, const MethodInfo *);
using AddCokeFn       = void (*)(void *, int32_t, bool, const MethodInfo *);

static std::atomic<Void0Fn>    gOrigOpenCokeShop{nullptr};
static std::atomic<Void0Fn>    gOrigUpdateCokeShop{nullptr};
static std::atomic<Void0Fn>    gOrigOnPurchase{nullptr};
static std::atomic<Int0Fn>     gOrigRestoreMKCTV{nullptr};
static std::atomic<DoemzhzmFn> gOrigDoemzhzm{nullptr};
static std::atomic<AddCokeFn>  gOrigAddCoke{nullptr};
static std::atomic<Bool1Fn>    gOrigDidBuyItem{nullptr};
static std::atomic<Void0Fn>    gOrigSecurityCheck{nullptr};
static std::atomic<Void0Fn>    gOrigOnBuyCokeBtn{nullptr};
static std::atomic<Void0Fn>    gOrigShutdownCoke{nullptr};
static std::atomic<Void0Fn>    gOrigSilentCokeLogin{nullptr};
static std::atomic<Void0Fn>    gOrigOnPurchaseLuckyBag{nullptr};
static std::atomic<Bool0Fn>    gOrigHasPaidReceiptRenewed{nullptr};
static std::atomic<Void0Fn>    gOrigBattlePassAuthCheck{nullptr};
static std::atomic<Void0Fn>    gOrigCheckGpudToken{nullptr};
static std::atomic<Int0Fn>     gOrigGiveMeMyPrice{nullptr};
static std::atomic<Void0Fn>    gOrigUpdateDisplayer{nullptr};
static std::atomic<Void0Fn>    gOrigShowItemDetail{nullptr};

static constexpr int32_t ClampToI32(int64_t v)
{
    if (v <= 0)
        return 0;
    if (v >= static_cast<int64_t>(INT32_MAX))
        return INT32_MAX;
    return static_cast<int32_t>(v);
}

static bool Alive(Il2CppObject *obj)
{
    if (!obj || reinterpret_cast<uintptr_t>(obj) < 0x10000ULL)
        return false;
    return IsUnityAlive(obj);
}

using GoGetActiveSelfFn = bool (*)(void *, const MethodInfo *);
using GoSetActiveFn     = void (*)(void *, bool, const MethodInfo *);
using CompGetGoFn       = Il2CppObject *(*)(void *, const MethodInfo *);
using TextSetFn         = void (*)(void *, Il2CppString *, const MethodInfo *);

struct FastShopCache
{
    bool initialized = false;
    Il2CppClass *goCls = nullptr;
    GoGetActiveSelfFn goActiveSelf = nullptr;
    const MethodInfo *goActiveSelfMi = nullptr;
    GoSetActiveFn goSetActive = nullptr;
    const MethodInfo *goSetActiveMi = nullptr;
    CompGetGoFn compGetGo = nullptr;
    const MethodInfo *compGetGoMi = nullptr;

    int32_t offDispMyItem = -1;
    int32_t offDispPriceText = -1;
    int32_t offDispSaleTag = -1;
    int32_t offDispSaleRateText = -1;
    int32_t offItemPrice = -1;
    int32_t offItemPriceSaled = -1;

    Il2CppClass *cachedTextCls = nullptr;
    TextSetFn textSetFn = nullptr;
    const MethodInfo *textSetMi = nullptr;
};
static FastShopCache gFast;

static int32_t ResolveFieldOff(Il2CppClass *cls, const char *name)
{
    if (!cls || !name)
        return -1;
    auto *f = FindFieldDeep(cls, name);
    return f ? static_cast<int32_t>(Il2cpp::GetFieldOffset(f)) : -1;
}

static void EnsureFastCache()
{
    if (gFast.initialized)
        return;
    gFast.goCls = FindClassSmart("GameObject", "UnityEngine.CoreModule.dll");
    if (gFast.goCls)
    {
        if (auto *m = FindMethodNG(gFast.goCls, "get_activeSelf", 0); m && m->methodPointer)
        {
            gFast.goActiveSelf = reinterpret_cast<GoGetActiveSelfFn>(m->methodPointer);
            gFast.goActiveSelfMi = m;
        }
        if (auto *m = FindMethodNG(gFast.goCls, "SetActive", 1); m && m->methodPointer)
        {
            gFast.goSetActive = reinterpret_cast<GoSetActiveFn>(m->methodPointer);
            gFast.goSetActiveMi = m;
        }
    }
    if (auto *compCls = FindClassSmart("Component", "UnityEngine.CoreModule.dll"))
    {
        if (auto *m = FindMethodNG(compCls, "get_gameObject", 0); m && m->methodPointer)
        {
            gFast.compGetGo = reinterpret_cast<CompGetGoFn>(m->methodPointer);
            gFast.compGetGoMi = m;
        }
    }
    if (auto *dispCls = FindClassSmart("CokeShopItemDisplayer", "Assembly-CSharp.dll"))
    {
        gFast.offDispMyItem       = ResolveFieldOff(dispCls, "MyItem");
        gFast.offDispPriceText    = ResolveFieldOff(dispCls, "PriceDisplayer");
        gFast.offDispSaleTag      = ResolveFieldOff(dispCls, "SaleTag");
        gFast.offDispSaleRateText = ResolveFieldOff(dispCls, "SaleRateDisplayer");
    }
    if (auto *itemCls = FindClassSmart("CokeShopItem", "Assembly-CSharp.dll"))
    {
        gFast.offItemPrice      = ResolveFieldOff(itemCls, "Price");
        gFast.offItemPriceSaled = ResolveFieldOff(itemCls, "Price_Saled");
    }
    gFast.initialized = true;
}

static inline Il2CppObject *ReadObjFast(Il2CppObject *obj, int32_t off)
{
    if (!obj || off < 0)
        return nullptr;
    Il2CppObject *v = nullptr;
    std::memcpy(&v, reinterpret_cast<const char *>(obj) + off, sizeof(v));
    return (v && reinterpret_cast<uintptr_t>(v) >= 0x10000ULL) ? v : nullptr;
}

static inline int32_t ReadI32Fast(Il2CppObject *obj, int32_t off)
{
    if (!obj || off < 0)
        return 0;
    int32_t v = 0;
    std::memcpy(&v, reinterpret_cast<const char *>(obj) + off, sizeof(v));
    return v;
}

static Il2CppObject *GetGO(Il2CppObject *obj)
{
    if (!Alive(obj))
        return nullptr;
    EnsureFastCache();
    if (gFast.goCls && Il2cpp::GetObjectClass(obj) == gFast.goCls)
        return obj;
    if (gFast.compGetGo)
        return gFast.compGetGo(obj, gFast.compGetGoMi);
    return InvokeMethod(obj, "get_gameObject", nullptr, 0);
}

static bool IsGOActive(Il2CppObject *obj)
{
    auto *go = GetGO(obj);
    if (!Alive(go))
        return false;
    if (gFast.goActiveSelf)
        return gFast.goActiveSelf(go, gFast.goActiveSelfMi);
    auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    return r ? Il2cpp::GetUnboxedValue<bool>(r) : false;
}

static void SetGOActive(Il2CppObject *obj, bool act)
{
    auto *go = GetGO(obj);
    if (!Alive(go))
        return;
    if (gFast.goActiveSelf && gFast.goActiveSelf(go, gFast.goActiveSelfMi) == act)
        return;
    if (gFast.goSetActive)
    {
        gFast.goSetActive(go, act, gFast.goSetActiveMi);
        return;
    }
    bool b = act;
    void *args[1] = {&b};
    InvokeMethod(go, "SetActive", args, 1);
}

static void SetUiTextFast(Il2CppObject *textObj, const std::string &txt)
{
    if (!Alive(textObj))
        return;
    EnsureFastCache();
    auto *s = reinterpret_cast<Il2CppString *>(Il2cpp::NewString(txt.c_str()));
    if (!s)
        return;
    auto *cls = Il2cpp::GetObjectClass(textObj);
    if (cls && cls == gFast.cachedTextCls && gFast.textSetFn)
    {
        gFast.textSetFn(textObj, s, gFast.textSetMi);
        return;
    }
    if (cls)
    {
        if (auto *m = FindMethodNG(cls, "set_text", 1); m && m->methodPointer)
        {
            if (!gFast.cachedTextCls)
            {
                gFast.cachedTextCls = cls;
                gFast.textSetFn = reinterpret_cast<TextSetFn>(m->methodPointer);
                gFast.textSetMi = m;
            }
            reinterpret_cast<TextSetFn>(m->methodPointer)(textObj, s, m);
            return;
        }
    }
    void *args[1] = {s};
    InvokeMethod(textObj, "set_text", args, 1);
}

static bool WriteObjFieldLocal(Il2CppObject *inst, const char *fieldName, Il2CppObject *val)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL || !fieldName)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return false;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    Il2cpp::SetFieldValue(inst, f, val);
    return true;
}

static std::string GetSaveDir()
{
    std::string dir = "/data/user/0/com.LunariteStudio.WastelandStory/files/network_manager";
    if (auto p = Il2cpp::getPackageName(); !p.empty())
        dir = "/data/user/0/" + p + "/files/network_manager";
    return dir;
}

static std::string GetSavePath()
{
    return GetSaveDir() + "/offline_cola_shop.json";
}

static uint64_t ComputeStateMac(int64_t cola, int64_t used, int64_t vExp, int32_t vLv, const std::vector<std::string> &ids)
{
    uint64_t h = 14695981039346656037ULL ^ 0x4D4F4149434F4C41ULL; // "MOAICOLA" salt
    auto mixBytes = [&](const void *p, size_t n) {
        const auto *b = reinterpret_cast<const uint8_t *>(p);
        for (size_t i = 0; i < n; ++i)
        {
            h ^= b[i];
            h *= 1099511628211ULL;
        }
    };
    mixBytes(&cola, sizeof(cola));
    mixBytes(&used, sizeof(used));
    mixBytes(&vExp, sizeof(vExp));
    mixBytes(&vLv, sizeof(vLv));
    for (const auto &s : ids)
    {
        mixBytes(s.data(), s.size());
        uint8_t sep = 0x1F;
        mixBytes(&sep, 1);
    }
    return h ^ (h >> 33);
}

static std::string EncodeDiskCola(int64_t cola)
{
    uint64_t u = (cola < 0) ? 0ULL : static_cast<uint64_t>(cola);
    uint64_t obf = EncryptedI64::RotL(u ^ 0x7A3C9E1B5D2F4086ULL, 23U) ^ 0x3141592653589793ULL;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(obf));
    return std::string(buf);
}

static bool DecodeDiskCola(const std::string &hexStr, int64_t &outCola)
{
    if (hexStr.empty() || hexStr.size() > 16)
        return false;
    char *endp = nullptr;
    unsigned long long obf = std::strtoull(hexStr.c_str(), &endp, 16);
    if (!endp || *endp != '\0')
        return false;
    uint64_t u = EncryptedI64::RotR(static_cast<uint64_t>(obf) ^ 0x3141592653589793ULL, 23U) ^ 0x7A3C9E1B5D2F4086ULL;
    if (u > static_cast<uint64_t>(INT64_MAX))
        return false;
    outCola = static_cast<int64_t>(u);
    return true;
}

static void SaveLocalLocked()
{
    EnsureDir(GetSaveDir());
    std::ofstream ofs(GetSavePath(), std::ios::trunc);
    if (!ofs.is_open())
        return;
    int64_t plainCola = gState.cola.Get();
    uint64_t mac = ComputeStateMac(plainCola, gState.totalColaUsed, gState.vipExp, gState.vipLevel, gState.purchasedIds);
    char sigBuf[24];
    std::snprintf(sigBuf, sizeof(sigBuf), "%016llx", static_cast<unsigned long long>(mac));

    nlohmann::json j;
    j["cola_hex"] = EncodeDiskCola(plainCola);
    j["totalColaUsed"] = gState.totalColaUsed;
    j["vipExp"] = gState.vipExp;
    j["vipLevel"] = gState.vipLevel;
    j["purchasedIds"] = gState.purchasedIds;
    j["sig"] = std::string(sigBuf);
    ofs << j.dump(2) << "\n";
}

static void EnsureLoadedLocked()
{
    if (gStateLoaded)
        return;
    gStateLoaded = true;
    int64_t loadedCola = 0LL;
    bool needRewriteEncrypted = false;
    std::ifstream ifs(GetSavePath());
    if (ifs.is_open())
    {
        std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        try
        {
            auto j = nlohmann::json::parse(txt, nullptr, false);
            if (!j.is_discarded() && j.is_object())
            {
                gState.totalColaUsed = j.value<int64_t>("totalColaUsed", 0LL);
                gState.vipExp = j.value<int64_t>("vipExp", 0LL);
                gState.vipLevel = j.value<int32_t>("vipLevel", 0);
                gState.purchasedIds.clear();
                if (j.contains("purchasedIds") && j["purchasedIds"].is_array())
                {
                    for (const auto &it : j["purchasedIds"])
                    {
                        if (it.is_string())
                        {
                            std::string s = it.get<std::string>();
                            if (!s.empty() &&
                                std::find(gState.purchasedIds.begin(), gState.purchasedIds.end(), s) == gState.purchasedIds.end())
                            {
                                gState.purchasedIds.push_back(std::move(s));
                            }
                        }
                    }
                }
                if (j.contains("cola_hex") && j["cola_hex"].is_string() && j.contains("sig") && j["sig"].is_string())
                {
                    int64_t dec = 0;
                    std::string sigStr = j["sig"].get<std::string>();
                    char *endp = nullptr;
                    uint64_t diskSig = static_cast<uint64_t>(std::strtoull(sigStr.c_str(), &endp, 16));
                    if (DecodeDiskCola(j["cola_hex"].get<std::string>(), dec) &&
                        endp && *endp == '\0' &&
                        diskSig == ComputeStateMac(dec, gState.totalColaUsed, gState.vipExp, gState.vipLevel, gState.purchasedIds))
                    {
                        loadedCola = dec;
                    }
                    else
                    {
                        loadedCola = 0LL; // Disk file tampered -> reject
                        needRewriteEncrypted = true;
                    }
                }
                else if (j.contains("cola"))
                {
                    // One-time migration from legacy plaintext json to encrypted+signed format
                    loadedCola = std::max<int64_t>(0LL, j.value<int64_t>("cola", 0LL));
                    needRewriteEncrypted = true;
                }
            }
        }
        catch (...) {}
    }
    if (loadedCola < 0) loadedCola = 0;
    if (gState.totalColaUsed < 0) gState.totalColaUsed = 0;
    if (gState.vipExp < 0) gState.vipExp = 0;
    if (gState.vipLevel < 0) gState.vipLevel = 0;
    gState.cola.Set(loadedCola);
    if (needRewriteEncrypted)
        SaveLocalLocked();
}

static void EnsureLoaded()
{
    std::lock_guard<std::mutex> lk(gMtx);
    EnsureLoadedLocked();
}

static int64_t GetLocalCola64()
{
    std::lock_guard<std::mutex> lk(gMtx);
    EnsureLoadedLocked();
    return std::max<int64_t>(0LL, gState.cola.Get());
}

static void SaveLocal()
{
    std::lock_guard<std::mutex> lk(gMtx);
    SaveLocalLocked();
}

static bool HasPurchasedIdLocal(const std::string &id)
{
    if (id.empty())
        return false;
    std::lock_guard<std::mutex> lk(gMtx);
    EnsureLoadedLocked();
    return std::find(gState.purchasedIds.begin(), gState.purchasedIds.end(), id) != gState.purchasedIds.end();
}

static bool AddPurchasedIdLocal(const std::string &id)
{
    if (id.empty())
        return false;
    std::lock_guard<std::mutex> lk(gMtx);
    EnsureLoadedLocked();
    if (std::find(gState.purchasedIds.begin(), gState.purchasedIds.end(), id) != gState.purchasedIds.end())
        return false;
    gState.purchasedIds.push_back(id);
    SaveLocalLocked();
    return true;
}

static bool ListContainsStr(Il2CppObject *list, const std::string &target)
{
    if (!list || target.empty())
        return false;
    int cnt = ListGetCount(list);
    for (int i = 0; i < cnt; ++i)
    {
        auto *item = reinterpret_cast<Il2CppString *>(ListGetItem(list, i));
        if (item && reinterpret_cast<uintptr_t>(item) >= 0x10000ULL && item->to_string() == target)
            return true;
    }
    return false;
}

static void ListAddStr(Il2CppObject *list, const std::string &val)
{
    if (!list || val.empty() || ListContainsStr(list, val))
        return;
    void *s = Il2cpp::NewString(val.c_str());
    if (!s)
        return;
    void *args[1] = {s};
    InvokeMethod(list, "Add", args, 1);
}

static void ListRemoveStr(Il2CppObject *list, const std::string &val)
{
    if (!list || val.empty())
        return;
    int cnt = ListGetCount(list);
    for (int i = cnt - 1; i >= 0; --i)
    {
        auto *item = reinterpret_cast<Il2CppString *>(ListGetItem(list, i));
        if (item && reinterpret_cast<uintptr_t>(item) >= 0x10000ULL && item->to_string() == val)
            ListRemoveAt(list, i);
    }
}

static void EnsureLocalGpudAndProfile(Il2CppObject *gm)
{
    EnsureLoaded();
    if (!Alive(gm))
        return;

    auto *gpud = ReadObjField(gm, "MyGPUD");
    if (!gpud || reinterpret_cast<uintptr_t>(gpud) < 0x10000ULL)
    {
        if (auto *gpudCls = FindClassSmart("GooglePlayUserData", "Assembly-CSharp.dll"))
        {
            if (auto *fresh = Il2cpp::NewObject(gpudCls))
            {
                InvokeMethod(fresh, ".ctor", nullptr, 0);
                WriteObjFieldLocal(gm, "MyGPUD", fresh);
                gpud = fresh;
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "OfflineColaShop: Created local GooglePlayUserData %p (cola=%lld)",
                                    gpud, static_cast<long long>(gState.cola.Get()));
            }
        }
    }

    int64_t localCola = 0, localVipExp = 0, localUsed = 0;
    int32_t localVipLv = 0;
    std::vector<std::string> localPurchased;
    {
        std::lock_guard<std::mutex> lk(gMtx);
        EnsureLoadedLocked();
        localCola = gState.cola.Get();
        localVipExp = gState.vipExp;
        localVipLv = gState.vipLevel;
        localUsed = gState.totalColaUsed;
        localPurchased = gState.purchasedIds;
    }

    if (gpud && reinterpret_cast<uintptr_t>(gpud) >= 0x10000ULL)
    {
        // Native GPUD.Cokes is a 32-bit Int32 adjacent to BattlePass_Ending5Cola_Given (+0x1e4),
        // so saturate to INT32_MAX at the IL2CPP boundary while preserving full QWORD in gState.cola.
        WriteValField<int32_t>(gpud, "Cokes", ClampToI32(localCola));
        WriteValField<int32_t>(gpud, "Current_VIP_EXP", ClampToI32(localVipExp));
        WriteValField<int32_t>(gpud, "WastelandStory_VIP_Level", localVipLv);
        WriteValField<bool>(gpud, "Migrated", true);
        WriteValField<bool>(gpud, "PurchaseValidated", true);
        WriteValField<bool>(gpud, "OnlyCola_Data", false);
        WriteValField<bool>(gpud, "Marked", false);
    }

    if (auto *shop = ReadObjField(gm, "MyCokeShop"); Alive(shop))
    {
        WriteValField<float>(shop, "Total_Cola_Used", static_cast<float>(localUsed));
        WriteValField<bool>(shop, "StoreConnectionFailed", false);
    }

    if (auto *prof = ReadObjField(gm, "MyPlayerProfile"); prof && reinterpret_cast<uintptr_t>(prof) >= 0x10000ULL)
    {
        auto *boughtList = ReadObjField(prof, "AlreadyPurchasedItems");
        if (boughtList && reinterpret_cast<uintptr_t>(boughtList) >= 0x10000ULL)
        {
            uintptr_t pPtr = reinterpret_cast<uintptr_t>(prof);
            bool importedAny = false;
            if (gLastSyncedProfilePtr != pPtr)
            {
                gLastSyncedProfilePtr = pPtr;
                int cnt = ListGetCount(boughtList);
                std::lock_guard<std::mutex> lk(gMtx);
                for (int i = 0; i < cnt; ++i)
                {
                    auto *sObj = reinterpret_cast<Il2CppString *>(ListGetItem(boughtList, i));
                    if (!sObj || reinterpret_cast<uintptr_t>(sObj) < 0x10000ULL)
                        continue;
                    std::string id = sObj->to_string();
                    if (!id.empty() &&
                        std::find(gState.purchasedIds.begin(), gState.purchasedIds.end(), id) == gState.purchasedIds.end())
                    {
                        gState.purchasedIds.push_back(id);
                        importedAny = true;
                    }
                }
                if (importedAny)
                {
                    localPurchased = gState.purchasedIds;
                    SaveLocalLocked();
                }
            }
            for (const auto &pid : localPurchased)
                ListAddStr(boughtList, pid);
        }
    }
}

static void SetUiText(Il2CppObject *textObj, const std::string &txt)
{
    if (!Alive(textObj))
        return;
    void *s = Il2cpp::NewString(txt.c_str());
    if (!s)
        return;
    void *args[1] = {s};
    InvokeMethod(textObj, "set_text", args, 1);
}

static void RefreshColaUi(Il2CppObject *gm, Il2CppObject *ui, Il2CppObject *shop)
{
    EnsureLocalGpudAndProfile(gm);
    if (!Alive(ui))
        ui = FindSingleton("UIManager");
    if (!Alive(shop) && Alive(gm))
        shop = ReadObjField(gm, "MyCokeShop");
    if (!Alive(shop))
        shop = FindSingleton("CokeShop");

    int64_t curCola = GetLocalCola64();
    gLastSyncedCola = curCola;
    if (Alive(ui))
    {
        InvokeMethod(ui, "UpdateCokeShop", nullptr, 0);
        std::string colaStr = std::to_string(curCola);
        SetUiText(ReadObjField(ui, "CurrentCokeCountDisplayer"), colaStr);
        SetUiText(ReadObjField(ui, "CokeCountDisplayer"), colaStr);
        SetUiText(ReadObjField(ui, "WVIP_ColaCount"), colaStr);
    }
    if (Alive(shop))
        InvokeMethod(shop, "DisplayVIPLevel", nullptr, 0);
}

static void ModifyLocalCola(int64_t delta, const char *reason)
{
    int64_t newCola = 0;
    {
        std::lock_guard<std::mutex> lk(gMtx);
        EnsureLoadedLocked();
        int64_t cur = std::max<int64_t>(0LL, gState.cola.Get());
        int64_t next = cur;
        if (delta >= 0)
        {
            next = (cur > INT64_MAX - delta) ? INT64_MAX : (cur + delta);
        }
        else
        {
            uint64_t sub = static_cast<uint64_t>(-(delta + 1)) + 1ULL;
            next = (static_cast<uint64_t>(cur) <= sub) ? 0LL : static_cast<int64_t>(static_cast<uint64_t>(cur) - sub);
        }
        gState.cola.Set(next);
        if (delta < 0)
        {
            uint64_t spentU = static_cast<uint64_t>(-(delta + 1)) + 1ULL;
            int64_t spent = (spentU > static_cast<uint64_t>(INT64_MAX)) ? INT64_MAX : static_cast<int64_t>(spentU);
            gState.totalColaUsed = (gState.totalColaUsed > INT64_MAX - spent) ? INT64_MAX : (gState.totalColaUsed + spent);
            gState.vipExp = (gState.vipExp > INT64_MAX - spent) ? INT64_MAX : (gState.vipExp + spent);
            int64_t lvGain = gState.vipExp / 100LL;
            gState.vipExp %= 100LL;
            int64_t nextLv = static_cast<int64_t>(gState.vipLevel) + lvGain;
            gState.vipLevel = ClampToI32(nextLv);
        }
        newCola = gState.cola.Get();
        SaveLocalLocked();
    }
    auto *gm = GetGameManager();
    auto *ui = FindSingleton("UIManager");
    auto *shop = Alive(gm) ? ReadObjField(gm, "MyCokeShop") : FindSingleton("CokeShop");
    RefreshColaUi(gm, ui, shop);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "OfflineColaShop: cola %+lld -> %lld (%s)",
                        static_cast<long long>(delta), static_cast<long long>(newCola),
                        reason ? reason : "local");
}

static void SetLocalCola64(int64_t val, const char *reason)
{
    int64_t clamped = std::max<int64_t>(0LL, val);
    {
        std::lock_guard<std::mutex> lk(gMtx);
        EnsureLoadedLocked();
        gState.cola.Set(clamped);
        SaveLocalLocked();
    }
    auto *gm = GetGameManager();
    auto *ui = FindSingleton("UIManager");
    auto *shop = Alive(gm) ? ReadObjField(gm, "MyCokeShop") : FindSingleton("CokeShop");
    RefreshColaUi(gm, ui, shop);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "OfflineColaShop: set cola -> %lld (%s)",
                        static_cast<long long>(clamped), reason ? reason : "set");
}

static void AddLocalCola64(int64_t delta, const char *reason)
{
    ModifyLocalCola(delta, reason ? reason : "add64");
}

static std::string GetItemDisplayName(Il2CppObject *item)
{
    if (!Alive(item))
        return "Pack";
    if (auto *sd = ReadObjField(item, "Name"); sd && reinterpret_cast<uintptr_t>(sd) >= 0x10000ULL)
    {
        if (auto *r = InvokeMethod(sd, "Give_Me_Translation", nullptr, 0))
        {
            std::string t = reinterpret_cast<Il2CppString *>(r)->to_string();
            if (!t.empty())
                return t;
        }
    }
    std::string s = ReadStrField(item, "Name_String");
    if (!s.empty())
        return s;
    s = ReadStrField(item, "ID");
    return s.empty() ? std::string("Pack") : s;
}

static void ShowLocalPopup(Il2CppObject *ui, const std::string &msg, bool isError)
{
    auto *sm = FindSingleton("SoundManager");
    Il2CppObject *clip = nullptr;
    if (Alive(sm))
    {
        if (isError)
            InvokeMethod(sm, "PlayErrorSound", nullptr, 0);
        else
            clip = ReadObjField(sm, "SuccessSound");
    }
    if (!Alive(ui))
        ui = FindSingleton("UIManager");
    if (!Alive(ui))
        return;
    void *msgObj = Il2cpp::NewString(msg.c_str());
    if (!msgObj)
        return;
    void *args[2] = {msgObj, isError ? nullptr : clip};
    InvokeMethod(ui, "ShowPopupMessage", args, 2);
}

static bool IsItemAlreadyPurchased(Il2CppObject *gm, Il2CppObject *item)
{
    if (!Alive(item))
        return false;
    std::string id = ReadStrField(item, "ID");
    if (id.empty())
        return false;
    if (HasPurchasedIdLocal(id))
        return true;
    if (Alive(gm))
    {
        if (auto *prof = ReadObjField(gm, "MyPlayerProfile"))
        {
            if (ListContainsStr(ReadObjField(prof, "AlreadyPurchasedItems"), id))
            {
                AddPurchasedIdLocal(id);
                return true;
            }
        }
    }
    return false;
}

static int32_t Hook_RestoreMKCTV(void *, const MethodInfo *)
{
    return ClampToI32(GetLocalCola64());
}

static void Hook_Doemzhzm(void *, int32_t amount, bool, void *detail, const MethodInfo *)
{
    // Only allow positive Cola grants originating from Moai Statue's LuckyBag reward.
    if (amount > 0 && !gInLuckyBag)
        return;
    std::string d = detail ? reinterpret_cast<Il2CppString *>(detail)->to_string() : std::string("moai_luckybag");
    ModifyLocalCola(static_cast<int64_t>(amount), d.c_str());
}

static void Hook_AddCoke(void *, int32_t, bool, const MethodInfo *)
{
    // Disabled: void CokeShop::AddCoke is blocked so non-VIP/external callers cannot inject Coke.
}

static void Hook_UpdateCokeShop(void *self, const MethodInfo *mi)
{
    if (auto fn = gOrigUpdateCokeShop.load(std::memory_order_acquire))
        fn(self, mi);

    auto *ui = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(ui))
        return;

    std::string colaStr = std::to_string(GetLocalCola64());
    SetUiText(ReadObjField(ui, "CurrentCokeCountDisplayer"), colaStr);
    SetUiText(ReadObjField(ui, "CokeCountDisplayer"), colaStr);
    SetUiText(ReadObjField(ui, "WVIP_ColaCount"), colaStr);
}

static void Hook_SecurityCheck(void *, const MethodInfo *)
{
    // Offline Dev build: skip online encryption / tamper verification on Cokes.
}

static void Hook_ShutdownCoke(void *, const MethodInfo *)
{
    // Offline Dev build: never tear down local Cola Shop on failed online checks.
}

static void Hook_SilentCokeLogin(void *, const MethodInfo *)
{
    // Offline Dev build: skip silent Firebase / GPGS Cola Shop background login.
}

static void Hook_BattlePassAuthCheck(void *, const MethodInfo *)
{
    // Offline Dev build: skip online BattlePass receipt ban check.
}

static void Hook_CheckGpudToken(void *, const MethodInfo *)
{
    // Offline Dev build: skip online GPUD device token check.
}

static bool Hook_HasPaidReceiptRenewed(void *self, const MethodInfo *mi)
{
    if (gInLuckyBag)
        return true;
    if (auto fn = gOrigHasPaidReceiptRenewed.load(std::memory_order_acquire))
        return fn(self, mi);
    return false;
}

static void Hook_OnPurchaseLuckyBag(void *self, const MethodInfo *mi)
{
    struct LuckyScope
    {
        bool prev;
        explicit LuckyScope() : prev(gInLuckyBag) { gInLuckyBag = true; }
        ~LuckyScope() { gInLuckyBag = prev; }
    } scope;

    if (auto fn = gOrigOnPurchaseLuckyBag.load(std::memory_order_acquire))
        fn(self, mi);
}

static bool Hook_DidPlayerBuyThisItem(void *, void *targetItem, const MethodInfo *)
{
    auto *item = reinterpret_cast<Il2CppObject *>(targetItem);
    return IsItemAlreadyPurchased(GetGameManager(), item);
}

static void Hook_OnBuyCokeButton(void *, const MethodInfo *)
{
    const bool vi = (gCfg.langIdx == 2);
    std::string msg = vi
        ? "Shop Cola Offline (Dev): nhận Cola từ tượng Moai để test mua gói."
        : "Offline Dev Cola Shop: earn Cola from Moai Statue to test purchases.";
    ShowLocalPopup(FindSingleton("UIManager"), msg, false);
}

static void Hook_OpenCokeShop(void *self, const MethodInfo *)
{
    auto *gm = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(gm))
        gm = GetGameManager();
    if (!Alive(gm))
        return;

    EnsureLocalGpudAndProfile(gm);
    auto *ui = FindSingleton("UIManager");
    auto *shop = ReadObjField(gm, "MyCokeShop");
    if (!Alive(shop))
        shop = FindSingleton("CokeShop");
    if (!Alive(ui) || !Alive(shop))
        return;

    auto *uiShopGo = ReadObjField(ui, "CokeShop");
    if (IsGOActive(uiShopGo))
    {
        RefreshColaUi(gm, ui, shop);
        InvokeMethod(shop, "Initialize2", nullptr, 0);
        return;
    }

    if (!IsGOActive(ReadObjField(ui, "Menu")) &&
        !IsGOActive(ReadObjField(ui, "ConstructionPanel")) &&
        !IsGOActive(ReadObjField(ui, "CraftPanel_Common")))
    {
        InvokeMethod(ui, "OpenMenu", nullptr, 0);
    }

    SetGOActive(ReadObjField(ui, "ConnectingMessage"), false);
    SetGOActive(ReadObjField(ui, "CokeShop_PopeUp"), false);
    SetGOActive(ReadObjField(gm, "SurvivalModeColaShopAskPopup"), false);

    WriteValField<bool>(gm, "OpeningCokeShop", false);
    WriteValField<bool>(gm, "ShopOpening", false);
    WriteValField<bool>(gm, "CokeShopOpened", true);
    WriteValField<bool>(gm, "CokeShopFirstLoadDone", true);

    WriteValField<bool>(shop, "Purchasing", false);
    WriteValField<bool>(shop, "StoreConnectionFailed", false);

    SetGOActive(ReadObjField(shop, "PurchasingMessage"), false);
    SetGOActive(ReadObjField(shop, "PurchasePopUp"), false);
    SetGOActive(ReadObjField(shop, "PurchaseCompletedPopUp"), false);
    SetGOActive(ReadObjField(shop, "PurchaseFailedPopUp"), false);
    SetGOActive(ReadObjField(shop, "PurchaseSuccessPopUp"), false);
    SetGOActive(ReadObjField(shop, "ItemDetailDisplayer"), false);
    SetGOActive(ReadObjField(shop, "CokeSaleUI"), false);

    SetGOActive(uiShopGo, true);
    bool openedOnce = false;
    ReadValField<bool>(shop, "OpenedOnce", openedOnce);
    if (!openedOnce)
        InvokeMethod(shop, "Initialize", nullptr, 0);
    InvokeMethod(shop, "Initialize2", nullptr, 0);
    RefreshColaUi(gm, ui, shop);
    InvokeMethod(shop, "UpdateRacoonMessage", nullptr, 0);

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "OfflineColaShop: Opened Cola Shop offline directly (cola=%lld)",
                        static_cast<long long>(GetLocalCola64()));
}

static void Hook_OnPurchase(void *self, const MethodInfo *)
{
    auto *shop = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(shop))
        return;

    auto *gm = GetGameManager();
    auto *ui = FindSingleton("UIManager");
    EnsureLocalGpudAndProfile(gm);

    auto *disp = ReadObjField(shop, "Currently_Selected_CokeShopItem");
    auto *item = Alive(disp) ? ReadObjField(disp, "MyItem") : nullptr;
    if (!Alive(disp) || !Alive(item))
        return;

    const bool vi = (gCfg.langIdx == 2);
    auto *detailGo = ReadObjField(shop, "ItemDetailDisplayer");
    auto *confirmGo = ReadObjField(shop, "PurchasePopUp");

    // Step 1: Open item details when clicked from the shop grid
    if (!IsGOActive(detailGo))
    {
        InvokeMethod(shop, "ShowItemDetail", nullptr, 0);
        return;
    }

    bool onceOnly = false;
    ReadValField<bool>(item, "CanOnlyPurchaseOnce", onceOnly);

    // Step 2: Open confirmation dialog on first Buy tap
    if (!IsGOActive(confirmGo))
    {
        if (onceOnly && IsItemAlreadyPurchased(gm, item))
        {
            ShowLocalPopup(ui, vi ? "Đã mua gói này rồi!" : "Already purchased!", true);
            return;
        }
        SetGOActive(confirmGo, true);
        return;
    }

    // Step 3: Confirmed purchase — check local Cola balance, then either fail loudly or deliver immediately
    SetGOActive(confirmGo, false);

    bool purchasing = false;
    if (ReadValField<bool>(shop, "Purchasing", purchasing) && purchasing)
        return;

    if (onceOnly && IsItemAlreadyPurchased(gm, item))
    {
        ShowLocalPopup(ui, vi ? "Đã mua gói này rồi!" : "Already purchased!", true);
        return;
    }

    int32_t rawPrice = 0;
    if (auto *pr = InvokeMethod(disp, "GiveMeMyPrice", nullptr, 0))
    {
        rawPrice = Il2cpp::GetUnboxedValue<int32_t>(pr);
    }
    else
    {
        ReadValField<int32_t>(item, "Price", rawPrice);
    }

    bool freeLB = false, isLB = false;
    ReadValField<bool>(shop, "FreeLuckyBagTriggered", freeLB);
    ReadValField<bool>(item, "isLuckyBag", isLB);
    int64_t price64 = (freeLB && isLB) ? 0LL : static_cast<int64_t>(rawPrice);
    if (price64 < 0)
        price64 = 0;

    int64_t curCola = GetLocalCola64();

    std::string itemId = ReadStrField(item, "ID");
    std::string itemName = GetItemDisplayName(item);

    if (curCola < price64)
    {
        char buf[320];
        if (vi)
            std::snprintf(buf, sizeof(buf), "Mua thất bại: Không đủ Cola (Cần %lld, hiện có %lld)",
                          static_cast<long long>(price64), static_cast<long long>(curCola));
        else
            std::snprintf(buf, sizeof(buf), "Purchase failed: Not enough Cola (Need %lld, have %lld)",
                          static_cast<long long>(price64), static_cast<long long>(curCola));
        ShowLocalPopup(ui, buf, true);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "OfflineColaShop: Purchase FAILED id=%s price=%lld cola=%lld",
                            itemId.c_str(), static_cast<long long>(price64), static_cast<long long>(curCola));
        return;
    }

    WriteValField<bool>(shop, "Purchasing", true);
    if (freeLB && isLB)
        WriteValField<bool>(shop, "FreeLuckyBagTriggered", false);

    if (price64 > 0)
        ModifyLocalCola(-price64, itemId.c_str());

    if (onceOnly && !itemId.empty())
    {
        AddPurchasedIdLocal(itemId);
        if (Alive(gm))
        {
            if (auto *prof = ReadObjField(gm, "MyPlayerProfile"))
            {
                ListAddStr(ReadObjField(prof, "AlreadyPurchasedItems"), itemId);
                ListRemoveStr(ReadObjField(prof, "Fav_ColaItems"), itemId);
            }
        }
    }

    if (auto *ue = ReadObjField(item, "UE_On_Purchase"); Alive(ue))
        InvokeMethod(ue, "Invoke", nullptr, 0);

    float scrapStored = 0.0f;
    if (ReadValField<float>(shop, "GoldenScrapPouch_ScrapGain_Stored", scrapStored) && scrapStored > 0.0f)
    {
        if (Alive(gm))
        {
            void *sa[1] = {&scrapStored};
            InvokeMethod(gm, "StartScrapGainDisplay", sa, 1);
        }
        WriteValField<float>(shop, "GoldenScrapPouch_ScrapGain_Stored", 0.0f);
    }

    InvokeMethod(shop, "AlreadyPurchaseButtonUpdate", nullptr, 0);
    InvokeMethod(shop, "ColaItemFavButtonCheck", nullptr, 0);
    InvokeMethod(shop, "CloseItemDetailDisplayer", nullptr, 0);
    InvokeMethod(shop, "Initialize2", nullptr, 0);
    RefreshColaUi(gm, ui, shop);

    int64_t leftCola = GetLocalCola64();
    char okBuf[384];
    if (vi)
        std::snprintf(okBuf, sizeof(okBuf), "Đã mua %s! (-%lld Cola, còn %lld)",
                      itemName.c_str(), static_cast<long long>(price64), static_cast<long long>(leftCola));
    else
        std::snprintf(okBuf, sizeof(okBuf), "Purchased %s! (-%lld Cola, left %lld)",
                      itemName.c_str(), static_cast<long long>(price64), static_cast<long long>(leftCola));

    SetGOActive(ReadObjField(shop, "PurchaseCompletedPopUp"), false);
    ShowLocalPopup(ui, okBuf, false);

    if (Alive(gm))
    {
        InvokeMethod(gm, "Save_Profile", nullptr, 0);
        bool saveAfter = false;
        ReadValField<bool>(item, "SaveAfterPurchase", saveAfter);
        if (saveAfter)
        {
            bool canSave = true;
            if (auto *cs = InvokeMethod(gm, "CheckCanSave", nullptr, 0))
                canSave = Il2cpp::GetUnboxedValue<bool>(cs);
            if (canSave)
            {
                bool dispMsg = false;
                void *sa[1] = {&dispMsg};
                InvokeMethod(gm, "Save", sa, 1);
            }
        }
    }

    WriteValField<bool>(shop, "Purchasing", false);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "OfflineColaShop: Purchased id=%s (-%lld Cola -> %lld left)",
                        itemId.c_str(), static_cast<long long>(price64), static_cast<long long>(leftCola));
}

static bool InstallOneHook(const char *clsName, const char *methName, int argc, void *hookFn, void **outOrig)
{
    auto *cls = FindClassSmart(clsName, "Assembly-CSharp.dll");
    auto *m = cls ? FindMethodNG(cls, methName, argc) : nullptr;
    if (!m || !m->methodPointer)
    {
        __android_log_print(ANDROID_LOG_WARN, "NetworkManager",
                            "OfflineColaShop: Missing method %s::%s/%d", clsName, methName, argc);
        return false;
    }
    void *tramp = nullptr;
    if (DobbyHook(m->methodPointer, hookFn, &tramp) == 0 && tramp)
    {
        *outOrig = tramp;
        return true;
    }
    return false;
}

template <typename Fn>
static void InstallAtomicHook(const char *clsName, const char *methName, int argc, void *hookFn, std::atomic<Fn> &slot)
{
    void *tramp = nullptr;
    if (InstallOneHook(clsName, methName, argc, hookFn, &tramp))
        slot.store(reinterpret_cast<Fn>(tramp), std::memory_order_release);
}

static int32_t ResolveRealItemPrice(Il2CppObject *item, int32_t &outOrig, int32_t &outSaled)
{
    outOrig = 0;
    outSaled = 0;
    if (!Alive(item))
        return 0;
    EnsureFastCache();
    int32_t p = (gFast.offItemPrice >= 0) ? ReadI32Fast(item, gFast.offItemPrice) : 0;
    int32_t ps = (gFast.offItemPriceSaled >= 0) ? ReadI32Fast(item, gFast.offItemPriceSaled) : 0;
    if (gFast.offItemPrice < 0)
        ReadValField<int32_t>(item, "Price", p);
    if (gFast.offItemPriceSaled < 0)
        ReadValField<int32_t>(item, "Price_Saled", ps);
    outOrig = std::max(0, p);
    outSaled = (ps > 0 && ps < outOrig) ? ps : 0;
    return (outSaled > 0) ? outSaled : outOrig;
}

static int32_t Hook_GiveMeMyPrice(void *self, const MethodInfo *mi)
{
    int32_t orig = 0;
    if (auto fn = gOrigGiveMeMyPrice.load(std::memory_order_acquire))
        orig = fn(self, mi);
    if (orig > 0)
        return orig;
    auto *disp = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(disp))
        return orig;
    EnsureFastCache();
    auto *item = (gFast.offDispMyItem >= 0) ? ReadObjFast(disp, gFast.offDispMyItem) : ReadObjField(disp, "MyItem");
    int32_t pOrig = 0, pSaled = 0;
    int32_t realPrice = ResolveRealItemPrice(item, pOrig, pSaled);
    return (realPrice > 0) ? realPrice : orig;
}

static void Hook_UpdateDisplayer(void *self, const MethodInfo *mi)
{
    if (auto fn = gOrigUpdateDisplayer.load(std::memory_order_acquire))
        fn(self, mi);

    auto *disp = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(disp))
        return;
    EnsureFastCache();
    auto *item = (gFast.offDispMyItem >= 0) ? ReadObjFast(disp, gFast.offDispMyItem) : ReadObjField(disp, "MyItem");
    int32_t pOrig = 0, pSaled = 0;
    int32_t realPrice = ResolveRealItemPrice(item, pOrig, pSaled);
    if (realPrice <= 0)
        return;

    auto *priceText    = (gFast.offDispPriceText >= 0) ? ReadObjFast(disp, gFast.offDispPriceText) : ReadObjField(disp, "PriceDisplayer");
    auto *saleTag      = (gFast.offDispSaleTag >= 0) ? ReadObjFast(disp, gFast.offDispSaleTag) : ReadObjField(disp, "SaleTag");
    auto *saleRateText = (gFast.offDispSaleRateText >= 0) ? ReadObjFast(disp, gFast.offDispSaleRateText) : ReadObjField(disp, "SaleRateDisplayer");

    if (pSaled > 0 && pSaled < pOrig)
    {
        int pct = static_cast<int>((100LL * (pOrig - pSaled) + pOrig / 2) / pOrig);
        SetGOActive(saleTag, true);
        SetUiTextFast(saleRateText, "-" + std::to_string(pct) + "% Off!");
        SetUiTextFast(priceText, "<color=#808080>" + std::to_string(pOrig) + "</color> -> <color=#00FF00>" + std::to_string(pSaled) + "</color>");
    }
    else
    {
        if (saleTag && IsGOActive(saleTag))
            SetGOActive(saleTag, false);
        if (saleRateText && IsGOActive(saleRateText))
            SetGOActive(saleRateText, false);
        SetUiTextFast(priceText, std::to_string(pOrig));
    }
}

static void Hook_ShowItemDetail(void *self, const MethodInfo *mi)
{
    if (auto fn = gOrigShowItemDetail.load(std::memory_order_acquire))
        fn(self, mi);

    auto *shop = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(shop))
        return;
    auto *disp = ReadObjField(shop, "Currently_Selected_CokeShopItem");
    auto *item = Alive(disp) ? ReadObjFast(disp, gFast.offDispMyItem) : nullptr;
    if (!Alive(item) && Alive(disp))
        item = ReadObjField(disp, "MyItem");
    int32_t pOrig = 0, pSaled = 0;
    int32_t realPrice = ResolveRealItemPrice(item, pOrig, pSaled);
    if (realPrice <= 0)
        return;

    auto *priceDisp = ReadObjField(shop, "ItemPriceDisplayer");
    if (!Alive(priceDisp))
        return;
    std::string priceStr = std::to_string(realPrice);
    std::string curTxt;
    if (auto *r = InvokeMethod(priceDisp, "get_text", nullptr, 0))
        curTxt = reinterpret_cast<Il2CppString *>(r)->to_string();
    // Preserve native layout/leading spaces when ShowItemDetail already populated the real price via GiveMeMyPrice.
    if (curTxt.find(priceStr) != std::string::npos)
        return;
    size_t lead = 0;
    while (lead < curTxt.size() && (curTxt[lead] == ' ' || curTxt[lead] == '\t'))
        ++lead;
    std::string prefix = (lead > 0) ? curTxt.substr(0, lead) : std::string("    ");
    SetUiTextFast(priceDisp, prefix + priceStr);
}

static void EnsureHooksInstalled()
{
    if (gHooksInstalled.load(std::memory_order_acquire))
        return;
    if (!FindClassSmart("GameManager", "Assembly-CSharp.dll") ||
        !FindClassSmart("CokeShop", "Assembly-CSharp.dll") ||
        !FindClassSmart("UIManager", "Assembly-CSharp.dll"))
        return;
    if (gHooksInstalled.exchange(true))
        return;

    InstallAtomicHook("GameManager", "OpenCokeShop", 0, reinterpret_cast<void *>(Hook_OpenCokeShop), gOrigOpenCokeShop);
    InstallAtomicHook("GameManager", "ShutdownCokeAccess", 0, reinterpret_cast<void *>(Hook_ShutdownCoke), gOrigShutdownCoke);
    InstallAtomicHook("GameManager", "HasPaidReceipt_Renewed", 0, reinterpret_cast<void *>(Hook_HasPaidReceiptRenewed), gOrigHasPaidReceiptRenewed);
    InstallAtomicHook("GameManager", "BattlePass_AuthCheck", 0, reinterpret_cast<void *>(Hook_BattlePassAuthCheck), gOrigBattlePassAuthCheck);
    InstallAtomicHook("GameManager", "CheckGPUD_Token", 0, reinterpret_cast<void *>(Hook_CheckGpudToken), gOrigCheckGpudToken);

    InstallAtomicHook("UIManager", "UpdateCokeShop", 0, reinterpret_cast<void *>(Hook_UpdateCokeShop), gOrigUpdateCokeShop);
    InstallAtomicHook("SceneLoader", "Try_DoSilentCokeShopLogin", 0, reinterpret_cast<void *>(Hook_SilentCokeLogin), gOrigSilentCokeLogin);

    InstallAtomicHook("CokeShop", "OnPurchase", 0, reinterpret_cast<void *>(Hook_OnPurchase), gOrigOnPurchase);
    InstallAtomicHook("CokeShop", "RestoreMKCTV", 0, reinterpret_cast<void *>(Hook_RestoreMKCTV), gOrigRestoreMKCTV);
    InstallAtomicHook("CokeShop", "doemzhzm", 3, reinterpret_cast<void *>(Hook_Doemzhzm), gOrigDoemzhzm);
    InstallAtomicHook("CokeShop", "AddCoke", 2, reinterpret_cast<void *>(Hook_AddCoke), gOrigAddCoke);
    InstallAtomicHook("CokeShop", "Did_Player_Buy_ThisItem", 1, reinterpret_cast<void *>(Hook_DidPlayerBuyThisItem), gOrigDidBuyItem);
    InstallAtomicHook("CokeShop", "Security_Check", 0, reinterpret_cast<void *>(Hook_SecurityCheck), gOrigSecurityCheck);
    InstallAtomicHook("CokeShop", "OnBuyCokeButton", 0, reinterpret_cast<void *>(Hook_OnBuyCokeButton), gOrigOnBuyCokeBtn);
    InstallAtomicHook("CokeShop", "OnPurchase_LuckyBag", 0, reinterpret_cast<void *>(Hook_OnPurchaseLuckyBag), gOrigOnPurchaseLuckyBag);
    InstallAtomicHook("CokeShop", "ShowItemDetail", 0, reinterpret_cast<void *>(Hook_ShowItemDetail), gOrigShowItemDetail);
    InstallAtomicHook("CokeShopItemDisplayer", "GiveMeMyPrice", 0, reinterpret_cast<void *>(Hook_GiveMeMyPrice), gOrigGiveMeMyPrice);
    InstallAtomicHook("CokeShopItemDisplayer", "UpdateDisplayer", 0, reinterpret_cast<void *>(Hook_UpdateDisplayer), gOrigUpdateDisplayer);

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "OfflineColaShop: Installed offline 64-bit QWORD Cola Shop & Moai hooks (Dev)");
}

static void TickOnMain()
{
    EnsureLoaded();
    EnsureHooksInstalled();

    auto *gm = GetGameManager();
    if (!Alive(gm))
        return;

    int64_t curCola = GetLocalCola64();
    uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);
    bool colaChanged = (gLastSyncedCola >= 0 && curCola != gLastSyncedCola);
    if (gmPtr != gLastSyncedGmPtr || !ReadObjField(gm, "MyGPUD") || colaChanged)
    {
        gLastSyncedGmPtr = gmPtr;
        if (colaChanged)
            SaveLocal();
        auto *ui = FindSingleton("UIManager");
        auto *shop = ReadObjField(gm, "MyCokeShop");
        if (!Alive(shop))
            shop = FindSingleton("CokeShop");
        RefreshColaUi(gm, ui, shop);
    }
}

} // namespace OfflineColaShop
