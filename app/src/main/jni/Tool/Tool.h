#pragma once
#include "Il2cpp/il2cpp-class.h"
#include "Includes/circular_buffer.h"
#include "Tool/ClassesTab.h"
#include "imgui/imgui.h"
#include <functional>
#include <set>
#include <memory>

struct HookerTrace
{
    std::string name;
    float time;
    float goneTime;
    int hitCount;
};

struct LinkedMethodArguments
{
    std::vector<std::shared_ptr<Il2CppObject>> values;
    std::vector<bool> valueTypes;
};

struct ChainedMethod
{
    MethodInfo *target = nullptr;
    bool onLeave = false;
    bool passThis = true;
    bool forwardArgs = false;
    Il2CppObject *customThis = nullptr;
    uint64_t callCount = 0;
    std::shared_ptr<Il2CppObject> instanceOwner;
    std::shared_ptr<const LinkedMethodArguments> arguments;
};

struct HookerData
{
    int hitCount = 0;
    float time = 0.f;
    MethodInfo *method = nullptr;
    bool backtracing = false;
    bool silent = false;
    bool captureInstances = true;
    bool captureOnce = false;
    bool stalkArmed = false;
    bool scriptOwned = false;
    std::vector<ChainedMethod> chainedMethods;
    std::vector<std::string> calledBy;
    std::vector<std::string> stalkedCalls;
    CircularBuffer<std::vector<std::string>> backtraced{10};
    static CircularBuffer<HookerTrace> visited;
    static std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> collectSet;
};
namespace Tool
{
    extern std::vector<std::string> dumpPaths;
    extern int selectedPathIdx;
    void InitDumpPaths();
    void ConfigSave();
    void ConfigLoad();
    void ConfigSavePatches();
    void ConfigLoadPatches();
    void ConfigSaveTraces();
    void ConfigLoadTraces();
    void SwitchToToolsTab();
    void DrawExplorerOverlay();
    void Init(Il2CppImage *image, std::vector<Il2CppImage *> images);
    /** Refreshes loaded IL2CPP images and indexes any newly loaded methods. */
    bool SyncImages(bool force = false);
    /** Throttled periodic check picking up assemblies loaded after startup. */
    void PollImages();
    void FilterClasses(const std::string &filter);
    void Draw();
    void Tracer();
    void Hooker();
    void GameObjects();
    void Strings();
    void ClearStringsCache();
    void ApplyPersistentStringOverridesAsync();
    void Dumper();
    bool ToggleHooker(MethodInfo *method, int state = -1, bool silent = false);
    void CalculateSomething();
    ClassesTab &GetFirstTab(); // TODO: maybe just return classesTabs
    ClassesTab &OpenNewTab();
    ClassesTab &OpenNewTabFromClass(Il2CppClass *klass);
    void QueueOpenTabFromClass(Il2CppClass *klass, uint64_t returnTabUid = 0, Il2CppObject *returnObject = nullptr,
                               const std::string &returnLabel = "");
    ClassesTab *FindTabByUid(uint64_t uid);
    /** Snapshot of every open Classes tab; render-thread only. */
    nlohmann::json GetTabs();
    /** Queue a lambda onto the render thread and wait for it; false on timeout/overflow. */
    bool RunUiAction(const std::function<void()> &action, int timeoutMs = 2500);
    /** Drain queued UI actions; called from the render thread each frame. */
    void PumpUiActions();
    std::string GetWindowRect();
    void AddNotification(const std::string &title, const std::string &message, bool success = true,
                         float duration = 3.0f);
    void DrawNotifications();

    struct UpdaterCandidate {
        Il2CppObject *owner = nullptr;
        std::shared_ptr<Il2CppObject> ownerLease;
        Il2CppClass *klass = nullptr;
        MethodInfo *method = nullptr;
        bool takesStringArg = false;
        int score = 0;
        std::string reason;
        std::string label;
    };
    void TriggerUpdaterSearchForObject(Il2CppObject *ownerObj, const std::string &newText);
    void DrawObjectUpdatersPopup();
    /** Formats " (<count> classes)" / " (1 class)" suffix for image selectors. */
    std::string FormatClassCountSuffix(size_t count);
    /** Formats "<imageName> (<count> classes)" preview label for an image. */
    std::string FormatImageWithClassCount(Il2CppImage *image);
    /** Renders a filterable assembly/image combo showing per-image class counts. */
    bool DrawImageSelectorCombo(const char *comboId, const char *previewLabel, ImGuiTextFilter &filter,
                                const std::vector<Il2CppImage *> &images, Il2CppImage *activeImage,
                                bool showSelectionHighlight, int &outIndex, Il2CppImage *&outImage);
} // namespace Tool
