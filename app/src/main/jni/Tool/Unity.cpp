#include "Unity.h"
#include "Il2cpp/Il2cpp.h"
#include "Includes/Macros.h"
#include "Includes/obfuscate.h"
#include "imgui/imgui.h"

// this function hook will prevent touch pass through the ImGui window
int (*o_get_touchCount)() = nullptr;
int get_touchCount();
bool (*oInput_GetMouseButton)(int n) = nullptr;
bool Input_GetMouseButton(int n);

static Il2CppClass *Input = nullptr;

extern bool collapsed;
extern bool fullScreen;

bool Input_GetMouseButton(int n)
{
    ImGuiIO &io = ImGui::GetIO();

    ImVec2 size{ImGui::GetFrameHeight() * 2.f, ImGui::GetFrameHeight() * 2.f};
    if (io.WantCaptureMouse && !(collapsed && fullScreen && (io.MousePos.x > size.x && io.MousePos.y > size.y)))
        return false;
    // AUDIT: if the hook never installed (method missing in this Unity
    // version), the original pointer is null — calling it crashed the game
    // on every mouse poll. Fail closed instead.
    if (!oInput_GetMouseButton)
        return false;
    return oInput_GetMouseButton(n);
}
int get_touchCount()
{
    ImGuiIO &io = ImGui::GetIO();

    // AUDIT: same as above — o_get_touchCount is null when HookInput could
    // not resolve UnityEngine.Input.get_touchCount (renamed/moved module
    // in some Unity versions). Never call through a null original.
    if (!o_get_touchCount)
        return 0;
    auto count = o_get_touchCount();
    if (count > 0 && Input)
    {
        // auto mousePresent = Input->invoke_static_method<bool>("get_mousePresent");
        // if (mousePresent)
        // {
        //     LOGD("MOUSE");
        //     io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        // }
        // else
        // {
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        // }
        // HARNESS (30 Nov, fix round 2): invoke_static_method returns a
        // zero-initialised touch when GetTouch is missing — and phase 0
        // IS Began, so a missing method faked a mouse-down at (0, H) on
        // every frame while count > 0. Only read the touch when the
        // method actually resolved.
        if (!Input->getMethod("GetTouch"))
            return count;
        auto touch = Input->invoke_static_method<UnityEngine_Touch>("GetTouch", 0);
        float x = touch.m_Position.x;
        float y = io.DisplaySize.y - touch.m_Position.y;

        if (touch.m_Phase == UnityEngine_TouchPhase::Began)
        {
            io.AddMousePosEvent(x, y);
            io.AddMouseButtonEvent(0, true);
        }
        else if (touch.m_Phase == UnityEngine_TouchPhase::Ended)
        {
            io.AddMousePosEvent(x, y);
            io.AddMouseButtonEvent(0, false);
            io.AddMousePosEvent(-1, -1);
        }
        else if (touch.m_Phase == UnityEngine_TouchPhase::Moved)
        {
            io.AddMousePosEvent(x, y);
        }
    }

    ImVec2 size{ImGui::GetFrameHeight() * 2.f, ImGui::GetFrameHeight() * 2.f};
    if (io.WantCaptureMouse && !(collapsed && fullScreen && (io.MousePos.x > size.x && io.MousePos.y > size.y)))
    {
        return 0;
    }

    return count;
}

namespace Unity
{
    static Il2CppImage *g_Image; // REPLACE_* macro depends on g_Image
    void HookInput()
    {
        // AUDIT: the old code assumed UnityEngine.InputLegacyModule always
        // exists and that get_touchCount / GetMouseButton always resolve.
        // Unity moved UnityEngine.Input between modules across versions
        // (InputLegacyModule in older Unity, CoreModule in newer); a missing
        // assembly made g_Image null, and REPLACE_NAME_ORIG then dereferenced
        // a null MethodInfo inside the macro (methodInfo->methodPointer) and
        // crashed during on_init. Resolve defensively: try the legacy module
        // first, fall back to CoreModule, and only hook methods that exist
        // with a real methodPointer. A game without either module simply
        // gets no input hook (menu still works via overlay touch).
        if (!Il2cpp::IsReady())
        {
            LOGE("Unity::HookInput skipped: il2cpp not ready");
            return;
        }
        g_Image = Il2cpp::GetImage("UnityEngine.InputLegacyModule");
        if (!g_Image)
        {
            LOGW("UnityEngine.InputLegacyModule not found, trying UnityEngine.CoreModule");
            g_Image = Il2cpp::GetImage("UnityEngine.CoreModule");
        }
        if (!g_Image)
        {
            LOGE("Unity::HookInput: no input module found, input hook disabled");
            return;
        }
        auto inputClass = g_Image->getClass("UnityEngine.Input");
        if (!inputClass)
        {
            LOGE("Unity::HookInput: UnityEngine.Input class not found, input hook disabled");
            return;
        }
        Input = inputClass;

        auto touchCountMethod = inputClass->getMethod("get_touchCount");
        if (touchCountMethod && touchCountMethod->methodPointer)
        {
            REPLACE_NAME_METHOD_ORIG(touchCountMethod, get_touchCount, o_get_touchCount);
        }
        else
        {
            LOGE("Unity::HookInput: UnityEngine.Input.get_touchCount not found, touch hook disabled");
        }
        auto mouseButtonMethod = inputClass->getMethod("GetMouseButton");
        if (mouseButtonMethod && mouseButtonMethod->methodPointer)
        {
            REPLACE_NAME_METHOD_ORIG(mouseButtonMethod, Input_GetMouseButton, oInput_GetMouseButton);
        }
        else
        {
            LOGE("Unity::HookInput: UnityEngine.Input.GetMouseButton not found, mouse hook disabled");
        }
    }
} // namespace Unity
