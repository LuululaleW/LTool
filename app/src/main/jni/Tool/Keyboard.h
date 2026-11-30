#pragma once

#include <functional>
#include <string>

struct Il2CppClass;
struct Il2CppObject;

enum TouchScreenKeyboardStatus
{
    Visible = 0,
    Done = 1,
    Canceled = 2,
    LostFocus = 3
};

namespace Keyboard
{
    inline bool check = false;
    // Module state (defined in Keyboard.cpp). Declared here so tests and
    // other callers can drive/reset the keyboard without going through
    // the Unity Open() path.
    extern Il2CppClass *TouchScreenKeyboard;
    extern Il2CppObject *openedKeyboard;
    extern std::function<void(const std::string &)> lastCallback;
    void Init();
    void Open(const std::function<void(const std::string &)> &callback);
    void Open(const char *text, const std::function<void(const std::string &)> &callback);
    void Reset();
    void Update();
    bool IsOpen();
}; // namespace Keyboard
