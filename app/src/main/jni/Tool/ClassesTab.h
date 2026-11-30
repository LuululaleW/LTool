#pragma once

#include "Il2cpp/il2cpp-class.h"
#include "Includes/circular_buffer.h"
#include "Tool/PopUpSelector.h"
#include <set>
#include <unordered_map>
#include <unordered_set>
struct ClassesTab
{
    using Object = Il2CppObject *;
    using Class = Il2CppClass *;
    using Json = nlohmann::ordered_json;
    using Paths = std::vector<std::string>;
    using DataPair = std::pair<std::pair<Il2CppObject *, Json>, Paths>;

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
        Il2CppObject *object;
    };

    std::unordered_map<Object, DataPair> dataMap{};

    // SWEEP fix round 2 (F1, T20): Case-Sensitive default OFF — perilaku
    // tak lazim untuk kolom cari ("player" harus menemukan "Player").
    // Nilai lama yang tersimpan di class_tabs.json tetap dihormati
    // (from_json menimpa default ini); ini hanya default untuk tab baru.
    bool caseSensitive = false;
    bool filterByClass = true;
    bool filterByMethod = false;
    bool filterByField = false;
    bool showAllClasses = false;
    bool includeAllImages = false;

    std::map<Il2CppObject *, bool> tabMap{};

    Il2CppImage *selectedImage = nullptr;

    std::vector<Class> classes{};
    std::vector<Class> filteredClasses{};
    std::vector<Il2CppClass *> tracer{};
    std::vector<MethodInfo *> tracedMethods;

    static std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> objectMap;
    static std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> newObjectMap;
    static std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> savedSet;
    std::unordered_map<MethodInfo *, std::unordered_map<std::string, ParamValue>> paramMap{};
    std::unordered_map<MethodInfo *, CircularBuffer<std::pair<std::string, Il2CppObject *>>> callResults{};

    MethodList &buildMethodMap(Il2CppClass *klass);

    ClassMethodMap methodMap{};
    ClassesTab();

    Paths &getJsonPaths(Il2CppObject *object);

    void setJsonObject(Il2CppObject *object);

    Json &getJsonObject(Il2CppObject *object);

    void ImGuiObjectSelector(int id, Il2CppClass *klass, const char *prefix,
                             std::function<void(Il2CppObject *)> onSelect, bool canNew = false);

    void CallerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                    Il2CppObject *thiz = nullptr);

    bool isMethodHooked(MethodInfo *method);

    void PatcherView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                     Il2CppObject *thiz = nullptr);

    void HookerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                    Il2CppObject *thiz = nullptr);

    const MethodParamList &getCachedParams(MethodInfo *method);

    struct OriginalMethodBytes
    {
        std::vector<uint8_t> bytes;
        std::string text;
    };
    static std::unordered_map<MethodInfo *, OriginalMethodBytes> oMap;
    static PopUpSelector poper; // still a prototype!
    bool MethodViewer(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                      Il2CppObject *thiz = nullptr, bool includeInflated = false);

    static std::unordered_map<Il2CppClass *, bool> states;
    void ClassViewer(Il2CppClass *klass);

    std::string filter = "";
    // SWEEP fix round 2 (F1): persistent on-screen notes — a button that
    // fails must say so on screen, not only in logcat (T6/T8/T28).
    // UI state, NOT persisted to class_tabs.json.
    std::string callNote;         // T8: why the last Call did not run
    std::string patcherNote;      // T6: why a preset click did nothing
    std::string objectDumpStatus; // T28: result of the last "Dump to file"
    // T18: inline search column. Per-tab buffer (each tab has its own
    // filter); re-synced from `filter` whenever the field is not active,
    // so external filter changes (OpenNewTabFromClass) still show up.
    char filterInputBuf[256]{};
    // T22: favorites-first order shared by split AND no-split lists, so
    // the same class sits at the same position in both modes.
    std::vector<Class> OrderedFilteredClasses() const;
    int selectedImageIndex = -1;
    bool traceState = false;

    // Split layout (Tools tab): class list on the left, class detail on the
    // right. Active when the content region is >= 480 px (BUG 5, 30 Nov:
    // the old 700 px threshold never fired in portrait — a portrait
    // window is only ~640 px of content on a 720 px phone screen).
    // Ratio 42/58 below 700 px (portrait), 38/62 on wide windows.
    // Narrower windows fall back to the classic single-column list.
    // Toggleable from the tab header ("Split" checkbox) and the Options
    // panel; persisted in class_tabs.json as "splitLayout".
    Il2CppClass *selectedClass = nullptr;
    std::set<std::string> favorites;
    bool splitLayout = true;
    void DrawSplitLayout();
    // Split/no-split parity (WS8, 30 Nov): the open-method state and the
    // active method sub-tab live HERE, not in ImGui's per-path storage.
    // ImGui keys TreeNode/tab-bar state by the ID stack, and that stack
    // differs between the two modes (child "Child" + CollapsingHeader
    // vs child "ClassDetail" + PushID(klass)), so a method opened in
    // one mode would close — and its sub-tab reset to Caller — on every
    // toggle without this. MethodViewer drives the TreeNode from
    // openMethods via SetNextItemOpen and re-applies methodActiveTab
    // once after a toggle (restoreMethodTabs one-shot, set in Draw()).
    std::unordered_set<MethodInfo *> openMethods;
    std::unordered_map<MethodInfo *, int> methodActiveTab; // 0 Caller, 1 Patcher, 2 Tracer, 3 Opcode
    bool prevSplitLayout = true;
    bool splitJustEnabled = false; // one-shot: entering split selects the first visible class
    bool restoreMethodTabs = false; // one-shot: re-apply methodActiveTab after a split toggle
    bool IsFavorite(Il2CppClass *klass) const;
    void ToggleFavorite(Il2CppClass *klass);

    // List display options (REDESIGN §9.7) — settings for how the
    // class LIST looks, NOT patch settings. Applied in FilterClasses()
    // (where the list is built) and persisted in class_tabs.json.
    // Tool::Init() re-runs FilterClasses() for every tab after load,
    // so saved options take effect at startup.
    bool optionsSortAZ = false;        // sort the class list A-Z
    bool optionsFavoritesOnly = false; // show only starred classes
    bool optionsHideSystem = false;    // hide UnityEngine./System./... classes
    void DrawListOptionsPanel(); // popup content for the "Options" button in Draw()
    static bool IsSystemClass(Il2CppClass *klass);

    int maxProgress = 0;
    int progress = 0;
    void Draw(int index = -1, bool closeable = false);

    bool opened = true;
    bool currentlyOpened = false;
    bool setOpenedTab = false;
    void DrawTabMap();

    void ImGuiJson(Il2CppObject *object);

    void FilterClasses(const std::string &filter);
};

void to_json(nlohmann::ordered_json &j, const ClassesTab &p);
void from_json(const nlohmann::ordered_json &j, ClassesTab &p);
