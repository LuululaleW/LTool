// app/src/main/jni/Tool/ScriptEngine.h
#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace ScriptEngine
{
    struct PopupMessage
    {
        std::string title;
        std::string message;
    };

    // Execute script on persistent Lua 5.4 VM (can run on worker thread).
    std::string Run(const std::string &source, bool allowChanges, std::atomic<bool> &cancel);
    // Invoke retained setUpdateCallback(deltaTime) on render thread.
    void TickUpdate(float deltaSeconds);
    void StopUpdate();
    bool HasUpdateCallback();
    void ResetVM();

    std::vector<std::string> GetLogs();
    void ClearLogs();
    void AppendLog(const std::string &line);

    void DrawPopups();

    // Multi-file script management in <private>/scripts
    std::vector<std::string> ListScripts();
    std::string ReadScript(const std::string &stem, std::string &errorOut);
    bool WriteScript(const std::string &stem, const std::string &content, std::string &errorOut);
    bool DeleteScript(const std::string &stem, std::string &errorOut);
    bool RenameScript(const std::string &oldStem, const std::string &newStem, std::string &errorOut);
} // namespace ScriptEngine
