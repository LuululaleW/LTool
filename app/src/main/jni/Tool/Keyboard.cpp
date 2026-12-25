#include "Keyboard.h"
#include "Il2cpp/Il2cpp.h"
#include "Menu/SurfaceOverlay.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include <algorithm>
#include <array>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject*, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject* (*il2cpp_gchandle_get_target)(Il2CppGCHandle);

namespace Keyboard
{
    Il2CppClass *TouchScreenKeyboard = nullptr;
    Il2CppObject *openedKeyboard = nullptr;
    std::function<void(const std::string &)> lastCallback = nullptr;
    std::string lastText = "";
    bool callbackOnDoneOnly = false;
    Il2CppGCHandle keyboardHandle = 0;

    uint64_t editorSequence = 0;
    uint64_t editorRequest = 0;
    std::string editorInitial;
    std::mutex editorMutex;
    struct EditorEvent {
        uint64_t request = 0;
        std::string text;
        int status = 0;
    };
    EditorEvent editorEvent;
    bool secretEditor = false;
    bool remoteCancelRequested = false;

    std::unordered_map<ImGuiID, std::string> pendingEdits;

    std::string remoteResult;
    bool remoteHasResult = false;

    namespace
    {
    void SyncPendingText(ImGuiID id, char *buf, size_t bufSize, bool &externalApplied)
    {
        auto it = pendingEdits.find(id);
        if (it == pendingEdits.end())
            return;
        snprintf(buf, bufSize, "%s", it->second.c_str());
        pendingEdits.erase(it);
        if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
            GImGui->InputTextDeactivatedState.ID = 0;
        externalApplied = true;
    }

    bool InputTextImpl(const char *label, const char *hint, char *buf, size_t bufSize, const ImVec2 &size,
                       ImGuiInputTextFlags flags, bool multiline, bool onDoneOnly)
    {
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        if (!window || window->SkipItems)
            return false;
        ImGuiID id = window->GetID(label);
        bool externalApplied = false;
        SyncPendingText(id, buf, bufSize, externalApplied);

        std::string preOpenText(buf ? buf : "");
        bool changed = false;
        if (multiline)
            changed = ImGui::InputTextMultiline(label, buf, bufSize, size, flags);
        else if (hint)
            changed = ImGui::InputTextWithHint(label, hint, buf, bufSize, flags);
        else
            changed = ImGui::InputText(label, buf, bufSize, flags);

        if ((flags & ImGuiInputTextFlags_ReadOnly) == 0 && ImGui::IsItemActivated())
        {
            ImGui::ClearActiveID();
            if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
                GImGui->InputTextDeactivatedState.ID = 0;
            if (!IsOpen())
            {
                bool secure = (flags & ImGuiInputTextFlags_Password) != 0;
                Open(preOpenText.c_str(),
                     [id](const std::string &text) { pendingEdits[id] = text; },
                     onDoneOnly, secure, multiline);
            }
        }
        return changed || externalApplied;
    }
    } // namespace

    void Init()
    {
        if (!Il2cpp::IsDumperReady()) {
            TouchScreenKeyboard = nullptr;
            return;
        }
        TouchScreenKeyboard = Il2cpp::FindClass("UnityEngine.TouchScreenKeyboard");
        LOGPTR(TouchScreenKeyboard);
    }

    void Open(const std::function<void(const std::string &)> &callback, bool onDoneOnly)
    {
        Open("", callback, onDoneOnly);
    }
    void Open(const char *text, const std::function<void(const std::string &)> &callback, bool onDoneOnly,
              bool secure, bool multiline)
    {
        Reset();
        const std::string initial = text ? text : "";
        const uint64_t request = ++editorSequence;
        if (SurfaceOverlay::ShowTextInput(request, initial, multiline, secure)) {
            editorRequest = request;
            lastCallback = callback;
            lastText = initial;
            editorInitial = initial;
            callbackOnDoneOnly = onDoneOnly || secure;
            secretEditor = secure;
            return;
        }
        if (SurfaceOverlayActive() || !TouchScreenKeyboard || !il2cpp_gchandle_new ||
            !il2cpp_gchandle_free || !il2cpp_gchandle_get_target) return;
        auto method = Il2cpp::GetClassMethod(TouchScreenKeyboard, "Open", 8);
        if (!method) method = Il2cpp::GetClassMethod(TouchScreenKeyboard, "Open", 7);
        if (!method)
        {
            return;
        }
        int type = 0, limit = 0;
        bool autocorrection = false, multi = multiline && !secure, alert = false;
        void* args[] = {Il2cpp::NewString(text ? text : ""), &type, &autocorrection, &multi, &secure, &alert,
                        Il2cpp::NewString(""), &limit};
        Il2CppException* exception = nullptr;
        openedKeyboard = Il2cpp::RuntimeInvoke(method, nullptr, args, &exception);
        if (exception || !openedKeyboard)
        {
            openedKeyboard = nullptr;
            return;
        }
        keyboardHandle = il2cpp_gchandle_new(openedKeyboard, false);
        if (!keyboardHandle)
        {
            openedKeyboard = nullptr;
            return;
        }
        lastCallback = callback;
        lastText = text ? text : "";
        callbackOnDoneOnly = onDoneOnly;
    }

    void PostEditorEvent(uint64_t request, std::string text, int status)
    {
        std::lock_guard<std::mutex> lock(editorMutex);
        editorEvent = {request, std::move(text), status};
    }

    void Reset()
    {
        // Preserve pending edits for onDoneOnly inputs when the user switches directly
        // to another input field without pressing OK (unless explicitly remote-cancelled).
        if (!remoteCancelRequested && callbackOnDoneOnly && lastCallback && lastText != editorInitial)
        {
            auto cb = std::move(lastCallback);
            auto textToCommit = lastText;
            lastCallback = nullptr;
            cb(textToCommit);
        }
        if (editorRequest) SurfaceOverlay::EditTextInput(editorRequest, {}, 2);
        editorRequest = 0;
        secretEditor = false;
        remoteCancelRequested = false;
        editorInitial.clear();
        lastCallback = nullptr;
        lastText = "";
        callbackOnDoneOnly = false;

        if (openedKeyboard) {
            auto method = Il2cpp::GetClassMethod(TouchScreenKeyboard, "set_active", 1);
            if (method) { bool active=false; void* args[]={&active}; Il2CppException* exception=nullptr;
                Il2cpp::RuntimeInvoke(method, openedKeyboard, args, &exception); }
        }
        if (keyboardHandle) il2cpp_gchandle_free(keyboardHandle);
        keyboardHandle = 0;
        openedKeyboard = nullptr;
    }

    void Update()
    {
        EditorEvent event;
        {
            std::lock_guard<std::mutex> lock(editorMutex);
            event = std::move(editorEvent);
            editorEvent = {};
        }
        if (editorRequest && event.request == editorRequest) {
            const bool changed = lastText != event.text;
            if (event.status == 0) {
                lastText = std::move(event.text);
                if (changed && lastCallback && !callbackOnDoneOnly) lastCallback(lastText);
            } else {
                auto callback = std::move(lastCallback);
                const bool wasRemoteCancel = remoteCancelRequested;
                const bool wasDoneOnly = callbackOnDoneOnly;
                const std::string prevText = lastText;
                auto original = std::move(editorInitial);
                lastCallback = nullptr;
                editorRequest = 0;
                remoteCancelRequested = false;
                Reset();
                if (wasRemoteCancel && event.status == 2) {
                    if (!wasDoneOnly && prevText != original && callback)
                        callback(original);
                } else if (callback) {
                    // Preserve typed text even when the editor is dismissed without tapping OK
                    // (outside tap, Back key, focus change, or activity pause).
                    const bool shouldCommit = (event.status == 1)
                        ? (changed || wasDoneOnly)
                        : (changed || (wasDoneOnly && event.text != original));
                    if (shouldCommit)
                        callback(event.text);
                }
            }
        }

        if (openedKeyboard)
        {
            openedKeyboard = il2cpp_gchandle_get_target(keyboardHandle);
            if (!openedKeyboard) { Reset(); return; }
            static auto get_statusMethod = TouchScreenKeyboard->getMethod("get_status");
            TouchScreenKeyboardStatus status = Canceled;
            {
                if (!get_statusMethod) return Reset();
                Il2CppException* exception = nullptr;
                auto result = Il2cpp::RuntimeInvoke(get_statusMethod, openedKeyboard, nullptr, &exception);
                if (exception || !result)
                {
                    return Reset();
                }
                status = Il2cpp::GetUnboxedValue<TouchScreenKeyboardStatus>(result);
            }

            if (status == Visible || status == Done)
            {
                static auto get_textMethod = TouchScreenKeyboard->getMethod("get_text");
                if (!get_textMethod) return Reset();
                Il2CppException* exception = nullptr;
                auto text = static_cast<Il2CppString*>(Il2cpp::RuntimeInvoke(get_textMethod, openedKeyboard, nullptr, &exception));
                if (exception) return Reset();

                if (!text)
                {
                    return;
                }

                auto currentText = text->to_string();
                if (currentText != lastText)
                {
                    lastText = currentText;
                    if (lastCallback && !callbackOnDoneOnly)
                        lastCallback(currentText);
                }

                if (status == Done)
                {
                    if (lastCallback && callbackOnDoneOnly)
                    {
                        lastCallback(currentText);
                    }
                    Reset();
                    LOGD("Keyboard Done");
                }
            }
            else
            {
                // Preserve typed text when Unity TouchScreenKeyboard closes without Done
                // (e.g., tapping outside or dismissing the soft keyboard).
                if (!remoteCancelRequested && callbackOnDoneOnly && lastCallback && lastText != editorInitial)
                {
                    auto cb = std::move(lastCallback);
                    auto committed = lastText;
                    lastCallback = nullptr;
                    cb(committed);
                }
                Reset();
            }
        }
    }

    bool IsOpen()
    {
        return openedKeyboard != nullptr || editorRequest != 0;
    }

    bool InputText(const char *label, char *buf, size_t bufSize, ImGuiInputTextFlags flags, bool onDoneOnly)
    {
        return InputTextImpl(label, nullptr, buf, bufSize, ImVec2(0, 0), flags, false, onDoneOnly);
    }

    bool InputTextWithHint(const char *label, const char *hint, char *buf, size_t bufSize,
                           ImGuiInputTextFlags flags, bool onDoneOnly)
    {
        return InputTextImpl(label, hint, buf, bufSize, ImVec2(0, 0), flags, false, onDoneOnly);
    }

    bool InputTextMultiline(const char *label, char *buf, size_t bufSize, const ImVec2 &size,
                            ImGuiInputTextFlags flags, bool onDoneOnly)
    {
        return InputTextImpl(label, nullptr, buf, bufSize, size, flags, true, onDoneOnly);
    }

    bool InputString(const char *label, const char *hint, std::string &value, ImGuiInputTextFlags flags, bool onDoneOnly)
    {
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        if (!window || window->SkipItems)
            return false;
        ImGuiID id = window->GetID(label);
        bool externalApplied = false;
        auto it = pendingEdits.find(id);
        if (it != pendingEdits.end())
        {
            value = it->second;
            pendingEdits.erase(it);
            if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
                GImGui->InputTextDeactivatedState.ID = 0;
            externalApplied = true;
        }

        std::array<char, 4096> buf{};
        snprintf(buf.data(), buf.size(), "%s", value.c_str());
        bool changed = hint ? ImGui::InputTextWithHint(label, hint, buf.data(), buf.size(), flags)
                            : ImGui::InputText(label, buf.data(), buf.size(), flags);
        if (changed)
            value = buf.data();
        if ((flags & ImGuiInputTextFlags_ReadOnly) == 0 && ImGui::IsItemActivated())
        {
            ImGui::ClearActiveID();
            if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
                GImGui->InputTextDeactivatedState.ID = 0;
            if (!IsOpen())
            {
                bool secure = (flags & ImGuiInputTextFlags_Password) != 0;
                Open(value.c_str(), [id](const std::string &text) { pendingEdits[id] = text; },
                     onDoneOnly, secure, false);
            }
        }
        return changed || externalApplied;
    }

    bool InputInt(const char *label, int *v, int minVal, int maxVal, bool clampRange)
    {
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        if (!window || window->SkipItems)
            return false;
        ImGuiID id = window->GetID(label);
        bool externalApplied = false;
        auto it = pendingEdits.find(id);
        if (it != pendingEdits.end())
        {
            try
            {
                int parsed = std::stoi(it->second);
                *v = clampRange ? std::clamp(parsed, minVal, maxVal) : parsed;
                externalApplied = true;
            }
            catch (...) {}
            pendingEdits.erase(it);
            if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
                GImGui->InputTextDeactivatedState.ID = 0;
        }
        bool changed = ImGui::InputInt(label, v);
        if (changed && clampRange)
            *v = std::clamp(*v, minVal, maxVal);
        if (ImGui::IsItemActivated())
        {
            ImGui::ClearActiveID();
            if (GImGui && GImGui->InputTextDeactivatedState.ID == id)
                GImGui->InputTextDeactivatedState.ID = 0;
            if (!IsOpen())
            {
                Open(std::to_string(*v).c_str(), [id](const std::string &text) { pendingEdits[id] = text; },
                     true, false, false);
            }
        }
        return changed || externalApplied;
    }

    bool FilterDraw(ImGuiTextFilter &filter, const char *label, float width, const char *hint)
    {
        if (width != 0.0f)
            ImGui::SetNextItemWidth(width);
        bool changed = (hint && hint[0])
                           ? InputTextWithHint(label, hint, filter.InputBuf, sizeof(filter.InputBuf))
                           : InputText(label, filter.InputBuf, sizeof(filter.InputBuf));
        if (changed)
            filter.Build();
        return changed;
    }

    void RemoteOpen(const char *text)
    {
        Open(text, [](const std::string &value) {
            remoteResult = value;
            remoteHasResult = true;
        }, true);
    }

    bool RemoteSetText(const char *text)
    {
        std::string value = text ? text : "";
        if (!RemoteDialogOpen() || value.size() >= 4096 ||
            !SurfaceOverlay::EditTextInput(editorRequest, value, 0)) return false;
        lastText = std::move(value);
        if (lastCallback && !callbackOnDoneOnly) lastCallback(lastText);
        return true;
    }

    bool RemoteAppendText(const char *text)
    {
        if (!text || lastText.size() + strlen(text) >= 4096) return false;
        return RemoteSetText((lastText + text).c_str());
    }

    bool RemoteSubmit()
    {
        return editorRequest && !secretEditor && SurfaceOverlay::EditTextInput(editorRequest, {}, 1);
    }

    bool RemoteCancel()
    {
        if (!editorRequest || secretEditor)
            return false;
        remoteCancelRequested = true;
        if (!SurfaceOverlay::EditTextInput(editorRequest, {}, 2))
        {
            remoteCancelRequested = false;
            return false;
        }
        return true;
    }

    bool RemoteDialogOpen()
    {
        return editorRequest != 0 && !secretEditor;
    }

    std::string RemoteDialogText()
    {
        return RemoteDialogOpen() ? lastText : std::string{};
    }

    std::string RemoteResult()
    {
        return remoteResult;
    }

    bool RemoteHasResult()
    {
        return remoteHasResult;
    }

    void RemoteClearResult()
    {
        remoteResult.clear();
        remoteHasResult = false;
    }
} // namespace Keyboard
