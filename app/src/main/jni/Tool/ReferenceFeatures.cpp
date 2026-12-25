#include "WorkspaceUI.h"
#include "ReferenceFeatures.h"
#include "FieldPatches.h"
#include "ScriptEngine.h"
#include "Frida.h"
#include "Tool/Core/Internal.h"
#include "Tool/Core/Native.h"
#include "ClassesTab.h"
#include "NativeEngine.h"
#include "Tool.h"
#include "Util.h"
#include "Keyboard.h"
#include "imgui/imgui.h"
#include <cmath>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <dirent.h>
#include <fstream>
#include <future>
#include <jni.h>
#include <map>
#include <mutex>
#include <set>
#include <unordered_set>
#include <sys/stat.h>
#include <unistd.h>

extern JavaVM *g_vm;
extern std::vector<MethodInfo *> g_Methods;
extern bool (*il2cpp_type_equals)(Il2CppType *, Il2CppType *);
extern bool (*il2cpp_class_is_assignable_from)(Il2CppClass *, Il2CppClass *);
extern std::unordered_map<void *, HookerData> hookerMap;
extern std::mutex hookerMtx;
extern Il2CppImage *(*il2cpp_class_get_image)(Il2CppClass *);
extern const char *(*il2cpp_class_get_name)(Il2CppClass *);
extern Il2CppClass *(*il2cpp_class_get_element_class)(Il2CppClass *);
extern Il2CppClass *(*il2cpp_class_get_parent)(Il2CppClass *);
namespace ReferenceUI {
namespace {
using Core::Json;
struct Work {
    std::future<Json> future;
    std::function<void(const Json &)> finish;
    std::atomic<bool> cancel{false};
    bool active = false;
    std::string status;
};
Work &Job() { static auto *job = new Work; return *job; }
void Start(const std::function<Json(std::atomic<bool> &)> &work,
           const std::function<void(const Json &)> &finish) {
    auto &job = Job();
    bool expected = false;
    if (job.active || !Core::Shared().busy.compare_exchange_strong(expected, true)) {
        Tool::AddNotification("Busy", "Wait for the current AI or tool task.", false, 3);
        return;
    }
    job.cancel = false;
    job.active = true;
    job.status = "Working...";
    job.finish = finish;
    try {
        job.future = std::async(std::launch::async, [work, &job] {
            try {
                if (Il2cpp::IsDumperReady() && !Il2cpp::EnsureAttached())
                    return Json{{"error", "IL2CPP thread attachment failed."}};
                return work(job.cancel);
            } catch (const std::exception &e) { return Json{{"error", e.what()}}; }
              catch (...) { return Json{{"error", "Tool task failed."}}; }
        });
    } catch (...) {
        job.active = false;
        Core::Shared().busy = false;
        Tool::AddNotification("Task", "Could not start worker.", false, 3);
    }
}
void Outcome(const Json &result) {
    Tool::AddNotification(result.contains("error") ? "Action failed" : "Done",
        result.contains("error") ? result["error"].get<std::string>() : result.dump(), !result.contains("error"), 4);
}
void TextInput(const char *label, char *buffer, size_t size, bool multiline = false, ImVec2 area = {}) {
    if (multiline) Keyboard::InputTextMultiline(label, buffer, size, area, ImGuiInputTextFlags_AllowTabInput, true);
    else Keyboard::InputText(label, buffer, size, 0, true);
}
Json MethodArgs(MethodInfo *method) {
    auto klass = method->getClass();
    return {{"class", Core::Native::Name(klass)}, {"image", klass->getImage()->getName()},
            {"method", method->getName()}, {"signature", Il2cpp::GetMethodSignature(method)}};
}
struct Patch { MethodInfo *method; uint64_t id; std::string label; bool frida = false; };
std::map<MethodInfo *, Patch> patches;
std::map<MethodInfo *, uint64_t> hooks;
std::map<MethodInfo *, std::string> hookResults;
std::mutex ownedMutex;
std::set<void *> ownedAddresses;
void SetOwned(MethodInfo *method, bool owned) {
    std::lock_guard<std::mutex> lock(ownedMutex);
    if (owned) ownedAddresses.insert(method->methodPointer);
    else ownedAddresses.erase(method->methodPointer);
}
Core::Config LocalConfig() { Core::Config c; c.tools = true; c.readOnly = false; c.manualActions = true; return c; }
bool NativeConflict(MethodInfo *method) {
    auto address = method->methodPointer;
    for (const auto &entry : ClassesTab::oMap)
        if (entry.first->methodPointer == address && !entry.second.bytes.empty()) return true;
    if (hookerMap.count(address)) return true;
    for (const auto &entry : hooks)
        if (entry.first->methodPointer == address) return true;
    for (const auto &entry : patches)
        if (entry.first->methodPointer == address) return true;
    return false;
}
void ApplyPatch(MethodInfo *method, std::vector<unsigned char> bytes, std::string label) {
    if (!method->methodPointer || NativeConflict(method)) {
        Outcome({{"error", "Restore the active patch or detach the hook first."}}); return;
    }
    auto address = reinterpret_cast<uintptr_t>(method->methodPointer);
    for (auto candidate : g_Methods) {
        auto next = reinterpret_cast<uintptr_t>(candidate->methodPointer);
        if (next > address && next - address < bytes.size()) {
            Outcome({{"error", "Patch would cross the next method entry."}}); return;
        }
    }
    std::string hex;
    const char *digits = "0123456789abcdef";
    for (auto byte : bytes) { hex += digits[byte >> 4]; hex += digits[byte & 15]; }
    Start([address, hex](std::atomic<bool> &cancel) {
        return Core::Execute("patch_memory", {{"address", Core::Native::Hex(address)}, {"hex", hex}}, LocalConfig(), cancel);
    }, [method, label, bytes](const Json &result) {
        if (result.contains("patch_id")) {
            patches[method] = {method, result["patch_id"].get<uint64_t>(), label};
            SetOwned(method, true);
        }
        Outcome(result);
    });
}
bool SameRedirectType(Il2CppType *a, Il2CppType *b) {
    if (!a || !b || a->byref != b->byref) return false;
    if (a == b) return true;
    if (il2cpp_type_equals) return il2cpp_type_equals(a, b);
    return std::strcmp(Il2cpp::GetTypeName(a), Il2cpp::GetTypeName(b)) == 0;
}

bool RedirectReturnCompatible(Il2CppType *expected, Il2CppType *actual) {
    if (SameRedirectType(expected, actual)) return true;
    if (!expected || !actual || expected->byref || actual->byref || !il2cpp_class_is_assignable_from)
        return false;
    auto isReference = [](Il2CppType *type) {
        switch (type->type) {
            case IL2CPP_TYPE_CLASS:
            case IL2CPP_TYPE_GENERICINST:
            case IL2CPP_TYPE_OBJECT:
            case IL2CPP_TYPE_STRING:
            case IL2CPP_TYPE_SZARRAY:
            case IL2CPP_TYPE_ARRAY:
                return true;
            default:
                return false;
        }
    };
    if (!isReference(expected) || !isReference(actual)) return false;
    auto *expectedClass = Il2cpp::GetClassFromType(expected);
    auto *actualClass = Il2cpp::GetClassFromType(actual);
    return expectedClass && actualClass && !Il2cpp::GetClassIsValueType(expectedClass) &&
           !Il2cpp::GetClassIsValueType(actualClass) && il2cpp_class_is_assignable_from(expectedClass, actualClass);
}

bool RedirectCompatible(MethodInfo *method, MethodInfo *target) {
    if (!target || !target->methodPointer || target->methodPointer == method->methodPointer) return false;
    if (Il2cpp::GetIsMethodStatic(method) != Il2cpp::GetIsMethodStatic(target)) return false;
    const auto count = Il2cpp::GetMethodParamCount(method);
    if (count != Il2cpp::GetMethodParamCount(target)) return false;
    if (Il2cpp::GetIsMethodGeneric(method) || Il2cpp::GetIsMethodGeneric(target) ||
        Il2cpp::GetIsMethodInflated(method) || Il2cpp::GetIsMethodInflated(target)) return false;
    if (!RedirectReturnCompatible(Il2cpp::GetMethodReturnType(method), Il2cpp::GetMethodReturnType(target)))
        return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!SameRedirectType(Il2cpp::GetMethodParam(method, i), Il2cpp::GetMethodParam(target, i))) return false;
    return true;
}
void ApplyRedirect(MethodInfo *method, MethodInfo *target, const ClassesTab::ParamValue &instance,
                   bool reuseThis, const std::string &targetArguments) {
    // Redirect runs through the Frida interceptor (same path as the MCP redirect), so it
    // lands on houdini/translated code where a raw byte write would not. A plain redirect
    // points A's entry at B, so B uses A's live registers; a chosen B instance is honoured
    // by a trampoline that loads that object into x0 before jumping to B.
    if (!method->methodPointer || !target || !target->methodPointer) {
        Outcome({{"error", "Choose a redirect target first."}}); return;
    }
    if (NativeConflict(method)) {
        Outcome({{"error", "Restore the active patch or detach the hook first."}}); return;
    }
    auto *tc = target->getClass();
    Json args = MethodArgs(method);
    args["mode"] = "redirect";
    args["target_class"] = Core::Native::Name(tc);
    args["target_image"] = tc->getImage()->getName();
    args["target_method"] = target->getName();
    args["target_signature"] = Il2cpp::GetMethodSignature(target);
    const bool adapted = Core::CanAdaptCoroutineRedirect(method) && !RedirectCompatible(method, target);
    if (adapted) {
        auto values = Json::parse(targetArguments, nullptr, false);
        if (!values.is_array() || values.size() != Il2cpp::GetMethodParamCount(target)) {
            Outcome({{"error", "Enter a JSON array with one value per B parameter."}});
            return;
        }
        args["adapt_coroutine"] = true;
        args["target_arguments"] = std::move(values);
    }
    auto owner = reuseThis ? nullptr : instance.owner;
    if (owner && !Il2cpp::GetIsMethodStatic(target))
        args["target_instance"] = Core::Native::Hex(reinterpret_cast<uintptr_t>(owner.get()));
    std::string label = std::string("redirect to ") + target->getName();
    Start([args, owner](std::atomic<bool> &cancel) {
        return Core::Execute("patch_method", args, LocalConfig(), cancel);
    }, [method, target, label, adapted](const Json &result) {
        if (result.contains("patch_id")) {
            patches[method] = {method, result["patch_id"].get<uint64_t>(), label, true};
            SetOwned(method, true);
        }
        Outcome(result);
    });
}
}
const char *Label(const char *english, const char *vietnamese) { return language == 1 ? vietnamese : english; }
void Poll() {
    FieldPatches::Poll();
    auto &job = Job();
    if (!job.active || job.future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto result = job.future.get();
    job.active = false;
    job.status = result.contains("error") ? result["error"].get<std::string>() : "Ready";
    job.finish(result);
    job.finish = {};
    Core::Shared().busy = false;
}
void ApplyBlueTheme(int themeIndex) {
    WorkspaceUI::SetAccessibility(increaseContrast, reduceTransparency);
    WorkspaceUI::ApplyTheme(themeIndex);
}
struct ExplorerNode
{
    std::shared_ptr<Il2CppObject> goOwner;
    std::shared_ptr<Il2CppObject> tfOwner;
    Il2CppObject *go = nullptr;
    Il2CppObject *tf = nullptr;
    Il2CppObject *parentTf = nullptr;
    std::string name;
    bool active = true;
    int depth = 0;
    int childCount = 0;
    std::vector<std::pair<std::string, std::shared_ptr<Il2CppObject>>> components;
};

struct FollowedObject
{
    std::shared_ptr<Il2CppObject> goOwner;
    std::shared_ptr<Il2CppObject> tfOwner;
    Il2CppObject *go = nullptr;
    Il2CppObject *tf = nullptr;
    std::string label;
    int deadStreak = 0;
};

struct RawVec3 { float x, y, z; };
struct RawRect { float x, y, w, h; };
struct RawBounds { RawVec3 center; RawVec3 extents; };

struct EspSnapshotItem
{
    std::string label;
    // Normalized [0..1] screen-space coordinates (top-left origin: 0,0 = top-left, 1,1 = bottom-right)
    float centerNx = 0.5f;
    float centerNy = 0.5f;
    float minNx = 0.f, minNy = 0.f, maxNx = 0.f, maxNy = 0.f;
    float distance = 0.f;
    bool hasDistance = false;
    bool hasBox = false;
    bool inFront = false;
    bool onScreen = false;
};

std::mutex gExplorerMtx;
std::mutex gEspMtx;
std::vector<ExplorerNode> gExplorerNodes;
std::vector<ExplorerNode> gPendingExplorerNodes;
std::string gExplorerStatus;
std::string gExplorerError;
std::vector<FollowedObject> gFollowed;
FollowedObject gEspRef{};
bool gHasEspRef = false;
std::vector<EspSnapshotItem> gEspSnapshot;
std::chrono::steady_clock::time_point gEspLastSampleAt{};
UnityViewportMapping gUnityViewMap{};
std::chrono::steady_clock::time_point gUnityViewMapAt{};

// Explorer ESP options
bool gEspShowBox = true;
bool gEspShowLine = true;
bool gEspShowDist = true;
int gEspOriginMode = 0; // 0 = Center (middle of screen), 1 = Top, 2 = Bottom
int gEspDistMode = 0;   // 0 = Auto (Ref -> Ortho/TopDown Center -> 3D Cam), 1 = Center, 2 = Camera
int32_t gEspSelectedCamId = 0; // 0 = Auto (Layer), -1 = Main Camera, >0 = specific camera InstanceID
struct EspCamListRow { int32_t instanceId = 0; std::string name; bool isMain = false; };
std::vector<EspCamListRow> gEspCamList;
std::string gEspActiveProjMode = "Pending";
EspRenderCameraCache gEspRenderCamCache{};
EspAffineCalibration gEspAffineCal{};

// Shared iOS-grade ESP Runtime API (direct il2cpp icalls + managed + matrix fallback)
struct EspRuntimeApi {
    using GetMainIcall = Il2CppObject *(*)();
    using W2VIcall = void (*)(Il2CppObject *, const EspVec3 *, int32_t, EspVec3 *);
    using BoundsIcall = void (*)(Il2CppObject *, EspBounds *);
    using EnabledIcall = bool (*)(Il2CppObject *);

    bool resolved = false;
    GetMainIcall icallCamMain = nullptr;
    W2VIcall icallW2V = nullptr;
    W2VIcall icallW2S = nullptr;
    BoundsIcall icallRendBounds = nullptr;
    EnabledIcall icallRendEnabled = nullptr;
    BoundsIcall icallColBounds = nullptr;
    EnabledIcall icallColEnabled = nullptr;

    MethodInfo *isAliveM = nullptr;
    MethodInfo *objNameM = nullptr;
    MethodInfo *objInstanceIdM = nullptr;
    MethodInfo *getPosM = nullptr;
    MethodInfo *getFwdM = nullptr;
    MethodInfo *compGetTfM = nullptr;
    MethodInfo *compGetGoM = nullptr;
    MethodInfo *goActiveM = nullptr;
    MethodInfo *goLayerM = nullptr;
    MethodInfo *getCompM = nullptr;
    MethodInfo *getCompsInChildM = nullptr;
    MethodInfo *getCompInParentM = nullptr;
    MethodInfo *getRendBoundsM = nullptr;
    MethodInfo *getRendEnabledM = nullptr;
    MethodInfo *getColBoundsM = nullptr;
    MethodInfo *getColEnabledM = nullptr;
    MethodInfo *getCol2DBoundsM = nullptr;
    MethodInfo *behEnabledM = nullptr;
    MethodInfo *rtGetWorldCornersM = nullptr;
    MethodInfo *canvasRenderModeM = nullptr;
    MethodInfo *canvasWorldCamM = nullptr;
    MethodInfo *screenWM = nullptr;
    MethodInfo *screenHM = nullptr;
    MethodInfo *camMainM = nullptr;
    MethodInfo *camAllM = nullptr;
    MethodInfo *camEnabledM = nullptr;
    MethodInfo *camTargetTexM = nullptr;
    MethodInfo *camDepthM = nullptr;
    MethodInfo *camMaskM = nullptr;
    MethodInfo *camOrthoM = nullptr;
    MethodInfo *camNearM = nullptr;
    MethodInfo *camFarM = nullptr;
    MethodInfo *camRectM = nullptr;
    MethodInfo *camPixWM = nullptr;
    MethodInfo *camPixHM = nullptr;
    MethodInfo *camW2CM = nullptr;
    MethodInfo *camProjM = nullptr;
    MethodInfo *w2vpM = nullptr;
    MethodInfo *w2spM = nullptr;
    Il2CppClass *vec3Class = nullptr;
    Il2CppClass *rtClass = nullptr;
    Il2CppObject *rendererTypeObj = nullptr;
    Il2CppObject *colliderTypeObj = nullptr;
    Il2CppObject *collider2DTypeObj = nullptr;
    Il2CppObject *canvasTypeObj = nullptr;
};

EspRuntimeApi &EspApi() {
    static auto *api = new EspRuntimeApi();
    if (!api->resolved) {
        api->resolved = true;
        auto pickTypeOverload = [](Il2CppClass *cls, const char *name) -> MethodInfo * {
            if (!cls) return nullptr;
            for (auto *m : cls->getMethods(name)) {
                if (!m || Il2cpp::GetMethodParamCount(m) != 1) continue;
                auto *pt = Il2cpp::GetMethodParam(m, 0);
                const char *tn = pt ? Il2cpp::GetTypeName(pt) : nullptr;
                if (tn && std::strstr(tn, "Type") != nullptr) return m;
            }
            return cls->getMethod(name, 1);
        };
        // 1) Resolve direct Unity icalls (same signatures as LibTool iOS ESPTab.mm)
        api->icallCamMain = reinterpret_cast<EspRuntimeApi::GetMainIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Camera::get_main()"));
        api->icallW2V = reinterpret_cast<EspRuntimeApi::W2VIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Camera::WorldToViewportPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera/MonoOrStereoscopicEye,UnityEngine.Vector3&)"));
        if (!api->icallW2V)
            api->icallW2V = reinterpret_cast<EspRuntimeApi::W2VIcall>(
                Il2cpp::ResolveIcall("UnityEngine.Camera::WorldToViewportPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera+MonoOrStereoscopicEye,UnityEngine.Vector3&)"));
        api->icallW2S = reinterpret_cast<EspRuntimeApi::W2VIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Camera::WorldToScreenPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera/MonoOrStereoscopicEye,UnityEngine.Vector3&)"));
        if (!api->icallW2S)
            api->icallW2S = reinterpret_cast<EspRuntimeApi::W2VIcall>(
                Il2cpp::ResolveIcall("UnityEngine.Camera::WorldToScreenPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera+MonoOrStereoscopicEye,UnityEngine.Vector3&)"));
        api->icallRendBounds = reinterpret_cast<EspRuntimeApi::BoundsIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Renderer::get_bounds_Injected(UnityEngine.Bounds&)"));
        api->icallRendEnabled = reinterpret_cast<EspRuntimeApi::EnabledIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Renderer::get_enabled()"));
        api->icallColBounds = reinterpret_cast<EspRuntimeApi::BoundsIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Collider::get_bounds_Injected(UnityEngine.Bounds&)"));
        api->icallColEnabled = reinterpret_cast<EspRuntimeApi::EnabledIcall>(
            Il2cpp::ResolveIcall("UnityEngine.Collider::get_enabled()"));

        // 2) Resolve managed Unity classes & methods
        api->vec3Class = Il2cpp::FindClass("UnityEngine.Vector3");
        api->rtClass = Il2cpp::FindClass("UnityEngine.RectTransform");
        if (api->rtClass) api->rtGetWorldCornersM = api->rtClass->getMethod("GetWorldCorners", 1);
        if (auto *uobj = Il2cpp::FindClass("UnityEngine.Object")) {
            api->isAliveM = uobj->getMethod("IsNativeObjectAlive", 1);
            api->objNameM = uobj->getMethod("get_name", 0);
            api->objInstanceIdM = uobj->getMethod("GetInstanceID", 0);
        }
        if (auto *tfc = Il2cpp::FindClass("UnityEngine.Transform")) {
            api->getPosM = tfc->getMethod("get_position", 0);
            api->getFwdM = tfc->getMethod("get_forward", 0);
        }
        if (auto *cc = Il2cpp::FindClass("UnityEngine.Component")) {
            api->compGetTfM = cc->getMethod("get_transform", 0);
            api->compGetGoM = cc->getMethod("get_gameObject", 0);
        }
        if (auto *beh = Il2cpp::FindClass("UnityEngine.Behaviour"))
            api->behEnabledM = beh->getMethod("get_enabled", 0);
        if (auto *goc = Il2cpp::FindClass("UnityEngine.GameObject")) {
            api->goActiveM = goc->getMethod("get_activeInHierarchy", 0);
            api->goLayerM = goc->getMethod("get_layer", 0);
            api->getCompM = pickTypeOverload(goc, "GetComponent");
            api->getCompsInChildM = pickTypeOverload(goc, "GetComponentsInChildren");
            api->getCompInParentM = pickTypeOverload(goc, "GetComponentInParent");
        }
        if (auto *rc = Il2cpp::FindClass("UnityEngine.Renderer")) {
            api->getRendBoundsM = rc->getMethod("get_bounds", 0);
            api->getRendEnabledM = rc->getMethod("get_enabled", 0);
            api->rendererTypeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(rc));
        }
        if (auto *cc = Il2cpp::FindClass("UnityEngine.Collider")) {
            api->getColBoundsM = cc->getMethod("get_bounds", 0);
            api->getColEnabledM = cc->getMethod("get_enabled", 0);
            api->colliderTypeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cc));
        }
        if (auto *c2 = Il2cpp::FindClass("UnityEngine.Collider2D")) {
            api->getCol2DBoundsM = c2->getMethod("get_bounds", 0);
            api->collider2DTypeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(c2));
        }
        if (auto *cvc = Il2cpp::FindClass("UnityEngine.Canvas")) {
            api->canvasRenderModeM = cvc->getMethod("get_renderMode", 0);
            api->canvasWorldCamM = cvc->getMethod("get_worldCamera", 0);
            api->canvasTypeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(cvc));
        }
        if (auto *sc = Il2cpp::FindClass("UnityEngine.Screen")) {
            api->screenWM = sc->getMethod("get_width", 0);
            api->screenHM = sc->getMethod("get_height", 0);
        }
        if (auto *camc = Il2cpp::FindClass("UnityEngine.Camera")) {
            api->camMainM = camc->getMethod("get_main", 0);
            api->camAllM = camc->getMethod("get_allCameras", 0);
            api->camEnabledM = camc->getMethod("get_enabled", 0);
            if (!api->camEnabledM) api->camEnabledM = api->behEnabledM;
            api->camTargetTexM = camc->getMethod("get_targetTexture", 0);
            api->camDepthM = camc->getMethod("get_depth", 0);
            api->camMaskM = camc->getMethod("get_cullingMask", 0);
            api->camOrthoM = camc->getMethod("get_orthographic", 0);
            api->camNearM = camc->getMethod("get_nearClipPlane", 0);
            api->camFarM = camc->getMethod("get_farClipPlane", 0);
            api->camRectM = camc->getMethod("get_rect", 0);
            api->camPixWM = camc->getMethod("get_pixelWidth", 0);
            api->camPixHM = camc->getMethod("get_pixelHeight", 0);
            api->camW2CM = camc->getMethod("get_worldToCameraMatrix", 0);
            api->camProjM = camc->getMethod("get_projectionMatrix", 0);
            for (auto *m : camc->getMethods("WorldToViewportPoint"))
                if (m && Il2cpp::GetMethodParamCount(m) == 1) { api->w2vpM = m; break; }
            for (auto *m : camc->getMethods("WorldToScreenPoint"))
                if (m && Il2cpp::GetMethodParamCount(m) == 1) { api->w2spM = m; break; }
        }
    }
    return *api;
}

// Per-instanceId VisualCacheEntry (avoids GetComponentsInChildren every frame, mirrors iOS ESPTab.mm)
struct VisualCacheSlot {
    std::shared_ptr<Il2CppObject> owner;
    uint8_t kind = 0; // 0 = Renderer, 1 = Collider, 2 = Collider2D
    bool direct = false;
};
struct VisualCacheEntry {
    std::vector<VisualCacheSlot> slots;
    std::chrono::steady_clock::time_point refreshedAt{};
};
std::unordered_map<int32_t, VisualCacheEntry> gVisualCache;
std::atomic<bool> gClearVisualCachePending{false};

inline bool FiniteVec3(const EspVec3 &v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool FiniteBounds(const EspBounds &b) {
    return FiniteVec3(b.center) && FiniteVec3(b.extents) &&
           b.extents.x >= 0.f && b.extents.y >= 0.f && b.extents.z >= 0.f;
}
void MulMat4ColMajor(const float p[16], const float v[16], float out[16]) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] =
                p[0 * 4 + row] * v[col * 4 + 0] +
                p[1 * 4 + row] * v[col * 4 + 1] +
                p[2 * 4 + row] * v[col * 4 + 2] +
                p[3 * 4 + row] * v[col * 4 + 3];
        }
    }
}
bool ProjectMatrixVP(const float vp[16], bool ortho, float nearClip, float farClip,
                     const EspVec3 &wp, float &outVpX, float &outVpY, float &outZ) {
    if (!FiniteVec3(wp)) return false;
    float cx = vp[0] * wp.x + vp[4] * wp.y + vp[8]  * wp.z + vp[12];
    float cy = vp[1] * wp.x + vp[5] * wp.y + vp[9]  * wp.z + vp[13];
    float cz = vp[2] * wp.x + vp[6] * wp.y + vp[10] * wp.z + vp[14];
    float cw = vp[3] * wp.x + vp[7] * wp.y + vp[11] * wp.z + vp[15];
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz) || !std::isfinite(cw)) return false;
    if (std::abs(cw) < 1e-5f) return false;
    float invW = 1.0f / cw;
    float ndcX = cx * invW;
    float ndcY = cy * invW;
    float ndcZ = cz * invW;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY) || !std::isfinite(ndcZ)) return false;
    outVpX = ndcX * 0.5f + 0.5f;
    outVpY = ndcY * 0.5f + 0.5f;
    outZ = ortho ? (nearClip + (ndcZ * 0.5f + 0.5f) * (farClip - nearClip)) : cw;
    return std::isfinite(outZ);
}

UnityViewportMapping QueryUnityViewportMappingJni()
{
    UnityViewportMapping fallback{};
    if (!g_vm) return fallback;
    JNIEnv *env = nullptr;
    bool attached = false;
    jint envRes = g_vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (envRes == JNI_EDETACHED) {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return fallback;
        attached = true;
    } else if (envRes != JNI_OK || !env) {
        return fallback;
    }
    auto finish = [&](UnityViewportMapping out) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attached) g_vm->DetachCurrentThread();
        return out;
    };
    auto clearExc = [&]() -> bool {
        if (env->ExceptionCheck()) { env->ExceptionClear(); return true; }
        return false;
    };

    jclass upCls = env->FindClass("com/unity3d/player/UnityPlayer");
    if (!upCls || clearExc()) return finish(fallback);
    jfieldID actFld = env->GetStaticFieldID(upCls, "currentActivity", "Landroid/app/Activity;");
    if (!actFld || clearExc()) { env->DeleteLocalRef(upCls); return finish(fallback); }
    jobject activity = env->GetStaticObjectField(upCls, actFld);
    env->DeleteLocalRef(upCls);
    if (!activity || clearExc()) return finish(fallback);

    jclass actCls = env->GetObjectClass(activity);
    jmethodID findViewM = env->GetMethodID(actCls, "findViewById", "(I)Landroid/view/View;");
    env->DeleteLocalRef(actCls);
    if (!findViewM || clearExc()) { env->DeleteLocalRef(activity); return finish(fallback); }

    jobject content = env->CallObjectMethod(activity, findViewM, 0x01020002 /* android.R.id.content */);
    env->DeleteLocalRef(activity);
    if (!content || clearExc()) return finish(fallback);

    jclass viewCls = env->FindClass("android/view/View");
    jclass vgCls = env->FindClass("android/view/ViewGroup");
    jclass svCls = env->FindClass("android/view/SurfaceView");
    jclass tvCls = env->FindClass("android/view/TextureView");
    jclass clsCls = env->FindClass("java/lang/Class");
    if (!viewCls || !vgCls || !clsCls || clearExc()) {
        if (viewCls) env->DeleteLocalRef(viewCls);
        if (vgCls) env->DeleteLocalRef(vgCls);
        if (svCls) env->DeleteLocalRef(svCls);
        if (tvCls) env->DeleteLocalRef(tvCls);
        if (clsCls) env->DeleteLocalRef(clsCls);
        env->DeleteLocalRef(content);
        return finish(fallback);
    }

    jmethodID getWM = env->GetMethodID(viewCls, "getWidth", "()I");
    jmethodID getHM = env->GetMethodID(viewCls, "getHeight", "()I");
    jmethodID getVisM = env->GetMethodID(viewCls, "getVisibility", "()I");
    jmethodID getLocM = env->GetMethodID(viewCls, "getLocationOnScreen", "([I)V");
    jmethodID getChildCountM = env->GetMethodID(vgCls, "getChildCount", "()I");
    jmethodID getChildAtM = env->GetMethodID(vgCls, "getChildAt", "(I)Landroid/view/View;");
    jmethodID getNameM = env->GetMethodID(clsCls, "getName", "()Ljava/lang/String;");

    jintArray locArr = env->NewIntArray(2);
    if (!getWM || !getHM || !getLocM || !getChildCountM || !getChildAtM || !getNameM || !locArr || clearExc()) {
        if (locArr) env->DeleteLocalRef(locArr);
        env->DeleteLocalRef(viewCls); env->DeleteLocalRef(vgCls);
        if (svCls) env->DeleteLocalRef(svCls);
        if (tvCls) env->DeleteLocalRef(tvCls);
        env->DeleteLocalRef(clsCls);
        env->DeleteLocalRef(content);
        return finish(fallback);
    }

    int cW = env->CallIntMethod(content, getWM);
    int cH = env->CallIntMethod(content, getHM);
    jint cLoc[2] = {0, 0};
    env->CallVoidMethod(content, getLocM, locArr);
    if (!clearExc()) env->GetIntArrayRegion(locArr, 0, 2, cLoc);

    int bestArea = 0;
    int uW = 0, uH = 0;
    jint uLoc[2] = {0, 0};

    std::function<void(jobject, int)> findUnitySurface = [&](jobject v, int depth) {
        if (!v || depth > 6) return;
        if (getVisM && env->CallIntMethod(v, getVisM) != 0) return;
        if (clearExc()) return;

        bool isRenderView = (svCls && env->IsInstanceOf(v, svCls)) || (tvCls && env->IsInstanceOf(v, tvCls));
        if (isRenderView) {
            bool isOurOverlay = false;
            jclass vc = env->GetObjectClass(v);
            if (vc) {
                jstring jn = static_cast<jstring>(env->CallObjectMethod(vc, getNameM));
                if (jn && !clearExc()) {
                    const char *cn = env->GetStringUTFChars(jn, nullptr);
                    if (cn) {
                        if (std::strstr(cn, "dev.libtool.") != nullptr) isOurOverlay = true;
                        env->ReleaseStringUTFChars(jn, cn);
                    }
                    env->DeleteLocalRef(jn);
                }
                env->DeleteLocalRef(vc);
            }
            if (!isOurOverlay) {
                int w = env->CallIntMethod(v, getWM);
                int h = env->CallIntMethod(v, getHM);
                if (!clearExc() && w > 64 && h > 64 && w * h > bestArea) {
                    jint loc[2] = {0, 0};
                    env->CallVoidMethod(v, getLocM, locArr);
                    if (!clearExc()) {
                        env->GetIntArrayRegion(locArr, 0, 2, loc);
                        bestArea = w * h;
                        uW = w; uH = h;
                        uLoc[0] = loc[0]; uLoc[1] = loc[1];
                    }
                }
            }
        }
        if (env->IsInstanceOf(v, vgCls)) {
            int count = std::min<int>(env->CallIntMethod(v, getChildCountM), 32);
            if (clearExc()) return;
            for (int i = 0; i < count; ++i) {
                jobject child = env->CallObjectMethod(v, getChildAtM, i);
                if (clearExc() || !child) continue;
                findUnitySurface(child, depth + 1);
                env->DeleteLocalRef(child);
            }
        }
    };

    if (cW > 64 && cH > 64) {
        findUnitySurface(content, 0);
        if (uW > 64 && uH > 64) {
            float ox = static_cast<float>(uLoc[0] - cLoc[0]) / static_cast<float>(cW);
            float oy = static_cast<float>(uLoc[1] - cLoc[1]) / static_cast<float>(cH);
            float sx = static_cast<float>(uW) / static_cast<float>(cW);
            float sy = static_cast<float>(uH) / static_cast<float>(cH);
            if (sx >= 0.25f && sx <= 1.25f && sy >= 0.25f && sy <= 1.25f &&
                ox >= -0.5f && ox <= 0.5f && oy >= -0.5f && oy <= 0.5f) {
                fallback = {ox, oy, sx, sy};
            }
        }
    }

    env->DeleteLocalRef(locArr);
    env->DeleteLocalRef(viewCls); env->DeleteLocalRef(vgCls);
    if (svCls) env->DeleteLocalRef(svCls);
    if (tvCls) env->DeleteLocalRef(tvCls);
    env->DeleteLocalRef(clsCls);
    env->DeleteLocalRef(content);
    return finish(fallback);
}

UnityViewportMapping RefreshUnityViewportMapping()
{
    auto now = std::chrono::steady_clock::now();
    if (gUnityViewMapAt.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::milliseconds>(now - gUnityViewMapAt).count() >= 1000) {
        gUnityViewMap = QueryUnityViewportMappingJni();
        gUnityViewMapAt = now;
    }
    return gUnityViewMap;
}

bool IsAliveUnityObject(Il2CppObject *obj, MethodInfo *isAliveMethod)
{
    if (!obj || !ReferenceUI::ObjectReadable(obj)) return false;
    if (!isAliveMethod) return true;
    Il2CppException *exc = nullptr;
    void *args[] = {obj};
    auto *res = Il2cpp::RuntimeInvoke(isAliveMethod, nullptr, args, &exc);
    if (exc || !res) return false;
    return Il2cpp::GetUnboxedValue<bool>(res);
}

void DrawCornerBox(ImDrawList *dl, ImVec2 mn, ImVec2 mx, ImU32 col, ImU32 fillCol, float thick)
{
    dl->AddRectFilled(mn, mx, fillCol, 3.f);
    float w = mx.x - mn.x;
    float h = mx.y - mn.y;
    float cx = std::clamp(w * 0.24f, 6.f, 22.f);
    float cy = std::clamp(h * 0.24f, 6.f, 22.f);
    // Top-left
    dl->AddLine(mn, {mn.x + cx, mn.y}, col, thick);
    dl->AddLine(mn, {mn.x, mn.y + cy}, col, thick);
    // Top-right
    dl->AddLine({mx.x, mn.y}, {mx.x - cx, mn.y}, col, thick);
    dl->AddLine({mx.x, mn.y}, {mx.x, mn.y + cy}, col, thick);
    // Bottom-left
    dl->AddLine({mn.x, mx.y}, {mn.x + cx, mx.y}, col, thick);
    dl->AddLine({mn.x, mx.y}, {mn.x, mx.y - cy}, col, thick);
    // Bottom-right
    dl->AddLine(mx, {mx.x - cx, mx.y}, col, thick);
    dl->AddLine(mx, {mx.x, mx.y - cy}, col, thick);
}

bool IsAuxCameraName(const std::string &raw)
{
    std::string lo = raw;
    for (char &c : lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static const char *const kAux[] = {
        "minimap", "radar", "preview", "portrait", "avatar", "icon",
        "shadow", "reflect", "blur", "capture", "screenshot", "rtcam"
    };
    for (const char *k : kAux)
        if (lo.find(k) != std::string::npos) return true;
    return false;
}

bool InspectCameraImpl(Il2CppObject *c, bool isMain, EspCameraInfo &out)
{
    auto &api = EspApi();
    if (!c || !IsAliveUnityObject(c, api.isAliveM)) return false;
    if (api.camEnabledM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camEnabledM, c, nullptr, &e); !e && r)
            if (!Il2cpp::GetUnboxedValue<bool>(r)) return false;
    }
    if (api.compGetGoM && api.goActiveM) {
        Il2CppException *e = nullptr;
        if (auto *cgo = Il2cpp::RuntimeInvoke(api.compGetGoM, c, nullptr, &e); !e && cgo) {
            e = nullptr;
            if (auto *ar = Il2cpp::RuntimeInvoke(api.goActiveM, cgo, nullptr, &e); !e && ar)
                if (!Il2cpp::GetUnboxedValue<bool>(ar)) return false;
        }
    }
    out = {};
    out.cam = c;
    out.isMain = isMain;
    if (api.objInstanceIdM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.objInstanceIdM, c, nullptr, &e); !e && r)
            out.instanceId = Il2cpp::GetUnboxedValue<int32_t>(r);
    }
    if (out.instanceId == 0)
        out.instanceId = static_cast<int32_t>(reinterpret_cast<uintptr_t>(c) & 0x7fffffff);
    if (api.objNameM) {
        Il2CppException *e = nullptr;
        if (auto *ns = reinterpret_cast<Il2CppString *>(Il2cpp::RuntimeInvoke(api.objNameM, c, nullptr, &e)); !e && ns) {
            out.name = ns->to_string();
            out.isAuxName = IsAuxCameraName(out.name);
        }
    }
    if (out.name.empty()) out.name = isMain ? "MainCamera" : "Camera";
    if (api.camTargetTexM) {
        Il2CppException *e = nullptr;
        if (auto *rt = Il2cpp::RuntimeInvoke(api.camTargetTexM, c, nullptr, &e); !e && rt && IsAliveUnityObject(rt, api.isAliveM))
            out.hasTargetTex = true;
    }
    if (api.camMaskM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camMaskM, c, nullptr, &e); !e && r)
            out.cullingMask = Il2cpp::GetUnboxedValue<int32_t>(r);
    }
    if (api.camDepthM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camDepthM, c, nullptr, &e); !e && r)
            out.depth = Il2cpp::GetUnboxedValue<float>(r);
    }
    if (api.camOrthoM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camOrthoM, c, nullptr, &e); !e && r)
            out.orthographic = Il2cpp::GetUnboxedValue<bool>(r);
    }
    if (api.camNearM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camNearM, c, nullptr, &e); !e && r)
            out.nearClip = Il2cpp::GetUnboxedValue<float>(r);
    }
    if (api.camFarM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camFarM, c, nullptr, &e); !e && r)
            out.farClip = Il2cpp::GetUnboxedValue<float>(r);
    }
    if (api.camRectM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camRectM, c, nullptr, &e); !e && r) {
            EspRect rr = Il2cpp::GetUnboxedValue<EspRect>(r);
            if (std::isfinite(rr.x) && std::isfinite(rr.y) && std::isfinite(rr.w) && std::isfinite(rr.h) &&
                rr.w > 0.01f && rr.h > 0.01f)
                out.rect = rr;
        }
    }
    if (api.camPixWM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camPixWM, c, nullptr, &e); !e && r) {
            int32_t pw = Il2cpp::GetUnboxedValue<int32_t>(r);
            if (pw > 0) out.pixW = static_cast<float>(pw);
        }
    }
    if (api.camPixHM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.camPixHM, c, nullptr, &e); !e && r) {
            int32_t ph = Il2cpp::GetUnboxedValue<int32_t>(r);
            if (ph > 0) out.pixH = static_cast<float>(ph);
        }
    }
    if (api.compGetTfM && api.getPosM) {
        Il2CppException *e = nullptr;
        if (auto *camTf = Il2cpp::RuntimeInvoke(api.compGetTfM, c, nullptr, &e); !e && camTf) {
            e = nullptr;
            if (auto *cp = Il2cpp::RuntimeInvoke(api.getPosM, camTf, nullptr, &e); !e && cp) {
                EspVec3 p = Il2cpp::GetUnboxedValue<EspVec3>(cp);
                if (FiniteVec3(p)) { out.pos = p; out.hasPose = true; }
            }
            if (api.getFwdM) {
                e = nullptr;
                if (auto *cf = Il2cpp::RuntimeInvoke(api.getFwdM, camTf, nullptr, &e); !e && cf) {
                    EspVec3 fw = Il2cpp::GetUnboxedValue<EspVec3>(cf);
                    float fl = std::sqrt(fw.x * fw.x + fw.y * fw.y + fw.z * fw.z);
                    if (std::isfinite(fl) && fl > 1e-4f) out.fwd = {fw.x / fl, fw.y / fl, fw.z / fl};
                }
            }
        }
    }
    if (api.camW2CM && api.camProjM) {
        struct Mat16 { float m[16]; };
        Il2CppException *e1 = nullptr, *e2 = nullptr;
        auto *vBox = Il2cpp::RuntimeInvoke(api.camW2CM, c, nullptr, &e1);
        auto *pBox = (!e1 && vBox) ? Il2cpp::RuntimeInvoke(api.camProjM, c, nullptr, &e2) : nullptr;
        if (!e1 && !e2 && vBox && pBox) {
            Mat16 vm = Il2cpp::GetUnboxedValue<Mat16>(vBox);
            Mat16 pm = Il2cpp::GetUnboxedValue<Mat16>(pBox);
            MulMat4ColMajor(pm.m, vm.m, out.vpMat);
            out.hasVP = true;
            for (float f : out.vpMat) if (!std::isfinite(f)) { out.hasVP = false; break; }
        }
    }
    return true;
}

std::vector<EspCameraInfo> EspEnumerateCamerasImpl()
{
    auto &api = EspApi();
    Il2CppObject *mainCamObj = nullptr;
    if (api.icallCamMain) {
        auto *mc = api.icallCamMain();
        if (mc && IsAliveUnityObject(mc, api.isAliveM)) mainCamObj = mc;
    }
    if (!mainCamObj && api.camMainM) {
        Il2CppException *e = nullptr;
        auto *mc = Il2cpp::RuntimeInvoke(api.camMainM, nullptr, nullptr, &e);
        if (!e && mc && IsAliveUnityObject(mc, api.isAliveM)) mainCamObj = mc;
    }

    std::vector<EspCameraInfo> cameras;
    if (api.camAllM) {
        Il2CppException *e = nullptr;
        auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(Il2cpp::RuntimeInvoke(api.camAllM, nullptr, nullptr, &e));
        if (!e && arr) {
            uint32_t len = std::min<uint32_t>(arr->length(), 32);
            for (uint32_t i = 0; i < len; ++i) {
                Il2CppObject *cand = arr->data[i];
                EspCameraInfo ci;
                if (InspectCameraImpl(cand, cand == mainCamObj, ci)) cameras.push_back(std::move(ci));
            }
        }
    }
    if (mainCamObj && std::none_of(cameras.begin(), cameras.end(), [&](const EspCameraInfo &c) { return c.cam == mainCamObj; })) {
        EspCameraInfo ci;
        if (InspectCameraImpl(mainCamObj, true, ci)) cameras.push_back(std::move(ci));
    }
    return cameras;
}

const EspCameraInfo *EspSelectCameraForLayerImpl(const std::vector<EspCameraInfo> &cameras, int32_t layer, int32_t preferredCamId)
{
    if (cameras.empty()) return nullptr;
    if (preferredCamId == -1) {
        for (const auto &c : cameras) if (c.isMain) return &c;
    } else if (preferredCamId > 0) {
        for (const auto &c : cameras) if (c.instanceId == preferredCamId) return &c;
    }
    const uint32_t layerBit = 1u << static_cast<uint32_t>(layer & 31);
    const bool isUiLayer = (layer == 5);
    const EspCameraInfo *best = nullptr;
    float bestScore = -1e9f;
    for (const auto &c : cameras) {
        const uint32_t mask = static_cast<uint32_t>(c.cullingMask);
        const bool seesLayer = (mask & layerBit) != 0;
        const bool isUiOnly = (mask != 0 && (mask & ~(1u << 5)) == 0);
        float score = 0.f;
        if (seesLayer) score += 2000.f;
        if (c.isMain) score += isUiLayer ? 100.f : 1000.f;
        if (!c.hasTargetTex) score += 120.f;
        if (c.rect.w >= 0.8f && c.rect.h >= 0.8f) score += 150.f;
        else if (c.rect.w < 0.45f || c.rect.h < 0.45f) score -= 600.f;
        if (c.isAuxName) score -= 700.f;
        if (!isUiLayer && isUiOnly) score -= 1800.f;
        if (isUiLayer && isUiOnly) score += 400.f;
        score += (isUiLayer ? 0.25f : -0.25f) * std::clamp(c.depth, -100.f, 100.f);
        if (!best || score > bestScore) { best = &c; bestScore = score; }
    }
    return best;
}

const char *EspProjectionModeNameImpl()
{
    auto &api = EspApi();
    if (api.icallW2V) return "Injected W2V";
    if (api.icallW2S) return "Injected W2S";
    if (api.w2vpM) return "Managed W2V";
    if (api.w2spM) return "Managed W2S";
    if (api.camW2CM && api.camProjM) return "Matrix VP";
    return "Unavailable";
}

bool EspProjectWorldImpl(const EspCameraInfo &ci, const UnityViewportMapping &viewMap, const EspVec3 &wp,
                         float &outNx, float &outNy, float &outZ, const char **outMode)
{
    if (!ci.cam || !FiniteVec3(wp)) return false;
    auto &api = EspApi();
    auto finishVp = [&](const EspVec3 &vp, const char *mode) -> bool {
        if (!FiniteVec3(vp)) return false;
        outZ = vp.z;
        outNx = viewMap.ox + (ci.rect.x + vp.x * ci.rect.w) * viewMap.sx;
        outNy = viewMap.oy + (1.0f - (ci.rect.y + vp.y * ci.rect.h)) * viewMap.sy;
        if (outMode) *outMode = mode;
        return std::isfinite(outNx) && std::isfinite(outNy) && std::isfinite(outZ);
    };
    auto finishSp = [&](const EspVec3 &sp, const char *mode) -> bool {
        if (!FiniteVec3(sp)) return false;
        outZ = sp.z;
        outNx = viewMap.ox + (sp.x / std::max(1.f, ci.pixW)) * viewMap.sx;
        outNy = viewMap.oy + (1.0f - (sp.y / std::max(1.f, ci.pixH))) * viewMap.sy;
        if (outMode) *outMode = mode;
        return std::isfinite(outNx) && std::isfinite(outNy) && std::isfinite(outZ);
    };

    // Tier 1: Direct Unity icall WorldToViewportPoint_Injected (zero boxing, fastest, same as iOS)
    if (api.icallW2V) {
        EspVec3 vp{};
        api.icallW2V(ci.cam, &wp, 2 /* MonoOrStereoscopicEye.Mono */, &vp);
        if (finishVp(vp, "Injected W2V")) return true;
    }
    // Tier 2a: Direct Unity icall WorldToScreenPoint_Injected
    if (api.icallW2S) {
        EspVec3 sp{};
        api.icallW2S(ci.cam, &wp, 2 /* Mono */, &sp);
        if (finishSp(sp, "Injected W2S")) return true;
    }
    // Tier 2b: Managed WorldToViewportPoint / WorldToScreenPoint
    if (api.w2vpM) {
        EspVec3 local = wp;
        void *args[] = {&local};
        Il2CppException *we = nullptr;
        auto *vpBox = Il2cpp::RuntimeInvoke(api.w2vpM, ci.cam, args, &we);
        if (!we && vpBox && finishVp(Il2cpp::GetUnboxedValue<EspVec3>(vpBox), "Managed W2V")) return true;
    }
    if (api.w2spM) {
        EspVec3 local = wp;
        void *args[] = {&local};
        Il2CppException *we = nullptr;
        auto *spBox = Il2cpp::RuntimeInvoke(api.w2spM, ci.cam, args, &we);
        if (!we && spBox && finishSp(Il2cpp::GetUnboxedValue<EspVec3>(spBox), "Managed W2S")) return true;
    }
    // Tier 3: Raw Matrix VP fallback (Projection * WorldToCamera)
    if (ci.hasVP) {
        EspVec3 vp{};
        if (ProjectMatrixVP(ci.vpMat, ci.orthographic, ci.nearClip, ci.farClip, wp, vp.x, vp.y, vp.z))
            return finishVp(vp, "Matrix VP");
    }
    return false;
}

bool IsNonBodyRendererClass(Il2CppObject *comp)
{
    if (!comp || !comp->klass) return true;
    const char *cn = Il2cpp::GetClassName(comp->klass);
    if (!cn) return false;
    return std::strstr(cn, "Particle") != nullptr ||
           std::strstr(cn, "Trail") != nullptr ||
           std::strstr(cn, "LineRenderer") != nullptr ||
           std::strstr(cn, "CanvasRenderer") != nullptr;
}

bool ReadVisualBoundsSlot(const VisualCacheSlot &slot, EspBounds &outB)
{
    auto &api = EspApi();
    Il2CppObject *comp = slot.owner.get();
    if (!comp || !IsAliveUnityObject(comp, api.isAliveM)) return false;
    if (slot.kind == 0) {
        if (api.icallRendEnabled) {
            if (!api.icallRendEnabled(comp)) return false;
        } else if (api.getRendEnabledM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.getRendEnabledM, comp, nullptr, &e); !e && r)
                if (!Il2cpp::GetUnboxedValue<bool>(r)) return false;
        }
        if (api.icallRendBounds) {
            EspBounds b{};
            api.icallRendBounds(comp, &b);
            if (FiniteBounds(b)) { outB = b; return true; }
        }
        if (api.getRendBoundsM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.getRendBoundsM, comp, nullptr, &e); !e && r) {
                EspBounds b = Il2cpp::GetUnboxedValue<EspBounds>(r);
                if (FiniteBounds(b)) { outB = b; return true; }
            }
        }
        return false;
    }
    if (slot.kind == 1) {
        if (api.icallColEnabled) {
            if (!api.icallColEnabled(comp)) return false;
        } else if (api.getColEnabledM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.getColEnabledM, comp, nullptr, &e); !e && r)
                if (!Il2cpp::GetUnboxedValue<bool>(r)) return false;
        }
        if (api.icallColBounds) {
            EspBounds b{};
            api.icallColBounds(comp, &b);
            if (FiniteBounds(b)) { outB = b; return true; }
        }
        if (api.getColBoundsM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.getColBoundsM, comp, nullptr, &e); !e && r) {
                EspBounds b = Il2cpp::GetUnboxedValue<EspBounds>(r);
                if (FiniteBounds(b)) { outB = b; return true; }
            }
        }
        return false;
    }
    if (api.behEnabledM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.behEnabledM, comp, nullptr, &e); !e && r)
            if (!Il2cpp::GetUnboxedValue<bool>(r)) return false;
    }
    if (api.getCol2DBoundsM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.getCol2DBoundsM, comp, nullptr, &e); !e && r) {
            EspBounds b = Il2cpp::GetUnboxedValue<EspBounds>(r);
            if (FiniteBounds(b)) { outB = b; return true; }
        }
    }
    return false;
}

bool EspQueryMergedBoundsImpl(Il2CppObject *go, const EspVec3 &worldPos, EspBounds &outBounds, bool &outHasDirect)
{
    outHasDirect = false;
    if (!go || !FiniteVec3(worldPos)) return false;
    auto &api = EspApi();
    int32_t instId = 0;
    if (api.objInstanceIdM) {
        Il2CppException *e = nullptr;
        if (auto *r = Il2cpp::RuntimeInvoke(api.objInstanceIdM, go, nullptr, &e); !e && r)
            instId = Il2cpp::GetUnboxedValue<int32_t>(r);
    }
    if (instId == 0)
        instId = static_cast<int32_t>(reinterpret_cast<uintptr_t>(go) & 0x7fffffff);

    auto now = std::chrono::steady_clock::now();
    if (gClearVisualCachePending.exchange(false, std::memory_order_acq_rel) || gVisualCache.size() > 512)
        gVisualCache.clear();
    auto &entry = gVisualCache[instId];
    bool needRefresh = (entry.refreshedAt.time_since_epoch().count() == 0) ||
                       (std::chrono::duration_cast<std::chrono::milliseconds>(now - entry.refreshedAt).count() >= 1500);
    if (needRefresh) {
        entry.slots.clear();
        entry.refreshedAt = now;
        auto addDirect = [&](Il2CppObject *typeObj, uint8_t kind) {
            if (!api.getCompM || !typeObj) return;
            void *cargs[] = {typeObj};
            Il2CppException *ce = nullptr;
            auto *comp = Il2cpp::RuntimeInvoke(api.getCompM, go, cargs, &ce);
            if (ce || !comp || !IsAliveUnityObject(comp, api.isAliveM)) return;
            if (kind == 0 && IsNonBodyRendererClass(comp)) return;
            entry.slots.push_back({Il2cpp::GC::RetainObject(comp), kind, true});
        };
        addDirect(api.rendererTypeObj, 0);
        addDirect(api.colliderTypeObj, 1);
        addDirect(api.collider2DTypeObj, 2);

        if (entry.slots.empty() && api.getCompsInChildM) {
            auto addChildren = [&](Il2CppObject *typeObj, uint8_t kind) {
                if (!typeObj) return;
                void *cargs[] = {typeObj};
                Il2CppException *ce = nullptr;
                auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(Il2cpp::RuntimeInvoke(api.getCompsInChildM, go, cargs, &ce));
                if (ce || !arr) return;
                uint32_t len = std::min<uint32_t>(arr->length(), 16);
                for (uint32_t i = 0; i < len && entry.slots.size() < 16; ++i) {
                    Il2CppObject *comp = arr->data[i];
                    if (!comp || !IsAliveUnityObject(comp, api.isAliveM)) continue;
                    if (kind == 0 && IsNonBodyRendererClass(comp)) continue;
                    entry.slots.push_back({Il2cpp::GC::RetainObject(comp), kind, false});
                }
            };
            addChildren(api.rendererTypeObj, 0);
            if (entry.slots.empty()) addChildren(api.colliderTypeObj, 1);
            if (entry.slots.empty()) addChildren(api.collider2DTypeObj, 2);
        }
    }

    EspVec3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    bool any = false;
    for (const auto &slot : entry.slots) {
        EspBounds rb{};
        if (!ReadVisualBoundsSlot(slot, rb)) continue;
        float maxExt = std::max({rb.extents.x, rb.extents.y, rb.extents.z});
        float sumExt = rb.extents.x + rb.extents.y + rb.extents.z;
        if (sumExt < 0.02f || maxExt > (slot.direct ? 12.f : 6.f)) continue;
        float dx = rb.center.x - worldPos.x;
        float dy = rb.center.y - worldPos.y;
        float dz = rb.center.z - worldPos.z;
        float horizDist = std::sqrt(dx * dx + dz * dz);
        float totalDistSq = dx * dx + dy * dy + dz * dz;
        float maxHoriz = slot.direct ? (std::max(rb.extents.x, rb.extents.z) + 0.5f) : 0.75f;
        float maxTotal = slot.direct ? (maxExt + 1.0f) : 1.6f;
        if (horizDist > maxHoriz || totalDistSq > maxTotal * maxTotal) continue;

        mn.x = std::min(mn.x, rb.center.x - rb.extents.x);
        mn.y = std::min(mn.y, rb.center.y - rb.extents.y);
        mn.z = std::min(mn.z, rb.center.z - rb.extents.z);
        mx.x = std::max(mx.x, rb.center.x + rb.extents.x);
        mx.y = std::max(mx.y, rb.center.y + rb.extents.y);
        mx.z = std::max(mx.z, rb.center.z + rb.extents.z);
        if (slot.direct) outHasDirect = true;
        any = true;
    }
    if (!any) return false;
    outBounds.center = {(mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f};
    outBounds.extents = {(mx.x - mn.x) * 0.5f, (mx.y - mn.y) * 0.5f, (mx.z - mn.z) * 0.5f};
    return FiniteBounds(outBounds);
}

void EspUpdateRenderCameraCacheImpl(const EspCameraInfo &ci, const UnityViewportMapping &viewMap)
{
    std::lock_guard<std::mutex> lock(gEspMtx);
    gEspRenderCamCache.valid = (ci.cam != nullptr);
    gEspRenderCamCache.hasVP = ci.hasVP;
    gEspRenderCamCache.orthographic = ci.orthographic;
    gEspRenderCamCache.nearClip = ci.nearClip;
    gEspRenderCamCache.farClip = ci.farClip;
    gEspRenderCamCache.rect = ci.rect;
    gEspRenderCamCache.viewMap = viewMap;
    gEspRenderCamCache.pos = ci.pos;
    gEspRenderCamCache.fwd = ci.fwd;
    if (ci.hasVP) std::memcpy(gEspRenderCamCache.vpMat, ci.vpMat, sizeof(ci.vpMat));
    gEspRenderCamCache.cameraName = ci.name;
    gEspRenderCamCache.projectionMode = EspProjectionModeNameImpl();
}

void TickEspOnMainImpl()
{
    std::vector<FollowedObject> targets;
    FollowedObject refObj{};
    bool hasRefObj = false;
    int distMode = gEspDistMode;
    int32_t selectedCamId = 0;
    {
        std::lock_guard<std::mutex> lock(gEspMtx);
        selectedCamId = gEspSelectedCamId;
        if (gFollowed.empty()) {
            if (!gEspSnapshot.empty()) gEspSnapshot.clear();
            static auto lastCamPoll = std::chrono::steady_clock::time_point{};
            auto now = std::chrono::steady_clock::now();
            if (lastCamPoll.time_since_epoch().count() != 0 &&
                std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCamPoll).count() < 1000)
                return;
            lastCamPoll = now;
        } else {
            targets = gFollowed;
            if (gHasEspRef) { refObj = gEspRef; hasRefObj = true; }
        }
    }

    auto &api = EspApi();
    if (!api.getPosM) return;

    auto cameras = EspEnumerateCamerasImpl();
    const UnityViewportMapping viewMap = RefreshUnityViewportMapping();
    const char *projModeName = EspProjectionModeNameImpl();
    {
        std::lock_guard<std::mutex> lock(gEspMtx);
        gEspCamList.clear();
        bool foundSelected = (gEspSelectedCamId <= 0);
        for (const auto &c : cameras) {
            gEspCamList.push_back({c.instanceId, c.name, c.isMain});
            if (gEspSelectedCamId > 0 && c.instanceId == gEspSelectedCamId) foundSelected = true;
        }
        if (!foundSelected && !cameras.empty()) gEspSelectedCamId = 0;
        gEspActiveProjMode = projModeName;
    }

    if (cameras.empty()) return;
    if (const auto *primaryCam = EspSelectCameraForLayerImpl(cameras, 0, selectedCamId))
        EspUpdateRenderCameraCacheImpl(*primaryCam, viewMap);
    if (targets.empty()) return;

    float screenW = 1920.f, screenH = 1080.f;
    bool fetchedScreenSize = false;
    auto ensureScreenSize = [&]() {
        if (fetchedScreenSize) return;
        fetchedScreenSize = true;
        if (api.screenWM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.screenWM, nullptr, nullptr, &e); !e && r) {
                int32_t w = Il2cpp::GetUnboxedValue<int32_t>(r);
                if (w > 0) screenW = static_cast<float>(w);
            }
        }
        if (api.screenHM) {
            Il2CppException *e = nullptr;
            if (auto *r = Il2cpp::RuntimeInvoke(api.screenHM, nullptr, nullptr, &e); !e && r) {
                int32_t h = Il2cpp::GetUnboxedValue<int32_t>(r);
                if (h > 0) screenH = static_cast<float>(h);
            }
        }
    };

    EspVec3 refWorldPos{0.f, 0.f, 0.f};
    bool hasLiveRef = false;
    if (hasRefObj && IsAliveUnityObject(refObj.go, api.isAliveM) && IsAliveUnityObject(refObj.tf, api.isAliveM)) {
        Il2CppException *re = nullptr;
        if (auto *rbox = Il2cpp::RuntimeInvoke(api.getPosM, refObj.tf, nullptr, &re); !re && rbox) {
            EspVec3 rp = Il2cpp::GetUnboxedValue<EspVec3>(rbox);
            if (FiniteVec3(rp)) { refWorldPos = rp; hasLiveRef = true; }
        }
    }

    auto computeDistance = [&](const EspCameraInfo &ci, const EspVec3 &targetWorld) -> std::pair<bool, float> {
        if (distMode == 0 && hasLiveRef) {
            double dx = double(targetWorld.x) - double(refWorldPos.x);
            double dy = double(targetWorld.y) - double(refWorldPos.y);
            double dz = double(targetWorld.z) - double(refWorldPos.z);
            return {true, static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz))};
        }
        if (!ci.hasPose) return {false, 0.f};
        if (distMode == 2) {
            double dx = double(targetWorld.x) - double(ci.pos.x);
            double dy = double(targetWorld.y) - double(ci.pos.y);
            double dz = double(targetWorld.z) - double(ci.pos.z);
            return {true, static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz))};
        }
        if (ci.orthographic) {
            double dx = double(targetWorld.x) - double(ci.pos.x);
            double dy = double(targetWorld.y) - double(ci.pos.y);
            double dz = double(targetWorld.z) - double(ci.pos.z);
            double along = dx * ci.fwd.x + dy * ci.fwd.y + dz * ci.fwd.z;
            double px = dx - along * ci.fwd.x;
            double py = dy - along * ci.fwd.y;
            double pz = dz - along * ci.fwd.z;
            return {true, static_cast<float>(std::sqrt(px * px + py * py + pz * pz))};
        }
        if (distMode == 1 || ci.fwd.y < -0.35f) {
            if (ci.fwd.y < -0.15f) {
                double t = (double(targetWorld.y) - double(ci.pos.y)) / double(ci.fwd.y);
                if (t > 0.1 && t < 500.0) {
                    double fx = double(ci.pos.x) + t * double(ci.fwd.x);
                    double fz = double(ci.pos.z) + t * double(ci.fwd.z);
                    double dx = double(targetWorld.x) - fx;
                    double dz = double(targetWorld.z) - fz;
                    return {true, static_cast<float>(std::sqrt(dx * dx + dz * dz))};
                }
            }
            if (distMode == 1) {
                double dx = double(targetWorld.x) - double(ci.pos.x);
                double dy = double(targetWorld.y) - double(ci.pos.y);
                double dz = double(targetWorld.z) - double(ci.pos.z);
                double along = dx * ci.fwd.x + dy * ci.fwd.y + dz * ci.fwd.z;
                double px = dx - along * ci.fwd.x;
                double py = dy - along * ci.fwd.y;
                double pz = dz - along * ci.fwd.z;
                return {true, static_cast<float>(std::sqrt(px * px + py * py + pz * pz))};
            }
        }
        double dx = double(targetWorld.x) - double(ci.pos.x);
        double dy = double(targetWorld.y) - double(ci.pos.y);
        double dz = double(targetWorld.z) - double(ci.pos.z);
        return {true, static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz))};
    };

    std::vector<EspSnapshotItem> nextSnapshot;
    nextSnapshot.reserve(targets.size());
    std::vector<Il2CppObject *> deadToRemove;
    const char *usedProjMode = projModeName;

    for (auto &f : targets)
    {
        if (!IsAliveUnityObject(f.go, api.isAliveM) || !IsAliveUnityObject(f.tf, api.isAliveM))
        {
            deadToRemove.push_back(f.go);
            continue;
        }
        if (api.goActiveM) {
            Il2CppException *ae = nullptr;
            if (auto *ar = Il2cpp::RuntimeInvoke(api.goActiveM, f.go, nullptr, &ae); !ae && ar)
                if (!Il2cpp::GetUnboxedValue<bool>(ar)) continue;
        }

        int32_t targetLayer = 0;
        if (api.goLayerM) {
            Il2CppException *le = nullptr;
            if (auto *lr = Il2cpp::RuntimeInvoke(api.goLayerM, f.go, nullptr, &le); !le && lr)
                targetLayer = Il2cpp::GetUnboxedValue<int32_t>(lr);
        }
        const EspCameraInfo *camInfo = EspSelectCameraForLayerImpl(cameras, targetLayer, selectedCamId);
        if (!camInfo) continue;

        if (api.rtClass && api.rtGetWorldCornersM && api.vec3Class && Il2cpp::IsClassParentOf(f.tf->klass, api.rtClass))
        {
            auto *arr = Il2cpp::ArrayNew(api.vec3Class, 4);
            if (arr) {
                auto guard = Il2cpp::GC::RetainObject(arr);
                void *args[] = {arr};
                Il2CppException *re = nullptr;
                Il2cpp::RuntimeInvoke(api.rtGetWorldCornersM, f.tf, args, &re);
                if (!re) {
                    int32_t canvasMode = 2;
                    EspCameraInfo uiCam = *camInfo;
                    if (api.getCompInParentM && api.canvasTypeObj) {
                        void *cargs[] = {api.canvasTypeObj};
                        Il2CppException *ce = nullptr;
                        auto *cv = Il2cpp::RuntimeInvoke(api.getCompInParentM, f.go, cargs, &ce);
                        if (!ce && cv && IsAliveUnityObject(cv, api.isAliveM)) {
                            canvasMode = 0;
                            if (api.canvasRenderModeM) {
                                ce = nullptr;
                                if (auto *mr = Il2cpp::RuntimeInvoke(api.canvasRenderModeM, cv, nullptr, &ce); !ce && mr)
                                    canvasMode = Il2cpp::GetUnboxedValue<int32_t>(mr);
                            }
                            if (canvasMode != 0 && api.canvasWorldCamM) {
                                ce = nullptr;
                                auto *wc = Il2cpp::RuntimeInvoke(api.canvasWorldCamM, cv, nullptr, &ce);
                                if (!ce && wc && IsAliveUnityObject(wc, api.isAliveM)) {
                                    EspCameraInfo explicitCam;
                                    if (InspectCameraImpl(wc, false, explicitCam)) uiCam = explicitCam;
                                }
                            }
                        }
                    }

                    auto *corners = reinterpret_cast<EspVec3 *>(reinterpret_cast<unsigned char *>(arr) + sizeof(_Il2CppArray));
                    float mnX = 1e9f, mnY = 1e9f, mxX = -1e9f, mxY = -1e9f;
                    int valid = 0;
                    if (canvasMode == 0) {
                        ensureScreenSize();
                        for (int i = 0; i < 4; ++i) {
                            float nx = viewMap.ox + (corners[i].x / std::max(1.f, screenW)) * viewMap.sx;
                            float ny = viewMap.oy + (1.0f - (corners[i].y / std::max(1.f, screenH))) * viewMap.sy;
                            ++valid;
                            mnX = std::min(mnX, nx); mnY = std::min(mnY, ny);
                            mxX = std::max(mxX, nx); mxY = std::max(mxY, ny);
                        }
                    } else {
                        for (int i = 0; i < 4; ++i) {
                            float nx = 0.f, ny = 0.f, nz = 0.f;
                            if (EspProjectWorldImpl(uiCam, viewMap, corners[i], nx, ny, nz, &usedProjMode) &&
                                (uiCam.orthographic || nz > 0.01f)) {
                                ++valid;
                                mnX = std::min(mnX, nx); mnY = std::min(mnY, ny);
                                mxX = std::max(mxX, nx); mxY = std::max(mxY, ny);
                            }
                        }
                    }
                    if (valid >= 2) {
                        EspSnapshotItem item;
                        item.label = f.label;
                        item.minNx = mnX; item.minNy = mnY; item.maxNx = mxX; item.maxNy = mxY;
                        item.centerNx = (mnX + mxX) * 0.5f;
                        item.centerNy = (mnY + mxY) * 0.5f;
                        item.hasBox = true;
                        item.inFront = true;
                        item.onScreen = !(mxX < -0.05f || mxY < -0.05f || mnX > 1.05f || mnY > 1.05f);
                        nextSnapshot.push_back(std::move(item));
                        continue;
                    }
                }
            }
        }

        Il2CppException *pExc = nullptr;
        auto *posBox = Il2cpp::RuntimeInvoke(api.getPosM, f.tf, nullptr, &pExc);
        if (pExc || !posBox) continue;
        EspVec3 worldPos = Il2cpp::GetUnboxedValue<EspVec3>(posBox);
        if (!FiniteVec3(worldPos)) continue;

        EspBounds bounds{worldPos, {0.f, 0.f, 0.f}};
        bool directBounds = false;
        bool hasBounds = EspQueryMergedBoundsImpl(f.go, worldPos, bounds, directBounds);

        EspVec3 anchorWorld = worldPos;
        if (hasBounds) {
            if (directBounds) anchorWorld = bounds.center;
            else anchorWorld.y = std::clamp(bounds.center.y, worldPos.y - 1.0f, worldPos.y + 1.4f);
        }

        float cNx = 0.5f, cNy = 0.5f, cZ = 0.f;
        if (!EspProjectWorldImpl(*camInfo, viewMap, anchorWorld, cNx, cNy, cZ, &usedProjMode)) continue;

        EspSnapshotItem item;
        item.label = f.label;
        if (camInfo->orthographic) {
            item.inFront = (cZ >= camInfo->nearClip - 1.0f && cZ <= camInfo->farClip + 1.0f);
            item.centerNx = cNx;
            item.centerNy = cNy;
        } else {
            item.inFront = (cZ > 0.01f);
            item.centerNx = item.inFront ? cNx : (1.0f - cNx);
            item.centerNy = item.inFront ? cNy : (1.0f - cNy);
        }

        auto [hasDist, distVal] = computeDistance(*camInfo, worldPos);
        item.hasDistance = hasDist;
        item.distance = distVal;

        if (item.inFront && hasBounds) {
            float mnX = 1e9f, mnY = 1e9f, mxX = -1e9f, mxY = -1e9f;
            int validCorners = 0;
            for (int dx = -1; dx <= 1; dx += 2)
                for (int dy = -1; dy <= 1; dy += 2)
                    for (int dz = -1; dz <= 1; dz += 2)
                    {
                        EspVec3 corner{bounds.center.x + dx * bounds.extents.x,
                                       bounds.center.y + dy * bounds.extents.y,
                                       bounds.center.z + dz * bounds.extents.z};
                        float nx = 0.f, ny = 0.f, nz = 0.f;
                        if (EspProjectWorldImpl(*camInfo, viewMap, corner, nx, ny, nz, nullptr) &&
                            (camInfo->orthographic || nz > 0.01f)) {
                            ++validCorners;
                            mnX = std::min(mnX, nx); mnY = std::min(mnY, ny);
                            mxX = std::max(mxX, nx); mxY = std::max(mxY, ny);
                        }
                    }
            if (validCorners >= 2) {
                item.minNx = mnX; item.minNy = mnY; item.maxNx = mxX; item.maxNy = mxY;
                item.hasBox = true;
            }
        }
        item.onScreen = item.inFront &&
                        ((item.hasBox && !(item.maxNx < -0.05f || item.maxNy < -0.05f || item.minNx > 1.05f || item.minNy > 1.05f)) ||
                         (!item.hasBox && item.centerNx >= -0.05f && item.centerNx <= 1.05f && item.centerNy >= -0.05f && item.centerNy <= 1.05f));
        nextSnapshot.push_back(std::move(item));
    }

    {
        std::lock_guard<std::mutex> lock(gEspMtx);
        for (auto it = gFollowed.begin(); it != gFollowed.end();) {
            bool dead = std::find(deadToRemove.begin(), deadToRemove.end(), it->go) != deadToRemove.end();
            if (dead) {
                if (++it->deadStreak >= 10) { it = gFollowed.erase(it); continue; }
            } else {
                it->deadStreak = 0;
            }
            ++it;
        }
        gEspSnapshot = std::move(nextSnapshot);
        gEspActiveProjMode = usedProjMode;
        gEspLastSampleAt = std::chrono::steady_clock::now();
    }
}

void DrawEspOverlayImpl()
{
    auto *dl = ImGui::GetForegroundDrawList();
    auto display = ImGui::GetIO().DisplaySize;
    if (display.x <= 1.f || display.y <= 1.f) return;

    // Render latest Unity main-thread ESP snapshot (zero IL2CPP calls, zero flashing!)
    std::vector<EspSnapshotItem> snap;
    EspAffineCalibration affineCal{};
    {
        std::lock_guard<std::mutex> lock(gEspMtx);
        if (gEspSnapshot.empty()) return;
        snap = gEspSnapshot;
        affineCal = gEspAffineCal;
    }
    auto applyAffinePx = [&](float &px, float &py) {
        if (!affineCal.enabled) return;
        float x = px, y = py;
        px = affineCal.a * x + affineCal.b * y + affineCal.tx;
        py = affineCal.c * x + affineCal.d * y + affineCal.ty;
    };

    const ImVec2 screenCenter{display.x * 0.5f, display.y * 0.5f};
    ImVec2 anchor = screenCenter;
    if (gEspOriginMode == 1) anchor = {display.x * 0.5f, 14.f};
    else if (gEspOriginMode == 2) anchor = {display.x * 0.5f, display.y - 14.f};

    const ImVec4 brand = WorkspaceUI::Colors().brand;
    const ImU32 boxCol = ImGui::GetColorU32(brand);
    const ImU32 fillCol = ImGui::GetColorU32(ImVec4(brand.x, brand.y, brand.z, 0.11f));
    const ImU32 lineCol = ImGui::GetColorU32(ImVec4(brand.x, brand.y, brand.z, 0.78f));

    if (gEspShowLine && gEspOriginMode == 0)
    {
        dl->AddCircleFilled(anchor, 3.f, lineCol, 12);
        dl->AddCircle(anchor, 6.f, ImGui::GetColorU32(ImVec4(brand.x, brand.y, brand.z, 0.42f)), 16, 1.2f);
    }

    for (const auto &it : snap)
    {
        // Keep exact projected instance point — NEVER overwrite with clamped/clipped box midpoint!
        ImVec2 targetExact{it.centerNx * display.x, it.centerNy * display.y};
        applyAffinePx(targetExact.x, targetExact.y);
        if (it.onScreen)
        {
            ImVec2 mn, mx;
            if (it.hasBox) {
                mn = {it.minNx * display.x, it.minNy * display.y};
                mx = {it.maxNx * display.x, it.maxNy * display.y};
                applyAffinePx(mn.x, mn.y);
                applyAffinePx(mx.x, mx.y);
                if (mn.x > mx.x) std::swap(mn.x, mx.x);
                if (mn.y > mx.y) std::swap(mn.y, mx.y);
                if (mx.x - mn.x < 18.f) { float cx = (mn.x + mx.x) * .5f; mn.x = cx - 9.f; mx.x = cx + 9.f; }
                if (mx.y - mn.y < 18.f) { float cy = (mn.y + mx.y) * .5f; mn.y = cy - 9.f; mx.y = cy + 9.f; }
            } else {
                const float r = 18.f;
                mn = {targetExact.x - r, targetExact.y - r};
                mx = {targetExact.x + r, targetExact.y + r};
            }

            ImVec2 clampedMin{std::clamp(mn.x, 2.f, display.x - 2.f), std::clamp(mn.y, 2.f, display.y - 2.f)};
            ImVec2 clampedMax{std::clamp(mx.x, 2.f, display.x - 2.f), std::clamp(mx.y, 2.f, display.y - 2.f)};
            ImVec2 clampedExact{std::clamp(targetExact.x, 2.f, display.x - 2.f), std::clamp(targetExact.y, 2.f, display.y - 2.f)};

            if (gEspShowLine)
                dl->AddLine(anchor, clampedExact, lineCol, 1.6f);

            if (gEspShowBox)
                DrawCornerBox(dl, clampedMin, clampedMax, boxCol, fillCol, 2.0f);
            dl->AddCircleFilled(clampedExact, 3.2f, boxCol, 12);

            char tag[192]{};
            if (gEspShowDist && it.hasDistance)
                snprintf(tag, sizeof(tag), "%s [%.1fm]", it.label.c_str(), it.distance);
            else
                snprintf(tag, sizeof(tag), "%s", it.label.c_str());

            ImVec2 ts = ImGui::CalcTextSize(tag);
            float px = std::clamp(clampedExact.x - ts.x * 0.5f - 5.f, 4.f, std::max(4.f, display.x - ts.x - 14.f));
            float py = std::max(4.f, clampedMin.y - ts.y - 7.f);
            dl->AddRectFilled({px, py}, {px + ts.x + 10.f, py + ts.y + 4.f}, IM_COL32(12, 16, 24, 210), 5.f);
            dl->AddRect({px, py}, {px + ts.x + 10.f, py + ts.y + 4.f}, boxCol, 5.f, 0, 1.f);
            dl->AddText({px + 5.f, py + 2.f}, IM_COL32(245, 247, 251, 255), tag);
        }
        else if (gEspShowLine)
        {
            // Target is off-screen or behind camera: clamp direction vector cleanly to screen edge
            float dx = targetExact.x - screenCenter.x;
            float dy = targetExact.y - screenCenter.y;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-3f) { dx = 0.f; dy = -1.f; len = 1.f; }
            dx /= len; dy /= len;
            float pad = 26.f;
            float halfW = std::max(10.f, display.x * 0.5f - pad);
            float halfH = std::max(10.f, display.y * 0.5f - pad);
            float tx = (std::abs(dx) > 1e-4f) ? (halfW / std::abs(dx)) : 1e9f;
            float ty = (std::abs(dy) > 1e-4f) ? (halfH / std::abs(dy)) : 1e9f;
            float t = std::min(tx, ty);
            ImVec2 edgePt{screenCenter.x + dx * t, screenCenter.y + dy * t};
            dl->AddLine(anchor, edgePt, ImGui::GetColorU32(ImVec4(brand.x, brand.y, brand.z, 0.45f)), 1.3f);
            dl->AddCircleFilled(edgePt, 5.f, boxCol, 12);

            char tag[192]{};
            if (gEspShowDist && it.hasDistance)
                snprintf(tag, sizeof(tag), "%s [%.1fm]", it.label.c_str(), it.distance);
            else
                snprintf(tag, sizeof(tag), "%s", it.label.c_str());
            ImVec2 ts = ImGui::CalcTextSize(tag);
            float px = std::clamp(edgePt.x - ts.x * 0.5f - 4.f, 4.f, std::max(4.f, display.x - ts.x - 12.f));
            float py = std::clamp(edgePt.y - ts.y - 10.f, 4.f, std::max(4.f, display.y - ts.y - 8.f));
            dl->AddRectFilled({px, py}, {px + ts.x + 8.f, py + ts.y + 4.f}, IM_COL32(12, 16, 24, 190), 4.f);
            dl->AddText({px + 4.f, py + 2.f}, IM_COL32(235, 240, 250, 235), tag);
        }
    }
}

void DrawScripting() {
    static std::vector<char> source = [] {
        std::vector<char> a(1024 * 1024, '\0');
        const char *starter = nullptr;
        if (Il2cpp::IsDumperReady())
        {
            starter =
                "-- LibTool Lua 5.4 (Unity IL2CPP + Native/Memory/Hook)\n"
                "local eng = Native.engine()\n"
                "print('Engine:', eng.name, 'Images:', #il2cpp.allImages())\n"
                "local app = Class('UnityEngine.Application')\n"
                "if app then print('Product:', app.productName or 'n/a') end\n";
        }
        else if (NativeEngine::Kind() == NativeEngine::EngineKind::Unreal)
        {
            starter =
                "-- LibTool Lua 5.4 (Unreal Engine 4/5 + Native/Memory/Hook)\n"
                "local eng = Native.engine()\n"
                "print('Engine:', eng.name, eng.primary, string.format('0x%x', eng.base or 0))\n"
                "local st = UE.status()\n"
                "print('UE scan ready:', st and st.ready)\n";
        }
        else
        {
            starter =
                "-- LibTool Lua 5.4 (Universal Native / Raw ELF)\n"
                "local eng = Native.engine()\n"
                "print('Engine:', eng.name, 'Primary:', eng.primary, 'Arch:', eng.arch, string.format('base=0x%x', eng.base or 0))\n"
                "for i, l in ipairs(Native.libs('', true)) do\n"
                "  print(string.format('[%d] %s (%s) base=0x%x size=0x%x', i, l.name, l.arch, l.base, l.size))\n"
                "end\n"
                "if eng.base and eng.base > 0 then\n"
                "  print('ELF magic hex:', Memory.readHex(eng.base, 16))\n"
                "end\n";
        }
        snprintf(a.data(), a.size(), "%s", starter);
        return a;
    }();
    auto ensureSourceCap = [&](size_t need) {
        if (need + 64 >= source.size())
            source.resize(std::max(source.size(), need + 65536), '\0');
    };
    static char name[65] = "script";
    static char renameBuf[65] = "";
    static std::string savedSnapshot(source.data());
    static std::string statusMsg = "Ready. Universal Lua 5.4 VM (Native/Memory/Hook/UE/Class/tool).";
    static bool allowChanges = true;
    static bool autoLoadRecording = true;
    static std::vector<std::string> cachedFiles;
    static bool filesLoaded = false;

    auto refreshFiles = []() { cachedFiles = ScriptEngine::ListScripts(); filesLoaded = true; };
    if (!filesLoaded) refreshFiles();

    bool dirty = (savedSnapshot != source.data());
    WorkspaceUI::BeginCard("ScriptWorkspace");
    WorkspaceUI::Heading("SCRIPT WORKSPACE", "Lua 5.4 runtime (All Engines & Raw ELF)");

    float halfW = std::max(ImGui::GetFontSize() * 7.f, (ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 14.f) * .36f);
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Name");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(halfW);
    TextInput("##ScriptName", name, sizeof(name));
    ImGui::SameLine();
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Scripts");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(halfW);
    std::string previewLabel = cachedFiles.empty() ? "Saved scripts..." : (std::string(name) + ".lua");
    if (ImGui::BeginCombo("##SavedScriptsCombo", previewLabel.c_str())) {
        for (const auto &stem : cachedFiles) {
            ImGui::PushID(stem.c_str());
            if (ImGui::Selectable((stem + ".lua").c_str(), stem == name)) {
                std::string err;
                std::string loaded = ScriptEngine::ReadScript(stem, err);
                if (err.empty()) {
                    ensureSourceCap(loaded.size());
                    snprintf(source.data(), source.size(), "%s", loaded.c_str());
                    snprintf(name, sizeof(name), "%s", stem.c_str());
                    savedSnapshot = loaded;
                    statusMsg = "Loaded " + stem + ".lua";
                } else statusMsg = err;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##LuaTemplatesCombo", "Templates")) {
        struct Tpl { const char *label; const char *body; };
        static const Tpl kTpls[] = {
            {"Native / Raw ELF Inspection",
             "-- Universal Native / Raw ELF template\n"
             "local eng = Native.engine()\n"
             "print('Primary:', eng.primary, eng.arch, string.format('0x%x', eng.base or 0))\n"
             "for i, s in ipairs(Native.symbols('', eng.primary, 15)) do\n"
             "  print(string.format('+0x%x (0x%x) %s', s.rva, s.address, s.name))\n"
             "end\n"},
            {"Memory & AOB Pattern Scan",
             "-- AOB scan + Memory read/patch template\n"
             "local hits = Native.aob('7F 45 4C 46', nil, 4)\n"
             "for i, h in ipairs(hits) do\n"
             "  print(i, string.format('va=0x%x off=0x%x hex=%s', h.address, h.offset, Memory.readHex(h.address, 8)))\n"
             "end\n"},
            {"ARM64 Inline Hook (Hook.attach)",
             "-- ARM64 inline hook (requires matching ARM64 target lib)\n"
             "local sym = Native.symbols('Update', nil, 1)[1]\n"
             "if sym and sym.address > 0 then\n"
             "  local id, err = Hook.attach(sym.address, function(ctx)\n"
             "    print(string.format('enter x0=0x%x x1=0x%x', ctx.x0, ctx.x1))\n"
             "  end)\n"
             "  print('Hook ID:', id, err)\n"
             "end\n"},
            {"Unreal Engine 4 / 5 (UE.*)",
             "-- Unreal Engine Lua bridge\n"
             "local st = UE.status()\n"
             "print('UE ready:', st and st.ready)\n"
             "local w = UE.world()\n"
             "print('World actors:', w and w.actor_count)\n"},
            {"Unity IL2CPP (Class / Object)",
             "-- Unity IL2CPP template\n"
             "print('Images:', #il2cpp.allImages())\n"
             "local app = Class('UnityEngine.Application')\n"
             "if app then print('Product:', app.productName or 'n/a') end\n"},
        };
        for (const auto &t : kTpls) {
            if (ImGui::Selectable(t.label)) {
                size_t n = std::strlen(t.body);
                ensureSourceCap(n);
                std::memcpy(source.data(), t.body, n + 1);
                statusMsg = std::string("Loaded template: ") + t.label;
            }
        }
        ImGui::EndCombo();
    }

    float editorH = std::max(ImGui::GetFontSize() * 8.f, ImGui::GetContentRegionAvail().y * .46f);
    TextInput("##LuaEditor", source.data(), source.size(), true, {-1, editorH});
    ImGui::TextColored(WorkspaceUI::Colors().dim, "API: Class, Type, Object, Method, il2cpp, tool, hook, setUpdateCallback, print");

    if (ImGui::Button("New Script")) {
        snprintf(name, sizeof(name), "script_%zu", cachedFiles.size() + 1);
        snprintf(source.data(), source.size(), "-- %s.lua\nprint('Hello from %s')\n", name, name);
        savedSnapshot.clear();
        statusMsg = std::string("New script: ") + name;
    }
    ImGui::SameLine();
    if (ImGui::Button("Save Script")) {
        std::string err;
        if (ScriptEngine::WriteScript(name, source.data(), err)) {
            savedSnapshot = source.data();
            statusMsg = std::string("Saved ") + name + ".lua";
            refreshFiles();
        } else {
            statusMsg = err;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Manage")) { refreshFiles(); ImGui::OpenPopup("ScriptFilesPopup"); }
    if (ImGui::BeginPopup("ScriptFilesPopup")) {
        ImGui::TextDisabled("Manage %s.lua", name);
        ImGui::Separator();
        TextInput("Rename to", renameBuf, sizeof(renameBuf));
        if (ImGui::Button("Rename")) {
            std::string err;
            if (ScriptEngine::RenameScript(name, renameBuf, err)) {
                snprintf(name, sizeof(name), "%s", renameBuf);
                refreshFiles();
                statusMsg = std::string("Renamed to ") + name + ".lua";
                ImGui::CloseCurrentPopup();
            } else statusMsg = err;
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete")) {
            std::string err;
            if (ScriptEngine::DeleteScript(name, err)) {
                refreshFiles();
                statusMsg = std::string("Deleted ") + name + ".lua";
                ImGui::CloseCurrentPopup();
            } else statusMsg = err;
        }
        ImGui::EndPopup();
    }
    WorkspaceUI::NextControl(ImGui::GetFontSize() * 22.f);
    ImGui::BeginDisabled(Job().active || Core::Shared().busy.load());
    WorkspaceUI::PushProminentButton();
    if (ImGui::Button("Run Script")) {
        std::string code(source.data());
        bool mut = allowChanges;
        Start([code, mut](std::atomic<bool> &cancel) {
            return Json{{"status", ScriptEngine::Run(code, mut, cancel)}};
        }, [](const Json &r) {
            statusMsg = r.value("error", r.value("status", "Done"));
        });
    }
    WorkspaceUI::PopProminentButton();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Stop") && Job().active) Job().cancel = true;
    ImGui::SameLine();
    ImGui::BeginDisabled(!ScriptEngine::HasUpdateCallback());
    if (ImGui::Button("Stop Update")) { ScriptEngine::StopUpdate(); statusMsg = "Update callback cleared."; }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Reset VM")) { ScriptEngine::ResetVM(); statusMsg = "Lua VM reset."; }

    WorkspaceUI::ToggleSwitch("swAllowScriptMut", "Allow mutations (patch / field writes)", &allowChanges);

    ImGui::TextColored(WorkspaceUI::Colors().dim, "Status");
    ImGui::SameLine();
    WorkspaceUI::StatusChip(dirty ? "not saved" : "saved", dirty ? WorkspaceUI::ChipTone::Warn : WorkspaceUI::ChipTone::Ok);
    if (Job().active) {
        ImGui::SameLine();
        WorkspaceUI::StatusChip("running", WorkspaceUI::ChipTone::Ok);
    }
    ImGui::SameLine();
    ImGui::TextWrapped("%s", statusMsg.c_str());

    WorkspaceUI::SectionLabel("CONSOLE LOG");
    if (ImGui::SmallButton("Clear Logs")) ScriptEngine::ClearLogs();
    ImGui::BeginChild("##LuaLogsScroll", {0, 0}, ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
    auto logs = ScriptEngine::GetLogs();
    if (logs.empty()) ImGui::TextDisabled("No console output yet.");
    for (const auto &line : logs)
        ImGui::TextUnformatted(line.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    WorkspaceUI::EndCard();
}

void DrawExplorer() {
    if (!Il2cpp::IsDumperReady()) {
        WorkspaceUI::BeginCard("ExplorerUnavailable");
        WorkspaceUI::Heading("EXPLORER", "Requires Unity IL2CPP runtime");
        ImGui::TextWrapped("Use Tools -> Symbols & Patcher / Engine Assets or Dumper for non-IL2CPP engines.");
        WorkspaceUI::EndCard();
        return;
    }
    static int explorerMode = 0; // 0 = Scene Hierarchy, 1 = Screen Scan (Images & Strings)
    static ImGuiTextFilter filter;
    static int maxDepth = 6;
    static bool showInactive = false;
    static std::string parentChain;
    static std::set<Il2CppObject *> expanded;
    static Il2CppObject *selectedGo = nullptr;

    ImGui::Checkbox("ESP Box", &gEspShowBox);
    ImGui::SameLine();
    ImGui::Checkbox("Line", &gEspShowLine);
    ImGui::SameLine();
    ImGui::Checkbox("Dist", &gEspShowDist);
    ImGui::SameLine();
    static const char *const kEspOrigins[] = {"Center", "Top", "Bottom"};
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetFontSize() * 5.6f, 74.f, 108.f));
    ImGui::Combo("##EspOrigin", &gEspOriginMode, kEspOrigins, 3);
    ImGui::SameLine();
    static const char *const kEspDistModes[] = {"Dist: Auto", "Dist: Center", "Dist: Cam"};
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetFontSize() * 7.2f, 92.f, 132.f));
    ImGui::Combo("##EspDistMode", &gEspDistMode, kEspDistModes, 3);
    {
        std::vector<EspCamListRow> camRows;
        int32_t curCamId = 0;
        std::string projLbl;
        {
            std::lock_guard<std::mutex> lock(gEspMtx);
            camRows = gEspCamList;
            curCamId = gEspSelectedCamId;
            projLbl = gEspActiveProjMode;
        }
        std::string camPreview = "Cam: Auto";
        if (curCamId == -1) camPreview = "Cam: Main";
        else if (curCamId > 0) {
            for (const auto &c : camRows)
                if (c.instanceId == curCamId) { camPreview = c.name; break; }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::clamp(ImGui::GetFontSize() * 8.2f, 108.f, 160.f));
        if (ImGui::BeginCombo("##EspCamPicker", camPreview.c_str())) {
            if (ImGui::Selectable("Cam: Auto (Layer)", curCamId == 0)) {
                std::lock_guard<std::mutex> lock(gEspMtx);
                gEspSelectedCamId = 0;
            }
            if (ImGui::Selectable("Cam: Default Main", curCamId == -1)) {
                std::lock_guard<std::mutex> lock(gEspMtx);
                gEspSelectedCamId = -1;
            }
            if (!camRows.empty()) ImGui::Separator();
            for (const auto &c : camRows) {
                char clbl[160]{};
                snprintf(clbl, sizeof(clbl), "%s%s [%d]##espcam", c.name.c_str(), c.isMain ? " *" : "", c.instanceId);
                if (ImGui::Selectable(clbl, curCamId == c.instanceId)) {
                    std::lock_guard<std::mutex> lock(gEspMtx);
                    gEspSelectedCamId = c.instanceId;
                }
            }
            ImGui::EndCombo();
        }
        if (!camRows.empty() || !projLbl.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(WorkspaceUI::Colors().dim, "%zu cam | %s", camRows.size(), projLbl.c_str());
        }
    }
    ImGui::Spacing();

    bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
    bool table = split && ImGui::BeginTable("ExplorerGrid", 2, ImGuiTableFlags_Resizable);
    if (table) {
        ImGui::TableSetupColumn("Hierarchy", ImGuiTableColumnFlags_WidthStretch, .54f);
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthStretch, .46f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
    }

    WorkspaceUI::BeginCard("ExplorerWorkspace", {0, table ? 0 : ImGui::GetContentRegionAvail().y * .56f});
    WorkspaceUI::Heading("SCENE HIERARCHY", "Live Unity GameObjects");
    ImGui::BeginDisabled(Job().active || Core::Shared().busy.load());
    if (ImGui::Button("Refresh")) {
        int depthLimit = maxDepth;
        bool includeInactive = showInactive;
        Start([depthLimit, includeInactive](std::atomic<bool> &cancel) -> Json {
            return Core::OnMain([depthLimit, includeInactive]() -> Json {
                std::vector<ExplorerNode> collected;
                auto *goClass = Il2cpp::FindClass("UnityEngine.GameObject");
                auto *tfClass = Il2cpp::FindClass("UnityEngine.Transform");
                auto *compClass = Il2cpp::FindClass("UnityEngine.Component");
                auto *objClass = Il2cpp::FindClass("UnityEngine.Object");
                if (!goClass || !tfClass) return {{"error", "UnityEngine GameObject/Transform unavailable."}};

                auto *getTfM = goClass->getMethod("get_transform", 0);
                auto *getNameM = objClass ? objClass->getMethod("get_name", 0) : nullptr;
                auto *getActiveM = goClass->getMethod("get_activeInHierarchy", 0);
                auto *getParentM = tfClass->getMethod("get_parent", 0);
                auto *getChildCountM = tfClass->getMethod("get_childCount", 0);
                auto *getChildM = tfClass->getMethod("GetChild", 1);
                auto *getCompsM = goClass->getMethod("GetComponents", 1);
                Il2CppObject *compTypeObj = compClass ? Il2cpp::GetTypeObject(Il2cpp::GetClassType(compClass)) : nullptr;

                std::vector<Il2CppObject *> roots;
                auto *sceneMgr = Il2cpp::FindClass("UnityEngine.SceneManagement.SceneManager");
                if (sceneMgr) {
                    auto *getActiveScene = sceneMgr->getMethod("GetActiveScene", 0);
                    auto *sceneClass = Il2cpp::FindClass("UnityEngine.SceneManagement.Scene");
                    auto *getRootGos = sceneClass ? sceneClass->getMethod("GetRootGameObjects", 0) : nullptr;
                    if (getActiveScene && getRootGos) {
                        Il2CppException *exc = nullptr;
                        auto *sceneObj = Il2cpp::RuntimeInvokeConvertArgs(getActiveScene, nullptr, nullptr, 0, &exc);
                        if (!exc && sceneObj) {
                            auto *unboxedScene = Il2cpp::GetUnboxedValue(sceneObj);
                            auto *arrObj = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(
                                Il2cpp::RuntimeInvokeConvertArgs(getRootGos, unboxedScene, nullptr, 0, &exc));
                            if (!exc && arrObj) {
                                uint32_t len = arrObj->length();
                                for (uint32_t i = 0; i < len && roots.size() < 256; ++i)
                                    if (arrObj->data[i]) roots.push_back(arrObj->data[i]);
                            }
                        }
                    }
                }
                if (roots.empty()) {
                    for (auto *go : Il2cpp::GC::FindObjects(goClass)) {
                        if (!go || !getTfM || !getParentM) continue;
                        Il2CppException *exc = nullptr;
                        auto *tf = Il2cpp::RuntimeInvokeConvertArgs(getTfM, go, nullptr, 0, &exc);
                        if (exc || !tf) continue;
                        auto *parent = Il2cpp::RuntimeInvokeConvertArgs(getParentM, tf, nullptr, 0, &exc);
                        if (!exc && !parent) {
                            roots.push_back(go);
                            if (roots.size() >= 128) break;
                        }
                    }
                }

                auto readStr = [](MethodInfo *m, Il2CppObject *inst) -> std::string {
                    if (!m || !inst) return "<unnamed>";
                    Il2CppException *e = nullptr;
                    auto *s = reinterpret_cast<Il2CppString *>(Il2cpp::RuntimeInvokeConvertArgs(m, inst, nullptr, 0, &e));
                    return (!e && s) ? s->to_string() : "<unnamed>";
                };

                std::function<void(Il2CppObject *, Il2CppObject *, int)> walk = [&](Il2CppObject *go, Il2CppObject *parentTf, int depth) {
                    if (!go || depth > depthLimit || collected.size() >= 600) return;
                    Il2CppException *exc = nullptr;
                    bool active = true;
                    if (getActiveM) {
                        auto *actBox = Il2cpp::RuntimeInvokeConvertArgs(getActiveM, go, nullptr, 0, &exc);
                        if (!exc && actBox) active = Il2cpp::GetUnboxedValue<bool>(actBox);
                    }
                    if (!includeInactive && !active) return;

                    auto *tf = getTfM ? Il2cpp::RuntimeInvokeConvertArgs(getTfM, go, nullptr, 0, &exc) : nullptr;
                    if (!tf) return;
                    int childCount = 0;
                    if (getChildCountM) {
                        auto *cc = Il2cpp::RuntimeInvokeConvertArgs(getChildCountM, tf, nullptr, 0, &exc);
                        if (!exc && cc) childCount = Il2cpp::GetUnboxedValue<int32_t>(cc);
                    }

                    ExplorerNode node;
                    node.go = go;
                    node.tf = tf;
                    node.parentTf = parentTf;
                    node.goOwner = Il2cpp::GC::RetainObject(go);
                    node.tfOwner = Il2cpp::GC::RetainObject(tf);
                    node.name = readStr(getNameM, go);
                    node.active = active;
                    node.depth = depth;
                    node.childCount = childCount;

                    if (getCompsM && compTypeObj) {
                        Il2CppObject *args[] = {compTypeObj};
                        Il2CppException *ce = nullptr;
                        auto *comps = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(
                            Il2cpp::RuntimeInvokeConvertArgs(getCompsM, go, args, 1, &ce));
                        if (!ce && comps) {
                            uint32_t clen = std::min<uint32_t>(comps->length(), 24);
                            for (uint32_t c = 0; c < clen; ++c) {
                                if (auto *comp = comps->data[c]) {
                                    node.components.emplace_back(comp->klass->getName(), Il2cpp::GC::RetainObject(comp));
                                }
                            }
                        }
                    }

                    collected.push_back(std::move(node));
                    if (depth < depthLimit && getChildM) {
                        auto *intClass = Il2cpp::FindClass("System.Int32");
                        for (int c = 0; c < childCount && collected.size() < 600; ++c) {
                            Il2CppObject *idxObj = intClass ? ValueType<int32_t>{c}.box(intClass) : nullptr;
                            if (!idxObj) break;
                            Il2CppObject *cargs[] = {idxObj};
                            Il2CppException *ce = nullptr;
                            auto *childTf = Il2cpp::RuntimeInvokeConvertArgs(getChildM, tf, cargs, 1, &ce);
                            if (ce || !childTf) continue;
                            auto *getGoM = tfClass->getMethod("get_gameObject", 0);
                            auto *childGo = getGoM ? Il2cpp::RuntimeInvokeConvertArgs(getGoM, childTf, nullptr, 0, &ce) : nullptr;
                            if (!ce && childGo) walk(childGo, tf, depth + 1);
                        }
                    }
                };

                for (auto *rootGo : roots) walk(rootGo, nullptr, 0);
                {
                    std::lock_guard<std::mutex> lock(gExplorerMtx);
                    gPendingExplorerNodes = std::move(collected);
                    return {{"count", gPendingExplorerNodes.size()}};
                }
            }, cancel);
        }, [](const Json &r) {
            gExplorerError = r.value("error", "");
            if (gExplorerError.empty()) {
                std::lock_guard<std::mutex> lock(gExplorerMtx);
                gExplorerNodes = std::move(gPendingExplorerNodes);
                gPendingExplorerNodes.clear();
                gPendingExplorerNodes.shrink_to_fit();
                gExplorerStatus = std::to_string(gExplorerNodes.size()) + " objects";
            }
        });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear##ExpClr")) {
        std::lock_guard<std::mutex> lock(gExplorerMtx);
        gExplorerNodes.clear(); gExplorerNodes.shrink_to_fit();
        selectedGo = nullptr;
        expanded.clear();
        gExplorerStatus = "Cleared.";
        Il2cpp::GC::PruneRetained();
    }
    ImGui::SameLine();
    Keyboard::FilterDraw(filter, "##ObjFilter", ImGui::GetContentRegionAvail().x);
    WorkspaceUI::ToggleSwitch("swExpInactive", "Show inactive objects", &showInactive);
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x * 0.5f, ImGui::GetFontSize() * 10.f));
    ImGui::SliderInt("Max depth", &maxDepth, 1, 16);
    if (!gExplorerError.empty()) ImGui::TextColored(WorkspaceUI::Colors().danger, "%s", gExplorerError.c_str());
    else ImGui::TextColored(WorkspaceUI::Colors().dim, "%s", gExplorerStatus.empty() ? "Tap Refresh to snapshot loaded scenes." : gExplorerStatus.c_str());

    ImGui::BeginChild("SceneObjects", {0, 0}, ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
    bool filtering = filter.IsActive();
    int skipAboveDepth = -1;
    ExplorerNode *selectedNode = nullptr;
    for (size_t i = 0; i < gExplorerNodes.size(); ++i) {
        auto &n = gExplorerNodes[i];
        if (selectedGo == n.go) selectedNode = &n;
        if (!filtering) {
            if (skipAboveDepth >= 0 && n.depth > skipAboveDepth) continue;
            skipAboveDepth = -1;
        } else if (!filter.PassFilter(n.name.c_str())) {
            continue;
        }
        bool isExpanded = expanded.count(n.go) != 0;
        if (!filtering && n.childCount > 0 && !isExpanded) skipAboveDepth = n.depth;

        ImGui::PushID(static_cast<int>(i));
        float indent = filtering ? 0.f : n.depth * ImGui::GetFontSize() * 0.85f;
        if (indent > 0.f) ImGui::Indent(indent);

        if (n.childCount > 0 && !filtering) {
            if (ImGui::SmallButton(isExpanded ? "-" : "+")) {
                if (isExpanded) expanded.erase(n.go); else expanded.insert(n.go);
            }
            ImGui::SameLine();
        }
        if (!n.active) ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
        char rowLbl[320];
        if (n.childCount > 0) snprintf(rowLbl, sizeof(rowLbl), "%s (%d)", n.name.c_str(), n.childCount);
        else snprintf(rowLbl, sizeof(rowLbl), "%s", n.name.c_str());
        if (ImGui::Selectable(rowLbl, selectedGo == n.go)) {
            selectedGo = n.go;
            selectedNode = &n;
            std::string chain = n.name;
            Il2CppObject *curTf = n.parentTf;
            for (int step = 0; step < 32 && curTf; ++step) {
                auto it = std::find_if(gExplorerNodes.begin(), gExplorerNodes.end(),
                    [curTf](const ExplorerNode &cand) { return cand.tf == curTf; });
                if (it == gExplorerNodes.end()) break;
                chain = it->name + " / " + chain;
                curTf = it->parentTf;
            }
            parentChain = chain;
        }
        if (!n.active) ImGui::PopStyleColor();
        if (indent > 0.f) ImGui::Unindent(indent);
        ImGui::PopID();
    }
    ImGui::EndChild();
    WorkspaceUI::EndCard();

    if (table) ImGui::TableNextColumn();
    WorkspaceUI::BeginCard("ExplorerDetailCard");
    WorkspaceUI::Heading("OBJECT");
    if (selectedNode) {
        auto &n = *selectedNode;
        auto kv = [&](const char *k, const char *v) {
            ImGui::TextColored(WorkspaceUI::Colors().dim, "%-10s", k);
            ImGui::SameLine();
            ImGui::TextWrapped("%s", v);
        };
        kv("Name", n.name.c_str());
        kv("Level", std::to_string(n.depth).c_str());
        kv("Children", std::to_string(n.childCount).c_str());
        ImGui::TextColored(WorkspaceUI::Colors().dim, "%-10s", "State");
        ImGui::SameLine();
        WorkspaceUI::StatusChip(n.active ? "active" : "inactive", n.active ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Neutral);

        WorkspaceUI::SectionLabel("PATH");
        ImGui::BeginChild("ObjPathBox", {0, ImGui::GetFontSize() * 3.5f}, ImGuiChildFlags_Border);
        ImGui::TextWrapped("%s", parentChain.empty() ? n.name.c_str() : parentChain.c_str());
        ImGui::EndChild();

        bool isFollowing = false;
        bool isRef = false;
        size_t followedCount = 0;
        {
            std::lock_guard<std::mutex> lock(gEspMtx);
            followedCount = gFollowed.size();
            isFollowing = std::any_of(gFollowed.begin(), gFollowed.end(), [&](const FollowedObject &f) { return f.go == n.go; });
            isRef = gHasEspRef && gEspRef.go == n.go;
        }
        if (ImGui::Button(isFollowing ? "Unfollow" : "Follow overlay")) {
            std::lock_guard<std::mutex> lock(gEspMtx);
            if (isFollowing) {
                gFollowed.erase(std::remove_if(gFollowed.begin(), gFollowed.end(),
                    [&](const FollowedObject &f) { return f.go == n.go; }), gFollowed.end());
                if (gFollowed.empty()) gEspSnapshot.clear();
            } else if (gFollowed.size() < 32) {
                gFollowed.push_back({n.goOwner, n.tfOwner, n.go, n.tf, n.name, 0});
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(isRef ? "Clear Ref" : "Set Dist Ref")) {
            std::lock_guard<std::mutex> lock(gEspMtx);
            if (isRef) {
                gHasEspRef = false;
                gEspRef = {};
            } else {
                gEspRef = {n.goOwner, n.tfOwner, n.go, n.tf, n.name, 0};
                gHasEspRef = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Inspect GO")) {
            auto &tab = Tool::OpenNewTabFromClass(n.go->klass);
            tab.setJsonObject(n.go);
            tab.setOpenedTab = true;
            Tool::SwitchToToolsTab();
        }
        ImGui::SameLine();
        if (ImGui::Button(n.active ? "Deactivate" : "Activate")) {
            auto goPtr = n.goOwner;
            bool targetActive = !n.active;
            Start([goPtr, targetActive](std::atomic<bool> &cancel) -> Json {
                return Core::OnMain([goPtr, targetActive]() -> Json {
                    auto *m = goPtr->klass->getMethod("SetActive", 1);
                    if (!m) return {{"error", "SetActive unavailable."}};
                    auto *boolClass = Il2cpp::FindClass("System.Boolean");
                    Il2CppObject *arg = boolClass ? ValueType<uint8_t>{static_cast<uint8_t>(targetActive ? 1 : 0)}.box(boolClass) : nullptr;
                    Il2CppObject *args[] = {arg};
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvokeConvertArgs(m, goPtr.get(), args, 1, &exc);
                    return exc ? Json{{"error", "SetActive threw exception."}} : Json{{"ok", true}};
                }, cancel);
            }, [selectedNode, targetActive](const Json &r) {
                if (!r.contains("error") && selectedNode) {
                    selectedNode->active = targetActive;
                }
                else if (r.contains("error")) gExplorerError = r["error"].get<std::string>();
            });
        }
        if (followedCount > 0) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear Follow")) ClearFollowedGameObjects();
        }
        if (!n.components.empty()) {
            WorkspaceUI::SectionLabel("COMPONENTS");
            for (size_t c = 0; c < n.components.size(); ++c) {
                ImGui::PushID(static_cast<int>(c));
                if (ImGui::SmallButton(("Inspect: " + n.components[c].first).c_str())) {
                    auto *comp = n.components[c].second.get();
                    auto &tab = Tool::OpenNewTabFromClass(comp->klass);
                    tab.setJsonObject(comp);
                    tab.setOpenedTab = true;
                    Tool::SwitchToToolsTab();
                }
                WorkspaceUI::NextControl(ImGui::GetFontSize() * 11.f);
                ImGui::PopID();
            }
        }
    } else {
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Select an object on the left to inspect its path, state, and components.");
    }
    WorkspaceUI::EndCard();
    if (table) ImGui::EndTable();
}

void DrawPatches() {
    if (!Il2cpp::IsDumperReady()) {
        WorkspaceUI::BeginCard("PatchesUnavailable");
        WorkspaceUI::Heading("PATCHES", "Use Tools -> Symbols & Patcher for native ELF functions");
        ImGui::TextWrapped("Managed IL2CPP method patches are only active on Unity IL2CPP titles.");
        WorkspaceUI::EndCard();
        return;
    }
    FieldPatches::Draw();
    static MethodInfo *selectedPatch = nullptr;
    auto toHex = [](const std::vector<uint8_t> &bytes) {
        static const char *hex = "0123456789ABCDEF";
        std::string out;
        for (size_t i = 0; i < bytes.size(); ++i) {
            if (i) out += ' ';
            out += hex[bytes[i] >> 4];
            out += hex[bytes[i] & 15];
        }
        return out.empty() ? std::string("-") : out;
    };

    size_t manualActive = 0;
    for (const auto &entry : ClassesTab::oMap) if (!entry.second.bytes.empty()) ++manualActive;
    size_t totalPatches = patches.size() + manualActive;

    bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
    bool table = split && ImGui::BeginTable("PatchesGrid", 2, ImGuiTableFlags_Resizable);
    if (table) {
        ImGui::TableSetupColumn("ActivePatches", ImGuiTableColumnFlags_WidthStretch, .52f);
        ImGui::TableSetupColumn("PatchDetails", ImGuiTableColumnFlags_WidthStretch, .48f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
    }

    WorkspaceUI::BeginCard("PatchWorkspace", {0, table ? 0 : ImGui::GetContentRegionAvail().y * .55f});
    WorkspaceUI::Heading("ACTIVE PATCHES");
    ImGui::TextColored(WorkspaceUI::Colors().dim, "%zu patches", totalPatches);
    ImGui::SameLine();
    ImGui::BeginDisabled(Core::Shared().busy.load());
    if (ImGui::SmallButton("Restore all")) RestoreAll();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Save")) { Tool::ConfigSavePatches(); Tool::ConfigSaveTraces(); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Load")) { Tool::ConfigLoadPatches(); Tool::ConfigLoadTraces(); }

    ImGui::BeginChild("PatchListBox", {0, 0}, ImGuiChildFlags_Border);
    for (const auto &entry : patches) {
        auto *method = entry.first;
        ImGui::PushID(method);
        std::string title = std::string(method->getClass()->getName()) + "::" + method->getName();
        if (ImGui::Selectable(title.c_str(), selectedPatch == method, ImGuiSelectableFlags_AllowOverlap,
                              {ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 10.f, 0})) {
            selectedPatch = method;
        }
        ImGui::SameLine();
        WorkspaceUI::StatusChip("redirect", WorkspaceUI::ChipTone::Warn);
        ImGui::SameLine();
        if (ImGui::SmallButton("Restore")) {
            if (entry.second.frida) {
                auto args = MethodArgs(method);
                Start([args](std::atomic<bool> &cancel) { return Core::Execute("restore_method_patch", args, LocalConfig(), cancel); },
                      [method](const Json &result) { if (!result.contains("error")) { patches.erase(method); SetOwned(method, false); } Outcome(result); });
            } else {
                auto id = entry.second.id;
                Start([id](std::atomic<bool> &cancel) { return Core::Execute("restore_patch", {{"patch_id", id}}, LocalConfig(), cancel); },
                      [method](const Json &result) { if (!result.contains("error")) { patches.erase(method); SetOwned(method, false); } Outcome(result); });
            }
        }
        ImGui::PopID();
    }
    for (auto &entry : ClassesTab::oMap) {
        if (entry.second.bytes.empty()) continue;
        auto *method = entry.first;
        ImGui::PushID(method);
        std::string title = std::string(method->getClass()->getName()) + "::" + method->getName();
        if (ImGui::Selectable(title.c_str(), selectedPatch == method, ImGuiSelectableFlags_AllowOverlap,
                              {ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 10.f, 0})) {
            selectedPatch = method;
        }
        ImGui::SameLine();
        WorkspaceUI::StatusChip("manual", WorkspaceUI::ChipTone::Neutral);
        ImGui::SameLine();
        if (ImGui::SmallButton("Restore")) {
            std::lock_guard<std::mutex> lock(ClassesTab::oMapMtx);
            if (method->methodPointer) {
                memcpy(method->methodPointer, entry.second.bytes.data(), entry.second.bytes.size());
                __builtin___clear_cache(reinterpret_cast<char *>(method->methodPointer),
                                        reinterpret_cast<char *>(method->methodPointer) + entry.second.bytes.size());
            }
            entry.second.bytes.clear();
            entry.second.patchedBytes.clear();
            entry.second.text.clear();
        }
        ImGui::PopID();
    }
    if (totalPatches == 0) ImGui::TextColored(WorkspaceUI::Colors().dim, "Applied patches and redirects appear here.");
    ImGui::EndChild();
    WorkspaceUI::EndCard();

    if (table) ImGui::TableNextColumn();
    WorkspaceUI::BeginCard("PatchDetailsCard");
    WorkspaceUI::Heading("PATCH DETAILS");
    if (selectedPatch && (patches.count(selectedPatch) || (ClassesTab::oMap.count(selectedPatch) && !ClassesTab::oMap[selectedPatch].bytes.empty()))) {
        auto kv = [&](const char *k, const char *v) {
            ImGui::TextColored(WorkspaceUI::Colors().dim, "%-10s", k);
            ImGui::SameLine();
            ImGui::TextWrapped("%s", v);
        };
        kv("Class", selectedPatch->getClass()->getFullName().c_str());
        kv("Method", selectedPatch->getName());
        char addrBuf[32]; snprintf(addrBuf, sizeof(addrBuf), "0x%llX", static_cast<unsigned long long>(selectedPatch->getAbsAddress()));
        kv("Address", addrBuf);
        if (patches.count(selectedPatch)) {
            kv("Kind", "redirect");
            kv("Target", patches[selectedPatch].label.c_str());
        } else {
            auto &orig = ClassesTab::oMap[selectedPatch];
            kv("Kind", "manual");
            kv("Note", orig.text.empty() ? "-" : orig.text.c_str());
            WorkspaceUI::SectionLabel("ORIGINAL");
            ImGui::BeginChild("PatchOrig", {0, ImGui::GetFontSize() * 3.5f}, ImGuiChildFlags_Border);
            ImGui::TextWrapped("%s", toHex(orig.bytes).c_str());
            ImGui::EndChild();
            WorkspaceUI::SectionLabel("PATCHED");
            ImGui::BeginChild("PatchNew", {0, ImGui::GetFontSize() * 3.5f}, ImGuiChildFlags_Border);
            ImGui::TextWrapped("%s", toHex(orig.patchedBytes).c_str());
            ImGui::EndChild();
        }
    } else {
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Select a patch on the left to inspect its bytes and metadata.");
    }
    WorkspaceUI::EndCard();
    if (table) ImGui::EndTable();
}

void DrawTrace() {
    if (!Il2cpp::IsDumperReady()) {
        WorkspaceUI::BeginCard("TraceUnavailable");
        WorkspaceUI::Heading("TRACE", "Use Tools -> Symbols & Patcher -> Trace Calls");
        ImGui::TextWrapped("Managed IL2CPP method tracer is only active on Unity IL2CPP titles.");
        WorkspaceUI::EndCard();
        return;
    }
    static MethodInfo *selectedMethod = nullptr;
    std::vector<HookerData *> allTraced;
    std::vector<HookerData *> sortedHooker;
    {
        std::lock_guard<std::mutex> lock(hookerMtx);
        for (auto &[addr, data] : hookerMap) {
            if (!data.method) continue;
            allTraced.push_back(&data);
            if (data.hitCount > 0) sortedHooker.push_back(&data);
        }
    }
    if (ReferenceUI::traceSortByHits) {
        std::sort(sortedHooker.begin(), sortedHooker.end(),
                  [](const HookerData *a, const HookerData *b) { return a->hitCount > b->hitCount; });
    }

    bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
    bool table = split && ImGui::BeginTable("TraceGrid", 2, ImGuiTableFlags_Resizable);
    if (table) {
        ImGui::TableSetupColumn("TracedMethods", ImGuiTableColumnFlags_WidthStretch, .48f);
        ImGui::TableSetupColumn("TraceInspect", ImGuiTableColumnFlags_WidthStretch, .52f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
    }

    WorkspaceUI::BeginCard("TraceWorkspace", {0, table ? 0 : ImGui::GetContentRegionAvail().y * .52f});
    WorkspaceUI::Heading("TRACED METHODS");
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Count: %zu (active hits: %zu)", allTraced.size(), sortedHooker.size());
    if (ImGui::SmallButton("Restore No Hit")) {
        std::vector<MethodInfo *> noHit;
        for (auto *v : allTraced) if (v->hitCount == 0 && !v->scriptOwned) noHit.push_back(v->method);
        for (auto *m : noHit) Tool::ToggleHooker(m, 0);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Restore Any Hit")) {
        std::vector<MethodInfo *> anyHit;
        for (auto *v : sortedHooker) if (!v->scriptOwned) anyHit.push_back(v->method);
        for (auto *m : anyHit) Tool::ToggleHooker(m, 0);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Save Traces")) Tool::ConfigSaveTraces();

    ImGui::Checkbox("Sort by Hits", &ReferenceUI::traceSortByHits);
    ImGui::SameLine();
    ImGui::Checkbox("Class Name", &ReferenceUI::traceDisplayClass);
    ImGui::SameLine();
    ImGui::Checkbox("Address", &ReferenceUI::traceDisplayAddress);

    ImGui::BeginChild("TracerList", {0, 0}, ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
    if (sortedHooker.empty()) {
        ImGui::TextColored(WorkspaceUI::Colors().warn, "No traced method has been called yet.");
    } else {
        for (auto *v : sortedHooker) {
            ImGui::PushID(v->method);
            char rowText[256];
            if (ReferenceUI::traceDisplayClass)
                snprintf(rowText, sizeof(rowText), "%s::%s", v->method->getClass()->getName(), v->method->getName());
            else
                snprintf(rowText, sizeof(rowText), "%s", v->method->getName());

            char hitBadge[32];
            snprintf(hitBadge, sizeof(hitBadge), "%d hits", v->hitCount);
            if (ImGui::Selectable(rowText, selectedMethod == v->method, ImGuiSelectableFlags_AllowOverlap,
                                  {ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 5.5f, 0})) {
                selectedMethod = v->method;
            }
            if (ImGui::IsItemHeld()) {
                Tool::OpenNewTabFromClass(v->method->getClass()).setOpenedTab = true;
                Tool::SwitchToToolsTab();
            }
            ImGui::SameLine();
            WorkspaceUI::StatusChip(hitBadge, WorkspaceUI::ChipTone::Ok);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    WorkspaceUI::EndCard();

    if (table) ImGui::TableNextColumn();
    WorkspaceUI::BeginCard("TraceDetailCard");
    WorkspaceUI::Heading("CALL LOG / INSPECTOR");
    if (selectedMethod) {
        auto &tab = Tool::GetFirstTab();
        auto *klass = selectedMethod->getClass();
        ImGui::Text("%s::%s", klass->getName(), selectedMethod->getName());
        if (ReferenceUI::traceDisplayAddress) {
            ImGui::SameLine();
            ImGui::TextDisabled("(0x%llX)", static_cast<unsigned long long>(selectedMethod->getAbsAddress()));
        }
        if (ImGui::SmallButton("Open Class in Tools")) {
            auto &newTab = Tool::OpenNewTabFromClass(klass);
            newTab.setOpenedTab = true;
            Tool::SwitchToToolsTab();
        }
        ImGui::Separator();
        tab.MethodViewer(klass, selectedMethod, tab.getCachedParams(selectedMethod));
    } else {
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Select a traced method on the left to inspect hits & call parameters (or hold to jump to Tools).");
    }
    WorkspaceUI::EndCard();
    if (table) ImGui::EndTable();
}
void RestoreAll() {
    // Snapshot owned changes on the render thread, restore on a worker, then
    // clear the ledgers back on the render thread (matches per-item Restore).
    std::vector<std::pair<MethodInfo *, uint64_t>> patchSnapshot;
    for (auto &entry : patches) patchSnapshot.emplace_back(entry.first, entry.second.id);
    std::vector<std::pair<MethodInfo *, uint64_t>> hookSnapshot;
    for (auto &entry : hooks) hookSnapshot.emplace_back(entry.first, entry.second);

    Start([patchSnapshot, hookSnapshot](std::atomic<bool> &cancel) -> Json {
        if (FieldPatches::Active()) {
            auto fields = Core::OnMain([]() -> Json {
                FieldPatches::RestoreAllOnMain();
                return {{"ok", true}};
            }, cancel);
            if (fields.contains("error")) return fields;
        }
        Json patchOk = Json::array(), hookOk = Json::array();
        int restored = 0, failed = 0;
        for (size_t i = 0; i < patchSnapshot.size() && !cancel; ++i) {
            auto r = Core::Execute("restore_patch", {{"patch_id", patchSnapshot[i].second}}, LocalConfig(), cancel);
            if (r.contains("error")) ++failed; else { patchOk.push_back(i); ++restored; }
        }
        for (size_t i = 0; i < hookSnapshot.size() && !cancel; ++i) {
            auto r = Core::TraceTool("untrace_method", {{"trace_id", hookSnapshot[i].second}}, cancel);
            if (r.contains("error")) ++failed; else { hookOk.push_back(i); ++restored; }
        }
        {
            std::lock_guard<std::mutex> lock(ClassesTab::oMapMtx);
            for (auto &entry : ClassesTab::oMap) {
                if (cancel) break;
                auto &o = entry.second;
                if (!o.bytes.empty() && entry.first->methodPointer) {
                    memcpy(entry.first->methodPointer, o.bytes.data(), o.bytes.size());
                    __builtin___clear_cache(reinterpret_cast<char *>(entry.first->methodPointer),
                                            reinterpret_cast<char *>(entry.first->methodPointer) + o.bytes.size());
                    o.bytes.clear(); o.patchedBytes.clear(); o.text.clear();
                    ++restored;
                }
            }
        }
        std::vector<MethodInfo *> hooked;
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            for (auto &entry : hookerMap) if (entry.second.method) hooked.push_back(entry.second.method);
        }
        for (auto m : hooked) {
            if (cancel) break;
            if (Tool::ToggleHooker(m, 0, true)) ++restored; else ++failed;
        }
        return Json{{"patch_ok", patchOk}, {"hook_ok", hookOk}, {"restored", restored}, {"failed", failed}};
    }, [patchSnapshot, hookSnapshot](const Json &result) {
        for (auto &idx : result.value("patch_ok", Json::array())) {
            auto m = patchSnapshot[idx.get<size_t>()].first; patches.erase(m); SetOwned(m, false);
        }
        for (auto &idx : result.value("hook_ok", Json::array())) {
            auto m = hookSnapshot[idx.get<size_t>()].first; hooks.erase(m); hookResults.erase(m); SetOwned(m, false);
        }
        Outcome(result);
    });
}
bool HasOwnedChange(MethodInfo *method) {
    std::lock_guard<std::mutex> lock(ownedMutex);
    return ownedAddresses.count(method->methodPointer) != 0;
}
bool DrawPatchBanner(MethodInfo *method) {
    if (HasOwnedChange(method) && !patches.count(method)) { ImGui::TextWrapped("Restore the patch or detach the hook on the shared method address first."); return true; }
    if (hooks.count(method) || hookerMap.count(method->methodPointer)) {
        ImGui::TextWrapped("Detach the active hook or trace before patching this method."); return true;
    }
    if (Core::Shared().busy.load()) { ImGui::TextDisabled("Wait for the current AI or tool task."); return true; }
    if (patches.count(method)) {
        ImGui::TextWrapped("Active %s.", patches.at(method).label.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Restore##RefPatch")) {
            auto id = patches.at(method).id;
            Start([id](std::atomic<bool> &cancel) { return Core::Execute("restore_patch", {{"patch_id", id}}, LocalConfig(), cancel); },
                  [method](const Json &result) { if (!result.contains("error")) { patches.erase(method); SetOwned(method, false); } Outcome(result); });
        }
        return true;
    }
    return false;
}
bool DrawPatchExtras(MethodInfo *method, bool openAdvanced) {
    static char hex[513] = {};
    ImGuiTreeNodeFlags advFlags = openAdvanced ? ImGuiTreeNodeFlags_DefaultOpen : 0;
    if (!ImGui::CollapsingHeader("Redirect / Manual hex", advFlags)) return false;
    ImGui::Indent(6.f);
    auto lower = [](std::string text) {
        for (char &ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return text;
    };
    auto signature = [](MethodInfo *m) { return Il2cpp::GetMethodSignature(m); };
    auto fullName = [&](MethodInfo *m) {
        auto *c = m->getClass();
        return std::string(c->getImage()->getName()) + " / " + Core::Native::Name(c) + "::" + signature(m);
    };
    // A redirect overwrites A's entry with a branch into B, so B runs with A's live
    // registers. Safe targets match A's static/instance kind, return type and argument
    // types. An instance target on A's class (or a parent) can reuse A's object as its
    // 'this'; an instance target on any other class is still listed but must be given a
    // pinned B instance, because A's object is not a valid 'this' for it.
    const bool canAdaptCoroutine = Core::CanAdaptCoroutineRedirect(method);
    auto thisCompatible = [&](MethodInfo *candidate) {
        return !Il2cpp::GetIsMethodStatic(method) &&
               Il2cpp::IsClassParentOf(method->getClass(), candidate->getClass());
    };
    auto redirectSafe = [&](MethodInfo *candidate) {
        if (RedirectCompatible(method, candidate)) return true;
        if (!canAdaptCoroutine || !candidate || !candidate->methodPointer ||
            candidate->methodPointer == method->methodPointer || Il2cpp::GetIsMethodGeneric(candidate) ||
            Il2cpp::GetIsMethodInflated(candidate)) return false;
        const auto count = Il2cpp::GetMethodParamCount(candidate);
        if (count > 16) return false;
        for (uint32_t i = 0; i < count; ++i) {
            auto *type = Il2cpp::GetMethodParam(candidate, i);
            if (!type || type->byref) return false;
        }
        return true;
    };
    struct ClassEntry { Il2CppClass *klass; std::string label, lower; };
    struct Draft {
        MethodInfo *target = nullptr;
        ClassesTab::ParamValue instance;
        bool passThis = true;
        Il2CppClass *browseClass = nullptr;
        std::string classQuery, methodQuery, cachedClassQuery, cachedMethodQuery;
        std::string targetArguments = "[]";
        std::vector<size_t> classMatches;
        std::vector<MethodInfo *> compatibleMethods;
        std::vector<MethodInfo *> methods;
        bool resultsDirty = true;
        bool classesDirty = true, methodsDirty = true;
    };
    static std::vector<ClassEntry> classes;
    static std::unordered_map<Il2CppClass *, std::vector<MethodInfo *>> methodsByClass;
    static std::unordered_map<MethodInfo *, Draft> drafts;
    static size_t indexedCount = 0;
    auto &draft = drafts[method];

    ImGui::TextWrapped(canAdaptCoroutine
        ? "Coroutine redirect can call B with its own arguments. If B returns no iterator, A completes immediately."
        : "Redirect A -> B. B takes over A's entry and receives A's arguments.");
    if (ImGui::Button(draft.target ? "Change redirect target" : "Choose redirect target")) {
        // Index methods (for the right-hand column) from the flat method table, but
        // build the class list from the runtime's full per-image enumeration so the
        // picker shows every class the scan tools see, not just those with a
        // method whose native body resolved.
        if (indexedCount != g_Methods.size() || classes.empty()) {
            classes.clear(); methodsByClass.clear();
            for (auto *candidate : g_Methods) {
                if (!candidate || !candidate->methodPointer || !candidate->getClass()) continue;
                methodsByClass[candidate->getClass()].push_back(candidate);
            }
            for (auto *img : Il2cpp::GetImages())
                for (auto *c : Il2cpp::GetClasses(img)) {
                    if (!c) continue;
                    std::string label = Core::Native::Name(c);
                    classes.push_back({c, label, lower(label)});
                }
            std::sort(classes.begin(), classes.end(), [](const ClassEntry &a, const ClassEntry &b) { return a.label < b.label; });
            indexedCount = g_Methods.size();
            for (auto &entry : drafts) entry.second.classesDirty = entry.second.methodsDirty = true;
        }
        draft.browseClass = draft.target ? draft.target->getClass() : method->getClass();
        auto ownMethods = methodsByClass.find(draft.browseClass);
        if (ownMethods == methodsByClass.end() ||
            std::none_of(ownMethods->second.begin(), ownMethods->second.end(), redirectSafe)) {
            draft.browseClass = nullptr;
        }
        draft.classesDirty = draft.methodsDirty = true;
        ImGui::OpenPopup("Choose redirect target");
    }
    const bool adaptedTarget = draft.target && canAdaptCoroutine && !RedirectCompatible(method, draft.target);
    if (draft.target) {
        ImGui::TextWrapped("Target B: %s", fullName(draft.target).c_str());
        if (Il2cpp::GetIsMethodStatic(draft.target)) {
            ImGui::TextDisabled(adaptedTarget ? "Static B uses no instance." : "Static B receives A's arguments.");
        } else if (thisCompatible(draft.target)) {
            ImGui::Checkbox("Use current A instance for B", &draft.passThis);
            if (draft.passThis) {
                ImGui::TextDisabled("B instance (this): the live caller of A.");
            } else {
                Tool::GetFirstTab().InlineObjectSelector("RedirectBInstance", draft.target->getClass(),
                                                         "B instance (this)", draft.instance, false, nullptr);
                if (!draft.instance.object)
                    ImGui::TextDisabled("Pick a B instance, or re-check 'Use current A instance for B'.");
            }
        } else {
            // B lives on an unrelated class: A's object is not a valid B 'this', so a
            // concrete B instance is mandatory before the redirect can be applied.
            draft.passThis = false;
            ImGui::TextDisabled("B is on a different class; A's instance cannot be reused. Pick a B instance:");
            Tool::GetFirstTab().InlineObjectSelector("RedirectBInstance", draft.target->getClass(),
                                                     "B instance (this)", draft.instance, false, nullptr);
            if (!draft.instance.object)
                ImGui::TextDisabled("Pick a B instance to enable Apply redirect.");
        }
    }
    if (adaptedTarget && Il2cpp::GetMethodParamCount(draft.target) > 0)
        Keyboard::InputString("B arguments (JSON)", "[]", draft.targetArguments);
    const auto &io = ImGui::GetIO();
    ImGui::SetNextWindowSize({std::min(1100.f, io.DisplaySize.x * .88f), std::min(640.f, io.DisplaySize.y * .74f)}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Choose redirect target", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextWrapped("From A: %s::%s", Core::Native::Name(method->getClass()).c_str(), method->getName());
        ImGui::TextWrapped(canAdaptCoroutine
            ? "Select a callable method. Targets with a different signature use the coroutine adapter."
            : "Targets accept A's arguments and return a compatible type.");
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = std::max(ImGui::GetFrameHeightWithSpacing() * 4.f,
                                      ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 1.6f);
        ImGui::BeginChild("RedirectClasses", {width * .46f, height}, ImGuiChildFlags_Border);
        Keyboard::InputString("##RClassSearch", "Find class...", draft.classQuery);
        if (draft.classesDirty || draft.cachedClassQuery != draft.classQuery) {
            draft.classMatches.clear(); const auto query = lower(draft.classQuery);
            for (size_t i = 0; i < classes.size(); ++i)
                if (query.empty() || classes[i].lower.find(query) != std::string::npos) draft.classMatches.push_back(i);
            draft.cachedClassQuery = draft.classQuery;
            draft.classesDirty = false;
            if (!draft.browseClass) draft.resultsDirty = true;
        }
        ImGui::TextDisabled("%zu classes", draft.classMatches.size());
        if (ImGui::Selectable("All classes", !draft.browseClass) && draft.browseClass) {
            draft.browseClass = nullptr;
            draft.methodsDirty = true;
        }
        ImGui::BeginChild("RedirectClassRows");
        ImGuiListClipper classClipper;
        classClipper.Begin(static_cast<int>(draft.classMatches.size()), ImGui::GetFrameHeightWithSpacing());
        while (classClipper.Step()) for (int row = classClipper.DisplayStart; row < classClipper.DisplayEnd; ++row) {
            const auto &entry = classes[draft.classMatches[row]];
            ImGui::PushID(entry.klass);
            if (ImGui::Selectable(entry.label.c_str(), draft.browseClass == entry.klass, 0, {0, ImGui::GetFrameHeight()})) {
                draft.browseClass = entry.klass; draft.methodsDirty = true;
            }
            ImGui::PopID();
        }
        ImGui::EndChild(); ImGui::EndChild(); ImGui::SameLine();
        ImGui::BeginChild("RedirectMethods", {0, height}, ImGuiChildFlags_Border);
        Keyboard::InputString("##RMethodSearch", "Find method...", draft.methodQuery);
        if (draft.methodsDirty) {
            draft.compatibleMethods.clear();
            auto collect = [&](const std::vector<MethodInfo *> &candidates) {
                std::copy_if(candidates.begin(), candidates.end(), std::back_inserter(draft.compatibleMethods), redirectSafe);
            };
            if (!draft.browseClass) collect(g_Methods);
            else if (auto found = methodsByClass.find(draft.browseClass); found != methodsByClass.end())
                collect(found->second);
            draft.methodsDirty = false;
            draft.resultsDirty = true;
        }
        if (draft.resultsDirty || draft.cachedMethodQuery != draft.methodQuery) {
            draft.methods.clear();
            const auto methodQuery = lower(draft.methodQuery);
            const auto classQuery = lower(draft.classQuery);
            const bool filterClass = !draft.browseClass && !classQuery.empty();
            for (auto *candidate : draft.compatibleMethods) {
                if (filterClass && lower(Core::Native::Name(candidate->getClass())).find(classQuery) == std::string::npos)
                    continue;
                if (methodQuery.empty() || lower(signature(candidate)).find(methodQuery) != std::string::npos)
                    draft.methods.push_back(candidate);
            }
            draft.cachedMethodQuery = draft.methodQuery;
            draft.resultsDirty = false;
        }
        ImGui::TextDisabled("%zu compatible methods", draft.methods.size());
        ImGui::BeginChild("RedirectMethodRows");
        ImGuiListClipper methodClipper;
        methodClipper.Begin(static_cast<int>(draft.methods.size()), ImGui::GetFrameHeightWithSpacing());
        while (methodClipper.Step()) for (int row = methodClipper.DisplayStart; row < methodClipper.DisplayEnd; ++row) {
            auto *candidate = draft.methods[row]; ImGui::PushID(candidate);
            const std::string label = draft.browseClass ? signature(candidate)
                : Core::Native::Name(candidate->getClass()) + "::" + signature(candidate);
            if (ImGui::Selectable(label.c_str(), draft.target == candidate, 0, {0, ImGui::GetFrameHeight()})) {
                if (draft.target != candidate) {
                    draft.instance = ClassesTab::ParamValue{};
                    draft.passThis = thisCompatible(candidate);
                    draft.targetArguments = "[]";
                }
                draft.target = candidate;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndChild(); ImGui::EndChild();
        if (ImGui::Button("Cancel", {-1, 0})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    const bool needInstance = draft.target && !Il2cpp::GetIsMethodStatic(draft.target) &&
                              !draft.passThis && !draft.instance.owner;
    ImGui::BeginDisabled(!draft.target || needInstance);
    if (ImGui::Button("Apply redirect"))
        ApplyRedirect(method, draft.target, draft.instance, draft.passThis, draft.targetArguments);
    ImGui::EndDisabled();
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Manual ARM64 hex bytes")) {
        ImGui::TextDisabled("Fallback: write raw ARM64 instruction bytes over A's entry.");
        TextInput("Hex bytes", hex, sizeof(hex));
        if (ImGui::Button("Apply manual bytes")) {
            std::string text(hex); text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }), text.end());
            if (text.empty() || text.size() % 8 || text.size() > 512 || text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                Outcome({{"error", "Enter 4..256 bytes of complete ARM64 instructions as hex."}});
            else {
                std::vector<unsigned char> bytes;
                for (size_t i = 0; i < text.size(); i += 2) bytes.push_back(static_cast<unsigned char>(std::stoul(text.substr(i, 2), nullptr, 16)));
                ApplyPatch(method, bytes, "manual hex");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Paste from clipboard")) {
            if (const char *clip = ImGui::GetClipboardText())
                snprintf(hex, sizeof(hex), "%s", clip);
        }
    }
    ImGui::Unindent(6.f);
    return false;
}
void DrawHooker(MethodInfo *method) {
    static char value[128] = "0";
    ImGui::TextWrapped("Runs the original method, then overrides its scalar return value. Detach to restore behavior.");
    if (size_t luaHooks = Frida::MethodHookCount(method)) {
        ImGui::TextColored(WorkspaceUI::Colors().accentText, "Active Lua script hooks on method: %zu", luaHooks);
        if (ImGui::SmallButton("Clear script hooks")) Frida::ClearMethodHooks(method);
        ImGui::Separator();
    }
    if (hooks.count(method)) {
        auto id = hooks.at(method);
        if (ImGui::Button("Detach return hook"))
            Start([id](std::atomic<bool> &cancel) { return Core::OnMain([id] { return Core::TraceTool("untrace_method", {{"trace_id", id}}); }, cancel); },
                  [method](const Json &result) { if (!result.contains("error")) { hooks.erase(method); hookResults.erase(method); SetOwned(method, false); } Outcome(result); });
        ImGui::SameLine();
        if (ImGui::Button("Read hook hits / registers"))
            Start([id](std::atomic<bool> &cancel) { return Core::Execute("trace_status", {{"trace_id", id}, {"limit", 8}}, LocalConfig(), cancel); },
                  [method](const Json &result) { hookResults[method] = result.dump(2); });
        if (hookResults.count(method)) {
            ImGui::BeginChild("HookSamples", {0, ImGui::GetFontSize() * 8}, ImGuiChildFlags_Border);
            ImGui::TextWrapped("%s", hookResults.at(method).c_str()); ImGui::EndChild();
        }
        return;
    }
    TextInput("Return value (JSON scalar)", value, sizeof(value));
    if (ImGui::Button("Install return hook")) {
        if (NativeConflict(method)) { Outcome({{"error", "Restore the patch or detach the trace first."}}); return; }
        auto args = MethodArgs(method);
        try { args["return_value"] = Json::parse(value); }
        catch (...) { Outcome({{"error", "Enter a JSON boolean, integer or decimal."}}); return; }
        std::string luaAfterStmt;
        const auto &rv = args["return_value"];
        auto *rt = method->getReturnType();
        const char *rtName = rt ? rt->getName() : "";
        if (rv.is_boolean()) luaAfterStmt = std::string("ctx.retval = ") + (rv.get<bool>() ? "1" : "0");
        else if (rv.is_number_float()) {
            luaAfterStmt = (rtName && std::strcmp(rtName, "System.Double") == 0)
                               ? ("ctx.return_q[1][1] = tool.bits64(" + rv.dump() + ")")
                               : ("ctx.return_q[1][1] = tool.bits32(" + rv.dump() + ")");
        } else if (rv.is_number()) luaAfterStmt = "ctx.retval = " + rv.dump();
        Start([args](std::atomic<bool> &cancel) { return Core::OnMain([args] { return Core::TraceTool("hook_method", args, true); }, cancel); },
              [method](const Json &result) {
                  if (result.contains("trace_id")) {
                      hooks[method] = result["trace_id"].get<uint64_t>();
                      SetOwned(method, true);
                  }
                  Outcome(result);
              });
    }
}
void DrawStaticFields(Il2CppClass *klass) {
    if (!ImGui::CollapsingHeader("Static Fields")) return;
    static std::map<FieldInfo *, std::string> results;
    static char edit[1024] = "0";
    int shown = 0;
    for (auto field : klass->getFields()) {
        auto flags = Il2cpp::GetFieldFlags(field);
        if (!(flags & 0x10)) continue;
        if (++shown > 256) { ImGui::TextDisabled("First 256 static fields shown."); break; }
        ImGui::PushID(field);
        ImGui::TextWrapped("%s %s", Util::extractTypeName(field->getType()).c_str(), field->getName());
        Json args = {{"class", Core::Native::Name(klass)}, {"image", klass->getImage()->getName()}, {"field", field->getName()}};
        if (ImGui::Button("Read")) Start([args](std::atomic<bool> &cancel) { return Core::Execute("read_field", args, LocalConfig(), cancel); },
            [field](const Json &result) { results[field] = result.dump(2); });
        if (!(flags & (0x20 | 0x40))) {
            ImGui::SameLine();
            if (ImGui::Button("Edit")) ImGui::OpenPopup("EditStaticField");
            if (ImGui::BeginPopup("EditStaticField")) {
                TextInput("JSON value", edit, sizeof(edit));
                if (ImGui::Button("Write field")) {
                    try {
                        args["value"] = Json::parse(edit);
                        std::string luaExpr = args["value"].is_null() ? "nil" : args["value"].dump();
                        std::string fname = field->getName() ? field->getName() : "";
                        Start([args](std::atomic<bool> &cancel) { return Core::Execute("write_field", args, LocalConfig(), cancel); },
                              [field](const Json &result) {
                                  results[field] = result.dump(2);
                              });
                        ImGui::CloseCurrentPopup();
                    } catch (...) { Outcome({{"error", "Enter a valid JSON value."}}); }
                }
                ImGui::EndPopup();
            }
        }
        if (results.count(field)) ImGui::TextWrapped("%s", results.at(field).c_str());
        ImGui::Separator(); ImGui::PopID();
    }
    if (!shown) ImGui::TextDisabled("No static fields in this class.");
}
bool IsUnityObjectAlive(Il2CppObject *object) {
    if (!object) return false;
    static std::once_flag initFlag;
    static Il2CppClass *unityObjKlass = nullptr;
    static FieldInfo *cachedPtrField = nullptr;
    static uintptr_t cachedPtrOffset = 0;
    static bool hasCachedPtr = false;
    std::call_once(initFlag, []() {
        unityObjKlass = Il2cpp::FindClass("UnityEngine.Object");
        if (unityObjKlass) {
            cachedPtrField = unityObjKlass->getField("m_CachedPtr");
            if (cachedPtrField) {
                cachedPtrOffset = Il2cpp::GetFieldOffset(cachedPtrField);
                hasCachedPtr = cachedPtrOffset >= sizeof(Il2CppObject);
            }
        }
    });
    if (!unityObjKlass || !hasCachedPtr) return true;
    const bool retained = static_cast<bool>(Il2cpp::GC::TryRetainedObject(object));
    Il2CppClass *klass = nullptr;
    if (retained) {
        klass = Il2cpp::GetObjectClass(object);
    } else if (!Core::Native::Read(reinterpret_cast<uintptr_t>(object), &klass, sizeof(klass))) {
        return false;
    }
    if (!klass) return false;
    if (!Il2cpp::IsClassParentOf(klass, unityObjKlass)) return true;
    uintptr_t nativePtr = 0;
    if (Core::Native::Read(reinterpret_cast<uintptr_t>(object) + cachedPtrOffset, &nativePtr, sizeof(nativePtr))) {
        return nativePtr != 0;
    }
    if (retained && Il2cpp::GetClassSize(klass) >= static_cast<int32_t>(cachedPtrOffset + sizeof(uintptr_t))) {
        std::memcpy(&nativePtr, reinterpret_cast<const uint8_t *>(object) + cachedPtrOffset, sizeof(nativePtr));
        return nativePtr != 0;
    }
    return retained;
}
bool ObjectReadable(Il2CppObject *object) {
    if (!object) return false;
    const uintptr_t rawObj = reinterpret_cast<uintptr_t>(object);
#if defined(__aarch64__)
    const uintptr_t untaggedObj = rawObj & 0x00FFFFFFFFFFFFFFULL;
#else
    const uintptr_t untaggedObj = rawObj;
#endif
    if (untaggedObj < 0x10000) return false;
    // A live GC lease is authoritative; memory/catalog probes validate unretained pointers.
    if (Il2cpp::GC::TryRetainedObject(object)) return true;
    if (!saferInspector) return true;
    Il2CppClass *klass = nullptr;
    if (!Core::Native::Read(rawObj, &klass, sizeof(klass)) || !klass) return false;
    const uintptr_t rawKlass = reinterpret_cast<uintptr_t>(klass);
#if defined(__aarch64__)
    const uintptr_t untaggedKlass = rawKlass & 0x00FFFFFFFFFFFFFFULL;
#else
    const uintptr_t untaggedKlass = rawKlass;
#endif
    if (untaggedKlass < 0x10000 || (untaggedKlass & (alignof(void *) - 1)) != 0) return false;

    static std::mutex catalogMutex;
    static std::unordered_set<Il2CppClass *> classes;
    static std::unordered_set<Il2CppImage *> images;
    static std::unordered_set<Il2CppClass *> validatedRuntimeClasses;
    static Il2CppAssembly **lastAssPtr = nullptr;
    static size_t lastAssCount = 0;
    static std::chrono::steady_clock::time_point built;
    static bool ready = false;

    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(catalogMutex);
    const bool assembliesChanged = Il2cpp::HasAssemblyCatalogChanged(lastAssPtr, lastAssCount);
    // Refresh periodically or immediately when new assemblies load.
    if (!ready || assembliesChanged || now - built > std::chrono::seconds(5)) {
        std::unordered_set<Il2CppClass *> freshClasses;
        std::unordered_set<Il2CppImage *> freshImages;
        auto liveImages = Il2cpp::GetImages(assembliesChanged);
        freshImages.reserve(liveImages.size() + 1);
        for (auto *image : liveImages) {
            if (!image) continue;
            freshImages.insert(image);
            for (auto *item : image->getClasses()) {
                if (item) freshClasses.insert(item);
            }
        }
        if (auto *corlib = Il2cpp::GetCorlib()) freshImages.insert(corlib);
        classes.swap(freshClasses);
        images.swap(freshImages);
        validatedRuntimeClasses.clear();
        built = now;
        ready = true;
    }
    if (classes.count(klass) != 0 || validatedRuntimeClasses.count(klass) != 0) return true;

    // Inflated generic classes (e.g. List<T>, Dictionary<K,V>), array classes (T[]),
    // and dynamically instantiated classes are not listed by il2cpp_image_get_class.
    // Validate them safely without assuming struct offsets by probing readable memory
    // before reading image/element_class/name via IL2CPP exports.
    auto hasReadableName = [](Il2CppClass *candidate) -> bool {
        if (!il2cpp_class_get_name) return true;
        const char *name = il2cpp_class_get_name(candidate);
        if (!name) return false;
        char first = 0;
        return Core::Native::Read(reinterpret_cast<uintptr_t>(name), &first, 1) && first != '\0';
    };
    uint8_t classProbe[128]{};
    if (!Core::Native::Read(rawKlass, classProbe, sizeof(classProbe))) return false;
    Il2CppImage *img = il2cpp_class_get_image ? il2cpp_class_get_image(klass) : nullptr;
    if (img && images.count(img) != 0 && hasReadableName(klass)) {
        validatedRuntimeClasses.insert(klass);
        return true;
    }
    if (il2cpp_class_get_element_class) {
        Il2CppClass *elem = il2cpp_class_get_element_class(klass);
        const uintptr_t rawElem = reinterpret_cast<uintptr_t>(elem);
#if defined(__aarch64__)
        const uintptr_t untaggedElem = rawElem & 0x00FFFFFFFFFFFFFFULL;
#else
        const uintptr_t untaggedElem = rawElem;
#endif
        if (elem && elem != klass && untaggedElem >= 0x10000 && (untaggedElem & (alignof(void *) - 1)) == 0) {
            bool elemValid = classes.count(elem) != 0 || validatedRuntimeClasses.count(elem) != 0;
            if (!elemValid) {
                uint8_t elemProbe[128]{};
                if (Core::Native::Read(rawElem, elemProbe, sizeof(elemProbe))) {
                    Il2CppImage *elemImg = il2cpp_class_get_image ? il2cpp_class_get_image(elem) : nullptr;
                    elemValid = elemImg && images.count(elemImg) != 0 && hasReadableName(elem);
                }
            }
            if (elemValid && hasReadableName(klass)) {
                validatedRuntimeClasses.insert(klass);
                return true;
            }
        }
    }
    if (il2cpp_class_get_parent) {
        Il2CppClass *parent = il2cpp_class_get_parent(klass);
        if (parent && parent != klass &&
            (classes.count(parent) != 0 || validatedRuntimeClasses.count(parent) != 0) &&
            hasReadableName(klass)) {
            validatedRuntimeClasses.insert(klass);
            return true;
        }
    }
    return false;
}
Il2CppObject *Invoke(MethodInfo *method, void *object, Il2CppObject **args, int count, bool mainThread) {
    auto call = [&] {
        Il2CppException *exception = nullptr;
        auto result = Il2cpp::RuntimeInvokeConvertArgs(method, object, args, count, &exception);
        if (exception) throw std::runtime_error(std::string("Managed exception in ") + method->getName());
        return result;
    };
    if (!mainThread) return call();
    if (disableMainCalls) throw std::runtime_error("Main-thread calls disabled in Settings.");
    std::atomic<bool> cancel{false};
    Il2CppObject *result = nullptr;
    auto status = Core::OnMain([&] { result = call(); return Json{{"called", true}}; }, cancel);
    if (status.contains("error")) throw std::runtime_error(status["error"].get<std::string>());
    return result;
}
void DrawOverlayTick() {
    ScriptEngine::TickUpdate(ImGui::GetIO().DeltaTime);
    ScriptEngine::DrawPopups();
}
UnityViewportMapping GetUnityViewportMapping() {
    return RefreshUnityViewportMapping();
}
std::vector<EspCameraInfo> EspEnumerateCameras() {
    return EspEnumerateCamerasImpl();
}
const EspCameraInfo *EspSelectCameraForLayer(const std::vector<EspCameraInfo> &cameras, int32_t layer, int32_t preferredCamId) {
    return EspSelectCameraForLayerImpl(cameras, layer, preferredCamId);
}
bool EspProjectWorld(const EspCameraInfo &ci, const UnityViewportMapping &viewMap, const EspVec3 &wp,
                     float &outNx, float &outNy, float &outZ, const char **outMode) {
    return EspProjectWorldImpl(ci, viewMap, wp, outNx, outNy, outZ, outMode);
}
bool EspQueryMergedBounds(Il2CppObject *go, const EspVec3 &worldPos, EspBounds &outBounds, bool &outHasDirect) {
    return EspQueryMergedBoundsImpl(go, worldPos, outBounds, outHasDirect);
}
const char *EspProjectionModeName() {
    return EspProjectionModeNameImpl();
}
EspRenderCameraCache EspGetRenderCameraCache() {
    std::lock_guard<std::mutex> lock(gEspMtx);
    return gEspRenderCamCache;
}
void EspUpdateRenderCameraCache(const EspCameraInfo &ci, const UnityViewportMapping &viewMap) {
    EspUpdateRenderCameraCacheImpl(ci, viewMap);
}
bool EspProjectWithCachedCamera(const EspRenderCameraCache &cam, const EspVec3 &wp,
                                float displayW, float displayH, float &outX, float &outY, float &outZ) {
    if (!cam.valid || !cam.hasVP || displayW <= 1.f || displayH <= 1.f) return false;
    float vpX = 0.f, vpY = 0.f, z = 0.f;
    if (!ProjectMatrixVP(cam.vpMat, cam.orthographic, cam.nearClip, cam.farClip, wp, vpX, vpY, z)) return false;
    float nx = cam.viewMap.ox + (cam.rect.x + vpX * cam.rect.w) * cam.viewMap.sx;
    float ny = cam.viewMap.oy + (1.0f - (cam.rect.y + vpY * cam.rect.h)) * cam.viewMap.sy;
    if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(z)) return false;
    float px = nx * displayW;
    float py = ny * displayH;
    EspAffineCalibration cal = EspGetAffineCalibration();
    if (cal.enabled) {
        float x = px, y = py;
        px = cal.a * x + cal.b * y + cal.tx;
        py = cal.c * x + cal.d * y + cal.ty;
    }
    outX = px;
    outY = py;
    outZ = z;
    return true;
}
void EspSetAffineCalibration(const EspAffineCalibration &cal) {
    std::lock_guard<std::mutex> lock(gEspMtx);
    gEspAffineCal = cal;
}
EspAffineCalibration EspGetAffineCalibration() {
    std::lock_guard<std::mutex> lock(gEspMtx);
    return gEspAffineCal;
}
void EspClearVisualCache() {
    gClearVisualCachePending.store(true, std::memory_order_release);
}
void TickEspOnMain() {
    TickEspOnMainImpl();
}
void DrawEspOverlay() {
    DrawEspOverlayImpl();
}
void ClearFollowedGameObjects() {
    std::lock_guard<std::mutex> lock(gEspMtx);
    gFollowed.clear();
    gFollowed.shrink_to_fit();
    gHasEspRef = false;
    gEspRef = {};
    gEspSnapshot.clear();
    gEspSnapshot.shrink_to_fit();
    gClearVisualCachePending.store(true, std::memory_order_release);
}
void FreeMemoryCaches() {
    gClearVisualCachePending.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(gExplorerMtx);
        gExplorerNodes.clear(); gExplorerNodes.shrink_to_fit();
        gPendingExplorerNodes.clear(); gPendingExplorerNodes.shrink_to_fit();
    }
    {
        std::lock_guard<std::mutex> lock(hookerMtx);
        HookerData::collectSet.clear();
    }
    ClassesTab::ClearScanCaches();
    Il2cpp::GC::CollectHint();
}
}
