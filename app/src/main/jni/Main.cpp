#include <jni.h>     // for JNI_ERR, JNIEnv, jclass, JNINativeM...
#include <pthread.h> // for pthread_create
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include <unistd.h>              // for sleep
#include "Il2cpp/Il2cpp.h"       // for EnsureAttached, Init
#include "Il2cpp/il2cpp-class.h" // for Il2CppImage, Il2CppObject
#include "Includes/Logger.h"     // for LOGD, LOGI
#include "Includes/Utils.h"      // for isGameLibLoaded, isLibraryLoaded
#include "Includes/obfuscate.h"  // for make_obfuscator, OBFUSCATE
#include "Menu/AnimatedBg.h"
#include "Menu/Icons.h"
#include "Menu/ImGui.h"
#include "Menu/Layout.h"
#include "Menu/Theme.h"
#include "Tool/AiAgent.h"
#include "Tool/AnalysisBridge.h"
#include "Tool/Backups.h"
#include "Tool/DemoMode.h"
#include "Tool/Esp.h"
#include "Tool/Keyboard.h"
#include "Tool/LuaRunner.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/Tool.h"
#include "Tool/Tracer.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "sstream"
#include "jni.h"
#include "Tool/Unity.h"

void logcatJson(nlohmann::ordered_json &json)
{
    auto str = json.dump(4, '#');
    std::istringstream iss(str);
    std::string line;
    while (std::getline(iss, line))
    {
        usleep(100);
        LOGD("%s", line.c_str());
    }
}

template <typename T>
void ConfigSet(const char *key, T value);

template <typename T>
T ConfigGet(const char *key, T defaultValue);

// Target lib here
#define targetLibName OBFUSCATE("libil2cpp.so")

Il2CppImage *g_Image = nullptr;
std::vector<MethodInfo *> g_Methods;
extern std::unordered_map<void *, HookerData> hookerMap;
extern int maxLine;

extern ImVec2 initialScreenSize;

// config
bool collapsed = false;
bool fullScreen = false;
bool resetWindow = false;
// Geometri jendela tersimpan (workstream 3, 30 Nov 2026): ukuran +
// posisi terakhir saat bukan fullscreen. Dipulihkan frame pertama
// draw_thread; disimpan saat toggle fullscreen + berkala (5 detik,
// hanya bila berubah) saat user memindah/mengubah ukuran jendela.
static ImVec2 g_savedWindowSize{0, 0};
static ImVec2 g_savedWindowPos{0, 0};
static bool g_hasSavedWindow = false;
int selectedScale = 3;
int selectedTheme = 0; // Theme::Preset index, persisted as "themePreset"
bool doChangeTheme = false;
bool showRestartHint = false;
extern bool useJava; // defined below; set by JNI_OnLoad before on_init runs
RenderMode g_renderMode = RenderMode::EGL_HOOK;

// ---- JNI bridge to MainActivity (render mode + overlay restart) ----
// MainActivity registers its Activity via
// NativeMethods.setActivityContext(this) (see NativeMethods.java).
// g_javaVm is stored in JNI_OnLoad; g_activityRef is a global ref.
// Every helper below is a no-op when the lib runs injected into a game
// (no Java activity ever registers), so the old behaviour is preserved.
// NOT runtime-verified (no device in this VM) — see DESIGN.md.
static JavaVM *g_javaVm = nullptr;
static jobject g_activityRef = nullptr;

// Call a static MainActivity method. `invoke` receives (env, class, methodID)
// and performs the actual CallStatic*Method. Attaches the calling (native)
// thread to the JVM when needed and detaches it afterwards.
template <typename F>
static void WithMainActivity(const char *method, const char *sig, F &&invoke)
{
    if (!g_javaVm || !g_activityRef)
        return;
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    }
    jclass cls = env->FindClass("imgui/il2cpp/tool/MainActivity");
    if (cls)
    {
        jmethodID mid = env->GetStaticMethodID(cls, method, sig);
        if (mid)
        {
            invoke(env, cls, mid);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
        env->DeleteLocalRef((jobject)cls); // cast: di jni.h NDK asli jclass == jobject; cast ini no-op di sana dan memperbaiki check dengan stub host
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
}

// Mirror the render mode chosen in Settings into the Java prefs, so the
// overlay restarts with the same mode MainActivity reads on startMenu().
static void PushRenderModeToJava(int mode)
{
    WithMainActivity("setRenderMode", "(Landroid/content/Context;I)V",
                     [mode](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef, (jint)mode);
                     });
}

static void RestartOverlayViaJava()
{
    WithMainActivity("restartOverlay", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
}

// ---- Soft-keyboard bridge (uji HP 30 Nov 14:28 WIB) ----
// Rantai keyboard lengkapnya tiga lapis; dua lapis Java sudah ada
// (ImGuiInputConnection + requestFocus di wrapper), lapis ketiga ada di
// sini: native membaca io.WantTextInput tiap frame dan meminta Java
// membuka/menutup IME. Polanya sama seperti contoh resmi Dear ImGui
// Android (poll WantTextInput -> show/hide soft input), hanya saja lewat
// bridge WithMainActivity karena aplikasi ini Activity Java, bukan
// NativeActivity. Semua no-op di mode inject (g_activityRef null, dan
// useJava false — di sana input lewat hook libinput).
static void ShowKeyboardViaJava()
{
    WithMainActivity("showKeyboard", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
}

static void HideKeyboardViaJava()
{
    WithMainActivity("hideKeyboard", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
}

// J10 (SWEEP): IME ditutup tombol BACK -> InputConnection.closeConnection()
// dipanggil Java (NativeMethods.onKeyboardClosed), tapi WantTextInput tetap
// true dan keyboardShown tetap true, jadi showSoftInput tidak pernah
// dipanggil ulang. Flag ini memaksa sinkronisasi ulang di frame berikut.
static bool g_keyboardClosedExternally = false;

// Dipanggil dari onDrawFrame (JNI) setelah internalDrawMenu: WantTextInput
// baru valid sesudah widget frame ini digambar. Hanya bereaksi pada
// transisi supaya showSoftInput tidak dipanggil tiap frame.
static void SyncKeyboardWithImGui()
{
    if (!useJava)
        return;
    if (ImGui::GetCurrentContext() == nullptr)
        return;
    const bool want = ImGui::GetIO().WantTextInput;
    static bool keyboardShown = false;
    if (g_keyboardClosedExternally)
    {
        g_keyboardClosedExternally = false;
        keyboardShown = false;
    }
    if (want && !keyboardShown)
    {
        keyboardShown = true;
        ShowKeyboardViaJava();
    }
    else if (!want && keyboardShown)
    {
        keyboardShown = false;
        HideKeyboardViaJava();
    }
}

// Status terakhir OpencodeInstaller, ditulis Java via JNI
// (NativeMethods.setOpencodeInstallStatus) dan dibaca tab AI Agent.
// (Deklarasi di Tool/DemoMode.h — dipakai tab AI asli dan tab demo.)
static std::string g_opencodeInstallStatus;
static std::mutex g_opencodeInstallStatusMtx;

// Last .lua file picked via SAF (LuaScriptPicker, gap-audit A3) —
// read by the Lua tab next frame via TakePickedLuaPath().
static std::string g_pickedLuaPath;
static std::mutex g_pickedLuaPathMtx;
static void SetPickedLuaPath(const std::string &p)
{
    std::lock_guard<std::mutex> lock(g_pickedLuaPathMtx);
    g_pickedLuaPath = p;
}
static std::string TakePickedLuaPath()
{
    std::lock_guard<std::mutex> lock(g_pickedLuaPathMtx);
    std::string p = g_pickedLuaPath;
    g_pickedLuaPath.clear();
    return p;
}

std::string Demo::GetOpencodeInstallStatus()
{
    std::lock_guard<std::mutex> lock(g_opencodeInstallStatusMtx);
    return g_opencodeInstallStatus;
}

// Minta MainActivity mengunduh opencode lewat OpencodeInstaller.
// false bila tidak ada Activity Java terdaftar (mode inject ke game:
// lib jalan di proses game, bukan di proses APK — tidak ada bridge).
// Kemajuan/hasil dilaporkan balik via setOpencodeInstallStatus (JNI).
bool Demo::InstallOpencodeViaJava()
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithMainActivity("installOpencode", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
    return true;
}

// ---- AiAgent API-key + picker bridge (AiAgent::SaveApiKeyToJava etc.)
// AiAgentConfig is NOT MainActivity, so this mirrors WithMainActivity
// with the class name swapped. No-ops when injected (no Activity).
template <typename F>
static void WithAiAgentConfig(const char *method, const char *sig, F &&invoke)
{
    if (!g_javaVm || !g_activityRef)
        return;
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    }
    jclass cls = env->FindClass("imgui/il2cpp/tool/AiAgentConfig");
    if (cls)
    {
        jmethodID mid = env->GetStaticMethodID(cls, method, sig);
        if (mid)
        {
            invoke(env, cls, mid);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
        env->DeleteLocalRef((jobject)cls);
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
}

// ---- LibtoolPrefs bridge (workstream 3, 30 Nov 2026): penyimpanan
// pengaturan menu di mode demo via SharedPreferences Java ----
// Di mode demo (APK tanpa game) tool_conf.json TIDAK BISA ditulis:
// Util::FileWriter memanggil Il2cpp::getDataPath() (butuh
// UnityEngine.Application — crash tanpa game). Dulu semua ConfigSet di
// Settings di-guard `if (!Demo::IsDemoMode())`, jadi tema/bg/scale
// kembali ke default tiap restart. Sekarang dokumen config utuh
// disimpan sebagai satu string JSON di SharedPreferences "libtool_prefs"
// (file prefs YANG SAMA dengan render mode) lewat class Java baru
// LibtoolPrefs — cermin pola WithAiAgentConfig di atas, hanya nama
// class yang diganti. No-op bila tidak ada Activity Java terdaftar
// (mode inject ke game: tidak ada bridge, jalur file tetap dipakai).
template <typename F>
static void WithLibtoolPrefs(const char *method, const char *sig, F &&invoke)
{
    if (!g_javaVm || !g_activityRef)
        return;
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    }
    jclass cls = env->FindClass("imgui/il2cpp/tool/LibtoolPrefs");
    if (cls)
    {
        jmethodID mid = env->GetStaticMethodID(cls, method, sig);
        if (mid)
        {
            invoke(env, cls, mid);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
        env->DeleteLocalRef((jobject)cls);
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
}

// true HANYA bila config harus lewat Java: mode demo DI PROSES APK
// SENDIRI (Activity terdaftar). Mode inject ke game tidak punya
// Activity (false -> jalur file getDataPath seperti dulu), dan demo
// tanpa Activity (inject ke proses non-Unity) juga false -> config
// hanya di memori, TIDAK PERNAH menyentuh getDataPath (aman, tidak
// crash — perilaku lama dipertahankan untuk jalur itu).
static bool UseJavaPrefs()
{
    return Demo::IsDemoMode() && g_javaVm != nullptr && g_activityRef != nullptr;
}

void AiAgent::SaveProviderApiKeyToJava(const std::string &providerName, const std::string &apiKey)
{
    WithAiAgentConfig("setProviderApiKeyFromNative", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V",
                      [&providerName, &apiKey](JNIEnv *env, jclass cls, jmethodID mid) {
                          jstring jname = env->NewStringUTF(providerName.c_str());
                          jstring jkey = env->NewStringUTF(apiKey.c_str());
                          if (jname && jkey)
                              env->CallStaticVoidMethod(cls, mid, g_activityRef, jname, jkey);
                          if (jname) env->DeleteLocalRef(jname);
                          if (jkey) env->DeleteLocalRef(jkey);
                      });
}

bool AiAgent::HasProviderApiKeyInJava(const std::string &providerName)
{
    bool has = false;
    WithAiAgentConfig("hasProviderApiKeyFromNative", "(Landroid/content/Context;Ljava/lang/String;)Z",
                      [&providerName, &has](JNIEnv *env, jclass cls, jmethodID mid) {
                          jstring jname = env->NewStringUTF(providerName.c_str());
                          if (jname)
                          {
                              has = env->CallStaticBooleanMethod(cls, mid, g_activityRef, jname) == JNI_TRUE;
                              env->DeleteLocalRef(jname);
                          }
                      });
    return has;
}

std::string AiAgent::GetProviderApiKeyFromJava(const std::string &providerName)
{
    std::string key;
    WithAiAgentConfig("getProviderApiKeyFromNative", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
                      [&providerName, &key](JNIEnv *env, jclass cls, jmethodID mid) {
                          jstring jname = env->NewStringUTF(providerName.c_str());
                          if (!jname)
                              return;
                          auto jkey = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef, jname);
                          env->DeleteLocalRef(jname);
                          if (!jkey)
                              return;
                          const char *s = env->GetStringUTFChars(jkey, nullptr);
                          if (s)
                          {
                              key = s;
                              env->ReleaseStringUTFChars(jkey, s);
                          }
                          env->DeleteLocalRef(jkey);
                      });
    return key; // in-memory only; caller must never log or store it
}

void AiAgent::DeleteProviderApiKeyInJava(const std::string &providerName)
{
    WithAiAgentConfig("clearProviderApiKeyFromNative", "(Landroid/content/Context;Ljava/lang/String;)V",
                      [&providerName](JNIEnv *env, jclass cls, jmethodID mid) {
                          jstring jname = env->NewStringUTF(providerName.c_str());
                          if (jname)
                          {
                              env->CallStaticVoidMethod(cls, mid, g_activityRef, jname);
                              env->DeleteLocalRef(jname);
                          }
                      });
}

// Launch the SAF AGENTS.md picker (AiAgent::PickAgentsMdViaJava).
// Reuses WithMainActivity (MainActivity.pickAgentsMd, snippet 4.3).
bool AiAgent::PickAgentsMdViaJava()
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithMainActivity("pickAgentsMd", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
    return true;
}

// Opencode binary path from Java SharedPreferences (gap-audit B2):
// the installer saves it via AiAgentConfig.setOpencodePath; native
// reads it live so a successful install is visible immediately.
std::string AiAgent::GetOpencodePathFromJava()
{
    std::string path;
    WithAiAgentConfig("getOpencodePathFromNative", "(Landroid/content/Context;)Ljava/lang/String;",
                      [&path](JNIEnv *env, jclass cls, jmethodID mid) {
                          auto jpath = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef);
                          if (!jpath)
                              return;
                          const char *s = env->GetStringUTFChars(jpath, nullptr);
                          if (s)
                          {
                              path = s;
                              env->ReleaseStringUTFChars(jpath, s);
                          }
                          env->DeleteLocalRef(jpath);
                      });
    return path;
}

// Native HTTP client via the Java bridge (gap-audit A1): real
// GET/POST through HttpURLConnection (AiAgentConfig). "" = bridge
// unavailable (injected mode) or request threw — callers fall back
// to the curl command. "HTTP_<code>: ..." = server answered with
// an error status (returned by Java, passed through untouched).
// (AUDIT-OPENCODE P1-4): httpGetFromNative sekarang menerima argumen
// ke-4 (boolean anthropic) — bila true, Java mengirim x-api-key +
// anthropic-version, bukan Bearer. HttpViaJava hanya dipakai HttpGet,
// jadi cabang non-body selalu memanggil bentuk 4-arg.
static std::string HttpViaJava(const char *method, const char *sig, const std::string &url,
                               const std::string &apiKey, const std::string *jsonBody,
                               bool anthropic = false)
{
    std::string out;
    WithAiAgentConfig(method, sig, [&out, &url, &apiKey, jsonBody, anthropic](JNIEnv *env, jclass cls, jmethodID mid) {
        jstring jurl = env->NewStringUTF(url.c_str());
        jstring jkey = env->NewStringUTF(apiKey.c_str());
        jstring jbody = jsonBody ? env->NewStringUTF(jsonBody->c_str()) : nullptr;
        if (!jurl || !jkey || (jsonBody && !jbody))
        {
            if (jurl) env->DeleteLocalRef(jurl);
            if (jkey) env->DeleteLocalRef(jkey);
            if (jbody) env->DeleteLocalRef(jbody);
            return;
        }
        jstring jret;
        if (jsonBody)
            jret = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef, jurl, jkey, jbody);
        else
            jret = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef, jurl, jkey,
                                                        (jboolean)(anthropic ? JNI_TRUE : JNI_FALSE));
        env->DeleteLocalRef(jurl);
        env->DeleteLocalRef(jkey);
        if (jbody) env->DeleteLocalRef(jbody);
        if (!jret)
            return; // null = request threw -> caller falls back
        const char *s = env->GetStringUTFChars(jret, nullptr);
        if (s)
        {
            out = s;
            env->ReleaseStringUTFChars(jret, s);
        }
        env->DeleteLocalRef(jret);
    });
    return out;
}

std::string AiAgent::HttpGet(const std::string &url, const std::string &apiKey, bool anthropic)
{
    return HttpViaJava("httpGetFromNative",
                       "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/String;",
                       url, apiKey, nullptr, anthropic);
}

// (HttpPostJson DIHAPUS 30 Nov 12:xx WIB — tidak ada lagi chat custom
// langsung /chat/completions; opencode yang menjalankan semuanya.
// httpPostJsonFromNative di AiAgentConfig.java juga dihapus.)

// Launch the SAF .lua script picker (gap-audit A3).
// Reuses WithMainActivity (MainActivity.pickLuaScript). The picked
// path comes back via LuaScriptPicker.setLuaScriptPath (JNI) and is
// read by the Lua tab via TakePickedLuaPath().
static bool LuaScriptPickerViaJava()
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithMainActivity("pickLuaScript", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
    return true;
}

bool doChangeScale = false;

constexpr std::array<const char *, 7> possibleScale = {
    "Smallest", "Smaller", "Small", "Default", "Large", "Larger", "Largest",
};
constexpr std::array<float, 7> scaleFactors = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};

ImGuiStyle initialStyle;

const char *title = OBFUSCATE("Libtool 1.0-dev");

// P0-1 (fix round 3): `needClear` didefinisikan di Menu/ImGui.cpp
// (global, bukan static) — false bila menu jalan sebagai hook EGL ke
// game, true bila di surface sendiri. Dipakai di draw_thread untuk
// mencerminkan gate full-screen draw di ImGui.cpp (demo && needClear):
// background di dalam jendela hanya digambar bila full-screen draw
// tidak jalan, supaya AnimatedBg tidak digambar dua kali per frame.
extern bool needClear;

void draw_thread()
{
    static ImVec2 lastSize = ImVec2(0, 0);
    static ImVec2 lastPos = ImVec2(0, 0);

    // Workstream 3: pulihkan ukuran/posisi jendela tersimpan (bukan
    // fullscreen) sekali di frame pertama — sebelum Begin di bawah.
    // Bila fullscreen tersimpan, doChangeScale di on_init sudah
    // menandai resetWindow, jadi blok resetWindow di bawah yang jalan.
    static bool windowRestored = false;
    if (!windowRestored)
    {
        windowRestored = true;
        if (g_hasSavedWindow && !fullScreen)
        {
            ImGui::SetNextWindowPos(g_savedWindowPos);
            ImGui::SetNextWindowSize(g_savedWindowSize);
        }
    }

    if (resetWindow)
    {
        resetWindow = false;
        if (fullScreen)
        {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            auto screenSize = ImGui::GetIO().DisplaySize;
            ImGui::SetNextWindowSize(screenSize);
        }
        else
        {
            ImGui::SetNextWindowPos(lastPos);
            ImGui::SetNextWindowSize(lastSize);
        }
    }
    if (fullScreen)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, ImGui::GetFrameHeight()));
    }
    int i = 0;
    auto drawList = ImGui::GetBackgroundDrawList();

    for (auto &v : HookerData::visited)
    {
        if (v.name.empty())
            continue;
        char label[256]{0};
        sprintf(label, "%s", v.name.c_str());
        if (v.hitCount > 0)
        {
            sprintf(label, "%s (%dx)", label, v.hitCount);
        }
        auto labelSize = ImGui::CalcTextSize(label);
        ImVec2 labellPos{20, 150 + (labelSize.y * i)};

        auto dt = ImGui::GetIO().DeltaTime;
        constexpr ImVec4 GREEN = {0.f, 1.f, 0.f, 1.f};
        ImColor color = ImColor(1.f, 1.f, 1.f, 1.f);
        if (v.time > 0.f)
        {
            v.time -= dt;
            auto t = v.time;
            color = ImColor(ImLerp(color.Value.x, GREEN.x, t), ImLerp(color.Value.y, GREEN.y, t),
                            ImLerp(color.Value.z, GREEN.z, t), 1.f);
        }
        v.goneTime -= dt;
        if (v.goneTime > 0.f && v.goneTime <= 1.f)
        {
            auto t = v.goneTime;
            color.Value.w = ImLerp(0.f, color.Value.w, t);
        }
        if (v.goneTime <= 0.f)
        {
            v.name = "";
        }

        drawList->AddRectFilled(labellPos, {labellPos.x + labelSize.x, labellPos.y + labelSize.y},
                                IM_COL32(0, 0, 0, 100));
        drawList->AddText(labellPos, color, label);
        i++;
    }
    collapsed = !ImGui::Begin(title, nullptr, (fullScreen ? ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove : 0));
    if (fullScreen)
    {
        ImGui::PopStyleVar();
    }
    // P0-1 (fix round 3, uji HP 30 Nov 18:14 WIB): animasi background
    // tema DI DALAM jendela menu pada mode inject. Gate WS7 di
    // Menu/ImGui.cpp hanya menggambar AnimatedBg full-screen di mode
    // demo; di mode inject jendela selama ini hanya flat WindowBg
    // (screenshot 1000785080_0_twvu.jpg / 1000785079_1_zxyz.jpg:
    // game terlihat di luar jendela, tapi di dalamnya flat Royal
    // Violet). Di sini AnimatedBg digambar ke window draw list, tepat
    // setelah Begin: berada DI ATAS WindowBg flat (digambar ImGui
    // saat Begin) tapi DI BAWAH semua konten (sidebar, tab, teks —
    // semuanya digambar sesudah blok ini). Rect dipotong ke area
    // konten jendela: di bawah title bar (title bar digambar ImGui
    // saat Begin — menggambar di atasnya akan menutupi judul/tombol)
    // dan 1x WindowRounding di atas tepi bawah (sudut bawah jendela
    // membulat 8px — rect persegi yang sampai ke tepi bawah akan
    // mencuat ~2px keluar siluet jendela di sudut; strip flat 8px di
    // bawah itu harga supaya TIDAK ADA yang bocor ke luar jendela).
    // PushClipRect TANPA intersect (false): clip ImGui yang sedang
    // aktif saat blok ini jalan adalah content clip (menyusut ~6px di
    // kiri/kanan dari rect jendela) — meng-intersect dengannya akan
    // menyisakan strip flat di kedua sisi, bukan full-bleed. Clip di
    // sini adalah rect jendela sendiri (dihitung dari GetWindowPos /
    // GetWindowSize, dijaga guard bgMax > bgMin + clamp titleH /
    // rounding di bawah), jadi aurora/petir yang meluber tetap
    // tertahan DI DALAM jendela tanpa perlu intersect. PopClipRect
    // mengembalikan clip persis seperti sebelum blok (clip-neutral —
    // border di bawah tidak terpengaruh).
    // Hanya bila full-screen draw di ImGui.cpp TIDAK jalan, yaitu
    // !(demo && needClear): menggambar dua kali per frame dengan
    // rect berbeda akan me-reseed partikel tiap frame (Draw me-reseed
    // bila ukuran rect berubah) dan animasi tidak pernah bergerak.
    // Opasitas dari config (bgAlpha, 30..100): gradien Draw() memakai
    // alpha itu — bila user menurunkannya, WindowBg flat ikut terlihat
    // menembus, konten tetap terbaca. Border digambar sesudah blok
    // ini, jadi tetap di atas background.
    if (!collapsed && !(Demo::IsDemoMode() && needClear))
    {
        ImDrawList *winDraw = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        // Tinggi title bar == GetFrameHeight() (imgui_internal.h:
        // TitleBarHeight() = CalcFontSize() + FramePadding.y * 2).
        // Clamp keduanya: nilai negatif (style korup) akan menarik
        // rect keluar dari jendela — title bar atau tepi bawah.
        const float titleH = ImGui::GetFrameHeight() > 0.0f ? ImGui::GetFrameHeight() : 0.0f;
        const float rounding =
            ImGui::GetStyle().WindowRounding > 0.0f ? ImGui::GetStyle().WindowRounding : 0.0f;
        const ImVec2 bgMin(wp.x, wp.y + titleH);
        const ImVec2 bgMax(wp.x + ws.x, wp.y + ws.y - rounding);
        if (bgMax.x > bgMin.x && bgMax.y > bgMin.y)
        {
            ImGuiIO &io = ImGui::GetIO();
            const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_PlotLines];
            const ImVec2 pointer =
                io.MouseDown[0] ? io.MousePos : ImVec2(-1.0f, -1.0f);
            winDraw->PushClipRect(bgMin, bgMax, false);
            AnimatedBg::Draw(winDraw, bgMin, bgMax, accent, io.DeltaTime, pointer);
            winDraw->PopClipRect();
        }
    }
    // BUG 3 (uji HP 30 Nov 14:09 WIB: border jendela tidak kelihatan):
    // explicit window border through the window draw list, same colour
    // ImGui.cpp writes per frame into ImGuiCol_Border (so RGB / Pulse /
    // Comet / Gradient animate in sync) and same 3px thickness as
    // Theme::Apply's WindowBorderSize. Drawing it right after Begin
    // puts it behind the content — which never reaches the window edge
    // (WindowPadding) — and the double draw (ImGui's own border +
    // this rect) doubles the effective opacity, so the border stays
    // clearly visible on every theme instead of a 1px / 0.20-alpha line.
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        if (ws.x > 0.0f && ws.y > 0.0f)
            ImGui::GetWindowDrawList()->AddRect(
                wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                ImGui::GetColorU32(ImGuiCol_Border),
                ImGui::GetStyle().WindowRounding, 0, 3.0f);
    }

    // Workstream 3: simpan geometri jendela saat user memindah /
    // mengubah ukurannya — throttled 5 detik dan hanya bila berubah,
    // supaya ConfigSet (tulis ulang seluruh dokumen) tidak jalan tiap
    // frame saat drag. Tidak jalan saat fullscreen (ukurannya milik
    // layar, bukan user; geometri berjendela disimpan saat toggle).
    {
        static float lastGeomSave = -100.0f;
        static ImVec2 lastGeomSize{0, 0}, lastGeomPos{0, 0};
        if (!fullScreen)
        {
            ImVec2 ws = ImGui::GetWindowSize();
            ImVec2 wp = ImGui::GetWindowPos();
            float now = (float)ImGui::GetTime();
            if ((ws.x != lastGeomSize.x || ws.y != lastGeomSize.y ||
                 wp.x != lastGeomPos.x || wp.y != lastGeomPos.y) &&
                now - lastGeomSave >= 5.0f)
            {
                lastGeomSave = now;
                lastGeomSize = ws;
                lastGeomPos = wp;
                ConfigSet("windowW", (int)ws.x);
                ConfigSet("windowH", (int)ws.y);
                ConfigSet("windowX", (int)wp.x);
                ConfigSet("windowY", (int)wp.y);
            }
        }
    }

#ifdef __DEBUG__
    static bool showDemoWindow = false;
#endif
    Keyboard::Update();
    if (Demo::IsDemoMode())
    {
        // Pita emas DEMO MODE (REDESIGN §3): banner sendiri di bawah title
        // bar, bukan teks panjang di konten.
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.35f, 0.26f, 0.05f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.84f, 0.47f, 1.0f));
        ImGui::BeginChild("demoBanner", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        // J5 (SWEEP): TextWrapped supaya banner tidak terpotong di portrait.
        // J11 (SWEEP): tombol "?" (REDESIGN §3) + popup penjelasan demo.
        static bool showDemoHelp = false;
        if (ImGui::SmallButton("?"))
            showDemoHelp = true;
        ImGui::SameLine();
        ImGui::TextWrapped("DEMO MODE - data contoh, bukan dari game. Patch/Call dinonaktifkan");
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
        if (showDemoHelp)
        {
            ImGui::OpenPopup("DemoHelpPopup");
            showDemoHelp = false;
        }
        if (ImGui::BeginPopup("DemoHelpPopup"))
        {
            ImGui::TextWrapped("Mode demo memakai data contoh, bukan dari game sungguhan. "
                               "Patch / Call / Trace / Dump dinonaktifkan; pengaturan tema, "
                               "ukuran jendela, dan ESP contoh tetap bisa dicoba dan tersimpan.");
            if (ImGui::Button("Tutup"))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    // ---- Layout ARTIFEX (REDESIGN §14): header + sidebar kiri +
    // konten kanan + footer. Tab atas (mainTabber) diganti sidebar;
    // isi tiap tab TIDAK berubah, hanya pembungkus BeginTabItem-nya.
    enum
    {
        kTabTools = 0,
        kTabTracer,
        kTabDumper,
        kTabEsp,
        kTabSpeed,
        kTabAnalisis,
        kTabGenerator,
        kTabLua,
        kTabAiAgent,
        kTabSettings,
    };
    static int g_activeTab = kTabTools;
    // Tracer hanya ada bila ada method yang di-hook (dulu tab Tracer
    // hanya dibuat bila !hookerMap.empty()).
    if (g_activeTab == kTabTracer && hookerMap.empty())
        g_activeTab = kTabTools;

    // Header: judul + toggle Fullscreen di kanan (DIPINDAH VERBATIM
    // dari tab Tools — ConfigSet tetap sama seperti sebelumnya).
    {
        ImGui::Text("LIBTOOL");
        const float fsW = ImGui::CalcTextSize("Fullscreen").x + ImGui::GetStyle().FramePadding.x * 2.0f +
                          ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.x;
        ImGui::SameLine(ImGui::GetWindowWidth() - fsW - ImGui::GetStyle().WindowPadding.x);
        if (ImGui::Checkbox("Fullscreen", &fullScreen))
        {
            if (fullScreen)
            {
                lastSize = ImGui::GetWindowSize();
                lastPos = ImGui::GetWindowPos();
                // Simpan geometri berjendela + flag fullscreen
                // (workstream 3) supaya restart kembali ke mode ini.
                ConfigSet("windowW", (int)lastSize.x);
                ConfigSet("windowH", (int)lastSize.y);
                ConfigSet("windowX", (int)lastPos.x);
                ConfigSet("windowY", (int)lastPos.y);
            }
            ConfigSet("fullScreen", fullScreen);
            resetWindow = true;
        }
    }
    ImGui::Separator();
    const float footerH = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
    const float bodyH = ImGui::GetContentRegionAvail().y - footerH;
    const float sidebarW = 200.0f;
    // J12 (SWEEP): sidebar kini 10 item — izinkan scrollbar supaya tidak
    // meluber di layar pendek / skala font besar (dulu NoScrollbar).
    ImGui::BeginChild("##sidebar", ImVec2(sidebarW, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_None);
    if (Layout::SidebarItem(Icons::Tab::Tools, "Tools", -1, g_activeTab == kTabTools))
        g_activeTab = kTabTools;
    if (!hookerMap.empty() &&
        Layout::SidebarItem(Icons::Tab::Tracer, "Hooked Methods", (int)hookerMap.size(),
                            g_activeTab == kTabTracer))
        g_activeTab = kTabTracer;
    if (Layout::SidebarItem(Icons::Tab::Dumper, "Dumper", -1, g_activeTab == kTabDumper))
        g_activeTab = kTabDumper;
    if (Layout::SidebarItem(Icons::Tab::Esp, "ESP", -1, g_activeTab == kTabEsp))
        g_activeTab = kTabEsp;
    // E20 (SWEEP): Speed kini punya item sidebar sendiri (dulu hanya lewat
    // Analisis > Speed).
    if (Layout::SidebarItem(Icons::Tab::Speed, "Speed", -1, g_activeTab == kTabSpeed))
        g_activeTab = kTabSpeed;
    // J6 (SWEEP): Analisis kini pakai ikon sendiri (dulu ikon Tools).
    if (Layout::SidebarItem(Icons::Tab::Analisis, "Analisis", (int)Backups::Count(), g_activeTab == kTabAnalisis))
        g_activeTab = kTabAnalisis;
    if (Layout::SidebarItem(Icons::Tab::Generator, "Generator", -1, g_activeTab == kTabGenerator))
        g_activeTab = kTabGenerator;
    if (Layout::SidebarItem(Icons::Tab::Lua, "Lua", -1, g_activeTab == kTabLua))
        g_activeTab = kTabLua;
    if (Layout::SidebarItem(Icons::Tab::AiAgent, "AI Agent", -1, g_activeTab == kTabAiAgent))
        g_activeTab = kTabAiAgent;
    if (Layout::SidebarItem(Icons::Tab::Settings, "Settings", -1, g_activeTab == kTabSettings))
        g_activeTab = kTabSettings;
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##content", ImVec2(0, bodyH), ImGuiChildFlags_None);
    if (g_activeTab == kTabTools)
    {
        Layout::SectionHeader("Tools");
        if (Demo::IsDemoMode())
            Demo::DrawTools();
        else
            Tool::Draw();
    }

        if (g_activeTab == kTabTracer && !hookerMap.empty())
        {
            {
                // (SWEEP-E12): panel ini "Hooked Methods" (dulu "Tracer",
                // duplikat dengan sub-tab "Tracer" di panel Analisis yang
                // tetap bernama "Tracer"); label item sidebar disamakan
                // koordinator 30 Nov 17:10 WIB.
                Layout::SectionHeader("Hooked Methods");
                // E24 (SWEEP): hitung hanya method yang pernah terpanggil
                // (hookerMap.size() menghitung semua yang ter-hook).
                ImGui::Text("Traced method count : %zu", Tracer::CountTracedMethods());
                std::vector<HookerData *> sortedHooker;
                for (auto &[name, data] : hookerMap)
                {
                    if (data.hitCount > 0)
                        sortedHooker.push_back(&data);
                }
                if (!sortedHooker.empty())
                {
                    if (ImGui::Button("Quick Untrace"))
                    {
                        ImGui::OpenPopup("QuickRestorePopup");
                    }
                    std::sort(sortedHooker.begin(), sortedHooker.end(),
                              [](const HookerData *a, const HookerData *b) { return a->hitCount > b->hitCount; });
                    ImGui::BeginChild("TracerList", ImVec2(0, 0), ImGuiChildFlags_None,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    auto &tab = Tool::GetFirstTab();
                    for (auto v : sortedHooker)
                    {
                        char label[256]{0};
                        sprintf(label, "%s::%s (%dx)###%p", v->method->getClass()->getName(), v->method->getName(),
                                v->hitCount, v->method);
                        // if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0)))
                        // {
                        //     toBeErased = v;
                        // }

                        ImGui::PushID(v->method);
                        bool opened =
                            tab.MethodViewer(v->method->getClass(), v->method, tab.getCachedParams(v->method));
                        if (!opened && ImGui::IsItemHeld())
                        {
                            LOGD("IsItemHeld %s", v->method->getName());
                            g_activeTab = kTabTools;
                            Tool::OpenNewTabFromClass(v->method->getClass()).setOpenedTab = true;
                            ;
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    static auto &io = ImGui::GetIO();
                    ImGui::SetNextWindowSizeConstraints(ImVec2(io.DisplaySize.x / 1.2f, 0),
                                                        ImVec2(io.DisplaySize.x / 1.2f, io.DisplaySize.y / 2));
                    if (ImGui::BeginPopup("QuickRestorePopup",
                                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_MenuBar))
                    {
                        HookerData *toBeErased = nullptr;
                        for (auto v : sortedHooker)
                        {
                            char label[256]{0};
                            sprintf(label, "%s::%s (%dx)###%p", v->method->getClass()->getName(), v->method->getName(),
                                    v->hitCount, v->method);
                            if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0)))
                            {
                                toBeErased = v;
                            }
                        }
                        if (toBeErased)
                        {
                            Tool::ToggleHooker(toBeErased->method, 0);
                        }
                        ImGui::EndPopup();
                    }
                }
                else
                {
                    // WS2 (palet): merah murni (255,0,0) menusuk dan tidak
                    // selaras danger palette — pakai #FF6B61.
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 107, 97, 255));
                    ImGui::Text("No traced method has been called yet");
                    ImGui::PopStyleColor();
                }
            }
        }
        if (g_activeTab == kTabDumper)
        {
            Layout::SectionHeader("Dumper");
            if (Demo::IsDemoMode())
                ImGui::Text("Demo mode - dump butuh game sungguhan.");
            else
                Tool::Dumper();
        }
        if (g_activeTab == kTabEsp)
        {
            Layout::SectionHeader("ESP");
            if (Demo::IsDemoMode())
                Demo::DrawEspSettings();
            else
            {
                const bool espOn = Esp::GetConfig().enabled;
                Layout::StatusBanner(espOn ? "ESP ACTIVATED [ON]" : "ESP [OFF]", espOn);
                Esp::DrawSettings();
            }
        }
        // E20 (SWEEP): Speed sebagai tab sidebar sendiri.
        if (g_activeTab == kTabSpeed)
        {
            Layout::SectionHeader("Speed");
            if (Demo::IsDemoMode())
                ImGui::Text("Mode demo - Speed butuh game sungguhan.");
            else
                Tracer::DrawSpeedPanel();
        }
        if (g_activeTab == kTabAnalisis)
        {
            Layout::SectionHeader("Analisis");
            // (D5, fix round 3): sub-tab "Speed" di Analisis dihapus —
            // panel Speed hanya di sidebar (satu tempat).
            if (Demo::IsDemoMode())
                ImGui::TextWrapped("Mode demo - Strings / Inspector / Backups / Object Scanner / "
                            "Tracer / Speed butuh game sungguhan.");
            else
                AnalysisBridge::DrawArtifexPanel();
        }
        if (g_activeTab == kTabGenerator)
        {
            Layout::SectionHeader("Generator");
            if (Demo::IsDemoMode())
            {
                Demo::DrawGeneratorTab();
            }
            else
            {
            // else: mode normal (game) — Generator v2 (REDESIGN §9.4):
            // patch dari tab Tools OTOMATIS masuk (satu sumber
            // ModMenuGenerator::Features()); tanpa checkbox — preview +
            // Copy / Export saja. main.cpp mengikuti template LGLTeam
            // yang BENAR (§8.3: GetFeatureList + Changes).
            static char projectName[64] = "MyModMenu";
            static std::string previewText, statusText;
            static int luaTarget = 0; // 0 = Tool ini, 1 = Game Guardian
            static int lastGen = 0;   // 1 = main.cpp, 2 = Lua
            ImGui::InputText("Project name", projectName, sizeof(projectName));
            Layout::SectionHeader("Patch dari Tools (otomatis)");
            ImGui::Text("Features: %zu", ModMenuGenerator::Features().size());
            // (SWEEP-G17): tampilkan juga lib + hex bytes per fitur —
            // dulu hanya nama @ offset (kind = nilai), byte/lib yang
            // akan di-generate tidak bisa diperiksa sekilas di layar.
            for (auto &f : ModMenuGenerator::Features())
                ImGui::BulletText("%s @ %s (%s = %s)\n  [%s] patch: %s  orig: %s", f.displayName.c_str(),
                                  f.offsetHex.c_str(), f.resolvedKind.c_str(), f.patchValue.c_str(),
                                  f.libName.c_str(), f.hexBytes.c_str(), f.originalHexBytes.c_str());
            ImGui::TextWrapped("Patch dikumpulkan dari tab Patcher (\"Add to Mod Menu\"). "
                               "Tidak ada pilihan centang - semua patch masuk ke hasil generate.");
            const char *targets[] = {"Tool ini (tool.*)", "Game Guardian (gg.*)"};
            ImGui::Combo("Target script Lua", &luaTarget, targets, 2);
            auto luaTgt = luaTarget == 1 ? ModMenuGenerator::LuaTarget::GameGuardian
                                         : ModMenuGenerator::LuaTarget::Tool;
            if (ImGui::Button("Generate main.cpp"))
            {
                // (SWEEP-G2): GenerateMainCpp mengembalikan "" bila 0
                // fitur — status di bawah sudah menangani string kosong.
                previewText = ModMenuGenerator::GenerateMainCpp(projectName);
                lastGen = 1;
                statusText = previewText.empty() ? "Belum ada fitur - tambah dulu dari tab Tools." : "main.cpp siap.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Generate Lua Script"))
            {
                previewText = ModMenuGenerator::GenerateLuaScript(projectName, luaTgt);
                lastGen = 2;
                statusText = previewText.empty() ? "Belum ada fitur - tambah dulu dari tab Tools." : "Script Lua siap.";
            }
            if (!previewText.empty())
            {
                ImGui::Separator();
                ImGui::InputTextMultiline("##genPreview", previewText.data(), previewText.size() + 1,
                                          ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.6f),
                                          ImGuiInputTextFlags_ReadOnly);
                // (SWEEP-G4 + keputusan clipboard satu jalur, 30 Nov
                // 16:49 WIB): Copy di sini memakai ImGui::SetClipboardText
                // seperti panel Analisis/Opcode — BUKAN CopyToClipboard
                // (bridge Java) yang di mode inject SELALU gagal karena
                // tidak ada Activity. JUJUR: backend Android menandai
                // clipboard belum diimplementasi, jadi keberhasilan di HP
                // BELUM terbukti — status di bawah tidak mengklaim
                // "Disalin." sebelum verifikasi HP.
                if (ImGui::Button("Copy"))
                {
                    ImGui::SetClipboardText(previewText.c_str());
                    statusText = "Copy diminta via clipboard sistem - belum terverifikasi di HP "
                                 "(backend Android menandai clipboard belum diimplementasi).";
                }
                ImGui::SameLine();
                if (ImGui::Button("Export"))
                {
                    std::string out; bool ok = false;
                    if (lastGen == 1)
                        ok = ModMenuGenerator::ExportText(std::string("ModMenu_") + projectName + "_main.cpp", previewText, out);
                    else if (lastGen == 2)
                        ok = LuaRunner::SaveGeneratedScript(projectName, out, luaTgt);
                    statusText = ok ? ("Tersimpan: " + out) : "Export gagal.";
                }
                ImGui::SameLine();
                if (ImGui::Button("Export semua (.cpp + .lua)"))
                {
                    std::string cpp, lua;
                    // (SWEEP-G3): teruskan target Lua yang dipilih di
                    // combo di atas — dulu selalu target Tool.
                    statusText = ModMenuGenerator::ExportGenerated(projectName, cpp, lua, luaTgt)
                        ? ("Tersimpan:\n" + cpp + "\n" + lua) : "Export gagal - belum ada fitur?";
                }
            }
            if (ImGui::Button("Clear features"))
            {
                // (SWEEP-G1): Clear harus mereset preview + status +
                // lastGen juga — dulu hanya daftar fitur yang dikosongkan,
                // preview lama tetap tampil dan Export menulis file basi
                // dengan status sukses.
                ModMenuGenerator::Clear();
                previewText.clear();
                statusText = "Daftar fitur dikosongkan - preview & hasil generate ikut dibersihkan.";
                lastGen = 0;
            }
            if (!statusText.empty())
                ImGui::TextWrapped("%s", statusText.c_str());
            } // else (mode normal)
        }
        if (g_activeTab == kTabLua)
        {
            Layout::SectionHeader("Lua");
            if (Demo::IsDemoMode())
            {
                Demo::DrawLuaTab();
            }
            else
            {
            // else: mode normal (game) — isi asli di bawah, indentasi lama dipertahankan.
            static bool luaInit = false;
            if (!luaInit) { luaInit = true; LuaRunner::Init(); LuaRunner::LoadScript(); }
            static char scriptBuf[8192]{0};
            static bool bufLoaded = false;
            // (SWEEP-G20): editor hanya menampung 8191 karakter —
            // script tersimpan yang lebih panjang TERPOTONG saat dimuat.
            // Tampilkan indikator + jangan biarkan Save/Run menimpa
            // file dengan versi terpotong tanpa konfirmasi (klik ke-2).
            static bool scriptTruncated = false;
            static size_t scriptFullSize = 0;
            static bool saveTruncatedConfirm = false;
            if (!bufLoaded)
            {
                bufLoaded = true;
                std::string s = LuaRunner::GetScript();
                scriptFullSize = s.size();
                scriptTruncated = s.size() >= sizeof(scriptBuf);
                strncpy(scriptBuf, s.c_str(), sizeof(scriptBuf) - 1);
            }
            // (SWEEP-G19): sebut SEMUA fungsi binding tool.* yang
            // terdaftar (LuaRunner.cpp RegisterToolTable) — dulu hanya
            // patchReturnTrue yang disebut.
            ImGui::TextWrapped("Lua 5.4.7 - tool.log / findClass / getMethods / call / patchReturnTrue / "
                        "patchReturnFalse / patchReturnInt / patchReturnFloat / patchReturnNull / "
                        "patchSkip / restorePatch");
            if (scriptTruncated)
            {
                ImGui::TextWrapped("Script TERPOTONG di editor: file %zu byte, hanya %zu byte pertama "
                                   "yang dimuat. Jangan Save/Run sebelum memeriksa - Save/Run menimpa "
                                   "file dengan versi terpotong (tekan Save/Run 2x untuk tetap lanjut).",
                                   scriptFullSize, sizeof(scriptBuf) - 1);
            }
            if (ImGui::InputTextMultiline("##luaScript", scriptBuf, sizeof(scriptBuf),
                                          ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.55f)))
            {
                LuaRunner::SetScript(scriptBuf);
                // Edit bisa memperpendek script di bawah batas — hitung
                // ulang supaya konfirmasi tidak menahan selamanya.
                scriptTruncated = std::strlen(scriptBuf) >= sizeof(scriptBuf) - 1;
                saveTruncatedConfirm = false;
            }
            if (ImGui::Button("Run", ImVec2(120, 0)))
            {
                if (scriptTruncated && !saveTruncatedConfirm)
                {
                    saveTruncatedConfirm = true;
                    LuaRunner::Log("Run ditahan: script terpotong di editor (lihat peringatan di atas) - "
                                   "tekan Run lagi untuk tetap menjalankan versi terpotong.");
                }
                else
                {
                    saveTruncatedConfirm = false;
                    LuaRunner::SetScript(scriptBuf);
                    LuaRunner::SaveScript();
                    LuaRunner::RunString(scriptBuf);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Save", ImVec2(120, 0)))
            {
                if (scriptTruncated && !saveTruncatedConfirm)
                {
                    saveTruncatedConfirm = true;
                    LuaRunner::Log("Save ditahan: script terpotong di editor (lihat peringatan di atas) - "
                                   "tekan Save lagi untuk menimpa file dengan versi terpotong.");
                }
                else
                {
                    saveTruncatedConfirm = false;
                    LuaRunner::SetScript(scriptBuf);
                    LuaRunner::SaveScript();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear output", ImVec2(140, 0))) LuaRunner::ClearOutput();
            ImGui::Separator();
            ImGui::TextUnformatted(LuaRunner::GetOutputLog().c_str());
            // --- Jalankan script jadi dari file (REDESIGN §9.3a) ---
            // Path bisa ditulis manual ATAU dipilih lewat file picker
            // SAF (pola AgentsMdPicker, gap-audit A3). Hasil pick masuk
            // lewat JNI -> TakePickedLuaPath() di frame berikut.
            static char luaFilePathBuf[512]{0};
            {
                std::string picked = TakePickedLuaPath();
                if (!picked.empty())
                    strncpy(luaFilePathBuf, picked.c_str(), sizeof(luaFilePathBuf) - 1);
            }
            ImGui::SeparatorText("Jalankan script dari file");
            ImGui::InputText("Path file .lua", luaFilePathBuf, sizeof(luaFilePathBuf));
            // (SWEEP-G5): pesan gagal picker memakai bool persisten —
            // dulu teks di dalam if(Button) hanya tampil 1 frame.
            static bool luaPickerUnavailable = false;
            if (ImGui::Button("Pilih file .lua"))
            {
                luaPickerUnavailable = !LuaScriptPickerViaJava();
            }
            if (luaPickerUnavailable)
                ImGui::TextWrapped("Picker hanya tersedia saat aplikasi Libtool berjalan sendiri.");
            ImGui::SameLine();
            if (ImGui::Button("Run file"))
            {
                // (SWEEP-G6): path kosong tidak lagi diam — beri kabar
                // lewat output log Lua yang tampil di atas.
                if (luaFilePathBuf[0] == '\0')
                    LuaRunner::Log("Run file: isi path dulu / pilih file .lua dulu.");
                else if (LuaRunner::RunFile(luaFilePathBuf))
                    LuaRunner::Log(std::string("Run file OK: ") + luaFilePathBuf);
            }
            // --- Panel "Menu dari script" (tabel global `menu`) ---
            if (LuaRunner::HasScriptMenu())
            {
                ImGui::SeparatorText("Menu dari script");
                auto &menu = LuaRunner::GetScriptMenu();
                for (size_t i = 0; i < menu.size(); i++)
                {
                    const auto &it = menu[i];
                    if (it.type == "toggle")
                    {
                        bool v = it.value;
                        if (ImGui::Checkbox(it.label.c_str(), &v))
                            LuaRunner::ScriptMenuToggle(i, v);
                    }
                    else if (it.type == "button")
                    {
                        if (ImGui::Button(it.label.c_str()))
                            LuaRunner::ScriptMenuPress(i);
                    }
                    else if (it.type == "slider")
                    {
                        float v = (float)it.sliderValue;
                        if (ImGui::SliderFloat(it.label.c_str(), &v, (float)it.minValue, (float)it.maxValue))
                            LuaRunner::ScriptMenuSlider(i, v);
                    }
                }
            }
            // --- Panel "Generate Script dari Patch Tools" (§9.3b) ---
            // (D4, fix round 3): panel generate di tab Lua dihapus — satu
            // rumah generate adalah tab Generator (satu nama project).
            ImGui::TextWrapped("Generate script dari patch ada di tab Generator (sidebar) - satu tempat, satu nama project.");
            } // else (mode normal)
        }
        if (g_activeTab == kTabAiAgent)
        {
            Layout::SectionHeader("AI Agent");
            if (Demo::IsDemoMode())
            {
                Demo::DrawAiTab();
            }
            else
            {
            // else: mode normal (game) — isi asli di bawah, indentasi lama dipertahankan.
            static AiAgent::Config cfg = AiAgent::LoadConfig();
            static std::vector<AiAgent::ModelInfo> models;
            static int selectedModel = -1;
            static std::string aiResult;
            static std::mutex aiMtx;
            static std::atomic<bool> aiRunning{false};
            static std::atomic<bool> aiHasResult{false};
            static std::string aiDiscoverError;
            static bool installUnavailable = false;
            // (SWEEP-A8): modelBuf dideklarasi di sini (bukan di bawah
            // blok Discover) supaya tombol Discover bisa menyinkronkan
            // cfg.model/modelBuf saat memilih models[0].
            static char modelBuf[256]{0};
            static bool modelLoaded = false;

            // Status opencode: binary dicari di <dataPath>/opencode/opencode
            // (AiAgent::DefaultOpencodePath()) bila cfg.opencodePath kosong.
            bool installed = AiAgent::IsOpencodeInstalled(cfg);
            ImGui::Text("opencode: %s", installed ? "installed" : "NOT installed");
            ImGui::SameLine();
            // (SWEEP-A20): Re-install mengunduh ulang ~270 MB — minta
            // konfirmasi klik ke-2, bukan langsung unduh.
            static bool confirmReinstall = false;
            if (ImGui::Button(installed ? "Re-install" : "Install / Download"))
            {
                if (installed && !confirmReinstall)
                {
                    confirmReinstall = true;
                }
                else
                {
                    confirmReinstall = false;
                // Unduh lewat MainActivity.installOpencode() (OpencodeInstaller,
                // JNI bridge WithMainActivity). Bridge HANYA ada bila lib jalan
                // di proses APK sendiri (useJava) — di mode inject ke game tidak
                // ada Activity Java yang terdaftar, jadi tombol ini menampilkan
                // petunjuk manual (lihat status di bawah). Binary hasil unduhan
                // mendarat di folder aplikasi (getExternalFilesDir), BUKAN di
                // folder data game — untuk mode inject, salin manual ke
                // <dataPath>/opencode/opencode (lihat DESIGN.md).
                if (!Demo::InstallOpencodeViaJava())
                    installUnavailable = true;
                }
            }
            if (confirmReinstall)
            {
                ImGui::TextWrapped("Re-install mengunduh ulang opencode (~270 MB) - tekan tombol "
                                   "Re-install sekali lagi untuk lanjut.");
                ImGui::SameLine();
                if (ImGui::SmallButton("Batal"))
                    confirmReinstall = false;
            }
            {
                std::string instStatus = Demo::GetOpencodeInstallStatus();
                if (!instStatus.empty())
                    ImGui::TextWrapped("Installer: %s", instStatus.c_str());
                // (P0-4, 30 Nov 18:18 WIB): di mode inject tombol
                if (installUnavailable)
                    ImGui::TextWrapped("Install dari menu ini hanya bisa saat aplikasi Libtool "
                                       "berjalan sendiri (standalone). Di mode inject, unduh dulu "
                                       "dari tab AI Agent di aplikasi Libtool, lalu salin binary "
                                       "opencode ke folder data game (lihat DESIGN.md).");
            }
            // --- Your providers (koreksi user 30 Nov 12:02 WIB) ---
            // Provider custom ditambah lewat dialog "Add a custom
            // provider" (seperti screenshot OpenCode). Semuanya jalan
            // lewat opencode — TIDAK ada chat custom langsung lagi.
            // Provider ditulis ke opencode.json oleh SaveConfig, key
            // masing-masing tersimpan di SharedPreferences Java.
            Layout::SectionHeader("Your providers");
            static std::string pendingDelete; // nama provider yang menunggu klik hapus ke-2
            for (size_t i = 0; i < cfg.providers.size(); i++)
            {
                const AiAgent::CustomProvider &p = cfg.providers[i];
                ImGui::PushID((int)i);
                ImGui::Text("%s", p.name.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("(%s, %zu model%s)", AiAgent::ProviderTypeLabel(p.type),
                                    p.models.size(), p.models.size() == 1 ? "" : "s");
                // Key ter-mask: hanya 4 karakter terakhir, dibaca
                // in-memory dari Java (tidak pernah ditulis ke file/log).
                // Mask memakai '*' ASCII (bukan bullet): font menu tidak
                // punya glyph bullet sehingga tampil sebagai '?'.
                std::string keyTail;
                bool hasKey = AiAgent::HasProviderApiKeyInJava(p.name);
                if (hasKey)
                {
                    std::string k = AiAgent::GetProviderApiKeyFromJava(p.name);
                    keyTail = k.size() > 4 ? "****" + k.substr(k.size() - 4) : "****";
                }
                ImGui::SameLine();
                ImGui::TextDisabled("key: %s", hasKey ? keyTail.c_str() : "not set");
                ImGui::SameLine();
                if (pendingDelete == p.name)
                {
                    if (ImGui::Button("Confirm delete?"))
                    {
                        AiAgent::DeleteProviderApiKeyInJava(p.name);
                        cfg.providers.erase(cfg.providers.begin() + (long)i);
                        if (cfg.model.rfind(p.name + "/", 0) == 0)
                            cfg.model.clear();
                        AiAgent::SaveConfig(cfg);
                        pendingDelete.clear();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel"))
                        pendingDelete.clear();
                }
                else if (ImGui::Button("Delete"))
                {
                    pendingDelete = p.name;
                }
                // (fix round 3, layout): base URL di baris sendiri dan
                // wrap — dulu satu baris dengan nama + key + tombol
                // Delete, URL panjang meluber/terpotong di tepi kanan.
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                ImGui::TextWrapped("%s", p.baseUrl.c_str());
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            if (cfg.providers.empty())
                ImGui::TextDisabled("No custom providers yet.");
            if (ImGui::Button("Add a custom provider"))
                ImGui::OpenPopup("Add a custom provider");
            // --- Dialog "Add a custom provider" ---
            // State dialog hidup selama popup terbuka; dibersihkan saat
            // Save / Cancel (termasuk buffer API key — jangan pernah
            // membiarkan key mengendap di memori).
            static char dlgName[128]{0};
            static char dlgBaseUrl[256]{0};
            static char dlgApiKey[256]{0};
            static char dlgModelId[128]{0};
            static int dlgType = 0; // 0 = OpenAI-compatible, 1 = Anthropic
            static std::vector<std::string> dlgModels;
            static std::string dlgError;
            static std::string dlgFetchError;
            if (ImGui::BeginPopupModal("Add a custom provider", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::InputText("Name", dlgName, sizeof(dlgName));
                const char *dlgTypes[] = {"OpenAI-compatible", "Anthropic"};
                ImGui::Combo("Type", &dlgType, dlgTypes, 2);
                ImGui::InputText("Base URL", dlgBaseUrl, sizeof(dlgBaseUrl));
                ImGui::TextWrapped("Contoh: https://api.openai.com (tanpa /v1 - ditambah otomatis; "
                                    "akhiran /v1/models atau /chat/completions dibersihkan saat Save).");
                ImGui::InputText("API key", dlgApiKey, sizeof(dlgApiKey), ImGuiInputTextFlags_Password);
                ImGui::TextWrapped("Optional for local servers. Disimpan di SharedPreferences, bukan di file.");
                ImGui::SeparatorText("Models");
                if (ImGui::Button("Fetch from endpoint"))
                {
                    dlgFetchError.clear();
                    // (AUDIT-OPENCODE P0-2 + P1-4): kirim tipe provider
                    // — normalisasi /v1 + header x-api-key untuk Anthropic.
                    std::vector<std::string> fetched =
                        AiAgent::FetchModelsFromEndpoint(dlgBaseUrl, dlgApiKey, dlgType == 1);
                    if (fetched.empty())
                        dlgFetchError = AiAgent::LastDiscoverError();
                    for (auto &id : fetched)
                        if (std::find(dlgModels.begin(), dlgModels.end(), id) == dlgModels.end())
                            dlgModels.push_back(id);
                }
                if (!dlgFetchError.empty())
                    ImGui::TextWrapped("Fetch failed: %s", dlgFetchError.c_str());
                ImGui::InputText("Model id", dlgModelId, sizeof(dlgModelId));
                ImGui::SameLine();
                if (ImGui::Button("+"))
                {
                    std::string id = dlgModelId;
                    if (!id.empty() &&
                        std::find(dlgModels.begin(), dlgModels.end(), id) == dlgModels.end())
                    {
                        dlgModels.push_back(id);
                        dlgModelId[0] = '\0';
                    }
                }
                for (size_t i = 0; i < dlgModels.size(); i++)
                {
                    ImGui::PushID((int)i);
                    ImGui::Text("%s", dlgModels[i].c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("x"))
                        dlgModels.erase(dlgModels.begin() + (long)i);
                    ImGui::PopID();
                }
                if (dlgModels.empty())
                    ImGui::TextWrapped("No models yet - fetch from endpoint or add an id manually.");
                if (!dlgError.empty())
                    ImGui::TextWrapped("Error: %s", dlgError.c_str());
                if (ImGui::Button("Save"))
                {
                    std::string name = dlgName;
                    std::string url = dlgBaseUrl;
                    if (name.empty())
                        dlgError = "Name tidak boleh kosong.";
                    else if (name.find('/') != std::string::npos || name.find(' ') != std::string::npos)
                        // (SWEEP-A9): nama dipakai sebagai prefix
                        // "<provider>/<model>" (RunHeadless split di '/'
                        // pertama) — '/' atau spasi merusaknya.
                        dlgError = "Name tidak boleh berisi '/' atau spasi - dipakai sebagai prefix "
                                   "\"<provider>/<model>\".";
                    else if (AiAgent::FindProvider(cfg, name) != nullptr)
                        dlgError = "Provider '" + name + "' sudah ada - pakai nama lain.";
                    else if (url.empty())
                        dlgError = "Base URL tidak boleh kosong.";
                    else if (dlgModels.empty())
                        // (SWEEP-A9): provider tanpa model tersimpan
                        // tanpa peringatan sebelumnya — tolak dengan pesan
                        // jelas (Fetch dari endpoint atau isi manual).
                        dlgError = "Provider tanpa model - Fetch from endpoint atau tambah 1 model dulu.";
                    else
                    {
                        // (SWEEP-A9): bersihkan akhiran yang merusak
                        // fetch — "/v1/models" / "/chat/completions" /
                        // "/models" di ujung URL (NormalizeModelsBaseUrl
                        // hanya menangani akhiran "/v1").
                        while (!url.empty() && url.back() == '/')
                            url.pop_back();
                        static const char *badSuffixes[] = {"/v1/models", "/chat/completions", "/models"};
                        for (const char *suf : badSuffixes)
                        {
                            size_t n = std::strlen(suf);
                            if (url.size() > n && url.compare(url.size() - n, n, suf) == 0)
                            {
                                url.resize(url.size() - n);
                                break;
                            }
                        }
                        while (!url.empty() && url.back() == '/')
                            url.pop_back();
                        AiAgent::CustomProvider p;
                        p.name = name;
                        p.type = dlgType == 1 ? AiAgent::ProviderType::Anthropic
                                              : AiAgent::ProviderType::OpenAiCompatible;
                        p.baseUrl = url;
                        p.models = dlgModels;
                        cfg.providers.push_back(p);
                        if (dlgApiKey[0] != '\0')
                            AiAgent::SaveProviderApiKeyToJava(name, dlgApiKey);
                        AiAgent::SaveConfig(cfg); // sekaligus menulis opencode.json
                        memset(dlgName, 0, sizeof(dlgName));
                        memset(dlgBaseUrl, 0, sizeof(dlgBaseUrl));
                        memset(dlgApiKey, 0, sizeof(dlgApiKey));
                        memset(dlgModelId, 0, sizeof(dlgModelId));
                        dlgModels.clear();
                        dlgError.clear();
                        dlgFetchError.clear();
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel"))
                {
                    memset(dlgName, 0, sizeof(dlgName));
                    memset(dlgBaseUrl, 0, sizeof(dlgBaseUrl));
                    memset(dlgApiKey, 0, sizeof(dlgApiKey));
                    memset(dlgModelId, 0, sizeof(dlgModelId));
                    dlgModels.clear();
                    dlgError.clear();
                    dlgFetchError.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::Separator();
            if (ImGui::Button("Discover Models"))
            {
                // Model dari opencode + opencode.json + tiap provider
                // custom ("<provider>/<model>"). Key provider dibaca
                // in-memory oleh DiscoverModels — tidak pernah ke file/log.
                models = AiAgent::DiscoverModels(cfg);
                // (SWEEP-A8): sinkronkan cfg.model/modelBuf dengan
                // pilihan combo — dulu combo menampilkan models[0]
                // sementara Run memakai cfg.model lama yang bisa berbeda.
                if (!models.empty())
                {
                    selectedModel = 0;
                    cfg.model = models[0].id;
                    strncpy(modelBuf, cfg.model.c_str(), sizeof(modelBuf) - 1);
                    AiAgent::SaveConfig(cfg);
                }
                aiDiscoverError = AiAgent::LastDiscoverError();
                if (!aiDiscoverError.empty()) LOGE("DiscoverModels: %s", aiDiscoverError.c_str());
            }
            if (!aiDiscoverError.empty())
                ImGui::TextWrapped("Discover error: %s", aiDiscoverError.c_str());
            // Model: pilih dari hasil Discover ATAU ketik langsung.
            if (!modelLoaded)
            {
                modelLoaded = true;
                strncpy(modelBuf, cfg.model.c_str(), sizeof(modelBuf) - 1);
            }
            if (!models.empty())
            {
                std::vector<const char *> labels;
                for (auto &m : models)
                    labels.push_back(m.id.c_str());
                // (SWEEP-A8): -1 artinya "model ketik manual, tidak ada
                // di daftar Discover" — jangan dipaksa ke 0, karena itu
                // yang dulu membuat combo menampilkan models[0] padahal
                // Run memakai cfg.model lain. Combo dengan -1 tampil
                // kosong; model yang dipakai terlihat di "Model (ketik)".
                if (selectedModel >= (int)models.size())
                    selectedModel = 0;
                // (fix round 3, layout): label DI ATAS field, bukan
                // di kanan — dulu label "Model" duduk di ujung kanan
                // sementara semua teks lain rata kiri (screenshot HP).
                ImGui::Text("Model");
                if (ImGui::Combo("##Model", &selectedModel, labels.data(), (int)labels.size()))
                {
                    cfg.model = models[selectedModel].id;
                    strncpy(modelBuf, cfg.model.c_str(), sizeof(modelBuf) - 1);
                    AiAgent::SaveConfig(cfg);
                }
            }
            else
            {
                ImGui::TextDisabled("No models yet - press Discover Models.");
            }
            // (AUDIT-OPENCODE P2-9, 30 Nov 16:34 WIB): jangan SaveConfig
            // per keystroke — simpan saat Enter ditekan atau saat field
            // kehilangan fokus setelah diedit (blur).
            // (fix round 3, layout): label DI ATAS field — dulu
            // "Model (ketik)" duduk di ujung kanan (screenshot HP
            // 18:14 WIB) sementara semua teks lain rata kiri.
            ImGui::Text("Model (ketik)");
            if (ImGui::InputText("##ModelKetik", modelBuf, sizeof(modelBuf),
                                 ImGuiInputTextFlags_EnterReturnsTrue) ||
                ImGui::IsItemDeactivatedAfterEdit())
            {
                cfg.model = modelBuf;
                // (SWEEP-A8, arah sebaliknya): ketik manual juga
                // menggerakkan combo — cari id yang sama di hasil
                // Discover, atau -1 bila tidak ada yang cocok.
                selectedModel = -1;
                for (size_t i = 0; i < models.size(); i++)
                    if (models[i].id == cfg.model)
                        selectedModel = (int)i;
                AiAgent::SaveConfig(cfg);
            }
            ImGui::TextWrapped("Pilih dari Discover Models, atau ketik id model langsung (mis. HideAi/llama3.1).");
            ImGui::Separator();
            // Thinking (REDESIGN §9.2): Off / Low / Medium / High, default Medium.
            const char *thinkingLevels[] = {"Off", "Low", "Medium", "High"};
            int thinkingIdx = 2;
            for (int i = 0; i < 4; i++)
                if (cfg.thinking == thinkingLevels[i])
                    thinkingIdx = i;
            // (fix round 3, layout): label DI ATAS field (sama
            // seperti "Model" di atas — label combo di kanan membuat
            // kolom label tidak konsisten).
            ImGui::Text("Thinking");
            if (ImGui::Combo("##Thinking", &thinkingIdx, thinkingLevels, 4))
            {
                cfg.thinking = thinkingLevels[thinkingIdx];
                AiAgent::SaveConfig(cfg);
            }
            ImGui::TextWrapped("Reasoning effort - diteruskan sebagai --variant ke `opencode run` (Off = tanpa flag).");
            ImGui::Separator();
            ImGui::Text("AGENTS.md (opencode reads this automatically)");
            ImGui::TextWrapped("File: %s", AiAgent::AgentsMdDisplayPath().c_str());
            // (SWEEP-A2): pesan gagal picker memakai bool persisten —
            // dulu teks di dalam if(Button) hanya tampil 1 frame.
            static bool agentsPickerUnavailable = false;
            if (ImGui::Button("Pilih file agents.md"))
            {
                agentsPickerUnavailable = !AiAgent::PickAgentsMdViaJava();
            }
            if (agentsPickerUnavailable)
                ImGui::TextWrapped("Picker hanya tersedia saat aplikasi Libtool berjalan sendiri.");
            ImGui::Separator();
            // (Collapse "Custom / Bebas" DIHAPUS 30 Nov 12:xx WIB —
            // chat custom langsung + binary lokal dibatalkan oleh
            // koreksi user 12:02 WIB; diganti seksi "Your providers"
            // + dialog "Add a custom provider" di atas.)
            ImGui::Separator();
            ImGui::Text("Ask agent (headless run):");
            static char taskBuf[1024]{0};
            static std::string aiRunError;
            ImGui::InputTextMultiline("##aiTask", taskBuf, sizeof(taskBuf), ImVec2(-1, 100));
            // RunHeadless opencode bisa jalan LAMA (agent loop): dijalankan
            // dari background thread, JANGAN dari draw thread — kalau
            // tidak, menu freeze. Hasilnya disimpan lalu tampil di frame
            // berikut.
            // (SWEEP-A3): validasi SEBELUM spawn thread + tombol
            // di-disable secara visual saat jalan (bukan hanya guard
            // kondisi). Tanpa validasi, task kosong tetap menjalankan
            // `opencode run` dengan prompt "Task:" kosong, dan model
            // kosong baru ditolak di dalam RunHeadless setelah thread
            // detached di-spawn.
            if (!aiRunError.empty())
                ImGui::TextWrapped("%s", aiRunError.c_str());
            ImGui::BeginDisabled(aiRunning.load());
            if (ImGui::Button("Run agent"))
            {
                if (taskBuf[0] == '\0')
                    aiRunError = "Isi task dulu - agent tidak dijalankan dengan task kosong.";
                else if (cfg.model.empty())
                    aiRunError = "Pilih model dulu - Discover Models atau ketik id model di atas.";
                else
                {
                    aiRunError.clear();
                    aiRunning.store(true);
                    aiHasResult.store(false);
                    std::string prompt = AiAgent::BuildPrompt(taskBuf);
                    AiAgent::Config runCfg = cfg;
                    std::string runModel = cfg.model;
                    // Pre-warm getDataPath() di draw thread: RunHeadless() di worker
                    // thread ikut memanggilnya, dan invoke il2cpp dari thread yang
                    // belum ter-attach ke domain berisiko crash. Static di dalam
                    // getDataPath() sudah terisi di sini, jadi worker hanya membaca
                    // cache. (Lihat CODE-REVIEW.md.)
                    (void)Il2cpp::getDataPath();
                    // opencode membaca AGENTS.md dari disk (cwd = dataPath): salin
                    // file AGENTS.md yang dipilih via picker ke working dir, HANYA
                    // bila ada pick (tanpa pick, file default sudah ada di sana).
                    AiAgent::Config preRunCfg = AiAgent::LoadConfig();
                    if (!preRunCfg.agentsMdPath.empty())
                        AiAgent::SaveAgentsMd(AiAgent::LoadAgentsMd());
                    // RunHeadless opencode-only: bila model terpilih dari
                    // provider custom, key provider itu dibaca in-memory
                    // di dalam RunHeadless dan diteruskan sebagai env
                    // LIBTOOL_AI_API_KEY — tidak pernah di-log/di-file.
                    std::thread([prompt, runCfg, runModel]() {
                        std::string out = AiAgent::RunHeadless(runCfg, prompt, runModel);
                        {
                            std::lock_guard<std::mutex> lock(aiMtx);
                            aiResult = out;
                        }
                        aiHasResult.store(true);
                        aiRunning.store(false);
                    }).detach();
                }
            }
            ImGui::EndDisabled();
            if (aiRunning.load())
                ImGui::TextDisabled("Agent is running in the background...");
            if (aiHasResult.load())
            {
                ImGui::Separator();
                // (SWEEP-A10): hasil Run dibungkus child scroll + tombol
                // salin (jalur clipboard G4) — dulu TextWrapped langsung
                // di layout tab, output ribuan baris membanjiri tab.
                static std::string aiCopyStatus;
                if (ImGui::Button("Copy hasil"))
                {
                    std::lock_guard<std::mutex> lock(aiMtx);
                    ImGui::SetClipboardText(aiResult.c_str());
                    aiCopyStatus = "Copy diminta via clipboard sistem - belum terverifikasi di HP "
                                   "(backend Android menandai clipboard belum diimplementasi).";
                }
                if (!aiCopyStatus.empty())
                    ImGui::TextWrapped("%s", aiCopyStatus.c_str());
                ImGui::BeginChild("##aiResultScroll", ImVec2(0, 300), ImGuiChildFlags_Border);
                {
                    std::lock_guard<std::mutex> lock(aiMtx);
                    ImGui::TextWrapped("%s", aiResult.c_str());
                }
                ImGui::EndChild();
            }
            } // else (mode normal)
            // (fix round 3, layout — polish kecil): bantalan bawah
            // (sama seperti ujung tab Settings, MAIN-10).
            ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
        }
        if (g_activeTab == kTabSettings)
        {
            Layout::SectionHeader("Display");
            // (fix round 3, layout): satu kolom label tetap untuk semua
            // combo Settings — dulu lebar preview = avail - lebar label
            // masing-masing, jadi label "UI Scale" / "Theme" / "Style
            // background" / ... mulai di x berbeda-beda (screenshot HP
            // 18:14 WIB). Lebar preview disamakan dari label terpanjang
            // ("Style background" / "Warna background"), jadi semua
            // label mulai di x yang sama. Dihitung tiap frame (lebar
            // konten bisa berubah saat resize). Combo Custom di bawah
            // TIDAK memakai lebar ini — labelnya jauh lebih panjang dan
            // akan terpotong; combo itu memakai label-di-atas (lihat
            // patch MAIN-9).
            const float settingsComboLabelW =
                std::max(ImGui::CalcTextSize("Style background").x,
                         ImGui::CalcTextSize("Warna background").x) +
                ImGui::GetStyle().ItemSpacing.x;
            const float settingsComboW =
                std::max(60.0f, ImGui::GetContentRegionAvail().x - settingsComboLabelW);
            // ImGui::SliderFloat("Scale##Global", &font->Scale, .1f, 2.0f, "%.2f");
            auto preview = possibleScale[selectedScale];
            ImGui::SetNextItemWidth(settingsComboW);
            if (ImGui::BeginCombo("UI Scale##Global", preview))
            {
                for (int i = 0; i < possibleScale.size(); i++)
                {
                    // bool selected = strcmp(possibleScale[i], preview) == 0;
                    bool selected = i == selectedScale;
                    if (ImGui::Selectable(possibleScale[i], selected))
                    {
                        selectedScale = i;
                        ConfigSet("selectedScale", selectedScale);
                        doChangeScale = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::Separator();
            Layout::SectionHeader("Theme");
            // BUG 1: kPresetNames[selectedTheme] below is an unchecked
            // index — selectedTheme comes from tool_conf.json / the
            // combo, so clamp it here (on_init also clamps on load) and
            // never trust the stored value.
            if (selectedTheme < 0 || selectedTheme >= (int)Theme::Preset::Count)
                selectedTheme = 0;
            ImGui::SetNextItemWidth(settingsComboW);
            if (ImGui::BeginCombo("Theme##Global", Theme::kPresetNames[selectedTheme]))
            {
                for (int i = 0; i < (int)Theme::Preset::Count; i++)
                {
                    bool selected = i == selectedTheme;
                    if (ImGui::Selectable(Theme::kPresetNames[i], selected))
                    {
                        selectedTheme = i;
                        ConfigSet("themePreset", selectedTheme);
                        doChangeTheme = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            // (SWEEP-A15): ganti tema mengatur ulang slider background
            // ke nilai default tema (Theme::Apply -> ApplyPresetFx) —
            // dulu reset ini terjadi diam-diam. Preset Custom tidak
            // mengubah background yang sudah diatur user.
            ImGui::TextWrapped("Mengganti tema mengatur ulang Kecepatan / Kepadatan / Glow background "
                               "ke nilai default tema (preset Custom tidak mengubahnya).");
            // ---- Background & Warna (REDESIGN §10) — collapse, tertutup default ----
            if (ImGui::CollapsingHeader("Background & Warna"))
            {
                // (P0-1 fix round 3): animasi background kini digambar
                // DI DALAM jendela menu juga di mode inject (Main.cpp
                // draw_thread, terpotong di dalam rect jendela — game
                // di luar jendela tetap terlihat). Di mode demo /
                // aplikasi sendiri background tetap full-screen.
                // Dulu (SWEEP-A6) teks ini bilang animasi tidak digambar
                // di dalam game — sudah tidak berlaku lagi.
                ImGui::TextWrapped("Animasi background tampil di dalam jendela menu, juga di dalam game "
                                   "(mode inject). Di luar jendela game tetap terlihat; di mode demo / "
                                   "aplikasi sendiri background tampil full-screen.");
                if (ImGui::Checkbox("Animasi background", &AnimatedBg::g_config.enabled))
                    ConfigSet("bgEnabled", AnimatedBg::g_config.enabled);

                int bgStyleSel = (int)AnimatedBg::g_config.style;
                ImGui::SetNextItemWidth(settingsComboW);
                if (ImGui::Combo("Style background", &bgStyleSel, AnimatedBg::kStyleNames, (int)AnimatedBg::Style::Count))
                {
                    AnimatedBg::g_config.style = (AnimatedBg::Style)bgStyleSel;
                    AnimatedBg::Reset();
                    ConfigSet("bgStyle", bgStyleSel);
                }
                int bgColorSel = (int)AnimatedBg::g_config.colorMode;
                ImGui::SetNextItemWidth(settingsComboW);
                if (ImGui::Combo("Warna background", &bgColorSel, AnimatedBg::kColorModeNames, (int)AnimatedBg::ColorMode::Count))
                {
                    AnimatedBg::g_config.colorMode = (AnimatedBg::ColorMode)bgColorSel;
                    ConfigSet("bgColorMode", bgColorSel);
                }
                int bgBorderSel = (int)AnimatedBg::g_config.border;
                ImGui::SetNextItemWidth(settingsComboW);
                if (ImGui::Combo("Border jendela", &bgBorderSel, AnimatedBg::kBorderStyleNames, (int)AnimatedBg::BorderStyle::Count))
                {
                    AnimatedBg::g_config.border = (AnimatedBg::BorderStyle)bgBorderSel;
                    ConfigSet("bgBorderStyle", bgBorderSel);
                }
                // (fix round 3, layout): satu kolom label + satu kolom
                // nilai tetap untuk keempat slider — dulu lebar slider =
                // avail - lebar label masing-masing, jadi label mulai di
                // x berbeda-beda dan nilai tertulis di tengah slider
                // menimpa grab (screenshot HP 18:14 WIB). Lebar kolom
                // dihitung sekali dari label + nilai terlebar.
                const float bgLabelW = ImGui::CalcTextSize("Kecepatan (1=pelan, 10=cepat)").x;
                const float bgValueW = ImGui::CalcTextSize("100 / 100").x;
                int bgSpeed = AnimatedBg::g_config.speed;
                // (SWEEP-A21): beri satuan/skala yang jelas — dulu hanya
                // angka tanpa arti ("Kecepatan" 1-10, dst.).
                if (Layout::SliderRowInt("Kecepatan (1=pelan, 10=cepat)", &bgSpeed, 1, 10, "%d / 10",
                                         bgLabelW, bgValueW))
                {
                    AnimatedBg::g_config.speed = bgSpeed;
                    ConfigSet("bgSpeed", bgSpeed);
                }
                int bgDensity = AnimatedBg::g_config.density;
                if (Layout::SliderRowInt("Kepadatan (0-100%)", &bgDensity, 0, 100, "%d / 100",
                                         bgLabelW, bgValueW))
                {
                    AnimatedBg::g_config.density = bgDensity;
                    AnimatedBg::Reset();
                    ConfigSet("bgDensity", bgDensity);
                }
                int bgGlow = AnimatedBg::g_config.glow;
                if (Layout::SliderRowInt("Glow (0=mati, 10=maks)", &bgGlow, 0, 10, "%d / 10",
                                         bgLabelW, bgValueW))
                {
                    AnimatedBg::g_config.glow = bgGlow;
                    ConfigSet("bgGlow", bgGlow);
                }
                int bgAlpha = AnimatedBg::g_config.bgAlpha;
                if (Layout::SliderRowInt("Opasitas background", &bgAlpha, 30, 100, "%d%%",
                                         bgLabelW, bgValueW))
                {
                    AnimatedBg::g_config.bgAlpha = bgAlpha;
                    ConfigSet("bgAlpha", bgAlpha);
                }
                if (AnimatedBg::g_config.colorMode == AnimatedBg::ColorMode::Custom)
                {
                    ImVec4 cc = AnimatedBg::g_config.customColor;
                    if (ImGui::ColorEdit3("Warna custom background", (float*)&cc))
                    {
                        AnimatedBg::g_config.customColor = cc;
                        // BUG 2: dulu session-only — warna custom hilang
                        // saat restart (tidak pernah disimpan) dan
                        // tertimpa ApplyPresetFx tiap ganti tema. Simpan
                        // sebagai int 0xRRGGBB key "bgCustomColor"
                        // (dimuat lagi di blok bgConfigLoaded di bawah).
                        const auto clampByte = [](float v) {
                            const int b = (int)(v * 255.0f + 0.5f);
                            return b < 0 ? 0 : (b > 255 ? 255 : b);
                        };
                        ConfigSet("bgCustomColor",
                                  (clampByte(cc.x) << 16) |
                                      (clampByte(cc.y) << 8) |
                                      clampByte(cc.z));
                    }
                }

                // Warna aksen + BG base — SELALU terlihat (BUG 2: dulu
                // kontrol ini hanya muncul saat preset Custom dipilih,
                // dan satu-satunya penjelasan adalah teks abu-abu satu
                // baris yang TERPOTONG di layar HP — user mengira warna
                // custom tidak bisa diubah / tidak berubah). Memilih
                // salah satunya otomatis pindah ke preset Custom, jadi
                // nilai yang dipilih langsung diterapkan live lewat
                // doChangeTheme -> Theme::Apply(Preset::Custom).
                {
                    auto switchToCustom = []() {
                        if (selectedTheme != (int)Theme::Preset::Custom)
                        {
                            selectedTheme = (int)Theme::Preset::Custom;
                            ConfigSet("themePreset", selectedTheme);
                        }
                        doChangeTheme = true;
                    };
                    int accentIdx = 0;
                    bool accentIsPreset = false;
                    for (int i = 0; i < 10; i++)
                        if (Theme::kAccentColorValues[i] == Theme::GetCustomAccent()) { accentIdx = i; accentIsPreset = true; break; }
                    // (SWEEP-A14): label tegas "Custom tersimpan" — dulu
                    // combo menampilkan nilai Custom walau preset aktif
                    // bukan Custom, sehingga terlihat seperti warna aktif.
                    // (fix round 3, layout): label DI ATAS combo —
                    // label panjang ("Warna aksen (Custom tersimpan)")
                    // di kanan combo membuat baris meluber; kolom label
                    // tetap Settings (MAIN-1) tidak dipakai di sini
                    // karena label ini jauh lebih panjang.
                    ImGui::Text("Warna aksen (Custom tersimpan)");
                    if (ImGui::Combo("##WarnaAksenCustom", &accentIdx, Theme::kAccentColorNames, 10))
                    {
                        Theme::SetCustomAccent(Theme::kAccentColorValues[accentIdx]);
                        ConfigSet("customAccent", (int)Theme::GetCustomAccent());
                        switchToCustom();
                    }
                    // BUG 6 (30 Nov): aksen custom sebelumnya hanya 10 preset —
                    // tambah pemilih RGB bebas supaya warna tool bisa warna apa
                    // pun, bukan hanya Fixed preset. Live: SetCustomAccent +
                    // doChangeTheme langsung menerapkan tema; tersimpan sebagai
                    // "customAccent" (0xRRGGBB) seperti preset.
                    {
                        uint32_t acc = Theme::GetCustomAccent();
                        ImVec4 accF(((acc >> 16) & 0xFF) / 255.0f, ((acc >> 8) & 0xFF) / 255.0f,
                                    (acc & 0xFF) / 255.0f, 1.0f);
                        ImGui::Text("Warna aksen RGB (Custom)");
                        if (ImGui::ColorEdit3("##WarnaAksenRgb", (float *)&accF))
                        {
                            uint32_t rgb = ((uint32_t)(std::clamp(accF.x, 0.0f, 1.0f) * 255.0f + 0.5f) << 16) |
                                           ((uint32_t)(std::clamp(accF.y, 0.0f, 1.0f) * 255.0f + 0.5f) << 8) |
                                           ((uint32_t)(std::clamp(accF.z, 0.0f, 1.0f) * 255.0f + 0.5f));
                            Theme::SetCustomAccent(rgb);
                            ConfigSet("customAccent", (int)Theme::GetCustomAccent());
                            switchToCustom();
                        }
                    }
                    if (!accentIsPreset)
                    {
                        char hex[16]{0};
                        snprintf(hex, sizeof(hex), "#%06X", Theme::GetCustomAccent());
                        ImGui::TextDisabled("Aksen saat ini: %s (custom RGB, bukan preset)", hex);
                    }
                    int bgBaseIdx = Theme::GetCustomBgBase();
                    ImGui::Text("Background dasar (Custom tersimpan)");
                    if (ImGui::Combo("##BgDasarCustom", &bgBaseIdx, Theme::kBgBaseNames, 4))
                    {
                        Theme::SetCustomBgBase(bgBaseIdx);
                        ConfigSet("customBgBase", bgBaseIdx);
                        switchToCustom();
                    }
                    // (SWEEP-A14): jelaskan kapan nilai di atas aktif.
                    if (selectedTheme == (int)Theme::Preset::Custom)
                        ImGui::TextDisabled("Nilai di atas sedang AKTIF (preset Custom).");
                    else
                        ImGui::TextWrapped("Nilai di atas adalah nilai Custom TERSIMPAN - preset aktif "
                                            "memakai warna sendiri, bukan nilai ini.");
                    ImGui::TextWrapped("Memilih warna aksen / background dasar memakai preset Custom.");
                }
            }
            ImGui::Separator();
            // Render Mode di dalam collapse TERTUTUP secara default
            // (REDESIGN §9.1 — Settings harus rapih; Split Layout dan
            // Fullscreen sudah dihapus dari Settings karena sudah ada di
            // tab Tools). Isi: tiga mode + catatan default.
            if (ImGui::CollapsingHeader("Render Mode"))
            {
                static const char *renderModeNames[] = {"EGL Hook", "Overlay GLSurfaceView", "SurfaceView EGL"};
                int renderModeSel = (int)g_renderMode;
                ImGui::SetNextItemWidth(settingsComboW);
                if (ImGui::Combo("Render Mode##Global", &renderModeSel, renderModeNames, 3))
                {
                    g_renderMode = (RenderMode)renderModeSel;
                    // PushRenderModeToJava aman (hanya JNI, tanpa IL2CPP).
                    ConfigSet("renderMode", renderModeSel);
                    PushRenderModeToJava(renderModeSel);
                    showRestartHint = true;
                }
                ImGui::TextWrapped("EGL Hook: injected into a game, draws inside the game. "
                                   "Overlay GLSurfaceView: own app window, most compatible. "
                                   "SurfaceView EGL: own app window with its own EGL thread and "
                                   "explicit pause/resume. A restart is needed to apply a new mode.");
                // (SWEEP-A18): di mode inject tombol ini no-op (bridge
                // Java null — RestartOverlayViaJava tidak berbuat
                // apa-apa), jadi di-disable + diberi teks jujur. Di
                // mode demo/aplikasi sendiri tombol tetap aktif.
                const bool inInject = !Demo::IsDemoMode();
                ImGui::BeginDisabled(inInject);
                if (ImGui::Button("Restart overlay", ImVec2(-1, 0)))
                {
                    // Via JNI bridge bila Java app aktif; bila tidak (injected
                    // ke game), fallback ke instruksi restart manual di bawah.
                    RestartOverlayViaJava();
                    showRestartHint = true;
                }
                ImGui::EndDisabled();
                if (inInject)
                    ImGui::TextWrapped("Di dalam game tombol ini tidak berfungsi - tutup game lalu buka "
                                        "lagi untuk restart overlay.");
                if (showRestartHint)
                {
                    ImGui::TextWrapped("To apply the new render mode: close the app and open it "
                                       "again, the overlay restarts on launch.");
                }
            }
            // (SWEEP-A17): checkbox keyboard dipindah ke seksi sendiri
            // (dulu nyasar di luar semua SectionHeader, antara Render
            // Mode dan Info), dengan penjelasan + tersimpan antar-restart
            // (dulu session-only, reset tiap launch).
            Layout::SectionHeader("Keyboard");
            {
                static bool kbCheckLoaded = false;
                if (!kbCheckLoaded)
                {
                    kbCheckLoaded = true;
                    Keyboard::check = ConfigGet("keyboardPollFallback", false);
                }
                if (ImGui::Checkbox("Enable if keyboard input is not being received", &Keyboard::check))
                    ConfigSet("keyboardPollFallback", Keyboard::check);
                ImGui::TextWrapped("Jalan pintas bila keyboard tidak muncul di dalam game: aktifkan "
                                   "polling status keyboard (TouchScreenKeyboard.get_status/get_text). "
                                   "Tersimpan antar-restart.");
            }
#ifdef __DEBUG__
            if (ImGui::Checkbox("Show Demo Window", &showDemoWindow))
            {
            }
#endif
            ImGui::Separator();
            Layout::SectionHeader("Info");
            if (Demo::IsDemoMode())
            {
                ImGui::Text("Package: (demo - no game)");
                ImGui::Text("Version: (demo)");
                ImGui::Text("Unity: (demo)");
            }
            else
            {
                static auto packageName = Il2cpp::getPackageName();
                static auto unityVersion = Il2cpp::getUnityVersion();
                static auto gameVersion = Il2cpp::getGameVersion();
                ImGui::TextWrapped("Package: %s", packageName.c_str());
                ImGui::TextWrapped("Version: %s", gameVersion.c_str());
                ImGui::TextWrapped("Unity: %s", unityVersion.c_str());
            }
#ifdef __aarch64__
            ImGui::Text("Arch: %s", "arm64-v8a");
#else
            ImGui::Text("Arch: %s", "armeabi-v7a");
#endif
            // (SWEEP-A19): baris build Libtool sendiri — dulu Info hanya
            // memuat Package/Version/Unity game + Arch, sehingga user
            // tidak bisa menyebut build mana yang sedang diuji saat
            // melapor bug. __DATE__/__TIME__ = waktu kompilasi lib ini.
            ImGui::Text("Libtool: 1.0-dev (build %s %s)", __DATE__, __TIME__);
            ImGui::Separator();

            // (SWEEP-A7/J9, 30 Nov 16:49 WIB): tombol link YouTube +
            // Platinmods DIHAPUS — sisa template mIsmanXP, di luar yang
            // user mau (Settings hanya esensial, REDESIGN §9.1); tombol
            // link Telegram sudah dihapus sebelumnya dan tetap nol.
            ImGui::Separator();
            // (fix round 3, layout — polish kecil): bantalan bawah
            // supaya baris terakhir tab tidak menempel di tepi bawah
            // area scroll / footer saat di-scroll mentok.
            ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
        } // kTabSettings
    ImGui::EndChild(); // ##content
    // Footer info Unity (REDESIGN §14).
    {
        std::string unityText;
        if (Demo::IsDemoMode())
            unityText = "Unity: tidak terdeteksi (demo)";
        else
            unityText = std::string("Unity: ") + Il2cpp::getUnityVersion();
        Layout::Footer(unityText.c_str(), "Libtool 1.0-dev");
    }
    // ESP overlay, tiap frame (notes-d): Collect + Draw memakai
    // ImGui background draw list — hanya valid di dalam frame aktif,
    // sesudah ImGui::NewFrame() (dipanggil internalDrawMenu) dan
    // sebelum ImGui::End() penutup window utama. Collect() aman:
    // mengembalikan vector kosong bila ESP mati / kamera belum ada.
    // Demo: gambar entity contoh (tanpa Il2cpp).
    if (Demo::IsDemoMode())
    {
        Demo::DrawEspOverlay();
    }
    else
    {
        static std::vector<Esp::Entity> espEntities;
        espEntities = Esp::Collect();
        Esp::Draw(espEntities);
    }
    static bool doCalculate = false;
    if (doCalculate)
    {
        doCalculate = false;
        Tool::CalculateSomething();
    }

    if (doChangeTheme)
    {
        doChangeTheme = false;
        Theme::Apply(ImGui::GetStyle(), (Theme::Preset)selectedTheme);
        initialStyle = ImGui::GetStyle();
        doChangeScale = true;
    }

    // Load pilihan background tersimpan — sekali saja, SETELAH blok
    // doChangeTheme di atas (Apply me-reset g_config ke default preset;
    // load di sini menimpa kembali pilihan user). ConfigGet kini
    // lewat Java prefs di mode demo (UseJavaPrefs) atau file
    // tool_conf.json di mode inject — tidak lagi menyentuh
    // getDataPath saat demo (lihat ConfigInit/ConfigSet).
    static bool bgConfigLoaded = false;
    if (!bgConfigLoaded)
    {
        bgConfigLoaded = true;
        AnimatedBg::g_config.enabled = ConfigGet<bool>("bgEnabled", AnimatedBg::g_config.enabled);
        int s = ConfigGet<int>("bgStyle", (int)AnimatedBg::g_config.style);
        if (s >= 0 && s < (int)AnimatedBg::Style::Count) AnimatedBg::g_config.style = (AnimatedBg::Style)s;
        int cm = ConfigGet<int>("bgColorMode", (int)AnimatedBg::g_config.colorMode);
        if (cm >= 0 && cm < (int)AnimatedBg::ColorMode::Count) AnimatedBg::g_config.colorMode = (AnimatedBg::ColorMode)cm;
        int bd = ConfigGet<int>("bgBorderStyle", (int)AnimatedBg::g_config.border);
        if (bd >= 0 && bd < (int)AnimatedBg::BorderStyle::Count) AnimatedBg::g_config.border = (AnimatedBg::BorderStyle)bd;
        AnimatedBg::g_config.speed = ConfigGet<int>("bgSpeed", AnimatedBg::g_config.speed);
        AnimatedBg::g_config.density = ConfigGet<int>("bgDensity", AnimatedBg::g_config.density);
        AnimatedBg::g_config.glow = ConfigGet<int>("bgGlow", AnimatedBg::g_config.glow);
        AnimatedBg::g_config.bgAlpha = ConfigGet<int>("bgAlpha", AnimatedBg::g_config.bgAlpha);
        // BUG 1/2: nilai di atas datang dari tool_conf.json dan
        // tidak pernah di-clamp — file korup / build lama bisa
        // menanam nilai di luar rentang slider (speed 0, glow
        // negatif, bgAlpha ribuan). Clamp ke rentang UI.
        if (AnimatedBg::g_config.speed < 1)
            AnimatedBg::g_config.speed = 1;
        if (AnimatedBg::g_config.speed > 10)
            AnimatedBg::g_config.speed = 10;
        if (AnimatedBg::g_config.density < 0)
            AnimatedBg::g_config.density = 0;
        if (AnimatedBg::g_config.density > 100)
            AnimatedBg::g_config.density = 100;
        if (AnimatedBg::g_config.glow < 0)
            AnimatedBg::g_config.glow = 0;
        if (AnimatedBg::g_config.glow > 10)
            AnimatedBg::g_config.glow = 10;
        if (AnimatedBg::g_config.bgAlpha < 30)
            AnimatedBg::g_config.bgAlpha = 30;
        if (AnimatedBg::g_config.bgAlpha > 100)
            AnimatedBg::g_config.bgAlpha = 100;
        // BUG 2: warna custom background kini dipersist (Settings,
        // key "bgCustomColor", 0xRRGGBB) — muat kembali; abaikan
        // nilai di luar 0xRRGGBB (sentinel -1 = belum pernah diset).
        {
            const int rgb = ConfigGet<int>("bgCustomColor", -1);
            if (rgb >= 0 && rgb <= 0xFFFFFF)
                AnimatedBg::g_config.customColor = ImVec4(
                    ((rgb >> 16) & 0xFF) / 255.0f,
                    ((rgb >> 8) & 0xFF) / 255.0f,
                    (rgb & 0xFF) / 255.0f, 1.0f);
        }
        AnimatedBg::Reset();
    }

    if (doChangeScale)
    {
        doChangeScale = false;
        static auto font = ImGui::GetFont();

        font->Scale = scaleFactors[selectedScale];
        auto style = initialStyle;
        style.ScaleAllSizes(font->Scale);
        ImGui::GetStyle() = style;
        doCalculate = true;
        if (fullScreen)
            resetWindow = true;
    }

#ifdef __DEBUG__
    if (showDemoWindow)
    {
        ImGui::ShowDemoWindow();
    }
#endif
    ImGui::End();
}

static nlohmann::ordered_json gConf;

// ---- Java-prefs transport untuk tool_conf.json (workstream 3) ----
// Tulis seluruh dokumen gConf ke SharedPreferences Java (satu string
// JSON, key libtool_tool_conf_json). Dipakai ConfigSet bila
// UseJavaPrefs() — yaitu mode demo di proses APK sendiri. Bila tidak
// ada Activity (inject), WithLibtoolPrefs no-op dan tidak terjadi apa-apa.
static void PushToolConfToJava()
{
    WithLibtoolPrefs("saveToolConfJsonFromNative", "(Landroid/content/Context;Ljava/lang/String;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         jstring jjson = env->NewStringUTF(gConf.dump(2).c_str());
                         if (jjson)
                         {
                             env->CallStaticVoidMethod(cls, mid, g_activityRef, jjson);
                             env->DeleteLocalRef(jjson);
                         }
                     });
}

// Baca dokumen tool_conf.json dari SharedPreferences Java. "" = belum
// pernah disimpan (instalasi baru) atau bridge tidak tersedia.
static std::string PullToolConfFromJava()
{
    std::string out;
    WithLibtoolPrefs("loadToolConfJsonFromNative", "(Landroid/content/Context;)Ljava/lang/String;",
                     [&out](JNIEnv *env, jclass cls, jmethodID mid) {
                         auto jstr = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef);
                         if (!jstr)
                             return;
                         const char *s = env->GetStringUTFChars(jstr, nullptr);
                         if (s)
                         {
                             out = s;
                             env->ReleaseStringUTFChars(jstr, s);
                         }
                         env->DeleteLocalRef(jstr);
                     });
    return out;
}

// ---- Jembatan simpan ESP demo + UI Tools demo (fix round 2, follow-up
// workstream 3): dokumen JSON kecil ke SharedPreferences lewat
// LibtoolPrefs — pola yang sama seperti Push/PullToolConf di atas.
// No-op bila tidak ada Activity Java terdaftar (mode inject); DemoMode
// memanggil Save/Load-nya sendiri dan mengabaikan string kosong
// (berarti belum pernah disimpan).
bool Demo::SaveEspJsonViaJava(const std::string &json)
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithLibtoolPrefs("saveEspConfJsonFromNative", "(Landroid/content/Context;Ljava/lang/String;)V",
                     [&json](JNIEnv *env, jclass cls, jmethodID mid) {
                         jstring jjson = env->NewStringUTF(json.c_str());
                         if (jjson)
                         {
                             env->CallStaticVoidMethod(cls, mid, g_activityRef, jjson);
                             env->DeleteLocalRef(jjson);
                         }
                     });
    return true;
}

std::string Demo::LoadEspJsonViaJava()
{
    std::string out;
    WithLibtoolPrefs("loadEspConfJsonFromNative", "(Landroid/content/Context;)Ljava/lang/String;",
                     [&out](JNIEnv *env, jclass cls, jmethodID mid) {
                         auto jstr = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef);
                         if (!jstr)
                             return;
                         const char *s = env->GetStringUTFChars(jstr, nullptr);
                         if (s)
                         {
                             out = s;
                             env->ReleaseStringUTFChars(jstr, s);
                         }
                         env->DeleteLocalRef(jstr);
                     });
    return out;
}

bool Demo::SaveDemoUiJsonViaJava(const std::string &json)
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithLibtoolPrefs("saveDemoUiJsonFromNative", "(Landroid/content/Context;Ljava/lang/String;)V",
                     [&json](JNIEnv *env, jclass cls, jmethodID mid) {
                         jstring jjson = env->NewStringUTF(json.c_str());
                         if (jjson)
                         {
                             env->CallStaticVoidMethod(cls, mid, g_activityRef, jjson);
                             env->DeleteLocalRef(jjson);
                         }
                     });
    return true;
}

std::string Demo::LoadDemoUiJsonViaJava()
{
    std::string out;
    WithLibtoolPrefs("loadDemoUiJsonFromNative", "(Landroid/content/Context;)Ljava/lang/String;",
                     [&out](JNIEnv *env, jclass cls, jmethodID mid) {
                         auto jstr = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef);
                         if (!jstr)
                             return;
                         const char *s = env->GetStringUTFChars(jstr, nullptr);
                         if (s)
                         {
                             out = s;
                             env->ReleaseStringUTFChars(jstr, s);
                         }
                         env->DeleteLocalRef(jstr);
                     });
    return out;
}

template <typename T>
void ConfigSet(const char *key, T value)
{
    LOGD(__FUNCTION__);
    gConf[key] = value;
    LOGD("ConfigWrite %s = %s", key, gConf[key].dump().c_str());
    // Workstream 3: di mode demo (APK tanpa game) tulis ke Java prefs —
    // FileWriter butuh Il2cpp::getDataPath() yang crash tanpa game.
    // Di mode inject (atau demo tanpa Activity) jalur file lama dipakai
    // / tidak ada penulisan sama sekali, seperti dulu.
    if (UseJavaPrefs())
        PushToolConfToJava();
    else if (!Demo::IsDemoMode())
    {
        Util::FileWriter fileWriter("tool_conf.json");
        fileWriter.write(gConf.dump(2).c_str());
    }
}

template <typename T>
T ConfigGet(const char *key, T defaultValue)
{
    LOGD(__FUNCTION__);
    if (gConf.contains(key))
    {
        LOGD("ConfigGet %s = %s", key, gConf[key].dump().c_str());
        try
        {
            return gConf[key].get<T>();
        }
        catch (const std::exception &e)
        {
            // BUG 1: tool_conf.json dari build lama / korup bisa menyimpan
            // tipe yang salah (mis. string untuk "themePreset" yang
            // dibaca sebagai int) — get<T>() melempar, dan exception yang
            // tak tertangkap di on_init / draw = crash saat start. Pulih
            // ke default dan tulis ulang key-nya, jangan terminate.
            LOGE("ConfigGet type error %s : %s", key, e.what());
            ConfigSet(key, defaultValue);
            return defaultValue;
        }
    }
    else
    {
        ConfigSet(key, defaultValue);
    }
    return defaultValue;
}

void ConfigInit()
{
    // Workstream 3: di mode demo (APK tanpa game) baca dari Java prefs —
    // FileReader butuh Il2cpp::getDataPath() yang crash tanpa game.
    if (UseJavaPrefs())
    {
        std::string data = PullToolConfFromJava();
        if (!data.empty())
        {
            try
            {
                gConf = nlohmann::json::parse(data);
                logcatJson(gConf);
                return;
            }
            catch (nlohmann::json::exception &e)
            {
                // Dokumen korup (prefs diedit / tulis terpotong): buang
                // dan mulai dari {} — ConfigGet mengisi default per key.
                LOGE("ConfigInit error : %s", e.what());
            }
        }
        gConf = nlohmann::ordered_json::object();
        PushToolConfToJava();
        return;
    }
    // Demo TANPA Activity Java (inject ke proses non-Unity): tidak ada
    // tempat simpan yang aman — JANGAN sentuh getDataPath (crash).
    // Config hidup di memori saja (perilaku lama dipertahankan).
    if (Demo::IsDemoMode())
    {
        gConf = nlohmann::ordered_json::object();
        return;
    }
    Util::FileReader fileReader("tool_conf.json");
    if (fileReader.exists())
    {
        auto data = fileReader.read();
        try
        {
            gConf = nlohmann::json::parse(data);
            logcatJson(gConf);
        }
        catch (nlohmann::json::exception &e)
        {
            LOGE("ConfigInit error : %s", e.what());
            Util::FileWriter fileWriter("tool_conf.json");
            fileWriter.write("{}");
        }
    }
    else
    {
        Util::FileWriter fileWriter("tool_conf.json");
        fileWriter.write("{}");
    }
}

// Muat SEMUA pengaturan UI tersimpan ke variabel global (workstream
// 3) — dipakai on_init demo maupun non-demo: satu tempat, satu
// perilaku. ConfigInit() HARUS sudah dipanggil (mengisi gConf dari
// Java prefs / file / memori). Nilai di luar rentang di-clamp ke
// default yang aman dan ditulis kembali (file korup / build lama
// tidak boleh crash saat start). Render mode default mengikuti
// jalur launch seperti dulu (overlay di APK, EGL hook saat inject).
static void LoadPersistedUiSettings()
{
    selectedScale = ConfigGet<int>("selectedScale", selectedScale);
    if (selectedScale < 0 || selectedScale >= (int)scaleFactors.size())
    {
        selectedScale = 3;
        ConfigSet("selectedScale", selectedScale);
    }
    selectedTheme = ConfigGet<int>("themePreset", selectedTheme);
    if (selectedTheme < 0 || selectedTheme >= (int)Theme::Preset::Count)
    {
        selectedTheme = 0;
        ConfigSet("themePreset", selectedTheme);
    }
    // Pilihan Custom (dipakai Theme::Apply) — hanya di sini, sebelum Apply.
    Theme::SetCustomAccent((uint32_t)ConfigGet<int>("customAccent", (int)Theme::GetCustomAccent()));
    Theme::SetCustomBgBase(ConfigGet<int>("customBgBase", Theme::GetCustomBgBase()));
    int savedRenderMode = ConfigGet<int>(
        "renderMode", useJava ? (int)RenderMode::OVERLAY_GLSURFACEVIEW : (int)RenderMode::EGL_HOOK);
    if (savedRenderMode < 0 || savedRenderMode > (int)RenderMode::SURFACEVIEW_EGL)
    {
        savedRenderMode = useJava ? (int)RenderMode::OVERLAY_GLSURFACEVIEW : (int)RenderMode::EGL_HOOK;
    }
    g_renderMode = (RenderMode)savedRenderMode;
    // Fullscreen + geometri jendela (workstream 3).
    fullScreen = ConfigGet<bool>("fullScreen", false);
    int ww = ConfigGet<int>("windowW", 0);
    int wh = ConfigGet<int>("windowH", 0);
    int wx = ConfigGet<int>("windowX", 0);
    int wy = ConfigGet<int>("windowY", 0);
    if (ww > 100 && wh > 100)
    {
        g_savedWindowSize = ImVec2((float)ww, (float)wh);
        g_savedWindowPos = ImVec2(wx < 0 ? 0.0f : (float)wx, wy < 0 ? 0.0f : (float)wy);
        g_hasSavedWindow = true;
    }
}

void on_init()
{
    LOGD(__FUNCTION__);
    // DEMO MODE: bila libil2cpp.so tidak ada, menu tetap tampil dengan
    // data contoh (APK standalone tanpa game bisa dibuka dan dilihat).
    // Di APK sendiri (useJava) lib game tidak akan pernah ada, jadi
    // langsung demo tanpa menunggu. Bila di-inject ke proses lain,
    // tunggu lib game maksimal ~5 detik (bukan selamanya seperti dulu).
    bool libFound = false;
    if (useJava)
    {
        libFound = isLibraryLoaded(targetLibName);
    }
    else
    {
        for (int i = 0; i < 5 && !libFound; i++)
        {
            libFound = isLibraryLoaded(targetLibName);
            if (!libFound)
                sleep(1);
        }
    }
    if (!libFound)
    {
        LOGI("libil2cpp.so not found — entering DEMO MODE (sample data, no game)");
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        // JANGAN panggil apa pun di bawah ini: Il2cpp::Init,
        // EnsureAttached, Keyboard::Init, Unity::HookInput,
        // Tool::Init, dan pembangunan g_Methods semuanya memanggil
        // Il2cpp::* (function pointer null tanpa game -> crash) atau
        // getDataPath (butuh UnityEngine.Application).
        // PENGECUALIAN (workstream 3): ConfigInit +
        // LoadPersistedUiSettings AMAN di demo — keduanya route-aware:
        // di APK (Activity terdaftar) baca/tulis lewat Java prefs
        // (UseJavaPrefs), tanpa Activity hanya memori, dan TIDAK PERNAH
        // menyentuh getDataPath. Jadi tema/scale/bg tersimpan kini
        // dipulihkan di demo, bukan kembali ke default.
        ConfigInit();
        LoadPersistedUiSettings();
        // Follow-up workstream 3: pulihkan juga pengaturan ESP demo +
        // UI Tools demo (split, favorit, class terpilih) — keduanya
        // route-aware lewat LibtoolPrefs, aman tanpa game.
        Demo::LoadEspSettings();
        Demo::LoadDemoUiSettings();
        // Tema + skala default tetap diterapkan lewat flag di bawah.
        doChangeTheme = true;
        doChangeScale = true;
        LOGD("DEMO MODE ready");
        return;
    }

    // (lib sudah dipastikan ada oleh tunggu terbatas di atas.)
    LOGI("%s has been loaded", (const char *)targetLibName);

    // UNITY-AUDIT §4.1 (30 Nov 2026): Il2cpp::Init() kini bool — false =
    // game Mono / export kritis hilang / VM timeout. Jangan lanjut:
    // semua Il2cpp::* di bawah akan gagal. Masuk demo mode seperti
    // bila lib tidak ditemukan (menu tetap tampil, data contoh).
    if (!Il2cpp::Init())
    {
        LOGE("Il2cpp::Init failed (%d exports missing) — entering DEMO MODE",
             Il2cpp::MissingApiCount());
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        // Seperti cabang !libFound di atas: pulihkan pengaturan
        // tersimpan (route-aware, aman tanpa game).
        ConfigInit();
        LoadPersistedUiSettings();
        Demo::LoadEspSettings();
        Demo::LoadDemoUiSettings();
        doChangeTheme = true;
        doChangeScale = true;
        return;
    }
    if (!Il2cpp::EnsureAttached())
    {
        LOGE("EnsureAttached failed — entering DEMO MODE");
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        ConfigInit();
        LoadPersistedUiSettings();
        Demo::LoadEspSettings();
        Demo::LoadDemoUiSettings();
        doChangeTheme = true;
        doChangeScale = true;
        return;
    }

    Keyboard::Init();

    initialStyle = ImGui::GetStyle();
    ConfigInit();
    LoadPersistedUiSettings();
    doChangeTheme = true;
    doChangeScale = true;

    LOGD("HOOKING...");

#ifndef LIB_INPUT
    Unity::HookInput();
#endif

    auto csharp = Il2cpp::GetAssembly("Assembly-CSharp");
    g_Image = csharp ? csharp->getImage() : nullptr;
    if (!g_Image)
        LOGW("Assembly-CSharp not found — classes tab will start empty");
    auto images = Il2cpp::GetImages();
    Tool::Init(g_Image, images);

    for (auto image : images)
    {
        for (auto klass : image->getClasses())
        {
            for (auto m : klass->getMethods())
            {
                if (!m->methodPointer)
                    continue;
                g_Methods.emplace_back(m);
            }
        }
    }
    LOGD("%zu methods", g_Methods.size());
    LOGD("SORTING");
    std::sort(g_Methods.begin(), g_Methods.end(),
              [](const auto &a, const auto &b) { return a->methodPointer < b->methodPointer; });
    if (!g_Methods.empty())
    {
        LOGPTR(g_Methods.front()->methodPointer);
        LOGPTR(g_Methods.back()->methodPointer);
    }
    else
    {
        LOGW("No methods with code found — tracer/disassembler will be empty");
    }
    LOGD("SORTED");
    LOGD("HOOKED!");
}

// we will run our hacks in a new thread so our while loop doesn't block process main thread
bool useJava = false;
void *hack_thread(void *)
{
    logger::Clear();

    LOGI("pthread created");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    LOGINT(useJava);
    if (!useJava)
        initModMenu((void *)draw_thread, (void *)on_init);
    return nullptr;
}

extern int glWidth;
extern int glHeight;
extern "C"
{
    // REDESIGN §1 Lapisan B/C — touch bridge Java -> native, mode demo/APK
    // SAJA (useJava). Mode inject TIDAK PERNAH memanggil ini: di sana input
    // lewat hook libinput (myInput) dan jalur ini tidak dipakai.
    // `action` = MotionEvent mentah: ACTION_DOWN=0, ACTION_UP=1,
    // ACTION_MOVE=2, ACTION_CANCEL=3. Dipanggil dari GlViewWrapper /
    // SurfaceViewWrapper.onTouchEvent (pointer pertama saja).
    // Guard GetCurrentContext() wajib karena sentuhan bisa datang sebelum
    // setupMenu() membuat context.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onTouchEvent(
        JNIEnv *env, jclass clazz, jint action, jfloat x, jfloat y)
    {
        (void)env;
        (void)clazz;
        if (ImGui::GetCurrentContext() == nullptr)
            return;
        ImGuiIO &io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        // down = ACTION_DOWN (0) atau ACTION_MOVE (2, jari masih menempel);
        // up   = ACTION_UP (1) / ACTION_CANCEL (3).
        const bool down = (action == 0 || action == 2);
        const bool up = (action == 1 || action == 3);
        if (down)
        {
            io.AddMousePosEvent((float)x, (float)y);
            io.AddMouseButtonEvent(0, true);
        }
        else if (up)
        {
            io.AddMousePosEvent((float)x, (float)y);
            io.AddMouseButtonEvent(0, false);
            io.AddMousePosEvent(-1, -1); // seperti Unity.cpp saat touch Ended
        }
        // (ACTION_MOVE hanya memposisikan + menahan tombol dari ACTION_DOWN.)
    }

    // Keyboard text bridge Java -> native (uji HP 30 Nov 14:28 WIB), mode
    // demo/APK SAJA (useJava). Teks yang di-commit IME
    // (ImGuiInputConnection.commitText / setComposingText) masuk lewat
    // sini sebagai UTF-8. Guard GetCurrentContext() wajib seperti
    // onTouchEvent (teks bisa datang sebelum setupMenu()).
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onTextInput(
        JNIEnv *env, jclass clazz, jstring text)
    {
        (void)clazz;
        if (ImGui::GetCurrentContext() == nullptr || !text)
            return;
        const char *utf8 = env->GetStringUTFChars(text, nullptr);
        if (utf8)
        {
            ImGui::GetIO().AddInputCharactersUTF8(utf8);
            env->ReleaseStringUTFChars(text, utf8);
        }
    }

    // Android KeyEvent key codes (android/keycodes.h) — ditulis sebagai
    // literal angka supaya tidak butuh include NDK tambahan; nilainya
    // adalah ABI yang stabil. Pemetaan mengikuti tabel
    // ImGui_ImplAndroid_KeyCodeToImGuiKey (imgui/backends/) untuk tombol
    // yang relevan bagi pengeditan teks + navigasi.
    static ImGuiKey KeyCodeToImGuiKey(int keyCode)
    {
        switch (keyCode)
        {
        case 61: return ImGuiKey_Tab;
        case 21: return ImGuiKey_LeftArrow;
        case 22: return ImGuiKey_RightArrow;
        case 19: return ImGuiKey_UpArrow;
        case 20: return ImGuiKey_DownArrow;
        case 92: return ImGuiKey_PageUp;
        case 93: return ImGuiKey_PageDown;
        case 122: return ImGuiKey_Home;
        case 123: return ImGuiKey_End;
        case 124: return ImGuiKey_Insert;
        case 112: return ImGuiKey_Delete;
        case 67: return ImGuiKey_Backspace;
        case 62: return ImGuiKey_Space;
        case 66: return ImGuiKey_Enter;
        case 23: return ImGuiKey_Enter; // DPAD_CENTER
        case 111: return ImGuiKey_Escape;
        case 75: return ImGuiKey_Apostrophe;
        case 55: return ImGuiKey_Comma;
        case 69: return ImGuiKey_Minus;
        case 56: return ImGuiKey_Period;
        case 76: return ImGuiKey_Slash;
        case 74: return ImGuiKey_Semicolon;
        case 70: return ImGuiKey_Equal;
        case 71: return ImGuiKey_LeftBracket;
        case 73: return ImGuiKey_Backslash;
        case 72: return ImGuiKey_RightBracket;
        case 68: return ImGuiKey_GraveAccent;
        case 115: return ImGuiKey_CapsLock;
        case 116: return ImGuiKey_ScrollLock;
        case 143: return ImGuiKey_NumLock;
        case 120: return ImGuiKey_PrintScreen;
        case 121: return ImGuiKey_Pause;
        case 144: return ImGuiKey_Keypad0;
        case 145: return ImGuiKey_Keypad1;
        case 146: return ImGuiKey_Keypad2;
        case 147: return ImGuiKey_Keypad3;
        case 148: return ImGuiKey_Keypad4;
        case 149: return ImGuiKey_Keypad5;
        case 150: return ImGuiKey_Keypad6;
        case 151: return ImGuiKey_Keypad7;
        case 152: return ImGuiKey_Keypad8;
        case 153: return ImGuiKey_Keypad9;
        case 158: return ImGuiKey_KeypadDecimal;
        case 154: return ImGuiKey_KeypadDivide;
        case 155: return ImGuiKey_KeypadMultiply;
        case 156: return ImGuiKey_KeypadSubtract;
        case 157: return ImGuiKey_KeypadAdd;
        case 160: return ImGuiKey_KeypadEnter;
        case 161: return ImGuiKey_KeypadEqual;
        case 113: return ImGuiKey_LeftCtrl;
        case 114: return ImGuiKey_RightCtrl;
        case 59: return ImGuiKey_LeftShift;
        case 60: return ImGuiKey_RightShift;
        case 57: return ImGuiKey_LeftAlt;
        case 58: return ImGuiKey_RightAlt;
        case 117: return ImGuiKey_LeftSuper;
        case 118: return ImGuiKey_RightSuper;
        case 82: return ImGuiKey_Menu;
        case 7: return ImGuiKey_0;
        case 8: return ImGuiKey_1;
        case 9: return ImGuiKey_2;
        case 10: return ImGuiKey_3;
        case 11: return ImGuiKey_4;
        case 12: return ImGuiKey_5;
        case 13: return ImGuiKey_6;
        case 14: return ImGuiKey_7;
        case 15: return ImGuiKey_8;
        case 16: return ImGuiKey_9;
        case 29: return ImGuiKey_A;
        case 30: return ImGuiKey_B;
        case 31: return ImGuiKey_C;
        case 32: return ImGuiKey_D;
        case 33: return ImGuiKey_E;
        case 34: return ImGuiKey_F;
        case 35: return ImGuiKey_G;
        case 36: return ImGuiKey_H;
        case 37: return ImGuiKey_I;
        case 38: return ImGuiKey_J;
        case 39: return ImGuiKey_K;
        case 40: return ImGuiKey_L;
        case 41: return ImGuiKey_M;
        case 42: return ImGuiKey_N;
        case 43: return ImGuiKey_O;
        case 44: return ImGuiKey_P;
        case 45: return ImGuiKey_Q;
        case 46: return ImGuiKey_R;
        case 47: return ImGuiKey_S;
        case 48: return ImGuiKey_T;
        case 49: return ImGuiKey_U;
        case 50: return ImGuiKey_V;
        case 51: return ImGuiKey_W;
        case 52: return ImGuiKey_X;
        case 53: return ImGuiKey_Y;
        case 54: return ImGuiKey_Z;
        case 131: return ImGuiKey_F1;
        case 132: return ImGuiKey_F2;
        case 133: return ImGuiKey_F3;
        case 134: return ImGuiKey_F4;
        case 135: return ImGuiKey_F5;
        case 136: return ImGuiKey_F6;
        case 137: return ImGuiKey_F7;
        case 138: return ImGuiKey_F8;
        case 139: return ImGuiKey_F9;
        case 140: return ImGuiKey_F10;
        case 141: return ImGuiKey_F11;
        case 142: return ImGuiKey_F12;
        default: return ImGuiKey_None;
        }
    }

    // Key event bridge Java -> native (uji HP 30 Nov 14:28 WIB), mode
    // demo/APK SAJA. `action` = KeyEvent.ACTION_DOWN (0) / ACTION_UP (1);
    // `unicodeChar` = KeyEvent.getUnicodeChar() (0 bila tombol tidak
    // menghasilkan karakter). Mengembalikan true bila ImGui mengonsumsi
    // event (InputText aktif) — pemanggil Java memakai nilai ini untuk
    // memutuskan apakah event diteruskan ke sistem. BACK (keyCode 4)
    // TIDAK PERNAH dikonsumsi supaya sistem tetap menanganinya.
    // Karakter dari keyboard lunak masuk lewat onTextInput; unicodeChar di
    // sini hanya untuk keyboard hardware.
    JNIEXPORT jboolean JNICALL Java_imgui_il2cpp_tool_NativeMethods_onKeyEvent(
        JNIEnv *env, jclass clazz, jint keyCode, jint action, jint unicodeChar)
    {
        (void)env;
        (void)clazz;
        if (ImGui::GetCurrentContext() == nullptr)
            return JNI_FALSE;
        if (keyCode == 4) // KEYCODE_BACK
            return JNI_FALSE;
        ImGuiIO &io = ImGui::GetIO();
        if (!io.WantTextInput)
            return JNI_FALSE;
        const bool down = (action == 0);
        const ImGuiKey key = KeyCodeToImGuiKey((int)keyCode);
        // Modifier juga mengisi agregat Mod* (seperti backend resmi:
        // AddKeyEvent(ImGuiMod_Ctrl, ...) dari meta state).
        if (key == ImGuiKey_LeftCtrl || key == ImGuiKey_RightCtrl)
            io.AddKeyEvent(ImGuiKey_ModCtrl, down);
        else if (key == ImGuiKey_LeftShift || key == ImGuiKey_RightShift)
            io.AddKeyEvent(ImGuiKey_ModShift, down);
        else if (key == ImGuiKey_LeftAlt || key == ImGuiKey_RightAlt)
            io.AddKeyEvent(ImGuiKey_ModAlt, down);
        else if (key == ImGuiKey_LeftSuper || key == ImGuiKey_RightSuper)
            io.AddKeyEvent(ImGuiKey_ModSuper, down);
        if (key != ImGuiKey_None)
        {
            io.AddKeyEvent(key, down);
            io.SetKeyEventNativeData(key, (int)keyCode, 0);
        }
        if (down && unicodeChar > 0 && unicodeChar < 0x110000)
            io.AddInputCharacter((unsigned int)unicodeChar);
        return (key != ImGuiKey_None || unicodeChar > 0) ? JNI_TRUE : JNI_FALSE;
    }

    // J10 (SWEEP): dipanggil ImGuiInputConnection.closeConnection() saat
    // IME ditutup tombol BACK — beri tahu SyncKeyboardWithImGui supaya
    // showSoftInput dipanggil ulang bila InputText masih aktif.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onKeyboardClosed(JNIEnv *env, jclass clazz)
    {
        (void)env;
        (void)clazz;
        g_keyboardClosedExternally = true;
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onDrawFrame(JNIEnv *env, jclass clazz)
    {
        internalDrawMenu(glWidth, glHeight);
        // Keyboard: buka/tutup IME mengikuti io.WantTextInput frame ini.
        SyncKeyboardWithImGui();
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceChanged(JNIEnv *env, jclass clazz, jint width,
                                                                                 jint height)
    {
        LOGD(__FUNCTION__);
        // (SWEEP-J16): `static bool once` dihapus — komentar `// once = false;`
        // berarti guard ini tidak pernah mematikan diri (selalu jalan tiap
        // surface change, termasuk rotasi). Ukuran kini selalu diperbarui.
        glWidth = width;
        glHeight = height;
        LOGD("glWidth = %d, glHeight = %d", glWidth, glHeight);
        setupMenu();
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceCreate(JNIEnv *env, jclass clazz)
    {
        LOGD(__FUNCTION__);
        initModMenu((void *)draw_thread, (void *)on_init, useJava);
    }

    // Called by MainActivity.onCreate (via NativeMethods.setActivityContext):
    // keeps a global ref to the Activity so the native Settings tab can
    // mirror the render mode into Java prefs / restart the overlay.
    // Safe when never called (injected into a game): g_activityRef stays null
    // and every WithMainActivity() call becomes a no-op.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_setActivityContext(JNIEnv *env, jclass clazz,
                                                                                   jobject activity)
    {
        if (g_activityRef)
        {
            env->DeleteGlobalRef(g_activityRef);
            g_activityRef = nullptr;
        }
        if (activity)
        {
            g_activityRef = env->NewGlobalRef(activity);
            // Daftarkan JavaVM + Activity untuk Copy/Export generator
            // (ClipboardHelper / getExternalFilesDir). Tanpa ini Copy gagal
            // dan Export jatuh kembali ke getDataPath().
            JavaVM *vm = nullptr;
            if (env->GetJavaVM(&vm) == JNI_OK && vm)
                ModMenuGenerator::SetJavaBridge(vm, activity);
        }
    }

    // Called by MainActivity.installOpencode (OpencodeInstaller callbacks):
    // reports download progress / result back to native code so the AI
    // Agent tab can show it. Called on the Android main thread.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_setOpencodeInstallStatus(JNIEnv *env, jclass clazz,
                                                                                        jstring status)
    {
        if (!env || !status)
            return;
        const char *s = env->GetStringUTFChars(status, nullptr);
        if (!s)
            return;
        {
            std::lock_guard<std::mutex> lock(g_opencodeInstallStatusMtx);
            g_opencodeInstallStatus = s;
        }
        env->ReleaseStringUTFChars(status, s);
    }

    // Called by AgentsMdPicker.onActivityResult (SAF pick): forwards the
    // picked AGENTS.md (real app-private path + display path) to native.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_AgentsMdPicker_setAgentsMdPath(JNIEnv *env, jclass clazz,
                                                                                jstring realPath, jstring displayPath)
    {
        if (!env || !realPath)
            return;
        const char *r = env->GetStringUTFChars(realPath, nullptr);
        if (!r)
            return;
        std::string display;
        if (displayPath)
        {
            const char *d = env->GetStringUTFChars(displayPath, nullptr);
            if (d)
            {
                display = d;
                env->ReleaseStringUTFChars(displayPath, d);
            }
        }
        AiAgent::SetAgentsMdPath(r, display.empty() ? r : display);
        env->ReleaseStringUTFChars(realPath, r);
    }

    // (JNI setLocalBinaryPath DIHAPUS 30 Nov 12:xx WIB — fitur binary
    // AI lokal dibatalkan oleh koreksi user 12:02 WIB.)

    // Called by LuaScriptPicker.onActivityResult (SAF pick, 0xA103):
    // forwards the picked .lua script (real app-private path). The Lua
    // tab picks it up next frame via TakePickedLuaPath().
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_LuaScriptPicker_setLuaScriptPath(JNIEnv *env, jclass clazz,
                                                                                  jstring realPath)
    {
        if (!env || !realPath)
            return;
        const char *r = env->GetStringUTFChars(realPath, nullptr);
        if (!r)
            return;
        SetPickedLuaPath(r);
        env->ReleaseStringUTFChars(realPath, r);
    }
}
__attribute__((constructor)) void lib_main()
{
    // Create a new thread so it does not block the main thread, means the game would not freeze
    pthread_t ptid;
    pthread_create(&ptid, nullptr, hack_thread, nullptr);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, [[maybe_unused]] void *reserved)
{
    g_javaVm = vm; // for the MainActivity bridge (WithMainActivity)
    JNIEnv *env;
    vm->GetEnv((void **)&env, JNI_VERSION_1_6);
    if (env->FindClass("imgui/il2cpp/tool/NativeMethods") == nullptr)
    {
        LOGE("Could not find class imgui/il2cpp/tool/NativeMethods");
        env->ExceptionClear();
    }
    else
    {
        useJava = true;
    }

    return JNI_VERSION_1_6;
}
