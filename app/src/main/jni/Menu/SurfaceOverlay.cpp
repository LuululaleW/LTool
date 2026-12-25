#include "SurfaceOverlay.h"
#include "Tool/ReferenceFeatures.h"
#include "Tool/Core/Internal.h"
#include "Tool/Keyboard.h"
#include <fstream>
#include "ImGui.h"
#include "Includes/StartupLog.h"
#include "Il2cpp/Il2cpp.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/backends/imgui_impl_android.h"
#include "imgui/backends/imgui_impl_opengl3.h"
#include "generated/overlay_dex.hpp"
#include <GLES3/gl3.h>
#include "Dobby/include/dobby.h"
#include <android/input.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <deque>
#include <dlfcn.h>
#include <mutex>
#include <thread>
#include <vector>
#include <string>

static std::atomic<bool> overlayActive{false};
bool SurfaceOverlayActive() { return overlayActive.load(std::memory_order_acquire); }
namespace SurfaceOverlay {
namespace { void log(const std::string &message) { STARTUP_LOG("%s", message.c_str()); } }
namespace {
std::mutex renderMutex, hitMutex, inputMutex;
struct Rect {
  float x, y, w, h;
};
struct InputEvent {
  enum class Kind { Touch, Motion };
  Kind kind = Kind::Touch;
  int action = 0;
  int toolType = 0;
  int buttonState = 0;
  float x = 0.f;
  float y = 0.f;
  float hScroll = 0.f;
  float vScroll = 0.f;
};
std::vector<Rect> frameRects, publishedRects;
std::deque<InputEvent> pendingInputs;
bool backendReady = false, firstFrame = true;
bool menuReady = false;
std::atomic<bool> captureAll{false};

jclass overlayClass = nullptr;
JavaVM *editorVm = nullptr;
std::atomic<bool> activityBridgeReady{false};
std::chrono::steady_clock::time_point previous;

bool okay(JNIEnv *e, const char *stage) {
  if (!e->ExceptionCheck())
    return true;
  log(std::string("SurfaceView JNI failure: ") + stage);
  e->ExceptionDescribe();
  e->ExceptionClear();
  return false;
}

// JNI lookup avoids Java reflection restrictions on the activity registry.
jobject currentActivity(JNIEnv *e, jclass threadClass) {
#define PTR(x)                                                                                     \
  if (!okay(e, #x) || !(x))                                                                        \
  return nullptr
  jmethodID current =
      e->GetStaticMethodID(threadClass, "currentActivityThread", "()Landroid/app/ActivityThread;");
  PTR(current);
  jobject thread = e->CallStaticObjectMethod(threadClass, current);
  PTR(thread);
  jfieldID registry = e->GetFieldID(threadClass, "mActivities", "Landroid/util/ArrayMap;");
  PTR(registry);
  jobject map = e->GetObjectField(thread, registry);
  PTR(map);
  jclass mapClass = e->FindClass("java/util/Map");
  PTR(mapClass);
  jclass collectionClass = e->FindClass("java/util/Collection");
  PTR(collectionClass);
  jclass iteratorClass = e->FindClass("java/util/Iterator");
  PTR(iteratorClass);
  jmethodID valuesMethod = e->GetMethodID(mapClass, "values", "()Ljava/util/Collection;");
  PTR(valuesMethod);
  jmethodID iteratorMethod = e->GetMethodID(collectionClass, "iterator", "()Ljava/util/Iterator;");
  PTR(iteratorMethod);
  jmethodID hasNext = e->GetMethodID(iteratorClass, "hasNext", "()Z");
  PTR(hasNext);
  jmethodID next = e->GetMethodID(iteratorClass, "next", "()Ljava/lang/Object;");
  PTR(next);
  jobject values = e->CallObjectMethod(map, valuesMethod);
  PTR(values);
  jobject iterator = e->CallObjectMethod(values, iteratorMethod);
  PTR(iterator);
  for (unsigned i = 0; i < 64; ++i) {
    jboolean more = e->CallBooleanMethod(iterator, hasNext);
    if (!okay(e, "hasNext") || !more)
      break;
    jobject record = e->CallObjectMethod(iterator, next);
    PTR(record);
    jclass recordClass = e->GetObjectClass(record);
    PTR(recordClass);
    jfieldID activityField = e->GetFieldID(recordClass, "activity", "Landroid/app/Activity;");
    PTR(activityField);
    jfieldID pausedField = e->GetFieldID(recordClass, "paused", "Z");
    PTR(pausedField);
    bool paused = e->GetBooleanField(record, pausedField);
    if (!okay(e, "paused"))
      return nullptr;
    jobject activity = e->GetObjectField(record, activityField);
    if (!okay(e, "activity"))
      return nullptr;
    if (!paused && activity)
      return activity;
    if (activity)
      e->DeleteLocalRef(activity);
    e->DeleteLocalRef(recordClass);
    e->DeleteLocalRef(record);
  }
#undef PTR
  return nullptr;
}

void nativeCreate(JNIEnv *, jclass) {
  std::lock_guard<std::mutex> lock(renderMutex);
  if (ImGui::GetCurrentContext()) {
    ImGui_ImplOpenGL3_Shutdown();
    backendReady = ImGui_ImplOpenGL3_Init("#version 300 es", true);
  } else {
    // Setup waits for the first frame, when nonzero surface dimensions exist.
    backendReady = true;
  }
  previous = std::chrono::steady_clock::now();
  firstFrame = true;
  { std::lock_guard<std::mutex> hit(hitMutex); publishedRects.clear(); }
  { std::lock_guard<std::mutex> input(inputMutex); pendingInputs.clear(); }
  log("SurfaceView: GL context ready");
}
void nativeTouch(JNIEnv *, jclass, jint action, jfloat x, jfloat y) {
  std::lock_guard<std::mutex> lock(inputMutex);
  if (pendingInputs.size() >= 512)
    pendingInputs.clear();
  InputEvent ev{};
  ev.kind = InputEvent::Kind::Touch;
  ev.action = action;
  ev.x = x;
  ev.y = y;
  pendingInputs.push_back(std::move(ev));
}
void nativeMotion(JNIEnv *, jclass, jint action, jint toolType, jfloat x, jfloat y,
                  jint buttonState, jfloat hScroll, jfloat vScroll) {
  std::lock_guard<std::mutex> lock(inputMutex);
  if (pendingInputs.size() >= 512)
    pendingInputs.clear();
  InputEvent ev{};
  ev.kind = InputEvent::Kind::Motion;
  ev.action = action;
  ev.toolType = toolType;
  ev.x = x;
  ev.y = y;
  ev.buttonState = buttonState;
  ev.hScroll = hScroll;
  ev.vScroll = vScroll;
  pendingInputs.push_back(std::move(ev));
}
void nativeText(JNIEnv *env, jclass, jlong request, jbyteArray chars, jint status) {
  std::string text;
  if (chars) {
    text.resize(env->GetArrayLength(chars));
    if (!text.empty()) env->GetByteArrayRegion(chars, 0, text.size(), reinterpret_cast<jbyte *>(text.data()));
    if (!okay(env, "nativeText")) return;
  }
  Keyboard::PostEditorEvent(request, std::move(text), status);
}
jboolean nativeMenuOpen(JNIEnv *, jclass) {
  return ReferenceUI::menuOpen ? JNI_TRUE : JNI_FALSE;
}
jboolean nativeHit(JNIEnv *, jclass, jfloat x, jfloat y) {
  if (captureAll.load()) return JNI_TRUE;
  std::lock_guard<std::mutex> lock(hitMutex);
  for (const auto &r : publishedRects)
    if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h)
      return JNI_TRUE;
  return JNI_FALSE;
}
namespace {
using AInputQueueGetEventFn = int32_t (*)(AInputQueue *, AInputEvent **);
AInputQueueGetEventFn gOrigAInputQueueGetEvent = nullptr;
std::atomic<bool> gNativeInputHookInstalled{false};
std::mutex gNativeInputMtx;
bool gNativeInputCaptured = false;
int32_t gNativeCapturedPointerId = -1;

bool HitTestOverlayPoint(float x, float y) {
  if (captureAll.load(std::memory_order_acquire))
    return true;
  std::lock_guard<std::mutex> lock(hitMutex);
  for (const auto &r : publishedRects) {
    if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h)
      return true;
  }
  return false;
}

int32_t HookedAInputQueueGetEvent(AInputQueue *queue, AInputEvent **outEvent) {
  while (true) {
    int32_t rc = gOrigAInputQueueGetEvent ? gOrigAInputQueueGetEvent(queue, outEvent) : -1;
    if (rc < 0 || !outEvent || !*outEvent || !SurfaceOverlayActive())
      return rc;

    AInputEvent *ev = *outEvent;
    if (AInputEvent_getType(ev) != AINPUT_EVENT_TYPE_MOTION)
      return rc;

    std::lock_guard<std::mutex> capLock(gNativeInputMtx);
    const int32_t rawAction = AMotionEvent_getAction(ev);
    const int32_t masked = rawAction & AMOTION_EVENT_ACTION_MASK;
    const size_t ptrIdx = static_cast<size_t>((rawAction & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                                              AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    const size_t ptrCount = AMotionEvent_getPointerCount(ev);
    if (ptrCount == 0 || ptrIdx >= ptrCount)
      return rc;

    const int32_t toolType = AMotionEvent_getToolType(ev, ptrIdx);
    const int32_t buttonState = AMotionEvent_getButtonState(ev);
    const float x = AMotionEvent_getX(ev, ptrIdx);
    const float y = AMotionEvent_getY(ev, ptrIdx);

    if (masked == AMOTION_EVENT_ACTION_SCROLL) {
      if (HitTestOverlayPoint(x, y) || ReferenceUI::menuOpen) {
        const float hScroll = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HSCROLL, ptrIdx);
        const float vScroll = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_VSCROLL, ptrIdx);
        nativeMotion(nullptr, nullptr, masked, toolType, x, y, buttonState, hScroll, vScroll);
        AInputQueue_finishEvent(queue, ev, 1);
        *outEvent = nullptr;
        continue;
      }
      return rc;
    }

    if (masked == AMOTION_EVENT_ACTION_HOVER_MOVE || masked == AMOTION_EVENT_ACTION_HOVER_ENTER) {
      if (HitTestOverlayPoint(x, y)) {
        nativeMotion(nullptr, nullptr, masked, toolType, x, y, buttonState, 0.f, 0.f);
        AInputQueue_finishEvent(queue, ev, 1);
        *outEvent = nullptr;
        continue;
      }
      return rc;
    }

    if (masked == AMOTION_EVENT_ACTION_DOWN) {
      gNativeInputCaptured = HitTestOverlayPoint(x, y);
      gNativeCapturedPointerId = gNativeInputCaptured ? AMotionEvent_getPointerId(ev, 0) : -1;
      if (gNativeInputCaptured) {
        if (toolType == AMOTION_EVENT_TOOL_TYPE_MOUSE)
          nativeMotion(nullptr, nullptr, masked, toolType, x, y, buttonState, 0.f, 0.f);
        else
          nativeTouch(nullptr, nullptr, 0, x, y);
        AInputQueue_finishEvent(queue, ev, 1);
        *outEvent = nullptr;
        continue;
      }
      return rc;
    }

    if (!gNativeInputCaptured)
      return rc;

    int32_t activeIdx = -1;
    for (size_t i = 0; i < ptrCount; ++i) {
      if (AMotionEvent_getPointerId(ev, i) == gNativeCapturedPointerId) {
        activeIdx = static_cast<int32_t>(i);
        break;
      }
    }

    if (masked == AMOTION_EVENT_ACTION_CANCEL || activeIdx < 0) {
      if (toolType == AMOTION_EVENT_TOOL_TYPE_MOUSE)
        nativeMotion(nullptr, nullptr, AMOTION_EVENT_ACTION_CANCEL, toolType, 0.f, 0.f, 0, 0.f, 0.f);
      else
        nativeTouch(nullptr, nullptr, 3, 0.f, 0.f);
      gNativeInputCaptured = false;
      gNativeCapturedPointerId = -1;
      AInputQueue_finishEvent(queue, ev, 1);
      *outEvent = nullptr;
      continue;
    }

    const float ax = AMotionEvent_getX(ev, static_cast<size_t>(activeIdx));
    const float ay = AMotionEvent_getY(ev, static_cast<size_t>(activeIdx));
    const int32_t atool = AMotionEvent_getToolType(ev, static_cast<size_t>(activeIdx));

    if (masked == AMOTION_EVENT_ACTION_MOVE) {
      if (atool == AMOTION_EVENT_TOOL_TYPE_MOUSE)
        nativeMotion(nullptr, nullptr, masked, atool, ax, ay, buttonState, 0.f, 0.f);
      else
        nativeTouch(nullptr, nullptr, 2, ax, ay);
    } else if (masked == AMOTION_EVENT_ACTION_UP ||
               (masked == AMOTION_EVENT_ACTION_POINTER_UP &&
                AMotionEvent_getPointerId(ev, ptrIdx) == gNativeCapturedPointerId)) {
      if (atool == AMOTION_EVENT_TOOL_TYPE_MOUSE)
        nativeMotion(nullptr, nullptr, AMOTION_EVENT_ACTION_UP, atool, ax, ay, buttonState, 0.f, 0.f);
      else
        nativeTouch(nullptr, nullptr, 1, ax, ay);
      gNativeInputCaptured = false;
      gNativeCapturedPointerId = -1;
    }
    AInputQueue_finishEvent(queue, ev, 1);
    *outEvent = nullptr;
  }
}

void InstallNativeInputHook() {
  bool expected = false;
  if (!gNativeInputHookInstalled.compare_exchange_strong(expected, true))
    return;
  void *sym = nullptr;
  void *h = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD);
  if (h) {
    sym = dlsym(h, "AInputQueue_getEvent");
    dlclose(h);
  }
  if (!sym)
    sym = dlsym(RTLD_DEFAULT, "AInputQueue_getEvent");
  if (!sym)
    sym = DobbySymbolResolver("libandroid.so", "AInputQueue_getEvent");
  if (!sym) {
    log("SurfaceOverlay: AInputQueue_getEvent symbol unavailable");
    return;
  }
  void *orig = nullptr;
  int rc = DobbyHook(sym, reinterpret_cast<void *>(HookedAInputQueueGetEvent), &orig);
  gOrigAInputQueueGetEvent = reinterpret_cast<AInputQueueGetEventFn>(orig);
  STARTUP_LOG("SurfaceOverlay: AInputQueue_getEvent hook rc=%d sym=%p", rc, sym);
}
} // namespace
void nativeFrame(JNIEnv *, jclass, jint width, jint height, jint editorTop) {
  std::lock_guard<std::mutex> lock(renderMutex);
  if (!backendReady || width <= 0 || height <= 0)
    return;
  glViewport(0, 0, width, height);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  auto now = std::chrono::steady_clock::now();
  setOverlaySize(width, height);
  if (!menuReady) {
    setupMenu(true);
    menuReady = ImGui::GetCurrentContext() != nullptr;
    if (!menuReady) return;
  }
  auto &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
  io.DeltaTime = std::clamp(std::chrono::duration<float>(now - previous).count(), .001f, .1f);
  previous = now;
  std::deque<InputEvent> events;
  {
    std::lock_guard<std::mutex> input(inputMutex);
    events.swap(pendingInputs);
  }
  static float lastPtrX = -1.f, lastPtrY = -1.f;
  for (const auto &ev : events) {
    switch (ev.kind) {
    case InputEvent::Kind::Touch:
      io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
      io.AddMousePosEvent(ev.x, ev.y);
      lastPtrX = ev.x;
      lastPtrY = ev.y;
      if (ev.action == 0)
        io.AddMouseButtonEvent(0, true);
      else if (ev.action == 1 || ev.action == 3)
        io.AddMouseButtonEvent(0, false);
      break;
    case InputEvent::Kind::Motion:
      if (ev.toolType == 2 || ev.toolType == 4)
        io.AddMouseSourceEvent(ImGuiMouseSource_Pen);
      else if (ev.toolType == 3 || ev.action == 8 || ev.action == 7 || ev.action == 9 || ev.action == 10)
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
      else
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);

      switch (ev.action) {
      case 0: // ACTION_DOWN
        io.AddMousePosEvent(ev.x, ev.y);
        lastPtrX = ev.x;
        lastPtrY = ev.y;
        if (ev.toolType == 3) {
          bool any = (ev.buttonState & 7) != 0;
          io.AddMouseButtonEvent(0, any ? ((ev.buttonState & 1) != 0) : true);
          io.AddMouseButtonEvent(1, (ev.buttonState & 2) != 0);
          io.AddMouseButtonEvent(2, (ev.buttonState & 4) != 0);
        } else {
          io.AddMouseButtonEvent(0, true);
        }
        break;
      case 1: // ACTION_UP
      case 3: // ACTION_CANCEL
        io.AddMousePosEvent(ev.x, ev.y);
        lastPtrX = ev.x;
        lastPtrY = ev.y;
        io.AddMouseButtonEvent(0, false);
        if (ev.toolType == 3) {
          io.AddMouseButtonEvent(1, false);
          io.AddMouseButtonEvent(2, false);
        }
        break;
      case 2: // ACTION_MOVE
      case 7: // ACTION_HOVER_MOVE
      case 9: // ACTION_HOVER_ENTER
        io.AddMousePosEvent(ev.x, ev.y);
        lastPtrX = ev.x;
        lastPtrY = ev.y;
        break;
      case 10: // ACTION_HOVER_EXIT
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        break;
      case 11: // ACTION_BUTTON_PRESS
      case 12: // ACTION_BUTTON_RELEASE
        io.AddMousePosEvent(ev.x, ev.y);
        lastPtrX = ev.x;
        lastPtrY = ev.y;
        io.AddMouseButtonEvent(0, (ev.buttonState & 1) != 0);
        io.AddMouseButtonEvent(1, (ev.buttonState & 2) != 0);
        io.AddMouseButtonEvent(2, (ev.buttonState & 4) != 0);
        break;
      case 8: // ACTION_SCROLL
        if ((ev.x > 0.f || ev.y > 0.f) && (ev.x != lastPtrX || ev.y != lastPtrY)) {
          io.AddMousePosEvent(ev.x, ev.y);
          lastPtrX = ev.x;
          lastPtrY = ev.y;
        }
        io.AddMouseWheelEvent(ev.hScroll, ev.vScroll);
        break;
      default:
        break;
      }
      break;
    }
  }
  internalDrawMenu(width, height);
  if (editorTop >= 0 && editorTop < height) {
    // This SurfaceView is above the Android view hierarchy. Leave the editor area transparent.
    GLint oldScissor[4];
    glGetIntegerv(GL_SCISSOR_BOX, oldScissor);
    const bool wasScissored = glIsEnabled(GL_SCISSOR_TEST);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, width, height - editorTop);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(oldScissor[0], oldScissor[1], oldScissor[2], oldScissor[3]);
    if (!wasScissored) glDisable(GL_SCISSOR_TEST);
  }
  captureAll = !ReferenceUI::passthrough.load() && ReferenceUI::menuOpen;
  frameRects.clear();
  // Publish all active windows, including popups and detached tool windows.
  auto *context = ImGui::GetCurrentContext();
  for (auto *window : context->Windows) {
    if (!window->WasActive || window->Hidden ||
        (window->Flags & ImGuiWindowFlags_NoMouseInputs)) continue;
    auto p = window->Pos, size = window->Size;
    frameRects.push_back({p.x, p.y, size.x, size.y});
  }
  { std::lock_guard<std::mutex> hit(hitMutex); publishedRects = frameRects; }
  if (firstFrame) {
    firstFrame = false;
    log("SurfaceView: first ImGui frame submitted");
  }
  std::this_thread::sleep_until(now + std::chrono::microseconds(1000000 / std::clamp(ReferenceUI::maxFps.load(), 15, 120)));
}
} // namespace
void UpdatePointerGestures() {
  // Nox may translate the host wheel into a one-finger swipe. ImGui handles
  // wheel events, but needs an explicit pan gesture for touch/mouse dragging.
  static ImGuiID scrollWindow = 0;
  static ImVec2 start, last;
  static bool panning = false;
  auto &g = *ImGui::GetCurrentContext();
  auto &io = g.IO;
  if (io.MouseClicked[0]) {
    scrollWindow = 0;
    panning = false;
    start = last = io.MousePos;
    auto *w = g.HoveredWindow;
    if (w && w->InnerRect.Contains(start)) {
      for (; w; w = w->ParentWindow) {
        if (!(w->Flags & ImGuiWindowFlags_NoScrollWithMouse) &&
            (w->ScrollMax.y > 0.f || w->ScrollMax.x > 0.f)) {
          scrollWindow = w->ID;
          break;
        }
      }
    }
  }
  auto *w = scrollWindow ? ImGui::FindWindowByID(scrollWindow) : nullptr;
  if (!w || !w->WasActive || (!io.MouseDown[0] && !io.MouseReleased[0])) {
    scrollWindow = 0;
    panning = false;
    return;
  }
  // Keep text selection, sliders, scrollbars, window moves and real drag/drop.
  const bool windowBackground = g.ActiveIdWindow &&
      (g.ActiveId == g.ActiveIdWindow->MoveId || g.ActiveId == g.ActiveIdWindow->RootWindow->MoveId);
  if (!panning && (g.DragDropActive ||
      (g.ActiveId && (g.ActiveId == g.InputTextState.ID || (g.ActiveIdUsingNavDirMask && !windowBackground) ||
       g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) ||
       g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y))))) {
    scrollWindow = 0;
    return;
  }
  const ImVec2 distance(io.MousePos.x - start.x, io.MousePos.y - start.y);
  const float threshold = std::max(io.MouseDragThreshold, ImGui::GetFontSize() * .35f);
  if (!panning && (std::abs(distance.y) > threshold || std::abs(distance.x) > threshold))
    panning = (w->ScrollMax.y > 0.f && std::abs(distance.y) > threshold) ||
              (w->ScrollMax.x > 0.f && std::abs(distance.x) > threshold);
  if (panning) {
    g.MovingWindow = nullptr;
    const ImVec2 delta(io.MousePos.x - last.x, io.MousePos.y - last.y);
    if (w->ScrollMax.y > 0.f)
      ImGui::SetScrollY(w, std::clamp(w->Scroll.y - delta.y, 0.f, w->ScrollMax.y));
    if (w->ScrollMax.x > 0.f && std::abs(distance.x) > std::abs(distance.y))
      ImGui::SetScrollX(w, std::clamp(w->Scroll.x - delta.x, 0.f, w->ScrollMax.x));
    ImGui::ClearActiveID();
    ImGui::SetKeyOwner(ImGuiKey_MouseLeft, ImHashStr("LibToolListPan"), ImGuiInputFlags_LockUntilRelease);
    // Releasing a pan must not click a row, checkbox or method underneath it.
    io.MouseClicked[0] = io.MouseReleased[0] = io.MouseDoubleClicked[0] = false;
  }
  last = io.MousePos;
  if (!io.MouseDown[0]) {
    scrollWindow = 0;
    panning = false;
  }
}
jclass AccountVaultClass() { return overlayClass; }

bool Install(JNIEnv *e) {
  if (e->PushLocalFrame(128) < 0) {
    okay(e, "local frame");
    return false;
  }
  struct Frame {
    JNIEnv *e;
    ~Frame() { e->PopLocalFrame(nullptr); }
  } frame{e};
#define PTR(x)                                                                                     \
  if (!okay(e, #x) || !(x))                                                                        \
  return false
  jclass threadClass = e->FindClass("android/app/ActivityThread");
  PTR(threadClass);
  jmethodID currentApp =
      e->GetStaticMethodID(threadClass, "currentApplication", "()Landroid/app/Application;");
  PTR(currentApp);
  jobject app = e->CallStaticObjectMethod(threadClass, currentApp);
  PTR(app);
  jclass contextClass = e->FindClass("android/content/Context");
  PTR(contextClass);
  jmethodID getLoader = e->GetMethodID(contextClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
  PTR(getLoader);
  jobject parent = e->CallObjectMethod(app, getLoader);
  PTR(parent);
  jclass loaderClass = e->FindClass("dalvik/system/InMemoryDexClassLoader");
  PTR(loaderClass);
  jmethodID ctor =
      e->GetMethodID(loaderClass, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
  PTR(ctor);
  jobject buffer =
      e->NewDirectByteBuffer(const_cast<unsigned char *>(kOverlayDex), sizeof(kOverlayDex));
  PTR(buffer);
  jobject loader = e->NewObject(loaderClass, ctor, buffer, parent);
  PTR(loader);
  jclass classLoader = e->FindClass("java/lang/ClassLoader");
  PTR(classLoader);
  jmethodID loadClass =
      e->GetMethodID(classLoader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
  PTR(loadClass);
  jstring name = e->NewStringUTF("dev.libtool.rewrite.Overlay");
  PTR(name);
  jclass local = static_cast<jclass>(e->CallObjectMethod(loader, loadClass, name));
  PTR(local);
  JNINativeMethod methods[] = {
      {const_cast<char *>("nativeCreate"), const_cast<char *>("()V"),
       reinterpret_cast<void *>(nativeCreate)},
      {const_cast<char *>("nativeFrame"), const_cast<char *>("(III)V"),
       reinterpret_cast<void *>(nativeFrame)},
      {const_cast<char *>("nativeTouch"), const_cast<char *>("(IFF)V"),
       reinterpret_cast<void *>(nativeTouch)},
      {const_cast<char *>("nativeHit"), const_cast<char *>("(FF)Z"),
       reinterpret_cast<void *>(nativeHit)},
      {const_cast<char *>("nativeMotion"), const_cast<char *>("(IIFFIFF)V"),
       reinterpret_cast<void *>(nativeMotion)},
      {const_cast<char *>("nativeText"), const_cast<char *>("(J[BI)V"),
       reinterpret_cast<void *>(nativeText)},
      {const_cast<char *>("nativeMenuOpen"), const_cast<char *>("()Z"),
       reinterpret_cast<void *>(nativeMenuOpen)},
  };
  jint registered = e->RegisterNatives(local, methods, sizeof(methods) / sizeof(methods[0]));
  if (!okay(e, "RegisterNatives") || registered != JNI_OK)
    return false;
  overlayClass = static_cast<jclass>(e->NewGlobalRef(local));
  PTR(overlayClass);
  e->GetJavaVM(&editorVm);
  jmethodID storage = e->GetStaticMethodID(local, "initializeStorage", "(Landroid/app/Application;)V");
  PTR(storage);
  e->CallStaticVoidMethod(local, storage, app);
  if (!okay(e, "initializeStorage")) return false;
  auto directory = Core::PrivateDirectory();
  std::string backend;
  if (!directory.empty()) { std::ifstream file(directory + "/render-backend"); file >> backend; }
  const bool render = backend != "egl";
  jmethodID install =
      e->GetStaticMethodID(local, "install", "(Landroid/app/Application;Landroid/app/Activity;Z)V");
  PTR(install);
  jobject activity = currentActivity(e, threadClass);
  overlayActive.store(render, std::memory_order_release);
  e->CallStaticVoidMethod(local, install, app, activity, static_cast<jboolean>(render));
  if (!okay(e, "Overlay.install")) {
    overlayActive.store(false, std::memory_order_release);
    return false;
  }
#undef PTR
  activityBridgeReady.store(true, std::memory_order_release);
  if (!render) { log("Saved rendering selection: EGL hook"); return false; }
  InstallNativeInputHook();
  log("SurfaceView: attachment queued on Android main thread");
  return true;
}

namespace {
template <typename... Args>
bool CallEditor(const char *name, const char *signature, uint64_t request, const std::string &text, Args... args) {
  if (!overlayClass || !editorVm) return false;
  JNIEnv *env = nullptr;
  if (editorVm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK || !env) return false;
  jmethodID method = env->GetStaticMethodID(overlayClass, name, signature);
  if (!okay(env, name) || !method) return false;
  auto bytes = env->NewByteArray(static_cast<jsize>(text.size()));
  if (!okay(env, name) || !bytes) return false;
  if (!text.empty()) env->SetByteArrayRegion(bytes, 0, text.size(), reinterpret_cast<const jbyte *>(text.data()));
  const auto result = okay(env, name)
      ? env->CallStaticBooleanMethod(overlayClass, method, static_cast<jlong>(request), bytes, args...)
      : JNI_FALSE;
  env->DeleteLocalRef(bytes);
  return okay(env, name) && result == JNI_TRUE;
}
}

namespace {
struct ActivityThreadEnv {
  JNIEnv *env = nullptr;
  bool attached = false;
  ActivityThreadEnv() {
    if (!activityBridgeReady.load(std::memory_order_acquire) || !editorVm) return;
    if (editorVm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) == JNI_EDETACHED)
      attached = editorVm->AttachCurrentThread(&env, nullptr) == JNI_OK;
  }
  ~ActivityThreadEnv() { if (attached) editorVm->DetachCurrentThread(); }
};
}

bool ActivityBridgeReady() { return activityBridgeReady.load(std::memory_order_acquire); }

bool DispatchActivityTouch(float x, float y, float endX, float endY, int durationMs, int moveCount) {
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env) return false;
  const auto method = env->GetStaticMethodID(overlayClass, "dispatchGameTouch", "(FFFFII)Z");
  const auto result = okay(env, "dispatchGameTouch") && method
      ? env->CallStaticBooleanMethod(overlayClass, method, x, y, endX, endY, durationMs, moveCount)
      : JNI_FALSE;
  return okay(env, "dispatchGameTouch") && result == JNI_TRUE;
}

bool DispatchActivityKey(int keyCode) {
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env || !overlayClass) return false;
  const auto method = env->GetStaticMethodID(overlayClass, "dispatchGameKey", "(I)Z");
  const auto result = okay(env, "dispatchGameKey") && method
      ? env->CallStaticBooleanMethod(overlayClass, method, static_cast<jint>(keyCode))
      : JNI_FALSE;
  return okay(env, "dispatchGameKey") && result == JNI_TRUE;
}

bool DispatchPointerEvent(int pointerId, int actionKind, float x, float y) {
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env || !overlayClass) return false;
  const auto method = env->GetStaticMethodID(overlayClass, "dispatchPointerEvent", "(IIFF)Z");
  const auto result = okay(env, "dispatchPointerEvent") && method
      ? env->CallStaticBooleanMethod(overlayClass, method,
                                     static_cast<jint>(pointerId),
                                     static_cast<jint>(actionKind),
                                     static_cast<jfloat>(x),
                                     static_cast<jfloat>(y))
      : JNI_FALSE;
  return okay(env, "dispatchPointerEvent") && result == JNI_TRUE;
}

bool SampleActivityPixels(const std::vector<std::pair<float, float>> &pts,
                          std::vector<uint32_t> &outArgb, int &outW, int &outH, uint32_t &outFrameHash) {
  outArgb.clear();
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env || !overlayClass) return false;
  const auto method = env->GetStaticMethodID(overlayClass, "sampleGamePixels", "([F)[I");
  if (!okay(env, "sampleGamePixels") || !method) return false;
  const jsize coordLen = static_cast<jsize>(pts.size() * 2);
  jfloatArray coordArr = env->NewFloatArray(coordLen);
  if (!coordArr) {
    okay(env, "sampleGamePixels alloc");
    return false;
  }
  if (coordLen > 0) {
    std::vector<jfloat> buf(static_cast<size_t>(coordLen));
    for (size_t i = 0; i < pts.size(); ++i) {
      buf[i * 2] = pts[i].first;
      buf[i * 2 + 1] = pts[i].second;
    }
    env->SetFloatArrayRegion(coordArr, 0, coordLen, buf.data());
  }
  auto res = static_cast<jintArray>(env->CallStaticObjectMethod(overlayClass, method, coordArr));
  env->DeleteLocalRef(coordArr);
  if (!okay(env, "sampleGamePixels") || !res) {
    if (res) env->DeleteLocalRef(res);
    return false;
  }
  const jsize n = env->GetArrayLength(res);
  bool ok = false;
  if (n >= 3) {
    std::vector<jint> tmp(static_cast<size_t>(n));
    env->GetIntArrayRegion(res, 0, n, tmp.data());
    if (okay(env, "sampleGamePixels read")) {
      outW = static_cast<int>(tmp[0]);
      outH = static_cast<int>(tmp[1]);
      outFrameHash = static_cast<uint32_t>(tmp[2]);
      outArgb.resize(static_cast<size_t>(n - 3));
      for (jsize i = 3; i < n; ++i)
        outArgb[static_cast<size_t>(i - 3)] = static_cast<uint32_t>(tmp[i]);
      ok = true;
    }
  }
  env->DeleteLocalRef(res);
  return ok;
}

bool GetActivityViewBounds(int &x, int &y, int &w, int &h) {
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env || !overlayClass) return false;
  const auto method = env->GetStaticMethodID(overlayClass, "getGameViewBounds", "()[I");
  if (!okay(env, "getGameViewBounds") || !method) return false;
  auto res = static_cast<jintArray>(env->CallStaticObjectMethod(overlayClass, method));
  if (!okay(env, "getGameViewBounds") || !res) {
    if (res) env->DeleteLocalRef(res);
    return false;
  }
  bool ok = false;
  if (env->GetArrayLength(res) >= 4) {
    jint tmp[4]{};
    env->GetIntArrayRegion(res, 0, 4, tmp);
    if (okay(env, "getGameViewBounds read")) {
      x = static_cast<int>(tmp[0]);
      y = static_cast<int>(tmp[1]);
      w = static_cast<int>(tmp[2]);
      h = static_cast<int>(tmp[3]);
      ok = (w > 0 && h > 0);
    }
  }
  env->DeleteLocalRef(res);
  return ok;
}

std::string CaptureActivityScreen() {
  ActivityThreadEnv jni;
  auto *env = jni.env;
  if (!env) return {};
  const auto method = env->GetStaticMethodID(overlayClass, "captureGameScreen", "()Ljava/lang/String;");
  if (!okay(env, "captureGameScreen") || !method) return {};
  const auto value = static_cast<jstring>(env->CallStaticObjectMethod(overlayClass, method));
  if (!okay(env, "captureGameScreen") || !value) return {};
  const char *bytes = env->GetStringUTFChars(value, nullptr);
  std::string result;
  if (bytes) {
    result.assign(bytes);
    env->ReleaseStringUTFChars(value, bytes);
  }
  env->DeleteLocalRef(value);
  if (!okay(env, "captureGameScreen")) return {};
  return result;
}

bool ShowTextInput(uint64_t request, const std::string &initial, bool multiline, bool secret) {
  return CallEditor("showTextInput", "(J[BZZ)Z", request, initial,
                    static_cast<jboolean>(multiline), static_cast<jboolean>(secret));
}

bool EditTextInput(uint64_t request, const std::string &text, int action) {
  return CallEditor("editTextInput", "(J[BI)Z", request, text, static_cast<jint>(action));
}

const unsigned char *OverlayDexBytes(size_t &sizeOut) {
  sizeOut = sizeof(kOverlayDex);
  return kOverlayDex;
}
} // namespace SurfaceOverlay
