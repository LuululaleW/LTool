// Android-LibTool-New/app/src/main/jni/CueMenuMain.cpp
// C++17 / Standalone non-root libCueMenu.so / Cards, The Universe and Everything (com.avid.cue v2.11.52) ARM64
// Zero LibTool AI UI/code — pure ImGui + Dobby Opponent Hand & Face-Down Card Spy Menu

#include "Dobby/include/dobby.h"
#include "Il2cpp/Il2cpp.h"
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

#include <algorithm>
#include <android/log.h>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <functional>
#include <jni.h>
#include <limits>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <random>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef CUE_DEV_BOT
#define CUE_DEV_BOT 0
#endif

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject *(*il2cpp_gchandle_get_target)(Il2CppGCHandle);

JavaVM *g_vm = nullptr;

namespace
{
std::atomic<JavaVM *> gStartupVM{nullptr};
std::atomic<bool> gIl2cppReady{false};
std::atomic<bool> gIl2cppRetryPending{false};
std::string gPrivateDir;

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
        pkg = "com.avid.cue";
    gPrivateDir = "/data/user/0/" + pkg + "/files/cue_mod_menu";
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
// Thread-Safe UnityMain Queue
// ============================================================
std::mutex gMainQueueMtx;
std::deque<std::function<void()>> gMainQueue;

void PostToMain(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lock(gMainQueueMtx);
    if (gMainQueue.size() < 2048)
        gMainQueue.push_back(std::move(fn));
}

// ============================================================
// Persistent Config
// ============================================================
struct MenuConfig
{
    std::atomic<bool> flipOpponentCards{true};
    bool showMiniHud = false;
    bool showAbilityText = true;
    int langIdx = 2;          // 0=English, 1=Japanese, 2=Vietnamese (default)
    int fontScaleIdx = 1;     // 0.50, 0.75, 1.00, 1.25, 1.50
    int themeIdx = 0;         // 0=Navy Blue, 1=Apple Dark, 2=Amethyst Purple
    float toggleScale = 1.0f; // 0.50 .. 2.00
    float hudAlpha = 0.80f;   // 0.35 .. 0.95
    bool showToggle = true;
    bool transparentToggle = false;
    bool menuVisible = false;
#if CUE_DEV_BOT
    std::atomic<bool> useTopRankerBot{true};
    std::atomic<bool> botAutoReplyChat{true};
#endif
    std::atomic<bool> unlockXpTree{true};
    std::atomic<bool> ownAllCards{CUE_DEV_BOT ? true : false};
    std::atomic<bool> enableSmartBias{true};
    std::atomic<bool> enableDrawOrder{true};
    std::atomic<bool> enableStartingHand{true};
    std::atomic<bool> skipXpLevelCards{false};
    std::atomic<bool> enableCustomMmElo{false};
    std::atomic<int32_t> customMmElo{500};
    std::atomic<bool> enableNoBotMatch{true};
    std::atomic<bool> enableNoHumanMatch{false};
    std::atomic<bool> enableAutoWinBot{false};
    std::atomic<int32_t> buffChannel{0}; // 0=Leagues, 2=Events
    std::atomic<bool> unlockAdventures{true};
    std::atomic<bool> freezeBotTurnTimer{true};
};
MenuConfig gCfg;

std::mutex gDevClickMtx;
std::string gCustomNickname;
std::string gRealAccountNickname;
char gCustomNameInputBuf[48]{};
std::atomic<bool> gApplyingCustomNickname{false};
std::atomic<bool> gNeedInitialDevApply{true};
struct SavedCustProfile
{
    bool valid = false;
    int32_t level = 1;
    int64_t xp = 0;
    int64_t xpThreshold = 0;
    int64_t xpp = 0;
    std::string rank;
};
SavedCustProfile gRealCustProfile;
std::string gMaxXpRankTitle;
int32_t gMaxXpLevel = 0;

// ============================================================
// Host Activity JNI Bridge (Backup & Top-Ranker Fetcher)
// ============================================================
constexpr const char *kHostActivityCls = "com/singular/unitybridge/SingularUnityActivity";

JNIEnv *AcquireEnv(bool &attachedOut)
{
    attachedOut = false;
    if (!g_vm)
        return nullptr;
    JNIEnv *env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) == JNI_EDETACHED)
    {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
            return nullptr;
        attachedOut = true;
    }
    return env;
}

void ReleaseEnv(bool attached)
{
    if (attached && g_vm)
        g_vm->DetachCurrentThread();
}

void CallHostVoidStatic(const char *methodName)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()V"))
            env->CallStaticVoidMethod(cls, mid);
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}

std::string CallHostStringStatic(const char *methodName)
{
    std::string out;
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return out;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()Ljava/lang/String;"))
        {
            if (jstring js = static_cast<jstring>(env->CallStaticObjectMethod(cls, mid)))
            {
                if (const char *utf = env->GetStringUTFChars(js, nullptr))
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

int CallHostIntStatic(const char *methodName)
{
    int out = 0;
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return out;
    if (jclass cls = env->FindClass(kHostActivityCls))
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

void CallHostVoidStaticStr1(const char *methodName, const std::string &a)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "(Ljava/lang/String;)V"))
        {
            jstring ja = env->NewStringUTF(a.c_str());
            env->CallStaticVoidMethod(cls, mid, ja);
            if (ja)
                env->DeleteLocalRef(ja);
        }
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}

void CallHostVoidStaticStrInt(const char *methodName, const std::string &a, int b)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "(Ljava/lang/String;I)V"))
        {
            jstring ja = env->NewStringUTF(a.c_str());
            env->CallStaticVoidMethod(cls, mid, ja, static_cast<jint>(b));
            if (ja)
                env->DeleteLocalRef(ja);
        }
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}

void CallHostVoidStaticInt(const char *methodName, int a)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "(I)V"))
            env->CallStaticVoidMethod(cls, mid, static_cast<jint>(a));
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}

#if CUE_DEV_BOT
void CallHostVoidStaticStr2(const char *methodName, const std::string &a, const std::string &b)
{
    bool attached = false;
    JNIEnv *env = AcquireEnv(attached);
    if (!env)
        return;
    if (jclass cls = env->FindClass(kHostActivityCls))
    {
        if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "(Ljava/lang/String;Ljava/lang/String;)V"))
        {
            jstring ja = env->NewStringUTF(a.c_str());
            jstring jb = env->NewStringUTF(b.c_str());
            env->CallStaticVoidMethod(cls, mid, ja, jb);
            if (ja)
                env->DeleteLocalRef(ja);
            if (jb)
                env->DeleteLocalRef(jb);
        }
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    ReleaseEnv(attached);
}
#endif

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
    return ResolvePrivateDir() + "/config.json";
}

void SaveConfig()
{
    try
    {
        nlohmann::json j;
        j["flipOpponentCards"] = gCfg.flipOpponentCards.load();
        j["showMiniHud"] = gCfg.showMiniHud;
        j["showAbilityText"] = gCfg.showAbilityText;
        j["langIdx"] = gCfg.langIdx;
        j["fontScaleIdx"] = gCfg.fontScaleIdx;
        j["themeIdx"] = gCfg.themeIdx;
        j["toggleScale"] = gCfg.toggleScale;
        j["hudAlpha"] = gCfg.hudAlpha;
        j["showToggle"] = gCfg.showToggle;
        j["transparentToggle"] = gCfg.transparentToggle;
#if CUE_DEV_BOT
        j["useTopRankerBot"] = gCfg.useTopRankerBot.load();
        j["botAutoReplyChat"] = gCfg.botAutoReplyChat.load();
#endif
        j["unlockXpTree"] = gCfg.unlockXpTree.load();
        j["ownAllCards"] = gCfg.ownAllCards.load();
        j["enableSmartBias"] = gCfg.enableSmartBias.load();
        j["enableDrawOrder"] = gCfg.enableDrawOrder.load();
        j["enableStartingHand"] = gCfg.enableStartingHand.load();
        j["skipXpLevelCards"] = gCfg.skipXpLevelCards.load();
        j["enableCustomMmElo"] = gCfg.enableCustomMmElo.load();
        j["customMmElo"] = gCfg.customMmElo.load();
        j["enableNoBotMatch"] = gCfg.enableNoBotMatch.load();
        j["enableNoHumanMatch"] = gCfg.enableNoHumanMatch.load();
        j["enableAutoWinBot"] = gCfg.enableAutoWinBot.load();
        j["buffChannel"] = gCfg.buffChannel.load();
        j["unlockAdventures"] = gCfg.unlockAdventures.load();
        j["freezeBotTurnTimer"] = gCfg.freezeBotTurnTimer.load();
        {
            extern std::unordered_map<std::string, std::vector<std::string>> GetStartingHandMapCopy();
            j["startingHandByDeck"] = GetStartingHandMapCopy();
        }
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            j["customNickname"] = gCustomNickname;
        }
        std::ofstream out(ConfigPath(), std::ios::trunc);
        if (out)
        {
            out << j.dump(2);
            out.flush();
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
        std::ifstream in(ConfigPath());
        if (!in)
            return;
        nlohmann::json j;
        in >> j;
        gCfg.flipOpponentCards = j.value("flipOpponentCards", true);
        gCfg.showMiniHud = j.value("showMiniHud", false);
        gCfg.showAbilityText = j.value("showAbilityText", true);
        gCfg.langIdx = std::clamp(j.value("langIdx", 2), 0, 2);
        gCfg.fontScaleIdx = std::clamp(j.value("fontScaleIdx", 1), 0, 4);
        gCfg.themeIdx = std::clamp(j.value("themeIdx", 0), 0, 2);
        gCfg.toggleScale = std::clamp(j.value("toggleScale", 1.0f), 0.50f, 2.00f);
        gCfg.hudAlpha = std::clamp(j.value("hudAlpha", 0.80f), 0.35f, 0.95f);
        gCfg.showToggle = j.value("showToggle", true);
        gCfg.transparentToggle = j.value("transparentToggle", false);
#if CUE_DEV_BOT
        gCfg.useTopRankerBot = j.value("useTopRankerBot", true);
        gCfg.botAutoReplyChat = j.value("botAutoReplyChat", true);
#endif
        gCfg.unlockXpTree = j.value("unlockXpTree", true);
        gCfg.ownAllCards = j.value("ownAllCards", static_cast<bool>(CUE_DEV_BOT));
        gCfg.enableSmartBias = j.value("enableSmartBias", true);
        gCfg.enableDrawOrder = j.value("enableDrawOrder", true);
        gCfg.enableStartingHand = j.value("enableStartingHand", true);
        gCfg.skipXpLevelCards = j.value("skipXpLevelCards", false);
        gCfg.enableCustomMmElo = j.value("enableCustomMmElo", false);
        gCfg.customMmElo = std::clamp(j.value("customMmElo", 500), 0, 3000);
        gCfg.enableNoBotMatch = j.value("enableNoBotMatch", true);
        {
            int32_t ch = j.value("buffChannel", 0);
            gCfg.buffChannel = (ch == 2) ? 2 : 0;
        }
        gCfg.unlockAdventures = j.value("unlockAdventures", true);
        gCfg.freezeBotTurnTimer = j.value("freezeBotTurnTimer", true);
        gCfg.enableNoHumanMatch = j.value("enableNoHumanMatch", false);
        gCfg.enableAutoWinBot = j.value("enableAutoWinBot", false);
        if (gCfg.enableNoHumanMatch.load())
            gCfg.enableNoBotMatch.store(false);
        if (j.contains("startingHandByDeck") && j["startingHandByDeck"].is_object())
        {
            std::unordered_map<std::string, std::vector<std::string>> shMap;
            for (auto it = j["startingHandByDeck"].begin(); it != j["startingHandByDeck"].end(); ++it)
            {
                if (!it.value().is_array())
                    continue;
                std::vector<std::string> codes;
                for (const auto &el : it.value())
                {
                    if (el.is_string() && codes.size() < 18)
                    {
                        std::string s = el.get<std::string>();
                        if (std::find(codes.begin(), codes.end(), s) == codes.end())
                            codes.push_back(std::move(s));
                    }
                }
                if (!codes.empty())
                    shMap[it.key()] = std::move(codes);
            }
            extern void SetStartingHandMap(std::unordered_map<std::string, std::vector<std::string>> m);
            SetStartingHandMap(std::move(shMap));
        }
        {
            std::string savedName = j.value("customNickname", std::string{});
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gCustomNickname = savedName;
            std::snprintf(gCustomNameInputBuf, sizeof(gCustomNameInputBuf), "%s", gCustomNickname.c_str());
        }
    }
    catch (...)
    {
    }
}

// ============================================================
// Localization Table (0=EN, 1=JA, 2=VI)
// Notice: JA strings use ONLY Kana/Punct + Kanji already in JapaneseSubsetFont.h
// ============================================================
struct LangPack
{
    const char *toggleOpen;
    const char *toggleHide;
    const char *tabSpy;
    const char *tabMatch;
    const char *tabDraw;
    const char *tabClick;
    const char *tabBackup;
    const char *tabSetting;
    const char *swFlipLbl;
    const char *swFlipDesc;
    const char *swHudLbl;
    const char *swHudDesc;
    const char *swAbilLbl;
    const char *swAbilDesc;
    const char *swBiasLbl;
    const char *swBiasDesc;
    const char *matchHdr;
    const char *matchModeBotOnly;
    const char *matchModePvpOnly;
    const char *matchModeDefault;
    const char *swNoHumanLbl;
    const char *swNoHumanDesc;
    const char *swNoBotLbl;
    const char *swNoBotDesc;
    const char *swAutoWinBotLbl;
    const char *swAutoWinBotDesc;
    const char *swCustomEloLbl;
    const char *swCustomEloDesc;
    const char *eloTargetLbl;
    const char *eloHint;
#if CUE_DEV_BOT
    const char *swTopBotLbl;
    const char *swTopBotDesc;
    const char *topBotSyncBtn;
    const char *swBotChatLbl;
    const char *swBotChatDesc;
#endif
    const char *drawShEnableLbl;
    const char *drawClearLbl;
    const char *drawAutoFillLbl;
    const char *drawShCountFmt;
    const char *drawShHint;
    const char *drawNotLoaded;
    const char *drawShOpenTag;
    const char *drawShFollowTag;
    const char *drawDoEnableLbl;
    const char *drawDoQueueFmt;
    const char *drawDoHint;
    const char *drawPopupTitle;
    const char *clickNameHdr;
    const char *clickNameHint;
    const char *clickApplyNameBtn;
    const char *clickRandomNameBtn;
    const char *clickResetNameBtn;
    const char *clickNameDesc;
    const char *clickXpHdr;
    const char *swUnlockXpLbl;
    const char *swUnlockXpDesc;
    const char *clickOpenXpBtn;
    const char *skipXpLbl;
    const char *clickClaimAllXpBtn;
    const char *clickStopClaimXpBtn;
    const char *clickOpenAllPacksBtn;
    const char *clickStopOpenPacksBtn;
    const char *clickUnprotAllBtn;
    const char *clickStopUnprotBtn;
    const char *clickClaimAllRefBtn;
    const char *clickStopClaimRefBtn;
    const char *swOwnAllCardsLbl;
    const char *swOwnAllCardsDesc;
    const char *btnLeagueBuffLbl;
    const char *btnLeagueBuffDesc;
    const char *bkDeckHdr;
    const char *bkDeckExportBtn;
    const char *bkDeckExportDesc;
    const char *bkDeckImportBtn;
    const char *bkDeckImportDesc;
    const char *bkAppHdr;
    const char *bkBackupBtn;
    const char *bkBackupDesc;
    const char *bkRestoreBtn;
    const char *bkRestoreDesc;
    const char *bkRestartBtn;
    const char *bkRestartDesc;
    const char *bkNote;
    const char *bkBusy;
    const char *notInMatch;
    const char *roundTurnFmt;
    const char *phasePlanning;
    const char *phaseResolving;
    const char *oppEnergyLbl;
    const char *oppScoreLbl;
    const char *secPlayHdr;
    const char *secHandHdr;
    const char *secDeckHdr;
    const char *slotLeft;
    const char *slotMid;
    const char *slotRight;
    const char *slotUnk;
    const char *tagFaceDown;
    const char *tagRevealed;
    const char *tagLocked;
    const char *tagBurning;
    const char *emptyList;
    const char *hudTitle;
    const char *hudPlaySum;
    const char *setLangLbl;
    const char *setFontLbl;
    const char *setThemeLbl;
    const char *setToggleSizeLbl;
    const char *setHudAlphaLbl;
    const char *setShowToggleLbl;
    const char *setTransToggleLbl;
    const char *setCreditTitle;
    const char *fontScales[5];
    const char *closeBtn;
};

constexpr std::array<LangPack, 3> kLangPacks = {{
    // 0: English
    {
        "Menu: Open",
        "Menu: Hide",
        "Spy Cards",
        "Match",
        "Draw Order",
        "Click",
        "Backup",
        "Settings",
        "Flip Opponent Cards Face-Up on Board",
        "Automatically flips every card in the opponent's hand and face-down board slots face-up directly on the table with live Energy/Power updates. Turn OFF to flip them back down.",
        "Show Floating Mini-HUD",
        "Displays a compact draggable HUD window during matches showing the opponent's face-down play slots, total face-down power, and cards in hand even while this menu is closed.",
        "Show Card Ability Text",
        "Shows cleaned ability titles and effect descriptions under each opponent card inside the Spy Cards tab.",
        "Smart Bias (Auto-Buff My Play / Debuff Top Opp)",
        "Automatically biases random/either-player targets:\n- Buffs (+Power / -Energy / Shields) -> prioritize cards currently in play on YOUR side.\n- Debuffs (-Power / +Energy / Lock / Burn / Drain) -> target the HIGHEST-power card currently in play on OPPONENT's side.",
        "Matchmaking Filter & Beginner Pool",
        "Active Mode: Bot-Only (Humans Blocked)",
        "Active Mode: PvP-Only (Bots Blocked)",
        "Active Mode: Default (PvP + Bots)",
        "Block Humans (Bot-Only Matchmaking)",
        "Skips Photon room search/creation in League, Casual & Event queues and immediately matches a server-backed Bot with full rewards (Friend Battles stay unchanged). Mutually exclusive with Block Bots.",
        "Block Bots (PvP-Only Matchmaking)",
        "Cancels empty room closure and LoadBot fallback so queues keep searching until a real human player joins.",
        "Auto-Win When Facing Bot",
        "Automatically wins bot matches ~2.2s after entering battle (strictly disabled in PvP matches against humans).",
        "Enable Custom Matchmaking ELO (Beginner Pool)",
        "Temporarily overrides matchmaking ELO and bypasses Level & DeckStrength gates so your queues match inside Beginner / lower pools.",
        "Target ELO",
        "(Also bypasses Level & DeckStrength gate for Beginner Pool)",
#if CUE_DEV_BOT
        "Bots Use Live Top-Ranker Decks",
        "Replaces casual/practice bot decks with real 18-card decks fetched randomly from the Top 50 League rankers (clean player names, lastPlayedDeck).",
        "Sync",
        "Bot Replies to In-Match Messages",
        "Simulates opponent quick-chat in bot matches: whenever you send an in-match message or emote, the bot replies back with a matching CUE speech bubble after 1.3-2.5s.",
#endif
        "Enable Match Draw Priority (18 Cards)",
        "Clear Order",
        "Auto-Fill 18",
        "Ordered: %zu / 18 | Deck: %s",
        "Top 5 (#1..#5) enter your Turn 1 opening hand; #6..#18 are drawn sequentially on following turns.",
        "Active deck not loaded yet. Open DECKS or wait for lobby sync.",
        "OPENING",
        "FOLLOW",
        "Enable Next-Turn Draw Order",
        "Queued: %zu card(s)",
        "Tap cards in your deck to queue #1, #2, #3... to be drawn first on the next turn.",
        "Next-Turn Draw Order",
        "Custom / Random Name",
        "Enter custom name...",
        "Apply Name",
        "Random Name",
        "Reset",
        "Instantly overrides your in-game player name (Profile, top bar, VS & matches) with any custom text or a generated random name. Persisted in config.",
        "XP Tree Progression",
        "Unlock Full XP Tree (Max Rank)",
        "Unlocks all XP levels up to the final rank (Olympus Mons), lighting up every node, shield and progress path in the XP Tree, top bar, and Profile.",
        "Open XP Tree",
        "Skip XP Milestones with Level-Up Cards (18)",
        "Claim All XP Rewards",
        "Stop Claiming XP",
        "Open All Unopened Packs",
        "Stop Opening Packs",
        "Unlock All Protected Cards",
        "Stop Unlocking Cards",
        "Claim All Referral Rewards",
        "Stop Claiming Referral",
        "Own All Cards (7019 Cards)",
        "Toggles ownership/unlock status of all 7,019 cards, collection badges, filters, and deck ownership checks in real time. Turn OFF to restore your real collection immediately.",
        "Buff League Points (+1 Win)",
        "Sends native BattleBot -> BattleStart -> BattleEnd(Win) requests for a League match against a bot with zero animations or scene loading.",
        "Cross-Account Deck Backup (.json)",
        "Backup All Decks (.json)",
        "Exports all decks on the currently logged-in account (deck names, 18 cards, sleeves, card backs) to Download/CUE Backup/CUE_Decks_YYYYMMDD_HHMMSS.json so you can import them onto any other account.",
        "Import & Overwrite Decks (Pick .json)",
        "Opens Android's file picker to select a CUE_Decks_*.json file and automatically overwrites all decks on the currently logged-in account (works across different accounts).",
        "Full App Save Backup (.zip)",
        "Backup Data (.zip)",
        "Exports the game's internal & external save data (Account prefs, databases, files) to Download/CUE Backup/CUE_Backup_YYYYMMDD_HHMMSS.zip without root access.",
        "Restore Data (Pick .zip)",
        "Opens the Android file picker so you can select a previously exported CUE_Backup_*.zip file and restore it into the app data directory without root.",
        "Restart Game",
        "Restarts CUE cleanly with CLEAR_TASK + killProcess so Unity reloads directly from the restored files instead of overwriting them on exit.",
        "Archives are saved in Download/CUE Backup/. After restoring a .zip, tap Restart Game immediately before touching anything else.",
        "Working...",
        "Not currently in a match. Start a League, Casual or Practice battle to inspect the opponent's hand and face-down cards.",
        "Round %d  |  Turn %d",
        "Planning (Cards Face-Down)",
        "Resolving Turn",
        "Opp Energy",
        "Turn / Round",
        "PLAYED / FACE-DOWN ON BOARD",
        "OPPONENT HAND",
        "REMAINING IN DECK",
        "LEFT",
        "MID",
        "RIGHT",
        "SLOT",
        "FACE-DOWN",
        "OPEN",
        "LOCK",
        "BURN",
        "(none)",
        "Opponent Cards",
        "Face-down power",
        "Language",
        "Font Size",
        "Theme",
        "Toggle Pill Size",
        "Floating HUD Opacity",
        "Show Top-Center Toggle",
        "Transparent Toggle Pill",
        "Credits",
        {"Smaller (0.5x)", "Small (0.75x)", "Default (1.0x)", "Large (1.25x)", "Larger (1.5x)"},
        "Close",
    },
    // 1: Japanese (strictly subset-safe Kanji + Kana from JapaneseSubsetFont.h)
    {
        "メニュー: 表示",
        "メニュー: 非表示",
        "戦闘情報",
        "マッチ",
        "ドロー",
        "クリック",
        "データ保存",
        "設定",
        "敵のカード自動表表示",
        "戦闘中、敵のてもちとふせカードを自動で表表示にします。OFFにすると非表示にもどります。",
        "ミニ情報ウィンドウ表示",
        "メニューを閉じたままでも、画面上に敵のふせカード・能力・パワー値をコンパクトに表示します。",
        "カード能力テキスト表示",
        "それぞれのカードの下にアビリティ情報テキストを表示します。",
        "スマートターゲット (自動選択)",
        "バフは自分の場のカード、デバフやロックは敵の場の最大パワー値カードを自動で選択します。",
        "マッチ・ELO設定",
        "モード: ボットのみ (PvP無効)",
        "モード: PvPのみ (ボット無効)",
        "モード: 標準 (PvP + ボット)",
        "ボットのみ (PvP無効)",
        "リーグやイベントでPvP検索をスキップし、即座にボット戦闘に入ります (フレンド戦闘はそのまま)。",
        "ボット無効 (PvPのみ)",
        "ボット戦闘を無効にし、プレイヤーと一致するまでPvP検索をくりかえします。",
        "ボット戦闘で即座クリア",
        "ボットとの戦闘に入ると2びょう後に自動でクリアします (PvPでは発動しません)。",
        "カスタムELO設定 (ビギナープール)",
        "ELO値・レベル・デッキ上限を切替て、設定ELOのルームと一致しやすくします。",
        "設定ELO値",
        "(レベル・デッキ上限も自動で解放します)",
#if CUE_DEV_BOT
        "敵にトップランカーデッキ適用",
        "オフライン・ボット戦闘では最新ランキングじょうい50名のじっさいの18枚デッキをランダム適用します。",
        "再取得",
        "ボット自動メッセージへんしん",
        "戦闘中、メッセージを使うとボットが自動でへんしんします。",
#endif
        "マッチドローせんたく ON (18枚)",
        "クリア",
        "自動18枚",
        "設定: %zu / 18 枚 | デッキ: %s",
        "じょうい5枚(#1..#5)はさいしょに入り、#6..#18はつぎのターンからじゅんばんにドローされます。",
        "デッキがまだありません。DECKSをひらくかロビーでまってください。",
        "OPEN",
        "NEXT",
        "つぎのターンのドローセットON",
        "セット: %zu 枚",
        "デッキのカードを押下して #1, #2, #3... に追加します。",
        "ドローセット",
        "名前を切替 (ランダム / 任意)",
        "任意の名前を入力...",
        "名前を適用",
        "ランダム名",
        "もどす",
        "プレイヤー名を任意またはランダム名にすぐ切替できます。セーブにも自動保存されます。",
        "XPツリー解放",
        "全XPツリー解放 (極大ランク)",
        "全XPレベルと最上ランクのツリーをすべて解放します。設定は自動保存されます。",
        "XPツリーをひらく",
        "レベルアップXPをスキップ (18)",
        "全XP Reward Claim",
        "Claim をもどす",
        "全Unopened Pack Claim",
        "Pack Claim をもどす",
        "全Protected Card 解放",
        "Protected 解放をもどす",
        "全Referral Reward Claim",
        "Referral Claim をもどす",
        "全カード解放",
        "全カード解放を切替できます。OFFにするともどります。",
        "リーグポイント加算 (+1勝)",
        "アニメーションや画面遷移なしでボットとのリーグ戦(開始→勝利)リクエストを直接送信し、リーグポイントを高速加算します。",
        "デッキ保存・復元 (.json)",
        "全デッキ保存 (.json)",
        "じぶんのアカウントの全デッキ(名前・18枚・スリーブ)を Download/CUE Backup/ に .json で保存します。他アカウントでもそのまま読込できます。",
        "デッキ読込・うわがき (.json選択)",
        "CUE_Decks_*.json を選択して、いまログイン中のアカウントの全デッキを自動でうわがき・復元します。他アカウントのファイルでもそのまま使えます。",
        "セーブデータ保存 (.zip)",
        "データ保存 (.zip)",
        "ルートなしのままセーブデータ (internal/external) を Download/CUE Backup/ に .zip 保存します。",
        "データ復元 (.zip選択)",
        "ファイル選択から CUE_Backup_*.zip を選び、セーブデータを復元します。",
        "ゲーム再起動",
        "復元後、Unity がもとのデータへもどす前にゲームを再起動して最新セーブを適用します。",
        "保存ばしょ: Download/CUE Backup/。復元後はすぐ「ゲーム再起動」を押してください。",
        "実行中...",
        "まだ戦闘中ではありません。マッチに入ると敵のカード情報を表示できます。",
        "ラウンド %d  |  ターン %d",
        "せんたく中 (ふせ)",
        "バトルちゅう",
        "敵エネ",
        "ターン / ラウンド",
        "場のカード (ふせも表示)",
        "敵のてもちカード",
        "デッキのこりのカード",
        "ひだり",
        "ちゅうおう",
        "みぎ",
        "場",
        "ふせ",
        "表",
        "ロック",
        "バーン",
        "(なし)",
        "敵カード情報",
        "総パワー値",
        "言語",
        "文字サイズ",
        "テーマ",
        "トグルボタンサイズ",
        "ミニ情報とうめい度",
        "上部中央ボタン表示",
        "透明トグルボタン",
        "クレジット",
        {"極小 (0.5x)", "小 (0.75x)", "標準 (1.0x)", "大 (1.25x)", "最大 (1.5x)"},
        "閉じる",
    },
    // 2: Vietnamese (default)
    {
        "Menu: Mở",
        "Menu: Ẩn",
        "Soi Bài",
        "Ghép Trận",
        "Rút Bài",
        "Click",
        "Sao Lưu",
        "Cài Đặt",
        "Lật ngửa bài đối thủ trên bàn",
        "Tự động lật ngửa toàn bộ bài trên tay đối thủ và các lá đang úp trên 3 ô đánh ngay trên bàn đấu, kèm cập nhật Năng Lượng / Lực thực tế. Tắt đi để úp lại như cũ.",
        "Hiện HUD soi bài nổi",
        "Hiển thị một khung nổi nhỏ gọn (kéo di chuyển được) khi vào trận để nhìn nhanh 3 ô đang úp, tổng lực đang úp và bài trên tay đối thủ ngay cả khi đóng menu chính.",
        "Hiện mô tả kỹ năng (Ability)",
        "Hiển thị tên kỹ năng và nội dung hiệu ứng bên dưới từng lá bài trong tab Soi Bài.",
        "Thiên Vị (Tự Buff sân mình / Trừ lực lớn nhất)",
        "Tự động ưu tiên mục tiêu cho kỹ năng chọn ngẫu nhiên:\n- Kỹ năng Buff (+Lực / -Năng lượng / Khiên) -> ưu tiên lá đang đánh bên sân mình.\n- Kỹ năng Trừ lực / Đốt / Khóa / Hút -> nhắm lá nhiều lực nhất đang đánh bên đối thủ.",
        "Lọc Ghép Trận & Beginner Pool",
        "Chế độ: Chặn người (Chỉ gặp Bot)",
        "Chế độ: Chặn bot (Chỉ gặp người thật)",
        "Chế độ: Mặc định (Người + Bot)",
        "Chặn người (Chỉ gặp Bot)",
        "Bỏ qua bước tìm/tạo phòng Photon trong League, Casual, Event để ghép thẳng vào trận gặp Bot từ server (vẫn nhận thưởng bình thường; Đấu Bạn không bị ảnh hưởng). Không bật cùng Chặn bot.",
        "Chặn bot (Chỉ gặp người thật)",
        "Hủy đóng phòng và chặn gọi Bot dự phòng để giữ tìm phòng cho tới khi gặp người chơi thật.",
        "Tự động thắng khi gặp Bot",
        "Tự động xử thắng sau ~2.2 giây khi trận là đấu với Bot (tuyệt đối không chạy khi gặp người thật PvP).",
        "Bật ELO tùy chỉnh (Beginner Pool)",
        "Ghi đè tạm thời mức ELO khi ghép trận và mở cổng Level / Sức mạnh Deck để tìm trận trong nhóm Beginner.",
        "Mức ELO ghép trận",
        "(Nới luôn giới hạn Level & DeckStrength để vào Beginner)",
#if CUE_DEV_BOT
        "Bot dùng deck Top Ranker thực",
        "Tự động lấy ngẫu nhiên bộ 18 lá bài (lastPlayedDeck) trong Top 50 BXH League hiện tại thay cho deck bot mặc định (hiển thị đúng tên người chơi).",
        "Tải lại",
        "Bot nhắn tin đáp lại trong trận",
        "Giả lập đối thủ nhắn tin trong trận đấu với bot: khi bạn gửi tin nhắn hoặc biểu cảm trong trận, bot sẽ tự động đáp lại phù hợp sau 1.3-2.5 giây.",
#endif
        "Bật Thứ Tự Ưu Tiên Vào Trận (18 Lá)",
        "Xóa Thứ Tự",
        "Xếp Nhanh 18 Lá",
        "Đã xếp: %zu / 18 lá | Deck: %s",
        "5 lá đầu (#1..#5) luôn vào tay ở lượt đầu; các lá #6..#18 sẽ được rút dần đúng thứ tự ở các lượt sau.",
        "Chưa đọc được deck hiện tại. Hãy vào mục DECKS hoặc chờ tải xong sảnh chính.",
        "TAY ĐẦU",
        "LƯỢT SAU",
        "Bật Chọn Thứ Tự Rút Bài (Lượt Tiếp Theo)",
        "Ưu tiên: %zu lá",
        "Chạm vào lá trong bộ bài để thêm vào hàng chờ #1, #2, #3... sẽ được rút lên tay trước ở lượt sau.",
        "Chọn Thứ Tự Rút Bài",
        "Đổi Tên Tùy Chỉnh / Random",
        "Nhập tên tùy chỉnh...",
        "Đổi Tên",
        "Random Tên",
        "Tên Gốc",
        "Đổi ngay tên hiển thị của bạn (Thanh trên, Profile, màn hình VS và trong trận) theo tên tự nhập hoặc ngẫu nhiên. Tự động lưu lại khi mở lại game.",
        "Cây Kinh Nghiệm (XP Tree)",
        "Mở khóa toàn bộ Cây Kinh Nghiệm (Max Rank)",
        "Mở khóa toàn bộ các mốc cấp độ trên Cây Kinh Nghiệm đến hạng cao nhất (Olympus Mons), làm sáng toàn bộ nút, khiên rank và thanh XP.",
        "Mở Cây Kinh Nghiệm",
        "Bỏ qua mốc XP có thẻ Level-Up (18 mốc)",
        "Nhận Toàn Bộ Thưởng XP",
        "Dừng Nhận XP",
        "Mở Toàn Bộ Pack Chưa Mở",
        "Dừng Mở Pack",
        "Mở Khóa Toàn Bộ Thẻ Protected",
        "Dừng Mở Khóa Thẻ",
        "Nhận Toàn Bộ Thưởng Referral",
        "Dừng Nhận Referral",
        "Sở Hữu Tất Cả Lá Bài (7019 lá)",
        "Bật/tắt trạng thái sở hữu toàn bộ 7,019 lá bài, số lượng thẻ, bộ lọc Owned/Unowned và kiểm tra sở hữu bộ bài theo thời gian thực. Tắt đi để về lại kho bài thật ngay.",
        "Buff Điểm League (+1 Trận Thắng)",
        "Gửi trực tiếp chuỗi request tạo trận League với Bot và thắng ngay lập tức, không cần load hoạt ảnh hay chuyển cảnh gây lag máy.",
        "Sao lưu & Ghi đè Bộ Bài (.json)",
        "Sao lưu Bộ Bài (.json)",
        "Xuất toàn bộ bộ bài của tài khoản đang đăng nhập (tên deck, đủ 18 lá, sleeve, mặt sau) ra Download/CUE Backup/CUE_Decks_*.json để chuyển sang tài khoản khác dễ dàng.",
        "Nhập & Ghi đè Bộ Bài (Chọn .json)",
        "Chọn file CUE_Decks_*.json đã lưu để tự động xóa & ghi đè thiết lập lại toàn bộ bộ bài vào tài khoản hiện tại (dùng được cho tài khoản mới hoàn toàn!).",
        "Sao lưu Dữ liệu Game (.zip)",
        "Sao lưu dữ liệu (.zip)",
        "Xuất toàn bộ dữ liệu tài khoản & save (shared_prefs, databases, files) ra thư mục Download/CUE Backup/ thành file .zip mà không cần quyền Root.",
        "Khôi phục dữ liệu (Chọn .zip)",
        "Mở trình chọn file Android để chọn một file CUE_Backup_*.zip đã lưu trước đó và ghi đè khôi phục lại dữ liệu game không cần Root.",
        "Khởi động lại game",
        "Khởi động lại game ngay lập tức để Unity nạp dữ liệu mới vừa khôi phục thay vì ghi đè dữ liệu cũ trong RAM khi thoát.",
        "File sao lưu được lưu tại Download/CUE Backup/. Sau khi khôi phục xong hãy bấm Khởi động lại game ngay.",
        "Đang xử lý...",
        "Chưa vào trận đấu. Hãy bấm PLAY hoặc PRACTICE - vào trận hệ thống sẽ tự soi toàn bộ bài trên tay và bài đang úp của đối thủ.",
        "Vòng %d  |  Lượt %d",
        "Đang chọn bài (Chờ đánh)",
        "Đang lật & tính điểm",
        "Năng lượng đối thủ",
        "Điểm Lượt / Vòng",
        "BÀI ĐỐI THỦ ĐẶT TRÊN BÀN",
        "BÀI TRÊN TAY ĐỐI THỦ",
        "BÀI CÒN LẠI TRONG CHỒNG",
        "TRÁI",
        "GIỮA",
        "PHẢI",
        "Ô",
        "ĐANG ÚP",
        "ĐÃ MỞ",
        "KHÓA",
        "CHÁY",
        "(trống)",
        "Soi Bài Đối Thủ",
        "Tổng lực 3 ô",
        "Ngôn ngữ",
        "Cỡ chữ Menu",
        "Giao diện (Theme)",
        "Cỡ nút Menu nổi",
        "Độ đục HUD nổi",
        "Hiện nút Menu trên đỉnh",
        "Nút Menu trong suốt",
        "Tác giả & Liên hệ",
        {"Rất nhỏ (0.5x)", "Nhỏ (0.75x)", "Mặc định (1.0x)", "Lớn (1.25x)", "Rất lớn (1.5x)"},
        "Đóng",
    },
}};

const LangPack &L()
{
    return kLangPacks[std::clamp(gCfg.langIdx, 0, 2)];
}

// ============================================================
// IL2CPP Reflection Helpers
// ============================================================
Il2CppClass *FindClassSmart(const char *name, const char *image = nullptr)
{
    if (image && *image)
    {
        if (auto *img = Il2cpp::GetImage(image))
        {
            if (auto *c = Il2cpp::GetClass(img, name))
                return c;
        }
    }
    return Il2cpp::FindClass(name);
}

MethodInfo *FindMethodNG(Il2CppClass *cls, const char *name, int paramCount = -1)
{
    for (Il2CppClass *cur = cls; cur; cur = Il2cpp::GetClassParent(cur))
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
            return m;
        }
    }
    return cls ? Il2cpp::GetClassMethod(cls, name, paramCount) : nullptr;
}

FieldInfo *FindFieldDeep(Il2CppClass *cls, const char *name)
{
    for (Il2CppClass *cur = cls; cur; cur = Il2cpp::GetClassParent(cur))
    {
        if (auto *f = Il2cpp::GetClassField(cur, name))
            return f;
    }
    return nullptr;
}

Il2CppObject *ReadObjField(Il2CppObject *inst, const char *fieldName)
{
    if (!inst)
        return nullptr;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return nullptr;
    bool isStat = (Il2cpp::GetFieldFlags(f) & 0x10) != 0;
    return Il2cpp::GetFieldValueObject(isStat ? nullptr : inst, f);
}

Il2CppObject *ReadStaticObjField(Il2CppClass *cls, const char *fieldName)
{
    if (!cls)
        return nullptr;
    auto *f = FindFieldDeep(cls, fieldName);
    return f ? Il2cpp::GetFieldValueObject(nullptr, f) : nullptr;
}

bool WriteObjField(Il2CppObject *inst, const char *fieldName, Il2CppObject *val)
{
    if (!inst)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    Il2cpp::SetFieldValueObject(inst, f, val);
    return true;
}

std::string ReadStrField(Il2CppObject *inst, const char *fieldName)
{
    auto *s = reinterpret_cast<Il2CppString *>(ReadObjField(inst, fieldName));
    return s ? s->to_string() : std::string{};
}

template <typename T>
bool WriteValField(Il2CppObject *inst, const char *fieldName, T val)
{
    if (!inst)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    Il2cpp::SetFieldValue(inst, f, &val);
    return true;
}

template <typename T>
bool ReadValField(Il2CppObject *inst, const char *fieldName, T &out)
{
    if (!inst)
        return false;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *f = FindFieldDeep(cls, fieldName);
    if (!f)
        return false;
    auto *boxed = Il2cpp::GetFieldValueObject(inst, f);
    if (!boxed)
        return false;
    out = Il2cpp::GetUnboxedValue<T>(boxed);
    return true;
}

Il2CppObject *InvokeMethod(Il2CppObject *inst, const char *name, void **args = nullptr, int argc = 0)
{
    if (!inst)
        return nullptr;
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *m = FindMethodNG(cls, name, argc);
    if (!m)
        return nullptr;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, inst, args, &exc);
    return exc ? nullptr : res;
}

bool UnityObjectAlive(Il2CppObject *obj)
{
    if (!obj)
        return false;
    uintptr_t cachedPtr = 0;
    if (ReadValField<uintptr_t>(obj, "m_CachedPtr", cachedPtr))
        return cachedPtr != 0;
    return true;
}

struct UnboxedObscuredInt
{
    int32_t currentCryptoKey;
    int32_t hiddenValue;
    uint8_t inited;
    uint8_t pad1[3];
    int32_t fakeValue;
    uint8_t fakeValueActive;
    uint8_t pad2[3];
};

bool DecodeObscuredInt(Il2CppObject *boxed, int32_t &outVal)
{
    if (!boxed)
        return false;
    auto *raw = reinterpret_cast<const UnboxedObscuredInt *>(Il2cpp::GetUnboxedValue(boxed));
    if (!raw || !raw->inited)
        return false;
    outVal = raw->hiddenValue ^ raw->currentCryptoKey;
    return true;
}

static void WriteObscuredIntAt(void *obj, uintptr_t offset, int32_t newVal)
{
    if (!obj)
        return;
    auto *raw = reinterpret_cast<UnboxedObscuredInt *>(reinterpret_cast<uintptr_t>(obj) + offset);
    if (!raw->inited)
    {
        raw->currentCryptoKey = 0x5A3C1927;
        raw->inited = 1;
    }
    raw->hiddenValue = newVal ^ raw->currentCryptoKey;
    raw->fakeValue = newVal;
    raw->fakeValueActive = 1;
}

static std::string gBoardScoreStatus;

Il2CppObject *FindLiveGameMasterOnMain();
bool ReadObscuredIntField(Il2CppObject *inst, const char *fieldName, int32_t &outVal);

static void ApplyBoardScoreOnMain(int mode, int32_t myTurn, int32_t myRound, int32_t oppTurn, int32_t oppRound)
{
    // mode: 0=set mine, 1=set opp, 2=quick win (mine = opp + bonus)
    Il2CppObject *gm = FindLiveGameMasterOnMain();
    if (!gm || !UnityObjectAlive(gm))
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBoardScoreStatus = "Not in an active match";
        return;
    }
    Il2CppObject *myPv = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(gm) + 0x128);
    Il2CppObject *opPv = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(gm) + 0x130);
    Il2CppObject *uiCtrl = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(gm) + 0x50);
    if (!myPv || !opPv)
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBoardScoreStatus = "PlayerValues unavailable";
        return;
    }

    int32_t curMyT = 0, curMyR = 0, curOpT = 0, curOpR = 0;
    ReadObscuredIntField(myPv, "turnScore", curMyT);
    ReadObscuredIntField(myPv, "roundScore", curMyR);
    ReadObscuredIntField(opPv, "turnScore", curOpT);
    ReadObscuredIntField(opPv, "roundScore", curOpR);

    if (mode == 0)
    {
        WriteObscuredIntAt(myPv, 0x90, myTurn);
        WriteObscuredIntAt(myPv, 0xa4, myRound);
        curMyT = myTurn;
        curMyR = myRound;
    }
    else if (mode == 1)
    {
        WriteObscuredIntAt(opPv, 0x90, oppTurn);
        WriteObscuredIntAt(opPv, 0xa4, oppRound);
        curOpT = oppTurn;
        curOpR = oppRound;
    }
    else
    {
        int32_t newT = std::max(curMyT, curOpT + 500);
        int32_t newR = std::max(curMyR, curOpR + 1000);
        WriteObscuredIntAt(myPv, 0x90, newT);
        WriteObscuredIntAt(myPv, 0xa4, newR);
        curMyT = newT;
        curMyR = newR;
    }

    if (uiCtrl && UnityObjectAlive(uiCtrl))
    {
        InvokeMethod(uiCtrl, "UpdatePlayerTurnScore", nullptr, 0);
        InvokeMethod(uiCtrl, "UpdateOpponentTurnScore", nullptr, 0);
    }

    std::lock_guard<std::mutex> lock(gDevClickMtx);
    gBoardScoreStatus = "OK! Me(" + std::to_string(curMyT) + "/" + std::to_string(curMyR) +
                        ") vs Opp(" + std::to_string(curOpT) + "/" + std::to_string(curOpR) + ")";
}

bool ReadObscuredIntField(Il2CppObject *inst, const char *fieldName, int32_t &outVal)
{
    if (!inst)
        return false;
    auto *boxed = ReadObjField(inst, fieldName);
    return DecodeObscuredInt(boxed, outVal);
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

void ListSetItem(Il2CppObject *list, int32_t idx, Il2CppObject *val)
{
    if (!list)
        return;
    void *args[] = {&idx, val};
    InvokeMethod(list, "set_Item", args, 2);
}

std::string CleanRichText(std::string s)
{
    if (s.empty())
        return {};
    auto replaceAll = [&](const char *from, const char *to) {
        size_t pos = 0;
        const size_t flen = std::strlen(from);
        const size_t tlen = std::strlen(to);
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos, flen, to);
            pos += tlen;
        }
    };
    replaceAll("<sprite name=\"energy\">", " Energy ");
    replaceAll("<sprite name=\"power\">", " Power ");
    replaceAll("<sprite name=\"lock\">", " [Lock] ");
    replaceAll("<sprite name=\"burn\">", " [Burn] ");
    replaceAll("<sprite name=\"coins\">", " Coins ");
    replaceAll("<sprite name=\"gems\">", " Gems ");
    replaceAll("\\n", " ");
    replaceAll("\n", " ");

    std::string out;
    out.reserve(s.size());
    bool inTag = false;
    bool prevSpace = false;
    for (char c : s)
    {
        if (c == '<')
        {
            inTag = true;
            continue;
        }
        if (c == '>')
        {
            inTag = false;
            continue;
        }
        if (inTag)
            continue;
        if (c == ' ' || c == '\t' || c == '\r')
        {
            if (!out.empty() && !prevSpace)
                out.push_back(' ');
            prevSpace = true;
        }
        else
        {
            out.push_back(c);
            prevSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

// ============================================================
// Opponent Spy Snapshot (UnityMain -> GLThread)
// ============================================================
struct SpyCardInfo
{
    uintptr_t ptr = 0;
    std::string name;
    std::string code;
    std::string acquireType;
    std::string abilityTitle;
    std::string abilityText;
    int32_t rarity = 0;     // 0=Common..8=Fabled
    int32_t curEnergy = 0;
    int32_t curPower = 0;
    int32_t baseEnergy = 0;
    int32_t basePower = 0;
    int32_t position = 0;   // 1=IN_DECK, 2=IN_HAND, 3=IN_PLAY
    int32_t slot = -1;      // 0=LEFT, 1=MIDDLE, 2=RIGHT
    bool isFrontFacing = false;
    bool isLocked = false;
    bool isBurning = false;
};

struct SpySnapshot
{
    bool inMatch = false;
    bool allowPlay = true;
    int32_t roundNumber = 0;
    int32_t turnNumber = 0;
    int32_t oppEnergy = 0;
    int32_t oppTurnScore = 0;
    int32_t oppRoundScore = 0;
    int32_t totalPlayPower = 0;
    int32_t totalPlayEnergy = 0;
    bool deckSleeveRectValid = false;
    float deckSleeveX = 0.f;
    float deckSleeveY = 0.f;
    float deckSleeveW = 0.f;
    float deckSleeveH = 0.f;
    int32_t screenW = 0;
    int32_t screenH = 0;
    std::string oppCustId;
    std::vector<SpyCardInfo> playCards;
    std::vector<SpyCardInfo> handCards;
    std::vector<SpyCardInfo> deckCards;
    std::vector<SpyCardInfo> myPlayCards;
    std::vector<SpyCardInfo> myHandCards;
    std::vector<SpyCardInfo> myDeckCards;
};

std::mutex gSnapMtx;
SpySnapshot gSnap;
std::mutex gMyCustMtx;
std::string gMyCustId;
std::string gMyCustName;
bool gWasFlipApplied = false;
uintptr_t gLastMatchGm = 0;
std::unordered_map<uintptr_t, std::pair<int32_t, int32_t>> gLastSyncedViewStats;
auto gLastPollTime = std::chrono::steady_clock::time_point{};

const char *RarityName(int32_t rar, const std::string &acq)
{
    bool isLim = (acq == "limited");
    switch (rar)
    {
    case 6: return "MYTHIC";
    case 5: return "ULTRA FUSION";
    case 4: return "FUSION";
    case 7: return "WORLD";
    case 8: return "FABLED";
    case 3: return isLim ? "LIM LEG" : "LEGENDARY";
    case 2: return isLim ? "LIM EPIC" : "EPIC";
    case 1: return isLim ? "LIM RARE" : "RARE";
    default: return isLim ? "LIM COM" : "COMMON";
    }
}

ImVec4 RarityColor(int32_t rar, const std::string &acq)
{
    bool isLim = (acq == "limited");
    switch (rar)
    {
    case 6: return ImVec4(1.00f, 0.36f, 0.42f, 1.00f); // Mythic Red-Gold
    case 5:
    case 4: return ImVec4(0.95f, 0.55f, 1.00f, 1.00f); // Fusion Magenta
    case 7:
    case 8: return ImVec4(0.35f, 0.92f, 1.00f, 1.00f); // World/Fabled Cyan
    case 3: return isLim ? ImVec4(1.00f, 0.80f, 0.20f, 1.00f) : ImVec4(0.96f, 0.88f, 0.45f, 1.00f); // Legendary
    case 2: return isLim ? ImVec4(0.84f, 0.52f, 1.00f, 1.00f) : ImVec4(0.76f, 0.62f, 0.96f, 1.00f); // Epic
    case 1: return ImVec4(0.45f, 0.78f, 1.00f, 1.00f); // Rare
    default: return ImVec4(0.84f, 0.87f, 0.92f, 1.00f);
    }
}

SpyCardInfo ReadCardAndMaybeFlip(Il2CppObject *gc, bool wantFlip, bool allowRestoreFlipDown)
{
    SpyCardInfo info;
    if (!gc || !UnityObjectAlive(gc))
        return info;

    info.ptr = reinterpret_cast<uintptr_t>(gc);
    ReadValField<int32_t>(gc, "position", info.position);
    ReadValField<int32_t>(gc, "inPlaySlot", info.slot);

    if (auto *cm = ReadObjField(gc, "cardModel"))
    {
        info.name = ReadStrField(cm, "<name>k__BackingField");
        info.code = ReadStrField(cm, "<code>k__BackingField");
        info.acquireType = ReadStrField(cm, "<acquireType>k__BackingField");
        info.abilityTitle = ReadStrField(cm, "<abilityTitle>k__BackingField");
        info.abilityText = CleanRichText(ReadStrField(cm, "<abilityText>k__BackingField"));
        ReadValField<int32_t>(cm, "<rarity>k__BackingField", info.rarity);
        ReadValField<int32_t>(cm, "<power>k__BackingField", info.basePower);
        ReadValField<int32_t>(cm, "<energy>k__BackingField", info.baseEnergy);
    }

    info.curPower = info.basePower;
    info.curEnergy = info.baseEnergy;
    if (auto *resP = InvokeMethod(gc, "GetCurrentPower", nullptr, 0))
    {
        int32_t p = 0;
        if (DecodeObscuredInt(resP, p))
            info.curPower = p;
    }
    if (auto *resE = InvokeMethod(gc, "GetCurrentEnergy", nullptr, 0))
    {
        int32_t e = 0;
        if (DecodeObscuredInt(resE, e))
            info.curEnergy = e;
    }

    if (auto *resLk = InvokeMethod(gc, "IsLocked", nullptr, 0))
        info.isLocked = Il2cpp::GetUnboxedValue<bool>(resLk);
    if (auto *resBn = InvokeMethod(gc, "IsBurning", nullptr, 0))
        info.isBurning = Il2cpp::GetUnboxedValue<bool>(resBn);

    auto *view = ReadObjField(gc, "gameCardView");
    if (view && UnityObjectAlive(view))
    {
        auto *flipp = ReadObjField(view, "flippableObject");
        if (flipp && UnityObjectAlive(flipp))
        {
            bool frontFacing = false;
            bool flipping = false;
            ReadValField<bool>(flipp, "frontFacing", frontFacing);
            ReadValField<bool>(flipp, "flipping", flipping);
            info.isFrontFacing = frontFacing;

            if (wantFlip && !flipping)
            {
                if (!frontFacing)
                {
                    uint8_t front = 1;
                    void *args[] = {&front};
                    InvokeMethod(flipp, "SetVisibleFace", args, 1);
                    info.isFrontFacing = true;
                }
                uintptr_t viewKey = reinterpret_cast<uintptr_t>(view);
                auto it = gLastSyncedViewStats.find(viewKey);
                if (!frontFacing || it == gLastSyncedViewStats.end() ||
                    it->second.first != info.curPower || it->second.second != info.curEnergy)
                {
                    int32_t p = info.curPower;
                    int32_t e = info.curEnergy;
                    void *uArgs[] = {&p, &e};
                    InvokeMethod(view, "UpdatePowerAndEnergy", uArgs, 2);
                    gLastSyncedViewStats[viewKey] = {p, e};
                }
            }
            else if (!wantFlip && allowRestoreFlipDown && !flipping && frontFacing)
            {
                uint8_t front = 0;
                void *args[] = {&front};
                InvokeMethod(flipp, "SetVisibleFace", args, 1);
                info.isFrontFacing = false;
            }
        }
    }
    return info;
}

Il2CppGCHandle gCachedGmHandle = 0;
auto gLastGmScanTime = std::chrono::steady_clock::time_point{};

void ClearCachedGameMaster()
{
    if (gCachedGmHandle && il2cpp_gchandle_free)
        il2cpp_gchandle_free(gCachedGmHandle);
    gCachedGmHandle = 0;
}

bool IsValidLiveGameMaster(Il2CppObject *gm)
{
    if (!gm || !UnityObjectAlive(gm))
        return false;
    bool gameOver = false;
    if (ReadValField<bool>(gm, "gameOver", gameOver) && gameOver)
        return false;
    auto *opv = ReadObjField(gm, "opponentPlayerValues");
    return (opv && UnityObjectAlive(opv));
}

Il2CppObject *FindLiveGameMasterOnMain()
{
    if (gCachedGmHandle && il2cpp_gchandle_get_target)
    {
        if (Il2CppObject *cached = il2cpp_gchandle_get_target(gCachedGmHandle))
        {
            if (IsValidLiveGameMaster(cached))
                return cached;
        }
        ClearCachedGameMaster();
    }

    auto now = std::chrono::steady_clock::now();
    if (gLastGmScanTime.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastGmScanTime).count() < 1200)
        return nullptr;
    gLastGmScanTime = now;

    auto *gmCls = FindClassSmart("GameMaster", "Assembly-CSharp.dll");
    if (!gmCls)
        return nullptr;
    auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(gmCls, 8);
    for (auto &sp : snap.objects)
    {
        Il2CppObject *gm = sp.get();
        if (!IsValidLiveGameMaster(gm))
            continue;
        if (il2cpp_gchandle_new)
            gCachedGmHandle = il2cpp_gchandle_new(gm, false);
        return gm;
    }
    return nullptr;
}

static void ScanPlayerDeckSleeveRectOnMain(Il2CppObject *gm, SpySnapshot &out)
{
    if (!gm || !UnityObjectAlive(gm))
        return;

    auto *uiCtrl = ReadObjField(gm, "uiController");
    if (!uiCtrl || !UnityObjectAlive(uiCtrl))
        return;

    auto *deckImg = ReadObjField(uiCtrl, "deckSleeveImage");
    Il2CppObject *rt = (deckImg && UnityObjectAlive(deckImg)) ? InvokeMethod(deckImg, "get_rectTransform", nullptr, 0) : nullptr;
    if (!rt || !UnityObjectAlive(rt))
        rt = ReadObjField(uiCtrl, "playerDeckPos");
    if (!rt || !UnityObjectAlive(rt))
        return;

    auto *screenCls = Il2cpp::FindClass("UnityEngine.Screen");
    auto *mW = screenCls ? FindMethodNG(screenCls, "get_width", 0) : nullptr;
    auto *mH = screenCls ? FindMethodNG(screenCls, "get_height", 0) : nullptr;
    if (!mW || !mH)
        return;

    Il2CppException *excW = nullptr, *excH = nullptr;
    auto *boxedW = Il2cpp::RuntimeInvoke(mW, nullptr, nullptr, &excW);
    auto *boxedH = Il2cpp::RuntimeInvoke(mH, nullptr, nullptr, &excH);
    if (excW || excH || !boxedW || !boxedH)
        return;
    int32_t scrW = Il2cpp::GetUnboxedValue<int32_t>(boxedW);
    int32_t scrH = Il2cpp::GetUnboxedValue<int32_t>(boxedH);
    if (scrW <= 0 || scrH <= 0)
        return;

    Il2CppObject *cam = nullptr;
    Il2CppObject *canvas = (deckImg && UnityObjectAlive(deckImg)) ? InvokeMethod(deckImg, "get_canvas", nullptr, 0) : nullptr;
    if (canvas && UnityObjectAlive(canvas))
    {
        if (auto *resMode = InvokeMethod(canvas, "get_renderMode", nullptr, 0))
        {
            int32_t mode = Il2cpp::GetUnboxedValue<int32_t>(resMode);
            if (mode != 0)
            {
                cam = InvokeMethod(canvas, "get_worldCamera", nullptr, 0);
                if (!cam || !UnityObjectAlive(cam))
                {
                    if (auto *camCls = Il2cpp::FindClass("UnityEngine.Camera"))
                    {
                        if (auto *mMain = FindMethodNG(camCls, "get_main", 0))
                        {
                            Il2CppException *excC = nullptr;
                            cam = Il2cpp::RuntimeInvoke(mMain, nullptr, nullptr, &excC);
                            if (excC)
                                cam = nullptr;
                        }
                    }
                }
            }
        }
    }

    auto *vec3Cls = Il2cpp::FindClass("UnityEngine.Vector3");
    if (!vec3Cls)
        return;
    struct Vec3 { float x, y, z; };
    auto *corners = Il2cpp::ArrayNewGeneric<Vec3>(vec3Cls, 4);
    if (!corners)
        return;

    auto *rtCls = Il2cpp::GetObjectClass(rt);
    auto *mCorners = rtCls ? FindMethodNG(rtCls, "GetWorldCorners", 1) : nullptr;
    if (!mCorners)
        return;
    void *cArgs[] = { corners };
    Il2CppException *excCorners = nullptr;
    Il2cpp::RuntimeInvoke(mCorners, rt, cArgs, &excCorners);
    if (excCorners)
        return;

    MethodInfo *mWorldToScreen = nullptr;
    if (cam && UnityObjectAlive(cam))
    {
        auto *camCls = Il2cpp::GetObjectClass(cam);
        mWorldToScreen = camCls ? FindMethodNG(camCls, "WorldToScreenPoint", 1) : nullptr;
    }

    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (int i = 0; i < 4; ++i)
    {
        float ux = corners->data[i].x;
        float uy = corners->data[i].y;
        if (mWorldToScreen && cam && UnityObjectAlive(cam))
        {
            Vec3 pt = corners->data[i];
            void *wArgs[] = { &pt };
            Il2CppException *excP = nullptr;
            auto *boxedPt = Il2cpp::RuntimeInvoke(mWorldToScreen, cam, wArgs, &excP);
            if (!excP && boxedPt)
            {
                Vec3 sp = Il2cpp::GetUnboxedValue<Vec3>(boxedPt);
                ux = sp.x;
                uy = sp.y;
            }
        }
        float ix = ux;
        float iy = static_cast<float>(scrH) - uy;
        minX = std::min(minX, ix);
        minY = std::min(minY, iy);
        maxX = std::max(maxX, ix);
        maxY = std::max(maxY, iy);
    }

    float w = maxX - minX;
    float h = maxY - minY;
    if (w < 24.f || h < 24.f || w > scrW * 0.45f || h > scrH * 0.45f)
        return;
    if (maxX <= 0.f || minX >= static_cast<float>(scrW) || maxY <= 0.f || minY >= static_cast<float>(scrH))
        return;

    out.deckSleeveRectValid = true;
    out.deckSleeveX = minX;
    out.deckSleeveY = minY;
    out.deckSleeveW = w;
    out.deckSleeveH = h;
    out.screenW = scrW;
    out.screenH = scrH;

    static uintptr_t sLastLoggedGm = 0;
    uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);
    if (sLastLoggedGm != gmPtr)
    {
        sLastLoggedGm = gmPtr;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                            "Scanned DeckSleeve rect: x=%.1f y=%.1f w=%.1f h=%.1f screen=%dx%d cam=%p",
                            minX, minY, w, h, scrW, scrH, static_cast<void *>(cam));
    }
}

void TickCueSpyOnMain()
{
    auto now = std::chrono::steady_clock::now();
    if (gLastPollTime.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastPollTime).count() < 180)
        return;
    gLastPollTime = now;

    {
        extern bool GetCustomerCustIdAndName(std::string &custIdOut, std::string &nameOut);
        extern void RefreshStartDeckSnapshotOnMain();
        std::string cid, cname;
        if (GetCustomerCustIdAndName(cid, cname))
        {
            std::lock_guard<std::mutex> lock(gMyCustMtx);
            gMyCustId = std::move(cid);
            gMyCustName = std::move(cname);
        }
        RefreshStartDeckSnapshotOnMain();
    }

    Il2CppObject *gm = FindLiveGameMasterOnMain();
    if (!gm)
    {
        gLastMatchGm = 0;
        gWasFlipApplied = false;
        gLastSyncedViewStats.clear();
        std::lock_guard<std::mutex> lock(gSnapMtx);
        if (gSnap.inMatch)
            gSnap = SpySnapshot{};
        return;
    }

    uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);
    if (gmPtr != gLastMatchGm)
    {
        gLastMatchGm = gmPtr;
        gLastSyncedViewStats.clear();
        gWasFlipApplied = false;
        extern void ClearDrawPriority();
        ClearDrawPriority();
    }

    SpySnapshot next;
    next.inMatch = true;
    ReadValField<bool>(gm, "allowPlay", next.allowPlay);
    ReadValField<int32_t>(gm, "roundNumber", next.roundNumber);
    ReadValField<int32_t>(gm, "turnNumber", next.turnNumber);

    auto *opv = ReadObjField(gm, "opponentPlayerValues");
    if (opv && UnityObjectAlive(opv))
    {
        next.oppCustId = ReadStrField(opv, "customerID");
        if (auto *resEn = InvokeMethod(opv, "CurrentEnergy", nullptr, 0))
            DecodeObscuredInt(resEn, next.oppEnergy);
        ReadObscuredIntField(opv, "turnScore", next.oppTurnScore);
        ReadObscuredIntField(opv, "roundScore", next.oppRoundScore);

        const bool wantFlip = gCfg.flipOpponentCards.load(std::memory_order_acquire);
        const bool turnedOff = (gWasFlipApplied && !wantFlip);

        if (auto *playList = InvokeMethod(opv, "CardsInPlay", nullptr, 0))
        {
            int n = ListGetCount(playList);
            for (int i = 0; i < n && i < 16; ++i)
            {
                auto *gc = ListGetItem(playList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, wantFlip, turnedOff && next.allowPlay);
                if (!ci.name.empty())
                {
                    next.totalPlayPower += ci.curPower;
                    next.totalPlayEnergy += ci.curEnergy;
                    next.playCards.push_back(std::move(ci));
                }
            }
            std::sort(next.playCards.begin(), next.playCards.end(),
                      [](const SpyCardInfo &a, const SpyCardInfo &b) { return a.slot < b.slot; });
        }

        if (auto *handList = InvokeMethod(opv, "CardsInHand", nullptr, 0))
        {
            int n = ListGetCount(handList);
            for (int i = 0; i < n && i < 16; ++i)
            {
                auto *gc = ListGetItem(handList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, wantFlip, turnedOff);
                if (!ci.name.empty())
                    next.handCards.push_back(std::move(ci));
            }
        }

        if (auto *deckList = InvokeMethod(opv, "CardsInDeck", nullptr, 0))
        {
            int n = ListGetCount(deckList);
            for (int i = 0; i < n && i < 32; ++i)
            {
                auto *gc = ListGetItem(deckList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, false, false);
                if (!ci.name.empty())
                    next.deckCards.push_back(std::move(ci));
            }
            std::sort(next.deckCards.begin(), next.deckCards.end(), [](const SpyCardInfo &a, const SpyCardInfo &b) {
                if (a.rarity != b.rarity)
                    return a.rarity > b.rarity;
                return a.name < b.name;
            });
        }

        gWasFlipApplied = wantFlip;
    }

    if (auto *mpv = ReadObjField(gm, "myPlayerValues"); mpv && UnityObjectAlive(mpv))
    {
        if (auto *playList = InvokeMethod(mpv, "CardsInPlay", nullptr, 0))
        {
            int n = ListGetCount(playList);
            for (int i = 0; i < n && i < 16; ++i)
            {
                auto *gc = ListGetItem(playList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, false, false);
                if (!ci.name.empty())
                    next.myPlayCards.push_back(std::move(ci));
            }
            std::sort(next.myPlayCards.begin(), next.myPlayCards.end(),
                      [](const SpyCardInfo &a, const SpyCardInfo &b) { return a.slot < b.slot; });
        }
        if (auto *handList = InvokeMethod(mpv, "CardsInHand", nullptr, 0))
        {
            int n = ListGetCount(handList);
            for (int i = 0; i < n && i < 16; ++i)
            {
                auto *gc = ListGetItem(handList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, false, false);
                if (!ci.name.empty())
                    next.myHandCards.push_back(std::move(ci));
            }
        }
        if (auto *deckList = InvokeMethod(mpv, "CardsInDeck", nullptr, 0))
        {
            int n = ListGetCount(deckList);
            for (int i = 0; i < n && i < 32; ++i)
            {
                auto *gc = ListGetItem(deckList, i);
                if (!gc)
                    continue;
                SpyCardInfo ci = ReadCardAndMaybeFlip(gc, false, false);
                if (!ci.name.empty())
                    next.myDeckCards.push_back(std::move(ci));
            }
            std::sort(next.myDeckCards.begin(), next.myDeckCards.end(), [](const SpyCardInfo &a, const SpyCardInfo &b) {
                if (a.rarity != b.rarity)
                    return a.rarity > b.rarity;
                return a.name < b.name;
            });
        }
    }

    ScanPlayerDeckSleeveRectOnMain(gm, next);

    std::lock_guard<std::mutex> lock(gSnapMtx);
    gSnap = std::move(next);
}

// ============================================================
// Smart Bias / Thien Vi (PerformRandomSelection + TargetGameCards)
// ============================================================
void ClearMyCardResolveStatesOnMain()
{
    {
        extern bool GetCustomerCustIdAndName(std::string &custIdOut, std::string &nameOut);
        extern void RefreshStartDeckSnapshotOnMain();
        std::string cid, cname;
        if (GetCustomerCustIdAndName(cid, cname))
        {
            std::lock_guard<std::mutex> lock(gMyCustMtx);
            gMyCustId = std::move(cid);
            gMyCustName = std::move(cname);
        }
        RefreshStartDeckSnapshotOnMain();
    }

    Il2CppObject *gm = FindLiveGameMasterOnMain();
    if (!gm)
        return;
    const char *pvFields[] = {"myPlayerValues", "opponentPlayerValues"};
    const char *listMethods[] = {"CardsInPlay", "CardsInHand", "CardsInDeck"};
    for (const char *pvName : pvFields)
    {
        auto *pv = ReadObjField(gm, pvName);
        if (!pv || !UnityObjectAlive(pv))
            continue;
        for (const char *mName : listMethods)
        {
            auto *listObj = InvokeMethod(pv, mName, nullptr, 0);
            if (!listObj)
                continue;
            int n = ListGetCount(listObj);
            for (int i = 0; i < n && i < 32; ++i)
            {
                auto *gc = ListGetItem(listObj, i);
                if (!gc)
                    continue;
                Il2CppObject *agent = gc;
                if (auto *dict = ReadObjField(agent, "abilityResolveStates"))
                    InvokeMethod(dict, "Clear", nullptr, 0);
                if (auto *rdict = ReadObjField(agent, "abilityRecycleStates"))
                    InvokeMethod(rdict, "Clear", nullptr, 0);
                if (std::strcmp(mName, "CardsInPlay") == 0)
                    InvokeMethod(agent, "DetectAndShowTargetingLines", nullptr, 0);
            }
        }
    }
}

enum class AbilityBiasKind
{
    Neutral = 0,
    Buff = 1,
    Debuff = 2,
    Lock = 3,
};

static AbilityBiasKind ClassifyAbilityBias(Il2CppObject *abilityObj)
{
    if (!abilityObj)
        return AbilityBiasKind::Neutral;

    int32_t eff = -1;
    if (!ReadValField<int32_t>(abilityObj, "<abilityEffect>k__BackingField", eff))
    {
        if (auto *boxedEff = InvokeMethod(abilityObj, "get_abilityEffect", nullptr, 0))
            eff = Il2cpp::GetUnboxedValue<int32_t>(boxedEff);
    }

    int32_t val = 0;
    ReadValField<int32_t>(abilityObj, "abilityValue", val);
    if (val == 0)
    {
        int32_t rmin = 0, rmax = 0;
        ReadValField<int32_t>(abilityObj, "abilityValueRandomMin", rmin);
        ReadValField<int32_t>(abilityObj, "abilityValueRandomMax", rmax);
        val = (rmax != 0) ? rmax : rmin;
    }

    switch (eff)
    {
    case 0: // POWER
    case 2: // POWER_TURN
        if (val > 0) return AbilityBiasKind::Buff;
        if (val < 0) return AbilityBiasKind::Debuff;
        return AbilityBiasKind::Neutral;
    case 1: // ENERGY
    case 3: // ENERGY_TURN
        if (val < 0) return AbilityBiasKind::Buff;
        if (val > 0) return AbilityBiasKind::Debuff;
        return AbilityBiasKind::Neutral;
    case 4: // ENERGY_DRAIN
    case 6: // BURN
        return AbilityBiasKind::Debuff;
    case 5: // LOCK
        return AbilityBiasKind::Lock;
    case 7: // POWER_SHIELD
    case 8: // ENERGY_SHIELD
        return AbilityBiasKind::Buff;
    default:
        return AbilityBiasKind::Neutral;
    }
}

static void CollectZoneSet(Il2CppObject *pv, const char *methodName, std::unordered_set<uintptr_t> &outSet)
{
    if (!pv || !UnityObjectAlive(pv))
        return;
    if (auto *lst = InvokeMethod(pv, methodName, nullptr, 0))
    {
        int n = ListGetCount(lst);
        for (int i = 0; i < n && i < 64; ++i)
        {
            if (auto *gc = ListGetItem(lst, i))
                outSet.insert(reinterpret_cast<uintptr_t>(gc));
        }
    }
}

static bool IsCardLockedSafe(Il2CppObject *gc)
{
    if (!gc || !UnityObjectAlive(gc))
        return false;
    if (auto *resLk = InvokeMethod(gc, "IsLocked", nullptr, 0))
    {
        if (Il2cpp::GetUnboxedValue<uint8_t>(resLk) != 0)
            return true;
    }
    bool wasLk = false;
    if (ReadValField<bool>(gc, "wasLocked", wasLk) && wasLk)
        return true;
    if (auto *effList = ReadObjField(gc, "effects"))
    {
        int n = ListGetCount(effList);
        for (int i = 0; i < n && i < 64; ++i)
        {
            auto *ae = ListGetItem(effList, i);
            if (!ae)
                continue;
            auto *ab = ReadObjField(ae, "ability");
            if (!ab)
                continue;
            int32_t eff = -1;
            if (!ReadValField<int32_t>(ab, "<abilityEffect>k__BackingField", eff))
            {
                if (auto *boxedEff = InvokeMethod(ab, "get_abilityEffect", nullptr, 0))
                    eff = Il2cpp::GetUnboxedValue<int32_t>(boxedEff);
            }
            if (eff == 5) // AbilityEffectEnum::LOCK
                return true;
        }
    }
    return false;
}

static bool IsShinigamiCard(Il2CppObject *gc)
{
    if (!gc || !UnityObjectAlive(gc))
        return false;
    Il2CppObject *cm = ReadObjField(gc, "cardModel");
    if (!cm)
        return false;
    std::string cname = ReadStrField(cm, "<name>k__BackingField");
    for (char &ch : cname)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (cname.find("shinigami") != std::string::npos)
        return true;
    std::string ccode = ReadStrField(cm, "<code>k__BackingField");
    for (char &ch : ccode)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return ccode == "ejf007" || ccode == "ejf507";
}

struct RecentLockMark
{
    std::chrono::steady_clock::time_point ts;
    uintptr_t abilityPtr;
};
static std::mutex gRecentLockMtx;
static std::unordered_map<uintptr_t, RecentLockMark> gRecentLockTargets;
static std::mutex gRecentDebuffMtx;
static std::unordered_map<uintptr_t, RecentLockMark> gRecentDebuffTargets;

static bool IsRecentlyTargetedForLock(uintptr_t cardPtr, uintptr_t curAbilityPtr)
{
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(gRecentLockMtx);
    auto it = gRecentLockTargets.find(cardPtr);
    if (it == gRecentLockTargets.end())
        return false;
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.ts).count() > 2500)
    {
        gRecentLockTargets.erase(it);
        return false;
    }
    // Same ability re-evaluating between PerformRandomSelection and TargetGameCards must not exclude its own pick
    if (curAbilityPtr != 0 && it->second.abilityPtr == curAbilityPtr)
        return false;
    return true;
}

static void MarkRecentlyTargetedForLock(uintptr_t cardPtr, uintptr_t abilityPtr)
{
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(gRecentLockMtx);
    for (auto it = gRecentLockTargets.begin(); it != gRecentLockTargets.end();)
    {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.ts).count() > 5000)
            it = gRecentLockTargets.erase(it);
        else
            ++it;
    }
    gRecentLockTargets[cardPtr] = {now, abilityPtr};
}

static bool IsRecentlyTargetedForDebuff(uintptr_t cardPtr, uintptr_t curAbilityPtr)
{
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(gRecentDebuffMtx);
    auto it = gRecentDebuffTargets.find(cardPtr);
    if (it == gRecentDebuffTargets.end())
        return false;
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.ts).count() > 2500)
    {
        gRecentDebuffTargets.erase(it);
        return false;
    }
    if (curAbilityPtr != 0 && it->second.abilityPtr == curAbilityPtr)
        return false;
    return true;
}

static void MarkRecentlyTargetedForDebuff(uintptr_t cardPtr, uintptr_t abilityPtr)
{
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(gRecentDebuffMtx);
    for (auto it = gRecentDebuffTargets.begin(); it != gRecentDebuffTargets.end();)
    {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.ts).count() > 5000)
            it = gRecentDebuffTargets.erase(it);
        else
            ++it;
    }
    gRecentDebuffTargets[cardPtr] = {now, abilityPtr};
}

static int32_t GetGameCardPowerSafe(Il2CppObject *gc)
{
    if (!gc || !UnityObjectAlive(gc))
        return 0;
    if (auto *resP = InvokeMethod(gc, "GetCurrentPower", nullptr, 0))
    {
        int32_t decoded = 0;
        if (DecodeObscuredInt(resP, decoded))
            return decoded;
    }
    int32_t basePower = 0;
    if (auto *cm = ReadObjField(gc, "cardModel"))
        ReadValField<int32_t>(cm, "<power>k__BackingField", basePower);
    return basePower;
}

static bool ApplySmartBiasRanking(Il2CppObject *casterPv, Il2CppObject *casterAgent, Il2CppObject *abilityObj, const std::vector<Il2CppObject *> &cands, Il2CppObject *resObj, bool isPreview)
{
    if (!abilityObj || cands.empty() || !resObj)
        return false;

    int resCount = ListGetCount(resObj);
    if (resCount <= 0)
        return false;

    AbilityBiasKind kind = ClassifyAbilityBias(abilityObj);
    if (kind == AbilityBiasKind::Neutral)
        return false;

    Il2CppObject *gm = casterPv ? ReadObjField(casterPv, "gameMaster") : nullptr;
    if (!gm)
        gm = FindLiveGameMasterOnMain();
    if (!gm)
        return false;
    auto *mpv = ReadObjField(gm, "myPlayerValues");
    auto *opv = ReadObjField(gm, "opponentPlayerValues");

    std::unordered_set<uintptr_t> myPlay, myHand, myDeck, oppPlay, oppHand, oppDeck;
    CollectZoneSet(mpv, "CardsInPlay", myPlay);
    CollectZoneSet(mpv, "CardsInHand", myHand);
    CollectZoneSet(mpv, "CardsInDeck", myDeck);
    CollectZoneSet(opv, "CardsInPlay", oppPlay);
    CollectZoneSet(opv, "CardsInHand", oppHand);
    CollectZoneSet(opv, "CardsInDeck", oppDeck);

    bool isMyDebuff = (kind == AbilityBiasKind::Debuff && casterPv == mpv);
    bool isShinigamiCaster = false;
    bool hasShinigamiInMyPlay = false;
    uintptr_t shinigamiReservedPtr = 0;
    if (isMyDebuff && mpv && UnityObjectAlive(mpv))
    {
        if (auto *lst = InvokeMethod(mpv, "CardsInPlay", nullptr, 0))
        {
            int n = ListGetCount(lst);
            for (int i = 0; i < n && i < 64; ++i)
            {
                if (auto *gc = ListGetItem(lst, i))
                {
                    bool isShini = IsShinigamiCard(gc);
                    if (isShini)
                        hasShinigamiInMyPlay = true;
                    if (casterAgent && gc == casterAgent && isShini)
                        isShinigamiCaster = true;
                }
            }
        }
        if (casterAgent && !isShinigamiCaster)
        {
            if (auto *lst = InvokeMethod(mpv, "CardsInHand", nullptr, 0))
            {
                int n = ListGetCount(lst);
                for (int i = 0; i < n && i < 64; ++i)
                {
                    if (auto *gc = ListGetItem(lst, i))
                    {
                        if (gc == casterAgent && IsShinigamiCard(gc))
                        {
                            isShinigamiCaster = true;
                            break;
                        }
                    }
                }
            }
        }
        if (hasShinigamiInMyPlay && !isShinigamiCaster)
        {
            int32_t maxOppPower = std::numeric_limits<int32_t>::min();
            for (Il2CppObject *gc : cands)
            {
                if (!gc)
                    continue;
                uintptr_t ptr = reinterpret_cast<uintptr_t>(gc);
                if (!oppPlay.count(ptr))
                    continue;
                int32_t p = GetGameCardPowerSafe(gc);
                if (p > maxOppPower)
                {
                    maxOppPower = p;
                    shinigamiReservedPtr = ptr;
                }
            }
        }
    }

    struct RankedCand
    {
        Il2CppObject *gc;
        int tier;
        int32_t sortPower;
        size_t origIdx;
    };

    std::vector<RankedCand> ranked;
    ranked.reserve(cands.size());
    for (size_t i = 0; i < cands.size(); ++i)
    {
        Il2CppObject *gc = cands[i];
        if (!gc)
            continue;
        uintptr_t ptr = reinterpret_cast<uintptr_t>(gc);

        int32_t curPower = GetGameCardPowerSafe(gc);

        int tier = 7;
        int32_t sortPower = 0;
        if (kind == AbilityBiasKind::Buff)
        {
            // Buff: prioritize my in-play cards first, then my hand/deck, opponent last
            if (myPlay.count(ptr))       { tier = 0; sortPower = curPower; }
            else if (myHand.count(ptr))  { tier = 1; sortPower = curPower; }
            else if (myDeck.count(ptr))  { tier = 2; sortPower = curPower; }
            else if (oppDeck.count(ptr)) { tier = 3; sortPower = -curPower; }
            else if (oppHand.count(ptr)) { tier = 4; sortPower = -curPower; }
            else if (oppPlay.count(ptr)) { tier = 5; sortPower = -curPower; }
        }
        else if (kind == AbilityBiasKind::Lock)
        {
            bool isLocked = IsCardLockedSafe(gc) || (!isPreview && IsRecentlyTargetedForLock(ptr, reinterpret_cast<uintptr_t>(abilityObj)));

            int32_t rarity = 0;
            std::string acq;
            if (auto *cm = ReadObjField(gc, "cardModel"))
            {
                if (auto *boxedTier = InvokeMethod(cm, "get_rarityTier", nullptr, 0))
                    rarity = Il2cpp::GetUnboxedValue<int32_t>(boxedTier);
                else
                    ReadValField<int32_t>(cm, "<rarity>k__BackingField", rarity);
                acq = ReadStrField(cm, "<acquireType>k__BackingField");
            }
            std::string acqLower = acq;
            for (char &ch : acqLower)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            bool isLim = (acqLower.find("limited") != std::string::npos);
            bool isOppCard = oppHand.count(ptr) || oppPlay.count(ptr) || oppDeck.count(ptr) ||
                             (!myPlay.count(ptr) && !myHand.count(ptr) && !myDeck.count(ptr));

            if (isOppCard)
            {
                if (!isLocked && isLim && rarity == 3)      { tier = 0; sortPower = curPower; } // Unlocked LimLeg (max power first)
                else if (!isLocked && isLim && rarity == 2) { tier = 1; sortPower = curPower; } // Unlocked LimEpic (max power first)
                else if (!isLocked)                         { tier = 2; sortPower = curPower; } // Other unlocked opp card
                else                                        { tier = 3; sortPower = curPower; } // Already locked opp card
            }
            else
            {
                tier = isLocked ? 5 : 4;
                sortPower = -curPower;
            }
        }
        else // AbilityBiasKind::Debuff
        {
            if (oppPlay.count(ptr))
            {
                if (isMyDebuff && !isShinigamiCaster)
                {
                    bool skipTop = (shinigamiReservedPtr != 0 && ptr == shinigamiReservedPtr);
                    bool alreadyHit = (!isPreview && IsRecentlyTargetedForDebuff(ptr, reinterpret_cast<uintptr_t>(abilityObj)));
                    tier = (!skipTop && !alreadyHit) ? 0 : 1;
                }
                else
                {
                    tier = 0;
                }
                sortPower = curPower;
            }
            else if (oppHand.count(ptr)) { tier = 2; sortPower = curPower; }
            else if (oppDeck.count(ptr)) { tier = 3; sortPower = curPower; }
            else if (myDeck.count(ptr))  { tier = 4; sortPower = -curPower; }
            else if (myHand.count(ptr))  { tier = 5; sortPower = -curPower; }
            else if (myPlay.count(ptr))  { tier = 6; sortPower = -curPower; }
        }

        ranked.push_back({gc, tier, sortPower, i});
    }

    if (ranked.empty())
        return false;

    std::stable_sort(ranked.begin(), ranked.end(), [](const RankedCand &a, const RankedCand &b) {
        if (a.tier != b.tier)
            return a.tier < b.tier;
        if (a.sortPower != b.sortPower)
            return a.sortPower > b.sortPower;
        return a.origIdx < b.origIdx;
    });

    int32_t randomTargetSame = 0;
    ReadValField<int32_t>(abilityObj, "randomTargetSame", randomTargetSame);

    std::vector<Il2CppObject *> finalOrder;
    finalOrder.reserve(resCount);
    if (randomTargetSame != 0)
    {
        for (int i = 0; i < resCount; ++i)
            finalOrder.push_back(ranked[0].gc);
    }
    else
    {
        auto containsPtr = [](const std::vector<Il2CppObject *> &vec, Il2CppObject *p) {
            for (auto *x : vec)
                if (x == p)
                    return true;
            return false;
        };
        for (const auto &rc : ranked)
        {
            if (static_cast<int>(finalOrder.size()) >= resCount)
                break;
            if (!containsPtr(finalOrder, rc.gc))
                finalOrder.push_back(rc.gc);
        }
    }

    int writeN = std::min(resCount, static_cast<int>(finalOrder.size()));
    int32_t markCap = writeN;
    if (auto *at = ReadObjField(abilityObj, "abilityTarget"))
    {
        int32_t tc = 0;
        if (ReadValField<int32_t>(at, "targetCount", tc) && tc > 0)
            markCap = std::min(writeN, tc);
    }
    for (int i = 0; i < writeN; ++i)
    {
        ListSetItem(resObj, i, finalOrder[i]);
        if (!isPreview && i < markCap)
        {
            if (kind == AbilityBiasKind::Lock && finalOrder[i])
                MarkRecentlyTargetedForLock(reinterpret_cast<uintptr_t>(finalOrder[i]), reinterpret_cast<uintptr_t>(abilityObj));
            else if (isMyDebuff && finalOrder[i] && oppPlay.count(reinterpret_cast<uintptr_t>(finalOrder[i])))
                MarkRecentlyTargetedForDebuff(reinterpret_cast<uintptr_t>(finalOrder[i]), reinterpret_cast<uintptr_t>(abilityObj));
        }
    }
    if (kind == AbilityBiasKind::Lock && writeN > 0)
    {
        std::string candLog;
        for (size_t i = 0; i < ranked.size() && i < 6; ++i)
        {
            std::string cname = "?";
            if (auto *cm = ReadObjField(ranked[i].gc, "cardModel"))
                cname = ReadStrField(cm, "<name>k__BackingField");
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s(t=%d,p=%d,lk=%d) ",
                          cname.c_str(), ranked[i].tier, ranked[i].sortPower,
                          IsCardLockedSafe(ranked[i].gc) ? 1 : 0);
            candLog += buf;
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "SmartBiasLock: res=%d ranked=[%s]", writeN, candLog.c_str());
    }
    else if (isMyDebuff && writeN > 0)
    {
        std::string casterName = "?";
        if (casterAgent)
        {
            if (auto *ccm = ReadObjField(casterAgent, "cardModel"))
                casterName = ReadStrField(ccm, "<name>k__BackingField");
        }
        int32_t revVal = 0;
        ReadValField<int32_t>(abilityObj, "randomReveal", revVal);
        std::string candLog;
        for (size_t i = 0; i < ranked.size() && i < 6; ++i)
        {
            std::string cname = "?";
            if (auto *cm = ReadObjField(ranked[i].gc, "cardModel"))
                cname = ReadStrField(cm, "<name>k__BackingField");
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s(t=%d,p=%d) ",
                          cname.c_str(), ranked[i].tier, ranked[i].sortPower);
            candLog += buf;
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                            "SmartBiasDebuff: caster=%s prev=%d rev=%d shini=%d hasShini=%d res=%d ranked=[%s]",
                            casterName.c_str(), isPreview ? 1 : 0, revVal,
                            isShinigamiCaster ? 1 : 0, hasShinigamiInMyPlay ? 1 : 0,
                            writeN, candLog.c_str());
    }
    return writeN > 0;
}

static thread_local bool tRandomSelectionApplied = false;
static std::mutex gFinalClearMtx;
static std::unordered_set<uintptr_t> gFinalClearedAbilities;

static uint8_t (*orig_EstablishAbilityTargets)(void *self, void *gameAgent, int32_t currentTrigger, const MethodInfo *method) = nullptr;
static uint8_t Hook_EstablishAbilityTargets(void *self, void *gameAgent, int32_t currentTrigger, const MethodInfo *method)
{
    if (gCfg.enableSmartBias.load(std::memory_order_acquire) && self && gameAgent && currentTrigger == 0)
    {
        auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
        auto *agentObj = reinterpret_cast<Il2CppObject *>(gameAgent);
        Il2CppObject *gm = ReadObjField(selfObj, "gameMaster");
        if (!gm)
            gm = FindLiveGameMasterOnMain();
        Il2CppObject *mpv = gm ? ReadObjField(gm, "myPlayerValues") : nullptr;
        if (mpv && selfObj == mpv)
        {
            auto *abilities = ReadObjField(agentObj, "abilities");
            auto *resolveDict = ReadObjField(agentObj, "abilityResolveStates");
            if (abilities && resolveDict)
            {
                int n = ListGetCount(abilities);
                for (int i = 0; i < n && i < 16; ++i)
                {
                    auto *ab = ListGetItem(abilities, i);
                    if (!ab)
                        continue;
                    int32_t trig = -1;
                    ReadValField<int32_t>(ab, "abilityTrigger", trig);
                    if (trig != 0)
                        continue;
                    auto *at = ReadObjField(ab, "abilityTarget");
                    bool isRand = false;
                    if (at)
                        ReadValField<bool>(at, "random", isRand);
                    int32_t rev = 0;
                    ReadValField<int32_t>(ab, "randomReveal", rev);
                    if (!isRand && rev == 0)
                        continue;

                    void *abArgs[1] = {ab};
                    bool notFinal = false;
                    if (auto *r = InvokeMethod(selfObj, "OnPlayAbilityNotFinal", abArgs, 1))
                        notFinal = (Il2cpp::GetUnboxedValue<uint8_t>(r) != 0);

                    bool hasState = false;
                    if (auto *r = InvokeMethod(resolveDict, "ContainsKey", abArgs, 1))
                        hasState = (Il2cpp::GetUnboxedValue<uint8_t>(r) != 0);

                    uintptr_t key = reinterpret_cast<uintptr_t>(gameAgent) ^ (reinterpret_cast<uintptr_t>(ab) * 1315423911ULL);
                    if (notFinal)
                    {
                        {
                            std::lock_guard<std::mutex> lock(gFinalClearMtx);
                            gFinalClearedAbilities.erase(key);
                        }
                        if (hasState && rev != 0)
                        {
                            InvokeMethod(agentObj, "RemoveOnPlayEffectsForAbility", abArgs, 1);
                            if (auto *r2 = InvokeMethod(resolveDict, "ContainsKey", abArgs, 1))
                            {
                                if (Il2cpp::GetUnboxedValue<uint8_t>(r2) != 0)
                                    InvokeMethod(resolveDict, "Remove", abArgs, 1);
                            }
                        }
                    }
                    else
                    {
                        bool firstFinal = false;
                        {
                            std::lock_guard<std::mutex> lock(gFinalClearMtx);
                            if (gFinalClearedAbilities.size() > 512)
                                gFinalClearedAbilities.clear();
                            firstFinal = gFinalClearedAbilities.insert(key).second;
                        }
                        if (firstFinal && hasState)
                        {
                            InvokeMethod(agentObj, "RemoveOnPlayEffectsForAbility", abArgs, 1);
                            if (auto *r2 = InvokeMethod(resolveDict, "ContainsKey", abArgs, 1))
                            {
                                if (Il2cpp::GetUnboxedValue<uint8_t>(r2) != 0)
                                    InvokeMethod(resolveDict, "Remove", abArgs, 1);
                            }
                            __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                                "SmartBiasReset: cleared stale preview resolveState for random/randomReveal ability (rev=%d)",
                                                rev);
                        }
                    }
                }
            }
        }
    }
    return orig_EstablishAbilityTargets ? orig_EstablishAbilityTargets(self, gameAgent, currentTrigger, method) : 0;
}

static void *(*orig_PerformRandomSelection)(void *self, void *gameCards, void *gameAgent, void *ability, uint8_t skipUnknown, const MethodInfo *method) = nullptr;
static void *Hook_PerformRandomSelection(void *self, void *gameCards, void *gameAgent, void *ability, uint8_t skipUnknown, const MethodInfo *method)
{
    void *resList = orig_PerformRandomSelection ? orig_PerformRandomSelection(self, gameCards, gameAgent, ability, skipUnknown, method) : nullptr;
    if (!resList || !gameCards || !gameAgent || !ability)
        return resList;
    if (!gCfg.enableSmartBias.load(std::memory_order_acquire))
        return resList;

    auto *resObj = reinterpret_cast<Il2CppObject *>(resList);
    if (ListGetCount(resObj) <= 0)
        return resList;

    auto *candObj = reinterpret_cast<Il2CppObject *>(gameCards);
    int candCount = ListGetCount(candObj);
    if (candCount <= 0)
        return resList;

    std::vector<Il2CppObject *> allCands;
    allCands.reserve(candCount);
    for (int i = 0; i < candCount; ++i)
    {
        if (auto *gc = ListGetItem(candObj, i))
            allCands.push_back(gc);
    }

    if (ApplySmartBiasRanking(reinterpret_cast<Il2CppObject *>(self), reinterpret_cast<Il2CppObject *>(gameAgent), reinterpret_cast<Il2CppObject *>(ability), allCands, resObj, skipUnknown != 0))
        tRandomSelectionApplied = true;
    return resList;
}

static void *(*orig_TargetGameCards)(void *self, void *gameAgent, void *ability, void *abilityTarget, uint8_t overrideSkipUnknown, const MethodInfo *method) = nullptr;
static void *Hook_TargetGameCards(void *self, void *gameAgent, void *ability, void *abilityTarget, uint8_t overrideSkipUnknown, const MethodInfo *method)
{
    tRandomSelectionApplied = false;
    void *resList = orig_TargetGameCards ? orig_TargetGameCards(self, gameAgent, ability, abilityTarget, overrideSkipUnknown, method) : nullptr;
    if (!resList || !self || !gameAgent || !ability || !abilityTarget)
        return resList;
    if (!gCfg.enableSmartBias.load(std::memory_order_acquire))
        return resList;
    if (tRandomSelectionApplied)
        return resList;

    auto *atObj = reinterpret_cast<Il2CppObject *>(abilityTarget);
    int32_t targetType = -1;
    ReadValField<int32_t>(atObj, "targetType", targetType);
    // 0=PLAYER, 1=OPPONENT, 2=BOTH, 3=THIS_CARD, 12=ADJACENT_CARDS, 13=OPPOSITE_CARD are non-random / positional
    if ((targetType >= 0 && targetType <= 3) || targetType == 12 || targetType == 13)
        return resList;

    // Conditional, rarity-filtered, or criteria-filtered abilities stay strictly handled by Hook_PerformRandomSelection
    int32_t targetCondition = 0;
    ReadValField<int32_t>(atObj, "targetCondition", targetCondition);
    if (targetCondition != 0)
        return resList;
    if (auto *trObj = ReadObjField(atObj, "targetRarity"))
    {
        bool isDef = true;
        if (auto *resDef = InvokeMethod(trObj, "IsDefault", nullptr, 0))
            isDef = (Il2cpp::GetUnboxedValue<uint8_t>(resDef) != 0);
        if (!isDef)
            return resList;
    }
    if (auto *resHasCrit = InvokeMethod(atObj, "HasCriteria", nullptr, 0))
    {
        if (Il2cpp::GetUnboxedValue<uint8_t>(resHasCrit) != 0)
            return resList;
    }

    auto *resObj = reinterpret_cast<Il2CppObject *>(resList);
    int resCount = ListGetCount(resObj);
    if (resCount <= 0)
        return resList;

    bool isRandom = false;
    int32_t targetCount = 0;
    ReadValField<bool>(atObj, "random", isRandom);
    ReadValField<int32_t>(atObj, "targetCount", targetCount);

    auto *casterPv = reinterpret_cast<Il2CppObject *>(self);
    Il2CppObject *gm = ReadObjField(casterPv, "gameMaster");
    if (!gm)
        gm = FindLiveGameMasterOnMain();
    if (!gm)
        return resList;
    auto *mpv = ReadObjField(gm, "myPlayerValues");
    auto *opv = ReadObjField(gm, "opponentPlayerValues");
    if (casterPv != mpv && casterPv != opv)
        return resList;
    Il2CppObject *otherPv = (casterPv == mpv) ? opv : mpv;

    bool excludeSelf = false;
    ReadValField<bool>(atObj, "excludeSelf", excludeSelf);

    std::vector<Il2CppObject *> validPool;
    auto appendZone = [&](Il2CppObject *pv, const char *mName) {
        if (!pv || !UnityObjectAlive(pv))
            return;
        if (auto *lst = InvokeMethod(pv, mName, nullptr, 0))
        {
            int n = ListGetCount(lst);
            for (int i = 0; i < n && i < 64; ++i)
            {
                if (auto *gc = ListGetItem(lst, i))
                {
                    if (excludeSelf && gc == reinterpret_cast<Il2CppObject *>(gameAgent))
                        continue;
                    validPool.push_back(gc);
                }
            }
        }
    };

    int32_t abTrig = 0;
    ReadValField<int32_t>(reinterpret_cast<Il2CppObject *>(ability), "abilityTrigger", abTrig);
    bool includeInPlayForHandTarget = (abTrig != 1); // Non-recycle hand targets query CardsNotInDeck() (CardsInPlay + CardsInHand)

    // Always resolve PLAYER_* relative to casterPv (self) and OPPONENT_* relative to otherPv
    // so opponent-cast abilities (e.g. Pyramid) stay strictly on their legal target side,
    // and only BOTH_* / EITHER_* pools span both players.
    switch (targetType)
    {
    case 4:  // PLAYER_HAND
    case 8:  // RANDOM_PLAYER_CARD_IN_HAND
        if (includeInPlayForHandTarget)
            appendZone(casterPv, "CardsInPlay");
        appendZone(casterPv, "CardsInHand");
        break;
    case 5:  // OPPONENT_HAND
    case 9:  // RANDOM_OPPONENT_CARD_IN_HAND
        if (includeInPlayForHandTarget)
            appendZone(otherPv, "CardsInPlay");
        appendZone(otherPv, "CardsInHand");
        break;
    case 6:  // BOTH_HANDS
    case 7:  // RANDOM_CARD_IN_EITHER_HAND
        if (includeInPlayForHandTarget)
            appendZone(otherPv, "CardsInPlay");
        appendZone(otherPv, "CardsInHand");
        if (includeInPlayForHandTarget)
            appendZone(casterPv, "CardsInPlay");
        appendZone(casterPv, "CardsInHand");
        break;
    case 10: // PLAYER_ALL_CARDS
        appendZone(casterPv, "CardsInPlay");
        appendZone(casterPv, "CardsInHand");
        appendZone(casterPv, "CardsInDeck");
        break;
    case 11: // OPPONENT_ALL_CARDS
        appendZone(otherPv, "CardsInPlay");
        appendZone(otherPv, "CardsInHand");
        appendZone(otherPv, "CardsInDeck");
        break;
    case 14: // PLAYER_PLAYED
    case 21: // PLAYER_IN_PLAY
        appendZone(casterPv, "CardsInPlay");
        break;
    case 15: // OPPONENT_PLAYED
    case 22: // OPPONENT_IN_PLAY
        appendZone(otherPv, "CardsInPlay");
        break;
    case 16: // BOTH_PLAYED
    case 23: // BOTH_IN_PLAY
        appendZone(otherPv, "CardsInPlay");
        appendZone(casterPv, "CardsInPlay");
        break;
    case 17: // BOTH_ALL_CARDS
        appendZone(otherPv, "CardsInPlay");
        appendZone(otherPv, "CardsInHand");
        appendZone(otherPv, "CardsInDeck");
        appendZone(casterPv, "CardsInPlay");
        appendZone(casterPv, "CardsInHand");
        appendZone(casterPv, "CardsInDeck");
        break;
    case 18: // PLAYER_DECK
        appendZone(casterPv, "CardsInDeck");
        break;
    case 19: // OPPONENT_DECK
        appendZone(otherPv, "CardsInDeck");
        break;
    case 20: // BOTH_DECKS
        appendZone(otherPv, "CardsInDeck");
        appendZone(casterPv, "CardsInDeck");
        break;
    default:
        break;
    }

    if (validPool.empty())
        return resList;

    bool isSingleOrRandom = (targetType == 7 || targetType == 8 || targetType == 9 || isRandom ||
                             (targetCount > 0 && resCount < static_cast<int>(validPool.size())));

    if (isSingleOrRandom)
    {
        bool isPreview = false;
        if (overrideSkipUnknown == 0)
        {
            void *abArgs[1] = {ability};
            if (auto *resNf = InvokeMethod(casterPv, "OnPlayAbilityNotFinal", abArgs, 1))
                isPreview = (Il2cpp::GetUnboxedValue<uint8_t>(resNf) != 0);
        }
        ApplySmartBiasRanking(casterPv, reinterpret_cast<Il2CppObject *>(gameAgent), reinterpret_cast<Il2CppObject *>(ability), validPool, resObj, isPreview);
    }

    return resList;
}

void InstallTargetPickerHook()
{
    static bool installed = false;
    if (installed)
        return;
    auto *pvCls = FindClassSmart("PlayerValues", "Assembly-CSharp.dll");
    if (!pvCls)
        return;
    const MethodInfo *m = FindMethodNG(pvCls, "PerformRandomSelection", 4);
    if (m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_PerformRandomSelection), &tramp) == 0 && tramp)
        {
            orig_PerformRandomSelection = reinterpret_cast<decltype(orig_PerformRandomSelection)>(tramp);
            installed = true;
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked PlayerValues::PerformRandomSelection for Smart Bias");
        }
    }
    const MethodInfo *mTgt = FindMethodNG(pvCls, "TargetGameCards", 4);
    if (mTgt && mTgt->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(mTgt->methodPointer, reinterpret_cast<void *>(Hook_TargetGameCards), &tramp) == 0 && tramp)
        {
            orig_TargetGameCards = reinterpret_cast<decltype(orig_TargetGameCards)>(tramp);
            installed = true;
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked PlayerValues::TargetGameCards for Smart Bias");
        }
    }
    const MethodInfo *mEst = FindMethodNG(pvCls, "EstablishAbilityTargets", 2);
    if (mEst && mEst->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(mEst->methodPointer, reinterpret_cast<void *>(Hook_EstablishAbilityTargets), &tramp) == 0 && tramp)
        {
            orig_EstablishAbilityTargets = reinterpret_cast<decltype(orig_EstablishAbilityTargets)>(tramp);
            installed = true;
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked PlayerValues::EstablishAbilityTargets for Smart Bias");
        }
    }
}

// ============================================================
// Starting Hand + Next-Turn Draw Order Picker (PlayerValues::DrawCards)
// ============================================================
struct StartDeckCardInfo
{
    std::string code;
    std::string name;
    std::string acquireType;
    int32_t rarity = 0;
    int32_t power = 0;
    int32_t energy = 0;
};

struct StartDeckSnapshot
{
    std::string deckKey;
    std::string deckName;
    std::vector<StartDeckCardInfo> cards;
};

std::mutex gStartDeckMtx;
StartDeckSnapshot gStartDeckSnap;
auto gLastStartDeckPoll = std::chrono::steady_clock::time_point{};

static Il2CppObject *ResolveActiveVTDeckOnMain()
{
    // 1) Prefer live DeckSceneController.selectedDeck so switching decks updates immediately
    if (auto *dscCls = FindClassSmart("DeckSceneController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(dscCls, 4);
        for (const auto &sp : snap.objects)
        {
            Il2CppObject *dsc = sp.get();
            if (!dsc || !UnityObjectAlive(dsc))
                continue;
            if (auto *sel = ReadObjField(dsc, "selectedDeck"))
                return sel;
        }
    }
    // 2) Fallback to Customer.deck
    extern Il2CppObject *GetCustomerInstanceOnMain();
    auto *cust = GetCustomerInstanceOnMain();
    if (!cust || !UnityObjectAlive(cust))
        return nullptr;
    return ReadObjField(cust, "deck");
}

static std::string ExtractVTDeckKey(Il2CppObject *vtDeck)
{
    if (!vtDeck)
        return {};
    std::string k = ReadStrField(vtDeck, "key");
    if (!k.empty())
        return k;
    return ReadStrField(vtDeck, "name");
}

void RefreshStartDeckSnapshotOnMain()
{
    auto now = std::chrono::steady_clock::now();
    if (gLastStartDeckPoll.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastStartDeckPoll).count() < 250)
        return;
    gLastStartDeckPoll = now;

    Il2CppObject *vtDeck = ResolveActiveVTDeckOnMain();
    if (!vtDeck)
        return;

    StartDeckSnapshot next;
    next.deckKey = ExtractVTDeckKey(vtDeck);
    next.deckName = ReadStrField(vtDeck, "name");
    if (auto *models = InvokeMethod(vtDeck, "DeckCardModels", nullptr, 0))
    {
        int n = ListGetCount(models);
        std::unordered_set<std::string> seenCodes;
        for (int i = 0; i < n && i < 32; ++i)
        {
            auto *cm = ListGetItem(models, i);
            if (!cm)
                continue;
            StartDeckCardInfo info;
            info.code = ReadStrField(cm, "<code>k__BackingField");
            info.name = ReadStrField(cm, "<name>k__BackingField");
            info.acquireType = ReadStrField(cm, "<acquireType>k__BackingField");
            ReadValField<int32_t>(cm, "<rarity>k__BackingField", info.rarity);
            ReadValField<int32_t>(cm, "<power>k__BackingField", info.power);
            ReadValField<int32_t>(cm, "<energy>k__BackingField", info.energy);
            if (!info.code.empty() && !info.name.empty() && seenCodes.insert(info.code).second)
                next.cards.push_back(std::move(info));
        }
        std::sort(next.cards.begin(), next.cards.end(), [](const StartDeckCardInfo &a, const StartDeckCardInfo &b) {
            if (a.rarity != b.rarity)
                return a.rarity > b.rarity;
            return a.name < b.name;
        });
    }

    std::lock_guard<std::mutex> lock(gStartDeckMtx);
    gStartDeckSnap = std::move(next);
}

std::mutex gDrawMtx;
std::vector<std::string> gDrawPriorityCodes;
std::unordered_map<std::string, std::vector<std::string>> gStartingHandByDeck;
bool gDrawPopupOpen = false;

std::unordered_map<std::string, std::vector<std::string>> GetStartingHandMapCopy()
{
    std::lock_guard<std::mutex> lock(gDrawMtx);
    return gStartingHandByDeck;
}

void SetStartingHandMap(std::unordered_map<std::string, std::vector<std::string>> m)
{
    std::lock_guard<std::mutex> lock(gDrawMtx);
    gStartingHandByDeck = std::move(m);
}

bool IsStartingHand(const std::string &deckKey, const std::string &code, int *outRank = nullptr)
{
    if (deckKey.empty() || code.empty())
        return false;
    std::lock_guard<std::mutex> lock(gDrawMtx);
    auto it = gStartingHandByDeck.find(deckKey);
    if (it == gStartingHandByDeck.end())
        return false;
    const auto &vec = it->second;
    for (size_t i = 0; i < vec.size(); ++i)
    {
        if (vec[i] == code)
        {
            if (outRank)
                *outRank = static_cast<int>(i) + 1;
            return true;
        }
    }
    return false;
}

size_t GetStartingHandCount(const std::string &deckKey)
{
    if (deckKey.empty())
        return 0;
    std::lock_guard<std::mutex> lock(gDrawMtx);
    auto it = gStartingHandByDeck.find(deckKey);
    return (it == gStartingHandByDeck.end()) ? 0 : it->second.size();
}

void ToggleStartingHand(const std::string &deckKey, const std::string &code)
{
    if (deckKey.empty() || code.empty())
        return;
    bool added = false;
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        auto &vec = gStartingHandByDeck[deckKey];
        auto it = std::find(vec.begin(), vec.end(), code);
        if (it != vec.end())
            vec.erase(it);
        else if (vec.size() < 18)
        {
            vec.push_back(code);
            added = true;
        }
        if (vec.empty())
            gStartingHandByDeck.erase(deckKey);
    }
    if (added && !gCfg.enableStartingHand.load())
        gCfg.enableStartingHand.store(true);
    SaveConfig();
}

void AutoFillStartingHand(const std::string &deckKey, const std::vector<StartDeckCardInfo> &cards)
{
    if (deckKey.empty() || cards.empty())
        return;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        auto &vec = gStartingHandByDeck[deckKey];
        for (const auto &c : cards)
        {
            if (vec.size() >= 18)
                break;
            if (!c.code.empty() && std::find(vec.begin(), vec.end(), c.code) == vec.end())
            {
                vec.push_back(c.code);
                changed = true;
            }
        }
        if (vec.empty())
            gStartingHandByDeck.erase(deckKey);
    }
    if (changed && !gCfg.enableStartingHand.load())
        gCfg.enableStartingHand.store(true);
    if (changed)
        SaveConfig();
}

std::vector<std::string> GetStartingHandCopyForDeck(const std::string &deckKey)
{
    if (deckKey.empty())
        return {};
    std::lock_guard<std::mutex> lock(gDrawMtx);
    auto it = gStartingHandByDeck.find(deckKey);
    return (it == gStartingHandByDeck.end()) ? std::vector<std::string>{} : it->second;
}

void MoveStartingHand(const std::string &deckKey, const std::string &code, int delta)
{
    if (deckKey.empty() || code.empty() || delta == 0)
        return;
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        auto mapIt = gStartingHandByDeck.find(deckKey);
        if (mapIt == gStartingHandByDeck.end())
            return;
        auto &vec = mapIt->second;
        auto it = std::find(vec.begin(), vec.end(), code);
        if (it == vec.end())
            return;
        size_t idx = static_cast<size_t>(it - vec.begin());
        int newIdx = static_cast<int>(idx) + delta;
        if (newIdx < 0 || newIdx >= static_cast<int>(vec.size()))
            return;
        std::swap(vec[idx], vec[static_cast<size_t>(newIdx)]);
    }
    SaveConfig();
}

void ClearStartingHand(const std::string &deckKey)
{
    if (deckKey.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        gStartingHandByDeck.erase(deckKey);
    }
    SaveConfig();
}

bool IsDrawPriority(const std::string &code, int *outRank = nullptr)
{
    if (code.empty())
        return false;
    std::lock_guard<std::mutex> lock(gDrawMtx);
    for (size_t i = 0; i < gDrawPriorityCodes.size(); ++i)
    {
        if (gDrawPriorityCodes[i] == code)
        {
            if (outRank)
                *outRank = static_cast<int>(i) + 1;
            return true;
        }
    }
    return false;
}

size_t GetDrawPriorityCount()
{
    std::lock_guard<std::mutex> lock(gDrawMtx);
    return gDrawPriorityCodes.size();
}

void ToggleDrawPriority(const std::string &code)
{
    if (code.empty())
        return;
    bool added = false;
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        auto it = std::find(gDrawPriorityCodes.begin(), gDrawPriorityCodes.end(), code);
        if (it != gDrawPriorityCodes.end())
            gDrawPriorityCodes.erase(it);
        else
        {
            gDrawPriorityCodes.push_back(code);
            added = true;
        }
    }
    if (added && !gCfg.enableDrawOrder.load())
    {
        gCfg.enableDrawOrder.store(true);
        SaveConfig();
    }
}

void MoveDrawPriority(const std::string &code, int delta)
{
    if (code.empty() || delta == 0)
        return;
    std::lock_guard<std::mutex> lock(gDrawMtx);
    auto it = std::find(gDrawPriorityCodes.begin(), gDrawPriorityCodes.end(), code);
    if (it == gDrawPriorityCodes.end())
        return;
    size_t idx = static_cast<size_t>(it - gDrawPriorityCodes.begin());
    int newIdx = static_cast<int>(idx) + delta;
    if (newIdx < 0 || newIdx >= static_cast<int>(gDrawPriorityCodes.size()))
        return;
    std::swap(gDrawPriorityCodes[idx], gDrawPriorityCodes[static_cast<size_t>(newIdx)]);
}

void ClearDrawPriority()
{
    std::lock_guard<std::mutex> lock(gDrawMtx);
    gDrawPriorityCodes.clear();
}

static uintptr_t gStartHandAppliedGm = 0;

static void (*orig_DrawCards)(void *self, int32_t cards, const MethodInfo *method) = nullptr;
static void Hook_DrawCards(void *self, int32_t cards, const MethodInfo *method)
{
    std::vector<std::string> drawnPriority;
    if (self && cards > 0)
    {
        auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
        Il2CppObject *gm = ReadObjField(selfObj, "gameMaster");
        if (!gm)
            gm = FindLiveGameMasterOnMain();
        Il2CppObject *mpv = gm ? ReadObjField(gm, "myPlayerValues") : nullptr;
        if (mpv && reinterpret_cast<void *>(mpv) == self)
        {
            uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);
            bool isOpeningDraw = (cards >= 4 && gmPtr != gStartHandAppliedGm);
            if (isOpeningDraw)
                gStartHandAppliedGm = gmPtr;

            bool shEnabled = gCfg.enableStartingHand.load(std::memory_order_acquire);
            bool doEnabled = gCfg.enableDrawOrder.load(std::memory_order_acquire);
            std::vector<std::string> wantedList;
            bool consumingNextTurnPrio = false;
            if (isOpeningDraw && shEnabled)
            {
                std::string activeKey = ExtractVTDeckKey(ResolveActiveVTDeckOnMain());
                if (activeKey.empty())
                {
                    std::lock_guard<std::mutex> lock(gStartDeckMtx);
                    activeKey = gStartDeckSnap.deckKey;
                }
                if (!activeKey.empty())
                {
                    std::lock_guard<std::mutex> lock(gDrawMtx);
                    auto it = gStartingHandByDeck.find(activeKey);
                    if (it != gStartingHandByDeck.end())
                        wantedList = it->second;
                }
            }
            else if (!isOpeningDraw && doEnabled)
            {
                std::lock_guard<std::mutex> lock(gDrawMtx);
                wantedList = gDrawPriorityCodes;
                consumingNextTurnPrio = true;
            }

            size_t matchedCount = 0;
            std::string topSummary;
            if (!wantedList.empty())
            {
                if (auto *deckList = ReadObjField(mpv, "deckList"))
                {
                    int n = ListGetCount(deckList);
                    if (n > 1)
                    {
                        std::vector<Il2CppObject *> origObjs;
                        std::vector<std::string> origCodes;
                        origObjs.reserve(n);
                        origCodes.reserve(n);
                        for (int i = 0; i < n; ++i)
                        {
                            auto *sObj = ListGetItem(deckList, i);
                            origObjs.push_back(sObj);
                            origCodes.push_back(sObj ? reinterpret_cast<Il2CppString *>(sObj)->to_string() : std::string{});
                        }

                        std::vector<bool> used(n, false);
                        std::vector<Il2CppObject *> reordered;
                        reordered.reserve(n);
                        std::unordered_set<std::string> dedupWant;

                        for (const auto &wantCode : wantedList)
                        {
                            if (!dedupWant.insert(wantCode).second)
                                continue;
                            for (int i = 0; i < n; ++i)
                            {
                                if (!used[i] && origCodes[i] == wantCode)
                                {
                                    used[i] = true;
                                    reordered.push_back(origObjs[i]);
                                    ++matchedCount;
                                    if (static_cast<int32_t>(reordered.size()) <= cards)
                                    {
                                        if (!topSummary.empty())
                                            topSummary += ",";
                                        topSummary += wantCode;
                                    }
                                    if (consumingNextTurnPrio && static_cast<int32_t>(reordered.size()) <= cards)
                                        drawnPriority.push_back(wantCode);
                                    break;
                                }
                            }
                        }
                        for (int i = 0; i < n; ++i)
                        {
                            if (!used[i])
                                reordered.push_back(origObjs[i]);
                        }
                        if (static_cast<int>(reordered.size()) == n)
                        {
                            for (int i = 0; i < n; ++i)
                                ListSetItem(deckList, i, reordered[i]);
                        }
                    }
                }
            }
            __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                "DrawCards: cards=%d opening=%d doOn=%d shOn=%d want=%zu matched=%zu top=[%s]",
                                cards, isOpeningDraw ? 1 : 0, doEnabled ? 1 : 0, shEnabled ? 1 : 0,
                                wantedList.size(), matchedCount, topSummary.c_str());
        }
    }

    if (orig_DrawCards)
        orig_DrawCards(self, cards, method);

    if (!drawnPriority.empty())
    {
        std::lock_guard<std::mutex> lock(gDrawMtx);
        for (const auto &dc : drawnPriority)
        {
            auto it = std::find(gDrawPriorityCodes.begin(), gDrawPriorityCodes.end(), dc);
            if (it != gDrawPriorityCodes.end())
                gDrawPriorityCodes.erase(it);
        }
    }
}

void InstallDrawOrderHook()
{
    static bool installed = false;
    if (installed)
        return;
    auto *pvCls = FindClassSmart("PlayerValues", "Assembly-CSharp.dll");
    if (!pvCls)
        return;
    const MethodInfo *m = FindMethodNG(pvCls, "DrawCards", 1);
    if (m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_DrawCards), &tramp) == 0 && tramp)
        {
            orig_DrawCards = reinterpret_cast<decltype(orig_DrawCards)>(tramp);
            installed = true;
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked PlayerValues::DrawCards for Next-Turn Draw Order");
        }
    }
}

// ============================================================
// Photon WSS:443 Transport Override (Bypass Blocked UDP/19093)
// ============================================================
namespace
{
uint8_t (*orig_PnConnectUsingSettings)(const MethodInfo *method) = nullptr;
uint8_t (*orig_LbcConnectUsingSettings)(void *self, void *appSettings, const MethodInfo *method) = nullptr;
uint8_t (*orig_PhotonPeerConnect4)(void *self, void *serverAddress, void *proxyServerAddress, void *appId, void *customToken, const MethodInfo *method) = nullptr;

void ForceAppSettingsWss443(Il2CppObject *appSettings)
{
    if (!appSettings)
        return;
    if (!WriteValField<uint8_t>(appSettings, "Protocol", 5))
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(appSettings) + 0x68) = 5;
    if (!WriteValField<int32_t>(appSettings, "Port", 443))
        *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(appSettings) + 0x58) = 443;
    if (!WriteValField<uint8_t>(appSettings, "EnableProtocolFallback", 0))
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(appSettings) + 0x69) = 0;
}

void ForceLbcPortOverrides443(void *lbcPtr)
{
    if (!lbcPtr)
        return;
    // Verified in PhotonNetwork::set_ServerPortOverrides (0x04472cf8..0x04472d00):
    // +0x62 NameServerPort, +0x64 MasterServerPort, +0x66 GameServerPort
    auto raw = reinterpret_cast<uintptr_t>(lbcPtr);
    *reinterpret_cast<uint16_t *>(raw + 0x62) = 443;
    *reinterpret_cast<uint16_t *>(raw + 0x64) = 443;
    *reinterpret_cast<uint16_t *>(raw + 0x66) = 443;
}

std::string RewritePhotonAddressToWss443(const std::string &in)
{
    if (in.empty())
        return in;
    std::string out = in;
    if (out.rfind("ws://", 0) == 0)
        out.replace(0, 5, "wss://");
    static const char *kBlockedPorts[] = {
        ":19090", ":19091", ":19092", ":19093",
        ":9090",  ":9091",  ":9092",  ":9093",
        ":4530",  ":4531",  ":4532",  ":4533",
        ":5055",  ":5056",  ":5057",  ":5058",
        ":27000", ":27001", ":27002", ":27003"
    };
    for (const char *bp : kBlockedPorts)
    {
        size_t pos = out.find(bp);
        if (pos != std::string::npos)
        {
            size_t after = pos + std::strlen(bp);
            if (after == out.size() || out[after] == '/' || out[after] == '?')
            {
                out.replace(pos, std::strlen(bp), ":443");
                break;
            }
        }
    }
    if (out.find("://") == std::string::npos)
        out = "wss://" + out;
    return out;
}
} // namespace

static uint8_t Hook_PnConnectUsingSettings(const MethodInfo *method)
{
    if (auto *pn = FindClassSmart("Photon.Pun.PhotonNetwork", "PhotonUnityNetworking.dll"))
    {
        if (auto *mPss = FindMethodNG(pn, "get_PhotonServerSettings", 0))
        {
            Il2CppException *exc = nullptr;
            if (auto *pss = Il2cpp::RuntimeInvoke(mPss, nullptr, nullptr, &exc); pss && !exc)
            {
                if (auto *app = ReadObjField(pss, "AppSettings"))
                    ForceAppSettingsWss443(app);
            }
        }
    }
    return orig_PnConnectUsingSettings ? orig_PnConnectUsingSettings(method) : 0;
}

static uint8_t Hook_LbcConnectUsingSettings(void *self, void *appSettings, const MethodInfo *method)
{
    ForceAppSettingsWss443(reinterpret_cast<Il2CppObject *>(appSettings));
    ForceLbcPortOverrides443(self);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "PhotonWss443: LBC::ConnectUsingSettings -> WSS:443 (overrides 443/443/443)");
    return orig_LbcConnectUsingSettings ? orig_LbcConnectUsingSettings(self, appSettings, method) : 0;
}

static uint8_t Hook_PhotonPeerConnect4(void *self, void *serverAddress, void *proxyServerAddress, void *appId, void *customToken, const MethodInfo *method)
{
    if (self)
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(self) + 0x8c) = 5; // TransportProtocol = WebSocketSecure
    void *newAddrObj = serverAddress;
    std::string origAddr = serverAddress ? reinterpret_cast<Il2CppString *>(serverAddress)->to_string() : std::string{};
    std::string rewritten = RewritePhotonAddressToWss443(origAddr);
    if (!rewritten.empty() && rewritten != origAddr)
    {
        if (auto *s = Il2cpp::NewString(rewritten.c_str()))
            newAddrObj = s;
    }
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "PhotonWss443: PhotonPeer::Connect orig='%s' use='%s'",
                        origAddr.c_str(), rewritten.c_str());
    return orig_PhotonPeerConnect4
        ? orig_PhotonPeerConnect4(self, newAddrObj, proxyServerAddress, appId, customToken, method)
        : 0;
}

void InstallPhotonWss443Hook()
{
    static bool installed = false;
    if (installed)
        return;
    int hooksOk = 0;

    if (auto *pnCls = FindClassSmart("Photon.Pun.PhotonNetwork", "PhotonUnityNetworking.dll"))
    {
        if (const MethodInfo *m = FindMethodNG(pnCls, "ConnectUsingSettings", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_PnConnectUsingSettings), &tramp) == 0 && tramp)
            {
                orig_PnConnectUsingSettings = reinterpret_cast<decltype(orig_PnConnectUsingSettings)>(tramp);
                ++hooksOk;
            }
        }
    }
    if (auto *lbcCls = FindClassSmart("Photon.Realtime.LoadBalancingClient", "PhotonRealtime.dll"))
    {
        if (const MethodInfo *m = FindMethodNG(lbcCls, "ConnectUsingSettings", 1); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LbcConnectUsingSettings), &tramp) == 0 && tramp)
            {
                orig_LbcConnectUsingSettings = reinterpret_cast<decltype(orig_LbcConnectUsingSettings)>(tramp);
                ++hooksOk;
            }
        }
    }
    if (auto *peerCls = FindClassSmart("ExitGames.Client.Photon.PhotonPeer", "Photon3Unity3D.dll"))
    {
        if (const MethodInfo *m = FindMethodNG(peerCls, "Connect", 4); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_PhotonPeerConnect4), &tramp) == 0 && tramp)
            {
                orig_PhotonPeerConnect4 = reinterpret_cast<decltype(orig_PhotonPeerConnect4)>(tramp);
                ++hooksOk;
            }
        }
    }
    if (hooksOk > 0)
    {
        installed = true;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Installed %d Photon WSS:443 override hooks", hooksOk);
    }
}

// ============================================================
// Friend Challenge Countdown 0s Fix (FriendChallengePopup)
// ============================================================
namespace
{
std::mutex gFcMtx;
std::atomic<bool> gFcHasActivePopup{false};
Il2CppObject *gFcPopup = nullptr;
bool gFcPendingRetry = false;
bool gFcOnCreatedFired = false;
int gFcRetryCount = 0;
int gFcCreateRoomTries = 0;
int16_t gFcLastErrCode = 0;
std::string gFcStatusLine;
auto gFcConnectAt = std::chrono::steady_clock::time_point{};
auto gFcLastRetryAt = std::chrono::steady_clock::time_point{};
auto gFcLastDiagAt = std::chrono::steady_clock::time_point{};

void (*orig_FriendChallengeConnect)(void *self, const MethodInfo *method) = nullptr;
void (*orig_FriendChallengeCreateRoom)(void *self, const MethodInfo *method) = nullptr;
void (*orig_FriendChallengeOnCreatedRoom)(void *self, const MethodInfo *method) = nullptr;
void (*orig_FriendChallengeOnCreateRoomFailed)(void *self, int16_t returnCode, void *message, const MethodInfo *method) = nullptr;
void (*orig_FriendChallengeClosePopup)(void *self, const MethodInfo *method) = nullptr;

Il2CppClass *GetPhotonNetworkClass()
{
    return FindClassSmart("Photon.Pun.PhotonNetwork", "PhotonUnityNetworking.dll");
}

bool PhotonGetInRoom()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "get_InRoom", 0) : nullptr;
    if (!m)
        return false;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
    return (res && !exc && Il2cpp::GetUnboxedValue<uint8_t>(res) != 0);
}

bool PhotonGetIsConnectedAndReady()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "get_IsConnectedAndReady", 0) : nullptr;
    if (!m)
        return false;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
    return (res && !exc && Il2cpp::GetUnboxedValue<uint8_t>(res) != 0);
}

uint8_t PhotonGetClientState()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "get_NetworkClientState", 0) : nullptr;
    if (!m)
        return 0;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
    if (!res || exc)
        return 0;
    const auto *raw = reinterpret_cast<const uint8_t *>(Il2cpp::GetUnboxedValue(res));
    return raw ? *raw : 0;
}

uint8_t PhotonGetServer()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "get_Server", 0) : nullptr;
    if (!m)
        return 255;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
    if (!res || exc)
        return 255;
    const auto *raw = reinterpret_cast<const uint8_t *>(Il2cpp::GetUnboxedValue(res));
    return raw ? *raw : 255;
}

void PhotonLeaveRoom(bool becomeInactive)
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "LeaveRoom", 1) : nullptr;
    if (!m)
        return;
    uint8_t arg = becomeInactive ? 1 : 0;
    void *args[1] = {&arg};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(m, nullptr, args, &exc);
}

void PhotonLeaveLobby()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "LeaveLobby", 0) : nullptr;
    if (!m)
        return;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
}

void PhotonConnectUsingSettings()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "ConnectUsingSettings", 0) : nullptr;
    if (!m)
        return;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
}

void PhotonDisconnect()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "Disconnect", 0) : nullptr;
    if (!m)
        return;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
}

void PhotonEnsureCallbackTarget(Il2CppObject *target)
{
    if (!target)
        return;
    auto *pn = GetPhotonNetworkClass();
    if (!pn)
        return;
    void *args[1] = {target};
    if (auto *mRem = FindMethodNG(pn, "RemoveCallbackTarget", 1))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mRem, nullptr, args, &exc);
    }
    if (auto *mAdd = FindMethodNG(pn, "AddCallbackTarget", 1))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mAdd, nullptr, args, &exc);
    }
}

void ClearTrackedFriendChallengeLocked()
{
    gFcPopup = nullptr;
    gFcPendingRetry = false;
    gFcOnCreatedFired = false;
    gFcRetryCount = 0;
    gFcCreateRoomTries = 0;
    gFcLastErrCode = 0;
    gFcStatusLine.clear();
    gFcHasActivePopup.store(false, std::memory_order_release);
}
} // namespace

static void Hook_FriendChallengeConnect(void *self, const MethodInfo *method)
{
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        gFcPopup = reinterpret_cast<Il2CppObject *>(self);
        gFcPendingRetry = false;
        gFcOnCreatedFired = false;
        gFcRetryCount = 0;
        gFcCreateRoomTries = 0;
        gFcLastErrCode = 0;
        gFcStatusLine.clear();
        gFcConnectAt = now;
        gFcLastRetryAt = now;
        gFcLastDiagAt = std::chrono::steady_clock::time_point{};
        gFcHasActivePopup.store(self != nullptr, std::memory_order_release);
    }
    if (PhotonGetInRoom())
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge::Connect while InRoom -> LeaveRoom first");
        PhotonLeaveRoom(false);
    }
    if (orig_FriendChallengeConnect)
        orig_FriendChallengeConnect(self, method);
}

static void Hook_FriendChallengeCreateRoom(void *self, const MethodInfo *method)
{
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        gFcPopup = reinterpret_cast<Il2CppObject *>(self);
        gFcLastRetryAt = now;
        gFcHasActivePopup.store(self != nullptr, std::memory_order_release);
    }
    if (PhotonGetInRoom())
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge::CreateRoom while InRoom -> LeaveRoom & queue retry");
        PhotonLeaveRoom(false);
        std::lock_guard<std::mutex> lock(gFcMtx);
        gFcPendingRetry = true;
        return;
    }
    uint8_t state = PhotonGetClientState();
    uint8_t server = PhotonGetServer();
    if (state == 3 || server != 0) // JoiningLobby or non-MasterServer causes silent CreateRoom failure
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge::CreateRoom deferred (state=%u server=%u)",
                            static_cast<unsigned>(state), static_cast<unsigned>(server));
        std::lock_guard<std::mutex> lock(gFcMtx);
        gFcPendingRetry = true;
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        ++gFcCreateRoomTries;
    }
    PhotonEnsureCallbackTarget(reinterpret_cast<Il2CppObject *>(self));
    if (orig_FriendChallengeCreateRoom)
        orig_FriendChallengeCreateRoom(self, method);
}

static void Hook_FriendChallengeOnCreatedRoom(void *self, const MethodInfo *method)
{
    if (orig_FriendChallengeOnCreatedRoom)
        orig_FriendChallengeOnCreatedRoom(self, method);
    std::lock_guard<std::mutex> lock(gFcMtx);
    if (gFcPopup == reinterpret_cast<Il2CppObject *>(self))
    {
        gFcOnCreatedFired = true;
        gFcPendingRetry = false;
    }
}

static void Hook_FriendChallengeOnCreateRoomFailed(void *self, int16_t returnCode, void *message, const MethodInfo *method)
{
    if (orig_FriendChallengeOnCreateRoomFailed)
        orig_FriendChallengeOnCreateRoomFailed(self, returnCode, message, method);
    __android_log_print(ANDROID_LOG_WARN, "CueMenu", "FriendChallenge::OnCreateRoomFailed code=%d -> queueing retry", static_cast<int>(returnCode));
    std::lock_guard<std::mutex> lock(gFcMtx);
    if (gFcPopup == reinterpret_cast<Il2CppObject *>(self) && gFcRetryCount < 10)
    {
        gFcLastErrCode = returnCode;
        gFcPendingRetry = true;
        gFcLastRetryAt = std::chrono::steady_clock::now();
    }
}

static void Hook_FriendChallengeClosePopup(void *self, const MethodInfo *method)
{
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        if (gFcPopup == reinterpret_cast<Il2CppObject *>(self))
            ClearTrackedFriendChallengeLocked();
    }
    if (orig_FriendChallengeClosePopup)
        orig_FriendChallengeClosePopup(self, method);
}

void TickFriendChallengeRecoveryOnMain()
{
    if (!gFcHasActivePopup.load(std::memory_order_acquire))
        return;

    Il2CppObject *popup = nullptr;
    bool pendingRetry = false;
    bool onCreatedFired = false;
    int retryCount = 0;
    int createTries = 0;
    int16_t lastErr = 0;
    std::chrono::steady_clock::time_point connectAt{};
    std::chrono::steady_clock::time_point lastRetryAt{};
    std::chrono::steady_clock::time_point lastDiagAt{};
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        popup = gFcPopup;
        pendingRetry = gFcPendingRetry;
        onCreatedFired = gFcOnCreatedFired;
        retryCount = gFcRetryCount;
        createTries = gFcCreateRoomTries;
        lastErr = gFcLastErrCode;
        connectAt = gFcConnectAt;
        lastRetryAt = gFcLastRetryAt;
        lastDiagAt = gFcLastDiagAt;
    }
    if (!popup || !UnityObjectAlive(popup))
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        if (gFcPopup == popup)
            ClearTrackedFriendChallengeLocked();
        return;
    }

    auto now = std::chrono::steady_clock::now();
    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - connectAt).count();
    auto sinceRetryMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRetryAt).count();
    auto sinceDiagMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastDiagAt).count();

    if (auto *go = InvokeMethod(popup, "get_gameObject", nullptr, 0))
    {
        if (auto *act = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0))
        {
            if (Il2cpp::GetUnboxedValue<uint8_t>(act) == 0)
            {
                if (elapsedMs > 500)
                {
                    std::lock_guard<std::mutex> lock(gFcMtx);
                    if (gFcPopup == popup)
                        ClearTrackedFriendChallengeLocked();
                }
                return;
            }
        }
    }

    // Offsets verified on com.avid.cue v2.11.52: +0xa0 roomCreated, +0xc0 seconds, +0xc4 isCountingDown
    uintptr_t raw = reinterpret_cast<uintptr_t>(popup);
    bool roomCreated = (*reinterpret_cast<const uint8_t *>(raw + 0xa0) != 0);
    int32_t seconds = *reinterpret_cast<const int32_t *>(raw + 0xc0);
    bool isCountingDown = (*reinterpret_cast<const uint8_t *>(raw + 0xc4) != 0);
    if (seconds > 0)
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        if (gFcPopup == popup)
            ClearTrackedFriendChallengeLocked();
        return;
    }

    bool inRoom = PhotonGetInRoom();
    uint8_t state = PhotonGetClientState();
    uint8_t server = PhotonGetServer();
    bool ready = PhotonGetIsConnectedAndReady();

    if (lastDiagAt.time_since_epoch().count() == 0 || sinceDiagMs >= 250)
    {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "FC st=%u srv=%u rdy=%d rm=%d rc=%d/%d cd=%d sec=%d try=%d err=%d",
                      static_cast<unsigned>(state), static_cast<unsigned>(server),
                      ready ? 1 : 0, inRoom ? 1 : 0,
                      roomCreated ? 1 : 0, onCreatedFired ? 1 : 0,
                      isCountingDown ? 1 : 0, seconds, retryCount, static_cast<int>(lastErr));
        std::lock_guard<std::mutex> lock(gFcMtx);
        if (gFcPopup == popup)
        {
            gFcStatusLine = buf;
            gFcLastDiagAt = now;
        }
    }

    if (roomCreated && isCountingDown)
        return;

    if (retryCount >= 10)
        return;

    bool inFlight = (state == 1 || state == 12 || state == 13 || state == 16 || state == 17 || state == 18);
    bool due = (pendingRetry && sinceRetryMs >= (inFlight ? 2000 : 900)) ||
               (!pendingRetry && elapsedMs >= 1400 && sinceRetryMs >= 1400);
    if (!due)
        return;

    bool wantQueueRetry = false;
    bool resetCreateTries = false;
    if (inRoom)
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge watchdog: LeaveRoom (retry %d)", retryCount + 1);
        PhotonLeaveRoom(false);
        wantQueueRetry = true;
    }
    else if (state == 14 || state == 0) // Disconnected (14) or PeerCreated (0)
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge watchdog: ConnectUsingSettings (retry %d, state=%u)",
                            retryCount + 1, static_cast<unsigned>(state));
        PhotonEnsureCallbackTarget(popup);
        PhotonConnectUsingSettings();
        wantQueueRetry = true;
        resetCreateTries = true;
    }
    else if (ready && server == 0 && state != 3 && createTries < 2 && orig_FriendChallengeCreateRoom)
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge watchdog: retrying CreateRoom (retry %d, state=%u, srv=%u)",
                            retryCount + 1, static_cast<unsigned>(state), static_cast<unsigned>(server));
        {
            std::lock_guard<std::mutex> lock(gFcMtx);
            if (gFcPopup == popup)
            {
                gFcPendingRetry = false;
                gFcLastRetryAt = now;
                ++gFcRetryCount;
                ++gFcCreateRoomTries;
            }
        }
        PhotonEnsureCallbackTarget(popup);
        orig_FriendChallengeCreateRoom(popup, nullptr);
        return;
    }
    else if (inFlight && sinceRetryMs < 6000)
    {
        // Wait cleanly for Disconnecting(13), ConnectingToNameServer(16), ConnectedToNameServer(17),
        // DisconnectingFromNameServer(18), ConnectingToMasterServer(12), or Authenticating(1)
        return;
    }
    else
    {
        // Stuck in JoiningLobby (3), GameServer (srv=1), NameServer stall >6s, or createTries >= 2
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "FriendChallenge watchdog: Disconnect cycle (retry %d, state=%u, srv=%u, rdy=%d, createTries=%d)",
                            retryCount + 1, static_cast<unsigned>(state), static_cast<unsigned>(server), ready ? 1 : 0, createTries);
        PhotonDisconnect();
        wantQueueRetry = true;
        resetCreateTries = true;
    }

    std::lock_guard<std::mutex> lock(gFcMtx);
    if (gFcPopup == popup)
    {
        gFcPendingRetry = wantQueueRetry;
        gFcLastRetryAt = now;
        ++gFcRetryCount;
        if (resetCreateTries)
            gFcCreateRoomTries = 0;
    }
}

void DrawFriendChallengeStatusPill()
{
    if (!gFcHasActivePopup.load(std::memory_order_acquire))
        return;
    std::string line;
    {
        std::lock_guard<std::mutex> lock(gFcMtx);
        line = gFcStatusLine;
    }
    if (line.empty())
        return;

    ImDrawList *fg = ImGui::GetForegroundDrawList();
    if (!fg)
        return;
    ImFont *font = ImGui::GetFont();
    float fontSize = std::max(14.f, ImGui::GetFontSize() * 0.85f);
    ImVec2 textSz = font ? font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, line.c_str()) : ImGui::CalcTextSize(line.c_str());
    ImVec2 pos(14.f, 14.f);
    ImVec2 pad(10.f, 6.f);
    fg->AddRectFilled(
        ImVec2(pos.x, pos.y),
        ImVec2(pos.x + textSz.x + pad.x * 2.f, pos.y + textSz.y + pad.y * 2.f),
        IM_COL32(14, 22, 34, 225), 6.f);
    fg->AddRect(
        ImVec2(pos.x, pos.y),
        ImVec2(pos.x + textSz.x + pad.x * 2.f, pos.y + textSz.y + pad.y * 2.f),
        IM_COL32(80, 185, 255, 220), 6.f);
    fg->AddText(font, fontSize, ImVec2(pos.x + pad.x, pos.y + pad.y), IM_COL32(230, 245, 255, 255), line.c_str());
}

void InstallFriendChallengeFixHook()
{
    static bool installed = false;
    if (installed)
        return;
    auto *fcpCls = FindClassSmart("FriendChallengePopup", "Avid.WhiteLabel.Runtime.dll");
    if (!fcpCls)
        return;

    int hooksOk = 0;
    if (const MethodInfo *m = FindMethodNG(fcpCls, "Connect", 0); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_FriendChallengeConnect), &tramp) == 0 && tramp)
        {
            orig_FriendChallengeConnect = reinterpret_cast<decltype(orig_FriendChallengeConnect)>(tramp);
            ++hooksOk;
        }
    }
    if (const MethodInfo *m = FindMethodNG(fcpCls, "CreateRoom", 0); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_FriendChallengeCreateRoom), &tramp) == 0 && tramp)
        {
            orig_FriendChallengeCreateRoom = reinterpret_cast<decltype(orig_FriendChallengeCreateRoom)>(tramp);
            ++hooksOk;
        }
    }
    if (const MethodInfo *m = FindMethodNG(fcpCls, "OnCreatedRoom", 0); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_FriendChallengeOnCreatedRoom), &tramp) == 0 && tramp)
        {
            orig_FriendChallengeOnCreatedRoom = reinterpret_cast<decltype(orig_FriendChallengeOnCreatedRoom)>(tramp);
            ++hooksOk;
        }
    }
    if (const MethodInfo *m = FindMethodNG(fcpCls, "OnCreateRoomFailed", 2); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_FriendChallengeOnCreateRoomFailed), &tramp) == 0 && tramp)
        {
            orig_FriendChallengeOnCreateRoomFailed = reinterpret_cast<decltype(orig_FriendChallengeOnCreateRoomFailed)>(tramp);
            ++hooksOk;
        }
    }
    if (const MethodInfo *m = FindMethodNG(fcpCls, "ClosePopup", 0); m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_FriendChallengeClosePopup), &tramp) == 0 && tramp)
        {
            orig_FriendChallengeClosePopup = reinterpret_cast<decltype(orig_FriendChallengeClosePopup)>(tramp);
            ++hooksOk;
        }
    }
    if (hooksOk > 0)
    {
        installed = true;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Installed %d FriendChallengePopup hooks (0s countdown fix)", hooksOk);
    }
}

// ============================================================
// Custom Matchmaking ELO (Beginner Pool) & No-Bot PvP Filter
// ============================================================
extern Il2CppObject *GetCustomerInstanceOnMain();

namespace
{
std::atomic<bool> gExplicitPracticeMode{false};

uint8_t (*orig_MyEloIsWithinRange)(int32_t myElo, int32_t roomElo, int32_t gameType, const MethodInfo *method) = nullptr;
uint8_t (*orig_MyLevelIsWithinRange)(int32_t targetLevel, int32_t gameType, const MethodInfo *method) = nullptr;
uint8_t (*orig_MyDeckStrengthIsWithinRange)(int32_t a0, int32_t a1, int32_t a2, const MethodInfo *method) = nullptr;
void (*orig_LscCreateRoom)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscSearchRoomListForGame)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscBeginMatchmaking)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscPracticeModeButtonPressed)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscWaitBeforeClosingRoom)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscLoadBot)(void *self, void *callback, const MethodInfo *method) = nullptr;
void (*orig_LscOnJoinedLobby)(void *self, const MethodInfo *method) = nullptr;
void (*orig_LscOpponentMatched)(void *self, void *oppData, const MethodInfo *method) = nullptr;

bool PhotonGetInLobby()
{
    auto *pn = GetPhotonNetworkClass();
    auto *m = pn ? FindMethodNG(pn, "get_InLobby", 0) : nullptr;
    if (!m)
        return false;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
    return (res && !exc && Il2cpp::GetUnboxedValue<uint8_t>(res) != 0);
}

int32_t PhotonGetCurrentRoomPlayerCount()
{
    auto *pn = GetPhotonNetworkClass();
    auto *mRoom = pn ? FindMethodNG(pn, "get_CurrentRoom", 0) : nullptr;
    if (!mRoom)
        return 0;
    Il2CppException *exc = nullptr;
    auto *room = Il2cpp::RuntimeInvoke(mRoom, nullptr, nullptr, &exc);
    if (!room || exc)
        return 0;
    if (auto *resCnt = InvokeMethod(room, "get_PlayerCount", nullptr, 0))
        return Il2cpp::GetUnboxedValue<int32_t>(resCnt);
    return 0;
}

void InvokeStaticLscCloseRoom()
{
    auto *lscCls = FindClassSmart("LoadingScreenControllerV2", "Avid.WhiteLabel.Runtime.dll");
    auto *mClose = lscCls ? FindMethodNG(lscCls, "CloseRoom", 0) : nullptr;
    if (!mClose)
        return;
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mClose, nullptr, nullptr, &exc);
}

// Verified in LoadingScreenControllerV2::CreateRoom (0x025bc5d4..0x025bc618):
// Customer + 0x58 (League/Ranked ELO), +0x60 (Casual/other ELO), +0x68 (Events ELO)
struct ScopedCustomerEloOverride
{
    uintptr_t base = 0;
    int32_t orig58 = 0;
    int32_t orig60 = 0;
    int32_t orig68 = 0;
    bool active = false;

    explicit ScopedCustomerEloOverride(bool enable, int32_t newElo)
    {
        if (!enable)
            return;
        auto *cust = GetCustomerInstanceOnMain();
        if (!cust || !UnityObjectAlive(cust))
            return;
        base = reinterpret_cast<uintptr_t>(cust);
        orig58 = *reinterpret_cast<const int32_t *>(base + 0x58);
        orig60 = *reinterpret_cast<const int32_t *>(base + 0x60);
        orig68 = *reinterpret_cast<const int32_t *>(base + 0x68);
        *reinterpret_cast<int32_t *>(base + 0x58) = newElo;
        *reinterpret_cast<int32_t *>(base + 0x60) = newElo;
        *reinterpret_cast<int32_t *>(base + 0x68) = newElo;
        active = true;
    }

    ~ScopedCustomerEloOverride()
    {
        if (!active || base == 0)
            return;
        *reinterpret_cast<int32_t *>(base + 0x58) = orig58;
        *reinterpret_cast<int32_t *>(base + 0x60) = orig60;
        *reinterpret_cast<int32_t *>(base + 0x68) = orig68;
    }
};

bool IsLscFriendGame(void *self)
{
    if (!self)
        return false;
    auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
    if (!UnityObjectAlive(selfObj))
        return false;
    if (auto *res = InvokeMethod(selfObj, "IsFriendGame", nullptr, 0))
        return Il2cpp::GetUnboxedValue<uint8_t>(res) != 0;
    return false;
}

void TriggerInstantBotMatch(void *self)
{
    if (!self || !orig_LscWaitBeforeClosingRoom)
        return;
    auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
    if (!UnityObjectAlive(selfObj))
        return;

    // Replicate LoadingScreenControllerV2::BeginMatchmaking prologue (0x25bb978..0x25bb9b8)
    uintptr_t base = reinterpret_cast<uintptr_t>(self);
    *reinterpret_cast<uint8_t *>(base + 0x138) = 0; // battleStartSuccess = false
    *reinterpret_cast<uint8_t *>(base + 0x139) = 0; // writtenPlayerProperties = false
    *reinterpret_cast<int32_t *>(base + 0x128) = 1; // searchState = 1 (Searching)
    *reinterpret_cast<int32_t *>(base + 0x13c) = 0; // retryCount = 0

    if (auto *backBtn = *reinterpret_cast<Il2CppObject **>(base + 0x50); backBtn && UnityObjectAlive(backBtn))
    {
        uint8_t activeVal = 1;
        void *args[1] = {&activeVal};
        InvokeMethod(backBtn, "SetActive", args, 1);
    }
    if (auto *pracPop = *reinterpret_cast<Il2CppObject **>(base + 0x90); pracPop && UnityObjectAlive(pracPop))
    {
        uint8_t activeVal = 0;
        void *args[1] = {&activeVal};
        InvokeMethod(pracPop, "SetActive", args, 1);
    }

    bool customOn = gCfg.enableCustomMmElo.load(std::memory_order_acquire);
    int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
    ScopedCustomerEloOverride eloGuard(customOn, customElo);
    orig_LscWaitBeforeClosingRoom(self, nullptr);
}
} // namespace

static uint8_t Hook_MyEloIsWithinRange(int32_t myElo, int32_t roomElo, int32_t gameType, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire))
        return 0;
    if (gCfg.enableCustomMmElo.load(std::memory_order_acquire))
    {
        int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
        if (std::abs(roomElo - customElo) <= 450)
            return 1;
        return orig_MyEloIsWithinRange ? orig_MyEloIsWithinRange(customElo, roomElo, gameType, method) : 0;
    }
    return orig_MyEloIsWithinRange ? orig_MyEloIsWithinRange(myElo, roomElo, gameType, method) : 0;
}

static uint8_t Hook_MyLevelIsWithinRange(int32_t targetLevel, int32_t gameType, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire))
        return 0;
    if (gCfg.enableCustomMmElo.load(std::memory_order_acquire))
        return 1;
    return orig_MyLevelIsWithinRange ? orig_MyLevelIsWithinRange(targetLevel, gameType, method) : 0;
}

static uint8_t Hook_MyDeckStrengthIsWithinRange(int32_t a0, int32_t a1, int32_t a2, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire))
        return 0;
    if (gCfg.enableCustomMmElo.load(std::memory_order_acquire))
        return 1;
    return orig_MyDeckStrengthIsWithinRange ? orig_MyDeckStrengthIsWithinRange(a0, a1, a2, method) : 0;
}

static void Hook_LscBeginMatchmaking(void *self, const MethodInfo *method)
{
    gExplicitPracticeMode.store(false, std::memory_order_release);
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire) && !IsLscFriendGame(self))
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoHumanMatch: BeginMatchmaking -> instant LoadBot");
        TriggerInstantBotMatch(self);
        return;
    }
    if (orig_LscBeginMatchmaking)
        orig_LscBeginMatchmaking(self, method);
}

static void Hook_LscPracticeModeButtonPressed(void *self, const MethodInfo *method)
{
    gExplicitPracticeMode.store(true, std::memory_order_release);
    if (orig_LscPracticeModeButtonPressed)
        orig_LscPracticeModeButtonPressed(self, method);
}

static void Hook_LscSearchRoomListForGame(void *self, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire) && !IsLscFriendGame(self))
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoHumanMatch: SearchRoomListForGame -> instant LoadBot");
        TriggerInstantBotMatch(self);
        return;
    }
    bool customOn = gCfg.enableCustomMmElo.load(std::memory_order_acquire);
    int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
    int32_t roomCnt = 0;
    if (auto *pn = GetPhotonNetworkClass())
    {
        if (auto *m = FindMethodNG(pn, "get_CountOfRooms", 0))
        {
            Il2CppException *exc = nullptr;
            if (auto *res = Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc); res && !exc)
                roomCnt = Il2cpp::GetUnboxedValue<int32_t>(res);
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "MM::SearchRoomListForGame customEloOn=%d customElo=%d countOfRooms=%d",
                        customOn ? 1 : 0, customElo, roomCnt);
    ScopedCustomerEloOverride eloGuard(customOn, customElo);
    if (orig_LscSearchRoomListForGame)
        orig_LscSearchRoomListForGame(self, method);
}

static void Hook_LscCreateRoom(void *self, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire) && !IsLscFriendGame(self))
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoHumanMatch: CreateRoom -> instant LoadBot");
        TriggerInstantBotMatch(self);
        return;
    }
    bool customOn = gCfg.enableCustomMmElo.load(std::memory_order_acquire);
    int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "MM::CreateRoom customEloOn=%d customElo=%d state=%u srv=%u",
                        customOn ? 1 : 0, customElo,
                        static_cast<unsigned>(PhotonGetClientState()),
                        static_cast<unsigned>(PhotonGetServer()));
    ScopedCustomerEloOverride eloGuard(customOn, customElo);
    if (orig_LscCreateRoom)
        orig_LscCreateRoom(self, method);
}

static void Hook_LscOnJoinedLobby(void *self, const MethodInfo *method)
{
    int32_t searchState = self ? *reinterpret_cast<const int32_t *>(reinterpret_cast<uintptr_t>(self) + 0x128) : -1;
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "MM::OnJoinedLobby inRoom=%d searchState=%d",
                        PhotonGetInRoom() ? 1 : 0, searchState);
    if (orig_LscOnJoinedLobby)
        orig_LscOnJoinedLobby(self, method);
}

static void Hook_LscOpponentMatched(void *self, void *oppData, const MethodInfo *method)
{
    std::string oppName = oppData ? ReadStrField(reinterpret_cast<Il2CppObject *>(oppData), "nickname") : std::string{};
    if (oppName.empty() && oppData)
        oppName = ReadStrField(reinterpret_cast<Il2CppObject *>(oppData), "username");
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "MM::OpponentMatched opp='%s' inRoom=%d players=%d",
                        oppName.c_str(), PhotonGetInRoom() ? 1 : 0, PhotonGetCurrentRoomPlayerCount());
    if (orig_LscOpponentMatched)
        orig_LscOpponentMatched(self, oppData, method);
}

static void Hook_LscWaitBeforeClosingRoom(void *self, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire) && !IsLscFriendGame(self))
    {
        bool customOn = gCfg.enableCustomMmElo.load(std::memory_order_acquire);
        int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
        ScopedCustomerEloOverride eloGuard(customOn, customElo);
        if (orig_LscWaitBeforeClosingRoom)
            orig_LscWaitBeforeClosingRoom(self, method);
        return;
    }
    if (gCfg.enableNoBotMatch.load(std::memory_order_acquire) &&
        !gExplicitPracticeMode.load(std::memory_order_acquire))
    {
        auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
        if (PhotonGetInRoom())
        {
            int32_t cnt = PhotonGetCurrentRoomPlayerCount();
            if (cnt == 1)
            {
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoBotMatch: closing empty 1-player room instead of spawning bot");
                InvokeStaticLscCloseRoom();
            }
        }
        else if (PhotonGetInLobby() && selfObj && UnityObjectAlive(selfObj))
        {
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoBotMatch: re-searching PvP room list instead of spawning bot");
            InvokeMethod(selfObj, "SearchRoomListForGame", nullptr, 0);
        }
        return;
    }
    if (orig_LscWaitBeforeClosingRoom)
        orig_LscWaitBeforeClosingRoom(self, method);
}

static void Hook_LscLoadBot(void *self, void *callback, const MethodInfo *method)
{
    if (gCfg.enableNoHumanMatch.load(std::memory_order_acquire) && !IsLscFriendGame(self))
    {
        bool customOn = gCfg.enableCustomMmElo.load(std::memory_order_acquire);
        int32_t customElo = gCfg.customMmElo.load(std::memory_order_acquire);
        ScopedCustomerEloOverride eloGuard(customOn, customElo);
        if (orig_LscLoadBot)
            orig_LscLoadBot(self, callback, method);
        return;
    }
    if (gCfg.enableNoBotMatch.load(std::memory_order_acquire) &&
        !gExplicitPracticeMode.load(std::memory_order_acquire))
    {
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "NoBotMatch: blocked LoadingScreenControllerV2::LoadBot -> re-searching PvP");
        auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
        if (PhotonGetInRoom() && PhotonGetCurrentRoomPlayerCount() == 1)
            InvokeStaticLscCloseRoom();
        else if (PhotonGetInLobby() && selfObj && UnityObjectAlive(selfObj))
            InvokeMethod(selfObj, "SearchRoomListForGame", nullptr, 0);
        return;
    }
    if (orig_LscLoadBot)
        orig_LscLoadBot(self, callback, method);
}

void InstallMatchmakingCustomHook()
{
    static bool installed = false;
    if (installed)
        return;
    auto *pmmCls = FindClassSmart("PhotonMatchmakingManager", "Avid.WhiteLabel.Runtime.dll");
    auto *lscCls = FindClassSmart("LoadingScreenControllerV2", "Avid.WhiteLabel.Runtime.dll");
    int hooksOk = 0;

    if (pmmCls)
    {
        if (const MethodInfo *m = FindMethodNG(pmmCls, "MyEloIsWithinRange", 3); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_MyEloIsWithinRange), &tramp) == 0 && tramp)
            {
                orig_MyEloIsWithinRange = reinterpret_cast<decltype(orig_MyEloIsWithinRange)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(pmmCls, "MyLevelIsWithinRange", 2); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_MyLevelIsWithinRange), &tramp) == 0 && tramp)
            {
                orig_MyLevelIsWithinRange = reinterpret_cast<decltype(orig_MyLevelIsWithinRange)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(pmmCls, "MyDeckStrengthIsWithinRange", 3); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_MyDeckStrengthIsWithinRange), &tramp) == 0 && tramp)
            {
                orig_MyDeckStrengthIsWithinRange = reinterpret_cast<decltype(orig_MyDeckStrengthIsWithinRange)>(tramp);
                ++hooksOk;
            }
        }
    }
    if (lscCls)
    {
        if (const MethodInfo *m = FindMethodNG(lscCls, "BeginMatchmaking", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscBeginMatchmaking), &tramp) == 0 && tramp)
            {
                orig_LscBeginMatchmaking = reinterpret_cast<decltype(orig_LscBeginMatchmaking)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "PracticeModeButtonPressed", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscPracticeModeButtonPressed), &tramp) == 0 && tramp)
            {
                orig_LscPracticeModeButtonPressed = reinterpret_cast<decltype(orig_LscPracticeModeButtonPressed)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "SearchRoomListForGame", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscSearchRoomListForGame), &tramp) == 0 && tramp)
            {
                orig_LscSearchRoomListForGame = reinterpret_cast<decltype(orig_LscSearchRoomListForGame)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "CreateRoom", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscCreateRoom), &tramp) == 0 && tramp)
            {
                orig_LscCreateRoom = reinterpret_cast<decltype(orig_LscCreateRoom)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "WaitBeforeClosingRoom", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscWaitBeforeClosingRoom), &tramp) == 0 && tramp)
            {
                orig_LscWaitBeforeClosingRoom = reinterpret_cast<decltype(orig_LscWaitBeforeClosingRoom)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "LoadBot", 1); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscLoadBot), &tramp) == 0 && tramp)
            {
                orig_LscLoadBot = reinterpret_cast<decltype(orig_LscLoadBot)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "OnJoinedLobby", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscOnJoinedLobby), &tramp) == 0 && tramp)
            {
                orig_LscOnJoinedLobby = reinterpret_cast<decltype(orig_LscOnJoinedLobby)>(tramp);
                ++hooksOk;
            }
        }
        if (const MethodInfo *m = FindMethodNG(lscCls, "OpponentMatched", 1); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_LscOpponentMatched), &tramp) == 0 && tramp)
            {
                orig_LscOpponentMatched = reinterpret_cast<decltype(orig_LscOpponentMatched)>(tramp);
                ++hooksOk;
            }
        }
    }
    if (hooksOk > 0)
    {
        installed = true;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Installed %d Custom Matchmaking ELO / No-Bot hooks", hooksOk);
    }
}

void TickAutoWinBotOnMain()
{
    static uintptr_t gAutoWinSeenGm = 0;
    static uintptr_t gAutoWinTriggeredGm = 0;
    static auto gAutoWinSeenAt = std::chrono::steady_clock::time_point{};

    if (!gCfg.enableAutoWinBot.load(std::memory_order_acquire))
        return;

    Il2CppObject *gm = FindLiveGameMasterOnMain();
    if (!gm)
    {
        gAutoWinSeenGm = 0;
        gAutoWinTriggeredGm = 0;
        return;
    }

    uintptr_t gmPtr = reinterpret_cast<uintptr_t>(gm);
    if (gmPtr == gAutoWinTriggeredGm)
        return;

    // Strictly abort if this is a human PvP multiplayer match
    bool isMp = true;
    if (!ReadValField<bool>(gm, "isMultiplayerGame", isMp) || isMp)
        return;
    if (PhotonGetInRoom())
        return;

    // Check game hasn't already ended (+0x48 = gameEnded on GameMaster)
    if (*reinterpret_cast<const uint8_t *>(gmPtr + 0x48) != 0)
    {
        gAutoWinTriggeredGm = gmPtr;
        return;
    }

    Il2CppObject *mpv = ReadObjField(gm, "myPlayerValues");
    Il2CppObject *opv = ReadObjField(gm, "opponentPlayerValues");
    if (!mpv || !opv || !UnityObjectAlive(mpv) || !UnityObjectAlive(opv))
        return;

    auto now = std::chrono::steady_clock::now();
    if (gmPtr != gAutoWinSeenGm)
    {
        gAutoWinSeenGm = gmPtr;
        gAutoWinSeenAt = now;
        return;
    }

    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - gAutoWinSeenAt).count();
    if (elapsedMs < 2200)
        return;

    Il2CppClass *gmCls = Il2cpp::GetObjectClass(gm);
    MethodInfo *mGameOver = gmCls ? FindMethodNG(gmCls, "GameOver", 2) : nullptr;
    if (!mGameOver)
        return;

    uint8_t won = 1;
    int32_t reason = 0;
    void *args[2] = {&won, &reason};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mGameOver, gm, args, &exc);
    gAutoWinTriggeredGm = gmPtr;
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "AutoWinBot: invoked GameMaster::GameOver(won=1, reason=0) exc=%p", exc);
}

static bool IsBehaviourActiveOnMain(Il2CppObject *comp)
{
    if (!comp || !UnityObjectAlive(comp))
        return false;
    auto *actRes = InvokeMethod(comp, "get_isActiveAndEnabled", nullptr, 0);
    if (!actRes || !Il2cpp::GetUnboxedValue<bool>(actRes))
        return false;
    auto *go = InvokeMethod(comp, "get_gameObject", nullptr, 0);
    if (!go || !UnityObjectAlive(go))
        return false;
    auto *hier = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    return hier && Il2cpp::GetUnboxedValue<bool>(hier);
}

static bool IsButtonReadyOnMain(Il2CppObject *btn)
{
    if (!btn || !UnityObjectAlive(btn))
        return false;
    auto *inter = InvokeMethod(btn, "get_interactable", nullptr, 0);
    if (!inter || !Il2cpp::GetUnboxedValue<bool>(inter))
        return false;
    auto *go = InvokeMethod(btn, "get_gameObject", nullptr, 0);
    if (!go || !UnityObjectAlive(go))
        return false;
    auto *hier = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    return hier && Il2cpp::GetUnboxedValue<bool>(hier);
}

static bool IsGameObjectActiveOnMain(Il2CppObject *go)
{
    if (!go || !UnityObjectAlive(go))
        return false;
    auto *hier = InvokeMethod(go, "get_activeInHierarchy", nullptr, 0);
    return hier && Il2cpp::GetUnboxedValue<bool>(hier);
}

bool ReadIntFieldFlexible(Il2CppObject *obj, const char *name, int64_t &out)
{
    if (!obj)
        return false;
    auto *cls = Il2cpp::GetObjectClass(obj);
    auto *f = FindFieldDeep(cls, name);
    if (!f)
        return false;
    auto *ft = Il2cpp::GetFieldType(f);
    if (!ft)
        return false;
    Il2CppObject *valObj = Il2cpp::GetFieldValueObject(obj, f);
    if (!valObj)
        return false;
    switch (ft->type)
    {
    case IL2CPP_TYPE_I4:
        out = static_cast<int64_t>(Il2cpp::GetUnboxedValue<int32_t>(valObj));
        return true;
    case IL2CPP_TYPE_U4:
        out = static_cast<int64_t>(Il2cpp::GetUnboxedValue<uint32_t>(valObj));
        return true;
    case IL2CPP_TYPE_I8:
        out = Il2cpp::GetUnboxedValue<int64_t>(valObj);
        return true;
    case IL2CPP_TYPE_U8:
        out = static_cast<int64_t>(Il2cpp::GetUnboxedValue<uint64_t>(valObj));
        return true;
    case IL2CPP_TYPE_R4:
        out = static_cast<int64_t>(Il2cpp::GetUnboxedValue<float>(valObj));
        return true;
    case IL2CPP_TYPE_R8:
        out = static_cast<int64_t>(Il2cpp::GetUnboxedValue<double>(valObj));
        return true;
    case IL2CPP_TYPE_STRING:
    {
        auto *s = reinterpret_cast<Il2CppString *>(valObj);
        std::string txt = s->to_string();
        if (txt.empty())
            return false;
        try
        {
            out = std::stoll(txt);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
    default:
        return false;
    }
}

void WriteBotResponseIntField(Il2CppObject *obj, const char *name, int64_t val)
{
    if (!obj)
        return;
    auto *cls = Il2cpp::GetObjectClass(obj);
    auto *f = FindFieldDeep(cls, name);
    if (!f)
        return;
    auto *ft = Il2cpp::GetFieldType(f);
    if (!ft)
        return;
    switch (ft->type)
    {
    case IL2CPP_TYPE_I4:
    case IL2CPP_TYPE_U4:
    {
        int32_t v32 = static_cast<int32_t>(val);
        Il2cpp::SetFieldValue(obj, f, &v32);
        break;
    }
    case IL2CPP_TYPE_I8:
    case IL2CPP_TYPE_U8:
    {
        int64_t v64 = val;
        Il2cpp::SetFieldValue(obj, f, &v64);
        break;
    }
    case IL2CPP_TYPE_R4:
    {
        float vf = static_cast<float>(val);
        Il2cpp::SetFieldValue(obj, f, &vf);
        break;
    }
    case IL2CPP_TYPE_R8:
    {
        double vd = static_cast<double>(val);
        Il2cpp::SetFieldValue(obj, f, &vd);
        break;
    }
    case IL2CPP_TYPE_STRING:
    {
        if (auto *s = Il2cpp::NewString(std::to_string(val).c_str()))
            Il2cpp::SetFieldValueObject(obj, f, reinterpret_cast<Il2CppObject *>(s));
        break;
    }
    default:
        break;
    }
}

void WriteStringFieldSafe(Il2CppObject *obj, const char *name, Il2CppString *strVal)
{
    if (!obj || !strVal)
        return;
    auto *cls = Il2cpp::GetObjectClass(obj);
    auto *f = FindFieldDeep(cls, name);
    if (!f)
        return;
    auto *ft = Il2cpp::GetFieldType(f);
    if (!ft || ft->type != IL2CPP_TYPE_STRING)
        return;
    Il2cpp::SetFieldValueObject(obj, f, reinterpret_cast<Il2CppObject *>(strVal));
}

std::mt19937 &BotChatRng()
{
    static std::mt19937 rng(static_cast<uint32_t>(
        std::chrono::steady_clock::now().time_since_epoch().count() ^ 0x5A17C0DEu));
    return rng;
}

#if CUE_DEV_BOT
// ============================================================
// Live Top-Ranker League Bot Deck Injector (DEV ONLY)
// ============================================================
using LoadBotCbFn = void (*)(void *, uint8_t, const MethodInfo *);
std::atomic<LoadBotCbFn> gOrigLoadBotCb{nullptr};
std::atomic<bool> gTopRankFetchTriggered{false};
std::mutex gBotStatusMtx;
std::string gLastInjectedBotLabel;
std::atomic<int64_t> gLastInjectedBotRating{-1};
std::atomic<int32_t> gLastInjectedBotPlayerRank{-1};
auto gLastTopRankSyncTry = std::chrono::steady_clock::time_point{};

bool ExtractSessionAndBaseUrl(std::string &outUrl, std::string &outToken)
{
    auto *appStaticCls = FindClassSmart("AppStaticData", "Avid.WhiteLabel.Runtime.dll");
    if (auto *urlObj = reinterpret_cast<Il2CppString *>(ReadStaticObjField(appStaticCls, "urlPath")))
        outUrl = urlObj->to_string();

    auto *custCls = FindClassSmart("Customer", "Avid.WhiteLabel.Runtime.dll");
    if (!custCls)
        return false;
    auto *getInst = FindMethodNG(custCls, "get_Instance", 0);
    if (!getInst)
        return false;
    Il2CppException *exc = nullptr;
    auto *cust = Il2cpp::RuntimeInvoke(getInst, nullptr, nullptr, &exc);
    if (exc || !cust)
        return false;
    if (auto *sess = ReadObjField(cust, "session"))
        outToken = ReadStrField(sess, "token");
    return !outUrl.empty() && outUrl.rfind("http", 0) == 0 && !outToken.empty() && outToken != "1";
}

void TriggerTopRankerSyncOnMain(bool forceNow)
{
    if (!forceNow && gTopRankFetchTriggered.load(std::memory_order_acquire))
        return;
    auto now = std::chrono::steady_clock::now();
    if (!forceNow && gLastTopRankSyncTry.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastTopRankSyncTry).count() < 4000)
        return;
    gLastTopRankSyncTry = now;

    std::string url, token;
    if (ExtractSessionAndBaseUrl(url, token))
    {
        gTopRankFetchTriggered.store(true, std::memory_order_release);
        CallHostVoidStaticStr2("startFetchTopRankerDecks", url, token);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Triggered live Top-Ranker fetch against %s", url.c_str());
    }
}

bool WriteDeckFieldSafe(Il2CppObject *obj, const char *name, const std::vector<std::string> &cards)
{
    if (!obj || cards.size() != 18)
        return false;
    auto *cls = Il2cpp::GetObjectClass(obj);
    auto *f = FindFieldDeep(cls, name);
    if (!f)
        return false;
    auto *ft = Il2cpp::GetFieldType(f);
    if (!ft)
        return false;

    if (ft->type == IL2CPP_TYPE_SZARRAY)
    {
        auto *strCls = Il2cpp::FindClass("System.String");
        if (!strCls)
            return false;
        auto *arr = Il2cpp::ArrayNewGeneric<Il2CppString *>(strCls, 18);
        if (!arr)
            return false;
        for (int i = 0; i < 18; ++i)
        {
            auto *sObj = Il2cpp::NewString(cards[i].c_str());
            if (!sObj)
                return false;
            arr->data[i] = sObj;
        }
        Il2cpp::SetFieldValueObject(obj, f, reinterpret_cast<Il2CppObject *>(arr));
        return true;
    }

    if (ft->type == IL2CPP_TYPE_GENERICINST || ft->type == IL2CPP_TYPE_CLASS)
    {
        Il2CppObject *listObj = Il2cpp::GetFieldValueObject(obj, f);
        if (!listObj)
        {
            auto *fieldCls = Il2cpp::GetClassFromType(ft);
            if (!fieldCls)
                return false;
            listObj = Il2cpp::NewObject(fieldCls);
            if (!listObj)
                return false;
            InvokeMethod(listObj, ".ctor", nullptr, 0);
            Il2cpp::SetFieldValueObject(obj, f, listObj);
        }
        auto *listCls = Il2cpp::GetObjectClass(listObj);
        auto *mClear = listCls ? FindMethodNG(listCls, "Clear", 0) : nullptr;
        auto *mAdd = listCls ? FindMethodNG(listCls, "Add", 1) : nullptr;
        if (!mClear || !mAdd)
            return false;
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mClear, listObj, nullptr, &exc);
        if (exc)
            return false;
        for (int i = 0; i < 18; ++i)
        {
            auto *sObj = Il2cpp::NewString(cards[i].c_str());
            if (!sObj)
                return false;
            void *args[] = {sObj};
            exc = nullptr;
            Il2cpp::RuntimeInvoke(mAdd, listObj, args, &exc);
            if (exc)
                return false;
        }
        return true;
    }
    return false;
}

void LogFieldTypesOnce(Il2CppObject *botResp)
{
    static std::atomic<bool> logged{false};
    if (logged.exchange(true, std::memory_order_acq_rel) || !botResp)
        return;
    auto typeOfField = [](Il2CppObject *o, const char *fn) -> std::string {
        if (!o) return "nullobj";
        auto *f = FindFieldDeep(Il2cpp::GetObjectClass(o), fn);
        if (!f) return "missing";
        auto *ft = Il2cpp::GetFieldType(f);
        if (!ft) return "notype";
        const char *tn = Il2cpp::GetTypeName(ft);
        return std::string(tn ? tn : "?") + " (kind=" + std::to_string(static_cast<int>(ft->type)) + ")";
    };
    auto *ghost = ReadObjField(botResp, "ghost");
    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                        "BotResp types: deck=%s nickname=%s rank=%s ratingElo=%s | ghost.deck=%s ghost.rank=%s ghost.elo=%s",
                        typeOfField(botResp, "deck").c_str(),
                        typeOfField(botResp, "nickname").c_str(),
                        typeOfField(botResp, "rank").c_str(),
                        typeOfField(botResp, "ratingElo").c_str(),
                        typeOfField(ghost, "deck").c_str(),
                        typeOfField(ghost, "rank").c_str(),
                        typeOfField(ghost, "elo").c_str());
}

void Hook_LoadBotComplete(void *self, uint8_t success, const MethodInfo *method)
{
    gLastInjectedBotRating.store(-1, std::memory_order_release);
    gLastInjectedBotPlayerRank.store(-1, std::memory_order_release);

    if (self && success && gCfg.useTopRankerBot.load(std::memory_order_acquire))
    {
        try
        {
            std::string jsonStr = CallHostStringStatic("pickNextTopRankerDeckJson");
            if (!jsonStr.empty())
            {
                auto j = nlohmann::json::parse(jsonStr, nullptr, false);
                if (!j.is_discarded() && j.contains("cards") && j["cards"].is_array() && j["cards"].size() == 18)
                {
                    std::vector<std::string> cards;
                    cards.reserve(18);
                    for (int i = 0; i < 18; ++i)
                    {
                        std::string code = j["cards"][i].is_string() ? j["cards"][i].get<std::string>() : "";
                        if (code.empty())
                        {
                            cards.clear();
                            break;
                        }
                        cards.push_back(std::move(code));
                    }
                    auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
                    auto *req = ReadObjField(selfObj, "battleBotRequest");
                    auto *botResp = req ? ReadObjField(req, "botResponse") : nullptr;
                    if (botResp && cards.size() == 18)
                    {
                        LogFieldTypesOnce(botResp);
                        bool okDeck = WriteDeckFieldSafe(botResp, "deck", cards);
                        int playerRank = j.value("playerRank", 1);
                        int rating = j.value("rating", 2500);
                        std::string uname = j.value("username", std::string("TopRanker"));
                        std::string label = uname;
                        auto *nameObj = Il2cpp::NewString(label.c_str());

                        if (okDeck)
                        {
                            WriteStringFieldSafe(botResp, "nickname", nameObj);
                            WriteBotResponseIntField(botResp, "rank", playerRank);
                            WriteBotResponseIntField(botResp, "ratingElo", rating);

                            if (auto *ghost = ReadObjField(botResp, "ghost"))
                            {
                                WriteDeckFieldSafe(ghost, "deck", cards);
                                WriteStringFieldSafe(ghost, "nickname", nameObj);
                                WriteBotResponseIntField(ghost, "elo", rating);
                                WriteBotResponseIntField(ghost, "rank", playerRank);
                            }

                            gLastInjectedBotRating.store(static_cast<int64_t>(rating), std::memory_order_release);
                            gLastInjectedBotPlayerRank.store(static_cast<int32_t>(playerRank), std::memory_order_release);

                            {
                                std::lock_guard<std::mutex> lock(gBotStatusMtx);
                                gLastInjectedBotLabel = label + " (" + std::to_string(rating) + " ELO)";
                            }
                            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Injected %s (%d ELO) 18-card deck",
                                                label.c_str(), rating);
                        }
                        else
                        {
                            __android_log_print(ANDROID_LOG_WARN, "CueMenu", "WriteDeckFieldSafe failed for %s", label.c_str());
                        }
                    }
                }
            }
        }
        catch (...)
        {
        }
    }

    if (self && success && gLastInjectedBotRating.load(std::memory_order_acquire) < 0)
    {
        try
        {
            auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
            auto *req = ReadObjField(selfObj, "battleBotRequest");
            auto *botResp = req ? ReadObjField(req, "botResponse") : nullptr;
            if (botResp)
            {
                int64_t fallbackElo = -1;
                if (ReadIntFieldFlexible(botResp, "ratingElo", fallbackElo) && fallbackElo >= 0)
                    gLastInjectedBotRating.store(fallbackElo, std::memory_order_release);
                int64_t fallbackRank = -1;
                if (ReadIntFieldFlexible(botResp, "rank", fallbackRank) && fallbackRank > 0)
                    gLastInjectedBotPlayerRank.store(static_cast<int32_t>(fallbackRank), std::memory_order_release);
            }
        }
        catch (...)
        {
        }
    }

    if (auto orig = gOrigLoadBotCb.load(std::memory_order_acquire))
        orig(self, success, method);

    if (self && success)
    {
        try
        {
            auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
            if (auto *oppData = ReadObjField(selfObj, "oppData"))
            {
                int64_t elo = gLastInjectedBotRating.load(std::memory_order_acquire);
                if (elo >= 0)
                    WriteBotResponseIntField(oppData, "eloRating", elo);
                int32_t pRank = gLastInjectedBotPlayerRank.load(std::memory_order_acquire);
                if (pRank > 0)
                    WriteBotResponseIntField(oppData, "rank", pRank);
            }
        }
        catch (...)
        {
        }
    }
}

using SetupOppVisualsFn = void (*)(void *, const MethodInfo *);
std::atomic<SetupOppVisualsFn> gOrigSetupOppVisuals{nullptr};

void Hook_SetupOpponentVisualAssets(void *self, const MethodInfo *method)
{
    try
    {
        auto *gsdCls = FindClassSmart("GameStaticData", "Avid.WhiteLabel.Runtime.dll");
        auto *oppData = gsdCls ? ReadStaticObjField(gsdCls, "opponentData") : nullptr;
        if (oppData)
        {
            bool isBot = false;
            bool isGhost = false;
            ReadValField<bool>(oppData, "isBot", isBot);
            ReadValField<bool>(oppData, "isGhostBot", isGhost);
            int64_t curElo = -1;
            ReadIntFieldFlexible(oppData, "eloRating", curElo);
            int64_t cachedElo = gLastInjectedBotRating.load(std::memory_order_acquire);
            bool topRankerActive = gCfg.useTopRankerBot.load(std::memory_order_acquire) && cachedElo >= 0;
            if ((isBot || isGhost) && (curElo < 0 || topRankerActive))
            {
                int64_t targetElo = cachedElo;
                if (targetElo < 0)
                {
                    if (auto *botResp = ReadObjField(oppData, "botResponseData"))
                        ReadIntFieldFlexible(botResp, "ratingElo", targetElo);
                }
                if (targetElo >= 0)
                {
                    WriteBotResponseIntField(oppData, "eloRating", targetElo);
                    int32_t targetRank = gLastInjectedBotPlayerRank.load(std::memory_order_acquire);
                    if (targetRank > 0)
                        WriteBotResponseIntField(oppData, "rank", targetRank);
                    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                        "Restored opponentData.eloRating=%lld (rank=%d, prevElo=%lld) before SetupOpponentVisualAssets",
                                        static_cast<long long>(targetElo), targetRank, static_cast<long long>(curElo));
                }
            }
        }
    }
    catch (...)
    {
    }

    if (auto orig = gOrigSetupOppVisuals.load(std::memory_order_acquire))
        orig(self, method);
}

void InstallOpponentRankHook()
{
    auto *vsCls = FindClassSmart("LoadingScreenVSAnimation", "Avid.WhiteLabel.Runtime.dll");
    auto *m = vsCls ? FindMethodNG(vsCls, "SetupOpponentVisualAssets", 0) : nullptr;
    if (m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SetupOpponentVisualAssets), &tramp) == 0 && tramp)
        {
            gOrigSetupOppVisuals.store(reinterpret_cast<SetupOppVisualsFn>(tramp), std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                "Hooked LoadingScreenVSAnimation::SetupOpponentVisualAssets for Bot Rank");
        }
    }
    else
    {
        __android_log_print(ANDROID_LOG_WARN, "CueMenu",
                            "Could not resolve LoadingScreenVSAnimation::SetupOpponentVisualAssets");
    }
}

void InstallTopRankerBotHook()
{
    auto *img = Il2cpp::GetImage("Avid.WhiteLabel.Runtime.dll");
    MethodInfo *targetMethod = nullptr;
    if (auto *pmmCls = FindClassSmart("PhotonMatchmakingManager", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto subs = Il2cpp::GetSubClasses(pmmCls);
        for (size_t i = 0; i < std::get<1>(subs); ++i)
        {
            auto *sc = std::get<0>(subs)[i];
            if (!sc)
                continue;
            if (!FindFieldDeep(sc, "battleBotRequest"))
                continue;
            if (auto *m = FindMethodNG(sc, "<LoadBot>b__0", 1))
            {
                if (m->methodPointer)
                {
                    targetMethod = m;
                    break;
                }
            }
        }
    }
    if (!targetMethod && img)
    {
        auto classes = Il2cpp::GetClasses(img, "DisplayClass");
        for (auto *c : classes)
        {
            if (!c || !FindFieldDeep(c, "battleBotRequest") || !FindFieldDeep(c, "oppData"))
                continue;
            if (auto *m = FindMethodNG(c, "<LoadBot>b__0", 1))
            {
                if (m->methodPointer)
                {
                    targetMethod = m;
                    break;
                }
            }
        }
    }
    if (targetMethod && targetMethod->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(targetMethod->methodPointer, reinterpret_cast<void *>(Hook_LoadBotComplete), &tramp) == 0 && tramp)
        {
            gOrigLoadBotCb.store(reinterpret_cast<LoadBotCbFn>(tramp), std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked <LoadBot>b__0 for Top-Ranker Bot Decks");
        }
    }
    else
    {
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "Could not resolve PhotonMatchmakingManager.<LoadBot>b__0");
    }
}

// ============================================================
// Simulated Bot Quick-Chat / Taunt Reply Engine (DEV ONLY)
// ============================================================
using ShowTauntFn = void (*)(Il2CppString *, uint8_t, uint8_t, const MethodInfo *);
std::atomic<ShowTauntFn> gOrigShowTaunt{nullptr};
const MethodInfo *gShowTauntMethodInfo = nullptr;
std::mutex gBotChatMtx;
bool gBotReplyPending = false;
std::string gBotReplyKey;
std::string gLastBotReplyKey;
auto gBotReplyDueAt = std::chrono::steady_clock::time_point{};

bool IsBotMatchOrOffline()
{
    if (auto *pnCls = FindClassSmart("Photon.Pun.PhotonNetwork", "PhotonUnityNetworking.dll"))
    {
        if (auto *mInRoom = FindMethodNG(pnCls, "get_InRoom", 0))
        {
            Il2CppException *exc = nullptr;
            if (auto *res = Il2cpp::RuntimeInvoke(mInRoom, nullptr, nullptr, &exc); res && !exc)
            {
                if (Il2cpp::GetUnboxedValue<uint8_t>(res) != 0)
                    return false;
            }
        }
    }
    if (auto *gm = FindLiveGameMasterOnMain())
    {
        bool isMp = false;
        if (ReadValField<bool>(gm, "isMultiplayerGame", isMp) && isMp)
            return false;
    }
    return true;
}

bool IsInMatchOrOutroOnMain()
{
    if (FindLiveGameMasterOnMain())
        return true;
    if (auto *outroCls = FindClassSmart("GameOutroControllerV3", "Assembly-CSharp.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(outroCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
                return true;
        }
    }
    return false;
}

bool IsTauntsMuted()
{
    if (auto *appCls = FindClassSmart("AppStaticData", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *f = FindFieldDeep(appCls, "disabledTaunts"))
        {
            uint8_t v = 0;
            Il2cpp::GetFieldStaticValue(f, &v);
            return v != 0;
        }
    }
    return false;
}

std::string PickContextualBotReply(const std::string &key, const std::string &textLower)
{
    auto containsAny = [](const std::string &hay, const std::vector<const char *> &needles) -> bool {
        for (const char *n : needles)
        {
            if (hay.find(n) != std::string::npos)
                return true;
        }
        return false;
    };

    std::vector<const char *> pool;
    if (key == "classic01" || key == "classic14" || key == "classic02" ||
        containsAny(textLower, {"hello", "hi!", "hey", "luck", "ready", "garde", "welcome", "greet", "howdy"}))
    {
        pool = {"classic01", "classic14", "classic02", "classic16"};
    }
    else if (key == "classic04" ||
             containsAny(textLower, {"good game", "gg", "rematch", "well fought", "fun"}))
    {
        pool = {"classic04", "classic03", "classic08", "classic05"};
    }
    else if (key == "classic08" || containsAny(textLower, {"thank", "cheers"}))
    {
        pool = {"classic03", "classic14", "classic01", "classic17"};
    }
    else if (key == "classic03" || key == "classic05" || key == "classic09" ||
             containsAny(textLower, {"well played", "great", "nice", "genius", "smart", "awesome", "brilliant", "impressive"}))
    {
        pool = {"classic08", "classic06", "classic03", "classic05", "classic16"};
    }
    else if (key == "classic07" || key == "classic11" || key == "classic12" || key == "classic13" ||
             containsAny(textLower, {"ouch", "sorry", "oops", "close", "snap", "yikes", "whoops", "unlucky"}))
    {
        pool = {"classic11", "classic12", "classic06", "classic15", "classic10"};
    }
    else
    {
        pool = {"classic10", "classic15", "classic16", "classic03", "classic09", "classic11",
                "classic02", "classic17", "classic18", "classic19", "classic20", "classic21", "classic22"};
    }

    std::uniform_int_distribution<size_t> dist(0, pool.size() - 1);
    std::string chosen = pool[dist(BotChatRng())];
    if (pool.size() > 1 && chosen == gLastBotReplyKey)
    {
        for (int attempt = 0; attempt < 4 && chosen == gLastBotReplyKey; ++attempt)
            chosen = pool[dist(BotChatRng())];
    }
    return chosen;
}

void Hook_ShowTauntForID(Il2CppString *tauntId, uint8_t isOpponent, uint8_t sendToOpponent, const MethodInfo *method)
{
    if (auto orig = gOrigShowTaunt.load(std::memory_order_acquire))
        orig(tauntId, isOpponent, sendToOpponent, method);

    if (isOpponent != 0 || sendToOpponent == 0)
        return;
    if (!gCfg.botAutoReplyChat.load(std::memory_order_acquire))
        return;

    try
    {
        if (!IsBotMatchOrOffline() || IsTauntsMuted())
            return;

        std::string key = tauntId ? tauntId->to_string() : std::string{};
        std::string textLower;
        if (tauntId)
        {
            if (auto *dbCls = FindClassSmart("DatabaseManager", "Avid.WhiteLabel.Runtime.dll"))
            {
                if (auto *mGet = FindMethodNG(dbCls, "GetNonConWithKey", 1))
                {
                    void *args[] = {tauntId};
                    Il2CppException *exc = nullptr;
                    if (auto *nc = Il2cpp::RuntimeInvoke(mGet, nullptr, args, &exc); nc && !exc)
                    {
                        std::string raw = ReadStrField(nc, "<tauntText>k__BackingField");
                        textLower.reserve(raw.size());
                        for (unsigned char ch : raw)
                            textLower.push_back(static_cast<char>(std::tolower(ch)));
                    }
                }
            }
        }

        std::string replyKey;
        int delayMs = 1500;
        {
            std::lock_guard<std::mutex> lock(gBotChatMtx);
            replyKey = PickContextualBotReply(key, textLower);
            std::uniform_int_distribution<int> dDist(1300, 2500);
            delayMs = dDist(BotChatRng());
            gBotReplyKey = replyKey;
            gBotReplyDueAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
            gBotReplyPending = true;
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Scheduled bot reply %s in %dms for player taunt %s",
                            replyKey.c_str(), delayMs, key.c_str());
    }
    catch (...)
    {
    }
}

void TickBotChatOnMain()
{
    std::string replyKey;
    {
        std::lock_guard<std::mutex> lock(gBotChatMtx);
        if (!gBotReplyPending)
            return;
        if (std::chrono::steady_clock::now() < gBotReplyDueAt)
            return;
        gBotReplyPending = false;
        replyKey = gBotReplyKey;
        gLastBotReplyKey = replyKey;
    }

    if (replyKey.empty() || !gCfg.botAutoReplyChat.load(std::memory_order_acquire))
        return;
    if (!IsBotMatchOrOffline() || IsTauntsMuted() || !IsInMatchOrOutroOnMain())
        return;

    auto orig = gOrigShowTaunt.load(std::memory_order_acquire);
    if (!orig)
        return;
    if (auto *s = Il2cpp::NewString(replyKey.c_str()))
    {
        orig(s, 1, 0, gShowTauntMethodInfo);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Bot replied with taunt %s", replyKey.c_str());
    }
}

void InstallBotChatHook()
{
    auto *thCls = FindClassSmart("TauntHelper", "Assembly-CSharp.dll");
    auto *m = thCls ? FindMethodNG(thCls, "ShowTauntForID", 3) : nullptr;
    if (m && m->methodPointer)
    {
        gShowTauntMethodInfo = m;
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_ShowTauntForID), &tramp) == 0 && tramp)
        {
            gOrigShowTaunt.store(reinterpret_cast<ShowTauntFn>(tramp), std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked TauntHelper::ShowTauntForID for Bot Quick-Chat");
        }
    }
    else
    {
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "Could not resolve TauntHelper::ShowTauntForID");
    }
}

#endif

// ============================================================
// Click Tab: Custom/Random Name, XP Tree, Claim All, Batch Packs & Unlimited Decks
// ============================================================
using SetNicknameFn = void (*)(void *, Il2CppString *, const MethodInfo *);
using CustProfileChangedFn = void (*)(void *, Il2CppObject *, Il2CppObject *, const MethodInfo *);
using XpCalcProgressFn = void (*)(void *, const MethodInfo *);
using XpIsLevelReadyFn = uint8_t (*)(void *, int32_t, const MethodInfo *);
using SetupProfileViewFn = void (*)(void *, const MethodInfo *);

std::atomic<SetNicknameFn> gOrigSetNickname{nullptr};
std::atomic<CustProfileChangedFn> gOrigCustProfileChanged{nullptr};
std::atomic<XpCalcProgressFn> gOrigXpCalcProgress{nullptr};
std::atomic<XpIsLevelReadyFn> gOrigXpIsLevelReady{nullptr};
std::atomic<SetupProfileViewFn> gOrigSetupProfileView{nullptr};
auto gLastDevClickTick = std::chrono::steady_clock::time_point{};

Il2CppObject *GetCustomerInstanceOnMain()
{
    auto *custCls = FindClassSmart("Customer", "Avid.WhiteLabel.Runtime.dll");
    auto *getInst = custCls ? FindMethodNG(custCls, "get_Instance", 0) : nullptr;
    if (!getInst)
        return nullptr;
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(getInst, nullptr, nullptr, &exc);
    return exc ? nullptr : res;
}

std::string SanitizeAsciiName(const std::string &raw)
{
    std::string out;
    out.reserve(16);
    for (unsigned char ch : raw)
    {
        if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == ' ')
        {
            if (ch == ' ' && (out.empty() || out.back() == ' '))
                continue;
            out.push_back(static_cast<char>(ch));
            if (out.size() >= 16)
                break;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    if (out.size() < 4)
        return {};
    return out;
}

std::string GenerateRandomPlayerName(const std::string &avoidName)
{
#if CUE_DEV_BOT
    std::uniform_int_distribution<int> srcDist(0, 9);
    if (srcDist(BotChatRng()) < 4)
    {
        std::string jsonStr = CallHostStringStatic("pickNextTopRankerDeckJson");
        if (!jsonStr.empty())
        {
            auto j = nlohmann::json::parse(jsonStr, nullptr, false);
            if (!j.is_discarded() && j.contains("username") && j["username"].is_string())
            {
                std::string cand = SanitizeAsciiName(j["username"].get<std::string>());
                if (!cand.empty() && cand != avoidName)
                    return cand;
            }
        }
    }
#endif

    static constexpr const char *kPrefixes[] = {
        "Nova", "Orion", "Vortex", "Zephyr", "Astra", "Kairo", "Draco", "Solaris",
        "Apex", "Titan", "Lyra", "Chrono", "Nebula", "Valkyrie", "Phoenix", "Cipher",
        "Viper", "Atlas", "Shadow", "Prism", "Cosmos", "Echo", "Maverick", "Zenith",
        "Helios", "Aether", "Cobalt", "Specter", "Rift", "Vanguard", "Polaris", "Pulse",
        "Aegis", "Vector", "Onyx", "Meteor", "Quasar", "Mirage", "Radiant", "Obsidian",
        "Tempest", "Arcturus", "Sovereign"
    };
    static constexpr const char *kSuffixes[] = {
        "Star", "Knight", "Blade", "Wolf", "Hawk", "Fox", "Prime", "Core",
        "Spark", "Flame", "Fang", "Wing", "Crest", "Storm", "Byte", "Drake",
        "Zero", "One", "Pro", "Ace", "Rex", "Lynx", "Sage", "Rune"
    };
    constexpr size_t kNumPre = sizeof(kPrefixes) / sizeof(kPrefixes[0]);
    constexpr size_t kNumSuf = sizeof(kSuffixes) / sizeof(kSuffixes[0]);

    std::uniform_int_distribution<size_t> pDist(0, kNumPre - 1);
    std::uniform_int_distribution<size_t> sDist(0, kNumSuf - 1);
    std::uniform_int_distribution<int> styleDist(0, 2);
    std::uniform_int_distribution<int> numDist(10, 999);

    for (int attempt = 0; attempt < 8; ++attempt)
    {
        std::string cand;
        int st = styleDist(BotChatRng());
        if (st == 0)
            cand = std::string(kPrefixes[pDist(BotChatRng())]) + kSuffixes[sDist(BotChatRng())];
        else if (st == 1)
            cand = std::string(kPrefixes[pDist(BotChatRng())]) + std::to_string(numDist(BotChatRng()));
        else
            cand = std::string(kPrefixes[pDist(BotChatRng())]) + "_" + kSuffixes[sDist(BotChatRng())];

        if (cand.size() > 16)
            cand.resize(16);
        if (cand.size() >= 4 && cand != avoidName)
            return cand;
    }
    return "NovaPrime" + std::to_string(numDist(BotChatRng()));
}

void SetTmpTextSafe(Il2CppObject *tmpObj, const std::string &text)
{
    if (!tmpObj)
        return;
    auto *cls = Il2cpp::GetObjectClass(tmpObj);
    auto *mSet = cls ? FindMethodNG(cls, "set_text", 1) : nullptr;
    if (!mSet)
        return;
    if (auto *s = Il2cpp::NewString(text.c_str()))
    {
        Il2CppException *exc = nullptr;
        void *args[] = {s};
        Il2cpp::RuntimeInvoke(mSet, tmpObj, args, &exc);
    }
}

void RefreshNicknameUiOnMain(const std::string &displayName)
{
    if (auto *nbCls = FindClassSmart("NavBarController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(nbCls, 8);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
                InvokeMethod(obj.get(), "SetNickname", nullptr, 0);
        }
    }

    if (auto *pvCls = FindClassSmart("ProfileViewController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(pvCls, 8);
        for (const auto &obj : snap.objects)
        {
            if (!obj || !UnityObjectAlive(obj.get()))
                continue;
            bool isMe = false;
            if (!ReadValField<bool>(obj.get(), "viewingYourProfile", isMe) || !isMe)
                continue;
            if (auto *s = Il2cpp::NewString(displayName.c_str()))
                WriteStringFieldSafe(obj.get(), "nickname", s);
            SetTmpTextSafe(ReadObjField(obj.get(), "youUsernameLabel"), displayName);
            SetTmpTextSafe(ReadObjField(obj.get(), "usernameLabel"), displayName);
        }
    }
}

void ApplyCustomNicknameOnMain(const std::string &newName, bool refreshUi)
{
    auto *cust = GetCustomerInstanceOnMain();
    if (!cust)
        return;

    std::string target = newName;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (gRealAccountNickname.empty())
        {
            std::string cur = ReadStrField(cust, "iNickname");
            if (!cur.empty() && cur != gCustomNickname)
                gRealAccountNickname = cur;
        }
        if (target.empty())
            target = !gRealAccountNickname.empty() ? gRealAccountNickname : std::string("Player");
    }

    if (auto *s = Il2cpp::NewString(target.c_str()))
    {
        gApplyingCustomNickname.store(true, std::memory_order_release);
        if (auto orig = gOrigSetNickname.load(std::memory_order_acquire))
            orig(cust, s, nullptr);
        else
            WriteStringFieldSafe(cust, "iNickname", s);
        gApplyingCustomNickname.store(false, std::memory_order_release);
    }

    if (refreshUi)
        RefreshNicknameUiOnMain(target);
}

void RefreshXpUiOnMain()
{
    if (auto *nbCls = FindClassSmart("NavBarController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(nbCls, 8);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
                InvokeMethod(obj.get(), "SetXPValue", nullptr, 0);
        }
    }

    if (auto *hhCls = FindClassSmart("HomeHubController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(hhCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
                InvokeMethod(obj.get(), "SharedHomeHubSetup", nullptr, 0);
        }
    }

    if (auto *xpCls = FindClassSmart("XPLevelUpPopupViewV2", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(xpCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (!obj || !UnityObjectAlive(obj.get()))
                continue;
            InvokeMethod(obj.get(), "CalculateXPProgress", nullptr, 0);
            if (auto *scroller = ReadObjField(obj.get(), "scroller"))
            {
                auto *scCls = Il2cpp::GetObjectClass(scroller);
                if (auto *mReload = scCls ? FindMethodNG(scCls, "ReloadData", 1) : nullptr)
                {
                    float pos = 0.0f;
                    void *args[] = {&pos};
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvoke(mReload, scroller, args, &exc);
                }
                else
                {
                    InvokeMethod(scroller, "RefreshActiveCellViews", nullptr, 0);
                }
            }
        }
    }

    if (auto *pvCls = FindClassSmart("ProfileViewController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(pvCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (!obj || !UnityObjectAlive(obj.get()))
                continue;
            bool isMe = false;
            if (ReadValField<bool>(obj.get(), "viewingYourProfile", isMe) && isMe)
            {
                if (auto *cust = GetCustomerInstanceOnMain())
                {
                    if (auto *cp = ReadObjField(cust, "custProfile"))
                    {
                        std::string r = ReadStrField(cp, "rank");
                        std::string rUpper;
                        rUpper.reserve(r.size());
                        for (unsigned char ch : r)
                            rUpper.push_back(static_cast<char>(std::toupper(ch)));
                        SetTmpTextSafe(ReadObjField(obj.get(), "rankLabel"), rUpper);
                    }
                }
            }
        }
    }
}

void ApplyXpTreeStateOnMain(bool refreshUi)
{
    auto *cust = GetCustomerInstanceOnMain();
    if (!cust)
        return;
    auto *custProfile = ReadObjField(cust, "custProfile");
    auto *levelsList = ReadObjField(cust, "levelsList");
    if (!custProfile || !levelsList)
        return;

    int32_t maxLevel = ListGetCount(levelsList);
    if (maxLevel <= 0)
        return;

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (!gRealCustProfile.valid)
        {
            int64_t lv = 1, xp = 0, xpt = 0, xpp = 0;
            ReadIntFieldFlexible(custProfile, "level", lv);
            ReadIntFieldFlexible(custProfile, "xp", xp);
            ReadIntFieldFlexible(custProfile, "xpThreshold", xpt);
            ReadIntFieldFlexible(custProfile, "xpp", xpp);
            gRealCustProfile.level = static_cast<int32_t>(lv);
            gRealCustProfile.xp = xp;
            gRealCustProfile.xpThreshold = xpt;
            gRealCustProfile.xpp = xpp;
            gRealCustProfile.rank = ReadStrField(custProfile, "rank");
            gRealCustProfile.valid = true;
        }
    }

    if (gCfg.unlockXpTree.load(std::memory_order_acquire))
    {
        int64_t maxXp = 0;
        std::string maxRank;
        if (auto *helperCls = FindClassSmart("XPLevelRanksHelper", "Avid.WhiteLabel.Runtime.dll"))
        {
            if (auto *mVt = FindMethodNG(helperCls, "GetVTRankForLevel", 1))
            {
                void *args[] = {&maxLevel};
                Il2CppException *exc = nullptr;
                if (auto *vtRank = Il2cpp::RuntimeInvoke(mVt, nullptr, args, &exc); vtRank && !exc)
                {
                    ReadIntFieldFlexible(vtRank, "xp_threshold", maxXp);
                    maxRank = ReadStrField(vtRank, "rank");
                }
            }
            if (maxRank.empty())
            {
                if (auto *mRk = FindMethodNG(helperCls, "GetRankForLevel", 1))
                {
                    void *args[] = {&maxLevel};
                    Il2CppException *exc = nullptr;
                    if (auto *rs = reinterpret_cast<Il2CppString *>(Il2cpp::RuntimeInvoke(mRk, nullptr, args, &exc)); rs && !exc)
                        maxRank = rs->to_string();
                }
            }
        }
        if (maxRank.empty())
            maxRank = "Olympus Mons";
        if (maxXp <= 0)
            maxXp = 1000000;

        WriteBotResponseIntField(custProfile, "level", maxLevel);
        WriteBotResponseIntField(custProfile, "xp", maxXp);
        WriteBotResponseIntField(custProfile, "xpThreshold", maxXp);
        WriteBotResponseIntField(custProfile, "xpp", 100);
        if (auto *rs = Il2cpp::NewString(maxRank.c_str()))
            WriteStringFieldSafe(custProfile, "rank", rs);

        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gMaxXpLevel = maxLevel;
            gMaxXpRankTitle = maxRank;
        }
        static int32_t sLoggedLevel = -1;
        if (sLoggedLevel != maxLevel)
        {
            sLoggedLevel = maxLevel;
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Unlocked XP Tree: level=%d rank=%s xp=%lld",
                                maxLevel, maxRank.c_str(), static_cast<long long>(maxXp));
        }
    }
    else
    {
        SavedCustProfile snap;
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            snap = gRealCustProfile;
        }
        if (snap.valid)
        {
            WriteBotResponseIntField(custProfile, "level", snap.level);
            WriteBotResponseIntField(custProfile, "xp", snap.xp);
            WriteBotResponseIntField(custProfile, "xpThreshold", snap.xpThreshold);
            WriteBotResponseIntField(custProfile, "xpp", snap.xpp);
            if (auto *rs = Il2cpp::NewString(snap.rank.c_str()))
                WriteStringFieldSafe(custProfile, "rank", rs);
        }
    }

    if (refreshUi)
        RefreshXpUiOnMain();
}

void OpenXpTreePopupOnMain()
{
    ApplyXpTreeStateOnMain(true);
    if (auto *hhCls = FindClassSmart("HomeHubController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(hhCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
            {
                InvokeMethod(obj.get(), "XPButtonPressed", nullptr, 0);
                return;
            }
        }
    }
}

void Hook_SetNickname(void *self, Il2CppString *val, const MethodInfo *method)
{
    if (!gApplyingCustomNickname.load(std::memory_order_acquire))
    {
        try
        {
            std::string incoming = val ? val->to_string() : std::string{};
            std::string customCopy;
            {
                std::lock_guard<std::mutex> lock(gDevClickMtx);
                if (!incoming.empty() && incoming != gCustomNickname)
                    gRealAccountNickname = incoming;
                customCopy = gCustomNickname;
            }
            if (!customCopy.empty() && incoming != customCopy)
            {
                if (auto *overrideStr = Il2cpp::NewString(customCopy.c_str()))
                    val = overrideStr;
            }
        }
        catch (...)
        {
        }
    }
    if (auto orig = gOrigSetNickname.load(std::memory_order_acquire))
        orig(self, val, method);
}

void Hook_CustProfileChanged(void *self, Il2CppObject *sender, Il2CppObject *args, const MethodInfo *method)
{
    if (auto orig = gOrigCustProfileChanged.load(std::memory_order_acquire))
        orig(self, sender, args, method);

    try
    {
        if (auto *cust = GetCustomerInstanceOnMain())
        {
            *reinterpret_cast<int64_t *>(reinterpret_cast<uintptr_t>(cust) + 0x108) = 9999;
            if (auto *cp = ReadObjField(cust, "custProfile"))
            {
                int64_t lv = 1, xp = 0, xpt = 0, xpp = 0;
                ReadIntFieldFlexible(cp, "level", lv);
                ReadIntFieldFlexible(cp, "xp", xp);
                ReadIntFieldFlexible(cp, "xpThreshold", xpt);
                ReadIntFieldFlexible(cp, "xpp", xpp);
                std::string rk = ReadStrField(cp, "rank");
                std::lock_guard<std::mutex> lock(gDevClickMtx);
                int32_t maxLv = gMaxXpLevel;
                if (maxLv <= 0 || lv < maxLv || rk != gMaxXpRankTitle)
                {
                    gRealCustProfile.level = static_cast<int32_t>(lv);
                    gRealCustProfile.xp = xp;
                    gRealCustProfile.xpThreshold = xpt;
                    gRealCustProfile.xpp = xpp;
                    gRealCustProfile.rank = rk;
                    gRealCustProfile.valid = true;
                }
            }
        }
        if (gCfg.unlockXpTree.load(std::memory_order_acquire))
            ApplyXpTreeStateOnMain(true);
    }
    catch (...)
    {
    }
}

void Hook_XpCalculateProgress(void *self, const MethodInfo *method)
{
    try
    {
        if (gCfg.unlockXpTree.load(std::memory_order_acquire))
            ApplyXpTreeStateOnMain(false);
    }
    catch (...)
    {
    }
    if (auto orig = gOrigXpCalcProgress.load(std::memory_order_acquire))
        orig(self, method);
}

static std::unordered_set<int32_t> gClaimedXpLevels;
static std::atomic<void *> gLastXpPopup{nullptr};
static std::atomic<void (*)(void *, int32_t, const MethodInfo *)> gOrigXpClaimButton{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigClaimLevelRewardSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigClaimLevelRewardError{nullptr};
static std::atomic<bool> gBatchClaimRunning{false};
static std::atomic<void *> gBatchClaimReq{nullptr};
static std::atomic<int32_t> gBatchClaimNextLv{1};
static std::atomic<int32_t> gBatchClaimMaxLv{110};
static std::atomic<int32_t> gBatchClaimOk{0};
static std::atomic<int32_t> gBatchClaimSkip{0};
static std::string gBatchClaimStatus;
static std::atomic<bool> gBatchPackRunning{false};
static std::atomic<void *> gBatchPackReq{nullptr};
static std::atomic<int32_t> gBatchPackCurId{0};
static std::atomic<int32_t> gBatchPackIdx{0};
static std::atomic<int32_t> gBatchPackTotal{0};
static std::atomic<int32_t> gBatchPackOk{0};
static std::atomic<int32_t> gBatchPackSkip{0};
static std::vector<int32_t> gBatchPackIds;
static std::string gBatchPackStatus;
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigOpenPackSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigOpenPackError{nullptr};
static std::atomic<bool> gBatchUnprotRunning{false};
static std::atomic<void *> gBatchUnprotReq{nullptr};
static std::atomic<int32_t> gBatchUnprotCurId{0};
static std::atomic<int32_t> gBatchUnprotIdx{0};
static std::atomic<int32_t> gBatchUnprotTotal{0};
static std::atomic<int32_t> gBatchUnprotOk{0};
static std::atomic<int32_t> gBatchUnprotSkip{0};
static std::vector<int32_t> gBatchUnprotIds;
static std::string gBatchUnprotStatus;
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigUnprotSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigUnprotError{nullptr};
static std::atomic<bool> gBatchRefRunning{false};
static std::atomic<void *> gBatchRefStatusReq{nullptr};
static std::atomic<void *> gBatchRefClaimReq{nullptr};
static std::atomic<int64_t> gBatchRefCurThreshold{0};
static std::atomic<int32_t> gBatchRefIdx{0};
static std::atomic<int32_t> gBatchRefTotal{0};
static std::atomic<int32_t> gBatchRefOk{0};
static std::atomic<int32_t> gBatchRefSkip{0};
static std::vector<int64_t> gBatchRefThresholds;
static std::string gBatchRefStatus;
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigRefStatusSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigRefStatusError{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigRefClaimSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigRefClaimError{nullptr};
static void (*gFnNodeEnableMainButton)(void *, const MethodInfo *) = nullptr;
static void (*gFnNodeDisableMainButton)(void *, const MethodInfo *) = nullptr;
static void (*gFnNodeShowTick)(void *, const MethodInfo *) = nullptr;
static void (*gFnNodeHideNextObjectiveText)(void *, const MethodInfo *) = nullptr;
static void (*gFnNodeSetCompleteBg)(void *, const MethodInfo *) = nullptr;
static std::atomic<void (*)(void *, const MethodInfo *)> gOrigCellSetupClaimButton{nullptr};
static std::atomic<void (*)(void *, const MethodInfo *)> gOrigCellRefreshView{nullptr};
static void (*gFnNewDeckButtonPressedInner)(void *, const MethodInfo *) = nullptr;
static std::atomic<void (*)(void *, const MethodInfo *)> gOrigNewDeckButtonPressed{nullptr};
static std::atomic<void (*)(void *, const MethodInfo *)> gOrigDeckGetRequiredViewValues{nullptr};
static std::atomic<int32_t (*)(const MethodInfo *)> gOrigGetDeckSlotMax{nullptr};
static std::atomic<int32_t (*)(const MethodInfo *)> gOrigGetPaidDeckSlotMax{nullptr};

static void ApplyNodeClaimedVisual(void *nodeView)
{
    if (!nodeView)
        return;
    if (gFnNodeDisableMainButton)
        gFnNodeDisableMainButton(nodeView, nullptr);
    if (gFnNodeHideNextObjectiveText)
        gFnNodeHideNextObjectiveText(nodeView, nullptr);
    if (gFnNodeSetCompleteBg)
        gFnNodeSetCompleteBg(nodeView, nullptr);
    if (gFnNodeShowTick)
        gFnNodeShowTick(nodeView, nullptr);
}

static int32_t ReadCellLevel(void *cell)
{
    void *vtRank = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(cell) + 0x58);
    if (vtRank)
        return *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(vtRank) + 0x10);
    return *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(cell) + 0x68);
}

uint8_t Hook_XpIsLevelReadyToClaim(void *self, int32_t level, const MethodInfo *method)
{
    if (gCfg.unlockXpTree.load(std::memory_order_acquire))
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        return gClaimedXpLevels.count(level) ? 0 : 1;
    }
    if (auto orig = gOrigXpIsLevelReady.load(std::memory_order_acquire))
        return orig(self, level, method);
    return 0;
}

static void Hook_CellSetupClaimButton(void *self, const MethodInfo *method)
{
    if (gCfg.unlockXpTree.load(std::memory_order_acquire) && self)
    {
        void *nodeView = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(self) + 0x50);
        if (nodeView)
        {
            int32_t lv = ReadCellLevel(self);
            bool claimed = false;
            {
                std::lock_guard<std::mutex> lock(gDevClickMtx);
                claimed = gClaimedXpLevels.count(lv) != 0;
            }
            if (!claimed)
            {
                if (gFnNodeEnableMainButton)
                    gFnNodeEnableMainButton(nodeView, nullptr);
                return;
            }
            ApplyNodeClaimedVisual(nodeView);
            return;
        }
    }
    if (auto orig = gOrigCellSetupClaimButton.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_CellRefreshView(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigCellRefreshView.load(std::memory_order_acquire))
        orig(self, method);
    if (gCfg.unlockXpTree.load(std::memory_order_acquire) && self)
    {
        void *nodeView = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(self) + 0x50);
        int32_t lv = ReadCellLevel(self);
        bool claimed = false;
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            claimed = gClaimedXpLevels.count(lv) != 0;
        }
        if (claimed)
            ApplyNodeClaimedVisual(nodeView);
    }
}

static void Hook_XpClaimRewardButtonPresssed(void *self, int32_t level, const MethodInfo *method)
{
    gLastXpPopup.store(self, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "XPLevelUpPopupViewV2::ClaimRewardButtonPresssed(popup=%p, level=%d)", self, level);
    if (auto orig = gOrigXpClaimButton.load(std::memory_order_acquire))
        orig(self, level, method);
}

static Il2CppObject *FindBatchCoroutineHostOnMain()
{
    const char *candidates[] = {"CustomerManager", "HomeHubController", "XPLevelUpPopupViewV2"};
    for (const char *clsName : candidates)
    {
        if (auto *cls = FindClassSmart(clsName, "Avid.WhiteLabel.Runtime.dll"))
        {
            auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(cls, 4);
            for (const auto &obj : snap.objects)
            {
                if (obj && UnityObjectAlive(obj.get()))
                    return obj.get();
            }
        }
    }
    return nullptr;
}

static void RefreshAfterBatchClaimOnMain()
{
    void *popup = gLastXpPopup.load(std::memory_order_acquire);
    if (popup && UnityObjectAlive(reinterpret_cast<Il2CppObject *>(popup)))
    {
        void *scroller = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(popup) + 0x30);
        if (scroller && UnityObjectAlive(reinterpret_cast<Il2CppObject *>(scroller)))
            InvokeMethod(reinterpret_cast<Il2CppObject *>(scroller), "RefreshActiveCellViews", nullptr, 0);
    }
    RefreshXpUiOnMain();
}

static bool IsXpLevelUpCardMilestone(int32_t lv)
{
    static constexpr int32_t kMilestones[] = {9, 14, 19, 29, 34, 39, 55, 59, 64, 69, 74, 79, 85, 90, 95, 100, 105, 110};
    for (int32_t m : kMilestones)
        if (m == lv)
            return true;
    return false;
}

static void StepBatchXpClaimOnMain()
{
    if (!gBatchClaimRunning.load(std::memory_order_acquire))
    {
        gBatchClaimReq.store(nullptr, std::memory_order_release);
        return;
    }

    int32_t maxLv = gBatchClaimMaxLv.load(std::memory_order_acquire);
    int32_t lv = gBatchClaimNextLv.fetch_add(1, std::memory_order_acq_rel);
    while (lv <= maxLv && gCfg.skipXpLevelCards.load(std::memory_order_acquire) && IsXpLevelUpCardMilestone(lv))
    {
        gBatchClaimSkip.fetch_add(1, std::memory_order_acq_rel);
        lv = gBatchClaimNextLv.fetch_add(1, std::memory_order_acq_rel);
    }
    int32_t ok = gBatchClaimOk.load(std::memory_order_acquire);
    int32_t skip = gBatchClaimSkip.load(std::memory_order_acquire);

    if (lv > maxLv)
    {
        gBatchClaimRunning.store(false, std::memory_order_release);
        gBatchClaimReq.store(nullptr, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchClaimStatus = "Done: " + std::to_string(ok) + " claimed, " + std::to_string(skip) + " skipped";
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch XP Claim finished: ok=%d skip=%d", ok, skip);
        RefreshAfterBatchClaimOnMain();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchClaimStatus = "Claiming Lv." + std::to_string(lv) + "/" + std::to_string(maxLv) +
                            " (OK:" + std::to_string(ok) + " Skip:" + std::to_string(skip) + ")";
    }

    auto failStop = [](const char *why) {
        gBatchClaimReq.store(nullptr, std::memory_order_release);
        gBatchClaimRunning.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchClaimStatus = std::string("Error: ") + why;
        }
        __android_log_print(ANDROID_LOG_ERROR, "CueMenu", "Batch XP Claim aborted: %s", why);
    };

    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    if (!host)
    {
        failStop("No alive MonoBehaviour host");
        return;
    }

    auto *clrCls = FindClassSmart("ClaimLevelRewardRequest", "Avid.WhiteLabel.Runtime.dll");
    MethodInfo *mCtor = clrCls ? FindMethodNG(clrCls, ".ctor", 0) : nullptr;
    MethodInfo *mClaim = clrCls ? FindMethodNG(clrCls, "ClaimLevelReward", 2) : nullptr;
    MethodInfo *mStartCoro = FindMethodNG(host->klass, "StartCoroutineManaged2", 1);
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("UnityEngine.MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }
    if (!clrCls || !mCtor || !mClaim || !mStartCoro)
    {
        failStop("Missing ClaimLevelRewardRequest/StartCoroutineManaged2");
        return;
    }

    Il2CppObject *req = Il2cpp::NewObject(clrCls);
    if (!req)
    {
        failStop("NewObject(ClaimLevelRewardRequest) failed");
        return;
    }

    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    if (exc)
    {
        failStop("ClaimLevelRewardRequest..ctor threw exception");
        return;
    }

    *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(req) + 0x70) = lv;
    gBatchClaimReq.store(req, std::memory_order_release);

    void *claimArgs[] = {&lv, nullptr};
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mClaim, req, claimArgs, &exc);
    if (exc || !enumerator)
    {
        failStop("ClaimLevelReward(level, null) failed");
        return;
    }

    void *coroArgs[] = {enumerator};
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    if (exc)
    {
        failStop("StartCoroutineManaged2 threw exception");
        return;
    }
}

static void StartBatchXpClaimOnMain()
{
    if (gBatchClaimRunning.load(std::memory_order_acquire))
        return;

    gCfg.unlockXpTree.store(true, std::memory_order_release);
    ApplyXpTreeStateOnMain(false);

    int32_t maxLv = 110;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (gMaxXpLevel > 0)
            maxLv = gMaxXpLevel;
    }

    gBatchClaimNextLv.store(1, std::memory_order_release);
    gBatchClaimMaxLv.store(maxLv, std::memory_order_release);
    gBatchClaimOk.store(0, std::memory_order_release);
    gBatchClaimSkip.store(0, std::memory_order_release);
    gBatchClaimReq.store(nullptr, std::memory_order_release);
    gBatchClaimRunning.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch XP Claim started: 1..%d", maxLv);
    StepBatchXpClaimOnMain();
}

static void Hook_ClaimLevelRewardSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gBatchClaimReq.load(std::memory_order_acquire))
    {
        int32_t lv = *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(self) + 0x70);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gClaimedXpLevels.insert(lv);
        }
        gBatchClaimOk.fetch_add(1, std::memory_order_relaxed);
        gBatchClaimReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch XP Claim OK: level=%d", lv);
        StepBatchXpClaimOnMain();
        return;
    }
    if (auto orig = gOrigClaimLevelRewardSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_ClaimLevelRewardError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gBatchClaimReq.load(std::memory_order_acquire))
    {
        int32_t lv = *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(self) + 0x70);
        gBatchClaimSkip.fetch_add(1, std::memory_order_relaxed);
        gBatchClaimReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch XP Claim skip/err: level=%d", lv);
        StepBatchXpClaimOnMain();
        return;
    }

    int32_t levelToClaim = -1;
    if (gCfg.unlockXpTree.load(std::memory_order_acquire) && self)
    {
        levelToClaim = *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(self) + 0x70);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "ClaimLevelRewardError intercepted for level=%d", levelToClaim);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gClaimedXpLevels.insert(levelToClaim);
        }
    }
    if (auto orig = gOrigClaimLevelRewardError.load(std::memory_order_acquire))
        orig(self, error, method);

    if (levelToClaim >= 0)
    {
        void *popup = gLastXpPopup.load(std::memory_order_acquire);
        if (popup && UnityObjectAlive(reinterpret_cast<Il2CppObject *>(popup)))
        {
            void *scroller = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(popup) + 0x30);
            if (scroller && UnityObjectAlive(reinterpret_cast<Il2CppObject *>(scroller)))
            {
                InvokeMethod(reinterpret_cast<Il2CppObject *>(scroller), "RefreshActiveCellViews", nullptr, 0);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Refreshed XP scroller cells after claiming level=%d", levelToClaim);
            }
        }
    }
}

static bool ExtractPackIdFromDict(Il2CppObject *dictObj, int32_t &outId)
{
    if (!dictObj)
        return false;
    auto *cls = Il2cpp::GetObjectClass(dictObj);
    MethodInfo *mContains = FindMethodNG(cls, "ContainsKey", 1);
    MethodInfo *mGetItem = FindMethodNG(cls, "get_Item", 1);
    if (!mContains || !mGetItem)
        return false;

    const char *keys[] = {"id", "pack_id", "packId", "packID"};
    for (const char *k : keys)
    {
        auto *keyStr = Il2cpp::NewString(k);
        if (!keyStr)
            continue;
        Il2CppException *exc = nullptr;
        void *cArgs[] = {keyStr};
        auto *hasObj = Il2cpp::RuntimeInvoke(mContains, dictObj, cArgs, &exc);
        if (exc || !hasObj || Il2cpp::GetUnboxedValue<uint8_t>(hasObj) == 0)
            continue;

        void *gArgs[] = {keyStr};
        Il2CppObject *valObj = Il2cpp::RuntimeInvoke(mGetItem, dictObj, gArgs, &exc);
        if (exc || !valObj)
            continue;

        auto *valCls = Il2cpp::GetObjectClass(valObj);
        const char *cn = valCls ? Il2cpp::GetClassName(valCls) : nullptr;
        int64_t parsed = -1;
        if (cn && std::strcmp(cn, "Int32") == 0)
            parsed = Il2cpp::GetUnboxedValue<int32_t>(valObj);
        else if (cn && std::strcmp(cn, "Int64") == 0)
            parsed = Il2cpp::GetUnboxedValue<int64_t>(valObj);
        else if (cn && std::strcmp(cn, "UInt32") == 0)
            parsed = static_cast<int64_t>(Il2cpp::GetUnboxedValue<uint32_t>(valObj));
        else if (cn && std::strcmp(cn, "UInt64") == 0)
            parsed = static_cast<int64_t>(Il2cpp::GetUnboxedValue<uint64_t>(valObj));
        else if (cn && std::strcmp(cn, "Double") == 0)
            parsed = static_cast<int64_t>(Il2cpp::GetUnboxedValue<double>(valObj));
        else if (cn && std::strcmp(cn, "Single") == 0)
            parsed = static_cast<int64_t>(Il2cpp::GetUnboxedValue<float>(valObj));
        else if (cn && std::strcmp(cn, "String") == 0)
        {
            std::string txt = reinterpret_cast<Il2CppString *>(valObj)->to_string();
            try
            {
                if (!txt.empty())
                    parsed = std::stoll(txt);
            }
            catch (...)
            {
            }
        }
        if (parsed > 0 && parsed <= 0x7FFFFFFF)
        {
            outId = static_cast<int32_t>(parsed);
            return true;
        }
    }
    return false;
}

static void StepBatchOpenPacksOnMain()
{
    if (!gBatchPackRunning.load(std::memory_order_acquire))
    {
        gBatchPackReq.store(nullptr, std::memory_order_release);
        return;
    }

    int32_t idx = gBatchPackIdx.fetch_add(1, std::memory_order_acq_rel);
    int32_t total = gBatchPackTotal.load(std::memory_order_acquire);
    int32_t ok = gBatchPackOk.load(std::memory_order_acquire);
    int32_t skip = gBatchPackSkip.load(std::memory_order_acquire);

    if (idx >= total)
    {
        gBatchPackRunning.store(false, std::memory_order_release);
        gBatchPackReq.store(nullptr, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchPackStatus = "Done: " + std::to_string(ok) + " opened, " + std::to_string(skip) + " skipped";
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch OpenPack finished: ok=%d skip=%d", ok, skip);
        if (auto *hhCls = FindClassSmart("HomeHubController", "Avid.WhiteLabel.Runtime.dll"))
        {
            auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(hhCls, 4);
            for (const auto &obj : snap.objects)
            {
                if (obj && UnityObjectAlive(obj.get()))
                {
                    InvokeMethod(obj.get(), "CheckForUnopenedPacks", nullptr, 0);
                    break;
                }
            }
        }
        return;
    }

    int32_t packId = 0;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (idx >= 0 && static_cast<size_t>(idx) < gBatchPackIds.size())
            packId = gBatchPackIds[idx];
    }
    gBatchPackCurId.store(packId, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchPackStatus = "Opening Pack " + std::to_string(idx + 1) + "/" + std::to_string(total) +
                           " (ID:" + std::to_string(packId) + " OK:" + std::to_string(ok) +
                           " Skip:" + std::to_string(skip) + ")";
    }

    auto failStop = [](const char *why) {
        gBatchPackReq.store(nullptr, std::memory_order_release);
        gBatchPackRunning.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchPackStatus = std::string("Error: ") + why;
        }
        __android_log_print(ANDROID_LOG_ERROR, "CueMenu", "Batch OpenPack aborted: %s", why);
    };

    if (packId <= 0)
    {
        failStop("Invalid packId");
        return;
    }

    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    if (!host)
    {
        failStop("No alive MonoBehaviour host");
        return;
    }

    auto *oprCls = FindClassSmart("OpenPackRequest", "Avid.WhiteLabel.Runtime.dll");
    MethodInfo *mCtor = oprCls ? FindMethodNG(oprCls, ".ctor", 0) : nullptr;
    MethodInfo *mOpen = oprCls ? FindMethodNG(oprCls, "OpenPack", 2) : nullptr;
    MethodInfo *mStartCoro = FindMethodNG(host->klass, "StartCoroutineManaged2", 1);
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("UnityEngine.MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }
    if (!oprCls || !mCtor || !mOpen || !mStartCoro)
    {
        failStop("Missing OpenPackRequest/StartCoroutineManaged2");
        return;
    }

    Il2CppObject *req = Il2cpp::NewObject(oprCls);
    if (!req)
    {
        failStop("NewObject(OpenPackRequest) failed");
        return;
    }

    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    if (exc)
    {
        failStop("OpenPackRequest..ctor threw exception");
        return;
    }

    gBatchPackReq.store(req, std::memory_order_release);

    void *openArgs[] = {&packId, nullptr};
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mOpen, req, openArgs, &exc);
    if (exc || !enumerator)
    {
        failStop("OpenPack(packID, null) failed");
        return;
    }

    void *coroArgs[] = {enumerator};
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    if (exc)
    {
        failStop("StartCoroutineManaged2 threw exception");
        return;
    }
}

static void StartBatchOpenPacksOnMain()
{
    if (gBatchPackRunning.load(std::memory_order_acquire))
        return;

    Il2CppObject *hh = nullptr;
    if (auto *hhCls = FindClassSmart("HomeHubController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(hhCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
            {
                hh = obj.get();
                break;
            }
        }
    }
    if (!hh)
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchPackStatus = "No unopened packs found (open Home Hub first)";
        return;
    }

    Il2CppObject *packsList = ReadObjField(hh, "packs");
    if (!packsList)
        packsList = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(hh) + 0x240);

    std::vector<int32_t> ids;
    int32_t count = packsList ? ListGetCount(packsList) : 0;
    for (int32_t i = 0; i < count; ++i)
    {
        Il2CppObject *dictObj = ListGetItem(packsList, i);
        int32_t pid = 0;
        if (ExtractPackIdFromDict(dictObj, pid))
            ids.push_back(pid);
    }

    if (ids.empty())
    {
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchPackStatus = "No unopened packs found (open Home Hub first)";
        }
        InvokeMethod(hh, "CheckForUnopenedPacks", nullptr, 0);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchPackIds = std::move(ids);
        count = static_cast<int32_t>(gBatchPackIds.size());
    }

    gBatchPackIdx.store(0, std::memory_order_release);
    gBatchPackTotal.store(count, std::memory_order_release);
    gBatchPackOk.store(0, std::memory_order_release);
    gBatchPackSkip.store(0, std::memory_order_release);
    gBatchPackCurId.store(0, std::memory_order_release);
    gBatchPackReq.store(nullptr, std::memory_order_release);
    gBatchPackRunning.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch OpenPack started: count=%d", count);
    StepBatchOpenPacksOnMain();
}

static void Hook_OpenPackSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gBatchPackReq.load(std::memory_order_acquire))
    {
        int32_t pid = gBatchPackCurId.load(std::memory_order_acquire);
        gBatchPackOk.fetch_add(1, std::memory_order_relaxed);
        gBatchPackReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch OpenPack OK: packId=%d", pid);
        StepBatchOpenPacksOnMain();
        return;
    }
    if (auto orig = gOrigOpenPackSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_OpenPackError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gBatchPackReq.load(std::memory_order_acquire))
    {
        int32_t pid = gBatchPackCurId.load(std::memory_order_acquire);
        gBatchPackSkip.fetch_add(1, std::memory_order_relaxed);
        gBatchPackReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch OpenPack skip/err: packId=%d", pid);
        StepBatchOpenPacksOnMain();
        return;
    }
    if (auto orig = gOrigOpenPackError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static Il2CppObject *FindCardSummaryManagerOnMain()
{
    if (auto *csmCls = FindClassSmart("CardSummaryManager", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mInst = FindMethodNG(csmCls, "get_Instance", 0))
        {
            Il2CppException *exc = nullptr;
            if (auto *inst = Il2cpp::RuntimeInvoke(mInst, nullptr, nullptr, &exc); inst && !exc)
                return inst;
        }
    }
    if (auto *cust = GetCustomerInstanceOnMain())
    {
        if (auto *csm = InvokeMethod(cust, "get_cardSummaryManager", nullptr, 0))
            return csm;
        if (auto *csm = ReadObjField(cust, "_cardSummaryManager"))
            return csm;
    }
    return nullptr;
}

static void StepBatchUnprotectOnMain()
{
    if (!gBatchUnprotRunning.load(std::memory_order_acquire))
    {
        gBatchUnprotReq.store(nullptr, std::memory_order_release);
        return;
    }

    int32_t idx = gBatchUnprotIdx.fetch_add(1, std::memory_order_acq_rel);
    int32_t total = gBatchUnprotTotal.load(std::memory_order_acquire);
    int32_t ok = gBatchUnprotOk.load(std::memory_order_acquire);
    int32_t skip = gBatchUnprotSkip.load(std::memory_order_acquire);

    if (idx >= total)
    {
        gBatchUnprotRunning.store(false, std::memory_order_release);
        gBatchUnprotReq.store(nullptr, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchUnprotStatus = "Done: " + std::to_string(ok) + " unlocked, " + std::to_string(skip) + " skipped";
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Unprotect finished: ok=%d skip=%d", ok, skip);
        if (auto *csm = FindCardSummaryManagerOnMain())
        {
            void *updArgs[] = {nullptr};
            InvokeMethod(csm, "UpdateCardSummary", updArgs, 1);
        }
        return;
    }

    int32_t cmid = 0;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (idx >= 0 && static_cast<size_t>(idx) < gBatchUnprotIds.size())
            cmid = gBatchUnprotIds[idx];
    }
    gBatchUnprotCurId.store(cmid, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchUnprotStatus = "Unlocking " + std::to_string(idx + 1) + "/" + std::to_string(total) +
                             " (CMID:" + std::to_string(cmid) + " OK:" + std::to_string(ok) +
                             " Skip:" + std::to_string(skip) + ")";
    }

    auto failStop = [](const char *why) {
        gBatchUnprotReq.store(nullptr, std::memory_order_release);
        gBatchUnprotRunning.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchUnprotStatus = std::string("Error: ") + why;
        }
        __android_log_print(ANDROID_LOG_ERROR, "CueMenu", "Batch Unprotect aborted: %s", why);
    };

    if (cmid <= 0)
    {
        failStop("Invalid cmid");
        return;
    }

    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    if (!host)
    {
        failStop("No alive MonoBehaviour host");
        return;
    }

    auto *uCls = FindClassSmart("UnprotectAllCardRequest", "Avid.WhiteLabel.Runtime.dll");
    MethodInfo *mCtor = uCls ? FindMethodNG(uCls, ".ctor", 0) : nullptr;
    MethodInfo *mUnprot = uCls ? FindMethodNG(uCls, "UnprotectAllForThisCard", 2) : nullptr;
    MethodInfo *mStartCoro = FindMethodNG(host->klass, "StartCoroutineManaged2", 1);
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("UnityEngine.MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }
    if (!uCls || !mCtor || !mUnprot || !mStartCoro)
    {
        failStop("Missing UnprotectAllCardRequest/StartCoroutineManaged2");
        return;
    }

    Il2CppObject *req = Il2cpp::NewObject(uCls);
    if (!req)
    {
        failStop("NewObject(UnprotectAllCardRequest) failed");
        return;
    }

    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    if (exc)
    {
        failStop("UnprotectAllCardRequest..ctor threw exception");
        return;
    }

    gBatchUnprotReq.store(req, std::memory_order_release);

    void *unprotArgs[] = {&cmid, nullptr};
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mUnprot, req, unprotArgs, &exc);
    if (exc || !enumerator)
    {
        failStop("UnprotectAllForThisCard(cmid, null) failed");
        return;
    }

    void *coroArgs[] = {enumerator};
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    if (exc)
    {
        failStop("StartCoroutineManaged2 threw exception");
        return;
    }
}

static void StartBatchUnprotectOnMain()
{
    if (gBatchUnprotRunning.load(std::memory_order_acquire))
        return;

    Il2CppObject *csm = FindCardSummaryManagerOnMain();
    if (!csm)
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchUnprotStatus = "CardSummaryManager unavailable";
        return;
    }

    Il2CppObject *list = InvokeMethod(csm, "GetProtectedCMIDs", nullptr, 0);
    std::vector<int32_t> ids;
    int32_t count = list ? ListGetCount(list) : 0;
    for (int32_t i = 0; i < count; ++i)
    {
        Il2CppObject *itemObj = ListGetItem(list, i);
        if (!itemObj)
            continue;
        int32_t cmid = Il2cpp::GetUnboxedValue<int32_t>(itemObj);
        if (cmid > 0)
            ids.push_back(cmid);
    }

    if (ids.empty())
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchUnprotStatus = "No protected cards found";
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchUnprotIds = std::move(ids);
        count = static_cast<int32_t>(gBatchUnprotIds.size());
    }

    gBatchUnprotIdx.store(0, std::memory_order_release);
    gBatchUnprotTotal.store(count, std::memory_order_release);
    gBatchUnprotOk.store(0, std::memory_order_release);
    gBatchUnprotSkip.store(0, std::memory_order_release);
    gBatchUnprotCurId.store(0, std::memory_order_release);
    gBatchUnprotReq.store(nullptr, std::memory_order_release);
    gBatchUnprotRunning.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Unprotect started: count=%d", count);
    StepBatchUnprotectOnMain();
}

static void Hook_UnprotSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gBatchUnprotReq.load(std::memory_order_acquire))
    {
        int32_t cmid = gBatchUnprotCurId.load(std::memory_order_acquire);
        gBatchUnprotOk.fetch_add(1, std::memory_order_relaxed);
        gBatchUnprotReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Unprotect OK: cmid=%d", cmid);
        StepBatchUnprotectOnMain();
        return;
    }
    if (auto orig = gOrigUnprotSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_UnprotError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gBatchUnprotReq.load(std::memory_order_acquire))
    {
        int32_t cmid = gBatchUnprotCurId.load(std::memory_order_acquire);
        gBatchUnprotSkip.fetch_add(1, std::memory_order_relaxed);
        gBatchUnprotReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Unprotect skip/err: cmid=%d", cmid);
        StepBatchUnprotectOnMain();
        return;
    }
    if (auto orig = gOrigUnprotError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static void CollectThresholdsFromJson(const nlohmann::json &node, std::vector<int64_t> &out)
{
    if (node.is_object())
    {
        if (node.contains("threshold"))
        {
            const auto &tv = node["threshold"];
            int64_t val = 0;
            if (tv.is_number_integer())
                val = tv.get<int64_t>();
            else if (tv.is_string())
            {
                try { val = std::stoll(tv.get<std::string>()); } catch (...) {}
            }
            if (val > 0 && std::find(out.begin(), out.end(), val) == out.end())
                out.push_back(val);
        }
        for (auto it = node.begin(); it != node.end(); ++it)
            CollectThresholdsFromJson(it.value(), out);
    }
    else if (node.is_array())
    {
        for (const auto &item : node)
            CollectThresholdsFromJson(item, out);
    }
}

static void StepBatchRefClaimOnMain()
{
    if (!gBatchRefRunning.load(std::memory_order_acquire))
    {
        gBatchRefClaimReq.store(nullptr, std::memory_order_release);
        return;
    }

    int32_t idx = gBatchRefIdx.fetch_add(1, std::memory_order_acq_rel);
    int32_t total = gBatchRefTotal.load(std::memory_order_acquire);
    int32_t ok = gBatchRefOk.load(std::memory_order_acquire);
    int32_t skip = gBatchRefSkip.load(std::memory_order_acquire);

    if (idx >= total)
    {
        gBatchRefRunning.store(false, std::memory_order_release);
        gBatchRefClaimReq.store(nullptr, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchRefStatus = "Done: " + std::to_string(ok) + " claimed, " + std::to_string(skip) + " skipped";
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Referral Claim finished: ok=%d skip=%d", ok, skip);
        return;
    }

    int64_t thresh = 0;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (idx >= 0 && static_cast<size_t>(idx) < gBatchRefThresholds.size())
            thresh = gBatchRefThresholds[idx];
    }
    gBatchRefCurThreshold.store(thresh, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchRefStatus = "Claiming Ref " + std::to_string(idx + 1) + "/" + std::to_string(total) +
                          " (Tier:" + std::to_string(thresh) + " OK:" + std::to_string(ok) +
                          " Skip:" + std::to_string(skip) + ")";
    }

    auto failStop = [](const char *why) {
        gBatchRefClaimReq.store(nullptr, std::memory_order_release);
        gBatchRefRunning.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(gDevClickMtx);
            gBatchRefStatus = std::string("Error: ") + why;
        }
        __android_log_print(ANDROID_LOG_ERROR, "CueMenu", "Batch Referral Claim aborted: %s", why);
    };

    if (thresh <= 0)
    {
        failStop("Invalid threshold");
        return;
    }

    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    if (!host)
    {
        failStop("No alive MonoBehaviour host");
        return;
    }

    auto *rtcCls = FindClassSmart("ReferralTierClaimRequest", "Avid.WhiteLabel.Runtime.dll");
    MethodInfo *mCtor = rtcCls ? FindMethodNG(rtcCls, ".ctor", 0) : nullptr;
    MethodInfo *mClaim = rtcCls ? FindMethodNG(rtcCls, "ClaimReferralReward", 3) : nullptr;
    MethodInfo *mStartCoro = FindMethodNG(host->klass, "StartCoroutineManaged2", 1);
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("UnityEngine.MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }
    if (!rtcCls || !mCtor || !mClaim || !mStartCoro)
    {
        failStop("Missing ReferralTierClaimRequest/StartCoroutineManaged2");
        return;
    }

    Il2CppObject *req = Il2cpp::NewObject(rtcCls);
    if (!req)
    {
        failStop("NewObject(ReferralTierClaimRequest) failed");
        return;
    }

    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    if (exc)
    {
        failStop("ReferralTierClaimRequest..ctor threw exception");
        return;
    }

    gBatchRefClaimReq.store(req, std::memory_order_release);

    int32_t channelID = 100;
    void *claimArgs[] = {&channelID, &thresh, nullptr};
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mClaim, req, claimArgs, &exc);
    if (exc || !enumerator)
    {
        failStop("ClaimReferralReward(100, thresh, null) failed");
        return;
    }

    void *coroArgs[] = {enumerator};
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    if (exc)
    {
        failStop("StartCoroutineManaged2 threw exception");
        return;
    }
}

static void LaunchRefClaimListOnMain(std::vector<int64_t> thresholds)
{
    if (thresholds.empty())
        thresholds = {1, 2, 3, 5, 10, 15, 20, 25, 30, 40, 50};
    else
        std::sort(thresholds.begin(), thresholds.end());

    int32_t count = static_cast<int32_t>(thresholds.size());
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchRefThresholds = std::move(thresholds);
    }

    gBatchRefIdx.store(0, std::memory_order_release);
    gBatchRefTotal.store(count, std::memory_order_release);
    gBatchRefOk.store(0, std::memory_order_release);
    gBatchRefSkip.store(0, std::memory_order_release);
    gBatchRefCurThreshold.store(0, std::memory_order_release);
    gBatchRefClaimReq.store(nullptr, std::memory_order_release);
    gBatchRefRunning.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Referral Claim started: count=%d", count);
    StepBatchRefClaimOnMain();
}

static void StartBatchRefClaimOnMain()
{
    if (gBatchRefRunning.load(std::memory_order_acquire))
        return;

    std::vector<int64_t> thresholds;
    if (auto *ivCls = FindClassSmart("InviteViewController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(ivCls, 4);
        for (const auto &obj : snap.objects)
        {
            if (obj && UnityObjectAlive(obj.get()))
            {
                Il2CppObject *statusObj = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(obj.get()) + 0x60);
                if (statusObj)
                {
                    Il2CppObject *tiersList = *reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(statusObj) + 0x20);
                    int32_t cnt = tiersList ? ListGetCount(tiersList) : 0;
                    for (int32_t i = 0; i < cnt; ++i)
                    {
                        if (Il2CppObject *tierObj = ListGetItem(tiersList, i))
                        {
                            int64_t t = *reinterpret_cast<int64_t *>(reinterpret_cast<uintptr_t>(tierObj) + 0x10);
                            if (t > 0 && std::find(thresholds.begin(), thresholds.end(), t) == thresholds.end())
                                thresholds.push_back(t);
                        }
                    }
                }
                if (!thresholds.empty())
                    break;
            }
        }
    }

    if (!thresholds.empty())
    {
        LaunchRefClaimListOnMain(std::move(thresholds));
        return;
    }

    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    auto *rtsCls = FindClassSmart("ReferralTierStatusRequest", "Avid.WhiteLabel.Runtime.dll");
    MethodInfo *mCtor = rtsCls ? FindMethodNG(rtsCls, ".ctor", 0) : nullptr;
    MethodInfo *mGet = rtsCls ? FindMethodNG(rtsCls, "GetReferralTiers", 2) : nullptr;
    MethodInfo *mStartCoro = (host && host->klass) ? FindMethodNG(host->klass, "StartCoroutineManaged2", 1) : nullptr;
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("UnityEngine.MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }

    if (!host || !rtsCls || !mCtor || !mGet || !mStartCoro)
    {
        LaunchRefClaimListOnMain({});
        return;
    }

    Il2CppObject *req = Il2cpp::NewObject(rtsCls);
    Il2CppException *exc = nullptr;
    if (req)
        Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    if (!req || exc)
    {
        LaunchRefClaimListOnMain({});
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gBatchRefStatus = "Fetching referral tiers...";
    }
    gBatchRefStatusReq.store(req, std::memory_order_release);
    gBatchRefRunning.store(true, std::memory_order_release);

    int32_t channelID = 100;
    void *getArgs[] = {&channelID, nullptr};
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mGet, req, getArgs, &exc);
    if (exc || !enumerator)
    {
        gBatchRefStatusReq.store(nullptr, std::memory_order_release);
        LaunchRefClaimListOnMain({});
        return;
    }

    void *coroArgs[] = {enumerator};
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    if (exc)
    {
        gBatchRefStatusReq.store(nullptr, std::memory_order_release);
        LaunchRefClaimListOnMain({});
    }
}

static void Hook_RefStatusSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gBatchRefStatusReq.load(std::memory_order_acquire))
    {
        gBatchRefStatusReq.store(nullptr, std::memory_order_release);
        std::vector<int64_t> thresholds;
        if (webReq)
        {
            if (Il2CppObject *dh = InvokeMethod(reinterpret_cast<Il2CppObject *>(webReq), "get_downloadHandler", nullptr, 0))
            {
                if (auto *txtObj = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
                {
                    std::string raw = txtObj->to_string();
                    auto parsed = nlohmann::json::parse(raw, nullptr, false);
                    if (!parsed.is_discarded())
                    {
                        if (parsed.contains("tiers"))
                            CollectThresholdsFromJson(parsed["tiers"], thresholds);
                        else
                            CollectThresholdsFromJson(parsed, thresholds);
                    }
                }
            }
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Fetched %zu referral tiers from server", thresholds.size());
        LaunchRefClaimListOnMain(std::move(thresholds));
        return;
    }

    if (auto orig = gOrigRefStatusSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
    if (self)
    {
        void *statusObj = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(self) + 0x68);
        if (statusObj)
            *reinterpret_cast<int64_t *>(reinterpret_cast<uintptr_t>(statusObj) + 0x10) = 9999;
    }
}

static void Hook_RefStatusError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gBatchRefStatusReq.load(std::memory_order_acquire))
    {
        gBatchRefStatusReq.store(nullptr, std::memory_order_release);
        LaunchRefClaimListOnMain({});
        return;
    }
    if (auto orig = gOrigRefStatusError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static void Hook_RefClaimSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gBatchRefClaimReq.load(std::memory_order_acquire))
    {
        int64_t thresh = gBatchRefCurThreshold.load(std::memory_order_acquire);
        gBatchRefOk.fetch_add(1, std::memory_order_relaxed);
        gBatchRefClaimReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Batch Referral Claim OK: threshold=%lld", static_cast<long long>(thresh));
        StepBatchRefClaimOnMain();
        return;
    }
    if (auto orig = gOrigRefClaimSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_RefClaimError(void *self, void *error, const MethodInfo *method)
{
    std::string urlStr, errStr, bodyStr;
    int64_t code = 0;
    if (error)
    {
        auto *wr = reinterpret_cast<Il2CppObject *>(error);
        if (auto *u = reinterpret_cast<Il2CppString *>(InvokeMethod(wr, "get_url", nullptr, 0)))
            urlStr = u->to_string();
        if (auto *e = reinterpret_cast<Il2CppString *>(InvokeMethod(wr, "get_error", nullptr, 0)))
            errStr = e->to_string();
        if (Il2CppObject *rc = InvokeMethod(wr, "get_responseCode", nullptr, 0))
            code = *reinterpret_cast<int64_t *>(Il2cpp::GetUnboxedValue(rc));
        if (Il2CppObject *dh = InvokeMethod(wr, "get_downloadHandler", nullptr, 0))
        {
            if (auto *b = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
                bodyStr = b->to_string();
        }
    }
    if (self && self == gBatchRefClaimReq.load(std::memory_order_acquire))
    {
        int64_t thresh = gBatchRefCurThreshold.load(std::memory_order_acquire);
        gBatchRefSkip.fetch_add(1, std::memory_order_relaxed);
        gBatchRefClaimReq.store(nullptr, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                            "Batch Referral Claim skip/err: threshold=%lld code=%lld err='%s' body='%s' url='%s'",
                            static_cast<long long>(thresh), static_cast<long long>(code),
                            errStr.c_str(), bodyStr.c_str(), urlStr.c_str());
        StepBatchRefClaimOnMain();
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                        "UI Referral Claim err: code=%lld err='%s' body='%s' url='%s'",
                        static_cast<long long>(code), errStr.c_str(), bodyStr.c_str(), urlStr.c_str());
    if (auto orig = gOrigRefClaimError.load(std::memory_order_acquire))
        orig(self, error, method);
}

// ============================================================
// Direct League Points Buff (BattleBot -> BattleStart -> BattleEnd Win)
// ============================================================
static std::atomic<bool> gLeagueBuffBusy{false};
static std::atomic<int32_t> gLeagueBuffWins{0};
static std::atomic<int32_t> gCapturedLeagueChannel{0};
static std::atomic<void *> gLeagueBotReq{nullptr};
static std::atomic<void *> gLeagueStartReq{nullptr};
static std::atomic<void *> gLeagueBotStartReq{nullptr};
static std::atomic<void *> gLeagueEndReq{nullptr};
static std::string gLeagueBuffStatus;
static std::string gLeagueBuffGameId;
static std::string gLeagueBuffOppNick;
static int64_t gLeagueBuffOppCid = 0;
static int32_t gLeagueBuffChannel = 2;

static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigBotSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigBotError{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigStartSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigStartError{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigEndSuccess{nullptr};
static std::atomic<void (*)(void *, void *, const MethodInfo *)> gOrigEndError{nullptr};

static void SetLeagueBuffStatus(const std::string &msg, bool clearBusy)
{
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        gLeagueBuffStatus = msg;
    }
    if (clearBusy)
        gLeagueBuffBusy.store(false, std::memory_order_release);
}

static bool StartCoroutineOnBatchHost(Il2CppObject *enumerator)
{
    if (!enumerator)
        return false;
    Il2CppObject *host = FindBatchCoroutineHostOnMain();
    if (!host || !host->klass)
        return false;
    MethodInfo *mStartCoro = FindMethodNG(host->klass, "StartCoroutineManaged2", 1);
    if (!mStartCoro)
    {
        if (auto *mbCls = FindClassSmart("MonoBehaviour", "UnityEngine.CoreModule.dll"))
            mStartCoro = FindMethodNG(mbCls, "StartCoroutineManaged2", 1);
    }
    if (!mStartCoro)
        return false;
    void *coroArgs[] = {enumerator};
    Il2CppException *exc = nullptr;
    Il2cpp::RuntimeInvoke(mStartCoro, host, coroArgs, &exc);
    return exc == nullptr;
}

static int32_t ResolveLeagueChannelOnMain()
{
    int32_t ch = gCfg.buffChannel.load(std::memory_order_acquire);
    return (ch == 2) ? 2 : 0;
}

static _Il2CppArray *BuildLeagueDeckArrayOnMain()
{
    if (auto *gsdCls = FindClassSmart("GameStaticData", "Assembly-CSharp.dll"))
    {
        if (Il2CppObject *cfg = ReadStaticObjField(gsdCls, "gameConfig"))
        {
            if (Il2CppObject *deckObj = ReadObjField(cfg, "deckUsed"))
            {
                auto *arr = reinterpret_cast<_Il2CppArray *>(deckObj);
                int32_t arrLen = Il2cpp::GetArrayLength(arr);
                if (arrLen >= 18)
                {
                    auto *typed = reinterpret_cast<decltype(Il2cpp::ArrayNewGeneric<int32_t>(nullptr, 0))>(arr);
                    bool allValid = true;
                    for (int32_t i = 0; i < 18; ++i)
                    {
                        if (typed->data[i] <= 0)
                        {
                            allValid = false;
                            break;
                        }
                    }
                    if (allValid)
                    {
                        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: using GameStaticData.deckUsed len=%d first=%d", arrLen, typed->data[0]);
                        return arr;
                    }
                }
            }
        }
    }
    std::vector<int32_t> owned;
    owned.reserve(18);
    if (Il2CppObject *csm = FindCardSummaryManagerOnMain())
    {
        if (Il2CppObject *csDict = ReadObjField(csm, "cardSummary"))
        {
            if (Il2CppObject *vals = InvokeMethod(csDict, "get_Values", nullptr, 0))
            {
                int32_t vCount = 0;
                if (Il2CppObject *cntObj = InvokeMethod(vals, "get_Count", nullptr, 0))
                    vCount = Il2cpp::GetUnboxedValue<int32_t>(cntObj);
                Il2CppClass *vtCls = FindClassSmart("VTCardSummary", "Avid.WhiteLabel.Runtime.dll");
                if (vCount > 0 && vtCls)
                {
                    if (auto *vtArr = Il2cpp::ArrayNewGeneric<Il2CppObject *>(vtCls, vCount))
                    {
                        int32_t zeroIdx = 0;
                        void *cpArgs[2] = {vtArr, &zeroIdx};
                        if (MethodInfo *mCopy = vals->klass ? FindMethodNG(vals->klass, "CopyTo", 2) : nullptr)
                        {
                            Il2CppException *exc = nullptr;
                            Il2cpp::RuntimeInvoke(mCopy, vals, cpArgs, &exc);
                            if (!exc)
                            {
                                for (int32_t i = 0; i < vCount && owned.size() < 18; ++i)
                                {
                                    Il2CppObject *summary = vtArr->data[i];
                                    if (!summary)
                                        continue;
                                    int32_t cmid = *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(summary) + 0x10);
                                    int32_t cnt = *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(summary) + 0x14);
                                    if (cmid > 0 && cnt > 0)
                                        owned.push_back(cmid);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if (owned.size() < 18 && !owned.empty())
    {
        while (owned.size() < 18)
            owned.push_back(owned[owned.size() % owned.size()]);
    }
    Il2CppClass *intCls = Il2cpp::FindClass("System.Int32");
    if (!intCls)
        return nullptr;
    auto *arr = Il2cpp::ArrayNewGeneric<int32_t>(intCls, 18);
    if (!arr)
        return nullptr;
    if (owned.size() >= 18)
    {
        for (int i = 0; i < 18; ++i)
            arr->data[i] = owned[i];
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: built real deck[18] first=%d,%d,%d",
                            owned[0], owned[1], owned[2]);
    }
    else
    {
        for (int i = 0; i < 18; ++i)
            arr->data[i] = 10000 + i;
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "LeagueBuff: fallback dummy deck (owned=%zu)", owned.size());
    }
    return reinterpret_cast<_Il2CppArray *>(arr);
}

static Il2CppObject *BuildWinningScoreDictOnMain(MethodInfo *mEndBattle, int paramIdx, int32_t r1, int32_t r2, int32_t r3)
{
    if (!mEndBattle)
        return nullptr;
    Il2CppType *pType = Il2cpp::GetMethodParam(mEndBattle, paramIdx);
    Il2CppClass *dictCls = pType ? Il2cpp::GetClassFromType(pType) : nullptr;
    if (!dictCls)
        return nullptr;
    Il2CppObject *dict = Il2cpp::NewObject(dictCls);
    if (!dict)
        return nullptr;
    if (MethodInfo *mCtor = FindMethodNG(dictCls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mCtor, dict, nullptr, &exc);
    }
    if (MethodInfo *mAdd = FindMethodNG(dictCls, "Add", 2))
    {
        Il2CppType *kType = Il2cpp::GetMethodParam(mAdd, 0);
        Il2CppType *vType = Il2cpp::GetMethodParam(mAdd, 1);
        Il2CppClass *kCls = kType ? Il2cpp::GetClassFromType(kType) : nullptr;
        Il2CppClass *vCls = vType ? Il2cpp::GetClassFromType(vType) : nullptr;
        const char *kName = kCls ? Il2cpp::GetClassName(kCls) : "?";
        const char *vName = vCls ? Il2cpp::GetClassName(vCls) : "?";
        if (!kName) kName = "?";
        if (!vName) vName = "?";
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: EndBattle param[%d] dict<%s, %s>", paramIdx, kName, vName);

        bool kIsInt = (std::strcmp(kName, "Int32") == 0);
        bool kIsStr = (std::strcmp(kName, "String") == 0);
        bool vIsInt = (std::strcmp(vName, "Int32") == 0);
        bool vIsStr = (std::strcmp(vName, "String") == 0);
        if ((kIsInt || kIsStr) && (vIsInt || vIsStr))
        {
            int32_t vals[3] = {r1, r2, r3};
            for (int32_t k = 1; k <= 3; ++k)
            {
                void *kArg = kIsInt ? static_cast<void *>(&k) : static_cast<void *>(Il2cpp::NewString(std::to_string(k).c_str()));
                void *vArg = vIsInt ? static_cast<void *>(&vals[k - 1]) : static_cast<void *>(Il2cpp::NewString(std::to_string(vals[k - 1]).c_str()));
                void *args[2] = {kArg, vArg};
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(mAdd, dict, args, &exc);
            }
        }
    }
    return dict;
}

static std::string ExtractWebReqErrSummary(void *error)
{
    if (!error)
        return "unknown";
    auto *wr = reinterpret_cast<Il2CppObject *>(error);
    int64_t code = 0;
    std::string errStr, bodyStr;
    if (Il2CppObject *rc = InvokeMethod(wr, "get_responseCode", nullptr, 0))
        code = *reinterpret_cast<int64_t *>(Il2cpp::GetUnboxedValue(rc));
    if (auto *e = reinterpret_cast<Il2CppString *>(InvokeMethod(wr, "get_error", nullptr, 0)))
        errStr = e->to_string();
    if (Il2CppObject *dh = InvokeMethod(wr, "get_downloadHandler", nullptr, 0))
    {
        if (auto *b = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
            bodyStr = b->to_string();
    }
    if (bodyStr.size() > 140)
        bodyStr.resize(140);
    return "HTTP " + std::to_string(code) + " " + (!bodyStr.empty() ? bodyStr : errStr);
}

static void LaunchLeagueBattleEndCleanOnMain()
{
    auto *endCls = FindClassSmart("BattleEndRequest", "Assembly-CSharp.dll");
    MethodInfo *mEnd = endCls ? FindMethodNG(endCls, "EndBattle", 11) : nullptr;
    if (!endCls || !mEnd)
    {
        SetLeagueBuffStatus("Missing BattleEndRequest::EndBattle", true);
        return;
    }
    Il2CppObject *req = Il2cpp::NewObject(endCls);
    if (!req)
    {
        SetLeagueBuffStatus("Failed to alloc BattleEndRequest", true);
        return;
    }
    if (MethodInfo *mCtor = FindMethodNG(endCls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    }

    Il2CppString *gidStr = Il2cpp::NewString(gLeagueBuffGameId.c_str());
    _Il2CppArray *deckArr = BuildLeagueDeckArrayOnMain();
    Il2CppObject *roundScores = BuildWinningScoreDictOnMain(mEnd, 7, 420, 460, 510);
    Il2CppObject *roundPlayerScores = BuildWinningScoreDictOnMain(mEnd, 8, 420, 460, 510);
    Il2CppObject *turnPlayerScores = BuildWinningScoreDictOnMain(mEnd, 9, 140, 155, 170);

    uint8_t conceded = 0, oppConceded = 0, oppDisc = 0, host = 1, won = 1;
    void *args[11] = {
        gidStr, &conceded, &oppConceded, &oppDisc, &host, &won,
        deckArr, roundScores, roundPlayerScores, turnPlayerScores, nullptr
    };
    gLeagueEndReq.store(req, std::memory_order_release);
    SetLeagueBuffStatus("3/3 Ending League match (Win)...", false);
    Il2CppException *exc = nullptr;
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mEnd, req, args, &exc);
    if (exc || !StartCoroutineOnBatchHost(enumerator))
    {
        gLeagueEndReq.store(nullptr, std::memory_order_release);
        SetLeagueBuffStatus("Failed to start EndBattle coroutine", true);
    }
}

static std::atomic<int32_t> gLeagueBuffPhotonStage{0}; // 0=idle, 1=wait_connect, 2=wait_room
static auto gLeagueBuffStageStart = std::chrono::steady_clock::time_point{};

static std::string GenerateUuidV4()
{
    uint32_t r0 = static_cast<uint32_t>(std::rand()) ^ static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    uint32_t r1 = static_cast<uint32_t>(std::rand()) ^ (r0 * 2654435761u);
    uint32_t r2 = static_cast<uint32_t>(std::rand()) ^ (r1 * 2246822519u);
    uint32_t r3 = static_cast<uint32_t>(std::rand()) ^ (r2 * 3266489917u);
    r1 = (r1 & 0xFFFF0FFFu) | 0x00004000u;
    r2 = (r2 & 0x3FFFFFFFu) | 0x80000000u;
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%04x%08x",
                  r0, (r1 >> 16) & 0xFFFFu, r1 & 0xFFFFu,
                  (r2 >> 16) & 0xFFFFu, r2 & 0xFFFFu, r3);
    return std::string(buf);
}

static bool PhotonCreateRoomSimple(const std::string &roomName)
{
    auto *pn = GetPhotonNetworkClass();
    if (!pn)
        return false;
    auto *mCreate = FindMethodNG(pn, "CreateRoom", 4);
    if (!mCreate)
        return false;
    Il2CppObject *roomOpts = nullptr;
    if (auto *roCls = FindClassSmart("Photon.Realtime.RoomOptions", "PhotonRealtime.dll"))
    {
        roomOpts = Il2cpp::NewObject(roCls);
        if (roomOpts)
        {
            if (auto *mCtor = FindMethodNG(roCls, ".ctor", 0))
            {
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(mCtor, roomOpts, nullptr, &exc);
            }
            InvokeMethod(roomOpts, "set_IsVisible", nullptr, 0); // keep defaults or set via field
            uint8_t zero = 0, one = 1;
            if (auto *fVis = FindFieldDeep(roCls, "IsVisible"))
                Il2cpp::SetFieldValue(roomOpts, fVis, &zero);
            if (auto *fOpen = FindFieldDeep(roCls, "IsOpen"))
                Il2cpp::SetFieldValue(roomOpts, fOpen, &zero);
            if (auto *fMax = FindFieldDeep(roCls, "MaxPlayers"))
                Il2cpp::SetFieldValue(roomOpts, fMax, &one);
        }
    }
    Il2CppString *rStr = Il2cpp::NewString(roomName.c_str());
    void *args[4] = {rStr, roomOpts, nullptr, nullptr};
    Il2CppException *exc = nullptr;
    Il2CppObject *res = Il2cpp::RuntimeInvoke(mCreate, nullptr, args, &exc);
    bool ok = (res && !exc && Il2cpp::GetUnboxedValue<uint8_t>(res) != 0);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                        "LeagueBuff: CreateRoom(%s) ok=%d exc=%p state=%u srv=%u ready=%d inRoom=%d",
                        roomName.c_str(), ok ? 1 : 0, exc,
                        PhotonGetClientState(), PhotonGetServer(),
                        PhotonGetIsConnectedAndReady() ? 1 : 0, PhotonGetInRoom() ? 1 : 0);
    return ok;
}

static void LaunchLeagueBattleStartOnMain()
{
    auto *startCls = FindClassSmart("BattleStartRequest", "Assembly-CSharp.dll");
    MethodInfo *mStart = startCls ? FindMethodNG(startCls, "StartBattle", 10) : nullptr;
    if (!startCls || !mStart)
    {
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("Missing BattleStartRequest::StartBattle", true);
        return;
    }
    Il2CppObject *req = Il2cpp::NewObject(startCls);
    if (!req)
    {
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("Failed to alloc BattleStartRequest", true);
        return;
    }
    if (MethodInfo *mCtor = FindMethodNG(startCls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    }

    Il2CppString *gidStr = Il2cpp::NewString(gLeagueBuffGameId.c_str());
    uint8_t host = 1, ai = 0, isFriend = 0, tutorial = 0;
    int32_t channel = gLeagueBuffChannel;
    int64_t oppCid = gLeagueBuffOppCid;
    _Il2CppArray *deckArr = BuildLeagueDeckArrayOnMain();
    int32_t deckStrength = 18;
    void *args[10] = {
        gidStr, &host, &ai, &isFriend, &channel, &tutorial, &oppCid, deckArr, &deckStrength, nullptr
    };
    gLeagueStartReq.store(req, std::memory_order_release);
    SetLeagueBuffStatus("2/3 Starting League match vs " + gLeagueBuffOppNick + "...", false);
    Il2CppException *exc = nullptr;
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mStart, req, args, &exc);
    bool coroOk = (!exc && StartCoroutineOnBatchHost(enumerator));
    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                        "LeagueBuff: StartBattle invoked gid=%s ch=%d opp=%lld exc=%p enum=%p coroOk=%d inRoom=%d",
                        gLeagueBuffGameId.c_str(), channel, static_cast<long long>(oppCid),
                        exc, enumerator, coroOk ? 1 : 0, PhotonGetInRoom() ? 1 : 0);
    if (!coroOk)
    {
        gLeagueStartReq.store(nullptr, std::memory_order_release);
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("Failed to start BattleStart coroutine", true);
    }
}

static void TickLeagueBuffOnMain()
{
    int32_t stage = gLeagueBuffPhotonStage.load(std::memory_order_acquire);
    if (stage == 0)
        return;
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - gLeagueBuffStageStart).count() > 12000)
    {
        gLeagueBuffPhotonStage.store(0, std::memory_order_release);
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("Photon room timeout (12s)", true);
        return;
    }
    if (stage == 1)
    {
        if (!PhotonGetIsConnectedAndReady() || PhotonGetServer() != 0 || PhotonGetClientState() == 3)
            return;
        if (PhotonGetInRoom())
        {
            gLeagueBuffPhotonStage.store(0, std::memory_order_release);
            LaunchLeagueBattleStartOnMain();
            return;
        }
        bool ok = PhotonCreateRoomSimple(gLeagueBuffGameId);
        if (!ok)
        {
            gLeagueBuffPhotonStage.store(0, std::memory_order_release);
            SetLeagueBuffStatus("Photon CreateRoom failed", true);
            return;
        }
        gLeagueBuffPhotonStage.store(2, std::memory_order_release);
        gLeagueBuffStageStart = now;
        return;
    }
    if (stage == 2)
    {
        if (PhotonGetInRoom())
        {
            gLeagueBuffPhotonStage.store(0, std::memory_order_release);
            LaunchLeagueBattleStartOnMain();
        }
    }
}

static void Hook_LeagueBotSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gLeagueBotReq.load(std::memory_order_acquire))
    {
        gLeagueBotReq.store(nullptr, std::memory_order_release);
        gLeagueBuffOppCid = 0;
        gLeagueBuffOppNick = "Bot";
        if (webReq)
        {
            if (Il2CppObject *dh = InvokeMethod(reinterpret_cast<Il2CppObject *>(webReq), "get_downloadHandler", nullptr, 0))
            {
                if (auto *txtObj = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
                {
                    std::string raw = txtObj->to_string();
                    auto parsed = nlohmann::json::parse(raw, nullptr, false);
                    if (!parsed.is_discarded() && parsed.is_object())
                    {
                        if (parsed.contains("customerId") && parsed["customerId"].is_number_integer())
                            gLeagueBuffOppCid = parsed["customerId"].get<int64_t>();
                        else if (parsed.contains("customerId") && parsed["customerId"].is_string())
                            gLeagueBuffOppCid = std::atoll(parsed["customerId"].get<std::string>().c_str());
                        if (parsed.contains("nickname") && parsed["nickname"].is_string())
                            gLeagueBuffOppNick = parsed["nickname"].get<std::string>();
                    }
                }
            }
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: Got bot %s (#%lld)",
                            gLeagueBuffOppNick.c_str(), static_cast<long long>(gLeagueBuffOppCid));
        gLeagueBuffGameId = GenerateUuidV4();
        gLeagueBuffStageStart = std::chrono::steady_clock::now();
        if (PhotonGetInRoom())
        {
            PhotonLeaveRoom(false);
        }
        if (!PhotonGetIsConnectedAndReady() || PhotonGetServer() != 0 || PhotonGetClientState() == 3)
        {
            SetLeagueBuffStatus("Connecting Photon for " + gLeagueBuffOppNick + "...", false);
            if (!PhotonGetIsConnectedAndReady() && PhotonGetClientState() == 0)
                PhotonConnectUsingSettings();
            gLeagueBuffPhotonStage.store(1, std::memory_order_release);
        }
        else if (PhotonCreateRoomSimple(gLeagueBuffGameId))
        {
            SetLeagueBuffStatus("Creating room for " + gLeagueBuffOppNick + "...", false);
            gLeagueBuffPhotonStage.store(2, std::memory_order_release);
        }
        else
        {
            SetLeagueBuffStatus("Photon CreateRoom failed", true);
        }
        return;
    }
    if (auto orig = gOrigBotSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_LeagueBotError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gLeagueBotReq.load(std::memory_order_acquire))
    {
        gLeagueBotReq.store(nullptr, std::memory_order_release);
        std::string err = ExtractWebReqErrSummary(error);
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "LeagueBuff: GetBot error: %s", err.c_str());
        SetLeagueBuffStatus("GetBot error: " + err, true);
        return;
    }
    if (auto orig = gOrigBotError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static void Hook_LeagueStartSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gLeagueStartReq.load(std::memory_order_acquire))
    {
        gLeagueStartReq.store(nullptr, std::memory_order_release);
        std::string resp;
        if (webReq)
        {
            if (Il2CppObject *dh = InvokeMethod(reinterpret_cast<Il2CppObject *>(webReq), "get_downloadHandler", nullptr, 0))
            {
                if (auto *t = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
                    resp = t->to_string();
            }
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: BattleStart OK gameID=%s resp=%s", gLeagueBuffGameId.c_str(), resp.c_str());
        LaunchLeagueBattleEndCleanOnMain();
        return;
    }
    if (auto orig = gOrigStartSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_LeagueStartError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gLeagueStartReq.load(std::memory_order_acquire))
    {
        gLeagueStartReq.store(nullptr, std::memory_order_release);
        std::string err = ExtractWebReqErrSummary(error);
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "LeagueBuff: BattleStart error: %s", err.c_str());
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("BattleStart error: " + err, true);
        return;
    }
    if (auto orig = gOrigStartError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static void Hook_LeagueEndSuccess(void *self, void *webReq, const MethodInfo *method)
{
    if (self && self == gLeagueEndReq.load(std::memory_order_acquire))
    {
        gLeagueEndReq.store(nullptr, std::memory_order_release);
        std::string resp;
        if (webReq)
        {
            if (Il2CppObject *dh = InvokeMethod(reinterpret_cast<Il2CppObject *>(webReq), "get_downloadHandler", nullptr, 0))
            {
                if (auto *t = reinterpret_cast<Il2CppString *>(InvokeMethod(dh, "get_text", nullptr, 0)))
                    resp = t->to_string();
            }
        }
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        int32_t wins = gLeagueBuffWins.fetch_add(1, std::memory_order_relaxed) + 1;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: BattleEnd WIN #%d OK! resp=%s", wins, resp.c_str());
        SetLeagueBuffStatus("Buff OK! +1 Win (Total: " + std::to_string(wins) + ") vs " + gLeagueBuffOppNick, true);
        return;
    }
    if (auto orig = gOrigEndSuccess.load(std::memory_order_acquire))
        orig(self, webReq, method);
}

static void Hook_LeagueEndError(void *self, void *error, const MethodInfo *method)
{
    if (self && self == gLeagueEndReq.load(std::memory_order_acquire))
    {
        gLeagueEndReq.store(nullptr, std::memory_order_release);
        if (PhotonGetInRoom())
            PhotonLeaveRoom(false);
        SetLeagueBuffStatus("BattleEnd error: " + ExtractWebReqErrSummary(error), true);
        return;
    }
    if (auto orig = gOrigEndError.load(std::memory_order_acquire))
        orig(self, error, method);
}

static std::atomic<Il2CppObject *(*)(void *, Il2CppObject *, const MethodInfo *)> gOrigVtSendRequest{nullptr};
static std::atomic<Il2CppObject *(*)(void *, Il2CppObject *, Il2CppObject *, const MethodInfo *)> gOrigVtMakeReqBody{nullptr};

static Il2CppObject *Hook_VtSendRequest(void *self, Il2CppObject *webReq, const MethodInfo *mi)
{
    if (webReq)
    {
        std::string uStr;
        if (auto *u = reinterpret_cast<Il2CppString *>(InvokeMethod(webReq, "get_url", nullptr, 0)))
            uStr = u->to_string();
        if (gLeagueBuffBusy.load(std::memory_order_acquire) || uStr.find("battle") != std::string::npos)
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: VTGenericRequest::SendRequest self=%p url='%s'", self, uStr.c_str());
    }
    auto orig = gOrigVtSendRequest.load(std::memory_order_acquire);
    return orig ? orig(self, webReq, mi) : nullptr;
}

static Il2CppObject *Hook_VtMakeReqBody(void *self, Il2CppObject *webReq, Il2CppObject *body, const MethodInfo *mi)
{
    if (self && self == gLeagueStartReq.load(std::memory_order_acquire) && body)
    {
        if (MethodInfo *mSet = body->klass ? FindMethodNG(body->klass, "set_Item", 2) : nullptr)
        {
            uint8_t one = 1;
            if (Il2CppClass *boolCls = Il2cpp::FindClass("System.Boolean"))
            {
                Il2CppObject *boxedTrue = Il2cpp::GetBoxedValue(boolCls, &one);
                Il2CppString *aiKey = Il2cpp::NewString("ai_opponent");
                void *sArgs[2] = {aiKey, boxedTrue};
                Il2CppException *exc = nullptr;
                Il2cpp::RuntimeInvoke(mSet, body, sArgs, &exc);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: forced body['ai_opponent']=true exc=%p", exc);
            }
        }
    }
    std::string uStr;
    if (webReq)
    {
        if (auto *u = reinterpret_cast<Il2CppString *>(InvokeMethod(webReq, "get_url", nullptr, 0)))
            uStr = u->to_string();
    }
    if (gLeagueBuffBusy.load(std::memory_order_acquire) || uStr.find("battle") != std::string::npos)
    {
        std::string bodyDump;
        if (body)
        {
            if (Il2CppObject *keys = InvokeMethod(body, "get_Keys", nullptr, 0))
            {
                int32_t kCnt = 0;
                if (Il2CppObject *cntObj = InvokeMethod(keys, "get_Count", nullptr, 0))
                    kCnt = Il2cpp::GetUnboxedValue<int32_t>(cntObj);
                Il2CppClass *strCls = Il2cpp::FindClass("System.String");
                MethodInfo *mCopy = keys->klass ? FindMethodNG(keys->klass, "CopyTo", 2) : nullptr;
                MethodInfo *mGet = body->klass ? FindMethodNG(body->klass, "get_Item", 1) : nullptr;
                if (kCnt > 0 && strCls && mCopy && mGet)
                {
                    if (auto *kArr = Il2cpp::ArrayNewGeneric<Il2CppString *>(strCls, kCnt))
                    {
                        int32_t z = 0;
                        void *cpArgs[2] = {kArr, &z};
                        Il2CppException *exc = nullptr;
                        Il2cpp::RuntimeInvoke(mCopy, keys, cpArgs, &exc);
                        if (!exc)
                        {
                            for (int32_t i = 0; i < kCnt; ++i)
                            {
                                Il2CppString *kStr = kArr->data[i];
                                if (!kStr)
                                    continue;
                                void *gArgs[1] = {kStr};
                                Il2CppObject *val = Il2cpp::RuntimeInvoke(mGet, body, gArgs, &exc);
                                std::string vStr = "null";
                                if (!exc && val)
                                {
                                    const char *cn = val->klass ? Il2cpp::GetClassName(val->klass) : "";
                                    if (cn && std::strcmp(cn, "Boolean") == 0)
                                        vStr = (Il2cpp::GetUnboxedValue<uint8_t>(val) != 0) ? "true" : "false";
                                    else if (cn && std::strcmp(cn, "Int32") == 0)
                                        vStr = std::to_string(Il2cpp::GetUnboxedValue<int32_t>(val));
                                    else if (cn && std::strcmp(cn, "Int64") == 0)
                                        vStr = std::to_string(Il2cpp::GetUnboxedValue<int64_t>(val));
                                    else if (auto *ts = reinterpret_cast<Il2CppString *>(InvokeMethod(val, "ToString", nullptr, 0)))
                                        vStr = ts->to_string();
                                }
                                if (!bodyDump.empty())
                                    bodyDump += ", ";
                                bodyDump += kStr->to_string() + "=" + vStr;
                            }
                        }
                    }
                }
            }
        }
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: MakeRequestWithBody self=%p url='%s' dict={%s}",
                            self, uStr.c_str(), bodyDump.c_str());
    }
    auto orig = gOrigVtMakeReqBody.load(std::memory_order_acquire);
    return orig ? orig(self, webReq, body, mi) : nullptr;
}

static std::atomic<Il2CppObject *(*)(void *, Il2CppString *, void *, const MethodInfo *)> gOrigGetLeagueStatus{nullptr};

static Il2CppObject *Hook_GetLeagueStatus(void *self, Il2CppString *channelID, void *cb, const MethodInfo *mi)
{
    if (channelID)
    {
        int32_t v = std::atoi(channelID->to_string().c_str());
        if (v > 0)
        {
            gCapturedLeagueChannel.store(v, std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: captured League channelID=%d", v);
        }
    }
    auto orig = gOrigGetLeagueStatus.load(std::memory_order_acquire);
    return orig ? orig(self, channelID, cb, mi) : nullptr;
}

static std::atomic<void (*)(void *, Il2CppObject *, const MethodInfo *)> gOrigAdvSecSetData{nullptr};
static std::atomic<void (*)(void *, Il2CppObject *, const MethodInfo *)> gOrigAdvTaskSetData{nullptr};
static std::atomic<void (*)(void *, Il2CppObject *, const MethodInfo *)> gOrigAdvBossSetData{nullptr};

static void SetGoActiveSafe(Il2CppObject *go, bool active)
{
    if (!go || !UnityObjectAlive(go))
        return;
    if (MethodInfo *mSet = go->klass ? FindMethodNG(go->klass, "SetActive", 1) : nullptr)
    {
        uint8_t val = active ? 1 : 0;
        void *args[1] = {&val};
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mSet, go, args, &exc);
    }
}

static void EnableButtonSafe(Il2CppObject *btn, bool activateGo)
{
    if (!btn || !UnityObjectAlive(btn))
        return;
    if (activateGo)
    {
        if (Il2CppObject *go = InvokeMethod(btn, "get_gameObject", nullptr, 0))
            SetGoActiveSafe(go, true);
    }
    if (MethodInfo *mInt = btn->klass ? FindMethodNG(btn->klass, "set_interactable", 1) : nullptr)
    {
        uint8_t one = 1;
        void *args[1] = {&one};
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mInt, btn, args, &exc);
    }
}

static void Hook_AdvSectionSetData(void *self, Il2CppObject *section, const MethodInfo *mi)
{
    if (section && gCfg.unlockAdventures.load(std::memory_order_acquire))
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(section) + 0x3c) = 0; // locked = false
    if (auto orig = gOrigAdvSecSetData.load(std::memory_order_acquire))
        orig(self, section, mi);
    if (self && gCfg.unlockAdventures.load(std::memory_order_acquire))
    {
        SetGoActiveSafe(*reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(self) + 0x68), false);
        EnableButtonSafe(*reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(self) + 0x70), false);
    }
}

static void Hook_AdvTaskSetData(void *self, Il2CppObject *task, const MethodInfo *mi)
{
    if (task && gCfg.unlockAdventures.load(std::memory_order_acquire))
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(task) + 0x98) = 0; // isLocked = false
    if (auto orig = gOrigAdvTaskSetData.load(std::memory_order_acquire))
        orig(self, task, mi);
    if (self && gCfg.unlockAdventures.load(std::memory_order_acquire))
        SetGoActiveSafe(*reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(self) + 0x80), false);
}

static void Hook_AdvBossSetData(void *self, Il2CppObject *task, const MethodInfo *mi)
{
    if (task && gCfg.unlockAdventures.load(std::memory_order_acquire))
        *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(task) + 0x98) = 0; // isLocked = false
    if (auto orig = gOrigAdvBossSetData.load(std::memory_order_acquire))
        orig(self, task, mi);
    if (self && gCfg.unlockAdventures.load(std::memory_order_acquire))
    {
        SetGoActiveSafe(*reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(self) + 0x80), false);
        EnableButtonSafe(*reinterpret_cast<Il2CppObject **>(reinterpret_cast<uintptr_t>(self) + 0x118), true);
    }
}

static std::atomic<void (*)(void *, uint64_t, const MethodInfo *)> gOrigCheckTurnTimer{nullptr};

static void Hook_GameMasterCheckTurnTimer(void *self, uint64_t nowTicks, const MethodInfo *mi)
{
    if (self && gCfg.freezeBotTurnTimer.load(std::memory_order_acquire))
    {
        bool isMp = (*reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(self) + 0xc0) != 0);
        void *aiOpp = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(self) + 0x138);
        if (!isMp || aiOpp != nullptr)
        {
            *reinterpret_cast<int64_t *>(reinterpret_cast<uintptr_t>(self) + 0x178) = 0; // turnDuration = 0
            return;
        }
    }
    if (auto orig = gOrigCheckTurnTimer.load(std::memory_order_acquire))
        orig(self, nowTicks, mi);
}

static void EnsureLeagueBuffHooksOnMain()
{
    static std::atomic<bool> installed{false};
    if (installed.exchange(true, std::memory_order_acq_rel))
        return;

    auto hookReq = [](const char *clsName, void *fnOk, void *fnErr, auto &origOk, auto &origErr) {
        if (auto *cls = FindClassSmart(clsName, "Assembly-CSharp.dll"))
        {
            if (auto *mOk = FindMethodNG(cls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
            {
                void *tr = nullptr;
                int rc = DobbyHook(mOk->methodPointer, fnOk, &tr);
                if (rc == 0 && tr)
                    origOk.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tr), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: hook %s::HandleRequestSuccess rc=%d tr=%p", clsName, rc, tr);
            }
            if (auto *mErr = FindMethodNG(cls, "HandleRequestError", 1); mErr && mErr->methodPointer)
            {
                void *tr = nullptr;
                int rc = DobbyHook(mErr->methodPointer, fnErr, &tr);
                if (rc == 0 && tr)
                    origErr.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tr), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "LeagueBuff: hook %s::HandleRequestError rc=%d tr=%p", clsName, rc, tr);
            }
        }
    };

    hookReq("BattleBotRequest", reinterpret_cast<void *>(Hook_LeagueBotSuccess), reinterpret_cast<void *>(Hook_LeagueBotError), gOrigBotSuccess, gOrigBotError);
    hookReq("BattleStartRequest", reinterpret_cast<void *>(Hook_LeagueStartSuccess), reinterpret_cast<void *>(Hook_LeagueStartError), gOrigStartSuccess, gOrigStartError);
    hookReq("BattleEndRequest", reinterpret_cast<void *>(Hook_LeagueEndSuccess), reinterpret_cast<void *>(Hook_LeagueEndError), gOrigEndSuccess, gOrigEndError);

    auto hookAdv = [](const char *clsName, void *fn, auto &origAtom) {
        if (auto *cls = FindClassSmart(clsName, "Assembly-CSharp.dll"))
        {
            if (auto *m = FindMethodNG(cls, "SetData", 1); m && m->methodPointer)
            {
                void *tr = nullptr;
                int rc = DobbyHook(m->methodPointer, fn, &tr);
                if (rc == 0 && tr)
                    origAtom.store(reinterpret_cast<void (*)(void *, Il2CppObject *, const MethodInfo *)>(tr), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Adventure: hook %s::SetData rc=%d tr=%p", clsName, rc, tr);
            }
        }
    };
    hookAdv("AdventureSectionCellView", reinterpret_cast<void *>(Hook_AdvSectionSetData), gOrigAdvSecSetData);
    hookAdv("AdventureTaskCellView", reinterpret_cast<void *>(Hook_AdvTaskSetData), gOrigAdvTaskSetData);
    hookAdv("AdventureBossTaskCellView", reinterpret_cast<void *>(Hook_AdvBossSetData), gOrigAdvBossSetData);

    if (auto *gmCls = FindClassSmart("GameMaster", "Assembly-CSharp.dll"))
    {
        if (auto *mTimer = FindMethodNG(gmCls, "CheckTurnTimer", 1); mTimer && mTimer->methodPointer)
        {
            void *tr = nullptr;
            int rc = DobbyHook(mTimer->methodPointer, reinterpret_cast<void *>(Hook_GameMasterCheckTurnTimer), &tr);
            if (rc == 0 && tr)
                gOrigCheckTurnTimer.store(reinterpret_cast<void (*)(void *, uint64_t, const MethodInfo *)>(tr), std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "BotTimer: hook GameMaster::CheckTurnTimer rc=%d tr=%p", rc, tr);
        }
    }

    if (auto *lcsCls = FindClassSmart("LeagueChannelStatusRequest", "Assembly-CSharp.dll"))
    {
        if (auto *mGs = FindMethodNG(lcsCls, "GetLeagueStatus", 2); mGs && mGs->methodPointer)
        {
            void *tr = nullptr;
            if (DobbyHook(mGs->methodPointer, reinterpret_cast<void *>(Hook_GetLeagueStatus), &tr) == 0 && tr)
                gOrigGetLeagueStatus.store(reinterpret_cast<Il2CppObject *(*)(void *, Il2CppString *, void *, const MethodInfo *)>(tr), std::memory_order_release);
        }
    }
    if (auto *vtCls = FindClassSmart("VTGenericRequest", "Assembly-CSharp.dll"))
    {
        if (auto *mSr = FindMethodNG(vtCls, "SendRequest", 1); mSr && mSr->methodPointer)
        {
            void *tr = nullptr;
            if (DobbyHook(mSr->methodPointer, reinterpret_cast<void *>(Hook_VtSendRequest), &tr) == 0 && tr)
                gOrigVtSendRequest.store(reinterpret_cast<Il2CppObject *(*)(void *, Il2CppObject *, const MethodInfo *)>(tr), std::memory_order_release);
        }
        if (auto *mMb = FindMethodNG(vtCls, "MakeRequestWithBody", 2); mMb && mMb->methodPointer)
        {
            void *tr = nullptr;
            if (DobbyHook(mMb->methodPointer, reinterpret_cast<void *>(Hook_VtMakeReqBody), &tr) == 0 && tr)
                gOrigVtMakeReqBody.store(reinterpret_cast<Il2CppObject *(*)(void *, Il2CppObject *, Il2CppObject *, const MethodInfo *)>(tr), std::memory_order_release);
        }
    }
}

static void TriggerLeagueBuffOnMain()
{
    if (gLeagueBuffBusy.exchange(true, std::memory_order_acq_rel))
        return;

    EnsureLeagueBuffHooksOnMain();

    auto *botCls = FindClassSmart("BattleBotRequest", "Assembly-CSharp.dll");
    MethodInfo *mGetBot = botCls ? FindMethodNG(botCls, "GetBot", 5) : nullptr;
    if (!botCls || !mGetBot)
    {
        SetLeagueBuffStatus("Missing BattleBotRequest::GetBot", true);
        return;
    }
    Il2CppObject *req = Il2cpp::NewObject(botCls);
    if (!req)
    {
        SetLeagueBuffStatus("Failed to alloc BattleBotRequest", true);
        return;
    }
    if (MethodInfo *mCtor = FindMethodNG(botCls, ".ctor", 0))
    {
        Il2CppException *exc = nullptr;
        Il2cpp::RuntimeInvoke(mCtor, req, nullptr, &exc);
    }

    gLeagueBuffChannel = ResolveLeagueChannelOnMain();
    Il2CppString *chStr = Il2cpp::NewString(std::to_string(gLeagueBuffChannel).c_str());
    int64_t elo = 500;
    int32_t deckStr = 18;
    int32_t deckThresh = 0;
    void *args[5] = {chStr, &elo, &deckStr, &deckThresh, nullptr};

    gLeagueBotReq.store(req, std::memory_order_release);
    SetLeagueBuffStatus("1/3 Fetching League bot (ch=" + std::to_string(gLeagueBuffChannel) + ")...", false);
    Il2CppException *exc = nullptr;
    Il2CppObject *enumerator = Il2cpp::RuntimeInvoke(mGetBot, req, args, &exc);
    if (exc || !StartCoroutineOnBatchHost(enumerator))
    {
        gLeagueBotReq.store(nullptr, std::memory_order_release);
        SetLeagueBuffStatus("Failed to start GetBot coroutine", true);
    }
}

struct RuntimeMemPatch
{
    uintptr_t rva;
    const char *origHex;
    const char *patchHex;
    const char *desc;
};

static constexpr RuntimeMemPatch kOwnAllCardsPatches[25] = {
    {0x02649f24, "fe0f1df8f65701a9", "20008052c0035fd6", "CardSummaryManager::IsCardOwned"},
    {0x026556a0, "ffc300d1fe5701a9", "20008052c0035fd6", "CardSummaryManager::IsCardUnlocked"},
    {0x02655730, "ffc300d1fe5701a9", "00008052c0035fd6", "CardSummaryManager::IsCardOwnedButLocked"},
    {0x02655844, "02000014e0031f2a", "4000003520008052", "CardSummaryManager::CardsOwnedForCardModel"},
    {0x02655860, "ffc300d1fe5701a9", "00008052c0035fd6", "CardSummaryManager::LockedCountForCardModel"},
    {0x0265594c, "2001084b02000014e0031f2a", "e003092a4000003520008052", "CardSummaryManager::UnlockedCountForCardModel"},
    {0x02654bc4, "c8000034", "1f2003d5", "CardSummaryManager::GetOwnedCardModels"},
    {0x0260ce08, "e9179f1a", "29008052", "AppStaticData::InitDebugOptions"},
    {0x0265636c, "a10000b4281440b9", "20008052c0035fd6", "GetOwnedCMIDs::b__17_0"},
    {0x026563b0, "a10000b4281440b9", "00008052c0035fd6", "GetUnownedCMIDs::b__18_0"},
    {0x026563f4, "a10000b4281440b9", "20008052c0035fd6", "GetOwnedCardModels::b__19_0"},
    {0x02656460, "c10000b428a44229", "20008052c0035fd6", "GetUnlockedCMIDs::b__21_0"},
    {0x02650e04,
     "ff0f00b9150100b4a81640b9e00315aae1031faae80f00b940620394f403002a02000014f4031f2a",
     "28008052e80f00b9f4031f2af50000b4a81640b948000034e80f00b9e00315aa3e620394f403002a",
     "CardManagerRowCellView::SetData"},
    {0x0265dca0,
     "ff1b00b9ff0f00b9550100b4a8a64229e00315aae1031faa0901094be80f00b9e91b00b9962e0394f403002a02000014f4031f2a",
     "28008052e81b00b9e80f00b9f4031f2a350100b4a81640b968000034e80f00b9e81b00b9e00315aa952e0394f403002a1f2003d5",
     "FusionCardManagerRowCellView::SetData"},
    {0x0272aaac,
     "081b00b4173540b9f503002aff0f00b9740000b4881640b9e80f00b9",
     "173540b9f503002af50f00b9940000b4881640b948000034e80f00b9",
     "ZoomedCardCell::SetCardModel"},
    {0x0262585c,
     "200100b4e9aa42296b66443928010a4b681e01b9ab0e00343f010a6b80000054",
     "28008052970000b4e91640b93f01007128c1881a681e01b96b6644396b0e0034",
     "ZoomedController::UpdateUIForIndex"},
    {0x027f4590, "fe5fbda9f65701a9", "20008052c0035fd6", "DeckFirebaseManager::CheckCardsAreStillOwned"},
    {0x027db2f4, "fe67bca9",         "c0035fd6",         "DeckSceneController::CheckCardsAreStillOwned"},
    {0x0263efb0, "ff8301d1fe1b00f9", "20008052c0035fd6", "AvatarProfileController::CheckCardsAreStillOwned"},
    {0x0259a308, "ff8301d1fe1b00f9", "20008052c0035fd6", "FriendChallengeRecievedPopup::CheckCardsAreStillOwned"},
    {0x027a8c1c, "fe4fbfa9e0031faa", "20008052c0035fd6", "CraftingLockView::RequiredDuplicatesMet"},
    {0x028090a4, "000d40f9",         "790d0014",         "FilterHelper::FilterCards OWNED"},
    {0x02809cbc,
     "000d40f9609801b4c85a01f008dd43f9",
     "885b01f0084943f9000140f96f0a0014",
     "FilterHelper::FilterCards UNOWNED"},
    {0x0264b4e0, "37f9ff97400500b4", "e00319aa23000014", "CardManager::FilterBy Unlocked"},
    {0x026e0dac,
     "ff0f00b9750000b4a81640b9e80f00b940070036",
     "950000b4a81640b91f05007100a1801ae00f00b9",
     "PitlaneCell::SetCardModel"},
};

static bool HexToBytesVec(const char *hex, std::vector<uint8_t> &out)
{
    if (!hex)
        return false;
    size_t n = std::strlen(hex);
    if (n == 0 || (n % 2) != 0)
        return false;
    out.clear();
    out.reserve(n / 2);
    auto hexNib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; i += 2)
    {
        int hi = hexNib(hex[i]);
        int lo = hexNib(hex[i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

static bool ApplyOwnAllCardsRuntimePatches(bool enable)
{
    uintptr_t base = static_cast<uintptr_t>(findLibrary("libil2cpp.so"));
    if (!base)
    {
        __android_log_print(ANDROID_LOG_WARN, "CueMenu", "OwnAllCards runtime patch skipped: libil2cpp.so base is 0");
        return false;
    }

    long ps = sysconf(_SC_PAGESIZE);
    size_t pageSize = (ps > 0) ? static_cast<size_t>(ps) : 4096u;
    int appliedCount = 0;

    std::vector<uint8_t> origBytes;
    std::vector<uint8_t> patchBytes;
    for (const auto &entry : kOwnAllCardsPatches)
    {
        if (!HexToBytesVec(entry.origHex, origBytes) || !HexToBytesVec(entry.patchHex, patchBytes) ||
            origBytes.size() != patchBytes.size())
        {
            __android_log_print(ANDROID_LOG_WARN, "CueMenu", "OwnAllCards hex error at 0x%llx (%s)",
                                static_cast<unsigned long long>(entry.rva), entry.desc);
            continue;
        }
        size_t len = origBytes.size();
        uint8_t *addr = reinterpret_cast<uint8_t *>(base + entry.rva);
        if (std::memcmp(addr, origBytes.data(), len) != 0 && std::memcmp(addr, patchBytes.data(), len) != 0)
        {
            __android_log_print(ANDROID_LOG_WARN, "CueMenu", "OwnAllCards byte mismatch at 0x%llx (%s)",
                                static_cast<unsigned long long>(entry.rva), entry.desc);
            continue;
        }

        uintptr_t uAddr = reinterpret_cast<uintptr_t>(addr);
        uintptr_t pageStart = uAddr & ~(pageSize - 1);
        size_t pageLen = ((uAddr + len - pageStart + pageSize - 1) / pageSize) * pageSize;
        if (mprotect(reinterpret_cast<void *>(pageStart), pageLen, PROT_READ | PROT_WRITE | PROT_EXEC) == 0)
        {
            const std::vector<uint8_t> &target = enable ? patchBytes : origBytes;
            std::memcpy(addr, target.data(), len);
            __builtin___clear_cache(reinterpret_cast<char *>(addr), reinterpret_cast<char *>(addr + len));
            mprotect(reinterpret_cast<void *>(pageStart), pageLen, PROT_READ | PROT_EXEC);
            ++appliedCount;
        }
        else
        {
            __android_log_print(ANDROID_LOG_WARN, "CueMenu", "mprotect RWX failed at 0x%llx (%s)",
                                static_cast<unsigned long long>(entry.rva), entry.desc);
        }
    }

    if (auto *asdCls = FindClassSmart("AppStaticData", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (FieldInfo *f = FindFieldDeep(asdCls, "ownAllCards"))
        {
            uint8_t val = enable ? 1 : 0;
            Il2cpp::SetFieldStaticValue(f, &val);
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "OwnAllCards runtime patches %s: %d/25 applied",
                        enable ? "ENABLED" : "DISABLED", appliedCount);
    return appliedCount == 25;
}

static int32_t Hook_GetDeckSlotMax(const MethodInfo *)
{
    return 9999;
}

static int32_t Hook_GetPaidDeckSlotMax(const MethodInfo *)
{
    return 9999;
}

static void Hook_NewDeckButtonPressed(void *self, const MethodInfo *method)
{
    void *dsc = self ? *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(self) + 0xa8) : nullptr;
    if (dsc && gFnNewDeckButtonPressedInner)
    {
        *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(dsc) + 0xf8) = 9999;
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "DeckCell::NewDeckButtonPressed -> bypass slot cap (dsc=%p)", dsc);
        gFnNewDeckButtonPressedInner(dsc, nullptr);
        return;
    }
    if (auto orig = gOrigNewDeckButtonPressed.load(std::memory_order_acquire))
        orig(self, method);
}

static void Hook_DeckGetRequiredViewValues(void *self, const MethodInfo *method)
{
    if (auto orig = gOrigDeckGetRequiredViewValues.load(std::memory_order_acquire))
        orig(self, method);
    if (auto *cust = GetCustomerInstanceOnMain())
        *reinterpret_cast<int64_t *>(reinterpret_cast<uintptr_t>(cust) + 0x108) = 9999;
    if (self)
        *reinterpret_cast<int32_t *>(reinterpret_cast<uintptr_t>(self) + 0xf8) = 9999;
}

void Hook_SetupProfileView(void *self, const MethodInfo *method)
{
    std::string customCopy;
    bool isMe = false;
    try
    {
        if (self)
        {
            auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
            ReadValField<bool>(selfObj, "viewingYourProfile", isMe);
            if (isMe)
            {
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    customCopy = gCustomNickname;
                }
                if (!customCopy.empty())
                {
                    ApplyCustomNicknameOnMain(customCopy, false);
                    if (auto *s = Il2cpp::NewString(customCopy.c_str()))
                        WriteStringFieldSafe(selfObj, "nickname", s);
                }
                if (gCfg.unlockXpTree.load(std::memory_order_acquire))
                    ApplyXpTreeStateOnMain(false);
            }
        }
    }
    catch (...)
    {
    }

    if (auto orig = gOrigSetupProfileView.load(std::memory_order_acquire))
        orig(self, method);

    try
    {
        if (self && isMe)
        {
            auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
            if (!customCopy.empty())
            {
                SetTmpTextSafe(ReadObjField(selfObj, "youUsernameLabel"), customCopy);
                SetTmpTextSafe(ReadObjField(selfObj, "usernameLabel"), customCopy);
            }
            if (gCfg.unlockXpTree.load(std::memory_order_acquire))
            {
                if (auto *cust = GetCustomerInstanceOnMain())
                {
                    if (auto *cp = ReadObjField(cust, "custProfile"))
                    {
                        std::string r = ReadStrField(cp, "rank");
                        std::string rUpper;
                        rUpper.reserve(r.size());
                        for (unsigned char ch : r)
                            rUpper.push_back(static_cast<char>(std::toupper(ch)));
                        SetTmpTextSafe(ReadObjField(selfObj, "rankLabel"), rUpper);
                    }
                }
            }
        }
    }
    catch (...)
    {
    }
}

void TickDevClickOnMain()
{
    auto now = std::chrono::steady_clock::now();
    bool forceFirst = gNeedInitialDevApply.load(std::memory_order_acquire);
    if (!forceFirst && gLastDevClickTick.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastDevClickTick).count() < 1500)
        return;
    gLastDevClickTick = now;

    auto *cust = GetCustomerInstanceOnMain();
    if (!cust)
        return;

    std::string customCopy;
    {
        std::lock_guard<std::mutex> lock(gDevClickMtx);
        if (gRealAccountNickname.empty())
        {
            std::string cur = ReadStrField(cust, "iNickname");
            if (!cur.empty() && cur != gCustomNickname)
                gRealAccountNickname = cur;
        }
        customCopy = gCustomNickname;
    }

    bool appliedAny = false;
    if (!customCopy.empty() && ReadStrField(cust, "iNickname") != customCopy)
    {
        ApplyCustomNicknameOnMain(customCopy, true);
        appliedAny = true;
    }

    if (gCfg.unlockXpTree.load(std::memory_order_acquire))
    {
        auto *cp = ReadObjField(cust, "custProfile");
        auto *levelsList = ReadObjField(cust, "levelsList");
        if (cp && levelsList)
        {
            int32_t maxLv = ListGetCount(levelsList);
            int64_t curLv = 0;
            if (maxLv > 0 && ReadIntFieldFlexible(cp, "level", curLv) && curLv < maxLv)
            {
                ApplyXpTreeStateOnMain(true);
                appliedAny = true;
            }
        }
    }

    if (forceFirst && ReadObjField(cust, "levelsList") != nullptr)
        gNeedInitialDevApply.store(false, std::memory_order_release);
    (void)appliedAny;
}

void InstallDevClickHooks()
{
    if (auto *custCls = FindClassSmart("Customer", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *m = FindMethodNG(custCls, "set_nickname", 1); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SetNickname), &tramp) == 0 && tramp)
            {
                gOrigSetNickname.store(reinterpret_cast<SetNicknameFn>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked Customer::set_nickname for Custom/Random Name");
            }
        }
    }

    if (auto *cmCls = FindClassSmart("CustomerManager", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *m = FindMethodNG(cmCls, "CustProfileChanged", 2); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_CustProfileChanged), &tramp) == 0 && tramp)
            {
                gOrigCustProfileChanged.store(reinterpret_cast<CustProfileChangedFn>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked CustomerManager::CustProfileChanged for XP Tree");
            }
        }
    }

    if (auto *xpCls = FindClassSmart("XPLevelUpPopupViewV2", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *m = FindMethodNG(xpCls, "CalculateXPProgress", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_XpCalculateProgress), &tramp) == 0 && tramp)
            {
                gOrigXpCalcProgress.store(reinterpret_cast<XpCalcProgressFn>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked XPLevelUpPopupViewV2::CalculateXPProgress for XP Tree");
            }
        }
        if (auto *mReady = FindMethodNG(xpCls, "IsLevelReadyToClaim", 1); mReady && mReady->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mReady->methodPointer, reinterpret_cast<void *>(Hook_XpIsLevelReadyToClaim), &tramp) == 0 && tramp)
            {
                gOrigXpIsLevelReady.store(reinterpret_cast<XpIsLevelReadyFn>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked XPLevelUpPopupViewV2::IsLevelReadyToClaim for XP Claim");
            }
        }
        if (auto *mClaim = FindMethodNG(xpCls, "ClaimRewardButtonPresssed", 1); mClaim && mClaim->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mClaim->methodPointer, reinterpret_cast<void *>(Hook_XpClaimRewardButtonPresssed), &tramp) == 0 && tramp)
            {
                gOrigXpClaimButton.store(reinterpret_cast<void (*)(void *, int32_t, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked XPLevelUpPopupViewV2::ClaimRewardButtonPresssed for XP Claim");
            }
        }
    }

    if (auto *nodeCls = FindClassSmart("DailyRewardsV2RewardNodeView", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *m = FindMethodNG(nodeCls, "EnableMainButton", 0); m && m->methodPointer)
            gFnNodeEnableMainButton = reinterpret_cast<void (*)(void *, const MethodInfo *)>(m->methodPointer);
        if (auto *m = FindMethodNG(nodeCls, "EnableEasterEggButtonAndDisableMainButton", 0); m && m->methodPointer)
            gFnNodeDisableMainButton = reinterpret_cast<void (*)(void *, const MethodInfo *)>(m->methodPointer);
        if (auto *m = FindMethodNG(nodeCls, "ShowTick", 0); m && m->methodPointer)
            gFnNodeShowTick = reinterpret_cast<void (*)(void *, const MethodInfo *)>(m->methodPointer);
        if (auto *m = FindMethodNG(nodeCls, "HideNextObjectiveText", 0); m && m->methodPointer)
            gFnNodeHideNextObjectiveText = reinterpret_cast<void (*)(void *, const MethodInfo *)>(m->methodPointer);
        if (auto *m = FindMethodNG(nodeCls, "SetCompleteBackgroundFill", 0); m && m->methodPointer)
            gFnNodeSetCompleteBg = reinterpret_cast<void (*)(void *, const MethodInfo *)>(m->methodPointer);
    }

    if (auto *cellCls = FindClassSmart("XPLevelUpV2LevelCombinedCell", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mSetup = FindMethodNG(cellCls, "SetupClaimButton", 0); mSetup && mSetup->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mSetup->methodPointer, reinterpret_cast<void *>(Hook_CellSetupClaimButton), &tramp) == 0 && tramp)
            {
                gOrigCellSetupClaimButton.store(reinterpret_cast<void (*)(void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked XPLevelUpV2LevelCombinedCell::SetupClaimButton for XP Claim");
            }
        }
        if (auto *mRef = FindMethodNG(cellCls, "RefreshCellView", 0); mRef && mRef->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mRef->methodPointer, reinterpret_cast<void *>(Hook_CellRefreshView), &tramp) == 0 && tramp)
            {
                gOrigCellRefreshView.store(reinterpret_cast<void (*)(void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked XPLevelUpV2LevelCombinedCell::RefreshCellView for XP Claim");
            }
        }
    }

    if (auto *clrCls = FindClassSmart("ClaimLevelRewardRequest", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mOk = FindMethodNG(clrCls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mOk->methodPointer, reinterpret_cast<void *>(Hook_ClaimLevelRewardSuccess), &tramp) == 0 && tramp)
            {
                gOrigClaimLevelRewardSuccess.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ClaimLevelRewardRequest::HandleRequestSuccess for Batch XP Claim");
            }
        }
        if (auto *mErr = FindMethodNG(clrCls, "HandleRequestError", 1); mErr && mErr->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mErr->methodPointer, reinterpret_cast<void *>(Hook_ClaimLevelRewardError), &tramp) == 0 && tramp)
            {
                gOrigClaimLevelRewardError.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ClaimLevelRewardRequest::HandleRequestError for XP Claim");
            }
        }
    }

    if (auto *oprCls = FindClassSmart("OpenPackRequest", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mOk = FindMethodNG(oprCls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mOk->methodPointer, reinterpret_cast<void *>(Hook_OpenPackSuccess), &tramp) == 0 && tramp)
            {
                gOrigOpenPackSuccess.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked OpenPackRequest::HandleRequestSuccess for Batch OpenPack");
            }
        }
        if (auto *mErr = FindMethodNG(oprCls, "HandleRequestError", 1); mErr && mErr->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mErr->methodPointer, reinterpret_cast<void *>(Hook_OpenPackError), &tramp) == 0 && tramp)
            {
                gOrigOpenPackError.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked OpenPackRequest::HandleRequestError for Batch OpenPack");
            }
        }
    }

    if (auto *uCls = FindClassSmart("UnprotectAllCardRequest", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mOk = FindMethodNG(uCls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mOk->methodPointer, reinterpret_cast<void *>(Hook_UnprotSuccess), &tramp) == 0 && tramp)
            {
                gOrigUnprotSuccess.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked UnprotectAllCardRequest::HandleRequestSuccess for Batch Unprotect");
            }
        }
        if (auto *mErr = FindMethodNG(uCls, "HandleRequestError", 1); mErr && mErr->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mErr->methodPointer, reinterpret_cast<void *>(Hook_UnprotError), &tramp) == 0 && tramp)
            {
                gOrigUnprotError.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked UnprotectAllCardRequest::HandleRequestError for Batch Unprotect");
            }
        }
    }

    if (auto *rtsCls = FindClassSmart("ReferralTierStatusRequest", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mOk = FindMethodNG(rtsCls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mOk->methodPointer, reinterpret_cast<void *>(Hook_RefStatusSuccess), &tramp) == 0 && tramp)
            {
                gOrigRefStatusSuccess.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ReferralTierStatusRequest::HandleRequestSuccess for Referral");
            }
        }
        if (auto *mErr = FindMethodNG(rtsCls, "HandleRequestError", 1); mErr && mErr->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mErr->methodPointer, reinterpret_cast<void *>(Hook_RefStatusError), &tramp) == 0 && tramp)
            {
                gOrigRefStatusError.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ReferralTierStatusRequest::HandleRequestError for Referral");
            }
        }
    }

    if (auto *rtcCls = FindClassSmart("ReferralTierClaimRequest", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mOk = FindMethodNG(rtcCls, "HandleRequestSuccess", 1); mOk && mOk->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mOk->methodPointer, reinterpret_cast<void *>(Hook_RefClaimSuccess), &tramp) == 0 && tramp)
            {
                gOrigRefClaimSuccess.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ReferralTierClaimRequest::HandleRequestSuccess for Batch Referral");
            }
        }
        if (auto *mErr = FindMethodNG(rtcCls, "HandleRequestError", 1); mErr && mErr->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mErr->methodPointer, reinterpret_cast<void *>(Hook_RefClaimError), &tramp) == 0 && tramp)
            {
                gOrigRefClaimError.store(reinterpret_cast<void (*)(void *, void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ReferralTierClaimRequest::HandleRequestError for Batch Referral");
            }
        }
        EnsureLeagueBuffHooksOnMain();
    }

    if (auto *asdCls = FindClassSmart("AppStaticData", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mMax = FindMethodNG(asdCls, "get_deckSlotMax", 0); mMax && mMax->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mMax->methodPointer, reinterpret_cast<void *>(Hook_GetDeckSlotMax), &tramp) == 0 && tramp)
            {
                gOrigGetDeckSlotMax.store(reinterpret_cast<int32_t (*)(const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked AppStaticData::get_deckSlotMax for Unlimited Decks");
            }
        }
        if (auto *mPaid = FindMethodNG(asdCls, "get_paidDeckSlotMax", 0); mPaid && mPaid->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mPaid->methodPointer, reinterpret_cast<void *>(Hook_GetPaidDeckSlotMax), &tramp) == 0 && tramp)
            {
                gOrigGetPaidDeckSlotMax.store(reinterpret_cast<int32_t (*)(const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked AppStaticData::get_paidDeckSlotMax for Unlimited Decks");
            }
        }
    }

    ApplyOwnAllCardsRuntimePatches(gCfg.ownAllCards.load(std::memory_order_acquire));

    if (auto *dscCls = FindClassSmart("DeckSceneController", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *mInner = FindMethodNG(dscCls, "NewDeckButtonPressed", 0); mInner && mInner->methodPointer)
        {
            gFnNewDeckButtonPressedInner = reinterpret_cast<void (*)(void *, const MethodInfo *)>(mInner->methodPointer);
            if (auto *dcCls = FindClassSmart("DeckCell", "Avid.WhiteLabel.Runtime.dll"))
            {
                if (auto *mNew = FindMethodNG(dcCls, "NewDeckButtonPressed", 0); mNew && mNew->methodPointer)
                {
                    void *tramp = nullptr;
                    if (DobbyHook(mNew->methodPointer, reinterpret_cast<void *>(Hook_NewDeckButtonPressed), &tramp) == 0 && tramp)
                    {
                        gOrigNewDeckButtonPressed.store(reinterpret_cast<void (*)(void *, const MethodInfo *)>(tramp), std::memory_order_release);
                        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked DeckCell::NewDeckButtonPressed for Unlimited Decks");
                    }
                }
            }
        }
        if (auto *mReq = FindMethodNG(dscCls, "GetRequiredViewValues", 0); mReq && mReq->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(mReq->methodPointer, reinterpret_cast<void *>(Hook_DeckGetRequiredViewValues), &tramp) == 0 && tramp)
            {
                gOrigDeckGetRequiredViewValues.store(reinterpret_cast<void (*)(void *, const MethodInfo *)>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked DeckSceneController::GetRequiredViewValues for Unlimited Decks");
            }
        }
    }

    if (auto *pvCls = FindClassSmart("ProfileViewController", "Avid.WhiteLabel.Runtime.dll"))
    {
        if (auto *m = FindMethodNG(pvCls, "SetupProfileView", 0); m && m->methodPointer)
        {
            void *tramp = nullptr;
            if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SetupProfileView), &tramp) == 0 && tramp)
            {
                gOrigSetupProfileView.store(reinterpret_cast<SetupProfileViewFn>(tramp), std::memory_order_release);
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Hooked ProfileViewController::SetupProfileView for Name/Rank");
            }
        }
    }
}

// ============================================================
// Hidden Classic Avatar Injector (REAL & DEV)
// ============================================================
using SelectAvatarSortDataFn = void (*)(void *, Il2CppObject *, const MethodInfo *);
std::atomic<SelectAvatarSortDataFn> gOrigSelectAvatarSortData{nullptr};

void Hook_SelectAvatarSortData(void *self, Il2CppObject *list, const MethodInfo *method)
{
    try
    {
        if (self && list)
        {
            auto *selfObj = reinterpret_cast<Il2CppObject *>(self);
            auto *basicList = ReadObjField(selfObj, "basicList");
            if (basicList && basicList == list)
            {
                auto *keysDict = ReadObjField(selfObj, "avatarKeysDict");
                std::unordered_set<std::string> existing;
                int count = ListGetCount(basicList);
                for (int i = 0; i < count; ++i)
                {
                    if (auto *item = reinterpret_cast<Il2CppString *>(ListGetItem(basicList, i)))
                        existing.insert(item->to_string());
                }

                auto *listCls = Il2cpp::GetObjectClass(basicList);
                auto *mListAdd = listCls ? FindMethodNG(listCls, "Add", 1) : nullptr;
                auto *dictCls = keysDict ? Il2cpp::GetObjectClass(keysDict) : nullptr;
                auto *mDictContains = dictCls ? FindMethodNG(dictCls, "ContainsKey", 1) : nullptr;
                auto *mDictAdd = dictCls ? FindMethodNG(dictCls, "Add", 2) : nullptr;

                int added = 0;
                for (int i = 1; i <= 29; ++i)
                {
                    char buf[16]{};
                    std::snprintf(buf, sizeof(buf), "av_%02d", i);
                    if (existing.find(buf) != existing.end() || !mListAdd)
                        continue;

                    if (auto *s = Il2cpp::NewString(buf))
                    {
                        Il2CppException *exc = nullptr;
                        void *addArgs[] = {s};
                        Il2cpp::RuntimeInvoke(mListAdd, basicList, addArgs, &exc);
                        if (!exc)
                        {
                            existing.insert(buf);
                            ++added;
                            if (keysDict && mDictContains && mDictAdd)
                            {
                                Il2CppException *cExc = nullptr;
                                void *cArgs[] = {s};
                                auto *cRes = Il2cpp::RuntimeInvoke(mDictContains, keysDict, cArgs, &cExc);
                                bool hasKey = (!cExc && cRes && Il2cpp::GetUnboxedValue<uint8_t>(cRes) != 0);
                                if (!hasKey)
                                {
                                    Il2CppException *dExc = nullptr;
                                    void *dArgs[] = {s, s};
                                    Il2cpp::RuntimeInvoke(mDictAdd, keysDict, dArgs, &dExc);
                                }
                            }
                        }
                    }
                }
                if (added > 0)
                {
                    __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                        "Unlocked %d hidden classic avatars in SelectAvatarView::SortData (total=%d)",
                                        added, ListGetCount(basicList));
                }
            }
            else if (auto *premList = ReadObjField(selfObj, "premiumList"); premList && premList == list)
            {
                __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                    "SelectAvatarView::SortData premiumList count=%d", ListGetCount(premList));
            }
        }
    }
    catch (...)
    {
    }

    if (auto orig = gOrigSelectAvatarSortData.load(std::memory_order_acquire))
        orig(self, list, method);
}

void InstallAvatarUnlockHook()
{
    auto *savCls = FindClassSmart("SelectAvatarView", "Avid.WhiteLabel.Runtime.dll");
    auto *m = savCls ? FindMethodNG(savCls, "SortData", 1) : nullptr;
    if (m && m->methodPointer)
    {
        void *tramp = nullptr;
        if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SelectAvatarSortData), &tramp) == 0 && tramp)
        {
            gOrigSelectAvatarSortData.store(reinterpret_cast<SelectAvatarSortDataFn>(tramp), std::memory_order_release);
            __android_log_print(ANDROID_LOG_INFO, "CueMenu",
                                "Hooked SelectAvatarView::SortData for Hidden Classic Avatars");
        }
    }
    else
    {
        __android_log_print(ANDROID_LOG_WARN, "CueMenu",
                            "Could not resolve SelectAvatarView::SortData");
    }
}

// ============================================================
// Cross-Account Firebase Deck Backup & Overwrite (UnityMain)
// ============================================================
enum class DeckTaskKind
{
    None = 0,
    ExportGet = 1,
    ImportSet = 2
};

DeckTaskKind gDeckTaskKind = DeckTaskKind::None;
std::shared_ptr<Il2CppObject> gDeckPendingTask;
std::string gDeckPendingUid;
std::string gDeckPendingName;
std::string gDeckPendingBestKey;
int gDeckPendingCount = 0;
auto gDeckTaskStartedAt = std::chrono::steady_clock::time_point{};
auto gLastDeckTickAt = std::chrono::steady_clock::time_point{};

std::string CurrentUtcIso8601()
{
    std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char buf[32]{};
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc) > 0)
        return std::string(buf);
    return {};
}

std::string FormatIl2CppException(Il2CppException *exc)
{
    if (!exc)
        return "unknown exception";
    auto *obj = reinterpret_cast<Il2CppObject *>(exc);
    auto *cls = Il2cpp::GetObjectClass(obj);
    auto *mToStr = cls ? FindMethodNG(cls, "ToString", 0) : nullptr;
    if (mToStr)
    {
        Il2CppException *ignored = nullptr;
        auto *res = reinterpret_cast<Il2CppString *>(Il2cpp::RuntimeInvoke(mToStr, obj, nullptr, &ignored));
        if (res && !ignored)
        {
            std::string s = res->to_string();
            if (s.size() > 400)
                s.resize(400);
            return s;
        }
    }
    return cls && Il2cpp::GetClassName(cls) ? Il2cpp::GetClassName(cls) : "exception";
}

Il2CppObject *InvokeMethodExc(Il2CppObject *inst, const char *name, void **args, int argc, std::string &errOut)
{
    if (!inst)
    {
        errOut = std::string("null target for ") + name;
        return nullptr;
    }
    auto *cls = Il2cpp::GetObjectClass(inst);
    auto *m = FindMethodNG(cls, name, argc);
    if (!m)
    {
        errOut = std::string("method not found: ") + name;
        return nullptr;
    }
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, inst, args, &exc);
    if (exc)
    {
        errOut = std::string(name) + " threw: " + FormatIl2CppException(exc);
        return nullptr;
    }
    return res;
}

Il2CppObject *InvokeStaticMethodExc(Il2CppClass *cls, const char *name, void **args, int argc, std::string &errOut)
{
    if (!cls)
    {
        errOut = std::string("null class for ") + name;
        return nullptr;
    }
    auto *m = FindMethodNG(cls, name, argc);
    if (!m)
    {
        errOut = std::string("static method not found: ") + name;
        return nullptr;
    }
    Il2CppException *exc = nullptr;
    auto *res = Il2cpp::RuntimeInvoke(m, nullptr, args, &exc);
    if (exc)
    {
        errOut = std::string(name) + " threw: " + FormatIl2CppException(exc);
        return nullptr;
    }
    return res;
}

Il2CppObject *GetCustomerInstance()
{
    auto *custCls = FindClassSmart("Customer", "Avid.WhiteLabel.Runtime.dll");
    if (!custCls)
        return nullptr;
    std::string err;
    return InvokeStaticMethodExc(custCls, "get_Instance", nullptr, 0, err);
}

bool GetCustomerCustIdAndName(std::string &custIdOut, std::string &nameOut)
{
    custIdOut.clear();
    nameOut.clear();
    auto *cust = GetCustomerInstance();
    if (!cust)
        return false;
    std::string err;
    if (auto *cidStr = reinterpret_cast<Il2CppString *>(InvokeMethodExc(cust, "get_custId", nullptr, 0, err)))
        custIdOut = cidStr->to_string();
    if (custIdOut.empty())
        custIdOut = ReadStrField(cust, "_custId");
    nameOut = ReadStrField(cust, "iNickname");
    return !custIdOut.empty();
}

Il2CppObject *GetUserDecksDbRef(const std::string &custId, std::string &errOut)
{
    auto *appCls = FindClassSmart("Firebase.FirebaseApp", "Firebase.App.dll");
    auto *app = InvokeStaticMethodExc(appCls, "get_DefaultInstance", nullptr, 0, errOut);
    if (!app)
    {
        if (errOut.empty())
            errOut = "FirebaseApp.DefaultInstance is null";
        return nullptr;
    }

    auto *dbCls = FindClassSmart("Firebase.Database.FirebaseDatabase", "Firebase.Database.dll");
    void *getInstArgs[] = {app};
    auto *db = InvokeStaticMethodExc(dbCls, "GetInstance", getInstArgs, 1, errOut);
    if (!db)
    {
        if (errOut.empty())
            errOut = "FirebaseDatabase.GetInstance(app) returned null";
        return nullptr;
    }

    std::string path = "deckV2/" + custId;
    auto *pathStr = Il2cpp::NewString(path.c_str());
    if (!pathStr)
    {
        errOut = "NewString failed for deckV2 path";
        return nullptr;
    }
    void *refArgs[] = {pathStr};
    auto *dbRef = InvokeMethodExc(db, "GetReference", refArgs, 1, errOut);
    if (!dbRef && errOut.empty())
        errOut = "DatabaseReference null for " + path;
    return dbRef;
}

void FailDeckSync(const std::string &msg)
{
    __android_log_print(ANDROID_LOG_WARN, "CueMenu", "DeckSync: %s", msg.c_str());
    CallHostVoidStaticStr1("setDeckBackupStatus", msg);
    CallHostVoidStaticInt("setDeckBackupBusy", 0);
    gDeckPendingTask.reset();
    gDeckTaskKind = DeckTaskKind::None;
}

void StartDeckExportOnMain()
{
    if (gDeckTaskKind != DeckTaskKind::None)
        return;

    std::string custId, name;
    if (!GetCustomerCustIdAndName(custId, name))
    {
        FailDeckSync("Not logged in yet (no Customer ID).");
        return;
    }

    std::string err;
    auto *dbRef = GetUserDecksDbRef(custId, err);
    if (!dbRef)
    {
        FailDeckSync("Deck export init error: " + err);
        return;
    }

    auto *task = InvokeMethodExc(dbRef, "GetValueAsync", nullptr, 0, err);
    if (!task)
    {
        FailDeckSync("GetValueAsync error: " + err);
        return;
    }

    gDeckPendingTask = Il2cpp::GC::RetainObject(task);
    gDeckTaskKind = DeckTaskKind::ExportGet;
    gDeckPendingUid = custId;
    gDeckPendingName = name;
    gDeckPendingBestKey.clear();
    gDeckPendingCount = 0;
    gDeckTaskStartedAt = std::chrono::steady_clock::now();
    CallHostVoidStaticInt("setDeckBackupBusy", 1);
    CallHostVoidStaticStr1("setDeckBackupStatus", "Fetching decks from Firebase...");
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Started deck export GetValueAsync for custId=%s", custId.c_str());
}

void StartDeckImportOnMain(const std::string &rawDecksJson, int deckCount)
{
    if (gDeckTaskKind != DeckTaskKind::None)
        return;

    std::string custId, name;
    if (!GetCustomerCustIdAndName(custId, name))
    {
        FailDeckSync("Please log in before importing decks.");
        return;
    }

    std::string bestKey;
    double bestLastPlayed = -1.0;
    auto parsed = nlohmann::json::parse(rawDecksJson, nullptr, false);
    if (parsed.is_object())
    {
        for (auto it = parsed.begin(); it != parsed.end(); ++it)
        {
            if (!it.value().is_object())
                continue;
            if (bestKey.empty())
                bestKey = it.key();
            if (it.value().contains("lastPlayed"))
            {
                const auto &lpVal = it.value()["lastPlayed"];
                double lpNum = -1.0;
                if (lpVal.is_number())
                {
                    lpNum = lpVal.get<double>();
                }
                else if (lpVal.is_string())
                {
                    try { lpNum = std::stod(lpVal.get<std::string>()); } catch (...) {}
                }
                if (lpNum > bestLastPlayed)
                {
                    bestLastPlayed = lpNum;
                    bestKey = it.key();
                }
            }
        }
    }

    std::string err;
    auto *dbRef = GetUserDecksDbRef(custId, err);
    if (!dbRef)
    {
        FailDeckSync("Deck import init error: " + err);
        return;
    }

    auto *jsonStr = Il2cpp::NewString(rawDecksJson.c_str());
    if (!jsonStr)
    {
        FailDeckSync("Failed to allocate IL2CPP string for decks JSON.");
        return;
    }

    void *setArgs[] = {jsonStr};
    auto *task = InvokeMethodExc(dbRef, "SetRawJsonValueAsync", setArgs, 1, err);
    if (!task)
    {
        FailDeckSync("SetRawJsonValueAsync error: " + err);
        return;
    }

    gDeckPendingTask = Il2cpp::GC::RetainObject(task);
    gDeckTaskKind = DeckTaskKind::ImportSet;
    gDeckPendingUid = custId;
    gDeckPendingName = name;
    gDeckPendingBestKey = bestKey;
    gDeckPendingCount = deckCount;
    gDeckTaskStartedAt = std::chrono::steady_clock::now();
    CallHostVoidStaticInt("setDeckBackupBusy", 1);
    CallHostVoidStaticStr1("setDeckBackupStatus", "Overwriting decks on current account...");
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Started SetRawJsonValueAsync (%d decks, bestKey=%s) for custId=%s",
                        deckCount, bestKey.c_str(), custId.c_str());
}

void RefreshActiveDecksAfterImportOnMain(const std::string &bestKey)
{
    if (!bestKey.empty())
    {
        if (auto *cust = GetCustomerInstance())
        {
            if (auto *keyStr = Il2cpp::NewString(bestKey.c_str()))
            {
                std::string err;
                void *args[] = {keyStr};
                InvokeMethodExc(cust, "SetSelectedDeckKey", args, 1, err);
                if (!err.empty())
                    __android_log_print(ANDROID_LOG_WARN, "CueMenu", "SetSelectedDeckKey warn: %s", err.c_str());
            }
        }
    }

    if (auto *dscCls = FindClassSmart("DeckSceneController", "Avid.WhiteLabel.Runtime.dll"))
    {
        auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(dscCls, 8);
        for (const auto &obj : snap.objects)
        {
            if (!obj || !UnityObjectAlive(obj.get()))
                continue;
            std::string err;
            if (FindMethodNG(Il2cpp::GetObjectClass(obj.get()), "LoadDecks", 1))
            {
                void *args[] = {nullptr};
                InvokeMethodExc(obj.get(), "LoadDecks", args, 1, err);
            }
            else if (FindMethodNG(Il2cpp::GetObjectClass(obj.get()), "LoadDecks", 0))
            {
                InvokeMethodExc(obj.get(), "LoadDecks", nullptr, 0, err);
            }
            if (!err.empty())
                __android_log_print(ANDROID_LOG_WARN, "CueMenu", "DeckSceneController::LoadDecks warn: %s", err.c_str());
            else
                __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Triggered live DeckSceneController::LoadDecks refresh");
        }
    }
}

void TickDeckSyncOnMain()
{
    auto now = std::chrono::steady_clock::now();
    if (gDeckTaskKind == DeckTaskKind::None)
    {
        if (gLastDeckTickAt.time_since_epoch().count() != 0 &&
            now - gLastDeckTickAt < std::chrono::milliseconds(200))
            return;
        gLastDeckTickAt = now;

        std::string pendingJson = CallHostStringStatic("consumePendingImportDecksJson");
        if (!pendingJson.empty())
        {
            int count = CallHostIntStatic("getPendingImportDeckCount");
            StartDeckImportOnMain(pendingJson, count);
        }
        return;
    }

    if (gLastDeckTickAt.time_since_epoch().count() != 0 &&
        now - gLastDeckTickAt < std::chrono::milliseconds(80))
        return;
    gLastDeckTickAt = now;

    if (now - gDeckTaskStartedAt > std::chrono::seconds(20))
    {
        FailDeckSync("Firebase deck sync timed out.");
        return;
    }

    Il2CppObject *task = gDeckPendingTask.get();
    if (!task)
    {
        FailDeckSync("Firebase task handle lost.");
        return;
    }

    std::string err;
    auto *doneBox = InvokeMethodExc(task, "get_IsCompleted", nullptr, 0, err);
    if (!doneBox)
    {
        FailDeckSync("Task.IsCompleted error: " + err);
        return;
    }
    if (Il2cpp::GetUnboxedValue<uint8_t>(doneBox) == 0)
        return;

    auto *faultBox = InvokeMethodExc(task, "get_IsFaulted", nullptr, 0, err);
    if (faultBox && Il2cpp::GetUnboxedValue<uint8_t>(faultBox) != 0)
    {
        std::string exErr;
        auto *exObj = InvokeMethodExc(task, "get_Exception", nullptr, 0, exErr);
        std::string exText = exObj ? FormatIl2CppException(reinterpret_cast<Il2CppException *>(exObj)) : exErr;
        FailDeckSync("Firebase error: " + exText);
        return;
    }

    auto *cancelBox = InvokeMethodExc(task, "get_IsCanceled", nullptr, 0, err);
    if (cancelBox && Il2cpp::GetUnboxedValue<uint8_t>(cancelBox) != 0)
    {
        FailDeckSync("Firebase deck request canceled.");
        return;
    }

    const DeckTaskKind kind = gDeckTaskKind;
    if (kind == DeckTaskKind::ExportGet)
    {
        std::string resErr;
        auto *snapObj = InvokeMethodExc(task, "get_Result", nullptr, 0, resErr);
        if (!snapObj)
            snapObj = ReadObjField(task, "m_result");
        if (!snapObj)
        {
            FailDeckSync("Export snapshot missing: " + resErr);
            return;
        }

        auto *existsBox = InvokeMethodExc(snapObj, "get_Exists", nullptr, 0, err);
        if (!existsBox || Il2cpp::GetUnboxedValue<uint8_t>(existsBox) == 0)
        {
            FailDeckSync("No decks found on this account.");
            return;
        }

        auto *rawStr = reinterpret_cast<Il2CppString *>(InvokeMethodExc(snapObj, "GetRawJsonValue", nullptr, 0, err));
        std::string rawJson = rawStr ? rawStr->to_string() : std::string{};
        if (rawJson.empty() || rawJson == "null")
        {
            FailDeckSync("No decks found on this account.");
            return;
        }

        auto parsed = nlohmann::json::parse(rawJson, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
        {
            FailDeckSync("Failed to parse Firebase decks JSON.");
            return;
        }

        nlohmann::json cleanDecks = nlohmann::json::object();
        int deckCount = 0;
        for (auto it = parsed.begin(); it != parsed.end(); ++it)
        {
            if (it.value().is_object() && (it.value().contains("cards") || it.value().contains("name")))
            {
                cleanDecks[it.key()] = it.value();
                deckCount++;
            }
        }
        if (deckCount == 0)
        {
            FailDeckSync("No valid decks found on this account.");
            return;
        }

        nlohmann::json envelope = nlohmann::json::object();
        envelope["format"] = "cue_decks_v1";
        envelope["exportedAt"] = CurrentUtcIso8601();
        envelope["sourceAccount"] = !gDeckPendingName.empty() ? gDeckPendingName : gDeckPendingUid;
        envelope["sourceCustId"] = gDeckPendingUid;
        envelope["deckCount"] = deckCount;
        envelope["decks"] = cleanDecks;

        gDeckPendingTask.reset();
        gDeckTaskKind = DeckTaskKind::None;
        CallHostVoidStaticStrInt("exportDecksJson", envelope.dump(2), deckCount);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Exported %d decks for custId=%s", deckCount, gDeckPendingUid.c_str());
    }
    else if (kind == DeckTaskKind::ImportSet)
    {
        const std::string bestKey = gDeckPendingBestKey;
        const int count = gDeckPendingCount;
        gDeckPendingTask.reset();
        gDeckTaskKind = DeckTaskKind::None;

        RefreshActiveDecksAfterImportOnMain(bestKey);
        std::string msg = "Imported & overwritten " + std::to_string(count) + " decks! Open DECKS to view.";
        CallHostVoidStaticStr1("setDeckBackupStatus", msg);
        CallHostVoidStaticInt("setDeckBackupBusy", 0);
        __android_log_print(ANDROID_LOG_INFO, "CueMenu", "%s", msg.c_str());
    }
}

// ============================================================
// UnitySynchronizationContext::Exec Hook (UnityMain Frame Tick)
// ============================================================
using VoidMethodFn = void (*)(void *, const MethodInfo *);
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
        return;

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

#if CUE_DEV_BOT
    try { TriggerTopRankerSyncOnMain(false); } catch (...) {}
    try { TickBotChatOnMain(); } catch (...) {}
#endif
    try { TickDevClickOnMain(); } catch (...) {}
    try { TickDeckSyncOnMain(); } catch (...) {}
    try { TickCueSpyOnMain(); } catch (...) {}
    try { TickFriendChallengeRecoveryOnMain(); } catch (...) {}
    try { TickAutoWinBotOnMain(); } catch (...) {}
    try { TickLeagueBuffOnMain(); } catch (...) {}
}

void InstallMainDispatcher()
{
    auto *cls = Il2cpp::FindClass("UnityEngine.UnitySynchronizationContext");
    auto *m = cls ? FindMethodNG(cls, "Exec", 0) : nullptr;
    if (!m || !m->methodPointer)
        return;
    gSyncInstalling.store(true, std::memory_order_release);
    void *tramp = nullptr;
    if (DobbyHook(m->methodPointer, reinterpret_cast<void *>(Hook_SyncExec), &tramp) == 0 && tramp)
        gOrigSyncExec.store(reinterpret_cast<VoidMethodFn>(tramp), std::memory_order_release);
    gSyncInstalling.store(false, std::memory_order_release);
}

// ============================================================
// ImGui UI Styling & Widgets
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
        // 0: Navy Blue (Default — obsidian-navy match)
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
    std::string btnLbl = std::string("?##cue_hlp_") + id;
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
        ImGui::OpenPopup("##cue_help_popup");
        gOpenHelpPopupNext = false;
    }
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float minW = std::min(disp.x * 0.72f, std::max(540.f, 620.f * std::max(0.85f, factor)));
    float maxW = std::min(disp.x * 0.86f, std::max(720.f, 820.f * std::max(0.85f, factor)));
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(minW, 0.f), ImVec2(maxW, disp.y * 0.72f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.f, 16.f));
    if (ImGui::BeginPopup("##cue_help_popup", ImGuiWindowFlags_AlwaysAutoResize))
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
        std::string closeLbl = std::string(lp.closeBtn) + "##cue_hlp_close";
        if (ImGui::Button(closeLbl.c_str(), ImVec2(closeW, 0.f)))
            ImGui::CloseCurrentPopup();
        ImGui::PopStyleColor(4);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

const char *GetEditionBadgeLabel()
{
#if CUE_DEV_BOT
    return "Dev version";
#else
    return "VIP version";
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
#if CUE_DEV_BOT
    const ImU32 fillCol = IM_COL32(34, 197, 94, 255);    // Vivid Emerald (#22C55E)
    const ImU32 rimCol  = IM_COL32(134, 239, 172, 220);  // Soft Mint Rim
    const ImU32 txtCol  = IM_COL32(6, 36, 18, 255);
#else
    const ImU32 fillCol = IM_COL32(250, 204, 21, 255);   // Gold (#FACC15)
    const ImU32 rimCol  = IM_COL32(254, 240, 138, 220);  // Warm Gold Rim
    const ImU32 txtCol  = IM_COL32(28, 19, 0, 255);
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
    ImGui::InvisibleButton("##cue_resize_grip", ImVec2(kGripSize, kGripSize));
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

void DrawTopCenterToggler()
{
    if (!gCfg.showToggle)
        return;
    const LangPack &lp = L();
    const MenuPalette &pal = CurrentPalette();
    const bool invis = gCfg.transparentToggle;
    const float tScale = std::clamp(gCfg.toggleScale, 0.5f, 2.0f);
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, 6.f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.f * tScale, 6.f * tScale));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, invis ? 0.f : 1.f);

    ImVec4 bgCol = pal.headerBg;
    bgCol.w = 0.90f;
    ImGui::PushStyleColor(ImGuiCol_Border, invis ? ImVec4(0, 0, 0, 0) : pal.border);
    ImGui::PushStyleColor(ImGuiCol_Button, invis ? ImVec4(0, 0, 0, 0) : bgCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, invis ? ImVec4(0, 0, 0, 0) : pal.controlHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, invis ? ImVec4(0, 0, 0, 0) : pal.tabActiveBg);
    ImGui::PushStyleColor(ImGuiCol_Text, invis ? ImVec4(0, 0, 0, 0) : pal.text);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("##cue_top_toggler", nullptr, flags))
    {
        ImGui::SetWindowFontScale(tScale);
        std::string lbl = std::string(gCfg.menuVisible ? lp.toggleHide : lp.toggleOpen) + "##cue_tgl";
        if (ImGui::Button(lbl.c_str()))
            gCfg.menuVisible = !gCfg.menuVisible;
    }
    ImGui::End();
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(5);
}

const char *SlotLabel(int32_t slot, const LangPack &lp)
{
    switch (slot)
    {
    case 0: return lp.slotLeft;
    case 1: return lp.slotMid;
    case 2: return lp.slotRight;
    default: return lp.slotUnk;
    }
}

void DrawCardRow(const SpyCardInfo &c, bool showSlot, bool showFlipTag, bool showAbility, const LangPack &lp)
{
    ImVec4 rarCol = RarityColor(c.rarity, c.acquireType);
    const char *rarTxt = RarityName(c.rarity, c.acquireType);

    if (showSlot)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.86f, 0.30f, 1.00f));
        ImGui::Text("[%s]", SlotLabel(c.slot, lp));
        ImGui::PopStyleColor();
        ImGui::SameLine(0.f, 8.f);
    }

    ImGui::PushStyleColor(ImGuiCol_Text, rarCol);
    ImGui::Text("%s", c.name.c_str());
    ImGui::PopStyleColor();

    ImGui::SameLine(0.f, 8.f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.00f, 1.00f));
    ImGui::Text("[E:%d | P:%d]", c.curEnergy, c.curPower);
    ImGui::PopStyleColor();

    if (c.curEnergy != c.baseEnergy || c.curPower != c.basePower)
    {
        ImGui::SameLine(0.f, 6.f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.72f, 0.82f, 0.90f));
        ImGui::Text("(%d/%d)", c.baseEnergy, c.basePower);
        ImGui::PopStyleColor();
    }

    ImGui::SameLine(0.f, 8.f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(rarCol.x, rarCol.y, rarCol.z, 0.85f));
    ImGui::Text("[%s]", rarTxt);
    ImGui::PopStyleColor();

    if (showFlipTag)
    {
        ImGui::SameLine(0.f, 6.f);
        ImVec4 tagCol = c.isFrontFacing ? ImVec4(0.35f, 0.95f, 0.55f, 1.00f) : ImVec4(1.00f, 0.58f, 0.25f, 1.00f);
        ImGui::PushStyleColor(ImGuiCol_Text, tagCol);
        ImGui::Text("[%s]", c.isFrontFacing ? lp.tagRevealed : lp.tagFaceDown);
        ImGui::PopStyleColor();
    }
    if (c.isLocked)
    {
        ImGui::SameLine(0.f, 6.f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.60f, 1.00f, 1.00f));
        ImGui::Text("[%s]", lp.tagLocked);
        ImGui::PopStyleColor();
    }
    if (c.isBurning)
    {
        ImGui::SameLine(0.f, 6.f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.42f, 0.25f, 1.00f));
        ImGui::Text("[%s]", lp.tagBurning);
        ImGui::PopStyleColor();
    }

    if (showAbility && !c.abilityText.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.76f, 0.82f, 0.90f, 0.92f));
        if (!c.abilityTitle.empty())
            ImGui::TextWrapped("   %s: %s", c.abilityTitle.c_str(), c.abilityText.c_str());
        else
            ImGui::TextWrapped("   %s", c.abilityText.c_str());
        ImGui::PopStyleColor();
    }
}

void DrawMiniHud(const SpySnapshot &snap, float winFontScale, float factor)
{
    if (!gCfg.showMiniHud || !snap.inMatch)
        return;

    const LangPack &lp = L();
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float hudW = std::min(disp.x * 0.94f, std::max(760.f, 880.f * std::max(0.85f, factor)));
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.44f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(hudW, 0.f), ImVec2(disp.x * 0.96f, disp.y * 0.46f));
    ImGui::SetNextWindowBgAlpha(std::clamp(gCfg.hudAlpha, 0.35f, 0.95f));

    std::string title = std::string(lp.hudTitle) + "###cue_mini_hud_v2";
    if (ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing))
    {
        ImGui::SetWindowFontScale(winFontScale * 0.90f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.00f, 1.00f));
        ImGui::Text("R%d | T%d | %s: %d | %s: %d",
                    snap.roundNumber + 1, snap.turnNumber + 1,
                    lp.oppEnergyLbl, snap.oppEnergy,
                    lp.hudPlaySum, snap.totalPlayPower);
        ImGui::PopStyleColor();

        ImGui::Separator();
        if (!snap.playCards.empty())
        {
            for (const auto &c : snap.playCards)
                DrawCardRow(c, true, false, false, lp);
        }
        else
        {
            ImGui::TextDisabled("%s: %s", lp.secPlayHdr, lp.emptyList);
        }

        if (!snap.handCards.empty())
        {
            ImGui::Separator();
            for (size_t i = 0; i < snap.handCards.size(); ++i)
                DrawCardRow(snap.handCards[i], false, false, false, lp);
        }
    }
    ImGui::End();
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
        gCfg.menuVisible = false;
        if (ImGui::GetCurrentContext())
        {
            static std::string iniPath = ResolvePrivateDir() + "/imgui.ini";
            ImGui::GetIO().IniFilename = iniPath.c_str();
            ImGui::LoadIniSettingsFromDisk(iniPath.c_str());
        }
        styleInit = true;
    }

    if (!Il2cpp::IsDumperReady())
        Il2cpp::Init();
    Il2cpp::RuntimeThreadLease runtimeThread;
    if (!runtimeThread)
    {
        gIl2cppRetryPending.store(true, std::memory_order_release);
        return;
    }
    if (!Il2cpp::GetAssembly("Assembly-CSharp"))
    {
        gIl2cppRetryPending.store(true, std::memory_order_release);
        return;
    }

    Keyboard::Init();
    InstallMainDispatcher();
    InstallAvatarUnlockHook();
    InstallTargetPickerHook();
    InstallDrawOrderHook();
    InstallPhotonWss443Hook();
    InstallFriendChallengeFixHook();
    InstallMatchmakingCustomHook();
    InstallDevClickHooks();
#if CUE_DEV_BOT
    InstallTopRankerBotHook();
    InstallOpponentRankHook();
    InstallBotChatHook();
#endif
    gIl2cppRetryPending.store(false, std::memory_order_release);
    gIl2cppReady.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "IL2CPP initialized & SyncExec hook installed");
}

void DrawDeckOrderBody(const SpySnapshot &snap, const LangPack &lp, float winFontScale)
{
    const MenuPalette &pal = CurrentPalette();
    if (!snap.inMatch)
    {
        StartDeckSnapshot sdSnap;
        {
            std::lock_guard<std::mutex> lock(gStartDeckMtx);
            sdSnap = gStartDeckSnap;
        }

        bool shOn = gCfg.enableStartingHand.load();
        if (ImGui::Checkbox(lp.drawShEnableLbl, &shOn))
        {
            gCfg.enableStartingHand.store(shOn);
            SaveConfig();
        }

        std::vector<std::string> shList = GetStartingHandCopyForDeck(sdSnap.deckKey);
        size_t shCnt = shList.size();
        if (ImGui::Button(lp.drawClearLbl))
            ClearStartingHand(sdSnap.deckKey);
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
        if (ImGui::Button(lp.drawAutoFillLbl))
            AutoFillStartingHand(sdSnap.deckKey, sdSnap.cards);
        ImGui::PopStyleColor(3);
        ImGui::SameLine();
        ImGui::TextColored(
            shCnt > 0 ? ImVec4(0.45f, 0.95f, 0.55f, 1.00f) : pal.textMuted,
            lp.drawShCountFmt,
            shCnt, sdSnap.deckName.empty() ? lp.emptyList : sdSnap.deckName.c_str());

        ImGui::TextDisabled("%s", lp.drawShHint);
        ImGui::Separator();

        if (sdSnap.cards.empty() || sdSnap.deckKey.empty())
        {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", lp.drawNotLoaded);
            return;
        }

        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.windowBg);
        if (ImGui::BeginChild("##start_hand_scroll", ImVec2(0, 0), ImGuiChildFlags_Border))
        {
            ImGui::SetWindowFontScale(winFontScale);
            int rowId = 0;
            for (size_t r = 0; r < shList.size(); ++r)
            {
                const std::string &wantCode = shList[r];
                const StartDeckCardInfo *cardPtr = nullptr;
                for (const auto &c : sdSnap.cards)
                {
                    if (c.code == wantCode)
                    {
                        cardPtr = &c;
                        break;
                    }
                }
                if (!cardPtr)
                    continue;
                int rank = static_cast<int>(r) + 1;
                bool isOpeningSlot = (rank <= 5);

                ImGui::PushID("sh_card");
                ImGui::PushID(rowId++);

                if (ImGui::SmallButton("^"))
                    MoveStartingHand(sdSnap.deckKey, cardPtr->code, -1);
                ImGui::SameLine(0.f, 4.f);
                if (ImGui::SmallButton("v"))
                    MoveStartingHand(sdSnap.deckKey, cardPtr->code, +1);
                ImGui::SameLine(0.f, 6.f);

                if (isOpeningSlot)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.45f, 0.30f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.92f, 0.40f, 1.00f));
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.86f, 0.95f, 1.00f, 1.00f));
                }

                char rowBuf[256];
                std::snprintf(rowBuf, sizeof(rowBuf), "[%s #%d] %s  (E:%d P:%d)",
                              isOpeningSlot ? lp.drawShOpenTag : lp.drawShFollowTag,
                              rank, cardPtr->name.c_str(), cardPtr->energy, cardPtr->power);

                if (ImGui::Button(rowBuf, ImVec2(-1.f, 0.f)))
                    ToggleStartingHand(sdSnap.deckKey, cardPtr->code);

                ImGui::PopStyleColor(2);
                ImGui::PopID();
                ImGui::PopID();
            }
            for (size_t i = 0; i < sdSnap.cards.size(); ++i)
            {
                const auto &c = sdSnap.cards[i];
                if (IsStartingHand(sdSnap.deckKey, c.code, nullptr))
                    continue;
                ImGui::PushID("sh_card");
                ImGui::PushID(rowId++);

                ImGui::PushStyleColor(ImGuiCol_Button, pal.controlBg);
                ImGui::PushStyleColor(ImGuiCol_Text, RarityColor(c.rarity, c.acquireType));

                char rowBuf[256];
                std::snprintf(rowBuf, sizeof(rowBuf), "[+] %s  (E:%d P:%d)", c.name.c_str(), c.energy, c.power);

                if (ImGui::Button(rowBuf, ImVec2(-1.f, 0.f)))
                    ToggleStartingHand(sdSnap.deckKey, c.code);

                ImGui::PopStyleColor(2);
                ImGui::PopID();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }

    bool doOn = gCfg.enableDrawOrder.load();
    if (ImGui::Checkbox(lp.drawDoEnableLbl, &doOn))
    {
        gCfg.enableDrawOrder.store(doOn);
        SaveConfig();
    }

    size_t prioCount = GetDrawPriorityCount();
    if (ImGui::Button(lp.drawClearLbl))
        ClearDrawPriority();
    ImGui::SameLine();
    ImGui::TextColored(
        prioCount > 0 ? ImVec4(0.45f, 0.95f, 0.55f, 1.00f) : pal.textMuted,
        lp.drawDoQueueFmt,
        prioCount);

    ImGui::TextDisabled("%s", lp.drawDoHint);
    ImGui::Separator();

    if (snap.myDeckCards.empty())
    {
        ImGui::TextDisabled("%s", lp.emptyList);
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.windowBg);
    if (ImGui::BeginChild("##draw_order_scroll", ImVec2(0, 0), ImGuiChildFlags_Border))
    {
        ImGui::SetWindowFontScale(winFontScale);
        for (size_t i = 0; i < snap.myDeckCards.size(); ++i)
        {
            const auto &c = snap.myDeckCards[i];
            int rank = 0;
            bool queued = IsDrawPriority(c.code, &rank);
            ImGui::PushID("draw_ord");
            ImGui::PushID(static_cast<int>(i));

            if (queued)
            {
                if (ImGui::SmallButton("^"))
                    MoveDrawPriority(c.code, -1);
                ImGui::SameLine(0.f, 4.f);
                if (ImGui::SmallButton("v"))
                    MoveDrawPriority(c.code, +1);
                ImGui::SameLine(0.f, 6.f);
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.92f, 0.40f, 1.00f));
            }
            else
            {
                ImGui::PushStyleColor(ImGuiCol_Button, pal.controlBg);
                ImGui::PushStyleColor(ImGuiCol_Text, RarityColor(c.rarity, c.acquireType));
            }

            char rowBuf[256];
            if (queued)
                std::snprintf(rowBuf, sizeof(rowBuf), "[#%d] %s  (E:%d P:%d)", rank, c.name.c_str(), c.curEnergy, c.curPower);
            else
                std::snprintf(rowBuf, sizeof(rowBuf), "[+] %s  (E:%d P:%d)", c.name.c_str(), c.curEnergy, c.curPower);

            if (ImGui::Button(rowBuf, ImVec2(-1.f, 0.f)))
                ToggleDrawPriority(c.code);

            ImGui::PopStyleColor(2);
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void DrawDeckIconAndPopup(const SpySnapshot &snap, float winFontScale, float factor, const LangPack &lp)
{
    if (!snap.inMatch)
    {
        gDrawPopupOpen = false;
        return;
    }

    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float rx = disp.x * 0.05f;
    float ry = disp.y * 0.89f;
    float rw = disp.x * 0.16f;
    float rh = disp.y * 0.10f;
    if (snap.deckSleeveRectValid && snap.screenW > 0 && snap.screenH > 0)
    {
        float sx = disp.x / static_cast<float>(snap.screenW);
        float sy = disp.y / static_cast<float>(snap.screenH);
        rx = snap.deckSleeveX * sx;
        ry = snap.deckSleeveY * sy;
        rw = snap.deckSleeveW * sx;
        rh = snap.deckSleeveH * sy;
    }

    ImGui::SetNextWindowPos(ImVec2(rx, ry), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(rw, rh), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.f, 1.f));
    ImGuiWindowFlags hitFlags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoTitleBar |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    if (ImGui::Begin("##cue_deck_sleeve_hitbox", nullptr, hitFlags))
    {
        if (ImGui::InvisibleButton("##cue_deck_sleeve_hit", ImVec2(rw, rh)))
            gDrawPopupOpen = !gDrawPopupOpen;
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    if (!gDrawPopupOpen)
        return;

    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.52f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(disp.x * 0.88f, 760.f), std::min(disp.y * 0.55f, 760.f)), ImGuiCond_FirstUseEver);
    std::string popTitle = std::string(lp.drawPopupTitle) + "###cue_draw_popup";
    if (ImGui::Begin(popTitle.c_str(), &gDrawPopupOpen, ImGuiWindowFlags_NoFocusOnAppearing))
    {
        float popFs = winFontScale * 0.95f;
        ImGui::SetWindowFontScale(popFs);
        DrawDeckOrderBody(snap, lp, popFs);
    }
    ImGui::End();
}

void DrawThread()
{
    if (!gIl2cppReady.load(std::memory_order_acquire))
    {
        static auto nextRetry = std::chrono::steady_clock::time_point{};
        auto now = std::chrono::steady_clock::now();
        if (gIl2cppRetryPending.load(std::memory_order_acquire) && now >= nextRetry)
        {
            nextRetry = now + std::chrono::milliseconds(400);
            OnInit();
        }
        return;
    }

    Il2cpp::RuntimeThreadLease lease;
    if (!lease)
        return;

    Keyboard::Update();

    SpySnapshot snap;
    {
        std::lock_guard<std::mutex> lock(gSnapMtx);
        snap = gSnap;
    }

    const LangPack &lp = L();
    const float factor = kFontScaleFactors[std::clamp(gCfg.fontScaleIdx, 0, 4)];
    const float baseScale = (ImGui::GetFont() && ImGui::GetFont()->Scale > 0.05f) ? ImGui::GetFont()->Scale : 1.0f;
    const float winFontScale = std::clamp(factor / baseScale, 0.25f, 3.0f);

    DrawTopCenterToggler();
    DrawMiniHud(snap, winFontScale, factor);
    DrawDeckIconAndPopup(snap, winFontScale, factor, lp);
    DrawFriendChallengeStatusPill();

    if (!gCfg.menuVisible)
        return;

    const MenuPalette &pal = CurrentPalette();
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 disp = io.DisplaySize;
    const bool isPortrait = (disp.y >= disp.x);
    const float minW = std::min(500.f, std::max(280.f, disp.x - 20.f));
    const float minH = std::min(380.f, std::max(240.f, disp.y - 20.f));
    const float maxW = std::max(minW, disp.x - 16.f);
    const float maxH = std::max(minH, disp.y - 16.f);

    static ImVec2 sWinSize(-1.f, -1.f);
    static ImVec2 sWinPos(-1.f, -1.f);
    if (sWinSize.x < 0.f || sWinSize.y < 0.f)
    {
        float rawW = isPortrait ? std::max(540.f, disp.x * 0.94f) : std::max(680.f, disp.x * 0.68f);
        float rawH = isPortrait ? std::max(480.f, disp.y * 0.64f) : std::max(440.f, disp.y * 0.80f);
        sWinSize.x = std::clamp(rawW, minW, std::max(minW, std::min(maxW, 980.f)));
        sWinSize.y = std::clamp(rawH, minH, std::max(minH, std::min(maxH, isPortrait ? 1120.f : 680.f)));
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
    bool winOpen = ImGui::Begin("##cue_main_menu", nullptr, winFlags);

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
        if (ImGui::Button("-##cue_hdr_min", ImVec2(minBtnSz, minBtnSz)))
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
        ImGui::InvisibleButton("##cue_hdr_drag", ImVec2(dragW, headerH));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f))
        {
            sWinPos.x = std::clamp(sWinPos.x + io.MouseDelta.x, 8.f, std::max(8.f, disp.x - sWinSize.x - 8.f));
            sWinPos.y = std::clamp(sWinPos.y + io.MouseDelta.y, 8.f, std::max(8.f, disp.y - sWinSize.y - 8.f));
        }

        const char *hdrTitle = "CUE Mod Menu";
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
        const float innerW = std::max(260.f, winSz.x - padX * 2.f);
        const float bodyH  = std::max(140.f, winSz.y - headerH - footerH - padY * 2.f);
        const float sidebarW = std::clamp(std::floor(innerW * 0.25f), 140.f * uiScale, 220.f * uiScale);
        const float contentW = std::max(180.f, innerW - sidebarW - colGap);

        enum SidebarTab
        {
            TAB_SPY = 0,
            TAB_MATCH,
            TAB_DRAW,
            TAB_CLICK,
            TAB_BACKUP,
            TAB_SETTING
        };
        static int gActiveTab = TAB_SPY;

        // Left Sidebar Panel
        ImGui::SetCursorScreenPos(ImVec2(winPos.x + padX, winPos.y + headerH + padY));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 8.f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.panelBg);
        bool sideOpen = ImGui::BeginChild("##cue_sidebar", ImVec2(sidebarW, bodyH), ImGuiChildFlags_Border);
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
                    std::snprintf(bTxt, sizeof(bTxt), "%d", badgeCount);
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

            drawSidebarTab(TAB_SPY, lp.tabSpy, snap.inMatch ? static_cast<int>(snap.playCards.size()) : 0);
            drawSidebarTab(TAB_MATCH, lp.tabMatch);
            drawSidebarTab(TAB_DRAW, lp.tabDraw);
            drawSidebarTab(TAB_CLICK, lp.tabClick);
            drawSidebarTab(TAB_BACKUP, lp.tabBackup);
            drawSidebarTab(TAB_SETTING, lp.tabSetting);
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        // Right Scrollable Content Panel
        ImGui::SetCursorScreenPos(ImVec2(winPos.x + padX + sidebarW + colGap, winPos.y + headerH + padY));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.f, 12.f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.panelBg);
        bool contentOpen = ImGui::BeginChild("##cue_content", ImVec2(contentW, bodyH), ImGuiChildFlags_Border);
        if (contentOpen)
        {
            ImGui::SetWindowFontScale(winFontScale);
            float helpW = ImGui::GetFrameHeight();
            float rowGap = 10.f;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(rowGap, 10.f));

            if (gActiveTab == TAB_SPY)
            {
                {
                    std::string myCid, myName;
                    {
                        std::lock_guard<std::mutex> lock(gMyCustMtx);
                        myCid = gMyCustId;
                        myName = gMyCustName;
                    }
                    ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                    if (!myCid.empty())
                        ImGui::TextWrapped("ID: %s%s%s", myCid.c_str(), myName.empty() ? "" : " | ", myName.c_str());
                    else
                        ImGui::TextUnformatted("ID: (loading...)");
                    ImGui::PopStyleColor();
                    if (!myCid.empty())
                    {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Copy ID##copy_my_cid"))
                            ImGui::SetClipboardText(myCid.c_str());
                    }
                    if (snap.inMatch && !snap.oppCustId.empty())
                    {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(1.00f, 0.72f, 0.45f, 1.00f), "| Opp: %s", snap.oppCustId.c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Copy##copy_opp_cid"))
                            ImGui::SetClipboardText(snap.oppCustId.c_str());
                    }
                }
                ImGui::Separator();

                DrawHelpButton("flip", lp.swFlipLbl, lp.swFlipDesc, helpW);
                ImGui::SameLine();
                bool flipVal = gCfg.flipOpponentCards.load();
                std::string flipLbl = std::string(lp.swFlipLbl) + "##sw_flip";
                if (ImGui::Checkbox(flipLbl.c_str(), &flipVal))
                {
                    gCfg.flipOpponentCards.store(flipVal, std::memory_order_release);
                    SaveConfig();
                }

                DrawHelpButton("hud", lp.swHudLbl, lp.swHudDesc, helpW);
                ImGui::SameLine();
                std::string hudLbl = std::string(lp.swHudLbl) + "##sw_hud";
                if (ImGui::Checkbox(hudLbl.c_str(), &gCfg.showMiniHud))
                    SaveConfig();

                DrawHelpButton("abil", lp.swAbilLbl, lp.swAbilDesc, helpW);
                ImGui::SameLine();
                std::string abilLbl = std::string(lp.swAbilLbl) + "##sw_abil";
                if (ImGui::Checkbox(abilLbl.c_str(), &gCfg.showAbilityText))
                    SaveConfig();

                DrawHelpButton("bias", lp.swBiasLbl, lp.swBiasDesc, helpW);
                ImGui::SameLine();
                bool biasVal = gCfg.enableSmartBias.load();
                std::string biasLbl = std::string(lp.swBiasLbl) + "##sw_bias";
                if (ImGui::Checkbox(biasLbl.c_str(), &biasVal))
                {
                    gCfg.enableSmartBias.store(biasVal, std::memory_order_release);
                    SaveConfig();
                    PostToMain(ClearMyCardResolveStatesOnMain);
                }

                ImGui::Separator();

                if (!snap.inMatch)
                {
                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.80f, 0.25f, 1.00f));
                    ImGui::TextWrapped("%s", lp.notInMatch);
                    ImGui::PopStyleColor();
                }
                else
                {
                    ImGui::Text(lp.roundTurnFmt, snap.roundNumber + 1, snap.turnNumber + 1);
                    ImGui::SameLine(0.f, 12.f);
                    ImGui::PushStyleColor(ImGuiCol_Text, snap.allowPlay ? ImVec4(1.00f, 0.72f, 0.25f, 1.00f)
                                                                       : ImVec4(0.35f, 0.95f, 0.55f, 1.00f));
                    ImGui::Text("[%s]", snap.allowPlay ? lp.phasePlanning : lp.phaseResolving);
                    ImGui::PopStyleColor();

                    ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                    ImGui::Text("%s: %d   |   %s: %d / %d",
                                lp.oppEnergyLbl, snap.oppEnergy,
                                lp.oppScoreLbl, snap.oppTurnScore, snap.oppRoundScore);
                    ImGui::PopStyleColor();

                    ImGui::PushStyleColor(ImGuiCol_ChildBg, pal.windowBg);
                    if (ImGui::BeginChild("##cue_spy_scroll", ImVec2(0.f, 0.f), ImGuiChildFlags_Border))
                    {
                        ImGui::SetWindowFontScale(winFontScale);

                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.75f, 0.28f, 1.00f));
                        ImGui::Text("%s (%zu) - %s: %d (E:%d)",
                                    lp.secPlayHdr, snap.playCards.size(),
                                    lp.hudPlaySum, snap.totalPlayPower, snap.totalPlayEnergy);
                        ImGui::PopStyleColor();
                        ImGui::Separator();
                        if (snap.playCards.empty())
                            ImGui::TextDisabled("%s", lp.emptyList);
                        else
                            for (const auto &c : snap.playCards)
                                DrawCardRow(c, true, true, gCfg.showAbilityText, lp);

                        ImGui::Spacing();
                        ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                        ImGui::Text("%s (%zu)", lp.secHandHdr, snap.handCards.size());
                        ImGui::PopStyleColor();
                        ImGui::Separator();
                        if (snap.handCards.empty())
                            ImGui::TextDisabled("%s", lp.emptyList);
                        else
                            for (const auto &c : snap.handCards)
                                DrawCardRow(c, false, true, gCfg.showAbilityText, lp);

                        ImGui::Spacing();
                        std::string deckHdr = std::string(lp.secDeckHdr) + " (" + std::to_string(snap.deckCards.size()) + ")###cue_deck_hdr";
                        if (ImGui::CollapsingHeader(deckHdr.c_str()))
                        {
                            if (snap.deckCards.empty())
                                ImGui::TextDisabled("%s", lp.emptyList);
                            else
                                for (const auto &c : snap.deckCards)
                                    DrawCardRow(c, false, false, false, lp);
                        }
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
            }
            else if (gActiveTab == TAB_MATCH)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                ImGui::TextWrapped("%s", lp.matchHdr);
                ImGui::PopStyleColor();

                bool noHumanVal = gCfg.enableNoHumanMatch.load();
                bool noBotVal = gCfg.enableNoBotMatch.load();
                if (noHumanVal)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.35f, 0.95f, 0.55f, 1.00f));
                    ImGui::TextWrapped("%s", lp.matchModeBotOnly);
                    ImGui::PopStyleColor();
                }
                else if (noBotVal)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                    ImGui::TextWrapped("%s", lp.matchModePvpOnly);
                    ImGui::PopStyleColor();
                }
                else
                {
                    ImGui::TextDisabled("%s", lp.matchModeDefault);
                }
                ImGui::Separator();

                DrawHelpButton("nohuman", lp.swNoHumanLbl, lp.swNoHumanDesc, helpW);
                ImGui::SameLine();
                std::string noHumanLbl = std::string(lp.swNoHumanLbl) + "##sw_nohuman";
                if (ImGui::Checkbox(noHumanLbl.c_str(), &noHumanVal))
                {
                    gCfg.enableNoHumanMatch.store(noHumanVal, std::memory_order_release);
                    if (noHumanVal)
                        gCfg.enableNoBotMatch.store(false, std::memory_order_release);
                    SaveConfig();
                }

                DrawHelpButton("nobot", lp.swNoBotLbl, lp.swNoBotDesc, helpW);
                ImGui::SameLine();
                noBotVal = gCfg.enableNoBotMatch.load();
                std::string noBotLbl = std::string(lp.swNoBotLbl) + "##sw_nobot";
                if (ImGui::Checkbox(noBotLbl.c_str(), &noBotVal))
                {
                    gCfg.enableNoBotMatch.store(noBotVal, std::memory_order_release);
                    if (noBotVal)
                        gCfg.enableNoHumanMatch.store(false, std::memory_order_release);
                    SaveConfig();
                }

                DrawHelpButton("autowin", lp.swAutoWinBotLbl, lp.swAutoWinBotDesc, helpW);
                ImGui::SameLine();
                bool autoWinBotVal = gCfg.enableAutoWinBot.load();
                std::string autoWinLbl = std::string(lp.swAutoWinBotLbl) + "##sw_autowin_bot";
                if (ImGui::Checkbox(autoWinLbl.c_str(), &autoWinBotVal))
                {
                    gCfg.enableAutoWinBot.store(autoWinBotVal, std::memory_order_release);
                    SaveConfig();
                }

                ImGui::Separator();
                {
                    static int32_t sMyTurnScore = 1000;
                    static int32_t sMyRoundScore = 2500;
                    static int32_t sOppTurnScore = 0;
                    static int32_t sOppRoundScore = 0;
                    const char *hdr = (gCfg.langIdx == 2)
                        ? "Chỉnh Điểm Trên Sân (Turn / Round)"
                        : (gCfg.langIdx == 1 ? "盤面スコア設定 (ターン / ラウンド)" : "Set Board Score (Turn / Round)");
                    ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "%s", hdr);
                    float halfW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                    ImGui::SetNextItemWidth(halfW);
                    ImGui::InputInt((gCfg.langIdx == 2 ? "My Turn##bs_mt" : "My Turn##bs_mt"), &sMyTurnScore, 100, 500);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(halfW);
                    ImGui::InputInt((gCfg.langIdx == 2 ? "My Round##bs_mr" : "My Round##bs_mr"), &sMyRoundScore, 100, 500);
                    ImGui::SetNextItemWidth(halfW);
                    ImGui::InputInt((gCfg.langIdx == 2 ? "Opp Turn##bs_ot" : "Opp Turn##bs_ot"), &sOppTurnScore, 100, 500);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(halfW);
                    ImGui::InputInt((gCfg.langIdx == 2 ? "Opp Round##bs_or" : "Opp Round##bs_or"), &sOppRoundScore, 100, 500);

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.34f, 0.96f));
                    if (ImGui::Button(gCfg.langIdx == 2 ? "Set Điểm Tôi##bs_btn_me" : "Set My Score##bs_btn_me", ImVec2(halfW, helpW)))
                    {
                        int32_t mt = sMyTurnScore, mr = sMyRoundScore;
                        PostToMain([mt, mr]() { ApplyBoardScoreOnMain(0, mt, mr, 0, 0); });
                    }
                    ImGui::PopStyleColor();
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.28f, 0.22f, 0.96f));
                    if (ImGui::Button(gCfg.langIdx == 2 ? "Set Điểm Đối Thủ##bs_btn_op" : "Set Opp Score##bs_btn_op", ImVec2(halfW, helpW)))
                    {
                        int32_t ot = sOppTurnScore, o_r = sOppRoundScore;
                        PostToMain([ot, o_r]() { ApplyBoardScoreOnMain(1, 0, 0, ot, o_r); });
                    }
                    ImGui::PopStyleColor();

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.88f, 0.96f));
                    if (ImGui::Button(gCfg.langIdx == 2 ? "Thắng Round Ngay (+1000 Điểm)##bs_btn_win" : "Quick Win Round (+1000)##bs_btn_win", ImVec2(-1.f, helpW)))
                        PostToMain([]() { ApplyBoardScoreOnMain(2, 0, 0, 0, 0); });
                    ImGui::PopStyleColor();

                    std::string bsCopy;
                    {
                        std::lock_guard<std::mutex> lock(gDevClickMtx);
                        bsCopy = gBoardScoreStatus;
                    }
                    if (!bsCopy.empty())
                        ImGui::TextColored(ImVec4(0.65f, 0.95f, 0.75f, 1.0f), "%s", bsCopy.c_str());
                }

                ImGui::Separator();

                DrawHelpButton("customelo", lp.swCustomEloLbl, lp.swCustomEloDesc, helpW);
                ImGui::SameLine();
                bool customEloVal = gCfg.enableCustomMmElo.load();
                std::string customEloLbl = std::string(lp.swCustomEloLbl) + "##sw_custom_elo";
                if (ImGui::Checkbox(customEloLbl.c_str(), &customEloVal))
                {
                    gCfg.enableCustomMmElo.store(customEloVal, std::memory_order_release);
                    SaveConfig();
                }

                int eloVal = gCfg.customMmElo.load();
                ImGui::TextUnformatted(lp.eloTargetLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::SliderInt("##cue_mm_elo_slider", &eloVal, 0, 3000))
                {
                    gCfg.customMmElo.store(std::clamp(eloVal, 0, 3000), std::memory_order_release);
                    SaveConfig();
                }

                const int presets[] = {300, 500, 800, 1200};
                float preGap = 6.f;
                float preAvail = ImGui::GetContentRegionAvail().x;
                float preW = std::max(54.f, (preAvail - preGap * 3.f) / 4.f);
                for (int pIdx = 0; pIdx < 4; ++pIdx)
                {
                    if (pIdx > 0)
                        ImGui::SameLine(0.f, preGap);
                    char pBuf[24];
                    std::snprintf(pBuf, sizeof(pBuf), "%d##elo_pre_%d", presets[pIdx], presets[pIdx]);
                    if (ImGui::Button(pBuf, ImVec2(preW, 0.f)))
                    {
                        gCfg.customMmElo.store(presets[pIdx], std::memory_order_release);
                        if (!gCfg.enableCustomMmElo.load())
                            gCfg.enableCustomMmElo.store(true, std::memory_order_release);
                        SaveConfig();
                    }
                }
                ImGui::TextDisabled("%s", lp.eloHint);

#if CUE_DEV_BOT
                ImGui::Separator();
                DrawHelpButton("topbot", lp.swTopBotLbl, lp.swTopBotDesc, helpW);
                ImGui::SameLine();
                bool topBotVal = gCfg.useTopRankerBot.load();
                std::string topBotLbl = std::string(lp.swTopBotLbl) + "##sw_topbot";
                if (ImGui::Checkbox(topBotLbl.c_str(), &topBotVal))
                {
                    gCfg.useTopRankerBot.store(topBotVal, std::memory_order_release);
                    SaveConfig();
                }

                DrawHelpButton("botchat", lp.swBotChatLbl, lp.swBotChatDesc, helpW);
                ImGui::SameLine();
                bool botChatVal = gCfg.botAutoReplyChat.load();
                std::string botChatLbl = std::string(lp.swBotChatLbl) + "##sw_botchat";
                if (ImGui::Checkbox(botChatLbl.c_str(), &botChatVal))
                {
                    gCfg.botAutoReplyChat.store(botChatVal, std::memory_order_release);
                    SaveConfig();
                }

                static auto lastBotPoll = std::chrono::steady_clock::time_point{};
                static int cachedTopCnt = 0;
                static std::string cachedTopStatus;
                auto nowBot = std::chrono::steady_clock::now();
                if (lastBotPoll.time_since_epoch().count() == 0 ||
                    nowBot - lastBotPoll > std::chrono::milliseconds(600))
                {
                    lastBotPoll = nowBot;
                    cachedTopCnt = CallHostIntStatic("getTopRankerCount");
                    cachedTopStatus = CallHostStringStatic("getTopRankerStatus");
                }
                std::string lastBotSnap;
                {
                    std::lock_guard<std::mutex> lock(gBotStatusMtx);
                    lastBotSnap = gLastInjectedBotLabel;
                }
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                if (ImGui::Button((std::string(lp.topBotSyncBtn) + "##cue_sync_top").c_str()))
                    PostToMain([]() { TriggerTopRankerSyncOnMain(true); });
                ImGui::PopStyleColor(3);
                ImGui::SameLine(0.f, 8.f);
                ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                if (!lastBotSnap.empty())
                    ImGui::TextWrapped("Top Rankers: %d | Last: %s", cachedTopCnt, lastBotSnap.c_str());
                else if (!cachedTopStatus.empty())
                    ImGui::TextWrapped("Top Rankers: %d | %s", cachedTopCnt, cachedTopStatus.c_str());
                else
                    ImGui::TextWrapped("Top Rankers: %d", cachedTopCnt);
                ImGui::PopStyleColor();
#endif
            }
            else if (gActiveTab == TAB_DRAW)
            {
                DrawDeckOrderBody(snap, lp, winFontScale);
            }
            else if (gActiveTab == TAB_CLICK)
            {
                float availW = ImGui::GetContentRegionAvail().x;
                float btnW = std::max(120.f, availW - helpW - rowGap);

                ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                ImGui::TextWrapped("%s", lp.clickNameHdr);
                ImGui::PopStyleColor();
                ImGui::Spacing();

                std::string activeNameSnap;
                std::string realNameSnap;
                std::string xpRankSnap;
                int32_t xpLvSnap = 0;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    activeNameSnap = !gCustomNickname.empty() ? gCustomNickname : gRealAccountNickname;
                    realNameSnap = gRealAccountNickname;
                    xpRankSnap = gMaxXpRankTitle;
                    xpLvSnap = gMaxXpLevel;
                }
                if (!activeNameSnap.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.95f, 0.62f, 1.00f));
                    ImGui::TextWrapped("Name: %s", activeNameSnap.c_str());
                    ImGui::PopStyleColor();
                }

                DrawHelpButton("clk_name", lp.clickNameHdr, lp.clickNameDesc, helpW);
                ImGui::SameLine();
                ImGui::PushItemWidth(btnW);
                Keyboard::InputTextWithHint("##cue_custom_name", lp.clickNameHint, gCustomNameInputBuf, sizeof(gCustomNameInputBuf));
                ImGui::PopItemWidth();

                float colW = std::max(80.f, (availW - rowGap * 2.f) / 3.f);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.50f, 0.30f, 0.96f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.64f, 0.38f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.28f, 0.74f, 0.46f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string applyLbl = std::string(lp.clickApplyNameBtn) + "##cue_clk_apply";
                if (ImGui::Button(applyLbl.c_str(), ImVec2(colW, helpW)))
                {
                    std::string trimmed = gCustomNameInputBuf;
                    size_t st = trimmed.find_first_not_of(" \t\r\n");
                    size_t en = trimmed.find_last_not_of(" \t\r\n");
                    if (st != std::string::npos)
                    {
                        trimmed = trimmed.substr(st, en - st + 1);
                        {
                            std::lock_guard<std::mutex> lock(gDevClickMtx);
                            gCustomNickname = trimmed;
                            std::snprintf(gCustomNameInputBuf, sizeof(gCustomNameInputBuf), "%s", trimmed.c_str());
                        }
                        SaveConfig();
                        PostToMain([trimmed]() { ApplyCustomNicknameOnMain(trimmed, true); });
                    }
                }
                ImGui::PopStyleColor(4);

                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal.controlActive);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string randLbl = std::string(lp.clickRandomNameBtn) + "##cue_clk_rand";
                if (ImGui::Button(randLbl.c_str(), ImVec2(colW, helpW)))
                {
                    std::string curAvoid = !activeNameSnap.empty() ? activeNameSnap : std::string(gCustomNameInputBuf);
                    std::string gen = GenerateRandomPlayerName(curAvoid);
                    {
                        std::lock_guard<std::mutex> lock(gDevClickMtx);
                        gCustomNickname = gen;
                        std::snprintf(gCustomNameInputBuf, sizeof(gCustomNameInputBuf), "%s", gen.c_str());
                    }
                    SaveConfig();
                    PostToMain([gen]() { ApplyCustomNicknameOnMain(gen, true); });
                }
                ImGui::PopStyleColor(4);

                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.54f, 0.22f, 0.20f, 0.96f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.30f, 0.26f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.82f, 0.36f, 0.30f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string rstNameLbl = std::string(lp.clickResetNameBtn) + "##cue_clk_rst_name";
                if (ImGui::Button(rstNameLbl.c_str(), ImVec2(colW, helpW)))
                {
                    {
                        std::lock_guard<std::mutex> lock(gDevClickMtx);
                        gCustomNickname.clear();
                        std::snprintf(gCustomNameInputBuf, sizeof(gCustomNameInputBuf), "%s", realNameSnap.c_str());
                    }
                    SaveConfig();
                    PostToMain([]() { ApplyCustomNicknameOnMain("", true); });
                }
                ImGui::PopStyleColor(4);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.84f, 0.30f, 1.00f));
                ImGui::TextWrapped("%s", lp.clickXpHdr);
                ImGui::PopStyleColor();
                ImGui::Spacing();

                DrawHelpButton("clk_ownall", lp.swOwnAllCardsLbl, lp.swOwnAllCardsDesc, helpW);
                ImGui::SameLine();
                bool ownAllVal = gCfg.ownAllCards.load();
                std::string ownAllLbl = std::string(lp.swOwnAllCardsLbl) + "##sw_own_all_cards";
                if (ImGui::Checkbox(ownAllLbl.c_str(), &ownAllVal))
                {
                    gCfg.ownAllCards.store(ownAllVal, std::memory_order_release);
                    SaveConfig();
                    PostToMain([ownAllVal]() { ApplyOwnAllCardsRuntimePatches(ownAllVal); });
                }

                bool buffBusy = gLeagueBuffBusy.load(std::memory_order_acquire);
                int32_t curCh = gCfg.buffChannel.load(std::memory_order_acquire);
                if (buffBusy)
                    ImGui::BeginDisabled();
                {
                    float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                    auto drawChBtn = [&](const char *lbl, int32_t chVal, const char *id) {
                        bool active = (curCh == chVal);
                        ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(0.18f, 0.50f, 0.90f, 0.96f) : ImVec4(0.16f, 0.20f, 0.28f, 0.92f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? ImVec4(0.24f, 0.60f, 0.98f, 1.00f) : ImVec4(0.24f, 0.28f, 0.38f, 1.00f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.40f, 0.78f, 1.00f));
                        ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(1.f, 1.f, 1.f, 1.f) : ImVec4(0.75f, 0.80f, 0.88f, 1.f));
                        if (ImGui::Button((std::string(lbl) + id).c_str(), ImVec2(halfW, helpW)))
                        {
                            gCfg.buffChannel.store(chVal, std::memory_order_release);
                            SaveConfig();
                        }
                        ImGui::PopStyleColor(4);
                    };
                    drawChBtn("Leagues (ch=0)", 0, "##cue_ch_leagues");
                    ImGui::SameLine();
                    drawChBtn("Events (ch=2)", 2, "##cue_ch_events");
                }
                DrawHelpButton("clk_league_buff", lp.btnLeagueBuffLbl, lp.btnLeagueBuffDesc, helpW);
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.34f, 0.96f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.70f, 0.42f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.44f, 0.26f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                const char *activeBuffTitle = (curCh == 2)
                    ? (gCfg.langIdx == 2 ? "Buff \xC4\x90i\xE1\xBB\x83m Event (+1 Tr\xE1\xBA\xADn Th\xE1\xBA\xAFng)" : (gCfg.langIdx == 1 ? "\xE3\x82\xA4\xE3\x83\x99\xE3\x83\xB3\xE3\x83\x88\xE5\x8A\xA0\xE7\xAE\x97 (+1\xE5\x8B\x9D)" : "Buff Event Points (+1 Win)"))
                    : lp.btnLeagueBuffLbl;
                std::string buffLbl = std::string(activeBuffTitle) + "##cue_clk_league_buff";
                if (ImGui::Button(buffLbl.c_str(), ImVec2(btnW, helpW)))
                    PostToMain([]() { TriggerLeagueBuffOnMain(); });
                ImGui::PopStyleColor(4);
                if (buffBusy)
                    ImGui::EndDisabled();

                std::string buffStatusCopy;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    buffStatusCopy = gLeagueBuffStatus;
                }
                if (!buffStatusCopy.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, buffBusy ? ImVec4(1.00f, 0.85f, 0.35f, 1.00f) : ImVec4(0.62f, 0.96f, 0.72f, 1.00f));
                    ImGui::TextWrapped("%s", buffStatusCopy.c_str());
                    ImGui::PopStyleColor();
                }

                {
                    bool advVal = gCfg.unlockAdventures.load(std::memory_order_acquire);
                    const char *advLbl = (gCfg.langIdx == 2)
                        ? "Mở Khóa Ổ Khóa Adventure (Đấu Boss)"
                        : (gCfg.langIdx == 1 ? "アドベンチャーロック解除 (ボス戦)" : "Unlock Adventure Locks (Boss)");
                    if (ImGui::Checkbox((std::string(advLbl) + "##cue_clk_adv_unlock").c_str(), &advVal))
                    {
                        gCfg.unlockAdventures.store(advVal, std::memory_order_release);
                        SaveConfig();
                    }
                    bool timerVal = gCfg.freezeBotTurnTimer.load(std::memory_order_acquire);
                    const char *timerLbl = (gCfg.langIdx == 2)
                        ? "Đóng Băng Thời Gian Đánh Bot / Adventure"
                        : (gCfg.langIdx == 1 ? "ボット・アドベンチャーの制限時間停止" : "Freeze Bot / Adventure Turn Timer");
                    if (ImGui::Checkbox((std::string(timerLbl) + "##cue_clk_bot_timer").c_str(), &timerVal))
                    {
                        gCfg.freezeBotTurnTimer.store(timerVal, std::memory_order_release);
                        SaveConfig();
                    }
                }

                DrawHelpButton("clk_xp", lp.swUnlockXpLbl, lp.swUnlockXpDesc, helpW);
                ImGui::SameLine();
                bool xpVal = gCfg.unlockXpTree.load();
                std::string xpLbl = std::string(lp.swUnlockXpLbl) + "##sw_unlock_xp";
                if (ImGui::Checkbox(xpLbl.c_str(), &xpVal))
                {
                    gCfg.unlockXpTree.store(xpVal, std::memory_order_release);
                    SaveConfig();
                    PostToMain([]() { ApplyXpTreeStateOnMain(true); });
                }

                if (xpVal && xpLvSnap > 0)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.95f, 0.62f, 1.00f));
                    ImGui::TextWrapped("Rank: %s (Lv.%d)", xpRankSnap.c_str(), xpLvSnap);
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string openXpLbl = std::string(lp.clickOpenXpBtn) + "##cue_clk_open_xp";
                if (ImGui::Button(openXpLbl.c_str(), ImVec2(availW, helpW)))
                {
                    gCfg.menuVisible = false;
                    PostToMain([]() { OpenXpTreePopupOnMain(); });
                }
                ImGui::PopStyleColor(3);

                bool batchRunning = gBatchClaimRunning.load(std::memory_order_acquire);
                if (!batchRunning)
                {
                    bool skipLvl = gCfg.skipXpLevelCards.load();
                    std::string skipLbl = std::string(lp.skipXpLbl) + "##cue_skip_xp_lvl";
                    if (ImGui::Checkbox(skipLbl.c_str(), &skipLvl))
                    {
                        gCfg.skipXpLevelCards.store(skipLvl, std::memory_order_release);
                        SaveConfig();
                    }

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.28f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.68f, 0.35f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.44f, 0.22f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string claimAllLbl = std::string(lp.clickClaimAllXpBtn) + "##cue_clk_claim_all_xp";
                    if (ImGui::Button(claimAllLbl.c_str(), ImVec2(availW, helpW)))
                        PostToMain([]() { StartBatchXpClaimOnMain(); });
                    ImGui::PopStyleColor(4);
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.26f, 0.26f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.58f, 0.15f, 0.15f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string stopClaimLbl = std::string(lp.clickStopClaimXpBtn) + "##cue_clk_stop_claim_xp";
                    if (ImGui::Button(stopClaimLbl.c_str(), ImVec2(availW, helpW)))
                        gBatchClaimRunning.store(false, std::memory_order_release);
                    ImGui::PopStyleColor(4);
                }

                std::string batchStatusCopy;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    batchStatusCopy = gBatchClaimStatus;
                }
                if (!batchStatusCopy.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, batchRunning ? ImVec4(1.00f, 0.85f, 0.35f, 1.00f) : ImVec4(0.62f, 0.96f, 0.72f, 1.00f));
                    ImGui::TextWrapped("%s", batchStatusCopy.c_str());
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();
                bool packRunning = gBatchPackRunning.load(std::memory_order_acquire);
                if (!packRunning)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.56f, 0.32f, 0.14f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.72f, 0.42f, 0.18f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.25f, 0.10f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string openPacksLbl = std::string(lp.clickOpenAllPacksBtn) + "##cue_clk_open_all_packs";
                    if (ImGui::Button(openPacksLbl.c_str(), ImVec2(availW, helpW)))
                        PostToMain([]() { StartBatchOpenPacksOnMain(); });
                    ImGui::PopStyleColor(4);
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.26f, 0.26f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.58f, 0.15f, 0.15f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string stopPacksLbl = std::string(lp.clickStopOpenPacksBtn) + "##cue_clk_stop_open_packs";
                    if (ImGui::Button(stopPacksLbl.c_str(), ImVec2(availW, helpW)))
                        gBatchPackRunning.store(false, std::memory_order_release);
                    ImGui::PopStyleColor(4);
                }

                std::string packStatusCopy;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    packStatusCopy = gBatchPackStatus;
                }
                if (!packStatusCopy.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, packRunning ? ImVec4(1.00f, 0.85f, 0.35f, 1.00f) : ImVec4(0.62f, 0.96f, 0.72f, 1.00f));
                    ImGui::TextWrapped("%s", packStatusCopy.c_str());
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();
                bool unprotRunning = gBatchUnprotRunning.load(std::memory_order_acquire);
                if (!unprotRunning)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.45f, 0.58f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.58f, 0.74f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.35f, 0.46f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string unprotLbl = std::string(lp.clickUnprotAllBtn) + "##cue_clk_unprot_all";
                    if (ImGui::Button(unprotLbl.c_str(), ImVec2(availW, helpW)))
                        PostToMain([]() { StartBatchUnprotectOnMain(); });
                    ImGui::PopStyleColor(4);
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.26f, 0.26f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.58f, 0.15f, 0.15f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string stopUnprotLbl = std::string(lp.clickStopUnprotBtn) + "##cue_clk_stop_unprot";
                    if (ImGui::Button(stopUnprotLbl.c_str(), ImVec2(availW, helpW)))
                        gBatchUnprotRunning.store(false, std::memory_order_release);
                    ImGui::PopStyleColor(4);
                }

                std::string unprotStatusCopy;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    unprotStatusCopy = gBatchUnprotStatus;
                }
                if (!unprotStatusCopy.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, unprotRunning ? ImVec4(1.00f, 0.85f, 0.35f, 1.00f) : ImVec4(0.62f, 0.96f, 0.72f, 1.00f));
                    ImGui::TextWrapped("%s", unprotStatusCopy.c_str());
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();
                bool refRunning = gBatchRefRunning.load(std::memory_order_acquire);
                if (!refRunning)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.24f, 0.62f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.58f, 0.32f, 0.78f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.35f, 0.18f, 0.48f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string claimRefLbl = std::string(lp.clickClaimAllRefBtn) + "##cue_clk_claim_all_ref";
                    if (ImGui::Button(claimRefLbl.c_str(), ImVec2(availW, helpW)))
                        PostToMain([]() { StartBatchRefClaimOnMain(); });
                    ImGui::PopStyleColor(4);
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.26f, 0.26f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.58f, 0.15f, 0.15f, 1.00f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                    std::string stopRefLbl = std::string(lp.clickStopClaimRefBtn) + "##cue_clk_stop_claim_ref";
                    if (ImGui::Button(stopRefLbl.c_str(), ImVec2(availW, helpW)))
                        gBatchRefRunning.store(false, std::memory_order_release);
                    ImGui::PopStyleColor(4);
                }

                std::string refStatusCopy;
                {
                    std::lock_guard<std::mutex> lock(gDevClickMtx);
                    refStatusCopy = gBatchRefStatus;
                }
                if (!refStatusCopy.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, refRunning ? ImVec4(1.00f, 0.85f, 0.35f, 1.00f) : ImVec4(0.62f, 0.96f, 0.72f, 1.00f));
                    ImGui::TextWrapped("%s", refStatusCopy.c_str());
                    ImGui::PopStyleColor();
                }
            }
            else if (gActiveTab == TAB_BACKUP)
            {
                static auto lastBkPoll = std::chrono::steady_clock::time_point{};
                static std::string bkStatusCached;
                static int bkBusyCached = 0;
                static std::string deckStatusCached;
                static int deckBusyCached = 0;
                auto nowBk = std::chrono::steady_clock::now();
                if (lastBkPoll.time_since_epoch().count() == 0 ||
                    nowBk - lastBkPoll > std::chrono::milliseconds(300))
                {
                    lastBkPoll = nowBk;
                    bkStatusCached = CallHostStringStatic("getBackupStatus");
                    bkBusyCached = CallHostIntStatic("isBackupBusy");
                    deckStatusCached = CallHostStringStatic("getDeckBackupStatus");
                    deckBusyCached = CallHostIntStatic("isDeckBackupBusy");
                }
                const bool busy = (bkBusyCached != 0);
                const bool deckBusy = (deckBusyCached != 0);
                float btnW = std::max(120.f, ImGui::GetContentRegionAvail().x - helpW - rowGap);

                ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
                ImGui::TextWrapped("%s", lp.bkDeckHdr);
                ImGui::PopStyleColor();
                ImGui::Spacing();

                DrawHelpButton("dk_exp", lp.bkDeckExportBtn, lp.bkDeckExportDesc, helpW);
                ImGui::SameLine();
                ImGui::BeginDisabled(deckBusy);
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string dkExpLbl = std::string(deckBusy ? lp.bkBusy : lp.bkDeckExportBtn) + "##cue_dk_exp";
                if (ImGui::Button(dkExpLbl.c_str(), ImVec2(btnW, helpW)))
                {
                    CallHostVoidStaticInt("setDeckBackupBusy", 1);
                    CallHostVoidStaticStr1("setDeckBackupStatus", "Fetching decks from Firebase...");
                    PostToMain([]() { StartDeckExportOnMain(); });
                }
                ImGui::PopStyleColor(3);
                ImGui::EndDisabled();

                DrawHelpButton("dk_imp", lp.bkDeckImportBtn, lp.bkDeckImportDesc, helpW);
                ImGui::SameLine();
                ImGui::BeginDisabled(deckBusy);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.38f, 0.12f, 0.94f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.76f, 0.50f, 0.16f, 0.98f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.88f, 0.60f, 0.20f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string dkImpLbl = std::string(lp.bkDeckImportBtn) + "##cue_dk_imp";
                if (ImGui::Button(dkImpLbl.c_str(), ImVec2(btnW, helpW)))
                    CallHostVoidStatic("startImportDecksPicker");
                ImGui::PopStyleColor(4);
                ImGui::EndDisabled();

                if (!deckStatusCached.empty())
                {
                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.95f, 0.62f, 1.00f));
                    ImGui::TextWrapped("%s", deckStatusCached.c_str());
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::PushStyleColor(ImGuiCol_Text, pal.text);
                ImGui::TextWrapped("%s", lp.bkAppHdr);
                ImGui::PopStyleColor();
                ImGui::Spacing();

                DrawHelpButton("bk_do", lp.bkBackupBtn, lp.bkBackupDesc, helpW);
                ImGui::SameLine();
                ImGui::BeginDisabled(busy);
                ImGui::PushStyleColor(ImGuiCol_Button, pal.tabActiveBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string bkDoLbl = std::string(busy ? lp.bkBusy : lp.bkBackupBtn) + "##cue_bk_do";
                if (ImGui::Button(bkDoLbl.c_str(), ImVec2(btnW, helpW)))
                    CallHostVoidStatic("startBackup");
                ImGui::PopStyleColor(3);
                ImGui::EndDisabled();

                DrawHelpButton("bk_res", lp.bkRestoreBtn, lp.bkRestoreDesc, helpW);
                ImGui::SameLine();
                ImGui::BeginDisabled(busy);
                std::string bkResLbl = std::string(lp.bkRestoreBtn) + "##cue_bk_res";
                if (ImGui::Button(bkResLbl.c_str(), ImVec2(btnW, helpW)))
                    CallHostVoidStatic("startRestorePicker");
                ImGui::EndDisabled();

                DrawHelpButton("bk_rst", lp.bkRestartBtn, lp.bkRestartDesc, helpW);
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.56f, 0.22f, 0.20f, 0.94f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.72f, 0.30f, 0.26f, 0.98f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.84f, 0.36f, 0.30f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
                std::string bkRstLbl = std::string(lp.bkRestartBtn) + "##cue_bk_rst";
                if (ImGui::Button(bkRstLbl.c_str(), ImVec2(btnW, helpW)))
                    CallHostVoidStatic("restartGame");
                ImGui::PopStyleColor(4);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.84f, 0.32f, 1.00f));
                ImGui::TextWrapped("%s", lp.bkNote);
                ImGui::PopStyleColor();

                if (!bkStatusCached.empty())
                {
                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.95f, 0.62f, 1.00f));
                    ImGui::TextWrapped("%s", bkStatusCached.c_str());
                    ImGui::PopStyleColor();
                }
            }
            else if (gActiveTab == TAB_SETTING)
            {
                ImGui::TextUnformatted(lp.setLangLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##cue_lang", &gCfg.langIdx, kLangLabels.data(), static_cast<int>(kLangLabels.size())))
                    SaveConfig();

                ImGui::TextUnformatted(lp.setFontLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##cue_font", &gCfg.fontScaleIdx, lp.fontScales, 5))
                    SaveConfig();

                ImGui::TextUnformatted(lp.setThemeLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::Combo("##cue_theme", &gCfg.themeIdx, kThemeLabels.data(), static_cast<int>(kThemeLabels.size())))
                {
                    ApplyMenuStyle();
                    SaveConfig();
                }

                ImGui::TextUnformatted(lp.setToggleSizeLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::SliderFloat("##cue_tgl_sz", &gCfg.toggleScale, 0.50f, 2.00f, "%.2fx"))
                    SaveConfig();

                ImGui::TextUnformatted(lp.setHudAlphaLbl);
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::SliderFloat("##cue_hud_a", &gCfg.hudAlpha, 0.35f, 0.95f, "%.2f"))
                    SaveConfig();

                ImGui::Separator();
                std::string showLbl = std::string(lp.setShowToggleLbl) + "##cue_show_tgl";
                if (ImGui::Checkbox(showLbl.c_str(), &gCfg.showToggle))
                {
                    if (!gCfg.showToggle)
                        gCfg.menuVisible = true;
                    SaveConfig();
                }
                std::string transLbl = std::string(lp.setTransToggleLbl) + "##cue_tr_tgl";
                if (ImGui::Checkbox(transLbl.c_str(), &gCfg.transparentToggle))
                    SaveConfig();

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
        std::snprintf(footerTxt, sizeof(footerTxt), "CUE v2.11.52 | %s", GetEditionBadgeLabel());
        float footFs = std::clamp(footerH * 0.52f, 14.f, 24.f);
        ImVec2 fSz = hdrFont->CalcTextSizeA(footFs, FLT_MAX, 0.f, footerTxt);
        wdl->AddText(hdrFont, footFs, ImVec2(winPos.x + padX, footerY + (footerH - fSz.y) * 0.5f),
                     ImGui::GetColorU32(pal.textMuted), footerTxt);

        DrawResizeGrip(winPos, sWinSize, ImVec2(minW, minH), ImVec2(maxW, maxH));
        DrawHelpPopup(winFontScale, factor);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void *StartupWorker(void *)
{
    JavaVM *vm = nullptr;
    for (int i = 0; i < 600 && !vm; ++i)
    {
        vm = gStartupVM.load(std::memory_order_acquire);
        if (!vm)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!vm)
        return nullptr;

    for (int i = 0; i < 400; ++i)
    {
        if (isLibraryLoaded("libil2cpp.so"))
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    JNIEnv *env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
    {
        initModMenu(reinterpret_cast<void *>(DrawThread), reinterpret_cast<void *>(OnInit), true);
        bool installed = SurfaceOverlay::Install(env);
        vm->DetachCurrentThread();
        if (installed)
        {
            __android_log_print(ANDROID_LOG_INFO, "CueMenu", "SurfaceView overlay installed");
            return nullptr;
        }
    }
    initModMenu(reinterpret_cast<void *>(DrawThread), reinterpret_cast<void *>(OnInit), false);
    return nullptr;
}
} // namespace

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, [[maybe_unused]] void *reserved)
{
    g_vm = vm;
    gStartupVM.store(vm, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "CueMenu", "Loaded standalone libCueMenu.so");
    pthread_t ptid;
    if (pthread_create(&ptid, nullptr, StartupWorker, nullptr) == 0)
        pthread_detach(ptid);
    return JNI_VERSION_1_6;
}
