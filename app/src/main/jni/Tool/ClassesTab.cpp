#include "WorkspaceUI.h"
#include "ClassesTab.h"
#include "ReferenceFeatures.h"
#include "FieldPatches.h"
#include "Includes/StartupLog.h"
#include "Menu/SurfaceOverlay.h"
#include "Tool/Core/Internal.h"
#include "Tool/Core/Native.h"
#include <future>
#include <array>
#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cmath>
#include <cstdlib>
#include <dlfcn.h>
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-tabledefs.h"
#include "Tool/Keyboard.h"
#include "Tool/Patcher.h"
#include "Tool/Tool.h"
#include "MethodLinkArguments.h"
#include "Tool/Util.h"
#include "Includes/Utils.h"
#include "imgui/imgui.h"
#include <mutex>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include "sstream"
#include <vector>

#include <frida-gum.h>
#include <inttypes.h>

extern "C" {
    cs_err _frida_cs_open(cs_arch arch, cs_mode mode, csh *handle);
    size_t _frida_cs_disasm(csh handle, const uint8_t *code, size_t code_size, uint64_t address, size_t count, cs_insn **insn);
    void _frida_cs_free(cs_insn *insn, size_t count);
    cs_err _frida_cs_close(csh *handle);
}

#define cs_open _frida_cs_open
#define cs_disasm _frida_cs_disasm
#define cs_free _frida_cs_free
#define cs_close _frida_cs_close

extern std::vector<Il2CppImage *> g_Images;
extern Il2CppImage *g_Image;

namespace {
std::string EnumConstantText(FieldInfo *field, int baseKind)
{
    const char *fName = field->getName();
    uint64_t raw = 0;
    Il2cpp::GetFieldStaticValue(field, &raw);
    char valBuf[64]{};
    switch (baseKind)
    {
    case IL2CPP_TYPE_I1:
        snprintf(valBuf, sizeof(valBuf), "%" PRId8 " (0x%02" PRIX8 ")", static_cast<int8_t>(raw), static_cast<uint8_t>(raw));
        break;
    case IL2CPP_TYPE_U1:
    case IL2CPP_TYPE_BOOLEAN:
        snprintf(valBuf, sizeof(valBuf), "%" PRIu8 " (0x%02" PRIX8 ")", static_cast<uint8_t>(raw), static_cast<uint8_t>(raw));
        break;
    case IL2CPP_TYPE_I2:
        snprintf(valBuf, sizeof(valBuf), "%" PRId16 " (0x%04" PRIX16 ")", static_cast<int16_t>(raw), static_cast<uint16_t>(raw));
        break;
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR:
        snprintf(valBuf, sizeof(valBuf), "%" PRIu16 " (0x%04" PRIX16 ")", static_cast<uint16_t>(raw), static_cast<uint16_t>(raw));
        break;
    case IL2CPP_TYPE_U4:
        snprintf(valBuf, sizeof(valBuf), "%" PRIu32 " (0x%" PRIX32 ")", static_cast<uint32_t>(raw), static_cast<uint32_t>(raw));
        break;
    case IL2CPP_TYPE_I8:
        snprintf(valBuf, sizeof(valBuf), "%" PRId64 " (0x%" PRIX64 ")", static_cast<int64_t>(raw), raw);
        break;
    case IL2CPP_TYPE_U8:
        snprintf(valBuf, sizeof(valBuf), "%" PRIu64 " (0x%" PRIX64 ")", raw, raw);
        break;
    default:
        snprintf(valBuf, sizeof(valBuf), "%" PRId32 " (0x%" PRIX32 ")", static_cast<int32_t>(raw), static_cast<uint32_t>(raw));
        break;
    }
    return std::string(fName) + " = " + valBuf;
}
}
constexpr int MAX_CLASSES = 500;

int maxLine{5};
std::unordered_map<void *, HookerData> hookerMap;
std::mutex hookerMtx;

#ifndef USE_FRIDA
void hookerHandler(void *address, DobbyRegisterContext *ctx)
{
    hookerMtx.lock();
    auto it = hookerMap.find(address);
    if (it == hookerMap.end())
    {
        hookerMtx.unlock();
        return;
    }
    auto &hookerData = it->second;
    hookerData.hitCount++;

    if (hookerData.silent)
    {
        hookerMtx.unlock();
        return;
    }

    hookerData.time = 1.f;
    auto name = hookerData.method->getName();
    auto absAddress = hookerData.method->getAbsAddress();
    hookerMtx.unlock();

    char buffer[128]{0};
    sprintf(buffer, "%p | %s", (void*)absAddress, name);

    int i = 0;
    for (auto it_visited = HookerData::visited.rbegin(); it_visited != HookerData::visited.rend(); ++it_visited)
    {
        if (i >= maxLine)
        {
            break;
        }
        if (it_visited->name == buffer)
        {
            it_visited->goneTime = 10.f;
            it_visited->time = 2.f;
            it_visited->hitCount++;
            return;
        }
        i++;
    }
    HookerData::visited.push_back({buffer, 2.f, 10.f, 0});
}
#endif

ClassesTab::MethodList &ClassesTab::buildMethodMap(Il2CppClass *klass)
{
    static Il2CppClass *lastClass = nullptr;
    static MethodList methodList;

    if (lastClass != klass)
    {
        methodList.clear();
        auto methods = klass->getMethods();
        LOGD("Rebuilding %s | %lu methods", klass->getName(), methods.size());
        for (auto method : methods)
        {
            auto paramsInfo = method->getParamsInfo();
            methodList.push_back({method, paramsInfo});
        }
        LOGD("Rebuilt %lu methods", methodList.size());
        lastClass = klass;
    }
    return methodList;
}

const ClassesTab::MethodList &ClassesTab::ensureClassMethods(Il2CppClass *klass)
{
    static const MethodList kEmpty;
    if (!klass)
        return kEmpty;
    auto &list = methodMap[klass];
    if (fullMethodClasses.find(klass) == fullMethodClasses.end())
    {
        list.clear();
        for (auto *method : klass->getMethods())
            list.push_back({method, method->getParamsInfo()});
        fullMethodClasses.insert(klass);
    }
    return list;
}

ClassesTab::ClassesTab()
{
    static uint64_t nextTabUid = 1;
    tabUid = nextTabUid++;
    selectedImage = g_Image;

    for (int i = 0; i < g_Images.size(); i++)
    {
        if (g_Images[i] == selectedImage)
        {
            selectedImageIndex = i;
            break;
        }
    }
    if (selectedImage)
    {
        classes = selectedImage->getClasses();
        filteredClasses = classes;
    }
}

ClassesTab::Paths &ClassesTab::getJsonPaths(Il2CppObject *object)
{
    return dataMap[object].second;
}

static std::string JoinInspectorPath(const std::vector<std::string> &paths)
{
    std::string out = "<root>";
    for (const auto &p : paths) { out += '/'; out += p; }
    return out;
}

void ClassesTab::setJsonObject(Il2CppObject *object)
{
    ++inspectorRevision;
    if (!ReferenceUI::ObjectReadable(object)) {
        Tool::AddNotification("Inspector", "Object is no longer readable or its class is unknown.", false, 4);
        return;
    }
    auto owner = Il2cpp::GC::RetainObject(object);
    auto shallow = std::make_shared<Json>(object->dumpShallow());
    auto &stack = inspectorStacks[object];
    stack.clear();
    stack.push_back({object, owner, "root", shallow});
    inspectorCache[object].clear();
    inspectorCache[object]["<root>"] = stack.back();

    dataMap[object].second.clear();
    dataMap[object].first = {object, std::move(shallow)};
    tabMap.emplace(object, true);
    selectObjectTab = object;
}

void ClassesTab::PushInspectorChild(Il2CppObject *rootObj, const std::string &key)
{
    ++inspectorRevision;
    auto &stack = inspectorStacks[rootObj];
    auto &paths = dataMap[rootObj].second;
    if (stack.size() >= 32) {
        Tool::AddNotification("Inspector", "Navigation depth limit reached. Use Back or Root.", false, 3);
        return;
    }
    if (stack.empty()) {
        auto owner = Il2cpp::GC::RetainObject(rootObj);
        auto shallow = std::make_shared<Json>(rootObj->dumpShallow());
        stack.push_back({rootObj, owner, "root", shallow});
        inspectorCache[rootObj]["<root>"] = stack.back();
    }
    Il2CppObject *curObj = stack.back().obj;
    if (!curObj || !ReferenceUI::ObjectReadable(curObj)) {
        Tool::AddNotification("Inspector", "Parent object is no longer readable.", false, 3);
        return;
    }

    std::vector<std::string> nextPaths = paths;
    nextPaths.push_back(key);
    std::string pathKey = JoinInspectorPath(nextPaths);
    auto &cacheMap = inspectorCache[rootObj];
    auto cit = cacheMap.find(pathKey);
    if (cit != cacheMap.end() && cit->second.obj && ReferenceUI::ObjectReadable(cit->second.obj)) {
        // Zero-latency cache hit when revisiting an opened nested branch.
        paths = std::move(nextPaths);
        stack.push_back(cit->second);
        dataMap[rootObj].first = {cit->second.obj, cit->second.shallowJson};
        return;
    }

    Il2CppObject *child = curObj->resolveChild(key);
    if (!child) {
        LOGW("Inspector PushInspectorChild: key='%s' on %p resolved to null", key.c_str(), curObj);
        Tool::AddNotification("Inspector", "Child field or element is null.", false, 3);
        return;
    }
    if (!ReferenceUI::ObjectReadable(child)) {
        LOGW("Inspector PushInspectorChild: key='%s' child=%p failed ObjectReadable", key.c_str(), child);
        Tool::AddNotification("Inspector", "Child object is unreadable.", false, 3);
        return;
    }
    auto childOwner = Il2cpp::GC::RetainObject(child);
    auto childJson = std::make_shared<Json>(child->dumpShallow());
    InspectorFrame frame{child, childOwner, key, childJson};
    if (cacheMap.size() >= 12) cacheMap.clear();
    cacheMap[pathKey] = frame;
    paths = std::move(nextPaths);
    stack.push_back(frame);
    dataMap[rootObj].first = {child, frame.shallowJson};
}

void ClassesTab::PopInspectorTo(Il2CppObject *rootObj, size_t depth)
{
    ++inspectorRevision;
    // O(1) stack unwind: zero IL2CPP field/property dumps on Back navigation!
    auto &stack = inspectorStacks[rootObj];
    auto &paths = dataMap[rootObj].second;
    if (depth == 0) depth = 1;
    if (stack.size() > depth) stack.resize(depth);
    if (paths.size() >= depth) paths.resize(depth - 1);
    if (!stack.empty()) {
        const auto &top = stack.back();
        dataMap[rootObj].first = {top.obj, top.shallowJson};
    } else {
        RefreshInspectorCurrent(rootObj);
    }
}

void ClassesTab::RefreshInspectorCurrent(Il2CppObject *rootObj)
{
    ++inspectorRevision;
    auto &stack = inspectorStacks[rootObj];
    auto &paths = dataMap[rootObj].second;
    if (stack.empty()) {
        auto res = rootObj->dump(paths, true);
        Il2CppObject *cur = res.first ? res.first : rootObj;
        if (!ReferenceUI::ObjectReadable(cur)) return;
        auto owner = Il2cpp::GC::RetainObject(cur);
        auto shallow = std::make_shared<Json>(cur->dumpShallow());
        stack.push_back({cur, owner, "root", shallow});
        dataMap[rootObj].first = {cur, std::move(shallow)};
        return;
    }
    auto &top = stack.back();
    if (!top.obj || !ReferenceUI::ObjectReadable(top.obj)) {
        Tool::AddNotification("Inspector", "Object is no longer readable.", false, 3);
        return;
    }
    top.shallowJson = std::make_shared<Json>(top.obj->dumpShallow());
    inspectorCache[rootObj][JoinInspectorPath(paths)] = top;
    dataMap[rootObj].first = {top.obj, top.shallowJson};
}

ClassesTab::Json &ClassesTab::getJsonObject(Il2CppObject *object)
{
    auto &snapshot = dataMap[object].first.second;
    if (!snapshot) snapshot = std::make_shared<Json>();
    return *snapshot;
}

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern bool (*il2cpp_class_is_assignable_from)(Il2CppClass *, Il2CppClass *);
extern MethodInfo *(*il2cpp_object_get_virtual_method)(Il2CppObject *, MethodInfo *);
extern int32_t (*il2cpp_string_length)(Il2CppString *);
extern int (*il2cpp_class_get_flags)(Il2CppClass *);
namespace {
struct ObjectScan {
    std::future<Il2cpp::GC::ObjectSnapshot> result;
    Il2cpp::GC::ObjectSnapshot snapshot;
    bool active = false, attempted = false, ownsRuntime = false;
    uint64_t completedSeq = 0;
    uint64_t lastUsedSeq = 0;
    std::string error;
};
constexpr size_t kMaxCachedObjectScans = 8;
uint64_t gObjectScanTouchSeq = 1;
std::map<Il2CppClass *, ObjectScan> &ObjectScans() {
    static auto *scans = new std::map<Il2CppClass *, ObjectScan>;
    return *scans;
}
void EvictOldObjectScans(Il2CppClass *keepKlass) {
    auto &scans = ObjectScans();
    while (scans.size() > kMaxCachedObjectScans) {
        Il2CppClass *victim = nullptr;
        uint64_t oldest = UINT64_MAX;
        for (const auto &[k, sc] : scans) {
            if (k == keepKlass || sc.active) continue;
            if (sc.lastUsedSeq < oldest) { oldest = sc.lastUsedSeq; victim = k; }
        }
        if (!victim) break;
        scans.erase(victim);
        ClassesTab::objectMap.erase(victim);
    }
    Il2cpp::GC::PruneRetained();
}
void PublishObjectScan(Il2CppClass *klass) {
    auto &scan = ObjectScans()[klass];
    if (!scan.active || scan.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto snapshot = scan.result.get();
        auto &objects = ClassesTab::objectMap[klass]; objects.clear();
        for (const auto &object : snapshot.objects) objects.push_back(object.get());
        scan.snapshot = std::move(snapshot); scan.error.clear();
        ++scan.completedSeq;
        scan.lastUsedSeq = ++gObjectScanTouchSeq;
        EvictOldObjectScans(klass);
    } catch (const std::exception &e) {
        scan.error = e.what(); STARTUP_LOG("Object scan failed class=%s error=%s", klass->getName(), e.what());
    } catch (...) { scan.error = "Instance scan failed. Refresh to retry."; }
    scan.active = false;
    if (scan.ownsRuntime) { scan.ownsRuntime = false; Core::Shared().busy = false; }
}
void StartObjectScan(Il2CppClass *klass, bool resolveLabels = true) {
    if (!klass) return;
    auto &scan = ObjectScans()[klass];
    // A liveness walk stops the GC world. Never start concurrent picker walks.
    for (auto &entry : ObjectScans()) PublishObjectScan(entry.first);
    for (const auto &entry : ObjectScans()) if (entry.second.active) return;
    bool expected = false;
    if (!Core::Shared().busy.compare_exchange_strong(expected, true)) {
        Tool::AddNotification("Objects", "Wait for active scan to finish.", false, 2.5f);
        return;
    }
    scan.ownsRuntime = true;
    scan.active = true; scan.attempted = true; scan.error.clear();
    try {
        scan.result = std::async(std::launch::async, [klass, resolveLabels] {
            // Take the snapshot on UnityMain, then resolve labels in separate bounded jobs.
            Il2cpp::GC::ObjectSnapshot snapshot;
            {
                std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex());
                std::atomic<bool> scanCancel{false};
                auto status = Core::OnMain([&]() -> Core::Json {
                    STARTUP_LOG("Object search begin class=%s; render gate held; dispatcher thread=%ld", klass->getName(), static_cast<long>(gettid()));
                    auto *unityObject = Il2cpp::FindClass("UnityEngine.Object");
                    if (unityObject && (klass == unityObject || Il2cpp::IsClassParentOf(klass, unityObject))) {
                        try {
                            snapshot = Il2cpp::GC::FindUnityObjectsSnapshot(klass, 0);
                            return Core::Json{{"ok", true}};
                        } catch (const std::exception &e) {
                            STARTUP_LOG("Unity registry lookup failed class=%s error=%s", klass->getName(), e.what());
                        }
                    }
                    snapshot = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, 0);
                    return Core::Json{{"ok", true}};
                }, scanCancel);
                if (status.contains("error"))
                    throw std::runtime_error(status["error"].get<std::string>());
            }

            if (resolveLabels && !snapshot.objects.empty() && il2cpp_string_length) {
                std::atomic<bool> cancel{false};
                const size_t count = snapshot.objects.size();
                size_t next = 0;
                while (next < count) {
                    auto status = Core::OnMain([&] {
                        auto deadline = Core::Clock::now() + std::chrono::milliseconds(4);
                        auto *unityObject = Il2cpp::FindClass("UnityEngine.Object");
                        for (size_t visited = 0; next < count && visited < 64; ++visited) {
                            if (visited > 0 && Core::Clock::now() >= deadline) break;
                            auto *object = snapshot.objects[next++].get();
                            if (!object) continue;
                            if (!ReferenceUI::IsUnityObjectAlive(object)) {
                                snapshot.labels[object] = "<destroyed UnityEngine.Object>";
                                continue;
                            }
                            auto *objKlass = Il2cpp::GetObjectClass(object);
                            if (objKlass && unityObject &&
                                (objKlass == unityObject || Il2cpp::IsClassParentOf(objKlass, unityObject))) {
                                snapshot.labels[object] = Core::Native::ObjectLabel(object, klass);
                                continue;
                            }
                            MethodInfo *method = nullptr;
                            for (int depth = 0; objKlass && depth < 32 && !method; ++depth, objKlass = Il2cpp::GetClassParent(objKlass))
                                method = Il2cpp::GetClassMethod(objKlass, "ToString", 0);
                            if (!method || Il2cpp::GetIsMethodStatic(method)) continue;
                            if (il2cpp_object_get_virtual_method) method = il2cpp_object_get_virtual_method(object, method);
                            auto *returnType = method ? method->getReturnType() : nullptr;
                            const char *returnName = returnType ? returnType->getName() : nullptr;
                            if (!returnName || strcmp(returnName, "System.String")) continue;
                            Il2CppException *exception = nullptr;
                            auto *instance = Il2cpp::GetClassType(object->klass)->isValueType() ? Il2cpp::GetUnboxedValue(object) : object;
                            auto *label = static_cast<Il2CppString *>(Il2cpp::RuntimeInvoke(method, instance, nullptr, &exception));
                            if (exception || !label) continue;
                            auto length = il2cpp_string_length(label);
                            if (length > 0 && length <= 1024) snapshot.labels[object] = label->to_string();
                        }
                        return Core::Json{{"ok", true}};
                    }, cancel);
                    if (status.contains("error")) {
                        snapshot.labelError = status["error"].get<std::string>();
                        break;
                    }
                }
                STARTUP_LOG("Object labels class=%s named=%zu error=%s", klass->getName(), snapshot.labels.size(), snapshot.labelError.c_str());
            }
            return snapshot;
        });
    } catch (...) { scan.active = false; scan.ownsRuntime = false; Core::Shared().busy = false; scan.error = "Could not start instance scan. Refresh to retry."; }
}
std::string InstanceDescription(Il2CppClass *klass, Il2CppObject *object, const char *fallback) {
    auto &labels = ObjectScans()[klass].snapshot.labels;
    auto found = labels.find(object);
    return found != labels.end() ? found->second : fallback;
}
}
void ClassesTab::PollObjectScans() {
    std::vector<Il2CppClass *> keys;
    keys.reserve(ObjectScans().size());
    for (const auto &entry : ObjectScans()) keys.push_back(entry.first);
    for (auto *k : keys) {
        if (ObjectScans().count(k)) PublishObjectScan(k);
    }
}
void ClassesTab::ClearScanCaches() {
    auto &scans = ObjectScans();
    for (auto it = scans.begin(); it != scans.end();) {
        if (it->second.active) { ++it; continue; }
        ClassesTab::objectMap.erase(it->first);
        it = scans.erase(it);
    }
    ClassesTab::savedSet.clear();
    ClassesTab::createdOwners.clear();
    ClassesTab::newObjectMap.clear();
    Il2cpp::GC::PruneRetained();
}
void ClassesTab::ReleaseResources() {
    tabMap.clear();
    dataMap.clear();
    inspectorStacks.clear();
    inspectorCache.clear();
    inspectorFields.clear();
    multiObjectTabs.clear();
    paramMap.clear();
    callResults.clear();
    renderedInspectorSnapshot = nullptr;
    Il2cpp::GC::PruneRetained();
}
bool ClassesTab::SelectParamObject(ParamValue &value, Il2CppClass *klass, Il2CppObject *object) {
    if (!object) { value = ParamValue{}; value.selectionInitialized = true; return true; }
    auto owner = Il2cpp::GC::TryRetainedObject(object);
    if (!owner && !ReferenceUI::ObjectReadable(object)) {
        Tool::AddNotification("Object", "Object could not be validated. Find Objects again.", false, 4); return false;
    }
    auto actual = Il2cpp::GetObjectClass(object);
    bool compatible = actual && (il2cpp_class_is_assignable_from ? il2cpp_class_is_assignable_from(klass, actual)
                                                                : Il2cpp::IsClassParentOf(actual, klass));
    if (!compatible) { Tool::AddNotification("Object", "Object has an incompatible class.", false, 4); return false; }
    if (!owner) {
        try { owner = Il2cpp::GC::RetainObject(object); }
        catch (const std::exception &e) { Tool::AddNotification("Object", e.what(), false, 4); return false; }
    }
    char address[32]{}; snprintf(address, sizeof(address), "%p", object);
    value.owner = std::move(owner); value.object = object; value.value = address; value.selectionInitialized = true; value.explicitNull = false;
    return true;
}
namespace {
struct ManualFieldSpec {
    FieldInfo *field = nullptr;
    std::string label;
    bool isInt = false;
};

std::vector<ManualFieldSpec> InspectManualStructFields(Il2CppClass *klass) {
    std::vector<ManualFieldSpec> specs;
    if (!klass) return specs;
    auto *ctype = Il2cpp::GetClassType(klass);
    if (!ctype || !Il2cpp::GetClassIsValueType(klass) || Il2cpp::GetClassIsEnum(klass)) return specs;
    std::string fullName = klass->getFullName();
    bool knownMath = fullName == "UnityEngine.Vector2" || fullName == "UnityEngine.Vector3" ||
                     fullName == "UnityEngine.Vector4" || fullName == "UnityEngine.Quaternion" ||
                     fullName == "UnityEngine.Color" || fullName == "UnityEngine.Vector2Int" ||
                     fullName == "UnityEngine.Vector3Int" || fullName == "UnityEngine.Color32" ||
                     fullName == "UnityEngine.Rect";
    void *iter = nullptr;
    while (FieldInfo *f = Il2cpp::GetClassFields(klass, &iter)) {
        if (!f) continue;
        if (Il2cpp::GetFieldFlags(f) & 0x10) continue; // skip static fields (e.g. Vector3.zero)
        Il2CppType *ft = Il2cpp::GetFieldType(f);
        if (!ft) continue;
        bool isFloat = (ft->type == IL2CPP_TYPE_R4);
        bool isInt = (ft->type == IL2CPP_TYPE_I4 || ft->type == IL2CPP_TYPE_U4);
        if (!isFloat && !isInt) return {}; // require uniform numeric struct
        std::string fname = Il2cpp::GetFieldName(f) ? Il2cpp::GetFieldName(f) : "";
        if (fname.rfind("m_", 0) == 0 && fname.size() > 2) fname = fname.substr(2);
        specs.push_back({f, fname, isInt});
        if (specs.size() > 4) return {};
    }
    if (specs.empty() && !knownMath) return {};
    return specs;
}

bool DrawManualVectorCreator(const char *id, Il2CppClass *klass, const std::function<void(Il2CppObject *)> &onCreated) {
    auto specs = InspectManualStructFields(klass);
    if (specs.empty()) return false;
    ImGui::PushID(id);
    static std::unordered_map<ImGuiID, std::array<std::string, 4>> floatDrafts;
    static std::unordered_map<ImGuiID, std::array<int, 4>> intDrafts;
    ImGuiID uid = ImGui::GetID("##ManualVecDraft");
    auto &sVals = floatDrafts[uid];
    auto &iVals = intDrafts[uid];
    if (ImGui::TreeNode("Manual Create (Vector / Struct)...")) {
        float fieldW = std::max(ImGui::GetFontSize() * 4.5f,
                                (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.f) /
                                    static_cast<float>(std::max<size_t>(1, specs.size())));
        for (size_t i = 0; i < specs.size(); ++i) {
            if (i > 0) ImGui::SameLine();
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(fieldW);
            if (specs[i].isInt) Keyboard::InputInt(specs[i].label.c_str(), &iVals[i], 0, 0, false);
            else {
                if (sVals[i].empty()) sVals[i] = "0";
                Keyboard::InputString(specs[i].label.c_str(), "0", sVals[i], ImGuiInputTextFlags_CharsDecimal, false);
            }
            ImGui::PopID();
        }
        WorkspaceUI::PushProminentButton();
        bool pressed = ImGui::SmallButton("Create & Select Value");
        WorkspaceUI::PopProminentButton();
        const std::string fullName = klass->getFullName();
        const bool isVector = fullName == "UnityEngine.Vector2" || fullName == "UnityEngine.Vector3" ||
                              fullName == "UnityEngine.Vector4";
        auto xField = std::find_if(specs.begin(), specs.end(), [](const ManualFieldSpec &spec) {
            return !spec.isInt && (spec.label == "x" || spec.label == "X");
        });
        const size_t xIndex = static_cast<size_t>(xField - specs.begin());
        struct XRange { std::string start = "0", end = "5"; int divisions = 50; };
        static std::unordered_map<ImGuiID, XRange> ranges;
        bool createRange = false;
        if (isVector && xField != specs.end() && ImGui::TreeNode("Advanced / X range")) {
            auto &range = ranges[uid];
            Keyboard::InputString("X from", "0", range.start, ImGuiInputTextFlags_CharsDecimal, false);
            Keyboard::InputString("X to", "5", range.end, ImGuiInputTextFlags_CharsDecimal, false);
            Keyboard::InputInt("Divisions", &range.divisions, 1, 512, true);
            ImGui::TextDisabled("Y and the other coordinates stay fixed. The start is excluded.");
            createRange = ImGui::SmallButton("Create X Range");
            ImGui::TreePop();
        }
        if (pressed || createRange) {
            try {
                const auto parse = [](const std::string &text) {
                    size_t consumed = 0;
                    const float value = text.empty() ? 0.f : std::stof(text, &consumed);
                    if (consumed != text.size() || !std::isfinite(value))
                        throw std::runtime_error("Enter finite numeric coordinates.");
                    return value;
                };
                std::array<float, 4> floats{};
                for (size_t i = 0; i < specs.size(); ++i)
                    if (!specs[i].isInt && (!createRange || i != xIndex)) floats[i] = parse(sVals[i]);

                const auto count = createRange ? std::clamp(ranges.at(uid).divisions, 1, 512) : 1;
                double from = 0.0, to = 0.0;
                if (createRange) {
                    from = parse(ranges.at(uid).start);
                    to = parse(ranges.at(uid).end);
                    if (from == to) throw std::runtime_error("X from and X to must differ.");
                }

                std::vector<std::shared_ptr<Il2CppObject>> values;
                values.reserve(count);
                for (int step = 1; step <= count; ++step) {
                    auto *boxed = Il2cpp::NewObject(klass);
                    if (!boxed) throw std::runtime_error("Managed value allocation failed.");
                    values.push_back(Il2cpp::GC::RetainObject(boxed));
                    if (createRange)
                        floats[xIndex] = step == count ? static_cast<float>(to) :
                            static_cast<float>(from + (to - from) * step / count);
                    for (size_t i = 0; i < specs.size(); ++i) {
                        if (specs[i].isInt) {
                            int32_t value = iVals[i];
                            Il2cpp::SetFieldValue(boxed, specs[i].field, &value);
                        } else {
                            Il2cpp::SetFieldValue(boxed, specs[i].field, &floats[i]);
                        }
                    }
                }
                auto &created = ClassesTab::newObjectMap[klass];
                created.reserve(created.size() + values.size());
                for (const auto &value : values) {
                    ClassesTab::createdOwners[value.get()] = value;
                    created.push_back(value.get());
                }
                onCreated(values.front().get());
                Tool::AddNotification("Created Value", createRange ? std::to_string(count) + " positions" :
                                      klass->getFullName(), true, 2.5f);
            } catch (const std::exception &e) {
                Tool::AddNotification("Create Value", e.what(), false, 4);
            }
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
    return true;
}

std::vector<Il2CppObject *> BuildMethodCandidateList(Il2CppClass *klass, Il2CppObject *inspected, Il2CppObject *current) {
    std::vector<Il2CppObject *> candidates;
    if (!klass) return candidates;
    PublishObjectScan(klass);
    auto &scan = ObjectScans()[klass];
    std::unordered_set<Il2CppObject *> seen;
    candidates.reserve(scan.snapshot.objects.size());
    seen.reserve(scan.snapshot.objects.size());
    auto add = [&](Il2CppObject *object) {
        if (object && seen.insert(object).second) candidates.push_back(object);
    };
    add(inspected);
    add(current);
    auto collect = [&](const auto &source) {
        for (const auto &entry : source) {
            bool compatible = entry.first == klass ||
                (il2cpp_class_is_assignable_from ? il2cpp_class_is_assignable_from(klass, entry.first)
                                               : Il2cpp::IsClassParentOf(entry.first, klass));
            if (compatible) {
                for (auto object : entry.second) add(object);
            }
        }
    };
    collect(ClassesTab::objectMap);
    collect(ClassesTab::newObjectMap);
    collect(ClassesTab::savedSet);
    {
        std::lock_guard<std::mutex> lock(hookerMtx);
        collect(HookerData::collectSet);
    }
    std::vector<Il2CppObject *> ordered;
    ordered.reserve(candidates.size());
    auto append = [&](Il2CppObject *object) {
        if (seen.erase(object)) ordered.push_back(object);
    };
    for (const auto &object : scan.snapshot.objects) append(object.get());
    if (auto created = ClassesTab::newObjectMap.find(klass); created != ClassesTab::newObjectMap.end()) {
        for (auto *object : created->second) append(object);
    }
    const size_t extraStart = ordered.size();
    for (auto *object : candidates) append(object);
    std::sort(ordered.begin() + extraStart, ordered.end(), [](auto left, auto right) {
        return reinterpret_cast<uintptr_t>(left) < reinterpret_cast<uintptr_t>(right);
    });
    return ordered;
}

struct EnumOptionEntry {
    std::string name;
    int64_t value = 0;
    FieldInfo *field = nullptr;
};

std::vector<EnumOptionEntry> EnumerateEnumOptions(Il2CppClass *enumClass) {
    std::vector<EnumOptionEntry> out;
    if (!enumClass) return out;
    void *iter = nullptr;
    while (FieldInfo *f = Il2cpp::GetClassFields(enumClass, &iter)) {
        if (!f || !(Il2cpp::GetFieldFlags(f) & 0x10)) continue; // static/literal constants only
        const char *fname = Il2cpp::GetFieldName(f);
        if (!fname || strcmp(fname, "value__") == 0) continue;
        int64_t raw = 0;
        Il2cpp::GetFieldStaticValue(f, &raw);
        out.push_back({fname, raw, f});
    }
    return out;
}
} // namespace

void ClassesTab::InlineObjectSelector(const char *id, Il2CppClass *klass, const char *label,
                                      ParamValue &value, bool canNew, Il2CppObject *inspected, bool parameter) {
    if (!klass) { ImGui::TextDisabled("%s: class unavailable", label); return; }
    ImGui::PushID(id);
    PublishObjectScan(klass);
    auto &scan = ObjectScans()[klass];
    std::vector<Il2CppObject *> candidates = BuildMethodCandidateList(klass, inspected, value.object);
    if (candidates.empty() && !parameter) {
        if (scan.active) ImGui::TextDisabled("%s: checking instances...", label);
        else if (!scan.attempted) ImGui::TextDisabled("%s: press Find Objects to search", label);
        else ImGui::TextDisabled("%s: %s", label, scan.error.empty() ? "no instances in the liveness scan" : scan.error.c_str());
        ImGui::BeginDisabled(scan.active || Core::Shared().busy.load());
        if (ImGui::SmallButton("Find Objects")) StartObjectScan(klass);
        ImGui::EndDisabled();
        if (scan.active) ImGui::TextDisabled("Loading objects... Results update here.");
        if (canNew) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Create instance")) ImGui::OpenPopup("CreateInstance");
            if (ImGui::BeginPopup("CreateInstance")) {
                ImGuiObjectSelector(ImGui::GetID("CreateObjects"), klass, label,
                    [&](Il2CppObject *object) { if (SelectParamObject(value, klass, object)) ImGui::CloseCurrentPopup(); }, true);
                ImGui::EndPopup();
            }
        }
        DrawManualVectorCreator(id, klass, [&](Il2CppObject *obj) { SelectParamObject(value, klass, obj); });
        ImGui::PopID();
        return;
    }
    auto selected = std::find(candidates.begin(), candidates.end(), value.object);
    if (label && *label) ImGui::TextUnformatted(label);
    bool canStep = !candidates.empty() && (candidates.size() > 1 || selected == candidates.end());
    ImGui::BeginDisabled(!canStep);
    bool previous = ImGui::ArrowButton("Previous", ImGuiDir_Left);
    ImGui::SameLine(); bool next = ImGui::ArrowButton("Next", ImGuiDir_Right);
    ImGui::EndDisabled();
    if ((previous || next) && canStep) {
        size_t index = selected == candidates.end() ? (previous ? candidates.size() - 1 : 0)
            : previous ? (static_cast<size_t>(selected - candidates.begin()) + candidates.size() - 1) % candidates.size()
                       : (static_cast<size_t>(selected - candidates.begin()) + 1) % candidates.size();
        SelectParamObject(value, klass, candidates[index]);
        selected = std::find(candidates.begin(), candidates.end(), value.object);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(scan.active || Core::Shared().busy.load());
    if (ImGui::SmallButton(scan.active ? "Scanning..." : "Find Objects"))
        StartObjectScan(klass);
    ImGui::EndDisabled();
    if (scan.active) ImGui::TextDisabled("Loading objects... Results update here.");
    if (scan.snapshot.truncated) ImGui::TextDisabled("Scan reached the runtime limit.");
    if (!scan.snapshot.labelError.empty())
        ImGui::TextWrapped("Object labels: %s", scan.snapshot.labelError.c_str());

    std::string preview;
    if (value.object) {
        auto index = selected == candidates.end() ? 0 : selected - candidates.begin() + 1;
        char address[32]{}; snprintf(address, sizeof(address), "%p", value.object);
        preview = std::to_string(index) + "/" + std::to_string(candidates.size()) + " " +
            InstanceDescription(klass, value.object, klass->getName()) + " (" + address + ")";
    } else preview = value.explicitNull ? "Null Object" : "Choose an instance";
    ImGui::SetNextItemWidth(std::max(1.f,ImGui::GetContentRegionAvail().x));
    ImGui::SetNextWindowSizeConstraints({0, 0}, {ImGui::GetIO().DisplaySize.x * .94f, ImGui::GetIO().DisplaySize.y * .72f});
    if (ImGui::BeginCombo("##Instance", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (parameter && !Il2cpp::GetClassIsValueType(klass) && ImGui::Selectable("Null Object", value.explicitNull)) {
            SelectParamObject(value, klass, nullptr); value.explicitNull = true; value.value = "null";
        }
        if (ImGui::Selectable("Clear selection", !value.object && !value.explicitNull)) SelectParamObject(value, klass, nullptr);
        if (inspected && ImGui::Selectable("Use inspected instance", value.object == inspected)) SelectParamObject(value, klass, inspected);
        ImGui::Separator();
        // Existing discovered, saved, collected and created results remain available here.
        ImGuiObjectSelector(ImGui::GetID("Objects"), klass, label,
            [&](Il2CppObject *object) { if (SelectParamObject(value, klass, object)) ImGui::CloseCurrentPopup(); }, canNew, true);
        ImGui::EndCombo();
    }

    // Immediately show discovered objects inline whenever candidates exist and none is picked yet
    // (or when a scan finishes), so results are visible without clicking "Choose an instance".
    if (!candidates.empty())
    {
        struct InlineFilterCache
        {
            uint64_t scanSeq = ~uint64_t{0};
            size_t candidateCount = 0;
            Il2CppObject *firstCand = nullptr;
            Il2CppObject *lastCand = nullptr;
            std::string query;
            struct Entry
            {
                int origIndex = 0;
                Il2CppObject *obj = nullptr;
                std::string label;
            };
            std::vector<Entry> rows;
        };
        static std::unordered_map<ImGuiID, uint64_t> lastSeenScanSeq;
        static std::unordered_map<ImGuiID, bool> expandedInline;
        static std::unordered_map<ImGuiID, std::string> inlineFilters;
        static std::unordered_map<ImGuiID, InlineFilterCache> inlineFilterCaches;

        ImGuiID selectorId = ImGui::GetID(id);
        if (lastSeenScanSeq[selectorId] != scan.completedSeq)
        {
            lastSeenScanSeq[selectorId] = scan.completedSeq;
            expandedInline[selectorId] = true;
        }
        bool showInline = expandedInline[selectorId] || (!value.object && !value.explicitNull);
        if (showInline)
        {
            std::string &instFilter = inlineFilters[selectorId];
            if (instFilter.empty() && !GetInstanceFilter().empty())
                instFilter = GetInstanceFilter();

            const bool hasFilter = !instFilter.empty();
            auto &cache = inlineFilterCaches[selectorId];
            if (hasFilter &&
                (cache.scanSeq != scan.completedSeq || cache.candidateCount != candidates.size() ||
                 cache.firstCand != candidates.front() || cache.lastCand != candidates.back() ||
                 cache.query != instFilter))
            {
                cache.scanSeq = scan.completedSeq;
                cache.candidateCount = candidates.size();
                cache.firstCand = candidates.front();
                cache.lastCand = candidates.back();
                cache.query = instFilter;
                cache.rows.clear();
                std::string qLow = instFilter;
                for (char &c : qLow)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (size_t i = 0; i < candidates.size(); ++i)
                {
                    Il2CppObject *cand = candidates[i];
                    char addrBuf[32]{};
                    snprintf(addrBuf, sizeof(addrBuf), "%p", cand);
                    std::string rowText = std::to_string(i + 1) + ". " +
                                          InstanceDescription(klass, cand, klass->getName()) + " [" + addrBuf + "]";
                    for (auto &ch : rowText)
                        if (ch == '\n' || ch == '\r') ch = ' ';
                    std::string hay = rowText;
                    for (char &c : hay)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (hay.find(qLow) != std::string::npos)
                        cache.rows.push_back({static_cast<int>(i), cand, std::move(rowText)});
                }
            }

            const size_t visibleCount = hasFilter ? cache.rows.size() : candidates.size();
            if (hasFilter)
                ImGui::TextDisabled("Available objects (%zu / %zu):", visibleCount, candidates.size());
            else
                ImGui::TextDisabled("Available objects (%zu):", candidates.size());
            if (value.object || value.explicitNull)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Hide##HideInline"))
                    expandedInline[selectorId] = false;
            }

            const float clearBtnW = hasFilter ? (ImGui::CalcTextSize("X").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x) : 0.f;
            ImGui::SetNextItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x - clearBtnW));
            Keyboard::InputString("##InlineCandFilter", "Search instances (name, type, 0xaddr)...", instFilter);
            if (hasFilter)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("X##ClrInlineFilt"))
                    instFilter.clear();
            }

            float rowH = ImGui::GetFrameHeightWithSpacing();
            float listH = std::min(rowH * 5.2f, std::max(rowH * 1.4f, rowH * static_cast<float>(std::max<size_t>(1, visibleCount)) + 8.f));
            ImGui::BeginChild("##InlineCandidates", {std::max(1.f, ImGui::GetContentRegionAvail().x), listH},
                              ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
            if (visibleCount == 0)
            {
                ImGui::TextDisabled("No matching instances.");
            }
            else if (hasFilter)
            {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(cache.rows.size()), rowH);
                while (clipper.Step())
                {
                    for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r)
                    {
                        const auto &entry = cache.rows[r];
                        ImGui::PushID(entry.obj);
                        if (ImGui::Selectable(entry.label.c_str(), value.object == entry.obj))
                        {
                            if (SelectParamObject(value, klass, entry.obj))
                                expandedInline[selectorId] = false;
                        }
                        ImGui::PopID();
                    }
                }
            }
            else
            {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(candidates.size()), rowH);
                while (clipper.Step())
                {
                    for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r)
                    {
                        Il2CppObject *cand = candidates[r];
                        char addrBuf[32]{};
                        snprintf(addrBuf, sizeof(addrBuf), "%p", cand);
                        std::string rowText = std::to_string(r + 1) + ". " +
                                              InstanceDescription(klass, cand, klass->getName()) + " [" + addrBuf + "]";
                        for (auto &ch : rowText)
                            if (ch == '\n' || ch == '\r') ch = ' ';
                        ImGui::PushID(cand);
                        if (ImGui::Selectable(rowText.c_str(), value.object == cand))
                        {
                            if (SelectParamObject(value, klass, cand))
                                expandedInline[selectorId] = false;
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
        }
        else if (ImGui::SmallButton("Show available objects"))
        {
            expandedInline[selectorId] = true;
        }
    }
    DrawManualVectorCreator(id, klass, [&](Il2CppObject *obj) { SelectParamObject(value, klass, obj); });
    ImGui::PopID();
}

void ClassesTab::ImGuiObjectSelector(int id, Il2CppClass *klass, const char *prefix,
                                     std::function<void(Il2CppObject *)> onSelect, bool canNew, bool resolveLabels)
{
    ImGui::PushID(id);
    static std::map<int, ImGuiTextFilter> filters;
    static std::map<int, std::array<char, 32>> addresses;
    PublishObjectScan(klass);
    auto &scan = ObjectScans()[klass];
    bool scanning = scan.active;
    if (!scan.snapshot.backend.empty()) ImGui::TextDisabled("%s / %zu results%s", scan.snapshot.backend.c_str(), scan.snapshot.objects.size(), scan.snapshot.truncated ? " (limit reached)" : "");
    if (!scan.snapshot.labelError.empty()) ImGui::TextWrapped("Object labels: %s", scan.snapshot.labelError.c_str());
    if (!scan.error.empty()) ImGui::TextWrapped("%s", scan.error.c_str());
    ImGui::BeginDisabled(scanning || Core::Shared().busy.load());
    if (ImGui::Button("Find Objects")) {
        StartObjectScan(klass, resolveLabels);
        scanning = scan.active;
    }
    ImGui::EndDisabled();
    if (scanning) ImGui::TextDisabled("Loading objects... Results update here.");
    {
        auto &foundObjs = objectMap[klass];
        if (!foundObjs.empty()) {
            ImGui::SameLine();
            char inspAllLbl[64]{};
            snprintf(inspAllLbl, sizeof(inspAllLbl), "Inspect All (%zu)", foundObjs.size());
            if (ImGui::Button(inspAllLbl)) {
                OpenMultiObjectTab(klass);
                ImGui::CloseCurrentPopup();
            }
        }
    }
    if (canNew) {
        ImGui::SameLine();
        auto classType = Il2cpp::GetClassType(klass);
        bool concrete = il2cpp_class_get_flags && !(il2cpp_class_get_flags(klass) & (0x20 | 0x80)) &&
                        !Il2cpp::GetClassIsGeneric(klass) && classType && !classType->isArray();
        ImGui::BeginDisabled(!concrete || Core::Shared().busy.load());
        if (ImGui::Button("Create")) {
            try {
                auto object = klass->New();
                if (!object) throw std::runtime_error("Managed allocation failed.");
                auto owner = Il2cpp::GC::RetainObject(object);
                createdOwners[object] = owner;
                newObjectMap[klass].push_back(object);
                onSelect(object);
            } catch (const std::exception &e) { Tool::AddNotification("Create", e.what(), false, 4); }
        }
        ImGui::SetItemTooltip("Allocate a managed instance without running its constructor.");
        if (auto *ctor0 = Il2cpp::GetClassMethod(klass, ".ctor", 0)) {
            ImGui::SameLine();
            if (ImGui::Button("New (.ctor)")) {
                try {
                    auto object = klass->New();
                    if (!object) throw std::runtime_error("Managed allocation failed.");
                    auto owner = Il2cpp::GC::RetainObject(object);
                    ReferenceUI::Invoke(ctor0, object, nullptr, 0, true);
                    createdOwners[object] = owner;
                    newObjectMap[klass].push_back(object);
                    onSelect(object);
                } catch (const std::exception &e) { Tool::AddNotification("New (.ctor)", e.what(), false, 4); }
            }
            ImGui::SetItemTooltip("Allocate and run parameterless .ctor() on Unity main thread.");
        }
        ImGui::EndDisabled();
    }
    WorkspaceUI::NextControl(ImGui::GetFontSize()*15);
    Keyboard::FilterDraw(filters[id], "##ObjectFilter", std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize()*18), "Search instances...");
    if (ImGui::CollapsingHeader("Manual Input")) {
        auto &address = addresses[id];
        Keyboard::InputText("Object address", address.data(), address.size(), ImGuiInputTextFlags_CharsHexadecimal, true);
        ImGui::TextWrapped("Choose a readable address from Find Objects or saved results for this class.");
        if (ImGui::Button("Use address")) {
            try {
                size_t end = 0; auto value = std::stoull(address.data(), &end, 16);
                if (end != strlen(address.data()) || !value) throw std::runtime_error("Invalid address.");
                auto object = reinterpret_cast<Il2CppObject *>(value);
                auto &found = objectMap[klass]; auto &created = newObjectMap[klass];
                bool known = std::find(found.begin(), found.end(), object) != found.end() ||
                             std::find(created.begin(), created.end(), object) != created.end() || savedSet[klass].count(object);
                if (!known || !ReferenceUI::ObjectReadable(object)) throw std::runtime_error("Address is not a readable result for this class. Find Objects first.");
                onSelect(object);
            } catch (const std::exception &e) { Tool::AddNotification("Object", e.what(), false, 4); }
        }
    }
    ImGuiIO &io = ImGui::GetIO();
    float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
    float height = io.DisplaySize.y;
    // FIXME: DRY!!
    {
        auto &objects = objectMap[klass];
        ImGui::SetNextWindowSizeConstraints({0, ImGui::GetFrameHeightWithSpacing() * 3}, {FLT_MAX, height * .6f});
        ImGui::BeginChild("##ObjectResultsLarge", {width, height * .42f}, ImGuiChildFlags_ResizeY);
        {
            ImGui::SeparatorText("Result Object");
            if (objects.empty())
            {
                if (scanning)
                {
                    ImGui::TextColored(WorkspaceUI::Colors().ok, "Scanning...");
                }
                else
                {
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "Nothing...");
                }
            }
            else
            {
                std::vector<Il2CppObject *> matches;
                for (auto object : objects) {
                    char address[32]{}; snprintf(address, sizeof(address), "%p", object);
                    auto text = InstanceDescription(klass, object, prefix) + " [" + address + "]";
                    if (filters[id].PassFilter(text.c_str())) matches.push_back(object);
                }
                ImGui::Text("%zu / %zu objects", matches.size(), objects.size());
                Il2CppObject *remove = nullptr;
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(matches.size()), ImGui::GetFrameHeightWithSpacing());
                while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    auto object = matches[row];
                    char address[32]{}; snprintf(address, sizeof(address), "%p", object);
                    auto text = InstanceDescription(klass, object, prefix) + " [" + address + "]";
                    for (auto &ch : text) if (ch == '\n' || ch == '\r') ch = ' ';
                    ImGui::PushID(object);
                    if (ImGui::Button(text.c_str(), ImVec2(std::max(1.f,ImGui::GetContentRegionAvail().x-ImGui::CalcTextSize("Remove").x-ImGui::GetStyle().FramePadding.x*2-ImGui::GetStyle().ItemSpacing.x), ImGui::GetFrameHeight()))) {
                        if (ReferenceUI::ObjectReadable(object)) onSelect(object);
                        else Tool::AddNotification("Object", "Object could not be validated.", false, 3);
                    }
                    ImGui::SetItemTooltip("%s", klass->getName()); ImGui::SameLine();
                    if (ImGui::Button("Remove")) remove = object;
                    ImGui::PopID();
                }
                if (remove) objects.erase(std::remove(objects.begin(), objects.end(), remove), objects.end());

            }
        }
        ImGui::EndChild();
    }
    ImGui::Separator();

    // ImGui::Text("Inherited from %s", klass->getName());
    // for (auto [setKlass, _] : savedSet)
    // {
    //     if (klass != setKlass && Il2cpp::IsClassParentOf(setKlass, klass))
    //     {
    //         ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
    //         ImGui::BeginChild("##ScrollingInheritObjects", ImVec2(width / 2.f, 0), ImGuiChildFlags_AutoResizeY);
    //         for (auto object : savedSet[setKlass])
    //         {
    //             char buff[64];
    //             sprintf(buff, "%s [%p]", setKlass->getName(), object);
    //             if (ImGui::Button(buff))
    //             {
    //                 onSelect(object);
    //             }
    //         }
    //         ImGui::EndChild();
    //     }
    // }
    // ImGui::Separator();

    {
        char buffer[128];
        sprintf(buffer, "Inherited from %s", klass->getName());
        if (ImGui::CollapsingHeader(buffer))
        {
            ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
            ImGui::BeginChild("##ScrollingInheritedObjects", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
            {
                // {
                //     char buffer[128];
                //     sprintf(buffer, "Inherited from %s", klass->getName());
                //     ImGui::SeparatorText(buffer);
                // }
                bool empty = true;
                for (auto &[setKlass, _] : savedSet)
                {
                    if (klass != setKlass && Il2cpp::IsClassParentOf(setKlass, klass))
                    {
                        auto &objects = savedSet[setKlass];
                        for (auto it = objects.begin(); it != objects.end();)
                        {
                            empty = false;
                            auto object = *it;
                            char buff[64];
                            sprintf(buff, "%s [%p]", setKlass->getName(), object);
                            if (!filters[id].PassFilter(buff)) { ++it; continue; }
                            auto size = ImGui::GetWindowSize();
                            if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                            {
                                if (ReferenceUI::ObjectReadable(object)) onSelect(object);
                                else Tool::AddNotification("Object", "Object could not be validated.", false, 3);
                            }
                            ImGui::SetItemTooltip("%s", klass->getName());
                            ImGui::SameLine();
                            ImGui::PushID(buff);
                            if (ImGui::Button("Remove"))
                            {
                                it = objects.erase(it);
                            }
                            else
                            {
                                ++it;
                            }
                            ImGui::PopID();
                        }
                    }
                }

                if (empty)
                {
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "Nothing...");
                }
            }
            ImGui::EndChild();
        }
    }
    // ImGui::Text("Saved objects");
    // if (savedSet[klass].empty())
    // {
    //     ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
    //     ImGui::Text("No objects");
    //     ImGui::PopStyleColor();
    // }
    // else
    // {
    //     ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
    //     ImGui::BeginChild("##ScrollingSavedObjects", ImVec2(width / 2.f, 0), ImGuiChildFlags_AutoResizeY);
    //     for (auto object : savedSet[klass])
    //     {
    //         char buff[64];
    //         sprintf(buff, "%s [%p]", klass->getName(), object);
    //         if (ImGui::Button(buff))
    //         {
    //             onSelect(object);
    //         }
    //     }
    //     ImGui::EndChild();
    // }
    // ImGui::Separator();

    {
        if (ImGui::CollapsingHeader("Saved Objects"))
        {
            auto &objects = savedSet[klass];
            ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
            ImGui::BeginChild("##ScrollingSavedObjects", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Saved Objects");
                if (objects.empty())
                {
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "Nothing...");
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        sprintf(buff, "%s [%p]", klass->getName(), object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", klass->getName());
                        ImGui::SameLine();
                        ImGui::PushID(buff);
                        if (ImGui::Button("Remove"))
                        {
                            it = objects.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
        }
    }
    // ImGui::Text("Collected objects");
    // if (HookerData::collectSet.find(klass) == HookerData::collectSet.end())
    // {
    //     ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
    //     ImGui::Text("No objects");
    //     ImGui::PopStyleColor();
    // }
    // else
    // {
    //     ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
    //     ImGui::BeginChild("##ScrollingCollectedObjects", ImVec2(width / 2.f, 0), ImGuiChildFlags_AutoResizeY);
    //     for (auto object : HookerData::collectSet[klass])
    //     {
    //         char buff[64];
    //         sprintf(buff, "%s [%p]", klass->getName(), object);
    //         if (ImGui::Button(buff))
    //         {
    //             onSelect(object);
    //         }
    //     }
    //     ImGui::EndChild();
    // }
    // ImGui::Separator();

    {
        if (ImGui::CollapsingHeader("Collected Objects"))
        {
            auto &objects = HookerData::collectSet[klass];
            ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
            ImGui::BeginChild("##ScrollingCollectedObjects", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Collected Objects");
                if (objects.empty())
                {
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "Nothing...");
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        sprintf(buff, "%s [%p]", klass->getName(), object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", klass->getName());
                        ImGui::SameLine();
                        ImGui::PushID(buff);
                        if (ImGui::Button("Remove"))
                        {
                            it = objects.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
        }
    }
    // if (canNew)
    // {
    //     if (ImGui::Button("Create"))
    //     {
    //         auto newObject = klass->New();
    //         newObjectMap[klass].push_back(newObject);
    //         if (Il2cpp::GetClassType(klass)->isValueType())
    //         {
    //             newObject = (Il2CppObject *)Il2cpp::GetUnboxedValue(newObject);
    //         }
    //         onSelect(newObject);
    //     }
    // }
    // else
    // {
    //     ImGui::Text("Created objects");
    // }

    // ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
    // ImGui::BeginChild("##ScrollingNewObjects", ImVec2(width / 2.f, 0), ImGuiChildFlags_AutoResizeY);
    // for (auto createObject : newObjectMap[klass])
    // {
    //     char buff[64];
    //     sprintf(buff, "%s [%p]", prefix, createObject);
    //     if (ImGui::Button(buff))
    //     {
    //         onSelect(createObject);
    //     }
    // }
    // ImGui::EndChild();

    {
        if (ImGui::CollapsingHeader("Created Objects"))
        {
            auto &objects = newObjectMap[klass];
            ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
            ImGui::BeginChild("##ScrollingNewObjects", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Created Objects");
                if (objects.empty())
                {
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "Nothing...");
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        sprintf(buff, "%s [%p]", prefix, object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", klass->getName());
                        ImGui::SameLine();
                        ImGui::PushID(buff);
                        if (ImGui::Button("Remove"))
                        {
                            createdOwners.erase(object);
                            it = objects.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                        ImGui::PopID();
                    }
                }

            }
            ImGui::EndChild();
        }
    }
    // if (!objectMap.empty())
    // {
    //     ImGui::Separator();
    //     static Il2CppObject *selected = nullptr;
    //     if (ImGui::Button("Force Select Existing"))
    //     {
    //         ImGui::OpenPopup("ForceObjectSelector");
    //         selected = nullptr;
    //     }
    //     if (ImGui::BeginPopup("ForceObjectSelector"))
    //     {
    //         for (auto it = objectMap.begin(); it != objectMap.end() && selected == nullptr; it++)
    //         {
    //             auto [objKlass, objects] = *it;
    //             char klassName[256]{0};
    //             for (auto object : objects)
    //             {
    //                 sprintf(klassName, "%s [%p]", objKlass->getName(), object);
    //                 if (ImGui::Button(klassName))
    //                 {
    //                     selected = object;
    //                     break;
    //                 }
    //             }
    //         }
    //         ImGui::EndPopup();
    //     }
    //     if (selected)
    //     {
    //         onSelect(selected);
    //         selected = nullptr;
    //     }
    // }
    ImGui::PopID();
}

namespace {
struct MultiCallBatchRunner {
    std::mutex mutex;
    std::future<void> worker;
    bool active = false;
    MethodInfo *method = nullptr;
    std::atomic<bool> cancel{false};
    size_t completed = 0;
    size_t total = 0;
    int okCount = 0;
    int failCount = 0;
    int skipCount = 0;
    int intervalMs = 0;
    std::string finalNotice;
    bool doneNoticePending = false;
};

MultiCallBatchRunner &BatchRunner() {
    static auto *runner = new MultiCallBatchRunner;
    return *runner;
}

void FinalizeFinishedBatchIfReady(std::unordered_map<MethodInfo *, CircularBuffer<std::pair<std::string, Il2CppObject *>>> &callResults) {
    auto &runner = BatchRunner();
    std::lock_guard<std::mutex> lock(runner.mutex);
    if (!runner.active && runner.doneNoticePending) {
        runner.doneNoticePending = false;
        if (runner.method) {
            if (callResults.find(runner.method) == callResults.end())
                callResults.emplace(runner.method, (size_t)5);
            callResults.at(runner.method).push_back({runner.finalNotice, nullptr});
        }
        Tool::AddNotification("MultiCall Complete", runner.finalNotice, runner.failCount == 0, 3.5f);
        runner.method = nullptr;
    }
}

struct ParamBadgeStyle {
    const char *tag;
    ImVec4 accent;
    const char *defaultVal;
    const char *hint;
    bool isIntStep = false;
    bool isUnsigned = false;
    bool isFloat = false;
    bool isBool = false;
    bool isChar = false;
    bool isString = false;
    bool isPtr = false;
};

ParamBadgeStyle DescribeParamType(Il2CppType *type) {
    const auto &c = WorkspaceUI::Colors();
    if (!type) return {"?", c.dim, "", "value"};
    if (type->isEnum()) return {"enum", ImVec4(0.68f, 0.52f, 0.96f, 1.0f), "", "Choose..."};
    const char *tn = type->getName();
    if (!tn) tn = "";
    if (strcmp(tn, "System.Boolean") == 0) {
        ParamBadgeStyle s{"bool", c.ok, "False", "False / True"};
        s.isBool = true;
        return s;
    }
    if (strcmp(tn, "System.String") == 0) {
        ParamBadgeStyle s{"str", c.warn, "", "\"\" (empty string)"};
        s.isString = true;
        return s;
    }
    if (strcmp(tn, "System.Char") == 0) {
        ParamBadgeStyle s{"char", c.warn, "a", "a"};
        s.isChar = true;
        return s;
    }
    if (strcmp(tn, "System.SByte") == 0) { ParamBadgeStyle s{"i8", c.brand, "0", "0 (SByte)"}; s.isIntStep = true; return s; }
    if (strcmp(tn, "System.Byte") == 0) { ParamBadgeStyle s{"u8", c.brand, "0", "0 (Byte)"}; s.isIntStep = true; s.isUnsigned = true; return s; }
    if (strcmp(tn, "System.Int16") == 0) { ParamBadgeStyle s{"i16", c.brand, "0", "0 (Int16)"}; s.isIntStep = true; return s; }
    if (strcmp(tn, "System.UInt16") == 0) { ParamBadgeStyle s{"u16", c.brand, "0", "0 (UInt16)"}; s.isIntStep = true; s.isUnsigned = true; return s; }
    if (strcmp(tn, "System.Int32") == 0) { ParamBadgeStyle s{"i32", c.brand, "0", "0 (Int32)"}; s.isIntStep = true; return s; }
    if (strcmp(tn, "System.UInt32") == 0) { ParamBadgeStyle s{"u32", c.brand, "0", "0 (UInt32)"}; s.isIntStep = true; s.isUnsigned = true; return s; }
    if (strcmp(tn, "System.Int64") == 0) { ParamBadgeStyle s{"i64", c.brand, "0", "0 (Int64)"}; s.isIntStep = true; return s; }
    if (strcmp(tn, "System.UInt64") == 0) { ParamBadgeStyle s{"u64", c.brand, "0", "0 (UInt64)"}; s.isIntStep = true; s.isUnsigned = true; return s; }
    if (strcmp(tn, "System.Single") == 0) { ParamBadgeStyle s{"f32", ImVec4(0.28f, 0.78f, 0.96f, 1.0f), "0.0", "0.0 (Float)"}; s.isFloat = true; return s; }
    if (strcmp(tn, "System.Double") == 0) { ParamBadgeStyle s{"f64", ImVec4(0.28f, 0.78f, 0.96f, 1.0f), "0.0", "0.0 (Double)"}; s.isFloat = true; return s; }
    if (strcmp(tn, "System.IntPtr") == 0) { ParamBadgeStyle s{"nint", c.brand, "0x0", "0x0 (IntPtr)"}; s.isPtr = true; return s; }
    if (strcmp(tn, "System.UIntPtr") == 0) { ParamBadgeStyle s{"nuint", c.brand, "0x0", "0x0 (UIntPtr)"}; s.isPtr = true; s.isUnsigned = true; return s; }
    if (type->isValueType()) return {"struct", ImVec4(0.95f, 0.56f, 0.28f, 1.0f), "", "Select struct"};
    return {"obj", c.dim, "", "Select object"};
}

float CalcParamTypeBadgeWidth(const char *tag) {
    const float padX = 7.f;
    return std::max(ImGui::GetFontSize() * 2.45f, ImGui::CalcTextSize(tag).x + padX * 2.f);
}

void DrawParamTypeBadge(const char *tag, ImVec4 accent, const char *fullTypeTooltip = nullptr) {
    const auto &c = WorkspaceUI::Colors();
    const float h = ImGui::GetFrameHeight();
    const float w = CalcParamTypeBadgeWidth(tag);
    ImVec2 p = ImGui::GetCursorScreenPos();
    auto *draw = ImGui::GetWindowDrawList();
    ImVec4 bg{c.frameBg.x + (accent.x - c.frameBg.x) * 0.18f,
              c.frameBg.y + (accent.y - c.frameBg.y) * 0.18f,
              c.frameBg.z + (accent.z - c.frameBg.z) * 0.18f, 1.0f};
    ImVec4 bd{c.border.x + (accent.x - c.border.x) * 0.55f,
              c.border.y + (accent.y - c.border.y) * 0.55f,
              c.border.z + (accent.z - c.border.z) * 0.55f, 1.0f};
    const float r = 6.f;
    draw->AddRectFilled(p, {p.x + w, p.y + h}, ImGui::GetColorU32(bg), r);
    draw->AddRect(p, {p.x + w, p.y + h}, ImGui::GetColorU32(bd), r, 0, 1.f);
    ImVec2 ts = ImGui::CalcTextSize(tag);
    draw->AddText({p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f}, ImGui::GetColorU32(accent), tag);
    ImGui::Dummy({w, h});
    if (fullTypeTooltip && *fullTypeTooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("%s", fullTypeTooltip);
    }
}

void DrawParamRowDivider() {
    const float w = std::max(1.f, ImGui::GetContentRegionAvail().x);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(
        {p.x, p.y + 3.f}, {p.x + w, p.y + 3.f},
        ImGui::GetColorU32(WorkspaceUI::Colors().borderSoft), 1.f);
    ImGui::Dummy({w, 7.f});
}

bool DrawInlineBoolPill(const char *id, bool *value) {
    bool changed = false;
    const auto &c = WorkspaceUI::Colors();
    ImGui::PushID(id);
    const float segH = ImGui::GetFrameHeight();
    const float pad = 2.f;
    const float segW = std::max(ImGui::GetFontSize() * 4.4f,
                                std::max(ImGui::CalcTextSize("False").x, ImGui::CalcTextSize("True").x) + 20.f);
    const float totalW = segW * 2.f + pad * 2.f;
    const float totalH = segH;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    auto *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, {origin.x + totalW, origin.y + totalH}, ImGui::GetColorU32(c.frameBg), 8.f);
    draw->AddRect(origin, {origin.x + totalW, origin.y + totalH}, ImGui::GetColorU32(c.border), 8.f, 0, 1.f);

    auto drawHalf = [&](const char *lbl, bool targetVal, float offsetX) {
        const bool active = (*value == targetVal);
        ImVec2 sMin{origin.x + pad + offsetX, origin.y + pad};
        ImVec2 sMax{sMin.x + segW, origin.y + totalH - pad};
        if (active) {
            ImVec4 fill = targetVal
                ? ImVec4(c.frameBg.x + (c.ok.x - c.frameBg.x) * 0.32f,
                         c.frameBg.y + (c.ok.y - c.frameBg.y) * 0.32f,
                         c.frameBg.z + (c.ok.z - c.frameBg.z) * 0.32f, 1.f)
                : c.segmentedThumb;
            ImVec4 border = targetVal ? c.ok : c.border;
            draw->AddRectFilled(sMin, sMax, ImGui::GetColorU32(fill), 6.f);
            draw->AddRect(sMin, sMax, ImGui::GetColorU32(border), 6.f, 0, 1.f);
        }
        ImGui::SetCursorScreenPos(sMin);
        if (ImGui::InvisibleButton(lbl, {segW, std::max(1.f, totalH - pad * 2.f)})) {
            if (*value != targetVal) {
                *value = targetVal;
                changed = true;
            }
        }
        ImVec2 ts = ImGui::CalcTextSize(lbl);
        ImVec4 textCol = active
            ? (targetVal ? c.ok : ImGui::GetStyleColorVec4(ImGuiCol_Text))
            : c.dim;
        draw->AddText({sMin.x + (segW - ts.x) * 0.5f, sMin.y + ((sMax.y - sMin.y) - ts.y) * 0.5f},
                      ImGui::GetColorU32(textCol), lbl);
    };
    drawHalf("False", false, 0.f);
    drawHalf("True", true, segW);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({totalW, totalH});
    ImGui::PopID();
    return changed;
}

bool ValidateNumericText(const ParamBadgeStyle &st, const std::string &txt) {
    if (txt.empty()) return false;
    try {
        size_t pos = 0;
        if (st.isFloat) {
            (void)std::stod(txt, &pos);
        } else if (st.isPtr) {
            if (st.isUnsigned) (void)std::stoull(txt, &pos, 0);
            else (void)std::stoll(txt, &pos, 0);
        } else if (st.isUnsigned) {
            if (txt[0] == '-') return false;
            (void)std::stoull(txt, &pos, 10);
        } else {
            (void)std::stoll(txt, &pos, 10);
        }
        while (pos < txt.size() && std::isspace(static_cast<unsigned char>(txt[pos]))) ++pos;
        return pos == txt.size();
    } catch (...) {
        return false;
    }
}

void StepIntegerText(const ParamBadgeStyle &st, std::string &txt, int delta) {
    try {
        if (st.isUnsigned) {
            uint64_t v = txt.empty() ? 0ULL : std::stoull(txt, nullptr, 10);
            if (delta < 0) v = (v > 0) ? (v - 1) : 0;
            else ++v;
            txt = std::to_string(v);
        } else {
            int64_t v = txt.empty() ? 0LL : std::stoll(txt, nullptr, 10);
            v += delta;
            txt = std::to_string(v);
        }
    } catch (...) {
        txt = delta > 0 ? "1" : "0";
    }
}

void DrawTypedScalarControl(Il2CppType *type, const ParamBadgeStyle &st, const std::string &paramName,
                            const std::string &fullTypeName, ClassesTab::ParamValue &param,
                            float alignedControlX, bool allowInlineLayout,
                            const std::vector<EnumOptionEntry> *enumOpts = nullptr,
                            bool createIl2cppStringOnEdit = true) {
    const auto &c = WorkspaceUI::Colors();
    const float rowStartX = ImGui::GetCursorPosX();
    const float availW = ImGui::GetContentRegionAvail().x;

    // Label block: [type badge] paramName
    DrawParamTypeBadge(st.tag, st.accent, fullTypeName.c_str());
    ImGui::SameLine(0.f, 7.f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(paramName.c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("%s %s", fullTypeName.c_str(), paramName.c_str());
    }

    const float afterLabelX = ImGui::GetCursorPosX();
    const float targetX = std::max(rowStartX + alignedControlX, afterLabelX + 10.f);
    const float remainingInline = (rowStartX + availW) - targetX;
    const bool useInline = allowInlineLayout && remainingInline >= ImGui::GetFontSize() * 10.5f;

    if (useInline) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(targetX);
    }

    const float ctrlW = std::max(80.f, ImGui::GetContentRegionAvail().x);

    if (st.isBool) {
        if (param.value != "True" && param.value != "False") {
            param.value = "False";
            param.selectionInitialized = true;
            param.explicitNull = false;
        }
        bool bVal = (param.value == "True");
        if (DrawInlineBoolPill("##BoolVal", &bVal)) {
            param.value = bVal ? "True" : "False";
            param.explicitNull = false;
            param.selectionInitialized = true;
        }
        return;
    }

    if (st.isString) {
        bool isNull = param.explicitNull;
        const float chipW = ImGui::CalcTextSize("Null").x + ImGui::GetStyle().FramePadding.x * 2.f + 12.f;
        const float inputW = std::max(64.f, ctrlW - chipW - ImGui::GetStyle().ItemSpacing.x);
        if (isNull) {
            ImGui::BeginDisabled();
            std::string nullDisp = "null";
            ImGui::SetNextItemWidth(inputW);
            ImGui::PushStyleColor(ImGuiCol_Text, c.dim);
            Keyboard::InputString("##StrNull", "null", nullDisp, ImGuiInputTextFlags_ReadOnly);
            ImGui::PopStyleColor();
            ImGui::EndDisabled();
        } else {
            ImGui::SetNextItemWidth(inputW);
            if (Keyboard::InputString("##StrVal", st.hint, param.value)) {
                param.explicitNull = false;
                param.selectionInitialized = true;
                if (createIl2cppStringOnEdit) {
                    param.object = Il2cpp::NewString(param.value.c_str());
                    param.owner = Il2cpp::GC::RetainObject(param.object);
                }
            }
        }
        ImGui::SameLine();
        if (WorkspaceUI::ToggleChip("Null##StrNullChip", &isNull)) {
            if (isNull) {
                param = ClassesTab::ParamValue{};
                param.explicitNull = true;
                param.selectionInitialized = true;
                param.value = "null";
            } else {
                param.explicitNull = false;
                param.selectionInitialized = true;
                param.value.clear();
                if (createIl2cppStringOnEdit) {
                    param.object = Il2cpp::NewString("");
                    param.owner = Il2cpp::GC::RetainObject(param.object);
                }
            }
        }
        return;
    }

    if (type && type->isEnum()) {
        std::vector<EnumOptionEntry> localOpts;
        const auto &opts = enumOpts ? *enumOpts : (localOpts = EnumerateEnumOptions(type->getClass()));
        if (!param.selectionInitialized && param.value.empty() && !opts.empty()) {
            param.value = opts.front().name;
            param.selectionInitialized = true;
        }
        std::string preview = param.value.empty() ? "Choose value..." : param.value;
        for (const auto &opt : opts) {
            if (opt.name == param.value) {
                preview = opt.name + " (" + std::to_string(opt.value) + ")";
                break;
            }
        }
        ImGui::SetNextItemWidth(ctrlW);
        if (ImGui::BeginCombo("##EnumVal", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            static std::unordered_map<ImGuiID, std::string> enumFilters;
            ImGuiID cid = ImGui::GetID("##EnumFilter");
            std::string &ef = enumFilters[cid];
            if (opts.size() > 10) {
                ImGui::SetNextItemWidth(std::max(80.f, ImGui::GetContentRegionAvail().x));
                Keyboard::InputString("##EnumSearch", "Filter enum...", ef);
                ImGui::Separator();
            }
            std::string qLow = ef;
            for (char &ch : qLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            for (const auto &opt : opts) {
                char itemBuf[192]{};
                snprintf(itemBuf, sizeof(itemBuf), "%s (%lld)", opt.name.c_str(), static_cast<long long>(opt.value));
                if (!qLow.empty()) {
                    std::string hay = itemBuf;
                    for (char &ch : hay) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (hay.find(qLow) == std::string::npos) continue;
                }
                const bool sel = (param.value == opt.name);
                if (ImGui::Selectable(itemBuf, sel)) {
                    param.value = opt.name;
                    param.explicitNull = false;
                    param.selectionInitialized = true;
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return;
    }

    if (st.isChar) {
        if (!param.selectionInitialized && param.value.empty()) {
            param.value = st.defaultVal;
            param.selectionInitialized = true;
        }
        char codePreview[32]{};
        if (!param.value.empty()) {
            snprintf(codePreview, sizeof(codePreview), "0x%02X", static_cast<unsigned char>(param.value[0]));
        }
        const float prevW = codePreview[0] ? (ImGui::CalcTextSize(codePreview).x + 12.f) : 0.f;
        ImGui::SetNextItemWidth(std::max(60.f, ctrlW - prevW));
        if (Keyboard::InputString("##CharVal", st.hint, param.value)) {
            if (param.value.size() > 1) param.value.resize(1);
            param.explicitNull = false;
            param.selectionInitialized = true;
        }
        if (codePreview[0]) {
            ImGui::SameLine();
            ImGui::TextColored(c.dim, "%s", codePreview);
        }
        return;
    }

    // Numeric primitives (i8..u64, f32, f64, nint, nuint)
    if (!param.selectionInitialized && param.value.empty()) {
        param.value = st.defaultVal;
        param.selectionInitialized = true;
        param.explicitNull = false;
    }
    const bool valid = ValidateNumericText(st, param.value);
    const bool showSteppers = st.isIntStep && ctrlW >= ImGui::GetFontSize() * 11.5f;
    const float btnSz = ImGui::GetFrameHeight();
    const float sp = ImGui::GetStyle().ItemSpacing.x;
    const float inputW = showSteppers ? std::max(64.f, ctrlW - (btnSz * 2.f + sp * 2.f)) : ctrlW;

    if (!valid) {
        ImGui::PushStyleColor(ImGuiCol_Border, c.danger);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);
    }
    ImGui::SetNextItemWidth(inputW);
    if (Keyboard::InputString("##NumVal", st.hint, param.value)) {
        param.explicitNull = false;
        param.selectionInitialized = true;
    }
    if (!valid) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::SetTooltip("Enter a valid %s value.", fullTypeName.c_str());
        }
    }
    if (showSteppers) {
        ImGui::SameLine(0.f, sp * 0.6f);
        if (ImGui::Button("-##Dec", {btnSz, btnSz})) {
            StepIntegerText(st, param.value, -1);
            param.explicitNull = false;
            param.selectionInitialized = true;
        }
        ImGui::SameLine(0.f, sp * 0.5f);
        if (ImGui::Button("+##Inc", {btnSz, btnSz})) {
            StepIntegerText(st, param.value, 1);
            param.explicitNull = false;
            param.selectionInitialized = true;
        }
    }
}
} // namespace

void ClassesTab::CallerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                            Il2CppObject *thiz)
{
    static ImGuiIO &io = ImGui::GetIO();
    FinalizeFinishedBatchIfReady(callResults);
    auto methodResultsIt = callResults.find(method);
    if (methodResultsIt == callResults.end())
        methodResultsIt = callResults.emplace(method, (size_t)5).first;
    auto &methodResults = methodResultsIt->second;

    bool methodIsStatic = Il2cpp::GetIsMethodStatic(method);
    auto &params = paramMap[method];
    std::string thisKey = thiz ? "this@" + std::to_string(reinterpret_cast<uintptr_t>(thiz)) : "this";
    auto tickIt = methodTickAllSlot.find(method);
    if (tickIt == methodTickAllSlot.end()) {
        tickIt = methodTickAllSlot.emplace(method, MultiCallPolicy::kNoTickAllSlot).first;
    }
    int &tickSlot = tickIt->second;
    auto &multiSel = methodSelectedInstances[method];
    auto &paramObjMultiSel = methodParamSelectedObjects[method];
    auto &paramEnumMultiSel = methodParamSelectedEnums[method];

    std::vector<Il2CppObject *> thisCandidates;
    if (!methodIsStatic) {
        thisCandidates = BuildMethodCandidateList(klass, thiz, params[thisKey].object);
        MultiCallPolicy::NormalizeTickAllSlot(tickSlot, MultiCallPolicy::kThisSlot, thisCandidates.size());
        bool thisTickAll = (tickSlot == MultiCallPolicy::kThisSlot);
        methodAllInstancesMode[method] = thisTickAll;

        ImGui::BeginDisabled(thisCandidates.size() <= 1);
        if (ImGui::Checkbox(thisCandidates.size() <= 1 ? "Tick All Instances (need >1)##ThisTickAll"
                                                       : "Tick All Instances##ThisTickAll",
                            &thisTickAll)) {
            MultiCallPolicy::SetTickAllSlot(tickSlot, MultiCallPolicy::kThisSlot, thisTickAll, thisCandidates.size());
            methodAllInstancesMode[method] = (tickSlot == MultiCallPolicy::kThisSlot);
        }
        ImGui::EndDisabled();

        if (tickSlot == MultiCallPolicy::kThisSlot) {
            PublishObjectScan(klass);
            auto &scan = ObjectScans()[klass];
            if (ImGui::SmallButton(scan.active ? "Scanning..." : "Scan Instances")) StartObjectScan(klass, false);
            ImGui::SameLine();
            ImGui::TextDisabled("Loop driver: this (%zu selected / %zu candidates)",
                                multiSel.empty() ? thisCandidates.size() : multiSel.size(),
                                thisCandidates.size());
            if (!thisCandidates.empty()) {
                static std::unordered_map<MethodInfo *, std::string> thisMultiFilters;
                std::string &thisFilter = thisMultiFilters[method];
                const bool hasFilter = !thisFilter.empty();
                const float clearW = hasFilter ? (ImGui::CalcTextSize("X").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x) : 0.f;
                ImGui::SetNextItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x - clearW));
                Keyboard::InputString("##ThisMultiFilter", "Search instances (name, type, 0xaddr)...", thisFilter);
                if (hasFilter) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X##ClrThisMultiFilt")) thisFilter.clear();
                }
                std::vector<std::pair<Il2CppObject *, std::string>> filteredThis;
                if (hasFilter) {
                    std::string qLow = thisFilter;
                    for (char &c : qLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    for (Il2CppObject *inst : thisCandidates) {
                        char addrBuf[32]{};
                        snprintf(addrBuf, sizeof(addrBuf), "%p", inst);
                        std::string lbl = InstanceDescription(klass, inst, klass->getName()) + " [" + addrBuf + "]";
                        for (auto &ch : lbl) if (ch == '\n' || ch == '\r') ch = ' ';
                        std::string hay = lbl;
                        for (char &c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (hay.find(qLow) != std::string::npos)
                            filteredThis.emplace_back(inst, std::move(lbl));
                    }
                }
                if (ImGui::SmallButton("Select All##ThisSub")) {
                    if (hasFilter) {
                        for (const auto &entry : filteredThis) multiSel.insert(entry.first);
                    } else {
                        multiSel.insert(thisCandidates.begin(), thisCandidates.end());
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear##ThisSub")) multiSel.clear();
                const size_t visCount = hasFilter ? filteredThis.size() : thisCandidates.size();
                if (hasFilter) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%zu / %zu)", visCount, thisCandidates.size());
                }
                float h = std::min(io.DisplaySize.y * 0.22f, ImGui::GetFrameHeightWithSpacing() * static_cast<float>(std::max<size_t>(1, visCount) + 1));
                ImGui::BeginChild("##CallerMultiInstList", {0, std::max(ImGui::GetFrameHeightWithSpacing() * 2.f, h)}, ImGuiChildFlags_Border);
                if (visCount == 0) {
                    ImGui::TextDisabled("No matching instances.");
                } else {
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(visCount), ImGui::GetFrameHeightWithSpacing());
                    while (clipper.Step()) {
                        for (int idx = clipper.DisplayStart; idx < clipper.DisplayEnd; ++idx) {
                            Il2CppObject *inst = hasFilter ? filteredThis[idx].first : thisCandidates[idx];
                            bool sel = multiSel.count(inst) > 0;
                            std::string itemLbl;
                            if (hasFilter) {
                                itemLbl = filteredThis[idx].second;
                            } else {
                                char addrBuf[32]{};
                                snprintf(addrBuf, sizeof(addrBuf), "%p", inst);
                                itemLbl = InstanceDescription(klass, inst, klass->getName()) + " [" + addrBuf + "]";
                                for (auto &ch : itemLbl) if (ch == '\n' || ch == '\r') ch = ' ';
                            }
                            ImGui::PushID(inst);
                            if (ImGui::Checkbox(itemLbl.c_str(), &sel)) {
                                if (sel) multiSel.insert(inst);
                                else multiSel.erase(inst);
                            }
                            ImGui::PopID();
                        }
                    }
                }
                ImGui::EndChild();
            }
        } else {
            auto &thisParam = params[thisKey];
            if (thiz && !thisParam.selectionInitialized) { SelectParamObject(thisParam, klass, thiz); thisParam.selectionInitialized = true; }
            auto label = Util::extractTypeName(Il2cpp::GetClassType(klass)) + " this";
            InlineObjectSelector(thisKey.c_str(), klass, label.c_str(), thisParam,
                                 strcmp(method->getName(), ".ctor") == 0, thiz);
        }
    }

    struct ParamSlotMeta {
        bool isObject = false;
        bool isEnum = false;
        std::vector<Il2CppObject *> objCandidates;
        std::vector<EnumOptionEntry> enumOptions;
    };
    std::vector<ParamSlotMeta> slotMeta(paramsInfo.size());

    if (!paramsInfo.empty()) {
        ImGui::Spacing();
        char paramHeader[64]{};
        snprintf(paramHeader, sizeof(paramHeader), "PARAMETERS (%zu)", paramsInfo.size());
        WorkspaceUI::SectionLabel(paramHeader);
    }

    // Compute a clean aligned value-column width across scalar/enum rows in this method.
    const float paramRegionW = ImGui::GetContentRegionAvail().x;
    float alignedLabelW = 0.f;
    for (int k = 0; k < static_cast<int>(paramsInfo.size()); k++) {
        auto &[name, type] = paramsInfo[k];
        if (!type) continue;
        bool isScalarOrEnum = type->isPrimitive() || type->isEnum() || strcmp(type->getName(), "System.String") == 0;
        if (!isScalarOrEnum) continue;
        ParamBadgeStyle st = DescribeParamType(type);
        std::string pName = name ? name : ("arg" + std::to_string(k));
        float w = CalcParamTypeBadgeWidth(st.tag) + 7.f + ImGui::CalcTextSize(pName.c_str()).x + 12.f;
        if (w <= paramRegionW * 0.44f && w > alignedLabelW)
            alignedLabelW = w;
    }
    const bool allowInlineScalars = (paramRegionW >= ImGui::GetFontSize() * 19.f);

    for (int k = 0; k < static_cast<int>(paramsInfo.size()); k++)
    {
        auto &[name, type] = paramsInfo[k];
        auto paramKey = std::to_string(reinterpret_cast<uintptr_t>(method)) + ":" + std::to_string(k);
        auto &param = params[paramKey];

        if (k > 0) DrawParamRowDivider();
        else ImGui::Dummy({0, 2.f});

        if (!type) { ImGui::TextDisabled("Parameter %d: metadata unavailable", k); continue; }
        std::string typeName = Util::extractTypeName(type);
        std::string paramName = name ? name : ("arg" + std::to_string(k));
        ParamBadgeStyle st = DescribeParamType(type);
        if (!type->isPrimitive() && !type->getClass()) {
            DrawParamTypeBadge(st.tag, st.accent, typeName.c_str());
            ImGui::SameLine(0.f, 7.f);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s %s", typeName.c_str(), paramName.c_str());
            ImGui::TextDisabled("Parameter type cannot be resolved by this runtime.");
            continue;
        }

        ImGui::PushID(k);
        if (!type->isPrimitive() && !type->isEnum() && strcmp(type->getName(), "System.String") != 0) {
            Il2CppClass *pKlass = type->getClass();
            slotMeta[k].isObject = true;
            slotMeta[k].objCandidates = BuildMethodCandidateList(pKlass, nullptr, param.object);
            const auto &cands = slotMeta[k].objCandidates;
            MultiCallPolicy::NormalizeTickAllSlot(tickSlot, k, cands.size());
            bool kTickAll = (tickSlot == k);

            // Clean dedicated row header: [obj/struct] paramName (TypeName) [status]  [Tick All]
            DrawParamTypeBadge(st.tag, st.accent, typeName.c_str());
            ImGui::SameLine(0.f, 7.f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(paramName.c_str());
            ImGui::SameLine(0.f, 6.f);
            ImGui::TextColored(WorkspaceUI::Colors().dim, "(%s)", typeName.c_str());
            if (tickSlot != k) {
                ImGui::SameLine(0.f, 8.f);
                if (param.object) {
                    WorkspaceUI::StatusChip("Selected", WorkspaceUI::ChipTone::Ok);
                } else if (param.explicitNull) {
                    WorkspaceUI::StatusChip("null", WorkspaceUI::ChipTone::Warn);
                } else {
                    WorkspaceUI::StatusChip("unset", WorkspaceUI::ChipTone::Neutral);
                }
            }

            if (cands.size() > 1) {
                char tickLbl[96]{};
                snprintf(tickLbl, sizeof(tickLbl), "Tick All (%zu)##P%d", cands.size(), k);
                if (ImGui::Checkbox(tickLbl, &kTickAll)) {
                    MultiCallPolicy::SetTickAllSlot(tickSlot, k, kTickAll, cands.size());
                }
            }

            if (tickSlot == k) {
                auto &selSet = paramObjMultiSel[k];
                ImGui::SameLine();
                ImGui::TextDisabled("Loop driver: %zu / %zu", selSet.empty() ? cands.size() : selSet.size(), cands.size());
                static std::unordered_map<std::string, std::string> paramMultiFilters;
                std::string &paramFilter = paramMultiFilters[paramKey];
                const bool hasPFilter = !paramFilter.empty();
                const float clearW = hasPFilter ? (ImGui::CalcTextSize("X").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x) : 0.f;
                ImGui::SetNextItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x - clearW));
                Keyboard::InputString("##ParamMultiFilter", "Search instances (name, type, 0xaddr)...", paramFilter);
                if (hasPFilter) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X##ClrParamMultiFilt")) paramFilter.clear();
                }
                std::vector<std::pair<Il2CppObject *, std::string>> filteredCands;
                if (hasPFilter) {
                    std::string qLow = paramFilter;
                    for (char &c : qLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    for (Il2CppObject *cand : cands) {
                        char addrBuf[32]{};
                        snprintf(addrBuf, sizeof(addrBuf), "%p", cand);
                        std::string itemLbl = InstanceDescription(pKlass, cand, pKlass->getName()) + " [" + addrBuf + "]";
                        for (auto &ch : itemLbl) if (ch == '\n' || ch == '\r') ch = ' ';
                        std::string hay = itemLbl;
                        for (char &c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (hay.find(qLow) != std::string::npos)
                            filteredCands.emplace_back(cand, std::move(itemLbl));
                    }
                }
                if (ImGui::SmallButton("All##PSelAll")) {
                    if (hasPFilter) {
                        for (const auto &entry : filteredCands) selSet.insert(entry.first);
                    } else {
                        selSet.insert(cands.begin(), cands.end());
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear##PSelClr")) selSet.clear();
                const size_t visCount = hasPFilter ? filteredCands.size() : cands.size();
                if (hasPFilter) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%zu / %zu)", visCount, cands.size());
                }
                float h = std::min(io.DisplaySize.y * 0.20f, ImGui::GetFrameHeightWithSpacing() * static_cast<float>(std::max<size_t>(1, visCount) + 1));
                ImGui::BeginChild("##ParamMultiObjList", {0, std::max(ImGui::GetFrameHeightWithSpacing() * 2.f, h)}, ImGuiChildFlags_Border);
                if (visCount == 0) {
                    ImGui::TextDisabled("No matching instances.");
                } else {
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(visCount), ImGui::GetFrameHeightWithSpacing());
                    while (clipper.Step()) {
                        for (int idx = clipper.DisplayStart; idx < clipper.DisplayEnd; ++idx) {
                            Il2CppObject *cand = hasPFilter ? filteredCands[idx].first : cands[idx];
                            bool sel = selSet.count(cand) > 0;
                            std::string itemLbl;
                            if (hasPFilter) {
                                itemLbl = filteredCands[idx].second;
                            } else {
                                char addrBuf[32]{};
                                snprintf(addrBuf, sizeof(addrBuf), "%p", cand);
                                itemLbl = InstanceDescription(pKlass, cand, pKlass->getName()) + " [" + addrBuf + "]";
                                for (auto &ch : itemLbl) if (ch == '\n' || ch == '\r') ch = ' ';
                            }
                            ImGui::PushID(cand);
                            if (ImGui::Checkbox(itemLbl.c_str(), &sel)) {
                                if (sel) selSet.insert(cand);
                                else selSet.erase(cand);
                            }
                            ImGui::PopID();
                        }
                    }
                }
                ImGui::EndChild();
            } else {
                InlineObjectSelector(paramKey.c_str(), pKlass, "", param, true, nullptr, true);
            }
            ImGui::PopID();
            continue;
        }

        if (type->isEnum()) {
            Il2CppClass *eKlass = type->getClass();
            slotMeta[k].isEnum = true;
            slotMeta[k].enumOptions = EnumerateEnumOptions(eKlass);
            const auto &opts = slotMeta[k].enumOptions;
            MultiCallPolicy::NormalizeTickAllSlot(tickSlot, k, opts.size());
            bool kTickAll = (tickSlot == k);

            if (tickSlot == k) {
                DrawParamTypeBadge(st.tag, st.accent, typeName.c_str());
                ImGui::SameLine(0.f, 7.f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(paramName.c_str());
                ImGui::SameLine(0.f, 6.f);
                ImGui::TextColored(WorkspaceUI::Colors().dim, "(%s)", typeName.c_str());

                char tickLbl[96]{};
                snprintf(tickLbl, sizeof(tickLbl), "Tick All (%zu)##E%d", opts.size(), k);
                if (ImGui::Checkbox(tickLbl, &kTickAll)) {
                    MultiCallPolicy::SetTickAllSlot(tickSlot, k, kTickAll, opts.size());
                }
                auto &selSet = paramEnumMultiSel[k];
                ImGui::SameLine();
                ImGui::TextDisabled("Loop driver: %zu / %zu", selSet.empty() ? opts.size() : selSet.size(), opts.size());
                if (ImGui::SmallButton("All##ESelAll")) {
                    for (const auto &opt : opts) selSet.insert(opt.value);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear##ESelClr")) selSet.clear();
                float h = std::min(io.DisplaySize.y * 0.20f, ImGui::GetFrameHeightWithSpacing() * static_cast<float>(opts.size() + 1));
                ImGui::BeginChild("##ParamMultiEnumList", {0, std::max(ImGui::GetFrameHeightWithSpacing() * 2.f, h)}, ImGuiChildFlags_Border);
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(opts.size()), ImGui::GetFrameHeightWithSpacing());
                while (clipper.Step()) {
                    for (int idx = clipper.DisplayStart; idx < clipper.DisplayEnd; ++idx) {
                        const auto &opt = opts[idx];
                        bool sel = selSet.count(opt.value) > 0;
                        char itemLbl[128]{};
                        snprintf(itemLbl, sizeof(itemLbl), "%s (%lld)", opt.name.c_str(), static_cast<long long>(opt.value));
                        ImGui::PushID(idx);
                        if (ImGui::Checkbox(itemLbl, &sel)) {
                            if (sel) selSet.insert(opt.value);
                            else selSet.erase(opt.value);
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
            } else {
                DrawTypedScalarControl(type, st, paramName, typeName, param, alignedLabelW, allowInlineScalars, &opts);
                if (opts.size() > 1) {
                    char tickLbl[96]{};
                    snprintf(tickLbl, sizeof(tickLbl), "Tick All (%zu)##E%d", opts.size(), k);
                    if (ImGui::Checkbox(tickLbl, &kTickAll)) {
                        MultiCallPolicy::SetTickAllSlot(tickSlot, k, kTickAll, opts.size());
                    }
                }
            }
            ImGui::PopID();
            continue;
        }

        // Dedicated readable row for Boolean, numeric primitives, Char, and String
        DrawTypedScalarControl(type, st, paramName, typeName, param, alignedLabelW, allowInlineScalars);
        ImGui::PopID();
    }
    if (!paramsInfo.empty()) {
        DrawParamRowDivider();
    }

    bool batchRunning = false;
    size_t batchDone = 0, batchTotal = 0;
    {
        auto &runner = BatchRunner();
        std::lock_guard<std::mutex> lock(runner.mutex);
        batchRunning = runner.active;
        batchDone = runner.completed;
        batchTotal = runner.total;
    }
    if (batchRunning) {
        char cap[64]{};
        snprintf(cap, sizeof(cap), "MultiCall %zu / %zu...", batchDone, batchTotal);
        WorkspaceUI::ProgressBarPill(batchTotal ? static_cast<float>(batchDone) / static_cast<float>(batchTotal) : 0.f, cap);
        if (ImGui::SmallButton("Stop Batch")) BatchRunner().cancel.store(true);
    }

    float btnWidth = ImGui::CalcTextSize("Generate C++ Code").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    auto &callCount = callCounts[method];
    if (callCount < 1) callCount = 1;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    Keyboard::InputInt("Call Count", &callCount, 1, 1000, true);

    const bool anyTickAll = (tickSlot != MultiCallPolicy::kNoTickAllSlot);
    bool receiverAvailable = methodIsStatic || (tickSlot == MultiCallPolicy::kThisSlot
                                                ? !thisCandidates.empty()
                                                : (params[thisKey].object != nullptr));
    auto &delay = callDelays[method];
    if (delay.visible) {
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        Keyboard::InputInt("Delay (ms)##CallDelay", &delay.milliseconds, 0, 600000, true);
        ImGui::SetItemTooltip("Pause between calls.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove Delay")) {
            delay.visible = false;
            delay.milliseconds = 0;
        }
    } else if (ImGui::SmallButton("Add Delay")) {
        delay.visible = true;
    }
    ImGui::BeginDisabled(!receiverAvailable || batchRunning || Core::Shared().busy.load());
    WorkspaceUI::PushProminentButton();
    bool call = ImGui::Button(anyTickAll ? "Run Tick-All MultiCall" : "Call", ImVec2(btnWidth, 0));
    WorkspaceUI::PopProminentButton();
    ImGui::SameLine();
    ImGui::BeginDisabled(ReferenceUI::disableMainCalls || anyTickAll);
    bool onMain = ImGui::Button("Call in Main Thread");
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (call || onMain) {
        const int intervalMs = delay.visible ? std::max(0, delay.milliseconds) : 0;
        const int effectiveSlot = tickSlot;
        std::vector<Il2CppObject *> fixedArgs(paramsInfo.size(), nullptr);
        std::vector<std::shared_ptr<Il2CppObject>> baseOwners;
        bool hasParams = true;

        Il2CppObject *fixedThis = nullptr;
        std::vector<Il2CppObject *> driverObjects;
        std::vector<EnumOptionEntry> driverEnums;

        if (!methodIsStatic) {
            if (effectiveSlot == MultiCallPolicy::kThisSlot) {
                if (!multiSel.empty()) driverObjects.assign(multiSel.begin(), multiSel.end());
                else driverObjects = thisCandidates;
                if (driverObjects.empty()) {
                    hasParams = false;
                    Tool::AddNotification("Caller", "Scan or tick at least one instance.", false, 3);
                }
            } else {
                auto &target = params[thisKey];
                if (target.value.empty() || !target.object || !ReferenceUI::ObjectReadable(target.object)) {
                    hasParams = false;
                    Tool::AddNotification("Caller", "Choose a readable instance for this method.", false, 4);
                } else {
                    fixedThis = target.object;
                    baseOwners.push_back(Il2cpp::GC::RetainObject(fixedThis));
                }
            }
        }

        for (int k = 0; k < static_cast<int>(paramsInfo.size()) && hasParams; k++)
        {
            auto &[name, type] = paramsInfo[k];
            auto paramKey = std::to_string(reinterpret_cast<uintptr_t>(method)) + ":" + std::to_string(k);
            auto &param = params[paramKey];
            if (!type) { hasParams = false; break; }

            if (tickSlot == k) {
                if (slotMeta[k].isObject) {
                    const auto &selSet = paramObjMultiSel[k];
                    if (!selSet.empty()) {
                        for (Il2CppObject *c : slotMeta[k].objCandidates) {
                            if (selSet.count(c)) driverObjects.push_back(c);
                        }
                    } else {
                        driverObjects = slotMeta[k].objCandidates;
                    }
                    if (driverObjects.empty()) {
                        hasParams = false;
                        Tool::AddNotification("Caller", "No candidate objects for ticked-all parameter.", false, 3);
                    }
                } else if (slotMeta[k].isEnum) {
                    const auto &selSet = paramEnumMultiSel[k];
                    if (!selSet.empty()) {
                        for (const auto &opt : slotMeta[k].enumOptions) {
                            if (selSet.count(opt.value)) driverEnums.push_back(opt);
                        }
                    } else {
                        driverEnums = slotMeta[k].enumOptions;
                    }
                    if (driverEnums.empty()) {
                        hasParams = false;
                        Tool::AddNotification("Caller", "No enum constants selected for ticked-all parameter.", false, 3);
                    }
                }
                continue;
            }

            if (param.explicitNull) {
                if (type->isValueType()) { hasParams = false; break; }
                fixedArgs[k] = nullptr;
                continue;
            }
            if (!param.value.empty() || strcmp(type->getName(), "System.String") == 0)
            {
                try {
                    if (strcmp(type->getName(), "System.SByte") == 0)
                        fixedArgs[k] = ValueType<int8_t>{static_cast<int8_t>(std::stoi(param.value))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Byte") == 0)
                        fixedArgs[k] = ValueType<uint8_t>{static_cast<uint8_t>(std::stoul(param.value))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Int16") == 0)
                        fixedArgs[k] = ValueType<int16_t>{static_cast<int16_t>(std::stoi(param.value))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.UInt16") == 0)
                        fixedArgs[k] = ValueType<uint16_t>{static_cast<uint16_t>(std::stoul(param.value))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Char") == 0) {
                        uint16_t ch = param.value.empty() ? 0 : static_cast<unsigned char>(param.value[0]);
                        fixedArgs[k] = ValueType<uint16_t>{ch}.box(type->getClass());
                    }
                    else if (strcmp(type->getName(), "System.IntPtr") == 0)
                        fixedArgs[k] = ValueType<intptr_t>{static_cast<intptr_t>(std::stoll(param.value, nullptr, 0))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.UIntPtr") == 0)
                        fixedArgs[k] = ValueType<uintptr_t>{static_cast<uintptr_t>(std::stoull(param.value, nullptr, 0))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Int32") == 0)
                        fixedArgs[k] = ValueType<int>{std::stoi(param.value)}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Int64") == 0)
                        fixedArgs[k] = ValueType<long>{std::stol(param.value)}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.UInt32") == 0)
                        fixedArgs[k] = ValueType<unsigned int>{static_cast<unsigned int>(std::stoul(param.value))}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.UInt64") == 0)
                        fixedArgs[k] = ValueType<unsigned long>{std::stoul(param.value)}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Single") == 0)
                        fixedArgs[k] = ValueType<float>{std::stof(param.value)}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Double") == 0)
                        fixedArgs[k] = ValueType<double>{std::stod(param.value)}.box(type->getClass());
                    else if (strcmp(type->getName(), "System.Boolean") == 0)
                        fixedArgs[k] = ValueType<int>{param.value == "True" ? 1 : 0}.box(type->getClass());
                    else if (type->isEnum()) {
                        FieldInfo *ef = type->getClass() ? type->getClass()->getField(param.value.c_str()) : nullptr;
                        if (!ef) { hasParams = false; break; }
                        int32_t eval = 0;
                        Il2cpp::GetFieldStaticValue(ef, &eval);
                        fixedArgs[k] = ValueType<int32_t>{eval}.box(type->getClass());
                    }
                    else if (strcmp(type->getName(), "System.String") == 0)
                        fixedArgs[k] = Il2cpp::NewString(param.value.c_str());
                    else if (param.object && ReferenceUI::ObjectReadable(param.object))
                        fixedArgs[k] = param.object;
                    else
                        hasParams = false;

                    if (fixedArgs[k]) baseOwners.push_back(Il2cpp::GC::RetainObject(fixedArgs[k]));
                } catch (...) {
                    LOGE("Failed to parse param %s", name ? name : "?");
                    hasParams = false;
                }
            }
            else
            {
                hasParams = false;
            }
        }

        if (!hasParams) {
            LOGE("Not all params are set!");
            Tool::AddNotification("Caller", "Choose every argument, or explicitly choose Null Object for reference parameters.", false, 4);
        } else if (anyTickAll || (intervalMs > 0 && callCount > 1) ||
                   callCount > static_cast<int>(MultiCallPolicy::kDefaultChunkSize)) {
            std::vector<std::shared_ptr<Il2CppObject>> retainedDriverObjs;
            std::vector<int32_t> driverEnumValues;
            Il2CppClass *enumDriverKlass = (effectiveSlot >= 0 && slotMeta[effectiveSlot].isEnum && paramsInfo[effectiveSlot].second)
                                               ? paramsInfo[effectiveSlot].second->getClass()
                                               : nullptr;
            int initialSkip = 0;
            if (effectiveSlot == MultiCallPolicy::kThisSlot || (effectiveSlot >= 0 && slotMeta[effectiveSlot].isObject)) {
                retainedDriverObjs.reserve(driverObjects.size());
                for (Il2CppObject *obj : driverObjects) {
                    if (!obj || !ReferenceUI::ObjectReadable(obj) || !ReferenceUI::IsUnityObjectAlive(obj)) {
                        ++initialSkip;
                        continue;
                    }
                    retainedDriverObjs.push_back(Il2cpp::GC::RetainObject(obj));
                }
            } else if (effectiveSlot >= 0 && slotMeta[effectiveSlot].isEnum) {
                driverEnumValues.reserve(driverEnums.size());
                for (const auto &opt : driverEnums) driverEnumValues.push_back(static_cast<int32_t>(opt.value));
            }

            const size_t driverItems = enumDriverKlass ? driverEnumValues.size()
                                                       : (effectiveSlot != MultiCallPolicy::kNoTickAllSlot
                                                              ? retainedDriverObjs.size()
                                                              : size_t(1));
            const size_t repeats = static_cast<size_t>(std::max(1, callCount));
            const size_t totalCalls = driverItems * repeats;

            if (totalCalls == 0) {
                char msg[96]{};
                snprintf(msg, sizeof(msg), "All items skipped (%d unreadable/dead).", initialSkip);
                methodResults.push_back({msg, nullptr});
                Tool::AddNotification("MultiCall", msg, false, 3.0f);
            } else {
                auto &runner = BatchRunner();
                if (runner.worker.valid()) runner.worker.wait();
                {
                    std::lock_guard<std::mutex> lock(runner.mutex);
                    runner.active = true;
                    runner.method = method;
                    runner.cancel.store(false);
                    runner.completed = 0;
                    runner.total = totalCalls;
                    runner.okCount = 0;
                    runner.failCount = 0;
                    runner.skipCount = initialSkip;
                    runner.intervalMs = intervalMs;
                    runner.doneNoticePending = false;
                }
                const int capturedSlot = effectiveSlot;
                const bool useMain = (onMain || anyTickAll) && !ReferenceUI::disableMainCalls;
                runner.worker = std::async(std::launch::async,
                    [method, capturedSlot, useMain, totalCalls, driverItems, fixedThis, fixedArgs, intervalMs,
                     baseOwners = std::move(baseOwners), retainedDriverObjs = std::move(retainedDriverObjs),
                     driverEnumValues = std::move(driverEnumValues), enumDriverKlass]() mutable {
                        auto &runner = BatchRunner();
                        auto runFlat = [&](size_t flat) {
                            if (runner.cancel.load()) return;
                            std::vector<Il2CppObject *> callArgs = fixedArgs;
                            size_t itemIdx = driverItems ? flat % driverItems : 0;
                            Il2CppObject *recvObj = fixedThis;
                            std::shared_ptr<Il2CppObject> perIterOwner;
                            if (capturedSlot == MultiCallPolicy::kThisSlot) {
                                recvObj = retainedDriverObjs[itemIdx].get();
                            } else if (capturedSlot >= 0 && enumDriverKlass) {
                                Il2CppObject *boxedEnum = ValueType<int32_t>{driverEnumValues[itemIdx]}.box(enumDriverKlass);
                                if (boxedEnum) perIterOwner = Il2cpp::GC::RetainObject(boxedEnum);
                                callArgs[capturedSlot] = boxedEnum;
                            } else if (capturedSlot >= 0) {
                                callArgs[capturedSlot] = retainedDriverObjs[itemIdx].get();
                            }
                            try {
                                void *recv = nullptr;
                                if (recvObj && Il2cpp::GetClassType(recvObj->klass)) {
                                    recv = Il2cpp::GetClassType(recvObj->klass)->isValueType()
                                               ? Il2cpp::GetUnboxedValue(recvObj)
                                               : recvObj;
                                }
                                Il2CppException *exc = nullptr;
                                Il2cpp::RuntimeInvokeConvertArgs(method, recv, callArgs.data(),
                                                                 static_cast<int>(callArgs.size()), &exc);
                                std::lock_guard<std::mutex> lock(runner.mutex);
                                if (exc) ++runner.failCount; else ++runner.okCount;
                            } catch (...) {
                                std::lock_guard<std::mutex> lock(runner.mutex);
                                ++runner.failCount;
                            }
                            std::lock_guard<std::mutex> lock(runner.mutex);
                            ++runner.completed;
                        };
                        auto runRange = [&](size_t start, size_t end) {
                            for (size_t flat = start; flat < end; ++flat) {
                                if (runner.cancel.load()) break;
                                runFlat(flat);
                            }
                        };
                        auto dispatch = [&](size_t start, size_t end) {
                            if (useMain) {
                                Core::OnMain([&]() -> Core::Json {
                                    runRange(start, end);
                                    return {{"ok", true}};
                                }, runner.cancel);
                            } else {
                                std::unique_lock<std::recursive_mutex> rtLock(Il2cpp::RenderRuntimeMutex());
                                Il2cpp::RuntimeThreadLease rtLease;
                                if (rtLease) runRange(start, end);
                            }
                        };
                        MultiCallPolicy::RunBatch(totalCalls, intervalMs, dispatch,
                            [&] { return runner.cancel.load(); },
                            [](int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); });
                        std::lock_guard<std::mutex> lock(runner.mutex);
                        std::string slotTag = (capturedSlot == MultiCallPolicy::kThisSlot)
                                                  ? "this"
                                                  : (capturedSlot >= 0 ? ("param #" + std::to_string(capturedSlot)) : "repeat");
                        char summary[160]{};
                        snprintf(summary, sizeof(summary), "%s (%s): %d ok, %d failed, %d skipped (total %zu)",
                                 "Batch",
                                 slotTag.c_str(), runner.okCount, runner.failCount, runner.skipCount, runner.total);
                        runner.finalNotice = summary;
                        runner.doneNoticePending = true;
                        runner.active = false;
                    });
            }
        } else {
            for (int repeat = 0, recordedCall = 0; repeat < callCount; ++repeat) {
                Il2CppObject *result = nullptr;
                try {
                    if (strcmp(method->getName(), ".ctor") != 0 && fixedThis &&
                        Il2cpp::GetClassType(fixedThis->klass)->isValueType())
                    {
                        auto thizz = Il2cpp::GetUnboxedValue(fixedThis);
                        result = ReferenceUI::Invoke(method, thizz, fixedArgs.data(), static_cast<int>(paramsInfo.size()), onMain);
                    }
                    else
                    {
                        result = ReferenceUI::Invoke(method, fixedThis, fixedArgs.data(), static_cast<int>(paramsInfo.size()), onMain);
                    }
                } catch (const std::exception &e) {
                    Tool::AddNotification("Call failed", e.what(), false, 5);
                    break;
                }
                LOGPTR(result);
                if (!recordedCall)
                {
                    recordedCall = 1;
                }
                auto resultOwner = result ? Il2cpp::GC::RetainObject(result) : std::shared_ptr<Il2CppObject>{};
                if (result && strcmp(method->getName(), ".ctor") != 0)
                {
                    auto resultType = Il2cpp::GetClassType(result->klass);
                    if (resultType->isPrimitive())
                    {
                        std::vector<uintptr_t> visited;
                        auto j = result->dump(visited, 1);
                        methodResults.push_back(std::pair{j.begin().value().dump(), nullptr});
                    }
                    else if (strcmp(resultType->getName(), "System.String") == 0)
                    {
                        methodResults.push_back({((Il2CppString *)result)->to_string(), nullptr});
                    }
                    else if (resultType->isEnum())
                    {
                        auto str = result->invoke_method<Il2CppString *>("ToString");
                        methodResults.push_back(
                            {str ? str->to_string() : std::string("<enum>"), nullptr});
                    }
                    else
                    {
                        auto toString = result->klass->getMethod("ToString", 0);
                        if (toString)
                        {
                            Il2CppString *str = nullptr;
                            if (resultType->isValueType())
                            {
                                auto thizz = Il2cpp::GetUnboxedValue(result);
                                str = (Il2CppString *)Il2cpp::RuntimeInvokeConvertArgs(toString, thizz, nullptr, 0);
                            }
                            else
                            {
                                str = toString->invoke_static<Il2CppString *>(result);
                            }
                            if (str)
                            {
                                methodResults.push_back({str->to_string(), result});
                            }
                            else
                            {
                                methodResults.push_back({"the call returned null", result});
                            }
                        }
                        else
                        {
                            char resultStr[16]{0};
                            sprintf(resultStr, "%p", result);
                            methodResults.push_back({resultStr, result});
                        }
                    }
                    savedSet[resultType->getClass()].insert(result);
                }
                else
                {
                    methodResults.push_back({"the call returned null", nullptr});
                }
            }
        }
    }
    if (!methodResults.empty())
    {
        ImGui::Separator();
        ImGui::Text("Call Results:");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear##CallResults"))
        {
            callResults.at(method).clear();
        }
        int rIdx = 0;
        for (auto [callResult, object] : callResults.at(method))
        {
            ImGui::PushID(rIdx++);
            if (object)
            {
                if (ImGui::Button(callResult.c_str()))
                {
                    setJsonObject(object);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Dump"))
                {
                    std::vector<uintptr_t> visited;
                    auto dumped = object->dump(visited, 4);
                    char fileName[256]{};
                    snprintf(fileName, sizeof(fileName), "dump_%s_%p.json", object->klass->getName(), object);
                    Util::FileWriter w(fileName);
                    w.write(dumped.dump(2).c_str());
                    Tool::AddNotification("Caller", std::string("Dumped ") + fileName, true, 3.0f);
                }
            }
            else
            {
                ImGui::Text("%s", callResult.c_str());
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
}

bool ClassesTab::isMethodHooked(MethodInfo *method)
{
    return hookerMap.find(method->methodPointer) != hookerMap.end();
}

void ClassesTab::PatcherView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                             Il2CppObject *thiz)
{
    if (ReferenceUI::DrawPatchBanner(method)) return;
    if (!method || !method->methodPointer)
    {
        ImGui::TextColored(WorkspaceUI::Colors().danger, "Method pointer is null.");
        return;
    }

    auto *type = method->getReturnType();
    const char *rawTypeName = (type && type->getName()) ? type->getName() : "";
    std::string typeName = rawTypeName ? rawTypeName : "";
    std::string activeText;
    {
        std::lock_guard<std::mutex> guard(oMapMtx);
        activeText = oMap[method].text;
    }

    ImGui::TextColored(WorkspaceUI::Colors().dim, "Return type: %s",
                       type ? Util::extractTypeName(type).c_str() : "<unknown>");

    auto applyMethodPatch = [method](Patcher &p, const std::string &displayText, bool sessionLocalPtr = false) {
        std::lock_guard<std::mutex> guard(oMapMtx);
        auto &o = oMap[method];
        if (!o.text.empty())
        {
            Tool::AddNotification("Patcher", "Restore the active return patch first.", false, 3);
            return;
        }
        o.patchedBytes = p.getCode();
        auto backup = p.patch();
        if (o.bytes.empty())
            o.bytes = backup;
        o.text = displayText;
    };

    auto restoreMethodPatch = [method]() {
        std::lock_guard<std::mutex> guard(oMapMtx);
        auto &o = oMap[method];
        if (!o.bytes.empty() && method->methodPointer)
        {
            memcpy(method->methodPointer, o.bytes.data(), o.bytes.size());
            __builtin___clear_cache(reinterpret_cast<char *>(method->methodPointer),
                                    reinterpret_cast<char *>(method->methodPointer) + o.bytes.size());
        }
        o.bytes.clear();
        o.patchedBytes.clear();
        o.text.clear();
    };

    bool showAdvanced = false;
    if (!activeText.empty())
    {
        ImGui::TextColored(WorkspaceUI::Colors().ok, "Patched -> %s", activeText.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Restore"))
            restoreMethodPatch();
    }
    else if (typeName == "System.Boolean")
    {
        if (ImGui::Button("Return True"))
        {
            Patcher p{method};
            p.movBool(true);
            p.ret();
            applyMethodPatch(p, "True");
        }
        ImGui::SameLine();
        if (ImGui::Button("Return False"))
        {
            Patcher p{method};
            p.movBool(false);
            p.ret();
            applyMethodPatch(p, "False");
        }
    }
    else if (typeName == "System.Void")
    {
        if (ImGui::Button("NOP (Early Return)"))
        {
            Patcher p{method};
            p.ret();
            applyMethodPatch(p, "NOP");
        }
    }
    else if (type && type->isEnum())
    {
        auto *enumCls = type->getClass();
        std::vector<FieldInfo *> enumFields;
        if (enumCls)
        {
            for (auto *f : enumCls->getFields())
            {
                auto *ft = f ? f->getType() : nullptr;
                if (f && ((ft && Il2cpp::GetTypeIsStatic(ft)) || (Il2cpp::GetFieldFlags(f) & FIELD_ATTRIBUTE_STATIC)))
                {
                    const char *fn = f->getName();
                    if (fn && std::strcmp(fn, "value__") != 0)
                        enumFields.push_back(f);
                }
            }
        }
        static std::unordered_map<MethodInfo *, int> enumPick;
        int &idx = enumPick[method];
        if (enumFields.empty())
        {
            ImGui::TextDisabled("No enum constants found.");
            showAdvanced = true;
        }
        else
        {
            if (idx < 0 || idx >= static_cast<int>(enumFields.size())) idx = 0;
            static std::unordered_map<MethodInfo *, std::string> patchEnumFilters;
            const char *curName = enumFields[idx]->getName();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.f);
            if (ImGui::BeginCombo("##RetEnumCombo", curName ? curName : "<enum>"))
            {
                std::string &pf = patchEnumFilters[method];
                ImGui::SetNextItemWidth(-1);
                Keyboard::InputString("##PatchEnumSearch", "Filter enum...", pf);
                std::string pfLow = pf;
                for (char &ch : pfLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                for (int ei = 0; ei < static_cast<int>(enumFields.size()); ++ei)
                {
                    const char *fn = enumFields[ei]->getName();
                    int64_t ev = 0;
                    Il2cpp::GetFieldStaticValue(enumFields[ei], &ev);
                    std::string itemLbl = std::string(fn ? fn : "?") + " (" + std::to_string(ev) + ")";
                    if (!pfLow.empty()) {
                        std::string h = itemLbl;
                        for (char &ch : h) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        if (h.find(pfLow) == std::string::npos) continue;
                    }
                    if (ImGui::Selectable(itemLbl.c_str(), idx == ei))
                        idx = ei;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Patch Enum"))
            {
                FieldInfo *chosen = enumFields[idx];
                int64_t ev = 0;
                Il2cpp::GetFieldStaticValue(chosen, &ev);
                Patcher p{method};
                p.movInt64(ev);
                p.ret();
                applyMethodPatch(p, chosen->getName() ? chosen->getName() : std::to_string(ev));
            }
        }
    }
    else if (typeName == "System.SByte" || typeName == "System.Byte" ||
             typeName == "System.Int16" || typeName == "System.UInt16" ||
             typeName == "System.Int32" || typeName == "System.UInt32" ||
             typeName == "System.Int64" || typeName == "System.UInt64" ||
             typeName == "System.Single" || typeName == "System.Double" ||
             typeName == "System.Char" || typeName == "System.String" ||
             typeName == "System.IntPtr" || typeName == "System.UIntPtr")
    {
        static std::unordered_map<MethodInfo *, std::string> retDrafts;
        auto itDraft = retDrafts.find(method);
        if (itDraft == retDrafts.end())
        {
            std::string initVal = (typeName == "System.String") ? "" :
                                  (typeName == "System.Char") ? "A" :
                                  (typeName == "System.IntPtr" || typeName == "System.UIntPtr") ? "0x0" : "0";
            itDraft = retDrafts.emplace(method, std::move(initVal)).first;
        }
        std::string &draft = itDraft->second;
        bool isString = (typeName == "System.String");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.5f);
        Keyboard::InputString("##PatchRetInput",
                              isString ? "Return string..." : "Return value...",
                              draft, 0, false);
        ImGui::SameLine();
        if (ImGui::Button("Patch Return"))
        {
            if (!isString && draft.empty())
            {
                Tool::AddNotification("Patcher", "Enter a value before patching.", false, 3);
            }
            else
            {
                try
                {
                    Patcher p{method};
                    bool sessionPtr = false;
                    if (typeName == "System.SByte") p.movInt8(static_cast<int8_t>(std::stoi(draft)));
                    else if (typeName == "System.Byte") p.movUInt8(static_cast<uint8_t>(std::stoul(draft)));
                    else if (typeName == "System.Int16") p.movInt16(static_cast<int16_t>(std::stoi(draft)));
                    else if (typeName == "System.UInt16") p.movUInt16(static_cast<uint16_t>(std::stoul(draft)));
                    else if (typeName == "System.Int32") p.movInt32(std::stoi(draft));
                    else if (typeName == "System.UInt32") p.movUInt32(static_cast<uint32_t>(std::stoul(draft)));
                    else if (typeName == "System.Int64") p.movInt64(static_cast<int64_t>(std::stoll(draft)));
                    else if (typeName == "System.UInt64") p.movUInt64(static_cast<uint64_t>(std::stoull(draft)));
                    else if (typeName == "System.Single") p.movFloat(std::stof(draft));
                    else if (typeName == "System.Double") p.movDouble(std::stod(draft));
                    else if (typeName == "System.Char") p.movUInt16(static_cast<uint16_t>(static_cast<unsigned char>(draft[0])));
                    else if (typeName == "System.IntPtr") p.movInt64(static_cast<int64_t>(std::stoll(draft, nullptr, 0)));
                    else if (typeName == "System.UIntPtr") p.movUInt64(static_cast<uint64_t>(std::stoull(draft, nullptr, 0)));
                    else if (isString)
                    {
                        p.movPtr(Il2cpp::NewString(draft.c_str()));
                        sessionPtr = true;
                    }
                    p.ret();
                    applyMethodPatch(p, draft, sessionPtr);
                }
                catch (const std::exception &e)
                {
                    Tool::AddNotification("Patcher", std::string("Invalid value: ") + e.what(), false, 4);
                }
            }
        }
    }
    else if (type && !type->isValueType())
    {
        if (ImGui::Button("Return Null"))
        {
            Patcher p{method};
            p.movPtr(nullptr);
            p.ret();
            applyMethodPatch(p, "null");
        }
        showAdvanced = true;
    }
    else
    {
        ImGui::TextDisabled("Complex value type: use Redirect or Manual hex below.");
        showAdvanced = true;
    }

    ImGui::Separator();
    ReferenceUI::DrawPatchExtras(method, showAdvanced);
}
    // if (ImGui::Button("Patch"))
    // {
    //     using namespace asmjit;

    //     CodeHolder code;
    //     code.init(Environment(Arch::kAArch64));

    //     a64::Assembler assembler(&code);
    //     int a = 999;
    //     assembler.movz(a64::w0, 191);
    //     assembler.ret(a64::x30);

    //     std::vector<char> bytes;
    //     for (auto s : code.sections())
    //     {
    //         for (auto c : s->buffer())
    //         {
    //             LOGD("0x%X", c);
    //             bytes.push_back(c);
    //         }
    //     }
    //     auto rawBytes = bytes.data();
    //     auto protect = KittyMemory::ProtectAddr((void *)method->methodPointer,
    //                                             sizeof(method->methodPointer),
    //                                             PROT_READ | PROT_WRITE |
    //                                             PROT_EXEC);
    //     LOGINT(protect);
    //     auto src = method->methodPointer;
    //     memcpy((void *)src, (void *)rawBytes, sizeof(method->methodPointer));
    // }

void ClassesTab::LinkView(Il2CppClass *klass, MethodInfo *method, Il2CppObject *thiz)
{
    if (ReferenceUI::HasOwnedChange(method)) { ImGui::TextWrapped("Restore A's patch or return hook first."); return; }
    if (Core::Shared().busy.load()) { ImGui::TextDisabled("Wait for the current tool task."); return; }
    extern std::vector<MethodInfo *> g_Methods;
    struct Draft {
        MethodInfo *target = nullptr;
        bool onLeave = false, passThis = false, forwardArgs = false;
        ParamValue instance;
        std::vector<ParamValue> arguments;
        Il2CppClass *browseClass = nullptr;
        std::string classQuery, methodQuery, cachedClassQuery, cachedMethodQuery;
        std::vector<size_t> classMatches;
        std::vector<MethodInfo *> methods;
        bool classesDirty = true, methodsDirty = true;
    };
    struct ClassEntry { Il2CppClass *klass; std::string label, lower; };
    static std::vector<ClassEntry> classes;
    static std::unordered_map<Il2CppClass *, std::vector<MethodInfo *>> methodsByClass;
    static std::unordered_map<MethodInfo *, Draft> drafts;
    static size_t indexedCount = 0;
    auto lower = [](std::string text) {
        for (char &ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return text;
    };
    auto signature = [](MethodInfo *m) {
        std::string text = Il2cpp::GetIsMethodStatic(m) ? "static " : "";
        text += m->getName(); text += "(";
        const auto count = Il2cpp::GetMethodParamCount(m);
        for (uint32_t p = 0; p < count; ++p) {
            if (p) text += ", ";
            text += Util::extractTypeName(Il2cpp::GetMethodParam(m, p));
        }
        return text + ")";
    };
    auto fullName = [&](MethodInfo *m) {
        auto *c = m->getClass();
        return std::string(c->getImage()->getName()) + " / " + Core::Native::Name(c) + "::" + signature(m);
    };
    auto &draft = drafts[method];
    ImGui::TextWrapped("A: %s", fullName(method).c_str());
    if (ImGui::Button(draft.target ? "Change method B" : "Choose method B")) {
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
        if (!draft.browseClass) draft.browseClass = klass;
        draft.classesDirty = draft.methodsDirty = true;
        ImGui::OpenPopup("Choose method B##Link");
    }
    const auto &io = ImGui::GetIO();
    ImGui::SetNextWindowSize({std::min(1100.f, io.DisplaySize.x * .88f), std::min(640.f, io.DisplaySize.y * .74f)}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Choose method B##Link", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextWrapped("From A: %s::%s", Core::Native::Name(klass).c_str(), method->getName());
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = std::max(ImGui::GetFrameHeightWithSpacing() * 4.f,
                                      ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 1.6f);
        ImGui::BeginChild("LinkClasses", {width * .46f, height}, ImGuiChildFlags_Border);
        Keyboard::InputString("##LinkClassSearch", "Find class...", draft.classQuery);
        if (draft.classesDirty || draft.cachedClassQuery != draft.classQuery) {
            draft.classMatches.clear(); const auto query = lower(draft.classQuery);
            for (size_t i = 0; i < classes.size(); ++i)
                if (query.empty() || classes[i].lower.find(query) != std::string::npos) draft.classMatches.push_back(i);
            draft.cachedClassQuery = draft.classQuery; draft.classesDirty = false;
        }
        ImGui::TextDisabled("%zu classes", draft.classMatches.size());
        ImGui::BeginChild("LinkClassRows");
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
        ImGui::BeginChild("LinkMethods", {0, height}, ImGuiChildFlags_Border);
        Keyboard::InputString("##LinkMethodSearch", "Find method...", draft.methodQuery);
        if (draft.methodsDirty || draft.cachedMethodQuery != draft.methodQuery) {
            draft.methods.clear(); const auto query = lower(draft.methodQuery);
            auto found = methodsByClass.find(draft.browseClass);
            if (found != methodsByClass.end()) for (auto *candidate : found->second)
                if (candidate != method && (query.empty() || lower(signature(candidate)).find(query) != std::string::npos)) draft.methods.push_back(candidate);
            draft.cachedMethodQuery = draft.methodQuery; draft.methodsDirty = false;
        }
        ImGui::TextDisabled("%zu methods", draft.methods.size());
        ImGui::BeginChild("LinkMethodRows");
        ImGuiListClipper methodClipper;
        methodClipper.Begin(static_cast<int>(draft.methods.size()), ImGui::GetFrameHeightWithSpacing());
        while (methodClipper.Step()) for (int row = methodClipper.DisplayStart; row < methodClipper.DisplayEnd; ++row) {
            auto *candidate = draft.methods[row]; ImGui::PushID(candidate);
            if (ImGui::Selectable(signature(candidate).c_str(), draft.target == candidate, 0, {0, ImGui::GetFrameHeight()})) {
                if (draft.target != candidate) { draft.instance = ParamValue{}; draft.arguments.clear(); draft.passThis = false; draft.forwardArgs = false; }
                draft.target = candidate;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndChild(); ImGui::EndChild();
        if (ImGui::Button("Cancel", {-1, 0})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    bool valid = draft.target && draft.target != method;
    bool useAInstance = false;
    if (valid) {
        auto *b = draft.target; auto *bClass = b->getClass();
        ImGui::TextWrapped("B: %s", fullName(b).c_str());
        if (!Il2cpp::GetIsMethodStatic(b)) {
            bool compatible = !Il2cpp::GetIsMethodStatic(method) &&
                (klass == bClass || Il2cpp::IsClassParentOf(klass, bClass));
            if (compatible) ImGui::Checkbox("Use current A instance for B", &draft.passThis);
            useAInstance = compatible && draft.passThis;
            if (useAInstance) ImGui::TextDisabled("B instance (this): current caller of A");
            if (!useAInstance) {
                InlineObjectSelector("LinkBInstance", bClass, "B instance (this)", draft.instance, false, thiz);
                valid = draft.instance.object && ReferenceUI::ObjectReadable(draft.instance.object);
            }
        }
        const auto count = Il2cpp::GetMethodParamCount(b);
        if (count) {
            ImGui::Checkbox("Use A arguments", &draft.forwardArgs);
            if (!draft.forwardArgs) {
                draft.arguments.resize(count);
                const auto &parameters = getCachedParams(b);
                if (count > 32) { ImGui::TextWrapped("Link supports at most 32 configured parameters."); valid = false; }
                const float linkRegionW = ImGui::GetContentRegionAvail().x;
                const bool linkInline = (linkRegionW >= ImGui::GetFontSize() * 19.f);
                float linkAlignedW = 0.f;
                for (uint32_t p = 0; p < count && p < 32; ++p) {
                    auto *t = Il2cpp::GetMethodParam(b, p);
                    if (!t || t->byref) continue;
                    if (!t->isPrimitive() && !t->isEnum() && t->type != IL2CPP_TYPE_STRING) continue;
                    ParamBadgeStyle st = DescribeParamType(t);
                    const char *nm = p < parameters.size() ? parameters[p].first : nullptr;
                    std::string pNm = nm && *nm ? nm : ("arg" + std::to_string(p + 1));
                    float w = CalcParamTypeBadgeWidth(st.tag) + 7.f + ImGui::CalcTextSize(pNm.c_str()).x + 12.f;
                    if (w <= linkRegionW * 0.44f && w > linkAlignedW) linkAlignedW = w;
                }
                for (uint32_t p = 0; p < count && p < 32; ++p) {
                    auto *type = Il2cpp::GetMethodParam(b, p);
                    auto &value = draft.arguments[p];
                    if (p > 0) DrawParamRowDivider();
                    ImGui::PushID(static_cast<int>(p));
                    const char *name = p < parameters.size() ? parameters[p].first : nullptr;
                    std::string typeStr = type ? Util::extractTypeName(type) : "Unknown";
                    std::string pName = name && *name ? name : ("arg" + std::to_string(p + 1));
                    ParamBadgeStyle st = DescribeParamType(type);
                    if (!type || type->byref) {
                        DrawParamTypeBadge(st.tag, st.accent, typeStr.c_str());
                        ImGui::SameLine(0.f, 7.f);
                        ImGui::TextWrapped("%s: unsupported by-reference parameter", pName.c_str());
                        valid = false;
                    } else if (!type->isPrimitive() && !type->isEnum() && type->type != IL2CPP_TYPE_STRING) {
                        DrawParamTypeBadge(st.tag, st.accent, typeStr.c_str());
                        ImGui::SameLine(0.f, 7.f);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(pName.c_str());
                        ImGui::SameLine(0.f, 6.f);
                        ImGui::TextColored(WorkspaceUI::Colors().dim, "(%s)", typeStr.c_str());
                        InlineObjectSelector("BArgument", type->getClass(), "", value, true, nullptr, true);
                        if (!value.object && !value.explicitNull) valid = false;
                        if (value.explicitNull && type->isValueType()) valid = false;
                    } else {
                        DrawTypedScalarControl(type, st, pName, typeStr, value, linkAlignedW, linkInline, nullptr, false);
                        if (type->isEnum() && value.value.empty()) valid = false;
                        else if (!st.isBool && !st.isString && !st.isChar && !type->isEnum() && !ValidateNumericText(st, value.value)) valid = false;
                    }
                    ImGui::PopID();
                }
            } else {
            bool compatible = count <= Il2cpp::GetMethodParamCount(method) && count <= (Il2cpp::GetIsMethodStatic(method) ? 8u : 7u);
            for (uint32_t p = 0; p < count && compatible; ++p) {
                auto *aType = Il2cpp::GetMethodParam(method, p), *bType = Il2cpp::GetMethodParam(b, p);
                compatible = aType && bType && !aType->byref && !bType->byref &&
                    aType->type == bType->type && aType->getClass() == bType->getClass() &&
                    (aType->isPrimitive() || aType->isEnum() || !aType->isValueType());
#if defined(__arm__)
                compatible = compatible && count <= (Il2cpp::GetIsMethodStatic(method) ? 4u : 3u) &&
                    aType->type != IL2CPP_TYPE_I8 && aType->type != IL2CPP_TYPE_U8 &&
                    aType->type != IL2CPP_TYPE_R4 && aType->type != IL2CPP_TYPE_R8;
#endif
            }
            if (!draft.forwardArgs || !compatible || draft.onLeave) {
                ImGui::TextWrapped("B requires compatible A arguments and a link at A entry.");
                valid = false;
            }
            }
        }
        if (ImGui::CollapsingHeader("Link options"))
            ImGui::Checkbox("Call B after A finishes", &draft.onLeave);
    }
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Link A -> B")) {
        std::shared_ptr<LinkedMethodArguments> configured;
        bool prepared = true;
        try {
            if (draft.target && !draft.forwardArgs && Il2cpp::GetMethodParamCount(draft.target)) {
                if (!Il2cpp::EnsureAttached()) throw std::runtime_error("Could not attach to the runtime.");
                configured = std::make_shared<LinkedMethodArguments>();
                for (uint32_t p = 0; p < draft.arguments.size(); ++p) {
                    auto *type = Il2cpp::GetMethodParam(draft.target, p);
                    auto *boxed = MethodLinkArguments::Box(type, draft.arguments[p]);
                    configured->values.push_back(boxed ? Il2cpp::GC::RetainObject(boxed) : nullptr);
                    configured->valueTypes.push_back(type->isValueType() || type->isPrimitive() || type->isEnum());
                }
            }
        } catch (const std::exception &error) {
            prepared = false;
            Tool::AddNotification("Link", error.what(), false, 4.f);
        }
        if (prepared && Tool::ToggleHooker(method, 1, false)) {
            std::lock_guard<std::mutex> lock(hookerMtx);
            auto &chains = hookerMap[method->methodPointer].chainedMethods;
            auto existing = std::find_if(chains.begin(), chains.end(), [&](const ChainedMethod &c) {
                return c.target == draft.target && c.onLeave == draft.onLeave;
            });
            ChainedMethod link{draft.target, draft.onLeave, useAInstance, draft.forwardArgs,
                              useAInstance ? nullptr : draft.instance.object, 0};
            link.instanceOwner = useAInstance ? nullptr : draft.instance.owner;
            link.arguments = std::move(configured);
            if (existing == chains.end()) chains.push_back(std::move(link));
            else { link.callCount = existing->callCount; *existing = std::move(link); }
            Tool::AddNotification("Link", std::string(method->getName()) + " -> " + draft.target->getName(), true, 3.f);
        } else if (prepared) {
            Tool::AddNotification("Link", "Could not attach to method A.", false, 3.f);
        }
    }
    ImGui::EndDisabled();
    std::vector<ChainedMethod> active;
    {
        std::lock_guard<std::mutex> lock(hookerMtx);
        auto found = hookerMap.find(method->methodPointer);
        if (found != hookerMap.end()) active = found->second.chainedMethods;
    }
    for (const auto &link : active) {
        ImGui::PushID(link.target); ImGui::PushID(link.onLeave ? 1 : 0);
        ImGui::Separator();
        ImGui::TextWrapped("A -> %s", fullName(link.target).c_str());
        ImGui::TextDisabled("%s | %llu calls", link.onLeave ? "After A" : "When A starts", static_cast<unsigned long long>(link.callCount));
        if (ImGui::SmallButton("Unlink")) {
            std::lock_guard<std::mutex> lock(hookerMtx);
            auto found = hookerMap.find(method->methodPointer);
            if (found != hookerMap.end()) {
                auto &chains = found->second.chainedMethods;
                chains.erase(std::remove_if(chains.begin(), chains.end(), [&](const ChainedMethod &c) {
                    return c.target == link.target && c.onLeave == link.onLeave;
                }), chains.end());
            }
        }
        ImGui::PopID(); ImGui::PopID();
    }
}

void ClassesTab::HookerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                            Il2CppObject *thiz)
{
    if (ReferenceUI::HasOwnedChange(method)) { ImGui::TextWrapped("Restore this method's redirect / patch or detach its return hook first."); return; }
    if (Core::Shared().busy.load()) { ImGui::TextDisabled("Wait for the current AI or tool task."); return; }
    extern std::vector<MethodInfo *> g_Methods;

    auto it = hookerMap.find(method->methodPointer);
    bool hooked = it != hookerMap.end();
    char label[16];
    if (!hooked)
    {
        sprintf(label, "Trace");
    }
    else
    {
        sprintf(label, "Restore");
        auto value = it->second.hitCount;
        ImGui::Text("Hit Count %d", value);
        ImGui::Separator();
    }
    if (ImGui::Button(label))
    {
        Tool::ToggleHooker(method);
        it = hookerMap.find(method->methodPointer);
        hooked = it != hookerMap.end();
    }
    ImGui::Separator();
    if (hooked)
    {
        std::vector<std::string> calledByCopy;
        std::vector<std::string> stalkedCopy;
        bool backtracingVal = false;
        bool captureInstVal = true;
        bool captureOnceVal = false;
        bool stalkArmedVal = false;
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            backtracingVal = it->second.backtracing;
            captureInstVal = it->second.captureInstances;
            captureOnceVal = it->second.captureOnce;
            stalkArmedVal = it->second.stalkArmed;
            calledByCopy = it->second.calledBy;
            stalkedCopy = it->second.stalkedCalls;
        }
        if (ImGui::Checkbox("Capture Stacktrace", &backtracingVal))
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            it->second.backtracing = backtracingVal;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Capture Instances", &captureInstVal))
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            it->second.captureInstances = captureInstVal;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Capture Once", &captureOnceVal))
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            it->second.captureOnce = captureOnceVal;
        }

        if (ImGui::Button(stalkArmedVal ? "Stalking next call..." : "Stalk Callees (GumStalker)"))
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            it->second.stalkArmed = true;
        }
        if (!calledByCopy.empty() && ImGui::CollapsingHeader("Called By"))
        {
            for (const auto &c : calledByCopy) ImGui::BulletText("%s", c.c_str());
        }
        if (!stalkedCopy.empty() && ImGui::CollapsingHeader("Stalked Calls"))
        {
            for (const auto &s : stalkedCopy) ImGui::BulletText("%s", s.c_str());
        }

        std::vector<Il2CppObject *> capturedObjs;
        {
            std::lock_guard<std::mutex> lock(hookerMtx);
            auto cit = HookerData::collectSet.find(method->getClass());
            if (cit != HookerData::collectSet.end())
                capturedObjs.assign(cit->second.begin(), cit->second.end());
        }
        if (!capturedObjs.empty() && ImGui::CollapsingHeader("Captured Instances"))
        {
            int shown = 0;
            for (auto *obj : capturedObjs)
            {
                if (++shown > 64) { ImGui::TextDisabled("First 64 captured shown."); break; }
                ImGui::PushID(obj);
                char addrBuf[32]{};
                snprintf(addrBuf, sizeof(addrBuf), "Inspect %p", obj);
                if (ImGui::SmallButton(addrBuf))
                    setJsonObject(obj);
                ImGui::SameLine();
                if (ImGui::SmallButton("Save"))
                    savedSet[method->getClass()].insert(obj);
                ImGui::PopID();
            }
        }

        auto &backtraced = it->second.backtraced;
        if (backtraced.empty())
        {
            ImGui::Text("Method has not been called");
        }
        else
        {
            ImGui::Text("Backtraced methods :");

            for (auto &result : backtraced)
            {
                for (auto &r : result)
                {
                    ImGui::Text("%s", r.c_str());
                }
                ImGui::Separator();
            }
        }
    }
}

bool ClassesTab::MethodViewer(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                              Il2CppObject *thiz, bool includeInflated)
{
    bool zeroPointer = method->methodPointer == nullptr;

    if (callResults.find(method) == callResults.end())
    {
        callResults.emplace(method, (size_t)5);
    }

    bool methodIsStatic = Il2cpp::GetIsMethodStatic(method);

    auto returnType = method->getReturnType();
    auto returnName = returnType ? returnType->getName() : nullptr;
    const char *methodName = method->getName() ? method->getName() : "<unknown>";
    std::string treeLabel = Util::extractTypeName(returnType) + " " + methodName + "(";
    for (size_t i = 0; i < paramsInfo.size(); ++i) {
        if (i) treeLabel += ", ";
        treeLabel += Util::extractTypeName(paramsInfo[i].second);
    }
    treeLabel += ")###Method";
    int pushedColor = 0;
    if (methodIsStatic)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().warn);
        pushedColor++;
        treeLabel = "static " + treeLabel;
    }
    bool hooked = false;
    int hitCount = 0;
    {
        std::lock_guard guard(hookerMtx);
        auto it = hookerMap.find(method->methodPointer);
        hooked = it != hookerMap.end();
        if (hooked)
            hitCount = it->second.hitCount;
    }
    bool patched = false;
    {
        std::lock_guard guard(oMapMtx);
        patched = !oMap[method].text.empty();
    }

    // sprintf(treeLabel, "%s##%p", treeLabel, method + j);
    if (zeroPointer)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().danger);
        pushedColor++;
    }
    if (patched || hooked)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().ok);
        pushedColor++;
        if (hooked)
        {
            char hitLabel[64]{0};
            sprintf(hitLabel, "Hit Count %d | ", hitCount);
            treeLabel = std::string(hitLabel) + treeLabel;
        }
        else if (patched)
        {
            auto text = oMap[method].text;
            if (!text.empty())
            {
                char buff[64]{0};
                sprintf(buff, "Returns %s | ", text.c_str());
                treeLabel = std::string(buff) + treeLabel;
            }
        }
    }
    if (multiCall)
    {
        bool methodChecked = selectedMethods.count(method) > 0;
        if (ImGui::Checkbox("##SelMtd", &methodChecked))
        {
            if (methodChecked) selectedMethods.insert(method);
            else selectedMethods.erase(method);
        }
        ImGui::SameLine(0, 6.f);
    }
    bool state = ImGui::TreeNode(treeLabel.c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    {
        std::string fullSig = std::string(methodIsStatic ? "static " : "") +
                              (returnName ? returnName : "<unknown>") + " " + methodName + "(";
        for (size_t i = 0; i < paramsInfo.size(); ++i)
        {
            if (i) fullSig += ", ";
            auto *t = paramsInfo[i].second;
            const char *tn = t ? t->getName() : nullptr;
            fullSig += tn ? tn : "<unknown>";
            if (paramsInfo[i].first && *paramsInfo[i].first)
            {
                fullSig += " ";
                fullSig += paramsInfo[i].first;
            }
        }
        fullSig += ")";
        ImGui::SetTooltip("%s", fullSig.c_str());
    }
    if (state)
    {
        if (pushedColor)
        {
            ImGui::PopStyleColor(pushedColor);
            pushedColor = 0;
        }

        if (ImGui::BeginTabBar("##methoder", ImGuiTabBarFlags_FittingPolicyScroll))
        {
            if (ImGui::BeginTabItem("Caller"))
            {
                CallerView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Patcher"))
            {
                PatcherView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Tracer"))
            {
                HookerView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Link")) {
                LinkView(klass, method, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Hooker")) {
                ReferenceUI::DrawHooker(method);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Code Viewer"))
            {
                CodeView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::TreePop();
    }
    poper.Update();
    ImGui::PopStyleColor(pushedColor);
    return state;
}

void ClassesTab::CodeView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                          Il2CppObject *thiz)
{
    if (ImGui::Button("Show code"))
    {
        ImGui::OpenPopup("Function inspector");
    }

    ShowCodePopup(klass, method, paramsInfo, thiz);
}

void ClassesTab::HexView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                         Il2CppObject *thiz)
{
    if (method->methodPointer == nullptr)
    {
        ImGui::TextColored(WorkspaceUI::Colors().danger, "Method pointer is null");
        return;
    }

    int &count = hexViewCount[method];
    if (count <= 0)
        count = 16;
    ImGui::SliderInt("Bytes to show", &count, 1, 100);

    auto &o = oMap[method];
    bool isPatched = !o.bytes.empty();

    std::string hexStr;
    char buf[8];

    uint8_t *ptr = (uint8_t *)method->methodPointer;

    float hexHeight = ImGui::GetTextLineHeightWithSpacing() * ((count + 7) / 8 + 1);
    ImGui::BeginChild("##HexViewerArea", {0, hexHeight}, ImGuiChildFlags_Border | ImGuiChildFlags_ResizeY);
    for (int i = 0; i < count; i++)
    {
        uint8_t currentByte = ptr[i];
        sprintf(buf, "%02X", currentByte);

        bool highlighted = false;
        if (isPatched && i < (int)o.bytes.size())
        {
            if (currentByte != o.bytes[i])
            {
                highlighted = true;
            }
        }

        if (highlighted)
            ImGui::TextColored(WorkspaceUI::Colors().ok, "%s", buf);
        else
            ImGui::Text("%s", buf);

        hexStr += buf;
        if (i < count - 1)
            hexStr += " ";

        if ((i + 1) % 8 != 0 && i < count - 1)
            ImGui::SameLine();
    }
    ImGui::EndChild();

    if (ImGui::Button("Copy Hex"))
    {
        ImGui::SetClipboardText(hexStr.c_str());
        Tool::AddNotification("Success", "Hex copied to clipboard!", true, 2.0f);
    }
}

void ClassesTab::AssemblyView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                              Il2CppObject *thiz)
{
    if (method->methodPointer == nullptr)
    {
        ImGui::TextColored(WorkspaceUI::Colors().danger, "Method pointer is null");
        return;
    }

    uintptr_t relOffset = method->getAbsAddress();
    char offsetStr[64];
    sprintf(offsetStr, "0x%llX", (unsigned long long)relOffset);
    ImGui::Text("Offset: %s", offsetStr);
    ImGui::SameLine();
    if (ImGui::Button("Copy Offset"))
    {
        ImGui::SetClipboardText(offsetStr);
        Tool::AddNotification("Success", "Offset copied to clipboard!", true, 2.0f);
    }

    auto &o = oMap[method];
    if (!o.patchedBytes.empty())
    {
        ImGui::SameLine();
        if (ImGui::Button("GG Patch"))
        {
            ImGui::OpenPopup("GGPatchPopup");
        }
        ShowGGPatchPopup(method);
    }

    auto &callerParams = paramMap[method];
    bool hasCallerValues = false;
    for (const auto& p : callerParams) if (!p.second.value.empty()) { hasCallerValues = true; break; }

    if (hasCallerValues)
    {
        ImGui::Separator();
        ImGui::TextColored(WorkspaceUI::Colors().warn, "Active Caller Context:");

        if (callerParams.count("this") && !callerParams.at("this").value.empty())
        {
            ImGui::BulletText("this: %s", callerParams.at("this").value.c_str());
        }

        for (int k = 0; k < paramsInfo.size(); k++)
        {
            auto paramKey = std::to_string(reinterpret_cast<uintptr_t>(method)) + ":" + std::to_string(k);
            if (callerParams.count(paramKey) && !callerParams.at(paramKey).value.empty())
            {
                ImGui::BulletText("%s: %s", paramsInfo[k].first, callerParams.at(paramKey).value.c_str());
            }
        }

    }

    csh handle;
    cs_err err;
    bool isThumb = false;
    uint8_t *codePtr = (uint8_t *)method->methodPointer;

#if defined(__aarch64__)
    err = cs_open(CS_ARCH_ARM64, CS_MODE_ARM, &handle);
#else
    isThumb = (uintptr_t)codePtr & 1;
    codePtr = (uint8_t *)((uintptr_t)codePtr & ~1);
    err = cs_open(CS_ARCH_ARM, isThumb ? CS_MODE_THUMB : CS_MODE_ARM, &handle);
#endif

    if (err != CS_ERR_OK)
    {
        ImGui::Text("Failed to initialize Capstone!");
        return;
    }

    cs_insn *insn;
    // Disassemble up to 100 instructions or until we find a return
    size_t disasm_count = cs_disasm(handle, codePtr, 4 * 100, (uintptr_t)codePtr, 100, &insn);

    if (disasm_count > 0)
    {
        auto &o = oMap[method];
        bool isPatched = !o.bytes.empty();

        std::string asmStr;
        float assemblyHeight = std::min(ImGui::GetIO().DisplaySize.y * .40f,
            ImGui::GetTextLineHeightWithSpacing() * (disasm_count + 1));
        ImGui::BeginChild("##AssemblyViewerArea", {0, assemblyHeight}, ImGuiChildFlags_Border | ImGuiChildFlags_ResizeY, ImGuiWindowFlags_HorizontalScrollbar);
        for (size_t i = 0; i < disasm_count; i++)
        {
            char line[512];

            // Calculate relative offset (+0x0, +0x4, etc.)
            uintptr_t rel_off = insn[i].address - (uintptr_t)codePtr;

            // Format raw hex bytes
            char bytes_str[32] = "";
            for (size_t j = 0; j < insn[i].size; j++) {
                char b[4];
                sprintf(b, "%02X ", insn[i].bytes[j]);
                strcat(bytes_str, b);
            }
            // Align columns
            while (strlen(bytes_str) < 13) strcat(bytes_str, " ");

            sprintf(line, "+0x%04X\t%s\t%s\t\t%s", (unsigned int)rel_off, bytes_str, insn[i].mnemonic, insn[i].op_str);

            bool highlighted = false;
            if (isPatched)
            {
                size_t instr_offset = insn[i].address - (uintptr_t)codePtr;
                for (size_t j = 0; j < insn[i].size; j++)
                {
                    size_t byte_idx = instr_offset + j;
                    if (byte_idx < o.bytes.size())
                    {
                        // In memory it's the patched byte, in o.bytes it's the original byte
                        if (codePtr[byte_idx] != o.bytes[byte_idx])
                        {
                            highlighted = true;
                            break;
                        }
                    }
                }
            }

            if (highlighted)
                ImGui::TextColored(WorkspaceUI::Colors().ok, "%s", line);
            else
                ImGui::Text("%s", line);

            asmStr += line;
            asmStr += "\n";

            // Stop at common return instructions to "only show this method"
            if (strcmp(insn[i].mnemonic, "ret") == 0 ||
                strcmp(insn[i].mnemonic, "bx") == 0 ||
                (strcmp(insn[i].mnemonic, "pop") == 0 && strstr(insn[i].op_str, "pc") != nullptr))
            {
                disasm_count = i + 1;
                break;
            }
        }
        ImGui::EndChild();

        if (ImGui::Button("Copy Assembly"))
        {
            ImGui::SetClipboardText(asmStr.c_str());
            Tool::AddNotification("Success", "Assembly copied to clipboard!", true, 2.0f);
        }

        cs_free(insn, disasm_count);
    }
    else
    {
        ImGui::Text("Failed to disassemble code at %p", codePtr);
    }

    cs_close(&handle);
}

void ClassesTab::ShowCodePopup(Il2CppClass *klass, MethodInfo *method,
                                const MethodParamList &paramsInfo, Il2CppObject *thiz)
{
    const auto screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({screen.x * .92f, 0}, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({screen.x * .85f, 0},
                                       {screen.x * .97f, screen.y * .90f});
    bool open = true;
    if (ImGui::BeginPopupModal("Function inspector", &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextWrapped("%s.%s", klass->getName(), method->getName());
        if (ImGui::BeginTabBar("CodeViewModes", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
            if (ImGui::BeginTabItem("C++")) {
                std::string code = GenerateCppCode(method);
                ImGui::TextWrapped("Generated hook template (not decompiled C++).");
                if (ImGui::Button("Copy C++")) ImGui::SetClipboardText(code.c_str());
                float cppHeight = std::min(screen.y * .40f, ImGui::GetTextLineHeightWithSpacing() *
                    (2 + std::count(code.begin(), code.end(), '\n')));
                ImGui::BeginChild("CodeArea", {0, cppHeight}, ImGuiChildFlags_Border | ImGuiChildFlags_ResizeY,
                                  ImGuiWindowFlags_HorizontalScrollbar);
                ImGui::TextUnformatted(code.c_str());
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Assembly")) {
                AssemblyView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Hex")) {
                HexView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndPopup();
    }
}

std::string ClassesTab::GenerateCppCode(MethodInfo *method)
{
    std::stringstream ss;
    uintptr_t offset = method->getAbsAddress();
    std::string methodName = method->getName();
    std::string className = method->getClass()->getName();

    // Remove invalid characters for C++ variable name
    std::string safeMethodName = methodName;
    std::string charsToReplace = ".<>` ";
    for (char c : charsToReplace) {
        std::replace(safeMethodName.begin(), safeMethodName.end(), c, '_');
    }

    auto convertType = [](Il2CppType* type) -> std::string {
        std::string name = type->getName();
        if (name == "System.Void") return "void";
        if (name == "System.Boolean") return "bool";
        if (name == "System.Byte") return "unsigned char";
        if (name == "System.SByte") return "signed char";
        if (name == "System.Int16") return "short";
        if (name == "System.UInt16") return "unsigned short";
        if (name == "System.Int32") return "int";
        if (name == "System.UInt32") return "uint";
        if (name == "System.Int64") return "long long";
        if (name == "System.UInt64") return "ulong";
        if (name == "System.Single") return "float";
        if (name == "System.Double") return "double";
        if (name == "System.String") return "monoString*";
        if (type->isEnum()) return "int";
        if (!type->isPrimitive()) return "void*";
        return name;
    };

    std::string returnTypeName = convertType(method->getReturnType());
    auto params = method->getParamsInfo();
    bool isVoid = strcmp(method->getReturnType()->getName(), "System.Void") == 0;

    ss << "//" << className << "::" << methodName << "\n";
    ss << "bool Is" << safeMethodName << " = false;\n";
    ss << returnTypeName << " (*old_" << safeMethodName << ")(void* instance";
    for (auto& p : params) ss << ", " << convertType(p.second) << " " << p.first;
    ss << ");\n";

    ss << returnTypeName << " " << safeMethodName << "(void* instance";
    for (auto& p : params) ss << ", " << convertType(p.second) << " " << p.first;
    ss << ") {\n";
    ss << "\tif (instance != NULL) {\n";
    ss << "\t\tif (Is" << safeMethodName << ") {\n";

    auto &o = oMap[method];
    std::string patchValue = o.text;

    auto rawReturnType = method->getReturnType()->getName();
    if (isVoid) {
        if (patchValue == "NOP") {
            ss << "\t\t\treturn;\n";
        } else {
            auto &callerParams = paramMap[method];
            bool hasCallerValues = false;
            for (int k = 0; k < (int)params.size(); k++) {
                auto paramKey = std::to_string(reinterpret_cast<uintptr_t>(method)) + ":" + std::to_string(k);
                if (callerParams.count(paramKey) && !callerParams[paramKey].value.empty()) {
                    hasCallerValues = true;
                    break;
                }
            }

            if (hasCallerValues) {
                ss << "\t\t\told_" << safeMethodName << "(instance";
                for (int k = 0; k < (int)params.size(); k++) {
                    auto paramKey = std::to_string(reinterpret_cast<uintptr_t>(method)) + ":" + std::to_string(k);
                    std::string val = params[k].first;
                    if (callerParams.count(paramKey) && !callerParams[paramKey].value.empty()) {
                        auto &cp = callerParams[paramKey];
                        auto paramType = params[k].second;
                        std::string typeName = paramType->getName();

                        if (cp.explicitNull) {
                            val = "nullptr";
                        } else if (typeName == "System.Boolean") {
                            val = (cp.value == "True" ? "true" : "false");
                        } else if (typeName == "System.String") {
                            val = "il2cpp_string_new(OBFUSCATE(\"" + cp.value + "\"))";
                        } else if (!paramType->isPrimitive() && !paramType->isEnum()) {
                            val = "NULL"; // Avoid hardcoded runtime addresses like 0x7cdbc19910
                        } else {
                            val = cp.value;
                        }
                    }
                    ss << ", " << val;
                }
                ss << ");\n";
                ss << "\t\t\treturn;\n";
            } else {
                ss << "\t\t\t// Do something\n";
            }
        }
    } else {
        auto returnTypeObj = method->getReturnType();
        if (!patchValue.empty()) {
            if (strcmp(rawReturnType, "System.Boolean") == 0) {
                ss << "\t\t\treturn " << (patchValue == "True" ? "true" : "false") << "; // true/false.\n";
            } else if (strcmp(rawReturnType, "System.String") == 0) {
                ss << "\t\t\treturn il2cpp_string_new(OBFUSCATE(\"" << patchValue << "\"));\n";
            } else if (!returnTypeObj->isPrimitive() && !returnTypeObj->isEnum()) {
                ss << "\t\t\treturn NULL;\n";
            } else {
                ss << "\t\t\treturn " << patchValue << ";\n";
            }
        } else {
            if (callResults.count(method) && !callResults.at(method).empty()) {
                std::string lastResult = callResults.at(method).back().first;
                if (lastResult != "the call returned null") {
                    if (strcmp(rawReturnType, "System.Boolean") == 0) {
                        ss << "\t\t\treturn " << (lastResult == "true" || lastResult == "True" ? "true" : "false") << ";\n";
                    } else if (strcmp(rawReturnType, "System.String") == 0) {
                        ss << "\t\t\treturn il2cpp_string_new(OBFUSCATE(\"" << lastResult << "\"));\n";
                    } else if (!returnTypeObj->isPrimitive() && !returnTypeObj->isEnum()) {
                        ss << "\t\t\treturn NULL;\n";
                    } else {
                        ss << "\t\t\treturn " << lastResult << ";\n";
                    }
                } else {
                    ss << "\t\t\t// return ...;\n";
                }
            } else {
                ss << "\t\t\t// return ...;\n";
            }
        }
    }

    ss << "\t\t}\n";
    ss << "\t}\n";
    ss << "\treturn old_" << safeMethodName << "(instance";
    for (size_t i = 0; i < params.size(); ++i) {
        ss << "," << params[i].first;
    }
    ss << ");\n";
    ss << "}\n\n";

    ss << "DobbyHook((void *)getAbsoluteAddress(targetLibName, 0x" << std::hex << std::uppercase << offset << "), (void *) " << safeMethodName << ", (void **) &old_" << safeMethodName << ");";

    return ss.str();
}

void ClassesTab::ShowGGPatchPopup(MethodInfo *method)
{
    static ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowSizeConstraints(ImVec2(io.DisplaySize.x * 0.8f, 0), ImVec2(io.DisplaySize.x * 0.95f, io.DisplaySize.y * 0.8f));
    if (ImGui::BeginPopup("GGPatchPopup"))
    {
        std::string code = GenerateGGPatchCode(method);

        ImGui::Text("Generated GG Patch Script:");
        ImGui::Separator();

        ImGui::BeginChild("GGCodeArea", ImVec2(ImGui::GetContentRegionAvail().x, 300 * ImGui::GetFont()->Scale));
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted(code.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndChild();

        ImGui::Separator();
        if (ImGui::Button("Copy to Clipboard", ImVec2(ImGui::GetContentRegionAvail().x, 0)))
        {
            ImGui::SetClipboardText(code.c_str());
            Tool::AddNotification("Success", "Script copied to clipboard!", true, 2.0f);
        }

        if (ImGui::Button("Close", ImVec2(ImGui::GetContentRegionAvail().x, 0)))
        {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

std::string ClassesTab::GenerateGGPatchCode(MethodInfo *method)
{
    std::stringstream ss;
    uintptr_t relOffset = method->getAbsAddress();
    auto &o = oMap[method];

    // Auto-detect working ELF index for libil2cpp.so within its own ranges list
    int elfIndex = 1;
    FILE *fp = fopen("/proc/self/maps", "rt");
    if (fp) {
        char line[512];
        int il2cppSegmentIdx = 0;
        uintptr_t lastEnd = 0;
        char lastPerms[8] = "";

        while (fgets(line, sizeof(line), fp)) {
            if (strstr(line, targetLibName)) {
                uintptr_t start, end;
                char perms[8];
                if (sscanf(line, "%lx-%lx %s", &start, &end, perms) < 3) continue;

                // Game Guardian merges adjacent segments of the same file if perms match
                if (start != lastEnd || strcmp(perms, lastPerms) != 0) {
                    il2cppSegmentIdx++;
                }

                if (strstr(perms, "x")) { // Executable segment
                    elfIndex = il2cppSegmentIdx;
                    break;
                }

                lastEnd = end;
                strcpy(lastPerms, perms);
            }
        }
        fclose(fp);
    }

    ss << "-- GG Script Header\n";
    ss << "function setValues(address, flags, value) gg.setValues({[1] = {address = address, flags = flags, value = value}}) end\n";
    ss << "il2cpp = gg.getRangesList(\"" << (const char*)targetLibName << "\")[" << elfIndex << "].start\n\n";

    auto addPatchLine = [&](uintptr_t offset, const std::string& asmLine) {
        ss << "setValues(il2cpp + 0x" << std::hex << std::uppercase << relOffset;
        uintptr_t diff = offset - relOffset;
        if (diff > 0) ss << " + " << std::dec << diff;
        ss << ", 4, \"~A" << (sizeof(void*) == 8 ? "8 " : "4 ") << asmLine << "\")\n";
    };

    if (!o.patchedBytes.empty()) {
        csh handle;
        cs_err err;
#if defined(__aarch64__)
        err = cs_open(CS_ARCH_ARM64, CS_MODE_ARM, &handle);
#else
        err = cs_open(CS_ARCH_ARM, CS_MODE_ARM, &handle);
#endif
        if (err == CS_ERR_OK) {
            cs_insn *insn;
            size_t count = cs_disasm(handle, o.patchedBytes.data(), o.patchedBytes.size(), 0, 0, &insn);
            if (count > 0) {
                ss << "-- GG Patch for " << method->getName() << " (from Tool Patch)\n";
                for (size_t i = 0; i < count; i++) {
                    std::string instruction = std::string(insn[i].mnemonic) + " " + insn[i].op_str;
                    std::transform(instruction.begin(), instruction.end(), instruction.begin(), ::toupper);
                    addPatchLine(relOffset + insn[i].address, instruction);
                }
                cs_free(insn, count);
            }
            cs_close(&handle);
        }
    } else {
        // No hardware patch, try generating one from Caller Context
        auto rawReturnType = method->getReturnType()->getName();
        bool isVoid = strcmp(rawReturnType, "System.Void") == 0;

        if (!isVoid && callResults.count(method) && !callResults.at(method).empty()) {
            std::string lastResult = callResults.at(method).back().first;
            if (lastResult != "the call returned null") {
                ss << "-- GG Patch for " << method->getName() << " (from Caller Value)\n";
#if defined(__aarch64__)
                if (strcmp(rawReturnType, "System.Boolean") == 0) {
                    addPatchLine(relOffset, (lastResult == "true" || lastResult == "True") ? "MOV W0, #1" : "MOV W0, #0");
                    addPatchLine(relOffset + 4, "RET");
                } else if (strcmp(rawReturnType, "System.Int32") == 0 || strcmp(rawReturnType, "System.UInt32") == 0) {
                    addPatchLine(relOffset, "MOV W0, #" + lastResult);
                    addPatchLine(relOffset + 4, "RET");
                } else {
                    ss << "-- Manual edit required for type: " << rawReturnType << "\n";
                }
#endif
            }
        }
    }

    if (ss.str().find("setValues(il2cpp") == std::string::npos) {
        ss << "-- No active patch or caller value found for " << method->getName() << "\n";
    }

    return ss.str();
}




const ClassesTab::MethodParamList &ClassesTab::getCachedParams(MethodInfo *method)
{
    static std::unordered_map<MethodInfo *, MethodParamList> params;
    if (params.find(method) == params.end())
    {
        params[method] = method->getParamsInfo();
    }
    return params[method];
}

// static std::unordered_map<Il2CppClass *, bool> states;
void ClassesTab::ClassViewer(Il2CppClass *klass)
{
    if (!klass)
        return;

    const bool isEnum = Il2cpp::GetClassIsEnum(klass);
    if (ImGui::Button("Inspect Objects"))
    {
        ImGui::OpenPopup("Inspect Objects###ObjectPicker");
    }
    if (!isEnum)
    {
        ImGui::SameLine();
        bool &state = states[klass];
        char label[12]{0};
        if (!state)
            sprintf(label, "Trace all");
        else
            sprintf(label, "Restore");
        if (ImGui::Button(label))
        {
            if (!state)
            {
                ImGui::OpenPopup("ConfirmPopup");
            }
            else
            {
                state = false;
                for (const auto &[method, paramsInfo] : ensureClassMethods(klass))
                {
                    if (!method->methodPointer && !Il2cpp::GetIsMethodInflated(method))
                        continue;

                    Tool::ToggleHooker(method, 0);
                }
            }
        }
        if (ImGui::BeginPopup("ConfirmPopup"))
        {
            ImGui::TextColored(WorkspaceUI::Colors().warn, "WARNING: There's a high-risk of crash");
            if (ImGui::Button("Continue?"))
            {
                state = true;
                auto methodsCopy = ensureClassMethods(klass);
                std::thread hookThread(
                    [methodsCopy]
                    {
                        for (const auto &[method, paramsInfo] : methodsCopy)
                        {
                            if (!method->methodPointer && !Il2cpp::GetIsMethodInflated(method))
                                continue;

                            Tool::ToggleHooker(method, 1);
                        }
                    });
                hookThread.detach();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy Class Name"))
    {
        auto full = klass->getFullName();
        ImGui::SetClipboardText(full.c_str());
        Tool::AddNotification("Copied", full, true, 2.0f);
    }
    if (!classHistory.empty())
    {
        ImGui::SameLine();
        if (ImGui::SmallButton("<- Back"))
        {
            selectedClass = classHistory.back();
            classHistory.pop_back();
            if (selectedClass)
            {
                savedSelectedClass = selectedClass->getFullName();
                auto *img = selectedClass->getImage();
                savedSelectedClassImage = (img && img->getName()) ? img->getName() : "";
            }
            Tool::ConfigSave();
        }
    }
    if (auto *parentCls = Il2cpp::GetClassParent(klass))
    {
        ImGui::SameLine();
        std::string pShort = Util::extractClassNameFromTypename(parentCls->getFullName().c_str());
        std::string pBtn = "Parent: " + pShort + "##InspParent";
        if (ImGui::SmallButton(pBtn.c_str()))
        {
            classHistory.push_back(klass);
            selectedClass = parentCls;
            savedSelectedClass = parentCls->getFullName();
            auto *img = parentCls->getImage();
            savedSelectedClassImage = (img && img->getName()) ? img->getName() : "";
            Tool::ConfigSave();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s", parentCls->getFullName().c_str());
    }
    if (!isEnum)
    {
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Multi call").x + ImGui::GetStyle().FramePadding.x * 2.f);
        ImGui::PushStyleColor(ImGuiCol_Button, multiCall ? WorkspaceUI::Colors().tabActive : WorkspaceUI::Colors().frameBg);
        if (ImGui::Button("Multi call")) multiCall = !multiCall;
        ImGui::PopStyleColor();
    }
    auto &pickerIo = ImGui::GetIO();
    ImGui::SetNextWindowSize({pickerIo.DisplaySize.x * .94f, pickerIo.DisplaySize.y * .76f}, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({pickerIo.DisplaySize.x * .5f, pickerIo.DisplaySize.y * .5f}, ImGuiCond_Appearing, {.5f, .5f});
    ImGui::SetNextWindowSizeConstraints({pickerIo.DisplaySize.x * .6f, pickerIo.DisplaySize.y * .4f},
                                       {pickerIo.DisplaySize.x * .98f, pickerIo.DisplaySize.y * .9f});
    bool pickerOpen = true;
    if (ImGui::BeginPopupModal("Inspect Objects###ObjectPicker", &pickerOpen, ImGuiWindowFlags_NoSavedSettings))
    {
        ImGuiObjectSelector(ImGui::GetID("ObjectSelector"), klass, "Inspect",
                            [this](Il2CppObject *object) { setJsonObject(object); ImGui::CloseCurrentPopup(); });
        ImGui::EndPopup();
    }

    if (isEnum)
    {
        if (ImGui::CollapsingHeader("Enum Values", ImGuiTreeNodeFlags_DefaultOpen))
        {
            std::string &enumFilter = enumDataFilters[klass];
            Il2CppType *baseType = Il2cpp::GetBaseType(klass);
            ImGui::TextDisabled("Underlying type: %s",
                                baseType ? Util::extractTypeName(baseType).c_str() : "Int32");
            {
                float clrW = enumFilter.empty() ? 0.f : (ImGui::CalcTextSize("Clear").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x);
                ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6.f, ImGui::GetContentRegionAvail().x - clrW));
                Keyboard::InputString("##EnumDataSearch", "Search enum name or value...", enumFilter);
                if (!enumFilter.empty()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##EnumClr")) enumFilter.clear();
                }
            }
            std::string eNeedle = enumFilter;
            for (char &ch : eNeedle) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

            int baseKind = baseType ? baseType->type : IL2CPP_TYPE_I4;
            std::vector<std::string> enumRows;
            for (auto *field : klass->getFields())
            {
                if (!field) continue;
                int flags = Il2cpp::GetFieldFlags(field);
                if (!(flags & FIELD_ATTRIBUTE_LITERAL)) continue;
                const char *fName = field->getName();
                if (!fName) continue;
                std::string row = EnumConstantText(field, baseKind);
                if (!eNeedle.empty()) {
                    std::string rLow = row;
                    for (char &ch : rLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (rLow.find(eNeedle) == std::string::npos) continue;
                }
                enumRows.push_back(std::move(row));
            }
            ImGui::TextDisabled("%zu enum constant(s)", enumRows.size());
            if (enumRows.empty()) {
                ImGui::TextDisabled("No matching enum constants.");
            } else {
                float listH = std::min(ImGui::GetIO().DisplaySize.y * .32f,
                                       ImGui::GetFrameHeightWithSpacing() * static_cast<float>(enumRows.size() + 1));
                ImGui::BeginChild("##EnumValsList", {0, std::max(ImGui::GetFrameHeightWithSpacing() * 2.f, listH)}, ImGuiChildFlags_Border);
                ImGuiListClipper eClipper;
                eClipper.Begin(static_cast<int>(enumRows.size()), ImGui::GetFrameHeightWithSpacing());
                while (eClipper.Step()) {
                    for (int ei = eClipper.DisplayStart; ei < eClipper.DisplayEnd; ++ei) {
                        ImGui::PushID(ei);
                        if (ImGui::Selectable(enumRows[ei].c_str(), false)) {
                            ImGui::SetClipboardText(enumRows[ei].c_str());
                            Tool::AddNotification("Copied", enumRows[ei], true, 2.0f);
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
            }
        }
    }

    ReferenceUI::DrawStaticFields(klass);
    ImGui::PopID();
    ImGui::Separator();

    std::string needle = methodFilter;
    while (!needle.empty() && std::isspace(static_cast<unsigned char>(needle.front())))
        needle.erase(needle.begin());
    while (!needle.empty() && std::isspace(static_cast<unsigned char>(needle.back())))
        needle.pop_back();
    for (auto &c : needle)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    const auto &classMethods = ensureClassMethods(klass);
    std::vector<const std::pair<MethodInfo *, MethodParamList> *> visibleMethods;
    visibleMethods.reserve(classMethods.size());
    for (const auto &entry : classMethods)
    {
        MethodInfo *method = entry.first;
        const auto &paramsInfo = entry.second;
        if (!needle.empty())
        {
            const char *mName = method->getName();
            std::string hay;
            if (Il2cpp::GetIsMethodStatic(method))
                hay += "static ";
            hay += Util::extractTypeName(method->getReturnType());
            hay += ' ';
            hay += (mName ? mName : "");
            hay += '(';
            for (size_t p = 0; p < paramsInfo.size(); ++p)
            {
                if (p)
                    hay += ", ";
                hay += Util::extractTypeName(paramsInfo[p].second);
            }
            hay += ')';
            for (auto &c : hay)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (hay.find(needle) == std::string::npos)
                continue;
        }
        visibleMethods.push_back(&entry);
    }

    // Method multi-select bar with Tick All + Call for all instances
    if (multiCall && !visibleMethods.empty())
    {
        bool allTicked = std::all_of(visibleMethods.begin(), visibleMethods.end(), [&](const auto *e) {
            return selectedMethods.count(e->first) > 0;
        });
        if (ImGui::Checkbox("Tick All Methods", &allTicked))
        {
            if (allTicked) {
                for (const auto *e : visibleMethods) selectedMethods.insert(e->first);
            } else {
                for (const auto *e : visibleMethods) selectedMethods.erase(e->first);
            }
        }
        size_t tickedInClass = 0;
        for (const auto *e : visibleMethods) if (selectedMethods.count(e->first)) ++tickedInClass;
        if (tickedInClass > 0)
        {
            ImGui::SameLine();
            ImGui::TextColored(WorkspaceUI::Colors().brand, "(%zu selected)", tickedInClass);
            ImGui::SameLine();
            if (ImGui::SmallButton("Call Selected (All Instances)"))
            {
                std::vector<MethodInfo *> chosen;
                for (const auto *e : visibleMethods)
                    if (selectedMethods.count(e->first) && Il2cpp::GetMethodParamCount(e->first) == 0)
                        chosen.push_back(e->first);
                if (chosen.empty()) {
                    Tool::AddNotification("Call All", "Select 0-arg methods for batch invocation (multi-arg methods use Caller tab).", false, 3.5f);
                } else {
                    std::thread([klass, chosen]() {
                        Il2cpp::RuntimeThreadLease lease;
                        if (!lease) return;
                        std::atomic<bool> cancel{false};
                        int totalOk = 0, totalFail = 0;
                        Core::OnMain([&]() -> Core::Json {
                            auto snap = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, 0);
                            for (MethodInfo *m : chosen) {
                                if (Il2cpp::GetIsMethodStatic(m)) {
                                    Il2CppException *exc = nullptr;
                                    Il2cpp::RuntimeInvoke(m, nullptr, nullptr, &exc);
                                    if (exc) ++totalFail; else ++totalOk;
                                    continue;
                                }
                                for (const auto &owner : snap.objects) {
                                    Il2CppObject *obj = owner.get();
                                    if (!obj || !ReferenceUI::ObjectReadable(obj) || !ReferenceUI::IsUnityObjectAlive(obj)) continue;
                                    Il2CppException *exc = nullptr;
                                    Il2cpp::RuntimeInvoke(m, obj, nullptr, &exc);
                                    if (exc) ++totalFail; else ++totalOk;
                                }
                            }
                            return {{"ok", totalOk}};
                        }, cancel);
                        Tool::AddNotification("Batch Call All",
                            std::to_string(totalOk) + " call(s) ok, " + std::to_string(totalFail) + " failed across " + klass->getName(),
                            totalFail == 0, 4.0f);
                    }).detach();
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Trace Selected"))
            {
                int toggled = 0;
                for (const auto *e : visibleMethods) {
                    if (selectedMethods.count(e->first) && e->first->methodPointer &&
                        Tool::ToggleHooker(e->first, 1, false)) {
                        ++toggled;
                    }
                }
                Tool::AddNotification("Trace Selected", "Hooked " + std::to_string(toggled) + " method(s).", toggled > 0, 3.0f);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear Ticks"))
            {
                for (const auto *e : visibleMethods) selectedMethods.erase(e->first);
            }
        }
        ImGui::Separator();
    }

    int j = 0;
    for (const auto *entry : visibleMethods)
    {
        MethodInfo *method = entry->first;
        const auto &paramsInfo = entry->second;
        ImGui::PushID(method + j++);
        MethodViewer(klass, method, paramsInfo);
        ImGui::Separator();
        ImGui::PopID();
    }
}

void ClassesTab::Draw(int index, bool closeable)
{
    auto &io=ImGui::GetIO();
    const auto viewedClass = selectedClass ? selectedClass->getFullName() : savedSelectedClass;
    std::string tabLabel = viewedClass.empty() ? (filter.empty() ? "Classes" : filter.substr(0,96)) : viewedClass;
    if (filter.empty() && viewedClass.empty() && index>=0) tabLabel += " ["+std::to_string(index+1)+"]";
    tabLabel += "###ClassWorkspace";
    bool prevOpened = currentlyOpened;
    currentlyOpened = ImGui::BeginTabItem(tabLabel.c_str(), closeable ? &opened : nullptr,
                                          setOpenedTab ? ImGuiTabItemFlags_SetSelected : 0);
    setOpenedTab = false;
    if (settleFrames > 0)
        --settleFrames;
    else if (prevOpened != currentlyOpened)
        Tool::ConfigSave();
    if (!currentlyOpened)
        return;
    bool openInspector=false;
    const bool wide=splitLayout && WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
    auto canReturnToObject = [&]() -> ClassesTab *
    {
        if (returnTabUid == 0 || !returnObject)
            return nullptr;
        ClassesTab *srcTab = Tool::FindTabByUid(returnTabUid);
        if (!srcTab || srcTab->tabMap.find(returnObject) == srcTab->tabMap.end())
            return nullptr;
        return srcTab;
    };
    auto drawReturnButton = [&]()
    {
        if (ClassesTab *srcTab = canReturnToObject())
        {
            std::string btn = returnLabel.empty() ? "<- Return to Inspector"
                                                  : ("<- Return to " + returnLabel);
            btn += "##ReturnObj";
            if (ImGui::SmallButton(btn.c_str()))
            {
                srcTab->selectObjectTab = returnObject;
            }
            return true;
        }
        return false;
    };
    auto browser=[&] {
        WorkspaceUI::BeginCard("ClassBrowserCard");
        WorkspaceUI::Heading("CLASSES");
        size_t totalImagesClasses = 0;
        for (auto *img : g_Images)
            totalImagesClasses += Il2cpp::GetImageClassCount(img);
        std::string imgLabel = includeAllImages
                                   ? ("All images" + Tool::FormatClassCountSuffix(totalImagesClasses))
                                   : Tool::FormatImageWithClassCount(selectedImage);
        const ImGuiStyle &comboStyle = ImGui::GetStyle();
        const float refreshW = ImGui::CalcTextSize("Refresh").x + comboStyle.FramePadding.x * 2.0f + comboStyle.ItemSpacing.x;
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6.0f, ImGui::GetContentRegionAvail().x - refreshW));
        int pickedIdx = selectedImageIndex;
        Il2CppImage *pickedImg = selectedImage;
        if (Tool::DrawImageSelectorCombo("##ImageSelector", imgLabel.c_str(), imageFilter, g_Images, selectedImage,
                                         !includeAllImages, pickedIdx, pickedImg))
        {
            includeAllImages = false;
            selectedImage = pickedImg;
            selectedImageIndex = pickedIdx;
            FilterClasses(filter);
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh##RefreshImages"))
        {
            if (Tool::SyncImages(true))
                Tool::AddNotification("Assemblies", "Loaded " + std::to_string(g_Images.size()) + " assemblies.", true, 2.5f);
            else
                Tool::AddNotification("Assemblies", std::to_string(g_Images.size()) + " assemblies loaded.", true, 2.0f);
        }
        ImGui::SetItemTooltip("Rescan loaded IL2CPP assemblies / DLLs");
        if (WorkspaceUI::ToggleSwitch("swAllImages", "All images", &includeAllImages))
        {
            FilterClasses(filter);
        }

        ImGui::SetNextItemWidth(-1);
        if (Keyboard::InputString("##ClassFilter", "Filter classes / methods / fields", filter))
        {
            FilterClasses(filter);
            if (filterByMethod && selectedClass && methodFilterAutoApplied)
                methodFilter = filter;
        }
        ImGui::Text("Matches: %zu of %zu", filteredClasses.size(), classes.size());
        if (ImGui::Checkbox("Show all classes", &showAllClasses)) FilterClasses(filter);

        if (ImGui::Button("Filter Options"))
        {
            ImGui::OpenPopup("FilterOptions");
        }

        {
            WorkspaceUI::NextControl(ImGui::GetFontSize()*9);
            char label[12]{0};
            if (!traceState)
                sprintf(label, "Trace all");
            else
                sprintf(label, "Restore");

            const bool busy = IsTraceBusy();
            if (busy)
                ImGui::BeginDisabled();
            if (ImGui::Button(label))
            {
                if (!traceState)
                {
                    ImGui::OpenPopup("ConfirmPopup");
                }
                else
                {
                    RestoreTracedClasses();
                }
            }
            if (busy)
                ImGui::EndDisabled();

            if (ImGui::BeginPopup("ConfirmPopup"))
            {
                std::vector<Il2CppClass *> validClasses;
                validClasses.reserve(filteredClasses.size());
                for (auto *klass : filteredClasses)
                {
                    if (IsClassTraceable(klass))
                        validClasses.push_back(klass);
                }

                ImGui::TextColored(WorkspaceUI::Colors().warn, "Trace All Valid Classes");
                ImGui::Text("Valid classes: %zu of %zu filtered", validClasses.size(), filteredClasses.size());
                ImGui::Checkbox("Limit to chunk range (advanced)", &traceUseChunkRange);

                size_t targetCount = validClasses.size();
                if (traceUseChunkRange && !validClasses.empty())
                {
                    ImGui::SliderInt("Chunk Count", &traceChunkCount, 1, 32);
                    traceChunkCount = std::clamp(traceChunkCount, 1, 32);
                    traceChunkStart = std::clamp(traceChunkStart, 1, traceChunkCount);
                    traceChunkEnd = std::clamp(traceChunkEnd, traceChunkStart, traceChunkCount);
                    ImGui::DragIntRange2("Chunk Range", &traceChunkStart, &traceChunkEnd, 1.0f, 1, traceChunkCount,
                                         "From #%d", "To #%d");
                    size_t totalCls = validClasses.size();
                    size_t perChunk = std::max<size_t>(1, (totalCls + traceChunkCount - 1) / traceChunkCount);
                    size_t sliceStart = std::min(totalCls, static_cast<size_t>(traceChunkStart - 1) * perChunk);
                    size_t sliceEnd = std::min(totalCls, static_cast<size_t>(traceChunkEnd) * perChunk);
                    targetCount = sliceEnd > sliceStart ? (sliceEnd - sliceStart) : 0;
                    ImGui::TextDisabled("Tracing chunks %d - %d of %d (%zu valid classes)",
                                        traceChunkStart, traceChunkEnd, traceChunkCount, targetCount);
                }
                else
                {
                    ImGui::TextDisabled("Traces concrete methods across all %zu valid classes.", targetCount);
                }

                ImGui::BeginDisabled(targetCount == 0 || IsTraceBusy());
                if (ImGui::Button(traceUseChunkRange ? "Confirm tracing chunk range" : "Confirm trace all valid classes"))
                {
                    StartTraceFilteredClasses(traceUseChunkRange);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel"))
                    ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            if (busy)
            {
                ImGui::SameLine();
                ImGui::Text("Tracing (%d/%d)...", progress, maxProgress);
            }
        }
        if (ImGui::BeginPopup("FilterOptions"))
        {
            if (ImGui::Checkbox("Case-Sensitive", &caseSensitive))
            {
                FilterClasses(filter);
            }
            ImGui::Text("Filter by ");
            ImGui::SameLine();
            if (ImGui::RadioButton("Class", filterByClass == true))
            {
                filterByEnumData = false;
                filterByClass = true;
                filterByMethod = false;
                filterByField = false;
                filterByProperty = false;
                methodFilter.clear();
                methodFilterAutoApplied = false;
                FilterClasses(filter);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Method", filterByMethod == true))
            {
                filterByEnumData = false;
                filterByClass = false;
                filterByMethod = true;
                filterByField = false;
                filterByProperty = false;
                if (selectedClass && !filter.empty()) {
                    methodFilter = filter;
                    methodFilterAutoApplied = true;
                }
                FilterClasses(filter);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Field", filterByField == true))
            {
                filterByEnumData = false;
                filterByClass = false;
                filterByMethod = false;
                filterByField = true;
                filterByProperty = false;
                methodFilter.clear();
                methodFilterAutoApplied = false;
                FilterClasses(filter);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Property", filterByProperty == true))
            {
                filterByEnumData = false;
                filterByClass = false;
                filterByMethod = false;
                filterByField = false;
                filterByProperty = true;
                methodFilter.clear();
                methodFilterAutoApplied = false;
                FilterClasses(filter);
            }
            if (ImGui::RadioButton("Enum data search", filterByEnumData))
            {
                filterByClass = filterByMethod = filterByField = filterByProperty = false;
                filterByEnumData = true;
                methodFilter.clear();
                methodFilterAutoApplied = false;
                FilterClasses(filter);
            }
            ImGui::TextDisabled("Enum data: constant names, decimal and hexadecimal values.");
            if (Keyboard::InputString("Must Starts With", nullptr, mustStartsWith))
            {
                FilterClasses(filter);
            }

            if (Keyboard::InputString("Must Ends With", nullptr, mustEndsWith))
            {
                FilterClasses(filter);
            }

            if (ImGui::Checkbox("Show All Classes", &showAllClasses))
            {
                FilterClasses(filter);
            }
            if (ImGui::Button("Reset Filters"))
            {
                filterByEnumData = false;
                filter.clear();
                mustStartsWith.clear();
                mustEndsWith.clear();
                caseSensitive = false;
                filterByClass = true;
                filterByMethod = false;
                filterByField = false;
                filterByProperty = false;
                methodFilter.clear();
                methodFilterAutoApplied = false;
                FilterClasses(filter);
            }
            ImGui::EndPopup();
        }

        ImGui::PushStyleColor(ImGuiCol_Button, splitLayout ? WorkspaceUI::Colors().tabActive : WorkspaceUI::Colors().frameBg);
        if (ImGui::SmallButton("Split menu")) { splitLayout = !splitLayout; Tool::ConfigSave(); }
        ImGui::PopStyleColor();
        if (!wide && selectedClass) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Open inspector")) openInspector = true;
        }
        if (canReturnToObject()) {
            ImGui::SameLine();
            drawReturnButton();
        }
        ImGui::Separator();
        ImGui::BeginChild("ClassList",{0,std::max(ImGui::GetFontSize()*4,ImGui::GetContentRegionAvail().y)},ImGuiChildFlags_Border,ImGuiWindowFlags_HorizontalScrollbar);
        if (filteredClasses.empty()) ImGui::TextWrapped("No classes match this filter.");
        ImGuiListClipper clipper; clipper.Begin(static_cast<int>(filteredClasses.size()));
        while(clipper.Step()) for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
            auto *klass=filteredClasses[i]; ImGui::PushID(klass);
            if (ImGui::Selectable(klass->getFullName().c_str(),klass==selectedClass)) {
                selectedClass = klass;
                if (filterByMethod) {
                    methodFilter = filter;
                    methodFilterAutoApplied = !filter.empty();
                } else if (methodFilterAutoApplied) {
                    methodFilter.clear();
                    methodFilterAutoApplied = false;
                }
                if (filterByEnumData) enumDataFilters[klass] = filter;
                classHistory.clear();
                savedSelectedClass = klass->getFullName();
                auto *img = klass->getImage();
                savedSelectedClassImage = (img && img->getName()) ? img->getName() : "";
                Tool::ConfigSave();
            }
            ImGui::PopID();
        }
        ImGui::EndChild(); WorkspaceUI::EndCard();
    };
    auto inspector=[&](bool inSheet) {
        WorkspaceUI::Heading("INSPECTOR", selectedClass ? selectedClass->getFullName().c_str() : "Choose a class to inspect");
        if (selectedClass) {
            if (drawReturnButton() && !inSheet)
                ImGui::SameLine();
            if (!inSheet) {
                if (ImGui::SmallButton(inspectorZoomed ? "Shrink" : "Enlarge")) {
                    inspectorZoomed = !inspectorZoomed;
                    Tool::ConfigSave();
                }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                if (ImGui::SmallButton("X##CloseInsp")) {
                    inspectorZoomed = false;
                    selectedClass = nullptr;
                    savedSelectedClass.clear();
                    savedSelectedClassImage.clear();
                    classHistory.clear();
                    methodFilter.clear();
                    methodFilterAutoApplied = false;
                    Tool::ConfigSave();
                }
                ImGui::PopStyleColor();
            }
        }
        if (selectedClass) {
            ImGui::SetNextItemWidth(-1);
            if (Keyboard::InputString("##MethodFilter", "Filter methods in this class", methodFilter)) {
                methodFilterAutoApplied = false;
                Tool::ConfigSave();
            }
            ImGui::BeginChild("##InspectorMethodsScroll",
                              {0, std::max(ImGui::GetFontSize() * 6.f, ImGui::GetContentRegionAvail().y)},
                              ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
            ImGui::PushID(selectedClass);
            ClassViewer(selectedClass);
            ImGui::EndChild();
        }
    };
    if (!selectedClass && !filteredClasses.empty() && !inspectorZoomed) {
        selectedClass = filteredClasses.front();
        if (selectedClass) {
            if (filterByMethod) {
                methodFilter = filter;
                methodFilterAutoApplied = !filter.empty();
            } else if (methodFilterAutoApplied) {
                methodFilter.clear();
                methodFilterAutoApplied = false;
            }
            savedSelectedClass = selectedClass->getFullName();
            auto *img = selectedClass->getImage();
            savedSelectedClassImage = (img && img->getName()) ? img->getName() : "";
        }
    }
    if (inspectorZoomed && selectedClass) {
        WorkspaceUI::BeginCard("InspectorCard", {0, 0}, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        inspector(false);
        WorkspaceUI::EndCard();
    } else if (wide && ImGui::BeginTable("ClassBrowser", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Classes", ImGuiTableColumnFlags_WidthStretch, .4f);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, .6f);
        ImGui::TableNextRow(); ImGui::TableNextColumn(); browser(); ImGui::TableNextColumn();
        WorkspaceUI::BeginCard("InspectorCard", {0, 0}, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        inspector(false);
        WorkspaceUI::EndCard();
        ImGui::EndTable();
    } else browser();
    if(openInspector) ImGui::OpenPopup("Class inspector");
    // Compact screens get a bottom-docked sheet; all inspector actions remain native.
    ImGui::SetNextWindowSize({io.DisplaySize.x*.96f,io.DisplaySize.y*.78f},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({io.DisplaySize.x*.5f,io.DisplaySize.y*.98f},ImGuiCond_Appearing,{.5f,1.f});
    ImGui::SetNextWindowSizeConstraints({std::min(320.f,io.DisplaySize.x*.96f),std::min(220.f,io.DisplaySize.y*.78f)},{io.DisplaySize.x*.98f,io.DisplaySize.y*.9f});
    bool sheet=true;
    if(ImGui::BeginPopupModal("Class inspector",&sheet,ImGuiWindowFlags_NoSavedSettings)) {
        inspector(true); ImGui::EndPopup();
    }
    ImGui::EndTabItem();
}
void ClassesTab::OpenMultiObjectTab(Il2CppClass *klass)
{
    if (!klass) return;
    auto &mv = multiObjectTabs[klass];
    const bool sameClass = (mv.klass == klass);
    mv.klass = klass;
    mv.open = true;
    mv.focusTab = true;
    mv.objects.clear();
    mv.displayFields.clear();
    mv.bulkField = nullptr;
    if (!sameClass) {
        mv.columnFilters.clear();
        mv.sortCol = -1;
        mv.sortAsc = true;
        mv.popupCol = -1;
        mv.popupValueSearch.clear();
    }

    std::set<Il2CppObject *> seen;
    auto pushList = [&](const std::vector<Il2CppObject *> &vec) {
        for (Il2CppObject *o : vec) {
            if (o && seen.insert(o).second && ReferenceUI::ObjectReadable(o) && ReferenceUI::IsUnityObjectAlive(o))
                mv.objects.push_back(o);
        }
    };
    pushList(objectMap[klass]);
    pushList(newObjectMap[klass]);
    for (Il2CppObject *o : savedSet[klass]) {
        if (o && seen.insert(o).second && ReferenceUI::ObjectReadable(o) && ReferenceUI::IsUnityObjectAlive(o))
            mv.objects.push_back(o);
    }
    for (FieldInfo *f : klass->getFields(true)) {
        if (!f || (Il2cpp::GetFieldFlags(f) & 0x10)) continue;
        auto *ft = Il2cpp::GetFieldType(f);
        if (!ft) continue;
        if (ft->isPrimitive() || ft->isEnum() || ft->type == IL2CPP_TYPE_STRING) {
            mv.displayFields.push_back(f);
            if (mv.displayFields.size() >= 12) break;
        }
    }
}

void ClassesTab::DrawMultiObjectTabs()
{
    auto lowerStr = [](std::string s) {
        for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto parseNumOrHex = [](const std::string &raw, double &outNum, bool &outIsHex, uint64_t &outHex) -> bool {
        outIsHex = false;
        outNum = 0.0;
        outHex = 0;
        size_t b = 0, e = raw.size();
        while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
        if (b >= e) return false;
        std::string s = raw.substr(b, e - b);
        if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            char *endp = nullptr;
            uint64_t v = std::strtoull(s.c_str(), &endp, 16);
            if (endp && *endp == '\0') {
                outIsHex = true;
                outHex = v;
                outNum = static_cast<double>(v);
                return true;
            }
            return false;
        }
        char *endp = nullptr;
        double d = std::strtod(s.c_str(), &endp);
        if (endp && endp != s.c_str() && *endp == '\0' && std::isfinite(d)) {
            outNum = d;
            return true;
        }
        return false;
    };
    auto compareValues = [&](const std::string &a, const std::string &b) -> int {
        double da = 0.0, db = 0.0;
        uint64_t ha = 0, hb = 0;
        bool iha = false, ihb = false;
        if (parseNumOrHex(a, da, iha, ha) && parseNumOrHex(b, db, ihb, hb)) {
            if (iha && ihb) return (ha < hb) ? -1 : ((ha > hb) ? 1 : 0);
            if (std::abs(da - db) <= 1e-6) return 0;
            return (da < db) ? -1 : 1;
        }
        std::string la = lowerStr(a), lb = lowerStr(b);
        return (la < lb) ? -1 : ((la > lb) ? 1 : 0);
    };
    auto matchCondition = [&](int mode, const std::string &cell, const std::string &query) -> bool {
        if (query.empty()) return true;
        if (mode == 0) return lowerStr(cell).find(lowerStr(query)) != std::string::npos;
        int cmp = compareValues(cell, query);
        switch (mode) {
            case 1: return cmp == 0;
            case 2: return cmp != 0;
            case 3: return cmp > 0;
            case 4: return cmp < 0;
            case 5: return cmp >= 0;
            case 6: return cmp <= 0;
            default: return true;
        }
    };

    for (auto it = multiObjectTabs.begin(); it != multiObjectTabs.end();)
    {
        Il2CppClass *klass = it->first;
        MultiObjectView &mv = it->second;
        if (!mv.open || !klass) {
            it = multiObjectTabs.erase(it);
            continue;
        }
        char tabName[160]{};
        snprintf(tabName, sizeof(tabName), "All: %s (%zu)###MultiObj_%p",
                 klass->getName() ? klass->getName() : "Class", mv.objects.size(), klass);
        ImGuiTabItemFlags flags = mv.focusTab ? ImGuiTabItemFlags_SetSelected : 0;
        mv.focusTab = false;
        if (ImGui::BeginTabItem(tabName, &mv.open, flags))
        {
            // Safe compact value formatter using direct readable offset / box-free reads when possible
            auto formatFieldQuick = [](Il2CppObject *obj, FieldInfo *f) -> std::string {
                if (!obj || !f) return "?";
                auto *ft = Il2cpp::GetFieldType(f);
                if (!ft) return "?";
                if (ft->type == IL2CPP_TYPE_STRING) {
                    auto *s = reinterpret_cast<Il2CppString *>(Il2cpp::GetFieldValueObject(obj, f));
                    return s ? s->to_string().substr(0, 128) : "<null>";
                }
                uintptr_t off = Il2cpp::GetFieldOffset(f);
                int t = ft->type;
                if (ft->isEnum()) {
                    auto *ek = Il2cpp::GetClassFromType(ft);
                    auto *bt = ek ? Il2cpp::GetBaseType(ek) : nullptr;
                    t = bt ? bt->type : IL2CPP_TYPE_I4;
                }
                if (off >= sizeof(Il2CppObject)) {
                    const uint8_t *p = reinterpret_cast<const uint8_t *>(obj) + off;
                    char buf[48]{};
                    switch (t) {
                        case IL2CPP_TYPE_BOOLEAN: return (*p != 0) ? "True" : "False";
                        case IL2CPP_TYPE_I1: snprintf(buf, sizeof(buf), "%d", static_cast<int>(*reinterpret_cast<const int8_t *>(p))); return buf;
                        case IL2CPP_TYPE_U1: snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(*p)); return buf;
                        case IL2CPP_TYPE_I2: { int16_t v; std::memcpy(&v, p, 2); snprintf(buf, sizeof(buf), "%d", v); return buf; }
                        case IL2CPP_TYPE_U2: { uint16_t v; std::memcpy(&v, p, 2); snprintf(buf, sizeof(buf), "%u", v); return buf; }
                        case IL2CPP_TYPE_I4: { int32_t v; std::memcpy(&v, p, 4); snprintf(buf, sizeof(buf), "%d", v); return buf; }
                        case IL2CPP_TYPE_U4: { uint32_t v; std::memcpy(&v, p, 4); snprintf(buf, sizeof(buf), "%u", v); return buf; }
                        case IL2CPP_TYPE_I8: { int64_t v; std::memcpy(&v, p, 8); snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v)); return buf; }
                        case IL2CPP_TYPE_U8: { uint64_t v; std::memcpy(&v, p, 8); snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(v)); return buf; }
                        case IL2CPP_TYPE_R4: { float v; std::memcpy(&v, p, 4); snprintf(buf, sizeof(buf), "%.4g", v); return buf; }
                        case IL2CPP_TYPE_R8: { double v; std::memcpy(&v, p, 8); snprintf(buf, sizeof(buf), "%.6g", v); return buf; }
                        default: break;
                    }
                }
                return "-";
            };

            struct MultiRow {
                Il2CppObject *obj = nullptr;
                std::string addr;
                std::vector<std::string> cells;
                const std::string &colValue(int colKey) const {
                    return (colKey == 0) ? addr : cells[static_cast<size_t>(colKey - 1)];
                }
            };
            auto columnLabel = [&](int colKey) -> std::string {
                if (colKey == 0) return "Address";
                int fi = colKey - 1;
                if (fi >= 0 && fi < static_cast<int>(mv.displayFields.size())) {
                    const char *nm = Il2cpp::GetFieldName(mv.displayFields[fi]);
                    return nm ? nm : "?";
                }
                return "?";
            };

            std::vector<MultiRow> allRows;
            allRows.reserve(mv.objects.size());
            for (Il2CppObject *o : mv.objects) {
                if (!ReferenceUI::ObjectReadable(o) || !ReferenceUI::IsUnityObjectAlive(o)) continue;
                MultiRow row;
                row.obj = o;
                char addrBuf[32]{};
                snprintf(addrBuf, sizeof(addrBuf), "%p", o);
                row.addr = addrBuf;
                row.cells.reserve(mv.displayFields.size());
                for (FieldInfo *f : mv.displayFields)
                    row.cells.push_back(formatFieldQuick(o, f));
                allRows.push_back(std::move(row));
            }

            std::string fLow = lowerStr(mv.filter);
            auto rowMatches = [&](const MultiRow &row, int skipColKey) -> bool {
                if (!fLow.empty()) {
                    std::string hay = row.addr;
                    for (const auto &c : row.cells) { hay += ' '; hay += c; }
                    if (lowerStr(hay).find(fLow) == std::string::npos) return false;
                }
                for (const auto &[colKey, cf] : mv.columnFilters) {
                    if (colKey == skipColKey || !cf.active()) continue;
                    if (colKey < 0 || colKey > static_cast<int>(mv.displayFields.size())) continue;
                    const std::string &cv = row.colValue(colKey);
                    if (!cf.allowsValue(cv)) return false;
                    if (!matchCondition(cf.matchMode, cv, cf.text)) return false;
                }
                return true;
            };

            std::vector<size_t> filteredIdx;
            filteredIdx.reserve(allRows.size());
            for (size_t i = 0; i < allRows.size(); ++i) {
                if (rowMatches(allRows[i], -1))
                    filteredIdx.push_back(i);
            }

            const int maxColKey = static_cast<int>(mv.displayFields.size());
            if (mv.sortCol > maxColKey) mv.sortCol = -1;
            if (mv.sortCol >= 0) {
                const int sCol = mv.sortCol;
                const bool sAsc = mv.sortAsc;
                std::stable_sort(filteredIdx.begin(), filteredIdx.end(), [&](size_t ia, size_t ib) {
                    int c = compareValues(allRows[ia].colValue(sCol), allRows[ib].colValue(sCol));
                    return sAsc ? (c < 0) : (c > 0);
                });
            }

            bool anyColFilter = false;
            for (const auto &[ck, cf] : mv.columnFilters) {
                if (cf.active()) { anyColFilter = true; break; }
            }
            const bool anyFilterOrSort = !mv.filter.empty() || anyColFilter || mv.sortCol >= 0;

            ImGui::TextColored(WorkspaceUI::Colors().brand, "%s | %zu / %zu live instance(s)",
                               klass->getFullName().c_str(), filteredIdx.size(), allRows.size());
            ImGui::SameLine();
            if (ImGui::SmallButton("Rescan Dead / Refresh")) OpenMultiObjectTab(klass);
            if (anyFilterOrSort) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear Filters & Sort")) {
                    mv.filter.clear();
                    mv.columnFilters.clear();
                    mv.sortCol = -1;
                    mv.sortAsc = true;
                }
            }

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * .52f);
            Keyboard::InputString("##MultiFilter", "Filter across address or any column...", mv.filter);

            // Removable chips for active column filters and sort
            if (mv.sortCol >= 0 || anyColFilter) {
                bool firstChip = true;
                auto chipGap = [&]() {
                    if (!firstChip) ImGui::SameLine(0, 6.f);
                    firstChip = false;
                };
                if (mv.sortCol >= 0) {
                    chipGap();
                    std::string sLbl = "Sort: " + columnLabel(mv.sortCol) + (mv.sortAsc ? " ^" : " v") + " [x]##clrSort";
                    ImGui::PushStyleColor(ImGuiCol_Button, WorkspaceUI::Colors().tabActive);
                    if (ImGui::SmallButton(sLbl.c_str())) mv.sortCol = -1;
                    ImGui::PopStyleColor();
                }
                int eraseColKey = -1;
                for (const auto &[ck, cf] : mv.columnFilters) {
                    if (!cf.active()) continue;
                    chipGap();
                    static const char *const kOps[] = {"~", "=", "!=", ">", "<", ">=", "<="};
                    std::string desc = columnLabel(ck) + ":";
                    if (!cf.text.empty()) {
                        int m = std::clamp(cf.matchMode, 0, 6);
                        desc += kOps[m];
                        desc += cf.text;
                    }
                    if (cf.useWhitelist) {
                        if (!cf.text.empty()) desc += " & ";
                        if (cf.selectedValues.empty()) desc += "0 checked";
                        else if (cf.selectedValues.size() == 1) desc += "=" + *cf.selectedValues.begin();
                        else desc += std::to_string(cf.selectedValues.size()) + " checked";
                    } else if (!cf.excludedValues.empty()) {
                        if (!cf.text.empty()) desc += " & ";
                        desc += "-" + std::to_string(cf.excludedValues.size()) + " hidden";
                    }
                    desc += " [x]##clrFlt" + std::to_string(ck);
                    ImGui::PushStyleColor(ImGuiCol_Button, WorkspaceUI::Colors().tabActive);
                    if (ImGui::SmallButton(desc.c_str())) eraseColKey = ck;
                    ImGui::PopStyleColor();
                }
                if (eraseColKey >= 0) mv.columnFilters.erase(eraseColKey);
            }

            char popupId[64]{};
            snprintf(popupId, sizeof(popupId), "##MultiColPopup_%p", klass);
            bool openColPopup = false;

            int cols = 2 + static_cast<int>(mv.displayFields.size());
            std::vector<bool> isStringField(mv.displayFields.size(), false);
            for (size_t fi = 0; fi < mv.displayFields.size(); ++fi) {
                auto *ft = Il2cpp::GetFieldType(mv.displayFields[fi]);
                isStringField[fi] = (ft && ft->type == IL2CPP_TYPE_STRING);
            }
            const float availY = std::max(140.f, ImGui::GetContentRegionAvail().y);
            if (ImGui::BeginTable("##MultiObjMatrix", cols,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                      ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
                                  {0, availY})) {
                ImGui::TableSetupScrollFreeze(1, 1);
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 5.2f);
                ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 11.2f);
                for (size_t fi = 0; fi < mv.displayFields.size(); ++fi) {
                    float colW = isStringField[fi]
                        ? ImGui::GetFontSize() * 12.8f
                        : ImGui::GetFontSize() * 7.6f;
                    ImGui::TableSetupColumn(Il2cpp::GetFieldName(mv.displayFields[fi]),
                                            ImGuiTableColumnFlags_WidthFixed, colW);
                }

                // Custom frozen header row with quick sort + Excel-style filter popup trigger per column
                ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_TableHeaderBg));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4.f, 2.f});

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("Action");

                for (int colKey = 0; colKey <= maxColKey; ++colKey) {
                    ImGui::TableSetColumnIndex(colKey + 1);
                    ImGui::PushID(colKey);
                    const bool isSorted = (mv.sortCol == colKey);
                    auto fltIt = mv.columnFilters.find(colKey);
                    const bool hasFlt = (fltIt != mv.columnFilters.end() && fltIt->second.active());

                    float colAvail = ImGui::GetContentRegionAvail().x;
                    float dropBtnW = ImGui::GetFontSize() * 1.85f;
                    float labelW = std::max(24.f, colAvail - dropBtnW - 3.f);

                    std::string title = columnLabel(colKey);
                    if (isSorted) title += (mv.sortAsc ? " ^" : " v");

                    if (isSorted) ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().brand);
                    if (ImGui::Selectable((title + "##hdrSort").c_str(), isSorted,
                                          ImGuiSelectableFlags_AllowOverlap, {labelW, 0.f})) {
                        if (!isSorted) { mv.sortCol = colKey; mv.sortAsc = true; }
                        else if (mv.sortAsc) { mv.sortAsc = false; }
                        else { mv.sortCol = -1; }
                    }
                    if (isSorted) ImGui::PopStyleColor();

                    ImGui::SameLine(0, 2.f);
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          hasFlt ? WorkspaceUI::Colors().brand : WorkspaceUI::Colors().frameBg);
                    if (ImGui::Button(hasFlt ? "F##hdrBtn" : "v##hdrBtn", {dropBtnW, 0.f})) {
                        mv.popupCol = colKey;
                        mv.popupValueSearch.clear();
                        openColPopup = true;
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }
                ImGui::PopStyleVar();

                auto drawCopyableCell = [](const std::string &val, int cellId, bool skipCopy) {
                    if (skipCopy) {
                        ImGui::TextUnformatted(val.c_str());
                        return;
                    }
                    const float copyW = ImGui::CalcTextSize("Copy").x + ImGui::GetStyle().FramePadding.x * 2.f;
                    const float cellStartX = ImGui::GetCursorPosX();
                    const float avail = ImGui::GetContentRegionAvail().x;
                    const float textMaxW = std::max(16.f, avail - copyW - 4.f);
                    const ImVec2 scr = ImGui::GetCursorScreenPos();
                    ImGui::PushClipRect(
                        {scr.x, scr.y - 2.f},
                        {scr.x + textMaxW, scr.y + ImGui::GetTextLineHeightWithSpacing() + 8.f},
                        true);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(val.c_str());
                    ImGui::PopClipRect();
                    ImGui::SameLine(0, 0);
                    ImGui::SetCursorPosX(cellStartX + std::max(16.f, avail - copyW));
                    ImGui::PushID(cellId);
                    if (ImGui::SmallButton("Copy")) {
                        ImGui::SetClipboardText(val.c_str());
                        Tool::AddNotification("Copied", val, true, 2.0f);
                    }
                    ImGui::PopID();
                };

                // Auto-measure row height (-1) so rows fill 100% of table height with zero bottom gap.
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(filteredIdx.size()));
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const MultiRow &mr = allRows[filteredIdx[row]];
                        Il2CppObject *obj = mr.obj;
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::PushID(obj);
                        if (ImGui::SmallButton("Inspect")) setJsonObject(obj);
                        ImGui::TableNextColumn();
                        drawCopyableCell(mr.addr, 0, mr.addr.empty());
                        for (size_t fi = 0; fi < mr.cells.size(); ++fi) {
                            ImGui::TableNextColumn();
                            const std::string &val = mr.cells[fi];
                            if (isStringField[fi]) {
                                drawCopyableCell(val, static_cast<int>(fi + 1), val == "<null>");
                            } else {
                                ImGui::TextUnformatted(val.c_str());
                            }
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();
            }

            if (openColPopup) ImGui::OpenPopup(popupId);
            ImGui::SetNextWindowSizeConstraints({ImGui::GetFontSize() * 19.f, 0.f},
                                                {ImGui::GetFontSize() * 25.f, ImGui::GetFontSize() * 26.f});
            if (ImGui::BeginPopup(popupId)) {
                int ck = mv.popupCol;
                if (ck < 0 || ck > maxColKey) {
                    ImGui::CloseCurrentPopup();
                } else {
                    std::string cName = columnLabel(ck);
                    ImGui::TextColored(WorkspaceUI::Colors().brand, "Column: %s", cName.c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Reset Col")) {
                        mv.columnFilters.erase(ck);
                        if (mv.sortCol == ck) mv.sortCol = -1;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Close")) ImGui::CloseCurrentPopup();
                    ImGui::Separator();

                    // Sort buttons
                    const bool ascActive = (mv.sortCol == ck && mv.sortAsc);
                    const bool descActive = (mv.sortCol == ck && !mv.sortAsc);
                    ImGui::PushStyleColor(ImGuiCol_Button, ascActive ? WorkspaceUI::Colors().tabActive : WorkspaceUI::Colors().frameBg);
                    if (ImGui::SmallButton("Sort Asc (A->Z / 0->9)")) { mv.sortCol = ck; mv.sortAsc = true; }
                    ImGui::PopStyleColor();
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, descActive ? WorkspaceUI::Colors().tabActive : WorkspaceUI::Colors().frameBg);
                    if (ImGui::SmallButton("Sort Desc (Z->A / 9->0)")) { mv.sortCol = ck; mv.sortAsc = false; }
                    ImGui::PopStyleColor();
                    if (mv.sortCol == ck) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Unsort")) mv.sortCol = -1;
                    }

                    ImGui::Separator();
                    MultiColumnFilter &cf = mv.columnFilters[ck];
                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.5f);
                    ImGui::Combo("Condition##MultiCondMode", &cf.matchMode,
                                 "Contains\0Equals (=)\0Not Equals (!=)\0Greater (>)\0Less (<)\0>= \0<= \0");
                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 13.f);
                    Keyboard::InputString("##MultiCondText", "Value / substring (e.g. Dust or 3)", cf.text);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##ClrText")) cf.text.clear();

                    ImGui::Separator();
                    // Distinct values scoped to rows passing global & OTHER column filters
                    std::map<std::string, int> distinctMap;
                    for (const auto &row : allRows) {
                        if (rowMatches(row, ck))
                            ++distinctMap[row.colValue(ck)];
                    }
                    std::vector<std::pair<std::string, int>> vals(distinctMap.begin(), distinctMap.end());
                    std::sort(vals.begin(), vals.end(), [&](const auto &a, const auto &b) {
                        return compareValues(a.first, b.first) < 0;
                    });

                    if (ImGui::SmallButton("Select All")) {
                        cf.useWhitelist = false;
                        cf.excludedValues.clear();
                        cf.selectedValues.clear();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Uncheck All")) {
                        cf.useWhitelist = true;
                        cf.selectedValues.clear();
                        cf.excludedValues.clear();
                    }
                    ImGui::SameLine();
                    ImGui::TextColored(WorkspaceUI::Colors().dim, "(%zu values)", vals.size());

                    if (vals.size() > 6) {
                        ImGui::SetNextItemWidth(-1.f);
                        Keyboard::InputString("##MultiChecklistSearch", "Filter checklist...", mv.popupValueSearch);
                    }
                    std::string vSearchLow = lowerStr(mv.popupValueSearch);

                    const float listH = std::min(ImGui::GetFontSize() * 10.5f,
                                                 std::max(ImGui::GetFontSize() * 3.2f,
                                                          static_cast<float>(vals.size()) * (ImGui::GetFrameHeight() + 3.f)));
                    if (ImGui::BeginChild("##DistinctChecklist", {-1.f, listH}, ImGuiChildFlags_Border)) {
                        for (size_t vi = 0; vi < vals.size(); ++vi) {
                            const std::string &vStr = vals[vi].first;
                            if (!vSearchLow.empty() && lowerStr(vStr).find(vSearchLow) == std::string::npos)
                                continue;
                            ImGui::PushID(static_cast<int>(vi));
                            bool checked = cf.allowsValue(vStr);
                            std::string lbl = (vStr.empty() ? std::string("<empty>") : vStr) +
                                              " (" + std::to_string(vals[vi].second) + ")";
                            if (ImGui::Checkbox(lbl.c_str(), &checked)) {
                                if (cf.useWhitelist) {
                                    if (checked) cf.selectedValues.insert(vStr);
                                    else cf.selectedValues.erase(vStr);
                                } else {
                                    if (checked) cf.excludedValues.erase(vStr);
                                    else cf.excludedValues.insert(vStr);
                                }
                            }
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Only")) {
                                cf.useWhitelist = true;
                                cf.selectedValues.clear();
                                cf.excludedValues.clear();
                                cf.selectedValues.insert(vStr);
                            }
                            ImGui::PopID();
                        }
                    }
                    ImGui::EndChild();

                    if (!cf.active()) mv.columnFilters.erase(ck);
                }
                ImGui::EndPopup();
            }

            ImGui::EndTabItem();
        }
        ++it;
    }
}

void ClassesTab::DrawTabMap()
{
    for (auto it = tabMap.begin(); it != tabMap.end();)
    {
        auto &[object, visible] = *it;
        char buff[32]{0};
        sprintf(buff, "[%p]", object);

        if (!visible)
        {
            if (selectObjectTab == object)
                selectObjectTab = nullptr;
            it = tabMap.erase(it);
            dataMap.erase(object);
            inspectorStacks.erase(object);
            inspectorCache.erase(object);
        }
        else
        {
            ImGuiTabItemFlags flags = (selectObjectTab == object) ? ImGuiTabItemFlags_SetSelected : 0;
            if (selectObjectTab == object)
                selectObjectTab = nullptr;
            if (ImGui::BeginTabItem(buff, &visible, flags))
            {
                ImGuiJson(object);
                ImGui::EndTabItem();
            }
            ++it;
        }
    }
    DrawMultiObjectTabs();
}

void ensureIfValueType(Il2CppObject *currentObj, std::vector<std::string> &paths, Il2CppObject *rootObj) {
    if (!currentObj || !rootObj || currentObj == rootObj || paths.empty())
        return;

    auto *curType = Il2cpp::GetClassType(currentObj->klass);
    if (!curType || !curType->isValueType())
        return;

    auto extractFieldName = [](const std::string &step) -> std::string {
        std::string body = (step.rfind("[Prop] ", 0) == 0) ? step.substr(7) : step;
        size_t sp = body.rfind(' ');
        return (sp != std::string::npos) ? body.substr(sp + 1) : body;
    };

    if (paths.size() > 1) {
        std::vector<std::string> pathsButLast(paths.begin(), paths.end() - 1);
        auto result = rootObj->dump(pathsButLast, true);
        Il2CppObject *beforeObject = result.first;
        if (!beforeObject || !beforeObject->klass)
            return;

        const std::string fieldName = extractFieldName(paths.back());
        auto *f = beforeObject->klass->getField(fieldName.c_str());
        if (!f)
            return;
        void *unboxed = Il2cpp::GetUnboxedValue(currentObj);
        Il2cpp::SetFieldValue(beforeObject, f, unboxed);

        ensureIfValueType(beforeObject, pathsButLast, rootObj);
    } else {
        const std::string fieldName = extractFieldName(paths.front());
        auto *f = rootObj->klass ? rootObj->klass->getField(fieldName.c_str()) : nullptr;
        if (!f)
            return;
        void *unboxed = Il2cpp::GetUnboxedValue(currentObj);
        Il2cpp::SetFieldValue(rootObj, f, unboxed);
    }
}

void ClassesTab::ImGuiJson(Il2CppObject *rootObj)
{
    if (!ReferenceUI::ObjectReadable(rootObj)) { ImGui::TextWrapped("Object is no longer readable. Find it again."); return; }
    auto &paths = getJsonPaths(rootObj);
    if (inspectorStacks[rootObj].empty()) RefreshInspectorCurrent(rootObj);

    static bool doRefresh = false;
    static std::unordered_map<Il2CppObject *, std::string> lastStringEdits;

    int indentCounter = 0;
    auto currentObj = dataMap[rootObj].first.first;
    if (!paths.empty()) {
        if (ImGui::SmallButton("<- Back (0ms)")) {
            PopInspectorTo(rootObj, inspectorStacks[rootObj].size() > 1 ? inspectorStacks[rootObj].size() - 1 : 1);
            return;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Root")) {
            PopInspectorTo(rootObj, 1);
            return;
        }
    }

    size_t startPathIdx = paths.size() > 3 ? paths.size() - 4 : 0;
    for (size_t idx = startPathIdx; idx < paths.size(); ++idx)
    {
        const bool isLast = (idx + 1 == paths.size());
        auto key = paths[idx].c_str();
        ImGui::PushID(indentCounter);

        bool buttonPressed = false;
        bool isValueType = currentObj && Il2cpp::GetClassType(currentObj->klass)->isValueType();
        if (isLast && isValueType)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().accentText);
        }
        if (isLast && currentObj && savedSet[currentObj->klass].count(currentObj) == 0)
        {
            auto width = ImGui::CalcTextSize("Save").x + ImGui::GetStyle().FramePadding.x * 5.f;
            buttonPressed = ImGui::Button(key, ImVec2(ImGui::GetContentRegionAvail().x - width, 0));
            if (ImGui::IsItemHeld())
            {
                Tool::OpenNewTabFromClass(currentObj->klass);
                LOGD("OpenNewTabFromObject %p", currentObj);
            }
            ImGui::SameLine();
            if (ImGui::Button("Save", ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x, 0)))
            {
                savedSet[currentObj->klass].insert(currentObj);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("%p", currentObj);
            }
        }
        else
        {
            buttonPressed =
                ImGui::Button(key, ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x, 0));
            if (ImGui::IsItemHeld() && currentObj)
            {
                Tool::OpenNewTabFromClass(currentObj->klass);
                LOGD("OpenNewTabFromObject %p", currentObj);
            }
        }
        if (isLast && isValueType)
        {
            ImGui::PopStyleColor();
        }
        ImGui::Indent(10.f);
        indentCounter++;
        ImGui::PopID();

        if (buttonPressed)
        {
            PopInspectorTo(rootObj, idx + 1);
            if (indentCounter) ImGui::Unindent(10.f * indentCounter);
            return;
        }
    }
    if (indentCounter)
        ImGui::Unindent(10.f * indentCounter);

    WorkspaceUI::PushProminentButton();
    if (ImGui::Button("Refresh", ImVec2(ImGui::GetContentRegionAvail().x * 0.45f, 0.0f)))
    {
        doRefresh = true;
    }
    WorkspaceUI::PopProminentButton();
    ImGui::SameLine();
    bool incProps = Il2cpp::GetIncludeProperties();
    if (ImGui::Checkbox("Include Properties", &incProps))
    {
        Il2cpp::SetIncludeProperties(incProps);
        doRefresh = true;
    }
    int arrLenCap = Il2cpp::GetArrayMaxLength();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.f);
    if (Keyboard::InputInt("Array Max Length", &arrLenCap, 1, 512, true))
    {
        Il2cpp::SetArrayMaxLength(arrLenCap);
        doRefresh = true;
    }
    if (auto *parentCls = currentObj ? Il2cpp::GetClassParent(currentObj->klass) : nullptr)
    {
        ImGui::SameLine();
        if (ImGui::SmallButton("Parent Class"))
        {
            char retLbl[64]{};
            const char *clsName = (rootObj && rootObj->klass && rootObj->klass->getName())
                                      ? rootObj->klass->getName() : "Object";
            snprintf(retLbl, sizeof(retLbl), "%s [%p]", clsName, rootObj);
            Tool::QueueOpenTabFromClass(parentCls, tabUid, rootObj, retLbl);
        }
    }
    {
        auto editStrIt = lastStringEdits.find(currentObj);
        if (editStrIt != lastStringEdits.end() && !editStrIt->second.empty()) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, WorkspaceUI::Colors().button);
            if (ImGui::SmallButton("Find Update Func")) {
                Tool::TriggerUpdaterSearchForObject(currentObj, editStrIt->second);
            }
            ImGui::PopStyleColor();
        }
    }
    Tool::DrawObjectUpdatersPopup();
    if (doRefresh)
    {
        doRefresh = false;
        RefreshInspectorCurrent(rootObj);
        currentObj = dataMap[rootObj].first.first;
    }

    ImGui::Separator();
    {
        static const char *const kFieldKindLabels[] = {
            "All", "Int", "Float", "Bool", "String", "Object", "Others"
        };
        objFieldKindFilter = std::clamp(objFieldKindFilter, 0, 6);
        const float comboW = std::clamp(ImGui::GetFontSize() * 6.4f, 82.f, 130.f);
        const float clearW = objFieldFilter.empty() ? 0.f
            : (ImGui::CalcTextSize("Clear").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x);
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6.f,
                                         ImGui::GetContentRegionAvail().x - comboW - clearW - spacing));
        Keyboard::InputString("##ObjFieldFilter", "Filter fields (type / name / value)...", objFieldFilter);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(comboW);
        if (ImGui::BeginCombo("##ObjFieldKind", kFieldKindLabels[objFieldKindFilter]))
        {
            for (int fk = 0; fk < 7; ++fk)
            {
                bool sel = (objFieldKindFilter == fk);
                if (ImGui::Selectable(kFieldKindLabels[fk], sel))
                    objFieldKindFilter = fk;
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (!objFieldFilter.empty())
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##ObjFieldClr"))
                objFieldFilter.clear();
        }
    }
    static PopUpSelector poper;
    if (fieldPatchObject != currentObj) {
        fieldPatchObject = currentObj;
        fieldPatchValues.clear();
        fieldPatchMode = false;
    }
    if (fieldDumpObject != currentObj) {
        fieldDumpObject = currentObj;
        fieldDumpSelection.clear();
        fieldDumpMode = false;
    }
    const bool patchableObject = currentObj && !Il2cpp::GetClassIsValueType(currentObj->klass);
    if (ImGui::BeginTable("sometable", 1))
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::BeginChild("ChildJson",
                          ImVec2(0, std::max(ImGui::GetFrameHeight(), ImGui::GetContentRegionAvail().y -
                              ImGui::GetFrameHeightWithSpacing() * 3.f)), 0,
                          ImGuiWindowFlags_HorizontalScrollbar);

        const nlohmann::ordered_json &current = getJsonObject(rootObj);
        if (current.empty())
        {
            ImGui::Text("Empty");
        }

extern Il2CppClass *(*il2cpp_class_get_element_class)(Il2CppClass *);

        bool curIsArray = currentObj && Il2cpp::GetClassType(currentObj->klass) && Il2cpp::GetClassType(currentObj->klass)->isArray();
        std::string arrayElemTypeName;
        if (curIsArray)
        {
            auto *arrObj = reinterpret_cast<_Il2CppArray *>(currentObj);
            ImGui::TextDisabled("Managed Array Length: %u", arrObj->length());
            if (auto *ec = il2cpp_class_get_element_class ? il2cpp_class_get_element_class(currentObj->klass) : nullptr)
                if (auto *et = Il2cpp::GetClassType(ec))
                    arrayElemTypeName = Util::extractTypeName(et);
        }

        if (renderedInspectorSnapshot != &current || renderedInspectorRevision != inspectorRevision)
        {
            inspectorRows.Build(current, curIsArray, arrayElemTypeName);
            inspectorFields.clear();
            if (currentObj && !curIsArray)
                for (auto *f : currentObj->klass->getFields(true)) {
                    if (!f || !f->getName()) continue;
                    auto *ft = Il2cpp::GetFieldType(f);
                    if ((ft && Il2cpp::GetTypeIsStatic(ft)) || (Il2cpp::GetFieldFlags(f) & FIELD_ATTRIBUTE_STATIC)) continue;
                    inspectorFields[f->getName()] = f;
                }
            renderedInspectorSnapshot = &current;
            renderedInspectorRevision = inspectorRevision;
        }
        inspectorRows.Filter(objFieldFilter, static_cast<InspectorUI::FieldKind>(objFieldKindFilter));
        const auto &fieldNeedle = inspectorRows.query;
        ImGui::TextDisabled("%zu / %zu fields", inspectorRows.visible.size(), inspectorRows.rows.size());
        if (fieldDumpMode) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Tick all##DumpFields"))
                for (auto &entry : inspectorFields)
                    if (entry.second) fieldDumpSelection.insert(entry.second);
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##DumpFields")) fieldDumpSelection.clear();
            ImGui::SameLine();
            ImGui::TextDisabled("(%zu selected)", fieldDumpSelection.size());
        }
        bool useTable = !current.empty() &&
                        ImGui::BeginTable("InspectorFieldsTable", 3,
                                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY);
        if (useTable)
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(fieldPatchMode ? "Patch" : (fieldDumpMode ? "Dump" : "Type"), ImGuiTableColumnFlags_WidthStretch, 0.28f);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.37f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.35f);
            ImGui::TableHeadersRow();
        }

        int shownRows = 0;
        bool navigating = false;
        const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
        ImGuiListClipper rowClipper;
        rowClipper.Begin(static_cast<int>(inspectorRows.visible.size()), rowHeight);
        while (!navigating && rowClipper.Step())
        for (int visible = rowClipper.DisplayStart; visible < rowClipper.DisplayEnd; ++visible)
        {
            const auto &row = inspectorRows.rows[inspectorRows.visible[visible]];
            const auto &key = row.key;
            const auto &value = *row.value;
            const bool isArrElem = row.arrayElement, isProp = row.property;
            const auto &typeCol = row.type;
            const auto &nameCol = row.name;
            const auto &valStr = row.preview;
            ++shownRows;
            auto fieldEntry = inspectorFields.find(nameCol);
            auto *patchField = fieldPatchMode && !isProp && !curIsArray && patchableObject &&
                fieldEntry != inspectorFields.end() ? fieldEntry->second : nullptr;
            auto *dumpField = fieldDumpMode && !isProp && !curIsArray && currentObj &&
                fieldEntry != inspectorFields.end() ? fieldEntry->second : nullptr;
            const bool canPatch = patchField && Core::Native::PatchableField(patchField);
            if (useTable)
            {
                ImGui::TableNextRow(0, rowHeight);
                ImGui::TableNextColumn();
                if (fieldPatchMode) {
                    ImGui::PushID(key.c_str());
                    bool checked = canPatch && fieldPatchValues.count(patchField);
                    ImGui::BeginDisabled(!canPatch);
                    if (ImGui::Checkbox("##SelectFieldPatch", &checked)) {
                        if (!checked) fieldPatchValues.erase(patchField);
                        else {
                            try {
                                auto live = Core::Native::FieldValue(patchField, currentObj);
                                fieldPatchValues[patchField] = live.dump();
                            } catch (const std::exception &e) {
                                Tool::AddNotification("Field patch", e.what(), false, 4);
                            }
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::SetItemTooltip("%s", canPatch ? typeCol.c_str() : "Requires a writable scalar, enum or string instance field.");
                    ImGui::PopID();
                } else if (fieldDumpMode) {
                    ImGui::PushID(key.c_str());
                    bool checked = dumpField && fieldDumpSelection.count(dumpField);
                    ImGui::BeginDisabled(!dumpField);
                    if (ImGui::Checkbox("##SelectFieldDump", &checked)) {
                        if (!checked) fieldDumpSelection.erase(dumpField);
                        else fieldDumpSelection.insert(dumpField);
                    }
                    ImGui::EndDisabled();
                    ImGui::SetItemTooltip("%s", dumpField ? typeCol.c_str() : "Instance field required.");
                    ImGui::PopID();
                } else ImGui::TextColored(WorkspaceUI::Colors().dim, "%s", typeCol.c_str());
                if (ImGui::IsItemHovered() && typeCol.size() > 16)
                    ImGui::SetTooltip("%s", typeCol.c_str());

                ImGui::TableNextColumn();
                ImGui::TextUnformatted(nameCol.c_str());
                if (ImGui::IsItemHovered() && nameCol.size() > 20)
                    ImGui::SetTooltip("%s", nameCol.c_str());

                ImGui::TableNextColumn();
            }

            auto edit = canPatch ? fieldPatchValues.find(patchField) : fieldPatchValues.end();
            if (fieldPatchMode && edit != fieldPatchValues.end()) {
                ImGui::PushID(key.c_str());
                auto *type = Il2cpp::GetFieldType(patchField);
                ImGui::SetNextItemWidth(-1);
                if (type->type == IL2CPP_TYPE_BOOLEAN) {
                    bool flag = edit->second == "true";
                    if (ImGui::Checkbox("##FieldPatchBool", &flag)) edit->second = flag ? "true" : "false";
                } else if (type->isEnum()) {
                    auto *enumClass = Il2cpp::GetClassFromType(type);
                    static std::unordered_map<FieldInfo *, std::string> fpEnumFilters;
                    if (ImGui::BeginCombo("##FieldPatchEnum", edit->second.c_str())) {
                        std::string &fpf = fpEnumFilters[patchField];
                        ImGui::SetNextItemWidth(-1);
                        Keyboard::InputString("##FPEnumSearch", "Filter enum...", fpf);
                        std::string fpfLow = fpf;
                        for (char &ch : fpfLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        for (auto *constant : enumClass->getFields()) {
                            if (!(Il2cpp::GetFieldFlags(constant) & 0x40)) continue;
                            auto label = constant->getName();
                            if (!label) continue;
                            if (!fpfLow.empty()) {
                                std::string lLow(label);
                                for (char &ch : lLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                                if (lLow.find(fpfLow) == std::string::npos) continue;
                            }
                            auto encoded = nlohmann::ordered_json(label).dump();
                            if (ImGui::Selectable(label, edit->second == encoded)) edit->second = encoded;
                        }
                        ImGui::EndCombo();
                    }
                } else {
                    Keyboard::InputString("##FieldPatchValue", type->type == IL2CPP_TYPE_STRING ? "JSON string or null" : "Number", edit->second);
                }
                ImGui::PopID();
            }
            else if (fieldPatchMode) {
                ImGui::TextUnformatted(valStr.c_str());
            }
            else if (isArrElem && !(value.is_string() && valStr.size() > 7 &&
                                    valStr.compare(valStr.size() - 7, 7, "more...") == 0))
            {
                ImGui::PushID(key.c_str());
                std::string selLbl = valStr + "##arrVal";
                bool clicked = ImGui::Selectable(selLbl.c_str(), false);
                ImGui::PopID();
                if (clicked)
                {
                    int elemIdx = 0;
                    try { elemIdx = std::stoi(key); } catch (...) { elemIdx = -1; }
                    auto *setItem = (elemIdx >= 0) ? currentObj->klass->getMethod("System.Collections.IList.set_Item", 2) : nullptr;
                    auto *elemClass = il2cpp_class_get_element_class ? il2cpp_class_get_element_class(currentObj->klass) : nullptr;
                    auto *elemType = elemClass ? Il2cpp::GetClassType(elemClass) : nullptr;
                    if (setItem && elemClass && elemType)
                    {
                        std::string initVal = value.is_string() ? value.get<std::string>() : valStr;
                        Keyboard::Open(initVal.c_str(), [currentObj, setItem, elemClass, elemType, elemIdx, &paths, rootObj](const std::string &text) {
                            Il2CppObject *boxed = nullptr;
                            try {
                                if (elemType->type == IL2CPP_TYPE_STRING) {
                                    boxed = reinterpret_cast<Il2CppObject *>(Il2cpp::NewString(text.c_str()));
                                }
                                else if (elemType->type == IL2CPP_TYPE_BOOLEAN) {
                                    bool bv = (text == "true" || text == "True" || text == "1");
                                    boxed = ValueType<uint8_t>{static_cast<uint8_t>(bv)}.box(elemClass);
                                }
                                else if (elemType->type == IL2CPP_TYPE_R4) {
                                    float fv = std::stof(text);
                                    boxed = ValueType<float>{fv}.box(elemClass);
                                }
                                else if (elemType->type == IL2CPP_TYPE_R8) {
                                    double dv = std::stod(text);
                                    boxed = ValueType<double>{dv}.box(elemClass);
                                }
                                else if (elemType->type == IL2CPP_TYPE_I8 || elemType->type == IL2CPP_TYPE_U8) {
                                    int64_t lv = std::stoll(text);
                                    boxed = ValueType<int64_t>{lv}.box(elemClass);
                                }
                                else {
                                    int32_t iv = std::stoi(text);
                                    boxed = ValueType<int32_t>{iv}.box(elemClass);
                                }
                            } catch (...) { boxed = nullptr; }
                            if (boxed || elemType->type == IL2CPP_TYPE_STRING)
                            {
                                auto owner = boxed ? Il2cpp::GC::RetainObject(boxed) : std::shared_ptr<Il2CppObject>{};
                                int32_t i32 = elemIdx;
                                void *args[] = {&i32, boxed};
                                Il2CppException *exc = nullptr;
                                Il2cpp::RuntimeInvoke(setItem, currentObj, args, &exc);
                                doRefresh = true;
                            }
                        }, true);
                    }
                }
            }
            else if (value.is_object() || value.is_array())
            {
                if (value.is_array() && value.empty())
                {
                    ImGui::TextDisabled("[Empty]");
                }
                else
                {
                    ImGui::PushID(key.c_str());
                    std::string btnLbl = valStr + " >##nav";
                    bool navClicked = ImGui::Button(btnLbl.c_str(), ImVec2(-1, 0));
                    ImGui::PopID();
                    if (navClicked)
                    {
                        try
                        {
                            navigating = true;
                            PushInspectorChild(rootObj, key);
                            break;
                        }
                        catch (nlohmann::json::exception &e) { LOGE("Json exception %s", e.what()); }
                        catch (std::exception &e) { LOGE("Exception %s", e.what()); }
                    }
                }
            }
            else if (value.is_string())
            {
                if (isProp)
                {
                    ImGui::TextUnformatted(valStr.c_str());
                }
                else
                {
                    ImGui::PushID(key.c_str());
                    std::string selLbl = (valStr.empty() ? std::string("<empty>") : valStr) + "##strEdit";
                    bool clicked = ImGui::Selectable(selLbl.c_str(), false);
                    ImGui::PopID();
                    if (clicked)
                    {
                        if (typeCol == "String")
                        {
                            Keyboard::Open(
                                value.get_ref<const std::string &>().c_str(),
                                [member = nameCol, currentObj, key, &paths, rootObj](const std::string &newVal)
                                {
                                    auto f = currentObj->klass->getField(member.c_str());
                                    if (!f) return;
                                    auto newStr = Il2cpp::NewString(newVal.c_str());
                                    Il2cpp::SetFieldValue(currentObj, f, newStr);
                                    lastStringEdits[currentObj] = newVal;
                                    doRefresh = true;
                                },
                                true);
                        }
                        else
                        {
                            auto field = currentObj->klass->getField(nameCol.c_str());
                            auto fieldType = field ? field->getType() : nullptr;
                            if (fieldType && fieldType->isEnum())
                            {
                                poper.Open(
                                    "EnumSelector",
                                    [fieldType, currentObj, field, key, &paths, rootObj](const std::string &result)
                                    {
                                        auto *enumF = fieldType->getClass()->getField(result.c_str());
                                        if (!enumF) return;
                                        int value = enumF->getStaticValue<int>();
                                        Il2cpp::SetFieldValue(currentObj, field, &value);
                                        doRefresh = true;
                                    },
                                    fieldType);
                            }
                        }
                    }
                }
            }
            else if (value.is_boolean())
            {
                bool bVal = value.get<bool>();
                ImGui::PushStyleColor(ImGuiCol_Text, bVal ? WorkspaceUI::Colors().ok : WorkspaceUI::Colors().danger);
                ImGui::PushID(key.c_str());
                std::string selLbl = valStr + "##boolEdit";
                bool clicked = ImGui::Selectable(selLbl.c_str(), false);
                ImGui::PopID();
                ImGui::PopStyleColor();
                if (clicked && !isProp)
                {
                    poper.Open("BooleanSelector",
                               [currentObj, member = nameCol, key, &paths, rootObj](const std::string &res)
                               {
                                   bool b = (res == "True");
                                   currentObj->setField(member.c_str(), (int)b);
                                   ensureIfValueType(currentObj, paths, rootObj);
                                   doRefresh = true;
                               });
                }
            }
            else if (value.is_number_float())
            {
                ImGui::PushID(key.c_str());
                std::string selLbl = valStr + "##fltEdit";
                bool clicked = ImGui::Selectable(selLbl.c_str(), false);
                ImGui::PopID();
                if (clicked && !isProp)
                {
                    std::string initStr = std::to_string(value.get<double>());
                    Keyboard::Open(initStr.c_str(),
                                   [type = typeCol, currentObj, member = nameCol, key, &paths, rootObj](const std::string &text)
                                   {
                                       try {
                                           if (type == "Single")
                                           {
                                               float v = std::stof(text);
                                               currentObj->setField(member.c_str(), v);
                                           }
                                           else if (type == "Double")
                                           {
                                               double v = std::stod(text);
                                               currentObj->setField(member.c_str(), v);
                                           }
                                           ensureIfValueType(currentObj, paths, rootObj);
                                           doRefresh = true;
                                       } catch (...) {
                                           LOGE("Failed to parse float/double");
                                       }
                                   },
                                   true);
                }
            }
            else if (value.is_number())
            {
                ImGui::PushID(key.c_str());
                std::string selLbl = valStr + "##intEdit";
                bool clicked = ImGui::Selectable(selLbl.c_str(), false);
                ImGui::PopID();
                if (clicked && !isProp)
                {
                    Keyboard::Open(valStr.c_str(),
                                   [type = typeCol, currentObj, member = nameCol, key, &paths, rootObj](const std::string &text)
                                   {
                                       try {
                                           if (type == "SByte") { int8_t v = static_cast<int8_t>(std::stoi(text)); currentObj->setField(member.c_str(), v); }
                                           else if (type == "Byte") { uint8_t v = static_cast<uint8_t>(std::stoul(text)); currentObj->setField(member.c_str(), v); }
                                           else if (type == "Int16") { int16_t v = static_cast<int16_t>(std::stoi(text)); currentObj->setField(member.c_str(), v); }
                                           else if (type == "UInt16") { uint16_t v = static_cast<uint16_t>(std::stoul(text)); currentObj->setField(member.c_str(), v); }
                                           else if (type == "Int32") { int32_t v = std::stoi(text); currentObj->setField(member.c_str(), v); }
                                           else if (type == "UInt32") { uint32_t v = static_cast<uint32_t>(std::stoul(text)); currentObj->setField(member.c_str(), v); }
                                           else if (type == "Int64") { int64_t v = std::stoll(text); currentObj->setField(member.c_str(), v); }
                                           else if (type == "UInt64") { uint64_t v = std::stoull(text); currentObj->setField(member.c_str(), v); }
                                           ensureIfValueType(currentObj, paths, rootObj);
                                           doRefresh = true;
                                       } catch (...) {
                                           LOGE("Failed to parse integer");
                                       }
                                   },
                                   true);
                }
            }
            else
            {
                ImGui::TextDisabled("%s", valStr.c_str());
            }
            if (ImGui::IsItemHovered() && valStr.size() > 24)
                ImGui::SetTooltip("%s", valStr.c_str());
        }

        rowClipper.End();
        if (useTable)
            ImGui::EndTable();
        if (!current.empty() && inspectorRows.visible.empty() && !fieldNeedle.empty())
            ImGui::TextDisabled("No fields matching \"%s\".", objFieldFilter.c_str());

        poper.Update();
        if (!SurfaceOverlayActive()) ImGui::ScrollWhenDraggingOnVoid();
        ImGui::EndChild();

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::BeginChild("bottom");
        if (ImGui::Button("Methods", ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x, 0)))
        {
            ImGui::OpenPopup("MethodPopup");
        }

        static ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowSizeConstraints(ImVec2(io.DisplaySize.x / 1.2f, 0),
                                            ImVec2(io.DisplaySize.x / 1.2f, io.DisplaySize.y / 2));
        if (ImGui::BeginPopup("MethodPopup", ImGuiWindowFlags_HorizontalScrollbar))
        {
            auto text = currentObj->klass->getName();
            auto windowWidth = ImGui::GetWindowSize().x;
            auto textWidth = ImGui::CalcTextSize(text).x;
            ImGui::SetCursorPosX((windowWidth - textWidth) * 0.5f);
            ImGui::Text("%s", text);

            ImGui::Separator();

            {
                float clrW = objMethodFilter.empty() ? 0.f : (ImGui::CalcTextSize("Clear").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetStyle().ItemSpacing.x);
                ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6.f, ImGui::GetContentRegionAvail().x - clrW));
                Keyboard::InputString("##ObjMethodFilter", "Filter methods...", objMethodFilter);
                if (!objMethodFilter.empty())
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##ObjMtdClr"))
                        objMethodFilter.clear();
                }
            }

            std::string mNeedle = objMethodFilter;
            while (!mNeedle.empty() && std::isspace(static_cast<unsigned char>(mNeedle.front()))) mNeedle.erase(mNeedle.begin());
            while (!mNeedle.empty() && std::isspace(static_cast<unsigned char>(mNeedle.back()))) mNeedle.pop_back();
            for (auto &c : mNeedle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

            auto &methods = buildMethodMap(currentObj->klass);
            if (methods.empty())
            {
                ImGui::Text("No methods for class %s", currentObj->klass->getName());
            }
            else
            {
                ImGui::BeginChild("##ObjMethodScroll", ImVec2(0, io.DisplaySize.y * 0.36f), ImGuiChildFlags_None,
                                  ImGuiWindowFlags_HorizontalScrollbar);
                int j = 0;
                int shownM = 0;
                for (auto &[method, paramsInfo] : methods)
                {
                    if (!mNeedle.empty())
                    {
                        const char *mn = method->getName();
                        std::string hay;
                        if (Il2cpp::GetIsMethodStatic(method)) hay += "static ";
                        hay += Util::extractTypeName(method->getReturnType());
                        hay += ' ';
                        hay += (mn ? mn : "");
                        hay += '(';
                        for (size_t pi = 0; pi < paramsInfo.size(); ++pi)
                        {
                            if (pi) hay += ", ";
                            hay += Util::extractTypeName(paramsInfo[pi].second);
                        }
                        hay += ')';
                        for (auto &c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (hay.find(mNeedle) == std::string::npos)
                        {
                            ++j;
                            continue;
                        }
                    }
                    ++shownM;
                    ImGui::PushID(method + j++);
                    MethodViewer(currentObj->klass, method, paramsInfo, currentObj, true);
                    ImGui::Separator();
                    ImGui::PopID();
                }
                if (shownM == 0 && !mNeedle.empty())
                    ImGui::TextDisabled("No methods matching \"%s\".", objMethodFilter.c_str());
                ImGui::EndChild();
            }
            ImGui::EndPopup();
        }

        const float cancelWidth = (fieldPatchMode || fieldDumpMode) ? ImGui::CalcTextSize("Cancel").x +
            ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x : 0;
        ImGui::BeginDisabled(!currentObj);
        if (ImGui::Button("Dump", {ImGui::GetContentRegionAvail().x * 0.48f - (fieldDumpMode ? cancelWidth : 0), 0})) {
            if (!fieldDumpMode) { fieldDumpMode = true; fieldPatchMode = false; }
            else if (fieldDumpSelection.empty())
                Tool::AddNotification("Field dump", "Select at least one field.", false, 3);
            else ImGui::OpenPopup("Dump fields###FieldDumpScope");
        }
        if (fieldDumpMode) {
            ImGui::SameLine();
            if (ImGui::Button("Cancel##DumpMode")) { fieldDumpMode = false; fieldDumpSelection.clear(); }
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!patchableObject || FieldPatches::Busy() || Core::Shared().busy.load());
        if (ImGui::Button("Patch", {ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x - (fieldPatchMode ? cancelWidth : 0), 0})) {
            if (!fieldPatchMode) { fieldPatchMode = true; fieldDumpMode = false; }
            else if (fieldPatchValues.empty())
                Tool::AddNotification("Field patch", "Select at least one field.", false, 3);
            else ImGui::OpenPopup("Patch fields###FieldPatchScope");
        }
        if (fieldPatchMode) {
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) { fieldPatchMode = false; fieldPatchValues.clear(); }
        }
        ImGui::EndDisabled();
        ImGui::SetNextWindowPos({io.DisplaySize.x * .5f, io.DisplaySize.y * .5f},
                               ImGuiCond_Appearing, {.5f, .5f});
        ImGui::SetNextWindowSize({io.DisplaySize.x * .85f, 0}, ImGuiCond_Appearing);
        bool scopeOpen = true;
        if (ImGui::BeginPopupModal("Patch fields###FieldPatchScope", &scopeOpen,
                                  ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::Text("%zu selected fields", fieldPatchValues.size());
            ImGui::TextWrapped("Applies progressively to live instances. New instances are discovered automatically.");
            auto apply = [&](bool all) {
                try {
                    FieldPatches::Values values;
                    for (const auto &[field, text] : fieldPatchValues) {
                        auto value = Core::Json::parse(text);
                        values.emplace(field, std::move(value));
                    }
                    FieldPatches::Apply(currentObj, std::move(values), all);
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception &e) {
                    Tool::AddNotification("Field patch", e.what(), false, 4);
                }
            };
            if (ImGui::Button("This instance")) apply(false);
            ImGui::SameLine();
            if (ImGui::Button("For all instances")) apply(true);
            if (ImGui::Button("Cancel selection")) {
                fieldPatchMode = false;
                fieldPatchValues.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::SetNextWindowPos({io.DisplaySize.x * .5f, io.DisplaySize.y * .5f},
                               ImGuiCond_Appearing, {.5f, .5f});
        ImGui::SetNextWindowSize({io.DisplaySize.x * .85f, 0}, ImGuiCond_Appearing);
        bool dumpScopeOpen = true;
        if (ImGui::BeginPopupModal("Dump fields###FieldDumpScope", &dumpScopeOpen,
                                  ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::Text("%zu selected fields", fieldDumpSelection.size());
            ImGui::TextWrapped("Reads only the selected fields. 'For all instances' scans live objects of this class.");
            ImGui::TextColored(WorkspaceUI::Colors().warn, "Do not touch the screen if it's freezing!");
            auto readFields = [](Il2CppObject *o, const std::vector<FieldInfo *> &fs) {
                nlohmann::ordered_json j = nlohmann::ordered_json::object();
                if (!o) return j;
                nlohmann::ordered_json shallow;
                try { shallow = o->dumpShallow(); }
                catch (...) { shallow = nlohmann::ordered_json::object(); }
                std::unordered_map<std::string, const nlohmann::ordered_json *> byName;
                if (shallow.is_object()) {
                    for (const auto &entry : shallow.items()) {
                        const std::string &k = entry.key();
                        if (k.rfind("[Prop] ", 0) == 0) continue;
                        auto sp = k.rfind(' ');
                        byName[sp == std::string::npos ? k : k.substr(sp + 1)] = &entry.value();
                    }
                }
                for (auto *f : fs) {
                    if (!f || !f->getName()) continue;
                    auto it = byName.find(f->getName());
                    j[f->getName()] = it != byName.end() ? *it->second : nlohmann::ordered_json("<unreadable>");
                }
                return j;
            };
            auto doDump = [&](bool all) {
                std::vector<FieldInfo *> fields(fieldDumpSelection.begin(), fieldDumpSelection.end());
                Il2CppObject *obj = currentObj;
                Il2CppClass *klass = obj ? obj->klass : nullptr;
                if (!klass || fields.empty()) { ImGui::CloseCurrentPopup(); return; }
                ChangeMaxListArraySize(9999, [fields, obj, klass, all, readFields]() {
                    try {
                        char fileName[256]{0};
                        if (!all) {
                            auto j = readFields(obj, fields);
                            snprintf(fileName, sizeof(fileName), "dump_%s (%p).json", klass->getName(), obj);
                            Util::FileWriter file(fileName);
                            file.write(j.dump(2, ' ').c_str());
                            Tool::AddNotification("Field dump", std::string("Dumped ") + fileName, true, 3);
                        } else {
                            Il2cpp::GC::ObjectSnapshot snap;
                            static Il2CppClass *unityObj = Il2cpp::FindClass("UnityEngine.Object");
                            bool usedUnity = false;
                            if (unityObj && Il2cpp::IsClassParentOf(klass, unityObj)) {
                                try { snap = Il2cpp::GC::FindUnityObjectsSnapshot(klass, 0); usedUnity = !snap.objects.empty(); }
                                catch (...) {}
                            }
                            if (!usedUnity) snap = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, 0);
                            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
                            for (auto &owner : snap.objects) {
                                if (!owner || !ReferenceUI::ObjectReadable(owner.get())) continue;
                                arr.push_back(readFields(owner.get(), fields));
                            }
                            snprintf(fileName, sizeof(fileName), "dump_%s_all.json", klass->getName());
                            Util::FileWriter file(fileName);
                            file.write(arr.dump(2, ' ').c_str());
                            Tool::AddNotification("Field dump",
                                std::string("Dumped ") + std::to_string(arr.size()) + " instances to " + fileName, true, 4);
                        }
                    } catch (const std::exception &e) { Tool::AddNotification("Field dump", e.what(), false, 4); }
                });
                ImGui::CloseCurrentPopup();
            };
            if (ImGui::Button("This instance")) doDump(false);
            ImGui::SameLine();
            if (ImGui::Button("For all instances")) doDump(true);
            ImGui::SameLine();
            if (ImGui::Button("Cancel selection")) {
                fieldDumpMode = false;
                fieldDumpSelection.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }
}

void ClassesTab::FilterClasses(const std::string &filter, bool save)
{
    filteredClasses.clear();
    classes.clear();
    methodMap.clear(); // is this necessary?
    fullMethodClasses.clear();
    if (includeAllImages)
    {
        for (auto image : g_Images)
        {
            auto imageClasses = image->getClasses();
            classes.insert(classes.end(), imageClasses.begin(), imageClasses.end());
        }
    }
    else
    {
        if (!selectedImage && !g_Images.empty())
        {
            selectedImage = g_Images.front();
            selectedImageIndex = 0;
        }
        if (selectedImage)
            classes = selectedImage->getClasses();
    }

    if (!selectedClass && !savedSelectedClass.empty())
    {
        Il2CppImage *prefImg = nullptr;
        if (!savedSelectedClassImage.empty())
        {
            std::string imgName = savedSelectedClassImage;
            if (imgName.size() >= 4 && imgName.compare(imgName.size() - 4, 4, ".dll") == 0)
                imgName.erase(imgName.size() - 4);
            if (auto *asmPtr = Il2cpp::GetAssembly(imgName.c_str()))
                prefImg = asmPtr->getImage();
        }
        if (prefImg)
            selectedClass = Il2cpp::GetClass(prefImg, savedSelectedClass.c_str());
        if (!selectedClass && selectedImage)
            selectedClass = Il2cpp::GetClass(selectedImage, savedSelectedClass.c_str());
        if (!selectedClass)
        {
            for (auto *k : classes)
            {
                if (k && k->getFullName() == savedSelectedClass)
                {
                    selectedClass = k;
                    break;
                }
            }
        }
        if (!selectedClass && includeAllImages)
        {
            for (auto *img : g_Images)
            {
                selectedClass = Il2cpp::GetClass(img, savedSelectedClass.c_str());
                if (selectedClass)
                    break;
            }
        }
    }

    auto finderCaseSensitive = [](const std::string &a, const std::string &b)
    { return a.find(b) != std::string::npos; };

    auto finderCaseInsensitive = [](const std::string &a, const std::string &b)
    {
        auto newA = a;
        auto newB = b;
        std::transform(newA.begin(), newA.end(), newA.begin(), ::tolower);
        std::transform(newB.begin(), newB.end(), newB.begin(), ::tolower);
        return newA.find(newB) != std::string::npos;
    };

    auto finder = caseSensitive ? finderCaseSensitive : finderCaseInsensitive;
    auto checkAffix = [&](const std::string &name) -> bool {
        if (!mustStartsWith.empty())
        {
            if (name.size() < mustStartsWith.size()) return false;
            std::string pre = name.substr(0, mustStartsWith.size());
            std::string want = mustStartsWith;
            if (!caseSensitive)
            {
                std::transform(pre.begin(), pre.end(), pre.begin(), ::tolower);
                std::transform(want.begin(), want.end(), want.begin(), ::tolower);
            }
            if (pre != want) return false;
        }
        if (!mustEndsWith.empty())
        {
            if (name.size() < mustEndsWith.size()) return false;
            std::string suf = name.substr(name.size() - mustEndsWith.size());
            std::string want = mustEndsWith;
            if (!caseSensitive)
            {
                std::transform(suf.begin(), suf.end(), suf.begin(), ::tolower);
                std::transform(want.begin(), want.end(), want.begin(), ::tolower);
            }
            if (suf != want) return false;
        }
        return true;
    };

    for (int i = 0; i < classes.size() && filteredClasses.size() < (showAllClasses ? classes.size() : MAX_CLASSES); i++)
    {
        auto klass = classes[i];
        if (!klass)
            continue;

        if (filterByEnumData)
        {
            if (!Il2cpp::GetClassIsEnum(klass)) continue;
            auto *baseType = Il2cpp::GetBaseType(klass);
            const int baseKind = baseType ? baseType->type : IL2CPP_TYPE_I4;
            for (auto *field : klass->getFields())
            {
                if (!field || !(Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_LITERAL)) continue;
                const char *name = field->getName();
                if (name && checkAffix(name) && (filter.empty() || finder(EnumConstantText(field, baseKind), filter)))
                {
                    filteredClasses.push_back(klass);
                    break;
                }
            }
        }
        else if (filterByClass)
        {
            if (finder(klass->getFullName(), filter) && checkAffix(klass->getName()))
            {
                filteredClasses.push_back(klass);
            }
        }
        else if (filterByMethod)
        {
            bool found = false;
            for (auto m : klass->getMethods())
            {
                if (m && m->getName() && finder(m->getName(), filter) && checkAffix(m->getName()))
                {
                    found = true;
                    break;
                }
            }
            if (found)
                filteredClasses.push_back(klass);
        }
        else if (filterByField)
        {
            bool found = false;
            for (auto f : klass->getFields())
            {
                if (f && f->getName() && finder(f->getName(), filter) && checkAffix(f->getName()))
                {
                    found = true;
                    break;
                }
            }
            if (found)
            {
                filteredClasses.push_back(klass);
            }
        }
        else if (filterByProperty)
        {
            bool found = false;
            for (auto p : klass->getProperties(false))
            {
                const char *pn = Il2cpp::GetPropertyName(p);
                if (pn && finder(pn, filter) && checkAffix(pn))
                {
                    found = true;
                    break;
                }
            }
            if (found)
            {
                filteredClasses.push_back(klass);
            }
        }
    }
    if (!filterByEnumData && selectedClass &&
        std::find(filteredClasses.begin(), filteredClasses.end(), selectedClass) == filteredClasses.end())
    {
        bool inScope = std::find(classes.begin(), classes.end(), selectedClass) != classes.end();
        if (inScope || (!savedSelectedClass.empty() && selectedClass->getFullName() == savedSelectedClass))
            filteredClasses.push_back(selectedClass);
    }
    if (save)
        Tool::ConfigSave();
}

void to_json(nlohmann::ordered_json &j, const ClassesTab &p)
{
    j["splitLayout"] = p.splitLayout;
    j["filter"] = p.filter;
    j["methodFilter"] = p.methodFilter;
    j["inspectorZoomed"] = p.inspectorZoomed;
    j["currentlyOpened"] = p.currentlyOpened;
    j["filterByClass"] = p.filterByClass;
    j["filterByField"] = p.filterByField;
    j["filterByMethod"] = p.filterByMethod;
    j["filterByProperty"] = p.filterByProperty;
    j["filterByEnumData"] = p.filterByEnumData;
    j["mustStartsWith"] = p.mustStartsWith;
    j["mustEndsWith"] = p.mustEndsWith;
    j["showAllClasses"] = p.showAllClasses;
    j["includeAllImages"] = p.includeAllImages;
    j["caseSensitive"] = p.caseSensitive;
    j["selectedImage"] = (p.selectedImage && p.selectedImage->getName()) ? p.selectedImage->getName() : "";
    j["selectedClass"] = p.selectedClass ? p.selectedClass->getFullName() : p.savedSelectedClass;
    j["selectedClassImage"] = (p.selectedClass && p.selectedClass->getImage() && p.selectedClass->getImage()->getName())
                                  ? p.selectedClass->getImage()->getName()
                                  : p.savedSelectedClassImage;
}

void from_json(const nlohmann::ordered_json &j, ClassesTab &p)
{
    p.splitLayout = j.value("splitLayout", true);
    p.filter = j.value("filter", std::string(""));
    p.methodFilter = j.value("methodFilter", std::string(""));
    p.inspectorZoomed = false;
    if (j.value("currentlyOpened", false))
    {
        p.setOpenedTab = true;
        p.currentlyOpened = true;
    }
    p.filterByClass = j.value("filterByClass", true);
    p.filterByField = j.value("filterByField", false);
    p.filterByMethod = j.value("filterByMethod", false);
    p.filterByProperty = j.value("filterByProperty", false);
    p.filterByEnumData = j.value("filterByEnumData", false);
    if (p.filterByEnumData)
        p.filterByClass = p.filterByMethod = p.filterByField = p.filterByProperty = false;
    p.mustStartsWith = j.value("mustStartsWith", std::string(""));
    p.mustEndsWith = j.value("mustEndsWith", std::string(""));
    p.showAllClasses = j.value("showAllClasses", false);
    p.includeAllImages = j.value("includeAllImages", true);
    p.caseSensitive = j.value("caseSensitive", false);
    std::string selectedImage = j.value("selectedImage", std::string(""));
    if (selectedImage.size() >= 4 && selectedImage.compare(selectedImage.size() - 4, 4, ".dll") == 0) {
        selectedImage.erase(selectedImage.size() - 4);
    }
    auto assembly = Il2cpp::GetAssembly(selectedImage.c_str());
    if (assembly)
    {
        auto image = assembly->getImage();
        if (image)
        {
            p.selectedImage = image;
            for (int i = 0; i < static_cast<int>(g_Images.size()); ++i)
            {
                if (g_Images[i] == image)
                {
                    p.selectedImageIndex = i;
                    break;
                }
            }
        }
    }
    p.savedSelectedClass = j.value("selectedClass", std::string(""));
    p.savedSelectedClassImage = j.value("selectedClassImage", std::string(""));
}

std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> ClassesTab::objectMap;
std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> ClassesTab::newObjectMap;
std::map<Il2CppObject *, std::shared_ptr<Il2CppObject>> ClassesTab::createdOwners;
std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> ClassesTab::savedSet;
std::unordered_map<MethodInfo *, ClassesTab::OriginalMethodBytes> ClassesTab::oMap;
std::mutex ClassesTab::oMapMtx;
std::unordered_map<Il2CppClass *, bool> ClassesTab::states;
PopUpSelector ClassesTab::poper;

namespace
{
struct TabTraceState
{
    std::mutex mtx;
    std::atomic<bool> busy{false};
    std::atomic<int> progress{0};
    std::atomic<int> maxProgress{0};
    std::vector<Il2CppClass *> classes;
    std::vector<MethodInfo *> methods;
};

std::mutex &TraceRegistryMtx()
{
    static auto *m = new std::mutex;
    return *m;
}

std::unordered_map<uint64_t, std::shared_ptr<TabTraceState>> &TraceRegistry()
{
    static auto *reg = new std::unordered_map<uint64_t, std::shared_ptr<TabTraceState>>;
    return *reg;
}

std::shared_ptr<TabTraceState> GetTabTraceState(uint64_t uid)
{
    std::lock_guard<std::mutex> lock(TraceRegistryMtx());
    auto &slot = TraceRegistry()[uid];
    if (!slot)
        slot = std::make_shared<TabTraceState>();
    return slot;
}

std::mutex &GlobalInstFilterMtx()
{
    static auto *m = new std::mutex;
    return *m;
}

std::string &GlobalInstFilterRef()
{
    static auto *s = new std::string;
    return *s;
}
} // namespace

void ClassesTab::SetInstanceFilter(const std::string &text)
{
    std::lock_guard<std::mutex> lock(GlobalInstFilterMtx());
    GlobalInstFilterRef() = text;
}

std::string ClassesTab::GetInstanceFilter()
{
    std::lock_guard<std::mutex> lock(GlobalInstFilterMtx());
    return GlobalInstFilterRef();
}

bool ClassesTab::IsClassTraceable(Il2CppClass *klass)
{
    if (!klass)
        return false;
    if (Il2cpp::GetClassIsEnum(klass) || Il2cpp::GetClassIsGeneric(klass))
        return false;
    return true;
}

bool ClassesTab::IsTraceBusy() const
{
    auto st = GetTabTraceState(tabUid);
    if (st->busy.load(std::memory_order_acquire))
    {
        const_cast<ClassesTab *>(this)->progress = st->progress.load(std::memory_order_relaxed);
        const_cast<ClassesTab *>(this)->maxProgress = st->maxProgress.load(std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool ClassesTab::StartTraceFilteredClasses(bool useChunks, size_t maxMethods,
                                           size_t *outValidClasses, size_t *outCandidateMethods)
{
    auto st = GetTabTraceState(tabUid);
    if (st->busy.load(std::memory_order_acquire))
        return false;

    std::vector<Il2CppClass *> validClasses;
    validClasses.reserve(filteredClasses.size());
    for (auto *klass : filteredClasses)
    {
        if (IsClassTraceable(klass))
            validClasses.push_back(klass);
    }

    std::vector<Il2CppClass *> targetClasses;
    if (useChunks && !validClasses.empty())
    {
        const int chunks = std::clamp(traceChunkCount, 1, 32);
        const int startChunk = std::clamp(traceChunkStart, 1, chunks);
        const int endChunk = std::clamp(traceChunkEnd, startChunk, chunks);
        const size_t totalCls = validClasses.size();
        const size_t perChunk = std::max<size_t>(1, (totalCls + static_cast<size_t>(chunks) - 1) / static_cast<size_t>(chunks));
        const size_t sliceStart = std::min(totalCls, static_cast<size_t>(startChunk - 1) * perChunk);
        const size_t sliceEnd = std::min(totalCls, static_cast<size_t>(endChunk) * perChunk);
        if (sliceEnd > sliceStart)
            targetClasses.assign(validClasses.begin() + sliceStart, validClasses.begin() + sliceEnd);
    }
    else
    {
        targetClasses = std::move(validClasses);
    }

    std::vector<Il2CppClass *> classesWithMethods;
    std::vector<MethodInfo *> methodsToHook;
    std::set<void *> seenPtrs;
    for (auto *klass : targetClasses)
    {
        bool classAdded = false;
        for (auto *method : klass->getMethods())
        {
            if (!method || !method->methodPointer)
                continue;
            if (Il2cpp::GetIsMethodGeneric(method))
                continue;
            if (ReferenceUI::HasOwnedChange(method))
                continue;
            if (!seenPtrs.insert(method->methodPointer).second)
                continue;
            if (!classAdded)
            {
                classesWithMethods.push_back(klass);
                classAdded = true;
            }
            methodsToHook.push_back(method);
            if (maxMethods > 0 && methodsToHook.size() >= maxMethods)
                break;
        }
        if (maxMethods > 0 && methodsToHook.size() >= maxMethods)
            break;
    }

    if (outValidClasses)
        *outValidClasses = classesWithMethods.size();
    if (outCandidateMethods)
        *outCandidateMethods = methodsToHook.size();

    if (methodsToHook.empty())
    {
        Tool::AddNotification("Trace all", "No valid concrete methods found in filtered classes.", false, 3.0f);
        return false;
    }

    traceState = true;
    for (auto *klass : classesWithMethods)
        ClassesTab::states[klass] = true;
    progress = 0;
    maxProgress = static_cast<int>(methodsToHook.size());
    st->progress.store(0, std::memory_order_relaxed);
    st->maxProgress.store(static_cast<int>(methodsToHook.size()), std::memory_order_relaxed);
    st->busy.store(true, std::memory_order_release);

    std::thread([st, classesWithMethods = std::move(classesWithMethods),
                 methodsToHook = std::move(methodsToHook)]() mutable {
        LOGD("Tracing %zu valid classes (%zu methods)...", classesWithMethods.size(), methodsToHook.size());
        std::vector<MethodInfo *> hooked;
        hooked.reserve(methodsToHook.size());
        int done = 0;
        for (auto *method : methodsToHook)
        {
            if (Tool::ToggleHooker(method, 1, true))
                hooked.push_back(method);
            st->progress.store(++done, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> lock(st->mtx);
            st->classes = std::move(classesWithMethods);
            st->methods = std::move(hooked);
        }
        const size_t hookedCount = [&] {
            std::lock_guard<std::mutex> lock(st->mtx);
            return st->methods.size();
        }();
        const size_t classCount = [&] {
            std::lock_guard<std::mutex> lock(st->mtx);
            return st->classes.size();
        }();
        LOGD("Traced %zu methods across %zu valid classes", hookedCount, classCount);
        st->progress.store(0, std::memory_order_relaxed);
        st->maxProgress.store(0, std::memory_order_relaxed);
        st->busy.store(false, std::memory_order_release);
        Tool::AddNotification("Trace all",
                              "Traced " + std::to_string(hookedCount) + " method(s) across " +
                                  std::to_string(classCount) + " valid class(es).",
                              hookedCount > 0, 3.5f);
    }).detach();
    return true;
}

size_t ClassesTab::RestoreTracedClasses()
{
    auto st = GetTabTraceState(tabUid);
    if (st->busy.load(std::memory_order_acquire))
        return 0;

    std::vector<MethodInfo *> methodsToRestore;
    std::vector<Il2CppClass *> classesToClear;
    {
        std::lock_guard<std::mutex> lock(st->mtx);
        methodsToRestore.swap(st->methods);
        classesToClear.swap(st->classes);
    }
    for (auto *m : tracedMethods)
        methodsToRestore.push_back(m);
    tracedMethods.clear();
    for (auto *c : tracedClasses)
        classesToClear.push_back(c);
    tracedClasses.clear();
    traceState = false;

    for (auto *c : classesToClear)
        ClassesTab::states[c] = false;

    const size_t total = methodsToRestore.size();
    if (total == 0)
        return 0;

    progress = 0;
    maxProgress = static_cast<int>(total);
    st->progress.store(0, std::memory_order_relaxed);
    st->maxProgress.store(static_cast<int>(total), std::memory_order_relaxed);
    st->busy.store(true, std::memory_order_release);

    std::thread([st, methodsToRestore = std::move(methodsToRestore)]() mutable {
        LOGD("Restoring %zu traced methods...", methodsToRestore.size());
        int done = 0;
        for (auto *method : methodsToRestore)
        {
            if (method)
                Tool::ToggleHooker(method, 0, true);
            st->progress.store(++done, std::memory_order_relaxed);
        }
        st->progress.store(0, std::memory_order_relaxed);
        st->maxProgress.store(0, std::memory_order_relaxed);
        st->busy.store(false, std::memory_order_release);
        Tool::AddNotification("Trace restored",
                              "Restored " + std::to_string(methodsToRestore.size()) + " traced method(s).",
                              true, 3.0f);
    }).detach();
    return total;
}
