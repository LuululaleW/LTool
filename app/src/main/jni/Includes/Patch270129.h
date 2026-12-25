// Android-LibTool-New/app/src/main/jni/Includes/Patch270129.h
// C++17 / Patch270129.h / Android ARM64 IL2CPP / com.LunariteStudio.WastelandStory
// Backports Wasteland Story 27.01.29 ("Coolest Hotfix #5", Nov 23) onto clean 27.01.17 base:
// 1. Equipment Level Check System fix (Can_I_EquipThis Lv>100 shared-item discount + ELF sub->add patch)
// 2. Perk "Trapper" fix (activates 2nd bear trap in SummonMine_Trapper)
// 3. Quest "Time Attacker 4" fix (LambBossFight.LambKilled <= 6h -> TimeAttacker_4_Clear_ + Achievement)
// 4. Mayhem Buffs: buffed Grease Monkey (50 kills / +40% enhance / -35% Jox fail) + new Colossal Bastion
// 5. New Prestige Item: Predator Heavy Shield (+ Arctic Edition) w/ 25x44 RawImage UI/World overlays & passives
// 6. Full 27.01.29 UpdateNote changelog (Coolest Hotfix #5) in UIManager.Open_UpdateNote
#pragma once

#include "PredatorShieldAssets.h"
#include <algorithm>
#include <android/log.h>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#if defined(__ANDROID__) || defined(__linux__)
#include <fstream>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace Patch270129
{

struct P29Vec2 { float x, y; };
struct P29Vec3 { float x, y, z; };
struct P29Color { float r, g, b, a; };
struct P29Color32 { uint8_t r, g, b, a; };

static inline void WriteObjField(Il2CppObject *inst, const char *fieldName, Il2CppObject *valObj)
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

static inline Il2CppObject *ClassSysType(Il2CppClass *cls)
{
    if (!cls) return nullptr;
    auto *t = Il2cpp::GetClassType(cls);
    return t ? Il2cpp::GetTypeObject(t) : nullptr;
}

static inline void ListAddObj(Il2CppObject *list, Il2CppObject *item)
{
    if (!list || !item)
        return;
    void *args[1] = {item};
    InvokeMethod(list, "Add", args, 1);
}

static inline bool IsUnityObjAlive(Il2CppObject *obj)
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

static inline Il2CppObject *InstantiateUnityObject(Il2CppObject *original)
{
    if (!original)
        return nullptr;
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sInst1 = nullptr;
    static MethodInfo *sDontDestroy = nullptr;
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sInst1 && sObjCls) sInst1 = FindMethodNG(sObjCls, "Instantiate", 1);
    if (!sDontDestroy && sObjCls) sDontDestroy = FindMethodNG(sObjCls, "DontDestroyOnLoad", 1);
    if (!sInst1)
        return nullptr;
    void *a[1] = {original};
    Il2CppException *exc = nullptr;
    auto *clone = Il2cpp::RuntimeInvoke(sInst1, nullptr, a, &exc);
    if (exc || !clone)
        return nullptr;
    if (sDontDestroy)
    {
        void *da[1] = {clone};
        Il2CppException *dexc = nullptr;
        Il2cpp::RuntimeInvoke(sDontDestroy, nullptr, da, &dexc);
    }
    return clone;
}

static inline void SetStringDataTexts(Il2CppObject *sd, const std::string &en, const std::string &kor)
{
    if (!sd)
        return;
    WriteStrField(sd, "text", en);
    if (!kor.empty())
        WriteStrField(sd, "text_KOR", kor);
}

static inline std::string ToLowerAscii(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ============================================================
// Embedded 25x44 RGBA32 Texture2D cache for Predator Heavy Shields
// ============================================================
static std::vector<std::shared_ptr<Il2CppObject>> gPinnedObjs;
static Il2CppObject *gPredatorTexStd = nullptr;
static Il2CppObject *gPredatorTexArctic = nullptr;
static Il2CppObject *gPredatorItemStd = nullptr;
static Il2CppObject *gPredatorItemArctic = nullptr;
static Il2CppObject *gColossalCard = nullptr;
static Il2CppObject *gColossalShieldBuff = nullptr;
static void (*gCustomDisplayItemOverlayCb)(Il2CppObject *, Il2CppObject *) = nullptr;
static void (*gCustomDisplayItemOverlayCb2)(Il2CppObject *, Il2CppObject *) = nullptr;
static void (*gCustomDisplayItemOverlayCb3)(Il2CppObject *, Il2CppObject *) = nullptr;
static bool (*gIsFusionActiveCb)() = nullptr;
inline bool (*gIsVehicleMountedCb)() = nullptr;
inline bool (*gDeathJobImmunityActiveCb)() = nullptr;
inline bool (*gDeathJobShouldBlockTakeDmgCb)(Il2CppObject *pu, float dmg, Il2CppObject *fromUnit, int ds) = nullptr;
inline bool (*gDeathJobShouldBlockAddBuffCb)(Il2CppObject *pu, Il2CppObject *buff, Il2CppObject *fromUnit) = nullptr;
inline bool (*gDeathJobShouldBlockAnyAddBuffCb)(Il2CppObject *pu, Il2CppObject *target, Il2CppObject *buff, Il2CppObject *fromUnit) = nullptr;
inline void (*gDeathJobPreTakeDmgAnyCb)(Il2CppObject *pu, Il2CppObject *target, float dmg, Il2CppObject *fromUnit) = nullptr;
inline bool (*gMutantCanEquipFilterCb)(Il2CppObject *inv, Il2CppObject *targetItem) = nullptr;
inline bool (*gMutantInterceptAddBuffCb)(Il2CppObject *pu, Il2CppObject *buff, Il2CppObject *fromUnit) = nullptr;
inline bool (*gMutantInterceptTakeDmgCb)(Il2CppObject *pu, float dmg, Il2CppObject *fromUnit, int ds) = nullptr;
using OnUnitDamagedCbFn = void (*)(Il2CppObject *victim, float damage, Il2CppObject *attacker);
static OnUnitDamagedCbFn gOnUnitDamagedCb = nullptr;
static std::atomic<bool> gChristmasEventEnabled{true};

static Il2CppObject *CreateRgba32Texture(const uint32_t *rgba, int w, int h)
{
    auto *texCls = Il2cpp::FindClass("UnityEngine.Texture2D");
    auto *col32Cls = Il2cpp::FindClass("UnityEngine.Color32");
    if (!texCls || !col32Cls)
        return nullptr;
    auto *tex = Il2cpp::NewObject(texCls);
    if (!tex)
        return nullptr;
    int fmt = 4; // TextureFormat.RGBA32
    bool mip = false;
    void *ctorArgs[4] = {&w, &h, &fmt, &mip};
    auto *ctor = FindMethodNG(texCls, ".ctor", 4);
    if (!ctor)
        return nullptr;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, tex, ctorArgs, &exc);
    if (exc)
        return nullptr;

    auto *arr = Il2cpp::ArrayNewGeneric<P29Color32>(col32Cls, static_cast<il2cpp_array_size_t>(w * h));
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

    int fm = 0; // FilterMode.Point
    void *fmArgs[1] = {&fm};
    InvokeMethod(tex, "set_filterMode", fmArgs, 1);

    bool uMip = false, noRead = false;
    void *apArgs[2] = {&uMip, &noRead};
    InvokeMethod(tex, "Apply", apArgs, 2);

    int hf = 61; // HideFlags.HideAndDontSave
    void *hfArgs[1] = {&hf};
    InvokeMethod(tex, "set_hideFlags", hfArgs, 1);

    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(tex));
    return tex;
}

static void EnsurePredatorTextures()
{
    if (!gPredatorTexStd)
        gPredatorTexStd = CreateRgba32Texture(kPredatorShieldRGBA, kPredatorShieldW, kPredatorShieldH);
    if (!gPredatorTexArctic)
        gPredatorTexArctic = CreateRgba32Texture(kPredatorShieldArcticRGBA, kPredatorShieldArcticW, kPredatorShieldArcticH);
}

// ============================================================
// Text Constants (Exact Verbatim 27.01.29 Strings)
// ============================================================
static const char *kUpdateNoteEn =
    "Hotfix #1 (October 30)\n"
    "- Removed Arabic language support. (Too many errors!)\n"
    "- Fixed various bugs.\n"
    "- Fixed a bug preventing access to the in-game store.\n\n"
    "Hotfix #2 (November 2)\n"
    "- Various additional bug fixes.\n"
    "- Relaxed security system detection.\n"
    "- Arena bug fixes.\n"
    "- Additional increase in EXP gained at low levels.\n"
    "- Fixed a visual bug with the Ivory Corsair Outfit.\n\n"
    "Hotfix #3 (November 4)\n"
    "- Fixed a crash bug\n"
    "- Fixed a bug where bullets would vanish during reloading\n\n"
    "<color=red>Even Hotter Hotfix #4 (November 10)</color>\n"
    "- Added M700 Blue Edition.\n"
    "- New Prestige Item Set: Predator Armor.\n"
    "- Buffed the \"Master Necromancer\" Mayhem Augment, Necro unit damage increased by 25%.\n"
    "- Added a \"Critical Super Reload\" bonus that scales with reload speed.\n"
    "- Reduced the probability that a villager’s equipment will disappear upon their death.\n"
    "- Added new Mayhem Augments: Healing Boom, Ion Cannon, Crit Crazy\n"
    "- Damage display system improved: Numbers can be smaller!?\n"
    "- Another Cloud & Crash Fix....Dayum! \n\n"
    "<color=cyan>Coolest Hotfix #5 (November 23)</color>\n"
    "- Preparing for Apple App Store (iOS) Update (Scheduled release date: December 19)\n"
    "- New Prestige Item: Predator Shield\n"
    "- Various Bug Fixes! \n"
    "- Bug fixes for \"Time Attacker 4\".\n"
    "- Bug fixes for the \"Trapper\" perk!\n"
    "- Bug fixes for equipment level check system!\n"
    "- Mayhem Argument Buffed: Greasy Monkey\n"
    "- New Mayhem Argument: Collosal Barrier \n\n"
    "<color=yellow>Hotfix #6: By The Obsessed, Update-Addicted Dev</color>\n"
    "- Buffed the Time Dilation sub-perk \"Breaking Point\".\n"
    "- Increased Mastery XP gain for the Time Dilation ability.\n"
    "- Increased the maximum range of melee special attacks by 25%.\n"
    "- Reduced initial loading and authentication times.\n\n"
    "<color=magenta>Hotfix #7: Daily Hotfixes!? How Cool Is That?! :D (November 26)</color>\n"
    "- Time authentication/Server access critical bug fixed.\n"
    "- Minor bugs fixed.\n"
    "- Boss teleporting function disabled for end game players. (Beta)\n\n"
    "<color=lime>Hotfix #8: Again!?</color>\n"
    "- Miscellaneous bug fixes\n"
    "- Added a Lucky EXP boost event\n\n"
    "<color=purple>Hotfix #9: One last ninja update!!</color>\n"
    "- Extra minor bug fixes.\n"
    "- SCP-9309 Servitor Drone Buffed: Health, EXP Penalty removed. (+On Sale!)";

static const char *kUpdateNoteKor =
    "핫픽스 #1 (10월 30일)\n"
    "- 아랍어 지원 취소. (너무 많은 에러!)\n"
    "- 각종 버그 수정. \n"
    "- 유료 상점 접속 버그 수정. \n\n"
    "핫픽스 #2 (11월 2일)\n"
    "- 추가 각종 버그 수정.\n"
    "- 보안 시스템 감지 완화.\n"
    "- 아레나 버그 수정.\n"
    "- 저레벨 경험치 획득량 추가 증가.\n"
    "- 아이버리 해적 의상 비주얼 버그 수정.\n\n"
    "핫픽스 #3 (11월 4일)\n"
    "- 크래쉬 버그 수정\n"
    "- 재장전시 총알이 증발하는 버그 수정\n\n"
    "<color=red>더 뜨거운 핫픽스 #4 (11월 10일)</color>\n"
    "- M700 블루 에디션 추가.\n"
    "- 신규 프레스티지 아이템 세트: 프레데터 방어구 세트.\n"
    "- 대혼돈 강화 마스터 네크로멘서 버프, 네크로 유닛 피해량 +25% 증가.\n"
    "- 재장전 속도에 비례한 치명적인 재장전 보너스 추가. \n"
    "- 마을 주민이 사망시 장비가 사라질 확률이 감소함. \n"
    "- 신규 대혼돈 강화: 힐링 붐, 이온 캐논, 크릿 크레이지\n"
    "- 피해량 디스플레이 개선: 숫자가 작아질수도?\n"
    "- 또다른 클라우드 & 크래쉬 픽스... 젠장!\n\n"
    "<color=cyan>시원한 핫픽스 #5</color>\n"
    "- 애플 앱스토어 (IOS) 업데이트 준비 (예정 출시일: 12월 19일)\n"
    "- 새로운 프레스티지 아이템: 프레데터 방패\n"
    "- 각종 버그 수정\n"
    "- 시간 공격자 4 버그 픽스\n"
    "- 트래퍼 퍽 버그 픽스 \n"
    "- 장비 장착 레벨 관련 버그 픽스\n"
    "- 대혼돈 강화 버프: 기름때 원숭이\n"
    "- 새로운 대혼돈 강화: 거인의 방벽\n\n"
    "<color=yellow>Hotfix #6: By The Obsessed, Update-Addicted Dev</color>\n"
    "- Buffed the Time Dilation sub-perk \"Breaking Point\".\n"
    "- Increased Mastery XP gain for the Time Dilation ability.\n"
    "- Increased the maximum range of melee special attacks by 25%.\n"
    "- Reduced initial loading and authentication times.\n\n"
    "<color=magenta>Hotfix #7: Daily Hotfixes!? How Cool Is That?! :D (November 26)</color>\n"
    "- Time authentication/Server access critical bug fixed.\n"
    "- Minor bugs fixed.\n"
    "- Boss teleporting function disabled for end game players. (Beta)\n\n"
    "<color=lime>Hotfix #8: Again!?</color>\n"
    "- Miscellaneous bug fixes\n"
    "- Added a Lucky EXP boost event\n\n"
    "<color=purple>Hotfix #9: One last ninja update!!</color>\n"
    "- Extra minor bug fixes.\n"
    "- SCP-9309 Servitor Drone Buffed: Health, EXP Penalty removed. (+On Sale!)";

static const char *kGreaseDescEn =
    "• Item durability no longer decreases for both the player and companions.\n"
    "• After killing 50 enemies, item enhancement success chance +40%.\n"
    "• After killing 50 enemies, Jox's enhancement failure chance -35%.\n"
    "• After a successful enhancement, you must kill another 50 enemies to reactivate these bonuses.";

static const char *kGreaseDescKor =
    "• 아이템 내구도가 감소하지 않습니다. (플레이어 및 동료 포함)\n"
    "• 적을 50명 처치 후 아이템 강화 성공 확률 +40%\n"
    "• 적을 50명 처치 후 족스 강화 실패 확률 -35%\n"
    "• 강화에 성공하면 50명을 처치해야 효과가 다시 활성화 됩니다.";

static const char *kColossalTitleEn  = "Colossal Bastion";
static const char *kColossalTitleKor = "거대한 보루";
static const char *kColossalDescEn =
    "• Stunning or launching an enemy into the air grants a shield equal to 20% of your Max HP for 8 seconds. (Cooldown: 1s)\n"
    "• Attacks have a 15% chance to grant a shield. (Proc Cooldown: 4s)";
static const char *kColossalDescKor =
    "• 적을 기절시키거나 공중으로 띄우면 최대 체력의 20%에 해당하는 보호막을 8초간 생성합니다. (재사용 대기시간: 1초)\n"
    "• 공격시 15% 확률로 보호막을 얻습니다. (발동 재사용 대기시간: 4초)";

static const char *kPredatorNameEn       = "Predator Heavy Shield";
static const char *kPredatorNameKor      = "프레데터 중방패";
static const char *kPredatorArcticNameEn = "Predator Heavy Shield - Arctic Edition";
static const char *kPredatorArcticKor    = "프레데터 중방패 - 북극 에디션";
static const char *kPredatorLoreEn =
    "Equipped with a next-generation adaptive protection system, the Predator Medium Shield utilizes Quantum P80 nanocomposite armor to absorb repeated ballistic impacts and channel the accumulated energy into the user's weapon.";
static const char *kPredatorSpecialEn =
    "• Incorruptible Quantum P80: Accumulates damage taken from enemies. When the accumulated damage exceeds 200% of your maximum HP, you become invulnerable for 5 seconds and gain a stacking 5% damage bonus until the end of combat. (Max 100 stacks)\n\n"
    "• Absolute Compatibility: When wielding a Predator-series weapon, attack speed and movement speed penalties imposed by the heavy shield are reduced by 60%.";
static const char *kPredatorSpecialKor =
    "• 오염불가 퀀텀 P80: 적에게 받은 피해를 축적합니다. 축적된 받은 피해량이 전체 체력의 200%를 초과하면 5초간 피해를 받지 않고 가하는 피해량이 전 전투가 끝날때까지 5%씩 증가합니다. (최대 100회 중첩)\n\n"
    "• 절대적 호환성: 프레데터 계열의 무기를 사용할 경우 중방패에 의한 공격 속도와 이동 속도 패널티가 60% 감소합니다.";

// ============================================================
// Helpers to inspect Equipped Items & Mayhem Cards
// ============================================================
static bool HasItemDataIdMatch(Il2CppObject *itemObj, bool &outIsArctic)
{
    outIsArctic = false;
    if (!itemObj)
        return false;
    auto *idObj = ReadObjField(itemObj, "MyItemData");
    if (!idObj)
        return false;
    std::string id = ReadStrField(idObj, "ID");
    if (id == "Predator_Shield_PR")
        return true;
    if (id == "Predator_Shield_PR_Arctic")
    {
        outIsArctic = true;
        return true;
    }
    return false;
}

static bool IsPlayerWearingPredatorShield(Il2CppObject *player, bool &outIsArctic)
{
    outIsArctic = false;
    if (!player)
        return false;
    return HasItemDataIdMatch(ReadObjField(player, "Shield"), outIsArctic);
}

static bool IsPlayerWieldingPredatorWeapon(Il2CppObject *player)
{
    if (!player)
        return false;
    const char *slots[3] = {"CurrentWeapon", "Weapon_0", "Weapon_1"};
    for (const char *sn : slots)
    {
        auto *w = ReadObjField(player, sn);
        if (!w) continue;
        auto *idObj = ReadObjField(w, "MyItemData");
        if (!idObj) continue;
        std::string low = ToLowerAscii(ReadStrField(idObj, "ID") + " " + ReadStrField(idObj, "Name"));
        if (low.find("predator") != std::string::npos)
            return true;
    }
    return false;
}

static bool DoesPlayerHaveMayhemCard(Il2CppObject *gm, Il2CppObject *player, const char *cardId)
{
    if (!gm || !player || !cardId)
        return false;
    void *a[2] = {Il2cpp::NewString(cardId), player};
    auto *res = InvokeMethod(gm, "HasThisMayhemCard", a, 2);
    return res ? Il2cpp::GetUnboxedValue<bool>(res) : false;
}

// ============================================================
// Registration & Update Helpers
// ============================================================
static void UpdateUpdateNoteTexts()
{
    if (auto *gm = GetGameManager())
    {
        if (auto *hfd = ReadObjField(gm, "Hotfix_Detail"))
            SetStringDataTexts(hfd, kUpdateNoteEn, kUpdateNoteKor);
    }
}

static bool gMayhemCardsSynced = false;
static int32_t gLastAllMayhemCount = -1;
static void EnsureMayhemCardsUpdated()
{
    auto *gm = GetGameManager();
    if (!gm)
        return;

    auto *allList = ReadObjField(gm, "ALL_Mayham_Cards");
    auto *myList  = ReadObjField(gm, "My_MayhemCards");
    int32_t curAllCount = allList ? ListGetCount(allList) : 0;
    if (!allList || curAllCount <= 0)
        return;
    gLastAllMayhemCount = curAllCount;

    Il2CppObject *templateCard = nullptr;
    Il2CppObject *shieldIcon = nullptr;
    bool hasColossal = false;

    auto scanAndPatchList = [&](Il2CppObject *lst) {
        int n = ListGetCount(lst);
        for (int i = 0; i < n; ++i)
        {
            auto *card = ListGetItem(lst, i);
            if (!card || !IsUnityObjAlive(card))
                continue;
            std::string id = ReadStrField(card, "ID");
            if (id == "MC_GreaseMonkey")
            {
                WriteStrField(card, "Desc_String", kGreaseDescEn);
                WriteStrField(card, "Desc_String_KOR", kGreaseDescKor);
                if (auto *desc = ReadObjField(card, "Desc"))
                    SetStringDataTexts(desc, kGreaseDescEn, kGreaseDescKor);
            }
            else if (id == "MC_ColossalBastion")
            {
                hasColossal = true;
                if (!gColossalCard)
                {
                    gColossalCard = card;
                    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(card));
                }
            }
            if (!templateCard)
            {
                bool aiOnly = false;
                ReadValField<bool>(card, "AIOnly", aiOnly);
                if (!aiOnly)
                    templateCard = card;
            }
            if (!shieldIcon && (id.find("Shield") != std::string::npos || id.find("Barrier") != std::string::npos || id.find("Tank") != std::string::npos || id.find("Armor") != std::string::npos))
                shieldIcon = ReadObjField(card, "Icon");
        }
    };

    scanAndPatchList(allList);
    if (myList)
        scanAndPatchList(myList);

    if (!hasColossal && templateCard)
    {
        if (!shieldIcon)
            shieldIcon = ReadObjField(templateCard, "Icon");
        auto *cloned = InstantiateUnityObject(templateCard);
        if (cloned)
        {
            WriteStrField(cloned, "ID", "MC_ColossalBastion");
            WriteValField<bool>(cloned, "CanNotBeUsedByAI", false);
            WriteValField<bool>(cloned, "AIOnly", false);
            WriteValField<bool>(cloned, "Shared", false);
            WriteStrField(cloned, "Titile_String", kColossalTitleEn);
            WriteStrField(cloned, "Titile_String_KOR", kColossalTitleKor);
            WriteStrField(cloned, "Desc_String", kColossalDescEn);
            WriteStrField(cloned, "Desc_String_KOR", kColossalDescKor);
            if (shieldIcon)
                WriteObjField(cloned, "Icon", shieldIcon);

            if (auto *origT = ReadObjField(templateCard, "Title"))
            {
                if (auto *nt = InstantiateUnityObject(origT))
                {
                    SetStringDataTexts(nt, kColossalTitleEn, kColossalTitleKor);
                    WriteObjField(cloned, "Title", nt);
                    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nt));
                }
            }
            if (auto *origD = ReadObjField(templateCard, "Desc"))
            {
                if (auto *nd = InstantiateUnityObject(origD))
                {
                    SetStringDataTexts(nd, kColossalDescEn, kColossalDescKor);
                    WriteObjField(cloned, "Desc", nd);
                    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nd));
                }
            }

            ListAddObj(allList, cloned);
            gLastAllMayhemCount = ListGetCount(allList);
            gColossalCard = cloned;
            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(cloned));
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Added MayhemCard MC_ColossalBastion to ALL_Mayham_Cards (total=%d)", ListGetCount(allList));
        }
    }
    gMayhemCardsSynced = true;
}

static Il2CppObject *CreateClonedPredatorShield(Il2CppObject *tpl, bool arctic)
{
    auto *cloned = InstantiateUnityObject(tpl);
    if (!cloned)
        return nullptr;
    const char *id = arctic ? "Predator_Shield_PR_Arctic" : "Predator_Shield_PR";
    const char *nmEn = arctic ? kPredatorArcticNameEn : kPredatorNameEn;
    const char *nmKor = arctic ? kPredatorArcticKor : kPredatorNameKor;

    WriteStrField(cloned, "ID", id);
    WriteStrField(cloned, "Unique_Identifier", "Predator_Shield");
    WriteStrField(cloned, "Name", nmEn);
    WriteStrField(cloned, "Name_KOR", nmKor);
    WriteStrField(cloned, "Lore", kPredatorLoreEn);
    WriteStrField(cloned, "Special_Detail", kPredatorSpecialEn);
    WriteStrField(cloned, "Special_Detail_KOR", kPredatorSpecialKor);

    WriteValField<float>(cloned, "Price", 100000.0f);
    WriteValField<int32_t>(cloned, "DropLevelCap", 999);
    WriteValField<bool>(cloned, "isHeavy", true);
    WriteValField<bool>(cloned, "is_EXTRA_Heavy", false);
    WriteValField<bool>(cloned, "isIAP", true);
    WriteValField<bool>(cloned, "CAN_NOT_DROP", true);
    WriteValField<bool>(cloned, "Can_Be_Free", false);
    WriteValField<int32_t>(cloned, "RarityAlternator_Level", 0);
    WriteValField<bool>(cloned, "isWooden", false);
    WriteValField<bool>(cloned, "isGarbage", false);
    WriteValField<bool>(cloned, "isTribal", false);
    WriteValField<bool>(cloned, "isBigWoodenShield", false);
    WriteValField<bool>(cloned, "ScrapShield", false);
    WriteValField<bool>(cloned, "TataniumShield", false);
    WriteValField<bool>(cloned, "MedievalTowerShield", false);
    WriteValField<bool>(cloned, "IsEnergyShield", false);
    WriteValField<bool>(cloned, "isPotCover", false);
    WriteObjField(cloned, "Shield_ExtraAttachment", nullptr);
    WriteValField<bool>(cloned, "OV_Color", false);
    WriteValField<bool>(cloned, "Outfit_OV_Color", false);
    WriteValField<bool>(cloned, "HideHead", false);
    WriteValField<bool>(cloned, "CustomSizeEnabled", false);
    WriteValField<float>(cloned, "CustomUnitSizeModifier", 0.0f);
    float shieldScale = 0.0f;
    if (ReadValField<float>(cloned, "Shield_Sprite_Scale", shieldScale) && shieldScale <= 0.01f)
        WriteValField<float>(cloned, "Shield_Sprite_Scale", 1.0f);

    if (auto *oName = ReadObjField(tpl, "Item_Name"))
    {
        if (auto *nName = InstantiateUnityObject(oName))
        {
            SetStringDataTexts(nName, nmEn, nmKor);
            WriteObjField(cloned, "Item_Name", nName);
            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nName));
        }
    }
    if (auto *oLore = ReadObjField(tpl, "Item_Lore"))
    {
        if (auto *nLore = InstantiateUnityObject(oLore))
        {
            SetStringDataTexts(nLore, kPredatorLoreEn, kPredatorLoreEn);
            WriteObjField(cloned, "Item_Lore", nLore);
            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nLore));
        }
    }
    if (auto *oSpec = ReadObjField(tpl, "Item_SpecialDetail"))
    {
        if (auto *nSpec = InstantiateUnityObject(oSpec))
        {
            SetStringDataTexts(nSpec, kPredatorSpecialEn, kPredatorSpecialKor);
            WriteObjField(cloned, "Item_SpecialDetail", nSpec);
            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nSpec));
        }
    }

    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(cloned));
    return cloned;
}

static bool gPredatorItemsRegistered = false;
static bool EnsurePredatorItemsRegistered()
{
    if (gPredatorItemsRegistered && gPredatorItemStd && IsUnityObjAlive(gPredatorItemStd) &&
        gPredatorItemArctic && IsUnityObjAlive(gPredatorItemArctic))
        return true;

    EnsurePredatorTextures();
    auto *gm = GetGameManager();
    if (!gm)
        return false;
    auto *idm = ReadObjField(gm, "MyIDM");
    if (!idm)
        return false;
    auto *allItems = ReadObjField(idm, "ALL_Items");
    if (!allItems || ListGetCount(allItems) <= 0)
        return false;

    Il2CppObject *tplHeavy = nullptr;
    Il2CppObject *tplAnyShield = nullptr;
    Il2CppObject *existingStd = nullptr;
    Il2CppObject *existingArc = nullptr;

    int cnt = ListGetCount(allItems);
    for (int i = 0; i < cnt; ++i)
    {
        auto *it = ListGetItem(allItems, i);
        if (!it || !IsUnityObjAlive(it))
            continue;
        std::string id = ReadStrField(it, "ID");
        if (id == "Predator_Shield_PR") existingStd = it;
        if (id == "Predator_Shield_PR_Arctic") existingArc = it;

        auto *shSpr = ReadObjField(it, "Shield_Sprite");
        if (!shSpr)
            continue;
        if (!tplAnyShield)
            tplAnyShield = it;
        bool heavy = false;
        ReadValField<bool>(it, "isHeavy", heavy);
        if (heavy)
        {
            bool isTit = false;
            ReadValField<bool>(it, "TataniumShield", isTit);
            std::string low = ToLowerAscii(id);
            if (!tplHeavy || isTit || low.find("titanium") != std::string::npos || low.find("tatanium") != std::string::npos || low.find("tower") != std::string::npos)
                tplHeavy = it;
        }
    }

    Il2CppObject *tpl = tplHeavy ? tplHeavy : tplAnyShield;
    if (!tpl)
        return false;

    auto *dic = ReadObjField(idm, "ALL_Items_Dic");
    auto registerInDb = [&](const char *keyId, Il2CppObject *itemData) {
        if (!itemData) return;
        ListAddObj(allItems, itemData);
        if (dic)
        {
            void *kArg[1] = {Il2cpp::NewString(keyId)};
            auto *hasRes = InvokeMethod(dic, "ContainsKey", kArg, 1);
            bool exists = hasRes ? Il2cpp::GetUnboxedValue<bool>(hasRes) : false;
            void *kvArgs[2] = {Il2cpp::NewString(keyId), itemData};
            InvokeMethod(dic, exists ? "set_Item" : "Add", kvArgs, 2);
        }
    };

    if (!existingStd)
    {
        existingStd = CreateClonedPredatorShield(tpl, false);
        registerInDb("Predator_Shield_PR", existingStd);
    }
    if (!existingArc)
    {
        existingArc = CreateClonedPredatorShield(tpl, true);
        registerInDb("Predator_Shield_PR_Arctic", existingArc);
    }

    gPredatorItemStd = existingStd;
    gPredatorItemArctic = existingArc;
    gPredatorItemsRegistered = (gPredatorItemStd != nullptr && gPredatorItemArctic != nullptr);
    if (gPredatorItemsRegistered)
    {
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "Patch270129: Registered Predator Heavy Shield (+ Arctic) cloned from %s",
                            ReadStrField(tpl, "ID").c_str());
    }
    return gPredatorItemsRegistered;
}

static bool GivePredatorShieldToPlayer(bool arctic)
{
    if (!EnsurePredatorItemsRegistered())
        return false;
    Il2CppObject *targetData = arctic ? gPredatorItemArctic : gPredatorItemStd;
    if (!targetData)
        return false;
    auto *pu = GetPlayerUnit();
    if (!pu)
        return false;

    if (auto *shop = FindSingleton("CokeShop"))
    {
        void *args[1] = {targetData};
        if (FindMethodNG(Il2cpp::GetObjectClass(shop), "OnPurchase_GiveItem_Legendary", 1))
        {
            InvokeMethod(shop, "OnPurchase_GiveItem_Legendary", args, 1);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Gave %s via CokeShop.OnPurchase_GiveItem_Legendary",
                                ReadStrField(targetData, "ID").c_str());
            return true;
        }
    }

    int count = 1;
    bool dispDbg = false, dispPop = true, noCraft = true;
    void *nullClip = nullptr;
    void *args[6] = {targetData, &count, &dispDbg, &dispPop, nullClip, &noCraft};
    InvokeMethod(pu, "AddItem_V2", args, 6);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Gave %s via Unit.AddItem_V2",
                        ReadStrField(targetData, "ID").c_str());
    return true;
}

// ============================================================
// Colossal Bastion Runtime Shield Grant + Passive State
// ============================================================
static float gColossalStunCd = 0.0f;
static float gColossalAtkCd = 0.0f;
static float gPredatorInvulnTimer = 0.0f;
static float gPredatorDmgAccum = 0.0f;
static int   gPredatorStacks = 0;

static Il2CppObject *FindOrCreateColossalShieldBuff()
{
    if (gColossalShieldBuff && IsUnityObjAlive(gColossalShieldBuff))
        return gColossalShieldBuff;
    auto *buffCls = FindClassSmart("Buff", "Assembly-CSharp.dll");
    if (!buffCls)
        return nullptr;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(buffCls, 128);
    Il2CppObject *tpl = nullptr;
    for (const auto &sp : snap.objects)
    {
        auto *b = sp.get();
        if (!b || !IsUnityObjAlive(b))
            continue;
        bool isSh = false;
        ReadValField<bool>(b, "isShield", isSh);
        if (isSh)
        {
            tpl = b;
            break;
        }
    }
    if (!tpl)
        return nullptr;
    auto *cloned = InstantiateUnityObject(tpl);
    if (!cloned)
        return nullptr;
    WriteStrField(cloned, "Unique_Indentifier", "MC_ColossalBastion_Shield");
    WriteValField<bool>(cloned, "isShield", true);
    WriteValField<bool>(cloned, "Can_Not_Stack", true);
    WriteValField<int32_t>(cloned, "MaxStack", 1);
    WriteValField<bool>(cloned, "Infinite_Duration", false);
    WriteValField<bool>(cloned, "FixedDuration", true);
    WriteValField<float>(cloned, "Duration", 8.0f);
    WriteValField<float>(cloned, "Real_Shiled_Amount", 0.0f);
    WriteValField<float>(cloned, "Real_Shiled_Amount_MaxHPRatio", 0.20f);
    if (auto *sd = ReadObjField(cloned, "Desc"))
    {
        if (auto *nd = InstantiateUnityObject(sd))
        {
            SetStringDataTexts(nd, kColossalTitleEn, kColossalTitleKor);
            WriteObjField(cloned, "Desc", nd);
            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(nd));
        }
    }
    gColossalShieldBuff = cloned;
    gPinnedObjs.push_back(Il2cpp::GC::RetainObject(cloned));
    return gColossalShieldBuff;
}

static void GrantColossalBastionShield(Il2CppObject *player)
{
    if (!player || !IsUnityObjAlive(player))
        return;
    float maxHp = 0.0f;
    ReadValField<float>(player, "Current_Max_HP", maxHp);
    if (maxHp <= 0.0f)
        return;
    float shieldVal = maxHp * 0.20f;

    if (auto *sb = FindOrCreateColossalShieldBuff())
    {
        void *args[2] = {sb, player};
        InvokeMethod(player, "AddBuff", args, 2);
        if (auto *buffs = ReadObjField(player, "Buffs"))
        {
            int n = ListGetCount(buffs);
            for (int i = n - 1; i >= 0; --i)
            {
                auto *bu = ListGetItem(buffs, i);
                if (!bu) continue;
                auto *bd = ReadObjField(bu, "BuffData");
                if (bd == sb || (bd && ReadStrField(bd, "Unique_Indentifier") == "MC_ColossalBastion_Shield"))
                {
                    WriteValField<float>(bu, "CurrentBuffTime", 8.0f);
                    WriteValField<float>(bu, "ShieldAmount", shieldVal);
                    WriteValField<float>(bu, "ShieldAmount_Saved", shieldVal);
                    break;
                }
            }
        }
    }
    if (auto *ui = FindSingleton("UIManager"))
        InvokeMethod(ui, "UpdatePlayerShieldStack", nullptr, 0);
}

// ============================================================
// Predator Heavy Shield UI Overlay + World SpriteRenderer Sync
// ============================================================
static void SetRectTransformStretch(Il2CppObject *rt, float ax0, float ay0, float ax1, float ay1)
{
    if (!rt) return;
    P29Vec2 amin{ax0, ay0}, amax{ax1, ay1}, z{0.0f, 0.0f};
    void *a0[1] = {&amin};
    void *a1[1] = {&amax};
    void *a2[1] = {&z};
    InvokeMethod(rt, "set_anchorMin", a0, 1);
    InvokeMethod(rt, "set_anchorMax", a1, 1);
    InvokeMethod(rt, "set_offsetMin", a2, 1);
    InvokeMethod(rt, "set_offsetMax", a2, 1);
}

static Il2CppObject *FindChildByName(Il2CppObject *parentTr, const char *targetName)
{
    if (!parentTr || !IsUnityObjAlive(parentTr) || !targetName)
        return nullptr;
    int cc = 0;
    if (auto *r = InvokeMethod(parentTr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        if (auto *ch = InvokeMethod(parentTr, "GetChild", ia, 1); ch && IsUnityObjAlive(ch))
        {
            if (ReadUnityObjectName(ch) == targetName)
                return ch;
        }
    }
    return nullptr;
}

static void SyncUiPredatorOverlay(Il2CppObject *displayer, Il2CppObject *itemObj)
{
    if (!displayer || !IsUnityObjAlive(displayer))
        return;
    auto *img = ReadObjField(displayer, "ItemImageDisplayer_Real");
    if (!img || !IsUnityObjAlive(img))
        return;
    auto *imgTr = InvokeMethod(img, "get_transform", nullptr, 0);
    if (!imgTr)
        return;

    bool isArctic = false;
    bool isPredator = HasItemDataIdMatch(itemObj, isArctic);
    auto *ovTr = FindChildByName(imgTr, "WS29_PredatorOverlay");

    if (!isPredator)
    {
        if (ovTr)
        {
            if (auto *ovGo = InvokeMethod(ovTr, "get_gameObject", nullptr, 0))
            {
                bool f = false;
                void *fa[1] = {&f};
                InvokeMethod(ovGo, "SetActive", fa, 1);
            }
        }
        P29Color white{1.0f, 1.0f, 1.0f, 1.0f};
        void *ca[1] = {&white};
        InvokeMethod(img, "set_color", ca, 1);
        return;
    }

    EnsurePredatorTextures();
    Il2CppObject *tex = isArctic ? gPredatorTexArctic : gPredatorTexStd;
    if (!tex)
        return;

    auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
    auto *rawCls = Il2cpp::FindClass("UnityEngine.UI.RawImage");
    if (!goCls || !rawCls)
        return;

    Il2CppObject *ovGo = ovTr ? InvokeMethod(ovTr, "get_gameObject", nullptr, 0) : nullptr;
    Il2CppObject *raw = nullptr;

    if (!ovGo)
    {
        ovGo = Il2cpp::NewObject(goCls);
        if (!ovGo) return;
        auto *ctor = FindMethodNG(goCls, ".ctor", 1);
        void *cArgs[1] = {Il2cpp::NewString("WS29_PredatorOverlay")};
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(ctor, ovGo, cArgs, &exc);
        if (exc) return;

        ovTr = InvokeMethod(ovGo, "get_transform", nullptr, 0);
        bool worldStays = false;
        void *pArgs[2] = {imgTr, &worldStays};
        InvokeMethod(ovTr, "SetParent", pArgs, 2);

        void *addArgs[1] = {ClassSysType(rawCls)};
        raw = InvokeMethod(ovGo, "AddComponent", addArgs, 1);
        ovTr = InvokeMethod(ovGo, "get_transform", nullptr, 0); // Refresh RectTransform replaced by RawImage!
        if (raw)
        {
            bool ray = false;
            void *ra[1] = {&ray};
            InvokeMethod(raw, "set_raycastTarget", ra, 1);
        }
    }
    else
    {
        void *gArgs[1] = {ClassSysType(rawCls)};
        raw = InvokeMethod(ovGo, "GetComponent", gArgs, 1);
    }

    if (ovTr && raw)
    {
        // Fit 25x44 aspect cleanly inside square slot (ratio 0.568 -> x in 0.216..0.784)
        SetRectTransformStretch(ovTr, 0.215f, 0.03f, 0.785f, 0.97f);
        P29Vec3 one{1.0f, 1.0f, 1.0f};
        void *sa[1] = {&one};
        InvokeMethod(ovTr, "set_localScale", sa, 1);

        void *ta[1] = {tex};
        InvokeMethod(raw, "set_texture", ta, 1);
        P29Color white{1.0f, 1.0f, 1.0f, 1.0f};
        void *ca[1] = {&white};
        InvokeMethod(raw, "set_color", ca, 1);

        bool t = true;
        void *actArgs[1] = {&t};
        InvokeMethod(ovGo, "SetActive", actArgs, 1);

        P29Color hidden{1.0f, 1.0f, 1.0f, 0.0f};
        void *hca[1] = {&hidden};
        InvokeMethod(img, "set_color", hca, 1);
    }
}

static void SyncWorldPredatorShieldVisual(Il2CppObject *player)
{
    if (!player || !IsUnityObjAlive(player))
        return;
    auto *sr = ReadObjField(player, "ShieldSR");
    if (!sr || !IsUnityObjAlive(sr))
        return;
    auto *srTr = InvokeMethod(sr, "get_transform", nullptr, 0);
    if (!srTr)
        return;

    bool isArctic = false;
    bool wearing = IsPlayerWearingPredatorShield(player, isArctic);
    auto *wTr = FindChildByName(srTr, "WS29_PredatorWorld");

    auto restoreSrOpaque = [&]() {
        P29Color white{1.0f, 1.0f, 1.0f, 1.0f};
        void *ca[1] = {&white};
        InvokeMethod(sr, "set_color", ca, 1);
    };
    auto deactivateWorldGo = [&]() {
        if (!wTr) return;
        if (auto *wGo = InvokeMethod(wTr, "get_gameObject", nullptr, 0))
        {
            bool f = false;
            void *fa[1] = {&f};
            InvokeMethod(wGo, "SetActive", fa, 1);
        }
    };

    if (!wearing)
    {
        deactivateWorldGo();
        restoreSrOpaque();
        return;
    }

    bool srEnabled = true;
    if (auto *enBox = InvokeMethod(sr, "get_enabled", nullptr, 0))
        srEnabled = Il2cpp::GetUnboxedValue<bool>(enBox);
    auto *srSprite = InvokeMethod(sr, "get_sprite", nullptr, 0);
    if (!srEnabled || !srSprite || !IsUnityObjAlive(srSprite))
    {
        deactivateWorldGo();
        restoreSrOpaque();
        return;
    }

    EnsurePredatorTextures();
    Il2CppObject *tex = isArctic ? gPredatorTexArctic : gPredatorTexStd;
    if (!tex)
        return;

    auto *goCls = Il2cpp::FindClass("UnityEngine.GameObject");
    auto *cvsCls = Il2cpp::FindClass("UnityEngine.Canvas");
    auto *rawCls = Il2cpp::FindClass("UnityEngine.UI.RawImage");
    if (!goCls || !cvsCls || !rawCls)
        return;

    Il2CppObject *wGo = wTr ? InvokeMethod(wTr, "get_gameObject", nullptr, 0) : nullptr;
    Il2CppObject *cvs = nullptr;
    Il2CppObject *raw = nullptr;

    if (!wGo)
    {
        wGo = Il2cpp::NewObject(goCls);
        if (!wGo) return;
        auto *ctor = FindMethodNG(goCls, ".ctor", 1);
        if (!ctor) return;
        void *cArgs[1] = {Il2cpp::NewString("WS29_PredatorWorld")};
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(ctor, wGo, cArgs, &exc);
        if (exc) return;

        // Add Canvas + RawImage on the SAME unparented GameObject (matching SpawnWorldPart)
        void *cAdd[1] = {ClassSysType(cvsCls)};
        void *rAdd[1] = {ClassSysType(rawCls)};
        cvs = InvokeMethod(wGo, "AddComponent", cAdd, 1);
        raw = InvokeMethod(wGo, "AddComponent", rAdd, 1);
        wTr = InvokeMethod(wGo, "get_transform", nullptr, 0);
        if (!cvs || !raw || !wTr)
            return;

        bool worldStays = false;
        void *pArgs[2] = {srTr, &worldStays};
        InvokeMethod(wTr, "SetParent", pArgs, 2);

        bool ray = false;
        void *ra[1] = {&ray};
        InvokeMethod(raw, "set_raycastTarget", ra, 1);
        P29Color white{1.0f, 1.0f, 1.0f, 1.0f};
        void *ca[1] = {&white};
        InvokeMethod(raw, "set_color", ca, 1);
    }
    else
    {
        void *gC[1] = {ClassSysType(cvsCls)};
        void *gR[1] = {ClassSysType(rawCls)};
        cvs = InvokeMethod(wGo, "GetComponent", gC, 1);
        raw = InvokeMethod(wGo, "GetComponent", gR, 1);
    }

    if (!cvs || !raw || !wTr)
        return;

    float ppu = 32.0f;
    if (auto *ppuBox = InvokeMethod(srSprite, "get_pixelsPerUnit", nullptr, 0))
    {
        float v = Il2cpp::GetUnboxedValue<float>(ppuBox);
        if (v >= 8.0f && v <= 200.0f)
            ppu = v;
    }

    int layerId = 0, order = 5;
    if (auto *lid = InvokeMethod(sr, "get_sortingLayerID", nullptr, 0))
        layerId = Il2cpp::GetUnboxedValue<int32_t>(lid);
    if (auto *ord = InvokeMethod(sr, "get_sortingOrder", nullptr, 0))
        order = Il2cpp::GetUnboxedValue<int32_t>(ord);

    int mode = 2; // RenderMode.WorldSpace
    bool ovs = true;
    void *ma[1] = {&mode};
    void *ova[1] = {&ovs};
    void *la[1] = {&layerId};
    void *oa[1] = {&order};
    InvokeMethod(cvs, "set_renderMode", ma, 1);
    InvokeMethod(cvs, "set_overrideSorting", ova, 1);
    InvokeMethod(cvs, "set_sortingLayerID", la, 1);
    InvokeMethod(cvs, "set_sortingOrder", oa, 1);

    P29Vec2 half{0.5f, 0.5f};
    P29Vec2 sz{static_cast<float>(kPredatorShieldW) / ppu, static_cast<float>(kPredatorShieldH) / ppu};
    void *ha[1] = {&half};
    void *sza[1] = {&sz};
    InvokeMethod(wTr, "set_anchorMin", ha, 1);
    InvokeMethod(wTr, "set_anchorMax", ha, 1);
    InvokeMethod(wTr, "set_pivot", ha, 1);
    InvokeMethod(wTr, "set_sizeDelta", sza, 1);

    P29Vec3 srLossy{1.0f, 1.0f, 1.0f};
    if (auto *lsBox = InvokeMethod(srTr, "get_lossyScale", nullptr, 0))
        srLossy = Il2cpp::GetUnboxedValue<P29Vec3>(lsBox);

    P29Vec3 zero{0.0f, 0.0f, 0.0f};
    P29Vec3 one{1.0f, 1.0f, 1.0f};
    if (std::fabs(srLossy.x) > 10.0f) one.x /= std::fabs(srLossy.x);
    if (std::fabs(srLossy.y) > 10.0f) one.y /= std::fabs(srLossy.y);
    void *za[1] = {&zero};
    void *sa[1] = {&one};
    InvokeMethod(wTr, "set_localPosition", za, 1);
    InvokeMethod(wTr, "set_localScale", sa, 1);
    InvokeMethod(wTr, "set_localEulerAngles", za, 1);

    void *ta[1] = {tex};
    InvokeMethod(raw, "set_texture", ta, 1);
    P29Color white{1.0f, 1.0f, 1.0f, 1.0f};
    void *ca[1] = {&white};
    InvokeMethod(raw, "set_color", ca, 1);

    bool flipX = false;
    if (auto *fb = InvokeMethod(sr, "get_flipX", nullptr, 0))
        flipX = Il2cpp::GetUnboxedValue<bool>(fb);
    struct P29Rect { float x, y, w, h; } uvR = flipX ? P29Rect{1.f, 0.f, -1.f, 1.f} : P29Rect{0.f, 0.f, 1.f, 1.f};
    void *ua[1] = {&uvR};
    InvokeMethod(raw, "set_uvRect", ua, 1);

    bool t = true;
    void *actArgs[1] = {&t};
    InvokeMethod(wGo, "SetActive", actArgs, 1);

    // Hide underlying template sprite cleanly via alpha=0 without disabling SpriteRenderer
    P29Color invisible{1.0f, 1.0f, 1.0f, 0.0f};
    void *ica[1] = {&invisible};
    InvokeMethod(sr, "set_color", ica, 1);

    static bool sLoggedWorldShield = false;
    if (!sLoggedWorldShield)
    {
        sLoggedWorldShield = true;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "Patch270129: WorldShield active ppu=%.2f sz=(%.3f,%.3f) srLossy=(%.3f,%.3f,%.3f) layer=%d order=%d flipX=%d",
                            ppu, sz.x, sz.y, srLossy.x, srLossy.y, srLossy.z, layerId, order, flipX ? 1 : 0);
    }
}

// ============================================================
// Dobby Hooks
// ============================================================
static std::atomic<bool> gHooksInstalled{false};

using CanEquipFn = bool (*)(void *, void *, const MethodInfo *);
using SummonTrapperFn = void (*)(void *, P29Vec3, void *, const MethodInfo *);
using VoidFn = void (*)(void *, const MethodInfo *);
using EnhanceChanceFn = float (*)(void *, const MethodInfo *);
using LaunchSkyFn = void (*)(void *, void *, float, float, const MethodInfo *);
using AddBuffFn = void (*)(void *, void *, void *, const MethodInfo *);
using TakeDamageFn = void (*)(void *, float, int, int, void *, P29Vec2, P29Vec2, bool, float, float, int, void *, const MethodInfo *);
using DisplayItemFn = void (*)(void *, void *, int, const MethodInfo *);

static std::atomic<CanEquipFn>      gOrigCanEquip{nullptr};
static std::atomic<SummonTrapperFn> gOrigSummonTrapper{nullptr};
static std::atomic<VoidFn>          gOrigLambKilled{nullptr};
static std::atomic<EnhanceChanceFn> gOrigEnhanceChance{nullptr};
static std::atomic<VoidFn>          gOrigJoxFail1{nullptr};
static std::atomic<VoidFn>          gOrigJoxFail2{nullptr};
static std::atomic<VoidFn>          gOrigInitMayhem{nullptr};
static std::atomic<LaunchSkyFn>     gOrigLaunchedSky{nullptr};
static std::atomic<AddBuffFn>       gOrigAddBuff{nullptr};
static std::atomic<TakeDamageFn>    gOrigTakeDamage{nullptr};
static std::atomic<VoidFn>          gOrigUpdAS{nullptr};
static std::atomic<VoidFn>          gOrigUpdMS{nullptr};
static std::atomic<VoidFn>          gOrigOpenUpdateNote{nullptr};
static std::atomic<DisplayItemFn>   gOrigDisplayItem{nullptr};
static std::atomic<VoidFn>          gOrigReceiveReward{nullptr};
using IsChristmasFn = bool (*)(void *, const MethodInfo *);
static std::atomic<IsChristmasFn>   gOrigIsChristmas{nullptr};
using MasteryGainExpFn = void (*)(void *, Il2CppString *, float, const MethodInfo *);
static std::atomic<MasteryGainExpFn> gOrigMasteryGainExp{nullptr};

// Christmas Event runtime state (all 4 editions)
static uintptr_t gLastChristmasScenePtr = 0;
static int       gLastChristmasAppliedState = -1;

// 27.02.08 (Hotfix #6-#9) runtime state
static float    gLastTdDmgStack = 0.0f;
static bool     gTdRunningPrev  = false;
static int64_t  gTdEndedAtMs    = 0;
static bool     gScp9309Patched = false;

static int64_t NowSteadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// 1. Equipment Level Check System Fix (Lv > 100 shared-item 70% bonus preserved)
static bool Hook_CanIEquipThis(void *self, void *target, const MethodInfo *method)
{
    if (gMutantCanEquipFilterCb && self && target &&
        !gMutantCanEquipFilterCb(reinterpret_cast<Il2CppObject *>(self),
                                 reinterpret_cast<Il2CppObject *>(target)))
        return false;

    auto orig = gOrigCanEquip.load(std::memory_order_acquire);
    if (!orig)
        return true;
    bool ok = orig(self, target, method);
    if (ok || !self || !target)
        return ok;

    auto *unitObj = reinterpret_cast<Il2CppObject *>(self);
    auto *itemObj = reinterpret_cast<Il2CppObject *>(target);
    if (unitObj != GetPlayerUnit())
        return ok;

    auto *ud = ReadObjField(unitObj, "MyUnitData");
    int32_t lv = 0;
    if (!ud || !ReadValField<int32_t>(ud, "Level", lv) || lv <= 100)
        return ok;

    auto *gm = GetGameManager();
    auto *md = gm ? ReadObjField(gm, "myData") : nullptr;
    if (!md)
        return ok;

    auto *cls = Il2cpp::GetObjectClass(itemObj);
    auto *fCode = cls ? FindFieldDeep(cls, "Inserted_DataCode") : nullptr;
    auto *origCodeObj = fCode ? Il2cpp::GetFieldValueObject(itemObj, fCode) : nullptr;
    std::string origCode = origCodeObj ? reinterpret_cast<Il2CppString *>(origCodeObj)->to_string() : std::string{};
    std::string myId = ReadStrField(md, "UniqueDataID_");

    if (!origCode.empty() && !myId.empty() && origCode != myId)
    {
        auto *mdCls = Il2cpp::GetObjectClass(md);
        auto *fMy = mdCls ? FindFieldDeep(mdCls, "UniqueDataID_") : nullptr;
        auto *myIdObj = fMy ? Il2cpp::GetFieldValueObject(md, fMy) : nullptr;
        if (myIdObj)
        {
            Il2cpp::SetFieldValue(itemObj, fCode, myIdObj);
            ok = orig(self, target, method);
            Il2cpp::SetFieldValue(itemObj, fCode, origCodeObj);
        }
    }
    return ok;
}

// 2. Perk "Trapper" Fix (activate 2nd spawned bear trap)
static void Hook_SummonMineTrapper(void *self, P29Vec3 pos, void *owner, const MethodInfo *method)
{
    auto orig = gOrigSummonTrapper.load(std::memory_order_acquire);
    auto *ownerObj = reinterpret_cast<Il2CppObject *>(owner);
    int prevCount = 0;
    if (ownerObj)
    {
        if (auto *mines = ReadObjField(ownerObj, "Mines"))
            prevCount = ListGetCount(mines);
    }
    if (orig)
        orig(self, pos, owner, method);
    if (ownerObj)
    {
        if (auto *mines = ReadObjField(ownerObj, "Mines"))
        {
            int afterCount = ListGetCount(mines);
            for (int i = std::max(0, prevCount - 1); i < afterCount; ++i)
            {
                auto *trapGo = ListGetItem(mines, i);
                if (!trapGo) continue;
                auto *actBox = InvokeMethod(trapGo, "get_activeSelf", nullptr, 0);
                if (actBox && !Il2cpp::GetUnboxedValue<bool>(actBox))
                {
                    bool t = true;
                    void *a[1] = {&t};
                    InvokeMethod(trapGo, "SetActive", a, 1);
                }
            }
        }
    }
}

// 3. Time Attacker 4 Fix (LambBossFight.LambKilled sets TimeAttacker_4_Clear_ <= 21600s)
static void Hook_LambKilled(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigLambKilled.load(std::memory_order_acquire))
        orig(self, method);
    auto *gm = GetGameManager();
    auto *md = gm ? ReadObjField(gm, "myData") : nullptr;
    if (!gm || !md)
        return;
    float playSec = 0.0f;
    if (ReadValField<float>(md, "Game_Played_Time_Sec", playSec) && playSec <= 21600.0f)
    {
        WriteValField<bool>(md, "TimeAttacker_4_Clear_", true);
        if (auto *am = ReadObjField(gm, "MyAM"))
        {
            void *a[1] = {Il2cpp::NewString("TimeAttacker_4_")};
            InvokeMethod(am, "CheckAchievement", a, 1);
        }
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: TimeAttacker_4_Clear_ triggered (playSec=%.1f)", playSec);
    }
}

// 4a. Buffed Grease Monkey (50 kills -> +40% enhance & -35% Jox fail)
static float Hook_GiveMeEnhanceChance(void *self, const MethodInfo *method)
{
    auto orig = gOrigEnhanceChance.load(std::memory_order_acquire);
    if (!orig) return 30.0f;
    auto *gm = GetGameManager();
    auto *pu = GetPlayerUnit();
    auto *ud = pu ? ReadObjField(pu, "MyUnitData") : nullptr;
    int32_t kills = 0;
    if (gm && pu && ud &&
        ReadValField<int32_t>(ud, "GreaseMonkeyKillCount", kills) &&
        kills >= 50 &&
        DoesPlayerHaveMayhemCard(gm, pu, "MC_GreaseMonkey"))
    {
        WriteValField<int32_t>(ud, "GreaseMonkeyKillCount", 0);
        float baseChance = orig(self, method);
        WriteValField<int32_t>(ud, "GreaseMonkeyKillCount", kills);
        return baseChance * 1.40f;
    }
    return orig(self, method);
}

static bool HandleJoxFailWithGreaseMonkey(Il2CppObject *joxObj, bool isFailCheck2)
{
    if (!joxObj) return false;
    auto *gm = GetGameManager();
    auto *pu = GetPlayerUnit();
    auto *ud = pu ? ReadObjField(pu, "MyUnitData") : nullptr;
    int32_t kills = 0;
    if (!gm || !pu || !ud ||
        !ReadValField<int32_t>(ud, "GreaseMonkeyKillCount", kills) ||
        kills < 50 ||
        !DoesPlayerHaveMayhemCard(gm, pu, "MC_GreaseMonkey"))
        return false;

    auto *stored = ReadObjField(joxObj, "PlayerWeaponStored");
    if (!stored)
        return false;
    int32_t joxCnt = 0;
    ReadValField<int32_t>(stored, "JoxCount", joxCnt);
    float failChance = isFailCheck2
        ? ((joxCnt < 1) ? 25.0f : std::min(35.0f, 25.0f + static_cast<float>(joxCnt) * 0.10f))
        : ((joxCnt < 1) ? 15.0f : std::min(25.0f, 15.0f + static_cast<float>(joxCnt) * 0.15f));
    failChance *= 0.65f; // -35% failure chance!

    auto *gmCls = FindClassSmart("GameManager", "Assembly-CSharp.dll");
    auto *chM = gmCls ? FindMethodNG(gmCls, "GetThisChanceResult_Percentage", 1) : nullptr;
    bool failed = false;
    if (chM)
    {
        void *cArgs[1] = {&failChance};
        Il2CppException *exc = nullptr;
        auto *res = Il2cpp::RuntimeInvoke(chM, nullptr, cArgs, &exc);
        if (!exc && res) failed = Il2cpp::GetUnboxedValue<bool>(res);
    }
    if (failed)
    {
        if (auto *fc = ReadObjField(joxObj, "FailedConv"))
            InvokeMethod(fc, "StartThisConv", nullptr, 0);
        auto *idObj = ReadObjField(stored, "MyItemData");
        bool isIap = false, paid = false;
        if (idObj) ReadValField<bool>(idObj, "isIAP", isIap);
        ReadValField<bool>(stored, "PaidItem", paid);
        if (isIap || paid)
        {
            bool inform = true;
            void *uArgs[2] = {stored, &inform};
            InvokeMethod(gm, "UnlockBlueprint", uArgs, 2);
        }
    }
    return true;
}

static void Hook_JoxFailCheck(void *self, const MethodInfo *method)
{
    if (HandleJoxFailWithGreaseMonkey(reinterpret_cast<Il2CppObject *>(self), false))
        return;
    if (auto orig = gOrigJoxFail1.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_JoxFailCheck2(void *self, const MethodInfo *method)
{
    if (HandleJoxFailWithGreaseMonkey(reinterpret_cast<Il2CppObject *>(self), true))
        return;
    if (auto orig = gOrigJoxFail2.load(std::memory_order_acquire))
        orig(self, method);
}

// 4b. InitializeMayhemCards Hook
static void Hook_InitMayhemCards(void *self, const MethodInfo *method)
{
    gMayhemCardsSynced = false;
    EnsureMayhemCardsUpdated();
    if (auto orig = gOrigInitMayhem.load(std::memory_order_acquire))
        orig(self, method);
}

// 4c. Colossal Bastion Launch / Stun hooks
static void Hook_LaunchedIntoSky(void *self, void *dir, float xf, float yf, const MethodInfo *method)
{
    if (auto orig = gOrigLaunchedSky.load(std::memory_order_acquire))
        orig(self, dir, xf, yf, method);
    auto *gm = GetGameManager();
    auto *pu = GetPlayerUnit();
    if (gm && pu && self != pu && gColossalStunCd <= 0.0f &&
        DoesPlayerHaveMayhemCard(gm, pu, "MC_ColossalBastion"))
    {
        gColossalStunCd = 1.0f;
        GrantColossalBastionShield(pu);
    }
}

static void Hook_AddBuff(void *self, void *buff, void *fromUnit, const MethodInfo *method)
{
    auto *pu = GetPlayerUnit();
    if (self && pu && self != pu && buff)
    {
        auto *uObj = reinterpret_cast<Il2CppObject *>(self);
        int32_t bossLv = 0;
        ReadValField<int32_t>(uObj, "Bossfy_Level", bossLv);
        bool isBoss = (bossLv > 0);
        if (!isBoss)
        {
            if (auto *ud = ReadObjField(uObj, "MyUnitData"))
                ReadValField<bool>(ud, "isBoss", isBoss);
        }
        if (isBoss)
        {
            int32_t pLv = 0;
            if (auto *pud = ReadObjField(pu, "MyUnitData"))
                ReadValField<int32_t>(pud, "Level", pLv);
            if (pLv >= 100)
            {
                auto *bObj = reinterpret_cast<Il2CppObject *>(buff);
                bool isBossTp = false;
                if (auto *bm = FindSingleton("BuffManager"))
                {
                    if (ReadObjField(bm, "BossTeleport") == bObj || ReadObjField(bm, "BossBuff_Teleport") == bObj)
                        isBossTp = true;
                }
                if (!isBossTp)
                {
                    std::string bid = ToLowerAscii(ReadStrField(bObj, "ID"));
                    if (bid.find("bossteleport") != std::string::npos || bid == "teleport")
                        isBossTp = true;
                }
                if (isBossTp)
                    return; // Hotfix #7: Boss teleporting disabled for end game players (Lv >= 100)
            }
        }
    }

    if (pu && buff && gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb() &&
        gDeathJobShouldBlockAnyAddBuffCb &&
        gDeathJobShouldBlockAnyAddBuffCb(pu, reinterpret_cast<Il2CppObject *>(self), reinterpret_cast<Il2CppObject *>(buff), reinterpret_cast<Il2CppObject *>(fromUnit)))
        return;

    if (pu && self == pu && gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb() &&
        gDeathJobShouldBlockAddBuffCb &&
        gDeathJobShouldBlockAddBuffCb(pu, reinterpret_cast<Il2CppObject *>(buff), reinterpret_cast<Il2CppObject *>(fromUnit)))
        return;

    if (pu && self == pu && gMutantInterceptAddBuffCb &&
        gMutantInterceptAddBuffCb(pu, reinterpret_cast<Il2CppObject *>(buff), reinterpret_cast<Il2CppObject *>(fromUnit)))
        return;

    if (auto orig = gOrigAddBuff.load(std::memory_order_acquire))
        orig(self, buff, fromUnit, method);
    pu = GetPlayerUnit();
    if (!pu || fromUnit != pu || self == pu || !buff || gColossalStunCd > 0.0f)
        return;
    bool isStun = false, unresStun = false;
    auto *bObj = reinterpret_cast<Il2CppObject *>(buff);
    ReadValField<bool>(bObj, "isStun", isStun);
    ReadValField<bool>(bObj, "UnresistableStun", unresStun);
    if (isStun || unresStun)
    {
        if (auto *gm = GetGameManager(); gm && DoesPlayerHaveMayhemCard(gm, pu, "MC_ColossalBastion"))
        {
            gColossalStunCd = 1.0f;
            GrantColossalBastionShield(pu);
        }
    }
}

// 5a. TakeDamage Hook (Quantum P80 Invuln + Damage Accumulation/Stacks + Colossal Bastion 15% attack shield)
static void Hook_TakeDamage(void *self, float dmg, int dt, int ds, void *fromUnit,
                            P29Vec2 impactPos, P29Vec2 fromPos, bool isCrit,
                            float fromPen, float fromBs, int mst, void *weaponData,
                            const MethodInfo *method)
{
    auto orig = gOrigTakeDamage.load(std::memory_order_acquire);
    if (!orig) return;

    auto *pu = GetPlayerUnit();
    auto *gm = GetGameManager();
    if (pu && self == pu && gIsVehicleMountedCb && gIsVehicleMountedCb())
        return;

    if (pu && self == pu && gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb() &&
        gDeathJobShouldBlockTakeDmgCb &&
        gDeathJobShouldBlockTakeDmgCb(pu, dmg, reinterpret_cast<Il2CppObject *>(fromUnit), ds))
        return;

    if (pu && self == pu && gMutantInterceptTakeDmgCb &&
        gMutantInterceptTakeDmgCb(pu, dmg, reinterpret_cast<Il2CppObject *>(fromUnit), ds))
        return;

    if (pu && self && dmg > 0.0f && gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb() && gDeathJobPreTakeDmgAnyCb)
        gDeathJobPreTakeDmgAnyCb(pu, reinterpret_cast<Il2CppObject *>(self), dmg, reinterpret_cast<Il2CppObject *>(fromUnit));

    bool arctic = false;
    bool wearingPredator = (pu != nullptr && IsPlayerWearingPredatorShield(pu, arctic));

    // Cellular Fusion Core: symbiotic exoskeleton halves incoming damage while fused with Project M.A.X
    if (pu && self == pu && fromUnit != pu && dmg > 0.0f && gIsFusionActiveCb && gIsFusionActiveCb())
        dmg *= 0.50f;

    // Player taking damage with Predator Heavy Shield
    if (pu && self == pu && fromUnit != pu && dmg > 0.0f && wearingPredator)
    {
        if (gPredatorInvulnTimer > 0.0f)
            return; // Invulnerable!

        float maxHp = 0.0f;
        ReadValField<float>(pu, "Current_Max_HP", maxHp);
        gPredatorDmgAccum += dmg;
        if (maxHp > 0.0f && gPredatorDmgAccum >= 2.0f * maxHp)
        {
            gPredatorDmgAccum -= 2.0f * maxHp;
            gPredatorInvulnTimer = 5.0f;
            if (gPredatorStacks < 100)
                ++gPredatorStacks;
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "Patch270129: Quantum P80 PROCCED! 5s invuln, stacks=%d (+%d%% DMG)",
                                gPredatorStacks, gPredatorStacks * 5);
        }
    }

    // Player dealing damage
    if (pu && fromUnit == pu && self != pu && dmg > 0.0f)
    {
        if (wearingPredator && gPredatorStacks > 0)
            dmg *= (1.0f + 0.05f * static_cast<float>(gPredatorStacks));

        if (gm && gColossalAtkCd <= 0.0f && DoesPlayerHaveMayhemCard(gm, pu, "MC_ColossalBastion"))
        {
            if ((std::rand() % 100) < 15)
            {
                gColossalAtkCd = 4.0f;
                GrantColossalBastionShield(pu);
            }
        }
    }

    // 27.02.08 Hotfix #6: Breaking Point buff (15% -> 30% enemy dmg, 10x -> 4x self/ally dmg)
    if (gLastTdDmgStack > 1.0f && gTdEndedAtMs > 0 && (NowSteadyMs() - gTdEndedAtMs) <= 600 && dmg > 0.0f)
    {
        if (pu && self != pu && std::fabs(dmg - 0.15f * gLastTdDmgStack) <= 0.03f * gLastTdDmgStack)
            dmg *= 2.0f;
        else if (pu && self == pu && std::fabs(dmg - 1.50f * gLastTdDmgStack) <= 0.25f * gLastTdDmgStack)
            dmg *= 0.80f;
    }

    orig(self, dmg, dt, ds, fromUnit, impactPos, fromPos, isCrit, fromPen, fromBs, mst, weaponData, method);
    if (gOnUnitDamagedCb && self && dmg > 0.0f)
        gOnUnitDamagedCb(reinterpret_cast<Il2CppObject *>(self), dmg, reinterpret_cast<Il2CppObject *>(fromUnit));
}

// 5b. Absolute Compatibility Hooks (60% heavy shield speed penalty reduction w/ Predator weapons)
static void Hook_UpdateAttackSpeedOnly(void *self, const MethodInfo *method)
{
    auto orig = gOrigUpdAS.load(std::memory_order_acquire);
    if (!orig) return;

    static thread_local bool sInHook = false;
    auto *pu = GetPlayerUnit();
    bool arctic = false;
    if (sInHook || !pu || self != pu ||
        !IsPlayerWearingPredatorShield(pu, arctic) ||
        !IsPlayerWieldingPredatorWeapon(pu))
    {
        orig(self, method);
        return;
    }

    sInHook = true;
    bool oldIgn = false;
    ReadValField<bool>(pu, "ignoreHeavyPenalty", oldIgn);
    WriteValField<bool>(pu, "ignoreHeavyPenalty", true);
    orig(self, method);
    float noPenTotal = 0.0f, noPenFinal = 0.0f;
    ReadValField<float>(pu, "Current_AttackSpeedTotal", noPenTotal);
    ReadValField<float>(pu, "Final_Attack_Speed", noPenFinal);

    WriteValField<bool>(pu, "ignoreHeavyPenalty", oldIgn);
    orig(self, method);
    if (!oldIgn)
    {
        float fullTotal = 0.0f, fullFinal = 0.0f;
        ReadValField<float>(pu, "Current_AttackSpeedTotal", fullTotal);
        ReadValField<float>(pu, "Final_Attack_Speed", fullFinal);
        WriteValField<float>(pu, "Current_AttackSpeedTotal", fullTotal + 0.60f * (noPenTotal - fullTotal));
        WriteValField<float>(pu, "Final_Attack_Speed", fullFinal + 0.60f * (noPenFinal - fullFinal));
    }
    sInHook = false;
}

static void Hook_UpdateMovementSpeedOnly(void *self, const MethodInfo *method)
{
    auto orig = gOrigUpdMS.load(std::memory_order_acquire);
    if (!orig) return;

    static thread_local bool sInHook = false;
    auto *pu = GetPlayerUnit();
    bool arctic = false;
    if (sInHook || !pu || self != pu ||
        !IsPlayerWearingPredatorShield(pu, arctic) ||
        !IsPlayerWieldingPredatorWeapon(pu))
    {
        orig(self, method);
        return;
    }

    sInHook = true;
    bool oldIgn = false;
    ReadValField<bool>(pu, "ignoreHeavyPenalty", oldIgn);
    WriteValField<bool>(pu, "ignoreHeavyPenalty", true);
    orig(self, method);
    float noRatio = 0.0f, noSpd = 0.0f, noAct = 0.0f;
    ReadValField<float>(pu, "Current_MovmentSpeed_Ratio", noRatio);
    ReadValField<float>(pu, "Current_MovementSpeed", noSpd);
    ReadValField<float>(pu, "ActualMovementSpeedRatio", noAct);

    WriteValField<bool>(pu, "ignoreHeavyPenalty", oldIgn);
    orig(self, method);
    if (!oldIgn)
    {
        float fullRatio = 0.0f, fullSpd = 0.0f, fullAct = 0.0f;
        ReadValField<float>(pu, "Current_MovmentSpeed_Ratio", fullRatio);
        ReadValField<float>(pu, "Current_MovementSpeed", fullSpd);
        ReadValField<float>(pu, "ActualMovementSpeedRatio", fullAct);
        WriteValField<float>(pu, "Current_MovmentSpeed_Ratio", fullRatio + 0.60f * (noRatio - fullRatio));
        WriteValField<float>(pu, "Current_MovementSpeed", fullSpd + 0.60f * (noSpd - fullSpd));
        WriteValField<float>(pu, "ActualMovementSpeedRatio", fullAct + 0.60f * (noAct - fullAct));
    }
    sInHook = false;
}

// 5c. UI Item Slot Sprite Overlay Hook
static void Hook_DisplayThisItem(void *self, void *theItem, int theSex, const MethodInfo *method)
{
    if (auto orig = gOrigDisplayItem.load(std::memory_order_acquire))
        orig(self, theItem, theSex, method);
    auto *dispObj = reinterpret_cast<Il2CppObject *>(self);
    auto *itemObj = reinterpret_cast<Il2CppObject *>(theItem);
    SyncUiPredatorOverlay(dispObj, itemObj);
    if (gCustomDisplayItemOverlayCb)
        gCustomDisplayItemOverlayCb(dispObj, itemObj);
    if (gCustomDisplayItemOverlayCb2)
        gCustomDisplayItemOverlayCb2(dispObj, itemObj);
    if (gCustomDisplayItemOverlayCb3)
        gCustomDisplayItemOverlayCb3(dispObj, itemObj);
}

// 6. UIManager.Open_UpdateNote Hook
// Leaves Translator.UpdateNote_String untouched ("Update Note") so Settings natively formats
// "◎ Update Note (27.01.29)", while Open_UpdateNote displays October 2026 note + single Hotfix #1..#5 block.
static void Hook_OpenUpdateNote(void *self, const MethodInfo *method)
{
    UpdateUpdateNoteTexts();
    if (auto orig = gOrigOpenUpdateNote.load(std::memory_order_acquire))
        orig(self, method);
    auto *ui = reinterpret_cast<Il2CppObject *>(self);
    if (ui)
    {
        if (auto *txtComp = ReadObjField(ui, "UpdateNoteDetailDisplay"))
        {
            if (auto *txtObj = InvokeMethod(txtComp, "get_text", nullptr, 0))
            {
                std::string detail = reinterpret_cast<Il2CppString *>(txtObj)->to_string();
                int hotfix9Count = 0;
                for (size_t pos = 0; (pos = detail.find("Hotfix #9", pos)) != std::string::npos; pos += 9)
                    ++hotfix9Count;
                std::string tail = detail.size() > 120 ? detail.substr(detail.size() - 120) : detail;
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "Patch270129: Open_UpdateNote detailLen=%zu hotfix9Count=%d tail='%s'",
                                    detail.size(), hotfix9Count, tail.c_str());
            }
        }
    }
}

// ============================================================
// Public Lifecycle: InstallHooks() & TickOnMain(dt)
// ============================================================
// 11. Instant Ad-Free Revive (Death Screen ReviveAdsButton)
// ============================================================
using Void0AdReviveFn = void (*)(void *, const MethodInfo *);
static std::atomic<Void0AdReviveFn> gOrigWantAdRevive{nullptr};

static void Hook_PlayerWantWatchAdsRevive(void *self, const MethodInfo *)
{
    if (gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb())
    {
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "AbsoluteDeath: Blocked Player_Want_To_Watch_Ads_Revive");
        return;
    }
    auto *gm = reinterpret_cast<Il2CppObject *>(self);
    if (!gm || !IsUnityObjAlive(gm))
        return;
    // Skip AdMob completely and invoke the game's native ad-completed revive callback immediately.
    InvokeMethod(gm, "Done_Watch_Ads_Revive", nullptr, 0);
}

static void EnsureReviveAdsButtonInteractable()
{
    if (gDeathJobImmunityActiveCb && gDeathJobImmunityActiveCb())
        return;
    auto *ui = FindSingleton("UIManager");
    if (!ui || !IsUnityObjAlive(ui))
        return;
    auto *btnObj = ReadObjField(ui, "ReviveAdsButton");
    if (!btnObj || !IsUnityObjAlive(btnObj))
        return;
    auto *go = InvokeMethod(btnObj, "get_gameObject", nullptr, 0);
    if (!go || !IsUnityObjAlive(go))
        return;
    auto *actRes = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    if (!actRes || !Il2cpp::GetUnboxedValue<bool>(actRes))
        return;

    Il2CppObject *btnComp = btnObj;
    auto *btnCls = Il2cpp::GetObjectClass(btnObj);
    if (!btnCls || !FindMethodNG(btnCls, "set_interactable", 1))
    {
        if (auto *uiBtnCls = FindClassSmart("UnityEngine.UI.Button", "UnityEngine.UI.dll"))
        {
            if (auto *t = ClassSysType(uiBtnCls))
            {
                void *args[1] = {t};
                btnComp = InvokeMethod(go, "GetComponent", args, 1);
            }
        }
    }
    if (btnComp && IsUnityObjAlive(btnComp))
    {
        bool yes = true;
        void *args[1] = {&yes};
        InvokeMethod(btnComp, "set_interactable", args, 1);
    }
}

// ============================================================
// 12. Permanent Offline Session Verification Bypass (SessionExpiredPopUp fix)
// ============================================================
static bool DismissUiGameObjectIfActive(Il2CppObject *ui, const char *fieldName)
{
    auto *obj = ReadObjField(ui, fieldName);
    if (!obj || !IsUnityObjAlive(obj))
        return false;
    Il2CppObject *go = obj;
    auto *objCls = Il2cpp::GetObjectClass(obj);
    if (!objCls || !FindMethodNG(objCls, "SetActive", 1))
        go = InvokeMethod(obj, "get_gameObject", nullptr, 0);
    if (!go || !IsUnityObjAlive(go))
        return false;
    auto *actRes = InvokeMethod(go, "get_activeSelf", nullptr, 0);
    if (!actRes || !Il2cpp::GetUnboxedValue<bool>(actRes))
        return false;
    bool off = false;
    void *args[1] = {&off};
    InvokeMethod(go, "SetActive", args, 1);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Dismissed %s", fieldName);
    return true;
}

static void EnsureSessionNeverExpires()
{
    if (auto *gm = GetGameManager(); gm && IsUnityObjAlive(gm))
    {
        bool wasExpired = false;
        if (ReadValField<bool>(gm, "SessionExpired", wasExpired) && wasExpired)
        {
            WriteValField<bool>(gm, "SessionExpired", false);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Cleared SessionExpired=true");
        }
    }

    if (auto *ui = FindSingleton("UIManager"); ui && IsUnityObjAlive(ui))
    {
        DismissUiGameObjectIfActive(ui, "SessionExpiredPopUp");
        DismissUiGameObjectIfActive(ui, "SessionExpired_NewAuthenticationPopUp");
    }
}

using SessionMoveNextFn = bool (*)(void *, const MethodInfo *);
static std::atomic<SessionMoveNextFn> gOrigSessionTimerMoveNext{nullptr};
static bool Hook_SessionTimerMoveNext(void *, const MethodInfo *)
{
    // Stop <SessionTimer> coroutine on step 0 so offline/unverified sessions never expire.
    return false;
}

using Void0SessionFn = void (*)(void *, const MethodInfo *);
static std::atomic<Void0SessionFn> gOrigReSessionAuth{nullptr};
static void Hook_ReSessionAuth(void *, const MethodInfo *)
{
    EnsureSessionNeverExpires();
}

// ============================================================
static void Hook_MasteryGainExp(void *self, Il2CppString *idStr, float amount, const MethodInfo *method)
{
    if (idStr && reinterpret_cast<uintptr_t>(idStr) >= 0x10000ULL)
    {
        std::string low = ToLowerAscii(idStr->to_string());
        if (low.find("dilation") != std::string::npos || low.find("time") != std::string::npos)
            amount *= 1.5f;
    }
    if (auto orig = gOrigMasteryGainExp.load(std::memory_order_acquire))
        orig(self, idStr, amount, method);
}

static void SanitizePlayerProfileAntiCheat(Il2CppObject *gm)
{
    if (!gm)
        return;
    auto *pp = ReadObjField(gm, "MyPlayerProfile");
    if (!pp || reinterpret_cast<uintptr_t>(pp) < 0x10000ULL)
        return;
    int32_t hr = 0;
    if (ReadValField<int32_t>(pp, "HackReportedCount", hr) && hr != 0)
        WriteValField<int32_t>(pp, "HackReportedCount", 0);
    if (!ReadStrField(pp, "HackLog_").empty())
        WriteStrField(pp, "HackLog_", "");
}

static void Hook_ReceiveReward(void *self, const MethodInfo *method)
{
    auto *gm = GetGameManager();
    SanitizePlayerProfileAntiCheat(gm);
    if (self && gm)
    {
        auto *am = reinterpret_cast<Il2CppObject *>(self);
        if (auto *ad = ReadObjField(am, "CurrentlySelectedAD"))
        {
            if (auto *ach = ReadObjField(ad, "CurrentlyDisplayingOne"); ach && !ReadObjField(ach, "Inserted_Data"))
            {
                std::string achId = ReadStrField(ach, "ID");
                if (auto *gd = ReadObjField(gm, "myData"))
                {
                    if (auto *uList = ReadObjField(gd, "UnlockedAchievements"))
                    {
                        int n = ListGetCount(uList);
                        for (int i = 0; i < n && i < 1024; ++i)
                        {
                            if (auto *sv = ListGetItem(uList, i); sv && ReadStrField(sv, "ID") == achId)
                            {
                                WriteObjField(ach, "Inserted_Data", sv);
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    if (auto orig = gOrigReceiveReward.load(std::memory_order_acquire))
        orig(self, method);
}

static bool Hook_IsChristmas(void *self, const MethodInfo *method)
{
    if (gChristmasEventEnabled.load(std::memory_order_acquire))
        return true;
    if (auto orig = gOrigIsChristmas.load(std::memory_order_acquire))
        return orig(self, method);
    return false;
}

// ============================================================
// 13. Building Cooldown Loop Self-Heal (Fixes 0x2a1f03e9 mov w9, wzr clobber -> sub w9, w9, #1)
// ============================================================
static uint32_t *gBldgCdPatchedAddr = nullptr;
static uint32_t  gBldgCdOrigInsn    = 0;

static void EnsureBuildingCooldownLoopFixed()
{
#if defined(__aarch64__) && (defined(__ANDROID__) || defined(__linux__))
    if (gBldgCdPatchedAddr != nullptr)
        return;
    auto *bmCls = FindClassSmart("BuildingManager", "Assembly-CSharp.dll");
    auto *bmImg = bmCls ? Il2cpp::GetClassImage(bmCls) : nullptr;
    if (!bmImg)
        return;

    long pageSz = ::sysconf(_SC_PAGESIZE);
    if (pageSz <= 0)
        pageSz = 4096;
    const uintptr_t pageMask = ~static_cast<uintptr_t>(pageSz - 1);

    for (auto *sub : Il2cpp::GetClasses(bmImg, "BuildingCooldownLoop"))
    {
        auto *m = sub ? FindMethodNG(sub, "MoveNext", 0) : nullptr;
        if (!m || !m->methodPointer)
            continue;
        auto *ins = reinterpret_cast<uint32_t *>(m->methodPointer);
        for (int i = 0; i < 240; ++i)
        {
            if (i > 180 && ins[i] == 0xD65F03C0u)
                break;
            if (ins[i] == 0xB9401D09u && ins[i + 2] == 0xB9001D09u)
            {
                if (ins[i + 1] == 0x2A1F03E9u)
                {
                    uintptr_t addr = reinterpret_cast<uintptr_t>(&ins[i + 1]);
                    uintptr_t page = addr & pageMask;
                    size_t len = static_cast<size_t>(((addr + sizeof(uint32_t) - 1) & pageMask) - page + pageSz);
                    if (::mprotect(reinterpret_cast<void *>(page), len, PROT_READ | PROT_WRITE | PROT_EXEC) == 0)
                    {
                        gBldgCdOrigInsn = ins[i + 1];
                        ins[i + 1] = 0x51000529u; // sub w9, w9, #1
                        gBldgCdPatchedAddr = &ins[i + 1];
                        __builtin___clear_cache(reinterpret_cast<char *>(&ins[i + 1]),
                                                reinterpret_cast<char *>(&ins[i + 2]));
                        ::mprotect(reinterpret_cast<void *>(page), len, PROT_READ | PROT_EXEC);
                        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                            "Patch270129: Fixed BuildingCooldownLoop at %p (0x%08x -> 0x51000529)",
                                            static_cast<void *>(&ins[i + 1]), gBldgCdOrigInsn);
                    }
                    else
                    {
                        __android_log_print(ANDROID_LOG_ERROR, "NetworkManager",
                                            "Patch270129: mprotect failed on BuildingCooldownLoop at %p",
                                            static_cast<void *>(&ins[i + 1]));
                    }
                    return;
                }
                if (ins[i + 1] == 0x51000529u)
                {
                    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                        "Patch270129: Verified BuildingCooldownLoop intact at %p (0x51000529)",
                                        static_cast<void *>(&ins[i + 1]));
                    return;
                }
            }
        }
    }
#endif
}

static void RestoreBuildingCooldownLoopPatch()
{
#if defined(__aarch64__) && (defined(__ANDROID__) || defined(__linux__))
    if (!gBldgCdPatchedAddr)
        return;
    long pageSz = ::sysconf(_SC_PAGESIZE);
    if (pageSz <= 0)
        pageSz = 4096;
    const uintptr_t pageMask = ~static_cast<uintptr_t>(pageSz - 1);
    uintptr_t addr = reinterpret_cast<uintptr_t>(gBldgCdPatchedAddr);
    uintptr_t page = addr & pageMask;
    size_t len = static_cast<size_t>(((addr + sizeof(uint32_t) - 1) & pageMask) - page + pageSz);
    if (::mprotect(reinterpret_cast<void *>(page), len, PROT_READ | PROT_WRITE | PROT_EXEC) == 0)
    {
        *gBldgCdPatchedAddr = gBldgCdOrigInsn;
        __builtin___clear_cache(reinterpret_cast<char *>(gBldgCdPatchedAddr),
                                reinterpret_cast<char *>(gBldgCdPatchedAddr + 1));
        ::mprotect(reinterpret_cast<void *>(page), len, PROT_READ | PROT_EXEC);
    }
    gBldgCdPatchedAddr = nullptr;
    gBldgCdOrigInsn = 0;
#endif
}

#if WS_EDITION == 3
static std::string GetUiTextStr(Il2CppObject *txtObj)
{
    if (!txtObj || !IsUnityObjAlive(txtObj))
        return {};
    if (auto *r = InvokeMethod(txtObj, "get_text", nullptr, 0))
        return reinterpret_cast<Il2CppString *>(r)->to_string();
    return {};
}

static Il2CppObject *FindConstructionPanelObj(Il2CppObject *ui)
{
    if (ui && IsUnityObjAlive(ui))
    {
        if (auto *cp = ReadObjField(ui, "ConstructionPanel"); cp && IsUnityObjAlive(cp))
            return cp;
    }
    if (auto *cpCls = FindClassSmart("ConstructionPanel", "Assembly-CSharp.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cpCls, 4);
        for (const auto &sp : snap.objects)
        {
            if (auto *o = sp.get(); o && IsUnityObjAlive(o))
                return o;
        }
    }
    return nullptr;
}

static void WriteBldgVerifyStatus(const std::string &lastCmd, const std::string &note)
{
    std::string outPath = "/data/data/com.LunariteStudio.WastelandStory/files/network_manager/ws_bldg_status.txt";
    std::ofstream ofs(outPath, std::ios::trunc);
    if (!ofs.is_open())
        return;

    auto *gm = GetGameManager();
    auto *ui = FindSingleton("UIManager");
    auto *bm = FindSingleton("BuildingManager", "Assembly-CSharp.dll");
    auto *pu = GetPlayerUnit();
    auto *cp = FindConstructionPanelObj(ui);

    bool panelActive = false;
    if (cp && IsUnityObjAlive(cp))
    {
        if (auto *go = InvokeMethod(cp, "get_gameObject", nullptr, 0); go && IsUnityObjAlive(go))
        {
            if (auto *act = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
                panelActive = Il2cpp::GetUnboxedValue<bool>(act);
        }
    }

    std::string selId = "none";
    int32_t selLv = 0, curCd = -1, baseCd = -1;
    bool useInteract = false;
    std::string useBtnText;

    if (cp && IsUnityObjAlive(cp))
    {
        if (auto *sb = ReadObjField(cp, "CurrentlySelectedBuilding"); sb && IsUnityObjAlive(sb))
        {
            if (auto *bd = ReadObjField(sb, "MyBuildingData"))
            {
                selId = ReadStrField(bd, "ID");
                ReadValField<int32_t>(bd, "Level", selLv);
                ReadValField<int32_t>(bd, "CurrentCooldown", curCd);
                ReadValField<int32_t>(bd, "BaseCooldown", baseCd);
            }
        }
        if (auto *ub = ReadObjField(cp, "UseButton"); ub && IsUnityObjAlive(ub))
        {
            if (auto *r = InvokeMethod(ub, "get_interactable", nullptr, 0))
                useInteract = Il2cpp::GetUnboxedValue<bool>(r);
        }
        useBtnText = GetUiTextStr(ReadObjField(cp, "UseButtonText"));
        for (char &c : useBtnText)
            if (c == '\n' || c == '\r') c = ' ';
    }

    float thirst = -1.0f, hunger = -1.0f;
    int32_t invEntries = 0;
    int32_t totalStacks = 0;
    int32_t bottleWater = 0;
    if (pu && IsUnityObjAlive(pu))
    {
        ReadValField<float>(pu, "Current_Thirst", thirst);
        ReadValField<float>(pu, "Current_Hungry", hunger);
        if (auto *inv = ReadObjField(pu, "Inventory"))
        {
            invEntries = ListGetCount(inv);
            for (int32_t i = 0; i < invEntries && i < 1024; ++i)
            {
                auto *it = ListGetItem(inv, i);
                if (!it) continue;
                int32_t st = 0;
                ReadValField<int32_t>(it, "CurrentStack", st);
                totalStacks += st;
                if (auto *idObj = ReadObjField(it, "MyItemData"))
                {
                    std::string low = ToLowerAscii(ReadStrField(idObj, "ID") + " " + ReadStrField(idObj, "Name"));
                    if (low.find("water") != std::string::npos)
                        bottleWater += st;
                }
            }
        }
    }

    std::string bldgsSummary;
    if (bm && IsUnityObjAlive(bm))
    {
        if (auto *allB = ReadObjField(bm, "ALL_Buildings"))
        {
            int n = ListGetCount(allB);
            for (int i = 0; i < n && i < 32; ++i)
            {
                auto *b = ListGetItem(allB, i);
                if (!b || !IsUnityObjAlive(b)) continue;
                auto *bd = ReadObjField(b, "MyBuildingData");
                if (!bd) continue;
                int32_t lv = 0, cd = 0, bcd = 0;
                ReadValField<int32_t>(bd, "Level", lv);
                ReadValField<int32_t>(bd, "CurrentCooldown", cd);
                ReadValField<int32_t>(bd, "BaseCooldown", bcd);
                if (!bldgsSummary.empty()) bldgsSummary += ';';
                bldgsSummary += ReadStrField(bd, "ID") + ":" + std::to_string(lv) + ":" +
                                std::to_string(cd) + "/" + std::to_string(bcd);
            }
        }
    }

    ofs << "lastCmd=" << lastCmd << "\n"
        << "note=" << note << "\n"
        << "gmAlive=" << (gm && IsUnityObjAlive(gm) ? 1 : 0) << "\n"
        << "bmAlive=" << (bm && IsUnityObjAlive(bm) ? 1 : 0) << "\n"
        << "panelActive=" << (panelActive ? 1 : 0) << "\n"
        << "selectedId=" << selId << "\n"
        << "selectedLv=" << selLv << "\n"
        << "curCd=" << curCd << "\n"
        << "baseCd=" << baseCd << "\n"
        << "useInteractable=" << (useInteract ? 1 : 0) << "\n"
        << "useBtnText=" << useBtnText << "\n"
        << "thirst=" << thirst << "\n"
        << "hunger=" << hunger << "\n"
        << "invEntries=" << invEntries << "\n"
        << "totalStacks=" << totalStacks << "\n"
        << "bottleWater=" << bottleWater << "\n"
        << "buildings=" << bldgsSummary << "\n";
}

static void PollBldgVerifyCmdOnMain()
{
    static const char *kCmdPath = "/data/data/com.LunariteStudio.WastelandStory/files/network_manager/ws_bldg_cmd.txt";
    std::ifstream ifs(kCmdPath);
    if (!ifs.is_open())
        return;
    std::string cmd;
    std::getline(ifs, cmd);
    ifs.close();
    std::remove(kCmdPath);
    while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == '\n' || cmd.back() == ' '))
        cmd.pop_back();
    if (cmd.empty())
        return;

    auto *ui = FindSingleton("UIManager");
    auto *bm = FindSingleton("BuildingManager", "Assembly-CSharp.dll");
    auto *pu = GetPlayerUnit();
    std::string note = "ok";

    if (cmd == "go_scraptown")
    {
        if (auto *smc = FindSingleton("SceneManager_Custom", "Assembly-CSharp.dll"); smc && IsUnityObjAlive(smc))
        {
            bool isLoad = false;
            int32_t gate = 0;
            void *ga[3] = {Il2cpp::NewString("Scene05_Scraptown"), &isLoad, &gate};
            InvokeMethod(smc, "GoToScene", ga, 3);
            note = "GoToScene Scene05_Scraptown";
        }
        else
        {
            note = "no_smc";
        }
    }
    else if (cmd == "open_panel")
    {
        if (pu && IsUnityObjAlive(pu))
        {
            InvokeMethod(pu, "StopCombatTimer", nullptr, 0);
            WriteValField<bool>(pu, "InCombat", false);
        }
        if (auto *cp0 = FindConstructionPanelObj(ui); cp0 && IsUnityObjAlive(cp0))
            WriteValField<bool>(cp0, "HolidayChecked", true);

        if (bm && IsUnityObjAlive(bm))
        {
            if (auto *wp = ReadObjField(bm, "WaterPump"); wp && IsUnityObjAlive(wp))
            {
                if (auto *bd = ReadObjField(wp, "MyBuildingData"))
                {
                    int32_t lv = 0, bcd = 0, defBcd = 0;
                    ReadValField<int32_t>(bd, "Level", lv);
                    ReadValField<int32_t>(bd, "BaseCooldown", bcd);
                    ReadValField<int32_t>(wp, "BaseCooldown", defBcd);
                    if (defBcd <= 0) defBcd = 300;
                    if (lv < 1)
                    {
                        WriteValField<int32_t>(bd, "Level", 1);
                        WriteValField<bool>(bd, "Initialized", true);
                        WriteValField<int32_t>(bd, "CurrentCooldown", 0);
                    }
                    if (bcd <= 0)
                        WriteValField<int32_t>(bd, "BaseCooldown", defBcd);
                }
            }
        }
        if (ui && IsUnityObjAlive(ui))
        {
            InvokeMethod(ui, "OpenBuildingPanel", nullptr, 0);
            if (auto *cp = FindConstructionPanelObj(ui); cp && IsUnityObjAlive(cp) && bm && IsUnityObjAlive(bm))
            {
                auto *wp = ReadObjField(bm, "WaterPump");
                if (auto *btns = ReadObjField(cp, "AllMyButtons"); btns && wp && IsUnityObjAlive(wp))
                {
                    int bn = ListGetCount(btns);
                    for (int i = 0; i < bn && i < 32; ++i)
                    {
                        auto *cb = ListGetItem(btns, i);
                        if (cb && IsUnityObjAlive(cb) && ReadObjField(cb, "InsertedBuilding") == wp)
                        {
                            void *ca[1] = {cb};
                            InvokeMethod(cp, "ThisCBClicked", ca, 1);
                            InvokeMethod(cp, "UpdateCooldown", nullptr, 0);
                            break;
                        }
                    }
                }
            }
        }
        else
        {
            note = "no_ui";
        }
    }
    else if (cmd == "use_selected")
    {
        if (auto *cp = FindConstructionPanelObj(ui); cp && IsUnityObjAlive(cp))
        {
            bool canClick = false;
            if (auto *ub = ReadObjField(cp, "UseButton"); ub && IsUnityObjAlive(ub))
            {
                if (auto *r = InvokeMethod(ub, "get_interactable", nullptr, 0))
                    canClick = Il2cpp::GetUnboxedValue<bool>(r);
            }
            if (canClick)
            {
                InvokeMethod(cp, "OnUse", nullptr, 0);
                InvokeMethod(cp, "UpdateCooldown", nullptr, 0);
                note = "used_once";
            }
            else
            {
                note = "blocked_by_cooldown";
            }
        }
        else
        {
            note = "no_cp";
        }
    }
    else if (cmd == "close_panel")
    {
        if (ui && IsUnityObjAlive(ui))
            InvokeMethod(ui, "CloseBuildingPanel", nullptr, 0);
    }
    else if (cmd == "dump")
    {
        note = "dumped";
    }
    else
    {
        note = "unknown_cmd";
    }

    WriteBldgVerifyStatus(cmd, note);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129 DEV CMD: %s (%s)", cmd.c_str(), note.c_str());
}
#endif

static Il2CppObject *gXmasSnowGo = nullptr;

static inline Il2CppObject *GetActiveWeatherSnowGo()
{
    return (gXmasSnowGo && IsUnityObjAlive(gXmasSnowGo)) ? gXmasSnowGo : nullptr;
}

static void ActivateWeatherSnowObject(Il2CppObject *snowGo, bool snowOn)
{
    if (!snowGo || !IsUnityObjAlive(snowGo))
        return;
    void *a[1] = {&snowOn};
    InvokeMethod(snowGo, "SetActive", a, 1);
    if (!snowOn)
        return;

    if (auto *psCls = Il2cpp::FindClass("UnityEngine.ParticleSystem"))
    {
        void *ga[1] = {ClassSysType(psCls)};
        if (auto *ps = InvokeMethod(snowGo, "GetComponent", ga, 1); ps && IsUnityObjAlive(ps))
            InvokeMethod(ps, "Play", nullptr, 0);
        if (auto *psArr = InvokeMethod(snowGo, "GetComponentsInChildren", ga, 1))
        {
            if (auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(psArr); arr && arr->max_length > 0)
            {
                for (il2cpp_array_size_t i = 0; i < arr->max_length && i < 16; ++i)
                {
                    if (arr->data[i] && IsUnityObjAlive(arr->data[i]))
                        InvokeMethod(arr->data[i], "Play", nullptr, 0);
                }
            }
        }
    }
    if (auto *wobCls = FindClassSmart("WeatherOB", "Assembly-CSharp.dll"))
    {
        void *wa[1] = {ClassSysType(wobCls)};
        if (auto *wob = InvokeMethod(snowGo, "GetComponent", wa, 1); wob && IsUnityObjAlive(wob))
        {
            if (auto *parts = ReadObjField(wob, "MyPartcles"))
            {
                int n = ListGetCount(parts);
                for (int i = 0; i < n && i < 16; ++i)
                {
                    if (auto *p = ListGetItem(parts, i); p && IsUnityObjAlive(p))
                    {
                        if (auto *pGo = InvokeMethod(p, "get_gameObject", nullptr, 0); pGo && IsUnityObjAlive(pGo))
                        {
                            bool t = true;
                            void *ta[1] = {&t};
                            InvokeMethod(pGo, "SetActive", ta, 1);
                        }
                        InvokeMethod(p, "Play", nullptr, 0);
                    }
                }
            }
            InvokeMethod(wob, "Gradually_StartEmission", nullptr, 0);
        }
    }
}

static void SyncChristmasEventOnMain(Il2CppObject *gm)
{
    if (!gm || !IsUnityObjAlive(gm))
        return;

    const bool wantXmas = gChristmasEventEnabled.load(std::memory_order_acquire);
    bool curWinter = false;
    if (ReadValField<bool>(gm, "isWinter", curWinter) && curWinter != wantXmas)
        WriteValField<bool>(gm, "isWinter", wantXmas);

    auto *slCls = FindClassSmart("SceneLoader", "Assembly-CSharp.dll");
    auto *sl = slCls ? ReadStaticObjField(slCls, "instance") : nullptr;
    if (!sl || !IsUnityObjAlive(sl))
        return;

    bool sceneLoaded = false, loadingOn = false;
    ReadValField<bool>(sl, "SceneLoadingCompleted", sceneLoaded);
    ReadValField<bool>(gm, "LoadingModeOn", loadingOn);
    if (!sceneLoaded || loadingOn)
        return;

    auto setGoActive = [](Il2CppObject *go, bool active) -> bool {
        if (!go || !IsUnityObjAlive(go))
            return false;
        void *a[1] = {&active};
        InvokeMethod(go, "SetActive", a, 1);
        return true;
    };

    auto getObjName = [](Il2CppObject *obj) -> std::string {
        if (!obj || !IsUnityObjAlive(obj))
            return {};
        if (auto *res = InvokeMethod(obj, "get_name", nullptr, 0))
            return reinterpret_cast<Il2CppString *>(res)->to_string();
        return {};
    };

    // Transform::Find is stripped from UnityEngine.CoreModule in v27.02.08; walk children by index instead.
    if (!gXmasSnowGo || !IsUnityObjAlive(gXmasSnowGo))
    {
        gXmasSnowGo = nullptr;
        if (auto *wsCls = FindClassSmart("WeatherSystem", "Assembly-CSharp.dll"))
        {
            if (auto *ws = ReadStaticObjField(wsCls, "instance"); ws && IsUnityObjAlive(ws))
            {
                if (auto *wsTr = InvokeMethod(ws, "get_transform", nullptr, 0); wsTr && IsUnityObjAlive(wsTr))
                {
                    Il2CppObject *exactSnowTr = nullptr;
                    Il2CppObject *fallbackSnowTr = nullptr;
                    auto findSnowRec = [&](auto &self, Il2CppObject *tr, int depth) -> void {
                        if (!tr || !IsUnityObjAlive(tr) || depth > 2 || exactSnowTr)
                            return;
                        if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0); go && IsUnityObjAlive(go))
                        {
                            std::string nm = getObjName(go);
                            if (nm == "\xEB\x88\x88 (\xED\x81\xAC\xEB\xA6\xAC\xEC\x8A\xA4\xEB\xA7\x88\xEC\x8A\xA4 \xEC\x98\x88\xEC\x9D\xB4)")
                            {
                                exactSnowTr = tr;
                                return;
                            }
                            if (!fallbackSnowTr && nm.rfind("\xEB\x88\x88 (", 0) == 0 && nm.find("\xEB\x88\x88\xEB\xB3\xB4\xEB\x9D\xBC") == std::string::npos)
                                fallbackSnowTr = tr;
                        }
                        auto *cntObj = InvokeMethod(tr, "get_childCount", nullptr, 0);
                        int32_t cnt = cntObj ? Il2cpp::GetUnboxedValue<int32_t>(cntObj) : 0;
                        for (int32_t i = 0; i < cnt && i < 64 && !exactSnowTr; ++i)
                        {
                            void *ia[1] = {&i};
                            if (auto *chTr = InvokeMethod(tr, "GetChild", ia, 1))
                                self(self, chTr, depth + 1);
                        }
                    };
                    findSnowRec(findSnowRec, wsTr, 0);
                    Il2CppObject *snowTr = exactSnowTr ? exactSnowTr : fallbackSnowTr;
                    if (snowTr && IsUnityObjAlive(snowTr))
                    {
                        if (auto *snowGo = InvokeMethod(snowTr, "get_gameObject", nullptr, 0); snowGo && IsUnityObjAlive(snowGo))
                        {
                            bool worldPosStays = false;
                            void *sp[2] = {wsTr, &worldPosStays};
                            InvokeMethod(snowTr, "SetParent", sp, 2);
                            gXmasSnowGo = snowGo;
                            gPinnedObjs.push_back(Il2cpp::GC::RetainObject(gXmasSnowGo));
                        }
                    }
                }
            }
        }
    }

    const uintptr_t slPtr = reinterpret_cast<uintptr_t>(sl);
    const int wantInt = wantXmas ? 1 : 0;
    if (slPtr == gLastChristmasScenePtr && wantInt == gLastChristmasAppliedState)
    {
        static auto sLastSnowGuard = std::chrono::steady_clock::now();
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<float>(now - sLastSnowGuard).count() >= 0.50f)
        {
            sLastSnowGuard = now;
            if (gXmasSnowGo && IsUnityObjAlive(gXmasSnowGo))
            {
                bool isIndoorNow = false;
                ReadValField<bool>(sl, "isInDoor", isIndoorNow);
                bool needSnow = wantXmas && !isIndoorNow;
                auto *actObj = InvokeMethod(gXmasSnowGo, "get_activeSelf", nullptr, 0);
                bool curAct = actObj ? Il2cpp::GetUnboxedValue<bool>(actObj) : false;
                if (curAct != needSnow)
                    ActivateWeatherSnowObject(gXmasSnowGo, needSnow);
            }
        }
        return;
    }

    gLastChristmasScenePtr = slPtr;
    gLastChristmasAppliedState = wantInt;

    bool isIndoor = false;
    ReadValField<bool>(sl, "isInDoor", isIndoor);
    WriteValField<bool>(sl, "Winterized", wantXmas);

    bool snowOn = wantXmas && !isIndoor;
    bool snowOk = (gXmasSnowGo && IsUnityObjAlive(gXmasSnowGo));
    if (snowOk)
        ActivateWeatherSnowObject(gXmasSnowGo, snowOn);

    int dateObjCount = 0;
    auto toggleSnapshotComponents = [&](const char *clsName) {
        if (auto *cls = FindClassSmart(clsName, "Assembly-CSharp.dll"))
        {
            auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cls, 8);
            for (const auto &sp : snap.objects)
            {
                auto *comp = sp.get();
                if (!comp)
                    continue;
                if (auto *compGo = InvokeMethod(comp, "get_gameObject", nullptr, 0))
                {
                    if (setGoActive(compGo, wantXmas))
                        ++dateObjCount;
                }
            }
        }
    };
    toggleSnapshotComponents("OnEnableByDate");
    toggleSnapshotComponents("Winterizer");

    auto matchWinterOverlayName = [](const std::string &nm) -> bool {
        if (nm.empty())
            return false;
        return nm.find("_Winterized") != std::string::npos ||
               nm.find("\xEA\xB2\xA8\xEC\x9A\xB8\xED\x99\x94 \xEC\x98\xA4\xEB\xB8\x8C\xEC\xA0\x9D\xED\x8A\xB8") != std::string::npos ||
               nm.find("\xED\x81\xAC\xEB\xA6\xAC\xEC\x8A\xA4\xEB\xA7\x88\xEC\x8A\xA4 \xEC\x8A\xA4\xED\x81\xAC\xEB\xA6\xBD\xED\x8A\xB8") != std::string::npos ||
               nm.find("\xED\x8A\xB8\xEB\xA6\xAC \xEC\xA1\xB0\xEB\xAA\x85 \xEC\x9E\xA5\xEC\x8B\x9D") != std::string::npos;
    };

    int winterOverlayCount = 0;
    auto walkTransform = [&](auto &self, Il2CppObject *tr, int depth) -> void {
        if (!tr || !IsUnityObjAlive(tr) || depth > 6)
            return;
        if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0); go && IsUnityObjAlive(go))
        {
            if (matchWinterOverlayName(getObjName(go)) && setGoActive(go, wantXmas))
                ++winterOverlayCount;
        }
        auto *cntObj = InvokeMethod(tr, "get_childCount", nullptr, 0);
        int32_t cnt = cntObj ? Il2cpp::GetUnboxedValue<int32_t>(cntObj) : 0;
        for (int32_t i = 0; i < cnt && i < 256; ++i)
        {
            void *ia[1] = {&i};
            if (auto *chTr = InvokeMethod(tr, "GetChild", ia, 1))
                self(self, chTr, depth + 1);
        }
    };

    if (auto *bgGo = ReadObjField(sl, "Background"); bgGo && IsUnityObjAlive(bgGo))
    {
        if (auto *bgTr = InvokeMethod(bgGo, "get_transform", nullptr, 0))
            walkTransform(walkTransform, bgTr, 0);
    }
    if (auto *decoTr = ReadObjField(sl, "Deco_Box"); decoTr && IsUnityObjAlive(decoTr))
        walkTransform(walkTransform, decoTr, 0);
    if (auto *terrTr = ReadObjField(sl, "Terrain"); terrTr && IsUnityObjAlive(terrTr))
        walkTransform(walkTransform, terrTr, 0);

    bool bigMamaOk = false;
    if (auto *bigMama = ReadObjField(sl, "Christmas_Big_Mama"); bigMama && IsUnityObjAlive(bigMama))
        bigMamaOk = setGoActive(bigMama, wantXmas);

    bool wdpOk = false;
    if (auto *wdp = ReadObjField(sl, "MyWDP"); wdp && IsUnityObjAlive(wdp))
    {
        if (auto *wdpGo = InvokeMethod(wdp, "get_gameObject", nullptr, 0))
            wdpOk = setGoActive(wdpGo, wantXmas);
    }

    int cqsCount = 0;
    if (wantXmas)
    {
        bool isTown = false;
        ReadValField<bool>(sl, "isTown", isTown);
        if (isTown || bigMamaOk || wdpOk)
        {
            if (auto *cqsCls = FindClassSmart("ChristmasQuestScript", "Assembly-CSharp.dll"))
            {
                auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cqsCls, 4);
                for (const auto &sp : snap.objects)
                {
                    auto *cqs = sp.get();
                    if (!cqs || !IsUnityObjAlive(cqs))
                        continue;
                    if (auto *cqsGo = InvokeMethod(cqs, "get_gameObject", nullptr, 0))
                        setGoActive(cqsGo, true);
                    auto *tree = ReadObjField(cqs, "TheTree");
                    if (tree && IsUnityObjAlive(tree))
                        InvokeMethod(cqs, "install", nullptr, 0);
                    ++cqsCount;
                }
            }
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "Patch270129: Christmas Event synced (active=%d indoor=%d snow=%d winterOverlays=%d dateObjs=%d bigMama=%d wdp=%d cqs=%d)",
                        wantInt, isIndoor ? 1 : 0, snowOk ? 1 : 0, winterOverlayCount, dateObjCount, bigMamaOk ? 1 : 0, wdpOk ? 1 : 0, cqsCount);
}

// ============================================================
// 14. Main Title Screen "Christmas Edition" Subtitle
// ============================================================
static Il2CppObject *gXmasTitleSubGo = nullptr;
static Il2CppObject *gXmasTitleSubTxt = nullptr;
static Il2CppObject *gXmasLeagueInfoRt = nullptr;
static P29Vec2       gXmasLeagueOrigPos{0.0f, 130.0f};
static bool          gXmasLeagueOrigSaved = false;

static void EnsureMainMenuChristmasSubtitle()
{
    if (gXmasTitleSubGo && IsUnityObjAlive(gXmasTitleSubGo))
    {
        if (gXmasTitleSubTxt && IsUnityObjAlive(gXmasTitleSubTxt))
        {
            if (auto *r = InvokeMethod(gXmasTitleSubTxt, "get_text", nullptr, 0))
            {
                if (reinterpret_cast<Il2CppString *>(r)->to_string() != "Christmas Edition")
                {
                    void *ta[1] = {Il2cpp::NewString("Christmas Edition")};
                    InvokeMethod(gXmasTitleSubTxt, "set_text", ta, 1);
                }
            }
        }
        return;
    }

    auto *ui = FindSingleton("UIManager");
    if (!ui || !IsUnityObjAlive(ui))
        return;

    Il2CppObject *titleGo = nullptr;
    if (auto *sh = ReadObjField(ui, "GameTitleShadow"); sh && IsUnityObjAlive(sh))
        titleGo = InvokeMethod(sh, "get_gameObject", nullptr, 0);
    if (!titleGo || !IsUnityObjAlive(titleGo))
    {
        if (auto *mm = ReadObjField(ui, "MainMenu"); mm && IsUnityObjAlive(mm))
        {
            if (auto *mmTr = InvokeMethod(mm, "get_transform", nullptr, 0); mmTr && IsUnityObjAlive(mmTr))
            {
                void *fa[1] = {Il2cpp::NewString("\xEB\xB2\x84\xED\x8A\xBC \xEB\xAA\xA8\xEC\x9D\x8C/\xEA\xB2\x8C\xEC\x9E\x84 \xEC\x9D\xB4\xEB\xA6\x84")};
                if (auto *tTr = InvokeMethod(mmTr, "Find", fa, 1); tTr && IsUnityObjAlive(tTr))
                    titleGo = InvokeMethod(tTr, "get_gameObject", nullptr, 0);
            }
        }
    }
    if (!titleGo || !IsUnityObjAlive(titleGo))
        return;

    auto *titleRt = InvokeMethod(titleGo, "get_transform", nullptr, 0);
    auto *btnGroupRt = (titleRt && IsUnityObjAlive(titleRt)) ? InvokeMethod(titleRt, "get_parent", nullptr, 0) : nullptr;
    if (!btnGroupRt || !IsUnityObjAlive(btnGroupRt))
        return;

    Il2CppObject *subGo = nullptr;
    Il2CppObject *subRt = nullptr;
    {
        void *fa[1] = {Il2cpp::NewString("WS_ChristmasEditionSubtitle")};
        if (auto *existing = InvokeMethod(btnGroupRt, "Find", fa, 1); existing && IsUnityObjAlive(existing))
        {
            subRt = existing;
            subGo = InvokeMethod(existing, "get_gameObject", nullptr, 0);
        }
    }

    if (!subGo || !IsUnityObjAlive(subGo))
    {
        auto *objCls = Il2cpp::FindClass("UnityEngine.Object");
        auto *inst1 = objCls ? FindMethodNG(objCls, "Instantiate", 1) : nullptr;
        if (!inst1)
            return;
        void *ia[1] = {titleGo};
        Il2CppException *exc = nullptr;
        subGo = Il2cpp::RuntimeInvoke(inst1, nullptr, ia, &exc);
        if (exc || !subGo || !IsUnityObjAlive(subGo))
            return;

        void *na[1] = {Il2cpp::NewString("WS_ChristmasEditionSubtitle")};
        InvokeMethod(subGo, "set_name", na, 1);
        gPinnedObjs.push_back(Il2cpp::GC::RetainObject(subGo));

        subRt = InvokeMethod(subGo, "get_transform", nullptr, 0);
        if (!subRt || !IsUnityObjAlive(subRt))
            return;

        bool worldPosStays = false;
        void *sp[2] = {btnGroupRt, &worldPosStays};
        InvokeMethod(subRt, "SetParent", sp, 2);

        int32_t sibIdx = 1;
        void *sia[1] = {&sibIdx};
        InvokeMethod(subRt, "SetSiblingIndex", sia, 1);
    }

    gXmasTitleSubGo = subGo;

    if (subRt && IsUnityObjAlive(subRt))
    {
        P29Vec2 half{0.5f, 0.5f};
        P29Vec2 sz{1200.0f, 90.0f};
        P29Vec2 pos{0.0f, 165.0f};
        P29Vec3 scale{0.50f, 0.50f, 1.0f};
        P29Vec3 zero{0.0f, 0.0f, 0.0f};
        void *ha[1] = {&half};
        void *sza[1] = {&sz};
        void *pa[1] = {&pos};
        void *sa[1] = {&scale};
        void *za[1] = {&zero};
        InvokeMethod(subRt, "set_anchorMin", ha, 1);
        InvokeMethod(subRt, "set_anchorMax", ha, 1);
        InvokeMethod(subRt, "set_pivot", ha, 1);
        InvokeMethod(subRt, "set_sizeDelta", sza, 1);
        InvokeMethod(subRt, "set_localScale", sa, 1);
        InvokeMethod(subRt, "set_localEulerAngles", za, 1);
        InvokeMethod(subRt, "set_anchoredPosition", pa, 1);
    }

    Il2CppObject *olComp = nullptr;
    if (auto *olCls = FindClassSmart("UnityEngine.UI.Outline", "UnityEngine.UI.dll"))
    {
        if (auto *olType = ClassSysType(olCls))
        {
            void *ga[1] = {olType};
            olComp = InvokeMethod(subGo, "GetComponent", ga, 1);
            if (olComp && IsUnityObjAlive(olComp))
            {
                P29Vec2 od{1.5f, -2.0f};
                void *oda[1] = {&od};
                InvokeMethod(olComp, "set_effectDistance", oda, 1);
            }
        }
    }
    if (auto *shCls = FindClassSmart("UnityEngine.UI.Shadow", "UnityEngine.UI.dll"))
    {
        if (auto *shType = ClassSysType(shCls))
        {
            void *ga[1] = {shType};
            if (auto *arrObj = InvokeMethod(subGo, "GetComponents", ga, 1))
            {
                auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(arrObj);
                for (il2cpp_array_size_t i = 0; i < arr->max_length && i < 8; ++i)
                {
                    auto *s = arr->data[i];
                    if (s && s != olComp && IsUnityObjAlive(s))
                    {
                        P29Vec2 sd{2.2f, -2.5f};
                        void *sda[1] = {&sd};
                        InvokeMethod(s, "set_effectDistance", sda, 1);
                    }
                }
            }
        }
    }

    if (auto *txtCls = FindClassSmart("UnityEngine.UI.Text", "UnityEngine.UI.dll"))
    {
        if (auto *txtType = ClassSysType(txtCls))
        {
            void *ga[1] = {txtType};
            if (auto *txt = InvokeMethod(subGo, "GetComponent", ga, 1); txt && IsUnityObjAlive(txt))
            {
                gXmasTitleSubTxt = txt;
                gPinnedObjs.push_back(Il2cpp::GC::RetainObject(txt));
                bool f = false, t = true;
                int32_t fsz = 48;
                int32_t align = 4; // MiddleCenter
                int32_t ovf = 1;   // Overflow
                P29Color xmasCyan{0.42f, 0.94f, 1.00f, 1.00f};
                void *fa[1] = {&f};
                void *ta1[1] = {&t};
                void *fsza[1] = {&fsz};
                void *ala[1] = {&align};
                void *ova[1] = {&ovf};
                void *ca[1] = {&xmasCyan};
                void *txta[1] = {Il2cpp::NewString("Christmas Edition")};
                InvokeMethod(txt, "set_resizeTextForBestFit", fa, 1);
                InvokeMethod(txt, "set_supportRichText", ta1, 1);
                InvokeMethod(txt, "set_fontSize", fsza, 1);
                InvokeMethod(txt, "set_alignment", ala, 1);
                InvokeMethod(txt, "set_horizontalOverflow", ova, 1);
                InvokeMethod(txt, "set_verticalOverflow", ova, 1);
                InvokeMethod(txt, "set_raycastTarget", fa, 1);
                InvokeMethod(txt, "set_color", ca, 1);
                InvokeMethod(txt, "set_text", txta, 1);
            }
        }
    }

    {
        void *lfa[1] = {Il2cpp::NewString("\xEC\x8B\x9C\xEC\xA6\x8C|\xEB\xA6\xAC\xEA\xB7\xB8 \xEC\xA0\x95\xEB\xB3\xB4")};
        if (auto *lRt = InvokeMethod(btnGroupRt, "Find", lfa, 1); lRt && IsUnityObjAlive(lRt))
        {
            if (!gXmasLeagueOrigSaved)
            {
                if (auto *pBox = InvokeMethod(lRt, "get_anchoredPosition", nullptr, 0))
                    gXmasLeagueOrigPos = Il2cpp::GetUnboxedValue<P29Vec2>(pBox);
                gXmasLeagueOrigSaved = true;
            }
            gXmasLeagueInfoRt = lRt;
            P29Vec2 shifted{gXmasLeagueOrigPos.x, 114.0f};
            void *pa[1] = {&shifted};
            InvokeMethod(lRt, "set_anchoredPosition", pa, 1);
        }
    }

    bool on = true;
    void *oa[1] = {&on};
    InvokeMethod(subGo, "SetActive", oa, 1);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Attached MainMenu 'Christmas Edition' subtitle");
}

static void TeardownMainMenuChristmasSubtitle()
{
    if (gXmasLeagueInfoRt && IsUnityObjAlive(gXmasLeagueInfoRt) && gXmasLeagueOrigSaved)
    {
        void *pa[1] = {&gXmasLeagueOrigPos};
        InvokeMethod(gXmasLeagueInfoRt, "set_anchoredPosition", pa, 1);
    }
    if (gXmasTitleSubGo && IsUnityObjAlive(gXmasTitleSubGo))
    {
        bool off = false;
        void *oa[1] = {&off};
        InvokeMethod(gXmasTitleSubGo, "SetActive", oa, 1);
        if (auto *objCls = Il2cpp::FindClass("UnityEngine.Object"))
        {
            if (auto *dM = FindMethodNG(objCls, "Destroy", 1))
            {
                void *da[1] = {gXmasTitleSubGo};
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(dM, nullptr, da, &exc);
            }
        }
    }
    gXmasTitleSubGo = nullptr;
    gXmasTitleSubTxt = nullptr;
    gXmasLeagueInfoRt = nullptr;
}

static void EnsureScp9309Buffed()
{
    if (gScp9309Patched)
        return;
    auto *idm = FindSingleton("ItemDataManager");
    if (!idm)
        return;
    void *qa[1] = {Il2cpp::NewString("SCP-9309 (Servitor Drone)")};
    auto *itemData = InvokeMethod(idm, "QueryItem", qa, 1);
    if (!itemData)
        return;
    static const char *kScpSpecEn =
        "• Item #: \n<color=red>9309</color>\n\n"
        "• Containment Class: \n<color=red>Keter</color> \n\n"
        "• Special Containment Procedures: \n<color=red>SCP-9309 cannot be physically contained.</color>\n\n"
        "• Description: \n<color=grey>SCP-9309, also known as the Abyssal Parasite, is a semi-sentient, non-corporeal entity resembling a levitating, pupil-like eye shrouded in a dark mist. It attaches to the host rapidly begins symbiotic-turned-parasitic behavior in both physical and mental level.</color> \n\n"
        "• Effects:\n"
        "<color=grey>1. Automatically collect resources.</color>\n\n"
        "<color=grey>2. Automatically pick up items.</color>\n\n"
        "<color=magenta>3. Deals true damage to nearby enemies every 6 seconds during combat.</color>\n\n"
        "<color=magenta>4. As combat continues or the kill combo increases, SCP-9309 grows larger and becomes more dangerous... and may attack you.</color>\n\n";
    for (const char *fn : {"ItemSpeciality", "Speciality"})
    {
        if (auto *sd = ReadObjField(itemData, fn))
            SetStringDataTexts(sd, kScpSpecEn, "");
    }
    gScp9309Patched = true;
}

static void InstallHooks()
{
    if (gHooksInstalled.exchange(true))
        return;

    auto hookMethod = [](Il2CppClass *cls, const char *name, int argc, void *hookFn, auto &origAtom) -> bool {
        if (!cls) return false;
        auto *m = FindMethodNG(cls, name, argc);
        if (!m || !m->methodPointer) return false;
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, hookFn, &tramp) == 0 && tramp)
        {
            origAtom.store(reinterpret_cast<std::remove_reference_t<decltype(origAtom.load())>>(tramp), std::memory_order_release);
            return true;
        }
        return false;
    };

    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    auto *gmCls   = FindClassSmart("GameManager", "Assembly-CSharp.dll");
    auto *lambCls = FindClassSmart("LambBossFight", "Assembly-CSharp.dll");
    auto *itemCls = FindClassSmart("Item", "Assembly-CSharp.dll");
    auto *joxCls  = FindClassSmart("JoxScript", "Assembly-CSharp.dll");
    auto *uiCls   = FindClassSmart("UIManager", "Assembly-CSharp.dll");
    auto *iidCls  = FindClassSmart("ItemImageDisplayer", "Assembly-CSharp.dll");

    int okCnt = 0;
    okCnt += hookMethod(unitCls, "Can_I_EquipThis", 1, reinterpret_cast<void *>(Hook_CanIEquipThis), gOrigCanEquip);
    okCnt += hookMethod(gmCls,   "SummonMine_Trapper", 2, reinterpret_cast<void *>(Hook_SummonMineTrapper), gOrigSummonTrapper);
    okCnt += hookMethod(lambCls, "LambKilled", 0, reinterpret_cast<void *>(Hook_LambKilled), gOrigLambKilled);
    okCnt += hookMethod(itemCls, "Give_Me_EnhanceChance", 0, reinterpret_cast<void *>(Hook_GiveMeEnhanceChance), gOrigEnhanceChance);
    okCnt += hookMethod(joxCls,  "JoxFailCheck", 0, reinterpret_cast<void *>(Hook_JoxFailCheck), gOrigJoxFail1);
    okCnt += hookMethod(joxCls,  "JoxFailCheck2", 0, reinterpret_cast<void *>(Hook_JoxFailCheck2), gOrigJoxFail2);
    okCnt += hookMethod(gmCls,   "InitializeMayhemCards", 0, reinterpret_cast<void *>(Hook_InitMayhemCards), gOrigInitMayhem);
    okCnt += hookMethod(unitCls, "Launched_Into_Sky", 3, reinterpret_cast<void *>(Hook_LaunchedIntoSky), gOrigLaunchedSky);
    okCnt += hookMethod(unitCls, "AddBuff", 2, reinterpret_cast<void *>(Hook_AddBuff), gOrigAddBuff);
    okCnt += hookMethod(unitCls, "TakeDamage", 11, reinterpret_cast<void *>(Hook_TakeDamage), gOrigTakeDamage);
    okCnt += hookMethod(unitCls, "UpdateAttackSpeedOnly", 0, reinterpret_cast<void *>(Hook_UpdateAttackSpeedOnly), gOrigUpdAS);
    okCnt += hookMethod(unitCls, "UpdateMovementSpeedOnly", 0, reinterpret_cast<void *>(Hook_UpdateMovementSpeedOnly), gOrigUpdMS);
    okCnt += hookMethod(uiCls,   "Open_UpdateNote", 0, reinterpret_cast<void *>(Hook_OpenUpdateNote), gOrigOpenUpdateNote);
    okCnt += hookMethod(iidCls,  "DisplayThisItem", 2, reinterpret_cast<void *>(Hook_DisplayThisItem), gOrigDisplayItem);
    okCnt += hookMethod(gmCls,   "Player_Want_To_Watch_Ads_Revive", 0, reinterpret_cast<void *>(Hook_PlayerWantWatchAdsRevive), gOrigWantAdRevive);
    int masteryHook = hookMethod(gmCls, "Mastery_Gain_EXP", 2, reinterpret_cast<void *>(Hook_MasteryGainExp), gOrigMasteryGainExp) ? 1 : 0;
    okCnt += masteryHook;
    int xmasHook = hookMethod(gmCls, "isChristmas", 0, reinterpret_cast<void *>(Hook_IsChristmas), gOrigIsChristmas) ? 1 : 0;
    okCnt += xmasHook;
    if (auto *amCls = FindClassSmart("AchievementManager", "Assembly-CSharp.dll"))
        okCnt += hookMethod(amCls, "ReceiveReward", 0, reinterpret_cast<void *>(Hook_ReceiveReward), gOrigReceiveReward);

    int reAuthHook = hookMethod(gmCls, "Re_SessionAuthentication", 0, reinterpret_cast<void *>(Hook_ReSessionAuth), gOrigReSessionAuth) ? 1 : 0;
    okCnt += reAuthHook;

    int sessionTimerHook = 0;
    if (gmCls)
    {
        if (auto *gmImg = Il2cpp::GetClassImage(gmCls))
        {
            for (auto *sub : Il2cpp::GetClasses(gmImg, "SessionTimer"))
            {
                if (sub && hookMethod(sub, "MoveNext", 0, reinterpret_cast<void *>(Hook_SessionTimerMoveNext), gOrigSessionTimerMoveNext))
                {
                    sessionTimerHook = 1;
                    okCnt += 1;
                    break;
                }
            }
        }
    }

    EnsureBuildingCooldownLoopFixed();
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "Patch270129: Installed %d hooks (sessionTimer=%d reAuth=%d xmas=%d)", okCnt, sessionTimerHook, reAuthHook, xmasHook);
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

    if (gColossalStunCd > 0.0f) gColossalStunCd = std::max(0.0f, gColossalStunCd - dt);
    if (gColossalAtkCd > 0.0f)  gColossalAtkCd  = std::max(0.0f, gColossalAtkCd - dt);
    if (gPredatorInvulnTimer > 0.0f) gPredatorInvulnTimer = std::max(0.0f, gPredatorInvulnTimer - dt);

    static bool sInitNoteDone = false;
    if (!sInitNoteDone)
    {
        if (GetGameManager() && FindSingleton("Translator"))
        {
            UpdateUpdateNoteTexts();
            sInitNoteDone = true;
        }
    }

    static float sSyncAccum = 0.0f;
    sSyncAccum += dt;
    if (!gPredatorItemsRegistered || !gMayhemCardsSynced || sSyncAccum >= 0.50f)
    {
        sSyncAccum = 0.0f;
        EnsurePredatorItemsRegistered();
        if (auto *gm = GetGameManager())
        {
            if (auto *allCards = ReadObjField(gm, "ALL_Mayham_Cards"))
            {
                if (ListGetCount(allCards) != gLastAllMayhemCount)
                    gMayhemCardsSynced = false;
            }
        }
        if (!gMayhemCardsSynced)
            EnsureMayhemCardsUpdated();
        EnsureReviveAdsButtonInteractable();
        if (sInitNoteDone)
            EnsureSessionNeverExpires();
        EnsureScp9309Buffed();
        SyncChristmasEventOnMain(GetGameManager());
        EnsureMainMenuChristmasSubtitle();
        SanitizePlayerProfileAntiCheat(GetGameManager());
#if WS_EDITION == 3
        PollBldgVerifyCmdOnMain();
#endif
    }

    if (auto *gm = GetGameManager())
    {
        bool tdRunning = false;
        ReadValField<bool>(gm, "TimeDilationRunning", tdRunning);
        if (auto *pu = GetPlayerUnit(); pu && IsUnityObjAlive(pu))
        {
            if (tdRunning)
            {
                float stack = 0.0f;
                if (ReadValField<float>(pu, "TimDilation_DMG_Stack", stack) && stack > 0.0f)
                    gLastTdDmgStack = stack;
            }
            else if (gTdRunningPrev && gLastTdDmgStack > 1.0f)
            {
                gTdEndedAtMs = NowSteadyMs();
            }
        }
        gTdRunningPrev = tdRunning;
    }

    if (auto *pu = GetPlayerUnit(); pu && IsUnityObjAlive(pu))
    {
        if (auto *srv = ReadObjField(pu, "Current_Servitor"); srv && IsUnityObjAlive(srv))
        {
            std::string sid = ToLowerAscii(ReadStrField(srv, "ID"));
            if (sid.find("9309") != std::string::npos || sid.find("scp") != std::string::npos)
            {
                float expBonus = 0.0f;
                if (ReadValField<float>(pu, "Bonus_EXPGain_Ratio", expBonus) && expBonus < 0.0f)
                    WriteValField<float>(pu, "Bonus_EXPGain_Ratio", expBonus + 0.33f);
            }
        }
        bool inCombat = false;
        ReadValField<bool>(pu, "InCombat", inCombat);
        if (!inCombat && (gPredatorStacks > 0 || gPredatorDmgAccum > 0.0f))
        {
            gPredatorStacks = 0;
            gPredatorDmgAccum = 0.0f;
        }
        SyncWorldPredatorShieldVisual(pu);
    }
}

} // namespace Patch270129
