#include "Tool.h"
#include "NativeEngine.h"
#include "Tool/Core/Internal.h"
#include "Tool/Core/Native.h"
#include "ReferenceFeatures.h"
#include "WorkspaceUI.h"
#include "Includes/obfuscate.h"
#include "Includes/StartupLog.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-tabledefs.h"
#include "Tool/Frida.h"
#include "Tool/Keyboard.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include <dirent.h>
#include <future>
#include <set>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <fstream>
#include <sys/stat.h>
#include <unordered_set>

#include "KittyMemory/MemoryPatch.h"
#include "Patcher.h"

extern ImVec2 initialScreenSize;
extern std::unordered_map<void *, HookerData> hookerMap;
extern std::mutex hookerMtx;
extern std::vector<MethodInfo *> g_Methods;
extern Il2CppImage *g_Image;
extern bool collapsed;
extern int32_t (*il2cpp_string_length)(Il2CppString *);
bool gSwitchToToolsTab = false;

std::vector<Il2CppImage *> g_Images;

CircularBuffer<HookerTrace> HookerData::visited{50};
std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> HookerData::collectSet{};

namespace Tool
{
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

    std::vector<Il2CppClass *> tracer;

    std::vector<ClassesTab> classesTabs;
    struct PendingTabOpen
    {
        Il2CppClass *klass = nullptr;
        uint64_t returnTabUid = 0;
        Il2CppObject *returnObject = nullptr;
        std::string returnLabel;
    };
    std::vector<PendingTabOpen> pendingTabOpens;

    ClassesTab *FindTabByUid(uint64_t uid)
    {
        if (uid == 0)
            return nullptr;
        for (auto &tab : classesTabs)
        {
            if (tab.tabUid == uid)
                return &tab;
        }
        return nullptr;
    }

    void QueueOpenTabFromClass(Il2CppClass *klass, uint64_t returnTabUid, Il2CppObject *returnObject,
                               const std::string &returnLabel)
    {
        if (!klass)
            return;
        pendingTabOpens.push_back({klass, returnTabUid, returnObject, returnLabel});
    }

    namespace
    {
    struct UiJob
    {
        std::function<void()> run;
        std::mutex mtx;
        std::condition_variable cv;
        bool done = false;
        bool abandoned = false;
    };
    std::mutex uiJobsMtx;
    std::vector<std::shared_ptr<UiJob>> uiJobs;
    } // namespace

    bool RunUiAction(const std::function<void()> &action, int timeoutMs)
    {
        auto job = std::make_shared<UiJob>();
        job->run = action;
        {
            std::lock_guard<std::mutex> lock(uiJobsMtx);
            if (uiJobs.size() >= 32)
                return false;
            uiJobs.push_back(job);
        }
        std::unique_lock<std::mutex> lock(job->mtx);
        if (!job->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return job->done; }))
        {
            job->abandoned = true;
            return false;
        }
        return true;
    }

    void PumpUiActions()
    {
        std::vector<std::shared_ptr<UiJob>> jobs;
        {
            std::lock_guard<std::mutex> lock(uiJobsMtx);
            jobs.swap(uiJobs);
        }
        for (auto &job : jobs)
        {
            std::lock_guard<std::mutex> lock(job->mtx);
            if (!job->abandoned && job->run)
            {
                try
                {
                    job->run();
                }
                catch (...)
                {
                }
            }
            job->done = true;
            job->cv.notify_all();
        }
    }

    nlohmann::json GetTabs()
    {
        nlohmann::json tabs = nlohmann::json::array();
        for (const auto &tab : classesTabs)
        {
            nlohmann::json objectTabs = nlohmann::json::array();
            for (const auto &entry : tab.tabMap)
            {
                auto *klass = entry.first ? Il2cpp::GetObjectClass(entry.first) : nullptr;
                objectTabs.push_back({{"class", klass ? Core::Native::Name(klass) : ""},
                                      {"inspected", entry.second}});
            }
            nlohmann::json multi = nlohmann::json::array();
            for (const auto &view : tab.multiObjectTabs)
                multi.push_back({{"class", Core::Native::Name(view.first)},
                                 {"open", view.second.open},
                                 {"objects", view.second.objects.size()},
                                 {"filter", view.second.filter}});
            tabs.push_back(
                {{"tab_uid", tab.tabUid},
                 {"class", tab.selectedClass ? Core::Native::Name(tab.selectedClass) : ""},
                 {"image", tab.selectedImage ? Il2cpp::GetImageName(tab.selectedImage) : ""},
                 {"filter", tab.filter},
                 {"method_filter", tab.methodFilter},
                 {"object_field_filter", tab.objFieldFilter},
                 {"object_method_filter", tab.objMethodFilter},
                 {"image_filter", std::string(tab.imageFilter.InputBuf)},
                 {"opened", tab.opened},
                 {"object_tabs", objectTabs},
                 {"multi_object_tabs", multi}});
        }
        return tabs;
    }

    struct Notification
    {
        std::string title;
        std::string message;
        float duration;
        bool success;
        float alpha = 1.0f;
    };
    std::vector<Notification> notifications;
    std::mutex notifyMtx;

    void AddNotification(const std::string &title, const std::string &message, bool success, float duration)
    {
        std::lock_guard<std::mutex> lock(notifyMtx);
        notifications.push_back({title, message, duration, success, 1.0f});
    }

    void DrawNotifications()
    {
        std::lock_guard<std::mutex> lock(notifyMtx);
        if (notifications.empty())
            return;

        ImGuiIO &io = ImGui::GetIO();

        // Calculate scaling based on current font size
        float fontScale = ImGui::GetFontSize() / 13.0f;
        float spacing = 6.0f * fontScale;

        // Closer to corner
        float paddingX = 15.0f * fontScale;
        float paddingY = 15.0f * fontScale;

        ImVec2 pos = ImVec2(io.DisplaySize.x - paddingX, io.DisplaySize.y - paddingY);

        for (auto it = notifications.begin(); it != notifications.end();)
        {
            it->duration -= io.DeltaTime;
            if (it->duration <= 0.0f)
            {
                it->alpha -= io.DeltaTime * 2.0f;
                if (it->alpha <= 0.0f)
                {
                    it = notifications.erase(it);
                    continue;
                }
            }

            // Calculate dynamic width & height so multi-line messages never clip
            float titleWidth = ImGui::CalcTextSize(it->title.c_str()).x + 56.0f * fontScale;
            float messageWidth = ImGui::CalcTextSize(it->message.c_str()).x + 28.0f * fontScale;
            float width = std::max(titleWidth, messageWidth);
            width = std::min(width, io.DisplaySize.x * 0.85f);
            width = std::max(width, 160.0f * fontScale);

            float wrapW = std::max(80.0f * fontScale, width - 26.0f * fontScale);
            ImVec2 msgSize = ImGui::CalcTextSize(it->message.c_str(), nullptr, false, wrapW);
            float height = std::max(54.0f * fontScale,
                                    ImGui::GetTextLineHeight() + msgSize.y + 26.0f * fontScale);

            char windowId[32];
            snprintf(windowId, sizeof(windowId), "##TOAST%zu", std::distance(notifications.begin(), it));

            ImGui::SetNextWindowPos(ImVec2(pos.x - width, pos.y - height), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(width, height));
            ImGui::SetNextWindowBgAlpha(it->alpha * (ReferenceUI::reduceTransparency ? 1.0f : 0.96f));

            ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing;

            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 13.0f * fontScale);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * fontScale, 8 * fontScale));
            if (ImGui::Begin(windowId, nullptr, flags))
            {
                ImDrawList *drawList = ImGui::GetWindowDrawList();
                ImVec2 winPos = ImGui::GetWindowPos();
                ImVec2 winSz = ImGui::GetWindowSize();
                ImVec2 p = ImGui::GetCursorScreenPos();

                // Semantic left accent bar + status icon circle
                ImVec4 iconColor = it->success ? WorkspaceUI::Colors().ok : WorkspaceUI::Colors().danger;
                iconColor.w = it->alpha;
                drawList->AddRectFilled({winPos.x + 2.f, winPos.y + 8.f * fontScale},
                                        {winPos.x + 5.f, winPos.y + winSz.y - 8.f * fontScale},
                                        ImColor(iconColor), 2.f);
                float radius = 7.0f * fontScale;
                float textLineHeight = ImGui::GetTextLineHeight();
                ImVec2 center = ImVec2(p.x + 10 * fontScale, p.y + textLineHeight * 0.5f);
                drawList->AddCircleFilled(center, radius, ImColor(iconColor));

                float thickness = 1.6f * fontScale;
                float size = 3.5f * fontScale;
                if (it->success)
                {
                    drawList->AddLine(ImVec2(center.x - size, center.y), ImVec2(center.x - size * 0.2f, center.y + size * 0.8f), IM_COL32(255, 255, 255, it->alpha * 255), thickness);
                    drawList->AddLine(ImVec2(center.x - size * 0.2f, center.y + size * 0.8f), ImVec2(center.x + size, center.y - size * 0.8f), IM_COL32(255, 255, 255, it->alpha * 255), thickness);
                }
                else
                {
                    drawList->AddLine(ImVec2(center.x - size * 0.8f, center.y - size * 0.8f), ImVec2(center.x + size * 0.8f, center.y + size * 0.8f), IM_COL32(255, 255, 255, it->alpha * 255), thickness);
                    drawList->AddLine(ImVec2(center.x + size * 0.8f, center.y - size * 0.8f), ImVec2(center.x - size * 0.8f, center.y + size * 0.8f), IM_COL32(255, 255, 255, it->alpha * 255), thickness);
                }

                ImGui::SetCursorPosX(30 * fontScale);
                ImGui::Text("%s", it->title.c_str());

                ImGui::Dummy({0.f, 2.f * fontScale});
                ImGui::SetCursorPosX(14 * fontScale);
                ImGui::PushTextWrapPos(width - 12 * fontScale);
                ImVec4 bodyCol = WorkspaceUI::Colors().dim;
                bodyCol.w = it->alpha;
                ImGui::TextColored(bodyCol, "%s", it->message.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::End();
            ImGui::PopStyleVar(2);

            pos.y -= height + spacing;
            ++it;
        }
    }

    void ConfigLoad()
    {
        LOGD(__FUNCTION__);
        try
        {
            Util::FileReader configFile("class_tabs.json");
            nlohmann::ordered_json j = nlohmann::ordered_json::parse(configFile.read());
            classesTabs = j.template get<std::vector<ClassesTab>>();
        }
        catch (nlohmann::json::exception &e)
        {
            LOGE("Failed to load class_tabs.json: %s", e.what());
            ConfigSave();
        }
    }
    void ConfigSave()
    {
        LOGD(__FUNCTION__);
        try {
            const auto path = Il2cpp::getDataPath() + "/class_tabs.json";
            const auto pending = path + ".pending";
            nlohmann::ordered_json j = classesTabs;
            std::ofstream file(pending, std::ios::trunc);
            file << j.dump(2) << '\n';
            file.close();
            if (!file || std::rename(pending.c_str(), path.c_str()) != 0)
                LOGE("Could not save class_tabs.json");
        } catch (const std::exception &e) {
            LOGE("Could not save class_tabs.json: %s", e.what());
        }
    }
    void ConfigInit()
    {
        LOGD(__FUNCTION__);
        // check if class_tabs.json exists
        Util::FileReader config("class_tabs.json");
        if (config.exists())
        {
            ConfigLoad();
        }
        else
        {
            ConfigSave();
        }
    }

    void SwitchToToolsTab()
    {
        gSwitchToToolsTab = true;
    }

    void ConfigSavePatches()
    {
        try
        {
            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
            std::lock_guard<std::mutex> lock(ClassesTab::oMapMtx);
            for (const auto &kv : ClassesTab::oMap)
            {
                auto *m = kv.first;
                const auto &o = kv.second;
                if (!m || !m->methodPointer || o.bytes.empty() || o.patchedBytes.empty() || o.text.empty())
                    continue;
                auto *klass = m->getClass();
                auto *img = klass ? klass->getImage() : nullptr;
                std::string hex;
                const char *digits = "0123456789abcdef";
                for (uint8_t b : o.patchedBytes) { hex += digits[b >> 4]; hex += digits[b & 0xF]; }
                arr.push_back({
                    {"image", img && img->getName() ? img->getName() : ""},
                    {"class", klass ? klass->getFullName() : ""},
                    {"method", m->getName() ? m->getName() : ""},
                    {"paramCount", static_cast<int>(m->getParamsInfo().size())},
                    {"rva", static_cast<uint64_t>(m->getAbsAddress())},
                    {"text", o.text},
                    {"hex", hex}
                });
            }
            Util::FileWriter w("tool_patches.json");
            w.write(arr.dump(2).c_str());
            AddNotification("Patches", "Saved " + std::to_string(arr.size()) + " patches.", true, 3.0f);
        }
        catch (const std::exception &e)
        {
            AddNotification("Patches", std::string("Save failed: ") + e.what(), false, 4.0f);
        }
    }

    void ConfigLoadPatches()
    {
        try
        {
            Util::FileReader r("tool_patches.json");
            if (!r.exists()) { AddNotification("Patches", "No saved tool_patches.json found.", false, 3.0f); return; }
            auto arr = nlohmann::ordered_json::parse(r.read());
            if (!arr.is_array()) return;
            int applied = 0;
            for (const auto &item : arr)
            {
                std::string imgName = item.value("image", "");
                std::string clsName = item.value("class", "");
                std::string mName = item.value("method", "");
                int pcount = item.value("paramCount", -1);
                std::string text = item.value("text", "");
                std::string hex = item.value("hex", "");
                if (clsName.empty() || mName.empty() || hex.empty() || (hex.size() % 2) != 0) continue;

                Il2CppClass *klass = nullptr;
                if (!imgName.empty())
                {
                    if (auto *img = Il2cpp::GetImage(imgName.c_str()))
                        klass = Il2cpp::GetClass(img, clsName.c_str());
                }
                if (!klass) klass = Il2cpp::FindClass(clsName.c_str());
                auto *m = klass ? Il2cpp::GetClassMethod(klass, mName.c_str(), pcount) : nullptr;
                if (!m || !m->methodPointer || ReferenceUI::HasOwnedChange(m) || hookerMap.count(m->methodPointer))
                    continue;
                uint64_t savedRva = item.value("rva", static_cast<uint64_t>(0));
                if (savedRva && static_cast<uint64_t>(m->getAbsAddress()) != savedRva)
                    continue;

                std::vector<uint8_t> bytes(hex.size() / 2);
                for (size_t i = 0; i < bytes.size(); ++i)
                    bytes[i] = static_cast<uint8_t>(std::stoul(hex.substr(i * 2, 2), nullptr, 16));

                std::lock_guard<std::mutex> lock(ClassesTab::oMapMtx);
                auto &o = ClassesTab::oMap[m];
                if (!o.text.empty()) continue;
                auto *ptr = reinterpret_cast<uint8_t *>(m->methodPointer);
                o.bytes.assign(ptr, ptr + bytes.size());
                o.patchedBytes = bytes;
                if (MemoryPatch(reinterpret_cast<uintptr_t>(m->methodPointer), bytes.data(), bytes.size()).Modify())
                {
                    o.text = text.empty() ? "saved" : text;
                    applied++;
                }
                else
                {
                    o.bytes.clear();
                    o.patchedBytes.clear();
                }
            }
            AddNotification("Patches", "Restored " + std::to_string(applied) + " saved patches.", true, 3.0f);
        }
        catch (const std::exception &e)
        {
            AddNotification("Patches", std::string("Load failed: ") + e.what(), false, 4.0f);
        }
    }

    void ConfigSaveTraces()
    {
        try
        {
            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
            std::lock_guard<std::mutex> lock(hookerMtx);
            for (const auto &kv : hookerMap)
            {
                auto *m = kv.second.method;
                if (!m || kv.second.scriptOwned) continue;
                auto *klass = m->getClass();
                auto *img = klass ? klass->getImage() : nullptr;
                arr.push_back({
                    {"image", img && img->getName() ? img->getName() : ""},
                    {"class", klass ? klass->getFullName() : ""},
                    {"method", m->getName() ? m->getName() : ""},
                    {"paramCount", static_cast<int>(m->getParamsInfo().size())},
                    {"rva", static_cast<uint64_t>(m->getAbsAddress())},
                    {"silent", kv.second.silent}
                });
            }
            Util::FileWriter w("tool_traces.json");
            w.write(arr.dump(2).c_str());
            AddNotification("Traces", "Saved " + std::to_string(arr.size()) + " traces.", true, 3.0f);
        }
        catch (const std::exception &e)
        {
            AddNotification("Traces", std::string("Save failed: ") + e.what(), false, 4.0f);
        }
    }

    void ConfigLoadTraces()
    {
        try
        {
            Util::FileReader r("tool_traces.json");
            if (!r.exists()) return;
            auto arr = nlohmann::ordered_json::parse(r.read());
            if (!arr.is_array()) return;
            int loaded = 0;
            for (const auto &item : arr)
            {
                std::string imgName = item.value("image", "");
                std::string clsName = item.value("class", "");
                std::string mName = item.value("method", "");
                int pcount = item.value("paramCount", -1);
                bool silent = item.value("silent", false);
                Il2CppClass *klass = nullptr;
                if (!imgName.empty())
                {
                    if (auto *img = Il2cpp::GetImage(imgName.c_str()))
                        klass = Il2cpp::GetClass(img, clsName.c_str());
                }
                if (!klass) klass = Il2cpp::FindClass(clsName.c_str());
                auto *m = klass ? Il2cpp::GetClassMethod(klass, mName.c_str(), pcount) : nullptr;
                if (m && m->methodPointer && ToggleHooker(m, 1, silent))
                    ++loaded;
            }
            AddNotification("Traces", "Restored " + std::to_string(loaded) + " traces.", true, 3.0f);
        }
        catch (const std::exception &e)
        {
            AddNotification("Traces", std::string("Load failed: ") + e.what(), false, 4.0f);
        }
    }

    void CalculateSomething()
    {
        constexpr auto *placeholder = "BRUH";
        int max = 10;

        for (int i = 0; i < 100; i++)
        {
            auto labelSize = ImGui::CalcTextSize(placeholder);
            ImVec2 labellPos{20, 150 + (labelSize.y * i)};
            if (labellPos.y >= ImGui::GetIO().DisplaySize.y)
            {
                max = i - 5;
                break;
            }
        }
        LOGINT(max);
        HookerData::visited = CircularBuffer<HookerTrace>(max);
    }

    void InitScreenSize()
    {
        auto Display = Il2cpp::FindClass("UnityEngine.Display");
        if (!Display)
        {
            LOGE("Failed to find class 'Display'");
            return;
        }
        auto mainDisplay = Display->invoke_static_method<Il2CppObject *>("get_main");
        if (!mainDisplay)
        {
            LOGE("Failed to get main display");
            return;
        }
        auto systemWidth = mainDisplay->invoke_method<int32_t>("get_systemWidth");
        auto systemHeight = mainDisplay->invoke_method<int32_t>("get_systemHeight");

        if (systemWidth && systemHeight)
        {
            initialScreenSize.x = systemWidth;
            initialScreenSize.y = systemHeight;
            LOGI("Screen size: %d x %d", systemWidth, systemHeight);
        }
    }

    ClassesTab &GetFirstTab()
    {
        return classesTabs[0];
    }

    ClassesTab &OpenNewTab()
    {
        ClassesTab clone;
        for (auto &c : classesTabs)
        {
            if (c.currentlyOpened)
            {
                clone.selectedImage = c.selectedImage;
                break;
            }
        }
        return classesTabs.emplace_back(clone);
    }
    ClassesTab &OpenNewTabFromClass(Il2CppClass *klass)
    {
        auto &tab = OpenNewTab();
        if (!klass)
            return tab;
        tab.filter = klass->getFullName();
        tab.selectedImage = klass->getImage();
        tab.selectedImageIndex = -1;
        for (int i = 0; i < static_cast<int>(g_Images.size()); ++i)
        {
            if (g_Images[i] == tab.selectedImage)
            {
                tab.selectedImageIndex = i;
                break;
            }
        }
        tab.selectedClass = klass;
        tab.inspectorZoomed = true;
        tab.savedSelectedClass = klass->getFullName();
        tab.savedSelectedClassImage = tab.selectedImage ? tab.selectedImage->getName() : "";
        tab.FilterClasses(tab.filter);
        return tab;
    }

    std::string FormatClassCountSuffix(size_t count)
    {
        return " (" + std::to_string(count) + (count == 1 ? " class)" : " classes)");
    }

    std::string FormatImageWithClassCount(Il2CppImage *image)
    {
        if (!image)
            return "Choose image";
        const char *name = image->getName();
        std::string displayName = (name && name[0]) ? name : "<unnamed>";
        return displayName + FormatClassCountSuffix(Il2cpp::GetImageClassCount(image));
    }

    bool DrawImageSelectorCombo(const char *comboId, const char *previewLabel, ImGuiTextFilter &filter,
                                const std::vector<Il2CppImage *> &images, Il2CppImage *activeImage,
                                bool showSelectionHighlight, int &outIndex, Il2CppImage *&outImage)
    {
        ImGuiIO &io = ImGui::GetIO();
        const float minPopupW = std::min(io.DisplaySize.x * 0.9f, ImGui::GetFontSize() * 20.0f);
        ImGui::SetNextWindowSizeConstraints(ImVec2(minPopupW, 0.0f),
                                            ImVec2(io.DisplaySize.x * 0.9f, io.DisplaySize.y * 0.65f));
        const char *preview = (previewLabel && previewLabel[0]) ? previewLabel : "Choose image";
        if (!ImGui::BeginCombo(comboId, preview, ImGuiComboFlags_HeightLargest))
            return false;

        const ImGuiStyle &style = ImGui::GetStyle();
        const float filterLabelW = ImGui::CalcTextSize("Filter").x;
        const float clearBtnW = filter.IsActive()
                                    ? (ImGui::CalcTextSize("x").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x)
                                    : 0.0f;
        const float inputW = std::max(
            ImGui::GetFontSize() * 8.0f,
            ImGui::GetContentRegionAvail().x - filterLabelW - style.ItemInnerSpacing.x * 3.0f - clearBtnW);
        Keyboard::FilterDraw(filter, "Filter", inputW);
        if (filter.IsActive())
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("x##ClearImgFilter"))
                filter.Clear();
        }
        ImGui::Separator();

        std::vector<int> visible;
        visible.reserve(images.size());
        for (int i = 0; i < static_cast<int>(images.size()); ++i)
        {
            Il2CppImage *img = images[i];
            if (!img)
                continue;
            const char *name = img->getName();
            const char *displayName = (name && name[0]) ? name : "<unnamed>";
            if (filter.PassFilter(displayName))
                visible.push_back(i);
        }

        const float rowH = ImGui::GetTextLineHeightWithSpacing();
        const float listH = std::min(
            io.DisplaySize.y * 0.50f,
            std::max(rowH * 2.5f, rowH * static_cast<float>(std::max<size_t>(1, visible.size())) + style.WindowPadding.y));

        bool picked = false;
        if (ImGui::BeginChild("##ImageComboList", ImVec2(0.0f, listH), ImGuiChildFlags_None,
                              ImGuiWindowFlags_HorizontalScrollbar))
        {
            if (visible.empty())
            {
                ImGui::TextColored(WorkspaceUI::Colors().dim, "No images match this filter.");
            }
            else
            {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(visible.size()), rowH);
                while (clipper.Step())
                {
                    for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r)
                    {
                        const int idx = visible[r];
                        Il2CppImage *img = images[idx];
                        const char *name = img->getName();
                        const char *displayName = (name && name[0]) ? name : "<unnamed>";
                        const size_t count = Il2cpp::GetImageClassCount(img);
                        const bool isSelected = showSelectionHighlight && (img == activeImage);

                        ImGui::PushID(idx);
                        if (ImGui::Selectable(displayName, isSelected))
                        {
                            outIndex = idx;
                            outImage = img;
                            picked = true;
                        }
                        if (isSelected)
                            ImGui::SetItemDefaultFocus();
                        ImGui::SameLine(0.0f, style.ItemSpacing.x * 0.65f);
                        ImGui::TextColored(WorkspaceUI::Colors().dim, "(%zu %s)", count,
                                           count == 1 ? "class" : "classes");
                        ImGui::PopID();
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::EndCombo();
        return picked;
    }

    std::string GetWindowRect()
    {
        char result[256] = "0|0|0|0";
        if (ImGui::GetCurrentContext())
        {
            if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
            {
                // Popups like the keypad need full access
                sprintf(result, "0|0|%d|%d", (int)ImGui::GetIO().DisplaySize.x, (int)ImGui::GetIO().DisplaySize.y);
            }
            else
            {
                ImGuiWindow *window = ImGui::FindWindowByName("###LibToolMain");
                if (window && ReferenceUI::menuOpen && !collapsed)
                {
                    sprintf(result, "%d|%d|%d|%d", (int)window->Pos.x, (int)window->Pos.y, (int)window->Size.x, (int)window->Size.y);
                }
            }
        }
        return result;
    }

    std::vector<std::string> dumpPaths;
    int selectedPathIdx = 0;

    void InitDumpPaths()
    {
        if (!dumpPaths.empty())
            return;
        std::string pkg = Il2cpp::getPackageName();
        dumpPaths.push_back(Il2cpp::getDataPath());
        dumpPaths.push_back("/sdcard/Android/data/" + pkg + "/files");
        dumpPaths.push_back("/storage/emulated/0/Download");
        dumpPaths.push_back("/storage/emulated/0/Documents");
        dumpPaths.push_back("/storage/emulated/0/Pictures");
        dumpPaths.push_back("/sdcard/Download");
        dumpPaths.push_back("/sdcard/Documents");
        dumpPaths.push_back("/sdcard/Pictures");
    }

    bool isCapturing = false;
    int captureImageIdx = 0;
    bool captureAll = false;
    int maxFunctions = 5000;
    std::vector<MethodInfo *> sessionMethods;

    namespace {
    Il2CppAssembly **gLastSyncedAssPtr = nullptr;
    size_t gLastSyncedAssCount = 0;
    std::unordered_set<Il2CppImage *> gIndexedMethodImages;
    std::chrono::steady_clock::time_point gLastImagePollAt{};

    void SortAndDedupeImages(std::vector<Il2CppImage *> &images)
    {
        std::vector<Il2CppImage *> clean;
        clean.reserve(images.size());
        std::unordered_set<Il2CppImage *> seen;
        seen.reserve(images.size());
        for (Il2CppImage *img : images)
        {
            if (img && seen.insert(img).second)
                clean.push_back(img);
        }
        std::sort(clean.begin(), clean.end(), [](Il2CppImage *img1, Il2CppImage *img2) {
            const char *n1 = img1->getName();
            const char *n2 = img2->getName();
            return std::strcmp(n1 ? n1 : "", n2 ? n2 : "") < 0;
        });
        images.swap(clean);
    }

    void IndexMethodsForImages(const std::vector<Il2CppImage *> &images)
    {
        size_t added = 0;
        for (Il2CppImage *image : images)
        {
            if (!image || !gIndexedMethodImages.insert(image).second)
                continue;
            for (Il2CppClass *klass : image->getClasses())
            {
                if (!klass)
                    continue;
                for (MethodInfo *m : klass->getMethods())
                {
                    if (!m || !m->methodPointer)
                        continue;
                    g_Methods.emplace_back(m);
                    ++added;
                }
            }
        }
        if (added > 0)
        {
            std::sort(g_Methods.begin(), g_Methods.end(),
                      [](const auto &a, const auto &b) { return a->methodPointer < b->methodPointer; });
            LOGD("Indexed %zu total methods (+%zu)", g_Methods.size(), added);
        }
    }

    int FindImageIndexByName(const std::vector<Il2CppImage *> &images, const std::string &imageName)
    {
        if (imageName.empty())
            return -1;
        std::string stem = imageName;
        if (stem.size() >= 4 && stem.compare(stem.size() - 4, 4, ".dll") == 0)
            stem.erase(stem.size() - 4);
        for (int i = 0; i < static_cast<int>(images.size()); ++i)
        {
            const char *n = images[i] ? images[i]->getName() : nullptr;
            if (!n)
                continue;
            if (imageName == n)
                return i;
            std::string cand(n);
            if (cand.size() >= 4 && cand.compare(cand.size() - 4, 4, ".dll") == 0)
                cand.erase(cand.size() - 4);
            if (cand == stem)
                return i;
        }
        return -1;
    }
    } // namespace

    void Init(Il2CppImage *image, std::vector<Il2CppImage *> images)
    {
        InitScreenSize();
        InitDumpPaths();
        if (Il2cpp::IsDumperReady()) {
            SortAndDedupeImages(images);
            g_Images = std::move(images);
            if (!g_Image)
                g_Image = image ? image : (g_Images.empty() ? nullptr : g_Images.front());
            Il2cpp::HasAssemblyCatalogChanged(gLastSyncedAssPtr, gLastSyncedAssCount);
            gIndexedMethodImages.clear();
            g_Methods.clear();
            IndexMethodsForImages(g_Images);
            ConfigInit();
            classesTabs.reserve(32);
            if (classesTabs.empty())
                OpenNewTab();

            for (ClassesTab &tab : classesTabs)
            {
                tab.FilterClasses(tab.filter, false);
            }
        } else {
            g_Images.clear();
            g_Methods.clear();
        }
#ifdef USE_FRIDA
        Frida::Init();
#endif
    }

    bool SyncImages(bool force)
    {
        if (!Il2cpp::IsDumperReady())
            return false;
        if (!force && !g_Images.empty() &&
            !Il2cpp::HasAssemblyCatalogChanged(gLastSyncedAssPtr, gLastSyncedAssCount))
        {
            return false;
        }
        std::vector<Il2CppImage *> fresh = Il2cpp::GetImages(force);
        SortAndDedupeImages(fresh);
        Il2cpp::HasAssemblyCatalogChanged(gLastSyncedAssPtr, gLastSyncedAssCount);

        const bool changed = (fresh.size() != g_Images.size()) ||
                             !std::equal(fresh.begin(), fresh.end(), g_Images.begin());
        if (!changed && !force)
            return false;

        Il2CppImage *prevCaptureImg = nullptr;
        if (!g_Images.empty() && captureImageIdx >= 0 &&
            captureImageIdx < static_cast<int>(g_Images.size()))
        {
            prevCaptureImg = g_Images[captureImageIdx];
        }

        g_Images = std::move(fresh);
        if (auto *asmCs = Il2cpp::GetAssembly("Assembly-CSharp"))
        {
            if (Il2CppImage *csImg = asmCs->getImage())
                g_Image = csImg;
        }
        if (!g_Image && !g_Images.empty())
            g_Image = g_Images.front();

        if (prevCaptureImg)
        {
            auto it = std::find(g_Images.begin(), g_Images.end(), prevCaptureImg);
            captureImageIdx = (it != g_Images.end()) ? static_cast<int>(it - g_Images.begin()) : 0;
        }
        else if (captureImageIdx < 0 || captureImageIdx >= static_cast<int>(g_Images.size()))
        {
            captureImageIdx = 0;
        }

        IndexMethodsForImages(g_Images);

        if (changed)
        {
            for (ClassesTab &tab : classesTabs)
            {
                if (!tab.selectedImage && !tab.savedSelectedClassImage.empty())
                {
                    int matchIdx = FindImageIndexByName(g_Images, tab.savedSelectedClassImage);
                    if (matchIdx >= 0)
                        tab.selectedImage = g_Images[matchIdx];
                }
                if (!tab.selectedImage)
                    tab.selectedImage = g_Image;
                tab.selectedImageIndex = -1;
                for (int i = 0; i < static_cast<int>(g_Images.size()); ++i)
                {
                    if (g_Images[i] == tab.selectedImage)
                    {
                        tab.selectedImageIndex = i;
                        break;
                    }
                }
                tab.FilterClasses(tab.filter, false);
            }
            STARTUP_LOG("Synchronized IL2CPP catalog: %zu assemblies, %zu methods", g_Images.size(), g_Methods.size());
        }
        return changed;
    }

    void PollImages()
    {
        if (!Il2cpp::IsDumperReady())
            return;
        const auto now = std::chrono::steady_clock::now();
        if (gLastImagePollAt.time_since_epoch().count() != 0 &&
            now - gLastImagePollAt < std::chrono::milliseconds(500))
        {
            return;
        }
        gLastImagePollAt = now;
        SyncImages(false);
    }

    void Draw()
    {
        if (!Il2cpp::IsDumperReady()) {
            NativeEngine::DrawToolsTab();
            return;
        }
        [[maybe_unused]] static auto _ = []
        {
            CalculateSomething();
            return true;
        }();
        PollImages();
        if (!pendingTabOpens.empty())
        {
            auto queued = std::move(pendingTabOpens);
            pendingTabOpens.clear();
            for (const auto &req : queued)
            {
                auto &tab = OpenNewTabFromClass(req.klass);
                tab.returnTabUid = req.returnTabUid;
                tab.returnObject = req.returnObject;
                tab.returnLabel = req.returnLabel;
                tab.setOpenedTab = true;
            }
        }
        if (ImGui::BeginTabBar("tabber", ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyScroll |
                                             ImGuiTabBarFlags_TabListPopupButton))
        {
            if (ImGui::TabItemButton("+", ImGuiTabItemFlags_NoTooltip | ImGuiTabItemFlags_Leading))
            {
                auto &tab = OpenNewTab();
                tab.FilterClasses(tab.filter);
            }
            int i = 0;
            auto it = std::begin(classesTabs);
            while (it != std::end(classesTabs))
            {
                if (!it->opened)
                {
                    LOGD("Closing %d", i);
                    uint64_t retUid = it->returnTabUid;
                    Il2CppObject *retObj = it->returnObject;
                    it->ReleaseResources();
                    it = classesTabs.erase(it);
                    if (classesTabs.empty())
                    {
                        auto &tab = OpenNewTab();
                        tab.FilterClasses(tab.filter);
                        break;
                    }
                    if (retUid != 0 && retObj != nullptr)
                    {
                        if (ClassesTab *srcTab = FindTabByUid(retUid))
                        {
                            if (srcTab->tabMap.count(retObj))
                                srcTab->selectObjectTab = retObj;
                        }
                    }
                    ConfigSave();
                }
                else
                {
                    ImGui::PushID(static_cast<int>(it->tabUid));
                    it->Draw(i, true);
                    it->DrawTabMap();
                    ImGui::PopID();
                    ++it;
                    i++;
                }
            }
            ImGui::EndTabBar();
        }
    }

    namespace {
    struct PersistentStringRule {
        std::string findText;
        std::string replaceText;
    };
    std::string PersistentStringRulesPath() {
        std::string dir = Il2cpp::getDataPath();
        if (dir.empty()) dir = "/data/data/" + Il2cpp::getPackageName() + "/files";
        return dir + "/libtool_string_overrides.json";
    }
    std::vector<PersistentStringRule> LoadPersistentStringRules() {
        std::vector<PersistentStringRule> out;
        std::ifstream ifs(PersistentStringRulesPath());
        if (!ifs.is_open()) return out;
        try {
            auto j = nlohmann::json::parse(ifs);
            if (j.is_array()) {
                for (const auto &it : j) {
                    if (it.is_object() && it.contains("find") && it.contains("replace"))
                        out.push_back({it["find"].get<std::string>(), it["replace"].get<std::string>()});
                }
            }
        } catch (...) {}
        return out;
    }
    void SavePersistentStringRules(const std::vector<PersistentStringRule> &rules) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto &r : rules) arr.push_back({{"find", r.findText}, {"replace", r.replaceText}});
        std::ofstream ofs(PersistentStringRulesPath(), std::ios::trunc);
        if (ofs.is_open()) ofs << arr.dump(2);
    }
    void UpsertPersistentStringRule(const std::string &findText, const std::string &replaceText) {
        if (findText.empty()) return;
        auto rules = LoadPersistentStringRules();
        bool updated = false;
        for (auto &r : rules) {
            if (r.findText == findText) { r.replaceText = replaceText; updated = true; break; }
        }
        if (!updated) rules.push_back({findText, replaceText});
        SavePersistentStringRules(rules);
    }
    std::atomic<bool> gClearStringsReq{false};
    } // namespace

    void ClearStringsCache()
    {
        gClearStringsReq.store(true, std::memory_order_release);
    }

    void ApplyPersistentStringOverridesAsync()
    {
        if (!Il2cpp::IsDumperReady()) return;
        auto rules = LoadPersistentStringRules();
        if (rules.empty()) return;
        std::thread([rules = std::move(rules)]() {
            // Wait briefly for game scenes & localization tables to hydrate after IL2CPP init
            sleep(3);
            if (!Il2cpp::EnsureAttached()) return;
            auto utf8ToU16 = [](const std::string &s) -> std::u16string {
                std::u16string out;
                const unsigned char *p = reinterpret_cast<const unsigned char *>(s.c_str());
                while (*p) {
                    uint32_t cp = 0; unsigned char c = *p++;
                    if (c < 0x80) cp = c;
                    else if ((c & 0xE0) == 0xC0 && (p[0] & 0xC0) == 0x80) cp = ((c & 0x1F) << 6) | (*p++ & 0x3F);
                    else if ((c & 0xF0) == 0xE0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
                        cp = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2;
                    } else if ((c & 0xF8) == 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
                        cp = ((c & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3;
                    } else cp = 0xFFFD;
                    if (cp < 0x10000) out.push_back(static_cast<char16_t>(cp));
                    else { cp -= 0x10000; out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10))); out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF))); }
                }
                return out;
            };
            std::atomic<bool> cancel{false};
            int applied = 0;
            Core::OnMain([&]() -> Core::Json {
                for (const auto &rule : rules) {
                    auto snap = Il2cpp::GC::FindStringsSnapshot(rule.findText, true, true, false, true, true, 64, 32768);
                    std::u16string repU16 = utf8ToU16(rule.replaceText);
                    for (auto &item : snap.entries) {
                        if (item.text != rule.findText || !item.writable || !item.object) continue;
                        if (repU16.size() > static_cast<size_t>(item.maxU16Len)) continue;
                        auto *sObj = reinterpret_cast<Il2CppString *>(item.object);
                        char16_t *chars = reinterpret_cast<char16_t *>(const_cast<char *>(Il2cpp::GetChars(sObj)));
                        if (!chars) continue;
                        int32_t *lenPtr = reinterpret_cast<int32_t *>(chars) - 1;
                        if (il2cpp_string_length && *lenPtr == il2cpp_string_length(sObj)) {
                            std::copy(repU16.begin(), repU16.end(), chars);
                            chars[repU16.size()] = u'\0';
                            *lenPtr = static_cast<int32_t>(repU16.size());
                            ++applied;
                        }
                    }
                }
                return Core::Json{{"applied", applied}};
            }, cancel);
            if (applied > 0)
                AddNotification("Strings", "Auto-applied " + std::to_string(applied) + " saved string override(s).", true, 3.5f);
        }).detach();
    }

    void Strings()
    {
        struct StringEntry
        {
            Il2CppObject *obj = nullptr;
            std::shared_ptr<Il2CppObject> lease;
            std::string text;
            std::string originalText;
            int32_t maxU16Len = 0;
            uintptr_t address = 0;
            bool writable = false;
        };

        struct StringScanState
        {
            std::future<Il2cpp::GC::StringSnapshot> future;
            bool active = false;
            bool ownsRuntime = false;
            bool hasSearched = false;
            std::string query;
            std::string backend;
            std::string error;
            bool truncated = false;
        };

        static char filter[128] = "";
        static bool caseSensitive = false;
        static bool hideEmpty = true;
        static bool uniqueText = true;
        static bool writableOnly = false;
        static bool scanSceneRoots = true;
        static std::vector<StringEntry> entries;
        static int selectedIndex = -1;
        static char editBuf[4096] = "";
        static bool editingString = false;
        static size_t totalScannedStrings = 0;
        static size_t rawVisitedStrings = 0;
        static StringScanState scan;

        auto utf8ToUtf16 = [](const char *utf8) -> std::u16string {
            std::u16string out;
            if (!utf8)
                return out;
            const unsigned char *p = reinterpret_cast<const unsigned char *>(utf8);
            while (*p)
            {
                uint32_t cp = 0;
                unsigned char c = *p++;
                if (c < 0x80)
                {
                    cp = c;
                }
                else if ((c & 0xE0) == 0xC0 && (p[0] & 0xC0) == 0x80)
                {
                    cp = ((c & 0x1F) << 6) | (*p++ & 0x3F);
                }
                else if ((c & 0xF0) == 0xE0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80)
                {
                    cp = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
                    p += 2;
                }
                else if ((c & 0xF8) == 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
                {
                    cp = ((c & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
                    p += 3;
                }
                else
                {
                    cp = 0xFFFD;
                }
                if (cp < 0x10000)
                {
                    out.push_back(static_cast<char16_t>(cp));
                }
                else
                {
                    cp -= 0x10000;
                    out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
                    out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
                }
            }
            return out;
        };

        auto isAddressWritable = [](const void *addr, size_t byteCount) -> bool {
            if (!addr || byteCount == 0)
                return false;
            uintptr_t start = reinterpret_cast<uintptr_t>(addr);
            uintptr_t end = start + byteCount;
            if (end < start)
                return false;
            std::ifstream maps("/proc/self/maps");
            std::string line;
            while (std::getline(maps, line))
            {
                unsigned long long lo = 0, hi = 0;
                char perms[8]{};
                if (sscanf(line.c_str(), "%llx-%llx %7s", &lo, &hi, perms) == 3)
                {
                    if (start >= static_cast<uintptr_t>(lo) && end <= static_cast<uintptr_t>(hi))
                        return perms[0] == 'r' && perms[1] == 'w';
                }
            }
            return false;
        };

        auto startSearch = [&]()
        {
            if (scan.active)
            {
                return;
            }
            bool expected = false;
            if (!Core::Shared().busy.compare_exchange_strong(expected, true))
            {
                AddNotification("Strings", "Wait for the current runtime scan to finish.", false, 3);
                return;
            }
            scan.ownsRuntime = true;
            scan.active = true;
            scan.hasSearched = true;
            scan.query = filter;
            scan.error.clear();

            std::string needleCopy(filter);
            bool cs = caseSensitive;
            bool he = hideEmpty;
            bool ut = uniqueText;
            bool wo = writableOnly;
            bool sr = scanSceneRoots && !ReferenceUI::disableMainCalls;

            try
            {
                scan.future = std::async(std::launch::async, [needleCopy, cs, he, ut, wo, sr]() {
                    Il2cpp::GC::StringSnapshot snapshot;
                    if (Il2cpp::IsDumperReady())
                    {
                        std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex());
                        std::atomic<bool> cancel{false};
                        auto status = Core::OnMain([&]() -> Core::Json {
                            snapshot = Il2cpp::GC::FindStringsSnapshot(needleCopy, cs, he, ut, wo, sr, 500, 65536);
                            return Core::Json{{"ok", true}};
                        }, cancel);
                        if (status.contains("error"))
                        {
                            // Fall back to direct statics traversal if Unity main-thread dispatcher is unavailable.
                            snapshot = Il2cpp::GC::FindStringsSnapshot(needleCopy, cs, he, ut, wo, false, 500, 65536);
                        }
                    }
                    else
                    {
                        auto hits = NativeEngine::ScanBinaryStrings(needleCopy, cs, ut, 500);
                        snapshot.backend = NativeEngine::PrimaryLibName();
                        snapshot.entries.reserve(hits.size());
                        for (const auto &hit : hits)
                        {
                            Il2cpp::GC::StringEntrySnapshot entry{};
                            entry.object = reinterpret_cast<Il2CppObject *>(hit.runtimeAddr ? hit.runtimeAddr : hit.rva);
                            entry.text = hit.text;
                            entry.writable = false;
                            snapshot.entries.push_back(std::move(entry));
                        }
                        snapshot.uniqueStrings = snapshot.entries.size();
                        snapshot.rawVisited = snapshot.entries.size();
                    }
                    return snapshot;
                });
            }
            catch (const std::exception &e)
            {
                scan.active = false;
                if (scan.ownsRuntime) { scan.ownsRuntime = false; Core::Shared().busy = false; }
                scan.error = e.what();
                AddNotification("Strings", e.what(), false, 4);
            }
            catch (...)
            {
                scan.active = false;
                if (scan.ownsRuntime) { scan.ownsRuntime = false; Core::Shared().busy = false; }
                scan.error = "Could not start string scan.";
            }
        };

        if (scan.active && scan.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            try
            {
                auto snapshot = scan.future.get();
                entries.clear();
                entries.reserve(snapshot.entries.size());
                for (auto &item : snapshot.entries)
                {
                    entries.push_back({
                        item.object,
                        std::move(item.owner),
                        item.text,
                        item.text,
                        item.maxU16Len,
                        reinterpret_cast<uintptr_t>(item.object),
                        item.writable
                    });
                }
                selectedIndex = -1;
                editingString = false;
                editBuf[0] = '\0';
                totalScannedStrings = snapshot.uniqueStrings;
                rawVisitedStrings = snapshot.rawVisited;
                scan.backend = std::move(snapshot.backend);
                scan.truncated = snapshot.truncated;
                scan.error.clear();
            }
            catch (const std::exception &e)
            {
                scan.error = e.what();
                AddNotification("Strings", e.what(), false, 4);
            }
            catch (...)
            {
                scan.error = "String scan failed.";
            }
            scan.active = false;
            if (scan.ownsRuntime)
            {
                scan.ownsRuntime = false;
                Core::Shared().busy = false;
            }
        }

        auto applyStringMemoryEdit = [&](StringEntry &entry, const std::string &newText) -> bool {
            auto *StringKlass = Il2cpp::FindClass("System.String");
            if (!entry.obj || !entry.lease || !StringKlass || Il2cpp::GetObjectClass(entry.obj) != StringKlass)
            {
                AddNotification("Strings", "Target object is no longer a valid System.String.", false, 4);
                return false;
            }
            auto *strObj = reinterpret_cast<Il2CppString *>(entry.obj);
            const std::u16string newU16 = utf8ToUtf16(newText.c_str());
            if (newU16.size() > static_cast<size_t>(entry.maxU16Len))
            {
                AddNotification("Strings",
                                "Exceeds in-place capacity (" + std::to_string(newU16.size()) + " > " +
                                    std::to_string(entry.maxU16Len) + " UTF-16 chars).",
                                false, 4);
                return false;
            }
            char16_t *chars = reinterpret_cast<char16_t *>(const_cast<char *>(Il2cpp::GetChars(strObj)));
            if (!chars)
            {
                AddNotification("Strings", "String character buffer is null.", false, 4);
                return false;
            }
            int32_t *lenPtr = reinterpret_cast<int32_t *>(chars) - 1;
            int32_t runtimeLen = il2cpp_string_length ? il2cpp_string_length(strObj) : -1;
            if (runtimeLen < 0 || *lenPtr != runtimeLen)
            {
                AddNotification("Strings", "Unexpected Il2CppString layout; write aborted safely.", false, 4);
                return false;
            }
            size_t writeBytes = sizeof(int32_t) + (static_cast<size_t>(entry.maxU16Len) + 1) * sizeof(char16_t);
            if (!isAddressWritable(lenPtr, writeBytes))
            {
                AddNotification("Strings", "String lives in read-only memory and cannot be edited in place.", false, 4);
                return false;
            }
            std::copy(newU16.begin(), newU16.end(), chars);
            chars[newU16.size()] = u'\0';
            *lenPtr = static_cast<int32_t>(newU16.size());
            entry.text = strObj->to_string();
            return true;
        };

        static int stringsSourceMode = 0; // 0 = Memory (IL2CPP), 1 = App Data Files
        if (gClearStringsReq.exchange(false, std::memory_order_acq_rel))
        {
            entries.clear();
            entries.shrink_to_fit();
            selectedIndex = -1;
            editingString = false;
            editBuf[0] = '\0';
        }

        WorkspaceUI::RectSwitch("StringsSourceMode", "Memory (IL2CPP)", "App Data Files", &stringsSourceMode);
        ImGui::Spacing();

        if (stringsSourceMode == 1)
        {
            struct FileStringHit {
                std::string filePath;
                std::string relName;
                size_t byteOffset = 0;
                size_t byteLength = 0;
                bool isUtf16 = false;
                bool isBinary = false;
                std::string text;
                std::string originalText;
            };
            struct FileScanJob {
                std::future<std::vector<FileStringHit>> future;
                bool active = false;
                bool hasSearched = false;
                size_t scannedFiles = 0;
                std::string error;
            };
            static char fileQuery[256] = "";
            static char customRoot[512] = "";
            static bool fileCaseSens = false;
            static bool includeBinaryFiles = true;
            static bool allowBinaryResize = false;
            static std::vector<FileStringHit> fileHits;
            static int selFileHit = -1;
            static char fileEditBuf[8192] = "";
            static FileScanJob fscan;
            static std::atomic<size_t> gScannedFilesCount{0};

            auto isTextExt = [](const std::string &path) -> bool {
                size_t dot = path.rfind('.');
                if (dot == std::string::npos) return false;
                std::string ext = path.substr(dot);
                for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                static const char *const kTextExts[] = {
                    ".json", ".txt", ".csv", ".tsv", ".xml", ".yaml", ".yml", ".ini", ".cfg",
                    ".lang", ".loc", ".po", ".strings", ".lua", ".properties", ".html", ".md", ".conf"
                };
                for (const char *e : kTextExts) if (ext == e) return true;
                return false;
            };
            auto isSkippedExt = [](const std::string &path) -> bool {
                size_t dot = path.rfind('.');
                if (dot == std::string::npos) return false;
                std::string ext = path.substr(dot);
                for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                static const char *const kSkip[] = {
                    ".png", ".jpg", ".jpeg", ".webp", ".mp3", ".ogg", ".wav", ".mp4", ".so", ".dex",
                    ".odex", ".vdex", ".art", ".bak", ".ttf", ".otf", ".zip", ".apk", ".gz"
                };
                for (const char *e : kSkip) if (ext == e) return true;
                return false;
            };

            auto startFileScan = [&]() {
                if (fscan.active || fileQuery[0] == '\0') {
                    if (fileQuery[0] == '\0') AddNotification("App Files", "Enter search text (e.g. equipment or passive skill description).", false, 3.f);
                    return;
                }
                fscan.active = true;
                fscan.hasSearched = true;
                fscan.error.clear();
                gScannedFilesCount = 0;

                std::string needle(fileQuery);
                std::string customDir(customRoot);
                bool cs = fileCaseSens;
                bool incBin = includeBinaryFiles;
                std::string pkg = Il2cpp::getPackageName();
                std::string dataPath = Il2cpp::getDataPath();

                fscan.future = std::async(std::launch::async, [=]() -> std::vector<FileStringHit> {
                    std::vector<FileStringHit> out;
                    std::vector<std::string> roots;
                    if (!customDir.empty()) roots.push_back(customDir);
                    if (!dataPath.empty()) roots.push_back(dataPath);
                    if (!pkg.empty()) {
                        roots.push_back("/data/data/" + pkg + "/files");
                        roots.push_back("/data/data/" + pkg + "/shared_prefs");
                        roots.push_back("/data/data/" + pkg + "/databases");
                        roots.push_back("/data/data/" + pkg + "/cache");
                        roots.push_back("/sdcard/Android/data/" + pkg + "/files");
                        roots.push_back("/sdcard/Android/data/" + pkg + "/cache");
                    }
                    std::set<std::string> seenDirs;
                    std::set<std::string> seenFiles;
                    std::vector<std::string> filesToScan;

                    std::function<void(const std::string &, int)> walkDir = [&](const std::string &dir, int depth) {
                        if (depth > 8 || filesToScan.size() >= 4000) return;
                        if (!seenDirs.insert(dir).second) return;
                        DIR *d = opendir(dir.c_str());
                        if (!d) return;
                        struct dirent *ent = nullptr;
                        while ((ent = readdir(d)) != nullptr && filesToScan.size() < 4000) {
                            const char *name = ent->d_name;
                            if (!name || name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) continue;
                            std::string full = dir;
                            if (!full.empty() && full.back() != '/') full += '/';
                            full += name;
                            struct stat st{};
                            if (lstat(full.c_str(), &st) != 0) continue;
                            if (S_ISDIR(st.st_mode)) {
                                walkDir(full, depth + 1);
                            } else if (S_ISREG(st.st_mode)) {
                                if (st.st_size <= 0 || st.st_size > 24 * 1024 * 1024) continue;
                                if (full.size() > 12 && full.compare(full.size() - 12, 12, ".libtool.bak") == 0) continue;
                                if (isSkippedExt(full)) continue;
                                if (seenFiles.insert(full).second) filesToScan.push_back(full);
                            }
                        }
                        closedir(d);
                    };
                    for (const auto &r : roots) walkDir(r, 0);

                    std::string lowNeedle = needle;
                    if (!cs) for (char &c : lowNeedle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    const size_t nLen = lowNeedle.size();

                    auto isPrintableByte = [](unsigned char c) {
                        return (c >= 0x20 && c < 0x7F) || c >= 0x80 || c == '\t';
                    };

                    for (const auto &path : filesToScan) {
                        if (out.size() >= 400) break;
                        bool textFile = isTextExt(path);
                        if (!textFile && !incBin) continue;
                        std::ifstream ifs(path, std::ios::binary);
                        if (!ifs.is_open()) continue;
                        std::string buf((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                        ++gScannedFilesCount;
                        if (buf.size() < nLen) continue;

                        std::string rel = path;
                        size_t pkgPos = !pkg.empty() ? path.find(pkg) : std::string::npos;
                        if (pkgPos != std::string::npos) rel = path.substr(pkgPos + pkg.size());

                        // 1) UTF-8 / ASCII search
                        size_t pos = 0;
                        int fileHitCount = 0;
                        while (pos + nLen <= buf.size() && out.size() < 400 && fileHitCount < 30) {
                            bool matched = false;
                            if (cs) {
                                pos = buf.find(needle, pos);
                                matched = (pos != std::string::npos);
                            } else {
                                size_t found = std::string::npos;
                                for (size_t i = pos; i + nLen <= buf.size(); ++i) {
                                    unsigned char c0 = static_cast<unsigned char>(buf[i]);
                                    if (static_cast<char>(std::tolower(c0)) != lowNeedle[0]) continue;
                                    bool eq = true;
                                    for (size_t k = 1; k < nLen; ++k) {
                                        if (static_cast<char>(std::tolower(static_cast<unsigned char>(buf[i + k]))) != lowNeedle[k]) {
                                            eq = false; break;
                                        }
                                    }
                                    if (eq) { found = i; break; }
                                }
                                pos = found;
                                matched = (pos != std::string::npos);
                            }
                            if (!matched) break;

                            // Expand to surrounding line (for text) or printable string run (for binary)
                            size_t start = pos;
                            size_t end = pos + nLen;
                            if (textFile) {
                                while (start > 0 && buf[start - 1] != '\n' && buf[start - 1] != '\r' && (pos - start) < 512) --start;
                                while (end < buf.size() && buf[end] != '\n' && buf[end] != '\r' && (end - pos) < 1536) ++end;
                            } else {
                                while (start > 0 && isPrintableByte(static_cast<unsigned char>(buf[start - 1])) && (pos - start) < 512) --start;
                                while (end < buf.size() && isPrintableByte(static_cast<unsigned char>(buf[end])) && (end - pos) < 1536) ++end;
                            }
                            std::string snippet = buf.substr(start, end - start);
                            out.push_back({path, rel, start, end - start, false, !textFile, snippet, snippet});
                            ++fileHitCount;
                            pos = end;
                        }

                        // 2) UTF-16LE search (common in Unity binary/localization data)
                        if (!textFile && incBin && nLen >= 3 && buf.size() >= nLen * 2 && fileHitCount < 30 && out.size() < 400) {
                            for (size_t i = 0; i + nLen * 2 <= buf.size() && out.size() < 400 && fileHitCount < 30; ++i) {
                                if (buf[i + 1] != '\0') continue;
                                unsigned char c0 = static_cast<unsigned char>(buf[i]);
                                char cmp0 = cs ? static_cast<char>(c0) : static_cast<char>(std::tolower(c0));
                                if (cmp0 != (cs ? needle[0] : lowNeedle[0])) continue;
                                bool eq = true;
                                for (size_t k = 1; k < nLen; ++k) {
                                    if (buf[i + k * 2 + 1] != '\0') { eq = false; break; }
                                    unsigned char ck = static_cast<unsigned char>(buf[i + k * 2]);
                                    char cmpk = cs ? static_cast<char>(ck) : static_cast<char>(std::tolower(ck));
                                    if (cmpk != (cs ? needle[k] : lowNeedle[k])) { eq = false; break; }
                                }
                                if (!eq) continue;
                                size_t s = i, e = i + nLen * 2;
                                while (s >= 2 && buf[s - 1] == '\0' && static_cast<unsigned char>(buf[s - 2]) >= 0x20 &&
                                       static_cast<unsigned char>(buf[s - 2]) < 0x7F && (i - s) < 1024) s -= 2;
                                while (e + 1 < buf.size() && buf[e + 1] == '\0' && static_cast<unsigned char>(buf[e]) >= 0x20 &&
                                       static_cast<unsigned char>(buf[e]) < 0x7F && (e - i) < 2048) e += 2;
                                std::string decoded;
                                decoded.reserve((e - s) / 2);
                                for (size_t p = s; p + 1 < e; p += 2) decoded.push_back(buf[p]);
                                out.push_back({path, rel, s, e - s, true, true, decoded, decoded});
                                ++fileHitCount;
                                i = e;
                            }
                        }
                    }
                    return out;
                });
            };

            if (fscan.active && fscan.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                try {
                    fileHits = fscan.future.get();
                    fscan.scannedFiles = gScannedFilesCount.load();
                    selFileHit = -1;
                    fileEditBuf[0] = '\0';
                } catch (const std::exception &e) {
                    fscan.error = e.what();
                }
                fscan.active = false;
            }

            bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
            bool table = split && ImGui::BeginTable("FileStringsGrid", 2, ImGuiTableFlags_Resizable);
            if (table) {
                ImGui::TableSetupColumn("FileMatches", ImGuiTableColumnFlags_WidthStretch, .50f);
                ImGui::TableSetupColumn("FileEditor", ImGuiTableColumnFlags_WidthStretch, .50f);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
            }

            WorkspaceUI::BeginCard("AppDataStringsCard", {0, 0}, 0, table ? 0 : ImGuiChildFlags_AutoResizeY);
            WorkspaceUI::Heading("APP DATA FILES", "Scan & persistently edit config/asset/localization text");
            const float btnW = ImGui::CalcTextSize("Scanning...").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6.f, ImGui::GetContentRegionAvail().x - btnW - ImGui::GetStyle().ItemSpacing.x));
            Keyboard::InputTextWithHint("##FileStrQuery", "Search equipment / passive skill text...", fileQuery, sizeof(fileQuery));
            ImGui::SameLine();
            ImGui::BeginDisabled(fscan.active);
            WorkspaceUI::PushProminentButton();
            if (ImGui::Button(fscan.active ? "Scanning..." : "Scan Files", {btnW, 0})) startFileScan();
            WorkspaceUI::PopProminentButton();
            ImGui::EndDisabled();

            ImGui::SetNextItemWidth(-1);
            Keyboard::InputTextWithHint("##FileCustomRoot", "Optional extra folder (blank = all app data dirs)", customRoot, sizeof(customRoot));
            ImGui::Checkbox("Case##FileCS", &fileCaseSens);
            ImGui::SameLine();
            ImGui::Checkbox("Binary assets (.bytes/.dat/.bundle)", &includeBinaryFiles);
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##FileClr")) { fileHits.clear(); fileHits.shrink_to_fit(); selFileHit = -1; }

            if (fscan.active) {
                ImGui::TextColored(WorkspaceUI::Colors().brand, "Scanning app files... (%zu read)", gScannedFilesCount.load());
            } else if (!fscan.error.empty()) {
                ImGui::TextColored(WorkspaceUI::Colors().danger, "%s", fscan.error.c_str());
            } else if (fscan.hasSearched) {
                ImGui::TextDisabled("Matched %zu hit(s) across %zu file(s)", fileHits.size(), fscan.scannedFiles);
            } else {
                ImGui::TextDisabled("Searches /data/data/<pkg> & /sdcard/Android/data/<pkg> files.");
            }

            ImGui::BeginChild("##FileHitsList", {0, table ? 0 : ImGui::GetFontSize() * 14.f}, ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
            for (int i = 0; i < static_cast<int>(fileHits.size()); ++i) {
                const auto &h = fileHits[i];
                std::string prev = h.text;
                for (char &c : prev) if (c == '\n' || c == '\r') c = ' ';
                if (prev.size() > 96) prev.resize(96);
                char lbl[384]{};
                snprintf(lbl, sizeof(lbl), "[%s%s] %s  |  %s",
                         h.isBinary ? "BIN" : "TXT", h.isUtf16 ? "/U16" : "",
                         h.relName.c_str(), prev.c_str());
                ImGui::PushID(i);
                if (ImGui::Selectable(lbl, selFileHit == i)) {
                    selFileHit = i;
                    snprintf(fileEditBuf, sizeof(fileEditBuf), "%s", h.text.c_str());
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            WorkspaceUI::EndCard();

            if (table) ImGui::TableNextColumn();
            WorkspaceUI::BeginCard("AppDataEditorCard", {0, 0}, 0, table ? 0 : ImGuiChildFlags_AutoResizeY);
            WorkspaceUI::Heading("PERSISTENT FILE EDITOR", "Saved edits survive game restarts");
            if (selFileHit >= 0 && selFileHit < static_cast<int>(fileHits.size())) {
                auto &hit = fileHits[selFileHit];
                WorkspaceUI::StatusChip(hit.isBinary ? (hit.isUtf16 ? "Binary UTF-16LE" : "Binary UTF-8") : "Text File",
                                        hit.isBinary ? WorkspaceUI::ChipTone::Warn : WorkspaceUI::ChipTone::Ok);
                ImGui::SameLine();
                ImGui::TextDisabled("offset 0x%zx (%zu bytes)", hit.byteOffset, hit.byteLength);
                ImGui::TextWrapped("File: %s", hit.filePath.c_str());

                size_t neededBytes = hit.isUtf16 ? (std::strlen(fileEditBuf) * 2) : std::strlen(fileEditBuf);
                const bool overBinaryCap = hit.isBinary && !allowBinaryResize && (neededBytes > hit.byteLength);
                if (hit.isBinary) {
                    ImGui::TextColored(overBinaryCap ? WorkspaceUI::Colors().danger : WorkspaceUI::Colors().dim,
                                       "Binary slot: %zu / %zu bytes (shorter text is padded to preserve offsets)",
                                       neededBytes, hit.byteLength);
                    ImGui::Checkbox("Allow binary file resize (advanced)", &allowBinaryResize);
                }

                Keyboard::InputTextMultiline("##FileEditText", fileEditBuf, sizeof(fileEditBuf),
                                             {-1, ImGui::GetTextLineHeightWithSpacing() * 8.f}, 0, true);

                ImGui::BeginDisabled(overBinaryCap);
                WorkspaceUI::PushProminentButton();
                if (ImGui::Button("Save to File (Persistent)")) {
                    std::string bakPath = hit.filePath + ".libtool.bak";
                    struct stat bst{};
                    std::ifstream src(hit.filePath, std::ios::binary);
                    if (!src.is_open()) {
                        AddNotification("Save File", "Cannot read " + hit.filePath, false, 4.f);
                    } else {
                        std::string raw((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
                        src.close();
                        if (hit.byteOffset + hit.byteLength > raw.size()) {
                            AddNotification("Save File", "File changed on disk; rescan before saving.", false, 4.f);
                        } else {
                            if (stat(bakPath.c_str(), &bst) != 0) {
                                std::ofstream bak(bakPath, std::ios::binary | std::ios::trunc);
                                if (bak.is_open()) bak.write(raw.data(), static_cast<std::streamsize>(raw.size()));
                            }
                            std::string replacement;
                            if (hit.isUtf16) {
                                const char *s = fileEditBuf;
                                size_t slen = std::strlen(s);
                                replacement.reserve(slen * 2);
                                for (size_t k = 0; k < slen; ++k) { replacement.push_back(s[k]); replacement.push_back('\0'); }
                                if (hit.isBinary && !allowBinaryResize && replacement.size() < hit.byteLength) {
                                    while (replacement.size() + 2 <= hit.byteLength) { replacement.push_back(' '); replacement.push_back('\0'); }
                                    while (replacement.size() < hit.byteLength) replacement.push_back('\0');
                                }
                            } else {
                                replacement = fileEditBuf;
                                if (hit.isBinary && !allowBinaryResize && replacement.size() < hit.byteLength)
                                    replacement.append(hit.byteLength - replacement.size(), ' ');
                            }
                            std::string updated = raw.substr(0, hit.byteOffset) + replacement + raw.substr(hit.byteOffset + hit.byteLength);
                            std::ofstream dst(hit.filePath, std::ios::binary | std::ios::trunc);
                            if (dst.is_open()) {
                                dst.write(updated.data(), static_cast<std::streamsize>(updated.size()));
                                dst.close();
                                hit.byteLength = replacement.size();
                                hit.text = fileEditBuf;
                                AddNotification("Saved to Disk", "Updated " + hit.relName + " (backup saved).", true, 4.f);
                            } else {
                                AddNotification("Save File", "File is read-only / permission denied: " + hit.filePath, false, 4.f);
                            }
                        }
                    }
                }
                WorkspaceUI::PopProminentButton();
                ImGui::EndDisabled();

                ImGui::SameLine();
                if (ImGui::Button("Copy##FileStrCopy")) {
                    ImGui::SetClipboardText(fileEditBuf);
                    AddNotification("Copied", "Text copied to clipboard.", true, 2.5f);
                }
                ImGui::SameLine();
                std::string bakPath = hit.filePath + ".libtool.bak";
                struct stat bst{};
                ImGui::BeginDisabled(stat(bakPath.c_str(), &bst) != 0);
                if (ImGui::Button("Restore Backup")) {
                    std::ifstream bak(bakPath, std::ios::binary);
                    if (bak.is_open()) {
                        std::string orig((std::istreambuf_iterator<char>(bak)), std::istreambuf_iterator<char>());
                        std::ofstream dst(hit.filePath, std::ios::binary | std::ios::trunc);
                        if (dst.is_open()) {
                            dst.write(orig.data(), static_cast<std::streamsize>(orig.size()));
                            hit.text = hit.originalText;
                            snprintf(fileEditBuf, sizeof(fileEditBuf), "%s", hit.text.c_str());
                            AddNotification("Restored", "Restored original file from .libtool.bak", true, 3.5f);
                        }
                    }
                }
                ImGui::EndDisabled();
            } else {
                ImGui::TextColored(WorkspaceUI::Colors().dim,
                                   "Search app data files on the left (e.g. an English equipment or passive skill description), select a hit, edit, and Save to File so it persists after restarting the game.");
            }
            WorkspaceUI::EndCard();
            if (table) ImGui::EndTable();
            return;
        }

        bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
        bool table = split && ImGui::BeginTable("StringsGrid", 2, ImGuiTableFlags_Resizable);
        if (table) {
            ImGui::TableSetupColumn("List", ImGuiTableColumnFlags_WidthStretch, .52f);
            ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, .48f);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
        }

        WorkspaceUI::BeginCard("StringsWorkspace", {0, 0}, 0, table ? 0 : ImGuiChildFlags_AutoResizeY);
        WorkspaceUI::Heading("STRINGS");
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Search Text");
        const float searchButtonWidth = ImGui::CalcTextSize("Scanning...").x + ImGui::GetStyle().FramePadding.x * 2.f;
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 5.f,
            ImGui::GetContentRegionAvail().x - searchButtonWidth - ImGui::GetStyle().ItemSpacing.x));
        Keyboard::InputTextWithHint("##SearchStrings", "Filter live System.String instances...", filter, sizeof(filter));
        ImGui::SameLine();
        ImGui::BeginDisabled(scan.active);
        if (ImGui::Button(scan.active ? "Scanning..." : "Search", {searchButtonWidth, 0}))
        {
            startSearch();
        }
        ImGui::EndDisabled();
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Case").x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::Checkbox("Case##StrCase", &caseSensitive);
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Hide empty").x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::Checkbox("Hide empty##StrEmpty", &hideEmpty);
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Unique").x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::Checkbox("Unique##StrUnique", &uniqueText);
        ImGui::Checkbox("Heap RW only##StrRW", &writableOnly);
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Scene objects").x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::Checkbox("Scene objects##StrScene", &scanSceneRoots);
        WorkspaceUI::NextControl(ImGui::CalcTextSize("Save List").x + ImGui::GetStyle().FramePadding.x * 2);
        if (ImGui::SmallButton("Save List"))
        {
            if (dumpPaths.empty())
                InitDumpPaths();
            std::string baseDir = (selectedPathIdx >= 0 && selectedPathIdx < static_cast<int>(dumpPaths.size()))
                                      ? dumpPaths[selectedPathIdx]
                                      : ("/sdcard/Android/data/" + Il2cpp::getPackageName() + "/files");
            std::string outPath = baseDir + "/strings_dump.txt";
            std::ofstream out(outPath, std::ios::trunc);
            if (!out)
            {
                outPath = "/data/data/" + Il2cpp::getPackageName() + "/files/strings_dump.txt";
                out.open(outPath, std::ios::trunc);
            }
            if (out)
            {
                for (size_t k = 0; k < entries.size(); ++k)
                    out << "[" << k << "] [" << (entries[k].writable ? "RW" : "RO") << "] (0x" << std::hex
                        << entries[k].address << std::dec << ") " << entries[k].text << "\n";
                out.close();
                AddNotification("Saved", "Exported " + std::to_string(entries.size()) + " strings to " + outPath, true, 4);
            }
            else
            {
                AddNotification("Strings", "Could not open output file for writing.", false, 4);
            }
        }
        if (scan.active)
        {
            ImGui::TextWrapped("Scanning live reference fields and arrays...");
        }
        else if (!scan.error.empty())
        {
            ImGui::TextWrapped("%s", scan.error.c_str());
        }
        else if (!scan.hasSearched)
        {
            ImGui::TextWrapped("Enter text, choose options, then press Search.");
        }
        else
        {
            ImGui::TextWrapped("Results for: %s", scan.query.empty() ? "<all strings>" : scan.query.c_str());
            ImGui::TextWrapped("Matched: %zu%s (scanned %zu strings%s)",
                               entries.size(), scan.truncated ? "+" : "", totalScannedStrings,
                               scan.backend.empty() ? "" : (std::string(", ") + scan.backend).c_str());
        }

        struct UpdaterScanState {
            std::future<std::vector<UpdaterCandidate>> future;
            std::vector<UpdaterCandidate> results;
            std::string newTextValue;
            std::string methodFilter;
            std::string status;
            bool active = false;
            bool ownsRuntime = false;
        };
        static UpdaterScanState updaterScan;

        auto scoreUpdaterMethod = [](const char *mName, int pCount, bool sameClassRoot) -> int {
            if (!mName) return 0;
            std::string low(mName);
            for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            int score = 0;
            if (low == "forcemeshupdate" || low == "setalldirty" || low == "setverticesdirty" ||
                low == "updatetext" || low == "refreshtext" || low == "settext" || low == "set_text")
                score += 100;
            else if (low.find("update") != std::string::npos || low.find("refresh") != std::string::npos ||
                     low.find("rebuild") != std::string::npos || low.find("reload") != std::string::npos ||
                     low.find("dirty") != std::string::npos || low.find("text") != std::string::npos ||
                     low.find("label") != std::string::npos || low.find("apply") != std::string::npos ||
                     low.find("sync") != std::string::npos || low.find("format") != std::string::npos ||
                     low.find("redraw") != std::string::npos || low.find("render") != std::string::npos ||
                     low.find("notify") != std::string::npos || low.find("onenable") != std::string::npos ||
                     low.find("onvalidate") != std::string::npos || low.find("layout") != std::string::npos ||
                     low.find("localize") != std::string::npos)
                score += 50;
            if (score == 0) return 0;
            if (pCount == 0) score += 20;
            if (sameClassRoot) score += 15;
            if (low.rfind("get_", 0) == 0 || low.rfind(".", 0) == 0) return 0;
            return score;
        };

        auto invokeUpdater = [&](const UpdaterCandidate &cand, const std::string &strValue) {
            try {
                if (cand.owner && (!ReferenceUI::ObjectReadable(cand.owner) || !ReferenceUI::IsUnityObjectAlive(cand.owner))) {
                    AddNotification("Updater", "Owner object is no longer alive.", false, 3);
                    return;
                }
                if (cand.takesStringArg) {
                    Il2CppString *sObj = Il2cpp::NewString(strValue.c_str());
                    Il2CppObject *args[] = {reinterpret_cast<Il2CppObject *>(sObj)};
                    ReferenceUI::Invoke(cand.method, cand.owner, args, 1, true);
                } else {
                    ReferenceUI::Invoke(cand.method, cand.owner, nullptr, 0, true);
                }
                AddNotification("Updater Called", cand.label, true, 3);
            } catch (const std::exception &e) {
                AddNotification("Updater Error", e.what(), false, 4);
            }
        };

        auto startUpdaterFinder = [&](const StringEntry &targetEntry, const std::string &currentText) {
            if (updaterScan.active) return;
            bool expected = false;
            if (!Core::Shared().busy.compare_exchange_strong(expected, true)) {
                AddNotification("Updaters", "Wait for active scan to finish.", false, 3);
                return;
            }
            updaterScan.active = true;
            updaterScan.ownsRuntime = true;
            updaterScan.status = "Searching owners & update methods...";
            updaterScan.results.clear();
            updaterScan.newTextValue = currentText;

            Il2CppObject *targetStrObj = targetEntry.obj;
            std::shared_ptr<Il2CppObject> targetLease = targetEntry.lease;
            std::string origStr = targetEntry.originalText;
            std::string editedStr = currentText;

            updaterScan.future = std::async(std::launch::async, [targetStrObj, targetLease, origStr, editedStr, scoreUpdaterMethod]() {
                std::vector<UpdaterCandidate> out;
                if (!Il2cpp::EnsureAttached()) return out;
                auto *StringKlass = Il2cpp::FindClass("System.String");
                auto *uObjCls = Il2cpp::FindClass("UnityEngine.Object");
                std::atomic<bool> cancel{false};

                auto collectMethodsForClass = [&](Il2CppObject *owner, std::shared_ptr<Il2CppObject> ownerLease,
                                                  Il2CppClass *cls, const std::string &reason) {
                    if (!cls) return;
                    std::vector<UpdaterCandidate> local;
                    for (auto *c = cls; c; c = Il2cpp::GetClassParent(c)) {
                        const char *cn = c->getName();
                        if (cn && (std::strcmp(cn, "Object") == 0 || std::strcmp(cn, "Component") == 0 ||
                                   std::strcmp(cn, "Behaviour") == 0))
                            break;
                        void *iter = nullptr;
                        while (auto *m = Il2cpp::GetClassMethods(c, &iter)) {
                            if (!m || !m->methodPointer) continue;
                            bool isStatic = Il2cpp::GetIsMethodStatic(m);
                            if (!owner && !isStatic) continue;
                            if (Il2cpp::GetIsMethodGeneric(m)) continue;
                            uint32_t pc = Il2cpp::GetMethodParamCount(m);
                            if (pc > 1) continue;
                            bool takesStr = false;
                            if (pc == 1) {
                                auto *pt = Il2cpp::GetMethodParam(m, 0);
                                const char *ptn = pt ? pt->getName() : nullptr;
                                if (!ptn || std::strcmp(ptn, "System.String") != 0) continue;
                                takesStr = true;
                            }
                            const char *mName = m->getName();
                            int sc = scoreUpdaterMethod(mName, static_cast<int>(pc), c == cls);
                            if (sc <= 0) continue;
                            std::string sig = std::string(cls->getName() ? cls->getName() : "Class") +
                                              "::" + (mName ? mName : "?") +
                                              (takesStr ? "(string)" : "()");
                            local.push_back({owner, ownerLease, cls, m, takesStr, sc, reason, sig});
                        }
                    }
                    std::sort(local.begin(), local.end(), [](const auto &a, const auto &b) {
                        return a.score > b.score;
                    });
                    if (local.size() > 8) local.resize(8);
                    out.insert(out.end(), local.begin(), local.end());
                };

                auto matchesTargetString = [&](Il2CppObject *candPtr, std::string &matchedFieldName) -> bool {
                    if (!candPtr) return false;
                    if (candPtr == targetStrObj) return true;
                    if (!StringKlass || !ReferenceUI::ObjectReadable(candPtr)) return false;
                    if (Il2cpp::GetObjectClass(candPtr) != StringKlass) return false;
                    auto *s = reinterpret_cast<Il2CppString *>(candPtr);
                    const char *chars = Il2cpp::GetChars(s);
                    if (!chars) return false;
                    int32_t len = il2cpp_string_length ? il2cpp_string_length(s) : -1;
                    if (len < 0 || len > 1024) return false;
                    std::string cur = s->to_string();
                    if (!origStr.empty() && cur == origStr) return true;
                    if (!editedStr.empty() && cur == editedStr) return true;
                    (void)matchedFieldName;
                    return false;
                };

                // Stage 1: Snapshot live Unity owners on Unity main thread without invoking arbitrary getters.
                struct SnapshotBatch {
                    std::string typeName;
                    Il2cpp::GC::ObjectSnapshot snap;
                };
                std::vector<SnapshotBatch> batches;
                Core::OnMain([&]() -> Core::Json {
                    const std::vector<std::pair<std::string, size_t>> roots = {
                        {"TMPro.TMP_Text", 2048},
                        {"UnityEngine.UI.Text", 2048},
                        {"UnityEngine.MonoBehaviour", 4096},
                        {"UnityEngine.ScriptableObject", 1024},
                    };
                    for (const auto &[typeName, cap] : roots) {
                        auto *rootCls = Il2cpp::FindClass(typeName.c_str());
                        if (!rootCls) continue;
                        try {
                            auto snap = Il2cpp::GC::FindUnityObjectsSnapshot(rootCls, cap);
                            if (!snap.objects.empty())
                                batches.push_back({typeName, std::move(snap)});
                        } catch (...) {}
                    }
                    return Core::Json{{"batches", batches.size()}};
                }, cancel);

                // Stage 2: Scan bounds-checked System.String instance fields on retained objects + safe static fields on live classes.
                std::set<Il2CppObject *> seenOwners;
                std::set<Il2CppClass *> liveClasses;
                for (const auto &batch : batches) {
                    const bool isTextComponent =
                        (batch.typeName == "TMPro.TMP_Text" || batch.typeName == "UnityEngine.UI.Text");
                    for (const auto &owner : batch.snap.objects) {
                        Il2CppObject *obj = owner.get();
                        if (!obj || !seenOwners.insert(obj).second) continue;
                        if (!ReferenceUI::IsUnityObjectAlive(obj)) continue;
                        Il2CppClass *objCls = Il2cpp::GetObjectClass(obj);
                        if (!objCls) continue;
                        liveClasses.insert(objCls);

                        int32_t objSize = Il2cpp::GetObjectSize(obj);
                        if (objSize <= static_cast<int32_t>(sizeof(Il2CppObject))) continue;

                        bool matched = false;
                        std::string reason;
                        if (StringKlass) {
                            for (auto *c = objCls; c && c != uObjCls; c = Il2cpp::GetClassParent(c)) {
                                void *fiter = nullptr;
                                while (auto *f = Il2cpp::GetClassFields(c, &fiter)) {
                                    int flags = Il2cpp::GetFieldFlags(f);
                                    if (flags & 0x50) continue; // skip static (0x10) and literal const (0x40)
                                    auto *ft = Il2cpp::GetFieldType(f);
                                    if (!ft || ft->type != IL2CPP_TYPE_STRING) continue;
                                    intptr_t off = static_cast<intptr_t>(Il2cpp::GetFieldOffset(f));
                                    if (off < static_cast<intptr_t>(sizeof(Il2CppObject)) ||
                                        off + static_cast<intptr_t>(sizeof(Il2CppObject *)) > objSize)
                                        continue;
                                    Il2CppObject *fPtr = nullptr;
                                    std::memcpy(&fPtr, reinterpret_cast<const uint8_t *>(obj) + off, sizeof(fPtr));
                                    if (!fPtr) continue;
                                    const char *fname = f->getName();
                                    const bool checkTextContent = isTextComponent && fname &&
                                        (std::strcmp(fname, "m_text") == 0 || std::strcmp(fname, "m_Text") == 0);
                                    if (fPtr == targetStrObj ||
                                        (checkTextContent && matchesTargetString(fPtr, reason))) {
                                        matched = true;
                                        reason = (fname ? std::string("Field: ") + fname : std::string("Field match"));
                                        break;
                                    }
                                }
                                if (matched) break;
                            }
                        }
                        if (matched) collectMethodsForClass(obj, owner, objCls, reason);
                        if (out.size() >= 80) break;
                    }
                    if (out.size() >= 80) break;
                }

                // Check already-initialized live classes' static string fields cleanly (never literals/generics/ThreadStatic).
                if (out.size() < 24 && targetStrObj) {
                    for (Il2CppClass *cls : liveClasses) {
                        if (!cls || Il2cpp::GetClassIsGeneric(cls)) continue;
                        void *fiter = nullptr;
                        while (auto *f = Il2cpp::GetClassFields(cls, &fiter)) {
                            int flags = Il2cpp::GetFieldFlags(f);
                            if (!(flags & 0x10) || (flags & 0x40)) continue; // require static, forbid literal const
                            if (static_cast<intptr_t>(Il2cpp::GetFieldOffset(f)) < 0) continue; // forbid [ThreadStatic]
                            auto *ft = Il2cpp::GetFieldType(f);
                            if (!ft || ft->type != IL2CPP_TYPE_STRING) continue;
                            Il2CppObject *val = Il2cpp::GetFieldValueObject(nullptr, f);
                            if (val == targetStrObj) {
                                const char *fname = f->getName();
                                collectMethodsForClass(nullptr, {}, cls,
                                    std::string("Static field: ") + (fname ? fname : "?"));
                                break;
                            }
                        }
                        if (out.size() >= 64) break;
                    }
                }

                // Fallback: offer top static Text/Update/Refresh methods (metadata only, no main-thread stall).
                if (out.empty()) {
                    for (auto *m : g_Methods) {
                        if (!m || !m->methodPointer || Il2cpp::GetIsMethodGeneric(m)) continue;
                        if (!Il2cpp::GetIsMethodStatic(m)) continue;
                        Il2CppClass *mc = m->getClass();
                        const char *mcName = mc ? mc->getName() : nullptr;
                        const char *mName = m->getName();
                        if (!mc || !mcName || !mName) continue;
                        uint32_t pc = Il2cpp::GetMethodParamCount(m);
                        if (pc > 1) continue;
                        bool takesStr = (pc == 1);
                        if (takesStr) {
                            auto *pt = Il2cpp::GetMethodParam(m, 0);
                            const char *ptn = pt ? pt->getName() : nullptr;
                            if (!ptn || std::strcmp(ptn, "System.String") != 0) continue;
                        }
                        int sc = scoreUpdaterMethod(mName, static_cast<int>(pc), true);
                        if (sc >= 95) {
                            std::string sig = std::string(mcName) + "::" + mName + (takesStr ? "(string)" : "()");
                            out.push_back({nullptr, {}, mc, m, takesStr, sc, "Static text updater", sig});
                            if (out.size() >= 32) break;
                        }
                    }
                }

                std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
                    return a.score > b.score;
                });
                return out;
            });
        };

        if (updaterScan.active && updaterScan.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                updaterScan.results = updaterScan.future.get();
                updaterScan.status = updaterScan.results.empty()
                    ? "No direct owner updaters found (try filtering class methods in Tools tab)."
                    : ("Found " + std::to_string(updaterScan.results.size()) + " update method(s).");
            } catch (const std::exception &e) {
                updaterScan.status = e.what();
            } catch (...) {
                updaterScan.status = "Updater scan failed.";
            }
            updaterScan.active = false;
            if (updaterScan.ownsRuntime) {
                updaterScan.ownsRuntime = false;
                Core::Shared().busy = false;
            }
        }

        const float listDefaultH = ImGui::GetTextLineHeightWithSpacing() * std::clamp<size_t>(entries.size() + 1, 2, 8);
        ImGui::SetNextWindowSizeConstraints({0, ImGui::GetFrameHeight() * 2.f},
                                          {FLT_MAX, ImGui::GetIO().DisplaySize.y * .45f});
        ImGui::BeginChild("StringList", {0, table ? 0 : listDefaultH},
                          ImGuiChildFlags_Border | (table ? 0 : ImGuiChildFlags_ResizeY), ImGuiWindowFlags_HorizontalScrollbar);
        if (entries.empty()) ImGui::TextDisabled(scan.active ? "Loading results..." : "No results. Press Search to scan live strings.");
        ImGuiListClipper strClipper;
        strClipper.Begin(static_cast<int>(entries.size()), ImGui::GetTextLineHeightWithSpacing() + 4.f);
        while (strClipper.Step()) {
            for (int i = strClipper.DisplayStart; i < strClipper.DisplayEnd; i++)
            {
                ImGui::PushID(i);
                std::string preview = entries[i].text;
                for (auto &c : preview)
                    if (c == '\n' || c == '\r') c = ' ';
                if (preview.size() > 120)
                    preview.resize(120);
                char rowLbl[320];
                snprintf(rowLbl, sizeof(rowLbl), "[%d] [%s] %s", i, entries[i].writable ? "RW" : "RO", preview.c_str());
                if (ImGui::Selectable(rowLbl, selectedIndex == i))
                {
                    if (selectedIndex != i) {
                        updaterScan.results.clear();
                        updaterScan.status.clear();
                    }
                    selectedIndex = i;
                    editingString = false;
                    snprintf(editBuf, sizeof(editBuf), "%s", entries[i].text.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        WorkspaceUI::EndCard();

        if (table) ImGui::TableNextColumn();
        WorkspaceUI::BeginCard("StringsViewerCard", {0, 0}, 0, table ? 0 : ImGuiChildFlags_AutoResizeY);
        WorkspaceUI::Heading("INSPECTOR / EDIT & SAVE");
        if (selectedIndex >= 0 && selectedIndex < static_cast<int>(entries.size()))
        {
            auto &entry = entries[selectedIndex];
            const std::u16string draftU16 = utf8ToUtf16(editBuf);
            ImGui::TextColored(entry.writable ? WorkspaceUI::Colors().ok : WorkspaceUI::Colors().warn,
                               "#%d [%s] | 0x%llX | %zu / %d UTF-16 chars",
                               selectedIndex, entry.writable ? "Heap RW" : "Read-Only",
                               static_cast<unsigned long long>(entry.address),
                               draftU16.size(), entry.maxU16Len);
            WorkspaceUI::SectionLabel(editingString ? "EDIT CONTENT" : "CONTENT");
            const size_t lines = 1 + std::count(editBuf, editBuf + std::strlen(editBuf), '\n');
            float editorH = ImGui::GetTextLineHeightWithSpacing() * std::clamp<size_t>(lines + 1, 3, 9);
            Keyboard::InputTextMultiline("##StrDetailBox", editBuf, sizeof(editBuf), {-1, editorH},
                                         editingString ? 0 : ImGuiInputTextFlags_ReadOnly, true);
            const bool overCap = draftU16.size() > static_cast<size_t>(entry.maxU16Len);
            if (!entry.writable)
                ImGui::TextColored(WorkspaceUI::Colors().warn, "Read-only memory page: cannot edit in place.");
            else if (overCap)
                ImGui::TextColored(WorkspaceUI::Colors().warn, "Shorter text only (max %d UTF-16 chars in place).", entry.maxU16Len);
            if (ImGui::Button("Copy")) {
                ImGui::SetClipboardText(editBuf);
                AddNotification("Copied", "String copied to clipboard.", true);
            }
            WorkspaceUI::NextControl(ImGui::CalcTextSize("Edit").x + ImGui::GetStyle().FramePadding.x * 2);
            ImGui::BeginDisabled(!entry.writable || editingString);
            if (ImGui::Button("Edit")) editingString = true;
            ImGui::EndDisabled();
            WorkspaceUI::NextControl(ImGui::CalcTextSize("Save").x + ImGui::GetStyle().FramePadding.x * 2);
            ImGui::BeginDisabled(!editingString || overCap || !entry.writable);
            if (ImGui::Button("Save"))
            {
                std::string prevText = entry.text;
                if (applyStringMemoryEdit(entry, editBuf))
                {
                    snprintf(editBuf, sizeof(editBuf), "%s", entry.text.c_str());
                    editingString = false;
                    AddNotification("Saved", "Updated System.String in memory.", true, 3);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!entry.writable || overCap || std::string(editBuf) == entry.originalText);
            if (ImGui::Button("Save + Persist"))
            {
                std::string prevText = entry.text;
                if (applyStringMemoryEdit(entry, editBuf))
                {
                    UpsertPersistentStringRule(entry.originalText, entry.text);
                    snprintf(editBuf, sizeof(editBuf), "%s", entry.text.c_str());
                    editingString = false;
                    AddNotification("Saved & Persisted", "Updated in memory and saved rule for future restarts.", true, 4);
                }
            }
            ImGui::EndDisabled();
            WorkspaceUI::NextControl(ImGui::CalcTextSize("Revert").x + ImGui::GetStyle().FramePadding.x * 2);
            if (ImGui::Button("Revert"))
            {
                if (entry.text != entry.originalText)
                    applyStringMemoryEdit(entry, entry.originalText);
                snprintf(editBuf, sizeof(editBuf), "%s", entry.text.c_str());
                editingString = false;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!Il2cpp::IsDumperReady() || updaterScan.active || Core::Shared().busy.load());
            if (ImGui::Button(updaterScan.active ? "Searching..." : "Find Update Func")) {
                startUpdaterFinder(entry, entry.text);
            }
            ImGui::EndDisabled();
            if (!updaterScan.status.empty() || !updaterScan.results.empty()) {
                WorkspaceUI::SectionLabel("STRING UPDATE METHODS");
                if (!updaterScan.status.empty())
                    ImGui::TextDisabled("%s", updaterScan.status.c_str());
                if (!updaterScan.results.empty()) {
                    ImGui::SetNextItemWidth(-1);
                    Keyboard::InputString("##StrUpdaterFilter", "Filter found updaters...", updaterScan.methodFilter);
                    if (ImGui::SmallButton("Call Top Updater")) {
                        invokeUpdater(updaterScan.results.front(), updaterScan.newTextValue);
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Call All Zero-Arg")) {
                        int called = 0;
                        for (const auto &cand : updaterScan.results) {
                            if (!cand.takesStringArg) {
                                invokeUpdater(cand, updaterScan.newTextValue);
                                ++called;
                            }
                        }
                        if (called == 0) AddNotification("Updater", "No zero-arg updaters in list.", false, 3);
                    }
                    ImGui::BeginChild("##StrUpdatersList", {0, ImGui::GetTextLineHeightWithSpacing() * 5.5f}, ImGuiChildFlags_Border);
                    std::string fLow = updaterScan.methodFilter;
                    for (char &c : fLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    for (int ui = 0; ui < static_cast<int>(updaterScan.results.size()); ++ui) {
                        const auto &cand = updaterScan.results[ui];
                        if (!fLow.empty()) {
                            std::string lLow = cand.label + " " + cand.reason;
                            for (char &c : lLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (lLow.find(fLow) == std::string::npos) continue;
                        }
                        ImGui::PushID(ui);
                        if (ImGui::SmallButton("Call")) invokeUpdater(cand, updaterScan.newTextValue);
                        ImGui::SameLine();
                        ImGui::TextWrapped("%s  [%s]", cand.label.c_str(), cand.reason.c_str());
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                }
            }
        }
        else
        {
            ImGui::TextWrapped("Press Search, then select a result. Use Copy, Edit or Save. Drag the list edge to resize.");
        }
        WorkspaceUI::EndCard();
        if (table) ImGui::EndTable();
    }

    void Dumper()
    {
        static bool isDumping = false;
        static bool alsoJson = true;
        static float dumpProgress = 0.0f;
        static char dumpStatus[256] = "idle";
        static char currentAssembly[128] = "";

        if (dumpPaths.empty())
            InitDumpPaths();

        bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
        bool table = split && ImGui::BeginTable("DumperGrid", 2, ImGuiTableFlags_Resizable);
        if (table) {
            ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthStretch, .50f);
            ImGui::TableSetupColumn("History", ImGuiTableColumnFlags_WidthStretch, .50f);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
        }

        ImGui::BeginChild("DumperLeftScroll", {0, table ? 0 : ImGui::GetContentRegionAvail().y * .60f}, ImGuiChildFlags_None);

        WorkspaceUI::BeginCard("MetaDumpCard", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
        WorkspaceUI::Heading("METADATA DUMP");
        const char *currentPath = dumpPaths[selectedPathIdx].c_str();
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Dump location");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##DumpLocation", currentPath))
        {
            for (int i = 0; i < dumpPaths.size(); i++)
            {
                bool isSelected = (selectedPathIdx == i);
                if (ImGui::Selectable(dumpPaths[i].c_str(), isSelected))
                    selectedPathIdx = i;
                if (isSelected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        const bool il2cppReady = Il2cpp::IsDumperReady();
        std::string targetLabel = currentAssembly[0]
            ? std::string(currentAssembly)
            : (il2cppReady
                   ? ((g_Images.empty() || !g_Images[0]->getName()) ? std::string("Assembly-CSharp.dll")
                                                                    : std::string(g_Images[0]->getName()))
                   : (!NativeEngine::PrimaryLibName().empty() ? NativeEngine::PrimaryLibName()
                                                              : std::string(NativeEngine::EngineShortName())));
        ImGui::TextColored(WorkspaceUI::Colors().dim, il2cppReady ? "Assembly" : "Target");
        ImGui::SameLine();
        ImGui::TextUnformatted(targetLabel.c_str());
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Status");
        ImGui::SameLine();
        WorkspaceUI::StatusChip(isDumping ? dumpStatus : "idle", isDumping ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Neutral);

        ImGui::BeginDisabled(isDumping);
        WorkspaceUI::ToggleSwitch("swDumpJson", "Also export JSON metadata (.json)", &alsoJson, isDumping);
        ImGui::EndDisabled();

        if (isDumping)
        {
            WorkspaceUI::ProgressBarPill(dumpProgress, dumpStatus);
        }
        else
        {
            if (ImGui::Button("Dump", ImVec2(-1, 0)))
            {
                isDumping = true;
                dumpProgress = 0.0f;
                strcpy(dumpStatus, "writing...");

                std::string pkg = Il2cpp::getPackageName();
                std::string outDir = dumpPaths[selectedPathIdx];
                std::string archSuffix = (sizeof(void *) == 8) ? "_64bit" : "_32bit";
                std::string csPath = outDir + "/" + pkg + archSuffix + ".cs";
                std::string jsonPath = outDir + "/" + pkg + archSuffix + ".json";
                bool exportJson = alsoJson;

                if (il2cppReady)
                {
                    std::thread([csPath, jsonPath, exportJson]() {
                        bool success = Il2cpp::Dump(csPath, [](const Il2cpp::DumpProgress &progress) {
                            dumpProgress = progress.progress;
                            snprintf(dumpStatus, sizeof(dumpStatus), "Processing: %d/%d", progress.currentClassIndex,
                                     progress.totalClasses);
                            strncpy(currentAssembly, progress.currentAssembly.c_str(), sizeof(currentAssembly) - 1);
                        });
                        if (success && exportJson)
                        {
                            snprintf(dumpStatus, sizeof(dumpStatus), "Exporting JSON...");
                            success = Il2cpp::DumpJson(jsonPath, [](const Il2cpp::DumpProgress &progress) {
                                dumpProgress = progress.progress;
                                strncpy(currentAssembly, progress.currentAssembly.c_str(), sizeof(currentAssembly) - 1);
                            });
                        }

                        isDumping = false;
                        snprintf(dumpStatus, sizeof(dumpStatus), "%s", success ? "done" : "failed");
                        if (success)
                            AddNotification("Success", exportJson ? "Dump (.cs + .json) success!" : "Dump success!", true);
                        else
                            AddNotification("Failed", "Dump failed!", false);
                    }).detach();
                }
                else
                {
                    std::string targetLib = NativeEngine::DefaultModuleName();
                    std::thread([outDir, targetLib, exportJson]() {
                        std::string hdrOut, jsonOut;
                        bool success = NativeEngine::DumpEngine(
                            outDir, targetLib, exportJson, true,
                            [](const NativeEngine::DumpProgress &progress) {
                                dumpProgress = progress.progress;
                                snprintf(dumpStatus, sizeof(dumpStatus), "%s", progress.stage.c_str());
                                snprintf(currentAssembly, sizeof(currentAssembly), "%s", progress.currentItem.c_str());
                            },
                            &hdrOut, &jsonOut);

                        isDumping = false;
                        snprintf(dumpStatus, sizeof(dumpStatus), "%s", success ? "done" : "failed");
                        if (success)
                            AddNotification("Success", "Saved " + hdrOut, true);
                        else
                            AddNotification("Failed", "Dump failed!", false);
                    }).detach();
                }
            }
        }
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Writes dump output to the chosen folder.");
        WorkspaceUI::EndCard();

        ImGui::Spacing();

        WorkspaceUI::BeginCard("RuntimeCapCard", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
        WorkspaceUI::Heading("RUNTIME API CAPTURE");
        ImGui::BeginDisabled(captureAll || isCapturing);
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Assembly");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        static ImGuiTextFilter captureImageFilter;
        Il2CppImage *curCaptureImg = (!g_Images.empty() && captureImageIdx >= 0 &&
                                      captureImageIdx < static_cast<int>(g_Images.size()))
                                         ? g_Images[captureImageIdx]
                                         : nullptr;
        std::string capturePreview = curCaptureImg ? FormatImageWithClassCount(curCaptureImg) : "None";
        int pickedCaptureIdx = captureImageIdx;
        Il2CppImage *pickedCaptureImg = curCaptureImg;
        if (DrawImageSelectorCombo("##CaptureImage", capturePreview.c_str(), captureImageFilter, g_Images,
                                   curCaptureImg, true, pickedCaptureIdx, pickedCaptureImg))
        {
            captureImageIdx = pickedCaptureIdx;
        }
        ImGui::EndDisabled();

        WorkspaceUI::ToggleSwitch("swCapAll", "All assemblies", &captureAll, isCapturing);

        ImGui::BeginDisabled(isCapturing);
        static char maxFuncBuf[16] = "";
        static bool bufInit = false;
        if (!bufInit) {
            snprintf(maxFuncBuf, sizeof(maxFuncBuf), "%d", maxFunctions);
            bufInit = true;
        }

        ImGui::TextColored(WorkspaceUI::Colors().dim, "Max functions");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.5f);
        if (Keyboard::InputText("##MaxFunctions", maxFuncBuf, sizeof(maxFuncBuf), ImGuiInputTextFlags_CharsDecimal))
        {
            try {
                if (maxFuncBuf[0]) {
                    maxFunctions = std::max(1, std::stoi(maxFuncBuf));
                    snprintf(maxFuncBuf, sizeof(maxFuncBuf), "%d", maxFunctions);
                }
            } catch (...) {}
        }
        ImGui::EndDisabled();

        int hookedCount = 0;
        int calledCount = 0;
        std::vector<std::tuple<std::string, int, uintptr_t>> calledRows;
        {
            std::lock_guard guard(hookerMtx);
            hookedCount = static_cast<int>(sessionMethods.size());
            for (auto *method : sessionMethods)
            {
                auto it = hookerMap.find(method->methodPointer);
                if (it != hookerMap.end() && it->second.hitCount > 0)
                {
                    ++calledCount;
                    std::string mName = std::string(method->getClass()->getName()) + "." + method->getName();
                    calledRows.emplace_back(std::move(mName), it->second.hitCount,
                                            static_cast<uintptr_t>(method->getAbsAddress()));
                }
            }
        }

        if (!isCapturing)
        {
            static bool isStarting = false;
            ImGui::BeginDisabled(isStarting || !il2cppReady);
            if (ImGui::Button(isStarting ? "Starting..." : "Start Capture"))
            {
                isStarting = true;
                {
                    std::lock_guard guard(hookerMtx);
                    sessionMethods.clear();
                }

                SyncImages(false);
                std::vector<Il2CppImage *> captureImagesSnapshot = g_Images;
                std::thread([captureAllLocal = captureAll, captureImageIdxLocal = captureImageIdx,
                             maxFunctionsLocal = maxFunctions,
                             captureImagesSnapshot = std::move(captureImagesSnapshot)]() {
                    int count = 0;
                    std::vector<MethodInfo*> localSessionMethods;

                    auto hookClasses = [&](const std::vector<Il2CppClass *> &classes)
                    {
                        for (auto klass : classes)
                        {
                            if (Il2cpp::GetClassIsEnum(klass))
                                continue;
                            for (auto method : klass->getMethods())
                            {
                                if (method->methodPointer && count < maxFunctionsLocal)
                                {
                                    if (ToggleHooker(method, 1, true))
                                    {
                                        localSessionMethods.push_back(method);
                                        count++;
                                    }
                                }
                                if (count >= maxFunctionsLocal)
                                    return;
                            }
                        }
                    };

                    if (captureAllLocal)
                    {
                        for (auto img : captureImagesSnapshot)
                        {
                            hookClasses(img->getClasses());
                            if (count >= maxFunctionsLocal)
                                break;
                        }
                    }
                    else if (captureImageIdxLocal >= 0 &&
                             captureImageIdxLocal < static_cast<int>(captureImagesSnapshot.size()))
                    {
                        hookClasses(captureImagesSnapshot[captureImageIdxLocal]->getClasses());
                    }

                    {
                        std::lock_guard guard(hookerMtx);
                        sessionMethods = std::move(localSessionMethods);
                        isCapturing = count > 0;
                    }

                    isStarting = false;
                    if (count > 0)
                        AddNotification("Success", "Capture started! Hooked " + std::to_string(count) + " methods.", true);
                    else
                        AddNotification("Warning", "No methods found to hook.", false);
                }).detach();
            }
            ImGui::EndDisabled();
        }
        else
        {
            if (ImGui::Button("Stop Capture"))
            {
                std::string outputPath = dumpPaths[selectedPathIdx] + "/runtime_dump.c";
                auto methodsToUnhook = sessionMethods;
                sessionMethods.clear();
                isCapturing = false;

                std::thread([outputPath, methodsToUnhook]()
                {
                    std::ofstream file(outputPath);
                    int dumpedCount = 0;
                    if (file.is_open())
                    {
                        std::lock_guard guard(hookerMtx);
                        for (auto method : methodsToUnhook)
                        {
                            auto it = hookerMap.find(method->methodPointer);
                            if (it != hookerMap.end() && it->second.hitCount > 0)
                            {
                                char line[2048];
                                auto klass = method->getClass();
                                std::string signature = Il2cpp::GetMethodSignature(method);
                                snprintf(line, sizeof(line), "\n//0x%llx\n%s::%s { } //captured %d times",
                                         (unsigned long long)method->getAbsAddress(),
                                         klass->getName(), signature.c_str(), (int)it->second.hitCount);
                                file << line << "\n";
                                dumpedCount++;
                            }
                        }
                        file.close();
                    }
                    for (auto method : methodsToUnhook) ToggleHooker(method, 0);
                    if (dumpedCount > 0)
                        AddNotification("Success", "Dumped " + std::to_string(dumpedCount) + " methods to " + outputPath, true);
                    else
                        AddNotification("Warning", "No methods were called during capture.", false);
                }).detach();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear"))
        {
            std::lock_guard guard(hookerMtx);
            if (isCapturing) {
                for (auto method : sessionMethods) {
                    auto it = hookerMap.find(method->methodPointer);
                    if (it != hookerMap.end()) it->second.hitCount = 0;
                }
            } else {
                for (auto &pair : hookerMap) pair.second.hitCount = 0;
            }
            HookerData::visited.clear();
            AddNotification("Success", "Hit counts and traces cleared.", true);
        }

        WorkspaceUI::SectionLabel("HOOK PROGRESS");
        char progLbl[64];
        snprintf(progLbl, sizeof(progLbl), "%d / %d methods hooked", hookedCount, maxFunctions);
        WorkspaceUI::ProgressBarPill(maxFunctions > 0 ? float(hookedCount) / float(maxFunctions) : 0.f, progLbl);
        if (ImGui::BeginTable("CapStats", 2, ImGuiTableFlags_None)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            char hkBuf[32]; snprintf(hkBuf, sizeof(hkBuf), "%d", hookedCount);
            WorkspaceUI::StatTile("StatHooked", hkBuf, "Methods hooked");
            ImGui::TableNextColumn();
            char clBuf[32]; snprintf(clBuf, sizeof(clBuf), "%d", calledCount);
            WorkspaceUI::StatTile("StatCalled", clBuf, "Methods called");
            ImGui::EndTable();
        }
        WorkspaceUI::EndCard();
        ImGui::EndChild();

        if (table) ImGui::TableNextColumn();
        WorkspaceUI::BeginCard("CaptureHistoryCard");
        WorkspaceUI::Heading("CAPTURE HISTORY");
        ImGui::TextColored(WorkspaceUI::Colors().dim, "%zu called methods", calledRows.size());
        if (ImGui::BeginTable("CapHistTable", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, {0, 0})) {
            ImGui::TableSetupColumn("Event", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 3.8f);
            ImGui::TableSetupColumn("Method", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Info", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 5.f);
            ImGui::TableHeadersRow();
            for (size_t r = 0; r < calledRows.size() && r < 200; ++r) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(WorkspaceUI::Colors().ok, "CALL");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(std::get<0>(calledRows[r]).c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(WorkspaceUI::Colors().dim, "%dx", std::get<1>(calledRows[r]));
            }
            ImGui::EndTable();
        }
        WorkspaceUI::EndCard();
        if (table) ImGui::EndTable();
    }

    struct Vec3
    {
        float x, y, z;
    };

    void GameObjects()
    {
        static std::vector<Il2CppObject *> GameObjects = []()
        {
            auto GO = Il2cpp::FindClass("UnityEngine.GameObject");
            return Il2cpp::GC::FindObjects(GO);
        }();
        static std::vector<Il2CppObject *> Transforms = []()
        {
            auto t = Il2cpp::FindClass("UnityEngine.Transform");
            return Il2cpp::GC::FindObjects(t);
        }();
        static Il2CppObject *cam = []()
        {
            auto Camera = Il2cpp::FindClass("UnityEngine.Camera");
            auto cam = Camera->invoke_static_method<Il2CppObject *>("get_current");
            LOGPTR(cam);
            return cam;
        }();
        static MethodInfo *WorldToScreenPoint = []()
        {
            // public UnityEngine.Vector3 WorldToScreenPoint(UnityEngine.Vector3 position); // 0x28c04bc
            auto M = cam->klass->getMethods("WorldToScreenPoint")[1];
            LOGPTR(M);
            LOGPTR(M->methodPointer);
            return M;
        }();

        static MethodInfo *IsNativeObjectAlive = []()
        {
            // private static System.Boolean IsNativeObjectAlive(UnityEngine.Object o); // 0x28c8058
            auto UnityObject = Il2cpp::FindClass("UnityEngine.Object");
            return UnityObject->getMethod("IsNativeObjectAlive");
        }();

        ImGui::Text("GameObjects %zu", GameObjects.size());
        // if (ImGui::Button("CC"))
        // {
        // std::vector<Vec3> vecs;
        // for (auto go : GameObjects)
        // {
        //     auto transform = go->invoke_method<Il2CppObject *>("get_transform");
        //     auto position = transform->invoke_method<ValueType<Vec3>>("get_position");
        //     // auto screen = WorldToScreenPoint->invoke_static<Vec3>(cam, position);
        //     auto arrParam = new Il2CppObject *[1];
        //     arrParam[0] = position.box(Il2cpp::FindClass("UnityEngine.Vector3"));
        //     auto screenObj = Il2cpp::RuntimeInvokeConvertArgs(WorldToScreenPoint, cam, arrParam, 1);
        //     delete[] arrParam;
        //     auto screen = Il2cpp::GetUnboxedValue<Vec3>(screenObj);
        //     vecs.push_back(screen);
        //     // LOGD("%.2f %.2f %.2f | %.2f %.2f %.2f", position.value.x, position.value.y, position.value.z,
        //     // screen.x,
        //     //      screen.y, screen.z);
        // }
        // LOGD("%d", vecs.size());
        auto drawList = ImGui::GetForegroundDrawList();
        static auto center = ImVec2(ImGui::GetIO().DisplaySize.x / 2, ImGui::GetIO().DisplaySize.y / 2);
        for (auto go : GameObjects)
        {
            static bool (*IsAlive)(void *) = (decltype(IsAlive))IsNativeObjectAlive->methodPointer;
            // if (!IsAlive(go))
            // {
            //     continue;
            // }
            if (IsNativeObjectAlive->invoke_static<bool>(go) == false)
            {
                continue;
            }
            auto transform = go->invoke_method<Il2CppObject *>("get_transform");
            auto position = transform->invoke_method<Vec3>("get_position");
            // LOGD("%.2f %.2f %.2f", position.x, position.y, position.z);
            auto screen = WorldToScreenPoint->invoke_static<Vec3>(cam, position);
            // static Vec3 (*WTS)(void *, Vec3) = (decltype(WTS))WorldToScreenPoint->methodPointer;
            // auto screen = WTS(cam, position);
            ImVec2 pos = ImVec2(screen.x, screen.y);
            drawList->AddLine(center, pos, ImGui::GetColorU32(WorkspaceUI::Colors().danger), 1.5f);

            // LOGD("%.2f %.2f %.2f | %.2f %.2f %.2f", position.x, position.y, position.z, screen.x, screen.y,
            //      screen.z);
        }
        // }
    }

    //-1 = Auto
    // 0 = Off
    // 1 = On
    bool ToggleHooker(MethodInfo *method, int state, bool silent)
    {
        if (ReferenceUI::HasOwnedChange(method)) {
            if (!silent) AddNotification("Trace", "Restore this method's patch or detach its return hook first.", false);
            return false;
        }
        {
            std::lock_guard guard(ClassesTab::oMapMtx);
            // Save original bytes if not already saved, so Assembly/Hex view can highlight changes
            auto &o = ClassesTab::oMap[method];
            if (o.bytes.empty() && method->methodPointer)
            {
                // Save first 16 bytes (typical max for a hook)
                o.bytes.assign((uint8_t *)method->methodPointer, (uint8_t *)method->methodPointer + 16);
                // We don't set o.text because it's not a return-value patch
            }
        }

        static auto printHex = [](void *ptr, int row = 1)
        {
            if (row < 1)
            {
                row = 1;
            }
            for (int i = 0; i < row; i++)
            {
                char buffer[512]{0};
                uint8_t *bytes = (uint8_t *)ptr + i * 16;
                for (int j = 0; j < 16; j++)
                {
                    sprintf(buffer + j * 3, "%02X ", bytes[j]);
                }
                LOGD("%s", buffer);
            }
        };
        auto it = hookerMap.find(method->methodPointer);
        bool hooked = it != hookerMap.end();
#ifndef USE_FRIDA
        auto EnableHookerDobby = [&method, silent]
        {
            LOGD("%s", method->getName());
            printHex(method->methodPointer);
            std::span<uint8_t> originalBytes((uint8_t *)method->methodPointer, (uint8_t *)method->methodPointer + 8);
    #ifdef __aarch64__
            constexpr std::array<uint8_t, 4> ret = {0xC0, 0x03, 0x5F, 0xD6};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), ret.begin(), ret.end());
    #else
            constexpr std::array<uint8_t, 4> bxLr = {0x1E, 0xFF, 0x2F, 0xE1};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), bxLr.begin(), bxLr.end());
    #endif
            auto shortFunction = it != originalBytes.end();
            if (shortFunction)
            {
                dobby_enable_near_branch_trampoline();
            }
            // 1E FF 2F E1 = bx lr
            if (DobbyInstrument((void *)method->methodPointer, hookerHandler) == 0)
            {
                printHex(method->methodPointer);
                std::lock_guard guard(hookerMtx);
                hookerMap[method->methodPointer].hitCount = 0;
                hookerMap[method->methodPointer].method = method;
                hookerMap[method->methodPointer].silent = silent;
                if (shortFunction)
                {
                    dobby_disable_near_branch_trampoline();
                }
                return true;
            }
            else
            {
                LOGE("Failed to instrument %s", method->getName());
                if (shortFunction)
                {
                    dobby_disable_near_branch_trampoline();
                }
                return false;
            }
        };

        auto DisableHookerDobby = [&method]
        {
            if (DobbyDestroy(method->methodPointer) == 0)
            {
                std::lock_guard guard(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return true;
            }
            else
            {
                LOGE("Failed to restore %s", method->getName());
                // Force erase anyway to keep UI clean
                std::lock_guard guard(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return false;
            }
        };
        auto EnableHooker = EnableHookerDobby;
        auto DisableHooker = DisableHookerDobby;
#else
        auto EnableHookerFrida = [&method, silent]()
        {
            bool result = true;
            LOGD("%s", method->getName());
            printHex(method->methodPointer);
            uint8_t *begin = (uint8_t *)method->methodPointer;
            uint8_t *end = begin + 8;
    #ifdef __aarch64__
            constexpr std::array<uint8_t, 4> ret = {0xC0, 0x03, 0x5F, 0xD6};
            auto it = std::search(begin, end, ret.begin(), ret.end());
    #else
            constexpr std::array<uint8_t, 4> bxLr = {0x1E, 0xFF, 0x2F, 0xE1};
            auto it = std::search(begin, end, bxLr.begin(), bxLr.end());
    #endif
            bool shortFunction = (it != end);
            if (shortFunction)
            {
                LOGD("Short function");
            }
            std::lock_guard guard(hookerMtx);
            hookerMap[method->methodPointer].hitCount = 0;
            hookerMap[method->methodPointer].method = method;
            hookerMap[method->methodPointer].silent = silent;
            if (!Frida::Trace(method, &hookerMap[method->methodPointer]))
            {
                hookerMap.erase(method->methodPointer);
                LOGE("Failed to instrument %s", method->getName());
                result = false;
            }
            printHex(method->methodPointer);
            return result;
        };

        auto DisableHookerFrida = [&method]
        {
            if (Frida::Untrace(method))
            {
                std::lock_guard guard(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return true;
            }
            LOGE("Failed to restore %s", method->getName());
            // Force erase anyway to keep UI clean
            std::lock_guard guard(hookerMtx);
            hookerMap.erase(method->methodPointer);
            return false;
        };
        auto EnableHooker = EnableHookerFrida;
        auto DisableHooker = DisableHookerFrida;
#endif

        if (state == -1)
        {
            if (!hooked)
            {
                return EnableHooker();
            }
            else
            {
                return DisableHooker();
            }
        }
        else if (state == 0)
        {
            if (hooked)
            {
                return DisableHooker();
            }
            return true;
        }
        else if (state == 1)
        {
            if (!hooked)
            {
                return EnableHooker();
            }
            else
            {
                std::lock_guard guard(hookerMtx);
                hookerMap[method->methodPointer].silent = silent;
                return true;
            }
        }
        return false;
    }

    namespace {
    struct ObjUpdaterPopupState {
        bool openRequested = false;
        Il2CppObject *owner = nullptr;
        std::shared_ptr<Il2CppObject> ownerLease;
        std::string newText;
        std::string filter;
        std::vector<UpdaterCandidate> candidates;
    };
    ObjUpdaterPopupState &ObjUpdaterState()
    {
        static ObjUpdaterPopupState st;
        return st;
    }
    } // namespace

    void TriggerUpdaterSearchForObject(Il2CppObject *ownerObj, const std::string &newText)
    {
        if (!ownerObj || !ReferenceUI::ObjectReadable(ownerObj)) return;
        std::shared_ptr<Il2CppObject> lease;
        try { lease = Il2cpp::GC::RetainObject(ownerObj); }
        catch (...) { return; }
        Il2CppClass *cls = Il2cpp::GetObjectClass(ownerObj);
        if (!cls) return;
        auto &st = ObjUpdaterState();
        st.owner = ownerObj;
        st.ownerLease = std::move(lease);
        st.newText = newText;
        st.filter.clear();
        st.candidates.clear();
        st.openRequested = true;

        auto *uObjCls = Il2cpp::FindClass("UnityEngine.Object");
        for (auto *c = cls; c; c = Il2cpp::GetClassParent(c)) {
            if (uObjCls && c == uObjCls) break;
            void *iter = nullptr;
            while (auto *m = Il2cpp::GetClassMethods(c, &iter)) {
                if (!m || !m->methodPointer || Il2cpp::GetIsMethodGeneric(m)) continue;
                uint32_t pc = Il2cpp::GetMethodParamCount(m);
                if (pc > 1) continue;
                bool takesStr = false;
                if (pc == 1) {
                    auto *pt = Il2cpp::GetMethodParam(m, 0);
                    if (!pt || !pt->getName() || std::strcmp(pt->getName(), "System.String") != 0) continue;
                    takesStr = true;
                }
                const char *mn = m->getName();
                if (!mn) continue;
                std::string low(mn);
                for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (low.rfind("get_", 0) == 0 || low.rfind(".", 0) == 0) continue;

                int sc = (c == cls ? 20 : 10) + (pc == 0 ? 15 : 5);
                if (low.find("update") != std::string::npos || low.find("refresh") != std::string::npos ||
                    low.find("set_text") != std::string::npos || low.find("settext") != std::string::npos ||
                    low.find("dirty") != std::string::npos || low.find("rebuild") != std::string::npos ||
                    low.find("reload") != std::string::npos || low.find("apply") != std::string::npos ||
                    low.find("forcemeshupdate") != std::string::npos || low.find("text") != std::string::npos ||
                    low.find("sync") != std::string::npos || low.find("redraw") != std::string::npos ||
                    low.find("onenable") != std::string::npos || low.find("onvalidate") != std::string::npos) {
                    sc += 60;
                }
                std::string lbl = std::string(c->getName() ? c->getName() : "Class") + "::" + mn +
                                  (takesStr ? "(string)" : "()");
                st.candidates.push_back({Il2cpp::GetIsMethodStatic(m) ? nullptr : ownerObj,
                                         st.ownerLease, cls, m, takesStr, sc,
                                         sc >= 60 ? "Update candidate" : "Callable method", lbl});
            }
        }
        std::sort(st.candidates.begin(), st.candidates.end(), [](const auto &a, const auto &b) {
            return a.score > b.score;
        });
    }

    void DrawObjectUpdatersPopup()
    {
        auto &st = ObjUpdaterState();
        if (st.openRequested) {
            st.openRequested = false;
            ImGui::OpenPopup("Call String Updater###ObjStrUpdater");
        }
        auto &io = ImGui::GetIO();
        ImGui::SetNextWindowSize({io.DisplaySize.x * .72f, io.DisplaySize.y * .58f}, ImGuiCond_Appearing);
        ImGui::SetNextWindowPos({io.DisplaySize.x * .5f, io.DisplaySize.y * .5f}, ImGuiCond_Appearing, {.5f, .5f});
        bool open = true;
        if (!ImGui::BeginPopupModal("Call String Updater###ObjStrUpdater", &open, ImGuiWindowFlags_NoSavedSettings)) return;

        ImGui::TextWrapped("Updated string value: %s", st.newText.c_str());
        ImGui::SetNextItemWidth(-1);
        Keyboard::InputString("##ObjStrUpdFilter", "Filter update methods on this object...", st.filter);
        std::string fLow = st.filter;
        for (char &ch : fLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        auto invoke = [&](const UpdaterCandidate &cand) {
            try {
                if (cand.owner && (!ReferenceUI::ObjectReadable(cand.owner) || !ReferenceUI::IsUnityObjectAlive(cand.owner))) {
                    AddNotification("Updater", "Target instance is no longer alive.", false, 3);
                    return;
                }
                if (cand.takesStringArg) {
                    Il2CppString *sObj = Il2cpp::NewString(st.newText.c_str());
                    Il2CppObject *args[] = {reinterpret_cast<Il2CppObject *>(sObj)};
                    ReferenceUI::Invoke(cand.method, cand.owner, args, 1, true);
                } else {
                    ReferenceUI::Invoke(cand.method, cand.owner, nullptr, 0, true);
                }
                AddNotification("Updater Called", cand.label, true, 3);
            } catch (const std::exception &e) {
                AddNotification("Updater Error", e.what(), false, 4);
            }
        };

        float listH = std::max(ImGui::GetFontSize() * 6.f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 2.f);
        ImGui::BeginChild("##ObjUpdList", {0, listH}, ImGuiChildFlags_Border);
        for (int i = 0; i < static_cast<int>(st.candidates.size()); ++i) {
            const auto &c = st.candidates[i];
            if (!fLow.empty()) {
                std::string lLow = c.label;
                for (char &ch : lLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lLow.find(fLow) == std::string::npos) continue;
            }
            ImGui::PushID(i);
            if (ImGui::SmallButton("Call")) invoke(c);
            ImGui::SameLine();
            ImGui::TextColored(c.score >= 60 ? WorkspaceUI::Colors().ok : WorkspaceUI::Colors().dim,
                               "%s", c.label.c_str());
            ImGui::PopID();
        }
        if (st.candidates.empty()) ImGui::TextDisabled("No matching 0-arg or 1-string updaters found.");
        ImGui::EndChild();
        if (ImGui::Button("Close", {-1, 0})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
} // namespace Tool
