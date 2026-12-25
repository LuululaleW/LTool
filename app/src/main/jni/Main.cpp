#include "Menu/SurfaceOverlay.h"
#include <atomic>
#include <optional>
#include "Includes/StartupLog.h"
#include <jni.h>     // for JNI_ERR, JNIEnv, jclass, JNINativeM...
#include <pthread.h> // for pthread_create
#include <thread>
#include <unistd.h>              // for sleep
#include "Il2cpp/Il2cpp.h"       // for EnsureAttached, Init
#include "Il2cpp/il2cpp-class.h" // for Il2CppImage, Il2CppObject
#include "Includes/Logger.h"     // for LOGD, LOGI
#include "Includes/Utils.h"      // for isGameLibLoaded, isLibraryLoaded
#include "Includes/obfuscate.h"  // for make_obfuscator, OBFUSCATE
#include "Menu/ImGui.h"
#include "Tool/Keyboard.h"
#include "Tool/Tool.h"
#include "Tool/NativeEngine.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "sstream"
#include <android/native_window_jni.h>
#include "Tool/Unity.h"
#include "Tool/ReferenceFeatures.h"
#include "Tool/WorkspaceUI.h"
#include "Tool/CrashLog.h"
#include "Tool/Core/Internal.h"
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sys/system_properties.h>

extern bool gSwitchToToolsTab;

void logcatJson(nlohmann::ordered_json &json)
{
    auto str = json.dump(4, '#');
    std::istringstream iss(str);
    std::string line;
    while (std::getline(iss, line))
    {
        usleep(100);
        LOGD("%s", line.c_str());
    }
}

template <typename T>
void ConfigSet(const char *key, T value);

Il2CppImage *g_Image = nullptr;
std::vector<MethodInfo *> g_Methods;
extern std::unordered_map<void *, HookerData> hookerMap;
extern std::mutex hookerMtx;
extern int maxLine;

extern ImVec2 initialScreenSize;

// config
bool collapsed = false;
bool fullScreen = false;
bool resetWindow = false;
constexpr int kDefaultScale = 2; // Small
int selectedScale = kDefaultScale;
int selectedTheme = 0;

bool doChangeScale = false;
bool doChangeTheme = false;


constexpr std::array<const char *, 7> possibleScale = {
    "Smallest", "Smaller", "Small", "Default", "Large", "Larger", "Largest",
};
constexpr std::array<float, 7> scaleFactors = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};

constexpr std::array<const char *, 7> possibleThemes = {
    "Apple Dark", "Apple Light", "Blue (WebUI)", "Purple (v721)", "Dark", "Light", "Classic",
};

ImGuiStyle initialStyle;

const char *title = OBFUSCATE("###LibToolMain");


static bool toolInitialized = false;
static std::atomic<bool> il2cppRetryPending{false};
static std::string initializationError = "Waiting for engine initialization";

void on_init();

void draw_thread()
{
    const bool il2cppReady = Il2cpp::IsDumperReady();
    // Keep the overlay visible when a worker briefly holds the IL2CPP runtime gate.
    std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex(), std::try_to_lock);
    const bool hasRuntimeGate = il2cppReady ? runtimeLock.owns_lock() : true;
    std::optional<Il2cpp::RuntimeThreadLease> runtimeThread;
    if (hasRuntimeGate)
    {
        if (!toolInitialized && il2cppRetryPending.load(std::memory_order_acquire))
        {
            static auto nextRetryAt = std::chrono::steady_clock::time_point{};
            auto now = std::chrono::steady_clock::now();
            if (now >= nextRetryAt)
            {
                nextRetryAt = now + std::chrono::milliseconds(500);
                on_init();
            }
        }
        if (il2cppReady)
        {
            runtimeThread.emplace();
            if (toolInitialized && !*runtimeThread) return;
            if (toolInitialized) Tool::PollImages();
            ClassesTab::PollObjectScans();
        }
        ReferenceUI::Poll();
        CrashLog::ReArm();
        if (il2cppReady && !SurfaceOverlayActive()) Unity::PollMouseWheel();
    }
    else
    {
        CrashLog::ReArm();
    }
    if (toolInitialized) {
        if (hasRuntimeGate) {
            Tool::PumpUiActions();
            Keyboard::Update();
        }
        // Always draw ESP overlay every frame (menu open, collapsed, hidden, or during scans) with zero IL2CPP calls.
        ReferenceUI::DrawEspOverlay();
        if (ReferenceUI::showToggler) {
            const bool invis = ReferenceUI::transparentToggler;
            ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowBgAlpha(0.f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {14.f, 9.f});
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, invis ? 0.f : 1.f);
            ImGui::PushStyleColor(ImGuiCol_Button, invis ? ImVec4(0, 0, 0, 0) : WorkspaceUI::Colors().childBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, invis ? ImVec4(0, 0, 0, 0) : WorkspaceUI::Colors().frameHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, invis ? ImVec4(0, 0, 0, 0) : WorkspaceUI::Colors().prominentBtn);
            ImGui::PushStyleColor(ImGuiCol_Text, invis ? ImVec4(0, 0, 0, 0) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::Begin("##LibToolToggler", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground);
            const char *btnLabel = ReferenceUI::menuOpen ? "   LT · Hide" : "   LT · Open";
            if (ImGui::Button(btnLabel)) ReferenceUI::menuOpen = !ReferenceUI::menuOpen;
            if (!invis) {
                ImVec2 bMin = ImGui::GetItemRectMin();
                ImVec2 bMax = ImGui::GetItemRectMax();
                float dotR = std::max(3.5f, ImGui::GetFontSize() * .20f);
                ImVec4 dotCol = ReferenceUI::menuOpen ? WorkspaceUI::Colors().ok : WorkspaceUI::Colors().brand;
                ImGui::GetWindowDrawList()->AddCircleFilled({bMin.x + 13.f, (bMin.y + bMax.y) * .5f},
                                                            dotR, ImGui::GetColorU32(dotCol), 12);
            }
            ImGui::End();
            ImGui::PopStyleColor(4);
            ImGui::PopStyleVar(5);
        }
        if (!ReferenceUI::hideFps) {
            char fps[48]; snprintf(fps, sizeof(fps), "LibTool %.0f FPS", ImGui::GetIO().Framerate);
            ImGui::GetForegroundDrawList()->AddText({12, ImGui::GetIO().DisplaySize.y - ImGui::GetFontSize() - 12},
                                                    ImGui::GetColorU32(WorkspaceUI::Colors().brand), fps);
        }
        if (!ReferenceUI::menuOpen) {
            if (hasRuntimeGate) ReferenceUI::DrawOverlayTick();
            Tool::DrawNotifications();
            return;
        }
    }
    if (!toolInitialized) {
        auto disp = ImGui::GetIO().DisplaySize;
        float w = std::min(420.f, std::max(260.f, disp.x * .72f));
        ImGui::SetNextWindowPos({(disp.x - w) * .5f, disp.y * .22f}, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize({w, 0.f}, ImGuiCond_FirstUseEver);
        ImGui::Begin("LibTool Classic###LibToolStartup", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
        WorkspaceUI::StatusChip("Initializing", WorkspaceUI::ChipTone::Warn);
        ImGui::Spacing();
        ImGui::TextWrapped("%s", initializationError.c_str());
        ImGui::End();
        return;
    }
    static ImVec2 lastSize = ImVec2(0, 0);
    static ImVec2 lastPos = ImVec2(0, 0);

    int i = 0;
    auto drawList = ImGui::GetBackgroundDrawList();

    for (auto &v : HookerData::visited)
    {
        if (v.name.empty())
            continue;
        char label[256]{0};
        sprintf(label, "%s", v.name.c_str());
        if (v.hitCount > 0)
        {
            sprintf(label, "%s (%dx)", label, v.hitCount);
        }
        auto labelSize = ImGui::CalcTextSize(label);
        ImVec2 labellPos{20, 150 + (labelSize.y * i)};

        auto dt = ImGui::GetIO().DeltaTime;
        constexpr ImVec4 GREEN = {0.f, 1.f, 0.f, 1.f};
        ImColor color = ImColor(1.f, 1.f, 1.f, 1.f);
        if (v.time > 0.f)
        {
            v.time -= dt;
            auto t = v.time;
            color = ImColor(ImLerp(color.Value.x, GREEN.x, t), ImLerp(color.Value.y, GREEN.y, t),
                            ImLerp(color.Value.z, GREEN.z, t), 1.f);
        }
        v.goneTime -= dt;
        if (v.goneTime > 0.f && v.goneTime <= 1.f)
        {
            auto t = v.goneTime;
            color.Value.w = ImLerp(0.f, color.Value.w, t);
        }
        if (v.goneTime <= 0.f)
        {
            v.name = "";
        }

        drawList->AddRectFilled(labellPos, {labellPos.x + labelSize.x, labellPos.y + labelSize.y},
                                IM_COL32(0, 0, 0, 100));
        drawList->AddText(labellPos, color, label);
        i++;
    }
    auto screen = ImGui::GetIO().DisplaySize;
    static bool resizableWindow = false;
    ImVec2 windowPos = {screen.x * .04f, screen.y * .06f};
    ImVec2 windowSize = {screen.x * .92f, screen.y * .88f};
    if (auto *previous = ImGui::FindWindowByName(title)) {
        windowPos = previous->Pos;
        if (!collapsed) windowSize = previous->SizeFull;
    }
    if (resetWindow && !fullScreen && lastSize.x > 0 && lastSize.y > 0) {
        windowPos = lastPos; windowSize = lastSize;
    }
    // Rotation, font scale and mode changes must never strand the title off-screen.
    if (fullScreen) { windowPos = {0, 0}; windowSize = screen; }
    else WorkspaceUI::FitWindow(screen, windowPos, windowSize);
    resetWindow = false;
    ImVec2 targetSize = collapsed ? ImVec2(windowSize.x, ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 1.4f) : windowSize;
    ImGui::SetNextWindowPos(windowPos);
    ImGui::SetNextWindowSize(targetSize);
    if (!collapsed) ImGui::SetNextWindowSizeConstraints({std::min(screen.x, 480.f), std::min(screen.y, 320.f)}, screen);
    auto windowFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                       ImGuiWindowFlags_NoMove;
    if (!resizableWindow || fullScreen || collapsed) windowFlags |= ImGuiWindowFlags_NoResize;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    bool openWin = ImGui::Begin(title, nullptr, windowFlags);
    ImGui::PopStyleVar();
    if (!openWin) { ImGui::End(); return; }

    // #titlebar matching index.html (collapse button, title, version chip, workspace label, #winmode)
    {
        float barH = ImGui::GetFrameHeight() + 14.f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBgActive));
        ImGui::BeginChild("##LibToolTitleBar", {0, barH}, ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleColor();
        ImGui::SetCursorPos({12.f, (barH - ImGui::GetFrameHeight()) * .5f});
        float btnSide = ImGui::GetFrameHeight();
        if (ImGui::Button("##CollapseBtn", {btnSide, btnSide})) {
            collapsed = !collapsed;
            if (!collapsed && lastSize.x > 0 && lastSize.y > 0) resetWindow = true;
            else if (collapsed) { lastSize = windowSize; lastPos = windowPos; }
        }
        {
            ImVec2 bMin = ImGui::GetItemRectMin();
            ImVec2 bMax = ImGui::GetItemRectMax();
            ImVec2 c{(bMin.x + bMax.x) * .5f, (bMin.y + bMax.y) * .5f};
            float d = btnSide * .18f;
            ImU32 chevCol = ImGui::GetColorU32(ImGui::GetStyleColorVec4(ImGuiCol_Text));
            auto *dl = ImGui::GetWindowDrawList();
            if (collapsed) {
                dl->AddLine({c.x - d * .6f, c.y - d}, {c.x + d * .6f, c.y}, chevCol, 1.8f);
                dl->AddLine({c.x + d * .6f, c.y}, {c.x - d * .6f, c.y + d}, chevCol, 1.8f);
            } else {
                dl->AddLine({c.x - d, c.y - d * .5f}, {c.x, c.y + d * .6f}, chevCol, 1.8f);
                dl->AddLine({c.x, c.y + d * .6f}, {c.x + d, c.y - d * .5f}, chevCol, 1.8f);
            }
        }
        ImGui::SameLine(0, 10.f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("LibTool");
        ImGui::SameLine(0, 8.f);
        WorkspaceUI::StatusChip("1.0.0", WorkspaceUI::ChipTone::Neutral);
        ImGui::SameLine(0, 6.f);
        const char *engineChip = il2cppReady
            ? (hasRuntimeGate ? "IL2CPP" : "Scanning")
            : NativeEngine::EngineShortName();
        WorkspaceUI::StatusChip(engineChip,
                                (!il2cppReady || hasRuntimeGate) ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Warn);

        const char *workspaceTxt = il2cppReady ? "Unity workspace" : NativeEngine::WorkspaceLabel();
        float rightW = ImGui::CalcTextSize(workspaceTxt).x + ImGui::GetFontSize() * 7.8f + 36.f;
        WorkspaceUI::NextControl(rightW);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(WorkspaceUI::Colors().dim, "%s", workspaceTxt);
        ImGui::SameLine(0, 10.f);
        if (ImGui::Button(fullScreen ? "Fullscreen" : resizableWindow ? "Resizable" : "Fixed")) {
            if (fullScreen) { fullScreen = false; resizableWindow = false; resetWindow = true; }
            else if (resizableWindow) { lastSize = ImGui::GetWindowSize(); lastPos = ImGui::GetWindowPos(); fullScreen = true; resetWindow = true; }
            else resizableWindow = true;
        }
        ImGui::SetItemTooltip("Window mode: Fixed / Resizable / Fullscreen");
        {
            ImVec2 wPos = ImGui::GetWindowPos();
            ImVec2 wSz = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddLine({wPos.x, wPos.y + wSz.y - 1.f},
                                                {wPos.x + wSz.x, wPos.y + wSz.y - 1.f},
                                                ImGui::GetColorU32(WorkspaceUI::Colors().border), 1.f);
        }
        static bool draggingTitleBar = false;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            draggingTitleBar = false;
        if (!fullScreen) {
            if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                draggingTitleBar = true;
            if (draggingTitleBar && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f)) {
                ImVec2 nextPos = {windowPos.x + ImGui::GetIO().MouseDelta.x, windowPos.y + ImGui::GetIO().MouseDelta.y};
                WorkspaceUI::FitWindow(screen, nextPos, targetSize);
                ImGui::SetWindowPos(title, nextPos);
                windowPos = nextPos;
            }
        }
        ImGui::EndChild();
    }
    if (collapsed) {
        if (hasRuntimeGate) ReferenceUI::DrawOverlayTick();
        ImGui::End();
        Tool::DrawNotifications();
        return;
    }

    if (!hasRuntimeGate) {
        ImGui::SetCursorPos({14.f, ImGui::GetCursorPosY() + 12.f});
        WorkspaceUI::BeginCard("RuntimeGateBusyCard", {ImGui::GetContentRegionAvail().x - 14.f, ImGui::GetContentRegionAvail().y - 14.f});
        WorkspaceUI::Heading("FINDING OBJECTS", "Scanning active managed instances...");
        ImGui::Spacing();
        ImGui::TextWrapped("Liveness traversal is capturing heap objects. The interface remains open and will resume immediately when finished.");
        WorkspaceUI::EndCard();
        ImGui::End();
        return;
    }

    ImGui::SetCursorPos({14.f, ImGui::GetCursorPosY() + 4.f});
    ImGui::BeginChild("WorkspaceShell", {ImGui::GetContentRegionAvail().x - 14.f, ImGui::GetContentRegionAvail().y - 10.f},
                      ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::BeginChild("WorkspacePages", {0, -ImGui::GetTextLineHeightWithSpacing() - 4.f}, ImGuiChildFlags_None);
#ifdef __DEBUG__
    static bool showDemoWindow = false;
#endif
    static bool changeToToolsTab = false;
    if (gSwitchToToolsTab) { changeToToolsTab = true; gSwitchToToolsTab = false; }
    if (ImGui::BeginTabBar("mainTabber", ImGuiTabBarFlags_FittingPolicyScroll))
    {
        if (WorkspaceUI::BeginNavTab(ReferenceUI::Label("Tools", "Công cụ"), WorkspaceUI::Icon::Tools, changeToToolsTab ? ImGuiTabItemFlags_SetSelected : 0))
        {
            changeToToolsTab = false;
            Tool::Draw();
            ImGui::EndTabItem();
        }

        if (ReferenceUI::showScripting && WorkspaceUI::BeginNavTab(ReferenceUI::Label("Scripting", "Script"), WorkspaceUI::Icon::Script)) {
            ReferenceUI::DrawScripting(); ImGui::EndTabItem();
        }
        if (ReferenceUI::showExplorer && WorkspaceUI::BeginNavTab(ReferenceUI::Label("Explorer", "Khám phá"), WorkspaceUI::Icon::Explorer)) {
            ReferenceUI::DrawExplorer(); ImGui::EndTabItem();
        }
        if (ReferenceUI::showPatches && WorkspaceUI::BeginNavTab(ReferenceUI::Label("Patches", "Bản vá"), WorkspaceUI::Icon::Patches)) {
            ReferenceUI::DrawPatches(); ImGui::EndTabItem();
        }
        if (ReferenceUI::showTrace && WorkspaceUI::BeginNavTab(ReferenceUI::Label("Tracer", "Theo dõi"), WorkspaceUI::Icon::Trace)) {
            ReferenceUI::DrawTrace();
            ImGui::EndTabItem();
        }
        if (ReferenceUI::showDumper && WorkspaceUI::BeginNavTab("Dumper", WorkspaceUI::Icon::Dumper))
        {
            Tool::Dumper();
            ImGui::EndTabItem();
        }
        if (WorkspaceUI::BeginNavTab(ReferenceUI::Label("Settings", "Cài đặt"), WorkspaceUI::Icon::Settings))
        {
            ImGui::BeginChild("SettingsGridScroll", {0, 0}, ImGuiChildFlags_None);
            bool twoCol = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
            auto drawDisplayCard = [&] {
                WorkspaceUI::BeginCard("SettingsDisplay", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
                WorkspaceUI::Heading(ReferenceUI::Label("DISPLAY", "HIỂN THỊ"));
                if (ImGui::BeginTable("DisplayFields", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 5.f);
                ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch);
                auto controlRow = [](const char *label) {
                    ImGui::TableNextRow(); ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding(); ImGui::TextWrapped("%s", label);
                    ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1);
                };
                controlRow("Scale");
                if (ImGui::Combo("##Scale", &selectedScale, possibleScale.data(), possibleScale.size())) {
                    ConfigSet("selectedScale", selectedScale); doChangeScale = true;
                }
                controlRow("Style");
                if (ImGui::Combo("##Style", &selectedTheme, possibleThemes.data(), possibleThemes.size())) {
                    ConfigSet("selectedTheme", selectedTheme); doChangeTheme = true;
                }
                controlRow("Language");
                if (ImGui::Combo("##Language", &ReferenceUI::language, "English\0Tiếng Việt\0")) {
                    ConfigSet("language", ReferenceUI::language);
                }
                ImGui::EndTable();
                }
                if (WorkspaceUI::ToggleSwitch("swToggler", "Show Menu Toggler", &ReferenceUI::showToggler))
                    ConfigSet("showToggler", ReferenceUI::showToggler);
                if (WorkspaceUI::ToggleSwitch("swTranspToggler",
                                              ReferenceUI::Label("Transparent Menu Toggler", "Nút toggle trong suốt"),
                                              &ReferenceUI::transparentToggler, !ReferenceUI::showToggler))
                    ConfigSet("transparentToggler", ReferenceUI::transparentToggler);
                if (ReferenceUI::transparentToggler && ReferenceUI::showToggler) {
                    ImGui::TextDisabled("Transparent toggler stays clickable at its corner position.");
                }
                bool passthrough = ReferenceUI::passthrough.load();
                if (WorkspaceUI::ToggleSwitch("swPass", "Touch passthrough", &passthrough)) {
                    ReferenceUI::passthrough = passthrough;
                    ConfigSet("passthrough", passthrough);
                }
                if (WorkspaceUI::ToggleSwitch("swHideFps", "Hide FPS Counter", &ReferenceUI::hideFps))
                    ConfigSet("hideFps", ReferenceUI::hideFps);
                if (WorkspaceUI::ToggleSwitch("swIncContrast",
                                              ReferenceUI::Label("Increase Contrast", "Tăng độ tương phản"),
                                              &ReferenceUI::increaseContrast)) {
                    ConfigSet("increaseContrast", ReferenceUI::increaseContrast);
                    doChangeTheme = true;
                }
                if (WorkspaceUI::ToggleSwitch("swReduceTransp",
                                              ReferenceUI::Label("Reduce Transparency", "Giảm độ trong suốt"),
                                              &ReferenceUI::reduceTransparency)) {
                    ConfigSet("reduceTransparency", ReferenceUI::reduceTransparency);
                    doChangeTheme = true;
                }
                int fps = ReferenceUI::maxFps.load();
                auto fpsLabel = WorkspaceUI::Field("Max overlay FPS");
                if (ImGui::SliderInt(fpsLabel.c_str(), &fps, 15, 120)) {
                    ReferenceUI::maxFps = fps;
                    ConfigSet("maxFps", fps);
                }
                ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                ImGui::TextWrapped("Limits the LibTool surface; does not change the game's frame limit.");
                ImGui::PopStyleColor();
                WorkspaceUI::EndCard();
            };

            auto drawTabsAndUnityCard = [&] {
                WorkspaceUI::BeginCard("SettingsTabsUnity", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
                WorkspaceUI::Heading("TABS", "Core tabs stay visible");
                if (ImGui::BeginTable("TabChips", 2, ImGuiTableFlags_SizingStretchSame)) {
                    auto chipCell = [&](const char *lbl, const char *key, bool *vis, bool locked) {
                        ImGui::TableNextColumn();
                        if (WorkspaceUI::ToggleChip(lbl, vis, locked) && key && vis) ConfigSet(key, *vis);
                    };
                    chipCell("Tools", nullptr, nullptr, true);
                    chipCell("Scripting", "showScripting", &ReferenceUI::showScripting, false);
                    chipCell("Explorer", "showExplorer", &ReferenceUI::showExplorer, false);
                    chipCell("Patches", "showPatches", &ReferenceUI::showPatches, false);
                    chipCell("Tracer", "showTrace", &ReferenceUI::showTrace, false);
                    chipCell("Dumper", "showDumper", &ReferenceUI::showDumper, false);
                    chipCell("Settings", nullptr, nullptr, true);
                    ImGui::EndTable();
                }
                WorkspaceUI::SectionLabel("UNITY / IL2CPP");
                if (WorkspaceUI::ToggleSwitch("swSafeInsp", "Safer Inspector (slower)", &ReferenceUI::saferInspector))
                    ConfigSet("saferInspector", ReferenceUI::saferInspector);
                if (WorkspaceUI::ToggleSwitch("swDisMain", "Disable main thread calls", &ReferenceUI::disableMainCalls))
                    ConfigSet("disableMainCalls", ReferenceUI::disableMainCalls);
                if (WorkspaceUI::ToggleSwitch("swProps", "Include Properties (Inspector)", &ReferenceUI::includeProperties)) {
                    Il2cpp::SetIncludeProperties(ReferenceUI::includeProperties);
                    ConfigSet("includeProperties", ReferenceUI::includeProperties);
                }
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.f);
                if (Keyboard::InputInt("Array Max Length", &ReferenceUI::arrayMaxLength, 1, 512, true)) {
                    Il2cpp::SetArrayMaxLength(ReferenceUI::arrayMaxLength);
                    ConfigSet("arrayMaxLength", ReferenceUI::arrayMaxLength);
                }
                static std::string testKbResult;
                if (ImGui::SmallButton("Test Keyboard")) {
                    Keyboard::Open("test", [](const std::string &t) { testKbResult = t; }, true);
                }
                if (!testKbResult.empty()) { ImGui::SameLine(); ImGui::TextDisabled("Last: %s", testKbResult.c_str()); }
                ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                ImGui::TextWrapped("Safer Inspector checks object headers; cannot guarantee a stale object is alive.");
                ImGui::PopStyleColor();
                WorkspaceUI::EndCard();
            };

            auto drawRenderCard = [&] {
                WorkspaceUI::BeginCard("SettingsRender", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
                WorkspaceUI::Heading("ADVANCED / RENDERING");
                ImGui::Text("Active backend:");
                ImGui::SameLine();
                WorkspaceUI::StatusChip(SurfaceOverlayActive() ? "Surface overlay" : "EGL hook", WorkspaceUI::ChipTone::Ok);
                static int backend = -1;
                if (backend < 0) backend = SurfaceOverlayActive() ? 0 : 1;
                ImGui::SetNextItemWidth(-1);
                ImGui::Combo("##BackendCombo", &backend, "Surface overlay (MuMu)\0EGL hook\0");
                ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                ImGui::TextWrapped("Surface overlay is recommended for MuMu. Changes apply when you reopen the game.");
                ImGui::PopStyleColor();
                WorkspaceUI::PushProminentButton();
                if (ImGui::Button("Save rendering backend", {-1, 0})) {
                    auto directory = Core::PrivateDirectory();
                    if (!directory.empty()) {
                        std::ofstream file(directory + "/render-backend", std::ios::trunc);
                        file << (backend == 1 ? "egl" : "surface");
                        file.close();
                        Tool::AddNotification("Rendering", file ? "Saved. Reopen the game to apply." : "Could not save rendering backend.", bool(file), 5);
                    } else Tool::AddNotification("Rendering", "Private storage unavailable.", false, 4);
                }
                WorkspaceUI::PopProminentButton();

                WorkspaceUI::SectionLabel("MODULE LOAD DELAY");
                {
                    char obsBuf[64];
                    if (ReferenceUI::loaderDelayObserved >= 0)
                        std::snprintf(obsBuf, sizeof(obsBuf), "This session waited %d s", ReferenceUI::loaderDelayObserved);
                    else
                        std::snprintf(obsBuf, sizeof(obsBuf), "Standalone load (0 s)");
                    WorkspaceUI::StatusChip(obsBuf, WorkspaceUI::ChipTone::Neutral);
                    if (ReferenceUI::startupDelayOverride >= 0)
                        ImGui::TextDisabled("App override active: %d s (next launch)", ReferenceUI::startupDelayOverride);
                    else
                        ImGui::TextDisabled("Using WebUI / module default (15 s unless changed).");

                    static int delayDraft = -1;
                    if (delayDraft < 0) {
                        delayDraft = (ReferenceUI::startupDelayOverride >= 0)
                            ? ReferenceUI::startupDelayOverride
                            : (ReferenceUI::loaderDelayObserved >= 0 ? ReferenceUI::loaderDelayObserved : 15);
                    }
                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.f);
                    Keyboard::InputInt("Delay (sec)##StartupDelay", &delayDraft, 0, 180, true);
                    delayDraft = std::clamp(delayDraft, 0, 180);
                    const int presets[] = {0, 5, 15, 30, 60};
                    for (int p : presets) {
                        if (p != 0) ImGui::SameLine(0, 6.f);
                        char pLbl[16];
                        std::snprintf(pLbl, sizeof(pLbl), "%ds##dlyPreset", p);
                        if (ImGui::SmallButton(pLbl)) delayDraft = p;
                    }
                    auto saveDelayOverride = [&](int sec) {
                        auto directory = Core::PrivateDirectory();
                        if (directory.empty()) {
                            Tool::AddNotification("Delay", "Private storage unavailable.", false, 4);
                            return;
                        }
                        std::string path = directory + "/startup-delay";
                        if (sec < 0) {
                            unlink(path.c_str());
                            ReferenceUI::startupDelayOverride = -1;
                            ConfigSet("startupDelaySec", -1);
                            delayDraft = (ReferenceUI::loaderDelayObserved >= 0 ? ReferenceUI::loaderDelayObserved : 15);
                            Tool::AddNotification("Delay", "Reset to WebUI / module default.", true, 4);
                        } else {
                            sec = std::clamp(sec, 0, 180);
                            std::ofstream file(path, std::ios::trunc);
                            file << sec << "\n";
                            file.close();
                            if (file) {
                                ReferenceUI::startupDelayOverride = sec;
                                ConfigSet("startupDelaySec", sec);
                                Tool::AddNotification("Delay", "Saved " + std::to_string(sec) + " s. Reopen game to apply.", true, 5);
                            } else {
                                Tool::AddNotification("Delay", "Could not save startup delay.", false, 4);
                            }
                        }
                    };
                    if (ImGui::Button("Save delay")) saveDelayOverride(delayDraft);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(ReferenceUI::startupDelayOverride < 0);
                    if (ImGui::Button("Use module default")) saveDelayOverride(-1);
                    ImGui::EndDisabled();
                    ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                    ImGui::TextWrapped("Waits after libil2cpp.so maps before attaching (0-180s). WebUI also sets global default delay.");
                    ImGui::PopStyleColor();
                }
                WorkspaceUI::EndCard();
            };

            auto drawAppDeviceCard = [&] {
                WorkspaceUI::BeginCard("SettingsDevice", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
                WorkspaceUI::Heading("APP / DEVICE");
                std::string packageName = Il2cpp::getPackageName();
                if (packageName.empty() || packageName == "unknown_package_name")
                    packageName = NativeEngine::PackageName();
                if (packageName.empty())
                    packageName = "unknown";
                static auto unityVersion = Il2cpp::getUnityVersion();
                static auto gameVersion = Il2cpp::getGameVersion();
                static std::string androidInfo = [] {
                    char rel[PROP_VALUE_MAX]{}, sdk[PROP_VALUE_MAX]{}, abi[PROP_VALUE_MAX]{};
                    __system_property_get("ro.build.version.release", rel);
                    __system_property_get("ro.build.version.sdk", sdk);
                    __system_property_get("ro.product.cpu.abi", abi);
                    return std::string("Android ") + (rel[0] ? rel : "?") + " (API " + (sdk[0] ? sdk : "?") + ") / " + (abi[0] ? abi : "arm64-v8a");
                }();
                if (ImGui::BeginTable("DeviceKV", 2, ImGuiTableFlags_BordersInnerH)) {
                    ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.5f);
                    ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
                    auto kv = [&](const char *k, const char *v) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::TextColored(WorkspaceUI::Colors().dim, "%s", k);
                        ImGui::TableNextColumn(); ImGui::TextWrapped("%s", v);
                    };
                    kv("Package", packageName.c_str());
                    kv("Engine", NativeEngine::EngineName());
                    if (!NativeEngine::EngineVersion().empty())
                        kv("Engine Ver", NativeEngine::EngineVersion().c_str());
                    if (!NativeEngine::PrimaryLibName().empty())
                        kv("Primary Lib", NativeEngine::PrimaryLibName().c_str());
                    if (Il2cpp::IsDumperReady()) {
                        kv("Game", gameVersion.c_str());
                        kv("Unity", unityVersion.c_str());
                    }
                    kv("Device", androidInfo.c_str());
                    kv("Payload", "ARM64 (1.0.0)");
                    if (Il2cpp::IsDumperReady()) {
                        char memBuf[128]{};
                        double usedMb = static_cast<double>(Il2cpp::GC::UsedHeapBytes()) / (1024.0 * 1024.0);
                        double totalMb = static_cast<double>(Il2cpp::GC::TotalHeapBytes()) / (1024.0 * 1024.0);
                        snprintf(memBuf, sizeof(memBuf), "%.1f / %.1f MB heap · %zu pinned",
                                 usedMb, totalMb, Il2cpp::GC::RetainedCount());
                        kv("Memory", memBuf);
                    }
                    ImGui::EndTable();
                }
                ImGui::Spacing();
                WorkspaceUI::PushProminentButton();
                if (ImGui::SmallButton("Free RAM / Clear Caches")) {
                    Tool::ClearStringsCache();
                    ReferenceUI::FreeMemoryCaches();
                    Tool::AddNotification("Memory", "Released cached scans, previews & GC handles.", true, 3.5f);
                }
                WorkspaceUI::PopProminentButton();
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, WorkspaceUI::Colors().dim);
                ImGui::TextWrapped("Clean classic LibTool with Multi-Engine support.");
                ImGui::PopStyleColor();
                WorkspaceUI::EndCard();
            };

            if (twoCol && ImGui::BeginTable("SettingsCardsGrid", 2, ImGuiTableFlags_None)) {
                ImGui::TableSetupColumn("L", ImGuiTableColumnFlags_WidthStretch, .5f);
                ImGui::TableSetupColumn("R", ImGuiTableColumnFlags_WidthStretch, .5f);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                drawDisplayCard();
                ImGui::Spacing();
                drawRenderCard();
                ImGui::TableNextColumn();
                drawTabsAndUnityCard();
                ImGui::Spacing();
                drawAppDeviceCard();
                ImGui::EndTable();
            } else {
                drawDisplayCard(); ImGui::Spacing();
                drawTabsAndUnityCard(); ImGui::Spacing();
                drawRenderCard(); ImGui::Spacing();
                drawAppDeviceCard();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        WorkspaceUI::UpdateNavInk("mainTabber");
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::TextDisabled("ARM64 / %s", SurfaceOverlayActive() ? "Surface overlay" : "EGL");
    if (!ReferenceUI::hideFps) {
        WorkspaceUI::NextControl(ImGui::GetFontSize() * 8);
        ImGui::TextColored(WorkspaceUI::Colors().brand, "%.0f FPS", ImGui::GetIO().Framerate);
    }
    ImGui::EndChild(); // WorkspaceShell
    static bool doCalculate = false;
    if (doCalculate)
    {
        doCalculate = false;
        Tool::CalculateSomething();
    }

    if (doChangeTheme)
    {
        doChangeTheme = false;
        ReferenceUI::ApplyBlueTheme(selectedTheme);
        initialStyle = ImGui::GetStyle();
        doChangeScale = true;
    }

    if (doChangeScale)
    {
        doChangeScale = false;
        static auto font = ImGui::GetFont();

        font->Scale = scaleFactors[selectedScale];
        auto style = initialStyle;
        style.ScaleAllSizes(font->Scale);
        ImGui::GetStyle() = style;
        doCalculate = true;
        if (fullScreen)
            resetWindow = true;
    }

#ifdef __DEBUG__
    if (showDemoWindow)
    {
        ImGui::ShowDemoWindow();
    }
#endif
    ReferenceUI::DrawOverlayTick();
    ImGui::End();
    if (resizableWindow && !fullScreen && !collapsed) {
        WorkspaceUI::DrawResizeGrip(windowPos, windowSize);
    }
    Tool::DrawNotifications();
}

static nlohmann::ordered_json gConf;

template <typename T>
void ConfigSet(const char *key, T value)
{
    LOGD(__FUNCTION__);
    gConf[key] = value;
    LOGD("ConfigWrite %s = %s", key, gConf[key].dump().c_str());
    Util::FileWriter fileWriter("tool_conf.json");
    fileWriter.write(gConf.dump(2).c_str());
}

template <typename T>
T ConfigGet(const char *key, T defaultValue)
{
    LOGD(__FUNCTION__);
    if (gConf.contains(key))
    {
        LOGD("ConfigGet %s = %s", key, gConf[key].dump().c_str());
        return gConf[key].get<T>();
    }
    else
    {
        ConfigSet(key, defaultValue);
    }
    return defaultValue;
}

void ConfigInit()
{
    Util::FileReader fileReader("tool_conf.json");
    if (fileReader.exists())
    {
        auto data = fileReader.read();
        try
        {
            gConf = nlohmann::json::parse(data);
            logcatJson(gConf);
        }
        catch (nlohmann::json::exception &e)
        {
            LOGE("ConfigInit error : %s", e.what());
            Util::FileWriter fileWriter("tool_conf.json");
            fileWriter.write("{}");
        }
    }
    else
    {
        Util::FileWriter fileWriter("tool_conf.json");
        fileWriter.write("{}");
    }
}

namespace {
int ParseDelayInt(const std::string &raw, int fallback)
{
    size_t i = 0;
    while (i < raw.size() && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    if (i >= raw.size() || !std::isdigit(static_cast<unsigned char>(raw[i]))) return fallback;
    int value = 0;
    while (i < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i]))) {
        value = std::min(180, value * 10 + (raw[i] - '0'));
        ++i;
    }
    return std::clamp(value, 0, 180);
}

int ReadAppStartupDelay()
{
    auto dir = Core::PrivateDirectory();
    if (dir.empty()) return -1;
    std::ifstream in(dir + "/startup-delay");
    if (!in) return -1;
    std::string content;
    std::getline(in, content);
    return ParseDelayInt(content, -1);
}
} // namespace

void on_init()
{
    if (toolInitialized)
        return;

    static bool startupWaitDone = false;
    if (!startupWaitDone)
    {
        startupWaitDone = true;
        STARTUP_LOG("LibTool Classic 1.0.0: initialization");
        // MuMu libnb keeps guest code in anonymous arenas: neither the maps
        // scan nor a host-trampolined dlopen NOLOAD sees the soname. The
        // loader sets LIBTOOL_LOADER_DELAYED after readiness + delay.
        const char *envDelay = std::getenv("LIBTOOL_LOADER_DELAYED");
        if (!envDelay) {
            for (int i = 0; i < 8 && !isLibraryLoaded(targetLibName); ++i)
                sleep(1);
            int appDelay = ReadAppStartupDelay();
            if (appDelay > 0) {
                STARTUP_LOG("Applying standalone startup delay: %d s", appDelay);
                sleep(static_cast<unsigned>(appDelay));
                ReferenceUI::loaderDelayObserved = appDelay;
            }
        } else {
            ReferenceUI::loaderDelayObserved = ParseDelayInt(envDelay, -1);
            if (const char *ovDelay = std::getenv("LIBTOOL_OVERLAY_DELAY")) {
                int parsedOv = ParseDelayInt(ovDelay, -1);
                if (parsedOv >= 0) ReferenceUI::loaderDelayObserved = parsedOv;
            }
        }
    }

    NativeEngine::Initialize();
    const char *envEngine = std::getenv("LIBTOOL_LOADER_ENGINE");
    const bool wantIl2cpp = NativeEngine::IsIl2cpp() ||
                            (envEngine && std::strcmp(envEngine, "il2cpp") == 0) ||
                            isLibraryLoaded(targetLibName);

    std::vector<Il2CppImage *> images;
    if (wantIl2cpp) {
        STARTUP_LOG("Resolving IL2CPP APIs");
        std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex());
        if (!Il2cpp::IsDumperReady()) Il2cpp::Init();
        if (Il2cpp::IsDumperReady()) {
            Il2cpp::RuntimeThreadLease runtimeThread;
            if (!runtimeThread) {
                initializationError = "Waiting for IL2CPP runtime readiness...";
                il2cppRetryPending.store(true, std::memory_order_release);
                STARTUP_LOG("%s", initializationError.c_str());
                return;
            }

            STARTUP_LOG("Selecting initial assembly");
            images = Il2cpp::GetImages(true);
            auto assembly = Il2cpp::GetAssembly("Assembly-CSharp");
            g_Image = (assembly && assembly->getImage()) ? assembly->getImage()
                                                         : (images.empty() ? nullptr : images.front());
            if (!g_Image) {
                initializationError = "Waiting for IL2CPP assembly images...";
                il2cppRetryPending.store(true, std::memory_order_release);
                STARTUP_LOG("%s", initializationError.c_str());
                return;
            }
        } else if (envEngine && std::strcmp(envEngine, "il2cpp") == 0) {
            initializationError = "Waiting for IL2CPP library initialization...";
            il2cppRetryPending.store(true, std::memory_order_release);
            STARTUP_LOG("%s", initializationError.c_str());
            return;
        }
    } else {
        STARTUP_LOG("Initialized non-IL2CPP engine mode: %s (%s)",
                    NativeEngine::EngineName(), NativeEngine::PrimaryLibName().c_str());
    }

    STARTUP_LOG("Initializing keyboard");
    Keyboard::Init();

    initialStyle = ImGui::GetStyle();
    ConfigInit();
    selectedScale = ConfigGet<int>("selectedScale", kDefaultScale);
    if (selectedScale < 0 || selectedScale >= scaleFactors.size())
    {
        selectedScale = kDefaultScale;
        ConfigSet("selectedScale", selectedScale);
    }
    selectedTheme = ConfigGet<int>("selectedTheme", selectedTheme);
    if (selectedTheme < 0 || selectedTheme >= possibleThemes.size())
    {
        selectedTheme = 0;
        ConfigSet("selectedTheme", selectedTheme);
    }
    ReferenceUI::increaseContrast = ConfigGet<bool>("increaseContrast", false);
    ReferenceUI::reduceTransparency = ConfigGet<bool>("reduceTransparency", false);
    ReferenceUI::ApplyBlueTheme(selectedTheme);
    initialStyle = ImGui::GetStyle();
    ReferenceUI::language = std::clamp(ConfigGet<int>("language", 0), 0, 1);
    ReferenceUI::showToggler = ConfigGet<bool>("showToggler", true);
    ReferenceUI::transparentToggler = ConfigGet<bool>("transparentToggler", false);
    ReferenceUI::hideFps = ConfigGet<bool>("hideFps", true);
    ReferenceUI::passthrough = ConfigGet<bool>("passthrough", true);
    ReferenceUI::maxFps = std::clamp(ConfigGet<int>("maxFps", 60), 15, 120);
    {
        int fileOverride = ReadAppStartupDelay();
        int confDelay = (gConf.contains("startupDelaySec") && gConf["startupDelaySec"].is_number_integer())
            ? gConf["startupDelaySec"].get<int>()
            : -1;
        if (fileOverride >= 0) {
            ReferenceUI::startupDelayOverride = fileOverride;
        } else if (confDelay >= 0) {
            confDelay = std::clamp(confDelay, 0, 180);
            ReferenceUI::startupDelayOverride = confDelay;
            auto dir = Core::PrivateDirectory();
            if (!dir.empty()) {
                std::ofstream out(dir + "/startup-delay", std::ios::trunc);
                if (out) out << confDelay << "\n";
            }
        } else {
            ReferenceUI::startupDelayOverride = -1;
        }
    }
    ReferenceUI::saferInspector = ConfigGet<bool>("saferInspector", true);
    ReferenceUI::disableMainCalls = ConfigGet<bool>("disableMainCalls", false);
    ReferenceUI::includeProperties = ConfigGet<bool>("includeProperties", false);
    Il2cpp::SetIncludeProperties(ReferenceUI::includeProperties);
    ReferenceUI::arrayMaxLength = std::clamp(ConfigGet<int>("arrayMaxLength", 16), 1, 512);
    Il2cpp::SetArrayMaxLength(ReferenceUI::arrayMaxLength);
    const bool isIl2cppMode = Il2cpp::IsDumperReady();
    ReferenceUI::showScripting = ConfigGet<bool>("showScripting", true);
    ReferenceUI::showExplorer = ConfigGet<bool>("showExplorer", true);
    ReferenceUI::showPatches = ConfigGet<bool>("showPatches", true);
    ReferenceUI::showTrace = ConfigGet<bool>("showTrace", true);
    ReferenceUI::showDumper = ConfigGet<bool>("showDumper", true);
    doChangeTheme = false;
    doChangeScale = true;

    LOGD("HOOKING...");

#ifndef LIB_INPUT
    if (isIl2cppMode && !SurfaceOverlayActive()) {
        STARTUP_LOG("Installing Unity input hooks");
        Unity::HookInput();
    }
#endif

    STARTUP_LOG("Initializing tools with %zu images", images.size());
    Tool::Init(g_Image, images);
    if (!g_Methods.empty()) { LOGPTR(g_Methods.front()->methodPointer); LOGPTR(g_Methods.back()->methodPointer); }
    if (ImGui::GetCurrentContext()) {
        static std::string iniPath;
        auto privDir = Core::PrivateDirectory();
        if (!privDir.empty()) {
            iniPath = privDir + "/imgui.ini";
            ImGui::GetIO().IniFilename = iniPath.c_str();
            ImGui::LoadIniSettingsFromDisk(iniPath.c_str());
        }
    }
    CrashLog::Install();
    il2cppRetryPending.store(false, std::memory_order_release);
    toolInitialized = true;
    if (isIl2cppMode) Tool::ApplyPersistentStringOverridesAsync();
    STARTUP_LOG("Menu initialization complete");
    LOGD("HOOKED!");
}

// we will run our hacks in a new thread so our while loop doesn't block process main thread
bool useJava = false;
static std::atomic<JavaVM *> startupVM{nullptr};
void *hack_thread(void *)
{
    STARTUP_LOG("Native startup worker entered");
    logger::Clear();

    LOGI("pthread created");
    NativeEngine::InstallEarlyGodotCompat();

    if (const char *ovDelayEnv = std::getenv("LIBTOOL_OVERLAY_DELAY")) {
        int ovSec = ParseDelayInt(ovDelayEnv, 0);
        if (ovSec > 0) {
            STARTUP_LOG("Deferring overlay install by %d s for non-IL2CPP game startup", ovSec);
            sleep(static_cast<unsigned>(ovSec));
        }
    }

    JavaVM *vm = nullptr;
    for (unsigned i = 0; i < 500 && !vm; ++i) {
        vm = startupVM.load(std::memory_order_acquire);
        if (!vm) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!useJava && vm) {
        JNIEnv *env = nullptr;
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            initModMenu((void *)draw_thread, (void *)on_init, true);
            bool installed = SurfaceOverlay::Install(env);
            vm->DetachCurrentThread();
            if (installed) return nullptr;
            STARTUP_LOG("Surface overlay not selected or unavailable; using EGL hook");
        }
    }
    if (!useJava) initModMenu((void *)draw_thread, (void *)on_init);
    return nullptr;
}

extern int glWidth;
extern int glHeight;
extern "C"
{
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onDrawFrame(JNIEnv *env, jclass clazz)
    {
        internalDrawMenu(glWidth, glHeight);
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceChanged(JNIEnv *env, jclass clazz, jint width,
                                                                                 jint height)
    {
        LOGD(__FUNCTION__);
        static bool once = true;
        if (once)
        {
            // once = false;
            glWidth = width;
            glHeight = height;
            initialScreenSize = ImVec2((float)width, (float)height);
            LOGD("glWidth = %d, glHeight = %d", glWidth, glHeight);
        }
        setupMenu();
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceCreate(JNIEnv *env, jclass clazz)
    {
        LOGD(__FUNCTION__);
        initModMenu((void *)draw_thread, (void *)on_init, useJava);
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onTouchEvent(JNIEnv *env, jclass clazz, jint action,
                                                                              jfloat x, jint x_orig, jfloat y,
                                                                              jint y_orig)
    {
        handleInputEvent(action, x, y);
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceCreated(JNIEnv *env, jclass clazz, jobject surface)
    {
        if (surface) {
            ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
            setNativeWindow(window);
        } else {
            setNativeWindow(nullptr);
        }
    }

    JNIEXPORT jstring JNICALL Java_imgui_il2cpp_tool_NativeMethods_getWindowRect(JNIEnv *env, jclass clazz)
    {
        return env->NewStringUTF(Tool::GetWindowRect().c_str());
    }
}
__attribute__((constructor)) void lib_main()
{
    // Create a new thread so it does not block the main thread, means the game would not freeze
    pthread_t ptid;
    if (pthread_create(&ptid, nullptr, hack_thread, nullptr) == 0) pthread_detach(ptid);
}

JavaVM *g_vm = nullptr;
JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, [[maybe_unused]] void *reserved)
{
    STARTUP_LOG("JNI_OnLoad entered");
    g_vm = vm;
    JNIEnv *env;
    vm->GetEnv((void **)&env, JNI_VERSION_1_6);
    if (env->FindClass("imgui/il2cpp/tool/NativeMethods") == nullptr)
    {
        LOGE("Could not find class imgui/il2cpp/tool/NativeMethods");
        env->ExceptionClear();
    }
    else
    {
        useJava = true;
    }

    startupVM.store(vm, std::memory_order_release);
    return JNI_VERSION_1_6;
}
