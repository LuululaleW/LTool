// Android-LibTool-New/app/src/main/jni/Includes/ProjectMaxCompanion.h
// C++17 / ProjectMaxCompanion.h / Android ARM64 IL2CPP / com.LunariteStudio.WastelandStory
// Standalone Companion Slot #10 "Project M.A.X" (independent from Doctor Mando in Slot #9):
// - Brand-new cloned Unit + independent UnitData ("PROJECT_MAX") + independent Inventory & Perks
// - 20 palette-indexed RGBA32 pixel-art sprites rendered via World-Space Canvas + RawImage
// - True 2-direction flipping + dynamic arm foreground/background swap:
//     * Facing Right (forward): Right arm (green Hulk + steel-blue Riot blade) in foreground, Left Venom arm behind
//     * Facing Left (backward): Full rig mirrors Left, Left Venom arm swaps to foreground, Right arm behind
// - Stats (1/3 nerfed): 100,000 HP, 2,000 True DMG, 20,000 Phys/Elem Def, Evolution +1% HP/DMG per 100 pts (+N green tag)
// - Abilities: Gluttonous Absorption (3-step devour), Chaotic Blade Flurry (50 kills), Colossal Cleave (100 kills),
//              Abyssal Roar (10% Max HP lost), Player Bonus Resonance (instant Special Attack + 50% Rage Gen 5s).
#pragma once

#include "ProjectMaxSprites.h"
#include "ProjectMaxRoarAudio.h"
#include <algorithm>
#include <android/log.h>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ProjectMax
{

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };
struct UBounds { Vec3 center; Vec3 extents; };
struct Color32 { uint8_t r, g, b, a; };
struct UColor { float r, g, b, a; };

struct MutationBuffEntry
{
    std::string id;       // Resource / GameObject name, e.g. "[변이_가시]"
    std::string titleEn;  // Clean display name without Hangul box glyphs
    std::string titleVi;
    std::string descEn;
    std::string descVi;
    bool owned = false;
};

struct PersistData
{
    int evoPoints = 0;
    int evoLevel = 0;
    float devouredMaxHp = 0.0f;
    int kill50 = 0;
    int kill100 = 0;
    int totalKills = 0;
    std::vector<std::string> mutationBuffIds;
};

static inline void PinManagedObj(std::vector<std::shared_ptr<Il2CppObject>> &pins, Il2CppObject *obj)
{
    if (obj)
        pins.push_back(Il2cpp::GC::RetainObject(obj));
}

struct RigRefs
{
    uintptr_t unitPtr = 0;
    Il2CppObject *unit = nullptr;
    Il2CppObject *rigRootTr = nullptr;   // Self-contained Hulk-crouch 2-joint skeleton under FlipPart!
    Il2CppObject *shadowTr = nullptr;    // Unit's ground shadow ("그림자") for exact 0-float foot grounding!
    float baseRootLocalY = 0.0f;
    bool grounded = false;
    int baseOrd = 20;
    int sortLayer = 0;
    int lastArmFacing = -1; // -1=unset, 1=right(R-arm front), 0=left(L-arm front)

    Il2CppObject *bodyTr = nullptr;
    Il2CppObject *bodyRaw = nullptr;
    Il2CppObject *bodyGlowTr = nullptr;
    Il2CppObject *bodyGlowRaw = nullptr;
    Il2CppObject *pelvisTr = nullptr;
    Il2CppObject *pelvisRaw = nullptr;
    Il2CppObject *headTr = nullptr;      // Parented directly to bodyTr so head NEVER detaches from neck!
    Il2CppObject *headGlowRaw = nullptr;
    Il2CppObject *jawTr = nullptr;       // Articulated moving lower jaw (child of headTr) for 5s chewing & roar!
    Il2CppObject *tongueTr = nullptr;

    // 2-Joint Legs (Thigh + Shin/Foot) in Hulk crouched stride + Canvas handles for Left/Right depth swap!
    Il2CppObject *frontThighTr = nullptr;
    Il2CppObject *frontThighCanvas = nullptr;
    Il2CppObject *frontThighGlowRaw = nullptr;
    Il2CppObject *frontShinTr = nullptr;
    Il2CppObject *frontShinCanvas = nullptr;
    Il2CppObject *frontShinGlowRaw = nullptr;
    Il2CppObject *backThighTr = nullptr;
    Il2CppObject *backThighCanvas = nullptr;
    Il2CppObject *backThighGlowRaw = nullptr;
    Il2CppObject *backShinTr = nullptr;
    Il2CppObject *backShinCanvas = nullptr;
    Il2CppObject *backShinGlowRaw = nullptr;

    // 2-Joint Left Arm (massive ~90% black Venom + arm tendrils, hanging LOW trailing behind)
    Il2CppObject *leftUpperTr = nullptr;
    Il2CppObject *leftUpperCanvas = nullptr;
    Il2CppObject *leftUpperGlowRaw = nullptr;
    Il2CppObject *leftFistTr = nullptr;
    Il2CppObject *leftFistCanvas = nullptr;
    Il2CppObject *leftFistGlowRaw = nullptr;
    Il2CppObject *armTendril1Tr = nullptr;
    Il2CppObject *armTendril1Canvas = nullptr;
    Il2CppObject *armTendril2Tr = nullptr;
    Il2CppObject *armTendril2Canvas = nullptr;

    // 2-Joint Right Arm (light-Venom muscular green Hulk + V22 straight fishtail lance / V21 BioMegaBlade)
    Il2CppObject *rightUpperTr = nullptr;
    Il2CppObject *rightUpperCanvas = nullptr;
    Il2CppObject *rightUpperGlowRaw = nullptr;
    Il2CppObject *rightForeTr = nullptr;
    Il2CppObject *rightForeCanvas = nullptr;
    Il2CppObject *rightForeGlowRaw = nullptr;
    Il2CppObject *riotBladeTr = nullptr;
    Il2CppObject *riotBladeRaw = nullptr;
    Il2CppObject *riotBladeCanvas = nullptr;

    std::vector<Il2CppObject *> glowRawList; // Strict body-only Mutation glow RawImages (ZERO tentacles, ZERO blades!)
    Il2CppObject *btTr[4] = {nullptr, nullptr, nullptr, nullptr};
    Il2CppObject *btCanvas[4] = {nullptr, nullptr, nullptr, nullptr};
    static constexpr int kClawWaveCount = 3;
    Il2CppObject *clawWaveGo[kClawWaveCount] = {nullptr, nullptr, nullptr};
    Il2CppObject *clawWaveTr[kClawWaveCount] = {nullptr, nullptr, nullptr};
    Il2CppObject *clawWaveRaw[kClawWaveCount] = {nullptr, nullptr, nullptr};
    static constexpr int kSonicRingCount = 4;
    Il2CppObject *sonicRingGo[kSonicRingCount] = {nullptr, nullptr, nullptr, nullptr};
    Il2CppObject *sonicRingTr[kSonicRingCount] = {nullptr, nullptr, nullptr, nullptr};
    Il2CppObject *sonicRingRaw[kSonicRingCount] = {nullptr, nullptr, nullptr, nullptr};
    Il2CppObject *slashWaveGo = nullptr;
    Il2CppObject *slashWaveTr = nullptr;
    Il2CppObject *clawSwipeGo = nullptr;
    Il2CppObject *clawSwipeTr = nullptr;
    Il2CppObject *clawSwipeRaw = nullptr;
    Il2CppObject *groundCrackGo = nullptr;
    Il2CppObject *groundCrackTr = nullptr;
    Il2CppObject *groundCrackRaw = nullptr;
    Il2CppObject *roarWaveGo = nullptr;
    Il2CppObject *roarWaveTr = nullptr;
    Il2CppObject *roarWaveRaw = nullptr;
    Il2CppObject *biteBurstGo = nullptr;
    Il2CppObject *biteBurstTr = nullptr;
    std::vector<std::shared_ptr<Il2CppObject>> pins;
    bool lastBioMega = false;
    bool isPlayerFusion = false;
    bool built = false;
};

// Cached Unity Texture2D objects (retained against GC)
struct SpriteTexCache
{
    bool ready = false;
    std::vector<std::shared_ptr<Il2CppObject>> pins;
    Il2CppObject *head = nullptr;
    Il2CppObject *jawLower = nullptr;
    Il2CppObject *tongue = nullptr;
    Il2CppObject *body = nullptr;
    Il2CppObject *bodyLeft = nullptr;
    Il2CppObject *pelvisRight = nullptr;
    Il2CppObject *pelvisLeft = nullptr;
    Il2CppObject *leftBigUpper = nullptr;
    Il2CppObject *leftBigFist = nullptr;
    Il2CppObject *rightUpper = nullptr;
    Il2CppObject *rightFore = nullptr;
    Il2CppObject *thighFront = nullptr;
    Il2CppObject *shinFront = nullptr;
    Il2CppObject *thighBack = nullptr;
    Il2CppObject *shinBack = nullptr;
    Il2CppObject *bt[4] = {nullptr, nullptr, nullptr, nullptr};
    Il2CppObject *armTendril = nullptr;
    Il2CppObject *riotBlade = nullptr;
    Il2CppObject *bioMegaBlade = nullptr;
    Il2CppObject *slashArc = nullptr;
    Il2CppObject *groundCrack = nullptr;
    Il2CppObject *portrait = nullptr;
    Il2CppObject *roarWave = nullptr;
    Il2CppObject *biteBurst = nullptr;
    Il2CppObject *slashWound = nullptr;
    Il2CppObject *bodyGlowRight = nullptr;
    Il2CppObject *bodyGlowLeft = nullptr;
    Il2CppObject *headGlow = nullptr;
    Il2CppObject *limbGlowSoft = nullptr;
    Il2CppObject *clawWaveDown = nullptr;
    Il2CppObject *clawWaveUp = nullptr;
    Il2CppObject *bleedWound = nullptr;
    Il2CppObject *bleedThorn = nullptr;
    Il2CppObject *bleedSplatter = nullptr;
    Il2CppObject *sonicRing = nullptr;
};

// M.A.X Mod-Menu Test-Dummy Showcase state (1=Roar, 2=Flurry, 3=Cleave, 4=Devour 5s Chew, 5=All 4 Continuous Reel!)
struct TestDummyEntry
{
    Il2CppObject *unit = nullptr;
    std::shared_ptr<Il2CppObject> pin;
    Vec3 anchorPos = {0, 0, 0};
    float physicsUnlockTimer = 0.0f;
};
struct PinnedUnit
{
    Il2CppObject *obj = nullptr;
    std::shared_ptr<Il2CppObject> pin;
};
struct FearedEnemyEntry
{
    Il2CppObject *unit = nullptr;
    float timer = 0.0f;
    std::shared_ptr<Il2CppObject> pin;
};
static std::atomic<int> gShowcaseRequestedSkill{0};
static int gShowcaseActiveSkill = 0;
static float gShowcaseCountdown = 0.0f;
static float gShowcasePostSpawnDelay = 0.0f;
static int gShowcasePendingFireSkill = 0;
static std::atomic<float> gShowcaseUiCountdown{0.0f};
static std::atomic<int> gShowcaseUiSkill{0};
static std::vector<TestDummyEntry> gTestDummies;
static std::vector<FearedEnemyEntry> gFearedEnemies;

// Native Cinematic Mode + Dynamic Zoomed-Out POV & Camera Tracking + Skill Title Banner!
static bool gCinematicActive = false;
static bool gCinematicShowBars = true;
static int gCinematicSkillId = 0; // 1=Roar, 2=Flurry, 3=Cleave, 4=Devour, 5=Obstacle Super Leap
static std::atomic<int> gCinematicBannerSkill{0}; // Read by DrawThread to render title banner on top black bar!
static std::atomic<bool> gCinematicUiHideToggle{false};
static float gCinematicElapsed = 0.0f;
static float gCinematicPostHold = 0.0f;
static bool gCinematicSkillStarted = false;
static float gCinematicBasePOV = 0.382f;
static Il2CppObject *gCamAnchorTr = nullptr;
static std::vector<std::shared_ptr<Il2CppObject>> gCamAnchorPins;
static Vec3 gCamAnchorPos = {0, 0, 0};
static Vec3 gCinematicMaxAnchorPos = {0, 0, 0};
static bool gCinematicHasMaxAnchor = false;
static std::vector<PinnedUnit> gHiddenPlayerGOs;
static std::vector<PinnedUnit> gTestObstacles;

// Innate Obstacle Super Leap state machine (crouch -> high forward leap -> landing knee shock compress & stand)
enum LeapPhase
{
    kLeapNone = 0,
    kLeapCrouch = 1,
    kLeapAir = 2,
    kLeapLand = 3
};
static int gLeapPhase = kLeapNone;
static float gLeapTimer = 0.0f;
static float gLeapCooldown = 0.0f;
static Vec3 gLeapStartPos = {0, 0, 0};
static Vec3 gLeapEndPos = {0, 0, 0};
static float gLeapDir = 1.0f;
static float gLeapPeakHeight = 0.45f;
static bool gLeapRbWasSimulated = true;
static bool gLeapRbHadBackup = false;
static float gWalkStuckTimer = 0.0f;
static float gWalkStuckRefX = 0.0f;
static float gWalkStuckDir = 0.0f;

// Singleton Athena (GameManager.Universal_Athena + Universal_Athena_Projector) showcase state
struct SavedSRState
{
    Il2CppObject *sr = nullptr;
    std::shared_ptr<Il2CppObject> pin;
    int origOrder = 0;
    int origLayerId = 0;
};
static Il2CppObject *gSingletonAthenaUnit = nullptr;
static Il2CppObject *gSingletonAthenaProj = nullptr;
static std::vector<std::shared_ptr<Il2CppObject>> gSingletonAthenaPins;
static Vec3 gSingletonAthenaOrigPos = {0, 0, 0};
static Vec3 gSingletonAthenaOrigScale = {1, 1, 1};
static std::vector<SavedSRState> gAthenaSavedSRs;

// Continuous All-5-Scenes Showcase Reel (skillId = 6: Roar -> Flurry -> Cleave -> Devour -> Super Leap!)
static bool gReelActive = false;
static int gReelStep = 0; // 1..5
static float gReelTransitionTimer = 0.0f;

// Menu mode switches: Summon Dummy unlocks 5-Scene Reel (with Cinematic Mode OFF, runs barless showcase)!
static std::atomic<bool> gOptCinematicMode{false};
static std::atomic<bool> gOptSummonDummy{false};
static bool gActiveRunCinematic = false;
static bool gActiveRunDummy = false;

static void SetCinematicModeOption(bool v) { gOptCinematicMode.store(v, std::memory_order_release); }
static bool GetCinematicModeOption() { return gOptCinematicMode.load(std::memory_order_acquire); }
static void SetSummonDummyOption(bool v) { gOptSummonDummy.store(v, std::memory_order_release); }
static bool GetSummonDummyOption() { return gOptSummonDummy.load(std::memory_order_acquire); }

static void ScheduleShowcaseTest(int skillId)
{
    if (skillId < 1 || skillId > 6) return;
    if (skillId == 6 && !GetSummonDummyOption())
        return;
    gShowcaseRequestedSkill.store(skillId, std::memory_order_release);
}
static float GetShowcaseUiCountdown() { return gShowcaseUiCountdown.load(std::memory_order_acquire); }
static int GetShowcaseUiSkill() { return gShowcaseUiSkill.load(std::memory_order_acquire); }
static int GetCinematicBannerSkill() { return gCinematicBannerSkill.load(std::memory_order_acquire); }
static bool IsCinematicActive() { return gCinematicUiHideToggle.load(std::memory_order_acquire); }

static std::atomic<bool> gExternalMoaiCinematic{false};
static Il2CppObject *gLastActiveMaxUnit = nullptr;
static bool IsUnityTexAlive(Il2CppObject *obj);
static void SetExternalCinematicFreeze(bool v) { gExternalMoaiCinematic.store(v, std::memory_order_release); }
static Il2CppObject *GetActiveCompanionUnit()
{
    if (gLastActiveMaxUnit && IsUnityTexAlive(gLastActiveMaxUnit))
        return gLastActiveMaxUnit;
    return nullptr;
}

// Player-Fusion Bridge State (driven by MaxFusionDevice.h)
static bool gFusionModeActive = false;
static bool gFusionLockedFaceR = true;
static constexpr int kFusionSkillCount = 6; // 0=Slash, 1=Roar, 2=Flurry, 3=Cleave, 4=Devour, 5=Leap
static float gFusionSkillCd[kFusionSkillCount] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
static constexpr float kFusionSkillMaxCd[kFusionSkillCount] = {0.65f, 8.0f, 10.0f, 60.0f, 12.0f, 3.5f};
static void (*gExternalFusionTickCb)(Il2CppObject *gm, Il2CppObject *pu, Il2CppObject *mando, float dt) = nullptr;
static bool (*gIsFusionEquippedCb)(Il2CppObject *pu) = nullptr;
static void (*gOnFusionDevourSyncCb)(Il2CppObject *pu, float addedMaxHp, float healAmt) = nullptr;

static SpriteTexCache gTex;
static RigRefs gRig;
static PersistData gSave;
static bool gSaveLoaded = false;

// Animation & ability runtime state
static constexpr int kLoanKillReq = 20; // Loan Dao Tram needs 20 kills
static constexpr int kDaiKillReq  = 40; // Dai Dao Tram needs 40 kills
static float gAnimTime = 0.0f;
static float gPrevUnitX = 0.0f;
static bool gHasPrevUnitX = false;
static float gSmoothedMove = 0.0f;
static constexpr float kNormalSlashDur = 0.48f;
static float gNormalSlashTimer = 0.0f;
static bool gNormalSlashHitDone = false;
static std::atomic<bool> gTestNormalSlashReq{false};
static int gPrevUnitState = 0;

// Active Companion Combat, Follow & Player-Bodyguard AI state
static float gEnemyScanTimer = 0.0f;
static std::vector<Il2CppObject *> gCachedNearbyEnemies;
static std::vector<std::shared_ptr<Il2CppObject>> gCachedNearbyPins;
static float gLastPlayerHp = -1.0f;
static float gDefendPlayerTimer = 0.0f;
static float gNormalSlashCooldown = 0.0f;
static float gAiRebootTimer = 0.0f;
static bool gAiMoving = false;
static bool gAiHasFaceOverride = false;
static bool gAiWantFaceRight = true;
static float gWalkCyclePhase = 0.0f;
static float gFaceFlipCooldown = 0.0f;
static bool gCommittedFaceRight = true;
static bool gHasCommittedFace = false;
static PinnedUnit gStickyTarget;
static bool gAiFollowActive = false;
static bool gMaxWasDead = false;
static float gMaxDeathAnimT = 0.0f;
static float gMaxDownedElapsed = 0.0f;

// Berserk Retaliation state (triggered whenever M.A.X loses HP from enemy attacks)
static float gBerserkTimer = 0.0f;
static float gLastMaxCombatHp = -1.0f;
static int   gBerserkHitStreak = 0;
static int   gBerserkSwingCount = 0;
static float gBerserkLeapCd = 0.0f;
static float gBerserkFlurryCd = 0.0f;
static float gBerserkSlamCd = 0.0f;
static bool  gBerserkTintApplied = false;
static PinnedUnit gBerserkAttacker;

// Companion Bike-Chase Hyper-Sprint state (driven from TronBike when mounted & not fused)
struct BikeChaseState
{
    bool  active    = false;
    float bikeX     = 0.0f;
    float bikeY     = 0.0f;
    float velX      = 0.0f;
    int   facing    = 1;
    float speedFrac = 0.0f;
    bool  isTurbo   = false;
};
static BikeChaseState gBikeChase;
static bool  gMaxBikePhaseOn = false;
static float gMaxOrigGrav    = 1.0f;
static std::vector<std::pair<Il2CppObject *, std::shared_ptr<Il2CppObject>>> gMaxPhaseCols;

// Devour ("Hap Thu Tham Lam") state machine
static bool gDevourActive = false;
static float gDevourTimer = 0.0f;
static float gDevourChewDur = 1.6f; // 1.6s in normal combat, 5.0s in M.A.X Showcase ("nhai trong 5 giay roi nuot")!
static float gDevourCooldown = 0.0f;
static Il2CppObject *gDevourTarget = nullptr;
static std::shared_ptr<Il2CppObject> gDevourTargetPin;
static Vec3 gDevourStartPos = {0, 0, 0};
static Vec3 gDevourOrigScale = {1, 1, 1};
static float gDevourVictimMaxHp = 0.0f;
static int gDevourVictimClass = 0;
static bool gDevourExecuted = false;
static std::vector<PinnedUnit> gDevourQueue;
static float gDevourQueueGapTimer = 0.0f;
static float gDevourQueueChewDur = 5.0f;

// Loan Dao Tram (20 kills: 3 diagonal left-claw rakes + 3 claw waves, 8% MaxHP True DMG each)
static bool gLoanActive = false;
static float gLoanTimer = 0.0f;
static int gLoanSlashIdx = 0; // 0, 1, 2
static float gSlashWaveTimer = 0.0f;

// 3-slot Claw Wave projectile state for Loan Dao Tram (left-claw diagonal waves)
struct ClawWaveProj
{
    bool active = false;
    Vec3 startPos = {0, 0, 0};
    float dir = 1.0f;
    float timer = 0.0f;
    float dur = 0.78f;
    bool upHook = false;
    float baseScale = 1.45f;
};
static ClawWaveProj gClawProjs[3];

// Pre-warmed Single-Canvas FX_Bleed Pool (Core Wound + Arterial Thorn/Ichor + 3 Droplets)
struct BleedFxEntry
{
    bool active = false;
    Il2CppObject *target = nullptr;
    std::shared_ptr<Il2CppObject> targetPin;
    Il2CppObject *rootGo = nullptr;
    Il2CppObject *rootTr = nullptr;
    Il2CppObject *coreRaw = nullptr;
    Il2CppObject *coreTr = nullptr;
    Il2CppObject *burstRaw = nullptr;
    Il2CppObject *burstTr = nullptr;
    Il2CppObject *dropTr[3] = {nullptr, nullptr, nullptr};
    Il2CppObject *dropRaw[3] = {nullptr, nullptr, nullptr};
    std::vector<std::shared_ptr<Il2CppObject>> pins;
    Vec3 lastPos = {0, 0, 0};
    float yOffset = 0.22f;
    float timer = 0.0f;
    float burstAge = 0.0f;
    float duration = 3.20f;
    bool isBug = false;
    float burstRot = 0.0f;
};
static constexpr int kBleedPoolSize = 6;
static BleedFxEntry gBleedPool[kBleedPoolSize];

// Dai Dao Tram (100 kills: giant overhead vertical slam + ground crack + launch + poison/bleed, 100% MAX MaxHP)
static bool gDaiActive = false;
static float gDaiTimer = 0.0f;
static bool gDaiImpacted = false;
static float gCrackFadeTimer = 0.0f;

// Abyssal Roar ("Tieng Gam" — replaces Mando's Charge/Ram: triggers every 10% MaxHP lost!)
static bool gRoarActive = false;
static float gRoarTimer = 0.0f;
static bool gRoarHitDone = false;
static float gLastMandoHp = -1.0f;
static float gRoarHpLostAccum = 0.0f;
static float gRoarCooldown = 0.0f;

// PlayerBonus: Cong Huong (+50% Rage Generate for 5s + instant Special Attack refill)
static bool gResonanceActive = false;
static float gResonanceTimer = 0.0f;
static uintptr_t gResonancePlayerPtr = 0;
static float gResonanceAppliedDelta = 0.0f;

// Independent Slot #10 companion instance (separate from GameManager.Real_Mando in Slot #9!)
static constexpr const char *kProjectMaxUniqueId = "PROJECT_MAX";
static Il2CppObject *gPMaxUnit = nullptr;
static uintptr_t gPMaxUnitPtr = 0;
static uintptr_t gPMaxGmPtr = 0;
static std::shared_ptr<Il2CppObject> gPMaxUnitPin;
static uintptr_t gSlot10CDPtr = 0;
static std::shared_ptr<Il2CppObject> gSlot10CDPin;
static uintptr_t gAutoSummonCheckedGm = 0;

// Kill hook tracking
static std::atomic<int> gPendingKills{0};
static std::atomic<int> gPendingFusionEvoPts{0};
static uintptr_t gDeadRing[64] = {0};
static int gDeadRingIdx = 0;
static int gLastPlayerKillCount = -1;
static uintptr_t gLastKillTrackPlayer = 0;
static auto gLastFrameTp = std::chrono::steady_clock::time_point{};
static auto gLastStatRefresh = std::chrono::steady_clock::time_point{};

// Forward declarations of helpers from NetworkManagerMain.cpp (included right inside NetworkManagerMain.cpp)
// Uses: FindClassSmart, FindMethodNG, FindFieldDeep, ReadObjField, WriteObjField, ReadValField, WriteValField,
//       WriteStringField, InvokeMethod, ReadUnityObjectName, GetGameManager, GetPlayerUnit, ListGetCount, ListGetItem,
//       ConfigPath (or save path), gPeaceActiveFlag.

static std::string GetSavePath()
{
    std::string dir = "/data/user/0/com.LunariteStudio.WastelandStory/files/network_manager";
    if (auto p = Il2cpp::getPackageName(); !p.empty())
        dir = "/data/user/0/" + p + "/files/network_manager";
    return dir + "/project_max_save.json";
}

// ============================================================
// Every-10-Levels Permanent Mutation Buff Evolution System
// ============================================================
static std::mutex gMutMtx;
static std::vector<MutationBuffEntry> gMutCatalog;
static bool gMutCatalogBuilt = false;
static bool gMutPickerOpen = false;
static int gMutPendingCount = 0;
static std::string gMutPendingSelectId;
static std::atomic<int> gDebugAddLevelsReq{0};
static uintptr_t gMutAppliedUnitPtr = 0;

static void InitMutationCatalog()
{
    std::lock_guard<std::mutex> lk(gMutMtx);
    if (gMutCatalogBuilt) return;
    gMutCatalogBuilt = true;
    gMutCatalog = {
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEA\xB0\x80\xEC\x8B\x9C\x5D", // [변이_가시]
            "Mutation: Thorns", "Đột Biến: Gai Nhọn",
            "Periodically grows razor spikes that reflect heavy damage back to attackers and negate incoming damage while active.",
            "Định kỳ mọc gai sắc nhọn phản sát thương cực mạnh lại kẻ tấn công và vô hiệu hóa sát thương nhận vào trong lúc kích hoạt."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEA\xB0\x91\xEC\x98\xB7, \xEC\x9E\xA5\xEA\xB0\x91\x5D", // [변이_갑옷, 장갑]
            "Mutation: Heavy Armor", "Đột Biến: Trọng Giáp",
            "Heavily armored exoskeleton. Periodically generates a protective shield and restores armor.",
            "Cường hóa phòng ngự tối đa. Định kỳ tự tạo lớp khiên bảo hộ và phục hồi giáp liên tục."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEA\xB1\xB0\xEC\x9A\xB8\x5D", // [변이_거울]
            "Mutation: Mirror", "Đột Biến: Phản Chiếu (Gương)",
            "Projects mirror illusions and grants periodic invulnerability until the mirrored target is destroyed.",
            "Tạo ảo ảnh phản chiếu và kích hoạt trạng thái bất tử cho tới khi phân thân bị tiêu diệt."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEB\xB6\x88\xEC\xA7\x80\xEC\x98\xA5\x5D", // [변이_불지옥]
            "Mutation: Inferno", "Đột Biến: Địa Ngục Lửa",
            "Periodically calls down demonic flaming meteors engulfing enemies in massive explosive elemental damage.",
            "Định kỳ triệu hồi thiên thạch hỏa ngục giáng xuống thiêu đốt kẻ địch với sát thương nổ nguyên tố cực lớn."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEB\xB9\x99\xEA\xB2\xB0\x5D", // [변이_빙결]
            "Mutation: Frozen", "Đột Biến: Băng Giá",
            "Generates a powerful blizzard storm dealing heavy elemental damage proportional to HP and freezing targets for 5 seconds.",
            "Tạo bão tuyết đóng băng gây sát thương nguyên tố theo Máu và làm đóng băng kẻ địch 5 giây (không thể kháng)."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\x82\xB0\xEC\x84\xB1 \xED\x94\xBC\x5D", // [변이_산성 피]
            "Mutation: Acid Blood", "Đột Biến: Máu Axit",
            "When taking damage, spills corrosive acidic blood pools that melt enemy armor and defenses over time.",
            "Khi chịu sát thương sẽ phun máu axit ăn mòn mặt đất, liên tục phá hủy giáp và phòng thủ của kẻ địch xung quanh."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\x86\x8C\xEC\x9A\xA9\xEB\x8F\x8C\xEC\x9D\xB4\x5D", // [변이_소용돌이]
            "Mutation: Vortex", "Đột Biến: Xoáy Năng Lượng",
            "Summons tracking gravity vortexes dealing devastating core damage; vortexes grow larger and faster at low HP.",
            "Triệu hồi các cơn lốc xoáy truy đuổi kẻ địch gây sát thương tâm xoáy cực mạnh; máu càng thấp lốc càng to và nhanh."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\x98\x81\xED\x98\xBC \xEA\xB0\x95\xED\x83\x88\xEC\x9E\x90\x5D", // [변이_영혼 강탈자]
            "Mutation: Soul Stealer", "Đột Biến: Đoạt Hồn",
            "Periodically drains nearby enemies' souls to empower attacks proportionally; slaying targets rapidly boosts stacks and heals.",
            "Hấp thụ linh hồn kẻ địch lân cận để cộng dồn sát thương theo số hồn; hạ gục mục tiêu hồi phục mạnh và tăng cộng dồn."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\x9E\xAC\xEC\x83\x9D\x5D", // [변이_재생]
            "Mutation: Regeneration", "Đột Biến: Tái Tạo Siêu Tốc",
            "When struck above threshold, purges debuffs, gains massive regeneration from total & missing HP, and permanently raises Max HP.",
            "Khi trúng đòn lớn sẽ giải mọi bất lợi, hồi máu điên cuồng theo tổng Máu & Máu đã mất và tăng vĩnh viễn Máu tối đa."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\xA0\x90\xEB\xA9\xB8\x5D", // [변이_점멸]
            "Mutation: Blink", "Đột Biến: Tốc Biến",
            "Dimensionally unstable: periodically blinks across space to evade threats and regenerate lost HP.",
            "Bất ổn không gian: định kỳ dịch chuyển tức thời né đòn nguy hiểm và phục hồi lượng máu đã mất."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\xA4\x91\xEB\xA0\xA5\x5D", // [변이_중력]
            "Mutation: Gravity", "Đột Biến: Trọng Lực",
            "Periodically pulls all nearby enemies inward with unresistable gravity and stuns them for 0.5s; slows time when low.",
            "Định kỳ cường hóa trường trọng lực hút mọi kẻ địch lại gần và làm choáng 0.5s không thể kháng; làm chậm thời gian khi thấp máu."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xEC\xB9\xA8\xEB\xAC\xB5\x5D", // [변이_침묵]
            "Mutation: Silence", "Đột Biến: Câm Lặng",
            "Silences nearby foes, locking their special abilities and draining weapon/rage resources.",
            "Gây câm lặng kẻ địch xung quanh, phong ấn kỹ năng đặc biệt và triệt tiêu tài nguyên chiến đấu của mục tiêu."
        },
        {
            "\x5B\xEB\xB3\x80\xEC\x9D\xB4_\xED\x83\x88\xEC\xA7\x84\x5D", // [변이_탈진]
            "Mutation: Exhaustion", "Đột Biến: Kiệt Sức",
            "Gradually exhausts nearby enemy units, continuously reducing all their combat stats more severely over time.",
            "Làm suy kiệt kẻ địch xung quanh theo thời gian, liên tục trừ nặng toàn bộ chỉ số chiến đấu của chúng."
        },
    };
}

static bool HasMutationBuffIdLocked(const std::string &id)
{
    for (const auto &s : gSave.mutationBuffIds)
        if (s == id) return true;
    return false;
}

static void SyncMutationSnapshotLocked()
{
    for (auto &e : gMutCatalog)
        e.owned = HasMutationBuffIdLocked(e.id);
    int cap = static_cast<int>(gMutCatalog.size());
    int unlocked = std::min(cap, gSave.evoLevel / 10);
    int owned = 0;
    for (const auto &e : gMutCatalog)
        if (e.owned) ++owned;
    gMutPendingCount = std::max(0, unlocked - owned);
}

static void SavePersist()
{
    std::ofstream ofs(GetSavePath(), std::ios::trunc);
    if (!ofs.is_open())
        return;
    ofs << "{\n"
        << "  \"evoPoints\": " << gSave.evoPoints << ",\n"
        << "  \"evoLevel\": " << gSave.evoLevel << ",\n"
        << "  \"devouredMaxHp\": " << gSave.devouredMaxHp << ",\n"
        << "  \"kill50\": " << gSave.kill50 << ",\n"
        << "  \"kill100\": " << gSave.kill100 << ",\n"
        << "  \"totalKills\": " << gSave.totalKills << ",\n"
        << "  \"mutationBuffIds\": [";
    for (size_t i = 0; i < gSave.mutationBuffIds.size(); ++i)
    {
        if (i > 0) ofs << ", ";
        ofs << "\"";
        for (char c : gSave.mutationBuffIds[i])
        {
            if (c == '"' || c == '\\') ofs << '\\';
            ofs << c;
        }
        ofs << "\"";
    }
    ofs << "]\n"
        << "}\n";
}

static void LoadPersist()
{
    if (gSaveLoaded)
        return;
    gSaveLoaded = true;
    InitMutationCatalog();
    std::ifstream ifs(GetSavePath());
    if (ifs.is_open())
    {
        std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        try
        {
            auto j = nlohmann::json::parse(txt, nullptr, false);
            if (!j.is_discarded() && j.is_object())
            {
                gSave.evoPoints = j.value("evoPoints", 0);
                gSave.evoLevel = j.value("evoLevel", 0);
                gSave.devouredMaxHp = j.value("devouredMaxHp", 0.0f);
                gSave.kill50 = j.value("kill50", 0);
                gSave.kill100 = j.value("kill100", 0);
                gSave.totalKills = j.value("totalKills", 0);
                gSave.mutationBuffIds.clear();
                if (j.contains("mutationBuffIds") && j["mutationBuffIds"].is_array())
                {
                    for (const auto &it : j["mutationBuffIds"])
                        if (it.is_string())
                            gSave.mutationBuffIds.push_back(it.get<std::string>());
                }
            }
        }
        catch (...) {}
    }
    if (gSave.evoPoints < 0) gSave.evoPoints = 0;
    if (gSave.evoLevel < 0) gSave.evoLevel = 0;
    if (gSave.devouredMaxHp < 0.0f) gSave.devouredMaxHp = 0.0f;
    if (gSave.kill50 < 0) gSave.kill50 = 0;
    if (gSave.kill100 < 0) gSave.kill100 = 0;
    if (gSave.kill50 > kLoanKillReq) gSave.kill50 = kLoanKillReq;
    if (gSave.kill100 > kDaiKillReq) gSave.kill100 = kDaiKillReq;
    std::lock_guard<std::mutex> lk(gMutMtx);
    SyncMutationSnapshotLocked();
}

// Thread-safe UI bridge for ImGui DrawThread (M.A.X tab + 2-column Mutation Buff Picker)
static std::vector<MutationBuffEntry> GetMutationCatalogSnapshot(int &outPending, int &outEvoLv, bool &outPickerOpen)
{
    InitMutationCatalog();
    std::lock_guard<std::mutex> lk(gMutMtx);
    SyncMutationSnapshotLocked();
    outPending = gMutPendingCount;
    outEvoLv = gSave.evoLevel;
    outPickerOpen = gMutPickerOpen;
    return gMutCatalog;
}

static int GetPendingMutationCount()
{
    InitMutationCatalog();
    std::lock_guard<std::mutex> lk(gMutMtx);
    SyncMutationSnapshotLocked();
    return gMutPendingCount;
}

static bool IsMutationPickerOpen()
{
    std::lock_guard<std::mutex> lk(gMutMtx);
    return gMutPickerOpen;
}

static void SetMutationPickerOpen(bool open)
{
    std::lock_guard<std::mutex> lk(gMutMtx);
    gMutPickerOpen = open;
}

static void RequestSelectMutationBuff(const std::string &id)
{
    std::lock_guard<std::mutex> lk(gMutMtx);
    gMutPendingSelectId = id;
}

static void RequestDebugGrantLevels(int delta)
{
    gDebugAddLevelsReq.fetch_add(delta, std::memory_order_acq_rel);
}

static void RequestTestNormalSlash()
{
    gTestNormalSlashReq.store(true, std::memory_order_release);
}

static float GetEvoMult()
{
    return 1.0f + 0.01f * static_cast<float>(gSave.evoLevel);
}

static float GetTargetMaxHp()
{
    return (10000.0f + gSave.devouredMaxHp) * GetEvoMult();
}

static float GetTargetBaseTrueDmg()
{
    return 2000.0f * GetEvoMult();
}

static float GetEffectiveMaxTrueDmg(Il2CppObject *actor, int damageSort = 6)
{
    float base = GetTargetBaseTrueDmg();
    if (actor && IsUnityTexAlive(actor))
    {
        float dmgRatio = 1.0f;
        if (ReadValField<float>(actor, "Current_DMG_Ratio", dmgRatio) && dmgRatio > 1.0f)
            base *= dmgRatio;
        if (damageSort == 0)
        {
            float meleeMul = 1.0f;
            if (ReadValField<float>(actor, "Current_Melee_Damage_Multiplier", meleeMul) && meleeMul > 1.0f)
                base *= meleeMul;
        }
        else if (damageSort == 6)
        {
            float abilMul = 1.0f;
            if (ReadValField<float>(actor, "Current_Ability_Damage_Multiplier", abilMul) && abilMul > 1.0f)
                base *= abilMul;
        }
    }
    return std::max(GetTargetBaseTrueDmg(), base);
}

static bool IsGameLanguageVietnamese()
{
    auto *tr = FindSingleton("Translator");
    if (!tr) return false;
    int lang = 1; // English default
    if (ReadValField<int>(tr, "Current_Language", lang) && lang == 18 /*Vietnamese*/)
        return true;
    return false;
}

static std::string BuildDisplayNameRich()
{
    return "Project M.A.X <color=lime>+" + std::to_string(gSave.evoLevel) + "</color>";
}

static std::string BuildCompanionDescRich()
{
    char buf[3400];
    float maxHp = GetTargetMaxHp();
    float lostPct = (maxHp > 0.0f) ? std::clamp((gRoarHpLostAccum / maxHp) * 100.0f, 0.0f, 10.0f) : 0.0f;
    bool vi = IsGameLanguageVietnamese();

    std::string mutSummary;
    {
        std::lock_guard<std::mutex> lk(gMutMtx);
        for (const auto &e : gMutCatalog)
        {
            if (e.owned)
            {
                if (!mutSummary.empty()) mutSummary += ", ";
                mutSummary += vi ? e.titleVi : e.titleEn;
            }
        }
        if (mutSummary.empty())
            mutSummary = vi ? "Chưa có (mở chọn ở cấp +10)" : "None (unlocks every +10 Lv)";
    }

    if (vi)
    {
        std::snprintf(
            buf, sizeof(buf),
            "(<color=lime>Đột biến (%zu): %s</color>)\r\n"
            "Vũ khí sinh học cộng sinh tối thượng. Được tạo ra bởi maxleverup2\r\n\r\n"
            "<color=magenta>◆ Companion Ability </color>\r\n\r\n"
            "<color=lime>* Hấp Thụ Tham Lam</color>\r\n"
            ": Khi kẻ địch gần nhất còn dưới 20%% máu và miệng đang trống, M.A.X dùng 4 xúc tua sau lưng gắp kẻ địch vào miệng rồi cắn nát, cuộn lưỡi và nuốt chửng (Hồi chiêu: 5 giây), tăng vĩnh viễn Máu tối đa bằng Máu tối đa của kẻ địch vừa ăn và hồi 1%% tổng lượng Máu. Ăn quái thường +1, Tinh anh +5, Boss +10 điểm tiến hóa. Đủ 100 điểm tăng 1 cấp tiến hóa (+1%% Máu và Sát thương mỗi cấp). Ngoài ra, mỗi 10 cấp được tự chọn 1 Mutation Buff vĩnh viễn!\r\n"
            "<color=cyan>Điểm tiến hóa: %d / 100</color>\r\n\r\n"
            "<color=lime>* Loạn Đao Trảm</color>\r\n"
            ": Mỗi khi tiêu diệt đủ 20 kẻ địch, vung cánh tay vuốt đen khổng lồ chém liên hoàn 3 nhát chéo phóng ra 3 luồng sóng vuốt xuyên thấu mọi mục tiêu, gây hiệu ứng Chảy Máu (trừ Robot) và sát thương chuẩn bằng 8%% tổng máu của kẻ địch.\r\n"
            "<color=cyan>Tiêu diệt: %d / 20</color>\r\n\r\n"
            "<color=lime>* Đại Đao Trảm</color>\r\n"
            ": Mỗi khi tiêu diệt đủ 40 kẻ địch, biến lưỡi đao thành khổng lồ và khụy chân bổ 1 nhát từ trên xuống làm rạn nứt mặt đất, hất tung mọi kẻ địch trúng đòn, gây Trúng Độc và Chảy Máu, sát thương chuẩn bằng 100%% Máu tối đa của M.A.X.\r\n"
            "<color=cyan>Tiêu diệt: %d / 40</color>\r\n\r\n"
            "<color=lime>* Tiếng Gầm</color>\r\n"
            ": Mỗi khi mất 10%% Máu tối đa, M.A.X há to miệng gầm thét vang dội trong 3 giây phát ra các đợt sóng âm làm rung nhẹ mặt đất, khiến kẻ địch rơi vào trạng thái Hoảng Sợ và Bất Động trong 5 giây, đồng thời gây sát thương chuẩn.\r\n"
            "<color=cyan>Máu đã mất: %.1f%% / 10.0%%</color>\r\n\r\n"
            "<color=magenta>◆ Player Bonus </color>\r\n\r\n"
            "<color=lime>* Cộng Hưởng</color>\r\n"
            ": Mỗi khi Loạn Đao Trảm hoặc Đại Đao Trảm được kích hoạt, người chơi hồi Special Attack ngay lập tức và tăng 50%% tốc độ tích Nộ trong 5 giây.",
            gSave.mutationBuffIds.size(), mutSummary.c_str(), gSave.evoPoints, gSave.kill50, gSave.kill100, lostPct);
    }
    else
    {
        std::snprintf(
            buf, sizeof(buf),
            "(<color=lime>Mutations (%zu): %s</color>)\r\n"
            "An apex bio-symbiote weapon. Created by maxleverup2\r\n\r\n"
            "<color=magenta>◆ Companion Ability </color>\r\n\r\n"
            "<color=lime>* Gluttonous Absorption</color>\r\n"
            ": When the nearest enemy falls below 20%% HP and M.A.X's mouth is empty, M.A.X uses its 4 back tentacles to grab the enemy, then crushes, coils with its tongue, and swallows it whole (Cooldown: 5 seconds), permanently increasing Max HP by the devoured enemy's Max HP and healing 1%% of total Max HP. Devouring grants +1 / +5 / +10 Evolution Points (Normal / Elite / Boss). Every 100 points grants +1 Evolution Level (+1%% Max HP and Damage per level), and every 10 levels lets you choose a permanent Boss Mutation Buff!\r\n"
            "<color=cyan>Evolution Points: %d / 100</color>\r\n\r\n"
            "<color=lime>* Chaotic Blade Flurry</color>\r\n"
            ": Every 20 kills, enlarges the integrated arm-blade and unleashes 3 consecutive piercing vertical slash waves, each leaving a giant slash wound across the enemy's body for 3 seconds and dealing 8%% of the enemy's Total HP as True Damage.\r\n"
            "<color=cyan>Kills: %d / 20</color>\r\n\r\n"
            "<color=lime>* Colossal Cleave</color>\r\n"
            ": Every 40 kills, morphs the integrated blade to colossal size and drops onto one knee to slam downward, cracking the ground, launching all hit enemies skyward, inflicting Poison and Bleed, and dealing True Damage equal to 100%% of M.A.X's Max HP.\r\n"
            "<color=cyan>Kills: %d / 40</color>\r\n\r\n"
            "<color=lime>* Abyssal Roar</color>\r\n"
            ": Every time M.A.X loses 10%% Max HP, M.A.X unleashes a thunderous 3-second ground-shaking roar that inflicts Fear and Immobilizes enemies for 5 seconds while dealing True Damage.\r\n"
            "<color=cyan>HP Lost: %.1f%% / 10.0%%</color>\r\n\r\n"
            "<color=magenta>◆ Player Bonus </color>\r\n\r\n"
            "<color=lime>* Resonance</color>\r\n"
            ": Whenever Chaotic Blade Flurry or Colossal Cleave activates, immediately restores the player's Special Attack and increases Rage Generation by +50%% for 5 seconds.",
            gSave.mutationBuffIds.size(), mutSummary.c_str(), gSave.evoPoints, gSave.kill50, gSave.kill100, lostPct);
    }
    return std::string(buf);
}

// ============================================================
// Unity Transform / Component / Texture2D Helpers
// ============================================================
static Il2CppObject *GetTransform(Il2CppObject *compOrGo)
{
    if (!compOrGo) return nullptr;
    return InvokeMethod(compOrGo, "get_transform", nullptr, 0);
}

static Vec3 GetWorldPos(Il2CppObject *tr)
{
    Vec3 p{0, 0, 0};
    if (!tr) return p;
    if (auto *r = InvokeMethod(tr, "get_position", nullptr, 0))
        p = Il2cpp::GetUnboxedValue<Vec3>(r);
    return p;
}

static void SetWorldPos(Il2CppObject *tr, Vec3 p)
{
    if (!tr) return;
    void *a[1] = {&p};
    InvokeMethod(tr, "set_position", a, 1);
}

static void CollectUnitCollidersRecursive(
    Il2CppObject *tr, Il2CppObject *col2dSysType,
    std::unordered_set<uintptr_t> &seen,
    std::vector<std::pair<Il2CppObject *, std::shared_ptr<Il2CppObject>>> &out)
{
    if (!tr || !col2dSysType) return;
    if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0))
    {
        void *a[1] = {col2dSysType};
        if (auto *col = InvokeMethod(go, "GetComponent", a, 1); col && IsUnityTexAlive(col))
        {
            uintptr_t ptr = reinterpret_cast<uintptr_t>(col);
            if (seen.insert(ptr).second)
            {
                bool en = true;
                if (auto *er = InvokeMethod(col, "get_enabled", nullptr, 0))
                    en = Il2cpp::GetUnboxedValue<bool>(er);
                if (en)
                    out.emplace_back(col, Il2cpp::GC::RetainObject(col));
            }
        }
    }
    int cc = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1))
            CollectUnitCollidersRecursive(ch, col2dSysType, seen, out);
    }
}

static void SetMaxBikeChasePhase(Il2CppObject *mando, bool enable)
{
    if (enable)
    {
        if (gMaxBikePhaseOn || !mando || !IsUnityTexAlive(mando))
            return;

        if (auto *rb = ReadObjField(mando, "MyRB"); rb && IsUnityTexAlive(rb))
        {
            if (auto *gr = InvokeMethod(rb, "get_gravityScale", nullptr, 0))
                gMaxOrigGrav = Il2cpp::GetUnboxedValue<float>(gr);
            else
                gMaxOrigGrav = 1.0f;
            float zGrav = 0.0f;
            void *ga[1] = {&zGrav};
            InvokeMethod(rb, "set_gravityScale", ga, 1);
        }

        gMaxPhaseCols.clear();
        static Il2CppObject *sCol2dSysType = nullptr;
        if (!sCol2dSysType)
        {
            if (auto *cls = Il2cpp::FindClass("UnityEngine.Collider2D"))
                sCol2dSysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cls));
        }
        std::unordered_set<uintptr_t> seen;
        if (auto *tr = GetTransform(mando); tr && sCol2dSysType)
            CollectUnitCollidersRecursive(tr, sCol2dSysType, seen, gMaxPhaseCols);
        for (const char *cf : {"CurrentMyCol", "MyColl"})
        {
            if (auto *c = ReadObjField(mando, cf); c && IsUnityTexAlive(c))
            {
                uintptr_t ptr = reinterpret_cast<uintptr_t>(c);
                if (seen.insert(ptr).second)
                {
                    bool en = true;
                    if (auto *er = InvokeMethod(c, "get_enabled", nullptr, 0))
                        en = Il2cpp::GetUnboxedValue<bool>(er);
                    if (en)
                        gMaxPhaseCols.emplace_back(c, Il2cpp::GC::RetainObject(c));
                }
            }
        }
        bool dis = false;
        void *da[1] = {&dis};
        for (auto &entry : gMaxPhaseCols)
        {
            if (entry.first && IsUnityTexAlive(entry.first))
                InvokeMethod(entry.first, "set_enabled", da, 1);
        }
        gMaxBikePhaseOn = true;
    }
    else
    {
        if (!gMaxBikePhaseOn && gMaxPhaseCols.empty())
            return;
        bool en = true;
        void *ea[1] = {&en};
        for (auto &entry : gMaxPhaseCols)
        {
            if (entry.first && IsUnityTexAlive(entry.first))
                InvokeMethod(entry.first, "set_enabled", ea, 1);
        }
        gMaxPhaseCols.clear();
        if (mando && IsUnityTexAlive(mando))
        {
            if (auto *rb = ReadObjField(mando, "MyRB"); rb && IsUnityTexAlive(rb))
            {
                float g = gMaxOrigGrav;
                void *ga[1] = {&g};
                InvokeMethod(rb, "set_gravityScale", ga, 1);
            }
        }
        gMaxBikePhaseOn = false;
    }
}

static Vec3 GetLocalPos(Il2CppObject *tr)
{
    Vec3 p{0, 0, 0};
    if (!tr) return p;
    if (auto *r = InvokeMethod(tr, "get_localPosition", nullptr, 0))
        p = Il2cpp::GetUnboxedValue<Vec3>(r);
    return p;
}

static void SetLocalPos(Il2CppObject *tr, Vec3 p)
{
    if (!tr) return;
    void *a[1] = {&p};
    InvokeMethod(tr, "set_localPosition", a, 1);
}

static Vec3 TransformPoint(Il2CppObject *tr, Vec3 localPt)
{
    Vec3 out = GetWorldPos(tr);
    if (!tr) return out;
    void *a[1] = {&localPt};
    if (auto *r = InvokeMethod(tr, "TransformPoint", a, 1))
        out = Il2cpp::GetUnboxedValue<Vec3>(r);
    return out;
}

static Il2CppObject *FindChildByNameRecursive(Il2CppObject *tr, const char *targetName)
{
    if (!tr || !targetName) return nullptr;
    if (ReadUnityObjectName(tr) == targetName)
        return tr;
    int cc = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1))
        {
            if (auto *found = FindChildByNameRecursive(ch, targetName))
                return found;
        }
    }
    return nullptr;
}

static void SetLocalScale(Il2CppObject *tr, Vec3 s)
{
    if (!tr) return;
    void *a[1] = {&s};
    InvokeMethod(tr, "set_localScale", a, 1);
}

static Vec3 GetLocalScale(Il2CppObject *tr)
{
    Vec3 s{1, 1, 1};
    if (!tr) return s;
    if (auto *r = InvokeMethod(tr, "get_localScale", nullptr, 0))
        s = Il2cpp::GetUnboxedValue<Vec3>(r);
    return s;
}

static Vec3 GetLossyScale(Il2CppObject *tr)
{
    Vec3 s{1, 1, 1};
    if (!tr) return s;
    if (auto *r = InvokeMethod(tr, "get_lossyScale", nullptr, 0))
        s = Il2cpp::GetUnboxedValue<Vec3>(r);
    return s;
}

static void SetLocalEuler(Il2CppObject *tr, Vec3 e)
{
    if (!tr) return;
    void *a[1] = {&e};
    InvokeMethod(tr, "set_localEulerAngles", a, 1);
}

static void SetActiveGO(Il2CppObject *go, bool active)
{
    if (!go) return;
    void *a[1] = {&active};
    InvokeMethod(go, "SetActive", a, 1);
}

static bool CreatePointTexture(const PMaxSpriteAsset &asset, Il2CppObject *&outTex, bool smoothFilter = false)
{
    static Il2CppClass *sTexCls = nullptr;
    static Il2CppClass *sColor32Cls = nullptr;
    if (!sTexCls) sTexCls = Il2cpp::FindClass("UnityEngine.Texture2D");
    if (!sColor32Cls) sColor32Cls = Il2cpp::FindClass("UnityEngine.Color32");
    if (!sTexCls || !sColor32Cls)
    {
        outTex = nullptr;
        return false;
    }

    auto *tex = Il2cpp::NewObject(sTexCls);
    if (!tex) { outTex = nullptr; return false; }

    int w = asset.w;
    int h = asset.h;
    int fmt = 4; // TextureFormat.RGBA32
    bool mip = false;
    void *ctorArgs[4] = {&w, &h, &fmt, &mip};
    auto *ctor = FindMethodNG(sTexCls, ".ctor", 4);
    if (!ctor) { outTex = nullptr; return false; }
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, tex, ctorArgs, &exc);
    if (exc) { outTex = nullptr; return false; }

    auto *arr = Il2cpp::ArrayNewGeneric<Color32>(sColor32Cls, static_cast<il2cpp_array_size_t>(w * h));
    if (!arr) { outTex = nullptr; return false; }
    Color32 *dst = arr->data;
    const int n = w * h;
    for (int i = 0; i < n; ++i)
    {
        auto idx = asset.idx[i];
        const PMaxRGBA &c = kPMaxPalette[idx < kPMaxPaletteCount ? idx : 0];
        dst[i] = {c.r, c.g, c.b, c.a};
    }
    void *setArgs[1] = {arr};
    InvokeMethod(tex, "SetPixels32", setArgs, 1);

    // FilterMode: 0=Point (crisp pixel art), 1=Bilinear (smooth original Mutation glow!)
    int fm = smoothFilter ? 1 : 0;
    void *fmArgs[1] = {&fm};
    InvokeMethod(tex, "set_filterMode", fmArgs, 1);

    bool uMip = false, noRead = false;
    void *apArgs[2] = {&uMip, &noRead};
    InvokeMethod(tex, "Apply", apArgs, 2);

    // Prevent Resources.UnloadUnusedAssets() on scene transitions from destroying unattached Left/BioMega textures!
    int hf = 61; // HideFlags.HideAndDontSave (includes DontUnloadUnusedAsset = 32)
    void *hfArgs[1] = {&hf};
    InvokeMethod(tex, "set_hideFlags", hfArgs, 1);

    gTex.pins.push_back(Il2cpp::GC::RetainObject(tex));
    outTex = tex;
    return true;
}

static bool IsUnityTexAlive(Il2CppObject *obj)
{
    if (!obj) return false;
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sOpImpl = nullptr;
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sOpImpl && sObjCls) sOpImpl = FindMethodNG(sObjCls, "op_Implicit", 1);
    if (!sOpImpl) return true;
    void *a[1] = {obj};
    Il2CppException *exc = nullptr;
    auto *r = Il2cpp::RuntimeInvoke(sOpImpl, nullptr, a, &exc);
    return (!exc && r) ? Il2cpp::GetUnboxedValue<bool>(r) : false;
}

static Il2CppObject *CreatePointTexture(const PMaxSpriteAsset &asset)
{
    Il2CppObject *t = nullptr;
    CreatePointTexture(asset, t, false);
    return t;
}

static Il2CppObject *CreateSmoothTexture(const PMaxSpriteAsset &asset)
{
    Il2CppObject *t = nullptr;
    CreatePointTexture(asset, t, true);
    return t;
}

static bool EnsureTexturesBuilt()
{
    if (gTex.ready &&
        IsUnityTexAlive(gTex.head) &&
        IsUnityTexAlive(gTex.body) &&
        IsUnityTexAlive(gTex.bodyLeft) &&
        IsUnityTexAlive(gTex.pelvisLeft) &&
        IsUnityTexAlive(gTex.bodyGlowLeft) &&
        IsUnityTexAlive(gTex.bioMegaBlade) &&
        IsUnityTexAlive(gTex.clawWaveDown) &&
        IsUnityTexAlive(gTex.bleedWound) &&
        IsUnityTexAlive(gTex.sonicRing))
        return true;
    gTex.ready = false;
    gTex.pins.clear();
    gTex.head = CreatePointTexture(kPMax_Head);
    if (!gTex.head)
        return false;
    gTex.jawLower = CreatePointTexture(kPMax_JawLower);
    gTex.tongue = CreatePointTexture(kPMax_Tongue);
    gTex.body = CreatePointTexture(kPMax_Body);
    gTex.bodyLeft = CreatePointTexture(kPMax_BodyLeft);
    gTex.pelvisRight = CreatePointTexture(kPMax_PelvisRight);
    gTex.pelvisLeft = CreatePointTexture(kPMax_PelvisLeft);
    gTex.leftBigUpper = CreatePointTexture(kPMax_LeftBigUpper);
    gTex.leftBigFist = CreatePointTexture(kPMax_LeftBigFist);
    gTex.rightUpper = CreatePointTexture(kPMax_RightUpper);
    gTex.rightFore = CreatePointTexture(kPMax_RightFore);
    gTex.thighFront = CreatePointTexture(kPMax_ThighFront);
    gTex.shinFront = CreatePointTexture(kPMax_ShinFront);
    gTex.thighBack = CreatePointTexture(kPMax_ThighBack);
    gTex.shinBack = CreatePointTexture(kPMax_ShinBack);
    gTex.bt[0] = CreatePointTexture(kPMax_BackTentacle1);
    gTex.bt[1] = CreatePointTexture(kPMax_BackTentacle2);
    gTex.bt[2] = CreatePointTexture(kPMax_BackTentacle3);
    gTex.bt[3] = CreatePointTexture(kPMax_BackTentacle4);
    gTex.armTendril = CreatePointTexture(kPMax_ArmTendril);
    gTex.riotBlade = CreatePointTexture(kPMax_RiotBlade);       // V22 straight fishtail lance 94x20
    gTex.bioMegaBlade = CreatePointTexture(kPMax_BioMegaBlade); // V21/V24 colossal blood cleaver 236x64
    gTex.slashArc = CreatePointTexture(kPMax_SlashArc);
    gTex.groundCrack = CreatePointTexture(kPMax_GroundCrack);
    gTex.portrait = CreatePointTexture(kPMax_Portrait);
    gTex.roarWave = CreatePointTexture(kPMax_RoarWave);
    gTex.biteBurst = CreatePointTexture(kPMax_BiteBurst);

    // V27 Smooth Bilinear Original Mutation Glow textures (body-only, ZERO tentacles, ZERO blade!)
    gTex.bodyGlowRight = CreateSmoothTexture(kPMax_BodyGlowRight);
    gTex.bodyGlowLeft  = CreateSmoothTexture(kPMax_BodyGlowLeft);
    gTex.headGlow      = CreateSmoothTexture(kPMax_HeadGlow);
    gTex.limbGlowSoft  = CreateSmoothTexture(kPMax_LimbGlowSoft);

    // Claw waves, multi-layer FX_Bleed alpha masks & sonic shockwave rings
    gTex.clawWaveDown  = CreatePointTexture(kPMax_ClawWaveDown);
    gTex.clawWaveUp    = CreatePointTexture(kPMax_ClawWaveUp);
    gTex.bleedWound    = CreateSmoothTexture(kPMax_BleedWound);
    gTex.bleedThorn    = CreateSmoothTexture(kPMax_BleedThorn);
    gTex.bleedSplatter = CreateSmoothTexture(kPMax_BleedSplatter);
    gTex.sonicRing     = CreateSmoothTexture(kPMax_SonicRing);

    gTex.slashWound = gTex.bleedWound;
    gTex.ready = true;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: 37 V27+Claw+Bleed+Sonic sprites built cleanly");
    return true;
}

static std::string GetRoarMp3Path()
{
    std::string dir = "/data/user/0/com.LunariteStudio.WastelandStory/files/network_manager";
    if (auto p = Il2cpp::getPackageName(); !p.empty())
        dir = "/data/user/0/" + p + "/files/network_manager";
    return dir + "/pmax_roar.mp3";
}

static bool EnsureRoarMp3Extracted(std::string &outPath)
{
    outPath = GetRoarMp3Path();
    struct stat st{};
    if (::stat(outPath.c_str(), &st) == 0 && static_cast<uint64_t>(st.st_size) == kPMaxRoarMp3Size)
        return true;

    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs.write(reinterpret_cast<const char *>(kPMaxRoarMp3Data), kPMaxRoarMp3Size);
    ofs.flush();
    return ofs.good();
}

static bool PlayCustomRoarAudio()
{
    std::string path;
    if (!EnsureRoarMp3Extracted(path) || !::g_vm)
        return false;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint r = ::g_vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED)
    {
        if (::g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
            attached = true;
        else
            return false;
    }
    if (!env)
    {
        if (attached) ::g_vm->DetachCurrentThread();
        return false;
    }

    bool ok = false;
    if (jclass cls = env->FindClass("com/LunariteStudio/UnityPlayerActivity"))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, "playRoarAudio", "(Ljava/lang/String;)V"))
        {
            if (jstring js = env->NewStringUTF(path.c_str()))
            {
                env->CallStaticVoidMethod(cls, mid, js);
                env->DeleteLocalRef(js);
                ok = !env->ExceptionCheck();
            }
        }
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        ok = false;
    }
    if (attached)
        ::g_vm->DetachCurrentThread();
    return ok;
}

static Il2CppObject *CreateGameObjectNamed(const char *name)
{
    static Il2CppClass *sGoCls = nullptr;
    if (!sGoCls) sGoCls = Il2cpp::FindClass("UnityEngine.GameObject");
    if (!sGoCls) return nullptr;
    auto *go = Il2cpp::NewObject(sGoCls);
    if (!go) return nullptr;
    auto *s = Il2cpp::NewString(name);
    void *a[1] = {s};
    auto *ctor = FindMethodNG(sGoCls, ".ctor", 1);
    if (!ctor) return nullptr;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(ctor, go, a, &exc);
    return exc ? nullptr : go;
}

static void MakeDontDestroyOnLoad(Il2CppObject *obj)
{
    if (!obj) return;
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sDdol = nullptr;
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sDdol && sObjCls) sDdol = FindMethodNG(sObjCls, "DontDestroyOnLoad", 1);
    if (!sDdol) return;
    void *a[1] = {obj};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(sDdol, nullptr, a, &exc);
}

static bool WriteObjField(Il2CppObject *inst, const char *fieldName, Il2CppObject *val)
{
    if (!inst) return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f) return false;
    Il2cpp::SetFieldValue(inst, f, val);
    return true;
}

static Il2CppObject *AddComponentByName(Il2CppObject *go, const char *fullClassName)
{
    if (!go || !fullClassName) return nullptr;
    static std::unordered_map<std::string, Il2CppObject *> sSysTypeCache;
    static std::vector<std::shared_ptr<Il2CppObject>> sSysTypePins;
    Il2CppObject *sysType = nullptr;
    auto it = sSysTypeCache.find(fullClassName);
    if (it != sSysTypeCache.end())
    {
        sysType = it->second;
    }
    else
    {
        auto *cls = Il2cpp::FindClass(fullClassName);
        if (!cls && std::strncmp(fullClassName, "UnityEngine.UI.", 15) == 0)
            cls = FindClassSmart(fullClassName, "UnityEngine.UI.dll");
        if (!cls) return nullptr;
        sysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cls));
        if (!sysType) return nullptr;
        PinManagedObj(sSysTypePins, sysType);
        sSysTypeCache.emplace(fullClassName, sysType);
    }
    void *a[1] = {sysType};
    return InvokeMethod(go, "AddComponent", a, 1);
}

static Il2CppObject *GetComponentByClass(Il2CppObject *go, Il2CppClass *cls)
{
    if (!go || !cls) return nullptr;
    auto *sysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cls));
    if (!sysType) return nullptr;
    void *a[1] = {sysType};
    return InvokeMethod(go, "GetComponent", a, 1);
}

static Il2CppObject *GetComponentInChildrenByClass(Il2CppObject *go, Il2CppClass *cls)
{
    if (!go || !cls) return nullptr;
    if (auto *direct = GetComponentByClass(go, cls))
        return direct;
    auto *sysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cls));
    if (!sysType) return nullptr;
    void *a[1] = {sysType};
    return InvokeMethod(go, "GetComponentInChildren", a, 1);
}

static Il2CppObject *InstantiateObject(Il2CppObject *original)
{
    if (!original) return nullptr;
    static Il2CppClass *sObjCls = nullptr;
    static MethodInfo *sInst1 = nullptr;
    if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
    if (!sInst1 && sObjCls) sInst1 = FindMethodNG(sObjCls, "Instantiate", 1);
    if (!sInst1) return nullptr;
    void *a[1] = {original};
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(sInst1, nullptr, a, &exc);
    return exc ? nullptr : res;
}

static void SetObjectName(Il2CppObject *obj, const char *name)
{
    if (!obj || !name) return;
    auto *s = Il2cpp::NewString(name);
    void *a[1] = {s};
    InvokeMethod(obj, "set_name", a, 1);
}

static void SetParentKeepLocal(Il2CppObject *tr, Il2CppObject *parentTr)
{
    if (!tr || !parentTr) return;
    bool stay = false;
    void *a[2] = {parentTr, &stay};
    InvokeMethod(tr, "SetParent", a, 2);
}

static void SetCanvasSortOrder(Il2CppObject *canvas, int order)
{
    if (!canvas) return;
    void *a[1] = {&order};
    InvokeMethod(canvas, "set_sortingOrder", a, 1);
}

static Il2CppObject *NewEmptyListLike(Il2CppObject *sampleList)
{
    if (!sampleList) return nullptr;
    auto *cls = Il2cpp::GetObjectClass(sampleList);
    if (!cls) return nullptr;
    auto *fresh = Il2cpp::NewObject(cls);
    if (!fresh) return nullptr;
    if (auto *ctor = FindMethodNG(cls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(ctor, fresh, nullptr, &exc);
        if (exc) return nullptr;
    }
    return fresh;
}

static bool ListContainsPtr(Il2CppObject *list, Il2CppObject *item)
{
    if (!list || !item) return false;
    int n = ListGetCount(list);
    for (int i = 0; i < n; ++i)
        if (ListGetItem(list, i) == item)
            return true;
    return false;
}

static void ListAddObj(Il2CppObject *list, Il2CppObject *item)
{
    if (!list || !item || ListContainsPtr(list, item)) return;
    void *a[1] = {item};
    InvokeMethod(list, "Add", a, 1);
}

// Spawn a crisp World-Space Canvas + RawImage pixel-art part attached to parentTr
static Il2CppObject *SpawnWorldPart(
    const char *name,
    Il2CppObject *parentTr,
    Il2CppObject *tex,
    int pxW, int pxH,
    float pivX, float pivY,
    Vec3 localPos,
    Vec3 localScale,
    float localRotZ,
    int sortingLayerID,
    int sortingOrder,
    Il2CppObject **outGo = nullptr,
    Il2CppObject **outRaw = nullptr,
    Il2CppObject **outCanvas = nullptr)
{
    if (!parentTr || !tex)
        return nullptr;
    auto *go = CreateGameObjectNamed(name);
    if (!go) return nullptr;
    auto *canvas = AddComponentByName(go, "UnityEngine.Canvas");
    auto *raw = AddComponentByName(go, "UnityEngine.UI.RawImage");
    if (!canvas || !raw)
        return nullptr;

    auto *rt = GetTransform(go); // RectTransform (added automatically by Canvas/RawImage)
    if (!rt) return nullptr;

    // Parent to bone transform (worldPositionStays = false)
    SetParentKeepLocal(rt, parentTr);

    // Configure WorldSpace Canvas sorting to match SpriteRenderer layer & order!
    int rm = 2; // RenderMode.WorldSpace
    void *rmArgs[1] = {&rm};
    InvokeMethod(canvas, "set_renderMode", rmArgs, 1);
    bool ov = true;
    void *ovArgs[1] = {&ov};
    InvokeMethod(canvas, "set_overrideSorting", ovArgs, 1);
    void *slArgs[1] = {&sortingLayerID};
    InvokeMethod(canvas, "set_sortingLayerID", slArgs, 1);
    SetCanvasSortOrder(canvas, sortingOrder);

    // RectTransform size = exact pixel size / 100 PPU, custom pivot!
    Vec2 sz{static_cast<float>(pxW) * 0.01f, static_cast<float>(pxH) * 0.01f};
    void *szArgs[1] = {&sz};
    InvokeMethod(rt, "set_sizeDelta", szArgs, 1);
    Vec2 pv{pivX, pivY};
    void *pvArgs[1] = {&pv};
    InvokeMethod(rt, "set_pivot", pvArgs, 1);

    SetLocalPos(rt, localPos);
    SetLocalScale(rt, localScale);
    SetLocalEuler(rt, {0.0f, 0.0f, localRotZ});

    // Bind texture & disable UI raycast
    void *txArgs[1] = {tex};
    InvokeMethod(raw, "set_texture", txArgs, 1);
    bool rc = false;
    void *rcArgs[1] = {&rc};
    InvokeMethod(raw, "set_raycastTarget", rcArgs, 1);

    if (outGo) *outGo = go;
    if (outRaw) *outRaw = raw;
    if (outCanvas) *outCanvas = canvas;
    return rt;
}

// Lightweight child RawImage inheriting its parent WorldSpace Canvas (zero extra Canvas allocation)
static Il2CppObject *SpawnChildRawImage(
    const char *name,
    Il2CppObject *parentTr,
    Il2CppObject *tex,
    int pxW, int pxH,
    float pivX, float pivY,
    Vec3 localPos,
    Vec3 localScale,
    float localRotZ,
    Il2CppObject **outGo = nullptr,
    Il2CppObject **outRaw = nullptr)
{
    if (!parentTr || !tex) return nullptr;
    auto *go = CreateGameObjectNamed(name);
    if (!go) return nullptr;
    auto *raw = AddComponentByName(go, "UnityEngine.UI.RawImage");
    if (!raw) return nullptr;
    auto *rt = GetTransform(go);
    if (!rt) return nullptr;

    SetParentKeepLocal(rt, parentTr);
    Vec2 sz{static_cast<float>(pxW) * 0.01f, static_cast<float>(pxH) * 0.01f};
    void *szArgs[1] = {&sz};
    InvokeMethod(rt, "set_sizeDelta", szArgs, 1);
    Vec2 pv{pivX, pivY};
    void *pvArgs[1] = {&pv};
    InvokeMethod(rt, "set_pivot", pvArgs, 1);

    SetLocalPos(rt, localPos);
    SetLocalScale(rt, localScale);
    SetLocalEuler(rt, {0.0f, 0.0f, localRotZ});

    void *txArgs[1] = {tex};
    InvokeMethod(raw, "set_texture", txArgs, 1);
    bool rc = false;
    void *rcArgs[1] = {&rc};
    InvokeMethod(raw, "set_raycastTarget", rcArgs, 1);

    if (outGo) *outGo = go;
    if (outRaw) *outRaw = raw;
    return rt;
}

static void HideMandoSyringesRecursive(Il2CppObject *tr)
{
    if (!tr) return;
    int cc = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *a[1] = {&i};
        auto *ch = InvokeMethod(tr, "GetChild", a, 1);
        if (!ch) continue;
        std::string nm = ReadUnityObjectName(ch);
        if (nm.find("\xEC\xA3\xBC\xEC\x82\xAC\xEA\xB8\xB0") != std::string::npos || // "주사기"
            nm.find("Syringe") != std::string::npos ||
            nm.find("\xEC\x98\xB7_") != std::string::npos) // "옷_"
        {
            if (auto *go = InvokeMethod(ch, "get_gameObject", nullptr, 0))
                SetActiveGO(go, false);
        }
        else if (nm.find("PMax_") == std::string::npos)
        {
            HideMandoSyringesRecursive(ch);
        }
    }
}

static Il2CppObject *GetSRParentTr(Il2CppObject *sr)
{
    if (!sr) return nullptr;
    auto *tr = GetTransform(sr);
    if (!tr) return nullptr;
    return InvokeMethod(tr, "get_parent", nullptr, 0);
}

static void DisableSR(Il2CppObject *sr)
{
    if (!sr) return;
    bool en = false;
    void *a[1] = {&en};
    InvokeMethod(sr, "set_enabled", a, 1);
    UColor clear{1.0f, 1.0f, 1.0f, 0.0f};
    void *cArgs[1] = {&clear};
    InvokeMethod(sr, "set_color", cArgs, 1);
    Il2CppObject *nullSp = nullptr;
    void *sArgs[1] = {nullSp};
    InvokeMethod(sr, "set_sprite", sArgs, 1);
}

static void HideAllOriginalSRsRecursive(Il2CppObject *tr)
{
    if (!tr) return;
    static Il2CppObject *sSrSysType = nullptr;
    if (!sSrSysType)
    {
        if (auto *cls = Il2cpp::FindClass("UnityEngine.SpriteRenderer"))
            sSrSysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cls));
    }
    std::string nm = ReadUnityObjectName(tr);
    // Keep ONLY Project M.A.X parts, ground shadow ("그림자"), and HP/name UI canvas!
    if (nm.rfind("PMax_", 0) == 0 ||
        nm == "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90" || // "그림자" (shadow)
        nm.find("Canvas") != std::string::npos ||
        nm.find("HPBar") != std::string::npos)
    {
        return;
    }

    if (sSrSysType)
    {
        if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0))
        {
            void *a[1] = {sSrSysType};
            if (auto *sr = InvokeMethod(go, "GetComponent", a, 1))
                DisableSR(sr);
        }
    }

    int cc = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        cc = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < cc; ++i)
    {
        void *ia[1] = {&i};
        if (auto *ch = InvokeMethod(tr, "GetChild", ia, 1))
            HideAllOriginalSRsRecursive(ch);
    }
}

static void HideAllMandoOriginalVisuals(Il2CppObject *mando)
{
    if (!mando) return;
    if (auto *anim = ReadObjField(mando, "MyAnimator"); anim && IsUnityTexAlive(anim))
    {
        bool en = false;
        void *a[1] = {&en};
        InvokeMethod(anim, "set_enabled", a, 1);
    }
    HideAllOriginalSRsRecursive(GetTransform(mando));
}

// ============================================================
// Dynamic Foreground/Background Arm Swapping by Facing Direction (V9 2-Joint Rig)
//   Facing RIGHT (forward):  Right arm (green Hulk + downward Riot blade) in FRONT, Left Venom arm BEHIND
//   Facing LEFT  (backward): Rig flipped Left, Left Venom arm in FRONT, Right arm + downward blade BEHIND
// ============================================================
static void ApplyArmSideForFacing(bool lookingRight)
{
    int want = lookingRight ? 1 : 0;
    if (!gRig.built || gRig.lastArmFacing == want)
        return;
    gRig.lastArmFacing = want;
    int baseOrd = gRig.baseOrd;

    if (lookingRight)
    {
        // Facing RIGHT (forward): BodyRight + PelvisRight + V27 BodyGlowRight!
        if (gRig.bodyRaw && gTex.body)
        {
            void *txArgs[1] = {gTex.body};
            InvokeMethod(gRig.bodyRaw, "set_texture", txArgs, 1);
        }
        if (gRig.bodyGlowRaw && gTex.bodyGlowRight)
        {
            void *txArgs[1] = {gTex.bodyGlowRight};
            InvokeMethod(gRig.bodyGlowRaw, "set_texture", txArgs, 1);
        }
        if (gRig.pelvisRaw && gTex.pelvisRight)
        {
            void *txArgs[1] = {gTex.pelvisRight};
            InvokeMethod(gRig.pelvisRaw, "set_texture", txArgs, 1);
        }

        // Right green Hulk arm + straight V22 fishtail lance in FOREGROUND!
        if (gRig.rightUpperTr) SetLocalPos(gRig.rightUpperTr, {-0.160f, +0.110f, 0.0f});
        SetCanvasSortOrder(gRig.rightUpperCanvas, baseOrd + 6);
        SetCanvasSortOrder(gRig.rightForeCanvas,  baseOrd + 7);
        SetCanvasSortOrder(gRig.riotBladeCanvas,  baseOrd + 8);

        // Left massive Venom arm hangs trailing behind in BACKGROUND!
        if (gRig.leftUpperTr) SetLocalPos(gRig.leftUpperTr, {+0.190f, +0.090f, 0.0f});
        SetCanvasSortOrder(gRig.leftUpperCanvas,   baseOrd - 6);
        SetCanvasSortOrder(gRig.armTendril1Canvas, baseOrd - 7);
        SetCanvasSortOrder(gRig.armTendril2Canvas, baseOrd - 7);
        SetCanvasSortOrder(gRig.leftFistCanvas,    baseOrd - 5);

        // Legs facing RIGHT: Front leg (Right) in FOREGROUND, Back leg (Left) in BACKGROUND!
        SetCanvasSortOrder(gRig.frontThighCanvas, baseOrd + 1);
        SetCanvasSortOrder(gRig.frontShinCanvas,  baseOrd + 2);
        SetCanvasSortOrder(gRig.backThighCanvas,  baseOrd - 4);
        SetCanvasSortOrder(gRig.backShinCanvas,   baseOrd - 3);
    }
    else
    {
        // Facing LEFT: FlipPart.scale.x = -1 already mirrors Body / Pelvis / BodyGlow horizontally!
        // Keeping gTex.body / gTex.bodyGlowRight / gTex.pelvisRight avoids double-mirroring the torso backward.
        if (gRig.bodyRaw && gTex.body)
        {
            void *txArgs[1] = {gTex.body};
            InvokeMethod(gRig.bodyRaw, "set_texture", txArgs, 1);
        }
        if (gRig.bodyGlowRaw && gTex.bodyGlowRight)
        {
            void *txArgs[1] = {gTex.bodyGlowRight};
            InvokeMethod(gRig.bodyGlowRaw, "set_texture", txArgs, 1);
        }
        if (gRig.pelvisRaw && gTex.pelvisRight)
        {
            void *txArgs[1] = {gTex.pelvisRight};
            InvokeMethod(gRig.pelvisRaw, "set_texture", txArgs, 1);
        }

        // Left Venom arm swaps to FOREGROUND!
        if (gRig.leftUpperTr) SetLocalPos(gRig.leftUpperTr, {-0.150f, +0.110f, 0.0f});
        SetCanvasSortOrder(gRig.leftUpperCanvas,   baseOrd + 6);
        SetCanvasSortOrder(gRig.armTendril1Canvas, baseOrd + 5);
        SetCanvasSortOrder(gRig.armTendril2Canvas, baseOrd + 5);
        SetCanvasSortOrder(gRig.leftFistCanvas,    baseOrd + 7);

        // Right green Hulk arm + straight V22 fishtail lance moves to BACKGROUND!
        if (gRig.rightUpperTr) SetLocalPos(gRig.rightUpperTr, {+0.180f, +0.090f, 0.0f});
        SetCanvasSortOrder(gRig.rightUpperCanvas, baseOrd - 6);
        SetCanvasSortOrder(gRig.rightForeCanvas,  baseOrd - 5);
        SetCanvasSortOrder(gRig.riotBladeCanvas,  baseOrd - 6);

        // Legs facing LEFT: Swap leg depth so near Left leg renders IN FRONT and far Right leg BEHIND!
        SetCanvasSortOrder(gRig.backThighCanvas,  baseOrd + 1);
        SetCanvasSortOrder(gRig.backShinCanvas,   baseOrd + 2);
        SetCanvasSortOrder(gRig.frontThighCanvas, baseOrd - 4);
        SetCanvasSortOrder(gRig.frontShinCanvas,  baseOrd - 3);
    }
}

// ============================================================
// Exact Ground-Plane Calibration (Plants BOTH crouched feet 100% flush on dirt — ZERO floating!)
// Uses Unit's real physics Collider2D.bounds.min.y (and GameManager.GetClosestGroundPoint fallback)
// instead of Mando's centered shadow sprite, so M.A.X stands on the exact same dirt line as the Player!
// ============================================================
static void RecalibrateGroundAlignment(Il2CppObject *pmax)
{
    if (!gRig.built || !gRig.rigRootTr || !gRig.frontShinTr || !gRig.backShinTr || !pmax)
        return;

    Vec3 unitPos = GetWorldPos(GetTransform(pmax));
    float groundY = unitPos.y;
    bool haveColl = false;
    float collMinY = unitPos.y;

    // 1. Primary: actual Collider2D bottom edge (only when sanity-checked against unitPos to reject stale bounds)
    Il2CppObject *col = ReadObjField(pmax, "CurrentMyCol");
    if (!col) col = ReadObjField(pmax, "MyColl");
    if (col)
    {
        if (auto *r = InvokeMethod(col, "get_bounds", nullptr, 0))
        {
            UBounds b = Il2cpp::GetUnboxedValue<UBounds>(r);
            float cmY = b.center.y - b.extents.y;
            if (b.extents.y > 0.05f && std::isfinite(b.center.y) && std::isfinite(b.extents.y) &&
                std::fabs(cmY - unitPos.y) < 1.8f && std::fabs(b.center.x - unitPos.x) < 2.0f)
            {
                collMinY = cmY;
                groundY = collMinY;
                haveColl = true;
            }
        }
    }

    // 2. Cross-check with GameManager.GetClosestGroundPoint(pmax)
    float gpY = groundY;
    bool haveGp = false;
    if (auto *gm = GetGameManager())
    {
        void *gpArgs[1] = {pmax};
        if (auto *r = InvokeMethod(gm, "GetClosestGroundPoint", gpArgs, 1))
        {
            Vec2 gp = Il2cpp::GetUnboxedValue<Vec2>(r);
            if (std::isfinite(gp.y) && std::fabs(gp.y - unitPos.y) < 1.8f)
            {
                gpY = gp.y;
                haveGp = true;
                if (!haveColl)
                    groundY = gpY;
            }
        }
    }

    // Wait for physics/collider to settle on scene transition instead of applying a huge garbage delta
    if (!haveColl && !haveGp)
    {
        SetLocalPos(gRig.rigRootTr, {0.0f, 0.0f, 0.0f});
        gRig.baseRootLocalY = 0.0f;
        gRig.grounded = false;
        return;
    }

    // ShinFront / ShinBack are 38x42 (0.42 local units) with pivot.y = 0.86 -> foot sole is at local y = -0.361!
    Vec3 fSole = TransformPoint(gRig.frontShinTr, {+0.03f, -0.361f, 0.0f});
    Vec3 bSole = TransformPoint(gRig.backShinTr,  {+0.03f, -0.361f, 0.0f});
    float minSoleY = std::min(fSole.y, bSole.y);
    float deltaY = (groundY - 0.03f) - minSoleY; // slight -0.03f sinks claws firmly onto the dirt!

    if (std::isfinite(deltaY) && std::fabs(deltaY) < 2.5f)
    {
        Vec3 curRootW = GetWorldPos(gRig.rigRootTr);
        SetWorldPos(gRig.rigRootTr, {curRootW.x, curRootW.y + deltaY, curRootW.z});
        Vec3 lp = GetLocalPos(gRig.rigRootTr);
        float clampedY = std::clamp(lp.y, -1.25f, +1.25f);
        gRig.baseRootLocalY = clampedY;
        SetLocalPos(gRig.rigRootTr, {0.0f, clampedY, 0.0f});
        // Also snap GroundCrack VFX right to the dirt surface!
        if (gRig.groundCrackTr)
        {
            Vec3 gcW = GetWorldPos(gRig.groundCrackTr);
            SetWorldPos(gRig.groundCrackTr, {gcW.x, groundY + 0.02f, gcW.z});
        }
        gRig.grounded = true;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ProjectMax: Ground calibrated! unitY=%.3f collMinY=%.3f(ok=%d) gpY=%.3f(ok=%d) minSoleY=%.3f deltaY=%.3f -> rootLocalY=%.3f",
                            unitPos.y, collMinY, haveColl ? 1 : 0, gpY, haveGp ? 1 : 0, minSoleY, deltaY, gRig.baseRootLocalY);
    }
    else
    {
        gRig.grounded = false;
    }
}

// ============================================================
// Persistent World VFX Pool (DontDestroyOnLoad so scene loads never destroy ClawWaves)
// ============================================================
static void EnsureClawWavePool(int sortLayer)
{
    static Il2CppObject *sVfxRootGo = nullptr;
    static Il2CppObject *sVfxRootTr = nullptr;
    static std::vector<std::shared_ptr<Il2CppObject>> sVfxRootPins;

    if (!sVfxRootGo || !sVfxRootTr || !IsUnityTexAlive(sVfxRootGo) || !IsUnityTexAlive(sVfxRootTr))
    {
        sVfxRootPins.clear();
        sVfxRootGo = CreateGameObjectNamed("PMax_WorldVfxRoot");
        if (sVfxRootGo)
        {
            MakeDontDestroyOnLoad(sVfxRootGo);
            sVfxRootTr = GetTransform(sVfxRootGo);
            PinManagedObj(sVfxRootPins, sVfxRootGo);
            PinManagedObj(sVfxRootPins, sVfxRootTr);
        }
        else
        {
            sVfxRootTr = nullptr;
        }
        for (int i = 0; i < RigRefs::kClawWaveCount; ++i)
        {
            gClawProjs[i] = ClawWaveProj{};
            gRig.clawWaveGo[i] = nullptr;
            gRig.clawWaveTr[i] = nullptr;
            gRig.clawWaveRaw[i] = nullptr;
        }
    }
    if (!sVfxRootTr || !gTex.clawWaveDown) return;

    int waveOrd = std::max(gRig.baseOrd + 38, 65);
    for (int i = 0; i < RigRefs::kClawWaveCount; ++i)
    {
        if (!gRig.clawWaveGo[i] || !IsUnityTexAlive(gRig.clawWaveGo[i]) ||
            !gRig.clawWaveTr[i] || !IsUnityTexAlive(gRig.clawWaveTr[i]))
        {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "PMax_ClawWave_%d", i);
            gClawProjs[i] = ClawWaveProj{};
            Il2CppObject *waveCanvas = nullptr;
            gRig.clawWaveTr[i] = SpawnWorldPart(nm, sVfxRootTr, gTex.clawWaveDown, kPMax_ClawWaveDown.w, kPMax_ClawWaveDown.h,
                                                0.50f, 0.50f, {0, 0, 0}, {1.65f, 1.65f, 1.0f}, 0.0f,
                                                sortLayer, waveOrd, &gRig.clawWaveGo[i], &gRig.clawWaveRaw[i], &waveCanvas);
            PinManagedObj(sVfxRootPins, gRig.clawWaveGo[i]);
            PinManagedObj(sVfxRootPins, gRig.clawWaveTr[i]);
            PinManagedObj(sVfxRootPins, gRig.clawWaveRaw[i]);
            PinManagedObj(sVfxRootPins, waveCanvas);
            if (gRig.clawWaveGo[i]) SetActiveGO(gRig.clawWaveGo[i], false);
        }
    }
    gRig.slashWaveGo = gRig.clawWaveGo[0];
    gRig.slashWaveTr = gRig.clawWaveTr[0];
}

// Pre-warmed 6-slot Single-Canvas FX_Bleed Pool (zero combat-time Canvas/GO allocation)
static void EnsureBleedPool(int sortLayer)
{
    static Il2CppObject *sBleedRootGo = nullptr;
    static Il2CppObject *sBleedRootTr = nullptr;
    static std::vector<std::shared_ptr<Il2CppObject>> sBleedRootPins;

    if (!sBleedRootGo || !sBleedRootTr || !IsUnityTexAlive(sBleedRootGo) || !IsUnityTexAlive(sBleedRootTr))
    {
        sBleedRootPins.clear();
        sBleedRootGo = CreateGameObjectNamed("PMax_BleedFxRoot");
        if (sBleedRootGo)
        {
            MakeDontDestroyOnLoad(sBleedRootGo);
            sBleedRootTr = GetTransform(sBleedRootGo);
            PinManagedObj(sBleedRootPins, sBleedRootGo);
            PinManagedObj(sBleedRootPins, sBleedRootTr);
        }
        else
        {
            sBleedRootTr = nullptr;
        }
        for (int i = 0; i < kBleedPoolSize; ++i)
            gBleedPool[i] = BleedFxEntry{};
    }
    if (!sBleedRootTr || !gTex.bleedWound || !gTex.bleedSplatter)
        return;

    int ord = std::max(gRig.baseOrd + 35, 60);
    for (int i = 0; i < kBleedPoolSize; ++i)
    {
        BleedFxEntry &e = gBleedPool[i];
        if (!e.rootGo || !IsUnityTexAlive(e.rootGo) || !e.rootTr || !IsUnityTexAlive(e.rootTr))
        {
            char nodeNm[32];
            std::snprintf(nodeNm, sizeof(nodeNm), "PMax_BleedNode_%d", i);
            auto *nodeGo = CreateGameObjectNamed(nodeNm);
            auto *nodeTr = nodeGo ? GetTransform(nodeGo) : nullptr;
            if (!nodeGo || !nodeTr) continue;

            // Single WorldSpace Canvas per bleed node shared across Core, Burst & 3 Droplets
            auto *canvas = AddComponentByName(nodeGo, "UnityEngine.Canvas");
            if (canvas)
            {
                int rm = 2;
                void *rmA[1] = {&rm};
                InvokeMethod(canvas, "set_renderMode", rmA, 1);
                bool ov = true;
                void *ovA[1] = {&ov};
                InvokeMethod(canvas, "set_overrideSorting", ovA, 1);
                void *slA[1] = {&sortLayer};
                InvokeMethod(canvas, "set_sortingLayerID", slA, 1);
                SetCanvasSortOrder(canvas, ord);
            }
            SetParentKeepLocal(nodeTr, sBleedRootTr);

            e = BleedFxEntry{};
            e.rootGo = nodeGo;
            e.rootTr = nodeTr;
            PinManagedObj(e.pins, nodeGo);
            PinManagedObj(e.pins, nodeTr);
            PinManagedObj(e.pins, canvas);
            Il2CppObject *coreGo = nullptr;
            e.coreTr = SpawnChildRawImage("PMax_BleedCore", nodeTr, gTex.bleedWound, kPMax_BleedWound.w, kPMax_BleedWound.h,
                                          0.50f, 0.50f, {0, 0, 0}, {0.74f, 0.74f, 1.0f}, 0.0f, &coreGo, &e.coreRaw);
            PinManagedObj(e.pins, coreGo);
            PinManagedObj(e.pins, e.coreTr);
            PinManagedObj(e.pins, e.coreRaw);
            Il2CppObject *bTex = gTex.bleedThorn ? gTex.bleedThorn : gTex.bleedSplatter;
            int bw = gTex.bleedThorn ? kPMax_BleedThorn.w : kPMax_BleedSplatter.w;
            int bh = gTex.bleedThorn ? kPMax_BleedThorn.h : kPMax_BleedSplatter.h;
            Il2CppObject *burstGo = nullptr;
            e.burstTr = SpawnChildRawImage("PMax_BleedBurst", nodeTr, bTex, bw, bh,
                                           0.50f, 0.50f, {0, 0, 0}, {0.88f, 0.88f, 1.0f}, 0.0f, &burstGo, &e.burstRaw);
            PinManagedObj(e.pins, burstGo);
            PinManagedObj(e.pins, e.burstTr);
            PinManagedObj(e.pins, e.burstRaw);
            for (int d = 0; d < 3; ++d)
            {
                char dnm[28];
                std::snprintf(dnm, sizeof(dnm), "PMax_BleedDrop_%d", d);
                Il2CppObject *dropGo = nullptr;
                e.dropTr[d] = SpawnChildRawImage(dnm, nodeTr, gTex.bleedSplatter, kPMax_BleedSplatter.w, kPMax_BleedSplatter.h,
                                                 0.50f, 0.50f, {0, 0, 0}, {0.30f, 0.30f, 1.0f}, d * 38.0f, &dropGo, &e.dropRaw[d]);
                PinManagedObj(e.pins, dropGo);
                PinManagedObj(e.pins, e.dropTr[d]);
                PinManagedObj(e.pins, e.dropRaw[d]);
            }
            SetActiveGO(e.rootGo, false);
        }
    }
}

// ============================================================
// Persistent Pooled World-Space Floating Text (+EVO / +HP / +MAX HP)
// Uses ONLY non-stripped RectTransform methods and positive localScale.x
// so floating text is never mirrored or destroyed across scene transitions.
// ============================================================
struct WorldFloatTextEntry
{
    Il2CppObject *go = nullptr;
    Il2CppObject *tr = nullptr;
    Il2CppObject *canvas = nullptr;
    Il2CppObject *txt = nullptr;
    Il2CppObject *outline = nullptr;
    std::vector<std::shared_ptr<Il2CppObject>> pins;
    bool active = false;
    float timer = 0.0f;
    float dur = 1.15f;
    float startX = 0.0f;
    float startY = 0.0f;
    float startZ = 0.0f;
    float driftX = 0.0f;
    float riseY = 0.72f;
    float baseScale = 0.0085f;
    UColor color{0.45f, 1.0f, 0.26f, 1.0f};
};
static constexpr int kFloatTextPoolSize = 14;
static WorldFloatTextEntry gFloatTextPool[kFloatTextPoolSize];
static int gFloatTextCursor = 0;

static Il2CppObject *ResolveProjectMaxUiFont()
{
    static Il2CppObject *sFont = nullptr;
    static std::shared_ptr<Il2CppObject> sFontPin;
    if (sFont && IsUnityTexAlive(sFont))
        return sFont;

    auto tryFontFromText = [&](Il2CppObject *comp) -> Il2CppObject * {
        if (!comp || !IsUnityTexAlive(comp)) return nullptr;
        if (auto *f = InvokeMethod(comp, "get_font", nullptr, 0); f && IsUnityTexAlive(f))
        {
            sFont = f;
            sFontPin = Il2cpp::GC::RetainObject(f);
            return sFont;
        }
        return nullptr;
    };

    if (auto *ui = FindSingleton("UIManager"); ui && IsUnityTexAlive(ui))
    {
        if (auto *enFont = ReadObjField(ui, "EN_Font_Stored"); enFont && IsUnityTexAlive(enFont))
        {
            sFont = enFont;
            sFontPin = Il2cpp::GC::RetainObject(enFont);
            return sFont;
        }
        if (auto *cd = ReadObjField(ui, "MyConvDisplayer"); cd && IsUnityTexAlive(cd))
        {
            if (auto *f = tryFontFromText(ReadObjField(cd, "ConvScript"))) return f;
            if (auto *f = tryFontFromText(ReadObjField(cd, "Speaker"))) return f;
        }
        if (auto *f = tryFontFromText(ReadObjField(ui, "Reload_Text"))) return f;
    }
    if (auto *pu = GetPlayerUnit(); pu && IsUnityTexAlive(pu))
    {
        if (auto *f = tryFontFromText(ReadObjField(pu, "PlayerNameDisplayer"))) return f;
    }
    return nullptr;
}

static std::string FormatCompactNumber(float val)
{
    double v = std::max(0.0, static_cast<double>(val));
    char buf[32];
    if (v >= 1.0e12)
        std::snprintf(buf, sizeof(buf), "%.1fT", v / 1.0e12);
    else if (v >= 1.0e9)
        std::snprintf(buf, sizeof(buf), "%.1fB", v / 1.0e9);
    else if (v >= 1.0e6)
        std::snprintf(buf, sizeof(buf), "%.1fM", v / 1.0e6);
    else if (v >= 1.0e4)
        std::snprintf(buf, sizeof(buf), "%.1fK", v / 1.0e3);
    else
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(v));
    return std::string(buf);
}

static void EnsureFloatTextPool(int sortLayer)
{
    static Il2CppObject *sFloatRootGo = nullptr;
    static Il2CppObject *sFloatRootTr = nullptr;
    static std::vector<std::shared_ptr<Il2CppObject>> sFloatRootPins;

    if (!sFloatRootGo || !sFloatRootTr || !IsUnityTexAlive(sFloatRootGo) || !IsUnityTexAlive(sFloatRootTr))
    {
        sFloatRootPins.clear();
        sFloatRootGo = CreateGameObjectNamed("PMax_FloatTextRoot");
        if (sFloatRootGo)
        {
            MakeDontDestroyOnLoad(sFloatRootGo);
            sFloatRootTr = GetTransform(sFloatRootGo);
            PinManagedObj(sFloatRootPins, sFloatRootGo);
            PinManagedObj(sFloatRootPins, sFloatRootTr);
        }
        else
        {
            sFloatRootTr = nullptr;
        }
        for (int i = 0; i < kFloatTextPoolSize; ++i)
            gFloatTextPool[i] = WorldFloatTextEntry{};
    }
    if (!sFloatRootTr)
        return;

    int ord = std::max(gRig.baseOrd + 45, 75);
    Il2CppObject *font = ResolveProjectMaxUiFont();

    for (int i = 0; i < kFloatTextPoolSize; ++i)
    {
        WorldFloatTextEntry &e = gFloatTextPool[i];
        if (!e.go || !IsUnityTexAlive(e.go) || !e.tr || !IsUnityTexAlive(e.tr) ||
            !e.txt || !IsUnityTexAlive(e.txt))
        {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "PMax_FloatTxt_%d", i);
            auto *go = CreateGameObjectNamed(nm);
            if (!go) continue;
            auto *canvas = AddComponentByName(go, "UnityEngine.Canvas");
            auto *txt = AddComponentByName(go, "UnityEngine.UI.Text");
            auto *tr = GetTransform(go);
            if (!canvas || !txt || !tr) continue;

            SetParentKeepLocal(tr, sFloatRootTr);

            int rm = 2; // RenderMode.WorldSpace
            void *rmA[1] = {&rm};
            InvokeMethod(canvas, "set_renderMode", rmA, 1);
            bool ov = true;
            void *ovA[1] = {&ov};
            InvokeMethod(canvas, "set_overrideSorting", ovA, 1);
            void *slA[1] = {&sortLayer};
            InvokeMethod(canvas, "set_sortingLayerID", slA, 1);
            SetCanvasSortOrder(canvas, ord);

            Vec2 center{0.5f, 0.5f};
            Vec2 sz{420.0f, 96.0f};
            void *ca[1] = {&center}, *sza[1] = {&sz};
            InvokeMethod(tr, "set_anchorMin", ca, 1);
            InvokeMethod(tr, "set_anchorMax", ca, 1);
            InvokeMethod(tr, "set_pivot", ca, 1);
            InvokeMethod(tr, "set_sizeDelta", sza, 1);
            SetLocalScale(tr, {0.0085f, 0.0085f, 1.0f});

            if (font)
            {
                void *fa[1] = {font};
                InvokeMethod(txt, "set_font", fa, 1);
            }
            int fsz = 34;
            int fst = 1; // Bold
            int align = 4; // MiddleCenter
            int hov = 1; // Overflow
            int vov = 1; // Overflow
            bool rt = true;
            bool rc = false;
            void *fsa[1] = {&fsz}, *fsta[1] = {&fst}, *ala[1] = {&align};
            void *hova[1] = {&hov}, *vova[1] = {&vov}, *rta[1] = {&rt}, *rca[1] = {&rc};
            InvokeMethod(txt, "set_fontSize", fsa, 1);
            InvokeMethod(txt, "set_fontStyle", fsta, 1);
            InvokeMethod(txt, "set_alignment", ala, 1);
            InvokeMethod(txt, "set_horizontalOverflow", hova, 1);
            InvokeMethod(txt, "set_verticalOverflow", vova, 1);
            InvokeMethod(txt, "set_supportRichText", rta, 1);
            InvokeMethod(txt, "set_raycastTarget", rca, 1);

            auto *ol = AddComponentByName(go, "UnityEngine.UI.Outline");
            if (ol)
            {
                UColor blk{0.0f, 0.0f, 0.0f, 0.95f};
                Vec2 od{2.2f, -2.2f};
                void *oca[1] = {&blk}, *oda[1] = {&od};
                InvokeMethod(ol, "set_effectColor", oca, 1);
                InvokeMethod(ol, "set_effectDistance", oda, 1);
            }

            e = WorldFloatTextEntry{};
            e.go = go;
            e.tr = tr;
            e.canvas = canvas;
            e.txt = txt;
            e.outline = ol;
            PinManagedObj(e.pins, go);
            PinManagedObj(e.pins, tr);
            PinManagedObj(e.pins, canvas);
            PinManagedObj(e.pins, txt);
            if (ol) PinManagedObj(e.pins, ol);
            SetActiveGO(e.go, false);
        }
    }
}

static void SpawnWorldFloatText(const std::string &text, Vec3 worldPos, UColor color,
                                float scaleMul = 1.0f, float dur = 1.15f, float riseY = 0.72f, float driftX = 0.0f)
{
    if (text.empty()) return;
    EnsureFloatTextPool(gRig.sortLayer);

    int slot = -1;
    for (int step = 0; step < kFloatTextPoolSize; ++step)
    {
        int idx = (gFloatTextCursor + step) % kFloatTextPoolSize;
        if (!gFloatTextPool[idx].active)
        {
            slot = idx;
            break;
        }
    }
    if (slot < 0)
        slot = gFloatTextCursor % kFloatTextPoolSize;
    gFloatTextCursor = (slot + 1) % kFloatTextPoolSize;

    WorldFloatTextEntry &e = gFloatTextPool[slot];
    if (!e.go || !IsUnityTexAlive(e.go) || !e.tr || !IsUnityTexAlive(e.tr) || !e.txt || !IsUnityTexAlive(e.txt))
        return;

    if (auto *font = ResolveProjectMaxUiFont())
    {
        void *fa[1] = {font};
        InvokeMethod(e.txt, "set_font", fa, 1);
    }
    if (e.canvas && IsUnityTexAlive(e.canvas))
    {
        void *slA[1] = {&gRig.sortLayer};
        InvokeMethod(e.canvas, "set_sortingLayerID", slA, 1);
        SetCanvasSortOrder(e.canvas, std::max(gRig.baseOrd + 45, 75));
    }

    e.active = true;
    e.timer = 0.0f;
    e.dur = std::max(0.40f, dur);
    e.startX = worldPos.x;
    e.startY = worldPos.y;
    e.startZ = worldPos.z;
    e.driftX = driftX;
    e.riseY = riseY;
    e.baseScale = 0.0085f * std::clamp(scaleMul, 0.50f, 2.50f);
    e.color = color;

    void *ta[1] = {Il2cpp::NewString(text.c_str())};
    InvokeMethod(e.txt, "set_text", ta, 1);
    void *ca[1] = {&e.color};
    InvokeMethod(e.txt, "set_color", ca, 1);
    if (e.outline && IsUnityTexAlive(e.outline))
    {
        UColor blk{0.0f, 0.0f, 0.0f, 0.95f * e.color.a};
        void *oca[1] = {&blk};
        InvokeMethod(e.outline, "set_effectColor", oca, 1);
    }
    SetWorldPos(e.tr, {e.startX, e.startY, e.startZ});
    float initSc = e.baseScale * 0.55f;
    SetLocalScale(e.tr, {initSc, initSc, 1.0f});
    SetActiveGO(e.go, true);
}

static void TickWorldFloatTexts(float dt)
{
    for (int i = 0; i < kFloatTextPoolSize; ++i)
    {
        WorldFloatTextEntry &e = gFloatTextPool[i];
        if (!e.active) continue;
        if (!e.go || !IsUnityTexAlive(e.go) || !e.tr || !IsUnityTexAlive(e.tr) || !e.txt || !IsUnityTexAlive(e.txt))
        {
            e.active = false;
            continue;
        }

        e.timer += dt;
        if (e.timer >= e.dur)
        {
            e.active = false;
            SetActiveGO(e.go, false);
            continue;
        }

        float u = e.timer / e.dur;
        float scMul = 1.0f;
        if (u < 0.16f)
        {
            float p = u / 0.16f;
            scMul = 0.55f + (1.26f - 0.55f) * (1.0f - (1.0f - p) * (1.0f - p));
        }
        else if (u < 0.34f)
        {
            float p = (u - 0.16f) / 0.18f;
            scMul = 1.26f - 0.26f * p;
        }

        float easeY = 1.0f - (1.0f - u) * (1.0f - u);
        SetWorldPos(e.tr, {e.startX + e.driftX * easeY, e.startY + e.riseY * easeY, e.startZ});
        float sc = e.baseScale * scMul;
        SetLocalScale(e.tr, {sc, sc, 1.0f});

        float alpha = (u < 0.58f) ? 1.0f : std::max(0.0f, 1.0f - (u - 0.58f) / 0.42f);
        UColor c = e.color;
        c.a = e.color.a * alpha;
        void *ca[1] = {&c};
        InvokeMethod(e.txt, "set_color", ca, 1);
        if (e.outline && IsUnityTexAlive(e.outline))
        {
            UColor blk{0.0f, 0.0f, 0.0f, 0.95f * alpha};
            void *oca[1] = {&blk};
            InvokeMethod(e.outline, "set_effectColor", oca, 1);
        }
    }
}

static bool SpawnNativeFloatingText(const std::string &text, Vec3 worldPos, UColor color,
                                    float scale = 1.30f, int damageSort = 7)
{
    if (text.empty()) return false;
    auto *ftm = FindSingleton("FloatingTextManager");
    if (!ftm || !IsUnityTexAlive(ftm)) return false;
    auto *cls = Il2cpp::GetObjectClass(ftm);
    if (!cls) return false;
    static MethodInfo *sDispM = nullptr;
    if (!sDispM) sDispM = FindMethodNG(cls, "DisplayThisText_DMGDisplay", 7);
    if (!sDispM) return false;

    auto *s = Il2cpp::NewString(text.c_str());
    Il2CppObject *fromUnit = nullptr;
    float origVal = 0.0f;
    void *args[7] = {s, &worldPos, &color, &scale, fromUnit, &origVal, &damageSort};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(sDispM, ftm, args, &exc);
    return exc == nullptr;
}

static void SpawnEvoGainPopup(Il2CppObject *actor, int gainedPts, int prevEvoLv, int newEvoLv, float extraY = 0.0f)
{
    if (gainedPts <= 0 || !actor || !IsUnityTexAlive(actor)) return;
    auto *tr = GetTransform(actor);
    if (!tr) return;
    Vec3 mp = GetWorldPos(tr);
    Vec3 popBase{mp.x, mp.y + 0.55f + extraY, mp.z};
    if (auto *midTr = ReadObjField(actor, "MidPoint"); midTr && IsUnityTexAlive(midTr))
    {
        Vec3 midP = GetWorldPos(midTr);
        popBase = {midP.x, midP.y + 0.28f + extraY * 0.5f, midP.z};
    }

    static int sJitterIdx = 0;
    static constexpr float kJitterX[5] = {-0.26f, +0.24f, -0.08f, +0.34f, -0.34f};
    float jx = kJitterX[sJitterIdx % 5];
    sJitterIdx = (sJitterIdx + 1) % 5;

    std::string txt = "+" + std::to_string(gainedPts) + " EVO";
    UColor col{0.45f, 1.00f, 0.26f, 1.0f};
    float scMul = 1.05f;
    float dur = 1.15f;
    if (gainedPts >= 10)
    {
        col = {1.00f, 0.92f, 0.25f, 1.0f};
        scMul = 1.35f;
        dur = 1.35f;
    }
    else if (gainedPts >= 5)
    {
        col = {0.78f, 1.00f, 0.22f, 1.0f};
        scMul = 1.20f;
        dur = 1.25f;
    }

    if (!SpawnNativeFloatingText(txt, {popBase.x + jx, popBase.y + 0.14f, popBase.z}, col, 1.10f * scMul, 7))
        SpawnWorldFloatText(txt, {mp.x + jx, mp.y + 1.48f + extraY, mp.z}, col, scMul, dur, 0.78f, jx * 0.45f);
    if (newEvoLv > prevEvoLv)
    {
        std::string lvTxt = "EVOLUTION +" + std::to_string(newEvoLv) + "!";
        UColor lvCol{1.00f, 0.94f, 0.30f, 1.0f};
        if (!SpawnNativeFloatingText(lvTxt, {popBase.x, popBase.y + 0.42f, popBase.z}, lvCol, 1.45f, 7))
            SpawnWorldFloatText(lvTxt, {mp.x, mp.y + 1.86f + extraY, mp.z}, lvCol, 1.45f, 1.65f, 0.95f, 0.0f);
    }
}

// ============================================================
// Build Project M.A.X V27 Self-Contained 2-Joint Articulated Rig + Body-Only Smooth Mutation Glow
// - Body-only smooth `#73FF42` + `#FCFFB6` original Mutation glow behind Body, Pelvis, Head, Thighs, Shins & Arms
// - STRICTLY ZERO glow on BackTentacle1..4 and ZERO glow on RiotBlade / BioMegaBlade
// - V22 straight triangular fishtail lance on dorsal wrist + V21/V24 BioMegaBlade swap during Dai Dao Tram
// ============================================================
static void BuildRigOnProjectMax(Il2CppObject *pmax, bool isPlayerFusion = false)
{
    if (!pmax || !EnsureTexturesBuilt())
        return;

    auto *bodySR = ReadObjField(pmax, "BodySR");
    if (!bodySR)
        return;

    int sortLayer = 0;
    int origOrd = 0;
    if (auto *r = InvokeMethod(bodySR, "get_sortingLayerID", nullptr, 0))
        sortLayer = Il2cpp::GetUnboxedValue<int>(r);
    if (auto *r = InvokeMethod(bodySR, "get_sortingOrder", nullptr, 0))
        origOrd = Il2cpp::GetUnboxedValue<int>(r);
    int baseOrd = std::max(origOrd, 20);

    // Hide cloned Mando SpriteRenderers permanently ONLY on companion M.A.X (never disable PlayerUnit animator!)
    if (!isPlayerFusion)
        HideAllMandoOriginalVisuals(pmax);

    gRig = RigRefs{};
    gMaxBikePhaseOn = false;
    gMaxPhaseCols.clear();
    gStickyTarget = PinnedUnit{};
    gWalkCyclePhase = 0.0f;
    gFaceFlipCooldown = 0.0f;
    gHasCommittedFace = false;
    gAiFollowActive = false;
    gLeapPhase = kLeapNone;
    gLeapTimer = 0.0f;
    gLeapCooldown = 0.0f;
    gLeapRbHadBackup = false;
    gWalkStuckTimer = 0.0f;
    gWalkStuckDir = 0.0f;
    gCachedNearbyEnemies.clear();
    gCachedNearbyPins.clear();
    gRig.unitPtr = reinterpret_cast<uintptr_t>(pmax);
    gRig.unit = pmax;
    gRig.baseOrd = baseOrd;
    gRig.sortLayer = sortLayer;
    gRig.isPlayerFusion = isPlayerFusion;
    gRig.shadowTr = FindChildByNameRecursive(GetTransform(pmax), "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90");

    auto *bodyBone = GetSRParentTr(bodySR);
    Il2CppObject *rigParent = ReadObjField(pmax, "FlipPart");
    if (!rigParent && bodyBone)
        rigParent = InvokeMethod(bodyBone, "get_parent", nullptr, 0);
    if (!rigParent)
        rigParent = GetTransform(pmax);

    auto *rootGo = CreateGameObjectNamed("PMax_RigRoot");
    if (!rootGo) return;
    auto *rigRoot = GetTransform(rootGo);
    if (!rigRoot) return;
    SetParentKeepLocal(rigRoot, rigParent);
    SetLocalPos(rigRoot, {0.0f, 0.0f, 0.0f});
    // Wide muscular Hulk bulk fitted cleanly to V15/V27 world proportions (~0.525 x 0.459 world units)
    if (isPlayerFusion)
    {
        Vec3 pLossy = GetLossyScale(rigParent);
        float lx = (std::fabs(pLossy.x) > 0.05f) ? std::fabs(pLossy.x) : 1.0f;
        float ly = (std::fabs(pLossy.y) > 0.05f) ? std::fabs(pLossy.y) : 1.0f;
        SetLocalScale(rigRoot, {0.5248f / lx, 0.4592f / ly, 1.0f});
    }
    else
    {
        SetLocalScale(rigRoot, {0.64f, 0.56f, 1.0f});
    }
    SetLocalEuler(rigRoot, {0.0f, 0.0f, 0.0f});
    gRig.rigRootTr = rigRoot;

    // Helper to attach a smooth original-Mutation glow child strictly onto an organic body limb (NEVER tentacles/blade!)
    auto attachLimbGlow = [&](const char *nm, Il2CppObject *parentTr, float gw, float gh, Vec3 off, int ord) -> Il2CppObject * {
        if (!parentTr || !gTex.limbGlowSoft) return nullptr;
        Il2CppObject *rawG = nullptr;
        SpawnWorldPart(nm, parentTr, gTex.limbGlowSoft, kPMax_LimbGlowSoft.w, kPMax_LimbGlowSoft.h,
                       0.50f, 0.50f, off, {gw / 0.32f, gh / 0.32f, 1.0f}, 0.0f, sortLayer, ord,
                       nullptr, &rawG, nullptr);
        if (rawG)
        {
            UColor gc{1.0f, 1.0f, 1.0f, 0.55f};
            void *ca[1] = {&gc};
            InvokeMethod(rawG, "set_color", ca, 1);
            gRig.glowRawList.push_back(rawG);
        }
        return rawG;
    };

    // 1. 4 GIANT ORGANIC BACK TENTACLES (NO Mutation Glow!)
    gRig.btTr[0] = SpawnWorldPart("PMax_BT1_Over", rigRoot, gTex.bt[0], kPMax_BackTentacle1.w, kPMax_BackTentacle1.h,
                                  0.14f, 0.14f, {-0.220f, +0.180f, 0.0f}, {1.06f, 1.06f, 1.0f}, -10.0f, sortLayer, baseOrd - 8,
                                  nullptr, nullptr, &gRig.btCanvas[0]);
    gRig.btTr[1] = SpawnWorldPart("PMax_BT2_High", rigRoot, gTex.bt[1], kPMax_BackTentacle2.w, kPMax_BackTentacle2.h,
                                  0.88f, 0.16f, {-0.190f, +0.120f, 0.0f}, {1.06f, 1.06f, 1.0f}, +16.0f, sortLayer, baseOrd - 8,
                                  nullptr, nullptr, &gRig.btCanvas[1]);
    gRig.btTr[2] = SpawnWorldPart("PMax_BT3_Mid",  rigRoot, gTex.bt[2], kPMax_BackTentacle3.w, kPMax_BackTentacle3.h,
                                  0.90f, 0.25f, {-0.190f, +0.030f, 0.0f}, {1.06f, 1.06f, 1.0f}, -2.0f,  sortLayer, baseOrd - 7,
                                  nullptr, nullptr, &gRig.btCanvas[2]);
    gRig.btTr[3] = SpawnWorldPart("PMax_BT4_Low",  rigRoot, gTex.bt[3], kPMax_BackTentacle4.w, kPMax_BackTentacle4.h,
                                  0.88f, 0.65f, {-0.180f, -0.050f, 0.0f}, {1.06f, 1.06f, 1.0f}, -12.0f, sortLayer, baseOrd - 7,
                                  nullptr, nullptr, &gRig.btCanvas[3]);

    // 2. 2-JOINT BACK LEG (V15 ThighBack 34x38 -> ShinBack 38x42) + Body-Only Limb Glow behind!
    gRig.backThighTr = SpawnWorldPart("PMax_BackThigh", rigRoot, gTex.thighBack, kPMax_ThighBack.w, kPMax_ThighBack.h,
                                      0.50f, 0.84f, {-0.050f, -0.220f, 0.0f}, {1.00f, 1.00f, 1.0f}, -24.0f, sortLayer, baseOrd - 4,
                                      nullptr, nullptr, &gRig.backThighCanvas);
    if (gRig.backThighTr)
    {
        gRig.backThighGlowRaw = attachLimbGlow("PMax_Glow_BackThigh", gRig.backThighTr, 0.42f, 0.46f, {0.0f, -0.14f, 0.0f}, baseOrd - 5);
        gRig.backShinTr = SpawnWorldPart("PMax_BackShin", gRig.backThighTr, gTex.shinBack, kPMax_ShinBack.w, kPMax_ShinBack.h,
                                         0.38f, 0.86f, {+0.005f, -0.220f, 0.0f}, {1.00f, 1.00f, 1.0f}, -4.0f, sortLayer, baseOrd - 3,
                                         nullptr, nullptr, &gRig.backShinCanvas);
        if (gRig.backShinTr)
            gRig.backShinGlowRaw = attachLimbGlow("PMax_Glow_BackShin", gRig.backShinTr, 0.44f, 0.48f, {+0.04f, -0.17f, 0.0f}, baseOrd - 4);
    }

    // 3. WIDE V15 MUSCULAR TORSO (BodyRight / BodyLeft 64x58) + Unified Pelvis + Body-Only Smooth Mutation Glow!
    gRig.bodyTr = SpawnWorldPart("PMax_Body", rigRoot, gTex.body, kPMax_Body.w, kPMax_Body.h,
                                 0.50f, 0.50f, {+0.020f, +0.030f, 0.0f}, {1.06f, 1.06f, 1.0f}, -11.0f, sortLayer, baseOrd,
                                 nullptr, &gRig.bodyRaw, nullptr);
    if (gRig.bodyTr && gTex.bodyGlowRight)
    {
        gRig.bodyGlowTr = SpawnWorldPart("PMax_Glow_Body", gRig.bodyTr, gTex.bodyGlowRight,
                                         kPMax_BodyGlowRight.w, kPMax_BodyGlowRight.h,
                                         0.50f, 0.50f, {0.0f, 0.0f, 0.0f}, {1.02f, 1.02f, 1.0f}, 0.0f,
                                         sortLayer, baseOrd - 2, nullptr, &gRig.bodyGlowRaw, nullptr);
        if (gRig.bodyGlowRaw)
        {
            UColor gc{1.0f, 1.0f, 1.0f, 0.65f};
            void *ca[1] = {&gc};
            InvokeMethod(gRig.bodyGlowRaw, "set_color", ca, 1);
            gRig.glowRawList.push_back(gRig.bodyGlowRaw);
        }
    }
    if (gTex.pelvisRight)
    {
        gRig.pelvisTr = SpawnWorldPart("PMax_Pelvis", rigRoot, gTex.pelvisRight, kPMax_PelvisRight.w, kPMax_PelvisRight.h,
                                       0.50f, 0.50f, {-0.020f, -0.190f, 0.0f}, {1.04f, 1.04f, 1.0f}, -4.4f,
                                       sortLayer, baseOrd, nullptr, &gRig.pelvisRaw, nullptr);
    }

    // 4. 2-JOINT FRONT LEG (V15 ThighFront 34x38 -> ShinFront 38x42) + Body-Only Limb Glow behind!
    gRig.frontThighTr = SpawnWorldPart("PMax_FrontThigh", rigRoot, gTex.thighFront, kPMax_ThighFront.w, kPMax_ThighFront.h,
                                       0.50f, 0.84f, {+0.040f, -0.220f, 0.0f}, {1.00f, 1.00f, 1.0f}, +20.0f, sortLayer, baseOrd + 1,
                                       nullptr, nullptr, &gRig.frontThighCanvas);
    if (gRig.frontThighTr)
    {
        gRig.frontThighGlowRaw = attachLimbGlow("PMax_Glow_FrontThigh", gRig.frontThighTr, 0.42f, 0.46f, {0.0f, -0.14f, 0.0f}, baseOrd);
        gRig.frontShinTr = SpawnWorldPart("PMax_FrontShin", gRig.frontThighTr, gTex.shinFront, kPMax_ShinFront.w, kPMax_ShinFront.h,
                                          0.38f, 0.86f, {+0.005f, -0.220f, 0.0f}, {1.00f, 1.00f, 1.0f}, -23.0f, sortLayer, baseOrd + 2,
                                          nullptr, nullptr, &gRig.frontShinCanvas);
        if (gRig.frontShinTr)
            gRig.frontShinGlowRaw = attachLimbGlow("PMax_Glow_FrontShin", gRig.frontShinTr, 0.44f, 0.48f, {+0.04f, -0.17f, 0.0f}, baseOrd + 1);
    }

    // 5. HEAD PARENTED TO BODY + Body-Only Head Glow + Articulated Lower Jaw + Waving Tongue
    if (gRig.bodyTr)
    {
        gRig.headTr = SpawnWorldPart("PMax_Head", gRig.bodyTr, gTex.head, kPMax_Head.w, kPMax_Head.h,
                                     0.32f, 0.36f, {+0.155f, +0.168f, 0.0f}, {0.96f, 0.96f, 1.0f}, +7.0f, sortLayer, baseOrd + 3);
        if (gRig.headTr)
        {
            if (gTex.headGlow)
            {
                SpawnWorldPart("PMax_Glow_Head", gRig.headTr, gTex.headGlow, kPMax_HeadGlow.w, kPMax_HeadGlow.h,
                               0.36f, 0.39f, {0.0f, 0.0f, 0.0f}, {1.02f, 1.02f, 1.0f}, 0.0f,
                               sortLayer, baseOrd + 2, nullptr, &gRig.headGlowRaw, nullptr);
                if (gRig.headGlowRaw)
                {
                    UColor gc{1.0f, 1.0f, 1.0f, 0.65f};
                    void *ca[1] = {&gc};
                    InvokeMethod(gRig.headGlowRaw, "set_color", ca, 1);
                    gRig.glowRawList.push_back(gRig.headGlowRaw);
                }
            }
            gRig.tongueTr = SpawnWorldPart("PMax_Tongue", gRig.headTr, gTex.tongue, kPMax_Tongue.w, kPMax_Tongue.h,
                                           0.14f, 0.58f, {+0.095f, +0.022f, 0.0f}, {0.98f, 0.98f, 1.0f}, -4.0f, sortLayer, baseOrd + 4);
            gRig.jawTr = SpawnWorldPart("PMax_JawLower", gRig.headTr, gTex.jawLower, kPMax_JawLower.w, kPMax_JawLower.h,
                                        0.20f, 0.72f, {+0.032f, -0.008f, 0.0f}, {0.98f, 0.98f, 1.0f}, -5.0f, sortLayer, baseOrd + 5);
            gRig.biteBurstTr = SpawnWorldPart("PMax_BiteBurst", gRig.headTr, gTex.biteBurst, kPMax_BiteBurst.w, kPMax_BiteBurst.h,
                                              0.50f, 0.50f, {+0.115f, +0.005f, 0.0f}, {0.95f, 0.95f, 1.0f}, 0.0f, sortLayer, baseOrd + 11,
                                              &gRig.biteBurstGo);
            SetActiveGO(gRig.biteBurstGo, false);
        }
    }

    // 6. 2-JOINT LEFT ARM (Venom Black Arm + Body-Only Arm Glow behind)
    gRig.leftUpperTr = SpawnWorldPart("PMax_LeftBigUpper", rigRoot, gTex.leftBigUpper, kPMax_LeftBigUpper.w, kPMax_LeftBigUpper.h,
                                      0.50f, 0.82f, {+0.190f, +0.090f, 0.0f}, {1.10f, 1.10f, 1.0f}, +24.0f, sortLayer, baseOrd - 6,
                                      nullptr, nullptr, &gRig.leftUpperCanvas);
    if (gRig.leftUpperTr)
    {
        gRig.leftUpperGlowRaw = attachLimbGlow("PMax_Glow_LeftUpper", gRig.leftUpperTr, 0.34f, 0.38f, {0.0f, -0.08f, 0.0f}, baseOrd - 7);
        gRig.armTendril1Tr = SpawnWorldPart("PMax_ArmTendril1", gRig.leftUpperTr, gTex.armTendril, kPMax_ArmTendril.w, kPMax_ArmTendril.h,
                                            0.50f, 0.08f, {-0.055f, -0.020f, 0.0f}, {0.68f, 0.68f, 1.0f}, +64.0f, sortLayer, baseOrd - 7,
                                            nullptr, nullptr, &gRig.armTendril1Canvas);
        gRig.armTendril2Tr = SpawnWorldPart("PMax_ArmTendril2", gRig.leftUpperTr, gTex.armTendril, kPMax_ArmTendril.w, kPMax_ArmTendril.h,
                                            0.50f, 0.08f, {-0.060f, -0.090f, 0.0f}, {0.60f, 0.60f, 1.0f}, +108.0f, sortLayer, baseOrd - 7,
                                            nullptr, nullptr, &gRig.armTendril2Canvas);
        gRig.leftFistTr = SpawnWorldPart("PMax_LeftBigFist", gRig.leftUpperTr, gTex.leftBigFist, kPMax_LeftBigFist.w, kPMax_LeftBigFist.h,
                                         0.42f, 0.82f, {-0.005f, -0.155f, 0.0f}, {1.00f, 1.00f, 1.0f}, -28.0f, sortLayer, baseOrd - 5,
                                         nullptr, nullptr, &gRig.leftFistCanvas);
        if (gRig.leftFistTr)
            gRig.leftFistGlowRaw = attachLimbGlow("PMax_Glow_LeftFist", gRig.leftFistTr, 0.40f, 0.42f, {0.0f, -0.12f, 0.0f}, baseOrd - 6);
    }

    // 7. 2-JOINT RIGHT ARM (Green Hulk Hand + V22 Straight Fishtail Lance on Dorsal Wrist — NO glow on blade!)
    gRig.rightUpperTr = SpawnWorldPart("PMax_RightUpper", rigRoot, gTex.rightUpper, kPMax_RightUpper.w, kPMax_RightUpper.h,
                                       0.50f, 0.82f, {-0.160f, +0.110f, 0.0f}, {1.12f, 1.12f, 1.0f}, -14.0f, sortLayer, baseOrd + 6,
                                       nullptr, nullptr, &gRig.rightUpperCanvas);
    if (gRig.rightUpperTr)
    {
        gRig.rightUpperGlowRaw = attachLimbGlow("PMax_Glow_RightUpper", gRig.rightUpperTr, 0.30f, 0.34f, {0.0f, -0.07f, 0.0f}, baseOrd + 5);
        gRig.rightForeTr = SpawnWorldPart("PMax_RightFore", gRig.rightUpperTr, gTex.rightFore, kPMax_RightFore.w, kPMax_RightFore.h,
                                          0.50f, 0.84f, {+0.005f, -0.155f, 0.0f}, {1.00f, 1.00f, 1.0f}, +26.0f, sortLayer, baseOrd + 7,
                                          nullptr, nullptr, &gRig.rightForeCanvas);
        if (gRig.rightForeTr)
        {
            gRig.rightForeGlowRaw = attachLimbGlow("PMax_Glow_RightFore", gRig.rightForeTr, 0.36f, 0.40f, {0.0f, -0.10f, 0.0f}, baseOrd + 6);
            // V22 dorsal mount: pivot=(0.28, 0.14), local dorsal offset (+0.041, -0.107) inside 1.12x arm -> world -76 deg & 0.94x scale!
            // NOTE: ZERO Mutation glow attached to RiotBlade!
            gRig.riotBladeTr = SpawnWorldPart("PMax_RiotBlade", gRig.rightForeTr, gTex.riotBlade, kPMax_RiotBlade.w, kPMax_RiotBlade.h,
                                              0.28f, 0.14f, {+0.041f, -0.107f, 0.0f}, {0.84f, 0.84f, 1.0f}, -88.0f, sortLayer, baseOrd + 8,
                                              nullptr, &gRig.riotBladeRaw, &gRig.riotBladeCanvas);
        }
    }

    // 8. World-space VFX root + Sonic Shockwave Rings + Persistent 3-Talon Claw Wave, Bleed & FloatText pools + Claw Swipe Flash + Ground Crack
    EnsureClawWavePool(sortLayer);
    EnsureBleedPool(sortLayer);
    EnsureFloatTextPool(sortLayer);

    gRig.clawSwipeTr = SpawnWorldPart("PMax_ClawSwipeFlash", rigRoot, gTex.clawWaveDown, kPMax_ClawWaveDown.w, kPMax_ClawWaveDown.h,
                                      0.50f, 0.50f, {+0.34f, +0.16f, 0.0f}, {1.18f, 0.96f, 1.0f}, 0.0f,
                                      sortLayer, std::max(baseOrd + 36, 63), &gRig.clawSwipeGo, &gRig.clawSwipeRaw);
    SetActiveGO(gRig.clawSwipeGo, false);

    for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
    {
        char nm[32];
        std::snprintf(nm, sizeof(nm), "PMax_SonicRing_%d", i);
        gRig.sonicRingTr[i] = SpawnWorldPart(nm, rigRoot, gTex.sonicRing, kPMax_SonicRing.w, kPMax_SonicRing.h,
                                             0.50f, 0.50f, {+0.25f, +0.20f, 0.0f}, {0.5f, 0.5f, 1.0f}, 0.0f,
                                             sortLayer, baseOrd + 14, &gRig.sonicRingGo[i], &gRig.sonicRingRaw[i]);
        SetActiveGO(gRig.sonicRingGo[i], false);
    }

    gRig.groundCrackTr = SpawnWorldPart("PMax_GroundCrack", rigRoot, gTex.groundCrack, kPMax_GroundCrack.w, kPMax_GroundCrack.h,
                                        0.50f, 0.50f, {+0.35f, -0.34f, 0.0f}, {2.6f, 2.2f, 1.0f}, 0.0f, sortLayer, baseOrd - 2,
                                        &gRig.groundCrackGo, &gRig.groundCrackRaw);
    SetActiveGO(gRig.groundCrackGo, false);

    gRig.roarWaveTr = SpawnWorldPart("PMax_RoarWave", rigRoot, gTex.roarWave, kPMax_RoarWave.w, kPMax_RoarWave.h,
                                     0.50f, 0.50f, {+0.28f, +0.14f, 0.0f}, {1.0f, 1.0f, 1.0f}, 0.0f, sortLayer, baseOrd + 13,
                                     &gRig.roarWaveGo, &gRig.roarWaveRaw);
    SetActiveGO(gRig.roarWaveGo, false);

    // Pin every long-lived managed wrapper in gRig against Boehm GC collection
    PinManagedObj(gRig.pins, rootGo);
    PinManagedObj(gRig.pins, gRig.unit);
    PinManagedObj(gRig.pins, gRig.rigRootTr);
    PinManagedObj(gRig.pins, gRig.shadowTr);
    PinManagedObj(gRig.pins, gRig.bodyTr);
    PinManagedObj(gRig.pins, gRig.bodyRaw);
    PinManagedObj(gRig.pins, gRig.bodyGlowTr);
    PinManagedObj(gRig.pins, gRig.bodyGlowRaw);
    PinManagedObj(gRig.pins, gRig.pelvisTr);
    PinManagedObj(gRig.pins, gRig.pelvisRaw);
    PinManagedObj(gRig.pins, gRig.headTr);
    PinManagedObj(gRig.pins, gRig.headGlowRaw);
    PinManagedObj(gRig.pins, gRig.jawTr);
    PinManagedObj(gRig.pins, gRig.tongueTr);
    PinManagedObj(gRig.pins, gRig.frontThighTr);
    PinManagedObj(gRig.pins, gRig.frontThighCanvas);
    PinManagedObj(gRig.pins, gRig.frontThighGlowRaw);
    PinManagedObj(gRig.pins, gRig.frontShinTr);
    PinManagedObj(gRig.pins, gRig.frontShinCanvas);
    PinManagedObj(gRig.pins, gRig.frontShinGlowRaw);
    PinManagedObj(gRig.pins, gRig.backThighTr);
    PinManagedObj(gRig.pins, gRig.backThighCanvas);
    PinManagedObj(gRig.pins, gRig.backThighGlowRaw);
    PinManagedObj(gRig.pins, gRig.backShinTr);
    PinManagedObj(gRig.pins, gRig.backShinCanvas);
    PinManagedObj(gRig.pins, gRig.backShinGlowRaw);
    PinManagedObj(gRig.pins, gRig.leftUpperTr);
    PinManagedObj(gRig.pins, gRig.leftUpperCanvas);
    PinManagedObj(gRig.pins, gRig.leftUpperGlowRaw);
    PinManagedObj(gRig.pins, gRig.leftFistTr);
    PinManagedObj(gRig.pins, gRig.leftFistCanvas);
    PinManagedObj(gRig.pins, gRig.leftFistGlowRaw);
    PinManagedObj(gRig.pins, gRig.armTendril1Tr);
    PinManagedObj(gRig.pins, gRig.armTendril1Canvas);
    PinManagedObj(gRig.pins, gRig.armTendril2Tr);
    PinManagedObj(gRig.pins, gRig.armTendril2Canvas);
    PinManagedObj(gRig.pins, gRig.rightUpperTr);
    PinManagedObj(gRig.pins, gRig.rightUpperCanvas);
    PinManagedObj(gRig.pins, gRig.rightUpperGlowRaw);
    PinManagedObj(gRig.pins, gRig.rightForeTr);
    PinManagedObj(gRig.pins, gRig.rightForeCanvas);
    PinManagedObj(gRig.pins, gRig.rightForeGlowRaw);
    PinManagedObj(gRig.pins, gRig.riotBladeTr);
    PinManagedObj(gRig.pins, gRig.riotBladeRaw);
    PinManagedObj(gRig.pins, gRig.riotBladeCanvas);
    for (auto *rawObj : gRig.glowRawList)
        PinManagedObj(gRig.pins, rawObj);
    for (int i = 0; i < 4; ++i)
    {
        PinManagedObj(gRig.pins, gRig.btTr[i]);
        PinManagedObj(gRig.pins, gRig.btCanvas[i]);
    }
    for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
    {
        PinManagedObj(gRig.pins, gRig.sonicRingGo[i]);
        PinManagedObj(gRig.pins, gRig.sonicRingTr[i]);
        PinManagedObj(gRig.pins, gRig.sonicRingRaw[i]);
    }
    PinManagedObj(gRig.pins, gRig.clawSwipeGo);
    PinManagedObj(gRig.pins, gRig.clawSwipeTr);
    PinManagedObj(gRig.pins, gRig.clawSwipeRaw);
    PinManagedObj(gRig.pins, gRig.groundCrackGo);
    PinManagedObj(gRig.pins, gRig.groundCrackTr);
    PinManagedObj(gRig.pins, gRig.groundCrackRaw);
    PinManagedObj(gRig.pins, gRig.roarWaveGo);
    PinManagedObj(gRig.pins, gRig.roarWaveTr);
    PinManagedObj(gRig.pins, gRig.roarWaveRaw);
    PinManagedObj(gRig.pins, gRig.biteBurstGo);
    PinManagedObj(gRig.pins, gRig.biteBurstTr);

    gRig.built = true;
    RecalibrateGroundAlignment(pmax);
    bool initLookR = true;
    ReadValField<bool>(pmax, "LookingRight", initLookR);
    ApplyArmSideForFacing(initLookR);
    static bool sLoggedStep17 = false;
    if (!sLoggedStep17)
    {
        sLoggedStep17 = true;
        CrashLogger::Step("[STEP 17] Native: ProjectMax rig & sprites initialized");
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: V27+Claw+Bleed+Sonic rig built on Slot#10 Unit=%p (layer=%d ord=%d rootLocalY=%.3f lookR=%d)",
                        pmax, sortLayer, baseOrd, gRig.baseRootLocalY, initLookR ? 1 : 0);
}

// ============================================================
// Apply Project M.A.X Stats, Overhead Name & Long Prominent HP Bar
// ============================================================
static void EnlargeMaxHpBar(Il2CppObject *mando)
{
    if (!mando) return;
    static std::unordered_map<uintptr_t, Vec2> sTargetXY;
    static std::unordered_set<uintptr_t> sLogged;

    auto widenBarTr = [&](Il2CppObject *tr, Il2CppObject *avoidTr, Il2CppObject *nameTr) {
        if (!tr || tr == avoidTr || tr == nameTr) return;
        uintptr_t tp = reinterpret_cast<uintptr_t>(tr);
        Vec3 cur = GetLocalScale(tr);
        if (std::fabs(cur.x) <= 0.000001f || std::fabs(cur.x) >= 100.0f) return;

        auto it = sTargetXY.find(tp);
        Vec2 tgt;
        if (it == sTargetXY.end())
        {
            tgt = {std::fabs(cur.x) * 3.50f, cur.y * 1.35f};
            sTargetXY[tp] = tgt;
        }
        else
        {
            tgt = it->second;
        }

        if (std::fabs(std::fabs(cur.x) - tgt.x) > tgt.x * 0.05f ||
            std::fabs(cur.y - tgt.y) > std::fabs(tgt.y) * 0.05f)
        {
            float signedX = (cur.x < 0.0f) ? -tgt.x : tgt.x;
            SetLocalScale(tr, {signedX, tgt.y, cur.z});
            if (sLogged.insert(tp).second)
            {
                std::string nm = ReadUnityObjectName(tr);
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "ProjectMax: EnlargeMaxHpBar name=%s mode=localScale old=(%.6f,%.6f) new=(%.6f,%.6f)",
                                    nm.c_str(), cur.x, cur.y, signedX, tgt.y);
            }
        }
    };

    Il2CppObject *nameTr = nullptr;
    Il2CppObject *nameParentTr = nullptr;
    if (auto *nameTxt = ReadObjField(mando, "PlayerNameDisplayer"))
    {
        if ((nameTr = GetTransform(nameTxt)))
            nameParentTr = InvokeMethod(nameTr, "get_parent", nullptr, 0);
    }

    Il2CppObject *allyTr = GetTransform(ReadObjField(mando, "Ally_HPBar_GO"));
    Il2CppObject *myTr   = GetTransform(ReadObjField(mando, "MyHPBar"));

    widenBarTr(allyTr, nameParentTr, nameTr);

    if (myTr && myTr != allyTr)
    {
        bool childOfAlly = false;
        if (allyTr)
        {
            void *a[1] = {allyTr};
            if (auto *r = InvokeMethod(myTr, "IsChildOf", a, 1))
                childOfAlly = Il2cpp::GetUnboxedValue<bool>(r);
        }
        if (!childOfAlly)
            widenBarTr(myTr, nameParentTr, nameTr);
    }

    if (sTargetXY.size() > 64)
    {
        sTargetXY.clear();
        sLogged.clear();
    }
}

static void ApplyStatsAndName(Il2CppObject *mando, bool forceFillHp)
{
    if (!mando) return;
    if (!gFusionModeActive || mando != gPMaxUnit)
        EnlargeMaxHpBar(mando);
    auto *ud = ReadObjField(mando, "MyUnitData");
    if (!ud) return;

    float targetHp = GetTargetMaxHp();
    float targetDmg = GetTargetBaseTrueDmg();
    bool changed = false;

    float curOrigHp = 0.0f;
    if (ReadValField<float>(ud, "Origin_Max_HP", curOrigHp) && std::fabs(curOrigHp - targetHp) > 1.0f)
    {
        WriteValField<float>(ud, "Origin_Max_HP", targetHp);
        changed = true;
    }
    float curPhy = 0.0f, curEle = 0.0f;
    if (ReadValField<float>(ud, "Origin_PhysicalDefence", curPhy) && std::fabs(curPhy - 2000.0f) > 1.0f)
    {
        WriteValField<float>(ud, "Origin_PhysicalDefence", 2000.0f);
        changed = true;
    }
    if (ReadValField<float>(ud, "Origin_ElementalDefence", curEle) && std::fabs(curEle - 2000.0f) > 1.0f)
    {
        WriteValField<float>(ud, "Origin_ElementalDefence", 2000.0f);
        changed = true;
    }
    float effDmg = GetEffectiveMaxTrueDmg(mando, 0);
    WriteValField<float>(ud, "Origin_TrueDamageRatio", 1.0f);
    WriteValField<float>(ud, "Companion_Saved_WeaponDamage", effDmg);
    WriteValField<float>(ud, "Current_DMG", effDmg);
    WriteValField<float>(mando, "Current_TrueDamageRatio", 1.0f);
    if (auto *curWep = ReadObjField(mando, "CurrentWeapon"); curWep && IsUnityTexAlive(curWep))
        WriteValField<float>(curWep, "Actual_Damage", effDmg);
    WriteValField<float>(ud, "Origin_ExtraUnitSize", 0.0f);
    WriteValField<bool>(ud, "Companion_Unlocked", true);
    WriteStrField(ud, "Unique_ID", kProjectMaxUniqueId);

    // Disable original Mando mutation passives AND Brute Charge/DashAttack/StrongAttack ("huc") cleanly!
    WriteValField<bool>(mando, "MandoMutation_IsInCooldown", true);
    WriteValField<bool>(mando, "Mando_BioEXP_IsInCooldown", true);
    WriteValField<bool>(mando, "NoDashAttack", true);
    WriteValField<bool>(mando, "DashAttackEnabled", false);
    WriteValField<bool>(mando, "Can_Not_Use_StrongAttack", true);
    WriteValField<bool>(mando, "AI_StrongAttack_IsInCooldown", true);
    WriteValField<bool>(mando, "AISuddenDashAttack_IsInCooldown", true);
    WriteValField<bool>(mando, "Charge_AV", false);
    WriteValField<bool>(mando, "ChargefIsInCoolDown", true);
    WriteValField<bool>(mando, "Charge_Interal_Cooldown_IsInCooldown", true);
    bool doingDash = false;
    if (ReadValField<bool>(mando, "DoingDashAttack", doingDash) && doingDash)
    {
        bool t1 = true, t2 = true;
        void *rArgs[2] = {&t1, &t2};
        InvokeMethod(mando, "ResetDashAttack", rArgs, 2);
    }

    WriteValField<bool>(mando, "isEssential", true);
    WriteValField<bool>(mando, "isCompanion", true);
    WriteValField<bool>(mando, "NoDeathAnim", true);
    WriteObjField(mando, "DeathFX", nullptr);
    WriteObjField(mando, "OnDeathFX", nullptr);

    std::string richName = BuildDisplayNameRich();
    WriteStrField(ud, "UnitName", richName);
    WriteValField<bool>(ud, "UnitNameAlreadySet", true);
    WriteValField<bool>(ud, "Companion_CustomNameAlreadySet", true);

    if (auto *nameTxt = ReadObjField(mando, "PlayerNameDisplayer"))
    {
        bool rt = true;
        void *rtA[1] = {&rt};
        InvokeMethod(nameTxt, "set_supportRichText", rtA, 1);
        auto *s = Il2cpp::NewString(richName.c_str());
        void *a[1] = {s};
        InvokeMethod(nameTxt, "set_text", a, 1);
    }

    if (changed)
    {
        InvokeMethod(mando, "UpdateStat", nullptr, 0);
        if (forceFillHp)
        {
            WriteValField<float>(ud, "Current_HP", targetHp);
            InvokeMethod(mando, "RestoreFullHP", nullptr, 0);
        }
    }
}

// ============================================================
// Combat Helpers (Deal True Damage, Buffs, Enemy Search)
// ============================================================
static void DealTrueDamage(Il2CppObject *target, float dmg, Il2CppObject *fromUnit, int damageSort = 6 /*Ability_Melee*/)
{
    if (!target || !fromUnit || dmg <= 0.0f || !IsUnityTexAlive(target) || !IsUnityTexAlive(fromUnit)) return;
    auto *cls = Il2cpp::GetObjectClass(target);
    if (!cls) return;
    static std::unordered_map<Il2CppClass *, MethodInfo *> sTakeDmgCache;
    MethodInfo *m = nullptr;
    auto it = sTakeDmgCache.find(cls);
    if (it != sTakeDmgCache.end())
        m = it->second;
    else
    {
        m = FindMethodNG(cls, "TakeDamage", 11);
        sTakeDmgCache.emplace(cls, m);
    }
    if (!m) return;

    auto *tTr = GetTransform(target);
    auto *fTr = GetTransform(fromUnit);
    if (!tTr || !fTr || !IsUnityTexAlive(tTr) || !IsUnityTexAlive(fTr)) return;
    Vec3 tp = GetWorldPos(tTr);
    Vec3 fp = GetWorldPos(fTr);
    Vec2 impact{tp.x, tp.y};
    Vec2 fromP{fp.x, fp.y};
    int dt = 2; // DamageType.True
    int ds = damageSort;
    bool isCrit = false;
    float pen = 1.0f;
    float bs = 0.0f;
    int mst = 0;
    Il2CppObject *weaponData = nullptr;

    float preHp = 0.0f;
    bool takeNoDmg = false;
    auto *tud = ReadObjField(target, "MyUnitData");
    if (tud) ReadValField<float>(tud, "Current_HP", preHp);
    ReadValField<bool>(target, "TakeNODamage", takeNoDmg);

    void *args[11] = {&dmg, &dt, &ds, fromUnit, &impact, &fromP, &isCrit, &pen, &bs, &mst, weaponData};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(m, target, args, &exc);

    bool fromMaxActor = (fromUnit == gPMaxUnit) || (gFusionModeActive && fromUnit == GetPlayerUnit());
    if (fromMaxActor && !takeNoDmg && preHp > 0.0f && tud && IsUnityTexAlive(target))
    {
        float postHp = 0.0f;
        bool alive = true;
        ReadValField<float>(tud, "Current_HP", postHp);
        ReadValField<bool>(tud, "Alive", alive);
        if (alive && postHp > 0.0f)
        {
            float actualLoss = preHp - postHp;
            if (actualLoss < dmg * 0.96f)
            {
                float wantHp = std::max(0.0f, preHp - dmg);
                WriteValField<float>(tud, "Current_HP", wantHp);
                if (wantHp <= 0.0f)
                {
                    if (auto *dc = FindMethodNG(cls, "DeathCheck", 5))
                    {
                        void *dcArgs[5] = {fromUnit, &fromP, &ds, &mst, weaponData};
                        Il2CppException *dexc = nullptr;
                        Il2cpp::RuntimeInvoke(dc, target, dcArgs, &dexc);
                    }
                }
                if (IsUnityTexAlive(target))
                    InvokeMethod(target, "UpdateAllyHPBar", nullptr, 0);
            }
        }
    }
}

static bool IsTrackedTestDummy(Il2CppObject *u)
{
    if (!u) return false;
    if (u == gSingletonAthenaUnit) return true;
    for (const auto &td : gTestDummies)
    {
        if (td.unit == u)
            return true;
    }
    return false;
}

static bool IsUnitInRadarList(Il2CppObject *ownerUnit, const char *fieldName, Il2CppObject *target)
{
    if (!ownerUnit || !target || !fieldName) return false;
    auto *radar = ReadObjField(ownerUnit, "MyRadar");
    if (!radar) return false;
    return ListContainsPtr(ReadObjField(radar, fieldName), target);
}

static bool IsGameObjectActiveInHierarchy(Il2CppObject *go)
{
    if (!go || !IsUnityTexAlive(go)) return false;
    if (auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
        return Il2cpp::GetUnboxedValue<bool>(r);
    return false;
}

static bool IsAliveEnemyUnit(Il2CppObject *u, Il2CppObject *mando, bool forceDirectAttacker = false)
{
    if (!u || u == mando) return false;
    if (gPMaxUnit && u == gPMaxUnit) return false;
    auto *pu = GetPlayerUnit();
    if (u == pu) return false;

    int st = 0;
    if (ReadValField<int>(u, "CurrentState", st) && st == 6 /*Death*/)
        return false;
    auto *ud = ReadObjField(u, "MyUnitData");
    if (!ud) return false;
    float hp = 0.0f;
    if (!ReadValField<float>(ud, "Current_HP", hp) || hp <= 0.0f)
        return false;

    // Allow Showcase / Summon Dummy targets even inside Scraptown or PeaceMode
    if (IsTrackedTestDummy(u))
        return true;

#if WS_HAS_SWITCH
    if (!gCinematicActive && gPeaceActiveFlag != 0u)
        return false;
#endif

    auto flagTrue = [](Il2CppObject *obj, const char *field) -> bool {
        bool v = false;
        return obj && ReadValField<bool>(obj, field, v) && v;
    };

    bool alive = true;
    if (ReadValField<bool>(ud, "Alive", alive) && !alive)
        return false;

    // Reject allies displaying a GREEN Ally HP Bar, but do NOT reject enemies displaying a RED HP bar
    // (Unit::UpdateAllyHPBar reuses Ally_HPBar_GO with Color(1,0,0,1) when DisplayEnemyHPBar_ is ON)!
    {
        bool barGoAct = IsGameObjectActiveInHierarchy(ReadObjField(u, "Ally_HPBar_GO"));
        auto *allyBar = ReadObjField(u, "Ally_HPBar");
        if (!barGoAct && allyBar && IsUnityTexAlive(allyBar))
        {
            if (auto *abGo = InvokeMethod(allyBar, "get_gameObject", nullptr, 0))
                barGoAct = IsGameObjectActiveInHierarchy(abGo);
        }
        if (barGoAct && allyBar && IsUnityTexAlive(allyBar))
        {
            if (auto *r = InvokeMethod(allyBar, "get_color", nullptr, 0))
            {
                UColor c = Il2cpp::GetUnboxedValue<UColor>(r);
                if (c.g > 0.35f && c.g > c.r * 1.25f)
                    return false;
            }
        }
    }

    int playerTeam = 0;
    if (pu)
    {
        if (auto *pud = ReadObjField(pu, "MyUnitData"))
            ReadValField<int>(pud, "Team", playerTeam);
    }
    else if (mando)
    {
        if (auto *mud = ReadObjField(mando, "MyUnitData"))
            ReadValField<int>(mud, "Team", playerTeam);
    }

    int team = 0;
    ReadValField<int>(ud, "Team", team);
    if (team == playerTeam)
        return false;

    auto *curTarget = ReadObjField(u, "Current_Target");
    bool attackingUs = (curTarget != nullptr && (curTarget == pu || curTarget == mando || (gPMaxUnit && curTarget == gPMaxUnit)));
    const bool isDirectAttacker = forceDirectAttacker ||
                                  (gBerserkAttacker.obj != nullptr && u == gBerserkAttacker.obj) ||
                                  attackingUs;

    if (!isDirectAttacker &&
        (flagTrue(u, "DoNotDetected") || flagTrue(u, "CanNotBeDetected") || flagTrue(u, "Cloaked")))
        return false;

    if (flagTrue(u, "isPlayer") || flagTrue(ud, "isPlayer") ||
        flagTrue(u, "isMerchant") || flagTrue(u, "isGhost") ||
        flagTrue(u, "isDummy") || flagTrue(u, "isDecoUnit") ||
        flagTrue(u, "HiredByPlayer") ||
        flagTrue(u, "isFlareReinforcement") || flagTrue(u, "isMerc") ||
        flagTrue(ud, "isMerc") || flagTrue(ud, "isFlareReinforcement") ||
        flagTrue(ud, "ServitorDataIsSet") || flagTrue(ud, "Follow_Player_Beyond_Scene") ||
        flagTrue(u, "isAlly") || flagTrue(ud, "isAlly") || flagTrue(u, "isPlayerAlly") ||
        flagTrue(u, "isRandomLootBox") || flagTrue(u, "isProvisionBox") ||
        flagTrue(u, "isEventBox") || flagTrue(u, "isBetaBox"))
        return false;

    auto isPlayerSideMaster = [&](Il2CppObject *m) -> bool {
        if (!m || !IsUnityTexAlive(m)) return false;
        if (m == pu || m == mando || (gPMaxUnit && m == gPMaxUnit)) return true;
        if (auto *mud = ReadObjField(m, "MyUnitData"))
        {
            int mTeam = -1;
            if (ReadValField<int>(mud, "Team", mTeam) && mTeam == playerTeam)
                return true;
        }
        return false;
    };
    if (isPlayerSideMaster(ReadObjField(u, "Master_To_Defend")) ||
        isPlayerSideMaster(ReadObjField(u, "MyControlMaster")) ||
        isPlayerSideMaster(ReadObjField(u, "MyDoppelMaster")))
        return false;
    if (flagTrue(ud, "Necroed_Data"))
        return false;

    bool leftParty = flagTrue(ud, "CompanionLeftTheParty");
    if (flagTrue(u, "isCompanion") && flagTrue(ud, "Companion_Unlocked") && !leftParty)
        return false;
    if (pu && ReadObjField(pu, "Current_Companion") == u)
        return false;
    auto *gm = GetGameManager();
    if (gm)
    {
        if (ListContainsPtr(ReadObjField(gm, "Companions"), u) && !leftParty)
            return false;
        if (ListContainsPtr(ReadObjField(gm, "UnitsToSave"), u))
            return false;
        if (ListContainsPtr(ReadObjField(gm, "ALL_Servitors"), u))
            return false;
    }
    if (IsUnitInRadarList(pu, "Ally", u) || IsUnitInRadarList(mando, "Ally", u))
        return false;

    if (IsGameObjectActiveInHierarchy(ReadObjField(u, "Talkable_Merchant")) ||
        IsGameObjectActiveInHierarchy(ReadObjField(u, "Talkable_ExclamationMark")))
        return false;

    bool inPlayerEnemyRadar = IsUnitInRadarList(pu, "Enemy", u);
    bool inMaxEnemyRadar = IsUnitInRadarList(mando, "Enemy", u);
    bool inCombat = flagTrue(u, "InCombat");
    bool hasTalk = IsUnityTexAlive(ReadObjField(u, "Basic_Talk")) || IsUnityTexAlive(ReadObjField(u, "Extra_Talk"));

    // Fast-path 1: Treasure Droid starts with CanNotAttack=true & flees (DontBother/GaveUp/MyAI==0/team==0),
    // while friendly Tiffany_Droid has dialogue/ally/same-team guards above.
    bool isTreasureDroid = ((gm && ReadObjField(gm, "TreasureDroid") == u) || flagTrue(u, "isDroid")) &&
                           (!hasTalk || isDirectAttacker || inCombat);
    if (isTreasureDroid)
        return true;

    // Fast-path 2: Hostile Bosses must always stay targetable regardless of temporary AI/passive flags.
    int enemyClass = 0;
    ReadValField<int>(ud, "MyEnemyClass", enemyClass);
    bool isKnownBoss = (enemyClass == 2) ||
                       (gm && (ReadObjField(gm, "PlayerBossTarget") == u ||
                               ReadObjField(gm, "PlayerBossTarget_NewTemplate") == u ||
                               ListContainsPtr(ReadObjField(gm, "Must_Die_Units"), u)));
    if (isKnownBoss && (!hasTalk || isDirectAttacker || inCombat))
        return true;

    if (flagTrue(u, "isEssential"))
        return false;

    if (!isDirectAttacker &&
        (flagTrue(u, "GaveUp") || flagTrue(u, "DontBother") || flagTrue(u, "CanNotAttack")))
        return false;

    int myAi = -1;
    if (!isDirectAttacker && ReadValField<int>(u, "MyAI", myAi) && myAi == 0 /*AI.None*/)
        return false;

    if (hasTalk && !isDirectAttacker && !inCombat && !inPlayerEnemyRadar && !inMaxEnemyRadar)
        return false;

    if (auto *sl = FindSingleton("SceneLoader"))
    {
        bool isTown = flagTrue(sl, "isTown");
        bool invasion = flagTrue(sl, "Invasion_On_Going");
        if (isTown && !invasion && !isDirectAttacker)
            return false;
    }

    // Protect neutral Team == 0 units (wandering merchants, neutral NPCs/guards) unless actively hostile
    if (team == 0 && !isDirectAttacker && !inCombat && !inPlayerEnemyRadar && !inMaxEnemyRadar)
        return false;

    return true;
}

static std::vector<Il2CppObject *> FindEnemiesAround(Il2CppObject *mando, Vec2 center, float radius)
{
    std::vector<Il2CppObject *> out;
    auto *gm = GetGameManager();
    if (!gm) return out;
    int myTeam = 0;
    auto *pu = GetPlayerUnit();
    if (pu)
    {
        if (auto *pud = ReadObjField(pu, "MyUnitData"))
            ReadValField<int>(pud, "Team", myTeam);
    }
    else if (mando)
    {
        if (auto *mud = ReadObjField(mando, "MyUnitData"))
            ReadValField<int>(mud, "Team", myTeam);
    }
    void *args[3] = {&center, &radius, &myTeam};
    auto *allyList = InvokeMethod(gm, "GetAllyUnitsInThisArea", args, 3);
    auto *list = InvokeMethod(gm, "GetEnemyUnitsInThisArea", args, 3);
    if (list)
    {
        int sz = ListGetCount(list);
        for (int i = 0; i < sz; ++i)
        {
            auto *u = ListGetItem(list, i);
            if (!u) continue;
            if (!IsTrackedTestDummy(u) && allyList && ListContainsPtr(allyList, u))
                continue;
            if (IsAliveEnemyUnit(u, mando))
                out.push_back(u);
        }
    }
    auto tryAddExtraBoss = [&](Il2CppObject *bu, float pad) {
        if (!bu || !IsUnityTexAlive(bu)) return;
        if (std::find(out.begin(), out.end(), bu) != out.end()) return;
        if (!IsTrackedTestDummy(bu) && allyList && ListContainsPtr(allyList, bu)) return;
        if (!IsAliveEnemyUnit(bu, mando)) return;
        if (auto *tr = GetTransform(bu))
        {
            Vec3 ep = GetWorldPos(tr);
            if (std::hypot(ep.x - center.x, ep.y - center.y) <= radius + pad)
                out.push_back(bu);
        }
    };
    tryAddExtraBoss(ReadObjField(gm, "TreasureDroid"), 3.5f);
    tryAddExtraBoss(ReadObjField(gm, "PlayerBossTarget"), 3.5f);
    tryAddExtraBoss(ReadObjField(gm, "PlayerBossTarget_NewTemplate"), 3.5f);
    if (auto *mustDie = ReadObjField(gm, "Must_Die_Units"))
    {
        int mn = ListGetCount(mustDie);
        for (int i = 0; i < mn; ++i)
            tryAddExtraBoss(ListGetItem(mustDie, i), 3.5f);
    }
    tryAddExtraBoss(gBerserkAttacker.obj, 2.0f);
    if (mando)
        tryAddExtraBoss(ReadObjField(mando, "Current_Target"), 1.5f);
    if (pu)
        tryAddExtraBoss(ReadObjField(pu, "Current_Target"), 1.5f);

    for (const auto &td : gTestDummies)
    {
        if (!td.unit || !IsUnityTexAlive(td.unit) || !IsAliveEnemyUnit(td.unit, mando))
            continue;
        if (std::find(out.begin(), out.end(), td.unit) != out.end())
            continue;
        if (auto *tr = GetTransform(td.unit))
        {
            Vec3 ep = GetWorldPos(tr);
            if (std::hypot(ep.x - center.x, ep.y - center.y) <= radius)
                out.push_back(td.unit);
        }
    }
    return out;
}

static float GetFacingSign(Il2CppObject *mando)
{
    bool lookR = true;
    if (ReadValField<bool>(mando, "LookingRight", lookR))
        return lookR ? 1.0f : -1.0f;
    return 1.0f;
}

// ============================================================
// PlayerBonus: Cong Huong (Instant Special Attack + 50% Rage Gen for 5s)
// ============================================================
static void TriggerPlayerResonance()
{
    auto *pu = GetPlayerUnit();
    if (!pu) return;
    auto *ud = ReadObjField(pu, "MyUnitData");
    if (!ud) return;

    // 1. Instant Special Attack refill (fill player Rage to >= Current_Rage_Cost)
    float cost = 100.0f;
    ReadValField<float>(pu, "Current_Rage_Cost", cost);
    if (cost < 100.0f) cost = 100.0f;
    float curRage = 0.0f;
    ReadValField<float>(ud, "Current_Rage", curRage);
    if (curRage < cost)
        WriteValField<float>(ud, "Current_Rage", cost);
    void *grArgs[1] = {&cost};
    InvokeMethod(pu, "Generate_Rage", grArgs, 1);
    if (auto *ui = FindSingleton("UIManager"))
        InvokeMethod(ui, "UpdatePlayerRage", nullptr, 0);

    // 2. +50% Rage Generate for 5.0 seconds
    uintptr_t puPtr = reinterpret_cast<uintptr_t>(pu);
    if (!gResonanceActive || gResonancePlayerPtr != puPtr)
    {
        float origRatio = 1.0f;
        ReadValField<float>(ud, "Origin_Rage_Gen_Ratio", origRatio);
        WriteValField<float>(ud, "Origin_Rage_Gen_Ratio", origRatio + 0.50f);
        InvokeMethod(pu, "UpdateStat", nullptr, 0);
        gResonanceAppliedDelta = 0.50f;
        gResonancePlayerPtr = puPtr;
    }
    gResonanceActive = true;
    gResonanceTimer = 5.0f;
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Cong Huong activated (Special Attack refilled + 50%% Rage Gen 5s)");
}

static void TickPlayerResonance(float dt)
{
    if (!gResonanceActive) return;
    gResonanceTimer -= dt;
    if (gResonanceTimer > 0.0f) return;

    gResonanceActive = false;
    auto *pu = GetPlayerUnit();
    if (pu && reinterpret_cast<uintptr_t>(pu) == gResonancePlayerPtr)
    {
        if (auto *ud = ReadObjField(pu, "MyUnitData"))
        {
            float cur = 1.0f;
            if (ReadValField<float>(ud, "Origin_Rage_Gen_Ratio", cur))
            {
                WriteValField<float>(ud, "Origin_Rage_Gen_Ratio", std::max(0.1f, cur - gResonanceAppliedDelta));
                InvokeMethod(pu, "UpdateStat", nullptr, 0);
            }
        }
    }
    gResonanceAppliedDelta = 0.0f;
    gResonancePlayerPtr = 0;
}

// ============================================================
// Ability 1: Hap Thu Tham Lam (REAL 4 Back Tentacles Grab Enemy -> Chew with Moving Jaw -> Coil -> Swallow!)
// ============================================================
static void SetUnitSpriteRenderersSortOrder(Il2CppObject *tr, int sortLayer, int targetSortOrder)
{
    if (!tr) return;
    static Il2CppClass *sSrCls = nullptr;
    if (!sSrCls) sSrCls = Il2cpp::FindClass("UnityEngine.SpriteRenderer");
    if (sSrCls)
    {
        if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0))
        {
            if (auto *sr = GetComponentByClass(go, sSrCls))
            {
                if (sortLayer != 0)
                {
                    int lid = sortLayer;
                    void *lA[1] = {&lid};
                    InvokeMethod(sr, "set_sortingLayerID", lA, 1);
                }
                int ord = targetSortOrder;
                void *oA[1] = {&ord};
                InvokeMethod(sr, "set_sortingOrder", oA, 1);
            }
        }
    }
    int childCount = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        childCount = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < childCount; ++i)
    {
        int idx = i;
        void *a[1] = {&idx};
        if (auto *ch = InvokeMethod(tr, "GetChild", a, 1))
            SetUnitSpriteRenderersSortOrder(ch, sortLayer, targetSortOrder);
    }
}

static Il2CppObject *FindNearestAliveEnemyForManualSkill(Il2CppObject *mando, float maxRange)
{
    if (!mando) return nullptr;
    auto *mtr = GetTransform(mando);
    if (!mtr) return nullptr;
    Vec3 mp = GetWorldPos(mtr);
    auto live = FindEnemiesAround(mando, {mp.x, mp.y}, maxRange);
    Il2CppObject *best = nullptr;
    float bestDist = maxRange + 0.01f;
    auto scan = [&](const std::vector<Il2CppObject *> &vec) {
        for (auto *e : vec)
        {
            if (!IsAliveEnemyUnit(e, mando)) continue;
            auto *etr = GetTransform(e);
            if (!etr) continue;
            Vec3 ep = GetWorldPos(etr);
            float d = std::hypot(ep.x - mp.x, ep.y - mp.y);
            if (d < bestDist)
            {
                bestDist = d;
                best = e;
            }
        }
    };
    scan(live);
    if (!best) scan(gCachedNearbyEnemies);
    return best;
}

static void StartDevourTarget(Il2CppObject *mando, Il2CppObject *victim, float chewDuration)
{
    if (!mando || !victim) return;
    auto *ud = ReadObjField(victim, "MyUnitData");
    float maxHp = 0.0f;
    int cls = 0;
    ReadValField<float>(victim, "Current_Max_HP", maxHp);
    if (maxHp <= 0.0f && ud) ReadValField<float>(ud, "Origin_Max_HP", maxHp);
    if (ud) ReadValField<int>(ud, "MyEnemyClass", cls);

    // Unlock dummy anchor physics so tentacles smoothly hoist the victim into M.A.X's mouth!
    for (auto &td : gTestDummies)
        if (td.unit == victim) td.physicsUnlockTimer = chewDuration + 4.5f;

    if (victim != gSingletonAthenaUnit)
    {
        if (auto *vtr = GetTransform(victim))
            SetUnitSpriteRenderersSortOrder(vtr, gRig.sortLayer, gRig.baseOrd + 4);
    }

    gDevourActive = true;
    gDevourTimer = 0.0f;
    gDevourChewDur = std::max(0.8f, chewDuration);
    gDevourTarget = victim;
    gDevourTargetPin = Il2cpp::GC::RetainObject(victim);
    gDevourStartPos = GetWorldPos(GetTransform(victim));
    gDevourOrigScale = GetLocalScale(GetTransform(victim));
    gDevourVictimMaxHp = maxHp;
    gDevourVictimClass = cls;
    gDevourExecuted = false;
    InvokeMethod(victim, "Stop_AI", nullptr, 0);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Hap Thu Tham Lam grabbed target=%p maxHp=%.0f cls=%d chewDur=%.1fs",
                        victim, maxHp, cls, gDevourChewDur);
}

static void TryStartDevour(Il2CppObject *mando)
{
    if (gCinematicActive || gDevourActive || gDevourCooldown > 0.0f || gLoanActive || gDaiActive)
        return;
#if WS_HAS_SWITCH
    if (gPeaceActiveFlag != 0u)
        return;
#endif

    Vec3 mp = GetWorldPos(GetTransform(mando));
    Il2CppObject *best = nullptr;
    float bestDist = 7.5f;

    auto live = FindEnemiesAround(mando, {mp.x, mp.y}, 7.5f);
    auto checkVec = [&](const std::vector<Il2CppObject *> &vec) {
        for (auto *e : vec)
        {
            if (!IsAliveEnemyUnit(e, mando)) continue;
            auto *ud = ReadObjField(e, "MyUnitData");
            if (!ud) continue;
            float hp = 0.0f, maxHp = 0.0f;
            ReadValField<float>(ud, "Current_HP", hp);
            ReadValField<float>(e, "Current_Max_HP", maxHp);
            if (maxHp <= 0.0f) ReadValField<float>(ud, "Origin_Max_HP", maxHp);
            if (maxHp <= 0.0f || hp <= 0.0f) continue;
            if (hp / maxHp > 0.215f) continue;

            Vec3 ep = GetWorldPos(GetTransform(e));
            float d = std::hypot(ep.x - mp.x, ep.y - mp.y);
            if (d < bestDist)
            {
                bestDist = d;
                best = e;
            }
        }
    };
    checkVec(live);
    checkVec(gCachedNearbyEnemies);
    if (!best) return;
    StartDevourTarget(mando, best, 1.6f);
}

static void RestoreAndHideSingletonAthena(Il2CppObject *gm)
{
    if (!gSingletonAthenaUnit) return;
    Il2CppObject *athena = gSingletonAthenaUnit;
    Il2CppObject *proj = gSingletonAthenaProj;
    gSingletonAthenaUnit = nullptr;
    gSingletonAthenaProj = nullptr;

    // Restore original SpriteRenderer sorting orders/layers before hiding
    for (auto &s : gAthenaSavedSRs)
    {
        if (!s.sr || !IsUnityTexAlive(s.sr)) continue;
        int ord = s.origOrder;
        void *oA[1] = {&ord};
        InvokeMethod(s.sr, "set_sortingOrder", oA, 1);
        int lid = s.origLayerId;
        void *lA[1] = {&lid};
        InvokeMethod(s.sr, "set_sortingLayerID", lA, 1);
    }
    gAthenaSavedSRs.clear();

    if (IsUnityTexAlive(athena))
    {
        if (auto *tr = GetTransform(athena))
        {
            SetLocalScale(tr, gSingletonAthenaOrigScale);
            SetWorldPos(tr, gSingletonAthenaOrigPos);
        }
        if (auto *ud = ReadObjField(athena, "MyUnitData"))
        {
            WriteValField<int>(ud, "Team", 2);
            WriteValField<int>(ud, "Team_Stored", 2);
            WriteValField<bool>(ud, "Alive", true);
            float origHp = 1000.0f;
            if (ReadValField<float>(ud, "Origin_Max_HP", origHp) && origHp > 0.0f)
                WriteValField<float>(ud, "Current_HP", origHp);
        }
        WriteValField<bool>(athena, "Can_Not_Move", false);
    }

    if (proj && IsUnityTexAlive(proj))
    {
        if (auto *pgo = InvokeMethod(proj, "get_gameObject", nullptr, 0))
            SetActiveGO(pgo, false);
    }
    if (gm)
    {
        // Use DisableAthena directly (never UnSummonAthena + DisableAthena together, which starts a coroutine on an inactive projector!)
        InvokeMethod(gm, "DisableAthena", nullptr, 0);
    }
    else if (IsUnityTexAlive(athena))
    {
        if (auto *go = InvokeMethod(athena, "get_gameObject", nullptr, 0))
            SetActiveGO(go, false);
    }
    gSingletonAthenaPins.clear();
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Restored & hid singleton Universal_Athena cleanly");
}

static bool IsDevourTargetValid(Il2CppObject *u, Il2CppObject *mando)
{
    if (!u) return false;
    if (u == gSingletonAthenaUnit) return true;
    return IsAliveEnemyUnit(u, mando);
}

static void TickDevour(Il2CppObject *mando, float dt)
{
    if (gDevourCooldown > 0.0f)
        gDevourCooldown = std::max(0.0f, gDevourCooldown - dt);

    if (!gDevourActive && !gDevourQueue.empty())
    {
        if (gDevourQueueGapTimer > 0.0f)
        {
            gDevourQueueGapTimer = std::max(0.0f, gDevourQueueGapTimer - dt);
            return;
        }
        while (!gDevourQueue.empty())
        {
            PinnedUnit nextV = std::move(gDevourQueue.front());
            gDevourQueue.erase(gDevourQueue.begin());
            if (nextV.obj && IsDevourTargetValid(nextV.obj, mando))
            {
                StartDevourTarget(mando, nextV.obj, gDevourQueueChewDur);
                break;
            }
        }
        if (!gDevourActive) return;
    }
    if (!gDevourActive) return;

    gDevourTimer += dt;
    float facing = GetFacingSign(mando);
    Vec3 mp = GetWorldPos(GetTransform(mando));
    // Exact mouth world position straight from the attached Head transform!
    Vec3 mouthPos = gRig.headTr
        ? TransformPoint(gRig.headTr, {+0.125f, +0.005f, 0.0f})
        : Vec3{mp.x + facing * 0.45f, mp.y + 0.55f, mp.z};
    Vec3 throatPos = gRig.headTr
        ? TransformPoint(gRig.headTr, {+0.045f, -0.020f, 0.0f})
        : Vec3{mp.x + facing * 0.22f, mp.y + 0.48f, mp.z};

    bool fromBehind = ((gDevourStartPos.x - mp.x) * facing < -0.05f);
    const float tGrab = fromBehind ? 0.44f : 0.34f;
    const float tReel = tGrab + (fromBehind ? 0.68f : 0.46f);
    const float tChew = tReel + gDevourChewDur;      // 5.0s moving-jaw chew in Cinematic Showcase
    const float tCoil = tChew + 0.48f;
    const float tGulp = tCoil + 0.52f;

    // Visually aim & stretch all 4 REAL BACK TENTACLES directly to touch & reel victim's body!
    static constexpr float kRestAng[4]  = {-10.0f, +16.0f, -2.0f, -12.0f};
    static constexpr float kArtDir[4]   = {+42.0f, +148.0f, +170.0f, -157.0f};
    static constexpr float kArtLen[4]   = {0.54f, 0.58f, 0.45f, 0.54f};
    static constexpr float kFanSpread[4]= {+7.0f, +2.0f, -3.0f, -8.0f};
    static constexpr float kBaseSc[4]   = {1.06f, 1.06f, 1.06f, 1.06f};

    auto restoreTentacleLayers = [&]() {
        SetCanvasSortOrder(gRig.btCanvas[0], gRig.baseOrd - 8);
        SetCanvasSortOrder(gRig.btCanvas[1], gRig.baseOrd - 8);
        SetCanvasSortOrder(gRig.btCanvas[2], gRig.baseOrd - 7);
        SetCanvasSortOrder(gRig.btCanvas[3], gRig.baseOrd - 7);
    };

    auto aimTentaclesAtWorldTarget = [&](Vec3 targetW, float reachFrac) {
        reachFrac = std::clamp(reachFrac, 0.0f, 1.0f);
        Vec3 rSc{0.64f, 0.56f, 1.0f};
        if (gRig.rigRootTr && IsUnityTexAlive(gRig.rigRootTr))
        {
            Vec3 ls = GetLocalScale(gRig.rigRootTr);
            if (std::fabs(ls.x) > 0.1f && std::fabs(ls.y) > 0.1f)
                rSc = {std::fabs(ls.x), std::fabs(ls.y), 1.0f};
        }
        for (int i = 0; i < 4; ++i)
        {
            if (!gRig.btTr[i]) continue;
            if (gRig.btCanvas[i])
                SetCanvasSortOrder(gRig.btCanvas[i], (reachFrac > 0.08f) ? (gRig.baseOrd + 12) : (i < 2 ? gRig.baseOrd - 8 : gRig.baseOrd - 7));
            Vec3 rootW = GetWorldPos(gRig.btTr[i]);
            float dx = ((targetW.x - rootW.x) * facing) / rSc.x;
            float dy = (targetW.y - rootW.y) / rSc.y;
            float dist = std::hypot(dx, dy);
            float targetDeg = std::atan2(dy, dx) * 57.29578f;
            float wantDeg = targetDeg - kArtDir[i] + kFanSpread[i];
            float delta = wantDeg - kRestAng[i];
            while (delta > 180.0f)  delta -= 360.0f;
            while (delta < -180.0f) delta += 360.0f;
            float rot = kRestAng[i] + delta * reachFrac;
            float needSc = std::clamp((dist / kArtLen[i]) * 1.16f, 1.15f, 4.50f);
            float sc = kBaseSc[i] + (needSc - kBaseSc[i]) * reachFrac;
            SetLocalEuler(gRig.btTr[i], {0, 0, rot});
            SetLocalScale(gRig.btTr[i], {sc, sc, 1.0f});
        }
    };

    auto poseBackTentacles = [&](float ext) {
        if (ext <= 0.01f)
        {
            restoreTentacleLayers();
            for (int i = 0; i < 4; ++i)
            {
                if (!gRig.btTr[i]) continue;
                SetLocalEuler(gRig.btTr[i], {0, 0, kRestAng[i]});
                SetLocalScale(gRig.btTr[i], {kBaseSc[i], kBaseSc[i], 1.0f});
            }
            return;
        }
        aimTentaclesAtWorldTarget(mouthPos, ext * 0.72f);
    };

    // Keep victim's RB zeroed while held in tentacles/jaws so gravity never pulls it out!
    if (gDevourTarget && IsDevourTargetValid(gDevourTarget, mando))
    {
        if (auto *rb = ReadObjField(gDevourTarget, "MyRB"))
        {
            Vec2 zero{0.0f, 0.0f};
            void *vA[1] = {&zero};
            InvokeMethod(rb, "set_velocity", vA, 1);
        }
    }

    if (gDevourTimer < tGrab)
    {
        // Grab: 4 stretched back tentacles shoot out and physically touch the target's body!
        float u = gDevourTimer / tGrab;
        float reach = 1.0f - (1.0f - u) * (1.0f - u);
        Vec3 grabTarget{gDevourStartPos.x, gDevourStartPos.y + 0.24f, gDevourStartPos.z};
        if (gDevourTarget && IsDevourTargetValid(gDevourTarget, mando))
        {
            Vec3 vp = GetWorldPos(GetTransform(gDevourTarget));
            grabTarget = {vp.x, vp.y + 0.24f, vp.z};
        }
        aimTentaclesAtWorldTarget(grabTarget, reach);
        if (gRig.jawTr)
            SetLocalEuler(gRig.jawTr, {0, 0, -5.0f - 30.0f * u});
    }
    else if (gDevourTimer < tReel)
    {
        // Reel: if pulled from behind, arc high up and over M.A.X's head/shoulders directly into open jaws!
        float u = (gDevourTimer - tGrab) / (tReel - tGrab);
        float arcH = fromBehind ? 0.58f : 0.16f;
        Vec3 reelTarget{
            gDevourStartPos.x + (mouthPos.x - gDevourStartPos.x) * u,
            gDevourStartPos.y + (mouthPos.y - gDevourStartPos.y) * u + arcH * std::sin(u * 3.14159f),
            gDevourStartPos.z
        };
        if (gDevourTarget && IsDevourTargetValid(gDevourTarget, mando))
        {
            auto *etr = GetTransform(gDevourTarget);
            SetWorldPos(etr, reelTarget);
            float sc = 1.0f - 0.34f * u;
            SetLocalScale(etr, {gDevourOrigScale.x * sc, gDevourOrigScale.y * sc, gDevourOrigScale.z});
        }
        aimTentaclesAtWorldTarget({reelTarget.x, reelTarget.y + 0.20f, reelTarget.z}, 1.0f - 0.18f * u);
        if (gRig.headTr)
        {
            SetLocalEuler(gRig.headTr, {0, 0, +16.0f + 10.0f * u});
            SetLocalScale(gRig.headTr, {0.92f + 0.12f * u, 0.92f + 0.12f * u, 1.0f});
        }
        if (gRig.jawTr)
        {
            SetLocalEuler(gRig.jawTr, {0, 0, -35.0f - 5.0f * u});
            SetLocalScale(gRig.jawTr, {1.02f, 1.02f, 1.0f});
        }
    }
    else if (gDevourTimer < tChew)
    {
        // STEP 1 — CAN NAT / NHAI (Moving-Jaw Chew for full 5.0s in Showcase!):
        // Rhythmic heavy chomping (~2.2 chews/sec): JawLower opens to -36 deg & crunches shut to +8 deg
        // while masseter jaw muscles visibly bulge & flex on every bite + BiteBurst crunch FX!
        float chewT = gDevourTimer - tReel;
        float u = chewT / std::max(0.1f, gDevourChewDur);
        float phase = chewT * 2.2f * 6.283185f; // ~11 heavy chomps over 5.0 seconds!
        float rawSin = std::sin(phase);
        // openAmt: 0 = clamped hard shut, 1 = wide open
        float openAmt = 0.5f * (1.0f + rawSin);
        // clench: spikes sharply to 1.0 at the moment teeth clamp shut!
        float clench = std::pow(1.0f - openAmt, 2.0f);

        poseBackTentacles(0.72f * (1.0f - 0.40f * u) + 0.08f * clench);

        // Articulated lower jaw angle + bulging masseter muscle squash/stretch!
        if (gRig.jawTr)
        {
            float jawRot = +8.0f - 44.0f * openAmt; // +8 deg hard crunch <-> -36 deg wide open!
            float jawSx  = 0.98f + 0.18f * clench;  // Jaw muscle visibly swells when biting down!
            float jawSy  = 0.98f + 0.14f * clench;
            SetLocalEuler(gRig.jawTr, {0, 0, jawRot});
            SetLocalScale(gRig.jawTr, {jawSx, jawSy, 1.0f});
        }
        // Subtle head & neck recoil matching every bite (stays 100% locked onto Body!)
        if (gRig.headTr)
        {
            SetLocalEuler(gRig.headTr, {0, 0, +16.0f + 8.0f * openAmt - 6.0f * clench});
            SetLocalScale(gRig.headTr, {1.02f + 0.07f * clench, 1.02f - 0.05f * clench, 1.0f});
        }
        if (gRig.tongueTr)
        {
            SetLocalEuler(gRig.tongueTr, {0, 0, -10.0f + 22.0f * rawSin});
            SetLocalScale(gRig.tongueTr, {0.75f + 0.30f * openAmt, 1.02f, 1.0f});
        }
        if (gRig.biteBurstGo && gRig.biteBurstTr)
        {
            bool showBurst = (clench > 0.35f);
            SetActiveGO(gRig.biteBurstGo, showBurst);
            if (showBurst)
            {
                float bsc = 0.75f + 0.55f * clench;
                SetLocalScale(gRig.biteBurstTr, {bsc, bsc, 1.0f});
                SetLocalEuler(gRig.biteBurstTr, {0, 0, chewT * 210.0f});
            }
        }
        // Victim visibly shudders & squashes inside the chewing jaws!
        if (gDevourTarget && IsDevourTargetValid(gDevourTarget, mando))
        {
            auto *etr = GetTransform(gDevourTarget);
            Vec3 jitter{mouthPos.x + facing * (0.03f * openAmt), mouthPos.y - 0.03f * clench, mouthPos.z};
            SetWorldPos(etr, jitter);
            float baseSc = std::max(0.40f, 0.66f - 0.26f * u);
            float squashY = baseSc * (1.0f - 0.30f * clench);
            float stretchX = baseSc * (1.0f + 0.18f * clench);
            SetLocalScale(etr, {gDevourOrigScale.x * stretchX, gDevourOrigScale.y * squashY, gDevourOrigScale.z});
        }
    }
    else if (gDevourTimer < tCoil)
    {
        // STEP 2 — CUON LUOI (Tongue Coil & Wrap): tongue whips out, wraps & pulls crushed prey deep into throat!
        float u = (gDevourTimer - tChew) / (tCoil - tChew);
        poseBackTentacles(0.42f * (1.0f - u));
        if (gRig.biteBurstGo) SetActiveGO(gRig.biteBurstGo, false);
        if (gRig.headTr)
        {
            SetLocalEuler(gRig.headTr, {0, 0, +16.0f + 12.0f * (1.0f - u)});
            SetLocalScale(gRig.headTr, {1.00f, 1.00f, 1.0f});
        }
        if (gRig.jawTr)
        {
            SetLocalEuler(gRig.jawTr, {0, 0, -28.0f + 22.0f * u});
            SetLocalScale(gRig.jawTr, {0.98f, 0.98f, 1.0f});
        }
        if (gRig.tongueTr)
        {
            float tRot = (u < 0.4f) ? (+42.0f * (u / 0.4f)) : (+42.0f - 90.0f * ((u - 0.4f) / 0.6f));
            float tSx  = (u < 0.4f) ? (1.00f + 0.54f * (u / 0.4f)) : (1.54f - 1.15f * ((u - 0.4f) / 0.6f));
            SetLocalEuler(gRig.tongueTr, {0, 0, tRot});
            SetLocalScale(gRig.tongueTr, {std::max(0.35f, tSx), 1.08f, 1.0f});
        }
        if (gDevourTarget && IsDevourTargetValid(gDevourTarget, mando))
        {
            auto *etr = GetTransform(gDevourTarget);
            SetWorldPos(etr, {mouthPos.x + (throatPos.x - mouthPos.x) * u, mouthPos.y + (throatPos.y - mouthPos.y) * u, mouthPos.z});
            float sc = std::max(0.06f, 0.40f * (1.0f - u));
            SetLocalScale(etr, {gDevourOrigScale.x * sc, gDevourOrigScale.y * sc, gDevourOrigScale.z});
        }
    }
    else if (gDevourTimer < tGulp)
    {
        // STEP 3 — NUOT CHUNG (Swallow / Gulp): jaw clamps shut, head tilts back gulping, torso swells + absorb stats!
        float u = (gDevourTimer - tCoil) / (tGulp - tCoil);
        poseBackTentacles(0.0f);
        float gulp = std::sin(u * 3.14159f);
        if (gRig.headTr)
        {
            SetLocalEuler(gRig.headTr, {0, 0, +16.0f + 16.0f * gulp});
            SetLocalScale(gRig.headTr, {0.92f + 0.08f * gulp, 0.92f + 0.08f * gulp, 1.0f});
        }
        if (gRig.jawTr)
        {
            SetLocalEuler(gRig.jawTr, {0, 0, +4.0f * gulp - 5.0f * (1.0f - gulp)});
            SetLocalScale(gRig.jawTr, {0.98f + 0.10f * gulp, 0.98f, 1.0f});
        }
        if (gRig.bodyTr)
        {
            SetLocalScale(gRig.bodyTr, {1.05f + 0.20f * gulp, 1.04f + 0.14f * gulp, 1.0f});
        }
        if (gRig.tongueTr)
        {
            SetLocalEuler(gRig.tongueTr, {0, 0, -8.0f});
            SetLocalScale(gRig.tongueTr, {0.45f + 0.53f * u, 0.98f, 1.0f});
        }

        if (!gDevourExecuted)
        {
            gDevourExecuted = true;
            if (gDevourTarget)
            {
                if (gDevourTarget == gSingletonAthenaUnit)
                {
                    // Cleanly swallow & unsummon singleton Universal_Athena (NEVER break story quest state!)
                    RestoreAndHideSingletonAthena(GetGameManager());
                }
                else
                {
                    if (auto *etr = GetTransform(gDevourTarget))
                        SetLocalScale(etr, gDevourOrigScale);

                    auto *gmExec = GetGameManager();
                    bool prevDispDmg = true;
                    if (gmExec)
                    {
                        ReadValField<bool>(gmExec, "Display_DMG", prevDispDmg);
                        WriteValField<bool>(gmExec, "Display_DMG", false);
                    }

                    WriteValField<bool>(gDevourTarget, "TakeNODamage", false);
                    WriteValField<bool>(gDevourTarget, "isGhost", false);
                    WriteValField<bool>(gDevourTarget, "isDummy", false);

                    auto *vud = ReadObjField(gDevourTarget, "MyUnitData");
                    if (vud)
                        WriteValField<float>(vud, "Current_HP", 0.0f);

                    if (auto *tCls = Il2cpp::GetObjectClass(gDevourTarget))
                    {
                        if (auto *dc = FindMethodNG(tCls, "DeathCheck", 5))
                        {
                            Vec2 fromP{mp.x, mp.y};
                            int ds = 6;
                            int mst = 0;
                            Il2CppObject *wepData = nullptr;
                            void *dcArgs[5] = {mando, &fromP, &ds, &mst, wepData};
                            Il2CppException *dexc = nullptr;
                            Il2cpp::RuntimeInvoke(dc, gDevourTarget, dcArgs, &dexc);
                        }
                    }

                    bool stillAlive = true;
                    if (!IsUnityTexAlive(gDevourTarget))
                    {
                        stillAlive = false;
                    }
                    else
                    {
                        bool aFlag = false;
                        float rHp = 0.0f;
                        int st = 0;
                        if (vud)
                        {
                            ReadValField<bool>(vud, "Alive", aFlag);
                            ReadValField<float>(vud, "Current_HP", rHp);
                        }
                        ReadValField<int>(gDevourTarget, "CurrentState", st);
                        stillAlive = (aFlag && rHp > 0.0f && st != 6);
                    }
                    if (stillAlive && IsUnityTexAlive(gDevourTarget))
                    {
                        DealTrueDamage(gDevourTarget, std::max(9999999.0f, gDevourVictimMaxHp * 20.0f), mando, 6);
                        InvokeMethod(gDevourTarget, "MakeItDead", nullptr, 0);
                    }

                    if (gmExec)
                        WriteValField<bool>(gmExec, "Display_DMG", prevDispDmg);
                }
            }
            // Absorb victim MaxHP + Evolution Points (Normal=1, Elite=5, Boss=10)
            gSave.devouredMaxHp += gDevourVictimMaxHp;
            int pts = (gDevourVictimClass == 2) ? 10 : ((gDevourVictimClass == 1) ? 5 : 1);
            int prevEvoLv = gSave.evoLevel;
            gSave.evoPoints += pts;
            while (gSave.evoPoints >= 100)
            {
                gSave.evoPoints -= 100;
                gSave.evoLevel += 1;
            }
            if ((gSave.evoLevel / 10) > (prevEvoLv / 10))
            {
                std::lock_guard<std::mutex> lk(gMutMtx);
                SyncMutationSnapshotLocked();
            }
            SavePersist();
            bool isPlayerFused = (mando == GetPlayerUnit());
            float addedMaxHp = std::max(0.0f, gDevourVictimMaxHp);
            float preHp = 0.0f;
            Il2CppObject *mud = ReadObjField(mando, "MyUnitData");
            if (mud)
                ReadValField<float>(mud, "Current_HP", preHp);

            if (isPlayerFused)
            {
                if (mud)
                {
                    WriteValField<float>(mud, "Origin_Max_HP", GetTargetMaxHp());
                    WriteStrField(mud, "UnitName", BuildDisplayNameRich());
                    WriteValField<bool>(mud, "UnitNameAlreadySet", true);
                }
                InvokeMethod(mando, "UpdateStat", nullptr, 0);
                if (gPMaxUnit && IsUnityTexAlive(gPMaxUnit))
                    ApplyStatsAndName(gPMaxUnit, false);
            }
            else
            {
                ApplyStatsAndName(mando, false);
            }

            float totalMaxHp = GetTargetMaxHp();
            ReadValField<float>(mando, "Current_Max_HP", totalMaxHp);
            if (totalMaxHp < GetTargetMaxHp())
                totalMaxHp = GetTargetMaxHp();
            float healPct = isPlayerFused ? 0.25f : 0.01f;
            float healAmt = std::max(1.0f, totalMaxHp * healPct) + (isPlayerFused ? addedMaxHp : 0.0f);
            void *hArgs[2] = {&healAmt, mando};
            InvokeMethod(mando, "TakeHeal", hArgs, 2);

            if (mud)
            {
                float postHp = 0.0f;
                ReadValField<float>(mud, "Current_HP", postHp);
                float wantHp = std::min(totalMaxHp, std::max(0.0f, preHp) + healAmt);
                if (postHp + 0.5f < wantHp)
                    WriteValField<float>(mud, "Current_HP", wantHp);
            }
            if (isPlayerFused)
            {
                if (auto *ui = FindSingleton("UIManager"))
                    InvokeMethod(ui, "Update_Players_HP", nullptr, 0);
                if (gOnFusionDevourSyncCb)
                    gOnFusionDevourSyncCb(mando, addedMaxHp, healAmt);
            }
            else
            {
                InvokeMethod(mando, "UpdateAllyHPBar", nullptr, 0);
            }

            // Spawn bright green +HP (and cyan +MAX HP) cleanly in native FloatingTextManager (fallback WorldFloatText)
            Vec3 popPos{mp.x, mp.y + 0.36f, mp.z};
            if (auto *midTr = ReadObjField(mando, "MidPoint"); midTr && IsUnityTexAlive(midTr))
            {
                Vec3 midP = GetWorldPos(midTr);
                popPos = {midP.x, midP.y + 0.16f, midP.z};
            }
            std::string healTxt = "+" + FormatCompactNumber(healAmt) + " HP";
            UColor healCol{0.22f, 1.00f, 0.35f, 1.0f};
            if (!SpawnNativeFloatingText(healTxt, popPos, healCol, 1.35f, 7))
                SpawnWorldFloatText(healTxt, {mp.x, mp.y + 1.42f, mp.z}, healCol, 1.25f, 1.35f, 0.85f, -0.14f);

            if (addedMaxHp > 0.5f)
            {
                std::string maxTxt = "+" + FormatCompactNumber(addedMaxHp) + " MAX HP";
                UColor maxCol{0.35f, 1.00f, 0.90f, 1.0f};
                if (!SpawnNativeFloatingText(maxTxt, {popPos.x, popPos.y + 0.18f, popPos.z}, maxCol, 1.20f, 7))
                    SpawnWorldFloatText(maxTxt, {mp.x, mp.y + 1.74f, mp.z}, maxCol, 1.20f, 1.45f, 0.90f, +0.16f);
            }
            SpawnEvoGainPopup(mando, pts, prevEvoLv, gSave.evoLevel, 0.36f);

            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: 3-Step Moving-Jaw Devour complete! +%.0f MaxHP (Target=%.0f), Heal=%.0f, +%d Evo -> %d/100 (Lv +%d)",
                                addedMaxHp, totalMaxHp, healAmt, pts, gSave.evoPoints, gSave.evoLevel);
        }
    }
    else
    {
        if (gDevourTarget && !gDevourExecuted && IsUnityTexAlive(gDevourTarget))
        {
            bool isDummy = false;
            for (const auto &td : gTestDummies)
                if (td.unit == gDevourTarget) { isDummy = true; break; }
            if (!isDummy)
            {
                WriteValField<bool>(gDevourTarget, "Can_Not_Move", false);
                InvokeMethod(gDevourTarget, "Reboot_AI", nullptr, 0);
            }
        }
        restoreTentacleLayers();
        for (int i = 0; i < 4; ++i)
        {
            if (!gRig.btTr[i]) continue;
            SetLocalEuler(gRig.btTr[i], {0, 0, kRestAng[i]});
            SetLocalScale(gRig.btTr[i], {kBaseSc[i], kBaseSc[i], 1.0f});
        }
        if (gRig.biteBurstGo) SetActiveGO(gRig.biteBurstGo, false);
        if (gRig.headTr) { SetLocalEuler(gRig.headTr, {0, 0, +16.0f}); SetLocalScale(gRig.headTr, {0.92f, 0.92f, 1.0f}); }
        if (gRig.jawTr)  { SetLocalEuler(gRig.jawTr,  {0, 0, -5.0f});  SetLocalScale(gRig.jawTr,  {0.98f, 0.98f, 1.0f}); }
        if (gRig.bodyTr) { SetLocalScale(gRig.bodyTr, {1.05f, 1.04f, 1.0f}); }
        if (gRig.tongueTr) { SetLocalScale(gRig.tongueTr, {0.98f, 0.98f, 1.0f}); }
        gDevourActive = false;
        gDevourTarget = nullptr;
        gDevourTargetPin.reset();
        if (!gDevourQueue.empty())
        {
            gDevourQueueGapTimer = 0.45f;
            gDevourCooldown = 0.0f;
        }
        else
        {
            gDevourCooldown = 5.0f; // 5-second devour cooldown
        }
    }
}

// ============================================================
// Ability 4: Abyssal Roar ("Tieng Gam" — replaces Mando's Ram/Charge!)
// Custom Roar MP3 SFX + Gentle Ground Shake + Expanding Sonic Shockwave Rings + 5s Fear & Immobilize!
// ============================================================
static void PlayRoarAudioAndShake(Il2CppObject *mando)
{
    Vec3 mp = GetWorldPos(GetTransform(mando));
    // 1. Play user's custom monster roar MP3 via Android MediaPlayer (fallback to SoundManager if JNI fails)
    bool playedCustom = PlayCustomRoarAudio();
    if (!playedCustom)
    {
        if (auto *sm = FindSingleton("SoundManager"))
        {
            Il2CppObject *clip = ReadObjField(sm, "Nemesis_Transformed");
            if (!clip) clip = ReadObjField(sm, "Screech");
            if (!clip) clip = ReadObjField(sm, "ScarySound");
            if (!clip) clip = ReadObjField(sm, "Mutate");
            if (clip)
            {
                Vec2 pos2{mp.x, mp.y};
                float mult = 1.45f;
                void *pArgs[3] = {clip, &pos2, &mult};
                if (auto *m = FindMethodNG(Il2cpp::GetObjectClass(sm), "PlayThis", 3))
                {
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvoke(m, sm, pArgs, &exc);
                }
            }
        }
    }
    // 2. Gentle grounded camera shake (reduced power=0.48 so screen never feels dizzying)
    if (auto *cam = FindSingleton("CameraManager"))
    {
        float dur = 1.60f;
        float power = 0.48f;
        void *sArgs[2] = {&dur, &power};
        InvokeMethod(cam, "Main_CamShake_NOCD", sArgs, 2);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: PlayRoarAudioAndShake customSfx=%d shake=(1.60s, 0.48)",
                        playedCustom ? 1 : 0);
}

static void TickFearedEnemies(float dt)
{
    if (gFearedEnemies.empty()) return;
    for (auto it = gFearedEnemies.begin(); it != gFearedEnemies.end(); )
    {
        it->timer -= dt;
        auto *e = it->unit;
        bool isDummy = false;
        for (const auto &td : gTestDummies)
            if (td.unit == e) { isDummy = true; break; }

        if (!e || !IsUnityTexAlive(e) || it->timer <= 0.0f)
        {
            if (e && !isDummy && IsUnityTexAlive(e))
            {
                WriteValField<bool>(e, "Can_Not_Move", false);
                if (!InvokeMethod(e, "Reboot_AI", nullptr, 0))
                    InvokeMethod(e, "Start_AI", nullptr, 0);
            }
            it = gFearedEnemies.erase(it);
            continue;
        }
        // Keep feared enemy completely immobilized in terror!
        WriteValField<bool>(e, "Can_Not_Move", true);
        InvokeMethod(e, "Stop_AI", nullptr, 0);
        if (auto *rb = ReadObjField(e, "MyRB"))
        {
            Vec2 zero{0.0f, 0.0f};
            void *vA[1] = {&zero};
            InvokeMethod(rb, "set_velocity", vA, 1);
        }
        ++it;
    }
}

static void StartAbyssalRoar(Il2CppObject *mando)
{
    gRoarActive = true;
    gRoarTimer = 0.0f;
    gRoarHitDone = false;
    if (gRig.roarWaveGo) SetActiveGO(gRig.roarWaveGo, false);
    for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
    {
        if (gRig.sonicRingGo[i]) SetActiveGO(gRig.sonicRingGo[i], false);
    }
    PlayRoarAudioAndShake(mando);
}

static void TickAbyssalRoar(Il2CppObject *mando, float dt)
{
    TickFearedEnemies(dt);
    if (gRoarCooldown > 0.0f)
        gRoarCooldown = std::max(0.0f, gRoarCooldown - dt);

    // Track cumulative HP lost by companion Project M.A.X for passive auto-roar (skipped during manual Player Fusion)
    auto *ud = (!gFusionModeActive && mando != GetPlayerUnit()) ? ReadObjField(mando, "MyUnitData") : nullptr;
    if (ud)
    {
        float curHp = 0.0f, maxHp = 0.0f;
        ReadValField<float>(ud, "Current_HP", curHp);
        ReadValField<float>(mando, "Current_Max_HP", maxHp);
        if (maxHp <= 0.0f) maxHp = GetTargetMaxHp();

        if (gLastMandoHp >= 0.0f && curHp < gLastMandoHp)
            gRoarHpLostAccum += (gLastMandoHp - curHp);
        gLastMandoHp = curHp;

        float thresh = maxHp * 0.10f;
        if (thresh > 1.0f && gRoarHpLostAccum >= thresh && !gRoarActive && gRoarCooldown <= 0.0f &&
            !gDevourActive && !gCinematicActive && !gCachedNearbyEnemies.empty())
        {
            gRoarHpLostAccum = std::max(0.0f, gRoarHpLostAccum - thresh);
            if (gRoarHpLostAccum > thresh * 2.0f) gRoarHpLostAccum = thresh;
            StartAbyssalRoar(mando);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Abyssal Roar triggered (10%% MaxHP lost)");
        }
    }

    if (!gRoarActive) return;
    gRoarTimer += dt;
    constexpr float kRoarDur = 3.00f; // 3 full seconds of sonic-wave roar!

    if (gRoarTimer < kRoarDur)
    {
        float u = gRoarTimer / kRoarDur;
        // Fast open -> sustained wide roaring tremor -> smooth close!
        float env = (u < 0.12f) ? (u / 0.12f) : ((u > 0.85f) ? ((1.0f - u) / 0.15f) : 1.0f);
        float tremor = 0.08f * std::sin(gRoarTimer * 36.0f);
        float burst = std::clamp(env + tremor * env, 0.0f, 1.15f);
        // Open articulated lower jaw WIDE, tilt head back roaring fiercely, flare all 4 back tentacles
        if (gRig.headTr)
        {
            SetLocalEuler(gRig.headTr, {0, 0, +16.0f + 16.0f * burst});
            SetLocalScale(gRig.headTr, {0.92f + 0.16f * burst, 0.92f + 0.18f * burst, 1.0f});
        }
        if (gRig.jawTr)
        {
            SetLocalEuler(gRig.jawTr, {0, 0, -5.0f - 36.0f * burst});
            SetLocalScale(gRig.jawTr, {0.98f + 0.12f * burst, 0.98f + 0.10f * burst, 1.0f});
        }
        if (gRig.tongueTr)
        {
            SetLocalEuler(gRig.tongueTr, {0, 0, 26.0f * std::sin(gRoarTimer * 38.0f)});
            SetLocalScale(gRig.tongueTr, {1.15f + 0.20f * burst, 1.10f, 1.0f});
        }
        if (gRig.btTr[0]) SetLocalEuler(gRig.btTr[0], {0, 0, -6.0f + 24.0f * burst});
        if (gRig.btTr[1]) SetLocalEuler(gRig.btTr[1], {0, 0, +8.0f + 28.0f * burst});
        if (gRig.btTr[2]) SetLocalEuler(gRig.btTr[2], {0, 0, -4.0f - 20.0f * burst});
        if (gRig.btTr[3]) SetLocalEuler(gRig.btTr[3], {0, 0, +6.0f - 24.0f * burst});

        // Animate 4 staggered expanding sonic shockwave rings radiating outward from mouth!
        static constexpr float kRingLags[RigRefs::kSonicRingCount] = {0.04f, 0.52f, 1.04f, 1.56f};
        static constexpr float kRingLife = 1.25f;
        for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
        {
            if (!gRig.sonicRingGo[i] || !gRig.sonicRingTr[i]) continue;
            float age = gRoarTimer - kRingLags[i];
            if (age >= 0.0f && age < kRingLife)
            {
                SetActiveGO(gRig.sonicRingGo[i], true);
                float ru = age / kRingLife;
                float ease = 1.0f - (1.0f - ru) * (1.0f - ru);
                float sc = 0.48f + 4.90f * ease;
                SetLocalPos(gRig.sonicRingTr[i], {+0.25f + 0.36f * ease, +0.20f, 0.0f});
                SetLocalScale(gRig.sonicRingTr[i], {sc, sc * 0.92f, 1.0f});
                SetLocalEuler(gRig.sonicRingTr[i], {0, 0, (i % 2 == 0) ? (8.0f * ease) : (-8.0f * ease)});
                if (gRig.sonicRingRaw[i])
                {
                    float alpha = (ru < 0.12f)
                        ? (ru / 0.12f) * 0.88f
                        : std::pow(std::max(0.0f, 1.0f - (ru - 0.12f) / 0.88f), 1.25f) * 0.88f;
                    UColor c{0.92f, 0.97f, 1.00f, alpha};
                    void *ca[1] = {&c};
                    InvokeMethod(gRig.sonicRingRaw[i], "set_color", ca, 1);
                }
            }
            else
            {
                SetActiveGO(gRig.sonicRingGo[i], false);
            }
        }

        // Inflict 5.0s Fear + Immobilize + True DMG to all enemies in front!
        if (!gRoarHitDone && gRoarTimer >= 0.25f)
        {
            gRoarHitDone = true;
            Vec3 mp = GetWorldPos(GetTransform(mando));
            float dir = GetFacingSign(mando);
            float dmg = GetEffectiveMaxTrueDmg(mando, 6);
            auto *bm = FindSingleton("BuffManager");
            Il2CppObject *fearBuff = bm ? ReadObjField(bm, "Fear_5_Unresistable") : nullptr;
            if (!fearBuff && bm) fearBuff = ReadObjField(bm, "Fear_5");
            if (!fearBuff && bm) fearBuff = ReadObjField(bm, "Fear_3_Unresistable");
            Il2CppObject *stunBuff = bm ? ReadObjField(bm, "Stun_6") : nullptr;
            if (!stunBuff && bm) stunBuff = ReadObjField(bm, "Stun_4");
            if (!stunBuff && bm) stunBuff = ReadObjField(bm, "FullyRooted");

            auto enemies = FindEnemiesAround(mando, {mp.x + dir * 2.8f, mp.y}, 6.8f);
            for (auto *e : enemies)
            {
                if (fearBuff)
                {
                    void *bArgs[2] = {fearBuff, mando};
                    InvokeMethod(e, "AddBuff", bArgs, 2);
                }
                if (stunBuff)
                {
                    void *bArgs[2] = {stunBuff, mando};
                    InvokeMethod(e, "AddBuff", bArgs, 2);
                }
                // Enforce 5.0s Fear & Immobilize directly as well!
                WriteValField<bool>(e, "Can_Not_Move", true);
                InvokeMethod(e, "Stop_AI", nullptr, 0);
                if (auto *rb = ReadObjField(e, "MyRB"))
                {
                    Vec2 zero{0.0f, 0.0f};
                    void *vA[1] = {&zero};
                    InvokeMethod(rb, "set_velocity", vA, 1);
                }
                bool updated = false;
                for (auto &fe : gFearedEnemies)
                {
                    if (fe.unit == e) { fe.timer = 5.0f; updated = true; break; }
                }
                if (!updated)
                    gFearedEnemies.push_back({e, 5.0f, Il2cpp::GC::RetainObject(e)});

                DealTrueDamage(e, dmg, mando, 6);
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Abyssal Roar (3.0s) hit=%zu (SonicWaves + CustomSFX + Fear 5.0s)", enemies.size());
        }
    }
    else
    {
        gRoarActive = false;
        gRoarCooldown = 0.8f;
        if (gRig.roarWaveGo) SetActiveGO(gRig.roarWaveGo, false);
        for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
        {
            if (gRig.sonicRingGo[i]) SetActiveGO(gRig.sonicRingGo[i], false);
        }
        if (gRig.headTr) { SetLocalEuler(gRig.headTr, {0, 0, +16.0f}); SetLocalScale(gRig.headTr, {0.92f, 0.92f, 1.0f}); }
        if (gRig.jawTr)  { SetLocalEuler(gRig.jawTr,  {0, 0, -5.0f});  SetLocalScale(gRig.jawTr,  {0.98f, 0.98f, 1.0f}); }
        if (gRig.tongueTr) { SetLocalScale(gRig.tongueTr, {0.98f, 0.98f, 1.0f}); }
    }
}

// ============================================================
// Ability 2: Loan Dao Tram (20 Kills -> 3 Diagonal Black-Claw Swipes + Claw Waves + Real Bleed FX)
// Left Venom Claw executes 3 diagonal rakes (\ -> / -> \) while Right Blade remains calmly ready.
// ============================================================
static float gSlashWaveMaxDist = 2.15f;
static Vec3 gSlashWaveWorldPos = {0, 0, 0};

static std::string ToLowerAsciiStr(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static bool IsRobotTarget(Il2CppObject *enemy)
{
    if (!enemy) return false;
    bool b = false;
    if (ReadValField<bool>(enemy, "isRobot", b) && b) return true;
    if (ReadValField<bool>(enemy, "IsRobot", b) && b) return true;
    if (ReadValField<bool>(enemy, "isDroid", b) && b) return true;
    if (auto *ud = ReadObjField(enemy, "MyUnitData"))
    {
        if (ReadValField<bool>(ud, "isRobot", b) && b) return true;
        if (ReadValField<bool>(ud, "IsRobot", b) && b) return true;
        std::string nm = ToLowerAsciiStr(ReadStrField(ud, "UnitName") + " " + ReadStrField(ud, "Unique_ID"));
        if (nm.find("robot") != std::string::npos || nm.find("turret") != std::string::npos ||
            nm.find("drone") != std::string::npos || nm.find("warmachine") != std::string::npos ||
            nm.find("android") != std::string::npos || nm.find("sentry") != std::string::npos ||
            nm.find("mech") != std::string::npos)
            return true;
    }
    return false;
}

static bool IsBugTarget(Il2CppObject *enemy)
{
    if (!enemy) return false;
    if (auto *ud = ReadObjField(enemy, "MyUnitData"))
    {
        std::string nm = ToLowerAsciiStr(ReadStrField(ud, "UnitName") + " " + ReadStrField(ud, "Unique_ID") + " " + ReadUnityObjectName(enemy));
        if (nm.find("roach") != std::string::npos || nm.find("scorpion") != std::string::npos ||
            nm.find("spider") != std::string::npos || nm.find("bug") != std::string::npos ||
            nm.find("insect") != std::string::npos || nm.find("beetle") != std::string::npos ||
            nm.find("mantis") != std::string::npos || nm.find("wasp") != std::string::npos ||
            nm.find("larva") != std::string::npos || nm.find("ant") != std::string::npos)
            return true;
    }
    return false;
}

static void ApplyNativeBleedDebuff(Il2CppObject *enemy, Il2CppObject *mando)
{
    if (!enemy || IsRobotTarget(enemy)) return;
    if (auto *bm = FindSingleton("BuffManager"))
    {
        Il2CppObject *bleedBuff = ReadObjField(bm, "Basic_Bleeding");
        if (!bleedBuff) bleedBuff = ReadObjField(bm, "Bleed2");
        if (bleedBuff)
        {
            void *bArgs[2] = {bleedBuff, mando};
            InvokeMethod(enemy, "AddBuff", bArgs, 2);
        }
    }
}

static void SpawnBleedFxOnEnemy(Il2CppObject *enemy, Il2CppObject *mando, int slashIdx = 0)
{
    if (!enemy || !IsUnityTexAlive(enemy) || IsRobotTarget(enemy) || !gTex.bleedWound || !gTex.bleedSplatter)
        return;

    ApplyNativeBleedDebuff(enemy, mando);
    if (!IsUnityTexAlive(enemy))
        return;

    int sortLayer = 0;
    if (auto *bodySR = (gRig.unit && IsUnityTexAlive(gRig.unit)) ? ReadObjField(gRig.unit, "BodySR") : nullptr;
        bodySR && IsUnityTexAlive(bodySR))
    {
        if (auto *r = InvokeMethod(bodySR, "get_sortingLayerID", nullptr, 0))
            sortLayer = Il2cpp::GetUnboxedValue<int>(r);
    }
    EnsureBleedPool(sortLayer);

    auto *eTr = GetTransform(enemy);
    if (!eTr || !IsUnityTexAlive(eTr))
        return;
    Vec3 ep = GetWorldPos(eTr);
    float yOff = 0.22f;
    if (auto *col = ReadObjField(enemy, "CurrentMyCol"); col && IsUnityTexAlive(col))
    {
        if (auto *r = InvokeMethod(col, "get_bounds", nullptr, 0))
        {
            UBounds b = Il2cpp::GetUnboxedValue<UBounds>(r);
            if (b.extents.y > 0.05f && std::isfinite(b.center.y))
                yOff = std::clamp(b.center.y - ep.y, 0.12f, 0.65f);
        }
    }
    bool isBug = IsBugTarget(enemy);
    float burstAng = (slashIdx == 0) ? -22.0f : ((slashIdx == 1) ? +26.0f : 12.0f);

    int chosenIdx = -1;
    int firstFree = -1;
    int oldestIdx = 0;
    float maxAge = -1.0f;
    for (int i = 0; i < kBleedPoolSize; ++i)
    {
        if (gBleedPool[i].active && gBleedPool[i].target == enemy)
        {
            chosenIdx = i;
            break;
        }
        if (!gBleedPool[i].active && firstFree < 0)
            firstFree = i;
        if (gBleedPool[i].timer > maxAge)
        {
            maxAge = gBleedPool[i].timer;
            oldestIdx = i;
        }
    }
    if (chosenIdx < 0)
        chosenIdx = (firstFree >= 0) ? firstFree : oldestIdx;

    BleedFxEntry &e = gBleedPool[chosenIdx];
    if (!e.rootGo || !e.rootTr || !IsUnityTexAlive(e.rootGo) || !IsUnityTexAlive(e.rootTr))
        return;

    e.active = true;
    e.target = enemy;
    e.targetPin = Il2cpp::GC::RetainObject(enemy);
    e.lastPos = ep;
    e.yOffset = yOff;
    e.timer = 0.0f;
    e.burstAge = 0.0f;
    e.duration = 3.20f;
    e.isBug = isBug;
    e.burstRot = burstAng;

    SetWorldPos(e.rootTr, {ep.x, ep.y + yOff, ep.z});
    if (e.burstRaw && e.burstTr)
    {
        Il2CppObject *bTex = isBug ? gTex.bleedSplatter : (gTex.bleedThorn ? gTex.bleedThorn : gTex.bleedSplatter);
        int bw = isBug ? kPMax_BleedSplatter.w : kPMax_BleedThorn.w;
        int bh = isBug ? kPMax_BleedSplatter.h : kPMax_BleedThorn.h;
        if (bTex)
        {
            void *txA[1] = {bTex};
            InvokeMethod(e.burstRaw, "set_texture", txA, 1);
        }
        Vec2 sz{static_cast<float>(bw) * 0.01f, static_cast<float>(bh) * 0.01f};
        void *szA[1] = {&sz};
        InvokeMethod(e.burstTr, "set_sizeDelta", szA, 1);
    }
    SetActiveGO(e.rootGo, true);
}

static void TickBleedFx(float dt)
{
    static constexpr float kVx[3] = {-0.55f, +0.58f, +0.18f};
    static constexpr float kVy[3] = {+0.78f, +0.85f, +1.05f};

    for (int i = 0; i < kBleedPoolSize; ++i)
    {
        BleedFxEntry &it = gBleedPool[i];
        if (!it.active) continue;

        it.timer += dt;
        it.burstAge += dt;
        if (it.timer >= it.duration || !it.rootGo || !it.rootTr ||
            !IsUnityTexAlive(it.rootGo) || !IsUnityTexAlive(it.rootTr))
        {
            it.active = false;
            it.target = nullptr;
            it.targetPin.reset();
            if (it.rootGo && IsUnityTexAlive(it.rootGo))
                SetActiveGO(it.rootGo, false);
            continue;
        }
        // Periodic DOT bleed burst every 0.85s (matching Wasteland Story FX_Bleed rhythm)
        if (it.burstAge >= 0.85f)
            it.burstAge -= 0.85f;

        if (it.target)
        {
            if (IsUnityTexAlive(it.target))
            {
                if (auto *etr = GetTransform(it.target))
                    it.lastPos = GetWorldPos(etr);
            }
            else
            {
                it.target = nullptr;
                it.targetPin.reset();
            }
        }
        SetWorldPos(it.rootTr, {it.lastPos.x, it.lastPos.y + it.yOffset, it.lastPos.z});

        float lifeFade = (it.timer > it.duration - 0.65f)
            ? std::clamp((it.duration - it.timer) / 0.65f, 0.0f, 1.0f)
            : 1.0f;
        float cu = std::clamp(it.burstAge / 0.85f, 0.0f, 1.0f);
        float env = (cu < 0.35f) ? std::sin((cu / 0.35f) * 3.14159f) : 0.22f * (1.0f - (cu - 0.35f) / 0.65f);

        // Arterial crimson (human/beast) vs vivid crimson & toxic acid-lime ichor (bug)
        float cr = 0.96f;
        float cg = it.isBug ? (0.08f + 0.10f * env) : 0.07f;
        float cb = 0.08f;

        if (it.coreTr)
        {
            float cSc = (it.isBug ? 0.68f : 0.58f) + 0.30f * env;
            SetLocalScale(it.coreTr, {cSc, cSc, 1.0f});
        }
        if (it.coreRaw)
        {
            UColor cc{cr, cg, cb, (0.28f + 0.62f * env) * lifeFade};
            void *ca[1] = {&cc};
            InvokeMethod(it.coreRaw, "set_color", ca, 1);
        }

        if (it.burstTr)
        {
            float bSc = it.isBug ? (0.82f + 0.44f * env) : (0.64f + 0.62f * std::pow(cu, 0.45f));
            SetLocalScale(it.burstTr, {bSc, bSc * 0.90f, 1.0f});
            SetLocalEuler(it.burstTr, {0, 0, it.burstRot + cu * 24.0f});
        }
        if (it.burstRaw)
        {
            float ba = it.isBug
                ? (0.26f + 0.68f * env) * lifeFade
                : ((cu < 0.58f) ? (0.94f * (1.0f - cu / 0.58f) * lifeFade) : 0.0f);
            float br = it.isBug ? 0.62f : 0.98f;
            float bg = it.isBug ? 0.96f : 0.09f;
            float bb = it.isBug ? 0.16f : 0.09f;
            UColor bc{br, bg, bb, ba};
            void *ca[1] = {&bc};
            InvokeMethod(it.burstRaw, "set_color", ca, 1);
        }

        for (int d = 0; d < 3; ++d)
        {
            float age = it.burstAge - 0.05f * d;
            if (age < 0.0f) age += 0.85f;
            float du = std::clamp(age / 0.72f, 0.0f, 1.0f);
            float px = kVx[d] * age * 0.72f;
            float py = std::max(-0.24f, kVy[d] * age * 0.60f - 1.65f * age * age);
            if (it.dropTr[d])
            {
                SetLocalPos(it.dropTr[d], {px, py, 0.0f});
                float dSc = 0.30f * (1.0f - 0.30f * du);
                SetLocalScale(it.dropTr[d], {dSc, dSc, 1.0f});
            }
            if (it.dropRaw[d])
            {
                float da = (1.0f - std::pow(du, 1.4f)) * 0.90f * lifeFade;
                bool greenIchor = it.isBug && (d % 2 == 1);
                UColor dc{greenIchor ? 0.62f : 0.96f, greenIchor ? 0.96f : 0.08f, greenIchor ? 0.16f : 0.08f, da};
                void *ca[1] = {&dc};
                InvokeMethod(it.dropRaw[d], "set_color", ca, 1);
            }
        }
    }
}

static void ExecuteLoanSlashHit(Il2CppObject *mando, int slashIdx)
{
    int sortLayer = 0;
    if (auto *bodySR = ReadObjField(mando, "BodySR"))
        if (auto *r = InvokeMethod(bodySR, "get_sortingLayerID", nullptr, 0))
            sortLayer = Il2cpp::GetUnboxedValue<int>(r);
    EnsureClawWavePool(sortLayer);

    Vec3 mp = GetWorldPos(GetTransform(mando));
    float dir = GetFacingSign(mando);

    // Launch Giant 3-Talon Claw Wave (\ on hits #1/#3, / on hit #2) in world space!
    int slot = std::clamp(slashIdx, 0, RigRefs::kClawWaveCount - 1);
    bool isUp = (slashIdx == 1);
    ClawWaveProj &proj = gClawProjs[slot];
    proj.active = true;
    proj.startPos = {mp.x + dir * 0.34f, mp.y + (isUp ? 0.12f : 0.18f), mp.z};
    proj.dir = dir;
    proj.dur = 0.86f;
    proj.timer = proj.dur;
    proj.upHook = isUp;
    proj.baseScale = (slashIdx == 2) ? 1.28f : 1.08f;

    gSlashWaveWorldPos = proj.startPos;
    gSlashWaveTimer = proj.dur;

    if (gRig.clawWaveRaw[slot])
    {
        Il2CppObject *tex = (isUp && gTex.clawWaveUp) ? gTex.clawWaveUp : gTex.clawWaveDown;
        if (tex)
        {
            void *txA[1] = {tex};
            InvokeMethod(gRig.clawWaveRaw[slot], "set_texture", txA, 1);
        }
        UColor wc{1.0f, 1.0f, 1.0f, 0.96f};
        void *cA[1] = {&wc};
        InvokeMethod(gRig.clawWaveRaw[slot], "set_color", cA, 1);
    }
    if (gRig.clawWaveTr[slot])
    {
        SetWorldPos(gRig.clawWaveTr[slot], proj.startPos);
        SetLocalEuler(gRig.clawWaveTr[slot], {0.0f, 0.0f, 0.0f});
        SetLocalScale(gRig.clawWaveTr[slot], {proj.baseScale * dir, proj.baseScale, 1.0f});
    }
    if (gRig.clawWaveGo[slot]) SetActiveGO(gRig.clawWaveGo[slot], true);

    if (auto *sm = FindSingleton("SoundManager"))
    {
        if (auto *sw = ReadObjField(sm, "SwingSound"))
        {
            Vec2 pos2{mp.x, mp.y};
            float mult = 1.25f;
            void *pArgs[3] = {sw, &pos2, &mult};
            if (auto *m = FindMethodNG(Il2cpp::GetObjectClass(sm), "PlayThis", 3))
            {
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(m, sm, pArgs, &exc);
            }
        }
    }
    if (auto *cam = FindSingleton("CameraManager"))
    {
        float dur = 0.16f, power = 0.65f;
        void *sArgs[2] = {&dur, &power};
        InvokeMethod(cam, "Main_CamShake_NOCD", sArgs, 2);
    }

    // Hit ALL enemies along the wide piercing corridor in front & apply custom FX_Bleed to closest 6!
    auto enemies = FindEnemiesAround(mando, {mp.x + dir * 4.2f, mp.y}, 6.2f);
    std::vector<std::shared_ptr<Il2CppObject>> enemyPins;
    enemyPins.reserve(enemies.size());
    for (auto *e : enemies)
        PinManagedObj(enemyPins, e);
    std::vector<std::pair<float, Il2CppObject *>> bleedCandidates;
    bleedCandidates.reserve(enemies.size());
    for (auto *e : enemies)
    {
        if (!e || !IsUnityTexAlive(e)) continue;
        auto *ud = ReadObjField(e, "MyUnitData");
        float maxHp = 0.0f;
        ReadValField<float>(e, "Current_Max_HP", maxHp);
        if (maxHp <= 0.0f && ud) ReadValField<float>(ud, "Origin_Max_HP", maxHp);
        if (maxHp <= 0.0f) continue;

        bool isShowcaseDummy = false;
        if (gCinematicActive)
        {
            for (const auto &td : gTestDummies)
                if (td.unit == e) { isShowcaseDummy = true; break; }
        }
        float dmg = std::max(maxHp * 0.08f, GetEffectiveMaxTrueDmg(mando, 6));
        if (isShowcaseDummy && slashIdx == 2)
        {
            float curHp = maxHp;
            if (ud) ReadValField<float>(ud, "Current_HP", curHp);
            dmg = std::max(dmg, curHp * 1.25f);
        }
        DealTrueDamage(e, dmg, mando, 6);
        if (!IsUnityTexAlive(e)) continue;
        if (auto *etr = GetTransform(e))
        {
            Vec3 ep = GetWorldPos(etr);
            bleedCandidates.emplace_back(std::fabs(ep.x - mp.x) + std::fabs(ep.y - mp.y), e);
        }
    }
    std::sort(bleedCandidates.begin(), bleedCandidates.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    size_t bLimit = std::min<size_t>(bleedCandidates.size(), kBleedPoolSize);
    for (size_t i = 0; i < bLimit; ++i)
        if (IsUnityTexAlive(bleedCandidates[i].second))
            SpawnBleedFxOnEnemy(bleedCandidates[i].second, mando, slashIdx);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Loan Dao Tram LEFT-CLAW slash #%d hit=%zu (ClawWave + FX_Bleed)", slashIdx + 1, enemies.size());
}

static void TickClawWaveProjectiles(float dt)
{
    float maxRem = 0.0f;
    for (int i = 0; i < RigRefs::kClawWaveCount; ++i)
    {
        ClawWaveProj &p = gClawProjs[i];
        if (!p.active || !gRig.clawWaveGo[i] || !gRig.clawWaveTr[i])
            continue;
        p.timer -= dt;
        float u = 1.0f - std::clamp(p.timer / std::max(0.05f, p.dur), 0.0f, 1.0f);
        float moveU = 1.0f - (1.0f - u) * (1.0f - u);
        Vec3 cur{p.startPos.x + p.dir * (moveU * gSlashWaveMaxDist), p.startPos.y, p.startPos.z};
        SetWorldPos(gRig.clawWaveTr[i], cur);
        float sc = p.baseScale * (0.94f + 0.24f * u);
        SetLocalEuler(gRig.clawWaveTr[i], {0.0f, 0.0f, 0.0f});
        SetLocalScale(gRig.clawWaveTr[i], {sc * 1.18f * p.dir, sc * 0.92f, 1.0f});
        if (gRig.clawWaveRaw[i])
        {
            float alpha = (u > 0.72f) ? std::clamp(1.0f - (u - 0.72f) / 0.28f, 0.0f, 1.0f) : 0.96f;
            UColor c{1.0f, 1.0f, 1.0f, alpha};
            void *ca[1] = {&c};
            InvokeMethod(gRig.clawWaveRaw[i], "set_color", ca, 1);
        }
        if (p.timer <= 0.0f)
        {
            p.active = false;
            SetActiveGO(gRig.clawWaveGo[i], false);
        }
        else if (p.timer > maxRem)
        {
            maxRem = p.timer;
            gSlashWaveWorldPos = cur;
        }
    }
    gSlashWaveTimer = maxRem;
}

static void SetRiotBladeVisual(bool bioMega, float scaleX, float rotZ, Vec3 dorsalPos = {+0.041f, -0.107f, 0.0f}, float scaleY = -1.0f)
{
    if (!gRig.riotBladeTr || !IsUnityTexAlive(gRig.riotBladeTr)) return;
    if (scaleY < 0.0f) scaleY = scaleX;
    if (gRig.riotBladeRaw && IsUnityTexAlive(gRig.riotBladeRaw))
    {
        if (gRig.lastBioMega != bioMega)
        {
            gRig.lastBioMega = bioMega;
            Il2CppObject *tex = (bioMega && gTex.bioMegaBlade) ? gTex.bioMegaBlade : gTex.riotBlade;
            int w = bioMega ? kPMax_BioMegaBlade.w : kPMax_RiotBlade.w;
            int h = bioMega ? kPMax_BioMegaBlade.h : kPMax_RiotBlade.h;
            float pivX = bioMega ? 0.07f : 0.28f;
            float pivY = bioMega ? 0.50f : 0.14f;
            if (tex && IsUnityTexAlive(tex))
            {
                void *txA[1] = {tex};
                InvokeMethod(gRig.riotBladeRaw, "set_texture", txA, 1);
            }
            Vec2 sz{static_cast<float>(w) * 0.01f, static_cast<float>(h) * 0.01f};
            void *szA[1] = {&sz};
            InvokeMethod(gRig.riotBladeTr, "set_sizeDelta", szA, 1);
            Vec2 pv{pivX, pivY};
            void *pvA[1] = {&pv};
            InvokeMethod(gRig.riotBladeTr, "set_pivot", pvA, 1);
        }
    }
    SetLocalPos(gRig.riotBladeTr, dorsalPos);
    SetLocalScale(gRig.riotBladeTr, {scaleX, scaleY, 1.0f});
    SetLocalEuler(gRig.riotBladeTr, {0.0f, 0.0f, rotZ});
}

static void ApplyShoulderTrack(Il2CppObject *mando, float bodyRot, float bodyY)
{
    bool lr = (gRig.lastArmFacing != 0);
    if (mando) ReadValField<bool>(mando, "LookingRight", lr);
    const float ruBaseX = lr ? -0.160f : +0.180f;
    const float ruBaseY = lr ? +0.110f : +0.090f;
    const float luBaseX = lr ? +0.190f : -0.150f;
    const float luBaseY = lr ? +0.090f : +0.110f;

    constexpr float kD2R = 3.14159265f / 180.0f;
    const float dRad = (bodyRot - (-11.0f)) * kD2R;
    const float c = std::cos(dRad);
    const float s = std::sin(dRad);
    const float dy = bodyY - 0.030f;

    auto rotOff = [&](float baseX, float baseY) -> Vec3 {
        float rx = baseX - 0.020f;
        float ry = baseY - 0.030f;
        return {0.020f + rx * c - ry * s, 0.030f + dy + rx * s + ry * c, 0.0f};
    };
    if (gRig.rightUpperTr) SetLocalPos(gRig.rightUpperTr, rotOff(ruBaseX, ruBaseY));
    if (gRig.leftUpperTr)  SetLocalPos(gRig.leftUpperTr,  rotOff(luBaseX, luBaseY));
}

static void TickLoanDaoTram(Il2CppObject *mando, float dt)
{
    if (!gLoanActive) return;
    if (!gFusionModeActive && gBerserkTimer > 0.0f)
        dt *= 1.65f;
    gLoanTimer += dt;
    // Left Black Venom Claw executes 3 fierce diagonal swipes (\ -> / -> \) while Right Blade rests calmly!
    constexpr float kWindDur    = 0.24f;
    constexpr float kBeatDur    = 0.92f;
    constexpr float kSlashEnd   = kWindDur + 3.0f * kBeatDur; // 3.00s
    constexpr float kRetractDur = 0.35f;
    constexpr float kTotalDur   = kSlashEnd + kRetractDur;    // 3.35s

    // Right blade & arm stay calm & crisp during left-claw flurry; keep Left Venom Arm depth anatomically correct!
    SetRiotBladeVisual(false, 0.84f, -88.0f);
    if (gLoanTimer < kTotalDur)
    {
        bool lookingRight = (GetFacingSign(mando) >= 0.0f);
        if (lookingRight)
        {
            // Facing RIGHT: Right Arm + Riot Blade are in FOREGROUND (baseOrd +6..+8);
            // keep Left Venom Arm on the FAR/front shoulder BEHIND torso & Right Arm so it never overlaps Right Arm!
            SetCanvasSortOrder(gRig.leftUpperCanvas,   gRig.baseOrd - 6);
            SetCanvasSortOrder(gRig.armTendril1Canvas, gRig.baseOrd - 7);
            SetCanvasSortOrder(gRig.armTendril2Canvas, gRig.baseOrd - 7);
            SetCanvasSortOrder(gRig.leftFistCanvas,    gRig.baseOrd - 5);
            if (gRig.leftUpperTr) SetLocalPos(gRig.leftUpperTr, {+0.21f, +0.11f, 0.0f});
        }
        else
        {
            // Facing LEFT: Left Venom Arm is naturally in FOREGROUND (already looks clean)
            SetCanvasSortOrder(gRig.leftUpperCanvas,   gRig.baseOrd + 10);
            SetCanvasSortOrder(gRig.armTendril1Canvas, gRig.baseOrd + 9);
            SetCanvasSortOrder(gRig.armTendril2Canvas, gRig.baseOrd + 9);
            SetCanvasSortOrder(gRig.leftFistCanvas,    gRig.baseOrd + 11);
            if (gRig.leftUpperTr) SetLocalPos(gRig.leftUpperTr, {+0.04f, +0.12f, 0.0f});
        }
    }

    if (gLoanTimer < kWindDur)
    {
        float u = gLoanTimer / kWindDur;
        if (gRig.leftUpperTr)
        {
            SetLocalEuler(gRig.leftUpperTr, {0, 0, +24.0f + 104.0f * u});
            SetLocalScale(gRig.leftUpperTr, {1.38f + 0.14f * u, 1.38f + 0.14f * u, 1.0f});
        }
        if (gRig.leftFistTr)
        {
            SetLocalEuler(gRig.leftFistTr, {0, 0, -28.0f + 148.0f * u});
            SetLocalScale(gRig.leftFistTr, {1.20f + 0.10f * u, 1.20f + 0.10f * u, 1.0f});
        }
    }
    else if (gLoanTimer < kSlashEnd)
    {
        float st = gLoanTimer - kWindDur;
        int wantIdx = std::min(2, static_cast<int>(st / kBeatDur));
        float beatT = st - wantIdx * kBeatDur;
        float swingU = std::clamp(beatT / 0.30f, 0.0f, 1.0f);
        float ease = (wantIdx == 1) ? (swingU * (2.0f - swingU)) : (swingU * swingU);

        float luRot = 24.0f, lfRot = -28.0f;
        float scMul = 1.44f + 0.11f * std::sin(swingU * 3.14159f);
        if (wantIdx == 0)
        {
            // Hit #1: Diagonal Top-Left -> Bottom-Right (\)
            luRot = +128.0f - 148.0f * ease;
            lfRot = +120.0f - 138.0f * ease;
        }
        else if (wantIdx == 1)
        {
            // Hit #2: Diagonal Bottom-Left -> Top-Right Hook (/)
            luRot = -20.0f + 138.0f * ease;
            lfRot = -18.0f + 124.0f * ease;
        }
        else
        {
            // Hit #3: Heavy Finisher Diagonal Top-Left -> Bottom-Right (\)
            luRot = +136.0f - 166.0f * ease;
            lfRot = +128.0f - 152.0f * ease;
            scMul = 1.55f;
        }

        // Smooth preparation transition between hits (after 0.45s into current beat)
        if (beatT > 0.45f && wantIdx < 2)
        {
            float prepU = std::clamp((beatT - 0.45f) / (kBeatDur - 0.45f), 0.0f, 1.0f);
            float nextLu = (wantIdx == 0) ? -20.0f : +136.0f;
            float nextLf = (wantIdx == 0) ? -18.0f : +128.0f;
            luRot = luRot + (nextLu - luRot) * prepU;
            lfRot = lfRot + (nextLf - lfRot) * prepU;
        }

        if (gRig.leftUpperTr)
        {
            SetLocalEuler(gRig.leftUpperTr, {0, 0, luRot});
            SetLocalScale(gRig.leftUpperTr, {scMul, scMul, 1.0f});
        }
        if (gRig.leftFistTr)
        {
            SetLocalEuler(gRig.leftFistTr, {0, 0, lfRot});
            SetLocalScale(gRig.leftFistTr, {1.26f, 1.26f, 1.0f});
        }

        if (wantIdx == gLoanSlashIdx && beatT >= 0.14f)
        {
            ExecuteLoanSlashHit(mando, wantIdx);
            gLoanSlashIdx++;
        }

        // Attached diagonal claw-swipe flash right in front of the sweeping Left Venom Claw (beatT 0.04..0.42s)
        if (gRig.clawSwipeGo && gRig.clawSwipeTr && gRig.clawSwipeRaw)
        {
            if (beatT >= 0.04f && beatT <= 0.42f)
            {
                bool isUp = (wantIdx == 1);
                float su = (beatT - 0.04f) / 0.38f;
                Il2CppObject *tex = (isUp && gTex.clawWaveUp) ? gTex.clawWaveUp : gTex.clawWaveDown;
                if (tex)
                {
                    void *txA[1] = {tex};
                    InvokeMethod(gRig.clawSwipeRaw, "set_texture", txA, 1);
                }
                float alpha = std::sin(su * 3.14159f) * 0.98f;
                UColor fc{1.0f, 1.0f, 1.0f, alpha};
                void *cA[1] = {&fc};
                InvokeMethod(gRig.clawSwipeRaw, "set_color", cA, 1);
                SetLocalPos(gRig.clawSwipeTr, {+0.34f + 0.14f * su, +0.16f - 0.10f * su * (isUp ? -1.0f : 1.0f), 0.0f});
                SetLocalScale(gRig.clawSwipeTr, {1.18f + 0.15f * su, 0.96f, 1.0f});
                SetActiveGO(gRig.clawSwipeGo, true);
            }
            else
            {
                SetActiveGO(gRig.clawSwipeGo, false);
            }
        }
    }
    else if (gLoanTimer < kTotalDur)
    {
        if (gRig.clawSwipeGo) SetActiveGO(gRig.clawSwipeGo, false);
        float u = (gLoanTimer - kSlashEnd) / kRetractDur;
        float sc = 1.48f - 0.40f * u;
        if (gRig.leftUpperTr)
        {
            SetLocalEuler(gRig.leftUpperTr, {0, 0, -30.0f + 54.0f * u});
            SetLocalScale(gRig.leftUpperTr, {sc, sc, 1.0f});
        }
        if (gRig.leftFistTr)
        {
            SetLocalEuler(gRig.leftFistTr, {0, 0, -24.0f - 4.0f * u});
            SetLocalScale(gRig.leftFistTr, {1.26f - 0.26f * u, 1.26f - 0.26f * u, 1.0f});
        }
    }
    else
    {
        if (gRig.clawSwipeGo) SetActiveGO(gRig.clawSwipeGo, false);
        gLoanActive = false;
        if (gRig.leftUpperTr)
        {
            SetLocalEuler(gRig.leftUpperTr, {0, 0, +24.0f});
            SetLocalScale(gRig.leftUpperTr, {1.08f, 1.08f, 1.0f});
        }
        if (gRig.leftFistTr)
        {
            SetLocalEuler(gRig.leftFistTr, {0, 0, -28.0f});
            SetLocalScale(gRig.leftFistTr, {1.00f, 1.00f, 1.0f});
        }
        gRig.lastArmFacing = -1;
        bool lr = true;
        ReadValField<bool>(mando, "LookingRight", lr);
        ApplyArmSideForFacing(lr);
    }
}

// ============================================================
// Ability 3: Dai Dao Tram (100 Kills -> Giant Overhead Slam, Ground Crack, High Launch, Poison+Bleed, 100% MAX MaxHP!)
// Hilt stays glued to forearm & smoothly retracts from 3.05x -> 0.98x after slam (NEVER drops blade onto ground!)
// ============================================================
static void ExecuteDaiSlamImpact(Il2CppObject *mando)
{
    if (!mando || !IsUnityTexAlive(mando)) return;
    auto *mTr = GetTransform(mando);
    if (!mTr || !IsUnityTexAlive(mTr)) return;
    Vec3 mp = GetWorldPos(mTr);
    float dir = GetFacingSign(mando);

    // Show colossal cracked ground fissure spanning the entire cleaved corridor ahead of M.A.X!
    if (gRig.groundCrackGo && gRig.groundCrackTr &&
        IsUnityTexAlive(gRig.groundCrackGo) && IsUnityTexAlive(gRig.groundCrackTr))
    {
        SetActiveGO(gRig.groundCrackGo, true);
        Vec3 fSole = (gRig.frontShinTr && IsUnityTexAlive(gRig.frontShinTr))
                         ? TransformPoint(gRig.frontShinTr, {0.0f, -0.20f, 0.0f})
                         : mp;
        SetWorldPos(gRig.groundCrackTr, {mp.x + dir * 1.25f, fSole.y + 0.015f, mp.z});
        SetLocalScale(gRig.groundCrackTr, {5.80f, 2.35f, 1.0f});
        gCrackFadeTimer = 2.1f;
    }

    // Heavy impact camera shake + boom SFX!
    if (auto *cam = FindSingleton("CameraManager"); cam && IsUnityTexAlive(cam))
    {
        float dur = 0.55f, power = 2.8f;
        void *sArgs[2] = {&dur, &power};
        InvokeMethod(cam, "Main_CamShake_NOCD", sArgs, 2);
    }
    if (auto *sm = FindSingleton("SoundManager"); sm && IsUnityTexAlive(sm))
    {
        Il2CppObject *boom = ReadObjField(sm, "FootBoom");
        if (!boom) boom = ReadObjField(sm, "SwingSound");
        if (boom && IsUnityTexAlive(boom))
        {
            Vec2 pos2{mp.x, mp.y};
            float mult = 1.5f;
            void *pArgs[3] = {boom, &pos2, &mult};
            if (auto *m = FindMethodNG(Il2cpp::GetObjectClass(sm), "PlayThis", 3))
            {
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(m, sm, pArgs, &exc);
            }
        }
    }

    float maxHp = 0.0f;
    ReadValField<float>(mando, "Current_Max_HP", maxHp);
    if (maxHp < GetTargetMaxHp()) maxHp = GetTargetMaxHp();

    auto *bm = FindSingleton("BuffManager");
    Il2CppObject *poisonBuff = (bm && IsUnityTexAlive(bm)) ? ReadObjField(bm, "Poison_Dangerous") : nullptr;
    if (!poisonBuff && bm && IsUnityTexAlive(bm)) poisonBuff = ReadObjField(bm, "Poison_Basic");
    if (poisonBuff && !IsUnityTexAlive(poisonBuff)) poisonBuff = nullptr;

    auto enemies = FindEnemiesAround(mando, {mp.x + dir * 1.8f, mp.y}, 7.8f);
    std::vector<std::shared_ptr<Il2CppObject>> enemyPins;
    enemyPins.reserve(enemies.size());
    for (auto *e : enemies)
        if (e && IsUnityTexAlive(e))
            PinManagedObj(enemyPins, e);
    std::vector<std::pair<float, Il2CppObject *>> bleedCandidates;
    bleedCandidates.reserve(enemies.size());
    for (auto *e : enemies)
    {
        if (!e || !IsUnityTexAlive(e)) continue;
        for (auto &td : gTestDummies)
            if (td.unit == e) td.physicsUnlockTimer = 3.4f;
        // 1. Launch enemy 2x HIGH skyward inside the wide zoomed-out frame (calibrated to world scale BasicPOV=0.382)!
        if (auto *rb = ReadObjField(e, "MyRB"); rb && IsUnityTexAlive(rb))
        {
            Vec2 launchVel{dir * 1.05f, +5.05f};
            void *vArgs[1] = {&launchVel};
            InvokeMethod(rb, "set_velocity", vArgs, 1);
            Vec2 launch{dir * 95.0f, +430.0f};
            void *fArgs[1] = {&launch};
            InvokeMethod(rb, "AddForce", fArgs, 1);
        }
        float approxDist = 999.0f;
        if (auto *etr = GetTransform(e); etr && IsUnityTexAlive(etr))
        {
            Vec3 ep = GetWorldPos(etr);
            SetWorldPos(etr, {ep.x + dir * 0.10f, ep.y + 0.34f, ep.z});
            approxDist = std::fabs(ep.x - mp.x) + std::fabs(ep.y - mp.y);
        }
        // 2. Apply Poison & native Bleed before fatal damage so destroyed corpses are never dereferenced!
        if (poisonBuff)
        {
            void *bArgs[2] = {poisonBuff, mando};
            InvokeMethod(e, "AddBuff", bArgs, 2);
        }
        if (IsUnityTexAlive(e))
            ApplyNativeBleedDebuff(e, mando);
        // 3. Deal 100% of Project M.A.X's Max HP as True Damage!
        if (IsUnityTexAlive(e))
            DealTrueDamage(e, maxHp, mando, 6);
        // 4. Only queue visual Bleed FX on targets still alive after impact!
        if (IsUnityTexAlive(e))
        {
            auto *ud = ReadObjField(e, "MyUnitData");
            float curHp = 0.0f;
            bool stillAlive = true;
            if (ud)
            {
                ReadValField<bool>(ud, "Alive", stillAlive);
                ReadValField<float>(ud, "Current_HP", curHp);
            }
            if (stillAlive && curHp > 0.0f)
                bleedCandidates.emplace_back(approxDist, e);
        }
    }
    std::sort(bleedCandidates.begin(), bleedCandidates.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    size_t bLimit = std::min<size_t>(bleedCandidates.size(), kBleedPoolSize);
    for (size_t i = 0; i < bLimit; ++i)
        if (IsUnityTexAlive(bleedCandidates[i].second))
            SpawnBleedFxOnEnemy(bleedCandidates[i].second, mando, 2);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Dai Dao Tram SLAM! hit=%zu dmg=%.0f", enemies.size(), maxHp);
}

static void TickDaiDaoTram(Il2CppObject *mando, float dt)
{
    if (!gDaiActive) return;
    if (!mando || !IsUnityTexAlive(mando) || !gRig.built || !gRig.rigRootTr || !IsUnityTexAlive(gRig.rigRootTr))
    {
        gDaiActive = false;
        return;
    }
    if (!gFusionModeActive && gBerserkTimer > 0.0f)
        dt *= 1.45f;
    gDaiTimer += dt;

    // V24 Anatomical Kneel-Slam + V21 Colossal BioMegaBlade (236x64):
    // M.A.X fuses arm-blade rigidly along forearm (-88 deg), stalls at overhead apex,
    // then drops deeply onto his kneeling back knee while smashing the fused colossal blade across the ground!
    auto applyKneel = [&](float k) {
        const float bRot = -11.0f - 18.0f * k;
        if (gRig.rigRootTr && IsUnityTexAlive(gRig.rigRootTr))
            SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY - 0.145f * k, 0.0f});
        if (gRig.bodyTr && IsUnityTexAlive(gRig.bodyTr))
            SetLocalEuler(gRig.bodyTr, {0, 0, bRot});
        if (gRig.pelvisTr && IsUnityTexAlive(gRig.pelvisTr))
            SetLocalEuler(gRig.pelvisTr, {0, 0, -4.4f - 8.0f * k});
        if (gRig.frontThighTr && IsUnityTexAlive(gRig.frontThighTr))
            SetLocalEuler(gRig.frontThighTr, {0, 0, +20.0f + 52.0f * k});
        if (gRig.frontShinTr && IsUnityTexAlive(gRig.frontShinTr))
            SetLocalEuler(gRig.frontShinTr, {0, 0, -23.0f - 55.0f * k});
        if (gRig.backThighTr && IsUnityTexAlive(gRig.backThighTr))
            SetLocalEuler(gRig.backThighTr, {0, 0, -24.0f - 8.0f * k});
        if (gRig.backShinTr && IsUnityTexAlive(gRig.backShinTr))
            SetLocalEuler(gRig.backShinTr, {0, 0, -4.0f - 64.0f * k});
        ApplyShoulderTrack(mando, bRot, +0.030f);
    };

    constexpr Vec3 kBioMegaPos{+0.020f, -0.095f, 0.0f};
    if (gDaiTimer < 0.38f)
    {
        // Phase 1: Raise integrated arm-blade overhead & morph into colossal BioMegaBlade (`2.75x x 1.65x`)
        float u = gDaiTimer / 0.38f;
        float scX = 0.55f + 2.20f * u;
        float scY = 0.45f + 1.20f * u;
        applyKneel(0.0f);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, -14.0f + 172.0f * u});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +26.0f - 2.0f * u});
        SetRiotBladeVisual(true, scX, -88.0f, kBioMegaPos, scY);
    }
    else if (gDaiTimer < 0.52f)
    {
        // Phase 2: Brief overhead apex weight stall (+94 deg world blade straight off forearm)
        applyKneel(0.0f);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, +158.0f});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +24.0f});
        SetRiotBladeVisual(true, 2.75f, -88.0f, kBioMegaPos, 1.65f);
    }
    else if (gDaiTimer < 0.72f)
    {
        // Phase 3: Cubic gravity drop onto kneeling knee -> dead-horizontal 0 deg sweeping smash!
        float u = (gDaiTimer - 0.52f) / 0.20f;
        float drop = u * u * u;
        applyKneel(drop);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, +158.0f - 82.0f * drop});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +24.0f - 12.0f * drop});
        SetRiotBladeVisual(true, 2.75f, -88.0f, kBioMegaPos, 1.65f);
        if (!gDaiImpacted && u >= 0.72f)
        {
            gDaiImpacted = true;
            ExecuteDaiSlamImpact(mando);
        }
    }
    else if (gDaiTimer < 1.48f)
    {
        // Phase 4: Hold crater kneel smash (0.76s) across corridor so colossal integrated blade reads clearly!
        applyKneel(1.0f);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, +76.0f});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +12.0f});
        SetRiotBladeVisual(true, 2.75f, -88.0f, kBioMegaPos, 1.65f);
    }
    else if (gDaiTimer < 1.92f)
    {
        // Phase 5: Stand back up & de-fuse smoothly back to V22 integrated forearm lance
        float u = std::clamp((gDaiTimer - 1.48f) / 0.44f, 0.0f, 1.0f);
        applyKneel(1.0f - u);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, +76.0f - 90.0f * u});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +12.0f + 14.0f * u});
        if (u < 0.72f)
        {
            float ruS = u / 0.72f;
            SetRiotBladeVisual(true, 2.75f - 2.15f * ruS, -88.0f, kBioMegaPos, 1.65f - 1.15f * ruS);
        }
        else
            SetRiotBladeVisual(false, 0.84f, -88.0f);
    }
    else
    {
        gDaiActive = false;
        applyKneel(0.0f);
        SetRiotBladeVisual(false, 0.84f, -88.0f);
        if (gRig.rightUpperTr && IsUnityTexAlive(gRig.rightUpperTr)) SetLocalEuler(gRig.rightUpperTr, {0, 0, -14.0f});
        if (gRig.rightForeTr  && IsUnityTexAlive(gRig.rightForeTr))  SetLocalEuler(gRig.rightForeTr,  {0, 0, +26.0f});
        gRig.lastArmFacing = -1;
        bool lr = true;
        if (mando && IsUnityTexAlive(mando)) ReadValField<bool>(mando, "LookingRight", lr);
        ApplyArmSideForFacing(lr);
    }
}

// ============================================================
// Independent Slot #10 Creation (Separate Unit, UnitData, Inventory & Perks)
// Leaves Doctor Mando (GameManager.Real_Mando) in Slot #9 100% Untouched!
// ============================================================
static Il2CppObject *CreateOrFindProjectMaxUnit(Il2CppObject *gm, Il2CppObject *pu)
{
    if (!gm) return nullptr;
    uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);

    // Fast path: already created/found for this GameManager instance
    if (gPMaxUnit && gPMaxGmPtr == gmPtr)
    {
        auto *ud = ReadObjField(gPMaxUnit, "MyUnitData");
        if (ud && ReadStrField(ud, "Unique_ID") == kProjectMaxUniqueId)
            return gPMaxUnit;
        gPMaxUnit = nullptr;
        gPMaxUnitPtr = 0;
        gPMaxUnitPin.reset();
        gSlot10CDPtr = 0;
        gSlot10CDPin.reset();
    }
    if (gPMaxGmPtr != gmPtr)
    {
        gPMaxGmPtr = gmPtr;
        gPMaxUnit = nullptr;
        gPMaxUnitPtr = 0;
        gPMaxUnitPin.reset();
        gSlot10CDPtr = 0;
        gSlot10CDPin.reset();
        gRig = RigRefs{};
    }

    auto *compList = ReadObjField(gm, "Companions");
    auto *saveList = ReadObjField(gm, "UnitsToSave");

    // 1. Check if PROJECT_MAX already exists in GameManager.Companions
    if (compList)
    {
        int n = ListGetCount(compList);
        for (int i = 0; i < n; ++i)
        {
            auto *u = ListGetItem(compList, i);
            if (!u) continue;
            auto *ud = ReadObjField(u, "MyUnitData");
            if (ud && ReadStrField(ud, "Unique_ID") == kProjectMaxUniqueId)
            {
                gPMaxUnit = u;
                gPMaxUnitPtr = reinterpret_cast<uintptr_t>(u);
                gPMaxUnitPin = Il2cpp::GC::RetainObject(u);
                if (saveList) ListAddObj(saveList, u);
                return u;
            }
        }
    }

    // 2. Clone Real_Mando's GameObject cleanly WITHOUT modifying Real_Mando!
    auto *mando = ReadObjField(gm, "Real_Mando");
    if (!mando) return nullptr;
    auto *mandoUD = ReadObjField(mando, "MyUnitData");
    if (!mandoUD) return nullptr;
    // If an older build previously saved "Project M.A.X" onto Real_Mando's name, cleanly restore Doctor Mando!
    if (ReadStrField(mandoUD, "UnitName").find("Project M.A.X") != std::string::npos)
    {
        WriteStrField(mandoUD, "UnitName", "Doctor Mando");
        WriteValField<bool>(mandoUD, "Companion_CustomNameAlreadySet", false);
    }
    auto *mandoGo = InvokeMethod(mando, "get_gameObject", nullptr, 0);
    auto *mandoTr = GetTransform(mando);
    if (!mandoGo || !mandoTr) return nullptr;
    auto *mandoParent = InvokeMethod(mandoTr, "get_parent", nullptr, 0);

    auto *cloneGo = InstantiateObject(mandoGo);
    if (!cloneGo) return nullptr;
    // Trigger Awake() synchronously if source was inactive so internal Unit refs/dictionaries initialize cleanly,
    // then immediately deactivate before Update/Start runs!
    bool wasActive = false;
    if (auto *r = InvokeMethod(cloneGo, "get_activeSelf", nullptr, 0))
        wasActive = Il2cpp::GetUnboxedValue<bool>(r);
    if (!wasActive)
    {
        SetActiveGO(cloneGo, true);
        SetActiveGO(cloneGo, false);
    }
    else
    {
        SetActiveGO(cloneGo, false);
    }
    SetObjectName(cloneGo, "Project M.A.X");
    auto *cloneTr = GetTransform(cloneGo);
    if (cloneTr && mandoParent)
        SetParentKeepLocal(cloneTr, mandoParent);

    auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    auto *pmax = GetComponentByClass(cloneGo, unitCls);
    if (!pmax) return nullptr;

    // 3. Allocate a BRAND-NEW independent UnitData (zero shared lists or inventory with Mando!)
    Il2CppObject *newUD = InvokeMethod(mandoUD, "ShallowCopy", nullptr, 0);
    if (!newUD)
    {
        if (auto *udCls = Il2cpp::GetObjectClass(mandoUD))
        {
            newUD = Il2cpp::NewObject(udCls);
            if (auto *ctor = FindMethodNG(udCls, ".ctor", 0))
            {
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(ctor, newUD, nullptr, &exc);
            }
        }
    }
    if (!newUD) return nullptr;

    if (auto *ps = NewEmptyListLike(ReadObjField(mandoUD, "Perks_Save")))
        WriteObjField(newUD, "Perks_Save", ps);
    if (auto *is = NewEmptyListLike(ReadObjField(mandoUD, "Inventory_Save")))
        WriteObjField(newUD, "Inventory_Save", is);

    WriteStrField(newUD, "Unique_ID", kProjectMaxUniqueId);
    WriteStrField(newUD, "UnitName", BuildDisplayNameRich());
    WriteValField<bool>(newUD, "UnitNameAlreadySet", true);
    WriteValField<bool>(newUD, "Companion_CustomNameAlreadySet", true);
    WriteValField<int>(newUD, "Team", 1);
    WriteValField<int>(newUD, "Team_Stored", 1);
    WriteValField<bool>(newUD, "Companion_Unlocked", true);
    WriteValField<bool>(newUD, "CompanionLeftTheParty", false);
    WriteValField<bool>(newUD, "Alive", true);
    WriteValField<float>(newUD, "Origin_ExtraUnitSize", 0.0f);
    WriteValField<float>(newUD, "Origin_Max_HP", GetTargetMaxHp());
    WriteValField<float>(newUD, "Current_HP", GetTargetMaxHp());
    WriteValField<float>(newUD, "Origin_PhysicalDefence", 20000.0f);
    WriteValField<float>(newUD, "Origin_ElementalDefence", 20000.0f);
    WriteValField<float>(newUD, "Origin_TrueDamageRatio", 1.0f);
    WriteValField<float>(newUD, "Companion_Saved_WeaponDamage", GetTargetBaseTrueDmg());
    WriteValField<int>(newUD, "Current_Perk_Points", 0);
    WriteValField<int>(newUD, "Perk_Points_Invested", 0);
    WriteValField<int>(newUD, "Extra_Perk_Points_FromGenius", 0);
    WriteObjField(pmax, "MyUnitData", newUD);

    // 4. Allocate brand-new empty Inventory, Perks & Buff lists + clear cloned Mando equipped gear!
    const char *kListFields[] = {
        "Inventory", "Perks_Use", "Custom_Perks", "Buffs", "Buffs_By_Gears",
        "Buffs_By_Durability", "Current_MutationBuffs", "BuffsToRemove",
        "OnHitDeBuffs", "OnHitDeBuffs_Gears", "OnHitDeBuffs_Buffs", "AuraBuffz"
    };
    for (const char *lf : kListFields)
    {
        if (auto *fresh = NewEmptyListLike(ReadObjField(mando, lf)))
            WriteObjField(pmax, lf, fresh);
    }
    const char *kEquipFields[] = {
        "Weapon_0", "Weapon_1", "Helmat", "Outfit", "Trinket1", "Trinket2", "Trinket3",
        "Shield", "ThrowingWeapon", "CurrentWeapon", "CurrentAmmo", "NextWeapon", "Current_Fav"
    };
    for (const char *ef : kEquipFields)
        WriteObjField(pmax, ef, nullptr);

    // 5. Reset scale to clean Hulk-brute base scale (independent of any Mando Bio-Mutation growth!)
    Vec3 cleanScale{0.82f, 0.82f, 0.82f};
    if (cloneTr) SetLocalScale(cloneTr, cleanScale);
    WriteValField<Vec3>(pmax, "Saved_Origin_UnitScale", cleanScale);
    WriteValField<bool>(pmax, "LookingRight", true);
    if (auto *fp = ReadObjField(pmax, "FlipPart"))
    {
        Vec3 fs = GetLocalScale(fp);
        SetLocalScale(fp, {std::fabs(fs.x) > 0.01f ? std::fabs(fs.x) : 1.0f,
                           std::fabs(fs.y) > 0.01f ? std::fabs(fs.y) : 1.0f,
                           std::fabs(fs.z) > 0.01f ? std::fabs(fs.z) : 1.0f});
    }

    // 6. Register into GameManager.Companions & UnitsToSave, then load any saved PROJECT_MAX bag/perks!
    if (compList) ListAddObj(compList, pmax);
    if (saveList) ListAddObj(saveList, pmax);

    void *loadArgs[1] = {pmax};
    InvokeMethod(gm, "Load_Unit_Data", loadArgs, 1);

    // Re-enforce independent PROJECT_MAX identity & unlock after Load_Unit_Data
    WriteValField<bool>(pmax, "isEssential", true);
    WriteValField<bool>(pmax, "isCompanion", true);
    if (auto *udNow = ReadObjField(pmax, "MyUnitData"))
    {
        WriteStrField(udNow, "Unique_ID", kProjectMaxUniqueId);
        WriteValField<bool>(udNow, "Companion_Unlocked", true);
        WriteValField<bool>(udNow, "CompanionLeftTheParty", false);
        WriteValField<bool>(udNow, "Alive", true);
        WriteValField<float>(udNow, "Origin_ExtraUnitSize", 0.0f);
    }
    InvokeMethod(gm, "FixCompanionPerkPoints", nullptr, 0);

    gPMaxUnit = pmax;
    gPMaxUnitPtr = reinterpret_cast<uintptr_t>(pmax);
    gPMaxUnitPin = Il2cpp::GC::RetainObject(pmax);

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Created standalone Slot#10 Unit=%p (ID=%s Companions=%d)",
                        pmax, kProjectMaxUniqueId, compList ? ListGetCount(compList) : -1);

    // 7. If player's saved active companion is PROJECT_MAX (and NOT currently fused), auto-summon it cleanly!
    if (pu && gAutoSummonCheckedGm != gmPtr)
    {
        gAutoSummonCheckedGm = gmPtr;
        bool fusionEquipped = gFusionModeActive || (gIsFusionEquippedCb && gIsFusionEquippedCb(pu));
        if (!fusionEquipped)
        {
            if (auto *puUD = ReadObjField(pu, "MyUnitData"))
            {
                if (ReadStrField(puUD, "Current_Companion_ID") == kProjectMaxUniqueId)
                {
                    Vec3 pp = GetWorldPos(GetTransform(pu));
                    Vec2 pot{pp.x - 1.2f, pp.y};
                    auto *idStr = Il2cpp::NewString(kProjectMaxUniqueId);
                    void *sArgs[2] = {&pot, idStr};
                    InvokeMethod(gm, "SummonCompanion", sArgs, 2);
                    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Auto-summoned saved active PROJECT_MAX");
                }
            }
        }
    }
    return pmax;
}

// ============================================================
// Companion Slot #10 Displayer (Cloned into Scrollable Grid & UIManager.ALL_CD)
// Doctor Mando in Slot #9 stays 100% original!
// ============================================================
static void EnsureSlot10CompanionDisplayer(Il2CppObject *gm, Il2CppObject *pmax)
{
    auto *ui = FindSingleton("UIManager");
    if (!ui || !gm || !pmax || !EnsureTexturesBuilt()) return;
    auto *mando = ReadObjField(gm, "Real_Mando");
    if (!mando) return;

    auto *allCD = ReadObjField(ui, "ALL_CD");

    // Fast path: verify existing Slot #10 CD is still registered and bound to pmax
    if (gSlot10CDPtr != 0 && gSlot10CDPin)
    {
        auto *cd = gSlot10CDPin.get();
        if (cd && ReadObjField(cd, "ThisCompanion") == pmax)
        {
            if (allCD) ListAddObj(allCD, cd);
            if (auto *lockGo = ReadObjField(cd, "Locked_Effect"))
                SetActiveGO(lockGo, false);
            return;
        }
        gSlot10CDPtr = 0;
        gSlot10CDPin.reset();
    }

    auto *cdCls = FindClassSmart("CompanionDisplayer", "Assembly-CSharp.dll");
    if (!cdCls) return;

    // Search UIManager.ALL_CD first, then fallback to FindUnityObjectsSnapshot
    Il2CppObject *mandoCD = nullptr;
    Il2CppObject *existing10 = nullptr;
    auto inspectCD = [&](Il2CppObject *cd) {
        if (!cd) return;
        auto *tc = ReadObjField(cd, "ThisCompanion");
        if (tc == pmax) existing10 = cd;
        else if (tc == mando && !mandoCD) mandoCD = cd;
    };
    if (allCD)
    {
        int n = ListGetCount(allCD);
        for (int i = 0; i < n; ++i)
            inspectCD(ListGetItem(allCD, i));
    }
    if (!mandoCD || !existing10)
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cdCls, 32);
        for (auto &sp : snap.objects)
            inspectCD(sp.get());
    }

    if (existing10)
    {
        gSlot10CDPtr = reinterpret_cast<uintptr_t>(existing10);
        gSlot10CDPin = Il2cpp::GC::RetainObject(existing10);
        if (allCD) ListAddObj(allCD, existing10);
        return;
    }
    if (!mandoCD) return;

    auto *mandoCDGo = InvokeMethod(mandoCD, "get_gameObject", nullptr, 0);
    auto *mandoCDTr = GetTransform(mandoCD);
    if (!mandoCDGo || !mandoCDTr) return;
    auto *row3Tr = InvokeMethod(mandoCDTr, "get_parent", nullptr, 0);
    if (!row3Tr) return;
    auto *contentTr = InvokeMethod(row3Tr, "get_parent", nullptr, 0);

    auto getVec2Prop = [&](Il2CppObject *rt, const char *getter) -> Vec2 {
        Vec2 v{0.0f, 0.0f};
        if (rt)
            if (auto *r = InvokeMethod(rt, getter, nullptr, 0))
                v = Il2cpp::GetUnboxedValue<Vec2>(r);
        return v;
    };
    auto copyRectProps = [&](Il2CppObject *dst, Il2CppObject *src) {
        if (!dst || !src) return;
        Vec2 aMin = getVec2Prop(src, "get_anchorMin");
        Vec2 aMax = getVec2Prop(src, "get_anchorMax");
        Vec2 piv  = getVec2Prop(src, "get_pivot");
        Vec2 sDel = getVec2Prop(src, "get_sizeDelta");
        void *aMinA[1] = {&aMin}, *aMaxA[1] = {&aMax}, *pivA[1] = {&piv}, *sDelA[1] = {&sDel};
        InvokeMethod(dst, "set_anchorMin", aMinA, 1);
        InvokeMethod(dst, "set_anchorMax", aMaxA, 1);
        InvokeMethod(dst, "set_pivot", pivA, 1);
        InvokeMethod(dst, "set_sizeDelta", sDelA, 1);
        SetLocalScale(dst, {1.0f, 1.0f, 1.0f});
    };

    // Inspect existing companion rows & columns (e.g. 첫번째 줄 / 두번째 줄 / 세번째 줄 under Content!)
    std::vector<Il2CppObject *> uniqueRowParents;
    Vec2 col1LocalPos = getVec2Prop(mandoCDTr, "get_anchoredPosition");
    float minLocalX = col1LocalPos.x;
    if (allCD)
    {
        int n = ListGetCount(allCD);
        for (int i = 0; i < n; ++i)
        {
            auto *cd = ListGetItem(allCD, i);
            if (!cd) continue;
            auto *tr = GetTransform(cd);
            if (!tr) continue;
            auto *pr = InvokeMethod(tr, "get_parent", nullptr, 0);
            if (pr && std::find(uniqueRowParents.begin(), uniqueRowParents.end(), pr) == uniqueRowParents.end())
                uniqueRowParents.push_back(pr);
            if (pr == row3Tr)
            {
                Vec2 p = getVec2Prop(tr, "get_anchoredPosition");
                if (p.x < minLocalX)
                {
                    minLocalX = p.x;
                    col1LocalPos = p;
                }
            }
        }
    }

    // Create a clean Row 4 container ("Row4_ProjectMAX") inside Content (same parent as Row 1/2/3!)
    // so HorizontalLayoutGroup on Row 3 never pushes Slot #10 off-screen to Column 4!
    Il2CppObject *targetParentTr = row3Tr;
    Vec2 slot10LocalPos = col1LocalPos;
    Vec2 row4Pos{0.0f, 0.0f};
    if (contentTr && uniqueRowParents.size() >= 2)
    {
        auto *row4Go = CreateGameObjectNamed("Row4_ProjectMAX");
        if (row4Go)
        {
            AddComponentByName(row4Go, "UnityEngine.RectTransform");
            auto *row4Tr = GetTransform(row4Go);
            if (row4Tr)
            {
                SetParentKeepLocal(row4Tr, contentTr);
                copyRectProps(row4Tr, row3Tr);
                // Compute vertical step between Row 2 and Row 3 inside Content!
                std::vector<Vec2> rowPositions;
                for (auto *rp : uniqueRowParents)
                    rowPositions.push_back(getVec2Prop(rp, "get_anchoredPosition"));
                std::sort(rowPositions.begin(), rowPositions.end(),
                          [](const Vec2 &a, const Vec2 &b) { return a.y > b.y; });
                Vec2 r3 = rowPositions.back();
                Vec2 r2 = rowPositions[rowPositions.size() - 2];
                float stepY = r3.y - r2.y;
                if (std::fabs(stepY) < 10.0f) stepY = -180.0f;
                row4Pos = {r3.x, r3.y + stepY};
                void *rpA[1] = {&row4Pos};
                InvokeMethod(row4Tr, "set_anchoredPosition", rpA, 1);
                targetParentTr = row4Tr;
            }
        }
    }

    auto *cloneGo = InstantiateObject(mandoCDGo);
    if (!cloneGo) return;
    SetObjectName(cloneGo, "CompanionDisplayer_ProjectMAX");
    auto *cloneTr = GetTransform(cloneGo);
    if (cloneTr)
    {
        SetParentKeepLocal(cloneTr, targetParentTr);
        copyRectProps(cloneTr, mandoCDTr);
        void *posA[1] = {&slot10LocalPos};
        InvokeMethod(cloneTr, "set_anchoredPosition", posA, 1);
    }
    SetActiveGO(cloneGo, true);

    auto *slot10CD = GetComponentByClass(cloneGo, cdCls);
    if (!slot10CD) return;

    // Bind Slot #10 exclusively to our standalone Project M.A.X Unit!
    WriteObjField(slot10CD, "ThisCompanion", pmax);
    if (auto *selGo = ReadObjField(slot10CD, "Select_Effect"))
        SetActiveGO(selGo, false);
    if (auto *lockGo = ReadObjField(slot10CD, "Locked_Effect"))
        SetActiveGO(lockGo, false);

    // Replace ONLY Slot #10's portrait with crisp 32x32 RawImage of Project M.A.X!
    if (auto *img = ReadObjField(slot10CD, "Companion_Portrait"))
    {
        bool en = false;
        void *eArgs[1] = {&en};
        InvokeMethod(img, "set_enabled", eArgs, 1);
        UColor clear{1.0f, 1.0f, 1.0f, 0.0f};
        void *cArgs[1] = {&clear};
        InvokeMethod(img, "set_color", cArgs, 1);

        if (auto *pTr = GetTransform(img))
        {
            auto *go = CreateGameObjectNamed("PMax_PortraitRaw");
            auto *raw = AddComponentByName(go, "UnityEngine.UI.RawImage");
            auto *rt = GetTransform(go);
            if (raw && rt)
            {
                SetParentKeepLocal(rt, pTr);
                Vec2 a0{0.0f, 0.0f}, a1{1.0f, 1.0f}, z{0.0f, 0.0f};
                void *a0Args[1] = {&a0}, *a1Args[1] = {&a1}, *zArgs[1] = {&z};
                InvokeMethod(rt, "set_anchorMin", a0Args, 1);
                InvokeMethod(rt, "set_anchorMax", a1Args, 1);
                InvokeMethod(rt, "set_anchoredPosition", zArgs, 1);
                InvokeMethod(rt, "set_sizeDelta", zArgs, 1);
                SetLocalScale(rt, {1.0f, 1.0f, 1.0f});
                void *txArgs[1] = {gTex.portrait};
                InvokeMethod(raw, "set_texture", txArgs, 1);
                bool rc = false;
                void *rcArgs[1] = {&rc};
                InvokeMethod(raw, "set_raycastTarget", rcArgs, 1);
            }
        }
    }

    // Register Slot #10 into UIManager.ALL_CD so selection border, unlock check & Hire/SendBack work natively!
    if (allCD) ListAddObj(allCD, slot10CD);

    // Rebuild ScrollRect Content layout if it uses a VerticalLayoutGroup / ContentSizeFitter
    if (contentTr)
    {
        if (auto *lrCls = Il2cpp::FindClass("UnityEngine.UI.LayoutRebuilder"))
        {
            if (auto *m = FindMethodNG(lrCls, "ForceRebuildLayoutImmediate", 1))
            {
                void *a[1] = {contentTr};
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(m, nullptr, a, &exc);
            }
        }
    }

    gSlot10CDPtr = reinterpret_cast<uintptr_t>(slot10CD);
    gSlot10CDPin = Il2cpp::GC::RetainObject(slot10CD);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Created Row4 Slot#10 CD=%p (ALL_CD=%d rows=%zu row4Pos=(%.1f,%.1f) localPos=(%.1f,%.1f) content=%s)",
                        slot10CD, allCD ? ListGetCount(allCD) : -1, uniqueRowParents.size(),
                        row4Pos.x, row4Pos.y, slot10LocalPos.x, slot10LocalPos.y,
                        contentTr ? ReadUnityObjectName(contentTr).c_str() : "null");
}

// ============================================================
// Responsive 2-Direction Flipping + Foreground Arm Sync
// Directly mirrors Unit::LookAt (FlipPart + CounterFlipPart + LookingRight)
// so Project M.A.X ALWAYS flips cleanly Left/Right just like the player!
// ============================================================
static void SetUnitFacingDirect(Il2CppObject *u, bool wantRight)
{
    if (!u) return;
    WriteValField<bool>(u, "LookingRight", wantRight);
    if (auto *fp = ReadObjField(u, "FlipPart"))
    {
        Vec3 fs = GetLocalScale(fp);
        float absX = std::fabs(fs.x);
        if (absX < 0.01f) absX = 1.0f;
        float wantX = wantRight ? absX : -absX;
        if (std::fabs(fs.x - wantX) > 0.001f)
            SetLocalScale(fp, {wantX, fs.y, fs.z});
    }
    if (auto *cfp = ReadObjField(u, "CounterFlipPart"))
    {
        Vec3 cs = GetLocalScale(cfp);
        float cAbsX = std::fabs(cs.x);
        if (cAbsX < 0.01f) cAbsX = 1.0f;
        // CounterFlipPart cancels FlipPart's negative X so HP bars / text stay upright!
        float cWantX = wantRight ? cAbsX : -cAbsX;
        if (std::fabs(cs.x - cWantX) > 0.001f)
            SetLocalScale(cfp, {cWantX, cs.y, cs.z});
    }
}

static void UpdateDirectionalFacingAndArms(Il2CppObject *pmax, Il2CppObject *pu, float dx, int uState)
{
    if (!pmax || !gRig.built) return;
    bool lookR = true;
    ReadValField<bool>(pmax, "LookingRight", lookR);
    if (!gHasCommittedFace)
    {
        gCommittedFaceRight = lookR;
        gHasCommittedFace = true;
    }

    if (gCinematicActive || gDevourActive || !gDevourQueue.empty() || gShowcasePendingFireSkill != 0 ||
        gLoanActive || gDaiActive || gRoarActive)
    {
        gCommittedFaceRight = lookR;
    }
    else
    {
        bool wantLookR = gCommittedFaceRight;
        if (gAiHasFaceOverride)
        {
            wantLookR = gAiWantFaceRight;
        }
        else if (uState != 2 /*Attacking*/)
        {
            if (std::fabs(dx) > 0.025f)
            {
                wantLookR = (dx > 0.0f);
            }
            else if (pu && uState == 0 /*Idle*/ && gCachedNearbyEnemies.empty())
            {
                bool puLookR = gCommittedFaceRight;
                if (ReadValField<bool>(pu, "LookingRight", puLookR))
                    wantLookR = puLookR;
            }
        }
        if (wantLookR != gCommittedFaceRight && gFaceFlipCooldown <= 0.0f)
        {
            gCommittedFaceRight = wantLookR;
            gFaceFlipCooldown = 0.38f;
        }
    }

    // Apply committed direction cleanly without rapid per-frame oscillation!
    SetUnitFacingDirect(pmax, gCommittedFaceRight);

    // Swap foreground/background arms:
    //   Right (forward): Right arm (green Hulk + Riot blade) in FRONT, Left Venom arm behind
    //   Left (backward): Rig flipped Left + Left Venom arm in FRONT, Right arm behind!
    ApplyArmSideForFacing(gCommittedFaceRight);
}

using SelectCompanionFn = void (*)(void *, void *, const MethodInfo *);
static std::atomic<SelectCompanionFn> gOrigSelectComp{nullptr};

static void Hook_ThisCompanionDisplayerIsSelected(void *self, void *thisCD, const MethodInfo *method)
{
    if (auto orig = gOrigSelectComp.load(std::memory_order_acquire))
        orig(self, thisCD, method);
    if (!self || !thisCD) return;

    auto *tc = ReadObjField(reinterpret_cast<Il2CppObject *>(thisCD), "ThisCompanion");
    if (!tc) return;
    auto *ud = ReadObjField(tc, "MyUnitData");
    if (!ud || ReadStrField(ud, "Unique_ID") != kProjectMaxUniqueId)
        return; // Leave Doctor Mando (Slot #9) and all other companions 100% original!

    LoadPersist();
    auto *ui = reinterpret_cast<Il2CppObject *>(self);
    auto setText = [&](const char *field, const std::string &val) {
        if (auto *t = ReadObjField(ui, field))
        {
            bool rt = true;
            void *rtA[1] = {&rt};
            InvokeMethod(t, "set_supportRichText", rtA, 1);
            auto *s = Il2cpp::NewString(val.c_str());
            void *a[1] = {s};
            InvokeMethod(t, "set_text", a, 1);
        }
    };
    // Only write CompanionName & CompanionDesc (matching native ThisCompanionDisplayerIsSelected;
    // NEVER touch CompanionHP / CompanionDMG which overlap the scroll area!).
    setText("CompanionName", BuildDisplayNameRich());
    setText("CompanionDesc", BuildCompanionDescRich());
}

// ============================================================
// Kill Counter Hook on Unit::MakeItDead
// ============================================================
using MakeItDeadFn = void (*)(void *, const MethodInfo *);
static std::atomic<MakeItDeadFn> gOrigMakeItDead{nullptr};

static void Hook_UnitMakeItDead(void *self, const MethodInfo *method)
{
    if (self)
    {
        auto *u = reinterpret_cast<Il2CppObject *>(self);
        if (u == gPMaxUnit)
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Hook_UnitMakeItDead called on M.A.X (%p)", self);
        }
        auto *ud = ReadObjField(u, "MyUnitData");
        int team = 0;
        if (ud && ReadValField<int>(ud, "Team", team) && team != 1)
        {
            uintptr_t ptr = reinterpret_cast<uintptr_t>(self);
            bool seen = false;
            for (uintptr_t p : gDeadRing)
                if (p == ptr) { seen = true; break; }
            if (!seen)
            {
                gDeadRing[gDeadRingIdx] = ptr;
                gDeadRingIdx = (gDeadRingIdx + 1) & 63;
                gPendingKills.fetch_add(1, std::memory_order_relaxed);
                if ((gFusionModeActive || gLastActiveMaxUnit != nullptr) && u != gDevourTarget)
                {
                    int eCls = 0;
                    ReadValField<int>(ud, "MyEnemyClass", eCls);
                    int evoPts = (eCls == 2) ? 10 : ((eCls == 1) ? 5 : 1);
                    gPendingFusionEvoPts.fetch_add(evoPts, std::memory_order_relaxed);
                }
            }
        }
    }
    if (auto orig = gOrigMakeItDead.load(std::memory_order_acquire))
        orig(self, method);
}

static std::atomic<bool> gHooksInstalled{false};

static void InstallHooks()
{
    if (gHooksInstalled.exchange(true))
        return;

    if (auto *uiCls = FindClassSmart("UIManager", "Assembly-CSharp.dll"))
    {
        if (auto *m = FindMethodNG(uiCls, "ThisCompanionDisplayerIsSelected", 1))
        {
            if (m->methodPointer)
            {
                void *tramp = nullptr;
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_ThisCompanionDisplayerIsSelected), &tramp) == 0 && tramp)
                    gOrigSelectComp.store(reinterpret_cast<SelectCompanionFn>(tramp), std::memory_order_release);
            }
        }
    }
    if (auto *unitCls = FindClassSmart("Unit", "Assembly-CSharp.dll"))
    {
        if (auto *m = FindMethodNG(unitCls, "MakeItDead", 0))
        {
            if (m->methodPointer)
            {
                void *tramp = nullptr;
                if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_UnitMakeItDead), &tramp) == 0 && tramp)
                    gOrigMakeItDead.store(reinterpret_cast<MakeItDeadFn>(tramp), std::memory_order_release);
            }
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: hooks installed (compUI=%d kill=%d)",
                        gOrigSelectComp.load() ? 1 : 0, gOrigMakeItDead.load() ? 1 : 0);
}

// ============================================================
// V9 Procedural 2-Joint Hulk-Crouch Pose & Stomp Walk Animation
// ============================================================
static void TickHulkPoseAnim(float dt)
{
    if (!gRig.built) return;
    float m = gSmoothedMove;
    float sprint = (gBikeChase.active && !gFusionModeActive && std::fabs(gBikeChase.velX) > 0.12f)
        ? std::clamp(0.35f + 0.65f * gBikeChase.speedFrac, 0.0f, 1.0f)
        : 0.0f;
    float breath = std::sin(gAnimTime * 2.8f);
    float walkPhase = gWalkCyclePhase;
    float s1 = std::sin(walkPhase);
    float c1 = std::cos(walkPhase);

    if (gLeapPhase == kLeapNone)
    {
        // 1. Wide hunched V15 Hulk torso breathing & aggressive forward sprint lean when chasing Tron Bike
        if (gRig.bodyTr && !gDevourActive && !gDaiActive && gNormalSlashTimer <= 0.0f)
        {
            float bodyRot = -11.0f - 3.0f * m - 15.0f * sprint + (1.2f * breath) + ((2.5f * m + 3.0f * sprint) * std::fabs(s1));
            float bodyY = +0.030f + 0.008f * breath - 0.012f * m * std::fabs(s1) - 0.024f * sprint;
            if (gRoarActive) bodyRot += 10.0f * std::sin((gRoarTimer / 0.78f) * 3.14159f);
            SetLocalPos(gRig.bodyTr, {+0.020f + 0.018f * sprint, bodyY, 0.0f});
            SetLocalEuler(gRig.bodyTr, {0, 0, bodyRot});
            if (gRig.pelvisTr)
            {
                SetLocalPos(gRig.pelvisTr, {-0.020f, -0.190f + 0.004f * breath - 0.010f * sprint, 0.0f});
                SetLocalEuler(gRig.pelvisTr, {0, 0, bodyRot * 0.4f});
            }
        }

        // 2. Head rigidly attached inside Body's neck collar (ZERO detachment!) + Lower Jaw breathing!
        if (gRig.headTr && !gDevourActive && !gRoarActive)
        {
            SetLocalPos(gRig.headTr, {+0.155f, +0.168f, 0.0f});
            SetLocalEuler(gRig.headTr, {0, 0, +7.0f + 6.0f * sprint + 2.5f * breath});
            SetLocalScale(gRig.headTr, {0.96f, 0.96f, 1.0f});
        }
        if (gRig.jawTr && !gDevourActive && !gRoarActive)
        {
            SetLocalEuler(gRig.jawTr, {0, 0, -5.5f - 4.0f * sprint + 2.5f * breath});
            SetLocalScale(gRig.jawTr, {0.98f, 0.98f, 1.0f});
        }

        // 3. 2-Joint V14/V17 Legs with strict anatomical forward-folding knee kinematics (localShin <= 0 ALWAYS!)
        if (!gDaiActive && gNormalSlashTimer <= 0.0f)
        {
            float thSwing = 28.0f + 22.0f * sprint;
            float kneeFold = 40.0f + 16.0f * sprint;
            float thF = (1.0f - m) * (+20.0f) + m * (-4.0f - 6.0f * sprint + thSwing * c1);
            float rSwing = std::max(0.0f, -s1);
            float bendF = (1.0f - m) * 23.0f + m * (16.0f * std::max(0.0f, c1) * (1.0f - rSwing) + kneeFold * rSwing + 6.0f * std::max(0.0f, -c1));
            float thB = (1.0f - m) * (-24.0f) + m * (-4.0f - 6.0f * sprint - thSwing * c1);
            float lSwing = std::max(0.0f, s1);
            float bendB = (1.0f - m) * 4.0f + m * (16.0f * std::max(0.0f, -c1) * (1.0f - lSwing) + kneeFold * lSwing + 6.0f * std::max(0.0f, c1));

            if (gRig.frontThighTr) SetLocalEuler(gRig.frontThighTr, {0, 0, thF});
            if (gRig.frontShinTr)  SetLocalEuler(gRig.frontShinTr,  {0, 0, -bendF});
            if (gRig.backThighTr)  SetLocalEuler(gRig.backThighTr,  {0, 0, thB});
            if (gRig.backShinTr)   SetLocalEuler(gRig.backShinTr,   {0, 0, -bendB});
        }

        // 4. 2-Joint Left Arm (Massive Black Venom Arm — vigorous forward/back pump when hyper-sprinting!)
        if (!gLoanActive && gNormalSlashTimer <= 0.0f)
        {
            if (gRig.leftUpperTr)
            {
                float luRot = +24.0f + 2.5f * breath + (18.0f + 18.0f * sprint) * m * c1;
                if (gRoarActive) luRot += 22.0f * std::sin((gRoarTimer / 0.78f) * 3.14159f);
                SetLocalEuler(gRig.leftUpperTr, {0, 0, luRot});
                SetLocalScale(gRig.leftUpperTr, {1.08f, 1.08f, 1.0f});
            }
            if (gRig.leftFistTr)
            {
                float lfRot = -28.0f - 10.0f * sprint - 4.0f * breath - (10.0f + 8.0f * sprint) * m * c1;
                SetLocalEuler(gRig.leftFistTr, {0, 0, lfRot});
                SetLocalScale(gRig.leftFistTr, {1.00f, 1.00f, 1.0f});
            }
        }

        // 5. 2-Joint Right Arm + V22 Straight Fishtail Lance (pumps dynamically during sprint!)
        if (!gDaiActive && gNormalSlashTimer <= 0.0f)
        {
            if (gRig.rightUpperTr)
            {
                float ruRot = -14.0f - 2.5f * breath - (12.0f + 18.0f * sprint) * m * c1;
                if (gRoarActive) ruRot -= 18.0f * std::sin((gRoarTimer / 0.78f) * 3.14159f);
                SetLocalEuler(gRig.rightUpperTr, {0, 0, ruRot});
            }
            if (gRig.rightForeTr)
                SetLocalEuler(gRig.rightForeTr, {0, 0, +26.0f + 8.0f * sprint + 3.0f * breath + 4.0f * m * c1});
            SetRiotBladeVisual(false, 0.84f, -88.0f);
        }
    }

    // 6. V27 Body-Only Smooth Original Mutation Glow breathing pulse (`#73FF42` + `#FCFFB6` aura ONLY on body, ZERO tentacles/blade!)
    float glowPulse = 0.5f + 0.5f * std::sin(gAnimTime * 4.2f);
    float glowAlpha = 0.44f + 0.24f * glowPulse;
    UColor gc{
        0.72f + 0.26f * glowPulse,
        1.00f,
        0.52f + 0.22f * glowPulse,
        glowAlpha
    };
    void *gcA[1] = {&gc};
    for (auto *rawG : gRig.glowRawList)
    {
        if (rawG)
            InvokeMethod(rawG, "set_color", gcA, 1);
    }
}

// ============================================================
// Innate Obstacle Super Leap: Squat -> Super-High Parabolic Jump -> Knee Shock Compression & Upright Stand
// ============================================================
static void RestoreLeapRbPhysics(Il2CppObject *mando)
{
    if (!gLeapRbHadBackup) return;
    gLeapRbHadBackup = false;
    if (!mando || !IsUnityTexAlive(mando)) return;
    if (auto *rb = ReadObjField(mando, "MyRB"))
    {
        bool sim = gLeapRbWasSimulated;
        void *sA[1] = {&sim};
        InvokeMethod(rb, "set_simulated", sA, 1);
        Vec2 zero{0.0f, 0.0f};
        void *vA[1] = {&zero};
        InvokeMethod(rb, "set_velocity", vA, 1);
    }
}

static void StartSuperLeap(Il2CppObject *mando, float dir, float forwardDist, float peakHeight = 0.45f)
{
    if (!mando || !IsUnityTexAlive(mando) || gLeapPhase != kLeapNone) return;
    auto *mTr = GetTransform(mando);
    if (!mTr) return;

    gLeapPhase = kLeapCrouch;
    gLeapTimer = 0.0f;
    gLeapDir = (dir >= 0.0f) ? 1.0f : -1.0f;
    gLeapPeakHeight = std::clamp(peakHeight, 0.34f, 0.56f);
    gWalkStuckTimer = 0.0f;
    gWalkStuckDir = 0.0f;
    gLeapStartPos = GetWorldPos(mTr);
    gLeapEndPos = {gLeapStartPos.x + gLeapDir * forwardDist, gLeapStartPos.y, gLeapStartPos.z};

    bool faceR = (gLeapDir > 0.0f);
    gCommittedFaceRight = faceR;
    gHasCommittedFace = true;
    SetUnitFacingDirect(mando, faceR);
    ApplyArmSideForFacing(faceR);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: SuperLeap start dir=%.0f dist=%.2f peak=%.2f", gLeapDir, forwardDist, gLeapPeakHeight);
}

static void TickSuperLeap(Il2CppObject *mando, float dt)
{
    if (gLeapPhase == kLeapNone)
    {
        if (gLeapCooldown > 0.0f)
            gLeapCooldown = std::max(0.0f, gLeapCooldown - dt);
        return;
    }
    if (!mando || !IsUnityTexAlive(mando) || !gRig.built)
    {
        RestoreLeapRbPhysics(mando);
        gLeapPhase = kLeapNone;
        gLeapTimer = 0.0f;
        return;
    }

    auto *mTr = GetTransform(mando);
    if (!mTr)
    {
        RestoreLeapRbPhysics(mando);
        gLeapPhase = kLeapNone;
        return;
    }

    gLeapTimer += dt;
    auto zeroVel = [&]() {
        if (auto *rb = ReadObjField(mando, "MyRB"))
        {
            Vec2 zero{0.0f, 0.0f};
            void *vA[1] = {&zero};
            InvokeMethod(rb, "set_velocity", vA, 1);
        }
    };
    auto playSound = [&](const char *primary, const char *fallback, float mult) {
        if (auto *sm = FindSingleton("SoundManager"))
        {
            Il2CppObject *clip = ReadObjField(sm, primary);
            if (!clip && fallback) clip = ReadObjField(sm, fallback);
            if (clip)
            {
                Vec3 p = GetWorldPos(mTr);
                Vec2 p2{p.x, p.y};
                float m = mult;
                void *pArgs[3] = {clip, &p2, &m};
                if (auto *pm = FindMethodNG(Il2cpp::GetObjectClass(sm), "PlayThis", 3))
                {
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvoke(pm, sm, pArgs, &exc);
                }
            }
        }
    };
    auto poseLimbs = [&](float rootYOff, float bodyRot, float bodyYOff, float thF, float bendF, float thB, float bendB,
                         float luRot, float lfRot, float ruRot, float rfRot, float btDelta) {
        if (gRig.rigRootTr) SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY + rootYOff, 0.0f});
        if (gRig.bodyTr)
        {
            SetLocalPos(gRig.bodyTr, {+0.020f, +0.030f + bodyYOff, 0.0f});
            SetLocalEuler(gRig.bodyTr, {0, 0, bodyRot});
        }
        if (gRig.pelvisTr)
        {
            SetLocalPos(gRig.pelvisTr, {-0.020f, -0.190f + bodyYOff * 0.4f, 0.0f});
            SetLocalEuler(gRig.pelvisTr, {0, 0, bodyRot * 0.4f});
        }
        if (gRig.headTr) SetLocalEuler(gRig.headTr, {0, 0, +7.0f - bodyRot * 0.30f});
        if (gRig.frontThighTr) SetLocalEuler(gRig.frontThighTr, {0, 0, thF});
        if (gRig.frontShinTr)  SetLocalEuler(gRig.frontShinTr,  {0, 0, -std::max(2.0f, bendF)});
        if (gRig.backThighTr)  SetLocalEuler(gRig.backThighTr,  {0, 0, thB});
        if (gRig.backShinTr)   SetLocalEuler(gRig.backShinTr,   {0, 0, -std::max(2.0f, bendB)});
        if (gRig.leftUpperTr && !gLoanActive)  SetLocalEuler(gRig.leftUpperTr,  {0, 0, luRot});
        if (gRig.leftFistTr && !gLoanActive)   SetLocalEuler(gRig.leftFistTr,   {0, 0, lfRot});
        if (gRig.rightUpperTr && !gDaiActive)  SetLocalEuler(gRig.rightUpperTr, {0, 0, ruRot});
        if (gRig.rightForeTr && !gDaiActive)   SetLocalEuler(gRig.rightForeTr,  {0, 0, rfRot});
        static constexpr float kBtBase[4] = {-6.0f, +8.0f, -4.0f, +6.0f};
        for (int i = 0; i < 4; ++i)
            if (gRig.btTr[i]) SetLocalEuler(gRig.btTr[i], {0, 0, kBtBase[i] + btDelta});
    };

    if (gLeapPhase == kLeapCrouch)
    {
        SetWorldPos(mTr, gLeapStartPos);
        zeroVel();
        float u = std::clamp(gLeapTimer / 0.32f, 0.0f, 1.0f);
        float s = u * u * (3.0f - 2.0f * u);
        poseLimbs(-0.14f * s, -11.0f - 19.0f * s, -0.045f * s,
                  20.0f + 26.0f * s, 23.0f + 52.0f * s,
                  -24.0f + 42.0f * s, 4.0f + 66.0f * s,
                  +24.0f - 44.0f * s, -28.0f - 14.0f * s,
                  -14.0f - 38.0f * s, +26.0f + 20.0f * s, -12.0f * s);
        if (gLeapTimer >= 0.32f)
        {
            gLeapPhase = kLeapAir;
            gLeapTimer = 0.0f;
            if (auto *rb = ReadObjField(mando, "MyRB"))
            {
                bool sim = true;
                if (auto *sr = InvokeMethod(rb, "get_simulated", nullptr, 0))
                    sim = Il2cpp::GetUnboxedValue<bool>(sr);
                gLeapRbWasSimulated = sim;
                gLeapRbHadBackup = true;
                bool off = false;
                void *sA[1] = {&off};
                InvokeMethod(rb, "set_simulated", sA, 1);
            }
            playSound("JumpSound", "SwingSound", 1.10f);
        }
    }
    else if (gLeapPhase == kLeapAir)
    {
        float u = std::clamp(gLeapTimer / 0.64f, 0.0f, 1.0f);
        float x = gLeapStartPos.x + (gLeapEndPos.x - gLeapStartPos.x) * u;
        float y = gLeapStartPos.y + gLeapPeakHeight * 4.0f * u * (1.0f - u);
        SetWorldPos(mTr, {x, y, gLeapStartPos.z});

        auto lerpf = [](float a, float b, float t) { return a + (b - a) * t; };
        if (u < 0.25f)
        {
            float t = u / 0.25f;
            poseLimbs(0.0f, lerpf(-30.0f, +6.0f, t), lerpf(-0.045f, +0.015f, t),
                      lerpf(+46.0f, -16.0f, t), lerpf(75.0f, 14.0f, t),
                      lerpf(+18.0f, -34.0f, t), lerpf(70.0f, 12.0f, t),
                      lerpf(-20.0f, +52.0f, t), lerpf(-42.0f, -14.0f, t),
                      lerpf(-52.0f, +36.0f, t), lerpf(+46.0f, +12.0f, t), lerpf(-12.0f, +22.0f, t));
        }
        else if (u < 0.78f)
        {
            float t = (u - 0.25f) / 0.53f;
            poseLimbs(0.0f, lerpf(+6.0f, -22.0f, t), lerpf(+0.015f, -0.010f, t),
                      lerpf(-16.0f, +42.0f, t), lerpf(14.0f, 62.0f, t),
                      lerpf(-34.0f, -18.0f, t), lerpf(12.0f, 38.0f, t),
                      lerpf(+52.0f, +36.0f, t), lerpf(-14.0f, -32.0f, t),
                      lerpf(+36.0f, +10.0f, t), lerpf(+12.0f, +28.0f, t), lerpf(+22.0f, +16.0f, t));
        }
        else
        {
            float t = (u - 0.78f) / 0.22f;
            poseLimbs(0.0f, lerpf(-22.0f, -18.0f, t), lerpf(-0.010f, -0.015f, t),
                      lerpf(+42.0f, +28.0f, t), lerpf(62.0f, 26.0f, t),
                      lerpf(-18.0f, -12.0f, t), lerpf(38.0f, 18.0f, t),
                      lerpf(+36.0f, +14.0f, t), lerpf(-32.0f, -24.0f, t),
                      lerpf(+10.0f, -20.0f, t), lerpf(+28.0f, +30.0f, t), lerpf(+16.0f, -8.0f, t));
        }

        if (gLeapTimer >= 0.64f)
        {
            SetWorldPos(mTr, gLeapEndPos);
            RestoreLeapRbPhysics(mando);
            gLeapPhase = kLeapLand;
            gLeapTimer = 0.0f;
            playSound("FootBoom", "JumpSound", 1.45f);
            if (auto *cam = FindSingleton("CameraManager"))
            {
                float dur = 0.24f, power = 1.15f;
                void *sArgs[2] = {&dur, &power};
                InvokeMethod(cam, "Main_CamShake_NOCD", sArgs, 2);
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: SuperLeap LANDED THUD at x=%.2f", gLeapEndPos.x);
        }
    }
    else if (gLeapPhase == kLeapLand)
    {
        SetWorldPos(mTr, gLeapEndPos);
        zeroVel();
        if (gLeapTimer < 0.18f)
        {
            float c = std::sin(std::clamp(gLeapTimer / 0.18f, 0.0f, 1.0f) * 1.570796f);
            poseLimbs(-0.13f * c, -18.0f - 10.0f * c, -0.015f - 0.027f * c,
                      28.0f + 16.0f * c, 26.0f + 46.0f * c,
                      -12.0f + 28.0f * c, 18.0f + 50.0f * c,
                      +14.0f - 24.0f * c, -24.0f - 12.0f * c,
                      -20.0f - 18.0f * c, +30.0f + 14.0f * c, -14.0f * c);
        }
        else
        {
            float v = std::clamp((gLeapTimer - 0.18f) / 0.32f, 0.0f, 1.0f);
            float r = 1.0f - (1.0f - v) * (1.0f - v);
            poseLimbs(-0.13f * (1.0f - r) + 0.010f * r, -28.0f + 24.0f * r, -0.042f * (1.0f - r) + 0.008f * r,
                      44.0f - 30.0f * r, 72.0f - 56.0f * r,
                      16.0f - 34.0f * r, 68.0f - 58.0f * r,
                      -10.0f + 32.0f * r, -36.0f + 10.0f * r,
                      -38.0f + 26.0f * r, +44.0f - 20.0f * r, -14.0f * (1.0f - r));
        }

        if (gLeapTimer >= 0.50f)
        {
            gLeapPhase = kLeapNone;
            gLeapTimer = 0.0f;
            gLeapCooldown = 0.65f;
            if (gRig.rigRootTr) SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY, 0.0f});
            RestoreLeapRbPhysics(mando);
        }
    }
}

// ============================================================
// Native Cinematic Mode + Dynamic Zoomed-Out POV & Camera Tracking + All-4-Skills Continuous Reel!
// - Skill 1 (Roar):   1.20x POV centered on M.A.X + WarMachine (Roar SFX + Screen Shake + 2s Fear/Stun!)
// - Skill 2 (Flurry): 1.65x wide POV -> focuses M.A.X wind-up, then smoothly tracks flying crescent slash waves across all 3 WarMachines until eliminated!
// - Skill 3 (Cleave): 1.90x extra-wide POV -> frames M.A.X + all 3 WarMachines + high sky so full skyward launch arc is 100% visible!
// - Skill 4 (Devour): 1.15x POV centered on M.A.X for dramatic 5.0s moving-jaw chew + swallow!
// - Skill 5 (Reel):   Runs Skills 1 -> 2 -> 3 -> 4 seamlessly in ONE unbroken Cinematic Mode video take!
// ============================================================
static Il2CppObject *EnsureCamAnchor(Vec3 initialPos)
{
    if (!gCamAnchorTr || !IsUnityTexAlive(gCamAnchorTr))
    {
        gCamAnchorPins.clear();
        gCamAnchorTr = nullptr;
        if (auto *go = CreateGameObjectNamed("PMax_CamAnchor"))
        {
            gCamAnchorTr = GetTransform(go);
            PinManagedObj(gCamAnchorPins, go);
            PinManagedObj(gCamAnchorPins, gCamAnchorTr);
        }
    }
    if (gCamAnchorTr)
    {
        gCamAnchorPos = initialPos;
        SetWorldPos(gCamAnchorTr, initialPos);
    }
    return gCamAnchorTr;
}

static void ApplyCinematicZoom(float mult)
{
    if (auto *cam = FindSingleton("CameraManager"))
    {
        float targetSize = gCinematicBasePOV * mult;
        void *zArgs[1] = {&targetSize};
        InvokeMethod(cam, "Cam_Zoom", zArgs, 1);
    }
}

static void SetPlayerVisualsHidden(bool hide)
{
    if (hide)
    {
        if (!gHiddenPlayerGOs.empty()) return;
        auto *pu = GetPlayerUnit();
        if (!pu) return;
        auto hideTrGo = [&](Il2CppObject *trOrGo, bool isGo) {
            if (!trOrGo) return;
            auto *go = isGo ? trOrGo : InvokeMethod(trOrGo, "get_gameObject", nullptr, 0);
            if (!go) return;
            bool act = false;
            if (auto *r = InvokeMethod(go, "get_activeSelf", nullptr, 0))
                act = Il2cpp::GetUnboxedValue<bool>(r);
            if (act)
            {
                SetActiveGO(go, false);
                gHiddenPlayerGOs.push_back({go, Il2cpp::GC::RetainObject(go)});
            }
        };
        hideTrGo(ReadObjField(pu, "FlipPart"), false);
        hideTrGo(ReadObjField(pu, "CounterFlipPart"), false);
        hideTrGo(ReadObjField(pu, "MyHPBar"), true);
        hideTrGo(ReadObjField(pu, "Ally_HPBar_GO"), true);
        if (auto *sh = FindChildByNameRecursive(GetTransform(pu), "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90"))
            hideTrGo(sh, false);
    }
    else
    {
        for (auto &e : gHiddenPlayerGOs)
            if (e.obj && IsUnityTexAlive(e.obj))
                SetActiveGO(e.obj, true);
        gHiddenPlayerGOs.clear();
    }
}

static void EnterShowcaseCinematic(Il2CppObject *pmax, int skillId, bool showBlackBars = true)
{
    if (!pmax) return;
    Vec3 mp = GetWorldPos(GetTransform(pmax));
    if (!gCinematicActive)
    {
        // Anchor starting X for showcase framing (Scene 5 Super Leap moves forward from here!)
        gCinematicMaxAnchorPos = mp;
        gCinematicHasMaxAnchor = true;
    }
    if (gLeapPhase == kLeapNone)
    {
        WriteValField<bool>(pmax, "Can_Not_Move", true);
        InvokeMethod(pmax, "Stop_AI", nullptr, 0);
        if (auto *rb = ReadObjField(pmax, "MyRB"))
        {
            Vec2 zero{0.0f, 0.0f};
            void *vA[1] = {&zero};
            InvokeMethod(rb, "set_velocity", vA, 1);
        }
    }

    float initOffX = (skillId == 5) ? (GetFacingSign(pmax) * 0.92f) : 0.0f;
    auto *anchorTr = EnsureCamAnchor({mp.x + initOffX, mp.y + 0.02f, mp.z});
    if (!anchorTr) anchorTr = GetTransform(pmax);

    gCinematicShowBars = showBlackBars;
    if (!gCinematicActive)
    {
        SetPlayerVisualsHidden(true);
        if (auto *ui = FindSingleton("UIManager"))
        {
            InvokeMethod(ui, "HideAllUI", nullptr, 0);
            if (auto *uiDark = ReadObjField(ui, "Cinematic_Darkness"))
                SetActiveGO(uiDark, showBlackBars);
        }
        if (auto *cam = FindSingleton("CameraManager"))
        {
            float basePov = 0.0f;
            if (ReadValField<float>(cam, "BasicPOV", basePov) && basePov > 0.05f && basePov < 25.0f)
                gCinematicBasePOV = basePov;
            else
                gCinematicBasePOV = 0.382f;
            InvokeMethod(cam, "Cam_Set_To_Cinematic", nullptr, 0);
            if (!showBlackBars)
            {
                if (auto *camDark = ReadObjField(cam, "Cinematic_Darkness"))
                    SetActiveGO(camDark, false);
            }
            bool off = false;
            void *tArgs[1] = {&off};
            InvokeMethod(cam, "TrackPlayer", tArgs, 1);
        }
    }
    else if (!showBlackBars)
    {
        if (auto *ui = FindSingleton("UIManager"))
            if (auto *uiDark = ReadObjField(ui, "Cinematic_Darkness"))
                SetActiveGO(uiDark, false);
        if (auto *cam = FindSingleton("CameraManager"))
            if (auto *camDark = ReadObjField(cam, "Cinematic_Darkness"))
                SetActiveGO(camDark, false);
    }

    gCinematicActive = true;
    gCinematicSkillId = skillId;
    gCinematicBannerSkill.store(showBlackBars ? skillId : 0, std::memory_order_release);
    gCinematicUiHideToggle.store(true, std::memory_order_release);
    gCinematicElapsed = 0.0f;
    gCinematicPostHold = 0.0f;
    gCinematicSkillStarted = false;

    // Calibrated to actual BasicPOV (~0.382): crisp wide framing with M.A.X + Boss targets + sky 100% inside viewport!
    float zoomMult = 1.22f;
    if (skillId == 2) zoomMult = 1.65f;      // Steady wide POV (~0.630) keeping M.A.X & Roach Queen framed together
    else if (skillId == 3) zoomMult = 2.05f; // Extra-wide POV (~0.783) for Đại Đao Trảm + 3 Blocking Bosses 2x skyward launch!
    else if (skillId == 4) zoomMult = 1.52f; // Wide framing (~0.581) for Athena in front + M.A.X center + War Machine behind!
    else if (skillId == 5) zoomMult = 1.95f; // Balanced framing (~0.745) capturing takeoff + 2 grounded barricades + +0.46 leap + landing!
    ApplyCinematicZoom(zoomMult);

    if (auto *cam = FindSingleton("CameraManager"))
    {
        void *fArgs[1] = {anchorTr};
        InvokeMethod(cam, "FocusThisTransform", fArgs, 1);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Cinematic Mode active (skill=%d bars=%d zoom=%.2fx basePOV=%.3f targetPOV=%.3f maxAnchorX=%.2f reel=%d/%d)",
                        skillId, showBlackBars ? 1 : 0, zoomMult, gCinematicBasePOV, gCinematicBasePOV * zoomMult,
                        gCinematicMaxAnchorPos.x, gReelActive ? 1 : 0, gReelStep);
}

static void ExitShowcaseCinematic()
{
    if (!gCinematicActive) return;
    gCinematicActive = false;
    gCinematicShowBars = true;
    gCinematicSkillId = 0;
    gCinematicBannerSkill.store(0, std::memory_order_release);
    gCinematicUiHideToggle.store(false, std::memory_order_release);
    gCinematicElapsed = 0.0f;
    gCinematicPostHold = 0.0f;
    gCinematicSkillStarted = false;
    gCinematicHasMaxAnchor = false;
    gReelActive = false;
    gReelStep = 0;
    gReelTransitionTimer = 0.0f;
    gDevourQueue.clear();
    gDevourQueueGapTimer = 0.0f;

    RestoreLeapRbPhysics(gPMaxUnit);
    gLeapPhase = kLeapNone;
    gLeapTimer = 0.0f;

    // Restore Project M.A.X movement & native AI + clean up singleton Athena if still active
    if (gPMaxUnit)
    {
        WriteValField<bool>(gPMaxUnit, "Can_Not_Move", false);
        InvokeMethod(gPMaxUnit, "Stop_AI", nullptr, 0);
    }
    RestoreAndHideSingletonAthena(GetGameManager());

    SetPlayerVisualsHidden(false);

    if (auto *cam = FindSingleton("CameraManager"))
    {
        if (auto *camDark = ReadObjField(cam, "Cinematic_Darkness"))
            SetActiveGO(camDark, false);
        bool on = true;
        void *tArgs[1] = {&on};
        InvokeMethod(cam, "TrackPlayer", tArgs, 1);
        InvokeMethod(cam, "Cam_Set_To_Normal", nullptr, 0);
    }
    if (auto *ui = FindSingleton("UIManager"))
    {
        if (auto *uiDark = ReadObjField(ui, "Cinematic_Darkness"))
            SetActiveGO(uiDark, false);
        InvokeMethod(ui, "UnHideUI", nullptr, 0);
    }
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Exited native Cinematic Mode — M.A.X unlocked, Player visuals, camera, POV & HUD restored");
}

static void ClearAliveTestDummies()
{
    gDevourQueue.clear();
    gDevourQueueGapTimer = 0.0f;
    RestoreAndHideSingletonAthena(GetGameManager());
    for (auto &td : gTestDummies)
    {
        if (!td.unit || !IsUnityTexAlive(td.unit)) continue;
        if (auto *go = InvokeMethod(td.unit, "get_gameObject", nullptr, 0))
            SetActiveGO(go, false);
    }
    gTestDummies.clear();
    for (auto &ob : gTestObstacles)
    {
        if (ob.obj && IsUnityTexAlive(ob.obj))
            SetActiveGO(ob.obj, false);
    }
    gTestObstacles.clear();
}

static Il2CppObject *SpawnShowcaseTargetsForSkill(Il2CppObject *gm, Il2CppObject *pmax, int skillId);

static void BeginShowcaseAct(Il2CppObject *gm, Il2CppObject *pmax, int skillId)
{
    ClearAliveTestDummies();
    EnterShowcaseCinematic(pmax, skillId, gActiveRunCinematic);
    if (gActiveRunDummy)
        SpawnShowcaseTargetsForSkill(gm, pmax, skillId);
    gShowcasePendingFireSkill = skillId;
    // Brief pre-action hold so camera zoom & optional black-bar banner settle cleanly BEFORE action starts!
    gShowcasePostSpawnDelay = 1.05f;
}

static void TickShowcaseCinematic(Il2CppObject *gm, Il2CppObject *pmax, float dt)
{
    if (!gCinematicActive) return;
    gCinematicElapsed += dt;

    if (!gCinematicShowBars)
    {
        if (auto *ui = FindSingleton("UIManager"))
            if (auto *uiDark = ReadObjField(ui, "Cinematic_Darkness"))
                SetActiveGO(uiDark, false);
        if (auto *cam = FindSingleton("CameraManager"))
            if (auto *camDark = ReadObjField(cam, "Cinematic_Darkness"))
                SetActiveGO(camDark, false);
    }

    // Hold Project M.A.X 100% STATIONARY unless Scene 5 Super Leap is actively jumping!
    if (pmax)
    {
        WriteValField<bool>(pmax, "Can_Not_Move", true);
        InvokeMethod(pmax, "Stop_AI", nullptr, 0);
        if (gLeapPhase == kLeapNone)
        {
            if (auto *rb = ReadObjField(pmax, "MyRB"))
            {
                Vec2 zero{0.0f, 0.0f};
                void *vA[1] = {&zero};
                InvokeMethod(rb, "set_velocity", vA, 1);
            }
        }
        if (gCinematicHasMaxAnchor && gCinematicSkillId != 5 && gLeapPhase == kLeapNone)
        {
            if (auto *pmaxTr = GetTransform(pmax))
            {
                Vec3 cur = GetWorldPos(pmaxTr);
                if (std::fabs(cur.x - gCinematicMaxAnchorPos.x) > 0.005f)
                    SetWorldPos(pmaxTr, {gCinematicMaxAnchorPos.x, cur.y, cur.z});
            }
        }

        Vec3 mp = GetWorldPos(GetTransform(pmax));
        float dir = GetFacingSign(pmax);
        Vec3 wantCam{mp.x + dir * 0.15f, mp.y + 0.02f, mp.z};

        if (gCinematicSkillId == 1)
        {
            // Roar: frame M.A.X + Albino Scorpion reacting in 5s Fear & Immobilize!
            wantCam = {mp.x + dir * 0.28f, mp.y + 0.02f, mp.z};
        }
        else if (gCinematicSkillId == 2)
        {
            // Loạn Đao Trảm: Keep steady wide frame on M.A.X + Roach Queen without chasing projectile waves!
            wantCam = {mp.x + dir * 0.45f, mp.y + 0.03f, mp.z};
        }
        else if (gCinematicSkillId == 3)
        {
            // Đại Đao Trảm: Wide zoomed-out frame centered between M.A.X & 3 Blocking Bosses (Xiao/Markus/Nata), lifting +0.26 to capture 2x skyward launch!
            float liftY = (gDaiImpacted ? 0.26f : 0.04f);
            wantCam = {mp.x + dir * 0.68f, mp.y + liftY, mp.z};
        }
        else if (gCinematicSkillId == 4)
        {
            // Course 1: Athena in front (also keep War Machine behind inside frame).
            // Course 2: pan smoothly behind when tentacles grab & hoist War Machine overhead, then center on jaws!
            if (gDevourActive && gDevourTarget != gSingletonAthenaUnit)
            {
                if (gDevourTimer < 1.15f)
                    wantCam = {mp.x - dir * 0.22f, mp.y + 0.10f, mp.z};
                else
                    wantCam = {mp.x + dir * 0.16f, mp.y + 0.04f, mp.z};
            }
            else if (!gDevourActive && (!gDevourQueue.empty() || gDevourQueueGapTimer > 0.0f))
            {
                wantCam = {mp.x - dir * 0.16f, mp.y + 0.05f, mp.z};
            }
            else
            {
                wantCam = {mp.x - dir * 0.08f, mp.y + 0.04f, mp.z};
            }
        }
        else if (gCinematicSkillId == 5)
        {
            // Scene 5 (Obstacle Super Leap): Frame takeoff, both side-by-side barricades on dirt, +0.46f leap arc, and landing!
            // Note: CameraManager.FocusThisTransform already adds ~+0.32f vertical offset above anchorTr.y.
            float airLiftY = (gLeapPhase == kLeapAir) ? 0.06f : 0.02f;
            wantCam = {gCinematicMaxAnchorPos.x + dir * 0.92f, gCinematicMaxAnchorPos.y + airLiftY, mp.z};
        }

        if (auto *anchorTr = EnsureCamAnchor(gCamAnchorPos))
        {
            float lerpT = std::min(1.0f, dt * 6.5f);
            gCamAnchorPos.x += (wantCam.x - gCamAnchorPos.x) * lerpT;
            gCamAnchorPos.y += (wantCam.y - gCamAnchorPos.y) * lerpT;
            gCamAnchorPos.z = wantCam.z;
            SetWorldPos(anchorTr, gCamAnchorPos);

            if (auto *cam = FindSingleton("CameraManager"))
            {
                void *fArgs[1] = {anchorTr};
                InvokeMethod(cam, "FocusThisTransform", fArgs, 1);
            }
        }
    }

    // Wait for reel transition gap between acts if active
    if (gReelTransitionTimer > 0.0f)
    {
        gReelTransitionTimer -= dt;
        if (gReelTransitionTimer <= 0.0f && gReelActive && gReelStep >= 1 && gReelStep <= 5)
            BeginShowcaseAct(gm, pmax, gReelStep);
        return;
    }

    bool anySkillRunning = (gRoarActive || gLoanActive || gDaiActive || gDevourActive ||
                            !gDevourQueue.empty() || gDevourQueueGapTimer > 0.0f ||
                            gShowcasePendingFireSkill != 0 || gSlashWaveTimer > 0.0f ||
                            gLeapPhase != kLeapNone);
    if (anySkillRunning)
    {
        gCinematicSkillStarted = true;
        gCinematicPostHold = 0.0f;
    }
    else if (gCinematicSkillStarted)
    {
        // Hold long enough to show full 5s Fear (Roar), vertical slash finish (Flurry), full skyward launch (Cleave), or standing finish (Leap)!
        float needHold = 0.90f;
        if (gCinematicSkillId == 1) needHold = 2.20f; // Roar 3.0s + 2.2s hold -> full 5.0s Fear & Immobilize visible!
        else if (gCinematicSkillId == 2) needHold = 2.60f; // Hold to show full 3.0s giant slash wound on hit enemy!
        else if (gCinematicSkillId == 3) needHold = 2.35f;
        else if (gCinematicSkillId == 4) needHold = 0.95f;
        else if (gCinematicSkillId == 5) needHold = 1.10f;

        gCinematicPostHold += dt;
        if (gCinematicPostHold >= needHold)
        {
            if (gReelActive && gReelStep < 5)
            {
                gReelStep++;
                gCinematicSkillStarted = false;
                gCinematicPostHold = 0.0f;
                gReelTransitionTimer = 0.55f;
                ClearAliveTestDummies();
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "ProjectMax: Continuous Reel advancing to Act %d/5!", gReelStep);
                return;
            }
            ExitShowcaseCinematic();
            return;
        }
    }

    // Hard safety timeout so Showcase Mode can never get stuck
    float maxTimeout = gReelActive ? 105.0f : 38.0f;
    if (gCinematicElapsed >= maxTimeout)
        ExitShowcaseCinematic();
}

// ============================================================
// Iconic Boss Target Spawner per Showcase Skill:
// - Skill 1 (Abyssal Roar):          Albino Scorpion (susceptible to 5s Fear & Immobilize!)
// - Skill 2 (Chaotic Blade Flurry):  Roach Queen (3 vertical piercing slashes spaced 1.5s apart!)
// - Skill 3 (Colossal Cleave):       3 Blocking PlayerBosses — Xiao, Markus & Nata (Shielded, launched skyward!)
// - Skill 4 (Gluttonous Absorption): Real Native Universal_Athena (activated via SummonAthena / HologramProjector!)
// ============================================================
static Il2CppObject *LoadGameObjectPrefabByResourcePath(const char *path)
{
    if (!path || !*path) return nullptr;
    static Il2CppClass *sResCls = nullptr;
    static MethodInfo *sResLoad2 = nullptr;
    static Il2CppClass *sGoCls = nullptr;
    if (!sResCls) sResCls = Il2cpp::FindClass("UnityEngine.Resources");
    if (!sGoCls) sGoCls = Il2cpp::FindClass("UnityEngine.GameObject");
    if (sResCls && !sResLoad2)
        sResLoad2 = FindMethodNG(sResCls, "Load", 2);
    if (!sResLoad2 || !sGoCls) return nullptr;

    auto *goSysType = Il2cpp::GetTypeObject(Il2cpp::GetClassType(sGoCls));
    auto *sPath = Il2cpp::NewString(path);
    void *lArgs[2] = {sPath, goSysType};
    Il2CppException *exc = nullptr;
    auto *goPrefab = Il2cpp::RuntimeInvoke(sResLoad2, nullptr, lArgs, &exc);
    return (!exc && goPrefab) ? goPrefab : nullptr;
}

static Il2CppObject *LoadUnitPrefabByResourcePath(const char *path)
{
    static Il2CppClass *sUnitCls = nullptr;
    if (!sUnitCls) sUnitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    if (!sUnitCls) return nullptr;
    if (auto *goPrefab = LoadGameObjectPrefabByResourcePath(path))
    {
        if (auto *uComp = GetComponentByClass(goPrefab, sUnitCls))
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Loaded prefab from Resources (%s) -> Unit=%p", path, uComp);
            return uComp;
        }
    }
    return nullptr;
}

static void PrepareAthenaSpriteRenderersRecursive(Il2CppObject *tr, int targetSortOrder, int &srCount)
{
    if (!tr) return;
    static Il2CppClass *sSrCls = nullptr;
    if (!sSrCls) sSrCls = Il2cpp::FindClass("UnityEngine.SpriteRenderer");
    if (sSrCls)
    {
        if (auto *go = InvokeMethod(tr, "get_gameObject", nullptr, 0))
        {
            if (auto *sr = GetComponentByClass(go, sSrCls))
            {
                SavedSRState st;
                st.sr = sr;
                st.pin = Il2cpp::GC::RetainObject(sr);
                if (auto *r = InvokeMethod(sr, "get_sortingOrder", nullptr, 0))
                    st.origOrder = Il2cpp::GetUnboxedValue<int>(r);
                if (auto *r = InvokeMethod(sr, "get_sortingLayerID", nullptr, 0))
                    st.origLayerId = Il2cpp::GetUnboxedValue<int>(r);
                gAthenaSavedSRs.push_back(std::move(st));

                bool en = true;
                void *eA[1] = {&en};
                InvokeMethod(sr, "set_enabled", eA, 1);

                // Ensure full visible alpha (in case hologram dissolve/fade left alpha at 0)
                if (auto *cr = InvokeMethod(sr, "get_color", nullptr, 0))
                {
                    UColor c = Il2cpp::GetUnboxedValue<UColor>(cr);
                    if (c.a < 0.85f)
                    {
                        c.a = 1.0f;
                        void *cA[1] = {&c};
                        InvokeMethod(sr, "set_color", cA, 1);
                    }
                }
                int ord = targetSortOrder;
                void *oA[1] = {&ord};
                InvokeMethod(sr, "set_sortingOrder", oA, 1);
                ++srCount;
            }
        }
    }
    int childCount = 0;
    if (auto *r = InvokeMethod(tr, "get_childCount", nullptr, 0))
        childCount = Il2cpp::GetUnboxedValue<int>(r);
    for (int i = 0; i < childCount; ++i)
    {
        int idx = i;
        void *a[1] = {&idx};
        if (auto *ch = InvokeMethod(tr, "GetChild", a, 1))
            PrepareAthenaSpriteRenderersRecursive(ch, targetSortOrder, srCount);
    }
}

static Il2CppObject *SummonNativeAthenaForShowcase(Il2CppObject *gm, Vec3 spawnPos, bool faceMaxRight)
{
    if (!gm) return nullptr;
    Il2CppObject *athena = ReadObjField(gm, "Universal_Athena");
    Il2CppObject *proj = ReadObjField(gm, "Universal_Athena_Projector");
    if (!athena) return nullptr;

    auto *athenaTr = GetTransform(athena);
    if (!athenaTr) return nullptr;

    gSingletonAthenaUnit = athena;
    gSingletonAthenaProj = proj;
    gSingletonAthenaPins.clear();
    PinManagedObj(gSingletonAthenaPins, athena);
    PinManagedObj(gSingletonAthenaPins, proj);
    gSingletonAthenaOrigPos = GetWorldPos(athenaTr);
    gSingletonAthenaOrigScale = GetLocalScale(athenaTr);
    if (std::fabs(gSingletonAthenaOrigScale.x) < 0.05f) gSingletonAthenaOrigScale = {1.0f, 1.0f, 1.0f};
    gAthenaSavedSRs.clear();

    // Mirror GameManager::SummonAthena(ConvToPlay, Pos, LookRight) cleanly WITHOUT dialogue popup or Animator coroutine crash!
    if (proj)
    {
        if (auto *pgo = InvokeMethod(proj, "get_gameObject", nullptr, 0))
            SetActiveGO(pgo, true);
        if (auto *ptr = GetTransform(proj))
            SetWorldPos(ptr, spawnPos);
        InvokeMethod(proj, "Light_Set_Normal", nullptr, 0);
        if (auto *hLight = ReadObjField(proj, "HologramLight"))
            SetActiveGO(hLight, true);
    }

    if (auto *ago = InvokeMethod(athena, "get_gameObject", nullptr, 0))
        SetActiveGO(ago, true);
    SetWorldPos(athenaTr, spawnPos);
    SetLocalScale(athenaTr, gSingletonAthenaOrigScale);

    // Ensure FlipPart & hologram dissolve shader are 100% re-integrated and visible immediately!
    if (auto *fp = ReadObjField(athena, "FlipPart"))
        if (auto *fpGo = InvokeMethod(fp, "get_gameObject", nullptr, 0))
            SetActiveGO(fpGo, true);
    InvokeMethod(athena, "Reintergrate_Immediately", nullptr, 0);
    InvokeMethod(athena, "ResetColor", nullptr, 0);

    // Position Athena right in front of M.A.X and set sortingOrder to baseOrd+4
    // (sandwiched between M.A.X's Upper Head +3 and Lower Jaw +5 so she is 100% visible inside his jaws!)
    SetWorldPos(athenaTr, spawnPos);
    SetUnitFacingDirect(athena, faceMaxRight);
    int srCount = 0;
    PrepareAthenaSpriteRenderersRecursive(athenaTr, gRig.baseOrd + 4, srCount);

    if (auto *ud = ReadObjField(athena, "MyUnitData"))
    {
        WriteValField<int>(ud, "Team", 1);
        WriteValField<int>(ud, "Team_Stored", 1);
        WriteValField<bool>(ud, "Alive", true);
        WriteValField<int>(ud, "MyEnemyClass", 2 /*Boss*/);
        WriteValField<float>(ud, "Origin_Max_HP", 250000.0f);
        WriteValField<float>(ud, "Current_HP", 250000.0f);
    }
    WriteValField<int>(athena, "CurrentState", 0);
    WriteValField<bool>(athena, "Can_Not_Move", true);
    InvokeMethod(athena, "Stop_AI", nullptr, 0);
    if (auto *rb = ReadObjField(athena, "MyRB"))
    {
        Vec2 zero{0.0f, 0.0f};
        void *vA[1] = {&zero};
        InvokeMethod(rb, "set_velocity", vA, 1);
    }

    bool actInHier = false;
    if (auto *ago = InvokeMethod(athena, "get_gameObject", nullptr, 0))
        if (auto *r = InvokeMethod(ago, "get_activeInHierarchy", nullptr, 0))
            actInHier = Il2cpp::GetUnboxedValue<bool>(r);
    Vec3 nowPos = GetWorldPos(athenaTr);
    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Summoned native Universal_Athena=%p proj=%p activeInHier=%d srCount=%d pos=(%.2f,%.2f)",
                        athena, proj, actInHier ? 1 : 0, srCount, nowPos.x, nowPos.y);
    return athena;
}

static Il2CppObject *SpawnShowcaseTargetsForSkill(Il2CppObject *gm, Il2CppObject *pmax, int skillId)
{
    if (!gm || !pmax) return nullptr;
    gTestDummies.clear();

    Vec3 mp = GetWorldPos(GetTransform(pmax));
    float dir = GetFacingSign(pmax);
    bool faceMaxRight = (dir < 0.0f);

    // Exact ResourceManager keys verified from base_assets.apk/globalgamemanagers!
    static constexpr const char *kAlbinoScorpion  = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/albino scorpion variant";
    static constexpr const char *kXiaoBoss        = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/1. \xed\x9c\xb4\xeb\xa8\xb8\xeb\x85\xb8\xec\x9d\xb4\xeb\x93\x9c/\xed\x94\x8c\xeb\xa0\x88\xec\x9d\xb4\xec\x96\xb4 \xeb\xb2\xa0\xec\x9d\xb4\xec\x8a\xa4 \xeb\xb3\xb4\xec\x8a\xa4\xec\x9c\xa0\xeb\x8b\x9b/#11 xiao - philippines lv.550";
    static constexpr const char *kMarkusBoss      = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/1. \xed\x9c\xb4\xeb\xa8\xb8\xeb\x85\xb8\xec\x9d\xb4\xeb\x93\x9c/\xed\x94\x8c\xeb\xa0\x88\xec\x9d\xb4\xec\x96\xb4 \xeb\xb2\xa0\xec\x9d\xb4\xec\x8a\xa4 \xeb\xb3\xb4\xec\x8a\xa4\xec\x9c\xa0\xeb\x8b\x9b/#15 markus lv.750";
    static constexpr const char *kNataBoss        = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/1. \xed\x9c\xb4\xeb\xa8\xb8\xeb\x85\xb8\xec\x9d\xb4\xeb\x93\x9c/\xed\x94\x8c\xeb\xa0\x88\xec\x9d\xb4\xec\x96\xb4 \xeb\xb2\xa0\xec\x9d\xb4\xec\x8a\xa4 \xeb\xb3\xb4\xec\x8a\xa4\xec\x9c\xa0\xeb\x8b\x9b/#14 nata lv.700";
    static constexpr const char *kRoachQueen      = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/3. \xeb\xb0\x94\xed\x80\xb4\xeb\xb2\x8c\xeb\xa0\x88/roach queen";
    static constexpr const char *kWarMachineBoss  = "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/6. \xec\x9b\x8c\xeb\xa8\xb8\xec\x8b\xa0/warmachine (boss)";
    static constexpr const char *kWarMachineOrigin= "prefabs/1. \xec\x9c\xa0\xeb\x8b\x9b/6. \xec\x9b\x8c\xeb\xa8\xb8\xec\x8b\xa0/warmachine (origin)";

    std::vector<Il2CppObject *> prefabs;
    std::vector<float> offsets;
    float dummyHp = 25000000.0f;
    bool applyBlockGuard = false;
    Il2CppObject *firstUnit = nullptr;

    if (skillId == 1)
    {
        // Skill 1 (Abyssal Roar): Albino Scorpion!
        Il2CppObject *p = LoadUnitPrefabByResourcePath(kAlbinoScorpion);
        if (!p) p = ReadObjField(gm, "Zombie");
        if (p) { prefabs.push_back(p); offsets.push_back(0.62f); }
        dummyHp = 25000000.0f;
    }
    else if (skillId == 2)
    {
        // Skill 2 (Chaotic Blade Flurry — Loạn Đao Trảm): Roach Queen!
        Il2CppObject *p = LoadUnitPrefabByResourcePath(kRoachQueen);
        if (!p) p = ReadObjField(gm, "Cocka_Queen");
        if (!p) p = ReadObjField(gm, "Zombie");
        if (p) { prefabs.push_back(p); offsets.push_back(0.92f); }
        dummyHp = 600000.0f;
    }
    else if (skillId == 3)
    {
        // Skill 3 (Colossal Cleave — Đại Đao Trảm): 3 Blocking PlayerBosses — Xiao, Markus & Nata!
        const char *bossPaths[3] = {kXiaoBoss, kMarkusBoss, kNataBoss};
        float dists[3] = {0.58f, 0.98f, 1.38f};
        for (int i = 0; i < 3; ++i)
        {
            Il2CppObject *p = LoadUnitPrefabByResourcePath(bossPaths[i]);
            if (!p) p = ReadObjField(gm, "PlayerBossTarget");
            if (!p) p = ReadObjField(gm, "Zombie");
            if (p) { prefabs.push_back(p); offsets.push_back(dists[i]); }
        }
        dummyHp = 25000000.0f;
        applyBlockGuard = true;
    }
    else if (skillId == 4)
    {
        // Skill 4 (Gluttonous Absorption): Athena IN FRONT (+0.56f), War Machine BEHIND (-0.85f) — eat Athena first, then hoist War Machine from behind!
        Vec3 athenaPos{mp.x + dir * 0.56f, mp.y, mp.z};
        if (auto *athena = SummonNativeAthenaForShowcase(gm, athenaPos, faceMaxRight))
        {
            TestDummyEntry e;
            e.unit = athena;
            e.pin = Il2cpp::GC::RetainObject(athena);
            e.anchorPos = athenaPos;
            e.physicsUnlockTimer = 0.0f;
            gTestDummies.push_back(std::move(e));
            firstUnit = athena;
        }
        else if (auto *pZ = ReadObjField(gm, "Zombie"))
        {
            prefabs.push_back(pZ);
            offsets.push_back(0.56f);
        }

        Il2CppObject *wm = LoadUnitPrefabByResourcePath(kWarMachineBoss);
        if (!wm) wm = LoadUnitPrefabByResourcePath(kWarMachineOrigin);
        if (!wm) wm = ReadObjField(gm, "Zombie");
        if (wm)
        {
            prefabs.push_back(wm);
            offsets.push_back(-0.85f);
        }
        dummyHp = 500000.0f;
    }
    else if (skillId == 5)
    {
        // Skill 5 (Obstacle Super Leap): Spawn 2 native Wasteland Story sandbag barricades side-by-side ahead of M.A.X!
        static constexpr const char *kBarricade1 =
            "prefabs/2. \xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc/\xec\x95\xbc\xec\x99\xb8 (\xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc)/\xeb\xb0\x94\xeb\xa6\xac\xec\xbc\x80\xec\x9d\xb4\xed\x8a\xb8  (\xec\x83\x8c\xeb\x93\x9c\xeb\xb0\xb1)";
        static constexpr const char *kBarricade2 =
            "prefabs/2. \xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc/\xec\x95\xbc\xec\x99\xb8 (\xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc)/\xeb\xb0\x94\xeb\xa6\xac\xec\xbc\x80\xec\x9d\xb4\xed\x8a\xb8  (\xec\x83\x8c\xeb\x93\x9c\xeb\xb0\xb1) t2 variant";
        static constexpr const char *kBarricadeFallback =
            "prefabs/2. \xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc/\xec\x95\xbc\xec\x99\xb8 (\xec\x9e\xa5\xec\x8b\x9d\xeb\xac\xbc)/\xeb\xb0\x94\xeb\xa6\xac\xec\xbc\x80\xec\x9d\xb4\xed\x8a\xb8 (\xed\x88\xac\xec\xb2\x99 \xea\xb0\x80\xeb\x8a\xa5)";

        float groundY = mp.y;
        void *gpArgs[1] = {pmax};
        if (auto *r = InvokeMethod(gm, "GetClosestGroundPoint", gpArgs, 1))
        {
            Vec2 gp = Il2cpp::GetUnboxedValue<Vec2>(r);
            if (std::isfinite(gp.y) && std::fabs(gp.y - mp.y) < 3.0f)
                groundY = gp.y;
        }

        static Il2CppClass *sCol2dCls = nullptr;
        static Il2CppClass *sSrCls = nullptr;
        if (!sCol2dCls) sCol2dCls = Il2cpp::FindClass("UnityEngine.Collider2D");
        if (!sSrCls) sSrCls = Il2cpp::FindClass("UnityEngine.SpriteRenderer");
        const char *paths[2] = {kBarricade1, kBarricade2};
        float xOffs[2] = {0.68f, 1.16f};

        for (int i = 0; i < 2; ++i)
        {
            Il2CppObject *prefab = LoadGameObjectPrefabByResourcePath(paths[i]);
            if (!prefab) prefab = LoadGameObjectPrefabByResourcePath(kBarricade1);
            if (!prefab) prefab = LoadGameObjectPrefabByResourcePath(kBarricadeFallback);
            if (!prefab) continue;
            auto *go = InstantiateObject(prefab);
            if (!go) continue;
            SetActiveGO(go, true);
            if (auto *tr = GetTransform(go))
            {
                Vec3 pos{mp.x + dir * xOffs[i], groundY, mp.z};
                SetWorldPos(tr, pos);
                bool aligned = false;
                if (sCol2dCls)
                {
                    if (auto *col = GetComponentInChildrenByClass(go, sCol2dCls))
                    {
                        if (auto *br = InvokeMethod(col, "get_bounds", nullptr, 0))
                        {
                            UBounds b = Il2cpp::GetUnboxedValue<UBounds>(br);
                            float minY = b.center.y - b.extents.y;
                            if (b.extents.y > 0.02f && std::isfinite(minY) && std::fabs(groundY - minY) < 2.0f)
                            {
                                pos.y += (groundY - minY);
                                SetWorldPos(tr, pos);
                                aligned = true;
                            }
                        }
                    }
                }
                if (!aligned && sSrCls)
                {
                    if (auto *sr = GetComponentInChildrenByClass(go, sSrCls))
                    {
                        if (auto *br = InvokeMethod(sr, "get_bounds", nullptr, 0))
                        {
                            UBounds b = Il2cpp::GetUnboxedValue<UBounds>(br);
                            float minY = b.center.y - b.extents.y;
                            if (b.extents.y > 0.02f && std::isfinite(minY) && std::fabs(groundY - minY) < 2.0f)
                            {
                                pos.y += (groundY - minY);
                                SetWorldPos(tr, pos);
                            }
                        }
                    }
                }
            }
            gTestObstacles.push_back({go, Il2cpp::GC::RetainObject(go)});
        }
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ProjectMax: Spawned %zu showcase obstacle(s) for skill 5 (dir=%.0f groundY=%.2f)",
                            gTestObstacles.size(), dir, groundY);
        return nullptr;
    }

    for (size_t i = 0; i < prefabs.size(); ++i)
    {
        Vec3 pos{mp.x + dir * offsets[i], mp.y, mp.z};
        Il2CppObject *nullMaster = nullptr;
        void *sArgs[3] = {prefabs[i], &pos, nullMaster};
        auto *u = InvokeMethod(gm, "SummonUnit", sArgs, 3);
        if (!u) continue;
        if (!firstUnit) firstUnit = u;

        if (auto *ud = ReadObjField(u, "MyUnitData"))
        {
            WriteValField<int>(ud, "Team", 1);
            WriteValField<int>(ud, "Team_Stored", 1);
            WriteValField<bool>(ud, "Alive", true);
            WriteValField<int>(ud, "MyEnemyClass", 2 /*Boss*/);
            WriteValField<float>(ud, "Origin_Max_HP", dummyHp);
            WriteValField<float>(ud, "Current_HP", dummyHp);
        }
        InvokeMethod(u, "UpdateStat", nullptr, 0);
        InvokeMethod(u, "RestoreFullHP", nullptr, 0);

        WriteValField<bool>(u, "Can_Not_Move", true);
        WriteValField<bool>(u, "ThisUnit_Is_Fully_Operatable", true);
        WriteValField<bool>(u, "NoDashAttack", true);
        WriteValField<bool>(u, "DashAttackEnabled", false);
        WriteValField<bool>(u, "Can_Not_Use_StrongAttack", true);
        WriteValField<bool>(u, "AI_StrongAttack_IsInCooldown", true);
        InvokeMethod(u, "Stop_AI", nullptr, 0);
        SetUnitFacingDirect(u, (offsets[i] < 0.0f) ? !faceMaxRight : faceMaxRight);

        // Put Xiao, Markus & Nata actively into Blocking / Shield Guard stance ("đã đỡ đòn")!
        if (applyBlockGuard)
        {
            WriteValField<bool>(u, "Can_Shield", true);
            WriteValField<bool>(u, "Can_Shield_AV", true);
            WriteValField<bool>(u, "AI_Can_Use_Shield", true);
            WriteValField<bool>(u, "Shield_Internal_Cooldown", false);
            WriteValField<bool>(u, "AI_Shield_IsInCooldown", false);
            WriteValField<bool>(u, "Shielded", true);
            WriteValField<bool>(u, "Shielded_Ability", true);
            InvokeMethod(u, "RestoreShield", nullptr, 0);
            bool noCd = false;
            void *shArgs[1] = {&noCd};
            InvokeMethod(u, "Shield_Ability", shArgs, 1);
        }

        if (auto *rb = ReadObjField(u, "MyRB"))
        {
            Vec2 zero{0.0f, 0.0f};
            void *vA[1] = {&zero};
            InvokeMethod(rb, "set_velocity", vA, 1);
        }

        TestDummyEntry e;
        e.unit = u;
        e.pin = Il2cpp::GC::RetainObject(u);
        e.anchorPos = pos;
        e.physicsUnlockTimer = 0.0f;
        gTestDummies.push_back(std::move(e));
    }

    __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                        "ProjectMax: Spawned %zu showcase boss target(s) for skill %d (dir=%.0f block=%d)",
                        gTestDummies.size(), skillId, dir, applyBlockGuard ? 1 : 0);
    return firstUnit;
}

static void TickTestDummies(float dt)
{
    if (gTestDummies.empty()) return;
    for (auto it = gTestDummies.begin(); it != gTestDummies.end(); )
    {
        auto *u = it->unit;
        bool alive = false;
        if (u)
        {
            if (u == gSingletonAthenaUnit)
            {
                alive = true;
            }
            else
            {
                int st = 6;
                ReadValField<int>(u, "CurrentState", st);
                auto *ud = ReadObjField(u, "MyUnitData");
                float hp = 0.0f;
                if (ud) ReadValField<float>(ud, "Current_HP", hp);
                if (st != 6 && hp > 0.0f) alive = true;
            }
        }
        if (!alive)
        {
            it = gTestDummies.erase(it);
            continue;
        }
        // Always keep AI disabled so showcase bosses never attack or wander away!
        WriteValField<bool>(u, "Can_Not_Move", true);
        InvokeMethod(u, "Stop_AI", nullptr, 0);

        // Do NOT snap X back while M.A.X's 4 back tentacles are lifting & chewing this target in his jaws!
        if (gDevourActive && u == gDevourTarget)
        {
            ++it;
            continue;
        }

        if (it->physicsUnlockTimer > 0.0f)
        {
            it->physicsUnlockTimer = std::max(0.0f, it->physicsUnlockTimer - dt);
        }
        else
        {
            if (auto *rb = ReadObjField(u, "MyRB"))
            {
                Vec2 zero{0.0f, 0.0f};
                void *vA[1] = {&zero};
                InvokeMethod(rb, "set_velocity", vA, 1);
            }
            if (auto *tr = GetTransform(u))
            {
                Vec3 cur = GetWorldPos(tr);
                if (std::fabs(cur.x - it->anchorPos.x) > 0.05f)
                    SetWorldPos(tr, {it->anchorPos.x, cur.y, cur.z});
            }
        }
        ++it;
    }
}

static void FireRequestedSkill(Il2CppObject *pmax, int sk, bool isCinematic, bool usedDummies)
{
    if (!pmax) return;
    if (!isCinematic && !usedDummies && (sk == 2 || sk == 3))
    {
        if (auto *enemy = FindNearestAliveEnemyForManualSkill(pmax, 8.5f))
        {
            Vec3 mp = GetWorldPos(GetTransform(pmax));
            Vec3 ep = GetWorldPos(GetTransform(enemy));
            bool faceR = (ep.x >= mp.x);
            SetUnitFacingDirect(pmax, faceR);
            ApplyArmSideForFacing(faceR);
        }
    }

    if (sk == 1)
    {
        StartAbyssalRoar(pmax);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Firing Abyssal Roar (cine=%d dummy=%d)", isCinematic ? 1 : 0, usedDummies ? 1 : 0);
    }
    else if (sk == 2)
    {
        gLoanActive = true;
        gLoanTimer = 0.0f;
        gLoanSlashIdx = 0;
        TriggerPlayerResonance();
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Firing Loan Dao Tram (cine=%d dummy=%d)", isCinematic ? 1 : 0, usedDummies ? 1 : 0);
    }
    else if (sk == 3)
    {
        gDaiActive = true;
        gDaiTimer = 0.0f;
        gDaiImpacted = false;
        TriggerPlayerResonance();
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Firing Dai Dao Tram (cine=%d dummy=%d)", isCinematic ? 1 : 0, usedDummies ? 1 : 0);
    }
    else if (sk == 4)
    {
        gDevourQueue.clear();
        gDevourQueueGapTimer = 0.0f;
        if (usedDummies && !gTestDummies.empty())
        {
            float chewDur = isCinematic ? 5.0f : 2.6f;
            gDevourQueueChewDur = chewDur;
            StartDevourTarget(pmax, gTestDummies[0].unit, chewDur);
            for (size_t i = 1; i < gTestDummies.size(); ++i)
            {
                if (gTestDummies[i].unit)
                {
                    auto pin = gTestDummies[i].pin ? gTestDummies[i].pin : Il2cpp::GC::RetainObject(gTestDummies[i].unit);
                    gDevourQueue.push_back({gTestDummies[i].unit, std::move(pin)});
                }
            }
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Firing Devour on %zu dummy(s) (Athena -> War Machine, cine=%d chew=%.1fs)",
                                gTestDummies.size(), isCinematic ? 1 : 0, chewDur);
        }
        else if (auto *victim = FindNearestAliveEnemyForManualSkill(pmax, 10.0f))
        {
            float chewDur = isCinematic ? 5.0f : 1.6f;
            StartDevourTarget(pmax, victim, chewDur);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Firing Devour on live enemy=%p (cine=%d)", victim, isCinematic ? 1 : 0);
        }
        else
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Manual Devour skipped (no alive enemy within range)");
        }
    }
    else if (sk == 5)
    {
        StartSuperLeap(pmax, GetFacingSign(pmax), 1.85f, 0.46f);
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ProjectMax: Firing Obstacle Super Leap (cine=%d dummy=%d)", isCinematic ? 1 : 0, usedDummies ? 1 : 0);
    }
}

static void TickTestShowcase(Il2CppObject *gm, Il2CppObject *pu, Il2CppObject *pmax, bool &activeInWorld, float dt)
{
    int req = gShowcaseRequestedSkill.exchange(0, std::memory_order_acq_rel);
    if (req >= 1 && req <= 6)
    {
        // Auto-summon Project M.A.X beside player if currently dismissed!
        if (!activeInWorld && gm && pu)
        {
            Vec3 pp = GetWorldPos(GetTransform(pu));
            float pdir = 1.0f;
            bool pLookR = true;
            if (ReadValField<bool>(pu, "LookingRight", pLookR)) pdir = pLookR ? 1.0f : -1.0f;
            Vec2 pot{pp.x - pdir * 1.1f, pp.y};
            auto *idStr = Il2cpp::NewString(kProjectMaxUniqueId);
            void *sArgs[2] = {&pot, idStr};
            InvokeMethod(gm, "SummonCompanion", sArgs, 2);
            activeInWorld = true;
        }

        bool cine = GetCinematicModeOption();
        bool dummy = GetSummonDummyOption();
        if (req == 6 && !dummy)
        {
            req = 0;
        }
        else
        {
            gActiveRunCinematic = cine;
            gActiveRunDummy = dummy;
            bool useStage = (cine || dummy);

            if (!useStage)
            {
                gShowcaseActiveSkill = 0;
                gShowcaseCountdown = 0.0f;
                gShowcaseUiSkill.store(0, std::memory_order_release);
                gShowcaseUiCountdown.store(0.0f, std::memory_order_release);
                gReelActive = false;
                gReelStep = 0;
                gReelTransitionTimer = 0.0f;
                gShowcasePendingFireSkill = 0;
                gShowcasePostSpawnDelay = 0.0f;
                FireRequestedSkill(pmax, req, false, false);
            }
            else
            {
                gShowcaseActiveSkill = req;
                gShowcaseCountdown = 4.0f;
                gShowcasePendingFireSkill = 0;
                gShowcasePostSpawnDelay = 0.0f;
                gReelActive = false;
                gReelStep = 0;
                gReelTransitionTimer = 0.0f;
                gShowcaseUiSkill.store(req, std::memory_order_release);
                gShowcaseUiCountdown.store(4.0f, std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "ProjectMax: Showcase skill %d scheduled (4.0s countdown -> Cinematic=%d Dummy=%d)",
                                    req, cine ? 1 : 0, dummy ? 1 : 0);
            }
        }
    }

    if (gShowcaseActiveSkill != 0)
    {
        gShowcaseCountdown = std::max(0.0f, gShowcaseCountdown - dt);
        gShowcaseUiCountdown.store(gShowcaseCountdown, std::memory_order_release);
        if (gShowcaseCountdown <= 0.0f)
        {
            int sk = gShowcaseActiveSkill;
            gShowcaseActiveSkill = 0;
            gShowcaseUiSkill.store(0, std::memory_order_release);
            gShowcaseUiCountdown.store(0.0f, std::memory_order_release);

            if (sk == 6)
            {
                // Continuous All-5-Scenes Showcase Reel: Roar(1) -> Flurry(2) -> Cleave(3) -> Devour(4) -> Super Leap(5)!
                gReelActive = true;
                gReelStep = 1;
                gReelTransitionTimer = 0.0f;
                BeginShowcaseAct(gm, pmax, 1);
            }
            else
            {
                gReelActive = false;
                gReelStep = 0;
                BeginShowcaseAct(gm, pmax, sk);
            }
        }
    }

    if (gShowcasePendingFireSkill != 0)
    {
        gShowcasePostSpawnDelay -= dt;
        if (gShowcasePostSpawnDelay <= 0.0f)
        {
            int sk = gShowcasePendingFireSkill;
            gShowcasePendingFireSkill = 0;
            FireRequestedSkill(pmax, sk, gActiveRunCinematic, gActiveRunDummy);
        }
    }

    TickShowcaseCinematic(gm, pmax, dt);
}

// ============================================================
// Active Companion Combat, Integrated Sword Slashing & Player-Bodyguard AI
// ============================================================
static float gObstacleScanTimer = 0.0f;

static bool DetectObstacleSpanAhead(Il2CppObject *gm, Il2CppObject *mando, Vec3 mp, float dir, float &outLeapDist)
{
    if (dir == 0.0f) dir = 1.0f;
    static Il2CppClass *sCol2dCls = nullptr;
    static Il2CppClass *sPhys2dCls = nullptr;
    static Il2CppClass *sUnitCls = nullptr;
    static MethodInfo *sOverlapBoxAll = nullptr;
    if (!sCol2dCls) sCol2dCls = Il2cpp::FindClass("UnityEngine.Collider2D");
    if (!sPhys2dCls) sPhys2dCls = Il2cpp::FindClass("UnityEngine.Physics2D");
    if (!sUnitCls) sUnitCls = FindClassSmart("Unit", "Assembly-CSharp.dll");
    if (sPhys2dCls && !sOverlapBoxAll)
        sOverlapBoxAll = FindMethodNG(sPhys2dCls, "OverlapBoxAll", 3);

    Il2CppObject *mandoGo = (mando && IsUnityTexAlive(mando)) ? InvokeMethod(mando, "get_gameObject", nullptr, 0) : nullptr;
    Il2CppObject *pu = GetPlayerUnit();
    Il2CppObject *puGo = (pu && IsUnityTexAlive(pu)) ? InvokeMethod(pu, "get_gameObject", nullptr, 0) : nullptr;

    std::vector<std::pair<float, float>> intervals;
    auto inspectCandidate = [&](Il2CppObject *elem) {
        if (!elem || !IsUnityTexAlive(elem)) return;
        auto *go = InvokeMethod(elem, "get_gameObject", nullptr, 0);
        if (!go || !IsUnityTexAlive(go)) return;
        bool act = false;
        if (auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
            act = Il2cpp::GetUnboxedValue<bool>(r);
        if (!act) return;

        auto *tr = GetTransform(go);
        if (!tr) return;
        Vec3 op = GetWorldPos(tr);
        if (std::fabs(op.y - mp.y) > 1.25f) return;

        float centerAlong = (op.x - mp.x) * dir;
        float halfW = 0.22f;
        if (sCol2dCls)
        {
            if (auto *col = GetComponentInChildrenByClass(go, sCol2dCls))
            {
                bool en = true;
                if (auto *er = InvokeMethod(col, "get_enabled", nullptr, 0))
                    en = Il2cpp::GetUnboxedValue<bool>(er);
                if (!en) return;
                bool isTrig = false;
                if (auto *trf = InvokeMethod(col, "get_isTrigger", nullptr, 0))
                    isTrig = Il2cpp::GetUnboxedValue<bool>(trf);
                if (isTrig) return;
                if (auto *br = InvokeMethod(col, "get_bounds", nullptr, 0))
                {
                    UBounds b = Il2cpp::GetUnboxedValue<UBounds>(br);
                    if (b.extents.x > 0.02f && std::isfinite(b.center.x) && std::isfinite(b.extents.x))
                    {
                        centerAlong = (b.center.x - mp.x) * dir;
                        halfW = std::min(b.extents.x, 1.25f);
                    }
                }
            }
        }

        float nearD = centerAlong - halfW;
        float farD  = centerAlong + halfW;
        if (farD > 0.05f && nearD < 2.25f)
            intervals.emplace_back(nearD, farD);
    };

    auto scanCollection = [&](Il2CppObject *colObj) {
        if (!colObj || !IsUnityTexAlive(colObj)) return;
        auto *cls = Il2cpp::GetObjectClass(colObj);
        if (!cls) return;
        auto *ty = Il2cpp::GetClassType(cls);
        if (ty && ty->isArray())
        {
            uint32_t n = Il2cpp::GetArrayLength(reinterpret_cast<_Il2CppArray *>(colObj));
            auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(colObj);
            for (uint32_t i = 0; i < n && i < 64; ++i)
                inspectCandidate(arr->data[i]);
        }
        else if (FindMethodNG(cls, "get_Count", 0))
        {
            int n = ListGetCount(colObj);
            for (int i = 0; i < n && i < 64; ++i)
                inspectCandidate(ListGetItem(colObj, i));
        }
    };

    for (const auto &ob : gTestObstacles)
        inspectCandidate(ob.obj);
    if (gm)
    {
        if (auto *bars = InvokeMethod(gm, "GetAllBarricade", nullptr, 0))
            scanCollection(bars);
        if (auto *walls = InvokeMethod(gm, "GetWalls", nullptr, 0))
            scanCollection(walls);
        if (auto *obs = ReadObjField(gm, "Obstacles"))
            scanCollection(obs);
    }

    // Physical OverlapBoxAll sweep directly ahead of M.A.X to catch walls/barricades/props not in GM lists
    if (sOverlapBoxAll)
    {
        Vec2 boxCenter{mp.x + dir * 0.58f, mp.y + 0.18f};
        Vec2 boxSize{1.05f, 0.48f};
        float angle = 0.0f;
        void *oArgs[3] = {&boxCenter, &boxSize, &angle};
        Il2CppException *exc = nullptr;
        auto *colsArr = Il2cpp::RuntimeInvoke(sOverlapBoxAll, nullptr, oArgs, &exc);
        if (!exc && colsArr && IsUnityTexAlive(colsArr))
        {
            auto *ty = Il2cpp::GetClassType(Il2cpp::GetObjectClass(colsArr));
            if (ty && ty->isArray())
            {
                uint32_t n = Il2cpp::GetArrayLength(reinterpret_cast<_Il2CppArray *>(colsArr));
                auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(colsArr);
                for (uint32_t i = 0; i < n && i < 32; ++i)
                {
                    Il2CppObject *col = arr->data[i];
                    if (!col || !IsUnityTexAlive(col)) continue;
                    bool en = true;
                    if (auto *er = InvokeMethod(col, "get_enabled", nullptr, 0))
                        en = Il2cpp::GetUnboxedValue<bool>(er);
                    if (!en) continue;
                    bool isTrig = false;
                    if (auto *trf = InvokeMethod(col, "get_isTrigger", nullptr, 0))
                        isTrig = Il2cpp::GetUnboxedValue<bool>(trf);
                    if (isTrig) continue;

                    auto *go = InvokeMethod(col, "get_gameObject", nullptr, 0);
                    if (!go || !IsUnityTexAlive(go)) continue;

                    Il2CppObject *curTr = GetTransform(go);
                    bool isUnitOrOwned = false;
                    for (int hop = 0; hop < 5 && curTr; ++hop)
                    {
                        Il2CppObject *curGo = InvokeMethod(curTr, "get_gameObject", nullptr, 0);
                        if (curGo == mandoGo || curGo == puGo || (curGo && sUnitCls && GetComponentByClass(curGo, sUnitCls)))
                        {
                            isUnitOrOwned = true;
                            break;
                        }
                        curTr = InvokeMethod(curTr, "get_parent", nullptr, 0);
                    }
                    if (isUnitOrOwned) continue;

                    if (auto *br = InvokeMethod(col, "get_bounds", nullptr, 0))
                    {
                        UBounds b = Il2cpp::GetUnboxedValue<UBounds>(br);
                        if (b.extents.x <= 0.02f || b.extents.x > 3.5f || !std::isfinite(b.center.x)) continue;
                        if ((b.center.y + b.extents.y) <= mp.y + 0.04f) continue;
                        float centerAlong = (b.center.x - mp.x) * dir;
                        float halfW = std::min(b.extents.x, 1.25f);
                        float nearD = centerAlong - halfW;
                        float farD  = centerAlong + halfW;
                        if (farD > 0.05f && nearD < 2.25f)
                            intervals.emplace_back(nearD, farD);
                    }
                }
            }
        }
    }

    if (intervals.empty()) return false;
    std::sort(intervals.begin(), intervals.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    if (intervals[0].first > 0.95f || intervals[0].second < 0.05f)
        return false;

    float maxFar = intervals[0].second;
    for (size_t i = 1; i < intervals.size(); ++i)
    {
        if (intervals[i].first <= maxFar + 0.90f)
            maxFar = std::max(maxFar, intervals[i].second);
    }
    outLeapDist = std::clamp(maxFar + 0.52f, 1.25f, 2.25f);
    return true;
}

static void CancelAllMaxCombat(Il2CppObject *actor, bool isDeath)
{
    bool isPlayer = (actor && actor == GetPlayerUnit());
    gNormalSlashTimer = 0.0f;
    gNormalSlashHitDone = false;
    gNormalSlashCooldown = 0.0f;
    gLoanActive = false;
    gDaiActive = false;
    gRoarActive = false;
    gSlashWaveTimer = 0.0f;
    gDevourActive = false;
    gDevourTarget = nullptr;
    gDevourTargetPin.reset();
    gDevourQueue.clear();
    gDevourQueueGapTimer = 0.0f;
    gLeapPhase = kLeapNone;
    gAiMoving = false;
    gAiFollowActive = false;
    gSmoothedMove = 0.0f;
    gStickyTarget = PinnedUnit{};
    for (int i = 0; i < 3; ++i)
        gClawProjs[i].active = false;

    if (actor && IsUnityTexAlive(actor))
    {
        RestoreLeapRbPhysics(actor);
        if (auto *rb = ReadObjField(actor, "MyRB"))
        {
            Vec2 curV{0.0f, 0.0f};
            if (auto *r = InvokeMethod(rb, "get_velocity", nullptr, 0))
                curV = Il2cpp::GetUnboxedValue<Vec2>(r);
            Vec2 stopV{0.0f, curV.y};
            void *vArgs[1] = {&stopV};
            InvokeMethod(rb, "set_velocity", vArgs, 1);
        }
        if (!isPlayer)
        {
            InvokeMethod(actor, "Stop_AI", nullptr, 0);
            if (isDeath)
            {
                InvokeMethod(actor, "AllyHPBarCheck", nullptr, 0);
                if (auto *hpGo = ReadObjField(actor, "Ally_HPBar_GO"))
                    SetActiveGO(hpGo, false);
                if (auto *myHpGo = ReadObjField(actor, "MyHPBar"))
                    SetActiveGO(myHpGo, false);
            }
            HideAllMandoOriginalVisuals(actor);
        }
    }

    if (gRig.slashWaveGo)   SetActiveGO(gRig.slashWaveGo, false);
    if (gRig.clawSwipeGo)   SetActiveGO(gRig.clawSwipeGo, false);
    if (gRig.roarWaveGo)    SetActiveGO(gRig.roarWaveGo, false);
    if (gRig.biteBurstGo)   SetActiveGO(gRig.biteBurstGo, false);
    if (gRig.groundCrackGo) SetActiveGO(gRig.groundCrackGo, false);
    for (int i = 0; i < RigRefs::kClawWaveCount; ++i)
        if (gRig.clawWaveGo[i]) SetActiveGO(gRig.clawWaveGo[i], false);
    for (int i = 0; i < RigRefs::kSonicRingCount; ++i)
        if (gRig.sonicRingGo[i]) SetActiveGO(gRig.sonicRingGo[i], false);
}

static void CancelAllMaxCombatOnDeath(Il2CppObject *mando)
{
    CancelAllMaxCombat(mando, true);
}

static void DestroyCurrentRig()
{
    Il2CppObject *rootGo = nullptr;
    if (gRig.rigRootTr && IsUnityTexAlive(gRig.rigRootTr))
        rootGo = InvokeMethod(gRig.rigRootTr, "get_gameObject", nullptr, 0);

    if (gRig.unit && IsUnityTexAlive(gRig.unit))
    {
        SetMaxBikeChasePhase(gRig.unit, false);
        CancelAllMaxCombat(gRig.unit, false);
    }
    else
    {
        SetMaxBikeChasePhase(nullptr, false);
        CancelAllMaxCombat(nullptr, false);
    }

    if (rootGo && IsUnityTexAlive(rootGo))
    {
        static Il2CppClass *sObjCls = nullptr;
        static MethodInfo *sDestroyM = nullptr;
        if (!sObjCls) sObjCls = Il2cpp::FindClass("UnityEngine.Object");
        if (!sDestroyM && sObjCls) sDestroyM = FindMethodNG(sObjCls, "Destroy", 1);
        if (sDestroyM)
        {
            void *da[1] = {rootGo};
            Il2CppException *exc = nullptr;
            Il2cpp::RuntimeInvoke(sDestroyM, nullptr, da, &exc);
        }
    }
    gRig = RigRefs{};
    gMaxBikePhaseOn = false;
    gMaxPhaseCols.clear();
    gHasPrevUnitX = false;
}

static void TickMaxDeathPose(float dt)
{
    if (!gRig.built) return;
    gMaxDeathAnimT = std::min(1.0f, gMaxDeathAnimT + dt / 0.55f);
    float t = gMaxDeathAnimT;
    float p = t * t * (3.0f - 2.0f * t);

    if (gRig.rigRootTr && IsUnityTexAlive(gRig.rigRootTr))
    {
        SetLocalEuler(gRig.rigRootTr, {0.0f, 0.0f, +86.0f * p});
        SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY - 0.36f * p, 0.0f});
    }
    if (gRig.bodyTr)
    {
        SetLocalPos(gRig.bodyTr, {+0.020f, +0.030f * (1.0f - p), 0.0f});
        SetLocalEuler(gRig.bodyTr, {0.0f, 0.0f, -11.0f + 17.0f * p});
    }
    if (gRig.pelvisTr)
    {
        SetLocalPos(gRig.pelvisTr, {-0.020f, -0.190f, 0.0f});
        SetLocalEuler(gRig.pelvisTr, {0.0f, 0.0f, (-11.0f + 17.0f * p) * 0.4f});
    }
    if (gRig.headTr)
    {
        SetLocalPos(gRig.headTr, {+0.155f, +0.168f, 0.0f});
        SetLocalEuler(gRig.headTr, {0.0f, 0.0f, +7.0f * (1.0f - p) - 6.0f * p});
    }
    if (gRig.jawTr)       SetLocalEuler(gRig.jawTr,       {0.0f, 0.0f, -5.5f - 14.0f * p});
    if (gRig.tongueTr)    SetLocalEuler(gRig.tongueTr,    {0.0f, 0.0f, -18.0f * p});
    if (gRig.frontThighTr)SetLocalEuler(gRig.frontThighTr,{0.0f, 0.0f, +20.0f - 24.0f * p});
    if (gRig.frontShinTr) SetLocalEuler(gRig.frontShinTr, {0.0f, 0.0f, -23.0f + 15.0f * p});
    if (gRig.backThighTr) SetLocalEuler(gRig.backThighTr, {0.0f, 0.0f, -24.0f + 14.0f * p});
    if (gRig.backShinTr)  SetLocalEuler(gRig.backShinTr,  {0.0f, 0.0f, -4.0f - 4.0f * p});
    if (gRig.leftUpperTr) SetLocalEuler(gRig.leftUpperTr, {0.0f, 0.0f, +24.0f + 18.0f * p});
    if (gRig.leftFistTr)  SetLocalEuler(gRig.leftFistTr,  {0.0f, 0.0f, -28.0f + 16.0f * p});
    if (gRig.rightUpperTr)SetLocalEuler(gRig.rightUpperTr,{0.0f, 0.0f, -14.0f - 12.0f * p});
    if (gRig.rightForeTr) SetLocalEuler(gRig.rightForeTr, {0.0f, 0.0f, +26.0f - 16.0f * p});
    SetRiotBladeVisual(false, 0.84f, -88.0f + 16.0f * p);
    for (int i = 0; i < 4; ++i)
        if (gRig.btTr[i]) SetLocalEuler(gRig.btTr[i], {0.0f, 0.0f, -4.0f * p});

    UColor offCol{0.7f, 1.0f, 0.5f, 0.0f};
    void *ca[1] = {&offCol};
    for (auto *rawG : gRig.glowRawList)
    {
        if (rawG && IsUnityTexAlive(rawG))
            InvokeMethod(rawG, "set_color", ca, 1);
    }
}

static void RestoreMaxRigAfterRevive(Il2CppObject *mando)
{
    if (gRig.built && gRig.rigRootTr && IsUnityTexAlive(gRig.rigRootTr))
    {
        SetLocalEuler(gRig.rigRootTr, {0.0f, 0.0f, 0.0f});
        SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY, 0.0f});
    }
    gRig.grounded = false;
    gSmoothedMove = 0.0f;
    gNormalSlashTimer = 0.0f;
    gNormalSlashCooldown = 0.0f;
    gLastMandoHp = -1.0f;
    gLastMaxCombatHp = -1.0f;
    gBerserkTimer = 0.0f;
    gBerserkHitStreak = 0;
    gBerserkSwingCount = 0;
    gBerserkAttacker = PinnedUnit{};
    gRoarHpLostAccum = 0.0f;
    if (mando && IsUnityTexAlive(mando))
    {
        RecalibrateGroundAlignment(mando);
        HideAllMandoOriginalVisuals(mando);
        ApplyStatsAndName(mando, false);
        InvokeMethod(mando, "AllyHPBarCheck", nullptr, 0);
        InvokeMethod(mando, "UpdateAllyHPBar", nullptr, 0);
    }
}

static void TriggerMaxBerserk(Il2CppObject *mando, float hpLost, Il2CppObject *attacker)
{
    if (!mando || !IsUnityTexAlive(mando) || gFusionModeActive || mando == GetPlayerUnit() || gCinematicActive)
        return;
    if (hpLost <= 0.0f)
        return;

    const bool freshTrigger = (gBerserkTimer <= 0.05f);
    gBerserkTimer = 6.0f;
    gBerserkHitStreak = std::min(99, gBerserkHitStreak + 1);
    gEnemyScanTimer = 0.0f;
    gNormalSlashCooldown = 0.0f;

    if (attacker && attacker != mando && attacker != GetPlayerUnit() &&
        IsUnityTexAlive(attacker) && IsAliveEnemyUnit(attacker, mando, true))
    {
        gBerserkAttacker = {attacker, Il2cpp::GC::RetainObject(attacker)};
    }

    if (freshTrigger)
    {
        if (auto *cam = FindSingleton("CameraManager"); cam && IsUnityTexAlive(cam))
        {
            float dur = 0.18f, power = 1.35f;
            void *sArgs[2] = {&dur, &power};
            InvokeMethod(cam, "Main_CamShake_NOCD", sArgs, 2);
        }
        std::string aName = (attacker && IsUnityTexAlive(attacker)) ? ReadUnityObjectName(attacker) : "Unknown";
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                            "ProjectMax: BERSERK RETALIATION! hpLost=%.1f streak=%d attacker=%s",
                            hpLost, gBerserkHitStreak, aName.c_str());
    }
}

static void OnUnitDamagedForMax(Il2CppObject *victim, float damage, Il2CppObject *attacker)
{
    if (!gPMaxUnit || gFusionModeActive || damage <= 0.0f)
        return;
    if (victim == gPMaxUnit)
    {
        TriggerMaxBerserk(victim, damage, attacker);
        return;
    }
    if (auto *pu = GetPlayerUnit(); pu && victim == pu)
    {
        gDefendPlayerTimer = 5.0f;
        gEnemyScanTimer = 0.0f;
        if (attacker && attacker != gPMaxUnit && attacker != pu &&
            IsUnityTexAlive(attacker) && IsAliveEnemyUnit(attacker, gPMaxUnit, true))
        {
            TriggerMaxBerserk(gPMaxUnit, damage, attacker);
        }
    }
}

static void TickMaxActiveAI(Il2CppObject *mando, Il2CppObject *pu, Vec3 mp, float dt)
{
    gAiMoving = false;
    gAiHasFaceOverride = false;
    if (gNormalSlashCooldown > 0.0f)
        gNormalSlashCooldown = std::max(0.0f, gNormalSlashCooldown - dt);
    if (gDefendPlayerTimer > 0.0f)
        gDefendPlayerTimer = std::max(0.0f, gDefendPlayerTimer - dt);
    if (gBerserkLeapCd > 0.0f)
        gBerserkLeapCd = std::max(0.0f, gBerserkLeapCd - dt);
    if (gBerserkFlurryCd > 0.0f)
        gBerserkFlurryCd = std::max(0.0f, gBerserkFlurryCd - dt);
    if (gBerserkSlamCd > 0.0f)
        gBerserkSlamCd = std::max(0.0f, gBerserkSlamCd - dt);
    if (gBerserkTimer > 0.0f)
        gBerserkTimer = std::max(0.0f, gBerserkTimer - dt);
    if (gAiRebootTimer > 0.0f)
        gAiRebootTimer = std::max(0.0f, gAiRebootTimer - dt);
    if (gFaceFlipCooldown > 0.0f)
        gFaceFlipCooldown = std::max(0.0f, gFaceFlipCooldown - dt);
    if (gObstacleScanTimer > 0.0f)
        gObstacleScanTimer = std::max(0.0f, gObstacleScanTimer - dt);

    if (!mando || !pu || gCinematicActive || gLeapPhase != kLeapNone)
    {
        SetMaxBikeChasePhase(mando, false);
        return;
    }

    // Companion Bike-Chase Hyper-Sprint (runs even if Peace Mode is active while riding Tron Bike!)
    if (gBikeChase.active && !gFusionModeActive)
    {
        WriteValField<bool>(mando, "Can_Not_Move", false);
        if (gAiRebootTimer <= 0.0f)
        {
            InvokeMethod(mando, "Stop_AI", nullptr, 0);
            gAiRebootTimer = 0.45f;
        }
        gAiHasFaceOverride = true;
        gAiWantFaceRight = (gBikeChase.facing >= 0);
        gFaceFlipCooldown = 0.0f;
        gAiFollowActive = true;

        Vec3 livePu = mp;
        if (auto *puTr = GetTransform(pu))
            livePu = GetWorldPos(puTr);
        else
            livePu = {gBikeChase.bikeX, gBikeChase.bikeY, mp.z};

        float trailDist = 0.50f + 0.12f * gBikeChase.speedFrac;
        float targetX = livePu.x - static_cast<float>(gBikeChase.facing) * trailDist;
        float targetY = livePu.y;

        auto writeChaseVel = [&](Il2CppObject *rb, Vec2 v) {
            if (!rb || !IsUnityTexAlive(rb)) return;
            static MethodInfo *sSetLin = nullptr;
            static MethodInfo *sSetVel = nullptr;
            static bool sProbed = false;
            if (!sProbed)
            {
                sProbed = true;
                if (auto *cls = Il2cpp::GetObjectClass(rb))
                {
                    sSetLin = FindMethodNG(cls, "set_linearVelocity", 1);
                    sSetVel = FindMethodNG(cls, "set_velocity", 1);
                }
            }
            void *a[1] = {&v};
            Il2CppException *ex = nullptr;
            if (sSetLin)
                Il2cpp::RuntimeInvoke(sSetLin, rb, a, &ex);
            else if (sSetVel)
                Il2cpp::RuntimeInvoke(sSetVel, rb, a, &ex);
        };

        auto *mTr = GetTransform(mando);
        if (std::fabs(gBikeChase.velX) > 0.12f)
        {
            SetMaxBikeChasePhase(mando, true);
            float nextX = mp.x;
            float nextY = mp.y;
            if (std::fabs(mp.x - targetX) > 0.78f)
            {
                nextX = targetX - static_cast<float>(gBikeChase.facing) * 0.12f;
                nextY = targetY;
            }
            else
            {
                nextX = mp.x + gBikeChase.velX * dt + (targetX - mp.x) * std::min(1.0f, dt * 8.0f);
                nextX = std::clamp(nextX, targetX - 0.20f, targetX + 0.20f);
                nextY = mp.y + (targetY - mp.y) * std::min(1.0f, dt * 12.0f);
            }
            if (mTr)
                SetWorldPos(mTr, {nextX, nextY, mp.z});
            if (auto *rb = ReadObjField(mando, "MyRB"))
                writeChaseVel(rb, {gBikeChase.velX, 0.0f});
            gPrevUnitX = nextX;
            gNormalSlashTimer = 0.0f;
            gAiMoving = true;
        }
        else
        {
            SetMaxBikeChasePhase(mando, false);
            if (mTr && std::fabs(mp.x - targetX) > 1.4f)
            {
                Vec3 snapPos{targetX, targetY, mp.z};
                SetWorldPos(mTr, snapPos);
                gPrevUnitX = snapPos.x;
            }
            if (auto *rb = ReadObjField(mando, "MyRB"); rb && IsUnityTexAlive(rb))
            {
                Vec2 curV{0.0f, 0.0f};
                if (auto *r = InvokeMethod(rb, "get_velocity", nullptr, 0))
                    curV = Il2cpp::GetUnboxedValue<Vec2>(r);
                writeChaseVel(rb, {0.0f, curV.y});
            }
            gAiMoving = false;
        }
        return;
    }
    SetMaxBikeChasePhase(mando, false);

#if WS_HAS_SWITCH
    if (gPeaceActiveFlag != 0u)
        return;
#endif

    // Ensure M.A.X is never stuck locked with Can_Not_Move=true in normal gameplay,
    // and suppress native Mando AI so it never fights manual walk velocity or facing!
    WriteValField<bool>(mando, "Can_Not_Move", false);
    if (gAiRebootTimer <= 0.0f)
    {
        InvokeMethod(mando, "Stop_AI", nullptr, 0);
        gAiRebootTimer = 0.45f;
    }

    auto setRbVelX = [&](float vxWant) {
        if (auto *rb = ReadObjField(mando, "MyRB"))
        {
            Vec2 curV{0.0f, 0.0f};
            if (auto *r = InvokeMethod(rb, "get_velocity", nullptr, 0))
                curV = Il2cpp::GetUnboxedValue<Vec2>(r);
            Vec2 nextV{vxWant, curV.y};
            void *vArgs[1] = {&nextV};
            InvokeMethod(rb, "set_velocity", vArgs, 1);
        }
    };

    // 1. Track Player HP drop -> immediate Bodyguard intercept mode for 5.0s!
    if (auto *puUd = ReadObjField(pu, "MyUnitData"))
    {
        float curPuHp = 0.0f;
        if (ReadValField<float>(puUd, "Current_HP", curPuHp))
        {
            if (gLastPlayerHp > 0.0f && curPuHp < gLastPlayerHp - 0.5f)
            {
                if (gDefendPlayerTimer <= 0.1f)
                    __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: ActiveAI bodyguard rush! Player took damage -> intercepting attackers");
                gDefendPlayerTimer = 5.0f;
            }
            gLastPlayerHp = curPuHp;
        }
    }

    // 1b. Track M.A.X HP loss directly as a fallback to Unit::TakeDamage -> trigger Berserk Retaliation
    if (auto *maxUd = ReadObjField(mando, "MyUnitData"))
    {
        float curMaxHp = 0.0f;
        if (ReadValField<float>(maxUd, "Current_HP", curMaxHp))
        {
            if (gLastMaxCombatHp > 0.0f && curMaxHp < gLastMaxCombatHp - 0.5f)
                TriggerMaxBerserk(mando, gLastMaxCombatHp - curMaxHp, gBerserkAttacker.obj);
            gLastMaxCombatHp = curMaxHp;
        }
    }

    // Visual crimson fury pulse while Berserk is active
    if (gBerserkTimer > 0.0f)
    {
        gBerserkTintApplied = true;
        float p = 0.5f + 0.5f * std::sin(gAnimTime * 22.0f);
        UColor bladeFury{1.0f, 0.44f + 0.34f * p, 0.38f + 0.34f * p, 1.0f};
        UColor bodyFury{1.0f, 0.72f + 0.22f * p, 0.68f + 0.22f * p, 1.0f};
        void *bc[1] = {&bladeFury};
        void *mc[1] = {&bodyFury};
        if (gRig.riotBladeRaw && IsUnityTexAlive(gRig.riotBladeRaw))
            InvokeMethod(gRig.riotBladeRaw, "set_color", bc, 1);
        if (gRig.bodyRaw && IsUnityTexAlive(gRig.bodyRaw))
            InvokeMethod(gRig.bodyRaw, "set_color", mc, 1);
    }
    else if (gBerserkTintApplied)
    {
        gBerserkTintApplied = false;
        gBerserkHitStreak = 0;
        gBerserkSwingCount = 0;
        gBerserkAttacker = PinnedUnit{};
        UColor whiteCol{1.0f, 1.0f, 1.0f, 1.0f};
        void *wc[1] = {&whiteCol};
        if (gRig.riotBladeRaw && IsUnityTexAlive(gRig.riotBladeRaw))
            InvokeMethod(gRig.riotBladeRaw, "set_color", wc, 1);
        if (gRig.bodyRaw && IsUnityTexAlive(gRig.bodyRaw))
            InvokeMethod(gRig.bodyRaw, "set_color", wc, 1);
    }

    if (gBerserkAttacker.obj && (!IsUnityTexAlive(gBerserkAttacker.obj) || !IsAliveEnemyUnit(gBerserkAttacker.obj, mando)))
        gBerserkAttacker = PinnedUnit{};

    auto *mTr = GetTransform(mando);
    auto *puTr = GetTransform(pu);
    if (!mTr || !puTr) return;
    Vec3 puPos = GetWorldPos(puTr);
    float pdir = GetFacingSign(pu);

    // 2. Throttled shared enemy scan around M.A.X & Player (expanded & faster during Berserk)
    const bool berserkNow = (gBerserkTimer > 0.0f);
    gEnemyScanTimer -= dt;
    if (gEnemyScanTimer <= 0.0f)
    {
        gEnemyScanTimer = berserkNow ? 0.08f : 0.15f;
        gCachedNearbyEnemies = FindEnemiesAround(mando, {mp.x, mp.y}, berserkNow ? 9.5f : 6.0f);
        if (std::fabs(puPos.x - mp.x) > 1.5f)
        {
            auto nearPu = FindEnemiesAround(mando, {puPos.x, puPos.y}, 4.5f);
            for (auto *eu : nearPu)
            {
                bool dup = false;
                for (auto *ex : gCachedNearbyEnemies)
                    if (ex == eu) { dup = true; break; }
                if (!dup)
                    gCachedNearbyEnemies.push_back(eu);
            }
        }
        gCachedNearbyPins.clear();
        gCachedNearbyPins.reserve(gCachedNearbyEnemies.size());
        for (auto *eu : gCachedNearbyEnemies)
            gCachedNearbyPins.push_back(Il2cpp::GC::RetainObject(eu));
    }

    // Prune invalid / dead cached enemies cleanly
    for (size_t idx = 0; idx < gCachedNearbyEnemies.size(); )
    {
        Il2CppObject *eu = gCachedNearbyEnemies[idx];
        if (!eu || !IsUnityTexAlive(eu) || !IsAliveEnemyUnit(eu, mando))
        {
            if (gStickyTarget.obj == eu)
                gStickyTarget = PinnedUnit{};
            gCachedNearbyEnemies.erase(gCachedNearbyEnemies.begin() + static_cast<ptrdiff_t>(idx));
            if (idx < gCachedNearbyPins.size())
                gCachedNearbyPins.erase(gCachedNearbyPins.begin() + static_cast<ptrdiff_t>(idx));
        }
        else
        {
            ++idx;
        }
    }
    if (gStickyTarget.obj && (!IsUnityTexAlive(gStickyTarget.obj) || !IsAliveEnemyUnit(gStickyTarget.obj, mando)))
        gStickyTarget = PinnedUnit{};

    // While heavy full-body abilities are animating (or waiting in sequential Devour), skip locomotion & basic swings
    if (gDevourActive || !gDevourQueue.empty() || gShowcasePendingFireSkill != 0 || gLoanActive || gDaiActive || gRoarActive)
        return;

    float distPlayer = std::hypot(puPos.x - mp.x, puPos.y - mp.y);

    // 3. Far Catch-Up: never leave M.A.X stranded behind on large maps (allow wider leash while hunting attackers)
    const float catchUpDist = berserkNow ? 8.2f : 5.5f;
    if (distPlayer > catchUpDist)
    {
        Vec3 catchPos{puPos.x - pdir * 1.05f, puPos.y, mp.z};
        SetWorldPos(mTr, catchPos);
        setRbVelX(0.0f);
        InvokeMethod(mando, "Stop_AI", nullptr, 0);
        gStickyTarget = PinnedUnit{};
        gCachedNearbyEnemies.clear();
        gCachedNearbyPins.clear();
        gEnemyScanTimer = 0.0f;
        __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: ActiveAI warp catch-up beside player (dist=%.2f)", distPlayer);
        return;
    }

    // 4. Pick highest-priority target with sticky hysteresis to avoid rapid left/right flip oscillation
    Il2CppObject *target = nullptr;
    Vec3 targetPos{0, 0, 0};
    float bestScore = 1e9f;
    for (auto *e : gCachedNearbyEnemies)
    {
        if (!e || !IsUnityTexAlive(e)) continue;
        auto *etr = GetTransform(e);
        if (!etr) continue;
        Vec3 ep = GetWorldPos(etr);
        float dMax = std::fabs(ep.x - mp.x);
        float dPu = std::fabs(ep.x - puPos.x);
        if (berserkNow)
        {
            if (dMax > 9.5f) continue;
            float score = dMax;
            if (e == gBerserkAttacker.obj)
                score -= 4.50f;
            else if (e == gStickyTarget.obj && dMax <= 2.25f)
                score -= 0.65f;
            if (score < bestScore) { bestScore = score; target = e; targetPos = ep; }
        }
        else if (gDefendPlayerTimer > 0.0f)
        {
            if (dPu > 4.5f) continue;
            float score = dPu;
            if (e == gStickyTarget.obj && dMax <= 1.55f)
                score -= 0.45f;
            if (score < bestScore) { bestScore = score; target = e; targetPos = ep; }
        }
        else
        {
            if (distPlayer > 3.6f && dMax > 2.2f && dPu > 2.4f) continue; // keep M.A.X visible beside player when player runs away!
            if (dMax > 3.2f && dPu > 2.8f) continue;
            float score = (dPu < 2.2f) ? (dMax * 0.75f) : dMax;
            if (e == gStickyTarget.obj && dMax <= 1.55f)
                score -= 0.45f;
            if (score < bestScore) { bestScore = score; target = e; targetPos = ep; }
        }
    }
    if (target)
        gStickyTarget = {target, Il2cpp::GC::RetainObject(target)};
    else
        gStickyTarget = PinnedUnit{};

    auto checkStuckAndLeap = [&](float moveDir, float distToGoal) -> bool {
        if (gLeapCooldown > 0.0f || distToGoal < 0.45f)
        {
            gWalkStuckTimer = 0.0f;
            gWalkStuckRefX = mp.x;
            gWalkStuckDir = moveDir;
            return false;
        }
        if (gWalkStuckDir != moveDir || (mp.x - gWalkStuckRefX) * moveDir >= 0.10f)
        {
            gWalkStuckTimer = 0.0f;
            gWalkStuckRefX = mp.x;
            gWalkStuckDir = moveDir;
            return false;
        }
        gWalkStuckTimer += dt;
        if (gWalkStuckTimer >= 0.25f)
        {
            float leapDist = std::clamp(distToGoal, 1.30f, 1.85f);
            DetectObstacleSpanAhead(GetGameManager(), mando, mp, moveDir, leapDist);
            setRbVelX(0.0f);
            gWalkStuckTimer = 0.0f;
            StartSuperLeap(mando, moveDir, leapDist, 0.44f);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: ActiveAI stuck-wall auto-leap! dir=%.0f dist=%.2f", moveDir, leapDist);
            return true;
        }
        return false;
    };

    if (target)
    {
        gAiFollowActive = false;
        float dxT = targetPos.x - mp.x;
        float adx = std::fabs(dxT);
        const float flipDeadzone = berserkNow ? 0.06f : 0.22f;
        bool faceR = gCommittedFaceRight;
        if (dxT > flipDeadzone) faceR = true;
        else if (dxT < -flipDeadzone) faceR = false;
        float dir = faceR ? 1.0f : -1.0f;

        gAiHasFaceOverride = true;
        gAiWantFaceRight = faceR;

        const float engageX = berserkNow ? 1.80f : 1.45f;
        if (adx <= engageX && std::fabs(targetPos.y - mp.y) <= 1.65f)
        {
            gWalkStuckTimer = 0.0f;
            gWalkStuckDir = 0.0f;
            // Close enough (including right under M.A.X's feet!): stop & unleash Berserk combos or cleave!
            setRbVelX(0.0f);
            if (berserkNow)
            {
                SetUnitFacingDirect(mando, faceR);
                ApplyArmSideForFacing(faceR);
            }
            if (berserkNow && gBerserkHitStreak >= 4 && gBerserkSlamCd <= 0.0f && !gDaiActive && !gLoanActive)
            {
                gNormalSlashTimer = 0.0f;
                gDaiActive = true;
                gDaiTimer = 0.0f;
                gDaiImpacted = false;
                gBerserkSlamCd = 5.5f;
                gBerserkHitStreak = 1;
            }
            else if (berserkNow && gBerserkFlurryCd <= 0.0f && (gBerserkSwingCount == 0 || gBerserkSwingCount >= 3) && !gLoanActive && !gDaiActive)
            {
                gNormalSlashTimer = 0.0f;
                gLoanActive = true;
                gLoanTimer = 0.0f;
                gLoanSlashIdx = 0;
                gBerserkFlurryCd = 2.60f;
                gBerserkSwingCount = 1;
            }
            else if (gNormalSlashCooldown <= 0.0f)
            {
                gNormalSlashTimer = kNormalSlashDur;
                gNormalSlashHitDone = false;
                gNormalSlashCooldown = berserkNow ? 0.12f : 0.82f;
                if (berserkNow)
                    ++gBerserkSwingCount;
            }
        }
        else
        {
            if (berserkNow && adx > 1.65f && gBerserkLeapCd <= 0.0f && gLeapCooldown <= 0.0f && gLeapPhase == kLeapNone)
            {
                float pounceDist = std::clamp(adx - 0.50f, 1.25f, 3.20f);
                setRbVelX(0.0f);
                StartSuperLeap(mando, dir, pounceDist, 0.32f);
                gBerserkLeapCd = 1.55f;
                return;
            }
            if (gLeapCooldown <= 0.0f && gObstacleScanTimer <= 0.0f)
            {
                gObstacleScanTimer = 0.15f;
                float leapDist = 1.65f;
                if (DetectObstacleSpanAhead(GetGameManager(), mando, mp, dir, leapDist))
                {
                    setRbVelX(0.0f);
                    StartSuperLeap(mando, dir, leapDist, 0.44f);
                    return;
                }
            }
            // Heavy stomp walk / ferocious Berserk rush toward enemy
            float spd = berserkNow ? 2.45f : ((gDefendPlayerTimer > 0.0f) ? 1.05f : 0.78f);
            float step = std::min(std::max(0.0f, adx - 1.05f), spd * dt);
            if (step > 0.0001f)
            {
                SetWorldPos(mTr, {mp.x + dir * step, mp.y, mp.z});
                gAiMoving = true;
                if (checkStuckAndLeap(dir, adx))
                    return;
            }
            setRbVelX(0.0f);
        }
    }
    else
    {
        // No threat: follow Player only when Player walks far away (> 1.15f);
        // NEVER flee or swap sides when Player approaches M.A.X so they can stand side-by-side!
        float dxRaw = puPos.x - mp.x;
        float distX = std::fabs(dxRaw);
        if (distX > 1.15f)
            gAiFollowActive = true;
        else if (distX <= 0.42f)
            gAiFollowActive = false;

        if (gAiFollowActive)
        {
            float moveDir = (dxRaw >= 0.0f) ? 1.0f : -1.0f;
            if (gLeapCooldown <= 0.0f && gObstacleScanTimer <= 0.0f)
            {
                gObstacleScanTimer = 0.15f;
                float leapDist = 1.65f;
                if (DetectObstacleSpanAhead(GetGameManager(), mando, mp, moveDir, leapDist))
                {
                    setRbVelX(0.0f);
                    StartSuperLeap(mando, moveDir, leapDist, 0.44f);
                    return;
                }
            }
            float spd = (distX > 2.2f) ? 1.08f : 0.72f;
            float step = std::min(std::max(0.0f, distX - 0.36f), spd * dt);
            gAiHasFaceOverride = true;
            gAiWantFaceRight = (moveDir > 0.0f);
            if (step > 0.0001f)
            {
                SetWorldPos(mTr, {mp.x + moveDir * step, mp.y, mp.z});
                gAiMoving = true;
                if (checkStuckAndLeap(moveDir, distX))
                    return;
            }
        }
        else
        {
            gWalkStuckTimer = 0.0f;
            gWalkStuckDir = 0.0f;
        }
        setRbVelX(0.0f);
    }
}

static void TickNormalSlashControl(Il2CppObject *actor, Vec3 mp, float dt, int uState, bool allowUnitStateTrigger)
{
    if (allowUnitStateTrigger)
    {
        if (gTestNormalSlashReq.exchange(false, std::memory_order_acq_rel) && !gLoanActive && !gDaiActive)
        {
            gNormalSlashTimer = kNormalSlashDur;
            gNormalSlashHitDone = false;
            gNormalSlashCooldown = 0.85f;
        }
        if (uState == 2 /*Attacking*/ && gPrevUnitState != 2 && !gLoanActive && !gDaiActive && gNormalSlashCooldown <= 0.0f)
        {
            gNormalSlashTimer = kNormalSlashDur;
            gNormalSlashHitDone = false;
            gNormalSlashCooldown = 0.85f;
        }
        gPrevUnitState = uState;
    }

    if (gNormalSlashTimer > 0.0f && !gLoanActive && !gDaiActive && gLeapPhase == kLeapNone)
    {
        SetCanvasSortOrder(gRig.rightUpperCanvas, gRig.baseOrd + 10);
        SetCanvasSortOrder(gRig.rightForeCanvas,  gRig.baseOrd + 11);
        SetCanvasSortOrder(gRig.riotBladeCanvas,  gRig.baseOrd + 12);

        const bool berserkSwing = (!gFusionModeActive && gBerserkTimer > 0.0f);
        gNormalSlashTimer = std::max(0.0f, gNormalSlashTimer - dt * (berserkSwing ? 2.15f : 1.0f));
        float u = std::clamp(1.0f - (gNormalSlashTimer / kNormalSlashDur), 0.0f, 1.0f);

        auto smooth01 = [](float t) {
            t = std::clamp(t, 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };
        auto easeOutCub = [](float t) {
            t = std::clamp(t, 0.0f, 1.0f);
            float inv = 1.0f - t;
            return 1.0f - inv * inv * inv;
        };
        auto easeInPow = [](float t) {
            t = std::clamp(t, 0.0f, 1.0f);
            return t * t * 0.45f + t * 0.55f;
        };
        auto lerpf = [](float a, float b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); };

        float bodyRot = -11.0f, bodyY = 0.030f, pelvisRot = -4.4f, rootYOff = 0.0f;
        float thF = 20.0f, shF = -23.0f, thB = -24.0f, shB = -4.0f;
        float lu = 24.0f, lf = -28.0f;
        float ru = -14.0f, rf = 26.0f, bladeRot = -88.0f, bladeScale = 0.84f;

        if (u < 0.34f)
        {
            float p = smooth01(u / 0.34f);
            float pLift = easeOutCub(u / 0.34f);
            bodyRot   = lerpf(-11.0f, +8.0f, p);
            bodyY     = lerpf(+0.030f, +0.045f, p);
            pelvisRot = lerpf(-4.4f, +4.0f, p);
            rootYOff  = lerpf(0.0f, +0.010f, p);
            thF = lerpf(+20.0f, +26.0f, p);
            shF = lerpf(-23.0f, -32.0f, p);
            thB = lerpf(-24.0f, -32.0f, p);
            shB = lerpf(-4.0f,  -14.0f, p);
            lu  = lerpf(+24.0f, +50.0f, pLift);
            lf  = lerpf(-28.0f, -40.0f, pLift);
            ru  = lerpf(-14.0f, +138.0f, pLift);
            rf  = lerpf(+26.0f, +32.0f, p);
            bladeRot   = lerpf(-88.0f, -90.0f, p);
            bladeScale = lerpf(0.84f, 0.90f, p);
        }
        else if (u < 0.58f)
        {
            float raw = (u - 0.34f) / 0.24f;
            float pBody = smooth01(raw);
            float pArm  = easeInPow(raw);
            bodyRot   = lerpf(+8.0f, -22.0f, pBody);
            bodyY     = lerpf(+0.045f, -0.008f, pBody);
            pelvisRot = lerpf(+4.0f, -10.0f, pBody);
            rootYOff  = lerpf(+0.010f, -0.034f, pBody);
            thF = lerpf(+26.0f, +38.0f, pBody);
            shF = lerpf(-32.0f, -42.0f, pBody);
            thB = lerpf(-32.0f, -40.0f, pBody);
            shB = lerpf(-14.0f, -10.0f, pBody);
            lu  = lerpf(+50.0f, -30.0f, pBody);
            lf  = lerpf(-40.0f, -14.0f, pBody);
            ru  = lerpf(+138.0f, +8.0f, pArm);
            rf  = (raw < 0.50f) ? lerpf(+32.0f, +56.0f, raw / 0.50f)
                                : lerpf(+56.0f, +36.0f, (raw - 0.50f) / 0.50f);
            bladeRot   = lerpf(-90.0f, -86.0f, pArm);
            bladeScale = (raw < 0.55f) ? lerpf(0.90f, 0.94f, raw / 0.55f)
                                       : lerpf(0.94f, 0.88f, (raw - 0.55f) / 0.45f);

            if (!gNormalSlashHitDone && u >= 0.46f)
            {
                gNormalSlashHitDone = true;
                float dir = GetFacingSign(actor);
                if (auto *sm = FindSingleton("SoundManager"))
                {
                    if (auto *sw = ReadObjField(sm, "SwingSound"))
                    {
                        Vec2 pos2{mp.x, mp.y};
                        float mult = 0.95f;
                        void *pArgs[3] = {sw, &pos2, &mult};
                        if (auto *m = FindMethodNG(Il2cpp::GetObjectClass(sm), "PlayThis", 3))
                        {
                            Il2CppException *exc = nullptr;
                            Il2cpp::RuntimeInvoke(m, sm, pArgs, &exc);
                        }
                    }
                }
                auto hitList = FindEnemiesAround(actor, {mp.x + dir * 0.75f, mp.y}, berserkSwing ? 2.75f : 2.2f);
                float dmg = GetEffectiveMaxTrueDmg(actor, 0) * (berserkSwing ? 1.65f : 1.0f);
                int bCnt = 0;
                for (auto *e : hitList)
                {
                    if (!e || !IsUnityTexAlive(e) || !IsAliveEnemyUnit(e, actor)) continue;
                    auto *etr = GetTransform(e);
                    if (!etr) continue;
                    Vec3 ep = GetWorldPos(etr);
                    float ex = ep.x - mp.x;
                    float ey = std::fabs(ep.y - mp.y);
                    float maxReachX = berserkSwing ? 2.35f : 1.75f;
                    float pointBlankX = berserkSwing ? 1.10f : 0.85f;
                    if (ey <= 1.75f && ((ex * dir >= -0.65f && ex * dir <= maxReachX) || std::fabs(ex) <= pointBlankX))
                    {
                        std::string eName = ReadUnityObjectName(e);
                        DealTrueDamage(e, dmg, actor, 0 /*Melee*/);
                        if (berserkSwing && IsUnityTexAlive(e))
                        {
                            if (auto *erb = ReadObjField(e, "MyRB"); erb && IsUnityTexAlive(erb))
                            {
                                Vec2 kb{dir * 1.6f, +1.2f};
                                void *ka[1] = {&kb};
                                InvokeMethod(erb, "set_velocity", ka, 1);
                            }
                        }
                        if (bCnt < kBleedPoolSize && IsUnityTexAlive(e))
                            SpawnBleedFxOnEnemy(e, actor, 0);
                        ++bCnt;
                        __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                            "ProjectMax: NormalSlash hit target=%s dmg=%.0f distX=%.2f",
                                            eName.c_str(), dmg, ex);
                    }
                }
            }
        }
        else if (u < 0.70f)
        {
            float p = smooth01((u - 0.58f) / 0.12f);
            bodyRot   = lerpf(-22.0f, -24.0f, p);
            bodyY     = lerpf(-0.008f, -0.012f, p);
            pelvisRot = lerpf(-10.0f, -11.0f, p);
            rootYOff  = lerpf(-0.034f, -0.040f, p);
            thF = lerpf(+38.0f, +40.0f, p);
            shF = lerpf(-42.0f, -45.0f, p);
            thB = lerpf(-40.0f, -40.0f, p);
            shB = lerpf(-10.0f, -11.0f, p);
            lu  = lerpf(-30.0f, -34.0f, p);
            lf  = lerpf(-14.0f, -12.0f, p);
            ru  = lerpf(+8.0f, -4.0f, p);
            rf  = lerpf(+36.0f, +30.0f, p);
            bladeRot   = lerpf(-86.0f, -88.0f, p);
            bladeScale = lerpf(0.88f, 0.85f, p);
        }
        else
        {
            float p = smooth01((u - 0.70f) / 0.30f);
            bodyRot   = lerpf(-24.0f, -11.0f, p);
            bodyY     = lerpf(-0.012f, +0.030f, p);
            pelvisRot = lerpf(-11.0f, -4.4f, p);
            rootYOff  = lerpf(-0.040f, 0.0f, p);
            thF = lerpf(+40.0f, +20.0f, p);
            shF = lerpf(-45.0f, -23.0f, p);
            thB = lerpf(-40.0f, -24.0f, p);
            shB = lerpf(-11.0f, -4.0f,  p);
            lu  = lerpf(-34.0f, +24.0f, p);
            lf  = lerpf(-12.0f, -28.0f, p);
            ru  = lerpf(-4.0f, -14.0f, p);
            rf  = lerpf(+30.0f, +26.0f, p);
            bladeRot   = -88.0f;
            bladeScale = lerpf(0.85f, 0.84f, p);
        }

        if (gRig.rigRootTr && !gDaiActive)
            SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY + rootYOff, 0.0f});
        if (gRig.bodyTr)    SetLocalPos(gRig.bodyTr, {+0.020f, bodyY, 0.0f});
        if (gRig.bodyTr)    SetLocalEuler(gRig.bodyTr, {0, 0, bodyRot});
        if (gRig.pelvisTr)  SetLocalEuler(gRig.pelvisTr, {0, 0, pelvisRot});
        if (gRig.frontThighTr) SetLocalEuler(gRig.frontThighTr, {0, 0, thF});
        if (gRig.frontShinTr)  SetLocalEuler(gRig.frontShinTr,  {0, 0, shF});
        if (gRig.backThighTr)  SetLocalEuler(gRig.backThighTr,  {0, 0, thB});
        if (gRig.backShinTr)   SetLocalEuler(gRig.backShinTr,   {0, 0, shB});
        ApplyShoulderTrack(actor, bodyRot, bodyY);
        if (gRig.leftUpperTr)  SetLocalEuler(gRig.leftUpperTr,  {0, 0, lu});
        if (gRig.leftFistTr)   SetLocalEuler(gRig.leftFistTr,   {0, 0, lf});
        if (gRig.rightUpperTr) SetLocalEuler(gRig.rightUpperTr, {0, 0, ru});
        if (gRig.rightForeTr)  SetLocalEuler(gRig.rightForeTr,  {0, 0, rf});
        SetRiotBladeVisual(false, bladeScale, bladeRot);

        if (gNormalSlashTimer <= 0.001f)
        {
            if (gRig.rigRootTr)    SetLocalPos(gRig.rigRootTr, {0.0f, gRig.baseRootLocalY, 0.0f});
            if (gRig.bodyTr)       SetLocalPos(gRig.bodyTr, {+0.020f, +0.030f, 0.0f});
            if (gRig.bodyTr)       SetLocalEuler(gRig.bodyTr, {0, 0, -11.0f});
            if (gRig.pelvisTr)     SetLocalEuler(gRig.pelvisTr, {0, 0, -4.4f});
            if (gRig.frontThighTr) SetLocalEuler(gRig.frontThighTr, {0, 0, +20.0f});
            if (gRig.frontShinTr)  SetLocalEuler(gRig.frontShinTr,  {0, 0, -23.0f});
            if (gRig.backThighTr)  SetLocalEuler(gRig.backThighTr,  {0, 0, -24.0f});
            if (gRig.backShinTr)   SetLocalEuler(gRig.backShinTr,   {0, 0, -4.0f});
            if (gRig.leftUpperTr)  SetLocalEuler(gRig.leftUpperTr,  {0, 0, +24.0f});
            if (gRig.leftFistTr)   SetLocalEuler(gRig.leftFistTr,   {0, 0, -28.0f});
            if (gRig.rightUpperTr) SetLocalEuler(gRig.rightUpperTr, {0, 0, -14.0f});
            if (gRig.rightForeTr)  SetLocalEuler(gRig.rightForeTr,  {0, 0, +26.0f});
            SetRiotBladeVisual(false, 0.84f, -88.0f);
            gRig.lastArmFacing = -1;
            bool lr = true;
            ReadValField<bool>(actor, "LookingRight", lr);
            ApplyArmSideForFacing(lr);
        }
    }
}

static void ResetFusionCooldowns()
{
    for (int i = 0; i < kFusionSkillCount; ++i)
        gFusionSkillCd[i] = 0.0f;
}

static void ResetCombatStateForFusionTransition(Il2CppObject *mando, bool exitingFusion)
{
    ResetFusionCooldowns();
    CancelAllMaxCombat(gRig.unit, false);
    if (mando && mando != gRig.unit && IsUnityTexAlive(mando))
    {
        WriteObjField(mando, "Current_Target", nullptr);
        InvokeMethod(mando, "Stop_AI", nullptr, 0);
        if (auto *rb = ReadObjField(mando, "MyRB"))
        {
            Vec2 curV{0.0f, 0.0f};
            if (auto *r = InvokeMethod(rb, "get_velocity", nullptr, 0))
                curV = Il2cpp::GetUnboxedValue<Vec2>(r);
            Vec2 stopV{0.0f, curV.y};
            void *vArgs[1] = {&stopV};
            InvokeMethod(rb, "set_velocity", vArgs, 1);
        }
    }

    gLoanActive = false;
    gLoanTimer = 0.0f;
    gLoanSlashIdx = 0;
    gDaiActive = false;
    gDaiTimer = 0.0f;
    gDaiImpacted = false;
    gRoarActive = false;
    gRoarTimer = 0.0f;
    gRoarHitDone = false;
    gRoarCooldown = 1.5f;
    gRoarHpLostAccum = 0.0f;
    gLastMandoHp = -1.0f;
    gLastMaxCombatHp = -1.0f;
    gBerserkTimer = 0.0f;
    gBerserkHitStreak = 0;
    gBerserkSwingCount = 0;
    gBerserkAttacker = PinnedUnit{};
    gNormalSlashTimer = 0.0f;
    gNormalSlashHitDone = false;
    gNormalSlashCooldown = 0.6f;
    gPrevUnitState = 0;
    gTestNormalSlashReq.store(false, std::memory_order_release);
    gDevourActive = false;
    gDevourTarget = nullptr;
    gDevourTargetPin.reset();
    gDevourQueue.clear();
    gDevourQueueGapTimer = 0.0f;
    gLeapPhase = kLeapNone;
    gLeapCooldown = 0.8f;
    gShowcasePendingFireSkill = 0;
    gPendingKills.store(0, std::memory_order_relaxed);
    gPendingFusionEvoPts.store(0, std::memory_order_relaxed);
    gCachedNearbyEnemies.clear();
    gCachedNearbyPins.clear();
    gStickyTarget = PinnedUnit{};
    gEnemyScanTimer = 0.25f;
    gHasPrevUnitX = false;

    if (exitingFusion)
    {
        bool changed = false;
        if (gSave.kill50 >= kLoanKillReq) { gSave.kill50 = kLoanKillReq - 1; changed = true; }
        if (gSave.kill100 >= kDaiKillReq) { gSave.kill100 = kDaiKillReq - 1; changed = true; }
        if (changed)
            SavePersist();
    }
}

static void GetFusionSkillCooldowns(float outCd[kFusionSkillCount], float outMax[kFusionSkillCount])
{
    for (int i = 0; i < kFusionSkillCount; ++i)
    {
        outCd[i] = gFusionSkillCd[i];
        outMax[i] = kFusionSkillMaxCd[i];
    }
}

static bool IsAnyFullBodySkillBusy()
{
    return gDevourActive || gLoanActive || gDaiActive || gRoarActive || (gLeapPhase != kLeapNone);
}

static bool CanCastFusionSkill(int idx)
{
    if (idx < 0 || idx >= kFusionSkillCount || !gFusionModeActive || !gRig.built)
        return false;
    if (gFusionSkillCd[idx] > 0.0f)
        return false;
    if (idx == 0)
        return !IsAnyFullBodySkillBusy() && gNormalSlashTimer <= 0.05f;
    return !IsAnyFullBodySkillBusy();
}

static bool TriggerFusionSkill(Il2CppObject *actor, int skillIdx)
{
    if (!CanCastFusionSkill(skillIdx) || !actor || !IsUnityTexAlive(actor))
        return false;
    auto *aTr = GetTransform(actor);
    if (!aTr) return false;
    Vec3 ap = GetWorldPos(aTr);

    if (skillIdx == 0) // Normal Greatsword Slash
    {
        gNormalSlashTimer = kNormalSlashDur;
        gNormalSlashHitDone = false;
        gNormalSlashCooldown = 0.0f;
        gFusionSkillCd[0] = kFusionSkillMaxCd[0];
        return true;
    }
    if (skillIdx == 1) // Abyssal Roar
    {
        gFusionLockedFaceR = (GetFacingSign(actor) >= 0.0f);
        StartAbyssalRoar(actor);
        gFusionSkillCd[1] = kFusionSkillMaxCd[1];
        return true;
    }
    if (skillIdx == 2) // Chaotic Blade Flurry
    {
        gFusionLockedFaceR = (GetFacingSign(actor) >= 0.0f);
        gNormalSlashTimer = 0.0f;
        gLoanActive = true;
        gLoanTimer = 0.0f;
        gLoanSlashIdx = 0;
        TriggerPlayerResonance();
        gFusionSkillCd[2] = kFusionSkillMaxCd[2];
        return true;
    }
    if (skillIdx == 3) // Colossal Cleave
    {
        gFusionLockedFaceR = (GetFacingSign(actor) >= 0.0f);
        gNormalSlashTimer = 0.0f;
        gDaiActive = true;
        gDaiTimer = 0.0f;
        gDaiImpacted = false;
        TriggerPlayerResonance();
        gFusionSkillCd[3] = kFusionSkillMaxCd[3];
        return true;
    }
    if (skillIdx == 4) // Gluttonous Absorption (prioritize Boss or <=25% HP enemy within 10m, else nearest alive enemy)
    {
        auto live = FindEnemiesAround(actor, {ap.x, ap.y}, 10.0f);
        Il2CppObject *bestPrio = nullptr;
        float bestPrioDist = 10.05f;
        Il2CppObject *bestAny = nullptr;
        float bestAnyDist = 10.05f;

        auto considerVec = [&](const std::vector<Il2CppObject *> &vec) {
            for (auto *e : vec)
            {
                if (!e || !IsUnityTexAlive(e) || !IsAliveEnemyUnit(e, actor)) continue;
                auto *etr = GetTransform(e);
                if (!etr) continue;
                Vec3 ep = GetWorldPos(etr);
                float d = std::hypot(ep.x - ap.x, ep.y - ap.y);
                if (d > 10.0f) continue;

                bool isPrio = false;
                if (auto *ud = ReadObjField(e, "MyUnitData"))
                {
                    int32_t cls = 0;
                    ReadValField<int32_t>(ud, "MyEnemyClass", cls);
                    if (cls == 2) isPrio = true;
                    float hp = 0.0f, maxHp = 0.0f;
                    ReadValField<float>(ud, "Current_HP", hp);
                    ReadValField<float>(e, "Current_Max_HP", maxHp);
                    if (maxHp <= 0.0f) ReadValField<float>(ud, "Origin_Max_HP", maxHp);
                    if (maxHp > 0.0f && hp / maxHp <= 0.25f) isPrio = true;
                }
                if (isPrio && d < bestPrioDist)
                {
                    bestPrioDist = d;
                    bestPrio = e;
                }
                if (d < bestAnyDist)
                {
                    bestAnyDist = d;
                    bestAny = e;
                }
            }
        };
        considerVec(live);
        considerVec(gCachedNearbyEnemies);
        Il2CppObject *best = bestPrio ? bestPrio : bestAny;
        if (!best)
        {
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Fusion Devour skipped (no target within 10m)");
            return false;
        }
        gFusionLockedFaceR = (GetFacingSign(actor) >= 0.0f);
        gNormalSlashTimer = 0.0f;
        StartDevourTarget(actor, best, 1.6f);
        gFusionSkillCd[4] = kFusionSkillMaxCd[4];
        return true;
    }
    if (skillIdx == 5) // Obstacle Super Leap
    {
        float dir = GetFacingSign(actor);
        gFusionLockedFaceR = (dir >= 0.0f);
        float leapDist = 2.35f;
        DetectObstacleSpanAhead(GetGameManager(), actor, ap, dir, leapDist);
        gNormalSlashTimer = 0.0f;
        StartSuperLeap(actor, dir, leapDist, 0.50f);
        gFusionSkillCd[5] = kFusionSkillMaxCd[5];
        return true;
    }
    return false;
}

static void RunFusionFrameTick(Il2CppObject *gm, Il2CppObject *pu, float dt)
{
    if (!pu || !IsUnityTexAlive(pu))
        return;

    for (int i = 0; i < kFusionSkillCount; ++i)
    {
        if (gFusionSkillCd[i] > 0.0f)
            gFusionSkillCd[i] = std::max(0.0f, gFusionSkillCd[i] - dt);
    }

    uintptr_t puPtr = reinterpret_cast<uintptr_t>(pu);

    // Ingest enemy kills & award M.A.X Evolution Points while fused
    int gainedKills = gPendingKills.exchange(0, std::memory_order_relaxed);
    int gainedEvo   = gPendingFusionEvoPts.exchange(0, std::memory_order_relaxed);
    int curPk = 0;
    if (ReadValField<int>(pu, "CurrentKillCount", curPk))
    {
        if (puPtr == gLastKillTrackPlayer && gLastPlayerKillCount >= 0 && curPk > gLastPlayerKillCount)
        {
            int deltaPk = curPk - gLastPlayerKillCount;
            if (deltaPk > gainedKills)
            {
                int missed = deltaPk - gainedKills;
                gainedKills += missed;
                gainedEvo   += missed;
            }
        }
        gLastKillTrackPlayer = puPtr;
        gLastPlayerKillCount = curPk;
    }
    if (gainedKills > 0 || gainedEvo > 0)
    {
        gSave.totalKills += gainedKills;
        if (gainedEvo > 0)
        {
            int prevEvoLv = gSave.evoLevel;
            gSave.evoPoints += gainedEvo;
            while (gSave.evoPoints >= 100)
            {
                gSave.evoPoints -= 100;
                gSave.evoLevel += 1;
            }
            if ((gSave.evoLevel / 10) > (prevEvoLv / 10))
            {
                std::lock_guard<std::mutex> lk(gMutMtx);
                SyncMutationSnapshotLocked();
            }
            SpawnEvoGainPopup(pu, gainedEvo, prevEvoLv, gSave.evoLevel);
        }
        SavePersist();
        if (gPMaxUnit && IsUnityTexAlive(gPMaxUnit))
            ApplyStatsAndName(gPMaxUnit, false);
    }

    if (!gRig.built || gRig.unitPtr != puPtr || !IsUnityTexAlive(gRig.rigRootTr))
    {
        BuildRigOnProjectMax(pu, true);
        gHasPrevUnitX = false;
    }
    if (!gRig.built)
        return;
    if (!gRig.grounded)
        RecalibrateGroundAlignment(pu);

    static float sGroundDriftAccum = 0.0f;
    sGroundDriftAccum += dt;
    if (gRig.grounded && gLeapPhase == kLeapNone && !gDevourActive && sGroundDriftAccum >= 0.25f)
    {
        sGroundDriftAccum = 0.0f;
        if (gRig.frontShinTr && gRig.backShinTr)
        {
            float collMinY = 0.0f;
            bool haveCol = false;
            Il2CppObject *col = ReadObjField(pu, "CurrentMyCol");
            if (!col) col = ReadObjField(pu, "MyColl");
            if (col)
            {
                if (auto *r = InvokeMethod(col, "get_bounds", nullptr, 0))
                {
                    UBounds b = Il2cpp::GetUnboxedValue<UBounds>(r);
                    float cmY = b.center.y - b.extents.y;
                    Vec3 up = GetWorldPos(GetTransform(pu));
                    if (b.extents.y > 0.05f && std::isfinite(cmY) &&
                        std::fabs(cmY - up.y) < 1.8f && std::fabs(b.center.x - up.x) < 2.0f)
                    {
                        collMinY = cmY;
                        haveCol = true;
                    }
                }
            }
            if (haveCol)
            {
                Vec3 fSole = TransformPoint(gRig.frontShinTr, {+0.03f, -0.361f, 0.0f});
                Vec3 bSole = TransformPoint(gRig.backShinTr,  {+0.03f, -0.361f, 0.0f});
                float minSoleY = std::min(fSole.y, bSole.y);
                if (std::fabs((collMinY - 0.03f) - minSoleY) > 0.25f)
                {
                    gRig.grounded = false;
                    RecalibrateGroundAlignment(pu);
                }
            }
        }
    }

    bool puLookR = true;
    ReadValField<bool>(pu, "LookingRight", puLookR);
    if (gLeapPhase != kLeapNone)
    {
        // Only SuperLeap's parabolic jump arc controls facing during its brief jump
        SetUnitFacingDirect(pu, gFusionLockedFaceR);
        ApplyArmSideForFacing(gFusionLockedFaceR);
    }
    else
    {
        // Never overwrite player LookingRight or zero player RB velocity during Devour/Roar/Flurry/Cleave/Slash!
        gFusionLockedFaceR = puLookR;
        ApplyArmSideForFacing(puLookR);
    }

    auto *puTr = GetTransform(pu);
    if (!puTr) return;
    Vec3 pp = GetWorldPos(puTr);
    if (gHasPrevUnitX && std::fabs(pp.x - gPrevUnitX) > 3.0f)
    {
        gHasPrevUnitX = false;
        gRig.grounded = false;
    }
    float actualDx = gHasPrevUnitX ? (pp.x - gPrevUnitX) : 0.0f;
    float actualVx = gHasPrevUnitX ? (std::fabs(actualDx) / dt) : 0.0f;
    gPrevUnitX = pp.x;
    gHasPrevUnitX = true;

    bool lockLegs = (gLeapPhase != kLeapNone) || gDaiActive;
    bool isMoving = !lockLegs && (actualVx > 0.14f);
    if (isMoving && std::fabs(actualDx) > 0.0004f)
        gWalkCyclePhase += std::min(std::fabs(actualDx) * 13.0f, dt * 10.5f);
    float targetMove = isMoving ? 1.0f : 0.0f;
    if (lockLegs)
        gSmoothedMove = 0.0f;
    else
        gSmoothedMove += (targetMove - gSmoothedMove) * std::min(1.0f, dt * 10.0f);

    TickHulkPoseAnim(dt);

    if (gRig.tongueTr && !gDevourActive && !gRoarActive)
    {
        float freq = 3.5f + 10.5f * gSmoothedMove;
        float ampDeg = 6.0f + 24.0f * gSmoothedMove;
        SetLocalEuler(gRig.tongueTr, {0, 0, -8.0f + ampDeg * std::sin(gAnimTime * freq)});
        SetLocalScale(gRig.tongueTr, {1.00f + 0.14f * gSmoothedMove * std::cos(gAnimTime * freq), 1.00f, 1.0f});
    }
    if (!gDevourActive && !gRoarActive && gLeapPhase == kLeapNone)
    {
        float tAmp = 5.0f + 11.0f * gSmoothedMove;
        if (gRig.btTr[0]) { SetLocalEuler(gRig.btTr[0], {0, 0, -6.0f + tAmp * std::sin(gAnimTime * 3.8f)});        SetLocalScale(gRig.btTr[0], {1.05f, 1.05f, 1.0f}); }
        if (gRig.btTr[1]) { SetLocalEuler(gRig.btTr[1], {0, 0, +8.0f + tAmp * std::sin(gAnimTime * 4.2f + 1.3f)}); SetLocalScale(gRig.btTr[1], {1.08f, 1.08f, 1.0f}); }
        if (gRig.btTr[2]) { SetLocalEuler(gRig.btTr[2], {0, 0, -4.0f + tAmp * std::cos(gAnimTime * 4.0f + 0.7f)}); SetLocalScale(gRig.btTr[2], {1.04f, 1.04f, 1.0f}); }
        if (gRig.btTr[3]) { SetLocalEuler(gRig.btTr[3], {0, 0, +6.0f + tAmp * std::sin(gAnimTime * 3.6f + 2.5f)}); SetLocalScale(gRig.btTr[3], {0.98f, 0.98f, 1.0f}); }
    }

    TickAbyssalRoar(pu, dt);
    TickLoanDaoTram(pu, dt);
    TickClawWaveProjectiles(dt);
    TickBleedFx(dt);
    TickDaiDaoTram(pu, dt);
    TickDevour(pu, dt);
    TickSuperLeap(pu, dt);
    TickWorldFloatTexts(dt);

    if (gCrackFadeTimer > 0.0f && gRig.groundCrackGo && IsUnityTexAlive(gRig.groundCrackGo))
    {
        gCrackFadeTimer -= dt;
        if (gRig.groundCrackRaw && IsUnityTexAlive(gRig.groundCrackRaw))
        {
            float a = std::clamp(gCrackFadeTimer / 0.6f, 0.0f, 1.0f);
            UColor c{1.0f, 1.0f, 1.0f, a};
            void *cArgs[1] = {&c};
            InvokeMethod(gRig.groundCrackRaw, "set_color", cArgs, 1);
        }
        if (gCrackFadeTimer <= 0.0f)
            SetActiveGO(gRig.groundCrackGo, false);
    }

    int uState = 0;
    ReadValField<int>(pu, "CurrentState", uState);
    TickNormalSlashControl(pu, pp, dt, uState, false);

    // Symbiotic cellular regeneration while fused (+2.5% MaxHP/sec, UI synced smoothly every 0.25s)
    static float sRegenUiAccum = 0.0f;
    if (auto *pud = ReadObjField(pu, "MyUnitData"))
    {
        float curHp = 0.0f, maxHp = 0.0f;
        ReadValField<float>(pud, "Current_HP", curHp);
        ReadValField<float>(pu, "Current_Max_HP", maxHp);
        if (curHp > 0.0f && maxHp > curHp)
        {
            curHp = std::min(maxHp, curHp + maxHp * 0.025f * dt);
            WriteValField<float>(pud, "Current_HP", curHp);
            sRegenUiAccum += dt;
            if (sRegenUiAccum >= 0.25f)
            {
                sRegenUiAccum = 0.0f;
                if (auto *ui = FindSingleton("UIManager"))
                    InvokeMethod(ui, "Update_Players_HP", nullptr, 0);
            }
        }
    }
    (void)gm;
}

static bool ApplyOneMutationBuffToUnit(Il2CppObject *unit, const std::string &bid)
{
    if (!unit || bid.empty() || !IsUnityTexAlive(unit)) return false;
    auto *bm = FindSingleton("BuffManager");
    if (!bm) return false;
    auto *sId = Il2cpp::NewString(bid.c_str());
    void *qArgs[1] = {sId};
    Il2CppObject *buffObj = InvokeMethod(bm, "QueryThisMutationBuff", qArgs, 1);
    if (!buffObj)
    {
        if (auto *hm = ReadObjField(bm, "Hideous_Mutations"))
        {
            int n = ListGetCount(hm);
            for (int i = 0; i < n; ++i)
            {
                auto *b = ListGetItem(hm, i);
                if (b && ReadUnityObjectName(b) == bid)
                {
                    buffObj = b;
                    break;
                }
            }
        }
    }
    if (!buffObj) return false;
    WriteValField<bool>(buffObj, "Infinite_Duration", true);
    if (auto *pb = ReadObjField(unit, "Perma_Buffz"))
        ListAddObj(pb, buffObj);
    if (auto *cm = ReadObjField(unit, "Current_MutationBuffs"))
        ListAddObj(cm, buffObj);
    void *aArgs[2] = {buffObj, unit};
    InvokeMethod(unit, "AddBuff", aArgs, 2);
    InvokeMethod(unit, "UpdateStat", nullptr, 0);
    return true;
}

static void ProcessMutationBuffSelection(Il2CppObject *mando)
{
    int dbg = gDebugAddLevelsReq.exchange(0, std::memory_order_acq_rel);
    if (dbg > 0)
    {
        gSave.evoLevel += dbg;
        SavePersist();
        if (mando && IsUnityTexAlive(mando))
            ApplyStatsAndName(mando, false);
        std::lock_guard<std::mutex> lk(gMutMtx);
        SyncMutationSnapshotLocked();
    }

    std::string wantPick;
    {
        std::lock_guard<std::mutex> lk(gMutMtx);
        SyncMutationSnapshotLocked();
        if (!gMutPendingSelectId.empty())
        {
            wantPick = gMutPendingSelectId;
            gMutPendingSelectId.clear();
        }
    }

    if (!wantPick.empty())
    {
        bool canAdd = false;
        {
            std::lock_guard<std::mutex> lk(gMutMtx);
            SyncMutationSnapshotLocked();
            canAdd = (gMutPendingCount > 0) && !HasMutationBuffIdLocked(wantPick);
        }
        if (canAdd)
        {
            if (mando && IsUnityTexAlive(mando))
                ApplyOneMutationBuffToUnit(mando, wantPick);
            gSave.mutationBuffIds.push_back(wantPick);
            SavePersist();
            std::lock_guard<std::mutex> lk(gMutMtx);
            SyncMutationSnapshotLocked();
            gMutPickerOpen = (gMutPendingCount > 0);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: Selected permanent Mutation Buff %s (owned=%zu pending=%d)",
                                wantPick.c_str(), gSave.mutationBuffIds.size(), gMutPendingCount);
        }
    }
}

static std::atomic<bool> gSoloChallengeSuspended{false};
static bool gMandoWasActiveBeforeSoloPause = false;

static void SetSoloChallengeSuspended(bool suspended)
{
    bool prev = gSoloChallengeSuspended.exchange(suspended, std::memory_order_acq_rel);
    if (prev == suspended)
        return;
    auto *mando = gLastActiveMaxUnit;
    if (!mando)
    {
        if (auto *gm = GetGameManager())
            mando = CreateOrFindProjectMaxUnit(gm, GetPlayerUnit());
    }
    if (!mando || !IsUnityTexAlive(mando))
        return;
    if (suspended)
    {
        bool act = false;
        if (auto *go = InvokeMethod(mando, "get_gameObject", nullptr, 0))
        {
            if (auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
                act = Il2cpp::GetUnboxedValue<bool>(r);
            gMandoWasActiveBeforeSoloPause = act;
            if (act)
                SetActiveGO(go, false);
        }
    }
    else
    {
        if (gMandoWasActiveBeforeSoloPause)
        {
            if (auto *go = InvokeMethod(mando, "get_gameObject", nullptr, 0))
                SetActiveGO(go, true);
        }
        gMandoWasActiveBeforeSoloPause = false;
    }
}

// ============================================================
// Per-Frame Main-Thread Tick (~60 FPS)
// ============================================================
static void TickOnMain()
{
    auto now = std::chrono::steady_clock::now();
    float dt = 0.016f;
    if (gLastFrameTp != std::chrono::steady_clock::time_point{})
        dt = std::clamp(std::chrono::duration<float>(now - gLastFrameTp).count(), 0.001f, 0.05f);
    gLastFrameTp = now;
    gAnimTime += dt;

    LoadPersist();
    InstallHooks();

    auto *gm = GetGameManager();
    auto *pu = GetPlayerUnit();
    if (!gm || !pu)
        return;

    // Wait until GameManager finishes loading save/scene (NEVER mutate Companions/ALL_CD during loading screen!)
    bool loadingOn = false, allLoading = false, dataLoaded = false, gameStarted = false;
    ReadValField<bool>(gm, "LoadingModeOn", loadingOn);
    ReadValField<bool>(gm, "ALL_Data_Loading", allLoading);
    ReadValField<bool>(gm, "Data_Loaded", dataLoaded);
    ReadValField<bool>(gm, "Game_Started", gameStarted);
    if (loadingOn || allLoading || !dataLoaded || !gameStarted)
        return;
    if (auto *ls = ReadObjField(gm, "LoadingScreenOB"))
    {
        bool lsAct = false;
        if (auto *r = InvokeMethod(ls, "get_activeInHierarchy", nullptr, 0))
            lsAct = Il2cpp::GetUnboxedValue<bool>(r);
        if (lsAct) return;
    }

    TickPlayerResonance(dt);

    // 0. Ensure standalone Slot #10 Project M.A.X Unit + UI slot exist (Doctor Mando in Slot #9 stays untouched!)
    auto *mando = CreateOrFindProjectMaxUnit(gm, pu);
    if (!mando)
        return;

    if (gSlot10CDPtr == 0)
        EnsureSlot10CompanionDisplayer(gm, mando);

    ProcessMutationBuffSelection(mando);

    if (gExternalFusionTickCb)
        gExternalFusionTickCb(gm, pu, mando, dt);

    if (gFusionModeActive)
    {
        RunFusionFrameTick(gm, pu, dt);
        return;
    }

    if (gSoloChallengeSuspended.load(std::memory_order_acquire))
    {
        if (IsUnityTexAlive(mando))
        {
            if (auto *go = InvokeMethod(mando, "get_gameObject", nullptr, 0))
            {
                bool act = false;
                if (auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
                    act = Il2cpp::GetUnboxedValue<bool>(r);
                if (act)
                    SetActiveGO(go, false);
            }
        }
        return;
    }

    uintptr_t mPtr = reinterpret_cast<uintptr_t>(mando);
    if (!gRig.built || gRig.unitPtr != mPtr)
    {
        BuildRigOnProjectMax(mando);
        ApplyStatsAndName(mando, true);
        gDevourActive = false;
        gDevourTarget = nullptr;
        gDevourTargetPin.reset();
        gDevourQueue.clear();
        gDevourQueueGapTimer = 0.0f;
        gFearedEnemies.clear();
        gCachedNearbyEnemies.clear();
        gCachedNearbyPins.clear();
        for (int bi = 0; bi < kBleedPoolSize; ++bi)
        {
            gBleedPool[bi].active = false;
            gBleedPool[bi].target = nullptr;
            gBleedPool[bi].targetPin.reset();
        }
        gLoanActive = false;
        gDaiActive = false;
        gRoarActive = false;
        gMaxWasDead = false;
        gMaxDeathAnimT = 0.0f;
        gMaxDownedElapsed = 0.0f;
        gLastMandoHp = -1.0f;
        gLastMaxCombatHp = -1.0f;
        gBerserkTimer = 0.0f;
        gBerserkHitStreak = 0;
        gBerserkSwingCount = 0;
        gBerserkAttacker = PinnedUnit{};
        gHasPrevUnitX = false;
    }

    auto checkMaxDead = [](Il2CppObject *u, float *hpOut = nullptr, bool *aliveOut = nullptr, int *stateOut = nullptr) -> bool {
        if (!u || !IsUnityTexAlive(u)) return false;
        int st = 0;
        ReadValField<int>(u, "CurrentState", st);
        bool alive = true;
        float hp = 1.0f;
        if (auto *ud = ReadObjField(u, "MyUnitData"))
        {
            ReadValField<bool>(ud, "Alive", alive);
            ReadValField<float>(ud, "Current_HP", hp);
        }
        if (hpOut) *hpOut = hp;
        if (aliveOut) *aliveOut = alive;
        if (stateOut) *stateOut = st;
        return (!alive || hp <= 0.0f || st == 6 /*Death*/);
    };

    // Periodic stat/name enforcement & keep cloned original SRs suppressed after EquipGear/LoadUnitData
    if (now - gLastStatRefresh > std::chrono::milliseconds(600))
    {
        gLastStatRefresh = now;
        HideAllMandoOriginalVisuals(mando);
        if (!checkMaxDead(mando))
            ApplyStatsAndName(mando, false);
        EnsureSlot10CompanionDisplayer(gm, mando);
        // Cleanly restore Slot #9 Doctor Mando's name if an old test save still had "Project M.A.X" on Real_Mando
        if (auto *origMando = ReadObjField(gm, "Real_Mando"))
        {
            if (auto *origUD = ReadObjField(origMando, "MyUnitData"))
            {
                if (ReadStrField(origUD, "UnitName").find("Project M.A.X") != std::string::npos)
                {
                    WriteStrField(origUD, "UnitName", "Doctor Mando");
                    WriteValField<bool>(origUD, "Companion_CustomNameAlreadySet", false);
                }
            }
        }
    }

    // Check if Project M.A.X is active in scene (TickTestShowcase can auto-summon it!)
    bool activeInWorld = false;
    if (auto *go = InvokeMethod(mando, "get_gameObject", nullptr, 0))
    {
        if (auto *r = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
            activeInWorld = Il2cpp::GetUnboxedValue<bool>(r);
    }
    gLastActiveMaxUnit = activeInWorld ? mando : nullptr;
    TickTestShowcase(gm, pu, mando, activeInWorld, dt);
    TickTestDummies(dt);
    if (!activeInWorld)
    {
        gRig.grounded = false; // Re-calibrate feet to dirt as soon as M.A.X enters the scene!
        gPendingFusionEvoPts.store(0, std::memory_order_relaxed);
        TickWorldFloatTexts(dt);
        return;
    }

    // Snap feet 100% flush onto the ground shadow ("그림자") once M.A.X is live in the scene!
    if (!gRig.grounded)
        RecalibrateGroundAlignment(mando);

#if WS_EDITION == 3
    {
        static const char *const kTestKillFlags[] = {
            "/data/user/0/com.LunariteStudio.WastelandStory/files/network_manager/ws_test_kill_max.flag",
            "/data/data/com.LunariteStudio.WastelandStory/files/ws_test_kill_max.flag"
        };
        for (const char *fp : kTestKillFlags)
        {
            struct stat stBuf{};
            if (::stat(fp, &stBuf) == 0)
            {
                std::remove(fp);
                DealTrueDamage(mando, 999999999.0f, pu, 0);
                if (!checkMaxDead(mando))
                {
                    if (auto *ud = ReadObjField(mando, "MyUnitData"))
                    {
                        WriteValField<float>(ud, "Current_HP", 0.0f);
                        WriteValField<bool>(ud, "Alive", false);
                    }
                    WriteValField<int>(mando, "CurrentState", 6);
                    InvokeMethod(mando, "UpdateAllyHPBar", nullptr, 0);
                    InvokeMethod(mando, "AllyHPBarCheck", nullptr, 0);
                }
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager", "ProjectMax: Dev test kill flag triggered");
                break;
            }
        }
    }
#endif

    {
        float mCurHp = 1.0f;
        bool mAlive = true;
        int mDeadState = 0;
        bool isMaxDead = checkMaxDead(mando, &mCurHp, &mAlive, &mDeadState);
        if (isMaxDead)
        {
            if (!gMaxWasDead)
            {
                gMaxWasDead = true;
                gMaxDeathAnimT = 0.0f;
                gMaxDownedElapsed = 0.0f;
                CancelAllMaxCombatOnDeath(mando);
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "ProjectMax: M.A.X downed/dead (hp=%.1f alive=%d state=%d)",
                                    mCurHp, mAlive ? 1 : 0, mDeadState);
            }
            gMaxDownedElapsed += dt;
            if (auto *rb = ReadObjField(mando, "MyRB"))
            {
                Vec2 curV{0.0f, 0.0f};
                if (auto *r = InvokeMethod(rb, "get_velocity", nullptr, 0))
                    curV = Il2cpp::GetUnboxedValue<Vec2>(r);
                Vec2 stopV{0.0f, curV.y};
                void *vArgs[1] = {&stopV};
                InvokeMethod(rb, "set_velocity", vArgs, 1);
            }
            if (auto *hpGo = ReadObjField(mando, "Ally_HPBar_GO"))
                SetActiveGO(hpGo, false);
            if (auto *myHpGo = ReadObjField(mando, "MyHPBar"))
                SetActiveGO(myHpGo, false);
            HideAllMandoOriginalVisuals(mando);
            TickMaxDeathPose(dt);

            Vec3 mpNow{0.0f, 0.0f, 0.0f};
            if (auto *mTrNow = GetTransform(mando))
                mpNow = GetWorldPos(mTrNow);
            if ((gMaxDownedElapsed >= 8.0f && FindEnemiesAround(mando, {mpNow.x, mpNow.y}, 6.0f).empty()) ||
                gMaxDownedElapsed >= 35.0f)
            {
                float rRatio = 0.5f;
                void *rArgs[1] = {&rRatio};
                InvokeMethod(mando, "ReviveThisUnit", rArgs, 1);
                gMaxDownedElapsed = 0.0f;
                __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                    "ProjectMax: Fallback ReviveThisUnit triggered");
            }
            return;
        }
        else if (gMaxWasDead)
        {
            gMaxWasDead = false;
            gMaxDeathAnimT = 0.0f;
            gMaxDownedElapsed = 0.0f;
            RestoreMaxRigAfterRevive(mando);
            __android_log_print(ANDROID_LOG_INFO, "NetworkManager",
                                "ProjectMax: M.A.X revived -> restored rig & HP bar");
        }
    }

    // Strip any green-HP / non-hostile target from native Unit AI before combat runs
    if (auto *curTgt = ReadObjField(mando, "Current_Target"))
    {
        if (!IsAliveEnemyUnit(curTgt, mando))
        {
            WriteObjField(mando, "Current_Target", nullptr);
            InvokeMethod(mando, "Stop_AI", nullptr, 0);
        }
    }

    // 1. Ingest kills (from MakeItDead hook + PlayerUnit.CurrentKillCount backup)
    int gained = gPendingKills.exchange(0, std::memory_order_relaxed);
    int gainedEvo = gPendingFusionEvoPts.exchange(0, std::memory_order_relaxed);
    uintptr_t puPtr = reinterpret_cast<uintptr_t>(pu);
    int curPk = 0;
    if (ReadValField<int>(pu, "CurrentKillCount", curPk))
    {
        if (puPtr == gLastKillTrackPlayer && gLastPlayerKillCount >= 0 && curPk > gLastPlayerKillCount)
        {
            int deltaPk = curPk - gLastPlayerKillCount;
            if (deltaPk > gained)
            {
                int missed = deltaPk - gained;
                gained += missed;
                gainedEvo += missed;
            }
        }
        gLastKillTrackPlayer = puPtr;
        gLastPlayerKillCount = curPk;
    }
    if (gained > 0 && gainedEvo == 0 && !gDevourActive)
        gainedEvo = gained;
    if (gained > 0 || gainedEvo > 0)
    {
        gSave.totalKills += gained;
        gSave.kill50     = std::min(gSave.kill50 + gained, kLoanKillReq);
        gSave.kill100    = std::min(gSave.kill100 + gained, kDaiKillReq);
        if (gainedEvo > 0)
        {
            int prevEvoLv = gSave.evoLevel;
            gSave.evoPoints += gainedEvo;
            while (gSave.evoPoints >= 100)
            {
                gSave.evoPoints -= 100;
                gSave.evoLevel += 1;
            }
            if ((gSave.evoLevel / 10) > (prevEvoLv / 10))
            {
                std::lock_guard<std::mutex> lk(gMutMtx);
                SyncMutationSnapshotLocked();
            }
            if (gSave.evoLevel > prevEvoLv)
                ApplyStatsAndName(mando, false);
            SpawnEvoGainPopup(mando, gainedEvo, prevEvoLv, gSave.evoLevel);
        }
        SavePersist();
    }

    // 2. Movement & 2-Direction Facing + 1:1 Ground-Locked Heavy Walk Stride
    Vec3 mpBefore = GetWorldPos(GetTransform(mando));
    int uState = 0;
    ReadValField<int>(mando, "CurrentState", uState);
    const bool extCine = gExternalMoaiCinematic.load(std::memory_order_acquire);

    if (!gCinematicActive && !extCine && gLeapPhase == kLeapNone)
        TickMaxActiveAI(mando, pu, mpBefore, dt);

    Vec3 mp = GetWorldPos(GetTransform(mando));
    float actualDx = gHasPrevUnitX ? (mp.x - gPrevUnitX) : 0.0f;
    float actualVx = gHasPrevUnitX ? (std::fabs(actualDx) / dt) : 0.0f;
    gPrevUnitX = mp.x;
    gHasPrevUnitX = true;

    if (!gCinematicActive && !extCine && gLeapPhase == kLeapNone)
        UpdateDirectionalFacingAndArms(mando, pu, actualDx, uState);

    bool chaseSprint = gBikeChase.active && !gFusionModeActive && std::fabs(gBikeChase.velX) > 0.12f;
    bool isMoving = !gCinematicActive && !extCine && gLeapPhase == kLeapNone && (chaseSprint || gAiMoving || actualVx > 0.14f);
    if (isMoving)
    {
        if (chaseSprint)
            gWalkCyclePhase += dt * (11.0f + 18.0f * gBikeChase.speedFrac);
        else if (std::fabs(actualDx) > 0.0004f)
            gWalkCyclePhase += std::min(std::fabs(actualDx) * 13.0f, dt * 10.5f);
    }
    float targetMove = isMoving ? 1.0f : 0.0f;
    if (gCinematicActive || extCine || gLeapPhase != kLeapNone)
        gSmoothedMove = 0.0f;
    else
        gSmoothedMove += (targetMove - gSmoothedMove) * std::min(1.0f, dt * 10.0f);

    // Continuously block Mando's Brute Charge/DashAttack ("huc") every frame!
    bool doingDash = false;
    if (ReadValField<bool>(mando, "DoingDashAttack", doingDash) && doingDash)
    {
        bool t1 = true, t2 = true;
        void *rArgs[2] = {&t1, &t2};
        InvokeMethod(mando, "ResetDashAttack", rArgs, 2);
    }

    // Drive V9 2-joint Hulk-crouch idle/walk animation!
    TickHulkPoseAnim(dt);

    // Animate waving tongue (gentle sway at idle, energetic whip & stretch while moving!)
    if (gRig.tongueTr && !gDevourActive && !gRoarActive)
    {
        float freq = 3.5f + 10.5f * gSmoothedMove;
        float ampDeg = 6.0f + 24.0f * gSmoothedMove;
        float rotZ = -8.0f + ampDeg * std::sin(gAnimTime * freq);
        float sx = 1.00f + 0.14f * gSmoothedMove * std::cos(gAnimTime * freq);
        SetLocalEuler(gRig.tongueTr, {0, 0, rotZ});
        SetLocalScale(gRig.tongueTr, {sx, 1.00f, 1.0f});
    }

    // Animate 4 real back tentacles swaying smoothly (stream backward horizontally during Bike-Chase hyper-sprint!)
    if (!gDevourActive && !gRoarActive && gLeapPhase == kLeapNone)
    {
        float sprintT = (gBikeChase.active && !gFusionModeActive && std::fabs(gBikeChase.velX) > 0.12f)
            ? std::clamp(0.35f + 0.65f * gBikeChase.speedFrac, 0.0f, 1.0f) : 0.0f;
        float tAmp = 5.0f + 11.0f * gSmoothedMove + 7.0f * sprintT;
        float tRate = 1.0f + 2.4f * sprintT;
        float tBackBias = 14.0f * sprintT;
        if (gRig.btTr[0]) { SetLocalEuler(gRig.btTr[0], {0, 0, -6.0f + tBackBias + tAmp * std::sin(gAnimTime * 3.8f * tRate)});          SetLocalScale(gRig.btTr[0], {1.05f, 1.05f, 1.0f}); }
        if (gRig.btTr[1]) { SetLocalEuler(gRig.btTr[1], {0, 0, +8.0f + tBackBias + tAmp * std::sin(gAnimTime * 4.2f * tRate + 1.3f)});   SetLocalScale(gRig.btTr[1], {1.08f, 1.08f, 1.0f}); }
        if (gRig.btTr[2]) { SetLocalEuler(gRig.btTr[2], {0, 0, -4.0f + tBackBias + tAmp * std::cos(gAnimTime * 4.0f * tRate + 0.7f)});   SetLocalScale(gRig.btTr[2], {1.04f, 1.04f, 1.0f}); }
        if (gRig.btTr[3]) { SetLocalEuler(gRig.btTr[3], {0, 0, +6.0f + tBackBias + tAmp * std::sin(gAnimTime * 3.6f * tRate + 2.5f)});   SetLocalScale(gRig.btTr[3], {0.98f, 0.98f, 1.0f}); }
    }

    // Tick already-active skills & VFX ALWAYS (so M.A.X tab showcase works even in Scraptown or PeaceMode!)
    TickAbyssalRoar(mando, dt);
    TickLoanDaoTram(mando, dt);
    TickClawWaveProjectiles(dt);
    TickBleedFx(dt);
    TickDaiDaoTram(mando, dt);
    TickDevour(mando, dt);
    TickSuperLeap(mando, dt);
    TickWorldFloatTexts(dt);

    // Ground crack fade VFX
    if (gCrackFadeTimer > 0.0f && gRig.groundCrackGo && IsUnityTexAlive(gRig.groundCrackGo))
    {
        gCrackFadeTimer -= dt;
        if (gRig.groundCrackRaw && IsUnityTexAlive(gRig.groundCrackRaw))
        {
            float a = std::clamp(gCrackFadeTimer / 0.6f, 0.0f, 1.0f);
            UColor c{1.0f, 1.0f, 1.0f, a};
            void *cArgs[1] = {&c};
            InvokeMethod(gRig.groundCrackRaw, "set_color", cArgs, 1);
        }
        if (gCrackFadeTimer <= 0.0f)
            SetActiveGO(gRig.groundCrackGo, false);
    }

    // 3. Respect Cinematic Showcase & PeaceMode (skip automatic offensive combat triggers!)
    if (gCinematicActive || extCine)
        return;
#if WS_HAS_SWITCH
    if (gPeaceActiveFlag != 0u)
        return;
#endif

    // 5b. Sync Permanent Every-10-Levels Mutation Buffs onto companion M.A.X unit
    {
        static uintptr_t sPromptedUnitPtr = 0;
        if (sPromptedUnitPtr != mPtr)
        {
            sPromptedUnitPtr = mPtr;
            std::lock_guard<std::mutex> lk(gMutMtx);
            SyncMutationSnapshotLocked();
        }

        if (gMutAppliedUnitPtr != mPtr)
        {
            gMutAppliedUnitPtr = mPtr;
            for (const auto &bid : gSave.mutationBuffIds)
                ApplyOneMutationBuffToUnit(mando, bid);
        }
    }

    // 4. Normal Attack: 3-phase physics-weighted greatsword cleave
    TickNormalSlashControl(mando, mp, dt, uState, true);

    // 5. Trigger Kill-Count Ultimates ONLY when an alive enemy is within combat range (never spam into empty air!)
    if (!gCinematicActive && !gDaiActive && !gLoanActive && !gDevourActive && !gRoarActive &&
        (gSave.kill100 >= kDaiKillReq || gSave.kill50 >= kLoanKillReq))
    {
        Il2CppObject *ultTarget = nullptr;
        float bestUltDist = 6.5f;
        Vec3 ultTargetPos{0.0f, 0.0f, 0.0f};
        for (auto *e : gCachedNearbyEnemies)
        {
            if (!e || !IsUnityTexAlive(e) || !IsAliveEnemyUnit(e, mando)) continue;
            auto *etr = GetTransform(e);
            if (!etr) continue;
            Vec3 ep = GetWorldPos(etr);
            float d = std::hypot(ep.x - mp.x, ep.y - mp.y);
            if (d < bestUltDist)
            {
                bestUltDist = d;
                ultTarget = e;
                ultTargetPos = ep;
            }
        }
        if (ultTarget)
        {
            bool faceR = (ultTargetPos.x >= mp.x);
            SetUnitFacingDirect(mando, faceR);
            ApplyArmSideForFacing(faceR);
            if (gSave.kill100 >= kDaiKillReq)
            {
                gSave.kill100 = 0;
                SavePersist();
                gDaiActive = true;
                gDaiTimer = 0.0f;
                gDaiImpacted = false;
                TriggerPlayerResonance();
            }
            else if (gSave.kill50 >= kLoanKillReq)
            {
                gSave.kill50 = 0;
                SavePersist();
                gLoanActive = true;
                gLoanTimer = 0.0f;
                gLoanSlashIdx = 0;
                TriggerPlayerResonance();
            }
        }
    }

    // 6. Auto-trigger passive Devour in combat (<20% HP enemy)
    TryStartDevour(mando);
}

} // namespace ProjectMax
