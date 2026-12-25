#pragma once

#include "Il2cpp/il2cpp-class.h"
#include "Includes/circular_buffer.h"
#include "Tool/PopUpSelector.h"
#include "Tool/InspectorRows.h"
#include "Tool/MultiCallPolicy.h"
#include "imgui/imgui.h"
#include <map>
#include <set>
#include <memory>
struct ClassesTab
{
    using Object = Il2CppObject *;
    using Class = Il2CppClass *;
    using Json = nlohmann::ordered_json;
    using Paths = std::vector<std::string>;
    using DataPair = std::pair<std::pair<Il2CppObject *, std::shared_ptr<Json>>, Paths>;

    using MethodParamList = std::vector<std::pair<const char *, Il2CppType *>>;
    using MethodList = std::vector<std::pair<MethodInfo *, MethodParamList>>;
    using ClassMethodMap = std::unordered_map<Class, MethodList>;

    struct CallData
    {
        MethodInfo *method;
        Il2CppObject *thiz;
        Il2CppArray<Il2CppObject *> *params;
    };

    struct ParamValue
    {
        std::string value;
        Il2CppObject *object = nullptr;
        std::shared_ptr<Il2CppObject> owner;
        bool selectionInitialized = false;
        bool explicitNull = false;
    };

    struct InspectorFrame
    {
        Il2CppObject *obj = nullptr;
        std::shared_ptr<Il2CppObject> owner;
        std::string key;
        std::shared_ptr<Json> shallowJson;
    };
    struct MultiColumnFilter
    {
        int matchMode = 0; // 0=Contains, 1=Equals, 2=NotEquals, 3=>, 4=<, 5=>=, 6=<=
        std::string text;
        bool useWhitelist = false;
        std::set<std::string> selectedValues;
        std::set<std::string> excludedValues;
        bool active() const { return !text.empty() || useWhitelist || !excludedValues.empty(); }
        bool allowsValue(const std::string &v) const
        {
            return useWhitelist ? (selectedValues.count(v) > 0) : (excludedValues.count(v) == 0);
        }
    };
    struct MultiObjectView
    {
        bool open = true;
        bool focusTab = false;
        Il2CppClass *klass = nullptr;
        std::vector<Il2CppObject *> objects;
        std::vector<FieldInfo *> displayFields;
        std::string filter;
        FieldInfo *bulkField = nullptr;
        std::string bulkValue;
        std::map<int, MultiColumnFilter> columnFilters; // key: 0=Address, 1..N=displayFields[key-1]
        int sortCol = -1;                               // -1=none, 0=Address, 1..N=displayFields[sortCol-1]
        bool sortAsc = true;
        int popupCol = -1;
        std::string popupValueSearch;
    };

    std::unordered_map<Object, DataPair> dataMap{};
    std::unordered_map<Object, std::vector<InspectorFrame>> inspectorStacks{};
    std::unordered_map<Object, std::unordered_map<std::string, InspectorFrame>> inspectorCache{};
    uint64_t inspectorRevision = 0, renderedInspectorRevision = ~uint64_t{0};
    InspectorUI::Rows inspectorRows;
    const Json *renderedInspectorSnapshot = nullptr;
    std::unordered_map<std::string, FieldInfo *> inspectorFields;
    std::unordered_map<Il2CppClass *, MultiObjectView> multiObjectTabs{};

    bool splitLayout = true;
    Class selectedClass = nullptr;
    std::unordered_map<MethodInfo *, int> callCounts;
    struct CallDelay { int milliseconds = 0; bool visible = false; };
    std::unordered_map<MethodInfo *, CallDelay> callDelays;
    bool caseSensitive = false;
    bool filterByClass = true;
    bool filterByMethod = false;
    bool filterByField = false;
    bool filterByProperty = false;
    bool filterByEnumData = false;
    std::unordered_map<Il2CppClass *, std::string> enumDataFilters;
    std::string mustStartsWith = "";
    std::string mustEndsWith = "";
    bool showAllClasses = false;
    bool includeAllImages = true;
    bool traceUseChunkRange = false;
    int traceChunkCount = 4;
    int traceChunkStart = 1;
    int traceChunkEnd = 4;

    std::map<Il2CppObject *, bool> tabMap{};

    Il2CppImage *selectedImage = nullptr;
    ImGuiTextFilter imageFilter{};

    std::vector<Class> classes{};
    std::vector<Class> filteredClasses{};
    std::vector<Il2CppClass *> tracer{};
    std::vector<Il2CppClass *> tracedClasses{};
    std::vector<MethodInfo *> tracedMethods;

    static std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> objectMap;
    static std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> newObjectMap;
    static std::map<Il2CppObject *, std::shared_ptr<Il2CppObject>> createdOwners;
    static std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> savedSet;
    std::unordered_map<MethodInfo *, std::unordered_map<std::string, ParamValue>> paramMap{};
    std::unordered_map<MethodInfo *, CircularBuffer<std::pair<std::string, Il2CppObject *>>> callResults{};
    std::unordered_map<MethodInfo *, int> hexViewCount{};

    MethodList &buildMethodMap(Il2CppClass *klass);

    ClassMethodMap methodMap{};
    ClassesTab();

    Paths &getJsonPaths(Il2CppObject *object);

    void setJsonObject(Il2CppObject *object);

    Json &getJsonObject(Il2CppObject *object);

    void ImGuiObjectSelector(int id, Il2CppClass *klass, const char *prefix,
                             std::function<void(Il2CppObject *)> onSelect, bool canNew = false, bool resolveLabels = true);

    static void PollObjectScans();
    static void ClearScanCaches();
    void ReleaseResources();
    bool SelectParamObject(ParamValue &value, Il2CppClass *klass, Il2CppObject *object);
    void InlineObjectSelector(const char *id, Il2CppClass *klass, const char *label,
                              ParamValue &value, bool canNew = false, Il2CppObject *inspected = nullptr, bool parameter = false);

    void CallerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                    Il2CppObject *thiz = nullptr);

    bool isMethodHooked(MethodInfo *method);

    void PatcherView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                     Il2CppObject *thiz = nullptr);

    void HookerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                    Il2CppObject *thiz = nullptr);
    void LinkView(Il2CppClass *klass, MethodInfo *method, Il2CppObject *thiz = nullptr);

    void CodeView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                  Il2CppObject *thiz = nullptr);

    void HexView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                 Il2CppObject *thiz = nullptr);

    void AssemblyView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                      Il2CppObject *thiz = nullptr);

    void ShowCodePopup(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo, Il2CppObject *thiz);
    void ShowGGPatchPopup(MethodInfo *method);
    std::string GenerateCppCode(MethodInfo *method);
    std::string GenerateGGPatchCode(MethodInfo *method);

    const MethodParamList &getCachedParams(MethodInfo *method);

    struct OriginalMethodBytes
    {
        std::vector<uint8_t> bytes;
        std::vector<uint8_t> patchedBytes;
        std::string text;
    };
    static std::unordered_map<MethodInfo *, OriginalMethodBytes> oMap;
    static std::mutex oMapMtx;
    static PopUpSelector poper; // still a prototype!
    bool MethodViewer(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                      Il2CppObject *thiz = nullptr, bool includeInflated = false);

    static std::unordered_map<Il2CppClass *, bool> states;
    void ClassViewer(Il2CppClass *klass);

    std::string filter = "";
    std::string methodFilter = "";
    bool methodFilterAutoApplied = false;
    std::string objFieldFilter = "";
    int objFieldKindFilter = 0;
    std::string objMethodFilter = "";
    std::string lastEditedStringHint = "";
    std::set<MethodInfo *> selectedMethods{};
    bool multiCall = false;
    std::unordered_map<MethodInfo *, bool> methodAllInstancesMode{};
    std::unordered_map<MethodInfo *, std::set<Il2CppObject *>> methodSelectedInstances{};
    // Exclusive Tick-All slot for CallerView: -2 = none, -1 = `this`, >= 0 = param index k.
    std::unordered_map<MethodInfo *, int> methodTickAllSlot{};
    std::unordered_map<MethodInfo *, std::unordered_map<int, std::set<Il2CppObject *>>> methodParamSelectedObjects{};
    std::unordered_map<MethodInfo *, std::unordered_map<int, std::set<int64_t>>> methodParamSelectedEnums{};
    bool fieldPatchMode = false;
    Il2CppObject *fieldPatchObject = nullptr;
    std::map<FieldInfo *, std::string> fieldPatchValues;
    bool fieldDumpMode = false;
    Il2CppObject *fieldDumpObject = nullptr;
    std::set<FieldInfo *> fieldDumpSelection;
    bool inspectorZoomed = false;
    bool externalChanged = false;
    int selectedImageIndex = -1;
    bool traceState = false;

    uint64_t tabUid = 0;
    uint64_t returnTabUid = 0;
    Il2CppObject *returnObject = nullptr;
    std::string returnLabel = "";
    Il2CppObject *selectObjectTab = nullptr;
    std::string savedSelectedClass = "";
    std::string savedSelectedClassImage = "";
    std::set<Il2CppClass *> fullMethodClasses{};
    std::vector<Il2CppClass *> classHistory{};

    int maxProgress = 0;
    int progress = 0;
    void Draw(int index = -1, bool closeable = false);

    bool opened = true;
    bool currentlyOpened = false;
    bool setOpenedTab = false;
    int settleFrames = 3;
    void DrawTabMap();
    void DrawMultiObjectTabs();
    void OpenMultiObjectTab(Il2CppClass *klass);
    void PushInspectorChild(Il2CppObject *rootObj, const std::string &key);
    void PopInspectorTo(Il2CppObject *rootObj, size_t depth);
    void RefreshInspectorCurrent(Il2CppObject *rootObj);

    void ImGuiJson(Il2CppObject *object);

    const MethodList &ensureClassMethods(Il2CppClass *klass);
    void FilterClasses(const std::string &filter, bool save = true);

    static bool IsClassTraceable(Il2CppClass *klass);
    bool IsTraceBusy() const;
    bool StartTraceFilteredClasses(bool useChunks = false, size_t maxMethods = 0,
                                   size_t *outValidClasses = nullptr, size_t *outCandidateMethods = nullptr);
    size_t RestoreTracedClasses();
    static void SetInstanceFilter(const std::string &text);
    static std::string GetInstanceFilter();
};

void to_json(nlohmann::ordered_json &j, const ClassesTab &p);
void from_json(const nlohmann::ordered_json &j, ClassesTab &p);
