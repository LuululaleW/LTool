#pragma once

#include "imgui/imgui.h"
#include <functional>
#include <cstdint>
#include <string>

enum TouchScreenKeyboardStatus
{
    Visible = 0,
    Done = 1,
    Canceled = 2,
    LostFocus = 3
};

namespace Keyboard
{
    void Init();
    void Open(const std::function<void(const std::string &)> &callback, bool onDoneOnly = false);
    void Open(const char *text, const std::function<void(const std::string &)> &callback, bool onDoneOnly = false,
              bool secure = false, bool multiline = false);
    void Reset();
    void Update();
    void PostEditorEvent(uint64_t request, std::string text, int status);
    bool IsOpen();

    bool InputText(const char *label, char *buf, size_t bufSize, ImGuiInputTextFlags flags = 0, bool onDoneOnly = false);
    bool InputTextWithHint(const char *label, const char *hint, char *buf, size_t bufSize,
                           ImGuiInputTextFlags flags = 0, bool onDoneOnly = false);
    bool InputTextMultiline(const char *label, char *buf, size_t bufSize, const ImVec2 &size = ImVec2(0, 0),
                            ImGuiInputTextFlags flags = 0, bool onDoneOnly = false);
    bool InputString(const char *label, const char *hint, std::string &value, ImGuiInputTextFlags flags = 0,
                     bool onDoneOnly = false);
    bool InputInt(const char *label, int *v, int minVal = 0, int maxVal = 0, bool clampRange = false);
    bool FilterDraw(ImGuiTextFilter &filter, const char *label = "Filter", float width = 0.0f,
                    const char *hint = "Search...");

    // Remote control of the native Android text editor; render-thread only (route through Tool::RunUiAction).
    void RemoteOpen(const char *text);
    bool RemoteSetText(const char *text);
    bool RemoteAppendText(const char *text);
    bool RemoteSubmit();
    bool RemoteCancel();
    bool RemoteDialogOpen();
    std::string RemoteDialogText();
    std::string RemoteResult();
    bool RemoteHasResult();
    void RemoteClearResult();
} // namespace Keyboard
