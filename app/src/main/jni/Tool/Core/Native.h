#pragma once
#include "Il2cpp/Il2cpp.h"
#include "Internal.h"

namespace Core::Native
{
std::string Name(Il2CppClass *);
Il2CppClass *Class(const Json &);
Il2CppClass *ClassForInstance(const Json &, Il2CppClass *);
Json Root(Il2CppObject *);
Il2CppObject *Object(const Json &, Il2CppClass *);
Il2CppObject *ObjectById(uint64_t);
MethodInfo *Method(const Json &, int argumentCount = -1, Il2CppClass *klassOverride = nullptr);
bool Read(uintptr_t, void *, size_t);
int Protection(uintptr_t, size_t);
bool Write(uintptr_t, const std::vector<unsigned char> &, int);
std::string Hex(uintptr_t);
Json TypedTool(const std::string &, const Json &);
std::function<Il2CppObject *(void *)> PrepareRedirectCall(MethodInfo *, const Json &);
std::function<void(Il2CppObject *)> FieldWriter(FieldInfo *, const Json &);
struct EncodedFieldWrite {
    std::function<void(Il2CppObject *)> write;
    uint64_t scalarBits = 0;
    std::shared_ptr<Il2CppObject> reference;
};
EncodedFieldWrite PrepareFieldWrite(FieldInfo *, const Json &);
Json FieldValue(FieldInfo *, Il2CppObject *);
bool PatchableField(FieldInfo *);
std::string ObjectLabel(Il2CppObject *, Il2CppClass *);
Json FindObjects(const Json &);
Json DumpObjects(const Json &);
} // namespace Core::Native
namespace Core
{
Json DiscoveryTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
Json TraceTool(const std::string &, const Json &, bool manualOverride = false);
bool CanAdaptCoroutineRedirect(MethodInfo *);
Json GraphTool(const std::string &, const Json &, std::atomic<bool> &);
Json HuntTool(const Json &, std::atomic<bool> &);
Json DeepInspectTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool IsDeepInspectTool(const std::string &);
Json MemoryTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool IsMemoryTool(const std::string &);
void TickMemoryLocks();
Json NativeBinTool(const std::string &, const Json &, std::atomic<bool> &);
bool IsNativeBinTool(const std::string &);
Json NetworkTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool IsNetworkTool(const std::string &);
Json UiLuaTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool IsUiLuaTool(const std::string &);
void DrawUiLuaOverlay();
void TickUiLuaEspOnMain();
void DrawUiLuaEspOverlay();
Json PlanTool(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool IsPlanTool(const std::string &);
Json UiControlTool(const std::string &, const Json &);
bool IsUiControlTool(const std::string &);
Json StringsTool(const std::string &, const Json &);
bool IsStringsTool(const std::string &);
Json ScreenTool(const std::string &, const Json &);
bool IsScreenTool(const std::string &);
struct ScreenUiItem {
    std::shared_ptr<Il2CppObject> component;
    std::shared_ptr<Il2CppObject> gameObject;
    std::string kind;       // "text", "image", "button", "toggle", "input", "scroll", "scrollbar", "slider", "dropdown"
    std::string className;
    std::string goName;
    std::string path;
    std::string text;
    std::string spriteName;
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    float cx = 0.f, cy = 0.f;
    float screenW = 1920.f, screenH = 1080.f;
    bool active = true;
    bool interactable = true;
    bool isOn = false;
    float value = 0.f;
    float size = 0.f;
    bool clipped = false;
};
std::vector<ScreenUiItem> ScanScreenItems(bool includeImages, bool includeText, bool includeControls,
                                          bool includeHidden, size_t maxScan = 1024);
void ClearTurnEvidence();
void RecordTurnInspect(const std::string &cls);
std::string CheckTurnSafety(const std::string &toolName, const Json &args, const Config &cfg);
void NoteTurnMutation(const std::string &toolName, const Json &args, const Json &result);
bool HasTurnMutation();
void SetGraphRename(uintptr_t address, const std::string &alias);
std::string GetGraphRename(uintptr_t address);
Json AdvancedSchemas();
bool AdvancedTool(const std::string &);
} // namespace Core
namespace Core::CodeIntel
{
void DrawAssemblyActions(MethodInfo *method);
} // namespace Core::CodeIntel
