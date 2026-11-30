
#include "ImGui.h"
#include "Menu/Theme.h"
#include "Menu/AnimatedBg.h"
#include "Tool/DemoMode.h" // WS7: IsDemoMode() — gate full-screen bg (inject vs demo)
#include "KittyMemory/KittyMemory.h"
#include "dobby.h"
#include "Includes/Utils.h"
#include "Includes/obfuscate.h"
#include "Includes/Logger.h"
#include "imgui/imgui.h"
#include "Includes/Roboto-Regular.h"
#include "imgui/backends/imgui_impl_opengl3.h"
#include "imgui/backends/imgui_impl_android.h"
#include <GLES3/gl3.h>
#include <unistd.h>
#include "EGL/egl.h"

using swapbuffers_orig = EGLBoolean (*)(EGLDisplay dpy, EGLSurface surf);
EGLBoolean swapbuffers_hook(EGLDisplay dpy, EGLSurface surf);
swapbuffers_orig o_swapbuffers = nullptr;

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
        needClear = false;
        while (!isLibraryLoaded(OBFUSCATE("libEGL.so")))
        {
            sleep(1);
        }
        auto swapBuffers = ((uintptr_t)DobbySymbolResolver(OBFUSCATE("libEGL.so"), OBFUSCATE("eglSwapBuffers")));
        KittyMemory::ProtectAddr((void *)swapBuffers, sizeof(swapBuffers), PROT_READ | PROT_WRITE | PROT_EXEC);
        DobbyHook((void *)swapBuffers, (void *)swapbuffers_hook, (void **)&o_swapbuffers);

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

void setupMenu()
{
    if (isInitialized)
        return;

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

    // Setup Platform/Renderer backends
    ImGui_ImplAndroid_Init();
    ImGui_ImplOpenGL3_Init("#version 300 es");

    // int systemScale = (1.0 / glWidth) * glWidth;
    // ImFontConfig font_cfg;
    // font_cfg.SizePixels = systemScale * 22.0f;
    // Font size from screen width (REDESIGN §2/§5), not a fixed 40px:
    //   fontPx = clamp(width * 0.045, 28, 44)
    //   720px phone  -> ~32px | 1080px -> ~44px (capped) | tablet/landscape
    //   wide screens also cap at 44px. glWidth is already set by the
    //   caller (swapbuffers_hook / onSurfaceChanged) before setupMenu().
    //   Fallback 40px if the size is not known yet.
    float fontPx = 40.0f;
    if (glWidth > 0)
    {
        fontPx = (float)glWidth * 0.045f;
        if (fontPx < 28.0f)
            fontPx = 28.0f;
        if (fontPx > 44.0f)
            fontPx = 44.0f;
    }
    io.Fonts->AddFontFromMemoryTTF(Roboto_Regular, sizeof(Roboto_Regular), fontPx);

    // Royal Violet is the 1.0-dev default (REDESIGN §4); the saved preset
    // is applied from Main.cpp once the config is loaded.
    Theme::Apply(ImGui::GetStyle(), Theme::Preset::RoyalViolet);
    // Scale style sizes proportionally to the font (fontPx / 40px reference)
    // instead of the old raw ScaleAllSizes(2): the old code stacked a 40px
    // font on top of 2x padding/spacing, which is why the 360px-wide window
    // looked blown up. ApplyTouchSizing below only raises floors.
    ImGui::GetStyle().ScaleAllSizes(fontPx / 40.0f);
    Theme::ApplyTouchSizing(ImGui::GetStyle());

    if (onInitAddr)
        onInitAddr();

    isInitialized = true;
    LOGI("setup done.");
}
void internalDrawMenu(int width, int height)
{
    if (!isInitialized)
        return;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame(width, height);
    ImGui::NewFrame();

    // Animated background (REDESIGN §10, Menu/AnimatedBg.cpp): drawn into
    // the background draw list BEFORE the menu window, so it sits behind
    // everything. The accent comes from the currently applied theme style
    // (ImGuiCol_PlotLines == theme accent in Theme::Apply), so the
    // background always follows the active preset. Pointer repulsion uses
    // the mouse position only while the pointer is down (the Java->native
    // touch bridge feeds io.MousePos / MouseDown — REDESIGN §1 layer B);
    // otherwise particles just drift.
    // The window border colour is updated per frame here because ImGui
    // has no animated border slot (RGB / Pulse / Comet / Gradient styles).
    //
    // BUG P0 (WS7, uji inject game nyata 30 Nov 2026 16:30 WIB):
    // AnimatedBg::Draw() mengisi SELURUH layar dengan gradien opaque
    // (AnimatedBg.cpp: Draw() -> AddRectFilledMultiColor, alpha =
    // bgAlpha default 100 -> 255, opaque) + aurora/plexus — tanpa
    // pandang mode. Di mode inject (EGL hook ke game) frame game ada
    // DI BAWAH (needClear == false, glClear dilewat), tapi rect opaque
    // ini menutupinya seluruhnya: game TIDAK KELIHATAN sama sekali,
    // hanya Plexus ungu + jendela menu kecil di bawah layar (screenshot
    // 1000785075_2_52qc.jpg). Perbaikan: gambar background full-screen
    // HANYA bila (a) Demo::IsDemoMode() — APK standalone tanpa game —
    // DAN (b) needClear — menu jalan di surface sendiri (overlay
    // GLSurfaceView / SurfaceView), bukan hook EGL ke game. Konjungsi
    // (b) menutup celah fallback demo DI DALAM game: on_init() masuk
    // demo bila libil2cpp.so tidak ketemu / Il2cpp::Init() gagal
    // (Main.cpp on_init) — di proses game non-IL2CPP (mis. Mono) itu
    // tetap game nyata yang harus terlihat. Di mode inject (keduanya
    // false) TIDAK ADA draw full-screen: luar jendela transparan,
    // game terlihat; jendela menu tetap punya WindowBg tema sendiri.
    // Animasi background DI DALAM jendela menu digambar dari Main.cpp
    // draw_thread (P0-1 fix round 3): AnimatedBg ke window draw list
    // setelah Begin, terpotong di dalam rect jendela — dari sini rect
    // jendela belum diketahui (baru ada setelah menuAddress() jalan),
    // jadi gate di sini tetap hanya full-screen demo. Border animasi
    // di bawah tetap jalan di kedua mode (bukan background).
    {
        ImGuiIO &io = ImGui::GetIO();
        const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_PlotLines];
        const ImVec2 pointer =
            io.MouseDown[0] ? io.MousePos : ImVec2(-1.0f, -1.0f);
        if (Demo::IsDemoMode() && needClear)
        {
            AnimatedBg::Draw(ImGui::GetBackgroundDrawList(), ImVec2(0.0f, 0.0f),
                             io.DisplaySize, accent, io.DeltaTime, pointer);
        }
        ImGui::GetStyle().Colors[ImGuiCol_Border] = AnimatedBg::BorderColor(
            (float)ImGui::GetTime(), accent,
            Theme::BorderAlphaFor(Theme::CurrentPreset()));
    }

    // Responsive window size (REDESIGN §2/§5) — never width/2 again:
    //   portrait  -> 92% wide x 82% tall
    //   landscape -> 88% wide x 90% tall
    // ImGuiCond_Once: the user can still resize/move afterwards, and
    // Main.cpp (draw_thread) owns the fullscreen / reset sizes.
    const bool landscape = width > height;
    const float winW = (float)width * (landscape ? 0.88f : 0.92f);
    const float winH = (float)height * (landscape ? 0.90f : 0.82f);
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Once);
    menuAddress();

    ImGui::Render();

    if (needClear)
    {
        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

EGLBoolean swapbuffers_hook(EGLDisplay dpy, EGLSurface surf)
{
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
