#include "Includes/StartupLog.h"

#include "ImGui.h"
#include "SurfaceOverlay.h"
#include "KittyMemory/KittyMemory.h"
#include "Dobby/include/dobby.h"
#include "Includes/Utils.h"
#include "Includes/obfuscate.h"
#include "Includes/Logger.h"
#include "imgui/imgui.h"
#include "Includes/Roboto-Regular.h"
#include "Includes/JapaneseSubsetFont.h"
#include "imgui/backends/imgui_impl_opengl3.h"
#include "imgui/backends/imgui_impl_android.h"
#include "Il2cpp/Il2cpp.h"
#include <GLES3/gl3.h>
#include <string>
#include <unistd.h>
#include "EGL/egl.h"

using swapbuffers_orig = EGLBoolean (*)(EGLDisplay dpy, EGLSurface surf);
EGLBoolean swapbuffers_hook(EGLDisplay dpy, EGLSurface surf);
swapbuffers_orig o_swapbuffers = nullptr;

extern JavaVM *g_vm;

static void SetClipboardText(void *user_data, const char *text)
{
    if (Il2cpp::IsDumperReady()) {
        auto GUIUtility = Il2cpp::FindClass("UnityEngine.GUIUtility");
        if (GUIUtility)
        {
            auto set_systemCopyBuffer = GUIUtility->getMethod("set_systemCopyBuffer", 1);
            if (set_systemCopyBuffer)
            {
                set_systemCopyBuffer->invoke_static<void>(Il2cpp::NewString(text));
                LOGD("Clipboard set via Unity GUIUtility");
                return;
            }
        }
    }

    // Fallback to Android JNI
    if (g_vm)
    {
        JNIEnv *env = nullptr;
        bool attached = false;
        if (g_vm->GetEnv((void **)&env, JNI_VERSION_1_6) == JNI_EDETACHED)
        {
            if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
            {
                attached = true;
            }
        }

        if (env)
        {
            jobject activity = nullptr;
            jclass unityPlayer = env->FindClass("com/unity3d/player/UnityPlayer");
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (unityPlayer)
            {
                jfieldID currentActivityField = env->GetStaticFieldID(unityPlayer, "currentActivity", "Landroid/app/Activity;");
                if (!env->ExceptionCheck() && currentActivityField)
                    activity = env->GetStaticObjectField(unityPlayer, currentActivityField);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (!activity)
            {
                jclass atClass = env->FindClass("android/app/ActivityThread");
                if (!env->ExceptionCheck() && atClass)
                {
                    jmethodID curApp = env->GetStaticMethodID(atClass, "currentApplication", "()Landroid/app/Application;");
                    if (!env->ExceptionCheck() && curApp)
                        activity = env->CallStaticObjectMethod(atClass, curApp);
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (activity)
            {
                jclass activityClass = env->GetObjectClass(activity);
                jmethodID getSystemService = env->GetMethodID(activityClass, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
                jstring serviceName = env->NewStringUTF("clipboard");
                jobject clipboardManager = env->CallObjectMethod(activity, getSystemService, serviceName);

                if (!env->ExceptionCheck() && clipboardManager)
                {
                    jclass clipDataClass = env->FindClass("android/content/ClipData");
                    jmethodID newPlainText = env->GetStaticMethodID(clipDataClass, "newPlainText", "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
                    jstring label = env->NewStringUTF("ImGui Clipboard");
                    jstring textStr = env->NewStringUTF(text);
                    jobject clipData = env->CallStaticObjectMethod(clipDataClass, newPlainText, label, textStr);

                    jclass clipboardManagerClass = env->GetObjectClass(clipboardManager);
                    jmethodID setPrimaryClip = env->GetMethodID(clipboardManagerClass, "setPrimaryClip", "(Landroid/content/ClipData;)V");
                    env->CallVoidMethod(clipboardManager, setPrimaryClip, clipData);
                    LOGD("Clipboard set via Android JNI");
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
            }

            if (attached)
                g_vm->DetachCurrentThread();
        }
    }
}

static const char *GetClipboardText(void *user_data)
{
    if (!Il2cpp::IsDumperReady())
        return nullptr;
    static std::string clipboard;
    auto GUIUtility = Il2cpp::FindClass("UnityEngine.GUIUtility");
    if (GUIUtility)
    {
        auto str = GUIUtility->invoke_static_method<Il2CppString *>("get_systemCopyBuffer");
        if (str)
        {
            clipboard = str->to_string();
            return clipboard.c_str();
        }
    }
    return nullptr;
}

void (*menuAddress)();
void (*onInitAddr)();

bool isInitialized = false;
int glWidth = 0;
int glHeight = 0;

int getGlWidth()
{
    return glWidth;
}
int getGlHeight()
{
    return glHeight;
}

// Taken from https://github.com/fedes1to/Zygisk-ImGui-Menu/blob/main/module/src/main/cpp/hook.cpp
#define HOOKINPUT(ret, func, ...)                                                                                      \
    ret (*orig##func)(__VA_ARGS__);                                                                                    \
    ret my##func(__VA_ARGS__)

HOOKINPUT(void, Input, void *thiz, void *ex_ab, void *ex_ac)
{
    origInput(thiz, ex_ab, ex_ac);
    if (isInitialized)
        ImGui_ImplAndroid_HandleInputEvent((AInputEvent *)thiz);
    return;
}

ANativeWindow* g_AppWindow = nullptr;
void setNativeWindow(ANativeWindow* window) {
    g_AppWindow = window;
}

ImVec2 initialScreenSize;
// This menu_addr is used to allow for multiple game support in the future
bool needClear = true;
void *initModMenu(void *menu_addr, void *on_init_addr, bool isJni)
{
    menuAddress = (void (*)())menu_addr;
    onInitAddr = (void (*)())on_init_addr;
    // do
    // {
    //     sleep(1);
    // } while (!isLibraryLoaded(OBFUSCATE("libEGL.so")));
    if (!isJni)
    {
        STARTUP_LOG("Waiting for EGL mapping");
        needClear = false;
        while (!isLibraryLoaded(OBFUSCATE("libEGL.so")))
        {
            sleep(1);
        }
        auto swapBuffers = ((uintptr_t)DobbySymbolResolver(OBFUSCATE("libEGL.so"), OBFUSCATE("eglSwapBuffers")));
        STARTUP_LOG("Resolved eglSwapBuffers: %p", (void *)swapBuffers);
        if (!swapBuffers) {
            STARTUP_LOG("EGL symbol resolution failed; hook skipped");
            return nullptr;
        }
        int hookResult = DobbyHook((void *)swapBuffers, (void *)swapbuffers_hook, (void **)&o_swapbuffers);
        STARTUP_LOG("EGL hook result: %d, original: %p", hookResult, (void *)o_swapbuffers);
        if (hookResult != 0 || !o_swapbuffers)
            return nullptr;

// // Taken from https://github.com/fedes1to/Zygisk-ImGui-Menu/blob/main/module/src/main/cpp/hook.cpp
#ifdef LIB_INPUT
        void *sym_input = DobbySymbolResolver(
            OBFUSCATE("/system/lib/libinput.so"),
            OBFUSCATE("_ZN7android13InputConsumer21initializeMotionEventEPNS_11MotionEventEPKNS_12InputMessageE"));
        if (sym_input != nullptr)
        {
            DobbyHook((void *)sym_input, (void *)myInput, (void **)&origInput);
        }
#endif
    }
    LOGI("%s", (char *)OBFUSCATE("ImGUI Hooks initialized"));
    return nullptr;
}

void setupMenu(bool ownsGlContext)
{
    if (isInitialized)
        return;

    STARTUP_LOG("Creating ImGui context: %dx%d", glWidth, glHeight);
    auto ctx = ImGui::CreateContext();
    if (!ctx)
    {
        LOGI("%s", (char *)OBFUSCATE("Failed to create context"));
        return;
    }

    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)glWidth, (float)glHeight);
    // io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr;
    // enable docking
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    io.SetClipboardTextFn = SetClipboardText;
    io.GetClipboardTextFn = GetClipboardText;

    // Setup Platform/Renderer backends
    ImGui_ImplAndroid_Init(g_AppWindow);
    bool rendererReady = ImGui_ImplOpenGL3_Init("#version 300 es", ownsGlContext);
    STARTUP_LOG("OpenGL backend initialization: %s", rendererReady ? "success" : "failed");
    if (!rendererReady) {
        ImGui_ImplAndroid_Shutdown();
        ImGui::DestroyContext();
        return;
    }

    // int systemScale = (1.0 / glWidth) * glWidth;
    // ImFontConfig font_cfg;
    // font_cfg.SizePixels = systemScale * 22.0f;
    io.Fonts->AddFontFromMemoryTTF(Roboto_Regular, sizeof(Roboto_Regular), 32.0f, nullptr, io.Fonts->GetGlyphRangesVietnamese());

    // Merge embedded pure-TrueType Japanese subset (Hiragana, Katakana, CJK punct + all menu Kanji)
    {
        static ImVector<ImWchar> jpRanges;
        if (jpRanges.empty()) {
            ImFontGlyphRangesBuilder builder;
            static const ImWchar kKanaPunct[] = {
                0x3000, 0x30FF, // CJK Symbols & Punctuation + Hiragana + Katakana
                0xFF00, 0xFFEF, // Halfwidth & Fullwidth Forms
                0
            };
            builder.AddRanges(kKanaPunct);
            builder.AddText(
                "非表示設定言語文字極小標準大上部中央透明無料再作成地獄扉全仲間解放習得"
                "極限襲来強化保険分解機半減化巨大装備祝福召喚敵追従追加実行選択検索一致"
                "閉保存自動適用復元再起動受取得作直死神祝福発動耐限何枚所持名前通任意"
                "画面情報能力値価値獲得半分自分再読込数倍他静止戦闘行攻撃欲修復中耐久度"
                "消費確率毎総成功率体即座使分入後使用可能無効切替押下有効与付内場態操日本状維足版違除最新"
            );
            builder.BuildRanges(&jpRanges);
        }
        ImFontConfig jpCfg{};
        jpCfg.MergeMode = true;
        jpCfg.PixelSnapH = true;
        jpCfg.FontDataOwnedByAtlas = false;
        io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(JapaneseSubsetFont), sizeof(JapaneseSubsetFont), 32.0f, &jpCfg, jpRanges.Data);
    }

    if (access("/data/local/tmp/libTool/NotoSansSC-Regular.ttf", R_OK) == 0) {
        ImFontConfig mergeCfg{};
        mergeCfg.MergeMode = true;
        mergeCfg.PixelSnapH = true;
        io.Fonts->AddFontFromFileTTF("/data/local/tmp/libTool/NotoSansSC-Regular.ttf", 32.0f, &mergeCfg,
                                     io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    }

    ImGui::GetStyle().ScaleAllSizes(2);
    ImGuiStyle &style = ImGui::GetStyle();
    style.ScrollbarSize *= 2.5f;
    style.WindowTitleAlign = ImVec2(0.5f, 0.5f);

    if (onInitAddr)
        onInitAddr();

    isInitialized = true;
    LOGI("setup done.");
}

void handleInputEvent(int action, float x, float y)
{
    if (!isInitialized)
        return;

    ImGuiIO &io = ImGui::GetIO();

    // Smooth scrolling and touch handling
    ImVec2 currentScreenSize = io.DisplaySize;
    float scaleX = currentScreenSize.x / initialScreenSize.x;
    float scaleY = currentScreenSize.y / initialScreenSize.y;
    float scaledX = x * scaleX;
    float scaledY = y * scaleY;

    // action == 0: down, 1: up, 2: move
    if (action == 0) // AMOTION_EVENT_ACTION_DOWN
    {
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(scaledX, scaledY);
        io.AddMouseButtonEvent(0, true);
    }
    else if (action == 1) // AMOTION_EVENT_ACTION_UP
    {
        io.AddMousePosEvent(scaledX, scaledY);
        io.AddMouseButtonEvent(0, false);
    }
    else if (action == 2) // AMOTION_EVENT_ACTION_MOVE
    {
        io.AddMousePosEvent(scaledX, scaledY);
    }
}
void internalDrawMenu(int width, int height)
{
    if (!isInitialized)
        return;

    // A scan may stop the managed world. Reuse the complete previous frame while
    // it owns the gate: skipping popup submissions inside a NEW frame dismisses
    // class/object inspectors. Hold the recursive gate through frame creation.
    std::unique_lock<std::recursive_mutex> runtimeFrame(Il2cpp::RenderRuntimeMutex(), std::try_to_lock);
    if (runtimeFrame.owns_lock()) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplAndroid_NewFrame(width, height);
        ImGui::NewFrame();
        if (SurfaceOverlayActive()) SurfaceOverlay::UpdatePointerGestures();

        ImGui::SetNextWindowSize(ImVec2((float)width / 2, (float)height / 2), ImGuiCond_Once);
        menuAddress();

        ImGui::Render();
    }

    if (needClear)
    {
        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    if (ImGui::GetDrawData()) ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    static bool firstDraw = true;
    if (firstDraw) { STARTUP_LOG("First ImGui draw submitted"); firstDraw = false; }
}

EGLBoolean swapbuffers_hook(EGLDisplay dpy, EGLSurface surf)
{
    static bool firstSwap = true;
    if (firstSwap) { STARTUP_LOG("First hooked EGL frame"); firstSwap = false; }
    EGLint w, h;
    eglQuerySurface(dpy, surf, EGL_WIDTH, &w);
    eglQuerySurface(dpy, surf, EGL_HEIGHT, &h);
    glWidth = w;
    glHeight = h;
    static bool initialScreenSet = false;
    if (!initialScreenSet)
    {
        initialScreenSize.x = w;
        initialScreenSize.y = h;
        initialScreenSet = true;
    }
    setupMenu();
    internalDrawMenu(w, h);

    return o_swapbuffers(dpy, surf);
}

void setOverlaySize(int width, int height) {
    glWidth = width;
    glHeight = height;
    if (initialScreenSize.x <= 0 || initialScreenSize.y <= 0)
        initialScreenSize = ImVec2((float)width, (float)height);
}
