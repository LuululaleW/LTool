// Android-LibTool-New/app/src/main/jni/Includes/MaxFusionDevice.h
// C++17 / MaxFusionDevice.h / Android ARM64 IL2CPP / com.LunariteStudio.WastelandStory
// Reusable Equippable Shield: "Cellular Fusion Core" ("Thiet Bi Dung Hop Te Bao", ID: MAX_CellFusion_Core)
// - Equip in the Shield slot to fuse PlayerUnit with Project M.A.X, absorb/hide AI companion,
//   inherit M.A.X's full combat stats, permanent Mutation Buffs & full native Status Sheet (Perk_CharInfo_Manager),
//   and control movement + all 6 M.A.X skills via native Wasteland Story-styled HUD buttons.
// - Unequip (or die / return to title) to cleanly separate, restoring human visuals, stats, HUD & companion.
#pragma once

#include "MaxFusionAssets.h"
#include <algorithm>
#include <android/log.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace MaxFusion
{

struct MFVec2 { float x, y; };
struct MFVec3 { float x, y, z; };
struct MFColor { float r, g, b, a; };
struct MFRect { float x, y, w, h; };

static constexpr const char *kFusionItemId    = "MAX_CellFusion_Core";
static constexpr const char *kFusionNameEn    = "Cellular Fusion Core";
static constexpr const char *kFusionNameVi    = "Thi\xE1\xBA\xBFt B\xE1\xBB\x8B Dung H\xE1\xBB\xA3p T\xE1\xBA\xBF B\xC3\xA0o";
static constexpr const char *kFusionNameKor   = "\xEC\x84\xB8\xED\x8F\xAC \xEC\x9C\xB5\xED\x95\xA9 \xEC\xBD\x94\xEC\x96\xB4";
static constexpr const char *kFusionLoreEn    =
    "A titanium-sealed bio-symbiote core forged from Project M.A.X biomass. (Reusable Shield)";
static constexpr const char *kFusionSpecialEn =
    "<color=lime>[Cellular Symbiosis - Reusable]</color>\n"
    "- Equip in the <color=yellow>Shield slot</color> to fuse directly into <color=lime>Project M.A.X</color>.\n"
    "- Inherit M.A.X's <color=cyan>Max HP, 2000 DEF, 100% True DMG, Status Sheet & Mutation Buffs</color>.\n"
    "- Cast all <color=cyan>6 M.A.X Skills</color> natively from the HUD buttons (Slash, Abyssal Roar, Chaotic Flurry, Colossal Cleave, Devour, Super Leap).\n"
    "- Grants <color=lime>-50% Damage Taken</color> & <color=lime>+2.5% Max HP/s</color> regen.\n"
    "- <color=yellow>Unequip</color> anytime to cleanly separate back to human form.";
static constexpr const char *kFusionSpecialVi =
    "<color=lime>[Thi\xE1\xBA\xBFt B\xE1\xBB\x8B Dung H\xE1\xBB\xA3p T\xE1\xBA\xBF B\xC3\xA0o - T\xC3\xA1i S\xE1\xBB\xAD D\xE1\xBB\xA5ng]</color>\n"
    "- Trang b\xE1\xBB\x8B v\xC3\xA0o \xC3\xB4 <color=yellow>Khi\xC3\xAAn (Shield)</color> \xC4\x91\xE1\xBB\x83 dung h\xE1\xBB\xA3p tr\xE1\xBB\xB1" "c ti\xE1\xBA\xBFp v\xC3\xA0o <color=lime>Project M.A.X</color>.\n"
    "- K\xE1\xBA\xBF th\xE1\xBB\xAB" "a tr\xE1\xBB\x8Dn v\xE1\xBA\xB9n <color=cyan>M\xC3\xA1u t\xE1\xBB\x91i \xC4\x91" "a, 2000 Gi\xC3\xA1p VL/NT, 100% ST Chu\xE1\xBA\xA9n, B\xE1\xBA\xA3ng Ch\xE1\xBB\x89 S\xE1\xBB\x91 & Mutation Buff</color> c\xE1\xBB\xA7" "a M.A.X.\n"
    "- \xC4\x90i\xE1\xBB\x81u khi\xE1\xBB\x83n di chuy\xE1\xBB\x83n v\xC3\xA0 tung to\xC3\xA0n b\xE1\xBB\x99 <color=cyan>6 k\xE1\xBB\xB9 n\xC4\x83ng M.A.X</color> qua c\xC3\xA1" "c n\xC3\xBAt HUD trong tr\xE1\xBA\xADn.\n"
    "- Gi\xE1\xBA\xA3m <color=lime>50% s\xC3\xA1t th\xC6\xB0\xC6\xA1ng nh\xE1\xBA\xADn</color> & h\xE1\xBB\x93i <color=lime>2.5% M\xC3\xA1u t\xE1\xBB\x91i \xC4\x91" "a/gi\xC3\xA2y</color>.\n"
    "- <color=yellow>B\xE1\xBB\x8F trang b\xE1\xBB\x8B</color> b\xE1\xBA\xA5t c\xE1\xBB\xA9 l\xC3\xBA" "c n\xC3\xA0o \xC4\x91\xE1\xBB\x83 t\xC3\xA1" "ch kh\xE1\xBB\x8Fi M.A.X.";

static std::vector<std::shared_ptr<Il2CppObject>> gPins;
static std::vector<std::shared_ptr<Il2CppObject>> gHudPins;
static Il2CppObject *gTexCore = nullptr;
static Il2CppObject *gTexHudTile = nullptr;
static Il2CppObject *gTexSkills[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gFusionItemData = nullptr;
static bool gFusionItemRegistered = false;
static uintptr_t gLastRegisteredIdmPtr = 0;

static bool gFusionActive = false;
static std::atomic<bool> gFusionUiActive{false};
static uintptr_t gFusedPlayerPtr = 0;
static bool gMandoWasActiveBeforeFusion = false;
static bool gPendingSilentRefuse = false;
static float gHideGearSweepTimer = 0.0f;
static int gLastSyncedEvoLv = -1;
static float gLastSyncedDevourHp = -1.0f;
static uintptr_t gLastDetailInvItemPtr = 0;
static uintptr_t gActiveDetailInvPtr = 0;
static constexpr const char *kFusionOverlayChildName = "WS_MaxFusionIconOverlay";

struct SavedPlayerStats
{
    bool valid = false;
    uintptr_t puPtr = 0;
    float origMaxHp = 100.0f;
    float origPhyDef = 0.0f;
    float origEleDef = 0.0f;
    float origTrueDmgRatio = 0.0f;
    float origHunger = 0.0f;
    float origThirst = 0.0f;
    bool origThirstImmune = false;
    std::string origUnitName;
    bool origUnitNameSet = false;
    std::string origDisplayName;
};
static SavedPlayerStats gSavedStats;

struct AppliedBuffRef
{
    Il2CppObject *buffData = nullptr;
    std::shared_ptr<Il2CppObject> pin;
};
static std::vector<AppliedBuffRef> gAppliedFusionBuffs;

struct SavedSR
{
    Il2CppObject *sr = nullptr;
    std::shared_ptr<Il2CppObject> pin;
    bool origEnabled = true;
    MFColor origColor{1.0f, 1.0f, 1.0f, 1.0f};
};
static std::vector<SavedSR> gSavedPlayerSRs;

struct SavedHpBarScale
{
    Il2CppObject *tr = nullptr;
    ProjectMax::Vec3 origScale{1.0f, 1.0f, 1.0f};
    std::shared_ptr<Il2CppObject> pin;
};
static std::vector<SavedHpBarScale> gSavedPlayerHpBars;
static std::unordered_set<uintptr_t> gLoggedFusedHpBars;

struct HiddenHudEntry
{
    Il2CppObject *go = nullptr;
    std::shared_ptr<Il2CppObject> pin;
};
static std::vector<HiddenHudEntry> gHiddenNativeHud;

static Il2CppObject *gHudPanelGo = nullptr;
static Il2CppObject *gHudPanelParentGo = nullptr;
static Il2CppObject *gSkillBtns[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gSkillTiles[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gSkillCdShadeGo[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gSkillCdShadeTr[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gSkillCdTextGo[ProjectMax::kFusionSkillCount] = {nullptr};
static Il2CppObject *gSkillCdText[ProjectMax::kFusionSkillCount] = {nullptr};
static float gHudBtnSize = 108.0f;
static float gNativeRightScale = 1.0f;
static MFColor gNativeTileColor{0.78f, 0.78f, 0.76f, 0.50f};
static MFColor gNativeRoarColor{0.84f, 0.78f, 0.32f, 0.54f};
static std::string gLastCdStr[ProjectMax::kFusionSkillCount];
static float gDevourWarnFlashTimer = 0.0f;

static std::atomic<bool> gHooksInstalled{false};
using ButtonPointerClickFn = void (*)(void *, void *, const MethodInfo *);
using GiveName0Fn          = Il2CppString *(*)(void *, const MethodInfo *);
using Void0Fn              = void (*)(void *, const MethodInfo *);
using Void1Fn              = void (*)(void *, void *, const MethodInfo *);
using QueryItemFn          = Il2CppObject *(*)(void *, Il2CppString *, const MethodInfo *);
using GoToSceneFn          = void (*)(void *, Il2CppString *, bool, int32_t, const MethodInfo *);
using Str1Fn               = Il2CppString *(*)(void *, void *, const MethodInfo *);
using VoidFloat1Fn         = void (*)(void *, float, const MethodInfo *);

static std::atomic<ButtonPointerClickFn> gOrigBtnOnPointerClick{nullptr};
static std::atomic<GiveName0Fn>          gOrigItemGiveName0{nullptr};
static std::atomic<Void0Fn>              gOrigInvBtnCheck{nullptr};
static std::atomic<Void1Fn>              gOrigInvShowDetail{nullptr};
static std::atomic<Str1Fn>               gOrigInvSpeciality{nullptr};
static std::atomic<Void1Fn>              gOrigPcmInit{nullptr};
static std::atomic<Void0Fn>              gOrigPcmUpdate0{nullptr};
static std::atomic<Void1Fn>              gOrigPcmUpdate1{nullptr};
static std::atomic<Void0Fn>              gOrigPcmMyInfo{nullptr};
static std::atomic<Void0Fn>              gOrigIdmConstructDic{nullptr};
static std::atomic<QueryItemFn>          gOrigIdmQueryItem{nullptr};
static std::atomic<GoToSceneFn>          gOrigGoToScene{nullptr};
static std::atomic<VoidFloat1Fn>         gOrigUnitIncHunger{nullptr};
static std::atomic<VoidFloat1Fn>         gOrigUnitIncThirst{nullptr};
static std::atomic<Void0Fn>              gOrigUnitCombatHT{nullptr};
static std::atomic<Void0Fn>              gOrigUiUpdateHT{nullptr};
static std::atomic<Void0Fn>              gOrigUnitUpdateStat{nullptr};
static std::atomic<Void0Fn>              gOrigUiCheckSysMsg{nullptr};
static std::atomic<Void0Fn>              gOrigUiDisplayCurMsg{nullptr};
static std::atomic<Void0Fn>              gOrigSysOptProfileToUi{nullptr};
static std::atomic<Void0Fn>              gOrigSysOptSetPov{nullptr};
static thread_local bool                 gInFusionStatOp = false;
static float                             gPreSaveFusedCurHp = -1.0f;
static float                             gPreSaveFusedMaxHp = -1.0f;

struct SavedMailImgColor
{
    Il2CppObject *img = nullptr;
    std::shared_ptr<Il2CppObject> pin;
    MFColor origColor{1.0f, 1.0f, 1.0f, 1.0f};
    bool isBadgeLike = false;
};
static std::vector<SavedMailImgColor>    gSavedMailImgs;
static bool                              gMailBlinkActive = false;
static float                             gMailBlinkTime = 0.0f;
static constexpr float                   kExpandedPovSliderMax = 6.5f;

struct CtrlMethodHook { Void0Fn orig = nullptr; };
static constexpr int kMaxCtrlHooks = 12;
static CtrlMethodHook gCtrlHooks[kMaxCtrlHooks];
inline std::atomic<bool> gExternalSuppressControls{false};

// ============================================================
// Low-Level IL2CPP Helpers
// ============================================================
static inline bool Alive(Il2CppObject *obj)
{
    return Patch270129::IsUnityObjAlive(obj);
}

static inline Il2CppObject *GetGO(Il2CppObject *compOrGo)
{
    if (!Alive(compOrGo)) return nullptr;
    if (auto *go = InvokeMethod(compOrGo, "get_gameObject", nullptr, 0))
        return go;
    return compOrGo;
}

static inline Il2CppObject *GetTr(Il2CppObject *compOrGo)
{
    if (!Alive(compOrGo)) return nullptr;
    return InvokeMethod(compOrGo, "get_transform", nullptr, 0);
}

static inline void SetGOActive(Il2CppObject *go, bool v)
{
    if (!Alive(go)) return;
    void *a[1] = {&v};
    InvokeMethod(go, "SetActive", a, 1);
}

static inline bool IsGOActiveSelf(Il2CppObject *go)
{
    if (!Alive(go)) return false;
    auto *r = InvokeMethod(go, "get_activeSelf", nullptr, 0);
    return r ? Il2cpp::GetUnboxedValue<bool>(r) : false;
}

static inline bool IsGOActiveInHierarchy(Il2CppObject *go)
{
    if (!Alive(go)) return false;
    auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    return r ? Il2cpp::GetUnboxedValue<bool>(r) : false;
}

static inline Il2CppObject *CreateGO(const char *name)
{
    auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
    if (!goCls) return nullptr;
    auto *go = Il2cpp::NewObject(goCls);
    auto *ctor = go ? FindMethodNG(goCls, ".ctor", 1) : nullptr;
    if (!ctor) return nullptr;
    void *a[1] = {Il2cpp::NewString(name)};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, go, a, &exc);
    return exc ? nullptr : go;
}

static inline Il2CppObject *AddComp(Il2CppObject *go, Il2CppClass *cls)
{
    if (!Alive(go) || !cls) return nullptr;
    auto *t = Il2cpp::GetClassType(cls);
    auto *tobj = t ? Il2cpp::GetTypeObject(t) : nullptr;
    if (!tobj) return nullptr;
    void *a[1] = {tobj};
    return InvokeMethod(go, "AddComponent", a, 1);
}

static inline Il2CppObject *GetComp(Il2CppObject *go, Il2CppClass *cls)
{
    if (!Alive(go) || !cls) return nullptr;
    auto *t = Il2cpp::GetClassType(cls);
    auto *tobj = t ? Il2cpp::GetTypeObject(t) : nullptr;
    if (!tobj) return nullptr;
    void *a[1] = {tobj};
    return InvokeMethod(go, "GetComponent", a, 1);
}

static inline Il2CppClass *FindUiClass(const char *fullName)
{
    if (auto *c = FindClassSmart(fullName, "UnityEngine.UI.dll"))
        return c;
    return Il2cpp::FindClass(fullName);
}

static inline bool IsGameVietnamese()
{
    if (auto *tr = FindSingleton("Translator"); Alive(tr))
    {
        int32_t lang = 1;
        if (ReadValField<int32_t>(tr, "Current_Language", lang))
            return lang == 18;
    }
    return false;
}

static inline void WriteObj(Il2CppObject *inst, const char *fieldName, Il2CppObject *valObj)
{
    Patch270129::WriteObjField(inst, fieldName, valObj);
}

// RectTransform exact placement helper using ONLY non-stripped Unity methods
// (NEVER uses stripped set_offsetMin / set_offsetMax!)
static void SetRtExact(Il2CppObject *rt, float ax0, float ay0, float ax1, float ay1,
                       float px, float py, float posX, float posY, float szX, float szY)
{
    if (!Alive(rt)) return;
    MFVec2 a0{ax0, ay0}, a1{ax1, ay1}, piv{px, py}, pos{posX, posY}, sz{szX, szY};
    MFVec3 one{1.0f, 1.0f, 1.0f};
    void *va0[1] = {&a0}, *va1[1] = {&a1}, *vp[1] = {&piv}, *vpos[1] = {&pos}, *vsz[1] = {&sz}, *vs[1] = {&one};
    InvokeMethod(rt, "set_anchorMin", va0, 1);
    InvokeMethod(rt, "set_anchorMax", va1, 1);
    InvokeMethod(rt, "set_pivot", vp, 1);
    InvokeMethod(rt, "set_anchoredPosition", vpos, 1);
    InvokeMethod(rt, "set_sizeDelta", vsz, 1);
    InvokeMethod(rt, "set_localScale", vs, 1);
}

static Il2CppObject *CreateSmoothTextureFromPixels(Patch270129::P29Color32 *pixels, int w, int h)
{
    auto *texCls = Il2cpp::FindClass("UnityEngine.Texture2D");
    auto *col32Cls = Il2cpp::FindClass("UnityEngine.Color32");
    if (!texCls || !col32Cls || !pixels || w <= 0 || h <= 0)
        return nullptr;

    auto *tex = Il2cpp::NewObject(texCls);
    if (!tex) return nullptr;
    int fmt = 4; // TextureFormat.RGBA32
    bool mip = false;
    void *ctorArgs[4] = {&w, &h, &fmt, &mip};
    auto *ctor = FindMethodNG(texCls, ".ctor", 4);
    if (!ctor) return nullptr;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, tex, ctorArgs, &exc);
    if (exc) return nullptr;

    auto *arr = Il2cpp::ArrayNewGeneric<Patch270129::P29Color32>(col32Cls, static_cast<il2cpp_array_size_t>(w * h));
    if (!arr) return nullptr;
    std::memcpy(arr->data, pixels, static_cast<size_t>(w * h) * sizeof(Patch270129::P29Color32));
    void *setArgs[1] = {arr};
    InvokeMethod(tex, "SetPixels32", setArgs, 1);

    int fm = 1; // FilterMode.Bilinear (smooth anti-aliased scaling matching native move buttons)
    void *fmArgs[1] = {&fm};
    InvokeMethod(tex, "set_filterMode", fmArgs, 1);

    int wm = 1; // TextureWrapMode.Clamp (zero edge bleed)
    void *wmArgs[1] = {&wm};
    InvokeMethod(tex, "set_wrapMode", wmArgs, 1);

    bool uMip = false, noRead = false;
    void *apArgs[2] = {&uMip, &noRead};
    InvokeMethod(tex, "Apply", apArgs, 2);

    int hf = 61; // HideFlags.HideAndDontSave
    void *hfArgs[1] = {&hf};
    InvokeMethod(tex, "set_hideFlags", hfArgs, 1);

    gPins.push_back(Il2cpp::GC::RetainObject(tex));
    return tex;
}

static Il2CppObject *CreateSmoothRgba32Texture(const uint32_t *rgba, int w, int h)
{
    if (!rgba || w <= 0 || h <= 0) return nullptr;
    std::vector<Patch270129::P29Color32> px(static_cast<size_t>(w * h));
    for (int i = 0; i < w * h; ++i)
    {
        uint32_t v = rgba[i];
        px[i] = {
            static_cast<uint8_t>(v & 0xFFu),
            static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>((v >> 16) & 0xFFu),
            static_cast<uint8_t>((v >> 24) & 0xFFu)
        };
    }
    return CreateSmoothTextureFromPixels(px.data(), w, h);
}

static Il2CppObject *CreateSmoothAlphaIconTexture(const uint8_t *alpha, int w, int h,
                                                  uint8_t r, uint8_t g, uint8_t b)
{
    if (!alpha || w <= 0 || h <= 0) return nullptr;
    std::vector<Patch270129::P29Color32> px(static_cast<size_t>(w * h));
    for (int i = 0; i < w * h; ++i)
        px[i] = {r, g, b, alpha[i]};
    return CreateSmoothTextureFromPixels(px.data(), w, h);
}

static void EnsureTextures()
{
    if (Alive(gTexCore) && Alive(gTexHudTile) && Alive(gTexSkills[0]))
        return;

    if (!Alive(gTexCore))
    {
        if (auto *t = Patch270129::CreateRgba32Texture(kMaxFusionCoreIconRGBA, kMaxFusionIconW, kMaxFusionIconH))
        {
            gPins.push_back(Il2cpp::GC::RetainObject(t));
            gTexCore = t;
        }
    }
    if (!Alive(gTexHudTile))
        gTexHudTile = CreateSmoothRgba32Texture(kMaxHudTileRGBA, kMaxHudTileW, kMaxHudTileH);
    if (!Alive(gTexSkills[0])) gTexSkills[0] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_SlashAlpha,  kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
    if (!Alive(gTexSkills[1])) gTexSkills[1] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_RoarAlpha,   kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
    if (!Alive(gTexSkills[2])) gTexSkills[2] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_FlurryAlpha, kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
    if (!Alive(gTexSkills[3])) gTexSkills[3] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_CleaveAlpha, kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
    if (!Alive(gTexSkills[4])) gTexSkills[4] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_DevourAlpha, kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
    if (!Alive(gTexSkills[5])) gTexSkills[5] = CreateSmoothAlphaIconTexture(kMaxSkillIcon_LeapAlpha,   kMaxSkillIconW, kMaxSkillIconH, 0x2A, 0x2A, 0x2A);
}

// ============================================================
// Item Registration ("Cellular Fusion Core" - Reusable Trinket)
// ============================================================
static Il2CppObject *CreateEmptyGearBuffList(Il2CppObject *tpl, Il2CppObject *allItems)
{
    Il2CppObject *sampleList = tpl ? ReadObjField(tpl, "Gear_Buffs_To_Apply") : nullptr;
    if (!sampleList && allItems)
    {
        int n = ListGetCount(allItems);
        for (int i = 0; i < n; ++i)
        {
            auto *it = ListGetItem(allItems, i);
            if (!Alive(it)) continue;
            sampleList = ReadObjField(it, "Gear_Buffs_To_Apply");
            if (sampleList) break;
        }
    }
    auto *listCls = sampleList ? Il2cpp::GetObjectClass(sampleList) : nullptr;
    if (!listCls) return nullptr;
    auto *emptyList = Il2cpp::NewObject(listCls);
    if (!emptyList) return nullptr;
    if (auto *ctor = FindMethodNG(listCls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(ctor, emptyList, nullptr, &exc);
        if (exc) return nullptr;
    }
    gPins.push_back(Il2cpp::GC::RetainObject(emptyList));
    return emptyList;
}

static Il2CppObject *CreateClonedFusionCoreItemData(Il2CppObject *tpl, Il2CppObject *allItems)
{
    auto *cloned = Patch270129::InstantiateUnityObject(tpl);
    if (!cloned) return nullptr;

    WriteStrField(cloned, "ID", kFusionItemId);
    WriteStrField(cloned, "Unique_Identifier", kFusionItemId);
    WriteStrField(cloned, "Name", kFusionNameEn);
    WriteStrField(cloned, "Name_KOR", kFusionNameKor);
    WriteStrField(cloned, "Lore", kFusionLoreEn);
    WriteStrField(cloned, "Special_Detail", kFusionSpecialEn);
    WriteStrField(cloned, "Special_Detail_KOR", kFusionSpecialEn);

    WriteValField<int32_t>(cloned, "MyType", 8); // Shield
    WriteValField<float>(cloned, "Price", 250000.0f);
    WriteValField<int32_t>(cloned, "DropLevelCap", 999);
    WriteValField<bool>(cloned, "isQuestItem", false);
    WriteValField<bool>(cloned, "Stackable", false);
    WriteValField<bool>(cloned, "CAN_NOT_DROP", true);
    WriteValField<bool>(cloned, "Can_Be_Free", false);
    WriteValField<bool>(cloned, "Can_NotUse_InCombat", false);
    WriteValField<bool>(cloned, "isIAP", false);
    WriteValField<bool>(cloned, "OV_Color", false);
    WriteValField<bool>(cloned, "Outfit_OV_Color", false);
    WriteValField<bool>(cloned, "HideHead", false);
    WriteValField<bool>(cloned, "CustomSizeEnabled", false);
    WriteValField<float>(cloned, "CustomUnitSizeModifier", 0.0f);
    WriteValField<int32_t>(cloned, "RarityAlternator_Level", 0);
    WriteValField<int32_t>(cloned, "My_Armor_Typle", 0); // ArmorType.None (never inherit Heavy_Armor -65% speed)
    WriteValField<int32_t>(cloned, "DirectedClass", 0);
    WriteValField<bool>(cloned, "isHeavy", false);
    WriteValField<bool>(cloned, "is_EXTRA_Heavy", false);
    WriteValField<bool>(cloned, "isExtraHeavy", false);
    WriteValField<bool>(cloned, "HeavyButNoSpeed", false);
    WriteValField<bool>(cloned, "CanNotUse_Shield", false);
    WriteValField<bool>(cloned, "isWooden", false);
    WriteValField<bool>(cloned, "isGarbage", false);
    WriteValField<bool>(cloned, "isTribal", false);
    WriteValField<bool>(cloned, "isBigWoodenShield", false);
    WriteValField<bool>(cloned, "ScrapShield", false);
    WriteValField<bool>(cloned, "TataniumShield", false);
    WriteValField<bool>(cloned, "MedievalTowerShield", false);
    WriteValField<bool>(cloned, "IsEnergyShield", false);
    WriteValField<bool>(cloned, "isPotCover", false);
    WriteValField<float>(cloned, "DurabilityLost_PerShot", 0.0f);
    if (auto *emptyBuffList = CreateEmptyGearBuffList(tpl, allItems))
        WriteObj(cloned, "Gear_Buffs_To_Apply", emptyBuffList);
    WriteObj(cloned, "Shield_ExtraAttachment", nullptr);

    auto cloneStringData = [&](const char *fieldName, const std::string &en, const std::string &kor) {
        if (auto *orig = ReadObjField(tpl, fieldName))
        {
            if (auto *nsd = Patch270129::InstantiateUnityObject(orig))
            {
                Patch270129::SetStringDataTexts(nsd, en, kor);
                WriteStrField(nsd, "UniqueID", "");
                WriteValField<bool>(nsd, "Has_Special", false);
                WriteObj(cloned, fieldName, nsd);
                gPins.push_back(Il2cpp::GC::RetainObject(nsd));
            }
        }
    };
    cloneStringData("Item_Name", kFusionNameEn, kFusionNameKor);
    cloneStringData("Item_Lore", kFusionLoreEn, kFusionLoreEn);
    cloneStringData("Item_SpecialDetail", kFusionSpecialEn, kFusionSpecialEn);

    gPins.push_back(Il2cpp::GC::RetainObject(cloned));
    return cloned;
}

static bool EnsureFusionItemRegistered(bool forceDicSync = false, Il2CppObject *idmOverride = nullptr)
{
    auto *gm = GetGameManager();
    Il2CppObject *idm = Alive(idmOverride) ? idmOverride : (gm ? ReadObjField(gm, "MyIDM") : nullptr);
    if (!Alive(idm)) idm = FindSingleton("ItemDataManager");
    if (!Alive(idm)) return false;

    uintptr_t idmPtr = reinterpret_cast<uintptr_t>(idm);
    auto *dicFast = ReadObjField(idm, "ALL_Items_Dic");
    if (!forceDicSync && gFusionItemRegistered && Alive(gFusionItemData) &&
        gLastRegisteredIdmPtr == idmPtr &&
        ReadObjField(gFusionItemData, "Gear_Buffs_To_Apply") != nullptr)
    {
        bool dicOk = false;
        if (dicFast)
        {
            void *kArg[1] = {Il2cpp::NewString(kFusionItemId)};
            auto *hasRes = InvokeMethod(dicFast, "ContainsKey", kArg, 1);
            dicOk = hasRes ? Il2cpp::GetUnboxedValue<bool>(hasRes) : false;
        }
        if (dicOk)
            return true;
    }

    auto *allItems = ReadObjField(idm, "ALL_Items");
    auto *allItemDatas = ReadObjField(idm, "ALL_ItemDatas");
    Il2CppObject *srcList = (allItems && ListGetCount(allItems) > 0) ? allItems : allItemDatas;

    auto ensureDicAndLists = [&](Il2CppObject *idmObj, Il2CppObject *itemData) {
        if (!Alive(idmObj) || !Alive(itemData)) return;
        auto *aItems = ReadObjField(idmObj, "ALL_Items");
        auto *aDatas = ReadObjField(idmObj, "ALL_ItemDatas");
        Il2CppObject *sampleSrc = (aItems && ListGetCount(aItems) > 0) ? aItems : aDatas;
        if (!ReadObjField(itemData, "Gear_Buffs_To_Apply"))
        {
            if (auto *emptyBuffList = CreateEmptyGearBuffList(nullptr, sampleSrc))
                WriteObj(itemData, "Gear_Buffs_To_Apply", emptyBuffList);
        }
        WriteValField<int32_t>(itemData, "My_Armor_Typle", 0);
        WriteValField<int32_t>(itemData, "DirectedClass", 0);
        WriteValField<bool>(itemData, "isHeavy", false);
        WriteValField<bool>(itemData, "is_EXTRA_Heavy", false);
        WriteValField<bool>(itemData, "isExtraHeavy", false);
        WriteValField<bool>(itemData, "HeavyButNoSpeed", false);
        WriteValField<float>(itemData, "DurabilityLost_PerShot", 0.0f);
        auto ensureListContains = [&](Il2CppObject *lst) {
            if (!lst) return;
            int n = ListGetCount(lst);
            for (int i = 0; i < n; ++i)
            {
                auto *x = ListGetItem(lst, i);
                if (x == itemData || (Alive(x) && ReadStrField(x, "ID") == kFusionItemId))
                    return;
            }
            Patch270129::ListAddObj(lst, itemData);
        };
        ensureListContains(aItems);
        ensureListContains(aDatas);
        if (auto *dic = ReadObjField(idmObj, "ALL_Items_Dic"))
        {
            void *kArg[1] = {Il2cpp::NewString(kFusionItemId)};
            auto *hasRes = InvokeMethod(dic, "ContainsKey", kArg, 1);
            bool exists = hasRes ? Il2cpp::GetUnboxedValue<bool>(hasRes) : false;
            void *kvArgs[2] = {Il2cpp::NewString(kFusionItemId), itemData};
            InvokeMethod(dic, exists ? "set_Item" : "Add", kvArgs, 2);
        }
    };

    if (Alive(gFusionItemData))
    {
        ensureDicAndLists(idm, gFusionItemData);
        gLastRegisteredIdmPtr = idmPtr;
        gFusionItemRegistered = true;
        return true;
    }

    EnsureTextures();
    if (!srcList || ListGetCount(srcList) <= 0)
        return false;

    Il2CppObject *existing = nullptr;
    Il2CppObject *tplLightShield = nullptr;
    Il2CppObject *tplAnyShield = nullptr;
    int cnt = ListGetCount(srcList);
    for (int i = 0; i < cnt; ++i)
    {
        auto *it = ListGetItem(srcList, i);
        if (!Alive(it)) continue;
        if (ReadStrField(it, "ID") == kFusionItemId)
        {
            existing = it;
            break;
        }
        int32_t myType = 0;
        ReadValField<int32_t>(it, "MyType", myType);
        if (myType == 8 /*Shield*/)
        {
            auto *shSpr = ReadObjField(it, "Shield_Sprite");
            bool heavy = false, xHeavy = false, q = false, st = false;
            ReadValField<bool>(it, "isHeavy", heavy);
            ReadValField<bool>(it, "is_EXTRA_Heavy", xHeavy);
            ReadValField<bool>(it, "isQuestItem", q);
            ReadValField<bool>(it, "Stackable", st);
            if (!tplAnyShield && shSpr) tplAnyShield = it;
            if (!tplAnyShield) tplAnyShield = it;
            if (!tplLightShield && shSpr && !heavy && !xHeavy && !q && !st)
                tplLightShield = it;
        }
    }

    if (!existing)
    {
        Il2CppObject *tpl = tplLightShield ? tplLightShield : tplAnyShield;
        if (!tpl) return false;
        existing = CreateClonedFusionCoreItemData(tpl, srcList);
        if (!existing) return false;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "MaxFusion: Registered reusable Shield '%s' cloned from %s",
                            kFusionItemId, ReadStrField(tpl, "ID").c_str());
    }

    ensureDicAndLists(idm, existing);
    gFusionItemData = existing;
    gFusionItemRegistered = (gFusionItemData != nullptr);
    gLastRegisteredIdmPtr = idmPtr;
    return gFusionItemRegistered;
}

static bool IsFusionItemObj(Il2CppObject *itemObj)
{
    if (!itemObj) return false;
    auto *idObj = ReadObjField(itemObj, "MyItemData");
    if (!idObj) idObj = itemObj;
    return ReadStrField(idObj, "ID") == kFusionItemId;
}

static bool IsUnidentifiedItemObj(Il2CppObject *itemObj)
{
    if (!itemObj) return false;
    bool unid = false;
    ReadValField<bool>(itemObj, "Unidentified", unid);
    return unid;
}

static void SanitizeFusionCoreItemInstance(Il2CppObject *it)
{
    if (!it) return;
    if (Alive(gFusionItemData) && ReadObjField(it, "MyItemData") != gFusionItemData)
        WriteObj(it, "MyItemData", gFusionItemData);
    InvokeMethod(it, "ResetXTB", nullptr, 0);
    if (auto *px = ReadObjField(it, "MyPrefixs"))
        InvokeMethod(px, "Clear", nullptr, 0);
    WriteValField<int32_t>(it, "MyPrefixClass", 0);
    WriteValField<float>(it, "Physical_Defence", 0.0f);
    WriteValField<float>(it, "Elemental_Defence", 0.0f);
    WriteValField<float>(it, "Bonus_AttackSpeed", 0.0f);
    WriteValField<float>(it, "Bonus_MovementSpeed_Ratio", 0.0f);
    WriteValField<float>(it, "DodgeChance", 0.0f);
    WriteValField<float>(it, "Current_Armor_", 0.0f);
    WriteValField<float>(it, "Current_Durability", 100.0f);
    WriteValField<int32_t>(it, "Fixable_Count", 99);
}

static bool GiveFusionCoreToPlayer()
{
    if (!EnsureFusionItemRegistered() || !gFusionItemData)
        return false;
    auto *pu = GetPlayerUnit();
    if (!Alive(pu))
        return false;

    int count = 1;
    bool dispDbg = false, dispPop = true, noCraft = true;
    void *nullClip = nullptr;
    void *args[6] = {gFusionItemData, &count, &dispDbg, &dispPop, nullClip, &noCraft};
    InvokeMethod(pu, "AddItem_V2", args, 6);

    // Strip random donor Shield/XTB/prefix rolls & speed penalties cleanly
    if (auto *inv = ReadObjField(pu, "Inventory"))
    {
        int n = ListGetCount(inv);
        for (int i = n - 1; i >= 0; --i)
        {
            auto *it = ListGetItem(inv, i);
            if (!IsFusionItemObj(it)) continue;
            SanitizeFusionCoreItemInstance(it);
            break;
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MaxFusion: Granted 1x %s (clean ResetXTB+Sanitize) via Unit.AddItem_V2", kFusionItemId);
    return true;
}

// ============================================================
// Inventory Slot + Detail Image & Text Sync (Zero Icon Bleed)
// ============================================================
static void ApplyRawIconOverlayOnImage(Il2CppObject *imgComp, const char *childName, bool active)
{
    if (!Alive(imgComp) || !childName) return;
    auto *imgTr = GetTr(imgComp);
    if (!imgTr) return;

    auto isOverlayChildName = [&](const std::string &nm) -> bool {
        return nm == childName || nm == kFusionOverlayChildName || nm == "WS_MaxFusionDetailOverlay";
    };

    int cc = 0;
    if (auto *r = InvokeMethod(imgTr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);

    Il2CppObject *ovTr = nullptr;
    bool clearedAny = false;
    bool hasExternalOverlay = false;
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        auto *ch = InvokeMethod(imgTr, "GetChild", ia, 1);
        if (!Alive(ch)) continue;
        std::string nm = ReadUnityObjectName(ch);
        if (nm == "WS_TronVehicleIconOverlay")
        {
            if (auto *go = GetGO(ch); Alive(go) && IsGOActiveSelf(go))
                hasExternalOverlay = true;
            continue;
        }
        if (!isOverlayChildName(nm)) continue;

        if (active && !ovTr && nm == childName)
        {
            ovTr = ch;
            continue;
        }
        if (auto *go = GetGO(ch); Alive(go) && IsGOActiveSelf(go))
        {
            SetGOActive(go, false);
            clearedAny = true;
        }
    }

    if (!active)
    {
        if (hasExternalOverlay)
            return;
        bool needRestoreColor = clearedAny;
        if (!needRestoreColor)
        {
            if (auto *cb = InvokeMethod(imgComp, "get_color", nullptr, 0))
            {
                MFColor cur = Il2cpp::GetUnboxedValue<MFColor>(cb);
                if (cur.a < 0.05f)
                    needRestoreColor = true;
            }
        }
        if (needRestoreColor)
        {
            MFColor white{1.0f, 1.0f, 1.0f, 1.0f};
            void *ca[1] = {&white};
            InvokeMethod(imgComp, "set_color", ca, 1);
        }
        return;
    }

    EnsureTextures();
    if (!Alive(gTexCore)) return;

    auto *rawCls = FindUiClass("UnityEngine.UI.RawImage");
    if (!rawCls) return;

    Il2CppObject *ovGo = ovTr ? GetGO(ovTr) : nullptr;
    Il2CppObject *raw = nullptr;
    if (!ovGo)
    {
        ovGo = CreateGO(childName);
        if (!ovGo) return;
        ovTr = GetTr(ovGo);
        bool stay = false;
        void *pA[2] = {imgTr, &stay};
        InvokeMethod(ovTr, "SetParent", pA, 2);
        raw = AddComp(ovGo, rawCls);
        ovTr = GetTr(ovGo);
        if (raw)
        {
            bool ray = false;
            void *ra[1] = {&ray};
            InvokeMethod(raw, "set_raycastTarget", ra, 1);
        }
    }
    else
    {
        raw = GetComp(ovGo, rawCls);
    }

    if (ovTr && raw)
    {
        // Measure parent Image's real UI size cleanly (no stripped set_offsetMin/set_offsetMax!)
        MFVec2 parSz{84.0f, 84.0f};
        if (auto *rb = InvokeMethod(imgTr, "get_rect", nullptr, 0))
        {
            MFRect rc = Il2cpp::GetUnboxedValue<MFRect>(rb);
            if (rc.w >= 20.0f && rc.h >= 20.0f && rc.w <= 600.0f && rc.h <= 600.0f)
                parSz = {rc.w, rc.h};
        }
        else if (auto *sb = InvokeMethod(imgTr, "get_sizeDelta", nullptr, 0))
        {
            MFVec2 sd = Il2cpp::GetUnboxedValue<MFVec2>(sb);
            if (sd.x >= 20.0f && sd.y >= 20.0f && sd.x <= 600.0f && sd.y <= 600.0f)
                parSz = sd;
        }
        float side = std::min(parSz.x, parSz.y) * 0.88f;
        SetRtExact(ovTr, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f, side, side);

        void *ta[1] = {gTexCore};
        InvokeMethod(raw, "set_texture", ta, 1);
        MFColor white{1.0f, 1.0f, 1.0f, 1.0f};
        void *ca[1] = {&white};
        InvokeMethod(raw, "set_color", ca, 1);

        SetGOActive(ovGo, true);

        MFColor hidden{1.0f, 1.0f, 1.0f, 0.0f};
        void *ha[1] = {&hidden};
        InvokeMethod(imgComp, "set_color", ha, 1);
    }
}

static void SyncUiFusionIconOverlay(Il2CppObject *displayer, Il2CppObject *itemObj)
{
    if (!Alive(displayer)) return;
    auto *img = ReadObjField(displayer, "ItemImageDisplayer_Real");
    if (!Alive(img)) return;
    bool isFusion = !IsUnidentifiedItemObj(itemObj) && IsFusionItemObj(itemObj);
    ApplyRawIconOverlayOnImage(img, kFusionOverlayChildName, isFusion);
    if (isFusion)
    {
        if (auto *txtComp = ReadObjField(displayer, "ItemNameDisplay"); Alive(txtComp))
        {
            bool rt = true;
            void *ra[1] = {&rt};
            InvokeMethod(txtComp, "set_supportRichText", ra, 1);
            std::string lbl = std::string("<color=#73FF42>") + (IsGameVietnamese() ? kFusionNameVi : kFusionNameEn) + "</color>";
            void *ta[1] = {Il2cpp::NewString(lbl.c_str())};
            InvokeMethod(txtComp, "set_text", ta, 1);
        }
    }
}

static std::string BuildFusionDetailPanelString(Il2CppObject *item)
{
    int32_t lv = 1;
    if (auto *id = ReadObjField(item, "MyItemData"))
        ReadValField<int32_t>(item, "Item_Level", lv);
    if (auto *pu = GetPlayerUnit(); Alive(pu))
    {
        if (auto *pud = ReadObjField(pu, "MyUnitData"))
            ReadValField<int32_t>(pud, "Level", lv);
    }
    bool vi = IsGameVietnamese();
    float maxHp = ProjectMax::GetTargetMaxHp();
    float dmg   = ProjectMax::GetTargetBaseTrueDmg();
    char hdr[512];
    if (vi)
    {
        std::snprintf(hdr, sizeof(hdr),
                      "- C\xE1\xBA\xA5p \xC4\x91\xE1\xBB\x99: %d\n"
                      "- Gi\xC3\xA1 tr\xE1\xBB\x8B: <color=yellow>250,000</color>\n\n"
                      "----------------------\n"
                      "<color=#73FF42>M\xC3\xA1u t\xE1\xBB\x91i \xC4\x91\x61 M.A.X:</color> %.0f\n"
                      "<color=#73FF42>Gi\xC3\xA1p VL / NT:</color> +2,000 / +2,000\n"
                      "<color=#73FF42>S\xC3\xA1t th\xC6\xB0\xC6\xA1ng chu\xE1\xBA\xA9n:</color> %.0f (100%%)\n"
                      "<color=#73FF42>C\xE1\xBA\xA5p ti\xE1\xBA\xBFn h\xC3\xB3" "a M.A.X:</color> +%d (%zu Mutation)\n"
                      "----------------------\n\n",
                      lv, maxHp, dmg, ProjectMax::gSave.evoLevel, ProjectMax::gSave.mutationBuffIds.size());
        return std::string(hdr) + kFusionSpecialVi;
    }
    else
    {
        std::snprintf(hdr, sizeof(hdr),
                      "- Level: %d\n"
                      "- Price: <color=yellow>250,000</color>\n\n"
                      "----------------------\n"
                      "<color=#73FF42>M.A.X Max HP:</color> %.0f\n"
                      "<color=#73FF42>Physical / Ele DEF:</color> +2,000 / +2,000\n"
                      "<color=#73FF42>M.A.X True DMG:</color> %.0f (100%%)\n"
                      "<color=#73FF42>M.A.X Evolution:</color> Lv +%d (%zu Mutations)\n"
                      "----------------------\n\n",
                      lv, maxHp, dmg, ProjectMax::gSave.evoLevel, ProjectMax::gSave.mutationBuffIds.size());
        return std::string(hdr) + kFusionSpecialEn;
    }
}

static void ApplyInventoryDetailOverlayForInv(Il2CppObject *inv, Il2CppObject *explicitDisplayer)
{
    if (!Alive(inv)) return;
    auto *selDisp = Alive(explicitDisplayer) ? explicitDisplayer : ReadObjField(inv, "Currently_Selected_ID");
    Il2CppObject *selItem = nullptr;
    if (Alive(selDisp) && (Alive(explicitDisplayer) || IsGOActiveInHierarchy(GetGO(selDisp))))
        selItem = ReadObjField(selDisp, "Displayed_Item");
    if (!selItem)
        selItem = ReadObjField(inv, "Current_Focused_Item");

    bool matched = !IsUnidentifiedItemObj(selItem) && IsFusionItemObj(selItem);
    auto *detailImg = ReadObjField(inv, "ItemImageDisplayer");
    auto *myIid = ReadObjField(inv, "MyIID");
    auto *iidImg = Alive(myIid) ? ReadObjField(myIid, "ItemImageDisplayer_Real") : nullptr;

    if (Alive(iidImg))
    {
        if (Alive(detailImg))
            ApplyRawIconOverlayOnImage(detailImg, kFusionOverlayChildName, false);
        ApplyRawIconOverlayOnImage(iidImg, kFusionOverlayChildName, matched);
    }
    else if (Alive(detailImg))
    {
        ApplyRawIconOverlayOnImage(detailImg, kFusionOverlayChildName, matched);
    }
}

static void ClearInventoryDetailOverlayForInv(Il2CppObject *inv)
{
    if (!Alive(inv)) return;
    if (auto *detailImg = ReadObjField(inv, "ItemImageDisplayer"); Alive(detailImg))
        ApplyRawIconOverlayOnImage(detailImg, kFusionOverlayChildName, false);
    if (auto *myIid = ReadObjField(inv, "MyIID"); Alive(myIid))
    {
        if (auto *iidImg = ReadObjField(myIid, "ItemImageDisplayer_Real"); Alive(iidImg))
            ApplyRawIconOverlayOnImage(iidImg, kFusionOverlayChildName, false);
    }
}

static void SyncInventoryDetailPanelVisuals()
{
    auto *ui = FindSingleton("UIManager");
    auto *myInv = Alive(ui) ? ReadObjField(ui, "MyInv") : nullptr;
    auto *commonInv = Alive(ui) ? ReadObjField(ui, "Inventory_Common") : nullptr;
    auto *invGo = Alive(ui) ? ReadObjField(ui, "Inventory_GameObject") : nullptr;
    if (!Alive(ui) || !Alive(invGo) || !IsGOActiveInHierarchy(invGo))
    {
        ClearInventoryDetailOverlayForInv(myInv);
        if (commonInv != myInv)
            ClearInventoryDetailOverlayForInv(commonInv);
        gLastDetailInvItemPtr = 0;
        gActiveDetailInvPtr = 0;
        return;
    }

    bool myAct = Alive(myInv) && IsGOActiveInHierarchy(GetGO(myInv));
    bool comAct = Alive(commonInv) && IsGOActiveInHierarchy(GetGO(commonInv));

    auto syncOneInventory = [&](Il2CppObject *inv, bool isPrimaryPanel) {
        if (!Alive(inv) || !isPrimaryPanel)
        {
            ClearInventoryDetailOverlayForInv(inv);
            return;
        }
        auto *selDisp = ReadObjField(inv, "Currently_Selected_ID");
        Il2CppObject *selItem = nullptr;
        if (Alive(selDisp) && IsGOActiveInHierarchy(GetGO(selDisp)))
            selItem = ReadObjField(selDisp, "Displayed_Item");
        if (!selItem)
            selItem = ReadObjField(inv, "Current_Focused_Item");

        bool matched = !IsUnidentifiedItemObj(selItem) && IsFusionItemObj(selItem);
        ApplyInventoryDetailOverlayForInv(inv, selDisp);

        uintptr_t curPtr = matched ? reinterpret_cast<uintptr_t>(selItem) : 0;
        if (matched)
        {
            bool needWrite = (curPtr != gLastDetailInvItemPtr);
            if (!needWrite)
            {
                if (auto *ddDetail = ReadObjField(inv, "DD_Item_Detail"); Alive(ddDetail))
                {
                    std::string curTxt;
                    if (auto *to = InvokeMethod(ddDetail, "get_text", nullptr, 0))
                        curTxt = reinterpret_cast<Il2CppString *>(to)->to_string();
                    if (curTxt.find("Project M.A.X") == std::string::npos)
                        needWrite = true;
                }
            }
            if (needWrite)
            {
                SanitizeFusionCoreItemInstance(selItem);
                if (auto *ddName = ReadObjField(inv, "DD_Item_Name"); Alive(ddName))
                {
                    bool rt = true;
                    void *ra[1] = {&rt};
                    InvokeMethod(ddName, "set_supportRichText", ra, 1);
                    std::string richTitle = std::string("<color=#73FF42>") +
                        (IsGameVietnamese() ? kFusionNameVi : kFusionNameEn) + "</color>";
                    void *na[1] = {Il2cpp::NewString(richTitle.c_str())};
                    InvokeMethod(ddName, "set_text", na, 1);
                }
                if (auto *ddDetail = ReadObjField(inv, "DD_Item_Detail"); Alive(ddDetail))
                {
                    bool rt = true;
                    void *ra[1] = {&rt};
                    InvokeMethod(ddDetail, "set_supportRichText", ra, 1);
                    std::string fullDetail = BuildFusionDetailPanelString(selItem);
                    void *ta[1] = {Il2cpp::NewString(fullDetail.c_str())};
                    InvokeMethod(ddDetail, "set_text", ta, 1);
                }
            }
        }
        gLastDetailInvItemPtr = curPtr;
    };

    Il2CppObject *targetInv = nullptr;
    if (gActiveDetailInvPtr != 0)
    {
        if (Alive(commonInv) && reinterpret_cast<uintptr_t>(commonInv) == gActiveDetailInvPtr && comAct)
            targetInv = commonInv;
        else if (Alive(myInv) && reinterpret_cast<uintptr_t>(myInv) == gActiveDetailInvPtr && myAct)
            targetInv = myInv;
    }
    if (!targetInv)
    {
        if (comAct && commonInv != myInv)
            targetInv = commonInv;
        else if (myAct)
            targetInv = myInv;
        else if (comAct)
            targetInv = commonInv;
    }

    if (commonInv != myInv)
    {
        if (targetInv == commonInv)
        {
            ClearInventoryDetailOverlayForInv(myInv);
            syncOneInventory(commonInv, true);
        }
        else if (targetInv == myInv)
        {
            ClearInventoryDetailOverlayForInv(commonInv);
            syncOneInventory(myInv, true);
        }
        else
        {
            ClearInventoryDetailOverlayForInv(myInv);
            ClearInventoryDetailOverlayForInv(commonInv);
            gLastDetailInvItemPtr = 0;
        }
    }
    else
    {
        syncOneInventory(myInv, myAct);
        if (!myAct) gLastDetailInvItemPtr = 0;
    }
}

// ============================================================
// Fusion Equip Check & Reversible Player Stats + Mutation Buffs
// ============================================================
static bool IsFusionCoreEquipped(Il2CppObject *pu)
{
    if (!Alive(pu)) return false;

    int st = 0;
    ReadValField<int>(pu, "CurrentState", st);
    if (st == 6 /*Death*/) return false;

    if (auto *ud = ReadObjField(pu, "MyUnitData"))
    {
        bool alive = true;
        float hp = 0.0f;
        ReadValField<bool>(ud, "Alive", alive);
        ReadValField<float>(ud, "Current_HP", hp);
        if (!alive || hp <= 0.0f)
            return false;
    }

    if (auto *sh = ReadObjField(pu, "Shield"); IsFusionItemObj(sh))
    {
        WriteValField<float>(sh, "Current_Durability", 100.0f);
        return true;
    }

    if (auto *inv = ReadObjField(pu, "Inventory"))
    {
        int cnt = ListGetCount(inv);
        for (int i = 0; i < cnt; ++i)
        {
            auto *it = ListGetItem(inv, i);
            if (!IsFusionItemObj(it)) continue;
            int32_t eqSlot = 0;
            ReadValField<int32_t>(it, "Equiped_Slot", eqSlot);
            if (eqSlot == 9 /*EquipedSlot.Shield*/)
            {
                WriteValField<float>(it, "Current_Durability", 100.0f);
                return true;
            }
        }
    }
    return false;
}

static uintptr_t gLastMigratedPlayerPtr = 0;
static void MigrateLegacyTrinketFusionCore(Il2CppObject *pu)
{
    if (!Alive(pu)) return;
    uintptr_t p = reinterpret_cast<uintptr_t>(pu);
    if (gLastMigratedPlayerPtr == p) return;
    gLastMigratedPlayerPtr = p;

    bool changed = false;
    const char *kTrinketSlots[3] = {"Trinket1", "Trinket2", "Trinket3"};
    for (const char *sn : kTrinketSlots)
    {
        auto *trItem = ReadObjField(pu, sn);
        if (IsFusionItemObj(trItem))
        {
            WriteObj(pu, sn, nullptr);
            if (Alive(gFusionItemData))
                WriteObj(trItem, "MyItemData", gFusionItemData);
            if (!ReadObjField(pu, "Shield"))
            {
                WriteValField<int32_t>(trItem, "Equiped_Slot", 9);
                WriteObj(pu, "Shield", trItem);
            }
            else
            {
                WriteValField<int32_t>(trItem, "Equiped_Slot", 0);
            }
            changed = true;
        }
    }

    if (auto *inv = ReadObjField(pu, "Inventory"))
    {
        int cnt = ListGetCount(inv);
        for (int i = 0; i < cnt; ++i)
        {
            auto *it = ListGetItem(inv, i);
            if (!IsFusionItemObj(it)) continue;
            SanitizeFusionCoreItemInstance(it);

            int32_t eqSlot = 0;
            ReadValField<int32_t>(it, "Equiped_Slot", eqSlot);
            if (eqSlot == 5 || eqSlot == 6 || eqSlot == 7 /*legacy Trinket1/2/3*/)
            {
                if (!ReadObjField(pu, "Shield"))
                {
                    WriteValField<int32_t>(it, "Equiped_Slot", 9);
                    WriteObj(pu, "Shield", it);
                }
                else
                {
                    WriteValField<int32_t>(it, "Equiped_Slot", 0);
                }
                changed = true;
            }
        }
    }

    if (changed)
    {
        InvokeMethod(pu, "EquipGear", nullptr, 0);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "MaxFusion: Migrated legacy Trinket Fusion Core cleanly to Shield slot");
    }
}

static void RemoveOneBuffFromUnit(Il2CppObject *pu, Il2CppObject *buffData)
{
    if (!Alive(pu) || !Alive(buffData)) return;
    auto *uCls = Il2cpp::GetObjectClass(pu);
    if (uCls)
    {
        if (auto *rm1 = FindMethodNG(uCls, "RemoveBuff", 1); rm1 && rm1->methodPointer)
        {
            auto *pt = Il2cpp::GetMethodParam(rm1, 0);
            const char *p0Type = pt ? Il2cpp::GetTypeName(pt) : nullptr;
            if (p0Type && (std::strstr(p0Type, "Buff_Use") != nullptr || std::strstr(p0Type, "BuffUse") != nullptr))
            {
                if (auto *buffs = ReadObjField(pu, "Buffs"))
                {
                    int n = ListGetCount(buffs);
                    for (int i = n - 1; i >= 0; --i)
                    {
                        auto *bu = ListGetItem(buffs, i);
                        if (!bu) continue;
                        if (ReadObjField(bu, "BuffData") == buffData)
                        {
                            void *a[1] = {bu};
                            Il2CppException *exc = nullptr;
                            Il2cpp::RuntimeInvoke(rm1, pu, a, &exc);
                        }
                    }
                }
            }
        }
        if (auto *rmType = FindMethodNG(uCls, "RemoveBuff_Type", 1); rmType && rmType->methodPointer)
        {
            void *a[1] = {buffData};
            Il2CppException *exc = nullptr;
            Il2cpp::RuntimeInvoke(rmType, pu, a, &exc);
        }
    }

    if (auto *buffs = ReadObjField(pu, "Buffs"))
    {
        int n = ListGetCount(buffs);
        for (int i = n - 1; i >= 0; --i)
        {
            auto *bu = ListGetItem(buffs, i);
            if (bu && ReadObjField(bu, "BuffData") == buffData)
                ListRemoveAt(buffs, i);
        }
    }
    if (auto *cm = ReadObjField(pu, "Current_MutationBuffs"))
        ListRemoveObj(cm, buffData);
}

static void CapturePlayerBaseStats(Il2CppObject *pu)
{
    if (!Alive(pu)) return;
    gSavedStats = SavedPlayerStats{};
    gSavedStats.puPtr = reinterpret_cast<uintptr_t>(pu);
    if (auto *ud = ReadObjField(pu, "MyUnitData"))
    {
        ReadValField<float>(ud, "Origin_Max_HP", gSavedStats.origMaxHp);
        ReadValField<float>(ud, "Origin_PhysicalDefence", gSavedStats.origPhyDef);
        ReadValField<float>(ud, "Origin_ElementalDefence", gSavedStats.origEleDef);
        ReadValField<float>(ud, "Origin_TrueDamageRatio", gSavedStats.origTrueDmgRatio);
        ReadValField<float>(ud, "Current_Hunger", gSavedStats.origHunger);
        ReadValField<float>(ud, "Current_Thirst", gSavedStats.origThirst);
        gSavedStats.origUnitName = ReadStrField(ud, "UnitName");
        ReadValField<bool>(ud, "UnitNameAlreadySet", gSavedStats.origUnitNameSet);
    }
    ReadValField<bool>(pu, "ThirstEmmune", gSavedStats.origThirstImmune);
    if (auto *nameTxt = ReadObjField(pu, "PlayerNameDisplayer"); Alive(nameTxt))
    {
        if (auto *r = InvokeMethod(nameTxt, "get_text", nullptr, 0))
            gSavedStats.origDisplayName = reinterpret_cast<Il2CppString *>(r)->to_string();
    }
    gSavedStats.valid = true;
}

static void EnforceFusionHungerThirstFrozen(Il2CppObject *pu, bool sweepBuffs)
{
    if (!Alive(pu)) return;
    if (auto *ud = ReadObjField(pu, "MyUnitData"))
    {
        WriteValField<float>(ud, "Current_Hunger", 0.0f);
        WriteValField<float>(ud, "Current_Thirst", 0.0f);
    }

    bool wasHungry = false, wasThirsty = false;
    ReadValField<bool>(pu, "Hungry", wasHungry);
    ReadValField<bool>(pu, "Thirsty", wasThirsty);
    WriteValField<bool>(pu, "Hungry", false);
    WriteValField<bool>(pu, "Thirsty", false);
    WriteValField<bool>(pu, "ThirstEmmune", true);

    if (sweepBuffs || wasHungry || wasThirsty)
    {
        if (auto *bm = FindSingleton("BuffManager"); Alive(bm))
        {
            if (auto *hb = ReadObjField(bm, "Hunger_Debuff"); Alive(hb))
                RemoveOneBuffFromUnit(pu, hb);
            if (auto *tb = ReadObjField(bm, "Thirst_Debuff"); Alive(tb))
                RemoveOneBuffFromUnit(pu, tb);
        }
    }

    if (auto *ui = FindSingleton("UIManager"); Alive(ui))
    {
        if (auto *hob = ReadObjField(ui, "Hungry_OB"); Alive(hob) && IsGOActiveSelf(hob))
            SetGOActive(hob, false);
        if (auto *tob = ReadObjField(ui, "Thirst_OB"); Alive(tob) && IsGOActiveSelf(tob))
            SetGOActive(tob, false);
    }
}

static void ApplyMaxStatsToPlayer(Il2CppObject *pu)
{
    if (!Alive(pu)) return;
    auto *ud = ReadObjField(pu, "MyUnitData");
    if (!ud) return;

    float oldMax = 1.0f, oldCur = 1.0f;
    ReadValField<float>(pu, "Current_Max_HP", oldMax);
    ReadValField<float>(ud, "Current_HP", oldCur);
    float hpFrac = (oldMax > 1.0f) ? std::clamp(oldCur / oldMax, 0.05f, 1.0f) : 1.0f;

    float targetHp = ProjectMax::GetTargetMaxHp();
    std::string richName = ProjectMax::BuildDisplayNameRich();

    WriteValField<float>(ud, "Origin_Max_HP", targetHp);
    WriteValField<float>(ud, "Origin_PhysicalDefence", 2000.0f);
    WriteValField<float>(ud, "Origin_ElementalDefence", 2000.0f);
    WriteValField<float>(ud, "Origin_TrueDamageRatio", 1.0f);
    WriteStrField(ud, "UnitName", richName);
    WriteValField<bool>(ud, "UnitNameAlreadySet", true);

    // Apply unlocked permanent Mutation Buffs without adding to Perma_Buffz
    if (auto *bm = FindSingleton("BuffManager"); Alive(bm))
    {
        for (const auto &bid : ProjectMax::gSave.mutationBuffIds)
        {
            if (bid.empty()) continue;
            void *qA[1] = {Il2cpp::NewString(bid.c_str())};
            Il2CppObject *buffObj = InvokeMethod(bm, "QueryThisMutationBuff", qA, 1);
            if (!buffObj)
            {
                if (auto *hm = ReadObjField(bm, "Hideous_Mutations"))
                {
                    int n = ListGetCount(hm);
                    for (int i = 0; i < n; ++i)
                    {
                        auto *b = ListGetItem(hm, i);
                        if (b && ReadUnityObjectName(b) == bid) { buffObj = b; break; }
                    }
                }
            }
            if (!Alive(buffObj)) continue;

            bool dup = false;
            for (const auto &ab : gAppliedFusionBuffs)
                if (ab.buffData == buffObj) { dup = true; break; }
            if (!dup)
            {
                WriteValField<bool>(buffObj, "Infinite_Duration", true);
                if (auto *cm = ReadObjField(pu, "Current_MutationBuffs"))
                    Patch270129::ListAddObj(cm, buffObj);
                void *aArgs[2] = {buffObj, pu};
                InvokeMethod(pu, "AddBuff", aArgs, 2);
                gAppliedFusionBuffs.push_back({buffObj, Il2cpp::GC::RetainObject(buffObj)});
            }
        }
    }

    gInFusionStatOp = true;
    InvokeMethod(pu, "UpdateStat", nullptr, 0);
    gInFusionStatOp = false;

    float newMax = targetHp;
    ReadValField<float>(pu, "Current_Max_HP", newMax);
    if (newMax < targetHp) newMax = targetHp;
    float newHp = std::clamp(newMax * hpFrac, 1.0f, newMax);
    WriteValField<float>(ud, "Current_HP", newHp);

    if (auto *ui = FindSingleton("UIManager"); Alive(ui))
        InvokeMethod(ui, "Update_Players_HP", nullptr, 0);

    if (auto *nameTxt = ReadObjField(pu, "PlayerNameDisplayer"); Alive(nameTxt))
    {
        bool rt = true;
        void *rta[1] = {&rt};
        InvokeMethod(nameTxt, "set_supportRichText", rta, 1);
        void *ta[1] = {Il2cpp::NewString(richName.c_str())};
        InvokeMethod(nameTxt, "set_text", ta, 1);
    }

    gLastSyncedEvoLv = ProjectMax::gSave.evoLevel;
    gLastSyncedDevourHp = ProjectMax::gSave.devouredMaxHp;
}

static void OnFusionDevourSync(Il2CppObject *pu, float addedMaxHp, float healAmt)
{
    (void)addedMaxHp;
    (void)healAmt;
    gLastSyncedEvoLv = ProjectMax::gSave.evoLevel;
    gLastSyncedDevourHp = ProjectMax::gSave.devouredMaxHp;
    if (Alive(pu))
    {
        if (auto *nameTxt = ReadObjField(pu, "PlayerNameDisplayer"); Alive(nameTxt))
        {
            std::string richName = ProjectMax::BuildDisplayNameRich();
            bool rt = true;
            void *rta[1] = {&rt};
            InvokeMethod(nameTxt, "set_supportRichText", rta, 1);
            void *ta[1] = {Il2cpp::NewString(richName.c_str())};
            InvokeMethod(nameTxt, "set_text", ta, 1);
        }
    }
}

static void RestorePlayerStatsFromSaved(Il2CppObject *pu, bool skipUiUpdate = false)
{
    float hpFrac = 1.0f;
    if (Alive(pu))
    {
        float fusedMax = 1.0f, fusedCur = 1.0f;
        ReadValField<float>(pu, "Current_Max_HP", fusedMax);
        if (auto *udPre = ReadObjField(pu, "MyUnitData"))
            ReadValField<float>(udPre, "Current_HP", fusedCur);
        if (fusedMax > 1.0f)
            hpFrac = std::clamp(fusedCur / fusedMax, 0.05f, 1.0f);
    }

    for (const auto &ab : gAppliedFusionBuffs)
        RemoveOneBuffFromUnit(pu, ab.buffData);
    gAppliedFusionBuffs.clear();

    if (!Alive(pu) || !gSavedStats.valid || gSavedStats.puPtr != reinterpret_cast<uintptr_t>(pu))
    {
        gSavedStats = SavedPlayerStats{};
        gPreSaveFusedCurHp = -1.0f;
        gPreSaveFusedMaxHp = -1.0f;
        return;
    }

    if (auto *ud = ReadObjField(pu, "MyUnitData"))
    {
        WriteValField<float>(ud, "Origin_Max_HP", gSavedStats.origMaxHp);
        WriteValField<float>(ud, "Origin_PhysicalDefence", gSavedStats.origPhyDef);
        WriteValField<float>(ud, "Origin_ElementalDefence", gSavedStats.origEleDef);
        WriteValField<float>(ud, "Origin_TrueDamageRatio", gSavedStats.origTrueDmgRatio);
        WriteValField<float>(ud, "Current_Hunger", gSavedStats.origHunger);
        WriteValField<float>(ud, "Current_Thirst", gSavedStats.origThirst);
        WriteStrField(ud, "UnitName", gSavedStats.origUnitName);
        WriteValField<bool>(ud, "UnitNameAlreadySet", gSavedStats.origUnitNameSet);
        WriteValField<bool>(pu, "ThirstEmmune", gSavedStats.origThirstImmune);

        gInFusionStatOp = true;
        InvokeMethod(pu, "UpdateStat", nullptr, 0);
        gInFusionStatOp = false;

        float restoredMax = gSavedStats.origMaxHp;
        ReadValField<float>(pu, "Current_Max_HP", restoredMax);
        if (restoredMax < 1.0f) restoredMax = std::max(1.0f, gSavedStats.origMaxHp);
        WriteValField<float>(ud, "Current_HP", std::clamp(restoredMax * hpFrac, 1.0f, restoredMax));
    }

    if (!skipUiUpdate)
    {
        if (auto *ui = FindSingleton("UIManager"); Alive(ui))
        {
            InvokeMethod(ui, "Update_Players_HP", nullptr, 0);
            InvokeMethod(ui, "UpdateHungerThristStatus", nullptr, 0);
        }
    }

    if (auto *nameTxt = ReadObjField(pu, "PlayerNameDisplayer"); Alive(nameTxt))
    {
        if (!gSavedStats.origDisplayName.empty())
        {
            void *ta[1] = {Il2cpp::NewString(gSavedStats.origDisplayName.c_str())};
            InvokeMethod(nameTxt, "set_text", ta, 1);
        }
    }
    gSavedStats = SavedPlayerStats{};
    gPreSaveFusedCurHp = -1.0f;
    gPreSaveFusedMaxHp = -1.0f;
}

// ============================================================
// M.A.X Full Native Status Sheet Preparation & Companion Suppression
// ============================================================
static void PrepareMaxUnitForStatusSheet(Il2CppObject *pu)
{
    auto *mando = ProjectMax::gPMaxUnit;
    if (!Alive(mando)) return;

    float hpFrac = 1.0f;
    if (Alive(pu))
    {
        float pMax = 1.0f, pCur = 1.0f;
        ReadValField<float>(pu, "Current_Max_HP", pMax);
        if (auto *pud = ReadObjField(pu, "MyUnitData"))
            ReadValField<float>(pud, "Current_HP", pCur);
        if (pMax > 1.0f) hpFrac = std::clamp(pCur / pMax, 0.01f, 1.0f);
    }

    ProjectMax::ApplyStatsAndName(mando, false);
    if (auto *mud = ReadObjField(mando, "MyUnitData"))
    {
        float mMax = ProjectMax::GetTargetMaxHp();
        ReadValField<float>(mando, "Current_Max_HP", mMax);
        if (mMax < 1.0f) mMax = ProjectMax::GetTargetMaxHp();
        WriteValField<float>(mud, "Current_HP", std::clamp(mMax * hpFrac, 1.0f, mMax));
    }

    if (auto *mGo = GetGO(mando); Alive(mGo) && IsGOActiveSelf(mGo))
        SetGOActive(mGo, false);
    if (auto *hb1 = ReadObjField(mando, "Ally_HPBar_GO"); Alive(hb1))
        SetGOActive(GetGO(hb1), false);
    if (auto *hb2 = ReadObjField(mando, "MyHPBar"); Alive(hb2))
        SetGOActive(GetGO(hb2), false);
}

static void EnforceCompanionMaxHidden(Il2CppObject *gm, Il2CppObject *mando)
{
    auto hideOne = [&](Il2CppObject *u) {
        if (!Alive(u)) return;
        if (auto *go = GetGO(u); Alive(go) && IsGOActiveSelf(go))
        {
            if (u == mando) gMandoWasActiveBeforeFusion = true;
            SetGOActive(go, false);
        }
        if (auto *hb1 = ReadObjField(u, "Ally_HPBar_GO"); Alive(hb1))
            SetGOActive(GetGO(hb1), false);
        if (auto *hb2 = ReadObjField(u, "MyHPBar"); Alive(hb2))
            SetGOActive(GetGO(hb2), false);
    };

    hideOne(mando);
    if (Alive(gm))
    {
        if (auto *comps = ReadObjField(gm, "Companions"))
        {
            int n = ListGetCount(comps);
            for (int i = 0; i < n; ++i)
            {
                auto *u = ListGetItem(comps, i);
                if (!Alive(u)) continue;
                if (auto *ud = ReadObjField(u, "MyUnitData"))
                {
                    if (ReadStrField(ud, "Unique_ID") == ProjectMax::kProjectMaxUniqueId)
                        hideOne(u);
                }
            }
        }
    }
}

// ============================================================
// Reversible Player SpriteRenderer Hiding
// ============================================================
static void HidePlayerSRsRecursive(Il2CppObject *tr, Il2CppClass *srCls, std::unordered_set<uintptr_t> &seenSet)
{
    if (!Alive(tr) || !srCls) return;
    std::string nm = ReadUnityObjectName(tr);
    if (nm.rfind("PMax_", 0) == 0 ||
        nm == "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90" ||
        nm.find("Canvas") != std::string::npos ||
        nm.find("HPBar") != std::string::npos)
    {
        return;
    }

    if (nm == "WS29_PredatorWorld")
    {
        if (auto *wGo = GetGO(tr)) SetGOActive(wGo, false);
        return;
    }

    if (auto *go = GetGO(tr))
    {
        if (auto *sr = GetComp(go, srCls))
        {
            uintptr_t ptr = reinterpret_cast<uintptr_t>(sr);
            if (seenSet.insert(ptr).second)
            {
                bool en = true;
                if (auto *eb = InvokeMethod(sr, "get_enabled", nullptr, 0))
                    en = Il2cpp::GetUnboxedValue<bool>(eb);
                MFColor col{1.0f, 1.0f, 1.0f, 1.0f};
                if (auto *cb = InvokeMethod(sr, "get_color", nullptr, 0))
                    col = Il2cpp::GetUnboxedValue<MFColor>(cb);
                gSavedPlayerSRs.push_back({sr, Il2cpp::GC::RetainObject(sr), en, col});
            }
            bool f = false;
            void *fa[1] = {&f};
            InvokeMethod(sr, "set_enabled", fa, 1);
        }
    }

    int cc = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1))
            HidePlayerSRsRecursive(ch, srCls, seenSet);
    }
}

static void SaveAndHidePlayerVisuals(Il2CppObject *pu)
{
    if (!Alive(pu)) return;
    static Il2CppClass *sSrCls = nullptr;
    if (!sSrCls) sSrCls = Il2cpp::FindClass("UnityEngine.SpriteRenderer");
    if (!sSrCls) return;

    std::unordered_set<uintptr_t> alreadySaved;
    for (auto &e : gSavedPlayerSRs)
    {
        if (Alive(e.sr))
        {
            alreadySaved.insert(reinterpret_cast<uintptr_t>(e.sr));
            bool f = false;
            void *fa[1] = {&f};
            InvokeMethod(e.sr, "set_enabled", fa, 1);
        }
    }
    HidePlayerSRsRecursive(GetTr(pu), sSrCls, alreadySaved);
}

static void EnforceCachedPlayerSRsHidden()
{
    bool f = false;
    void *fa[1] = {&f};
    for (auto &e : gSavedPlayerSRs)
    {
        if (Alive(e.sr))
            InvokeMethod(e.sr, "set_enabled", fa, 1);
    }
}

static void RestorePlayerVisuals()
{
    for (auto &e : gSavedPlayerSRs)
    {
        if (!Alive(e.sr)) continue;
        bool en = e.origEnabled;
        void *ea[1] = {&en};
        InvokeMethod(e.sr, "set_enabled", ea, 1);
        MFColor col = e.origColor;
        void *ca[1] = {&col};
        InvokeMethod(e.sr, "set_color", ca, 1);
    }
    gSavedPlayerSRs.clear();
}

// ============================================================
// Native Wasteland Story HUD Skill Panel Inside MobileController
// ============================================================
static Il2CppObject *FindUiFont(Il2CppObject *ui)
{
    static Il2CppObject *sFont = nullptr;
    static std::shared_ptr<Il2CppObject> sFontPin;
    if (Alive(sFont)) return sFont;

    if (Alive(ui))
    {
        if (auto *enFont = ReadObjField(ui, "EN_Font_Stored"); Alive(enFont))
        {
            sFont = enFont;
            sFontPin = Il2cpp::GC::RetainObject(enFont);
            return sFont;
        }
        auto tryTextComp = [&](Il2CppObject *comp) -> bool {
            if (!Alive(comp)) return false;
            if (auto *f = InvokeMethod(comp, "get_font", nullptr, 0); Alive(f))
            {
                sFont = f;
                sFontPin = Il2cpp::GC::RetainObject(f);
                return true;
            }
            return false;
        };
        if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); Alive(cd))
        {
            if (tryTextComp(ReadObjField(cd, "ConvScript"))) return sFont;
            if (tryTextComp(ReadObjField(cd, "Speaker"))) return sFont;
        }
        if (auto *rt = ReadObjField(ui, "Reload_Text"); Alive(rt))
        {
            if (tryTextComp(rt)) return sFont;
        }
    }
    return nullptr;
}

static bool IsAncestorTr(Il2CppObject *maybeParent, Il2CppObject *child)
{
    Il2CppObject *cur = child;
    for (int d = 0; Alive(cur) && d < 14; ++d)
    {
        if (cur == maybeParent) return true;
        cur = InvokeMethod(cur, "get_parent", nullptr, 0);
    }
    return false;
}

static void EnlargeFusedPlayerHpBar(Il2CppObject *pu)
{
    if (!Alive(pu)) return;
    static constexpr float kFusedBarWidthMul = 3.50f;
    static constexpr float kFusedBarHeightMul = 1.75f;

    Il2CppObject *nameTr = nullptr;
    Il2CppObject *nameParentTr = nullptr;
    if (auto *nameTxt = ReadObjField(pu, "PlayerNameDisplayer"); Alive(nameTxt))
    {
        if ((nameTr = GetTr(nameTxt)); Alive(nameTr))
            nameParentTr = InvokeMethod(nameTr, "get_parent", nullptr, 0);
    }

    auto isNameRelated = [&](Il2CppObject *tr) -> bool {
        if (!Alive(tr)) return true;
        if (tr == nameTr || tr == nameParentTr) return true;
        if (Alive(nameTr) && IsAncestorTr(tr, nameTr)) return true;
        return false;
    };

    auto applyScaleToBar = [&](Il2CppObject *tr) -> bool {
        if (!Alive(tr) || isNameRelated(tr)) return false;

        // Avoid double-scaling nested child/parent Transforms already scaled in gSavedPlayerHpBars
        for (const auto &s : gSavedPlayerHpBars)
        {
            if (!Alive(s.tr) || s.tr == tr) continue;
            if (IsAncestorTr(s.tr, tr) || IsAncestorTr(tr, s.tr))
                return false;
        }

        ProjectMax::Vec3 orig{1.0f, 1.0f, 1.0f};
        bool found = false;
        for (const auto &s : gSavedPlayerHpBars)
        {
            if (s.tr == tr)
            {
                orig = s.origScale;
                found = true;
                break;
            }
        }
        ProjectMax::Vec3 cur = ProjectMax::GetLocalScale(tr);
        if (std::fabs(cur.x) <= 0.000001f || std::fabs(cur.x) >= 100.0f) return false;
        if (!found)
        {
            orig = cur;
            gSavedPlayerHpBars.push_back({tr, orig, Il2cpp::GC::RetainObject(tr)});
        }

        float absX = std::fabs(orig.x) * kFusedBarWidthMul;
        float signedX = (cur.x < 0.0f) ? -absX : absX;
        float tgtY = orig.y * kFusedBarHeightMul;
        if (std::fabs(cur.x - signedX) > std::fabs(absX) * 0.03f ||
            std::fabs(cur.y - tgtY) > std::fabs(tgtY) * 0.03f)
        {
            ProjectMax::SetLocalScale(tr, {signedX, tgtY, cur.z});
            uintptr_t tp = reinterpret_cast<uintptr_t>(tr);
            if (gLoggedFusedHpBars.insert(tp).second)
            {
                std::string nm = ReadUnityObjectName(tr);
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "MaxFusion: Enlarged HP bar name=%s orig=(%.3f,%.3f) -> fused=(%.3f,%.3f)",
                                    nm.c_str(), orig.x, orig.y, signedX, tgtY);
            }
        }
        return true;
    };

    auto tryScaleContainerOrChildren = [&](Il2CppObject *tr) -> bool {
        if (!Alive(tr)) return false;
        if (!isNameRelated(tr))
            return applyScaleToBar(tr);

        bool anyChild = false;
        int cc = 0;
        if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
            cc = Il2cpp::GetUnboxedValue<int>(r);
        for (int i = 0; i < cc; ++i)
        {
            void *ia[1] = {&i};
            auto *ch = InvokeMethod(tr, "GetChild", ia, 1);
            if (!Alive(ch) || isNameRelated(ch)) continue;
            std::string cnm = ReadUnityObjectName(ch);
            if (cnm.find("Name") != std::string::npos ||
                cnm.find("Title") != std::string::npos ||
                cnm.find("Perk") != std::string::npos ||
                cnm.find("Text") != std::string::npos ||
                cnm.find("Rank") != std::string::npos)
                continue;
            if (applyScaleToBar(ch))
                anyChild = true;
        }
        return anyChild;
    };

    if (auto *ui = FindSingleton("UIManager"); Alive(ui))
    {
        auto *rtTr = GetTr(ReadObjField(ui, "Player_HPBar_RT"));
        auto *goTr = GetTr(ReadObjField(ui, "HPBar_Player_GameObject"));
        bool scaledUi = tryScaleContainerOrChildren(rtTr);
        if (!scaledUi && Alive(goTr) && goTr != rtTr)
            scaledUi = tryScaleContainerOrChildren(goTr);
        if (!scaledUi)
        {
            for (const char *fn : {"HPBar_Players", "Armor_Fill_Players", "ShieldBar"})
            {
                if (auto *ftr = GetTr(ReadObjField(ui, fn)); Alive(ftr))
                    applyScaleToBar(ftr);
            }
        }
    }

    auto *allyTr = GetTr(ReadObjField(pu, "Ally_HPBar_GO"));
    auto *myTr   = GetTr(ReadObjField(pu, "MyHPBar"));
    tryScaleContainerOrChildren(allyTr);
    if (Alive(myTr) && myTr != allyTr)
        tryScaleContainerOrChildren(myTr);

    if (gLoggedFusedHpBars.size() > 64)
        gLoggedFusedHpBars.clear();
}

static void RestoreFusedPlayerHpBar()
{
    for (auto &s : gSavedPlayerHpBars)
    {
        if (Alive(s.tr))
            ProjectMax::SetLocalScale(s.tr, s.origScale);
    }
    gSavedPlayerHpBars.clear();
    gLoggedFusedHpBars.clear();
}

static void ProbeNativeButtonStyle(Il2CppObject *ui, float &outSize, MFColor &outNormalBg, MFColor &outGoldBg)
{
    outSize = 108.0f;
    outNormalBg = {0.82f, 0.82f, 0.79f, 0.50f};
    outGoldBg   = {0.88f, 0.80f, 0.34f, 0.54f};
    gNativeRightScale = 1.0f;
    if (!Alive(ui)) return;

    auto *mobTr = GetTr(ReadObjField(ui, "MobileController"));
    float mobLossyX = 1.0f;
    if (Alive(mobTr))
    {
        float lx = std::fabs(ProjectMax::GetLossyScale(mobTr).x);
        if (lx > 0.01f) mobLossyX = lx;
    }

    auto *pivotTr = GetTr(ReadObjField(ui, "RightButtonPivot"));
    if (!Alive(pivotTr)) pivotTr = GetTr(ReadObjField(ui, "RT_RightButtons"));
    if (Alive(pivotTr))
    {
        float ls = std::fabs(ProjectMax::GetLocalScale(pivotTr).x);
        if (ls >= 0.45f && ls <= 2.25f)
            gNativeRightScale = ls;
    }

    auto tryTrSize = [&](Il2CppObject *tr) -> float {
        if (!Alive(tr)) return 0.0f;
        float lx = std::fabs(ProjectMax::GetLossyScale(tr).x);
        float sRatio = (lx > 0.01f && mobLossyX > 0.01f) ? std::clamp(lx / mobLossyX, 0.45f, 2.25f) : gNativeRightScale;
        if (auto *rb = InvokeMethod(tr, "get_rect", nullptr, 0))
        {
            MFRect rc = Il2cpp::GetUnboxedValue<MFRect>(rb);
            float w = rc.w * sRatio;
            if (w >= 55.0f && w <= 260.0f)
                return std::clamp(w, 64.0f, 220.0f);
        }
        if (auto *sb = InvokeMethod(tr, "get_sizeDelta", nullptr, 0))
        {
            MFVec2 sz = Il2cpp::GetUnboxedValue<MFVec2>(sb);
            float w = sz.x * sRatio;
            if (w >= 55.0f && w <= 260.0f)
                return std::clamp(w, 64.0f, 220.0f);
        }
        return 0.0f;
    };

    const char *kSizeFields[] = {
        "Attack_Button", "StrongAttackButton", "PowerAttack_Button",
        "TumbleButton", "Tumble_Button", "SwawpButton", "LeftArrow", "RightArrow"
    };
    for (const char *fn : kSizeFields)
    {
        float v = tryTrSize(GetTr(ReadObjField(ui, fn)));
        if (v > 0.0f) { outSize = v; break; }
    }
    if (outSize == 108.0f)
    {
        if (auto *leftRt = GetTr(ReadObjField(ui, "RT_LeftButtons")); Alive(leftRt))
        {
            int cc = 0;
            if (auto *r = InvokeMethod(leftRt, "get_childCount", nullptr, 0))
                cc = Il2cpp::GetUnboxedValue<int>(r);
            for (int i = 0; i < cc; ++i)
            {
                void *ia[1] = {&i};
                float v = tryTrSize(InvokeMethod(leftRt, "GetChild", ia, 1));
                if (v > 0.0f) { outSize = v; break; }
            }
        }
    }

    auto *imgCls = FindUiClass("UnityEngine.UI.Image");
    if (!imgCls) return;

    auto readImgColor = [&](Il2CppObject *compOrGo, MFColor &colOut) -> bool {
        auto *go = GetGO(compOrGo);
        auto *img = Alive(go) ? GetComp(go, imgCls) : nullptr;
        if (!Alive(img)) return false;
        if (auto *cb = InvokeMethod(img, "get_color", nullptr, 0))
        {
            MFColor c = Il2cpp::GetUnboxedValue<MFColor>(cb);
            if (c.a >= 0.15f && c.a <= 0.96f)
            {
                colOut = {
                    std::clamp(c.r, 0.68f, 0.92f),
                    std::clamp(c.g, 0.68f, 0.92f),
                    std::clamp(c.b, 0.68f, 0.92f),
                    std::clamp(c.a, 0.35f, 0.92f)
                };
                return true;
            }
        }
        return false;
    };

    MFColor nativeBg{0.82f, 0.82f, 0.79f, 0.50f};
    bool gotColor = false;
    const char *kColorFields[] = {
        "LeftArrow", "RightArrow", "Attack_Button", "Tumble_Button", "TumbleButton", "SwawpButton"
    };
    for (const char *fn : kColorFields)
    {
        if (readImgColor(ReadObjField(ui, fn), nativeBg))
        {
            gotColor = true;
            break;
        }
    }
    if (!gotColor)
    {
        for (const char *listField : {"MobileUI_Images", "ButtonOpacityTargets"})
        {
            if (auto *lst = ReadObjField(ui, listField))
            {
                int n = ListGetCount(lst);
                for (int i = 0; i < std::min(n, 8); ++i)
                {
                    if (auto *img = ListGetItem(lst, i); Alive(img))
                    {
                        if (auto *cb = InvokeMethod(img, "get_color", nullptr, 0))
                        {
                            MFColor c = Il2cpp::GetUnboxedValue<MFColor>(cb);
                            if (c.a >= 0.15f && c.a <= 0.96f)
                            {
                                nativeBg.a = std::clamp(c.a, 0.35f, 0.92f);
                                gotColor = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (gotColor) break;
        }
    }

    float roarAlpha = std::min(0.92f, nativeBg.a * 1.06f);
    MFColor roarSample{};
    for (const char *fn : {"StrongAttackButton", "PowerAttack_Button"})
    {
        if (readImgColor(ReadObjField(ui, fn), roarSample))
        {
            roarAlpha = roarSample.a;
            break;
        }
    }

    outNormalBg = nativeBg;
    outGoldBg   = {0.88f, 0.80f, 0.34f, roarAlpha};
}

static void EnsureSkillHudBuilt(Il2CppObject *ui)
{
    if (!Alive(ui)) return;
    auto *mob = ReadObjField(ui, "MobileController");
    auto *mobGo = GetGO(mob);
    auto *mobTr = GetTr(mob);
    if (!Alive(mobGo) || !Alive(mobTr))
        return;

    if (Alive(gHudPanelGo) && gHudPanelParentGo == mobGo && Alive(gSkillBtns[0]))
        return;

    if (Alive(gHudPanelGo))
    {
        if (auto *objCls = Il2cpp::FindClass("UnityEngine.Object"))
        {
            if (auto *dm = FindMethodNG(objCls, "Destroy", 1))
            {
                void *da[1] = {gHudPanelGo};
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(dm, nullptr, da, &exc);
            }
        }
    }
    gHudPins.clear();
    gHudPanelGo = nullptr;
    gHudPanelParentGo = nullptr;
    for (int i = 0; i < ProjectMax::kFusionSkillCount; ++i)
    {
        gSkillBtns[i] = nullptr;
        gSkillTiles[i] = nullptr;
        gSkillCdShadeGo[i] = nullptr;
        gSkillCdShadeTr[i] = nullptr;
        gSkillCdTextGo[i] = nullptr;
        gSkillCdText[i] = nullptr;
        gLastCdStr[i].clear();
    }

    EnsureTextures();
    auto *imgCls = FindUiClass("UnityEngine.UI.Image");
    auto *rawCls = FindUiClass("UnityEngine.UI.RawImage");
    auto *btnCls = FindUiClass("UnityEngine.UI.Button");
    auto *txtCls = FindUiClass("UnityEngine.UI.Text");
    auto *outCls = FindUiClass("UnityEngine.UI.Outline");
    auto *rtCls  = Il2cpp::FindClass("UnityEngine.RectTransform");
    if (!imgCls || !rawCls || !btnCls || !txtCls || !Alive(gTexHudTile))
        return;

    float btnSz = 108.0f;
    ProbeNativeButtonStyle(ui, btnSz, gNativeTileColor, gNativeRoarColor);
    float gap   = std::round(btnSz * 0.11f);
    gHudBtnSize = btnSz;
    float panelW = btnSz * 3.0f + gap * 2.0f + 8.0f;
    float panelH = btnSz * 2.0f + gap + 8.0f;

    auto *panelGo = CreateGO("WS_MaxSkillPanel");
    if (!panelGo) return;
    if (rtCls) AddComp(panelGo, rtCls);
    auto *panelTr = GetTr(panelGo);
    if (!panelTr) return;
    bool stay = false;
    void *sp[2] = {mobTr, &stay};
    InvokeMethod(panelTr, "SetParent", sp, 2);
    panelTr = GetTr(panelGo);
    SetRtExact(panelTr, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, -14.0f, 14.0f, panelW, panelH);

    gHudPanelGo = panelGo;
    gHudPanelParentGo = mobGo;
    gHudPins.push_back(Il2cpp::GC::RetainObject(panelGo));
    gHudPins.push_back(Il2cpp::GC::RetainObject(panelTr));

    struct BtnSpec
    {
        int skillIdx;
        float posX, posY;
        MFColor tileTint;
    };
    const float row0Y = 2.0f;
    const float row1Y = row0Y + btnSz + gap;
    const float col0X = -2.0f;
    const float col1X = col0X - btnSz - gap;
    const float col2X = col1X - btnSz - gap;

    const BtnSpec specs[6] = {
        {0, col0X, row0Y, gNativeTileColor}, // Slash (primary bottom-right)
        {5, col1X, row0Y, gNativeTileColor}, // Super Leap (bottom-middle, where Tumble sits)
        {1, col2X, row0Y, gNativeRoarColor}, // Abyssal Roar (bottom-left, where Fist StrongAttack sits)
        {2, col0X, row1Y, gNativeTileColor}, // Chaotic Flurry (top-right)
        {3, col1X, row1Y, gNativeTileColor}, // Colossal Cleave (top-middle)
        {4, col2X, row1Y, gNativeTileColor}, // Gluttonous Devour (top-left)
    };

    Il2CppObject *font = FindUiFont(ui);
    bool rayT = true, rayF = false, inter = true;
    void *rta[1] = {&rayT}, *rfa[1] = {&rayF}, *ina[1] = {&inter};

    for (const auto &spCfg : specs)
    {
        int i = spCfg.skillIdx;
        char bName[32];
        std::snprintf(bName, sizeof(bName), "WS_MaxSkillBtn_%d", i);
        auto *bGo = CreateGO(bName);
        if (!bGo) continue;

        auto *bTr = GetTr(bGo);
        void *bp[2] = {panelTr, &stay};
        InvokeMethod(bTr, "SetParent", bp, 2);

        // Use native Wasteland tile texture via RawImage as Button targetGraphic (no sprite watermarks!)
        auto *tileRaw = AddComp(bGo, rawCls);
        bTr = GetTr(bGo);
        auto *btn = AddComp(bGo, btnCls);
        if (!tileRaw || !btn || !bTr) continue;

        SetRtExact(bTr, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, spCfg.posX, spCfg.posY, btnSz, btnSz);
        void *ttxa[1] = {gTexHudTile};
        MFColor tc = spCfg.tileTint;
        void *tca[1] = {&tc}, *tga[1] = {tileRaw};
        InvokeMethod(tileRaw, "set_texture", ttxa, 1);
        InvokeMethod(tileRaw, "set_color", tca, 1);
        InvokeMethod(tileRaw, "set_raycastTarget", rta, 1);
        InvokeMethod(btn, "set_targetGraphic", tga, 1);
        InvokeMethod(btn, "set_interactable", ina, 1);

        // Centered monochrome pixel-art icon (zero stretch calls -> exact square size!)
        if (auto *icoGo = CreateGO("Icon"); Alive(icoGo))
        {
            auto *icoTr = GetTr(icoGo);
            void *ip[2] = {bTr, &stay};
            InvokeMethod(icoTr, "SetParent", ip, 2);
            auto *raw = AddComp(icoGo, rawCls);
            icoTr = GetTr(icoGo);
            if (icoTr && raw)
            {
                float icoSz = std::round(btnSz * 0.68f);
                SetRtExact(icoTr, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f, icoSz, icoSz);
                void *txa[1] = {gTexSkills[i]};
                MFColor wc{1.0f, 1.0f, 1.0f, 0.96f};
                void *wca[1] = {&wc};
                InvokeMethod(raw, "set_texture", txa, 1);
                InvokeMethod(raw, "set_color", wca, 1);
                InvokeMethod(raw, "set_raycastTarget", rfa, 1);
                gHudPins.push_back(Il2cpp::GC::RetainObject(icoGo));
            }
        }

        // Cooldown fill shade (strictly bounded inside button & deactivated when ready!)
        if (auto *cdGo = CreateGO("CdShade"); Alive(cdGo))
        {
            auto *cdTr = GetTr(cdGo);
            void *cp[2] = {bTr, &stay};
            InvokeMethod(cdTr, "SetParent", cp, 2);
            auto *cdImg = AddComp(cdGo, imgCls);
            cdTr = GetTr(cdGo);
            if (cdTr && cdImg)
            {
                SetRtExact(cdTr, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
                MFColor dark{0.08f, 0.09f, 0.09f, 0.58f};
                void *dca[1] = {&dark};
                InvokeMethod(cdImg, "set_color", dca, 1);
                InvokeMethod(cdImg, "set_raycastTarget", rfa, 1);
                SetGOActive(cdGo, false);
                gSkillCdShadeGo[i] = cdGo;
                gSkillCdShadeTr[i] = cdTr;
                gHudPins.push_back(Il2cpp::GC::RetainObject(cdGo));
                gHudPins.push_back(Il2cpp::GC::RetainObject(cdTr));
            }
        }

        // Cooldown seconds countdown text (cleanly centered inside tile, deactivated when ready)
        if (auto *ctGo = CreateGO("CdText"); Alive(ctGo))
        {
            auto *ctTr = GetTr(ctGo);
            void *ctp[2] = {bTr, &stay};
            InvokeMethod(ctTr, "SetParent", ctp, 2);
            auto *ctTxt = AddComp(ctGo, txtCls);
            ctTr = GetTr(ctGo);
            if (ctTr && ctTxt)
            {
                SetRtExact(ctTr, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f, btnSz * 0.90f, btnSz * 0.55f);
                if (font)
                {
                    void *fa[1] = {font};
                    InvokeMethod(ctTxt, "set_font", fa, 1);
                }
                int fsz = std::max(22, static_cast<int>(btnSz * 0.34f));
                int align = 4; // MiddleCenter
                int hov = 1;
                MFColor white{1.0f, 1.0f, 1.0f, 1.0f};
                void *fsa[1] = {&fsz}, *ala[1] = {&align}, *hova[1] = {&hov}, *wca[1] = {&white};
                void *eta[1] = {Il2cpp::NewString("")};
                InvokeMethod(ctTxt, "set_fontSize", fsa, 1);
                InvokeMethod(ctTxt, "set_alignment", ala, 1);
                InvokeMethod(ctTxt, "set_horizontalOverflow", hova, 1);
                InvokeMethod(ctTxt, "set_color", wca, 1);
                InvokeMethod(ctTxt, "set_text", eta, 1);
                InvokeMethod(ctTxt, "set_raycastTarget", rfa, 1);
                if (outCls)
                {
                    if (auto *ol = AddComp(ctGo, outCls))
                    {
                        MFColor blk{0.0f, 0.0f, 0.0f, 0.92f};
                        MFVec2 od{1.8f, -1.8f};
                        void *oca[1] = {&blk}, *oda[1] = {&od};
                        InvokeMethod(ol, "set_effectColor", oca, 1);
                        InvokeMethod(ol, "set_effectDistance", oda, 1);
                    }
                }
                SetGOActive(ctGo, false);
                gSkillCdTextGo[i] = ctGo;
                gSkillCdText[i] = ctTxt;
                gHudPins.push_back(Il2cpp::GC::RetainObject(ctGo));
                gHudPins.push_back(Il2cpp::GC::RetainObject(ctTxt));
            }
        }

        gSkillBtns[i] = btn;
        gSkillTiles[i] = tileRaw;
        gHudPins.push_back(Il2cpp::GC::RetainObject(bGo));
        gHudPins.push_back(Il2cpp::GC::RetainObject(btn));
        gHudPins.push_back(Il2cpp::GC::RetainObject(tileRaw));
    }

    SetGOActive(gHudPanelGo, false);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MaxFusion: Built native-style 2x3 WS_MaxSkillPanel (btnSz=%.0f gap=%.0f panel=%.0fx%.0f)",
                        btnSz, gap, panelW, panelH);
}

static void HideRightCombatHud(Il2CppObject *ui)
{
    if (!Alive(ui)) return;

    auto *mobTr      = GetTr(ReadObjField(ui, "MobileController"));
    auto *btnTalkTr  = GetTr(ReadObjField(ui, "Button_Talk"));
    auto *btnLootTr  = GetTr(ReadObjField(ui, "Button_Loot"));
    auto *btnPortTr  = GetTr(ReadObjField(ui, "Button_Portal"));
    auto *btnTrigTr  = GetTr(ReadObjField(ui, "Button_Trigger"));
    auto *btnHackTr  = GetTr(ReadObjField(ui, "Button_Hack"));
    auto *btnMineTr  = GetTr(ReadObjField(ui, "Button_RemoveMine"));
    auto *btnHarvTr  = GetTr(ReadObjField(ui, "Button_Harvest"));
    auto *intParTr   = GetTr(ReadObjField(ui, "Interact_Button_Parent"));
    auto *intGlobTr  = GetTr(ReadObjField(ui, "Interaction_Global_GameObject"));
    auto *leftRtTr   = GetTr(ReadObjField(ui, "RT_LeftButtons"));
    auto *leftArrTr  = GetTr(ReadObjField(ui, "LeftArrow"));
    auto *rightArrTr = GetTr(ReadObjField(ui, "RightArrow"));
    auto *joyTr      = GetTr(ReadObjField(ui, "Controller_Joy"));
    auto *panelTr    = Alive(gHudPanelGo) ? GetTr(gHudPanelGo) : nullptr;

    auto isLeafProtected = [&](Il2CppObject *candGo) -> bool {
        if (!Alive(candGo)) return true;
        auto *tr = GetTr(candGo);
        if (!Alive(tr)) return true;
        if (tr == mobTr || tr == leftRtTr || tr == leftArrTr || tr == rightArrTr || tr == joyTr ||
            tr == btnTalkTr || tr == btnLootTr || tr == btnPortTr || tr == btnTrigTr ||
            tr == btnHackTr || tr == btnMineTr || tr == btnHarvTr ||
            tr == intParTr || tr == intGlobTr || tr == panelTr)
            return true;
        std::string nm = ReadUnityObjectName(candGo);
        if (nm.find("Left") != std::string::npos || nm.find("Joy") != std::string::npos ||
            nm.find("Talk") != std::string::npos || nm.find("Interact") != std::string::npos ||
            nm.find("Portal") != std::string::npos || nm.find("Loot") != std::string::npos ||
            nm.find("Hack") != std::string::npos || nm.find("Mine") != std::string::npos ||
            nm.find("Harvest") != std::string::npos || nm.find("Trigger") != std::string::npos ||
            nm.find("Medkit") != std::string::npos || nm.find("Heal") != std::string::npos ||
            nm.find("Potion") != std::string::npos || nm.find("WS_MaxSkill") != std::string::npos ||
            nm.find("WS_Tron") != std::string::npos || nm.find("WS_AbsDeath") != std::string::npos)
            return true;
        return false;
    };

    auto containsProtected = [&](Il2CppObject *tr) -> bool {
        if (!Alive(tr)) return false;
        return IsAncestorTr(tr, btnTalkTr) || IsAncestorTr(tr, btnLootTr) || IsAncestorTr(tr, btnPortTr) ||
               IsAncestorTr(tr, btnTrigTr) || IsAncestorTr(tr, btnHackTr) || IsAncestorTr(tr, btnMineTr) ||
               IsAncestorTr(tr, btnHarvTr) || IsAncestorTr(tr, intParTr)  || IsAncestorTr(tr, intGlobTr) ||
               IsAncestorTr(tr, leftRtTr)  || IsAncestorTr(tr, leftArrTr) || IsAncestorTr(tr, rightArrTr) ||
               IsAncestorTr(tr, joyTr)     || IsAncestorTr(tr, panelTr);
    };

    auto tryHideGo = [&](Il2CppObject *compOrGo) {
        auto *go = GetGO(compOrGo);
        if (!Alive(go) || isLeafProtected(go) || containsProtected(GetTr(go)))
            return;
        uintptr_t p = reinterpret_cast<uintptr_t>(go);
        bool tracked = false;
        for (const auto &he : gHiddenNativeHud)
        {
            if (reinterpret_cast<uintptr_t>(he.go) == p)
            {
                tracked = true;
                break;
            }
        }
        // ALWAYS re-hide if scene transitions / StartScene / EquipGear re-activated the button!
        if (IsGOActiveSelf(go))
            SetGOActive(go, false);
        if (!tracked)
            gHiddenNativeHud.push_back({go, Il2cpp::GC::RetainObject(go)});
    };

    auto walkHideSubtree = [&](auto &selfRef, Il2CppObject *compOrGo, int depth) -> void {
        auto *go = GetGO(compOrGo);
        auto *tr = GetTr(go);
        if (!Alive(go) || !Alive(tr) || isLeafProtected(go))
            return;
        if (!containsProtected(tr))
        {
            tryHideGo(go);
            return;
        }
        if (depth >= 4)
            return;
        int cc = 0;
        if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
            cc = Il2cpp::GetUnboxedValue<int>(r);
        for (int i = 0; i < cc; ++i)
        {
            void *ia[1] = {&i};
            if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1))
                selfRef(selfRef, ch, depth + 1);
        }
    };

    for (const char *contField : {"RT_RightButtons", "RightButtonPivot"})
    {
        if (auto *cont = ReadObjField(ui, contField); Alive(cont))
        {
            auto *ctr = GetTr(cont);
            if (!Alive(ctr)) continue;
            if (!containsProtected(ctr) && !isLeafProtected(GetGO(cont)))
            {
                tryHideGo(cont);
            }
            else
            {
                int cc = 0;
                if (auto *r = InvokeMethod(ctr, "get_childCount", nullptr, 0))
                    cc = Il2cpp::GetUnboxedValue<int>(r);
                for (int i = 0; i < cc; ++i)
                {
                    void *ia[1] = {&i};
                    if (auto *ch = InvokeMethod(ctr, "GetChild", ia, 1))
                        walkHideSubtree(walkHideSubtree, ch, 1);
                }
            }
        }
    }

    const char *kCombatHudFields[] = {
        "Attack_Button", "StrongAttackButton", "PowerAttack_Button",
        "TumbleButton", "Tumble_Button", "ChargeButton",
        "SwawpButton", "SwapButton", "Controller_SwapButton",
        "ThrowButton", "SnipeButton", "Reload_Button", "ReloadButton", "Reload_Text",
        "FavButton_Interface", "FavCooldownDisplayer", "Fav_Stack",
        "MobileUI_AmmoDisplay", "AmmoDisplay", "DashAttackHighlighter",
        "ThrowWeaponStackText", "SnipeCooldown_Displayer",
        "KineButton", "ControlButton", "DoppelButton", "ThunderButton",
        "PrisonButton", "ShieldButton", "TimeDilationButton", "VirusButton",
        "MobileKineCooldownImage", "MobileControlCooldownImage",
        "MobileDoppelCooldownImage", "MobilePrisonCooldownImage",
        "MobileThunderStruckCooldownImage", "MobileShieldCooldownImage",
        "MobileTimeDilationCooldownImage", "MobileVirusCooldownImage",
        "MobileTumbleCooldownImage", "MobileTumbleImage",
        "MobileDashAttackCooldownImage", "MobileDashAttackCooldownDisplayer",
        "MobileChargeCooldownImage", "CurrentTumbleStackDisplay",
        "CurrentChargeStackDisplay", "RageFillDisplay", "RageCompleteObject",
        "AbilityUI_Q", "AbilityUI_Q_Alt", "AbilityUI_W"
    };
    for (const char *fn : kCombatHudFields)
        tryHideGo(ReadObjField(ui, fn));
}

static void RestoreRightCombatHud()
{
    for (auto &he : gHiddenNativeHud)
    {
        if (Alive(he.go))
            SetGOActive(he.go, true);
    }
    gHiddenNativeHud.clear();
}

static void SyncControllerSuppression(bool fused)
{
    auto *ctrl = FindSingleton("Controller");
    if (!Alive(ctrl)) return;
#if WS_HAS_SWITCH
    if (!fused && gPeaceActiveFlag != 0u)
        return;
#endif
    if (!fused && gExternalSuppressControls.load(std::memory_order_acquire))
        return;
    WriteValField<bool>(ctrl, "AttackButtonOff", fused);
    if (fused)
    {
        WriteValField<bool>(ctrl, "Attack_Button_Clicked", false);
        WriteValField<bool>(ctrl, "StrongAttack_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Tumble_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Snipe_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Throw_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Swap_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Reload_Button_Clicked", false);
        WriteValField<bool>(ctrl, "Fav_Button_Clicked", false);
    }
}

static void SyncFusionHudState(float dt)
{
    if (gDevourWarnFlashTimer > 0.0f)
        gDevourWarnFlashTimer = std::max(0.0f, gDevourWarnFlashTimer - dt);

    if (Patch270129::gIsVehicleMountedCb && Patch270129::gIsVehicleMountedCb())
    {
        if (Alive(gHudPanelGo) && IsGOActiveSelf(gHudPanelGo))
            SetGOActive(gHudPanelGo, false);
        return;
    }

    auto *ui = FindSingleton("UIManager");
    if (!Alive(ui)) return;

    EnsureSkillHudBuilt(ui);
    if (!Alive(gHudPanelGo)) return;

    static float sStyleSyncAccum = 0.0f;
    sStyleSyncAccum += dt;
    if (sStyleSyncAccum >= 0.25f)
    {
        sStyleSyncAccum = 0.0f;
        float probedSz = gHudBtnSize;
        ProbeNativeButtonStyle(ui, probedSz, gNativeTileColor, gNativeRoarColor);
        if (std::fabs(probedSz - gHudBtnSize) > 6.0f)
        {
            gHudPanelParentGo = nullptr;
            EnsureSkillHudBuilt(ui);
            if (!Alive(gHudPanelGo)) return;
        }
    }

    HideRightCombatHud(ui);
    if (!IsGOActiveSelf(gHudPanelGo))
        SetGOActive(gHudPanelGo, true);

    float cds[ProjectMax::kFusionSkillCount]{};
    float maxCds[ProjectMax::kFusionSkillCount]{};
    ProjectMax::GetFusionSkillCooldowns(cds, maxCds);
    bool busy = ProjectMax::IsAnyFullBodySkillBusy();

    for (int i = 0; i < ProjectMax::kFusionSkillCount; ++i)
    {
        float cd = cds[i];
        bool onCd = (cd > 0.05f);
        float mcd = std::max(0.1f, maxCds[i]);
        float frac = std::clamp(cd / mcd, 0.0f, 1.0f);

        if (Alive(gSkillCdShadeGo[i]))
        {
            SetGOActive(gSkillCdShadeGo[i], onCd);
            if (onCd && Alive(gSkillCdShadeTr[i]))
            {
                MFVec2 sz{0.0f, gHudBtnSize * frac};
                void *a[1] = {&sz};
                InvokeMethod(gSkillCdShadeTr[i], "set_sizeDelta", a, 1);
            }
        }
        if (Alive(gSkillCdTextGo[i]))
        {
            SetGOActive(gSkillCdTextGo[i], onCd);
            if (onCd && Alive(gSkillCdText[i]))
            {
                char buf[16] = "";
                if (cd >= 1.5f)
                    std::snprintf(buf, sizeof(buf), "%.0f", std::ceil(cd));
                else
                    std::snprintf(buf, sizeof(buf), "%.1f", cd);
                std::string nextStr(buf);
                if (nextStr != gLastCdStr[i])
                {
                    gLastCdStr[i] = nextStr;
                    void *ta[1] = {Il2cpp::NewString(nextStr.c_str())};
                    InvokeMethod(gSkillCdText[i], "set_text", ta, 1);
                }
            }
        }
        if (Alive(gSkillTiles[i]))
        {
            bool ready = ProjectMax::CanCastFusionSkill(i);
            MFColor c = (i == 1) ? gNativeRoarColor : gNativeTileColor;
            if (!ready)
                c.a = std::max(0.18f, c.a * 0.72f);
            if (i == 4 && gDevourWarnFlashTimer > 0.0f)
                c = {0.92f, 0.42f, 0.42f, std::max(0.70f, c.a)};
            else if (busy && !onCd)
                c.a = std::max(0.18f, c.a * 0.62f);
            void *ca[1] = {&c};
            InvokeMethod(gSkillTiles[i], "set_color", ca, 1);
        }
    }
}

// ============================================================
// Fusion Enter / Exit Lifecycle + Save/Load Suspension
// ============================================================
static void EnterFusion(Il2CppObject *pu, Il2CppObject *mando, bool silent = false)
{
    if (!Alive(pu)) return;
    gFusionActive = true;
    gFusionUiActive.store(true, std::memory_order_release);
    gFusedPlayerPtr = reinterpret_cast<uintptr_t>(pu);
    gHideGearSweepTimer = 0.0f;

    ProjectMax::DestroyCurrentRig();
    gMandoWasActiveBeforeFusion = false;
    if (Alive(mando))
    {
        if (auto *mGo = GetGO(mando))
        {
            gMandoWasActiveBeforeFusion = IsGOActiveSelf(mGo);
            if (gMandoWasActiveBeforeFusion)
                SetGOActive(mGo, false);
        }
    }
    EnforceCompanionMaxHidden(GetGameManager(), mando);

    CapturePlayerBaseStats(pu);
    ApplyMaxStatsToPlayer(pu);
    EnforceFusionHungerThirstFrozen(pu, true);
    EnlargeFusedPlayerHpBar(pu);
    SaveAndHidePlayerVisuals(pu);

    ProjectMax::ResetCombatStateForFusionTransition(mando, false);
    ProjectMax::gFusionModeActive = true;
    ProjectMax::gFusionLockedFaceR = (ProjectMax::GetFacingSign(pu) >= 0.0f);
    ProjectMax::BuildRigOnProjectMax(pu, true);
    if (!silent)
        ProjectMax::PlayRoarAudioAndShake(pu);

    SyncControllerSuppression(true);
    if (auto *ui = FindSingleton("UIManager"); Alive(ui))
    {
        EnsureSkillHudBuilt(ui);
        HideRightCombatHud(ui);
        if (Alive(gHudPanelGo)) SetGOActive(gHudPanelGo, true);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MaxFusion: Fused Player %p into Project M.A.X (HP=%.0f DMG=%.0f companionWasActive=%d silent=%d)",
                        pu, ProjectMax::GetTargetMaxHp(), ProjectMax::GetTargetBaseTrueDmg(),
                        gMandoWasActiveBeforeFusion ? 1 : 0, silent ? 1 : 0);
}

static void ExitFusion(Il2CppObject *pu, Il2CppObject *mando, bool forSceneTransition = false)
{
    bool hasAnyState = gFusionActive || ProjectMax::gFusionModeActive || !gSavedPlayerSRs.empty() ||
                       !gSavedPlayerHpBars.empty() || !gHiddenNativeHud.empty() || gSavedStats.valid ||
                       (forSceneTransition && Alive(gHudPanelGo));
    if (!hasAnyState)
        return;

    Il2CppObject *targetPu = Alive(pu) ? pu : GetPlayerUnit();

    gFusionActive = false;
    gFusionUiActive.store(false, std::memory_order_release);
    gFusedPlayerPtr = 0;
    ProjectMax::gFusionModeActive = false;
    ProjectMax::ResetCombatStateForFusionTransition(mando, true);

    if (ProjectMax::gRig.isPlayerFusion || ProjectMax::gRig.unit == targetPu)
        ProjectMax::DestroyCurrentRig();

    RestorePlayerStatsFromSaved(targetPu, forSceneTransition);
    RestoreFusedPlayerHpBar();
    RestorePlayerVisuals();
    SyncControllerSuppression(false);

    if (Alive(gHudPanelGo))
    {
        if (forSceneTransition)
        {
            if (auto *objCls = Il2cpp::FindClass("UnityEngine.Object"))
            {
                if (auto *dm = FindMethodNG(objCls, "Destroy", 1))
                {
                    void *da[1] = {gHudPanelGo};
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvoke(dm, nullptr, da, &exc);
                }
            }
        }
        else
        {
            SetGOActive(gHudPanelGo, false);
        }
    }
    if (forSceneTransition)
    {
        gHudPins.clear();
        gHudPanelGo = nullptr;
        gHudPanelParentGo = nullptr;
        for (int i = 0; i < ProjectMax::kFusionSkillCount; ++i)
        {
            gSkillBtns[i] = nullptr;
            gSkillTiles[i] = nullptr;
            gSkillCdShadeGo[i] = nullptr;
            gSkillCdShadeTr[i] = nullptr;
            gSkillCdTextGo[i] = nullptr;
            gSkillCdText[i] = nullptr;
            gLastCdStr[i].clear();
        }
    }
    RestoreRightCombatHud();

    if (gMandoWasActiveBeforeFusion && Alive(mando))
    {
        if (Alive(targetPu))
        {
            if (auto *puTr = GetTr(targetPu); auto *mTr = GetTr(mando))
            {
                if (puTr && mTr)
                {
                    ProjectMax::Vec3 pp = ProjectMax::GetWorldPos(puTr);
                    float dir = ProjectMax::GetFacingSign(targetPu);
                    ProjectMax::SetWorldPos(mTr, {pp.x - dir * 0.90f, pp.y, pp.z});
                }
            }
        }
        if (auto *mGo = GetGO(mando))
            SetGOActive(mGo, true);
        ProjectMax::WriteObjField(mando, "Current_Target", nullptr);
        InvokeMethod(mando, "Stop_AI", nullptr, 0);
        if (!forSceneTransition)
        {
            if (auto *hb1 = ReadObjField(mando, "Ally_HPBar_GO"); Alive(hb1))
                SetGOActive(GetGO(hb1), true);
            if (auto *hb2 = ReadObjField(mando, "MyHPBar"); Alive(hb2))
                SetGOActive(GetGO(hb2), true);
            InvokeMethod(mando, "AllyHPBarCheck", nullptr, 0);
        }
    }
    gMandoWasActiveBeforeFusion = false;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MaxFusion: Cleanly separated from Project M.A.X & restored human stats (sceneTransition=%d)",
                        forSceneTransition ? 1 : 0);
}

static bool SuspendStatsForSave()
{
    if (!gFusionActive || !gSavedStats.valid) return false;
    auto *pu = GetPlayerUnit();
    if (!Alive(pu) || gSavedStats.puPtr != reinterpret_cast<uintptr_t>(pu)) return false;
    auto *ud = ReadObjField(pu, "MyUnitData");
    if (!ud) return false;

    float curMax = 1.0f, curHp = 1.0f;
    ReadValField<float>(pu, "Current_Max_HP", curMax);
    ReadValField<float>(ud, "Current_HP", curHp);
    gPreSaveFusedMaxHp = curMax;
    gPreSaveFusedCurHp = curHp;
    float hpFrac = (curMax > 1.0f) ? std::clamp(curHp / curMax, 0.05f, 1.0f) : 1.0f;
    float humanMax = std::max(1.0f, gSavedStats.origMaxHp);

    WriteValField<float>(ud, "Origin_Max_HP", gSavedStats.origMaxHp);
    WriteValField<float>(ud, "Origin_PhysicalDefence", gSavedStats.origPhyDef);
    WriteValField<float>(ud, "Origin_ElementalDefence", gSavedStats.origEleDef);
    WriteValField<float>(ud, "Origin_TrueDamageRatio", gSavedStats.origTrueDmgRatio);
    WriteValField<float>(ud, "Current_HP", std::clamp(humanMax * hpFrac, 1.0f, humanMax));
    WriteValField<float>(ud, "Current_Hunger", gSavedStats.origHunger);
    WriteValField<float>(ud, "Current_Thirst", gSavedStats.origThirst);
    WriteStrField(ud, "UnitName", gSavedStats.origUnitName);
    WriteValField<bool>(ud, "UnitNameAlreadySet", gSavedStats.origUnitNameSet);
    return true;
}

static void ResumeStatsAfterSave()
{
    if (!gFusionActive) return;
    auto *pu = GetPlayerUnit();
    auto *ud = Alive(pu) ? ReadObjField(pu, "MyUnitData") : nullptr;
    if (!ud)
    {
        gPreSaveFusedCurHp = -1.0f;
        gPreSaveFusedMaxHp = -1.0f;
        return;
    }

    WriteValField<float>(ud, "Origin_Max_HP", ProjectMax::GetTargetMaxHp());
    WriteValField<float>(ud, "Origin_PhysicalDefence", 2000.0f);
    WriteValField<float>(ud, "Origin_ElementalDefence", 2000.0f);
    WriteValField<float>(ud, "Origin_TrueDamageRatio", 1.0f);
    WriteValField<float>(ud, "Current_Hunger", 0.0f);
    WriteValField<float>(ud, "Current_Thirst", 0.0f);
    WriteStrField(ud, "UnitName", ProjectMax::BuildDisplayNameRich());
    WriteValField<bool>(ud, "UnitNameAlreadySet", true);

    if (gPreSaveFusedCurHp > 0.0f)
    {
        float curMax = gPreSaveFusedMaxHp;
        ReadValField<float>(pu, "Current_Max_HP", curMax);
        float clampMax = std::max({curMax, gPreSaveFusedMaxHp, 1.0f});
        WriteValField<float>(ud, "Current_HP", std::clamp(gPreSaveFusedCurHp, 1.0f, clampMax));
    }
    gPreSaveFusedCurHp = -1.0f;
    gPreSaveFusedMaxHp = -1.0f;
}

static bool IsFusionActive()
{
    return gFusionActive && ProjectMax::gFusionModeActive;
}

static bool IsFusionActiveUi()
{
    return gFusionUiActive.load(std::memory_order_acquire);
}

// ============================================================
// Hooks: Button::OnPointerClick, Item::Give_Me_MyName, Perk_CharInfo_Manager, Controller
// ============================================================
static bool (*gExtraBtnClickCb)(Il2CppObject *) = nullptr;

static void Hook_ButtonOnPointerClick(void *self, void *eventData, const MethodInfo *method)
{
    if (self && gExtraBtnClickCb && gExtraBtnClickCb(reinterpret_cast<Il2CppObject *>(self)))
        return;
    const bool mountedVehicle = (Patch270129::gIsVehicleMountedCb && Patch270129::gIsVehicleMountedCb());
    if (gFusionActive && self && !mountedVehicle)
    {
        auto *btnObj = reinterpret_cast<Il2CppObject *>(self);
        for (int i = 0; i < ProjectMax::kFusionSkillCount; ++i)
        {
            if (btnObj == gSkillBtns[i])
            {
                auto *pu = GetPlayerUnit();
                if (Alive(pu))
                {
                    bool ok = ProjectMax::TriggerFusionSkill(pu, i);
                    if (!ok && i == 4 && ProjectMax::gFusionSkillCd[4] <= 0.0f)
                        gDevourWarnFlashTimer = 0.45f;
                }
                return;
            }
        }
    }
    if (auto orig = gOrigBtnOnPointerClick.load(std::memory_order_acquire))
        orig(self, eventData, method);
}

static Il2CppString *(*gExtraItemNameCb)(Il2CppObject *) = nullptr;
static void (*gExtraShowDetailCb)(Il2CppObject *, Il2CppObject *) = nullptr;
static Il2CppString *(*gExtraSpecialityCb)(Il2CppObject *) = nullptr;
static void (*gExtraConstructDicCb)(Il2CppObject *) = nullptr;
static Il2CppObject *(*gExtraQueryItemCb)(Il2CppObject *, const std::string &) = nullptr;

static Il2CppString *Hook_ItemGiveMeMyName0(void *self, const MethodInfo *method)
{
    if (self && IsFusionItemObj(reinterpret_cast<Il2CppObject *>(self)))
        return Il2cpp::NewString(IsGameVietnamese() ? kFusionNameVi : kFusionNameEn);
    if (self && gExtraItemNameCb)
    {
        if (auto *s = gExtraItemNameCb(reinterpret_cast<Il2CppObject *>(self)))
            return s;
    }
    if (auto orig = gOrigItemGiveName0.load(std::memory_order_acquire))
        return orig(self, method);
    return Il2cpp::NewString("");
}

static void Hook_InventoryButtonCheckSync(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigInvBtnCheck.load(std::memory_order_acquire))
        orig(self, method);
    if (self)
        gActiveDetailInvPtr = reinterpret_cast<uintptr_t>(self);
    gLastDetailInvItemPtr = 0;
    SyncInventoryDetailPanelVisuals();
}

static void Hook_InventoryShowDetail(void *self, void *idDisplayer, const MethodInfo *method)
{
    if (auto orig = gOrigInvShowDetail.load(std::memory_order_acquire))
        orig(self, idDisplayer, method);
    if (self)
    {
        gActiveDetailInvPtr = reinterpret_cast<uintptr_t>(self);
        ApplyInventoryDetailOverlayForInv(reinterpret_cast<Il2CppObject *>(self),
                                          reinterpret_cast<Il2CppObject *>(idDisplayer));
        if (gExtraShowDetailCb)
            gExtraShowDetailCb(reinterpret_cast<Il2CppObject *>(self),
                               reinterpret_cast<Il2CppObject *>(idDisplayer));
    }
    gLastDetailInvItemPtr = 0;
    SyncInventoryDetailPanelVisuals();
}

static Il2CppString *Hook_InventoryGiveSpeciality(void *self, void *itemArg, const MethodInfo *method)
{
    if (itemArg && IsFusionItemObj(reinterpret_cast<Il2CppObject *>(itemArg)))
        return Il2cpp::NewString(IsGameVietnamese() ? kFusionSpecialVi : kFusionSpecialEn);
    if (itemArg && gExtraSpecialityCb)
    {
        if (auto *s = gExtraSpecialityCb(reinterpret_cast<Il2CppObject *>(itemArg)))
            return s;
    }
    if (auto orig = gOrigInvSpeciality.load(std::memory_order_acquire))
        return orig(self, itemArg, method);
    return Il2cpp::NewString("");
}

static void Hook_PcmInit(void *self, void *unitArg, const MethodInfo *method)
{
    static thread_local bool sInPcmInit = false;
    auto orig = gOrigPcmInit.load(std::memory_order_acquire);
    if (!orig) return;
    if (!sInPcmInit && gFusionActive && self && unitArg == GetPlayerUnit() && Alive(ProjectMax::gPMaxUnit))
    {
        sInPcmInit = true;
        PrepareMaxUnitForStatusSheet(GetPlayerUnit());
        orig(self, ProjectMax::gPMaxUnit, method);
        sInPcmInit = false;
        return;
    }
    orig(self, unitArg, method);
}

static void Hook_PcmUpdateInfo0(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigPcmUpdate0.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_PcmUpdateInfo1(void *self, void *unitArg, const MethodInfo *method)
{
    static thread_local bool sInPcmUpd = false;
    auto orig = gOrigPcmUpdate1.load(std::memory_order_acquire);
    if (!orig) return;
    if (!sInPcmUpd && gFusionActive && self && unitArg == GetPlayerUnit() && Alive(ProjectMax::gPMaxUnit))
    {
        sInPcmUpd = true;
        PrepareMaxUnitForStatusSheet(GetPlayerUnit());
        orig(self, ProjectMax::gPMaxUnit, method);
        sInPcmUpd = false;
        return;
    }
    orig(self, unitArg, method);
}

static void Hook_PcmOnMyInfo(void *self, const MethodInfo *method)
{
    static thread_local bool sInPcmMy = false;
    if (!sInPcmMy && gFusionActive && self && Alive(ProjectMax::gPMaxUnit))
    {
        sInPcmMy = true;
        auto *pcm = reinterpret_cast<Il2CppObject *>(self);
        PrepareMaxUnitForStatusSheet(GetPlayerUnit());
        WriteObj(pcm, "CurrentUnit", ProjectMax::gPMaxUnit);
        InvokeMethod(pcm, "On_CompanionInfo_Button", nullptr, 0);
        sInPcmMy = false;
        return;
    }
    if (auto orig = gOrigPcmMyInfo.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_IdmConstructDic(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigIdmConstructDic.load(std::memory_order_acquire))
        orig(self, method);
    if (self)
    {
        try { EnsureFusionItemRegistered(true, reinterpret_cast<Il2CppObject *>(self)); } catch (...) {}
        if (gExtraConstructDicCb)
        {
            try { gExtraConstructDicCb(reinterpret_cast<Il2CppObject *>(self)); } catch (...) {}
        }
    }
}

static Il2CppObject *Hook_IdmQueryItem(void *self, Il2CppString *idStr, const MethodInfo *method)
{
    static thread_local bool sInQueryEnsure = false;
    if (!sInQueryEnsure && idStr && reinterpret_cast<uintptr_t>(idStr) >= 0x10000ULL)
    {
        std::string reqId = idStr->to_string();
        if (reqId == kFusionItemId)
        {
            sInQueryEnsure = true;
            try
            {
                EnsureFusionItemRegistered(true, reinterpret_cast<Il2CppObject *>(self));
            }
            catch (...) {}
            sInQueryEnsure = false;
            if (Alive(gFusionItemData))
                return gFusionItemData;
        }
        if (gExtraQueryItemCb)
        {
            sInQueryEnsure = true;
            Il2CppObject *res = nullptr;
            try { res = gExtraQueryItemCb(reinterpret_cast<Il2CppObject *>(self), reqId); } catch (...) {}
            sInQueryEnsure = false;
            if (res)
                return res;
        }
    }
    if (auto orig = gOrigIdmQueryItem.load(std::memory_order_acquire))
        return orig(self, idStr, method);
    return nullptr;
}

static void (*gOnBeforeGoToSceneCb)() = nullptr;

static void Hook_GoToScene(void *self, Il2CppString *sceneName, bool isLoad, int32_t spawnIdx, const MethodInfo *method)
{
    static thread_local bool sInGoToScene = false;
    if (!sInGoToScene)
    {
        sInGoToScene = true;
        if (gOnBeforeGoToSceneCb)
        {
            try { gOnBeforeGoToSceneCb(); } catch (...) {}
        }
        try
        {
            if (gFusionActive || ProjectMax::gFusionModeActive || gSavedStats.valid ||
            !gSavedPlayerHpBars.empty() || Alive(gHudPanelGo))
            {
                gPendingSilentRefuse = true;
                ExitFusion(GetPlayerUnit(), ProjectMax::gPMaxUnit, true);
            }
        }
        catch (...) {}
        sInGoToScene = false;
    }
    if (auto orig = gOrigGoToScene.load(std::memory_order_acquire))
        orig(self, sceneName, isLoad, spawnIdx, method);
}

template <int Idx>
static void Hook_ControllerSuppress(void *self, const MethodInfo *method)
{
    if (gFusionActive || gExternalSuppressControls.load(std::memory_order_acquire))
        return;
    if (auto fn = gCtrlHooks[Idx].orig)
        fn(self, method);
}

static void Hook_UnitIncreaseHunger(void *self, float amt, const MethodInfo *method)
{
    if (gFusionActive && self && reinterpret_cast<uintptr_t>(self) == gFusedPlayerPtr)
        return;
    if (auto orig = gOrigUnitIncHunger.load(std::memory_order_acquire))
        orig(self, amt, method);
}

static void Hook_UnitIncreaseThirst(void *self, float amt, const MethodInfo *method)
{
    if (gFusionActive && self && reinterpret_cast<uintptr_t>(self) == gFusedPlayerPtr)
        return;
    if (auto orig = gOrigUnitIncThirst.load(std::memory_order_acquire))
        orig(self, amt, method);
}

static void Hook_UnitTryCombatHungerThirst(void *self, const MethodInfo *method)
{
    if (gFusionActive && self && reinterpret_cast<uintptr_t>(self) == gFusedPlayerPtr)
        return;
    if (auto orig = gOrigUnitCombatHT.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_UiUpdateHungerThirstStatus(void *self, const MethodInfo *method)
{
    if (gFusionActive)
    {
        if (auto *ui = reinterpret_cast<Il2CppObject *>(self); Alive(ui))
        {
            if (auto *hob = ReadObjField(ui, "Hungry_OB"); Alive(hob) && IsGOActiveSelf(hob))
                SetGOActive(hob, false);
            if (auto *tob = ReadObjField(ui, "Thirst_OB"); Alive(tob) && IsGOActiveSelf(tob))
                SetGOActive(tob, false);
        }
        return;
    }
    if (auto orig = gOrigUiUpdateHT.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_UnitUpdateStat(void *self, const MethodInfo *method)
{
    auto orig = gOrigUnitUpdateStat.load(std::memory_order_acquire);
    if (!orig) return;
    if (!gFusionActive || gInFusionStatOp || !self || reinterpret_cast<uintptr_t>(self) != gFusedPlayerPtr)
    {
        orig(self, method);
        return;
    }

    auto *pu = reinterpret_cast<Il2CppObject *>(self);
    auto *ud = ReadObjField(pu, "MyUnitData");
    float preMax = 0.0f, preCur = 0.0f;
    float preFrac = -1.0f;
    if (ud)
    {
        ReadValField<float>(pu, "Current_Max_HP", preMax);
        ReadValField<float>(ud, "Current_HP", preCur);
        if (preMax > 1.0f && preCur > 0.0f)
            preFrac = std::clamp(preCur / preMax, 0.0f, 1.0f);

        float targetOrig = ProjectMax::GetTargetMaxHp();
        float curOrig = 0.0f;
        if (ReadValField<float>(ud, "Origin_Max_HP", curOrig) && std::fabs(curOrig - targetOrig) > 1.0f)
            WriteValField<float>(ud, "Origin_Max_HP", targetOrig);
    }

    gInFusionStatOp = true;
    orig(self, method);
    gInFusionStatOp = false;

    if (ud && preFrac >= 0.0f && preMax > 1.0f)
    {
        float postMax = 0.0f, postCur = 0.0f;
        ReadValField<float>(pu, "Current_Max_HP", postMax);
        ReadValField<float>(ud, "Current_HP", postCur);
        if (postMax > 1.0f && std::fabs(postMax - preMax) > std::max(1.0f, preMax * 0.005f))
        {
            float targetCur = std::clamp(postMax * preFrac, 1.0f, postMax);
            if (std::fabs(postCur - targetCur) > 0.5f)
            {
                WriteValField<float>(ud, "Current_HP", targetCur);
                if (auto *ui = FindSingleton("UIManager"); Alive(ui))
                    InvokeMethod(ui, "Update_Players_HP", nullptr, 0);
            }
        }
    }
}

static bool IsGameplayReadyForHud(Il2CppObject *gm)
{
    if (!Alive(gm)) return false;
    bool loadingOn = false, allLoading = false, dataLoaded = false, gameStarted = false, lsAct = false;
    ReadValField<bool>(gm, "LoadingModeOn", loadingOn);
    ReadValField<bool>(gm, "ALL_Data_Loading", allLoading);
    ReadValField<bool>(gm, "Data_Loaded", dataLoaded);
    ReadValField<bool>(gm, "Game_Started", gameStarted);
    if (auto *ls = ReadObjField(gm, "LoadingScreenOB"); Alive(ls))
    {
        if (auto *r = InvokeMethod(ls, "get_activeInHierarchy", nullptr, 0))
            lsAct = Il2cpp::GetUnboxedValue<bool>(r);
    }
    return dataLoaded && gameStarted && !loadingOn && !allLoading && !lsAct && Alive(GetPlayerUnit());
}

static std::string FormatIntWithCommas(int64_t val)
{
    std::string raw = std::to_string(std::max<int64_t>(0, val));
    std::string out;
    out.reserve(raw.size() + 8);
    int cnt = 0;
    for (int i = static_cast<int>(raw.size()) - 1; i >= 0; --i)
    {
        if (cnt > 0 && (cnt % 3) == 0)
            out.push_back(',');
        out.push_back(raw[static_cast<size_t>(i)]);
        ++cnt;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

static void SyncMutationMailButtonVisual(Il2CppObject *gm, float dt)
{
    auto *ui = FindSingleton("UIManager");
    if (!Alive(ui))
    {
        gSavedMailImgs.clear();
        gMailBlinkActive = false;
        return;
    }
    auto *mailBtnGo = ReadObjField(ui, "SystemMessageButton");
    auto *msgNumTxt = ReadObjField(ui, "MessageNumDisplayer");
    auto *sysMsgs   = ReadObjField(ui, "Current_System_Messages");

    bool inGameplay = IsGameplayReadyForHud(gm);
    int pendingMut = inGameplay ? ProjectMax::GetPendingMutationCount() : 0;
    int realCnt = sysMsgs ? ListGetCount(sysMsgs) : 0;

    // Prune dead cached Image pointers on scene change
    for (size_t i = 0; i < gSavedMailImgs.size(); )
    {
        if (!Alive(gSavedMailImgs[i].img))
            gSavedMailImgs.erase(gSavedMailImgs.begin() + static_cast<ptrdiff_t>(i));
        else
            ++i;
    }

    auto collectMailImages = [&](Il2CppObject *rootGo) {
        if (!Alive(rootGo)) return;
        auto *imgCls = FindUiClass("UnityEngine.UI.Image");
        if (!imgCls) return;
        auto *rootTr = GetTr(rootGo);
        if (!rootTr) return;

        auto visit = [&](auto &selfRef, Il2CppObject *tr) -> void {
            if (!Alive(tr)) return;
            if (auto *go = GetGO(tr); Alive(go))
            {
                if (auto *im = GetComp(go, imgCls); Alive(im))
                {
                    bool known = false;
                    for (const auto &ex : gSavedMailImgs)
                    {
                        if (ex.img == im) { known = true; break; }
                    }
                    if (!known)
                    {
                        MFColor oc{1.0f, 1.0f, 1.0f, 1.0f};
                        if (auto *cb = InvokeMethod(im, "get_color", nullptr, 0))
                            oc = Il2cpp::GetUnboxedValue<MFColor>(cb);
                        bool badgeLike = (oc.r > 0.65f && oc.g < 0.45f);
                        gSavedMailImgs.push_back({im, Il2cpp::GC::RetainObject(im), oc, badgeLike});
                    }
                }
            }
            int cc = 0;
            if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
                cc = Il2cpp::GetUnboxedValue<int>(r);
            for (int i = 0; i < cc; ++i)
            {
                void *ia[1] = {&i};
                if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1); Alive(ch))
                    selfRef(selfRef, ch);
            }
        };
        visit(visit, rootTr);
    };

    if (inGameplay && pendingMut > 0 && Alive(mailBtnGo))
    {
        gMailBlinkActive = true;
        gMailBlinkTime += dt;
        collectMailImages(mailBtnGo);
        if (!IsGOActiveSelf(mailBtnGo))
            SetGOActive(mailBtnGo, true);
        if (Alive(msgNumTxt))
        {
            int shown = std::min(realCnt + pendingMut, 9);
            std::string wantStr = std::to_string(shown);
            std::string curStr;
            if (auto *ro = InvokeMethod(msgNumTxt, "get_text", nullptr, 0))
                curStr = reinterpret_cast<Il2CppString *>(ro)->to_string();
            if (curStr != wantStr)
            {
                void *ta[1] = {Il2cpp::NewString(wantStr.c_str())};
                InvokeMethod(msgNumTxt, "set_text", ta, 1);
            }
        }
        float pulse = 0.5f + 0.5f * std::sin(gMailBlinkTime * 6.5f);
        for (const auto &entry : gSavedMailImgs)
        {
            if (!Alive(entry.img)) continue;
            MFColor c = entry.isBadgeLike
                ? MFColor{0.06f + 0.30f * pulse, 0.78f + 0.22f * pulse, 0.18f + 0.24f * pulse, entry.origColor.a}
                : MFColor{0.22f + 0.44f * pulse, 0.85f + 0.15f * pulse, 0.28f + 0.32f * pulse, entry.origColor.a};
            void *ca[1] = {&c};
            InvokeMethod(entry.img, "set_color", ca, 1);
        }
    }
    else if (gMailBlinkActive)
    {
        gMailBlinkActive = false;
        gMailBlinkTime = 0.0f;
        for (const auto &entry : gSavedMailImgs)
        {
            if (!Alive(entry.img)) continue;
            MFColor oc = entry.origColor;
            void *ca[1] = {&oc};
            InvokeMethod(entry.img, "set_color", ca, 1);
        }
        gSavedMailImgs.clear();
        InvokeMethod(ui, "CheckSystemMessage", nullptr, 0);
    }
}

static void SyncCompanionStatusSheetDamage()
{
    auto *ui = FindSingleton("UIManager");
    if (!Alive(ui)) return;
    auto *screen = ReadObjField(ui, "Perk_CharInfo_Screen");
    if (!Alive(screen) || !IsGOActiveInHierarchy(screen)) return;
    auto *pcm = ReadObjField(ui, "MyPCM");
    if (!Alive(pcm)) return;
    auto *curUnit = ReadObjField(pcm, "CurrentUnit");
    if (!Alive(curUnit) || curUnit != ProjectMax::gPMaxUnit) return;
    auto *dmgTxt = ReadObjField(pcm, "Damage_Text");
    if (!Alive(dmgTxt)) return;

    float effDmg = ProjectMax::GetEffectiveMaxTrueDmg(curUnit, 0);
    std::string dmgNum = FormatIntWithCommas(static_cast<int64_t>(std::llround(effDmg)));

    std::string curText;
    if (auto *ro = InvokeMethod(dmgTxt, "get_text", nullptr, 0))
        curText = reinterpret_cast<Il2CppString *>(ro)->to_string();

    std::string prefix = IsGameVietnamese() ? "S\xC3\xA1t th\xC6\xB0\xC6\xA1ng" : "Damage";
    size_t colonPos = curText.find(':');
    if (colonPos != std::string::npos && colonPos > 0 && colonPos < 48)
        prefix = curText.substr(0, colonPos);

    std::string trueLbl = IsGameVietnamese() ? " (Chu\xE1\xBA\xA9n)" : " (True)";
    std::string wantText = prefix + ": <color=#73FF42>" + dmgNum + "</color>" + trueLbl;
    if (curText != wantText)
    {
        bool rt = true;
        void *ra[1] = {&rt};
        InvokeMethod(dmgTxt, "set_supportRichText", ra, 1);
        void *ta[1] = {Il2cpp::NewString(wantText.c_str())};
        InvokeMethod(dmgTxt, "set_text", ta, 1);
    }
}

static void WidenPovSlider(Il2CppObject *sysOpt)
{
    if (!Alive(sysOpt)) return;
    auto *slider = ReadObjField(sysOpt, "POV_Scaler");
    if (!Alive(slider)) return;

    float curMax = 0.0f;
    if (auto *r = InvokeMethod(slider, "get_maxValue", nullptr, 0))
        curMax = Il2cpp::GetUnboxedValue<float>(r);
    if (curMax < kExpandedPovSliderMax - 0.01f)
    {
        float newMax = kExpandedPovSliderMax;
        void *ma[1] = {&newMax};
        InvokeMethod(slider, "set_maxValue", ma, 1);
    }
    bool whole = true;
    if (auto *rw = InvokeMethod(slider, "get_wholeNumbers", nullptr, 0))
        whole = Il2cpp::GetUnboxedValue<bool>(rw);
    if (whole)
    {
        bool f = false;
        void *wa[1] = {&f};
        InvokeMethod(slider, "set_wholeNumbers", wa, 1);
    }
}

static void Hook_UiCheckSystemMessage(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigUiCheckSysMsg.load(std::memory_order_acquire))
        orig(self, method);
    auto *ui = reinterpret_cast<Il2CppObject *>(self);
    if (!Alive(ui)) return;
    int pendingMut = ProjectMax::GetPendingMutationCount();
    if (pendingMut <= 0) return;
    if (auto *btnGo = ReadObjField(ui, "SystemMessageButton"); Alive(btnGo))
        SetGOActive(btnGo, true);
    if (auto *numTxt = ReadObjField(ui, "MessageNumDisplayer"); Alive(numTxt))
    {
        auto *sysMsgs = ReadObjField(ui, "Current_System_Messages");
        int realCnt = sysMsgs ? ListGetCount(sysMsgs) : 0;
        int shown = std::min(realCnt + pendingMut, 9);
        void *ta[1] = {Il2cpp::NewString(std::to_string(shown).c_str())};
        InvokeMethod(numTxt, "set_text", ta, 1);
    }
}

static void Hook_UiDisplayCurrentMessage(void *self, const MethodInfo *method)
{
    if (ProjectMax::GetPendingMutationCount() > 0)
    {
        ProjectMax::SetMutationPickerOpen(true);
        return;
    }
    if (auto orig = gOrigUiDisplayCurMsg.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_SysOptProfileToUi(void *self, const MethodInfo *method)
{
    WidenPovSlider(reinterpret_cast<Il2CppObject *>(self));
    if (auto orig = gOrigSysOptProfileToUi.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_SysOptSetPov(void *self, const MethodInfo *method)
{
    WidenPovSlider(reinterpret_cast<Il2CppObject *>(self));
    if (auto orig = gOrigSysOptSetPov.load(std::memory_order_acquire))
        orig(self, method);

    auto *gm = GetGameManager();
    auto *save = Alive(gm) ? ReadObjField(gm, "MySaveData") : nullptr;
    if (!Alive(save)) return;

    bool zoomMode = false;
    ReadValField<bool>(save, "ZoomModeEnabled", zoomMode);
    if (zoomMode) return;

    float povScaler = 0.0f;
    ReadValField<float>(save, "POV_Scaler_", povScaler);
    float targetPov = (povScaler * 0.175f + 1.0f) * 0.325f;
    if (auto *cm = FindSingleton("CameraManager"); Alive(cm))
    {
        WriteValField<float>(cm, "BasicPOV", targetPov);
        if (auto *vcam = ReadObjField(cm, "My_V_Cam"); Alive(vcam))
        {
            void *za[1] = {&targetPov};
            InvokeMethod(cm, "Cam_Zoom", za, 1);
        }
    }
}

static void TickInGame(Il2CppObject *gm, Il2CppObject *pu, Il2CppObject *mando, float dt);

static void InstallHooks()
{
    Patch270129::gCustomDisplayItemOverlayCb = SyncUiFusionIconOverlay;
    Patch270129::gIsFusionActiveCb = IsFusionActive;
    ProjectMax::gExternalFusionTickCb = TickInGame;
    ProjectMax::gIsFusionEquippedCb = IsFusionCoreEquipped;
    ProjectMax::gOnFusionDevourSyncCb = OnFusionDevourSync;
    ::gPreSaveFusionSuspendCb = SuspendStatsForSave;
    ::gPostSaveFusionResumeCb = ResumeStatsAfterSave;

    if (gHooksInstalled.exchange(true))
        return;

    int okBtn = 0;
    if (auto *btnCls = FindUiClass("UnityEngine.UI.Button"))
    {
        if (auto *m = FindMethodNG(btnCls, "OnPointerClick", 1); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_ButtonOnPointerClick), &tramp) == 0 && tramp)
            {
                gOrigBtnOnPointerClick.store(reinterpret_cast<ButtonPointerClickFn>(tramp), std::memory_order_release);
                okBtn = 1;
            }
        }
    }

    int okName = 0;
    if (auto *itemCls = FindClassSmart("Item", "Assembly-CSharp.dll"))
    {
        if (auto *m = FindMethodNG(itemCls, "Give_Me_MyName", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_ItemGiveMeMyName0), &tramp) == 0 && tramp)
            {
                gOrigItemGiveName0.store(reinterpret_cast<GiveName0Fn>(tramp), std::memory_order_release);
                okName = 1;
            }
        }
    }

    int okInv = 0;
    if (auto *invCls = FindClassSmart("Inventory", "Assembly-CSharp.dll"))
    {
        if (auto *m = FindMethodNG(invCls, "Button_Check", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_InventoryButtonCheckSync), &tramp) == 0 && tramp)
            {
                gOrigInvBtnCheck.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okInv;
            }
        }
        if (auto *mDet = FindMethodNG(invCls, "Show_This_ID_Detail", 1); mDet && mDet->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mDet->methodPointer, reinterpret_cast<void *>(Hook_InventoryShowDetail), &tramp) == 0 && tramp)
            {
                gOrigInvShowDetail.store(reinterpret_cast<Void1Fn>(tramp), std::memory_order_release);
                ++okInv;
            }
        }
        if (auto *mSp = FindMethodNG(invCls, "GiveMeItemSpeciality", 1); mSp && mSp->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mSp->methodPointer, reinterpret_cast<void *>(Hook_InventoryGiveSpeciality), &tramp) == 0 && tramp)
            {
                gOrigInvSpeciality.store(reinterpret_cast<Str1Fn>(tramp), std::memory_order_release);
                ++okInv;
            }
        }
    }

    int okPcm = 0;
    if (auto *pcmCls = FindClassSmart("Perk_CharInfo_Manager", "Assembly-CSharp.dll"))
    {
        if (auto *mInit = FindMethodNG(pcmCls, "Initialize", 1); mInit && mInit->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mInit->methodPointer, reinterpret_cast<void *>(Hook_PcmInit), &tramp) == 0 && tramp)
            {
                gOrigPcmInit.store(reinterpret_cast<Void1Fn>(tramp), std::memory_order_release);
                ++okPcm;
            }
        }
        if (auto *m1 = FindMethodNG(pcmCls, "Update_This_Unit_Info", 1); m1 && m1->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m1->methodPointer, reinterpret_cast<void *>(Hook_PcmUpdateInfo1), &tramp) == 0 && tramp)
            {
                gOrigPcmUpdate1.store(reinterpret_cast<Void1Fn>(tramp), std::memory_order_release);
                ++okPcm;
            }
        }
        else if (auto *m0 = FindMethodNG(pcmCls, "Update_This_Unit_Info", 0); m0 && m0->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m0->methodPointer, reinterpret_cast<void *>(Hook_PcmUpdateInfo0), &tramp) == 0 && tramp)
            {
                gOrigPcmUpdate0.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okPcm;
            }
        }
        if (auto *mMy = FindMethodNG(pcmCls, "On_MyInfo_Button", 0); mMy && mMy->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mMy->methodPointer, reinterpret_cast<void *>(Hook_PcmOnMyInfo), &tramp) == 0 && tramp)
            {
                gOrigPcmMyInfo.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okPcm;
            }
        }
    }

    int okCtrl = 0;
    if (auto *ctrlCls = FindClassSmart("Controller", "Assembly-CSharp.dll"))
    {
        const char *const kNames[kMaxCtrlHooks] = {
            "Mobile_OnAttack", "Mobile_OnStrongAttack", "Mobile_OnTumble",
            "Mobile_OnCharge", "Mobile_OnKinetic", "Mobile_OnSnipe",
            "Mobile_OnSwap", "Mobile_OnThrow", "Mobile_OnFav",
            "Mobile_Reload", "TryToUse_Ability1", "TryToUse_Ability2"
        };
        Void0Fn stubs[kMaxCtrlHooks] = {
            Hook_ControllerSuppress<0>, Hook_ControllerSuppress<1>, Hook_ControllerSuppress<2>,
            Hook_ControllerSuppress<3>, Hook_ControllerSuppress<4>, Hook_ControllerSuppress<5>,
            Hook_ControllerSuppress<6>, Hook_ControllerSuppress<7>, Hook_ControllerSuppress<8>,
            Hook_ControllerSuppress<9>, Hook_ControllerSuppress<10>, Hook_ControllerSuppress<11>
        };
        for (int i = 0; i < kMaxCtrlHooks; ++i)
        {
            if (auto *m = FindMethodNG(ctrlCls, kNames[i], 0); m && m->methodPointer)
            {
                void *tramp = nullptr;
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(stubs[i]), &tramp) == 0 && tramp)
                {
                    gCtrlHooks[i].orig = reinterpret_cast<Void0Fn>(tramp);
                    ++okCtrl;
                }
            }
        }
    }

    int okIdm = 0;
    if (auto *idmCls = FindClassSmart("ItemDataManager", "Assembly-CSharp.dll"))
    {
        if (auto *mDic = FindMethodNG(idmCls, "Construct_Dic", 0); mDic && mDic->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mDic->methodPointer, reinterpret_cast<void *>(Hook_IdmConstructDic), &tramp) == 0 && tramp)
            {
                gOrigIdmConstructDic.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okIdm;
            }
        }
        if (auto *mQ = FindMethodNG(idmCls, "QueryItem", 1); mQ && mQ->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mQ->methodPointer, reinterpret_cast<void *>(Hook_IdmQueryItem), &tramp) == 0 && tramp)
            {
                gOrigIdmQueryItem.store(reinterpret_cast<QueryItemFn>(tramp), std::memory_order_release);
                ++okIdm;
            }
        }
    }

    int okScene = 0;
    if (auto *smcCls = FindClassSmart("SceneManager_Custom", "Assembly-CSharp.dll"))
    {
        if (auto *mGo = FindMethodNG(smcCls, "GoToScene", 3); mGo && mGo->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mGo->methodPointer, reinterpret_cast<void *>(Hook_GoToScene), &tramp) == 0 && tramp)
            {
                gOrigGoToScene.store(reinterpret_cast<GoToSceneFn>(tramp), std::memory_order_release);
                okScene = 1;
            }
        }
    }

    int okSurvival = 0;
    if (auto *uCls = FindClassSmart("Unit", "Assembly-CSharp.dll"))
    {
        if (auto *mH = FindMethodNG(uCls, "IncreaseHunger", 1); mH && mH->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mH->methodPointer, reinterpret_cast<void *>(Hook_UnitIncreaseHunger), &tramp) == 0 && tramp)
            {
                gOrigUnitIncHunger.store(reinterpret_cast<VoidFloat1Fn>(tramp), std::memory_order_release);
                ++okSurvival;
            }
        }
        if (auto *mT = FindMethodNG(uCls, "IncreaseThirst", 1); mT && mT->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mT->methodPointer, reinterpret_cast<void *>(Hook_UnitIncreaseThirst), &tramp) == 0 && tramp)
            {
                gOrigUnitIncThirst.store(reinterpret_cast<VoidFloat1Fn>(tramp), std::memory_order_release);
                ++okSurvival;
            }
        }
        if (auto *mC = FindMethodNG(uCls, "Try_Combat_Hunger_Thirst", 0); mC && mC->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mC->methodPointer, reinterpret_cast<void *>(Hook_UnitTryCombatHungerThirst), &tramp) == 0 && tramp)
            {
                gOrigUnitCombatHT.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okSurvival;
            }
        }
        if (auto *mUpd = FindMethodNG(uCls, "UpdateStat", 0); mUpd && mUpd->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mUpd->methodPointer, reinterpret_cast<void *>(Hook_UnitUpdateStat), &tramp) == 0 && tramp)
            {
                gOrigUnitUpdateStat.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okSurvival;
            }
        }
    }
    if (auto *uiCls = FindClassSmart("UIManager", "Assembly-CSharp.dll"))
    {
        if (auto *mU = FindMethodNG(uiCls, "UpdateHungerThristStatus", 0); mU && mU->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mU->methodPointer, reinterpret_cast<void *>(Hook_UiUpdateHungerThirstStatus), &tramp) == 0 && tramp)
            {
                gOrigUiUpdateHT.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okSurvival;
            }
        }
        if (auto *mChk = FindMethodNG(uiCls, "CheckSystemMessage", 0); mChk && mChk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mChk->methodPointer, reinterpret_cast<void *>(Hook_UiCheckSystemMessage), &tramp) == 0 && tramp)
            {
                gOrigUiCheckSysMsg.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okInv;
            }
        }
        if (auto *mDisp = FindMethodNG(uiCls, "DisplayCurrentMessage", 0); mDisp && mDisp->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mDisp->methodPointer, reinterpret_cast<void *>(Hook_UiDisplayCurrentMessage), &tramp) == 0 && tramp)
            {
                gOrigUiDisplayCurMsg.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okInv;
            }
        }
    }

    int okOpt = 0;
    if (auto *optCls = FindClassSmart("SystemOption", "Assembly-CSharp.dll"))
    {
        if (auto *mProf = FindMethodNG(optCls, "Profile_To_UI", 0); mProf && mProf->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mProf->methodPointer, reinterpret_cast<void *>(Hook_SysOptProfileToUi), &tramp) == 0 && tramp)
            {
                gOrigSysOptProfileToUi.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okOpt;
            }
        }
        if (auto *mPov = FindMethodNG(optCls, "SetPOV", 0); mPov && mPov->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mPov->methodPointer, reinterpret_cast<void *>(Hook_SysOptSetPov), &tramp) == 0 && tramp)
            {
                gOrigSysOptSetPov.store(reinterpret_cast<Void0Fn>(tramp), std::memory_order_release);
                ++okOpt;
            }
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "MaxFusion: Installed hooks (Btn=%d ItemName=%d Inv=%d PCM=%d Idm=%d/2 Scene=%d Survival=%d/5 Opt=%d/2 Ctrl=%d/%d)",
                        okBtn, okName, okInv, okPcm, okIdm, okScene, okSurvival, okOpt, okCtrl, kMaxCtrlHooks);
}

// ============================================================
// Per-Frame Ticks (Early Item DB Registration + In-Game State Sync)
// ============================================================
static void TickInGame(Il2CppObject *gm, Il2CppObject *pu, Il2CppObject *mando, float dt)
{
    EnsureFusionItemRegistered();
    if (Alive(pu))
        MigrateLegacyTrinketFusionCore(pu);
    SyncInventoryDetailPanelVisuals();
    SyncMutationMailButtonVisual(gm, dt);
    SyncCompanionStatusSheetDamage();

    if (auto *opt = FindSingleton("SystemOption"); Alive(opt))
        WidenPovSlider(opt);

    bool wantFuse = Alive(pu) && IsFusionCoreEquipped(pu);
    uintptr_t puPtr = reinterpret_cast<uintptr_t>(pu);

    if (wantFuse)
    {
        if (!gFusionActive || gFusedPlayerPtr != puPtr)
        {
            bool silent = gPendingSilentRefuse;
            gPendingSilentRefuse = false;
            if (gFusionActive)
                ExitFusion(nullptr, mando, true);
            EnterFusion(pu, mando, silent);
        }
        else
        {
            EnforceCompanionMaxHidden(gm, mando);
            EnforceCachedPlayerSRsHidden();
            EnlargeFusedPlayerHpBar(pu);
            gHideGearSweepTimer += dt;
            bool doSweep = (gHideGearSweepTimer >= 0.50f);
            if (doSweep)
            {
                gHideGearSweepTimer = 0.0f;
                SaveAndHidePlayerVisuals(pu);
            }
            EnforceFusionHungerThirstFrozen(pu, doSweep);
            if (ProjectMax::gSave.evoLevel != gLastSyncedEvoLv ||
                std::fabs(ProjectMax::gSave.devouredMaxHp - gLastSyncedDevourHp) > 0.5f ||
                ProjectMax::gSave.mutationBuffIds.size() != gAppliedFusionBuffs.size())
            {
                ApplyMaxStatsToPlayer(pu);
            }
            SyncControllerSuppression(true);
            SyncFusionHudState(dt);
        }
    }
    else if (gFusionActive)
    {
        gPendingSilentRefuse = false;
        ExitFusion(pu, mando, false);
    }
}

static void TickEarlyRegister()
{
    Patch270129::gCustomDisplayItemOverlayCb = SyncUiFusionIconOverlay;
    Patch270129::gIsFusionActiveCb = IsFusionActive;
    ProjectMax::gExternalFusionTickCb = TickInGame;
    ProjectMax::gIsFusionEquippedCb = IsFusionCoreEquipped;
    ProjectMax::gOnFusionDevourSyncCb = OnFusionDevourSync;
    ::gPreSaveFusionSuspendCb = SuspendStatsForSave;
    ::gPostSaveFusionResumeCb = ResumeStatsAfterSave;

    EnsureFusionItemRegistered();

    auto *gm = GetGameManager();
    bool loadingOn = false, allLoading = false, dataLoaded = false, gameStarted = false, lsAct = false;
    if (gm)
    {
        ReadValField<bool>(gm, "LoadingModeOn", loadingOn);
        ReadValField<bool>(gm, "ALL_Data_Loading", allLoading);
        ReadValField<bool>(gm, "Data_Loaded", dataLoaded);
        ReadValField<bool>(gm, "Game_Started", gameStarted);
        if (auto *ls = ReadObjField(gm, "LoadingScreenOB"))
        {
            if (auto *r = InvokeMethod(ls, "get_activeInHierarchy", nullptr, 0))
                lsAct = Il2cpp::GetUnboxedValue<bool>(r);
        }
    }
    if (!gm || loadingOn || allLoading || !dataLoaded || !gameStarted || lsAct || !Alive(GetPlayerUnit()))
    {
        SyncMutationMailButtonVisual(gm, 0.016f);
        if (gFusionActive || ProjectMax::gFusionModeActive || gSavedStats.valid ||
            !gSavedPlayerHpBars.empty() || Alive(gHudPanelGo))
        {
            gPendingSilentRefuse = true;
            ExitFusion(nullptr, ProjectMax::gPMaxUnit, true);
        }
    }
    else if (!Alive(ProjectMax::gPMaxUnit))
    {
        SyncMutationMailButtonVisual(gm, 0.016f);
    }
}

} // namespace MaxFusion
