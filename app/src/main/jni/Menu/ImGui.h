#pragma once
#include <EGL/egl.h>

// How the ImGui menu is rendered. The active mode is chosen at startup:
// EGL hook when the lib is injected into a game process, overlay when the
// lib runs inside its own Java activity (useJava). Changeable in Settings;
// a restart / overlay restart is needed for the new mode to take effect.
enum class RenderMode
{
    EGL_HOOK = 0,               // hook eglSwapBuffers in the host process
    OVERLAY_GLSURFACEVIEW = 1,  // Java overlay, GLSurfaceView (GlViewWrapper)
    SURFACEVIEW_EGL = 2,        // Java overlay, raw SurfaceView + own EGL thread
};
extern RenderMode g_renderMode;

void menuStyle();

// HOOKINPUT(void, Input, void *thiz, void *ex_ab, void *ex_ac)
// {
//     origInput(thiz, ex_ab, ex_ac);
//     ImGui_ImplAndroid_HandleInputEvent((AInputEvent *)thiz);
//     return;
// }

// This menu_addr is used to allow for multiple game support in the future
void *initModMenu(void *menu_addr, void *on_init_addr = nullptr, bool isJni = false);

void setupMenu();

void internalDrawMenu(int width, int height);

EGLBoolean swapbuffers_hook(EGLDisplay dpy, EGLSurface surf);

int getGlWidth();
int getGlHeight();
