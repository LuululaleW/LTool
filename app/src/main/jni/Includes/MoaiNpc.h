// Android-LibTool-New/app/src/main/jni/Includes/MoaiNpc.h
// C++17 / MoaiNpc.h / Android ARM64 IL2CPP / com.LunariteStudio.WastelandStory
// Places Giant Moai Statue NPC in Scene05_Scraptown between windmill and Airplane Club:
// - Interact dialog: "Cung bai" ("Dang vat" +1 pt/gear | "Dang do an" +3 pts/fresh or cooked food, no mutated), "Nhan hoi dap" (50 pts -> golden glowing eyes + mouth open -> OnPurchase_LuckyBag), "Thoat"
// - Daily claim cap: 2x per local calendar day (resets past 00:00 midnight phone local clock)
#pragma once

#include "MoaiNpcAssets.h"
#include <algorithm>
#include <android/log.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace MoaiNpc
{

struct MVec2 { float x, y; };
struct MVec3 { float x, y, z; };
struct MCol  { float r, g, b, a; };
struct MCol32 { uint8_t r, g, b, a; };

static inline void MWriteObjField(Il2CppObject *inst, const char *fieldName, Il2CppObject *valObj)
{
    if (!inst || reinterpret_cast<uintptr_t>(inst) < 0x10000ULL)
        return;
    auto *cls = Il2cpp::GetObjectClass(inst);
    if (!cls || reinterpret_cast<uintptr_t>(cls) < 0x10000ULL)
        return;
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return;
    Il2cpp::SetFieldValue(inst, f, valObj);
}

static inline Il2CppObject *MClassSysType(Il2CppClass *cls)
{
    if (!cls) return nullptr;
    auto *t = Il2cpp::GetClassType(cls);
    return t ? Il2cpp::GetTypeObject(t) : nullptr;
}

static inline bool MIsObjAlive(Il2CppObject *obj)
{
    if (!obj || reinterpret_cast<uintptr_t>(obj) < 0x10000ULL)
        return false;
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sOpImpl = nullptr;
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sOpImpl && sObjCls) sOpImpl = FindMethodNG(sObjCls, "op_Implicit", 1);
    if (!sOpImpl)
        return IsUnityAlive(obj);
    void *a[1] = {obj};
    Il2CppException *exc = nullptr;
    auto *r = Il2cpp::RuntimeInvoke(sOpImpl, nullptr, a, &exc);
    return (!exc && r) ? Il2cpp::GetUnboxedValue<bool>(r) : false;
}

static Il2CppObject *CreateMoaiTexture(const uint32_t *rgba, int w, int h)
{
    auto *texCls = Il2cpp::FindClass("UnityEngine.Texture2D");
    auto *col32Cls = Il2cpp::FindClass("UnityEngine.Color32");
    if (!texCls || !col32Cls)
        return nullptr;
    auto *tex = Il2cpp::NewObject(texCls);
    if (!tex)
        return nullptr;
    int fmt = 4; // RGBA32
    bool mip = false;
    void *ctorArgs[4] = {&w, &h, &fmt, &mip};
    auto *ctor = FindMethodNG(texCls, ".ctor", 4);
    if (!ctor)
        return nullptr;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, tex, ctorArgs, &exc);
    if (exc)
        return nullptr;

    auto *arr = Il2cpp::ArrayNewGeneric<MCol32>(col32Cls, static_cast<il2cpp_array_size_t>(w * h));
    if (!arr)
        return nullptr;
    const int n = w * h;
    for (int i = 0; i < n; ++i)
    {
        uint32_t px = rgba[i];
        arr->data[i] = {
            static_cast<uint8_t>(px & 0xFFu),
            static_cast<uint8_t>((px >> 8) & 0xFFu),
            static_cast<uint8_t>((px >> 16) & 0xFFu),
            static_cast<uint8_t>((px >> 24) & 0xFFu)
        };
    }
    void *setArgs[1] = {arr};
    InvokeMethod(tex, "SetPixels32", setArgs, 1);

    int fm = 0; // Point crisp pixel-art
    void *fmArgs[1] = {&fm};
    InvokeMethod(tex, "set_filterMode", fmArgs, 1);

    bool uMip = false, noRead = false;
    void *apArgs[2] = {&uMip, &noRead};
    InvokeMethod(tex, "Apply", apArgs, 2);

    int hf = 61; // HideFlags.HideAndDontSave
    void *hfArgs[1] = {&hf};
    InvokeMethod(tex, "set_hideFlags", hfArgs, 1);
    return tex;
}

// ============================================================
// Thread-Safe Persistent State & Local-Clock Midnight Reset
// ============================================================
static std::mutex gStateMtx;
static bool gStateLoaded = false;
static int gPoints = 0;
static std::string gLastClaimDate;
static int gClaimsToday = 0;
static constexpr int kMaxClaimsPerDay = 2;

// Main-thread Native Unity UI state:
// 0=closed, 1=main 3-choice OptionDisplayer, 2=confirm 2-choice, 3=ConvDisplayer speech, 4=Cung bai submenu (Dang vat / Dang do an / Thoat)
static int gMoaiDialogState = 0;
static bool gMoaiShowingNativeInteract = false;
static std::vector<Il2CppObject *> gActivatedParents;

static std::atomic<bool> gInScraptown{false};
static std::atomic<bool> gPlayerNearMoai{false};
static std::atomic<int> gFeedMode{0}; // 0=off, 1=gear(+1), 2=fresh/cooked food(+3)
static std::atomic<bool> gMoaiFeedSessionActive{false};
static int gHideOdAfterFeedFrames = 0;
static bool gNeedUnHideAfterFeed = false;
static std::atomic<bool> gStartAnimRequested{false};
static std::atomic<bool> gDevTeleportRequested{false};
static std::atomic<bool> gPromoCineRequested{false};
static std::atomic<bool> gExternalHideHud{false};

inline void SetExternalHideHud(bool hide)
{
    gExternalHideHud.store(hide, std::memory_order_release);
}

static std::string gCachedSellLabel = "Sell";
static bool gSellLabelCached = false;
static float gFeedGraceTimer = 0.0f;

static std::string GetLocalDateYYYYMMDD()
{
    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    return std::string(buf);
}

static std::string GetMoaiSavePath()
{
    return Core::PrivateDirectory() + "/moai_npc.txt";
}

static void SavePersistLocked()
{
    std::ofstream ofs(GetMoaiSavePath(), std::ios::trunc);
    if (!ofs.is_open())
        return;
    ofs << "points=" << gPoints << "\n";
    ofs << "last_claim_date=" << gLastClaimDate << "\n";
    ofs << "claims_today=" << gClaimsToday << "\n";
}

static void LoadPersistLocked()
{
    if (gStateLoaded)
        return;
    gStateLoaded = true;
    std::ifstream ifs(GetMoaiSavePath());
    if (!ifs.is_open())
        return;
    std::string line;
    while (std::getline(ifs, line))
    {
        if (line.rfind("points=", 0) == 0)
        {
            gPoints = std::max(0, std::atoi(line.substr(7).c_str()));
        }
        else if (line.rfind("last_claim_date=", 0) == 0)
        {
            std::string d = line.substr(16);
            while (!d.empty() && (d.back() == '\r' || d.back() == '\n' || d.back() == ' '))
                d.pop_back();
            gLastClaimDate = d;
        }
        else if (line.rfind("claims_today=", 0) == 0)
        {
            gClaimsToday = std::max(0, std::atoi(line.substr(13).c_str()));
        }
    }
    std::string today = GetLocalDateYYYYMMDD();
    if (!gLastClaimDate.empty() && gLastClaimDate != today)
        gClaimsToday = 0;
}

static int GetClaimsTodayLocked()
{
    LoadPersistLocked();
    std::string today = GetLocalDateYYYYMMDD();
    if (gLastClaimDate != today)
    {
        gLastClaimDate = today;
        gClaimsToday = 0;
    }
    return gClaimsToday;
}

static bool IsDailyLimitReachedLocked()
{
    return GetClaimsTodayLocked() >= kMaxClaimsPerDay;
}

// ============================================================
// Statue, Sign, Flare, Orb & Notice Unity Objects (Scene05_Scraptown)
// ============================================================
static std::vector<std::shared_ptr<Il2CppObject>> gTexPins;
static Il2CppObject *gTexIdle = nullptr;
static Il2CppObject *gTexGlowEyes = nullptr;
static Il2CppObject *gTexMouthOpen = nullptr;
static Il2CppObject *gTexMouthOpenDarkEyes = nullptr;
static Il2CppObject *gTexGoldFlare = nullptr;
static Il2CppObject *gTexOrbGlow = nullptr;
static Il2CppObject *gTexPrayHands = nullptr;

static Il2CppObject *gStatueGo = nullptr;
static Il2CppObject *gStatueTr = nullptr;
static Il2CppObject *gStatueRaw = nullptr;
static Il2CppObject *gSignGo = nullptr;
static Il2CppObject *gSignTr = nullptr;
static Il2CppObject *gSignTxt = nullptr;
static Il2CppObject *gSignOut = nullptr;
static std::vector<std::shared_ptr<Il2CppObject>> gSignPins;
static std::vector<std::shared_ptr<Il2CppObject>> gScenePins;
static float gSignAlpha = 0.0f;
static bool gSignZoneActive = false;
static Il2CppObject *gEyeLGo = nullptr, *gEyeLTr = nullptr, *gEyeLRaw = nullptr;
static Il2CppObject *gEyeRGo = nullptr, *gEyeRTr = nullptr, *gEyeRRaw = nullptr;
static Il2CppObject *gMouthGo = nullptr, *gMouthTr = nullptr, *gMouthRaw = nullptr;

// Native Pixel-Font ScreenSpace Toast ("Moai Point +1" / "Moai Point +5")
static Il2CppObject *gNoticeGo = nullptr;
static Il2CppObject *gNoticeTr = nullptr;
static Il2CppObject *gNoticeTxt = nullptr;
static Il2CppObject *gNoticeOut = nullptr;
static std::vector<std::shared_ptr<Il2CppObject>> gNoticePins;
static float gNativeToastTimer = 0.0f;
static float gNativeToastDur = 2.2f;

static int gAnimPhase = 0; // 0=idle, 1=eyes glowing, 2=mouth open + luckybag, 3=fadeout
static float gAnimTimer = 0.0f;
static bool gLuckyBagFiredThisAnim = false;

static constexpr float kMoaiPosX = 0.76f;
static constexpr float kMoaiPosY = -0.52f;
static constexpr float kMoaiWidth = 0.35f;
static constexpr float kMoaiHeight = 0.605f; // 48:83 exact ratio (full crown comfortably below screen top, fits red dome)
static constexpr int32_t kMoaiSortOrder = 10; // Behind player/companions (ord=20), ahead of Scraptown ruins (ord<=5)

static inline void SetGOActive(Il2CppObject *go, bool active);

static void DestroyGO(Il2CppObject *go)
{
    if (!go || !MIsObjAlive(go))
        return;
    SetGOActive(go, false);
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sDestroyM = nullptr;
    if (!sObjCls) sObjCls = FindClassSmart("UnityEngine.Object", "UnityEngine.CoreModule.dll");
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sDestroyM && sObjCls) sDestroyM = FindMethodNG(sObjCls, "Destroy", 1);
    if (sDestroyM)
    {
        void *args[1] = {go};
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(sDestroyM, nullptr, args, &exc);
    }
}

static void SweepOrphanMoaiGOs()
{
    static Il2CppClass *sGoCls = nullptr;
    static MethodInfo *sFindM = nullptr;
    if (!sGoCls) sGoCls = FindClassSmart("UnityEngine.GameObject", "UnityEngine.CoreModule.dll");
    if (!sGoCls) sGoCls = Il2cpp::FindClass("UnityEngine.GameObject");
    if (!sFindM && sGoCls) sFindM = FindMethodNG(sGoCls, "Find", 1);
    if (!sFindM)
        return;

    static const char *kNames[] = {
        "WS_MoaiStatue",
        "WS_MoaiTitleSign",
        "WS_MoaiEyeL",
        "WS_MoaiEyeR",
        "WS_MoaiMouthGlow",
        "WS_MoaiPrayHands",
        "WS_MoaiOrb_0",
        "WS_MoaiOrb_1",
        "WS_MoaiOrb_2",
        "WS_MoaiPromoCamAnchor",
    };
    for (const char *nm : kNames)
    {
        for (int pass = 0; pass < 4; ++pass)
        {
            void *args[1] = {Il2cpp::NewString(nm)};
            Il2CppException *exc = nullptr;
            auto *found = Il2cpp::RuntimeInvoke(sFindM, nullptr, args, &exc);
            if (exc || !found || !MIsObjAlive(found))
                break;
            DestroyGO(found);
        }
    }
}

static void ResetSceneObjects()
{
    DestroyGO(gStatueGo);
    DestroyGO(gSignGo);
    DestroyGO(gEyeLGo);
    DestroyGO(gEyeRGo);
    DestroyGO(gMouthGo);

    gStatueGo = gStatueTr = gStatueRaw = nullptr;
    gSignGo = gSignTr = gSignTxt = gSignOut = nullptr;
    gScenePins.clear();
    gSignPins.clear();
    gSignAlpha = 0.0f;
    gSignZoneActive = false;
    gEyeLGo = gEyeLTr = gEyeLRaw = nullptr;
    gEyeRGo = gEyeRTr = gEyeRRaw = nullptr;
    gMouthGo = gMouthTr = gMouthRaw = nullptr;
    gAnimPhase = 0;
    gAnimTimer = 0.0f;
    gLuckyBagFiredThisAnim = false;
}

static Il2CppObject *CreateMoaiOrbTexture()
{
    uint32_t pix[16 * 16]{};
    for (int y = 0; y < 16; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            float dx = (static_cast<float>(x) - 7.5f) / 7.5f;
            float dy = (static_cast<float>(y) - 7.5f) / 7.5f;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d > 1.0f) continue;
            float a = (d < 0.42f) ? 1.0f : std::pow(1.0f - (d - 0.42f) / 0.58f, 1.5f);
            uint8_t ch = static_cast<uint8_t>(std::clamp(215.0f + 40.0f * (1.0f - d), 180.0f, 255.0f));
            uint8_t aa = static_cast<uint8_t>(std::clamp(a * 255.0f, 0.0f, 255.0f));
            pix[y * 16 + x] = (static_cast<uint32_t>(aa) << 24) |
                              (static_cast<uint32_t>(ch) << 16) |
                              (static_cast<uint32_t>(ch) << 8) |
                              static_cast<uint32_t>(ch);
        }
    }
    return CreateMoaiTexture(pix, 16, 16);
}

static Il2CppObject *CreatePrayHandsTexture()
{
    static constexpr const char *kRows[10] = {
        "....AAA....",
        "....ABA....",
        "...ACBCA...",
        "...ABEBA...",
        "..ACBEBCA..",
        ".ACBBEBBCA.",
        "AJJBCAABJJA",
        "AJJMAAAMJJA",
        "AMMA...AMMA",
        "AAA.....AAA"
    };
    uint32_t pix[11 * 10]{};
    for (int r = 0; r < 10; ++r)
    {
        int y = 9 - r;
        for (int x = 0; x < 11; ++x)
        {
            char c = kRows[r][x];
            uint32_t col = 0;
            if (c == 'A')      col = 0xFF000000u; // black outline (R=0,G=0,B=0)
            else if (c == 'B') col = 0xFF3DC8FFu; // bright gold (R=255,G=200,B=61)
            else if (c == 'C') col = 0xFF09ABF1u; // amber edge (R=241,G=171,B=9)
            else if (c == 'E') col = 0xFF0E9BDFu; // center seam shade (R=223,G=155,B=14)
            else if (c == 'J') col = 0xFFDD963Au; // blue cuff (R=58,G=150,B=221)
            else if (c == 'M') col = 0xFF6F4B1Du; // dark blue cuff shadow (R=29,G=75,B=111)
            pix[y * 11 + x] = col;
        }
    }
    return CreateMoaiTexture(pix, 11, 10);
}

static Il2CppObject *CreateMoaiMouthOpenDarkEyesTexture()
{
    std::vector<uint32_t> pix(kMoaiW * kMoaiH);
    const int splitY = (kMoaiH * 42) / 100;
    for (int y = 0; y < kMoaiH; ++y)
    {
        const uint32_t *src = (y < splitY) ? kMoaiMouthOpenRGBA : kMoaiIdleRGBA;
        for (int x = 0; x < kMoaiW; ++x)
            pix[y * kMoaiW + x] = src[y * kMoaiW + x];
    }
    return CreateMoaiTexture(pix.data(), kMoaiW, kMoaiH);
}

static void EnsureTextures()
{
    auto keep = [](Il2CppObject *t) {
        if (t) gTexPins.push_back(Il2cpp::GC::RetainObject(t));
        return t;
    };
    if (!gTexIdle)               gTexIdle               = keep(CreateMoaiTexture(kMoaiIdleRGBA, kMoaiW, kMoaiH));
    if (!gTexGlowEyes)           gTexGlowEyes           = keep(CreateMoaiTexture(kMoaiGlowEyesRGBA, kMoaiW, kMoaiH));
    if (!gTexMouthOpen)          gTexMouthOpen          = keep(CreateMoaiTexture(kMoaiMouthOpenRGBA, kMoaiW, kMoaiH));
    if (!gTexMouthOpenDarkEyes)  gTexMouthOpenDarkEyes  = keep(CreateMoaiMouthOpenDarkEyesTexture());
    if (!gTexGoldFlare) gTexGoldFlare = keep(CreateMoaiTexture(kMoaiGoldFlareRGBA, kMoaiFlareW, kMoaiFlareH));
    if (!gTexOrbGlow)   gTexOrbGlow   = keep(CreateMoaiOrbTexture());
    if (!gTexPrayHands) gTexPrayHands = keep(CreatePrayHandsTexture());
}

static Il2CppObject *FindGamePixelFont()
{
    static Il2CppObject *sFont = nullptr;
    static std::shared_ptr<Il2CppObject> sFontPin;
    if (sFont && MIsObjAlive(sFont))
        return sFont;
    if (auto *ui = FindSingleton("UIManager"); ui && MIsObjAlive(ui))
    {
        auto tryText = [&](Il2CppObject *txt) -> bool {
            if (!txt || !MIsObjAlive(txt)) return false;
            if (auto *f = InvokeMethod(txt, "get_font", nullptr, 0); f && MIsObjAlive(f))
            {
                sFont = f;
                sFontPin = Il2cpp::GC::RetainObject(f);
                return true;
            }
            return false;
        };
        if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); cd && MIsObjAlive(cd))
        {
            if (tryText(ReadObjField(cd, "ConvScript"))) return sFont;
            if (tryText(ReadObjField(cd, "Speaker"))) return sFont;
        }
        if (auto *od = ReadObjField(ui, "MyOptionDisplayer"); od && MIsObjAlive(od))
        {
            if (tryText(ReadObjField(od, "PlayerNameDisplay"))) return sFont;
            if (auto *cbList = ReadObjField(od, "CBz"); cbList && ListGetCount(cbList) > 0)
            {
                if (auto *cb0 = ListGetItem(cbList, 0))
                    if (tryText(ReadObjField(cb0, "MyText"))) return sFont;
            }
        }
    }
    return nullptr;
}

static bool CreateWorldQuadGO(const char *name, Il2CppObject *tex, float w, float h,
                              float pivX, float pivY, int sortLayer, int sortOrder,
                              Il2CppObject *&outGo, Il2CppObject *&outTr, Il2CppObject *&outRaw)
{
    auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
    auto *cvsCls = Il2cpp::FindClass("UnityEngine.Canvas");
    auto *rawCls = Il2cpp::FindClass("UnityEngine.UI.RawImage");
    if (!goCls || !cvsCls || !rawCls || !tex)
        return false;

    auto *go = Il2cpp::NewObject(goCls);
    if (!go) return false;
    auto *ctor = FindMethodNG(goCls, ".ctor", 1);
    if (!ctor) return false;
    void *cArgs[1] = {Il2cpp::NewString(name)};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, go, cArgs, &exc);
    if (exc) return false;

    void *cAdd[1] = {MClassSysType(cvsCls)};
    void *rAdd[1] = {MClassSysType(rawCls)};
    auto *cvs = InvokeMethod(go, "AddComponent", cAdd, 1);
    auto *raw = InvokeMethod(go, "AddComponent", rAdd, 1);
    auto *tr = InvokeMethod(go, "get_transform", nullptr, 0);
    if (!cvs || !raw || !tr)
        return false;

    // Parent unparented GO into Unit's scene or match layer from MainCamera/Player
    int32_t goLayer = 0;
    if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
    {
        if (auto *pGo = InvokeMethod(pu, "get_gameObject", nullptr, 0))
        {
            if (auto *lBox = InvokeMethod(pGo, "get_layer", nullptr, 0))
                goLayer = Il2cpp::GetUnboxedValue<int32_t>(lBox);
        }
    }
    if (goLayer != 0)
    {
        void *lA[1] = {&goLayer};
        InvokeMethod(go, "set_layer", lA, 1);
    }

    int mode = 2; // WorldSpace
    bool ovs = true;
    void *ma[1] = {&mode};
    void *ova[1] = {&ovs};
    int32_t lay = sortLayer, ord = sortOrder;
    void *la[1] = {&lay};
    void *oa[1] = {&ord};
    InvokeMethod(cvs, "set_renderMode", ma, 1);
    InvokeMethod(cvs, "set_overrideSorting", ova, 1);
    InvokeMethod(cvs, "set_sortingLayerID", la, 1);
    InvokeMethod(cvs, "set_sortingOrder", oa, 1);

    MVec2 half{0.5f, 0.5f};
    MVec2 piv{pivX, pivY};
    MVec2 sz{w, h};
    void *ha[1] = {&half};
    void *pa[1] = {&piv};
    void *sza[1] = {&sz};
    InvokeMethod(tr, "set_anchorMin", ha, 1);
    InvokeMethod(tr, "set_anchorMax", ha, 1);
    InvokeMethod(tr, "set_pivot", pa, 1);
    InvokeMethod(tr, "set_sizeDelta", sza, 1);

    MVec3 one{1.0f, 1.0f, 1.0f};
    void *sa[1] = {&one};
    InvokeMethod(tr, "set_localScale", sa, 1);

    // Attach camera explicitly if WorldSpace canvas needs eventCamera & assign game layer matching camera culling mask!
    static Il2CppClass *sCamCls = nullptr;
    static MethodInfo *sGetMainCam = nullptr;
    if (!sCamCls) sCamCls = Il2cpp::FindClass("UnityEngine.Camera");
    if (!sGetMainCam && sCamCls) sGetMainCam = FindMethodNG(sCamCls, "get_main", 0);
    if (sGetMainCam)
    {
        Il2CppException *cexc = nullptr;
        if (auto *mainCam = Il2cpp::RuntimeInvoke(sGetMainCam, nullptr, nullptr, &cexc); !cexc && mainCam)
        {
            void *ca2[1] = {mainCam};
            InvokeMethod(cvs, "set_worldCamera", ca2, 1);
        }
    }

    void *ta[1] = {tex};
    InvokeMethod(raw, "set_texture", ta, 1);
    bool ray = false;
    void *ra[1] = {&ray};
    InvokeMethod(raw, "set_raycastTarget", ra, 1);
    MCol white{1.0f, 1.0f, 1.0f, 1.0f};
    void *ca[1] = {&white};
    InvokeMethod(raw, "set_color", ca, 1);

    // Ensure sortingOrder & sizeDelta survive Unity Canvas Awake/OnEnable (called every frame in Sync too if needed)
    outGo = go;
    outTr = tr;
    outRaw = raw;
    return true;
}

static inline void SetGOActive(Il2CppObject *go, bool active)
{
    if (!go || !MIsObjAlive(go)) return;
    void *a[1] = {&active};
    InvokeMethod(go, "SetActive", a, 1);
}

static inline void SetTrPos(Il2CppObject *tr, float x, float y, float z)
{
    if (!tr || !MIsObjAlive(tr)) return;
    MVec3 p{x, y, z};
    void *a[1] = {&p};
    InvokeMethod(tr, "set_position", a, 1);
}

static inline void SetTrSize(Il2CppObject *tr, float w, float h)
{
    if (!tr || !MIsObjAlive(tr)) return;
    MVec2 s{w, h};
    void *a[1] = {&s};
    InvokeMethod(tr, "set_sizeDelta", a, 1);
}

static inline void SetRawCol(Il2CppObject *raw, float r, float g, float b, float a)
{
    if (!raw || !MIsObjAlive(raw)) return;
    MCol c{r, g, b, a};
    void *ca[1] = {&c};
    InvokeMethod(raw, "set_color", ca, 1);
}

static inline void SetRawTex(Il2CppObject *raw, Il2CppObject *tex)
{
    if (!raw || !tex || !MIsObjAlive(raw)) return;
    void *ta[1] = {tex};
    InvokeMethod(raw, "set_texture", ta, 1);
}

static std::string NormalizeUnitySceneName(std::string s)
{
    auto slash = s.find_last_of("/\\");
    if (slash != std::string::npos)
        s = s.substr(slash + 1);
    const std::string ext = ".unity";
    if (s.size() > ext.size() && s.compare(s.size() - ext.size(), ext.size(), ext) == 0)
        s.resize(s.size() - ext.size());
    return s;
}

static std::string ReadUnitySceneName(Il2CppObject *boxedScene, bool &outLoaded)
{
    outLoaded = false;
    if (!boxedScene)
        return {};
    void *rawScene = Il2cpp::GetUnboxedValue(boxedScene);
    if (!rawScene)
        return {};
    int32_t handle = *reinterpret_cast<int32_t *>(rawScene);

    static Il2CppClass *sSceneCls = nullptr;
    static MethodInfo *sGetName = nullptr;
    static MethodInfo *sGetNameInt = nullptr;
    static MethodInfo *sGetIsLoaded = nullptr;
    static MethodInfo *sGetIsLoadedInt = nullptr;
    if (!sSceneCls) sSceneCls = FindClassSmart("UnityEngine.SceneManagement.Scene", "UnityEngine.CoreModule.dll");
    if (!sSceneCls) sSceneCls = Il2cpp::FindClass("UnityEngine.SceneManagement.Scene");
    if (!sSceneCls)
        return {};

    if (!sGetName) sGetName = FindMethodNG(sSceneCls, "get_name", 0);
    if (!sGetNameInt) sGetNameInt = FindMethodNG(sSceneCls, "GetNameInternal", 1);
    if (!sGetIsLoaded) sGetIsLoaded = FindMethodNG(sSceneCls, "get_isLoaded", 0);
    if (!sGetIsLoadedInt) sGetIsLoadedInt = FindMethodNG(sSceneCls, "GetIsLoadedInternal", 1);

    if (sGetIsLoadedInt)
    {
        void *la[1] = {&handle};
        Il2CppException *lexc = nullptr;
        auto *lr = Il2cpp::RuntimeInvoke(sGetIsLoadedInt, nullptr, la, &lexc);
        if (!lexc && lr)
            outLoaded = Il2cpp::GetUnboxedValue<bool>(lr);
    }
    else if (sGetIsLoaded)
    {
        Il2CppException *lexc = nullptr;
        auto *lr = Il2cpp::RuntimeInvoke(sGetIsLoaded, rawScene, nullptr, &lexc);
        if (!lexc && lr)
            outLoaded = Il2cpp::GetUnboxedValue<bool>(lr);
    }
    else
    {
        outLoaded = (handle != 0);
    }

    if (sGetName)
    {
        Il2CppException *exc = nullptr;
        auto *nameObj = Il2cpp::RuntimeInvoke(sGetName, rawScene, nullptr, &exc);
        if (!exc && nameObj)
        {
            std::string nm = NormalizeUnitySceneName(reinterpret_cast<Il2CppString *>(nameObj)->to_string());
            if (!nm.empty())
                return nm;
        }
    }
    if (sGetNameInt && handle != 0)
    {
        void *na[1] = {&handle};
        Il2CppException *exc2 = nullptr;
        auto *nameObj = Il2cpp::RuntimeInvoke(sGetNameInt, nullptr, na, &exc2);
        if (!exc2 && nameObj)
            return NormalizeUnitySceneName(reinterpret_cast<Il2CppString *>(nameObj)->to_string());
    }
    return {};
}

static std::string GetActiveSceneName()
{
    static Il2CppClass *sSmCls = nullptr;
    static MethodInfo *sGetSceneCount = nullptr;
    static MethodInfo *sGetSceneAt = nullptr;
    if (!sSmCls) sSmCls = FindClassSmart("UnityEngine.SceneManagement.SceneManager", "UnityEngine.CoreModule.dll");
    if (!sSmCls) sSmCls = Il2cpp::FindClass("UnityEngine.SceneManagement.SceneManager");
    if (!sGetSceneCount && sSmCls) sGetSceneCount = FindMethodNG(sSmCls, "get_sceneCount", 0);
    if (!sGetSceneAt && sSmCls) sGetSceneAt = FindMethodNG(sSmCls, "GetSceneAt", 1);

    if (sGetSceneCount && sGetSceneAt)
    {
        Il2CppException *cexc = nullptr;
        auto *cntObj = Il2cpp::RuntimeInvoke(sGetSceneCount, nullptr, nullptr, &cexc);
        int32_t count = (!cexc && cntObj) ? Il2cpp::GetUnboxedValue<int32_t>(cntObj) : 0;
        if (count > 32) count = 32;

        std::vector<std::string> loadedNames;
        for (int32_t i = 0; i < count; ++i)
        {
            int32_t idx = i;
            void *args[1] = {&idx};
            Il2CppException *sexc = nullptr;
            auto *boxedScene = Il2cpp::RuntimeInvoke(sGetSceneAt, nullptr, args, &sexc);
            if (!sexc && boxedScene)
            {
                bool loaded = false;
                std::string nm = ReadUnitySceneName(boxedScene, loaded);
                if (loaded && !nm.empty())
                    loadedNames.push_back(std::move(nm));
            }
        }
        if (loadedNames.size() == 1)
            return loadedNames[0];
        if (!loadedNames.empty())
        {
            std::string joined = loadedNames[0];
            for (size_t i = 1; i < loadedNames.size(); ++i)
                joined += "+" + loadedNames[i];
            return joined;
        }
        return {};
    }

    // Secondary fallback only if SceneManager.get_sceneCount / GetSceneAt are unavailable:
    if (auto *smc = FindSingleton("SceneManager_Custom"); smc && MIsObjAlive(smc))
    {
        std::string nm = NormalizeUnitySceneName(ReadStrField(smc, "SceneName"));
        if (!nm.empty())
            return nm;
    }
    static Il2CppClass *sGoCls = nullptr;
    static MethodInfo *sGetSceneM = nullptr;
    if (!sGoCls) sGoCls = FindClassSmart("UnityEngine.GameObject", "UnityEngine.CoreModule.dll");
    if (!sGoCls) sGoCls = Il2cpp::FindClass("UnityEngine.GameObject");
    if (!sGetSceneM && sGoCls) sGetSceneM = FindMethodNG(sGoCls, "get_scene", 0);
    if (sGetSceneM)
    {
        if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
        {
            if (auto *pGo = InvokeMethod(pu, "get_gameObject", nullptr, 0))
            {
                Il2CppException *gexc = nullptr;
                if (auto *boxedScene = Il2cpp::RuntimeInvoke(sGetSceneM, pGo, nullptr, &gexc); !gexc && boxedScene)
                {
                    bool loaded = false;
                    return ReadUnitySceneName(boxedScene, loaded);
                }
            }
        }
    }
    return {};
}

static void EnsureMoaiSpawnedInScraptown()
{
    if (gStatueGo && MIsObjAlive(gStatueGo))
        return;

    ResetSceneObjects();
    SweepOrphanMoaiGOs();
    EnsureTextures();
    if (!gTexIdle || !gTexGlowEyes || !gTexMouthOpen || !gTexGoldFlare)
        return;

    int32_t sortLayer = 0;
    if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
    {
        if (auto *srCls = Il2cpp::FindClass("UnityEngine.SpriteRenderer"))
        {
            if (auto *pGo = InvokeMethod(pu, "get_gameObject", nullptr, 0))
            {
                void *gArgs[1] = {MClassSysType(srCls)};
                if (auto *pSr = InvokeMethod(pGo, "GetComponentInChildren", gArgs, 1))
                {
                    if (auto *lid = InvokeMethod(pSr, "get_sortingLayerID", nullptr, 0))
                        sortLayer = Il2cpp::GetUnboxedValue<int32_t>(lid);
                }
            }
        }
    }
    int32_t sortOrder = kMoaiSortOrder;
    if (!CreateWorldQuadGO("WS_MoaiStatue", gTexIdle, kMoaiWidth, kMoaiHeight, 0.5f, 0.0f,
                           sortLayer, sortOrder, gStatueGo, gStatueTr, gStatueRaw))
        return;
    // Keep Moai as a clean root GameObject inside Scene05_Scraptown (never parent under SceneLoader / DontDestroyOnLoad!)
    {
        MVec3 one{1.0f, 1.0f, 1.0f};
        void *sa[1] = {&one};
        InvokeMethod(gStatueTr, "set_localScale", sa, 1);
    }
    SetTrPos(gStatueTr, kMoaiPosX, kMoaiPosY, 0.0f);

    CreateWorldQuadGO("WS_MoaiEyeL", gTexGoldFlare, 0.13f, 0.13f, 0.5f, 0.5f,
                      sortLayer, sortOrder + 2, gEyeLGo, gEyeLTr, gEyeLRaw);
    CreateWorldQuadGO("WS_MoaiEyeR", gTexGoldFlare, 0.13f, 0.13f, 0.5f, 0.5f,
                      sortLayer, sortOrder + 2, gEyeRGo, gEyeRTr, gEyeRRaw);
    CreateWorldQuadGO("WS_MoaiMouthGlow", gTexGoldFlare, 0.23f, 0.16f, 0.5f, 0.5f,
                      sortLayer, sortOrder + 2, gMouthGo, gMouthTr, gMouthRaw);
    for (auto *flTr : {gEyeLTr, gEyeRTr, gMouthTr})
    {
        if (flTr)
        {
            MVec3 one{1.0f, 1.0f, 1.0f};
            void *sa[1] = {&one};
            InvokeMethod(flTr, "set_localScale", sa, 1);
        }
    }

    gScenePins.clear();
    gScenePins.push_back(Il2cpp::GC::RetainObject(gStatueGo));
    gScenePins.push_back(Il2cpp::GC::RetainObject(gStatueTr));
    gScenePins.push_back(Il2cpp::GC::RetainObject(gStatueRaw));
    if (gEyeLGo) gScenePins.push_back(Il2cpp::GC::RetainObject(gEyeLGo));
    if (gEyeRGo) gScenePins.push_back(Il2cpp::GC::RetainObject(gEyeRGo));
    if (gMouthGo) gScenePins.push_back(Il2cpp::GC::RetainObject(gMouthGo));

    int goLay = -1, goAct = -1;
    if (auto *lb = InvokeMethod(gStatueGo, "get_layer", nullptr, 0)) goLay = Il2cpp::GetUnboxedValue<int32_t>(lb);
    if (auto *ab = InvokeMethod(gStatueGo, "get_activeInHierarchy", nullptr, 0)) goAct = Il2cpp::GetUnboxedValue<bool>(ab) ? 1 : 0;
    float sPos[3]{};
    GetObjectPosition(gStatueGo, sPos);

    SetGOActive(gEyeLGo, false);
    SetGOActive(gEyeRGo, false);
    SetGOActive(gMouthGo, false);

    // White pixel-font location sign above Moai ("Ancient Moai Statue" matching "Bullet Farm" style)
    {
        auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
        auto *cvsCls = Il2cpp::FindClass("UnityEngine.Canvas");
        auto *txtCls = FindClassSmart("UnityEngine.UI.Text", "UnityEngine.UI.dll");
        if (!txtCls) txtCls = Il2cpp::FindClass("UnityEngine.UI.Text");
        auto *outCls = FindClassSmart("UnityEngine.UI.Outline", "UnityEngine.UI.dll");
        if (!outCls) outCls = Il2cpp::FindClass("UnityEngine.UI.Outline");
        if (goCls && cvsCls && txtCls)
        {
            auto *sGo = Il2cpp::NewObject(goCls);
            auto *ctor = sGo ? FindMethodNG(goCls, ".ctor", 1) : nullptr;
            if (ctor)
            {
                void *ca[1] = {Il2cpp::NewString("WS_MoaiTitleSign")};
                Il2CppException *ex = nullptr;
                Il2cpp::RuntimeInvoke(ctor, sGo, ca, &ex);
                if (!ex)
                {
                    void *cAdd[1] = {MClassSysType(cvsCls)};
                    void *tAdd[1] = {MClassSysType(txtCls)};
                    auto *cvs = InvokeMethod(sGo, "AddComponent", cAdd, 1);
                    auto *txt = InvokeMethod(sGo, "AddComponent", tAdd, 1);
                    auto *tr = InvokeMethod(sGo, "get_transform", nullptr, 0);
                    if (cvs && txt && tr)
                    {
                        if (goLay >= 0)
                        {
                            void *la[1] = {&goLay};
                            InvokeMethod(sGo, "set_layer", la, 1);
                        }
                        int mode = 2; bool ovs = true; int32_t lay = sortLayer, ord = sortOrder + 3;
                        void *ma[1] = {&mode}; void *ova[1] = {&ovs}; void *la[1] = {&lay}; void *oa[1] = {&ord};
                        InvokeMethod(cvs, "set_renderMode", ma, 1);
                        InvokeMethod(cvs, "set_overrideSorting", ova, 1);
                        InvokeMethod(cvs, "set_sortingLayerID", la, 1);
                        InvokeMethod(cvs, "set_sortingOrder", oa, 1);
                        if (auto *camCls = Il2cpp::FindClass("UnityEngine.Camera"))
                        {
                            if (auto *getCam = FindMethodNG(camCls, "get_main", 0))
                            {
                                Il2CppException *cex = nullptr;
                                if (auto *mc = Il2cpp::RuntimeInvoke(getCam, nullptr, nullptr, &cex); !cex && mc)
                                {
                                    void *wc[1] = {mc};
                                    InvokeMethod(cvs, "set_worldCamera", wc, 1);
                                }
                            }
                        }
                        MVec2 sz{420.0f, 70.0f};
                        void *sza[1] = {&sz};
                        InvokeMethod(tr, "set_sizeDelta", sza, 1);
                        MVec3 sc{0.0018f, 0.0018f, 1.0f};
                        void *sca[1] = {&sc};
                        InvokeMethod(tr, "set_localScale", sca, 1);
                        SetTrPos(tr, kMoaiPosX, kMoaiPosY + 0.86f * kMoaiHeight, 0.0f);

                        if (auto *fnt = FindGamePixelFont())
                        {
                            void *fa[1] = {fnt};
                            InvokeMethod(txt, "set_font", fa, 1);
                        }
                        int fsz = 36; int align = 4; int hOv = 1; int vOv = 1; bool ray = false;
                        void *fsa[1] = {&fsz}; void *ala[1] = {&align}; void *hoa[1] = {&hOv}; void *voa[1] = {&vOv}; void *rya[1] = {&ray};
                        InvokeMethod(txt, "set_fontSize", fsa, 1);
                        InvokeMethod(txt, "set_alignment", ala, 1);
                        InvokeMethod(txt, "set_horizontalOverflow", hoa, 1);
                        InvokeMethod(txt, "set_verticalOverflow", voa, 1);
                        InvokeMethod(txt, "set_raycastTarget", rya, 1);
                        MCol white{1.0f, 1.0f, 1.0f, 0.0f};
                        void *wca[1] = {&white};
                        InvokeMethod(txt, "set_color", wca, 1);
                        void *txta[1] = {Il2cpp::NewString("Ancient Moai Statue")};
                        InvokeMethod(txt, "set_text", txta, 1);

                        Il2CppObject *olObj = nullptr;
                        if (outCls)
                        {
                            void *oAdd[1] = {MClassSysType(outCls)};
                            if (auto *ol = InvokeMethod(sGo, "AddComponent", oAdd, 1))
                            {
                                olObj = ol;
                                MCol blk{0.0f, 0.0f, 0.0f, 0.0f};
                                MVec2 dist{2.5f, -2.5f};
                                void *oca[1] = {&blk}; void *oda[1] = {&dist};
                                InvokeMethod(ol, "set_effectColor", oca, 1);
                                InvokeMethod(ol, "set_effectDistance", oda, 1);
                            }
                        }
                        SetGOActive(sGo, false);
                        gSignGo = sGo;
                        gSignTr = tr;
                        gSignTxt = txt;
                        gSignOut = olObj;
                        gSignAlpha = 0.0f;
                        gSignZoneActive = false;
                        gSignPins.clear();
                        gSignPins.push_back(Il2cpp::GC::RetainObject(gSignGo));
                        gSignPins.push_back(Il2cpp::GC::RetainObject(gSignTr));
                        gSignPins.push_back(Il2cpp::GC::RetainObject(gSignTxt));
                        if (gSignOut)
                            gSignPins.push_back(Il2cpp::GC::RetainObject(gSignOut));
                    }
                }
            }
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MoaiNpc: Spawned Giant Moai Statue world=(%.2f,%.2f,%.2f) sz=(%.2f,%.2f) sortLayer=%d ord=%d goLayer=%d act=%d",
                        sPos[0], sPos[1], sPos[2], kMoaiWidth, kMoaiHeight, sortLayer, sortOrder, goLay, goAct);
}

static void UpdateMoaiSignVisibility(float dt, float px, bool invOpen, bool forceVisible = false)
{
    if (!gSignGo || !MIsObjAlive(gSignGo))
        return;

    if (!forceVisible && gExternalHideHud.load(std::memory_order_acquire))
    {
        gSignAlpha = 0.0f;
        SetGOActive(gSignGo, false);
        return;
    }

    float dist = std::fabs(px - kMoaiPosX);
    if (!gSignZoneActive && dist <= 0.44f)
        gSignZoneActive = true;
    else if (gSignZoneActive && dist > 0.52f)
        gSignZoneActive = false;

    bool wantShow = forceVisible || (gSignZoneActive && !invOpen);
    gSignAlpha = wantShow
        ? std::min(1.0f, gSignAlpha + dt * 4.5f)
        : std::max(0.0f, gSignAlpha - dt * 3.5f);

    if (gSignAlpha > 0.01f)
    {
        SetGOActive(gSignGo, true);
        if (gSignTxt && MIsObjAlive(gSignTxt))
        {
            MCol white{1.0f, 1.0f, 1.0f, gSignAlpha};
            void *wca[1] = {&white};
            InvokeMethod(gSignTxt, "set_color", wca, 1);
        }
        if (gSignOut && MIsObjAlive(gSignOut))
        {
            MCol blk{0.0f, 0.0f, 0.0f, gSignAlpha};
            void *oca[1] = {&blk};
            InvokeMethod(gSignOut, "set_effectColor", oca, 1);
        }
        if (gSignTr && MIsObjAlive(gSignTr))
            SetTrPos(gSignTr, kMoaiPosX, kMoaiPosY + 0.86f * kMoaiHeight - (1.0f - gSignAlpha) * 0.018f, 0.0f);
    }
    else
    {
        SetGOActive(gSignGo, false);
    }
}

static void EnsureNativeNoticeBuilt()
{
    if (gNoticeGo && MIsObjAlive(gNoticeGo) && gNoticeTxt && MIsObjAlive(gNoticeTxt))
    {
        if (auto *f = FindGamePixelFont())
        {
            void *fa[1] = {f};
            InvokeMethod(gNoticeTxt, "set_font", fa, 1);
        }
        return;
    }
    auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
    auto *cvsCls = Il2cpp::FindClass("UnityEngine.Canvas");
    auto *txtCls = FindClassSmart("UnityEngine.UI.Text", "UnityEngine.UI.dll");
    if (!txtCls) txtCls = Il2cpp::FindClass("UnityEngine.UI.Text");
    auto *outCls = FindClassSmart("UnityEngine.UI.Outline", "UnityEngine.UI.dll");
    if (!outCls) outCls = Il2cpp::FindClass("UnityEngine.UI.Outline");
    auto *objCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!goCls || !cvsCls || !txtCls)
        return;

    auto *go = Il2cpp::NewObject(goCls);
    auto *ctor = go ? FindMethodNG(goCls, ".ctor", 1) : nullptr;
    if (!ctor) return;
    void *ca[1] = {Il2cpp::NewString("WS_MoaiPointToast")};
    Il2CppException *ex = nullptr;
    Il2cpp::RuntimeInvoke(ctor, go, ca, &ex);
    if (ex) return;

    if (objCls)
    {
        if (auto *dd = FindMethodNG(objCls, "DontDestroyOnLoad", 1))
        {
            void *da[1] = {go};
            Il2CppException *dex = nullptr;
            Il2cpp::RuntimeInvoke(dd, nullptr, da, &dex);
        }
    }
    void *cAdd[1] = {MClassSysType(cvsCls)};
    auto *cvs = InvokeMethod(go, "AddComponent", cAdd, 1);
    if (!cvs) return;
    int mode = 0; // ScreenSpaceOverlay
    int32_t ord = 32000;
    void *ma[1] = {&mode}; void *oa[1] = {&ord};
    InvokeMethod(cvs, "set_renderMode", ma, 1);
    InvokeMethod(cvs, "set_sortingOrder", oa, 1);

    auto *childGo = Il2cpp::NewObject(goCls);
    if (!childGo) return;
    void *ca2[1] = {Il2cpp::NewString("WS_MoaiPointToastText")};
    Il2cpp::RuntimeInvoke(ctor, childGo, ca2, &ex);
    if (ex) return;
    void *tAdd[1] = {MClassSysType(txtCls)};
    auto *txt = InvokeMethod(childGo, "AddComponent", tAdd, 1);
    auto *tr = InvokeMethod(childGo, "get_transform", nullptr, 0);
    auto *rootTr = InvokeMethod(go, "get_transform", nullptr, 0);
    if (!txt || !tr || !rootTr) return;

    bool stay = false;
    void *sp[2] = {rootTr, &stay};
    InvokeMethod(tr, "SetParent", sp, 2);
    MVec2 anc{0.5f, 0.74f}; MVec2 piv{0.5f, 0.5f}; MVec2 sz{900.0f, 110.0f}; MVec2 pos{0.0f, 0.0f};
    void *aa[1] = {&anc}; void *pa[1] = {&piv}; void *sza[1] = {&sz}; void *psa[1] = {&pos};
    InvokeMethod(tr, "set_anchorMin", aa, 1);
    InvokeMethod(tr, "set_anchorMax", aa, 1);
    InvokeMethod(tr, "set_pivot", pa, 1);
    InvokeMethod(tr, "set_sizeDelta", sza, 1);
    InvokeMethod(tr, "set_anchoredPosition", psa, 1);
    MVec3 one{1.0f, 1.0f, 1.0f};
    void *ona[1] = {&one};
    InvokeMethod(tr, "set_localScale", ona, 1);

    if (auto *f = FindGamePixelFont())
    {
        void *fa[1] = {f};
        InvokeMethod(txt, "set_font", fa, 1);
    }
    int fsz = 52; int align = 4; int hOv = 1; int vOv = 1; bool ray = false;
    void *fsa[1] = {&fsz}; void *ala[1] = {&align}; void *hoa[1] = {&hOv}; void *voa[1] = {&vOv}; void *rya[1] = {&ray};
    InvokeMethod(txt, "set_fontSize", fsa, 1);
    InvokeMethod(txt, "set_alignment", ala, 1);
    InvokeMethod(txt, "set_horizontalOverflow", hoa, 1);
    InvokeMethod(txt, "set_verticalOverflow", voa, 1);
    InvokeMethod(txt, "set_raycastTarget", rya, 1);

    Il2CppObject *ol = nullptr;
    if (outCls)
    {
        void *oAdd[1] = {MClassSysType(outCls)};
        if ((ol = InvokeMethod(childGo, "AddComponent", oAdd, 1)))
        {
            MCol blk{0.0f, 0.0f, 0.0f, 1.0f};
            MVec2 dist{3.0f, -3.0f};
            void *oca[1] = {&blk}; void *oda[1] = {&dist};
            InvokeMethod(ol, "set_effectColor", oca, 1);
            InvokeMethod(ol, "set_effectDistance", oda, 1);
        }
    }

    SetGOActive(go, false);
    gNoticeGo = go;
    gNoticeTr = tr;
    gNoticeTxt = txt;
    gNoticeOut = ol;
    gNoticePins.clear();
    gNoticePins.push_back(Il2cpp::GC::RetainObject(gNoticeGo));
    gNoticePins.push_back(Il2cpp::GC::RetainObject(gNoticeTr));
    gNoticePins.push_back(Il2cpp::GC::RetainObject(gNoticeTxt));
    if (gNoticeOut) gNoticePins.push_back(Il2cpp::GC::RetainObject(gNoticeOut));
}

static void ShowNativeMoaiNotice(const std::string &msg, float dur = 2.2f)
{
    EnsureNativeNoticeBuilt();
    if (!gNoticeGo || !gNoticeTxt || !MIsObjAlive(gNoticeGo) || !MIsObjAlive(gNoticeTxt))
        return;
    void *ta[1] = {Il2cpp::NewString(msg.c_str())};
    InvokeMethod(gNoticeTxt, "set_text", ta, 1);
    MCol gold{1.0f, 0.90f, 0.28f, 1.0f};
    void *ca[1] = {&gold};
    InvokeMethod(gNoticeTxt, "set_color", ca, 1);
    if (gNoticeOut && MIsObjAlive(gNoticeOut))
    {
        MCol blk{0.0f, 0.0f, 0.0f, 1.0f};
        void *oca[1] = {&blk};
        InvokeMethod(gNoticeOut, "set_effectColor", oca, 1);
    }
    if (gNoticeTr && MIsObjAlive(gNoticeTr))
    {
        MVec2 p{0.0f, 0.0f};
        void *pa[1] = {&p};
        InvokeMethod(gNoticeTr, "set_anchoredPosition", pa, 1);
    }
    gNativeToastDur = dur;
    gNativeToastTimer = dur;
    SetGOActive(gNoticeGo, true);
}

static void TickNativeMoaiNotice(float dt)
{
    if (gNativeToastTimer <= 0.0f || !gNoticeGo || !MIsObjAlive(gNoticeGo))
        return;
    gNativeToastTimer = std::max(0.0f, gNativeToastTimer - dt);
    float elapsed = gNativeToastDur - gNativeToastTimer;
    float alpha = (gNativeToastTimer < 0.55f) ? std::clamp(gNativeToastTimer / 0.55f, 0.0f, 1.0f) : 1.0f;
    if (gNoticeTxt && MIsObjAlive(gNoticeTxt))
    {
        MCol gold{1.0f, 0.90f, 0.28f, alpha};
        void *ca[1] = {&gold};
        InvokeMethod(gNoticeTxt, "set_color", ca, 1);
    }
    if (gNoticeOut && MIsObjAlive(gNoticeOut))
    {
        MCol blk{0.0f, 0.0f, 0.0f, alpha};
        void *oca[1] = {&blk};
        InvokeMethod(gNoticeOut, "set_effectColor", oca, 1);
    }
    if (gNoticeTr && MIsObjAlive(gNoticeTr))
    {
        MVec2 p{0.0f, elapsed * 18.0f};
        void *pa[1] = {&p};
        InvokeMethod(gNoticeTr, "set_anchoredPosition", pa, 1);
    }
    if (gNativeToastTimer <= 0.0f)
        SetGOActive(gNoticeGo, false);
}

// ============================================================
// Trigger Game Reward (CokeShop.OnPurchase_LuckyBag)
// ============================================================
static void TriggerAddLuckyBag()
{
    auto *shop = FindSingleton("CokeShop");
    if (!shop)
    {
        __android_log_print(ANDROID_LOG_WARN, "NetworkManager", "MoaiNpc: CokeShop singleton not found");
        return;
    }
    auto *cls = Il2cpp::GetObjectClass(shop);
    auto *m = cls ? FindMethodNG(cls, "OnPurchase_LuckyBag", 0) : nullptr;
    if (m)
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(m, shop, nullptr, &exc);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Triggered CokeShop.OnPurchase_LuckyBag() exc=%p", exc);
        if (!exc)
            return;
    }
    if (auto *lb = ReadObjField(shop, "LuckyBag"))
    {
        if (auto *ue = ReadObjField(lb, "UE_On_Purchase"))
        {
            InvokeMethod(ue, "Invoke", nullptr, 0);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Fallback LuckyBag.UE_On_Purchase.Invoke()");
        }
    }
}

static void TickAwakeningAnim(float dt)
{
    if (gAnimPhase == 0 || !gStatueGo || !MIsObjAlive(gStatueGo))
        return;

    gAnimTimer += dt;
    float t = gAnimTimer;

    if (t < 1.15f)
    {
        gAnimPhase = 1;
        float p = std::clamp(t / 1.15f, 0.0f, 1.0f);
        float pulse = 0.85f + 0.15f * std::sin(t * 18.0f);
        SetRawTex(gStatueRaw, gTexGlowEyes);

        float sx = kMoaiPosX + std::sin(t * 48.0f) * 0.005f * p;
        SetTrPos(gStatueTr, sx, kMoaiPosY, 0.0f);

        float es = (0.06f + 0.125f * p) * pulse;
        SetGOActive(gEyeLGo, true);
        SetGOActive(gEyeRGo, true);
        SetGOActive(gMouthGo, false);
        SetTrPos(gEyeLTr, sx - 0.264f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrPos(gEyeRTr, sx + 0.244f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrSize(gEyeLTr, es, es);
        SetTrSize(gEyeRTr, es, es);
        SetRawCol(gEyeLRaw, 1.0f, 0.86f, 0.35f, 0.35f + 0.65f * p);
        SetRawCol(gEyeRRaw, 1.0f, 0.86f, 0.35f, 0.35f + 0.65f * p);
    }
    else if (t < 2.65f)
    {
        gAnimPhase = 2;
        float p = std::clamp((t - 1.15f) / 1.50f, 0.0f, 1.0f);
        float pulse = 0.90f + 0.10f * std::sin(t * 24.0f);
        SetRawTex(gStatueRaw, gTexMouthOpen);

        float sx = kMoaiPosX + std::sin(t * 58.0f) * 0.006f;
        SetTrPos(gStatueTr, sx, kMoaiPosY, 0.0f);

        SetGOActive(gEyeLGo, true);
        SetGOActive(gEyeRGo, true);
        SetGOActive(gMouthGo, true);
        SetTrPos(gEyeLTr, sx - 0.264f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrPos(gEyeRTr, sx + 0.244f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrSize(gEyeLTr, 0.175f * pulse, 0.175f * pulse);
        SetTrSize(gEyeRTr, 0.175f * pulse, 0.175f * pulse);
        SetRawCol(gEyeLRaw, 1.0f, 0.92f, 0.45f, 0.98f);
        SetRawCol(gEyeRRaw, 1.0f, 0.92f, 0.45f, 0.98f);

        float mw = (0.12f + 0.23f * p) * pulse;
        float mh = (0.09f + 0.165f * p) * pulse;
        SetTrPos(gMouthTr, sx, kMoaiPosY + 0.180f * kMoaiHeight, 0.0f);
        SetTrSize(gMouthTr, mw, mh);
        SetRawCol(gMouthRaw, 1.0f, 0.84f, 0.28f, 0.45f + 0.55f * p);

        if (!gLuckyBagFiredThisAnim && t >= 2.25f)
        {
            gLuckyBagFiredThisAnim = true;
            TriggerAddLuckyBag();
        }
    }
    else if (t < 3.25f)
    {
        gAnimPhase = 3;
        float fade = 1.0f - std::clamp((t - 2.65f) / 0.60f, 0.0f, 1.0f);
        SetTrPos(gStatueTr, kMoaiPosX, kMoaiPosY, 0.0f);
        SetRawCol(gEyeLRaw, 1.0f, 0.86f, 0.35f, fade);
        SetRawCol(gEyeRRaw, 1.0f, 0.86f, 0.35f, fade);
        SetRawCol(gMouthRaw, 1.0f, 0.84f, 0.28f, fade);
        if (fade < 0.35f)
            SetRawTex(gStatueRaw, gTexIdle);
    }
    else
    {
        SetTrPos(gStatueTr, kMoaiPosX, kMoaiPosY, 0.0f);
        SetRawTex(gStatueRaw, gTexIdle);
        SetGOActive(gEyeLGo, false);
        SetGOActive(gEyeRGo, false);
        SetGOActive(gMouthGo, false);
        gAnimPhase = 0;
        gAnimTimer = 0.0f;
        gLuckyBagFiredThisAnim = false;
    }
}

// ============================================================
// Inventory Feed Hooks (Replace Sell -> Feed on Equippable Gear)
// ============================================================
using VoidFn = void (*)(void *, const MethodInfo *);
static std::atomic<bool>   gHooksInstalled{false};
static std::atomic<VoidFn> gOrigBtnCheck{nullptr};
static std::atomic<VoidFn> gOrigSell{nullptr};
static std::atomic<VoidFn> gOrigReallySell{nullptr};
static std::atomic<VoidFn> gOrigSellAllHold{nullptr};
static std::atomic<VoidFn> gOrigSellAll{nullptr};
static std::atomic<VoidFn> gOrigCloseInv{nullptr};
static std::atomic<VoidFn> gOrigInteractionCheck{nullptr};
static std::atomic<VoidFn> gOrigInteractTalk{nullptr};
static std::atomic<VoidFn> gOrigOptionConfirm{nullptr};
static std::atomic<VoidFn> gOrigNextConv{nullptr};
static std::atomic<VoidFn> gOrigConvSkip{nullptr};

static std::string ToLowerAsciiMoai(std::string s)
{
    for (char &c : s)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

static bool IsItemEquippableInBag(Il2CppObject *itemObj)
{
    if (!itemObj) return false;
    auto *idObj = ReadObjField(itemObj, "MyItemData");
    if (!idObj) return false;
    int32_t myType = 0, eqSlot = 0;
    ReadValField<int32_t>(idObj, "MyType", myType);
    ReadValField<int32_t>(itemObj, "Equiped_Slot", eqSlot);
    // ItemType: 1=Weapon, 3=Outfit, 5=Helmat, 6=Trinket, 8=Shield; Equiped_Slot == 0 (unequipped)
    bool isGear = (myType == 1 || myType == 3 || myType == 5 || myType == 6 || myType == 8);
    return isGear && (eqSlot == 0);
}

static bool IsItemFreshCookedFood(Il2CppObject *itemObj)
{
    if (!itemObj) return false;
    auto *idObj = ReadObjField(itemObj, "MyItemData");
    if (!idObj) return false;

    int32_t myType = 0;
    ReadValField<int32_t>(idObj, "MyType", myType);
    if (myType != 2) // ItemType.Consumable
        return false;

    bool isQuest = false, noConsume = false, isMed = false, isWater = false;
    bool cleanFood = false, legFood = false, isFood = false, isCraftFood = false;
    ReadValField<bool>(idObj, "isQuestItem", isQuest);
    ReadValField<bool>(idObj, "Consumeable_But_NoConsume", noConsume);
    ReadValField<bool>(idObj, "isMedicine", isMed);
    ReadValField<bool>(idObj, "isWater", isWater);
    ReadValField<bool>(idObj, "CleanFood", cleanFood);
    ReadValField<bool>(idObj, "isLegendaryFood", legFood);
    ReadValField<bool>(idObj, "isFood", isFood);
    ReadValField<bool>(idObj, "isCraftableFood", isCraftFood);
    if (isQuest || noConsume || isMed || isWater)
        return false;

    std::string combined = ToLowerAsciiMoai(
        ReadStrField(idObj, "ID") + " " +
        ReadStrField(idObj, "Name") + " " +
        ReadStrField(itemObj, "CurrentName")
    );
    static const char *const kBadTokens[] = {
        "mutat", "pollut", "contam", "rotten", "spoiled",
        "dirty", "humanflesh", "human_flesh", "human flesh",
        "corpse", "poison", "toxic", "beer", "alcohol", "whiskey", "wine"
    };
    for (const char *tok : kBadTokens)
    {
        if (combined.find(tok) != std::string::npos)
            return false;
    }

    bool hasValidFoodEffect = false;
    bool hasBadEffect = false;
    bool hasDrinkOnly = false;
    if (auto *effects = ReadObjField(idObj, "Effects"))
    {
        int cnt = ListGetCount(effects);
        for (int i = 0; i < cnt; ++i)
        {
            auto *eff = ListGetItem(effects, i);
            if (!eff || !MIsObjAlive(eff))
                continue;
            auto *eCls = Il2cpp::GetObjectClass(eff);
            const char *rawNm = eCls ? Il2cpp::GetClassName(eCls) : nullptr;
            std::string clsName = rawNm ? std::string(rawNm) : std::string();

            if (clsName == "Effect_MutatedFruit" || clsName == "Effect_MutatedMeat" ||
                clsName == "Effect_MutatedVege" || clsName == "Effect_PollutedRation" ||
                clsName == "Effect_HumanFlesh" || clsName == "Effect_DirtyWater" ||
                clsName == "Effect_MutateRatHealSelf" || clsName == "Effect_Beer")
            {
                hasBadEffect = true;
                break;
            }
            if (clsName == "Effect_ClearWater")
            {
                hasDrinkOnly = true;
                continue;
            }
            if (clsName == "Effect_FoodCommon")
            {
                bool isContam = false, isBadBuff = false, isDogFood = false;
                float hpDmg = 0.0f, hungerRed = 0.0f, hpHeal = 0.0f;
                ReadValField<bool>(eff, "isConteminated", isContam);
                ReadValField<bool>(eff, "isBadBuff", isBadBuff);
                ReadValField<bool>(eff, "isDogFood", isDogFood);
                ReadValField<float>(eff, "OnConsume_HPDMG_Ratio", hpDmg);
                ReadValField<float>(eff, "Hunger_Reduction", hungerRed);
                ReadValField<float>(eff, "OnConsume_HPHeal_Ratio", hpHeal);
                if (isContam || isBadBuff || hpDmg > 0.001f)
                {
                    hasBadEffect = true;
                    break;
                }
                if (hungerRed > 0.001f || hpHeal > 0.001f || isDogFood || cleanFood || isCraftFood || legFood)
                    hasValidFoodEffect = true;
            }
            else if (clsName == "Effect_CannedFruit" || clsName == "Effect_DogFood" || clsName == "Effect_PotatoChip")
            {
                hasValidFoodEffect = true;
            }
        }
    }

    if (hasBadEffect || hasDrinkOnly)
        return false;
    if (!(isFood || isCraftFood || cleanFood || legFood || hasValidFoodEffect))
        return false;
    return hasValidFoodEffect || cleanFood || isCraftFood || legFood;
}

static bool IsItemEligibleForFeed(Il2CppObject *itemObj, int mode)
{
    if (mode == 1) return IsItemEquippableInBag(itemObj);
    if (mode == 2) return IsItemFreshCookedFood(itemObj);
    return false;
}

static Il2CppObject *gHiddenSellAllGo = nullptr;

static MethodInfo *PickTypeArg1Method(Il2CppClass *cls, const char *name)
{
    if (!cls) return nullptr;
    for (auto *m : cls->getMethods(name, true))
    {
        if (!m || Il2cpp::GetIsMethodGeneric(m)) continue;
        if (Il2cpp::GetMethodParamCount(m) != 1) continue;
        auto *pt0 = Il2cpp::GetMethodParam(m, 0);
        const char *tn0 = pt0 ? Il2cpp::GetTypeName(pt0) : nullptr;
        if (tn0 && std::strstr(tn0, "Type") != nullptr)
            return m;
    }
    return nullptr;
}

static void CollectTransformsDFS(Il2CppObject *tr, std::vector<Il2CppObject *> &outTrs, int depth)
{
    if (!tr || !MIsObjAlive(tr) || depth > 6) return;
    outTrs.push_back(tr);
    auto *cntBox = InvokeMethod(tr, "get_childCount", nullptr, 0);
    int32_t cnt = cntBox ? Il2cpp::GetUnboxedValue<int32_t>(cntBox) : 0;
    for (int32_t i = 0; i < cnt; ++i)
    {
        void *a[1] = {&i};
        if (auto *ch = InvokeMethod(tr, "GetChild", a, 1))
            CollectTransformsDFS(ch, outTrs, depth + 1);
    }
}

static void SetSellButtonLabel(Il2CppObject *inv, const char *label)
{
    if (!inv || !label) return;
    const bool feeding = (std::strcmp(label, "Feed") == 0);
    auto *btnGo = ReadObjField(inv, "Button_Sell");
    if (!btnGo || !MIsObjAlive(btnGo)) return;

    static Il2CppClass *sTxtCls = nullptr;
    if (!sTxtCls) sTxtCls = FindClassSmart("UnityEngine.UI.Text", "UnityEngine.UI.dll");
    if (!sTxtCls) sTxtCls = Il2cpp::FindClass("UnityEngine.UI.Text");
    if (!sTxtCls) return;
    auto *txtSysType = MClassSysType(sTxtCls);
    if (!txtSysType) return;

    static MethodInfo *sGetCompTypeM = nullptr;
    if (!sGetCompTypeM)
        sGetCompTypeM = PickTypeArg1Method(Il2cpp::GetObjectClass(btnGo), "GetComponent");
    if (!sGetCompTypeM) return;

    auto *rootTr = InvokeMethod(btnGo, "get_transform", nullptr, 0);
    if (!rootTr) return;

    std::vector<Il2CppObject *> trs;
    CollectTransformsDFS(rootTr, trs, 0);

    static bool sLoggedTexts = false;
    bool didLog = false;
    for (auto *tr : trs)
    {
        auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0);
        if (!go || !MIsObjAlive(go)) continue;

        void *gArgs[1] = {txtSysType};
        Il2CppException *exc = nullptr;
        auto *t = Il2cpp::RuntimeInvoke(sGetCompTypeM, go, gArgs, &exc);
        if (exc || !t || !MIsObjAlive(t)) continue;

        std::string cur;
        if (auto *curBox = InvokeMethod(t, "get_text", nullptr, 0))
            cur = reinterpret_cast<Il2CppString *>(curBox)->to_string();

        std::string goName;
        if (auto *nb = InvokeMethod(go, "get_name", nullptr, 0))
            goName = reinterpret_cast<Il2CppString *>(nb)->to_string();

        if (!sLoggedTexts)
        {
            didLog = true;
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "MoaiNpc: Button_Sell Text child go='%s' text='%s'",
                                goName.c_str(), cur.c_str());
        }

        bool isAllSub = (cur == "ALL" || cur == "All" ||
                         goName.find("ALL") != std::string::npos ||
                         goName.find("All") != std::string::npos);
        if (isAllSub)
        {
            if (feeding)
            {
                Il2CppObject *hideGo = go;
                if (auto *pTr = InvokeMethod(tr, "get_parent", nullptr, 0))
                {
                    if (auto *pGo = InvokeMethod(pTr, "get_gameObject", nullptr, 0); pGo && pGo != btnGo)
                        hideGo = pGo;
                }
                gHiddenSellAllGo = hideGo;
                SetGOActive(hideGo, false);
            }
            continue;
        }

        if (!gSellLabelCached && !cur.empty() && cur != "Feed")
        {
            gCachedSellLabel = cur;
            gSellLabelCached = true;
        }
        if (cur != label)
        {
            void *a[1] = {Il2cpp::NewString(label)};
            InvokeMethod(t, "set_text", a, 1);
        }
    }
    if (didLog) sLoggedTexts = true;

    if (!feeding && gHiddenSellAllGo && MIsObjAlive(gHiddenSellAllGo))
    {
        SetGOActive(gHiddenSellAllGo, true);
        gHiddenSellAllGo = nullptr;
    }

    if (feeding)
    {
        static Il2CppClass *sBtnCls = nullptr;
        if (!sBtnCls) sBtnCls = FindClassSmart("UnityEngine.UI.Button", "UnityEngine.UI.dll");
        if (!sBtnCls) sBtnCls = Il2cpp::FindClass("UnityEngine.UI.Button");
        if (auto *btnSysType = MClassSysType(sBtnCls))
        {
            void *bArgs[1] = {btnSysType};
            Il2CppException *bex = nullptr;
            if (auto *btnComp = Il2cpp::RuntimeInvoke(sGetCompTypeM, btnGo, bArgs, &bex); !bex && btnComp && MIsObjAlive(btnComp))
            {
                bool en = true;
                void *ea[1] = {&en};
                InvokeMethod(btnComp, "set_interactable", ea, 1);
            }
        }
    }
}

static void RestoreNormalSellButton()
{
    if (auto *inv = GetInventory())
        SetSellButtonLabel(inv, gCachedSellLabel.c_str());
    else if (gHiddenSellAllGo && MIsObjAlive(gHiddenSellAllGo))
    {
        SetGOActive(gHiddenSellAllGo, true);
        gHiddenSellAllGo = nullptr;
    }
}

static bool IsItemInUnitInventory(Il2CppObject *unit, Il2CppObject *item)
{
    if (!unit || !item) return false;
    auto *unitInv = ReadObjField(unit, "Inventory");
    if (!unitInv) return false;
    int32_t cnt = ListGetCount(unitInv);
    for (int32_t i = 0; i < cnt; ++i)
    {
        if (ListGetItem(unitInv, i) == item)
        {
            int32_t stk = 1;
            ReadValField<int32_t>(item, "Stack", stk);
            return stk >= 1;
        }
    }
    return false;
}

static void ClearInventoryRightDetailPanel(Il2CppObject *inv)
{
    if (!inv || !MIsObjAlive(inv)) return;
    auto clearImg = [&](Il2CppObject *img, Il2CppObject *fallbackSpr) {
        if (!img || !MIsObjAlive(img))
            return;
        void *na[1] = {fallbackSpr};
        InvokeMethod(img, "set_sprite", na, 1);
        MCol trans{1.0f, 1.0f, 1.0f, 0.0f};
        void *ca[1] = {&trans};
        InvokeMethod(img, "set_color", ca, 1);
    };
    auto *nullPic = ReadObjField(inv, "NullPic");
    if (nullPic && !MIsObjAlive(nullPic)) nullPic = nullptr;
    if (auto *ddName = ReadObjField(inv, "DD_Item_Name"); ddName && MIsObjAlive(ddName))
    {
        void *ea[1] = {Il2cpp::NewString("")};
        InvokeMethod(ddName, "set_text", ea, 1);
    }
    clearImg(ReadObjField(inv, "ItemImageDisplayer"), nullPic);
    clearImg(ReadObjField(inv, "ItemRatingImage"), nullptr);
    for (const char *invGoField : {"Question_Mark", "QuestionMark", "OutfitImageDisplayer", "DualDisplayer"})
    {
        if (auto *go = ReadObjField(inv, invGoField); go && MIsObjAlive(go))
            SetGOActive(go, false);
    }
    if (auto *iid = ReadObjField(inv, "MyIID"); iid && MIsObjAlive(iid))
    {
        clearImg(ReadObjField(iid, "ItemImageDisplayer_Real"), nullPic);
        clearImg(ReadObjField(iid, "ItemRatingImage"), nullptr);
        clearImg(ReadObjField(iid, "ItemRatingImage_Sub"), nullptr);
        for (const char *iidGoField : {"QuestionMark", "OutfitImageDisplayer", "DualDisplayer", "ExtraLight"})
        {
            if (auto *go = ReadObjField(iid, iidGoField); go && MIsObjAlive(go))
                SetGOActive(go, false);
        }
    }
    MWriteObjField(inv, "Currently_Selected_ID", nullptr);
    MWriteObjField(inv, "Current_Focused_Item", nullptr);
    if (auto *ddDet = ReadObjField(inv, "DD_Item_Detail"); ddDet && MIsObjAlive(ddDet))
    {
        void *ea[1] = {Il2cpp::NewString("")};
        InvokeMethod(ddDet, "set_text", ea, 1);
    }
    if (auto *btnSell = ReadObjField(inv, "Button_Sell"); btnSell && MIsObjAlive(btnSell))
        SetGOActive(btnSell, false);
}

static int RebuildAndReselectInventoryAfterFeed(Il2CppObject *inv, Il2CppObject *unit, Il2CppObject *fedItem,
                                                 int32_t prevIdx, bool hasScroll, float savedScroll)
{
    int32_t modSell = 2; // InventoryMOD.Sell
    void *actArgs[2] = {unit, &modSell};
    InvokeMethod(inv, "Activate", actArgs, 2);
    InvokeMethod(inv, "Conclude", nullptr, 0);
    if (auto *ui = FindSingleton("UIManager"))
    {
        void *wArgs[1] = {unit};
        InvokeMethod(ui, "UpdateInventoryWeightDisplay", wArgs, 1);
    }

    int32_t dispLimit = 0;
    std::vector<Il2CppObject *> validSlots;
    if (auto *slots = ReadObjField(inv, "Item_Displayers_To_Use"))
    {
        int32_t slotTotal = ListGetCount(slots);
        int32_t usedCount = slotTotal;
        if (ReadValField<int32_t>(inv, "UsedDisplayerCount", usedCount) && usedCount >= 0 && usedCount < slotTotal)
            dispLimit = usedCount;
        else
            dispLimit = slotTotal;

        for (int32_t i = 0; i < dispLimit; ++i)
        {
            auto *slot = ListGetItem(slots, i);
            if (!slot || !MIsObjAlive(slot)) continue;
            auto *go = InvokeMethod(slot, "get_gameObject", nullptr, 0);
            if (!go || !MIsObjAlive(go)) continue;
            auto *actBox = InvokeMethod(go, "get_activeSelf", nullptr, 0);
            if (!actBox || !Il2cpp::GetUnboxedValue<bool>(actBox)) continue;
            auto *dispItem = ReadObjField(slot, "Displayed_Item");
            if (!dispItem || dispItem == fedItem) continue;
            validSlots.push_back(slot);
        }
    }

    if (!validSlots.empty())
    {
        int32_t pick = std::clamp<int32_t>(prevIdx, 0, static_cast<int32_t>(validSlots.size()) - 1);
        Il2CppObject *nextSlot = validSlots[pick];
        void *cArgs[1] = {nextSlot};
        InvokeMethod(inv, "OnItemClick", cArgs, 1);
        InvokeMethod(inv, "Button_Check", nullptr, 0);
    }
    else
    {
        ClearInventoryRightDetailPanel(inv);
        InvokeMethod(inv, "Button_Check", nullptr, 0);
    }

    if (hasScroll)
    {
        if (auto *sr = ReadObjField(inv, "ItemListSR"); sr && MIsObjAlive(sr))
        {
            void *sArgs[1] = {&savedScroll};
            InvokeMethod(sr, "set_verticalNormalizedPosition", sArgs, 1);
        }
    }
    return static_cast<int32_t>(validSlots.size());
}

static void (*gExtraBtnCheckCb)(Il2CppObject *) = nullptr;
static bool (*gExtraInteractTalkCb)() = nullptr;
static bool (*gExtraInteractTalkCb2)() = nullptr;
static bool (*gExtraInteractTalkCb3)() = nullptr;
static bool (*gExtraInteractTalkCb4)() = nullptr;
static bool (*gExtraOptionConfirmCb)(Il2CppObject *) = nullptr;
static bool (*gExtraOptionConfirmCb2)(Il2CppObject *) = nullptr;
static bool (*gExtraOptionConfirmCb3)(Il2CppObject *) = nullptr;
static bool (*gExtraNextConvCb)() = nullptr;
static bool (*gExtraNextConvCb2)() = nullptr;
static bool (*gExtraNextConvCb3)() = nullptr;
static std::atomic<bool> gPlayerNearExtraBuilding{false};
static std::atomic<bool> gPlayerNearExtraBuilding2{false};
static std::atomic<bool> gPlayerNearExtraBuilding3{false};
static std::atomic<bool> gPlayerNearExtraBuilding4{false};

static void Hook_InventoryButtonCheck(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigBtnCheck.load(std::memory_order_acquire))
        orig(self, method);
    if (!self) return;
    auto *inv = reinterpret_cast<Il2CppObject *>(self);

    const int mode = gFeedMode.load(std::memory_order_acquire);
    if (mode == 0)
    {
        RestoreNormalSellButton();
        if (gExtraBtnCheckCb)
            gExtraBtnCheckCb(inv);
        return;
    }

    auto *sel = ReadObjField(inv, "Currently_Selected_ID");
    auto *item = sel ? ReadObjField(sel, "Displayed_Item") : nullptr;
    auto *unit = ReadObjField(inv, "Current_Inventory_Unit");
    if (!unit) unit = GetPlayerUnit();
    bool eligible = IsItemEligibleForFeed(item, mode) && IsItemInUnitInventory(unit, item);

    if (auto *btnSell = ReadObjField(inv, "Button_Sell"))
        SetGOActive(btnSell, eligible);
    if (eligible)
        SetSellButtonLabel(inv, "Feed");
}

static void Hook_InventorySell(void *self, const MethodInfo *method)
{
    const int mode = gFeedMode.load(std::memory_order_acquire);
    if (mode == 0)
    {
        if (auto orig = gOrigSell.load(std::memory_order_acquire))
            orig(self, method);
        return;
    }
    if (!self) return;
    auto *inv = reinterpret_cast<Il2CppObject *>(self);
    auto *sel = ReadObjField(inv, "Currently_Selected_ID");
    auto *item = sel ? ReadObjField(sel, "Displayed_Item") : nullptr;
    auto *unit = ReadObjField(inv, "Current_Inventory_Unit");
    if (!unit) unit = GetPlayerUnit();
    if (!unit) return;

    float savedScroll = 1.0f;
    bool hasScroll = false;
    if (auto *sr = ReadObjField(inv, "ItemListSR"); sr && MIsObjAlive(sr))
    {
        if (auto *sb = InvokeMethod(sr, "get_verticalNormalizedPosition", nullptr, 0))
        {
            savedScroll = Il2cpp::GetUnboxedValue<float>(sb);
            hasScroll = true;
        }
    }
    int32_t prevIdx = 0;
    ReadValField<int32_t>(inv, "Current_Index", prevIdx);

    if (!IsItemEligibleForFeed(item, mode) || !IsItemInUnitInventory(unit, item))
    {
        __android_log_print(ANDROID_LOG_WARN, "NetworkManager",
                            "MoaiNpc: Blocked stale/ineligible feed attempt item=%p mode=%d", item, mode);
        RebuildAndReselectInventoryAfterFeed(inv, unit, item, prevIdx, hasScroll, savedScroll);
        return;
    }

    auto *unitInv = ReadObjField(unit, "Inventory");
    int32_t invBefore = unitInv ? ListGetCount(unitInv) : -1;

    std::string fedId;
    if (auto *idObj = ReadObjField(item, "MyItemData"))
        fedId = ReadStrField(idObj, "ID");

    int32_t stack = 1;
    ReadValField<int32_t>(item, "Stack", stack);
    const int ptsGain = (mode == 2) ? 3 : 1;

    if (mode == 2 && stack > 1)
    {
        int32_t newStack = stack - 1;
        WriteValField<int32_t>(item, "Stack", newStack);

        int newPts = 0;
        {
            std::lock_guard<std::mutex> lk(gStateMtx);
            LoadPersistLocked();
            gPoints += ptsGain;
            newPts = gPoints;
            SavePersistLocked();
        }

        InvokeMethod(inv, "Update_Displayers", nullptr, 0);
        InvokeMethod(inv, "Conclude", nullptr, 0);
        void *rsArgs[1] = {item};
        InvokeMethod(inv, "Reselect_ThisItem", rsArgs, 1);
        InvokeMethod(inv, "Button_Check", nullptr, 0);
        if (auto *ui = FindSingleton("UIManager"))
        {
            void *wArgs[1] = {unit};
            InvokeMethod(ui, "UpdateInventoryWeightDisplay", wArgs, 1);
        }
        if (hasScroll)
        {
            if (auto *sr = ReadObjField(inv, "ItemListSR"); sr && MIsObjAlive(sr))
            {
                void *sArgs[1] = {&savedScroll};
                InvokeMethod(sr, "set_verticalNormalizedPosition", sArgs, 1);
            }
        }
        ShowNativeMoaiNotice("Moai Point +3", 2.0f);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "MoaiNpc: Fed food '%s' stack %d->%d (+%d pts), points=%d",
                            fedId.c_str(), stack, newStack, ptsGain, newPts);
        return;
    }

    if (mode == 1)
        InvokeMethod(inv, "Unequip", nullptr, 0);

    // Invoke exact Unit.RemoveItem(Item) overload (never ItemData)
    void *rArgs[1] = {item};
    MethodInfo *removeM = nullptr;
    if (auto *uCls = Il2cpp::GetObjectClass(unit))
    {
        for (auto *m : uCls->getMethods("RemoveItem", true))
        {
            if (!m || Il2cpp::GetMethodParamCount(m) != 1) continue;
            auto *pt = Il2cpp::GetMethodParam(m, 0);
            const char *tn = pt ? Il2cpp::GetTypeName(pt) : nullptr;
            if (tn && std::strstr(tn, "ItemData") == nullptr && std::strstr(tn, "Item") != nullptr)
            {
                removeM = m;
                break;
            }
        }
    }
    if (removeM)
    {
        Il2CppException *rex = nullptr;
        Il2cpp::RuntimeInvoke(removeM, unit, rArgs, &rex);
    }
    else
    {
        InvokeMethod(unit, "RemoveItem", rArgs, 1);
    }

    if (auto *ud = ReadObjField(unit, "MyUnitData"))
    {
        if (auto *itemz = ReadObjField(ud, "Itemz"))
            InvokeMethod(itemz, "Remove", rArgs, 1);
    }
    int32_t invAfter = unitInv ? ListGetCount(unitInv) : -1;

    int newPts = 0;
    {
        std::lock_guard<std::mutex> lk(gStateMtx);
        LoadPersistLocked();
        gPoints += ptsGain;
        newPts = gPoints;
        SavePersistLocked();
    }

    int dispAfter = RebuildAndReselectInventoryAfterFeed(inv, unit, item, prevIdx, hasScroll, savedScroll);
    ShowNativeMoaiNotice(mode == 2 ? "Moai Point +3" : "Moai Point +1", 2.0f);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MoaiNpc: Fed item mode=%d '%s' (+%d pts) -> removed (invCount %d->%d, dispAfter=%d), points=%d",
                        mode, fedId.c_str(), ptsGain, invBefore, invAfter, dispAfter, newPts);
}

static void Hook_InventoryReallySell(void *self, const MethodInfo *method)
{
    if (gFeedMode.load(std::memory_order_acquire) != 0)
        return;
    if (auto orig = gOrigReallySell.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_InventorySellAllHold(void *self, const MethodInfo *method)
{
    if (gFeedMode.load(std::memory_order_acquire) != 0)
        return;
    if (auto orig = gOrigSellAllHold.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_InventorySellAll(void *self, const MethodInfo *method)
{
    if (gFeedMode.load(std::memory_order_acquire) != 0)
        return;
    if (auto orig = gOrigSellAll.load(std::memory_order_acquire))
        orig(self, method);
}

static void HideNativeDialogPanels(Il2CppObject *ui, bool unhideHud)
{
    if (!ui || !MIsObjAlive(ui))
        return;
    if (auto *od = ReadObjField(ui, "MyOptionDisplayer"); od && MIsObjAlive(od))
    {
        if (auto *odGo = InvokeMethod(od, "get_gameObject", nullptr, 0))
            SetGOActive(odGo, false);
    }
    if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); cd && MIsObjAlive(cd))
    {
        InvokeMethod(cd, "ShutDownReadf", nullptr, 0);
        if (auto *cdGo = InvokeMethod(cd, "get_gameObject", nullptr, 0))
            SetGOActive(cdGo, false);
    }
    if (unhideHud)
        InvokeMethod(ui, "UnHideUI", nullptr, 0);
}

static void Hook_UICloseInventory(void *self, const MethodInfo *method)
{
    bool wasFeed = (gFeedMode.exchange(0, std::memory_order_acq_rel) != 0) ||
                   gMoaiFeedSessionActive.exchange(false, std::memory_order_acq_rel);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Hook_UICloseInventory wasFeed=%d", wasFeed ? 1 : 0);
    if (wasFeed)
        RestoreNormalSellButton();
    if (auto orig = gOrigCloseInv.load(std::memory_order_acquire))
        orig(self, method);
    if (wasFeed)
    {
        HideNativeDialogPanels(reinterpret_cast<Il2CppObject *>(self), true);
        gMoaiDialogState = 0;
        gHideOdAfterFeedFrames = 8;
        gNeedUnHideAfterFeed = false;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Closed Feed Inventory cleanly");
    }
}

static void OpenInventoryForFeedOnMain(int feedMode)
{
    auto *ui = FindSingleton("UIManager");
    auto *pu = GetPlayerUnit();
    if (!ui || !pu) return;

    gFeedMode.store(feedMode, std::memory_order_release);
    gMoaiFeedSessionActive.store(true, std::memory_order_release);
    gHideOdAfterFeedFrames = 0;
    gNeedUnHideAfterFeed = false;
    gFeedGraceTimer = 0.8f;

    int32_t modSell = 2; // InventoryMOD.Sell
    void *args[2] = {pu, &modSell};
    InvokeMethod(ui, "Open_Inventory", args, 2);

    if (auto *inv = GetInventory())
    {
        if (feedMode == 2)
            InvokeMethod(inv, "OnSortButtonClick_Food", nullptr, 0);
        MWriteObjField(inv, "Currently_Selected_ID", nullptr);
        InvokeMethod(inv, "Update_Displayers", nullptr, 0);
        InvokeMethod(inv, "Button_Check", nullptr, 0);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Opened player inventory in Feed mode=%d", feedMode);
}

// ============================================================
// Native UI Helpers & Hooks (Button_Talk, OptionDisplayer, ConvDisplayer)
// ============================================================
static void OpenInventoryForFeedOnMain(int feedMode);

static inline Il2CppObject *GetGameObjectOf(Il2CppObject *compOrGo)
{
    if (!compOrGo || !MIsObjAlive(compOrGo))
        return nullptr;
    if (auto *go = InvokeMethod(compOrGo, "get_gameObject", nullptr, 0))
        return go;
    return compOrGo;
}

static inline void SetUnityText(Il2CppObject *txt, const std::string &s)
{
    if (!txt || !MIsObjAlive(txt))
        return;
    void *a[1] = {Il2cpp::NewString(s.c_str())};
    InvokeMethod(txt, "set_text", a, 1);
}

static inline void SetUnityTextColor(Il2CppObject *txt, float r, float g, float b, float a)
{
    if (!txt || !MIsObjAlive(txt))
        return;
    MCol c{r, g, b, a};
    void *args[1] = {&c};
    InvokeMethod(txt, "set_color", args, 1);
}

static inline void SetButtonInteractable(Il2CppObject *btn, bool v)
{
    if (!btn || !MIsObjAlive(btn))
        return;
    void *a[1] = {&v};
    InvokeMethod(btn, "set_interactable", a, 1);
}

static inline void SetScrollTop(Il2CppObject *sr)
{
    if (!sr || !MIsObjAlive(sr))
        return;
    float top = 1.0f;
    void *a[1] = {&top};
    InvokeMethod(sr, "set_verticalNormalizedPosition", a, 1);
}

static inline bool IsGoActiveSelf(Il2CppObject *go)
{
    if (!go || !MIsObjAlive(go))
        return false;
    auto *res = InvokeMethod(go, "get_activeSelf", nullptr, 0);
    return res ? Il2cpp::GetUnboxedValue<bool>(res) : false;
}

static void EnsureGoActiveHierarchy(Il2CppObject *go, bool recordParents)
{
    if (!go || !MIsObjAlive(go))
        return;
    std::vector<Il2CppObject *> chain;
    auto *tr = InvokeMethod(go, "get_transform", nullptr, 0);
    int depth = 0;
    while (tr && MIsObjAlive(tr) && depth < 16)
    {
        if (auto *curGo = InvokeMethod(tr, "get_gameObject", nullptr, 0))
            chain.push_back(curGo);
        tr = InvokeMethod(tr, "get_parent", nullptr, 0);
        ++depth;
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        auto *curGo = *it;
        if (!curGo || !MIsObjAlive(curGo))
            continue;
        if (!IsGoActiveSelf(curGo))
        {
            SetGOActive(curGo, true);
            if (recordParents && std::find(gActivatedParents.begin(), gActivatedParents.end(), curGo) == gActivatedParents.end())
                gActivatedParents.push_back(curGo);
        }
    }
}

static inline bool HasNativeConvTarget(Il2CppObject *pu)
{
    if (!pu || !MIsObjAlive(pu))
        return false;
    bool ic = false;
    ReadValField<bool>(pu, "Interactable_Conv", ic);
    return ic;
}

static bool IsAnyBlockingMenuOpen(Il2CppObject *ui)
{
    if (gExternalHideHud.load(std::memory_order_acquire))
        return true;
    if (!ui || !MIsObjAlive(ui))
        return true;
    if (auto *menuGo = ReadObjField(ui, "Menu"); menuGo && MIsObjAlive(menuGo) && IsGoActiveSelf(menuGo))
        return true;
    auto *mob = ReadObjField(ui, "MobileController");
    if (!mob || !MIsObjAlive(mob) || !IsGoActiveSelf(mob))
        return true;
    return false;
}

static void EnsureActiveBelowMobileController(Il2CppObject *go, Il2CppObject *mob)
{
    if (!go || !MIsObjAlive(go) || !mob || !MIsObjAlive(mob))
        return;
    std::vector<Il2CppObject *> chain;
    auto *tr = InvokeMethod(go, "get_transform", nullptr, 0);
    for (int d = 0; tr && MIsObjAlive(tr) && d < 6; ++d)
    {
        auto *cur = InvokeMethod(tr, "get_gameObject", nullptr, 0);
        if (!cur || cur == mob)
            break;
        chain.push_back(cur);
        tr = InvokeMethod(tr, "get_parent", nullptr, 0);
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        if (*it && MIsObjAlive(*it) && !IsGoActiveSelf(*it))
            SetGOActive(*it, true);
    }
}

static void SyncNativeInteractButton(bool show)
{
    auto *ui = FindSingleton("UIManager");
    if (!ui || !MIsObjAlive(ui))
    {
        gMoaiShowingNativeInteract = false;
        return;
    }
    auto *btnTalk = ReadObjField(ui, "Button_Talk");
    auto *parentGo = ReadObjField(ui, "Interact_Button_Parent");
    auto *mob = ReadObjField(ui, "MobileController");

    static Il2CppClass *sTxtCls = nullptr;
    if (!sTxtCls) sTxtCls = FindClassSmart("UnityEngine.UI.Text", "UnityEngine.UI.dll");
    if (!sTxtCls) sTxtCls = Il2cpp::FindClass("UnityEngine.UI.Text");
    auto *txtType = MClassSysType(sTxtCls);

    if (show && !IsAnyBlockingMenuOpen(ui))
    {
        if (parentGo && MIsObjAlive(parentGo) && !IsGoActiveSelf(parentGo))
            SetGOActive(parentGo, true);
        if (btnTalk && MIsObjAlive(btnTalk))
        {
            EnsureActiveBelowMobileController(btnTalk, mob);
            if (!IsGoActiveSelf(btnTalk))
                SetGOActive(btnTalk, true);
        }
        static bool sLoggedTalkDbg = false;
        if (!sLoggedTalkDbg)
        {
            sLoggedTalkDbg = true;
            auto *resAct = btnTalk ? InvokeMethod(btnTalk, "get_activeInHierarchy", nullptr, 0) : nullptr;
            bool inHier = resAct ? Il2cpp::GetUnboxedValue<bool>(resAct) : false;
            std::string chain;
            if (btnTalk && MIsObjAlive(btnTalk))
            {
                auto *tr = InvokeMethod(btnTalk, "get_transform", nullptr, 0);
                for (int d = 0; tr && MIsObjAlive(tr) && d < 8; ++d)
                {
                    auto *g = InvokeMethod(tr, "get_gameObject", nullptr, 0);
                    std::string gn;
                    if (g)
                    {
                        if (auto *nb = InvokeMethod(g, "get_name", nullptr, 0))
                            gn = reinterpret_cast<Il2CppString *>(nb)->to_string();
                    }
                    bool actS = g ? IsGoActiveSelf(g) : false;
                    chain += gn + "(" + (actS ? "1" : "0") + ") <- ";
                    tr = InvokeMethod(tr, "get_parent", nullptr, 0);
                }
            }
            auto *globGo = ReadObjField(ui, "Interaction_Global_GameObject");
            std::string btnTxt;
            if (btnTalk && MIsObjAlive(btnTalk) && txtType)
            {
                if (auto *getC = PickTypeArg1Method(Il2cpp::GetObjectClass(btnTalk), "GetComponentInChildren"))
                {
                    void *a[1] = {txtType};
                    Il2CppException *e = nullptr;
                    auto *tObj = Il2cpp::RuntimeInvoke(getC, btnTalk, a, &e);
                    if (!e && tObj)
                    {
                        if (auto *tb = InvokeMethod(tObj, "get_text", nullptr, 0))
                            btnTxt = reinterpret_cast<Il2CppString *>(tb)->to_string();
                    }
                }
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "MoaiNpc: SyncNativeInteract(1) btnTalk=%p activeHier=%d parentGo=%p globGo=%p globAct=%d txt='%s' chain=[%s]",
                                btnTalk, inHier ? 1 : 0, parentGo, globGo,
                                (globGo && IsGoActiveSelf(globGo)) ? 1 : 0,
                                btnTxt.c_str(), chain.c_str());
        }
        gMoaiShowingNativeInteract = true;
    }
    else if (gMoaiShowingNativeInteract)
    {
        auto *pu = GetPlayerUnit();
        bool hasNativeTarget = HasNativeConvTarget(pu);
        if (!hasNativeTarget && !gPlayerNearExtraBuilding.load(std::memory_order_acquire) &&
            !gPlayerNearExtraBuilding2.load(std::memory_order_acquire) &&
            !gPlayerNearExtraBuilding3.load(std::memory_order_acquire) &&
            !gPlayerNearExtraBuilding4.load(std::memory_order_acquire) &&
            btnTalk && MIsObjAlive(btnTalk) && IsGoActiveSelf(btnTalk))
            SetGOActive(btnTalk, false);
        gMoaiShowingNativeInteract = false;
    }
}

static void CloseMoaiNativeUI(bool restoreHud)
{
    int prevState = gMoaiDialogState;
    gMoaiDialogState = 0;
    if (prevState == 0)
        return;

    auto *ui = FindSingleton("UIManager");
    if (ui && MIsObjAlive(ui))
    {
        if (auto *od = ReadObjField(ui, "MyOptionDisplayer"); od && MIsObjAlive(od))
        {
            if (auto *odGo = GetGameObjectOf(od))
                SetGOActive(odGo, false);
        }
        if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); cd && MIsObjAlive(cd))
        {
            InvokeMethod(cd, "ShutDownReadf", nullptr, 0);
            if (auto *cdGo = GetGameObjectOf(cd))
                SetGOActive(cdGo, false);
        }
    }

    for (auto it = gActivatedParents.rbegin(); it != gActivatedParents.rend(); ++it)
        SetGOActive(*it, false);
    gActivatedParents.clear();

    if (restoreHud && ui && MIsObjAlive(ui))
        InvokeMethod(ui, "UnHideUI", nullptr, 0);
}

// ============================================================
// Dynamic Localization synced with Game Translator.Current_Language
// LanguageOptions: 0=KO, 1=EN, 2=RU, 3=ES, 4=ZH, 5=PT, 6=TR, 7=JA,
// 8=ZH_TW, 9=FR, 10=DE, 12=ID, 18=VI, 22=TH
// ============================================================
struct MoaiLoc
{
    const char *speaker;
    const char *main1Fmt;            // {0} = pts
    const char *main2Fmt;            // {0} = rem, {1} = max
    const char *main3;
    const char *sub1;
    const char *sub2;
    const char *sub3;
    const char *confirm1;
    const char *confirm2;
    const char *speechDailyLimit;
    const char *speechNeedPtsFmt;      // {0} = pts
    const char *speechNeedPtsShortFmt; // {0} = pts
};

static std::string FmtMoai1(const char *tmpl, int a)
{
    std::string s = tmpl;
    size_t p = s.find("{0}");
    if (p != std::string::npos) s.replace(p, 3, std::to_string(a));
    return s;
}

static std::string FmtMoai2(const char *tmpl, int a, int b)
{
    std::string s = tmpl;
    size_t p0 = s.find("{0}");
    if (p0 != std::string::npos) s.replace(p0, 3, std::to_string(a));
    size_t p1 = s.find("{1}");
    if (p1 != std::string::npos) s.replace(p1, 3, std::to_string(b));
    return s;
}

static std::atomic<int> gCachedGameLangCode{1};

static void RefreshGameLanguageCodeOnMain()
{
    if (auto *cls = FindClassSmart("Translator", "Assembly-CSharp.dll"))
    {
        if (auto *tr = ReadStaticObjField(cls, "instance"); tr && MIsObjAlive(tr))
        {
            int32_t lang = 1;
            if (ReadValField<int32_t>(tr, "Current_Language", lang))
                gCachedGameLangCode.store(lang, std::memory_order_release);
        }
    }
}

static int GetGameLanguageCode()
{
    return gCachedGameLangCode.load(std::memory_order_acquire);
}

static const MoaiLoc &GetMoaiLoc()
{
    static const MoaiLoc kEn{
        "Moai Statue",
        "1. Worship\n(Points: {0} / 50)",
        "2. Claim Blessing\n(50 pts | {0}/{1} left)",
        "3. Exit",
        "1. Offer Gear\n(+1 pt / item)",
        "2. Offer Food\n(Fresh/Cooked | +3 pts)",
        "3. Back",
        "1. Confirm (-50 pts)\nReceive Moai's Blessing",
        "2. Cancel",
        "You have already received today's blessings. Please come back tomorrow!",
        "You need 50 points to receive a blessing! (Current: {0} / 50)",
        "Not enough points! ({0} / 50)"
    };
    static const MoaiLoc kVi{
        "Tượng Moai",
        "1. Cúng bái\n(Điểm hiện có: {0} / 50)",
        "2. Nhận hồi đáp\n(50 điểm | Còn {0}/{1} lượt)",
        "3. Thoát",
        "1. Dâng vật\n(+1 điểm / trang bị)",
        "2. Dâng đồ ăn\n(Tươi/Đã nấu | +3 điểm)",
        "3. Thoát",
        "1. Xác nhận (-50 điểm)\nNhận hồi đáp từ Tượng Moai",
        "2. Hủy",
        "Bạn đã nhận hồi đáp của ngày hôm nay , vui lòng chờ tới ngày mai !",
        "Chưa đủ 50 điểm tích lũy để nhận hồi đáp! (Hiện có: {0} / 50 điểm)",
        "Chưa đủ 50 điểm tích lũy! ({0} / 50)"
    };
    static const MoaiLoc kJa{
        "モアイ像",
        "1. 参拝する\n(現在: {0} / 50 点)",
        "2. 祝福を受ける\n(50点 | 本日あと {0}/{1})",
        "3. 閉じる",
        "1. 装備を捧げる\n(+1 点 / 装備)",
        "2. 料理を捧げる\n(新鮮・調理済 | +3 点)",
        "3. 戻る",
        "1. 確定 (-50 点)\nモアイの祝福を受け取る",
        "2. キャンセル",
        "本日の祝福はすでに受け取りました。明日またお越しください！",
        "祝福を受けるには 50 点必要です！（現在: {0} / 50 点）",
        "ポイント不足！({0} / 50)"
    };
    static const MoaiLoc kKo{
        "모아이 석상",
        "1. 참배하기\n(보유: {0} / 50 점)",
        "2. 응답 받기\n(50점 | 오늘 {0}/{1} 회)",
        "3. 나가기",
        "1. 장비 바치기\n(+1 점 / 장비)",
        "2. 음식 바치기\n(신선/조리 | +3 점)",
        "3. 뒤로",
        "1. 확인 (-50 점)\n모아이의 응답 받기",
        "2. 취소",
        "오늘의 응답을 이미 받았습니다. 내일 다시 찾아주세요!",
        "응답을 받으려면 50점이 필요합니다! (현재: {0} / 50 점)",
        "포인트가 부족합니다! ({0} / 50)"
    };
    static const MoaiLoc kZh{
        "摩艾石像",
        "1. 祭拜\n(当前点数: {0} / 50)",
        "2. 领取回应\n(50点 | 今日余 {0}/{1})",
        "3. 退出",
        "1. 献上装备\n(+1 点 / 件)",
        "2. 献上食物\n(新鲜/熟食 | +3 点)",
        "3. 返回",
        "1. 确认 (-50 点)\n领取摩艾石像的回应",
        "2. 取消",
        "今日的回应已领取，请明天再来！",
        "积分不足 50 点，无法领取回应！（当前: {0} / 50）",
        "积分不足！({0} / 50)"
    };
    static const MoaiLoc kZhTw{
        "摩艾石像",
        "1. 祭拜\n(目前點數: {0} / 50)",
        "2. 領取回應\n(50點 | 今日餘 {0}/{1})",
        "3. 離開",
        "1. 獻上裝備\n(+1 點 / 件)",
        "2. 獻上食物\n(新鮮/熟食 | +3 點)",
        "3. 返回",
        "1. 確認 (-50 點)\n領取摩艾石像的回應",
        "2. 取消",
        "今日的回應已領取，請明天再來！",
        "點數不足 50 點，無法領取回應！（目前: {0} / 50）",
        "點數不足！({0} / 50)"
    };
    static const MoaiLoc kRu{
        "Статуя Моаи",
        "1. Подношение\n(Очки: {0} / 50)",
        "2. Дар Моаи\n(50 очк. | Ост. {0}/{1})",
        "3. Выход",
        "1. Отдать снаряжение\n(+1 очко / предм.)",
        "2. Отдать еду\n(Свежая/Готовая | +3)",
        "3. Назад",
        "1. Подтвердить (-50 очк.)\nПринять дар Моаи",
        "2. Отмена",
        "Вы уже получили благословение сегодня. Возвращайтесь завтра!",
        "Нужно 50 очков для благословения! (Сейчас: {0} / 50)",
        "Недостаточно очков! ({0} / 50)"
    };
    static const MoaiLoc kEs{
        "Estatua Moái",
        "1. Ofrenda\n(Puntos: {0} / 50)",
        "2. Bendición\n(50 pts | Quedan {0}/{1})",
        "3. Salir",
        "1. Ofrecer equipo\n(+1 pt / objeto)",
        "2. Ofrecer comida\n(Fresca/Cocida | +3 pts)",
        "3. Volver",
        "1. Confirmar (-50 pts)\nRecibir bendición Moái",
        "2. Cancelar",
        "Ya recibiste las bendiciones de hoy. ¡Vuelve mañana!",
        "Necesitas 50 puntos para recibir una bendición. (Tienes: {0} / 50)",
        "¡Puntos insuficientes! ({0} / 50)"
    };
    static const MoaiLoc kPt{
        "Estátua Moai",
        "1. Oferenda\n(Pontos: {0} / 50)",
        "2. Bênção\n(50 pts | Restam {0}/{1})",
        "3. Sair",
        "1. Oferecer equip.\n(+1 pt / item)",
        "2. Oferecer comida\n(Fresca/Cozida | +3 pts)",
        "3. Voltar",
        "1. Confirmar (-50 pts)\nReceber bênção Moai",
        "2. Cancelar",
        "Você já recebeu as bênçãos de hoje. Volte amanhã!",
        "Você precisa de 50 pontos! (Atual: {0} / 50)",
        "Pontos insuficientes! ({0} / 50)"
    };
    static const MoaiLoc kFr{
        "Statue Moaï",
        "1. Offrande\n(Points : {0} / 50)",
        "2. Bénédiction\n(50 pts | Reste {0}/{1})",
        "3. Quitter",
        "1. Offrir objet\n(+1 pt / équip.)",
        "2. Offrir nourriture\n(Fraîche/Cuite | +3 pts)",
        "3. Retour",
        "1. Confirmer (-50 pts)\nRecevoir la bénédiction",
        "2. Annuler",
        "Vous avez déjà reçu les bénédictions d'aujourd'hui. Revenez demain !",
        "Il faut 50 points pour recevoir une bénédiction ! (Actuel : {0} / 50)",
        "Points insuffisants ! ({0} / 50)"
    };
    static const MoaiLoc kDe{
        "Moai-Statue",
        "1. Opfergabe\n(Punkte: {0} / 50)",
        "2. Segen holen\n(50 Pkt | Noch {0}/{1})",
        "3. Verlassen",
        "1. Ausrüstung opfern\n(+1 Pkt / Teil)",
        "2. Essen opfern\n(Frisch/Gekocht | +3 Pkt)",
        "3. Zurück",
        "1. Bestätigen (-50 Pkt)\nMoai-Segen erhalten",
        "2. Abbrechen",
        "Du hast den heutigen Segen bereits erhalten. Bitte komm morgen wieder!",
        "Du brauchst 50 Punkte für einen Segen! (Aktuell: {0} / 50)",
        "Nicht genug Punkte! ({0} / 50)"
    };
    static const MoaiLoc kId{
        "Patung Moai",
        "1. Persembahan\n(Poin: {0} / 50)",
        "2. Klaim Berkah\n(50 poin | Sisa {0}/{1})",
        "3. Keluar",
        "1. Beri Equip\n(+1 poin / item)",
        "2. Beri Makanan\n(Segar/Masak | +3 poin)",
        "3. Kembali",
        "1. Konfirmasi (-50 poin)\nTerima Berkah Moai",
        "2. Batal",
        "Kamu sudah menerima berkah hari ini. Silakan kembali besok!",
        "Butuh 50 poin untuk menerima berkah! (Saat ini: {0} / 50)",
        "Poin belum cukup! ({0} / 50)"
    };
    static const MoaiLoc kTh{
        "รูปปั้นโมอาย",
        "1. บูชา\n(แต้ม: {0} / 50)",
        "2. รับพร\n(50 แต้ม | เหลือ {0}/{1})",
        "3. ออก",
        "1. ถวายอุปกรณ์\n(+1 แต้ม / ชิ้น)",
        "2. ถวายอาหาร\n(สด/ปรุงสุก | +3 แต้ม)",
        "3. กลับ",
        "1. ยืนยัน (-50 แต้ม)\nรับพรจากรูปปั้นโมอาย",
        "2. ยกเลิก",
        "คุณรับพรของวันนี้ครบแล้ว กรุณารอวันพรุ่งนี้!",
        "ต้องมีครบ 50 แต้มจึงจะรับพรได้! (ปัจจุบัน: {0} / 50)",
        "แต้มไม่พอ! ({0} / 50)"
    };

    switch (GetGameLanguageCode())
    {
    case 0:  return kKo;
    case 2:  return kRu;
    case 3:  return kEs;
    case 4:  return kZh;
    case 5:  return kPt;
    case 7:  return kJa;
    case 8:  return kZhTw;
    case 9:  return kFr;
    case 10: return kDe;
    case 12: return kId;
    case 18: return kVi;
    case 22: return kTh;
    default: return kEn;
    }
}

static void OpenMoaiNativeOptionUI(int mode)
{
    auto *ui = FindSingleton("UIManager");
    auto *od = ui ? ReadObjField(ui, "MyOptionDisplayer") : nullptr;
    if (!ui || !od || !MIsObjAlive(od))
    {
        __android_log_print(ANDROID_LOG_ERROR, "NetworkManager", "MoaiNpc: MyOptionDisplayer unavailable (ui=%p od=%p)", ui, od);
        return;
    }

    int ptsSnap = 0;
    int claimsTodaySnap = 0;
    {
        std::lock_guard<std::mutex> lk(gStateMtx);
        LoadPersistLocked();
        ptsSnap = gPoints;
        claimsTodaySnap = GetClaimsTodayLocked();
    }
    int remToday = std::max(0, kMaxClaimsPerDay - claimsTodaySnap);

    if (gMoaiDialogState == 0)
    {
        SyncNativeInteractButton(false);
        InvokeMethod(ui, "HideAllUI", nullptr, 0);
    }

    if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); cd && MIsObjAlive(cd))
    {
        InvokeMethod(cd, "ShutDownReadf", nullptr, 0);
        if (auto *cdGo = GetGameObjectOf(cd))
            SetGOActive(cdGo, false);
    }

    auto *odGo = GetGameObjectOf(od);
    EnsureGoActiveHierarchy(odGo, true);

    std::string playerName;
    if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
    {
        if (auto *ud = ReadObjField(pu, "MyUnitData"))
        {
            if (auto *nmObj = ReadObjField(ud, "Name"))
                playerName = reinterpret_cast<Il2CppString *>(nmObj)->to_string();
        }
    }
    if (auto *pnd = ReadObjField(od, "PlayerNameDisplay"); pnd && MIsObjAlive(pnd))
        SetUnityText(pnd, playerName);

    const auto &loc = GetMoaiLoc();
    std::vector<std::string> choices;
    if (mode == 1)
    {
        choices.push_back(FmtMoai1(loc.main1Fmt, ptsSnap));
        choices.push_back(FmtMoai2(loc.main2Fmt, remToday, kMaxClaimsPerDay));
        choices.push_back(loc.main3);
    }
    else if (mode == 4)
    {
        choices.push_back(loc.sub1);
        choices.push_back(loc.sub2);
        choices.push_back(loc.sub3);
    }
    else
    {
        choices.push_back(loc.confirm1);
        choices.push_back(loc.confirm2);
    }

    if (auto *srList = ReadObjField(od, "SRz"))
    {
        int srCount = ListGetCount(srList);
        for (int i = 0; i < srCount; ++i)
            SetScrollTop(ListGetItem(srList, i));
    }

    auto *cbList = ReadObjField(od, "CBz");
    int cbCount = cbList ? ListGetCount(cbList) : 0;
    const int nChoices = static_cast<int>(choices.size());
    for (int i = 0; i < cbCount; ++i)
    {
        auto *cb = ListGetItem(cbList, i);
        if (!cb || !MIsObjAlive(cb))
            continue;
        auto *cbGo = GetGameObjectOf(cb);
        auto *myText = ReadObjField(cb, "MyText");
        auto *myBtn = ReadObjField(cb, "MyButton");
        auto *mySr = ReadObjField(cb, "MySR");

        SetUnityTextColor(myText, 1.0f, 1.0f, 1.0f, 1.0f);
        MWriteObjField(cb, "MyOD", od);
        WriteValField<int32_t>(cb, "MyIndex", i);

        if (i < nChoices)
        {
            SetUnityText(myText, choices[i]);
            SetButtonInteractable(myBtn, true);
            SetScrollTop(mySr);
            EnsureGoActiveHierarchy(cbGo, true);
        }
        else
        {
            SetUnityText(myText, "");
            SetGOActive(cbGo, false);
        }
    }

    WriteValField<int32_t>(od, "CurrentLastIndex", nChoices - 1);
    WriteValField<int32_t>(od, "Current_Choice_Index", -1);
    MWriteObjField(od, "CurrentCB", nullptr);
    SetButtonInteractable(ReadObjField(od, "ConfirmButton"), false);
    SetScrollTop(ReadObjField(od, "MySR"));

    gMoaiDialogState = mode;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MoaiNpc: Opened native OptionDisplayer mode=%d choices=%d/%d pts=%d lang=%d",
                        mode, nChoices, cbCount, ptsSnap, GetGameLanguageCode());
}

static void ShowMoaiNativeSpeech(const std::string &speaker, const std::string &script)
{
    auto *ui = FindSingleton("UIManager");
    auto *cd = ui ? ReadObjField(ui, "MyConvDisplayer") : nullptr;
    if (!ui || !cd || !MIsObjAlive(cd))
    {
        ShowNativeMoaiNotice(script, 3.5f);
        return;
    }

    if (gMoaiDialogState == 0)
    {
        SyncNativeInteractButton(false);
        InvokeMethod(ui, "HideAllUI", nullptr, 0);
    }

    if (auto *od = ReadObjField(ui, "MyOptionDisplayer"); od && MIsObjAlive(od))
    {
        if (auto *odGo = GetGameObjectOf(od))
            SetGOActive(odGo, false);
    }

    auto *cdGo = GetGameObjectOf(cd);
    EnsureGoActiveHierarchy(cdGo, true);
    InvokeMethod(cd, "ShutDownReadf", nullptr, 0);

    bool f = false, t = true;
    WriteValField<bool>(cd, "Reading", f);
    WriteValField<bool>(cd, "ShowALL", t);
    SetUnityText(ReadObjField(cd, "Speaker"), speaker);
    SetUnityText(ReadObjField(cd, "ConvScript"), script);
    SetScrollTop(ReadObjField(cd, "SR_Conv"));

    if (auto *skipBtn = ReadObjField(cd, "SkippinButton"); skipBtn && MIsObjAlive(skipBtn))
    {
        if (auto *sGo = GetGameObjectOf(skipBtn))
            SetGOActive(sGo, true);
        SetButtonInteractable(skipBtn, true);
    }

    gMoaiDialogState = 3;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Opened native ConvDisplayer speech='%s'", script.c_str());
}

static void Hook_UnitInteractionCheck(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigInteractionCheck.load(std::memory_order_acquire))
        orig(self, method);

    auto *pu = GetPlayerUnit();
    if (!pu || self != pu)
        return;
    auto *ui = FindSingleton("UIManager");
    if (IsAnyBlockingMenuOpen(ui))
        return;
    if (((gInScraptown.load(std::memory_order_acquire) && gPlayerNearMoai.load(std::memory_order_acquire)) ||
         gPlayerNearExtraBuilding.load(std::memory_order_acquire) ||
         gPlayerNearExtraBuilding2.load(std::memory_order_acquire) ||
         gPlayerNearExtraBuilding3.load(std::memory_order_acquire) ||
         gPlayerNearExtraBuilding4.load(std::memory_order_acquire)) &&
        gMoaiDialogState == 0 &&
        gFeedMode.load(std::memory_order_acquire) == 0 &&
        !HasNativeConvTarget(pu))
    {
        SyncNativeInteractButton(true);
    }
}

static void Hook_UIManagerInteractTalk(void *self, const MethodInfo *method)
{
    if (!gExternalHideHud.load(std::memory_order_acquire) &&
        gInScraptown.load(std::memory_order_acquire) &&
        gPlayerNearMoai.load(std::memory_order_acquire) &&
        gMoaiDialogState == 0 &&
        gFeedMode.load(std::memory_order_acquire) == 0)
    {
        auto *pu = GetPlayerUnit();
        if (pu && MIsObjAlive(pu) && !HasNativeConvTarget(pu))
        {
            OpenMoaiNativeOptionUI(1);
            return;
        }
    }
    if (gExtraInteractTalkCb && gExtraInteractTalkCb())
        return;
    if (gExtraInteractTalkCb2 && gExtraInteractTalkCb2())
        return;
    if (gExtraInteractTalkCb3 && gExtraInteractTalkCb3())
        return;
    if (gExtraInteractTalkCb4 && gExtraInteractTalkCb4())
        return;
    if (auto orig = gOrigInteractTalk.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_OptionOnConfirm(void *self, const MethodInfo *method)
{
    if (gMoaiDialogState != 1 && gMoaiDialogState != 2 && gMoaiDialogState != 4)
    {
        if (gExtraOptionConfirmCb && gExtraOptionConfirmCb(reinterpret_cast<Il2CppObject *>(self)))
            return;
        if (gExtraOptionConfirmCb2 && gExtraOptionConfirmCb2(reinterpret_cast<Il2CppObject *>(self)))
            return;
        if (gExtraOptionConfirmCb3 && gExtraOptionConfirmCb3(reinterpret_cast<Il2CppObject *>(self)))
            return;
        if (auto orig = gOrigOptionConfirm.load(std::memory_order_acquire))
            orig(self, method);
        return;
    }

    auto *od = reinterpret_cast<Il2CppObject *>(self);
    int32_t idx = -1;
    if (od)
        ReadValField<int32_t>(od, "Current_Choice_Index", idx);

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: OptionOnConfirm state=%d idx=%d", gMoaiDialogState, idx);

    if (gMoaiDialogState == 1)
    {
        if (idx == 0)
        {
            OpenMoaiNativeOptionUI(4); // Enter Cung bai submenu
        }
        else if (idx == 1)
        {
            bool claimedLimit = false;
            int pts = 0;
            {
                std::lock_guard<std::mutex> lk(gStateMtx);
                LoadPersistLocked();
                claimedLimit = IsDailyLimitReachedLocked();
                pts = gPoints;
            }
            const auto &loc = GetMoaiLoc();
            if (claimedLimit)
            {
                ShowMoaiNativeSpeech(loc.speaker, loc.speechDailyLimit);
            }
            else if (pts < 50)
            {
                ShowMoaiNativeSpeech(loc.speaker, FmtMoai1(loc.speechNeedPtsFmt, pts));
            }
            else
            {
                OpenMoaiNativeOptionUI(2);
            }
        }
        else if (idx == 2)
        {
            CloseMoaiNativeUI(true);
        }
        return;
    }

    if (gMoaiDialogState == 4)
    {
        if (idx == 0)
        {
            // Dang vat (+1 pt per equippable item)
            CloseMoaiNativeUI(true);
            OpenInventoryForFeedOnMain(1);
        }
        else if (idx == 1)
        {
            // Dang do an (+3 pts per fresh/cooked food, no mutated/contaminated)
            CloseMoaiNativeUI(true);
            OpenInventoryForFeedOnMain(2);
        }
        else if (idx == 2)
        {
            // Exit Cung bai -> back to main menu (Cung bai / Nhan hoi dap / Thoat)
            OpenMoaiNativeOptionUI(1);
        }
        return;
    }

    // gMoaiDialogState == 2 (Confirm Claim -50 pts)
    if (idx == 0)
    {
        bool claimedLimit = false;
        bool started = false;
        int pts = 0;
        {
            std::lock_guard<std::mutex> lk(gStateMtx);
            LoadPersistLocked();
            claimedLimit = IsDailyLimitReachedLocked();
            pts = gPoints;
            if (!claimedLimit && gPoints >= 50)
            {
                gPoints -= 50;
                gLastClaimDate = GetLocalDateYYYYMMDD();
                ++gClaimsToday;
                SavePersistLocked();
                started = true;
            }
        }
        if (started)
        {
            CloseMoaiNativeUI(true);
            gStartAnimRequested.store(true, std::memory_order_release);
        }
        else if (claimedLimit)
        {
            const auto &loc = GetMoaiLoc();
            ShowMoaiNativeSpeech(loc.speaker, loc.speechDailyLimit);
        }
        else
        {
            const auto &loc = GetMoaiLoc();
            ShowMoaiNativeSpeech(loc.speaker, FmtMoai1(loc.speechNeedPtsShortFmt, pts));
        }
    }
    else if (idx == 1)
    {
        OpenMoaiNativeOptionUI(1);
    }
}

static void Hook_UIManagerNextConv(void *self, const MethodInfo *method)
{
    if (gMoaiDialogState == 3)
    {
        CloseMoaiNativeUI(true);
        return;
    }
    if (gMoaiDialogState == 0 && gExtraNextConvCb && gExtraNextConvCb())
        return;
    if (gMoaiDialogState == 0 && gExtraNextConvCb2 && gExtraNextConvCb2())
        return;
    if (gMoaiDialogState == 0 && gExtraNextConvCb3 && gExtraNextConvCb3())
        return;
    if (auto orig = gOrigNextConv.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_ConvSkippin(void *self, const MethodInfo *method)
{
    if (gMoaiDialogState == 3)
    {
        CloseMoaiNativeUI(true);
        return;
    }
    if (gMoaiDialogState == 0 && gExtraNextConvCb && gExtraNextConvCb())
        return;
    if (gMoaiDialogState == 0 && gExtraNextConvCb2 && gExtraNextConvCb2())
        return;
    if (gMoaiDialogState == 0 && gExtraNextConvCb3 && gExtraNextConvCb3())
        return;
    if (auto orig = gOrigConvSkip.load(std::memory_order_acquire))
        orig(self, method);
}

// ============================================================
// Lifecycle Hooks & Tick
// ============================================================
static void InstallHooks()
{
    if (gHooksInstalled.exchange(true))
        return;

    auto hookM = [](Il2CppClass *cls, const char *name, int argc, void *fn, auto &origAtom) -> bool {
        if (!cls) return false;
        auto *m = FindMethodNG(cls, name, argc);
        if (!m || !m->methodPointer) return false;
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, fn, &tramp) == 0 && tramp)
        {
            origAtom.store(reinterpret_cast<std::remove_reference_t<decltype(origAtom.load())>>(tramp), std::memory_order_release);
            return true;
        }
        return false;
    };

    auto *invCls  = FindClassSmart("Inventory", "Assembly-CSharp.dll");
    auto *uiCls   = FindClassSmart("UIManager", "Assembly-CSharp.dll");
    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    auto *odCls   = FindClassSmart("OptionDisplayer", "Assembly-CSharp.dll");
    auto *cdCls   = FindClassSmart("ConvDisplayer", "Assembly-CSharp.dll");

    int ok = 0;
    ok += hookM(invCls,  "Button_Check",      0, reinterpret_cast<void *>(Hook_InventoryButtonCheck), gOrigBtnCheck);
    ok += hookM(invCls,  "Sell",              0, reinterpret_cast<void *>(Hook_InventorySell),        gOrigSell);
    ok += hookM(invCls,  "ReallySell",        0, reinterpret_cast<void *>(Hook_InventoryReallySell),  gOrigReallySell);
    ok += hookM(invCls,  "ALL_Sell_Hold",     0, reinterpret_cast<void *>(Hook_InventorySellAllHold), gOrigSellAllHold);
    ok += hookM(invCls,  "Sell_ALL",          0, reinterpret_cast<void *>(Hook_InventorySellAll),     gOrigSellAll);
    ok += hookM(uiCls,   "Close_Inventory",   0, reinterpret_cast<void *>(Hook_UICloseInventory),     gOrigCloseInv);
    ok += hookM(unitCls, "Interaction_Check", 0, reinterpret_cast<void *>(Hook_UnitInteractionCheck), gOrigInteractionCheck);
    ok += hookM(uiCls,   "Interact_Talk",     0, reinterpret_cast<void *>(Hook_UIManagerInteractTalk),gOrigInteractTalk);
    ok += hookM(odCls,   "OnConfirm",         0, reinterpret_cast<void *>(Hook_OptionOnConfirm),      gOrigOptionConfirm);
    ok += hookM(uiCls,   "NextConversation",  0, reinterpret_cast<void *>(Hook_UIManagerNextConv),    gOrigNextConv);
    ok += hookM(cdCls,   "Do_PonySkippin",    0, reinterpret_cast<void *>(Hook_ConvSkippin),          gOrigConvSkip);

    {
        std::lock_guard<std::mutex> lk(gStateMtx);
        LoadPersistLocked();
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Installed %d/11 hooks (pts=%d lastDate=%s)",
                        ok, gPoints, gLastClaimDate.c_str());
}

static bool IsInventoryUiOpen()
{
    auto *ui = FindSingleton("UIManager");
    if (!ui) return false;
    auto *invGo = ReadObjField(ui, "Inventory_GameObject");
    if (!invGo || !MIsObjAlive(invGo)) return false;
    auto *box = InvokeMethod(invGo, "get_activeInHierarchy", nullptr, 0);
    return box ? Il2cpp::GetUnboxedValue<bool>(box) : false;
}

// ============================================================
// Moai Promotional Cinematic Scene (Player + M.A.X + Moai Only)
// ============================================================
struct CineHiddenGO
{
    Il2CppObject *go = nullptr;
    std::shared_ptr<Il2CppObject> pin;
};

static bool gPromoCineActive = false;
static bool gPromoCineWaitingScrap = false;
static float gPromoCineTimer = 0.0f;
static float gPromoCineBasePOV = 0.382f;
static bool gPromoCineRewardFired = false;
static bool gPromoCineCloseShakeDone = false;
static Il2CppObject *gPromoCamAnchorGo = nullptr;
static Il2CppObject *gPromoCamAnchorTr = nullptr;
static std::shared_ptr<Il2CppObject> gPromoCamGoPin;
static std::shared_ptr<Il2CppObject> gPromoCamTrPin;

static Il2CppObject *gPrayHandsGo = nullptr, *gPrayHandsTr = nullptr, *gPrayHandsRaw = nullptr;
static Il2CppObject *gOrbGo[3]{}, *gOrbTr[3]{}, *gOrbRaw[3]{};
static std::vector<CineHiddenGO> gPromoHiddenGOs;
static std::vector<std::shared_ptr<Il2CppObject>> gPromoCinePins;

static bool IsPromoCinematicActive() { return gPromoCineActive; }

static void EnsurePromoCineProps(int32_t sortLayer)
{
    EnsureTextures();
    auto keep = [](Il2CppObject *o) {
        if (o && gPromoCinePins.size() < 32)
            gPromoCinePins.push_back(Il2cpp::GC::RetainObject(o));
    };
    if (!gPrayHandsGo || !MIsObjAlive(gPrayHandsGo))
    {
        if (gTexPrayHands && CreateWorldQuadGO("WS_MoaiPrayHands", gTexPrayHands, 0.154f, 0.140f, 0.5f, 0.5f,
                                               sortLayer, kMoaiSortOrder + 18,
                                               gPrayHandsGo, gPrayHandsTr, gPrayHandsRaw))
        {
            keep(gPrayHandsGo); keep(gPrayHandsTr); keep(gPrayHandsRaw);
        }
    }
    for (int i = 0; i < 3; ++i)
    {
        if (!gOrbGo[i] || !MIsObjAlive(gOrbGo[i]))
        {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "WS_MoaiOrb_%d", i);
            if (gTexOrbGlow && CreateWorldQuadGO(nm, gTexOrbGlow, 0.11f, 0.11f, 0.5f, 0.5f,
                                                 sortLayer, kMoaiSortOrder + 19,
                                                 gOrbGo[i], gOrbTr[i], gOrbRaw[i]))
            {
                keep(gOrbGo[i]); keep(gOrbTr[i]); keep(gOrbRaw[i]);
            }
        }
        SetGOActive(gOrbGo[i], false);
    }
    SetGOActive(gPrayHandsGo, false);
}

static void HideOtherUnitsAndPlayerWeapon(Il2CppObject *pu, Il2CppObject *maxUnit)
{
    gPromoHiddenGOs.clear();
    auto hideGo = [&](Il2CppObject *go) {
        if (!go || !MIsObjAlive(go)) return;
        if (IsGoActiveSelf(go))
        {
            SetGOActive(go, false);
            gPromoHiddenGOs.push_back({go, Il2cpp::GC::RetainObject(go)});
        }
    };
    auto hideFieldGo = [&](Il2CppObject *u, const char *field, bool isTr) {
        if (!u || !MIsObjAlive(u)) return;
        auto *obj = ReadObjField(u, field);
        if (!obj || !MIsObjAlive(obj)) return;
        Il2CppObject *go = isTr ? InvokeMethod(obj, "get_gameObject", nullptr, 0) : obj;
        hideGo(go);
    };

    if (auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(unitCls, 512);
        for (const auto &sp : snap.objects)
        {
            Il2CppObject *u = sp.get();
            if (!u || !MIsObjAlive(u) || u == pu || u == maxUnit)
                continue;
            hideFieldGo(u, "FlipPart", true);
            hideFieldGo(u, "CounterFlipPart", true);
            hideFieldGo(u, "MyHPBar", false);
            hideFieldGo(u, "Ally_HPBar_GO", false);
            if (auto *uTr = InvokeMethod(u, "get_transform", nullptr, 0))
            {
                std::vector<Il2CppObject *> trs;
                CollectTransformsDFS(uTr, trs, 0);
                for (auto *tr : trs)
                {
                    if (auto *g = InvokeMethod(tr, "get_gameObject", nullptr, 0))
                    {
                        if (auto *nb = InvokeMethod(g, "get_name", nullptr, 0))
                        {
                            std::string gn = reinterpret_cast<Il2CppString *>(nb)->to_string();
                            if (gn == "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90" || gn.find("Canvas") != std::string::npos)
                                hideGo(g);
                        }
                    }
                }
            }
        }
    }

    if (auto *citCls = FindClassSmart("ScrapTownCitizenScript", "Assembly-CSharp.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(citCls, 128);
        for (const auto &sp : snap.objects)
        {
            Il2CppObject *c = sp.get();
            if (!c || !MIsObjAlive(c)) continue;
            if (auto *go = InvokeMethod(c, "get_gameObject", nullptr, 0))
                hideGo(go);
        }
    }

    // Hide Player held weapon visuals so clasped praying hands read cleanly
    if (pu && MIsObjAlive(pu))
    {
        if (auto *fp = ReadObjField(pu, "FlipPart"); fp && MIsObjAlive(fp))
        {
            std::vector<Il2CppObject *> trs;
            CollectTransformsDFS(fp, trs, 0);
            for (auto *tr : trs)
            {
                if (auto *g = InvokeMethod(tr, "get_gameObject", nullptr, 0))
                {
                    if (auto *nb = InvokeMethod(g, "get_name", nullptr, 0))
                    {
                        std::string gn = reinterpret_cast<Il2CppString *>(nb)->to_string();
                        if (gn.find("Weapon") != std::string::npos || gn.find("weapon") != std::string::npos ||
                            gn.find("Gun") != std::string::npos || gn.find("Shield") != std::string::npos)
                            hideGo(g);
                    }
                }
            }
        }
    }
}

static void ExitMoaiPromoCinematic(bool restoreAll)
{
    if (!gPromoCineActive)
        return;
    gPromoCineActive = false;
    gPromoCineTimer = 0.0f;

    SetGOActive(gPrayHandsGo, false);
    for (int i = 0; i < 3; ++i)
        SetGOActive(gOrbGo[i], false);
    SetGOActive(gEyeLGo, false);
    SetGOActive(gEyeRGo, false);
    SetGOActive(gMouthGo, false);
    if (gStatueRaw && gTexIdle)
        SetRawTex(gStatueRaw, gTexIdle);
    if (gStatueTr && MIsObjAlive(gStatueTr))
        SetTrPos(gStatueTr, kMoaiPosX, kMoaiPosY, 0.0f);

    for (auto &e : gPromoHiddenGOs)
    {
        if (e.go && MIsObjAlive(e.go))
            SetGOActive(e.go, true);
    }
    gPromoHiddenGOs.clear();

    if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
    {
        bool f = false;
        WriteValField<bool>(pu, "Can_Not_Move", f);
        if (auto *fp = ReadObjField(pu, "FlipPart"); fp && MIsObjAlive(fp))
        {
            MVec3 zero{0.0f, 0.0f, 0.0f};
            void *za[1] = {&zero};
            InvokeMethod(fp, "set_localEulerAngles", za, 1);
        }
    }
#if WS_HAS_PROJECTMAX
    if (auto *mx = ProjectMax::GetActiveCompanionUnit(); mx && MIsObjAlive(mx))
    {
        bool f = false;
        WriteValField<bool>(mx, "Can_Not_Move", f);
    }
    ProjectMax::SetExternalCinematicFreeze(false);
#endif

    if (restoreAll)
    {
        if (auto *cam = FindSingleton("CameraManager"); cam && MIsObjAlive(cam))
        {
            bool on = true;
            void *tA[1] = {&on};
            InvokeMethod(cam, "TrackPlayer", tA, 1);
            void *zA[1] = {&gPromoCineBasePOV};
            InvokeMethod(cam, "Cam_Zoom", zA, 1);
            if (auto *cd = ReadObjField(cam, "Cinematic_Darkness"))
                SetGOActive(cd, false);
        }
        if (auto *ui = FindSingleton("UIManager"); ui && MIsObjAlive(ui))
        {
            if (auto *ud = ReadObjField(ui, "Cinematic_Darkness"))
                SetGOActive(ud, false);
            InvokeMethod(ui, "UnHideUI", nullptr, 0);
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Exited Promo Cinematic cleanly");
}

static void StartMoaiPromoCinematic()
{
    auto *pu = GetPlayerUnit();
    auto *gm = GetGameManager();
    if (!pu || !MIsObjAlive(pu) || !gm || !MIsObjAlive(gm) || !gStatueGo || !MIsObjAlive(gStatueGo))
        return;

    int32_t sortLayer = 0;
    if (auto *statCvsCls = Il2cpp::FindClass("UnityEngine.Canvas"))
    {
        void *ga[1] = {MClassSysType(statCvsCls)};
        if (auto *sc = InvokeMethod(gStatueGo, "GetComponent", ga, 1))
        {
            if (auto *r = InvokeMethod(sc, "get_sortingLayerID", nullptr, 0))
                sortLayer = Il2cpp::GetUnboxedValue<int32_t>(r);
        }
    }
    EnsurePromoCineProps(sortLayer);

    float groundY = -0.49f;
    void *gpA[1] = {pu};
    if (auto *r = InvokeMethod(gm, "GetClosestGroundPoint", gpA, 1))
    {
        MVec2 gp = Il2cpp::GetUnboxedValue<MVec2>(r);
        if (std::isfinite(gp.y) && std::fabs(gp.y - kMoaiPosY) < 1.5f)
            groundY = gp.y;
    }

    auto *puTr = InvokeMethod(pu, "get_transform", nullptr, 0);
    if (puTr) SetTrPos(puTr, kMoaiPosX - 0.16f, groundY, 0.0f);
    bool lr = true;
    WriteValField<bool>(pu, "LookingRight", lr);
    WriteValField<bool>(pu, "Can_Not_Move", lr);
    InvokeMethod(pu, "Stop_AI", nullptr, 0);
    if (auto *rb = ReadObjField(pu, "MyRB"); rb && MIsObjAlive(rb))
    {
        MVec2 z{0.0f, 0.0f}; void *za[1] = {&z};
        InvokeMethod(rb, "set_velocity", za, 1);
    }

    Il2CppObject *maxUnit = nullptr;
#if WS_HAS_PROJECTMAX
    ProjectMax::SetExternalCinematicFreeze(true);
    maxUnit = ProjectMax::GetActiveCompanionUnit();
    if (maxUnit && MIsObjAlive(maxUnit))
    {
        if (auto *mxTr = InvokeMethod(maxUnit, "get_transform", nullptr, 0))
            SetTrPos(mxTr, kMoaiPosX - 0.56f, groundY, 0.0f);
        WriteValField<bool>(maxUnit, "LookingRight", lr);
        WriteValField<bool>(maxUnit, "Can_Not_Move", lr);
        InvokeMethod(maxUnit, "Stop_AI", nullptr, 0);
        if (auto *rb = ReadObjField(maxUnit, "MyRB"); rb && MIsObjAlive(rb))
        {
            MVec2 z{0.0f, 0.0f}; void *za[1] = {&z};
            InvokeMethod(rb, "set_velocity", za, 1);
        }
    }
#endif

    HideOtherUnitsAndPlayerWeapon(pu, maxUnit);
    CloseMoaiNativeUI(false);
    SyncNativeInteractButton(false);

    if (!gPromoCamAnchorGo || !MIsObjAlive(gPromoCamAnchorGo))
    {
        if (auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject"))
        {
            auto *go = Il2cpp::NewObject(goCls);
            auto *ctor = go ? FindMethodNG(goCls, ".ctor", 1) : nullptr;
            if (ctor)
            {
                void *ca[1] = {Il2cpp::NewString("WS_MoaiPromoCamAnchor")};
                Il2CppException *ex = nullptr;
                Il2cpp::RuntimeInvoke(ctor, go, ca, &ex);
                if (!ex)
                {
                    gPromoCamAnchorGo = go;
                    gPromoCamAnchorTr = InvokeMethod(go, "get_transform", nullptr, 0);
                    gPromoCamGoPin = Il2cpp::GC::RetainObject(go);
                    gPromoCamTrPin = gPromoCamAnchorTr ? Il2cpp::GC::RetainObject(gPromoCamAnchorTr) : nullptr;
                }
            }
        }
    }
    if (gPromoCamAnchorTr && MIsObjAlive(gPromoCamAnchorTr))
        SetTrPos(gPromoCamAnchorTr, kMoaiPosX - 0.14f, groundY - 0.02f, 0.0f);

    if (auto *ui = FindSingleton("UIManager"); ui && MIsObjAlive(ui))
    {
        InvokeMethod(ui, "HideAllUI", nullptr, 0);
        if (auto *ud = ReadObjField(ui, "Cinematic_Darkness"))
            SetGOActive(ud, true);
    }
    if (auto *cam = FindSingleton("CameraManager"); cam && MIsObjAlive(cam))
    {
        float bp = 0.0f;
        if (ReadValField<float>(cam, "BasicPOV", bp) && bp > 0.05f && bp < 25.0f)
            gPromoCineBasePOV = bp;
        else
            gPromoCineBasePOV = 0.382f;
        InvokeMethod(cam, "Cam_Set_To_Cinematic", nullptr, 0);
        bool off = false; void *ta[1] = {&off};
        InvokeMethod(cam, "TrackPlayer", ta, 1);
        float zTarget = gPromoCineBasePOV * 1.32f; void *za[1] = {&zTarget};
        InvokeMethod(cam, "Cam_Zoom", za, 1);
        if (gPromoCamAnchorTr && MIsObjAlive(gPromoCamAnchorTr))
        {
            void *fa[1] = {gPromoCamAnchorTr};
            InvokeMethod(cam, "FocusThisTransform", fa, 1);
        }
    }

    gPromoCineActive = true;
    gPromoCineTimer = 0.0f;
    gPromoCineRewardFired = false;
    gPromoCineCloseShakeDone = false;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MoaiNpc: Started Promo Cinematic (maxUnit=%p hidden=%zu)", maxUnit, gPromoHiddenGOs.size());
}

static void TickMoaiPromoCinematic(float dt)
{
    if (!gPromoCineActive) return;
    if (!gStatueGo || !MIsObjAlive(gStatueGo))
    {
        ExitMoaiPromoCinematic(false);
        return;
    }

    gPromoCineTimer += dt;
    float t = gPromoCineTimer;
    UpdateMoaiSignVisibility(dt, kMoaiPosX, false, true);

    auto *pu = GetPlayerUnit();
    float px = kMoaiPosX - 0.16f, py = -0.49f;
    if (pu && MIsObjAlive(pu))
    {
        float pos[3]{};
        if (GetObjectPosition(pu, pos))
        {
            px = pos[0];
            py = pos[1];
        }
        bool lr = true;
        WriteValField<bool>(pu, "LookingRight", lr);
    }
#if WS_HAS_PROJECTMAX
    if (auto *mx = ProjectMax::GetActiveCompanionUnit(); mx && MIsObjAlive(mx))
    {
        bool lr = true;
        WriteValField<bool>(mx, "LookingRight", lr);
    }
#endif

    if (auto *cam = FindSingleton("CameraManager"); cam && MIsObjAlive(cam) && gPromoCamAnchorTr && MIsObjAlive(gPromoCamAnchorTr))
    {
        float camX = kMoaiPosX - 0.14f + std::clamp(t / 2.0f, 0.0f, 1.0f) * 0.04f;
        SetTrPos(gPromoCamAnchorTr, camX, py - 0.02f, 0.0f);
        void *fa[1] = {gPromoCamAnchorTr};
        InvokeMethod(cam, "FocusThisTransform", fa, 1);
    }

    const float handX = px + 0.088f;
    const float handY = py + 0.145f;
    const float mouthX = kMoaiPosX;
    const float mouthY = kMoaiPosY + 0.180f * kMoaiHeight;

    // Player clasps hands (t=0.50..5.85s) + gentle bow
    if (t >= 0.50f && t < 5.85f)
    {
        float pIn = std::clamp((t - 0.50f) / 0.45f, 0.0f, 1.0f);
        float pulse = 1.0f + 0.08f * std::sin(t * 7.5f);
        if (pu && MIsObjAlive(pu))
        {
            if (auto *fp = ReadObjField(pu, "FlipPart"); fp && MIsObjAlive(fp))
            {
                float bow = -7.5f * std::sin(pIn * 1.5707f);
                MVec3 eul{0.0f, 0.0f, bow}; void *ea[1] = {&eul};
                InvokeMethod(fp, "set_localEulerAngles", ea, 1);
            }
        }
        SetGOActive(gPrayHandsGo, true);
        SetTrPos(gPrayHandsTr, handX, handY, 0.0f);
        SetTrSize(gPrayHandsTr, 0.154f * pIn * pulse, 0.140f * pIn * pulse);
        SetRawCol(gPrayHandsRaw, 1.0f, 1.0f, 1.0f, pIn);
    }
    else
    {
        SetGOActive(gPrayHandsGo, false);
        if (pu && MIsObjAlive(pu))
        {
            if (auto *fp = ReadObjField(pu, "FlipPart"); fp && MIsObjAlive(fp))
            {
                MVec3 zero{0.0f, 0.0f, 0.0f}; void *za[1] = {&zero};
                InvokeMethod(fp, "set_localEulerAngles", za, 1);
            }
        }
    }

    // Phase 2 (2.0..5.9s): Moai opens mouth & draws White -> Gold -> Blue orbs in sequence
    if (t < 2.0f)
    {
        SetRawTex(gStatueRaw, gTexIdle);
        SetGOActive(gEyeLGo, false);
        SetGOActive(gEyeRGo, false);
        SetGOActive(gMouthGo, false);
        for (int i = 0; i < 3; ++i) SetGOActive(gOrbGo[i], false);
    }
    else if (t < 5.9f)
    {
        SetRawTex(gStatueRaw, gTexMouthOpenDarkEyes ? gTexMouthOpenDarkEyes : gTexMouthOpen);
        SetGOActive(gEyeLGo, false);
        SetGOActive(gEyeRGo, false);

        static constexpr float kOrbStart[3] = {2.10f, 3.35f, 4.60f};
        static constexpr float kOrbDur = 1.15f;
        static constexpr float kOrbCol[3][3] = {
            {1.00f, 1.00f, 1.00f}, // White orb
            {1.00f, 0.86f, 0.18f}, // Gold orb
            {0.22f, 0.72f, 1.00f}  // Blue orb
        };
        float mouthPulse = 0.0f;
        int activeTintIdx = 0;
        for (int i = 0; i < 3; ++i)
        {
            float ot = t - kOrbStart[i];
            if (ot >= 0.0f && ot <= kOrbDur)
            {
                float u = std::clamp(ot / kOrbDur, 0.0f, 1.0f);
                float ease = u * u * (3.0f - 2.0f * u);
                float ox = handX + (mouthX - handX) * ease;
                float arc = std::sin(u * 3.14159f) * 0.19f;
                float oy = handY + (mouthY - handY) * ease + arc;
                float sz = (0.115f + 0.022f * std::sin(u * 12.0f)) * (1.0f - 0.35f * std::pow(u, 4.0f));
                float alpha = (u > 0.88f) ? ((1.0f - u) / 0.12f) : 1.0f;
                SetGOActive(gOrbGo[i], true);
                SetTrPos(gOrbTr[i], ox, oy, 0.0f);
                SetTrSize(gOrbTr[i], sz, sz);
                SetRawCol(gOrbRaw[i], kOrbCol[i][0], kOrbCol[i][1], kOrbCol[i][2], alpha);
                if (u > 0.75f)
                {
                    mouthPulse = std::max(mouthPulse, std::sin((u - 0.75f) / 0.25f * 3.14159f));
                    activeTintIdx = i;
                }
            }
            else
            {
                SetGOActive(gOrbGo[i], false);
            }
        }
        if (mouthPulse > 0.02f)
        {
            SetGOActive(gMouthGo, true);
            SetTrPos(gMouthTr, mouthX, mouthY, 0.0f);
            SetTrSize(gMouthTr, 0.20f * mouthPulse, 0.16f * mouthPulse);
            SetRawCol(gMouthRaw, kOrbCol[activeTintIdx][0], kOrbCol[activeTintIdx][1], kOrbCol[activeTintIdx][2], 0.85f * mouthPulse);
        }
        else
        {
            SetGOActive(gMouthGo, false);
        }
    }
    // Phase 3 (5.9..7.1s): Moai closes mouth cleanly
    else if (t < 7.1f)
    {
        for (int i = 0; i < 3; ++i) SetGOActive(gOrbGo[i], false);
        SetGOActive(gMouthGo, false);
        SetGOActive(gEyeLGo, false);
        SetGOActive(gEyeRGo, false);
        SetRawTex(gStatueRaw, gTexIdle);
        if (!gPromoCineCloseShakeDone)
        {
            gPromoCineCloseShakeDone = true;
            if (auto *cam = FindSingleton("CameraManager"); cam && MIsObjAlive(cam))
            {
                float d = 0.20f, pwr = 1.2f; void *sa[2] = {&d, &pwr};
                InvokeMethod(cam, "Main_CamShake_NOCD", sa, 2);
            }
        }
    }
    // Phase 4 (7.1..8.8s): Moai eyes blaze bright gold
    else if (t < 8.8f)
    {
        float p = std::clamp((t - 7.1f) / 0.9f, 0.0f, 1.0f);
        float pulse = 0.88f + 0.12f * std::sin(t * 18.0f);
        float es = (0.07f + 0.125f * p) * pulse;
        SetRawTex(gStatueRaw, gTexGlowEyes);
        SetGOActive(gEyeLGo, true);
        SetGOActive(gEyeRGo, true);
        SetGOActive(gMouthGo, false);
        SetTrPos(gEyeLTr, kMoaiPosX - 0.264f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrPos(gEyeRTr, kMoaiPosX + 0.244f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrSize(gEyeLTr, es, es);
        SetTrSize(gEyeRTr, es, es);
        SetRawCol(gEyeLRaw, 1.0f, 0.88f, 0.30f, 0.45f + 0.55f * p);
        SetRawCol(gEyeRRaw, 1.0f, 0.88f, 0.30f, 0.45f + 0.55f * p);
    }
    // Phase 5 (8.8..11.5s): Moai opens mouth & bestows reward
    else if (t < 11.5f)
    {
        float p = std::clamp((t - 8.8f) / 1.0f, 0.0f, 1.0f);
        float pulse = 0.90f + 0.10f * std::sin(t * 22.0f);
        SetRawTex(gStatueRaw, gTexMouthOpen);
        SetGOActive(gEyeLGo, true);
        SetGOActive(gEyeRGo, true);
        SetGOActive(gMouthGo, true);
        SetTrPos(gEyeLTr, kMoaiPosX - 0.264f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrPos(gEyeRTr, kMoaiPosX + 0.244f * kMoaiWidth, kMoaiPosY + 0.699f * kMoaiHeight, 0.0f);
        SetTrSize(gEyeLTr, 0.18f * pulse, 0.18f * pulse);
        SetTrSize(gEyeRTr, 0.18f * pulse, 0.18f * pulse);
        SetRawCol(gEyeLRaw, 1.0f, 0.92f, 0.42f, 1.0f);
        SetRawCol(gEyeRRaw, 1.0f, 0.92f, 0.42f, 1.0f);

        SetTrPos(gMouthTr, mouthX, mouthY, 0.0f);
        SetTrSize(gMouthTr, (0.16f + 0.26f * p) * pulse, (0.12f + 0.19f * p) * pulse);
        SetRawCol(gMouthRaw, 1.0f, 0.85f, 0.28f, 0.60f + 0.40f * p);

        if (!gPromoCineRewardFired && t >= 9.80f)
        {
            gPromoCineRewardFired = true;
            TriggerAddLuckyBag();
        }
    }
    else
    {
        ExitMoaiPromoCinematic(true);
    }
}

static void TickOnMain()
{
    static float sPrevTime = -1.0f;
    static Il2CppClass *sTimeCls = nullptr;
    static MethodInfo *sRealtimeM = nullptr;
    float dt = 0.016f;
    if (!sTimeCls) sTimeCls = FindClassSmart("UnityEngine.Time", "UnityEngine.CoreModule.dll");
    if (!sTimeCls) sTimeCls = Il2cpp::FindClass("UnityEngine.Time");
    if (!sRealtimeM && sTimeCls) sRealtimeM = FindMethodNG(sTimeCls, "get_realtimeSinceStartup", 0);
    if (sRealtimeM)
    {
        Il2CppException *exc = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(sRealtimeM, nullptr, nullptr, &exc); !exc && r)
        {
            float now = Il2cpp::GetUnboxedValue<float>(r);
            if (sPrevTime >= 0.0f && now >= sPrevTime && now - sPrevTime < 0.25f)
                dt = now - sPrevTime;
            sPrevTime = now;
        }
    }

    TickNativeMoaiNotice(dt);

    if (gFeedGraceTimer > 0.0f)
        gFeedGraceTimer = std::max(0.0f, gFeedGraceTimer - dt);

    static float sLangAccum = 1.0f;
    sLangAccum += dt;
    if (sLangAccum >= 0.25f)
    {
        sLangAccum = 0.0f;
        RefreshGameLanguageCodeOnMain();
    }

    bool fastGate = false;
    if (auto *gmCls = FindClassSmart("GameManager", "Assembly-CSharp.dll"))
    {
        if (auto *gm = ReadStaticObjField(gmCls, "instance"); gm && MIsObjAlive(gm))
        {
            bool gameStarted = false, loadingOn = false;
            ReadValField<bool>(gm, "Game_Started", gameStarted);
            ReadValField<bool>(gm, "LoadingModeOn", loadingOn);
            bool sceneMoving = false;
            if (auto *smcCls = FindClassSmart("SceneManager_Custom", "Assembly-CSharp.dll"))
            {
                if (auto *smc = ReadStaticObjField(smcCls, "instance"); smc && MIsObjAlive(smc))
                    ReadValField<bool>(smc, "SceneMoving", sceneMoving);
            }
            auto *pu = ReadObjField(gm, "PlayerUnit");
            fastGate = gameStarted && !loadingOn && !sceneMoving && (pu && MIsObjAlive(pu));
        }
    }

    static bool sPrevFastGate = false;
    static bool sWasInScrap = false;
    static bool sSweptOnBoot = false;
    static std::string sCachedScene;
    static std::string sPrevLoggedScene;
    static float sSceneCheckAccum = 1.0f;
    bool devTp = gDevTeleportRequested.exchange(false, std::memory_order_acq_rel);
    bool wantPromo = gPromoCineRequested.exchange(false, std::memory_order_acq_rel);
    if (wantPromo)
        gPromoCineWaitingScrap = true;

    bool inScrap = false;
    if (!fastGate)
    {
        sCachedScene.clear();
        sSceneCheckAccum = 1.0f;
        inScrap = false;
    }
    else
    {
        if (devTp || wantPromo || gPromoCineWaitingScrap || !sPrevFastGate || sSceneCheckAccum >= 0.10f)
        {
            sCachedScene = GetActiveSceneName();
            sSceneCheckAccum = 0.0f;
        }
        else
        {
            sSceneCheckAccum += dt;
        }
        inScrap = (sCachedScene == "Scene05_Scraptown");
    }
    sPrevFastGate = fastGate;

    if (sCachedScene != sPrevLoggedScene)
    {
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "MoaiNpc: scene='%s' fastGate=%d inScrap=%d",
                            sCachedScene.c_str(), fastGate ? 1 : 0, inScrap ? 1 : 0);
        sPrevLoggedScene = sCachedScene;
    }

    gInScraptown.store(inScrap, std::memory_order_release);

    if (devTp || (gPromoCineWaitingScrap && !inScrap))
    {
        if (!inScrap)
        {
            if (auto *nm = FindSingleton("NodeManager"))
            {
                void *qArgs[1] = {Il2cpp::NewString("Scene05_Scraptown")};
                auto *node = InvokeMethod(nm, "QueryThisNode_WithoutRevealCheck", qArgs, 1);
                if (!node)
                {
                    if (auto *nodes = ReadObjField(nm, "AllNodes"))
                    {
                        int n = ListGetCount(nodes);
                        for (int i = 0; i < n; ++i)
                        {
                            auto *nd = ListGetItem(nodes, i);
                            if (nd && ReadStrField(nd, "Contained_Scene_ID") == "Scene05_Scraptown")
                            {
                                node = nd;
                                break;
                            }
                        }
                    }
                }
                if (node)
                {
                    MWriteObjField(nm, "CurrentNode", node);
                    InvokeMethod(nm, "FastTravel", nullptr, 0);
                    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: NodeManager.FastTravel -> Scene05_Scraptown node=%p", node);
                }
            }
            return;
        }
        if (devTp)
        {
            if (auto *pu = GetPlayerUnit(); pu && MIsObjAlive(pu))
            {
                if (auto *tr = InvokeMethod(pu, "get_transform", nullptr, 0))
                    SetTrPos(tr, kMoaiPosX - 0.14f, -0.44f, 0.0f);
            }
        }
    }

    if (!inScrap)
    {
        if (gPromoCineActive)
            ExitMoaiPromoCinematic(false);
        gPlayerNearMoai.store(false, std::memory_order_release);
        if (gMoaiDialogState != 0)
            CloseMoaiNativeUI(false);
        if (gMoaiShowingNativeInteract)
            SyncNativeInteractButton(false);
        if (gStatueGo || gSignGo || gEyeLGo || gEyeRGo || gMouthGo || !gScenePins.empty() || !gSignPins.empty())
            ResetSceneObjects();
        if (sWasInScrap || !sSweptOnBoot)
        {
            SweepOrphanMoaiGOs();
            sSweptOnBoot = true;
        }
        sWasInScrap = false;
        if ((gFeedMode.exchange(0, std::memory_order_acq_rel) != 0) ||
            gMoaiFeedSessionActive.exchange(false, std::memory_order_acq_rel))
            RestoreNormalSellButton();
        gHideOdAfterFeedFrames = 0;
        gNeedUnHideAfterFeed = false;
        return;
    }

    sWasInScrap = true;
    EnsureMoaiSpawnedInScraptown();
    if (gStatueTr && MIsObjAlive(gStatueTr))
    {
        SetTrSize(gStatueTr, kMoaiWidth, kMoaiHeight);
        MVec3 one{1.0f, 1.0f, 1.0f};
        void *sa[1] = {&one};
        InvokeMethod(gStatueTr, "set_localScale", sa, 1);
        if (gAnimPhase == 0 && !gPromoCineActive)
            SetTrPos(gStatueTr, kMoaiPosX, kMoaiPosY, 0.0f);
    }

    if (gPromoCineWaitingScrap && gStatueGo && MIsObjAlive(gStatueGo))
    {
        gPromoCineWaitingScrap = false;
        StartMoaiPromoCinematic();
    }
    if (gPromoCineActive)
    {
        TickMoaiPromoCinematic(dt);
        return;
    }

    if (gStartAnimRequested.exchange(false, std::memory_order_acq_rel))
    {
        gAnimPhase = 1;
        gAnimTimer = 0.0f;
        gLuckyBagFiredThisAnim = false;
    }
    TickAwakeningAnim(dt);

    bool invOpen = IsInventoryUiOpen();
    const int curFeedMode = gFeedMode.load(std::memory_order_acquire);
    if (curFeedMode != 0 || gMoaiFeedSessionActive.load(std::memory_order_acquire))
    {
        if (gFeedGraceTimer <= 0.0f && !invOpen)
        {
            gFeedMode.store(0, std::memory_order_release);
            gMoaiFeedSessionActive.store(false, std::memory_order_release);
            RestoreNormalSellButton();
            gMoaiDialogState = 0;
            gHideOdAfterFeedFrames = 8;
            gNeedUnHideAfterFeed = true;
            if (auto *ui = FindSingleton("UIManager"))
            {
                HideNativeDialogPanels(ui, true);
                gNeedUnHideAfterFeed = false;
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: Suppressed post-Feed OptionDisplayer in TickOnMain");
        }
        else if (invOpen)
        {
            if (auto *inv = GetInventory())
            {
                auto *sel = ReadObjField(inv, "Currently_Selected_ID");
                auto *item = sel ? ReadObjField(sel, "Displayed_Item") : nullptr;
                if (IsItemEligibleForFeed(item, curFeedMode))
                    SetSellButtonLabel(inv, "Feed");
            }
        }
    }
    if (gHideOdAfterFeedFrames > 0)
    {
        --gHideOdAfterFeedFrames;
        if (gMoaiDialogState == 0 && !invOpen)
        {
            if (auto *ui = FindSingleton("UIManager"))
            {
                HideNativeDialogPanels(ui, gNeedUnHideAfterFeed);
                gNeedUnHideAfterFeed = false;
            }
        }
    }

    const bool chillHide = gExternalHideHud.load(std::memory_order_acquire);
    if (chillHide && gMoaiDialogState != 0)
        CloseMoaiNativeUI(false);

    auto *uiCur = FindSingleton("UIManager");
    bool menuOpen = IsAnyBlockingMenuOpen(uiCur);

    auto *pu = GetPlayerUnit();
    float px = 9999.0f, py = 9999.0f;
    bool near = false;
    if (pu && MIsObjAlive(pu))
    {
        float pos[3]{};
        if (GetObjectPosition(pu, pos))
        {
            px = pos[0];
            py = pos[1];
            near = (std::fabs(px - kMoaiPosX) <= 0.55f) && !invOpen && !menuOpen && !chillHide && (gAnimPhase == 0);
        }
    }
    UpdateMoaiSignVisibility(dt, px, invOpen || menuOpen || chillHide, false);
    static float sPrevPx = 9999.0f;
    if (std::fabs(px - sPrevPx) > 0.25f)
    {
        sPrevPx = px;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "MoaiNpc: playerPos=(%.3f,%.3f) moai=(%.3f,%.3f) near=%d gAnim=%d inv=%d menu=%d",
                            px, py, kMoaiPosX, kMoaiPosY, near ? 1 : 0, gAnimPhase, invOpen ? 1 : 0, menuOpen ? 1 : 0);
    }
    gPlayerNearMoai.store(near, std::memory_order_release);

    bool hasNativeTarget = HasNativeConvTarget(pu);
    bool wantNative = near && !menuOpen && !chillHide && (gMoaiDialogState == 0) &&
                      (gFeedMode.load(std::memory_order_acquire) == 0) &&
                      !gMoaiFeedSessionActive.load(std::memory_order_acquire) &&
                      (gHideOdAfterFeedFrames == 0) && !hasNativeTarget;
    if (wantNative)
    {
        SyncNativeInteractButton(true);
    }
    else if (gMoaiShowingNativeInteract)
    {
        SyncNativeInteractButton(false);
    }
}

// ============================================================
// ImGui Draw (No-op: Moai uses native pixel-font Unity UI & toasts)
// ============================================================
static void DrawImGui(float winFontScale, float factor)
{
    (void)winFontScale;
    (void)factor;
}

// Dev-only helpers (invoked from NetworkManagerMain under WS_EDITION == 3)
static void DevAddPoints(int delta)
{
    std::lock_guard<std::mutex> lk(gStateMtx);
    LoadPersistLocked();
    gPoints = std::max(0, gPoints + delta);
    SavePersistLocked();
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: DevAddPoints %+d -> points=%d", delta, gPoints);
}

static void DevResetDaily()
{
    std::lock_guard<std::mutex> lk(gStateMtx);
    LoadPersistLocked();
    gLastClaimDate.clear();
    gClaimsToday = 0;
    SavePersistLocked();
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "MoaiNpc: DevResetDaily cleared claim date & count");
}

static void DevRequestTeleport()
{
    gDevTeleportRequested.store(true, std::memory_order_release);
}

static void RequestMoaiPromoCinematic()
{
    gPromoCineRequested.store(true, std::memory_order_release);
}

static int GetPointsSnapshot()
{
    std::lock_guard<std::mutex> lk(gStateMtx);
    LoadPersistLocked();
    return gPoints;
}

} // namespace MoaiNpc
