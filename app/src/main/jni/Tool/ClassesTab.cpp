#include "ClassesTab.h"
#include "Il2cpp/Il2cpp.h"
#include "Tool/AnalysisBridge.h"
#include "Tool/Backups.h"
#include "Tool/Disassembler.h"
#include "Tool/Pseudocode.h"
#include "Tool/Keyboard.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/PatchPresets.h"
#include "Tool/Patcher.h"
#include "Tool/Tool.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unordered_map>
#include "sstream"

extern std::vector<Il2CppImage *> g_Images;
extern Il2CppImage *g_Image;

constexpr int MAX_CLASSES = 500;

int maxLine{5};
std::unordered_map<void *, HookerData> hookerMap;
std::mutex hookerMtx;

#ifndef USE_FRIDA
void hookerHandler(void *address, DobbyRegisterContext *ctx)
{
    std::lock_guard guard(hookerMtx);
    if (hookerMap.find(address) != hookerMap.end())
    {
        auto &hookerData = hookerMap[address];
        hookerData.hitCount++;
        hookerData.time = 1.f;

        auto name = hookerData.method->getName();
        char buffer[128]{0};
        std::snprintf(buffer, sizeof(buffer), "%p | %s", (void *)hookerData.method->getAbsAddress(), name ? name : "?");
        if (!HookerData::visited.empty())
        {
            // auto &back = HookerData::visited.back();
            // if (back.name == name)
            // {
            //     back.goneTime = 10.f;
            //     back.time = 2.f;
            //     back.hitCount++;
            //     return;
            // }
            int i = 0;
            for (auto it = HookerData::visited.rbegin(); it != HookerData::visited.rend(); ++it)
            {
                if (i >= maxLine)
                {
                    break;
                }
                if (it->name == buffer)
                {
                    it->goneTime = 10.f;
                    it->time = 2.f;
                    it->hitCount++;
                    return;
                }
                i++;
            }
        }
        HookerData::visited.push_back({buffer, 2.f, 10.f, 0});
        // LOGD("%s", hookerData.method->getName());
    }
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

ClassesTab::ClassesTab()
{
    selectedImage = g_Image;

    for (int i = 0; i < g_Images.size(); i++)
    {
        if (g_Images[i] == selectedImage)
        {
            selectedImageIndex = i;
            break;
        }
    }
    classes = selectedImage->getClasses();
    filteredClasses = classes;
}

ClassesTab::Paths &ClassesTab::getJsonPaths(Il2CppObject *object)
{
    return dataMap[object].second;
}

void ClassesTab::setJsonObject(Il2CppObject *object)
{
    // std::vector<uintptr_t> visited{};
    // dataMap[object].first = object->dump(visited, 9999);
    dataMap[object].first = object->dump({});

    tabMap.emplace(object, true);
}

ClassesTab::Json &ClassesTab::getJsonObject(Il2CppObject *object)
{
    return dataMap[object].first.second;
}

void ClassesTab::ImGuiObjectSelector(int id, Il2CppClass *klass, const char *prefix,
                                     std::function<void(Il2CppObject *)> onSelect, bool canNew)
{
    ImGui::PushID(id);
    static std::unordered_map<void *, bool> scanState;
    auto &scanning = scanState[klass];
    if (ImGui::Button("Scan objects class ini"))
    {
        scanning = true;
        std::thread(
            [&scanning](Il2CppClass *klass)
            {
                objectMap[klass] = Il2cpp::GC::FindObjects(klass);
                scanning = false;
            },
            klass)
            .detach();
    }
    ImGui::PopID();
    // T32: size these children from the PANE hosting this selector, not
    // the screen — in the split detail pane (~371 px on a 720 px phone)
    // DisplaySize/1.4 overflowed the pane. Fall back to the screen only
    // when no content region is available yet (width/height <= 0).
    float width = ImGui::GetContentRegionAvail().x;
    float height = ImGui::GetContentRegionAvail().y;
    if (width <= 0.0f)
        width = ImGui::GetIO().DisplaySize.x;
    if (height <= 0.0f)
        height = ImGui::GetIO().DisplaySize.y;
    // FIXME: DRY!!
    {
        auto &objects = objectMap[klass];
        ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
        ImGui::BeginChild("##ScrollingObjects", ImVec2(width / 1.4f, 0), ImGuiChildFlags_AutoResizeY);
        {
            ImGui::SeparatorText("Result Object");
            if (objects.empty())
            {
                if (scanning)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(50, 255, 50, 255));
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
                }
                if (scanning)
                {
                    ImGui::Text("Scanning...");
                }
                else
                {
                    ImGui::Text("Nothing...");
                }
                ImGui::PopStyleColor();
            }
            else
            {
                if (objects.size() > 100)
                {
                    ImGui::Text("Showing 100 of %zu objects", objects.size());
                }
                for (auto it = objects.begin(); it != (objects.size() > 100 ? objects.begin() + 100 : objects.end());)
                {
                    auto object = *it;
                    char buff[64];
                    std::snprintf(buff, sizeof(buff), "%s [%p]", prefix ? prefix : "?", object);
                    auto size = ImGui::GetWindowSize();
                    if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                    {
                        onSelect(object);
                    }
                    ImGui::SetItemTooltip("%s", object->klass->getName());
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
        std::snprintf(buffer, sizeof(buffer), "Inherited from %s", klass && klass->getName() ? klass->getName() : "?");
        if (ImGui::CollapsingHeader(buffer))
        {
            ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0), ImVec2(-1, height / 3));
            ImGui::BeginChild("##ScrollingInheritedObjects", ImVec2(width / 1.4f, 0), ImGuiChildFlags_AutoResizeY);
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
                            std::snprintf(buff, sizeof(buff), "%s [%p]", setKlass && setKlass->getName() ? setKlass->getName() : "?", object);
                            auto size = ImGui::GetWindowSize();
                            if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                            {
                                onSelect(object);
                            }
                            ImGui::SetItemTooltip("%s", object->klass->getName());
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
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
                    ImGui::Text("Nothing...");
                    ImGui::PopStyleColor();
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
            ImGui::BeginChild("##ScrollingSavedObjects", ImVec2(width / 1.4f, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Saved Objects");
                if (objects.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
                    ImGui::Text("Nothing...");
                    ImGui::PopStyleColor();
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        std::snprintf(buff, sizeof(buff), "%s [%p]", klass && klass->getName() ? klass->getName() : "?", object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", object->klass->getName());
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
            ImGui::BeginChild("##ScrollingCollectedObjects", ImVec2(width / 1.4f, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Collected Objects");
                if (objects.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
                    ImGui::Text("Nothing...");
                    ImGui::PopStyleColor();
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        std::snprintf(buff, sizeof(buff), "%s [%p]", klass && klass->getName() ? klass->getName() : "?", object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", object->klass->getName());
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
    //     if (ImGui::Button("New"))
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
            ImGui::BeginChild("##ScrollingNewObjects", ImVec2(width / 1.4f, 0), ImGuiChildFlags_AutoResizeY);
            {
                // ImGui::SeparatorText("Created Objects");
                if (objects.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
                    ImGui::Text("Nothing...");
                    ImGui::PopStyleColor();
                }
                else
                {
                    for (auto it = objects.begin(); it != objects.end();)
                    {
                        auto object = *it;
                        char buff[64];
                        std::snprintf(buff, sizeof(buff), "%s [%p]", prefix ? prefix : "?", object);
                        auto size = ImGui::GetWindowSize();
                        if (ImGui::Button(buff, ImVec2(size.x / 1.5, 0)))
                        {
                            onSelect(object);
                        }
                        ImGui::SetItemTooltip("%s", object->klass->getName());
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
                if (canNew)
                {
                    if (ImGui::Button("New"))
                    {
                        auto newObject = klass->New();
                        newObjectMap[klass].push_back(newObject);
                        if (Il2cpp::GetClassType(klass)->isValueType())
                        {
                            // Il2cpp::GC::KeepAlive(newObject);
                            newObject = (Il2CppObject *)Il2cpp::GetUnboxedValue(newObject);
                        }
                        onSelect(newObject);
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
}

void ClassesTab::CallerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                            Il2CppObject *thiz)
{
    bool methodIsStatic = Il2cpp::GetIsMethodStatic(method);
    auto &params = paramMap[method];
    if (!methodIsStatic && !thiz)
    {
        auto &thisParam = params["this"];
        char thisLabel[128]{0};
        auto *thisClassType = klass ? Il2cpp::GetClassType(klass) : nullptr;
        const char *thisClassName = thisClassType && thisClassType->getName() ? thisClassType->getName() : "?";
        std::snprintf(thisLabel, sizeof(thisLabel), "%s this", thisClassName);
        if (!thisParam.value.empty())
        {
            std::string thisLabelFull = std::string(thisLabel) + " = " + thisParam.value;
            std::snprintf(thisLabel, sizeof(thisLabel), "%s", thisLabelFull.c_str());
        }
        if (ImGui::Button(thisLabel))
        {
            ImGui::OpenPopup("ThisObjectSelector");
        }
        if (ImGui::BeginPopup("ThisObjectSelector"))
        {
            ImGuiObjectSelector(
                ImGui::GetID("ThisObjectSelector"), klass, "this",
                [&thisParam](Il2CppObject *object)
                {
                    char objStr[24]{0};
                    std::snprintf(objStr, sizeof(objStr), "%p", object);
                    thisParam.value = objStr;
                    thisParam.object = object;
                    ImGui::CloseCurrentPopup();
                },
                strcmp(method->getName(), ".ctor") == 0);
            ImGui::EndPopup();
        }
    }
    for (int k = 0; k < paramsInfo.size(); k++)
    {
        auto &[name, type] = paramsInfo[k];

        char paramKey[64]{0};
        std::snprintf(paramKey, sizeof(paramKey), "%p%s%d", method, name ? name : "", k);
        auto &param = params[paramKey];

        char buttonLabel[128]{0};
        std::snprintf(buttonLabel, sizeof(buttonLabel), "%s %s", type && type->getName() ? type->getName() : "?", name ? name : "");
        if (!param.value.empty())
        {
            std::string buttonLabelFull = std::string(buttonLabel) + " = " + param.value;
            std::snprintf(buttonLabel, sizeof(buttonLabel), "%s", buttonLabelFull.c_str());
        }
        ImGui::PushID(k);
        if (ImGui::Button(buttonLabel))
        {
            // T9: `type` comes from getParamsInfo() (Il2cpp::GetMethodParam)
            // with no null check upstream — an unresolvable param type
            // used to crash here (strcmp on a null getName()). The label
            // above is already guarded; the handler must be too.
            const char *paramTypeName = type && type->getName() ? type->getName() : "";
            if (!type)
            {
                callNote = std::string("Tipe parameter '") + (name ? name : "?") +
                           "' tidak diketahui (metadata tak ter-resolve) - tidak bisa diisi.";
            }
            else if (type->isPrimitive() || strcmp(paramTypeName, "System.String") == 0)
            {
                bool isString = strcmp(paramTypeName, "System.String") == 0;
                if (strcmp(paramTypeName, "System.Boolean") == 0)
                {
                    // ImGui::OpenPopup("BooleanSelector");
                    poper.Open("BooleanSelector", [&param](const std::string &result) { param.value = result; });
                }
                else
                {
                    Keyboard::Open(
                        [&param, &isString](const std::string &text)
                        {
                            if (isString)
                            {
                                param.object = Il2cpp::NewString(text.c_str());
                            }
                            param.value = text;
                        });
                }
            }
            else if (type->isEnum())
            {
                poper.Open(
                    "EnumSelector", [&param](const std::string &result) { param.value = result; }, type);
            }
            // else if (!type->isValueType() && !(type->isArray() || type->isList()
            // ||
            //                                    strstr(type->getName(),
            //                                    "System.Object")))
            // else if (!strstr(type->getName(), "System.Object"))
            else
            {
                ImGui::OpenPopup("ParamObjectSelector");
            }
        }
        if (ImGui::BeginPopup("ParamObjectSelector"))
        {
            // T9: `type` may be null (see above); getClass() on a null
            // type is UB, and the selector assumes a live class.
            auto *paramClass = type ? type->getClass() : nullptr;
            if (!paramClass)
            {
                ImGui::TextWrapped("Tipe parameter tidak diketahui - tidak bisa memilih object.");
            }
            else
            {
                ImGuiObjectSelector(ImGui::GetID("ParamObjectSelector"), paramClass, name,
                                    [&param](Il2CppObject *object)
                                    {
                                        char objStr[24]{0};
                                        std::snprintf(objStr, sizeof(objStr), "%p", object);
                                        param.value = objStr;
                                        param.object = object;
                                        ImGui::CloseCurrentPopup();
                                    });
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(30, 200, 25, 128));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(30, 200, 25, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(30, 200, 25, 255));
    // T32: the Call button sized itself from the SCREEN (DisplaySize/2);
    // in the split detail pane that overflowed the pane. Size from the
    // pane's content region instead.
    if (ImGui::Button("Call", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, 0)))
    {
        callNote.clear(); // fresh attempt — a stale note must not linger
        auto paramsInfo = method->getParamsInfo();
        auto params = paramMap[method];
        auto arrayParams = (paramsInfo.size() > 0) ? new Il2CppObject *[paramsInfo.size()] : nullptr;

        bool hasParams = true;
        std::string missingParam; // T8: first param that blocks the call
        Il2CppObject *thisParam = nullptr;
        if (!methodIsStatic && !thiz)
        {
            if (params["this"].value.empty())
            {
                hasParams = false;
                missingParam = "this";
            }
            else
            {
                thisParam = params["this"].object;
                LOGD("this = %s", params["this"].value.c_str());
            }
        }
        else if (thiz)
        {
            thisParam = thiz;
        }

        for (int k = 0; k < paramsInfo.size(); k++)
        {
            auto &[name, type] = paramsInfo[k];

            char paramKey[64]{0};
            std::snprintf(paramKey, sizeof(paramKey), "%p%s%d", method, name ? name : "", k);
            auto &param = params[paramKey];
            // T9: `type`/`getName()` may be null here (getParamsInfo()
            // returns GetMethodParam raw). One null-safe name for the
            // whole chain below; a null type fails the call on screen
            // instead of crashing the UI thread.
            const char *argTypeName = type && type->getName() ? type->getName() : "";
            LOGD("%s %s = %s", argTypeName, name ? name : "?", param.value.c_str());
            if (!param.value.empty())
            {
                if (!type)
                {
                    hasParams = false;
                    if (missingParam.empty())
                        missingParam = std::string(name ? name : "?") + " (tipe tak dikenal)";
                }
                else if ((type->isPrimitive() || type->isEnum()) && !type->getClass())
                {
                    // Primitive/enum conversion boxes via getClass() —
                    // a null class would crash inside box().
                    hasParams = false;
                    if (missingParam.empty())
                        missingParam = std::string(name ? name : "?") + " (class tipe tak ditemukan)";
                }
                else if (strcmp(argTypeName, "System.Int32") == 0)
                {
                    ValueType<int> value{std::stoi(param.value)};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.Int64") == 0)
                {
                    ValueType<long> value{std::stol(param.value)};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.UInt32") == 0)
                {
                    ValueType<unsigned int> value{static_cast<unsigned int>(std::stoul(param.value))};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.UInt64") == 0)
                {
                    ValueType<unsigned long> value{std::stoul(param.value)};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.Single") == 0)
                {
                    ValueType<float> value{std::stof(param.value)};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.Double") == 0)
                {
                    ValueType<double> value{std::stod(param.value)};
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (strcmp(argTypeName, "System.Boolean") == 0)
                {
                    ValueType<int> value{param.value == "True" ? 1 : 0}; // using true/false sometimes causing
                                                                         // crash for me, don't know why
                    auto boxedValue = value.box(type->getClass());
                    arrayParams[k] = boxedValue;
                }
                else if (type->isEnum())
                {
                    // UNITY-AUDIT §4.3(a): param.value diketik user; nama
                    // enum salah -> getField() null -> nilai sampah.
                    auto enumClass = type->getClass();
                    auto enumField = enumClass ? enumClass->getField(param.value.c_str()) : nullptr;
                    if (!enumField)
                    {
                        LOGE("Enum field not found: %s", param.value.c_str());
                        hasParams = false;
                        if (missingParam.empty())
                            missingParam =
                                std::string(name ? name : "?") + " (nilai enum tak dikenal)";
                        break;
                    }
                    arrayParams[k] = enumField->getStaticValue<ValueType<int>>().box(type->getClass());
                }
                else if (strcmp(argTypeName, "System.String") == 0)
                {
                    arrayParams[k] = Il2cpp::NewString(param.value.c_str());
                }
                else if (param.object)
                {
                    arrayParams[k] = param.object;
                }
                else
                {
                    LOGD("Unhandled type: %s %s", argTypeName, name ? name : "?");
                }
            }
            else
            {
                hasParams = false;
                if (missingParam.empty())
                    missingParam = name ? name : "?";
            }
        }
        if (hasParams)
        {
            Il2CppObject *result = nullptr;
            if (strcmp(method->getName(), ".ctor") != 0 && thisParam &&
                Il2cpp::GetClassType(thisParam->klass)->isValueType())
            {
                auto thizz = Il2cpp::GetUnboxedValue(thisParam);
                result = Il2cpp::RuntimeInvokeConvertArgs(method, thizz, arrayParams, paramsInfo.size());
            }
            else
            {
                result = Il2cpp::RuntimeInvokeConvertArgs(method, thisParam, arrayParams, paramsInfo.size());
            }
            LOGPTR(result);
            if (result && strcmp(method->getName(), ".ctor") != 0)
            {
                // UNITY-AUDIT §4.3(b): result->klass bisa null -> guard
                // sebelum strcmp(getName()) — getName() null = crash.
                auto resultType = result->klass ? Il2cpp::GetClassType(result->klass) : nullptr;
                if (!resultType)
                {
                    callResults.at(method).push_back({"(null-result-type)", nullptr});
                }
                else if (resultType->isPrimitive())
                {
                    std::vector<uintptr_t> visited;
                    auto j = result->dump(visited, 1);
                    callResults.at(method).push_back(std::pair{j.begin().value().dump(), nullptr});
                }
                else if (strcmp(resultType->getName(), "System.String") == 0)
                {
                    callResults.at(method).push_back({((Il2CppString *)result)->to_string(), nullptr});
                }
                else if (resultType->isEnum())
                {
                    callResults.at(method).push_back(
                        {result->invoke_method<Il2CppString *>("ToString")->to_string(), nullptr});
                }
                else
                {
                    if (resultType->isValueType())
                    {
                        Il2cpp::GC::KeepAlive(result); // does this actually work?
                    }
                    auto toString = result->klass->getMethod("ToString", 0);
                    if (toString)
                    {
                        Il2CppString *str = nullptr;
                        if (resultType->isValueType())
                        {
                            auto thizz = Il2cpp::GetUnboxedValue(result);
                            // str = toString->invoke_static<Il2CppString *>(thizz);
                            str = (Il2CppString *)Il2cpp::RuntimeInvokeConvertArgs(toString, thizz, nullptr, 0);
                        }
                        else
                        {
                            str = toString->invoke_static<Il2CppString *>(result);
                        }
                        if (str)
                        {
                            callResults.at(method).push_back({str->to_string(), result});
                        }
                        else
                        {
                            callResults.at(method).push_back({"the call returned null", result});
                        }
                    }
                    else
                    {
                        char resultStr[24]{0};
                        std::snprintf(resultStr, sizeof(resultStr), "%p", result);
                        callResults.at(method).push_back({resultStr, result});
                    }
                }
                savedSet[resultType->getClass()].insert(result);
                // setJsonObject(result);
            }
            else
            {
                callResults.at(method).push_back({"the call returned null", nullptr});
            }
        }
        else
        {
            LOGE("Not all params are set!");
            // T8: the old feedback was logcat-only — the button looked
            // dead. Say on screen which parameter blocks the call.
            callNote = "Parameter belum lengkap" +
                       (missingParam.empty() ? std::string(": isi semua parameter dulu.")
                                             : ": '" + missingParam + "' belum diisi.");
        }
        if (arrayParams)
            delete[] arrayParams;
    }
    ImGui::PopStyleColor(3);
    // T8: persistent on-screen note (cleared at the top of the next
    // Call attempt, set again only if that attempt fails).
    if (!callNote.empty())
    {
        ImGui::TextWrapped("%s", callNote.c_str());
    }
    if (!callResults.at(method).empty())
    {
        ImGui::Separator();
        ImGui::Text("Call Results:");
        for (auto [callResult, object] : callResults.at(method))
        {
            if (object)
            {
                if (ImGui::Button(callResult.c_str()))
                {
                    setJsonObject(object);
                }
            }
            else
            {
                ImGui::Text("%s", callResult.c_str());
            }
            ImGui::Separator();
        }
        // ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(200, 30, 25, 128));
        // ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(200, 30, 25,
        // 255)); ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(200, 30, 25,
        // 255)); if (ImGui::Button("Clear##CallResults",
        //                   ImVec2(ImGui::GetIO().DisplaySize.x / 3.f, 0)))
        // {
        //     callResults.at(method).clear();
        // }
        // ImGui::PopStyleColor(3);
    }
}

bool ClassesTab::isMethodHooked(MethodInfo *method)
{
    return hookerMap.find(method->methodPointer) != hookerMap.end();
}

void ClassesTab::PatcherView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                             Il2CppObject *thiz)
{
    {
        if (isMethodHooked(method))
        {
            ImGui::TextColored(ImVec4(1, 0, 0, 1), "Can't patch while hooked!");
            return;
        }
    }

    auto &o = oMap[method];
    auto type = method->getReturnType();
    // T2: getReturnType() can be null (unresolved metadata, harness F17).
    // The old code guarded ONLY the Auto-Detect block and dereferenced
    // `type` in the manual gate, the Void check and the popup handler.
    // Every use below goes through these null-safe locals instead.
    const char *retName = type && type->getName() ? type->getName() : "";
    const bool retIsEnum = type && type->isEnum();
    const bool retBool = strcmp(retName, "System.Boolean") == 0;
    const bool retInt = strcmp(retName, "System.Int16") == 0 || strcmp(retName, "System.Int32") == 0 ||
                        strcmp(retName, "System.Int64") == 0 || strcmp(retName, "System.UInt16") == 0 ||
                        strcmp(retName, "System.UInt32") == 0 || strcmp(retName, "System.UInt64") == 0;
    const bool retIntOrEnum = retInt || retIsEnum;
    const bool retFloat = strcmp(retName, "System.Single") == 0 || strcmp(retName, "System.Double") == 0;
    const bool retString = strcmp(retName, "System.String") == 0;
    const bool retVoid = strcmp(retName, "System.Void") == 0;
    // --- Auto-Detect (Agent B) ---
    // Preset hanya di-apply bila kind-nya cocok dengan keluarga return
    // type method ini (bool/int/float/string/void); preset yang tidak
    // cocok dilewati diam-diam (tombol Apply tidak berbuat apa-apa).
    // Penyimpangan dari snippet notes-b: snippet asli tidak menyaring
    // ReturnFloat pada method int (dan sebaliknya) — di sini diadaptasi
    // (int<->float dikonversi) dan Nop/RetOnly hanya untuk method void.
    {
        // HARNESS (30 Nov, fix round 2, F17): getReturnType() can return
        // null (unresolved metadata) — the old code called type->getName()
        // / type->isEnum() unconditionally. Unknown type reads as "" and
        // no preset matches, instead of a null deref in the UI thread.
        // (T2: the locals above are shared with the manual gate below.)
        auto matches = PatchPresets::Detect(method);
        if (!matches.empty())
        {
            ImGui::Separator();
            ImGui::Text("Auto-Detect:");
            for (auto &m : matches)
            {
                ImGui::PushID(m.preset->id);
                char label[128]{0};
                snprintf(label, sizeof(label), "%s (%d)", m.preset->title, m.score);
                if (ImGui::Button(label))
                {
                    if (o.bytes.empty())
                    {
                        Patcher p{method};
                        bool applied = false;
                        switch (m.preset->kind)
                        {
                        case PatchPresets::PatchKind::ReturnTrue:
                            if (retBool)
                            {
                                p.movBool(true);
                                applied = true;
                            }
                            break;
                        case PatchPresets::PatchKind::ReturnFalse:
                            if (retBool)
                            {
                                p.movBool(false);
                                applied = true;
                            }
                            break;
                        case PatchPresets::PatchKind::ReturnInt:
                            if (retIntOrEnum)
                            {
                                if (strcmp(retName, "System.Int64") == 0 ||
                                    strcmp(retName, "System.UInt64") == 0)
                                    p.movInt64(m.preset->intValue);
                                else
                                    p.movInt32((int32_t)m.preset->intValue);
                                applied = true;
                            }
                            else if (retFloat)
                            {
                                p.movFloat((float)m.preset->intValue);
                                applied = true;
                            }
                            break;
                        case PatchPresets::PatchKind::ReturnFloat:
                            if (retFloat)
                            {
                                p.movFloat((float)m.preset->floatValue);
                                applied = true;
                            }
                            else if (retIntOrEnum)
                            {
                                p.movInt32((int32_t)m.preset->floatValue);
                                applied = true;
                            }
                            break;
                        case PatchPresets::PatchKind::ReturnStringEmpty:
                            if (retString)
                            {
                                p.movPtr(nullptr);
                                applied = true;
                            }
                            break;
                        case PatchPresets::PatchKind::Nop:
                        case PatchPresets::PatchKind::RetOnly:
                            if (retVoid)
                                applied = true; // ret() saja, tanpa mov
                            break;
                        }
                        if (applied)
                        {
                            p.ret();
                            o.bytes = p.patch();
                            o.text = m.preset->title;
                            patcherNote.clear();
                        }
                        else
                        {
                            // T6: the old code silently did nothing when
                            // the preset kind did not match the return
                            // type — say why on screen instead.
                            patcherNote = std::string("Preset '") + m.preset->title +
                                          "' tidak cocok untuk return type " +
                                          (retName[0] ? retName : "(tak diketahui)") + ".";
                        }
                    }
                    else
                    {
                        // T6: already patched — another preset cannot
                        // apply until Restore.
                        patcherNote = "Method ini sudah ter-patch - Restore dulu sebelum memakai preset lain.";
                    }
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%s", m.reason.c_str());
                ImGui::SameLine();
                // T30: same label as the analysis panel's button, but a
                // different source (this preset, not the analysis).
                // G11 (SWEEP, tindak lanjut F3): AddFeature kini mengembalikan
                // bool + alasan — tampilkan hasilnya, jangan diam.
                if (ImGui::Button("Add preset ke Mod Menu"))
                {
                    std::string addReason;
                    if (ModMenuGenerator::AddFeature(method, m.preset->id, "", &addReason))
                    {
                        // (D3b, fix round 3): jalur Patcher dulu tidak
                        // menyimpan backup padahal teks Backups mengklaim
                        // tiap "Add to Mod Menu" membuat backup.
                        Backups::SaveBackupForMethod(method);
                        patcherNote = "Ditambahkan ke Mod Menu: " + std::string(method->getName());
                    }
                    else
                        patcherNote = "Gagal tambah ke Mod Menu: " + addReason;
                }
                ImGui::PopID();
            }
            if (!patcherNote.empty())
            {
                ImGui::TextWrapped("%s", patcherNote.c_str());
            }
            ImGui::Separator();
        }
    }
    // T2/T7: null-safe gate over the hoisted locals. System.Double joins
    // the manual gate — it was Auto-Detect-only before, so a Double
    // method fell through to "Not supported!".
    if (retIntOrEnum || retFloat || retBool || retString)
    {
        if (ImGui::Button("Patch return value"))
        {
            ImGui::OpenPopup("HookReturnValuePopup");
        }
        if (!o.text.empty())
        {
            ImGui::SameLine();
            ImGui::Text("-> %s", o.text.c_str());
        }
    }
    else if (retVoid)
    {
        if (o.bytes.empty())
        {
            if (ImGui::Button("NOP"))
            {
                Patcher p{method};
                p.ret();
                o.bytes = p.patch();
            }
        }
        else
        {
            if (ImGui::Button("Restore"))
            {
                // UNITY-AUDIT §4.3(c): methodPointer null (method tanpa
                // kode) atau bytes kosong -> memcpy(null) crash.
                if (method && method->methodPointer && !o.bytes.empty())
                {
                    memcpy(method->methodPointer, o.bytes.data(), o.bytes.size());
                    o.bytes.clear();
                    o.text.clear();
                }
                else
                {
                    LOGE("Restore skipped: no valid patch bytes for %s",
                         method ? (method->getName() ? method->getName() : "(null)") : "(null-method)");
                }
            }
        }
    }
    else if (!type)
    {
        // T2: unknown return type — neither the manual gate nor Void
        // matched, but that is not "unsupported", it is unknown.
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
        ImGui::TextWrapped("Return type tidak diketahui - tidak bisa di-patch.");
        ImGui::PopStyleColor();
    }
    else
    {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 50, 50, 255));
        ImGui::Text("Not supported!");
        ImGui::PopStyleColor();
    }
    if (ImGui::BeginPopup("HookReturnValuePopup"))
    {
        ImGui::Text("Change return value");
        // T7: a Double patch is built with movFloat (float precision) —
        // there is no Patcher::movDouble. Say so before the user types.
        if (strcmp(retName, "System.Double") == 0)
        {
            ImGui::TextDisabled("Double - nilai dibatasi presisi float.");
        }
        ImGui::PushID(type);
        char label[64]{0};
        if (!o.bytes.empty())
        {
            std::snprintf(label, sizeof(label), "%s", "Restore");
        }
        else
        {
            std::snprintf(label, sizeof(label), "%s", type && type->getName() ? type->getName() : "?");
        }
        if (ImGui::Button(label))
        {
            if (!o.bytes.empty())
            {
                // UNITY-AUDIT §4.3(c): guard seperti tombol Restore di atas.
                if (method && method->methodPointer)
                {
                    memcpy(method->methodPointer, o.bytes.data(), o.bytes.size());
                    o.bytes.clear();
                    o.text.clear();
                }
                else
                {
                    LOGE("Restore skipped: no valid patch bytes for %s",
                         method ? (method->getName() ? method->getName() : "(null)") : "(null-method)");
                }
            }
            else
            {
                // T2: null-safe gate over the hoisted locals (the old code
                // dereferenced type->getName() here). Enum has its own
                // branch below, so it is excluded from this one.
                if ((retInt && !retIsEnum) || retFloat || retBool || retString)
                {
                    if (retBool)
                    {
                        poper.Open("BooleanSelector",
                                   [method](const std::string &b)
                                   {
                                       using namespace asmjit;
                                       Patcher p{method};
                                       bool value = b == "True";
                                       p.movBool(value);
                                       p.ret();

                                       if (oMap[method].bytes.empty())
                                       {
                                           oMap[method].bytes = p.patch();
                                           oMap[method].text = b;
                                       }
                                       else
                                       {
                                           LOGE("oMap is not empty for %s", method->getName());
                                       }
                                   });
                    }
                    else
                    {
                        auto typ = type;
                        auto m = method;
                        Keyboard::Open(
                            [typ, method = m](const std::string &text)
                            {
                                // T2: typ is the captured return type — it
                                // can only be null if the gate above let a
                                // null type through (it cannot), but a
                                // moved-from/empty capture must still not
                                // crash the keyboard callback.
                                if (!typ || !typ->getName())
                                    return;
                                auto isString = strcmp(typ->getName(), "System.String") == 0;
                                if (text.empty())
                                    return;

                                auto type = typ;
                                Patcher p{method};
                                // auto &assembler = p.assembler;
                                if (strcmp(type->getName(), "System.Int16") == 0)
                                {
                                    int16_t value = std::stoi(text);
                                    p.movInt16(value);
                                }
                                else if (strcmp(type->getName(), "System.UInt16") == 0)
                                {
                                    unsigned short value = std::stoi(text);
                                    p.movUInt16(value);
                                }
                                else if (strcmp(type->getName(), "System.Int32") == 0)
                                {
                                    int value{std::stoi(text)};
                                    p.movInt32(value);
                                }
                                else if (strcmp(type->getName(), "System.UInt32") == 0)
                                {
                                    unsigned int value{static_cast<unsigned int>(std::stoul(text))};
                                    p.movUInt32(value);
                                }
                                else if (strcmp(type->getName(), "System.Int64") == 0)
                                {
                                    long value{std::stol(text)};
                                    p.movInt64(value);
                                }
                                else if (strcmp(type->getName(), "System.UInt64") == 0)
                                {
                                    unsigned long value{std::stoul(text)};
                                    p.movUInt64(value);
                                }
                                else if (strcmp(type->getName(), "System.Single") == 0)
                                {
                                    float value = std::stof(text);
                                    p.movFloat(value);
                                }
                                else if (strcmp(type->getName(), "System.Double") == 0)
                                {
                                    // T7: there is no Patcher::movDouble,
                                    // so a Double patch is built with
                                    // movFloat. On AArch64 a write to s0
                                    // zero-extends d0, so the returned
                                    // double is exactly (double)(float)value
                                    // — a correct value at float precision
                                    // (same as Auto-Detect ReturnFloat on a
                                    // Double method). NOT verified on a
                                    // real Double method yet — see report.
                                    double value = std::stod(text);
                                    p.movFloat((float)value);
                                }
                                else if (isString)
                                {
                                    p.movPtr(Il2cpp::NewString(text.c_str()));
                                }

                                p.ret();

                                if (oMap[method].bytes.empty())
                                {
                                    oMap[method].bytes = p.patch();
                                    oMap[method].text = text;
                                }
                                else
                                {
                                    LOGE("oMap is not empty for %s", method->getName());
                                }
                            });
                    }
                }
                else if (retIsEnum)
                {
                    poper.Open(
                        "EnumSelector",
                        [method, type](const std::string &result)
                        {
                            auto enumClass = type->getClass();
                            auto enumField = enumClass ? enumClass->getField(result.c_str()) : nullptr;
                            if (!enumField)
                            {
                                LOGE("Enum field not found: %s", result.c_str());
                                return;
                            }
                            int value = enumField->getStaticValue<int>();

                            using namespace asmjit;
                            Patcher p{method};
                            p.movInt16(value);
                            p.ret();

                            if (oMap[method].bytes.empty())
                            {
                                oMap[method].bytes = p.patch();
                                oMap[method].text = result;
                            }
                            else
                            {
                                LOGE("oMap is not empty for %s", method->getName());
                            }
                        },
                        type);
                }
            }
        }
        // if (ImGui::BeginPopup("BooleanSelector"))
        // {
        //     if (ImGui::Button("True"))
        //     {
        //         using namespace asmjit;
        //         Patcher p{method};
        //         p.movBool(true);
        //         p.ret();

        //         if (oMap[method].bytes.empty())
        //         {
        //             oMap[method].bytes = p.patch();
        //             oMap[method].text = "True";
        //         }
        //         else
        //         {
        //             LOGE("oMap is not empty for %s", method->getName());
        //         }

        //         ImGui::CloseCurrentPopup();
        //     }
        //     if (ImGui::Button("False"))
        //     {
        //         using namespace asmjit;
        //         Patcher p{method};
        //         p.movBool(false);
        //         p.ret();

        //         if (oMap[method].bytes.empty())
        //         {
        //             oMap[method].bytes = p.patch();
        //             oMap[method].text = "False";
        //         }
        //         else
        //         {
        //             LOGE("oMap is not empty for %s", method->getName());
        //         }
        //         ImGui::CloseCurrentPopup();
        //     }
        //     ImGui::EndPopup();
        // }
        // // ImGui::SetNextWindowSize(ImVec2(0, io.DisplaySize.y / 3.f));
        // ImGui::SetNextWindowSizeConstraints(ImVec2(-1, 0.f), ImVec2(-1, io.DisplaySize.y / 3.f));
        // if (ImGui::BeginPopup("EnumSelector")) // assume the current type is enum
        // {
        //     auto klass = type->getClass();
        //     for (auto field : klass->getFields())
        //     {
        //         auto fieldType = field->getType();
        //         if (Il2cpp::GetTypeIsStatic(fieldType) ||
        //             Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC)
        //         {
        //             auto fieldName = field->getName();
        //             if (ImGui::Button(fieldName))
        //             {
        //                 int value = type->getClass()->getField(fieldName)->getStaticValue<int>();

        //                 using namespace asmjit;
        //                 Patcher p{method};
        //                 p.movInt16(value);
        //                 p.ret();

        //                 if (oMap[method].bytes.empty())
        //                 {
        //                     oMap[method].bytes = p.patch();
        //                     oMap[method].text = fieldName;
        //                 }
        //                 else
        //                 {
        //                     LOGE("oMap is not empty for %s", method->getName());
        //                 }
        //                 ImGui::CloseCurrentPopup();
        //             }
        //         }
        //     }
        //     ImGui::EndPopup();
        // }
        ImGui::PopID();
        ImGui::EndPopup();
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
}

void ClassesTab::HookerView(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                            Il2CppObject *thiz)
{
    {
        bool patched = oMap[method].bytes.empty() == false;
        if (patched)
        {
            ImGui::TextColored(ImVec4(1, 0, 0, 1), "Can't hook while patched!");
            return;
        }
    }
    auto it = hookerMap.find(method->methodPointer);
    bool hooked = it != hookerMap.end();
    char label[16];
    if (!hooked)
    {
        std::snprintf(label, sizeof(label), "Trace method");
    }
    else
    {
        std::snprintf(label, sizeof(label), "Untrace method");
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
        auto &backtraced = it->second.backtraced;
        if (!it->second.backtracing)
        {
            if (ImGui::Button("Backtrace"))
            {
                it->second.backtracing = true;
            }
        }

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
                ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(50, 255, 100, 255));
                ImGui::Separator();
                ImGui::PopStyleColor();
            }
        }
    }
}

bool ClassesTab::MethodViewer(Il2CppClass *klass, MethodInfo *method, const MethodParamList &paramsInfo,
                              Il2CppObject *thiz, bool includeInflated)
{
    // UNITY-AUDIT §4.3(g): method datang dari seleksi UI (biasanya
    // non-null), tapi satu guard di sini menutup semua deref di bawah.
    if (!method)
        return false;
    bool zeroPointer = method->methodPointer == nullptr;

    if (callResults.find(method) == callResults.end())
    {
        callResults.emplace(method, (size_t)5);
    }

    bool methodIsStatic = Il2cpp::GetIsMethodStatic(method);

    char treeLabel[512]{0};
    auto *retType = method->getReturnType();
    const char *retName = retType && retType->getName() ? retType->getName() : "?";
    const char *methodName = method->getName() ? method->getName() : "?";
    std::snprintf(treeLabel, sizeof(treeLabel), "%s %s(%zu)###", retName, methodName, paramsInfo.size());
    int pushedColor = 0;
    if (methodIsStatic)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 200, 100, 255));
        pushedColor++;
        Util::prependStringToBufferSized(treeLabel, sizeof(treeLabel), "static ");
    }
    bool patched = oMap[method].bytes.empty() == false;
    bool hooked = hookerMap.find(method->methodPointer) != hookerMap.end();
    // sprintf(treeLabel, "%s##%p", treeLabel, method + j);
    if (zeroPointer)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 100, 100, 255));
        pushedColor++;
    }
    if (patched || hooked)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(25, 255, 125, 255));
        pushedColor++;
        if (hooked)
        {
            int hitCount = hookerMap[method->methodPointer].hitCount;
            char hitLabel[64]{0};
            std::snprintf(hitLabel, sizeof(hitLabel), "Hit Count %d | ", hitCount);
            Util::prependStringToBufferSized(treeLabel, sizeof(treeLabel), hitLabel);
        }
        else if (patched)
        {
            auto text = oMap[method].text;
            if (!text.empty())
            {
                char buff[64]{0};
                std::snprintf(buff, sizeof(buff), "Returns %s | ", text.c_str());
                Util::prependStringToBufferSized(treeLabel, sizeof(treeLabel), buff);
            }
        }
    }
    // WS8: the open state is member state (openMethods), NOT ImGui's
    // path-dependent TreeNode storage — the ID stack differs between
    // split ("ClassDetail") and no-split ("Child" + CollapsingHeader),
    // so without this a method opened in one mode closes on toggle.
    const bool wantOpen = openMethods.count(method) != 0;
    ImGui::SetNextItemOpen(wantOpen);
    bool state = ImGui::TreeNode(treeLabel);
    if (state != wantOpen)
    {
        if (state)
            openMethods.insert(method);
        else
            openMethods.erase(method);
    }
    if (state)
    {
        if (pushedColor)
        {
            ImGui::PopStyleColor(pushedColor);
            pushedColor = 0;
        }

        if (ImGui::BeginTabBar("##methoder"))
        {
            // WS8: re-apply the stored sub-tab once after a split
            // toggle — ImGui's tab selection is keyed by the
            // path-dependent tab-bar ID, so it resets to Caller on
            // toggle without this. The flag is one-shot (cleared at
            // the end of Draw()); a user click on another tab is
            // recorded below and wins on later frames.
            const int storedTab = methodActiveTab.count(method) ? methodActiveTab[method] : 0;
            const ImGuiTabItemFlags sel0 =
                (restoreMethodTabs && storedTab == 0) ? ImGuiTabItemFlags_SetSelected : 0;
            const ImGuiTabItemFlags sel1 =
                (restoreMethodTabs && storedTab == 1) ? ImGuiTabItemFlags_SetSelected : 0;
            const ImGuiTabItemFlags sel2 =
                (restoreMethodTabs && storedTab == 2) ? ImGuiTabItemFlags_SetSelected : 0;
            const ImGuiTabItemFlags sel3 =
                (restoreMethodTabs && storedTab == 3) ? ImGuiTabItemFlags_SetSelected : 0;
            if (ImGui::BeginTabItem("Caller", nullptr, sel0))
            {
                methodActiveTab[method] = 0;
                CallerView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Patcher", nullptr, sel1))
            {
                methodActiveTab[method] = 1;
                PatcherView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Tracer", nullptr, sel2))
            {
                methodActiveTab[method] = 2;
                HookerView(klass, method, paramsInfo, thiz);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Opcode", nullptr, sel3))
            {
                methodActiveTab[method] = 3;
                // Tab Opcode 4-pane ala IDA (Workstream 4, REDESIGN §14):
                // Disassembly | Pseudocode | Hex View | Strings.
                if (method->methodPointer)
                {
                    auto insns = Disassembler::Disassemble(method->methodPointer);
                    auto rawBytes = Disassembler::ReadBytes(method->methodPointer);
                    if (ImGui::BeginTabBar("##opcodeViews"))
                    {
                        if (ImGui::BeginTabItem("Disassembly"))
                        {
                            std::string text = Disassembler::Format(insns);
                            ImGui::TextWrapped("Capstone: %s",
                                        Disassembler::Available()
                                            ? "OK (via Frida)"
                                            : "tidak tersedia - dekoder ARM64 minimal");
                            ImGui::TextUnformatted(text.c_str());
                            if (ImGui::Button("Copy"))
                            {
                                ImGui::SetClipboardText(text.c_str());
                            }
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("Pseudocode"))
                        {
                            // Nama fungsi/string HANYA yang diketahui:
                            // nama method ini + nama parameter. Target BL
                            // yang tidak dikenal jadi sub_XXXXXXX; string
                            // yang dirujuk ADRP dari luar byte method
                            // TIDAK ter-resolve (lihat REDESIGN §14).
                            Pseudocode::Options popt;
                            popt.funcName = method->getName() ? method->getName() : "";
                            auto retType = method->getReturnType();
                            popt.returnType = retType && retType->getName() ? retType->getName() : "";
                            for (const auto &[pname, ptype] : paramsInfo)
                                popt.paramNames.emplace_back(pname ? pname : "");
                            auto lines = Pseudocode::Build(insns, popt);
                            ImGui::TextWrapped("Pseudo-C perkiraan (lifter satu-pass) - "
                                                "bukan decompiler IDA.");
                            Pseudocode::Draw(lines);
                            if (ImGui::Button("Copy"))
                            {
                                ImGui::SetClipboardText(Pseudocode::ToPlainText(lines).c_str());
                            }
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("Hex View"))
                        {
                            std::string hex = Disassembler::FormatHexView(rawBytes,
                                                                          (uint64_t)method->methodPointer);
                            ImGui::TextUnformatted(hex.c_str());
                            if (ImGui::Button("Copy"))
                            {
                                ImGui::SetClipboardText(hex.c_str());
                            }
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("Strings"))
                        {
                            auto strings = Disassembler::FindStrings(rawBytes,
                                                                     (uint64_t)method->methodPointer);
                            if (strings.empty())
                            {
                                ImGui::TextWrapped("Tidak ada string ASCII (>= 4 karakter) "
                                                    "di byte method ini.");
                                ImGui::TextWrapped("String yang dirujuk ADRP dari luar "
                                                    "method tidak tampil di sini.");
                            }
                            else
                            {
                                for (const auto &s : strings)
                                    ImGui::Text("0x%012llX: \"%s\"",
                                              (unsigned long long)s.address, s.text.c_str());
                            }
                            ImGui::EndTabItem();
                        }
                        ImGui::EndTabBar();
                    }
                    // Jembatan analisis -> generator (Workstream 5, REDESIGN §15.2):
                    // method yang sedang dibuka -> saran patch -> Add to Mod Menu.
                    {
                        static AnalysisBridge::AnalyzedMethod analyzed;
                        static MethodInfo *lastMethod = nullptr;
                        if (lastMethod != method)
                        {
                            analyzed = AnalysisBridge::AnalyzeMethod(method);
                            lastMethod = method;
                        }
                        ImGui::Separator();
                        AnalysisBridge::DrawAnalysisPanel(analyzed);
                    }
                }
                else
                {
                    ImGui::Text("No method pointer");
                }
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
    {
        ImGui::TextDisabled("Class tidak valid.");
        return;
    }
    // WS8: ClassViewer owns its ID scope (PushID(klass) / PopID() here).
    // It used to end with a bare PopID() that popped an ID pushed by
    // the CALLER — the no-split caller pushed PushID(i) (balanced),
    // but the split caller pushed PushID(selectedClass) AND popped
    // again after the call, so every frame with a selected class the
    // ID stack underflowed by one: the "ClassDetail" child ID was
    // popped early and EndChild() then popped the parent ID, shifting
    // every widget ID drawn after the Tools tab for the rest of the
    // frame. Callers now just call ClassViewer(klass).
    ImGui::PushID(klass);
    if (ImGui::Button("Inspect Objects"))
    {
        ImGui::OpenPopup("DumpPopup");
    }
    {
        ImGui::SameLine();
        bool &state = states[klass];
        char label[16]{0};
        if (!state)
            std::snprintf(label, sizeof(label), "Trace class");
        else
            std::snprintf(label, sizeof(label), "Untrace class");
        if (ImGui::Button(label))
        {
            if (!state)
            {
                ImGui::OpenPopup("ConfirmPopup");
            }
            else
            {
                state = false;
                for (auto &[method, paramsInfo] : methodMap[klass])
                {
                    if (!method->methodPointer && !Il2cpp::GetIsMethodInflated(method))
                        continue;

                    Tool::ToggleHooker(method, 0);
                }
            }
        }
        if (ImGui::BeginPopup("ConfirmPopup"))
        {
            ImGui::TextColored(ImVec4(0.8, 0.8, 0, 1), "WARNING: There's a high-risk of crash");
            if (ImGui::Button("Continue?"))
            {
                state = true;
                std::thread hookThread(
                    [this, klass]
                    {
                        for (auto &[method, paramsInfo] : methodMap[klass])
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
    // ImGui::SameLine();
    // if (ImGui::Button("Add to Tracer"))
    // {
    //     tracer.push_back(klass);
    // }
    if (ImGui::BeginPopup("DumpPopup"))
    {
        ImGuiObjectSelector(ImGui::GetID("ObjectSelector"), klass, "Inspect",
                            [this](Il2CppObject *object) { setJsonObject(object); });
        ImGui::EndPopup();
    }
    // T5: the class detail used to show no Fields section and no counts —
    // only methods. Field list comes from class metadata (cheap, per
    // frame for the visible class only); the object count only exists
    // after an "Inspect Objects" scan filled objectMap for this class.
    {
        auto mit = methodMap.find(klass);
        const size_t methodCount = mit != methodMap.end() ? mit->second.size() : klass->getMethods().size();
        const auto fields = klass->getFields();
        auto oit = objectMap.find(klass);
        if (oit != objectMap.end())
        {
            ImGui::Text("Methods: %zu | Fields: %zu | Objects: %zu (di-scan)", methodCount, fields.size(),
                        oit->second.size());
        }
        else
        {
            ImGui::TextWrapped("Methods: %zu | Fields: %zu | Objects: belum di-scan (tekan Inspect Objects)",
                        methodCount, fields.size());
        }
        if (ImGui::CollapsingHeader("Fields"))
        {
            if (fields.empty())
            {
                ImGui::TextDisabled("Tidak ada field.");
            }
            for (auto *field : fields)
            {
                if (!field)
                    continue;
                auto *fieldType = field->getType();
                const char *fieldTypeName = fieldType && fieldType->getName() ? fieldType->getName() : "?";
                ImGui::Text("%s : %s", field->getName() ? field->getName() : "?", fieldTypeName);
            }
        }
    }
    ImGui::Separator();

    int j = 0;
    for (auto &[method, paramsInfo] : methodMap[klass])
    {
        ImGui::PushID(method + j++);
        MethodViewer(klass, method, paramsInfo);
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::PopID(); // matches PushID(klass) at the top of ClassViewer (WS8)
}

bool ClassesTab::IsFavorite(Il2CppClass *klass) const
{
    if (!klass)
        return false;
    return favorites.count(klass->getFullName()) != 0;
}

void ClassesTab::ToggleFavorite(Il2CppClass *klass)
{
    if (!klass)
        return;
    auto name = klass->getFullName();
    if (favorites.count(name))
        favorites.erase(name);
    else
        favorites.insert(name);
    Tool::ConfigSave();
}

// T22: split pinned favorites on top while no-split kept filter order,
// so the same class sat at different positions per mode. Both modes now
// share this order (favorites first, filter/A-Z order inside each group).
std::vector<ClassesTab::Class> ClassesTab::OrderedFilteredClasses() const
{
    std::vector<Class> ordered;
    ordered.reserve(filteredClasses.size());
    for (auto klass : filteredClasses)
    {
        if (IsFavorite(klass))
            ordered.push_back(klass);
    }
    for (auto klass : filteredClasses)
    {
        if (!IsFavorite(klass))
            ordered.push_back(klass);
    }
    return ordered;
}

// "System" classes for the Options panel (§9.7): framework classes
// the user did not write — Unity engine, Unity API, .NET BCL /
// mscorlib, Mono runtime. Games' own classes live in Assembly-CSharp
// (full names like "Player", "GameManager") and are never hidden.
bool ClassesTab::IsSystemClass(Il2CppClass *klass)
{
    if (!klass)
        return false;
    const std::string name = klass->getFullName();
    for (const char *prefix : {"UnityEngine.", "Unity.", "System.", "mscorlib.", "Mono."})
    {
        if (name.rfind(prefix, 0) == 0)
            return true;
    }
    return false;
}

// Popup content for the "Options" button in Draw(). Every change
// re-runs FilterClasses(), which rebuilds filteredClasses AND saves
// class_tabs.json — these are live settings, not decoration.
void ClassesTab::DrawListOptionsPanel()
{
    ImGui::TextDisabled("List display options (not patch settings)");
    if (ImGui::Checkbox("Sort A-Z", &optionsSortAZ))
        FilterClasses(filter);
    if (ImGui::Checkbox("Favorites only", &optionsFavoritesOnly))
        FilterClasses(filter);
    if (ImGui::Checkbox("Hide system classes", &optionsHideSystem))
        FilterClasses(filter);
    ImGui::TextWrapped("System = UnityEngine.*, Unity.*, System.*, mscorlib, Mono.*");
    if (optionsFavoritesOnly && favorites.empty())
        ImGui::TextWrapped("No favorites yet - star a class with the star button first.");
    ImGui::Separator();
    // Split layout toggle (BUG 5, 30 Nov — item A5 audit): the setting
    // existed in class_tabs.json but had no UI, so the user could never
    // turn split off. Saved immediately via Tool::ConfigSave().
    if (ImGui::Checkbox("Split layout (list | detail)", &splitLayout))
        Tool::ConfigSave();
    ImGui::TextWrapped("Split aktif bila lebar konten >= 480 px; di bawah itu daftar vertikal.");
    // (D8, fix round 3): isi popup "Filter Options" yang lama dipindah
    // ke sini — satu popup "Options" untuk tampilan daftar + filter.
    ImGui::Separator();
    ImGui::TextDisabled("Filter");
    if (ImGui::Checkbox("Case-Sensitive", &caseSensitive))
    {
        FilterClasses(filter);
    }
    // T20: the default used to be ON with no explanation, so
    // "player" silently missed "Player". Default is now OFF
    // (ClassesTab.h); the hint stays for users who turn it on.
    ImGui::TextDisabled("Mati = \"player\" menemukan \"Player\".");
    ImGui::Text("Filter by ");
    ImGui::SameLine();
    if (ImGui::RadioButton("Class", filterByClass == true))
    {
        filterByClass = true;
        filterByMethod = false;
        filterByField = false;
        FilterClasses(filter);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Method", filterByMethod == true))
    {
        filterByClass = false;
        filterByMethod = true;
        filterByField = false;
        FilterClasses(filter);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Field", filterByField == true))
    {
        filterByClass = false;
        filterByMethod = false;
        filterByField = true;
        FilterClasses(filter);
    }
    if (ImGui::Checkbox("Show All Classes", &showAllClasses))
    {
        FilterClasses(filter);
    }
}

void ClassesTab::DrawSplitLayout()
{
    // Drop a selection that the current filter no longer shows.
    if (selectedClass &&
        std::find(filteredClasses.begin(), filteredClasses.end(), selectedClass) == filteredClasses.end())
    {
        selectedClass = nullptr;
    }

    // Favourites pinned on top, the rest in filter order (T22: shared
    // with the no-split list via OrderedFilteredClasses()).
    std::vector<Class> ordered = OrderedFilteredClasses();

    // WS8: entering split with no class selected auto-selects the
    // first visible class, so the detail pane shows the same content
    // no-split shows immediately instead of an empty pane (this is
    // what the user screenshotted: split opened on "Select a class
    // on the left"). One-shot via splitJustEnabled (set in Draw() on
    // the false -> true transition): "Close detail" stays closed
    // until the user picks another class or re-enters split, and a
    // selection made earlier is never overridden.
    if (splitJustEnabled && !selectedClass && !ordered.empty())
        selectedClass = ordered.front();
    splitJustEnabled = false;

    // Split ratio by width (BUG 5, 30 Nov): portrait content ~640 px gets
    // 42/58 (list ~269 px, detail ~371 px — both still readable); wide /
    // landscape windows keep the original 38/62.
    const float availW = ImGui::GetContentRegionAvail().x;
    const float listRatio = availW < 700.0f ? 0.42f : 0.38f;
    float listW = availW * listRatio;
    ImGui::BeginChild("ClassList", ImVec2(listW, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (ordered.empty())
    {
        ImGui::TextDisabled("No classes match the filter");
    }
    for (auto klass : ordered)
    {
        ImGui::PushID(klass);
        bool fav = IsFavorite(klass);
        if (ImGui::SmallButton(fav ? "*" : "o"))
        {
            ToggleFavorite(klass);
        }
        ImGui::SameLine();
        auto it = methodMap.find(klass);
        size_t methodCount = it != methodMap.end() ? it->second.size() : klass->getMethods().size();
        char label[512]{0};
        snprintf(label, sizeof(label), "%s (%zu)", klass->getFullName().c_str(), methodCount);
        bool isValueType = Il2cpp::GetClassType(klass)->isValueType();
        if (isValueType)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(222, 222, 222, 255));
        }
        if (ImGui::Selectable(label, selectedClass == klass))
        {
            selectedClass = klass;
        }
        if (isValueType)
        {
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }
    ImGui::ScrollWhenDraggingOnVoid();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("ClassDetail", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (!selectedClass)
    {
        ImGui::TextDisabled("Select a class on the left to see its methods.");
    }
    else
    {
        if (ImGui::Button("Close detail"))
        {
            selectedClass = nullptr;
        }
        ImGui::SameLine();
        ImGui::Text("%s", selectedClass->getFullName().c_str());
        ImGui::Separator();
        // WS8: no PushID/PopID here — ClassViewer owns its ID scope
        // (it used to pop the caller's ID AND this site popped again:
        // one extra PopID per frame, corrupting the ID stack).
        ClassViewer(selectedClass);
    }
    ImGui::EndChild();
}

void ClassesTab::Draw(int index, bool closeable)
{
    static ImGuiIO &io = ImGui::GetIO();
    char tabLabel[256];
    if (filter.empty())
    {
        std::snprintf(tabLabel, sizeof(tabLabel), "Classes");
        if (index >= 0)
            std::snprintf(tabLabel, sizeof(tabLabel), "Classes [%d]", index + 1);
    }
    else
    {
        std::snprintf(tabLabel, sizeof(tabLabel), "%s", filter.c_str());
    }

    if ((currentlyOpened = ImGui::BeginTabItem(tabLabel, closeable ? &opened : nullptr,
                                               setOpenedTab ? ImGuiTabItemFlags_SetSelected : 0)))
    {
        setOpenedTab = false;
        ImGui::BeginDisabled(includeAllImages);
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(-1, io.DisplaySize.y / 1.5f));
        if (ImGui::BeginCombo("Image##ImageSelector", selectedImage->getName()))
        {

            for (int i = 0; i < g_Images.size(); i++)
            {
                bool selected = selectedImageIndex == i;
                if (ImGui::Selectable(g_Images[i]->getName(), selected))
                {
                    selectedImage = g_Images[i];
                    selectedImageIndex = i;
                    FilterClasses(filter);
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Checkbox("All", &includeAllImages))
        {
            FilterClasses(filter);
        }

        char filterBuffer[256];
        std::snprintf(filterBuffer, sizeof(filterBuffer), "Filter : %s | %zu of %zu",
                filter.empty() ? "(none)" : filter.c_str(), filteredClasses.size(), classes.size());
        if (ImGui::Button(filterBuffer, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)) && !Keyboard::IsOpen())
        {
            Keyboard::Open(
                [this](const std::string &text)
                {
                    filter = text;
                    FilterClasses(filter);
                });
        }
        if (!Keyboard::IsOpen() && ImGui::IsItemHeld())
        {
            Keyboard::Open(filter.c_str(),
                           [this](const std::string &text)
                           {
                               filter = text;
                               FilterClasses(filter);
                           });
        }
        // T18: inline search column (REDESIGN §3) — type + Enter to
        // apply. The Filter button above stays as the proven
        // TouchScreenKeyboard path; both write the same `filter`.
        {
            bool applyFilter = false;
            if (ImGui::InputTextWithHint("##FilterInline", "Cari class / method / field...",
                                         filterInputBuf, sizeof(filterInputBuf),
                                         ImGuiInputTextFlags_EnterReturnsTrue))
            {
                applyFilter = true;
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                applyFilter = true;
            }
            if (applyFilter)
            {
                filter = filterInputBuf;
                FilterClasses(filter);
            }
            else if (!ImGui::IsItemActive() && filter != filterInputBuf)
            {
                // External filter change (e.g. OpenNewTabFromClass) —
                // resync the field so it never shows a stale filter.
                std::snprintf(filterInputBuf, sizeof(filterInputBuf), "%s", filter.c_str());
            }
        }
        // T21: the 500-class cap used to be visible only as "500 of N"
        // in the filter label. Say it plainly when the cap bites.
        if (!showAllClasses && filteredClasses.size() >= (size_t)MAX_CLASSES &&
            classes.size() > (size_t)MAX_CLASSES)
        {
            ImGui::TextWrapped("Menampilkan 500 pertama - persempit filter atau aktifkan Show All Classes.");
        }
        // List display options + filter (REDESIGN §9.7, D8 fix round 3):
        // sort A-Z, favorites only, hide system classes, case-sensitive,
        // filter-by, show-all — satu popup "Options" (dulu dua tombol).
        if (ImGui::Button("Options"))
        {
            ImGui::OpenPopup("ListOptions");
        }
        if (ImGui::BeginPopup("ListOptions"))
        {
            DrawListOptionsPanel();
            ImGui::EndPopup();
        }
        // Split toggle, visible at the top of the tab (BUG 5, 30 Nov):
        // same setting as the Options-panel checkbox, saved at once.
        ImGui::SameLine();
        if (ImGui::Checkbox("Split", &splitLayout))
            Tool::ConfigSave();

        {
            static bool processing = false;
            ImGui::SameLine();
            // T29: same label as the per-class button, different scope —
            // this one traces every FILTERED class, that one one class.
            char label[32]{0};
            if (!traceState)
                std::snprintf(label, sizeof(label), "Trace all (filter)");
            else
                std::snprintf(label, sizeof(label), "Untrace all (filter)");

            bool disabled = false;
            if (processing)
            {
                disabled = true; // creating variable because `processing` could be set to false and we don't call
                                 // `EndDisabled`
                ImGui::BeginDisabled();
            }
            if (ImGui::Button(label))
            {
                {
                    if (!traceState)
                    {
                        ImGui::OpenPopup("ConfirmPopup");
                    }
                    else
                    {
                        traceState = false;
                        std::thread hookThread(
                            [this]
                            {
                                LOGD("Restoring all methods...");
                                processing = true;
                                maxProgress = tracedMethods.size();
                                for (auto method : tracedMethods)
                                {
                                    // T10: explicit 0 (restore), not
                                    // toggle — a method unhooked by hand
                                    // would otherwise be RE-hooked here.
                                    // T17: advance progress like the Trace
                                    // thread, or the UI sticks at "0 of N".
                                    Tool::ToggleHooker(method, 0);
                                    progress++;
                                }
                                LOGD("Restored %zu methods", tracedMethods.size());
                                tracedMethods.clear();
                                processing = false;
                                maxProgress = 0;
                                progress = 0;
                                LOGD("Done");
                            });
                        hookThread.detach();
                    }
                }
            }

            if (disabled)
                ImGui::EndDisabled();

            if (ImGui::BeginPopup("ConfirmPopup"))
            {
                ImGui::TextColored(ImVec4(0.8, 0.8, 0, 1), "WARNING: There's a high-risk of crash");
                if (ImGui::Button("Continue?"))
                {
                    traceState = true;
                    std::thread hookThread(
                        [this]
                        {
                            LOGD("Tracing all methods...");
                            for (auto &klass : filteredClasses)
                            {
                                for (auto &[method, paramsInfo] : methodMap[klass])
                                {
                                    if (!method->methodPointer && !Il2cpp::GetIsMethodInflated(method))
                                        continue;

                                    maxProgress++;
                                }
                            }
                            processing = true;
                            for (auto &klass : filteredClasses)
                            {
                                states[klass] = true;
                                for (auto &[method, paramsInfo] : methodMap[klass])
                                {
                                    if (!method->methodPointer && !Il2cpp::GetIsMethodInflated(method))
                                        continue;

                                    if (Tool::ToggleHooker(method, 1))
                                    {
                                        tracedMethods.push_back(method);
                                    }
                                    progress++;
                                }
                            }
                            LOGD("Traced %zu methods", tracedMethods.size());

                            processing = false;
                            maxProgress = 0;
                            progress = 0;
                            LOGD("Done");
                        });
                    hookThread.detach();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            if (processing)
            {
                ImGui::SameLine();
                ImGui::Text("Processing %d of %d ...", progress, maxProgress);
            }
        }
        ImGui::Separator();
        // WS8: detect a split-layout toggle (either direction) so the
        // method open state + active sub-tab survive it: MethodViewer
        // reads openMethods/methodActiveTab (member state, shared by
        // both modes) and restoreMethodTabs re-applies the stored
        // sub-tab once. Entering split with no selection also
        // auto-selects the first visible class (splitJustEnabled,
        // consumed in DrawSplitLayout()).
        if (splitLayout != prevSplitLayout)
        {
            if (splitLayout)
                splitJustEnabled = true;
            restoreMethodTabs = true;
            prevSplitLayout = splitLayout;
        }
        // Wide window + split layout on: class list | class detail.
        // Narrow / portrait windows keep the classic single-column list.
        // BUG 5 (30 Nov): the old threshold was 700 px, but a portrait
        // window is only ~640 px of content (92% of a 720 px screen), so
        // split NEVER fired on the phone. 480 px keeps split on every
        // real phone portrait (list ~269 px / detail ~371 px at 640 px)
        // and still falls back to vertical on narrow windows (< 480 px).
        if (splitLayout && ImGui::GetContentRegionAvail().x >= 480.0f)
        {
            DrawSplitLayout();
        }
        else if (!filteredClasses.empty())
        {
            ImGui::BeginChild("Child", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
            // T22: same favorites-first order as the split list.
            for (auto klass : OrderedFilteredClasses())
            {
                // T11: favorites could only be set in split mode — the
                // star button was missing here, so "Favorites only" in
                // no-split could never be filled without switching modes.
                ImGui::PushID(klass);
                bool fav = IsFavorite(klass);
                if (ImGui::SmallButton(fav ? "*" : "o"))
                {
                    ToggleFavorite(klass);
                }
                ImGui::PopID();
                ImGui::SameLine();

                bool isValueType = Il2cpp::GetClassType(klass)->isValueType();
                int pushedColor = 0;
                if (isValueType)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(222, 222, 222, 255));
                    pushedColor++;
                }
                bool collapsingHeader = ImGui::CollapsingHeader(klass->getFullName().c_str());
                if (filterByMethod && ImGui::IsItemHeld(0.7f))
                {
                    auto name = Util::extractClassNameFromTypename(klass->getFullName().c_str());
                    auto &tab = Tool::OpenNewTab();
                    tab.filter = name;
                    tab.selectedImage = klass->getImage();
                    tab.FilterClasses(tab.filter);
                }
                if (collapsingHeader)
                {
                    if (pushedColor)
                    {
                        ImGui::PopStyleColor(pushedColor);
                        pushedColor = 0;
                    }
                    // WS8: no PushID(i) here — ClassViewer owns its ID
                    // scope (PushID(klass)). Index-based scoping also
                    // lost the method open state whenever the filter
                    // or sort moved the class to another index.
                    // TODO: Rename Dump (DumpPopup and other related functions used) to Inspect
                    ClassViewer(klass);
                }
                if (pushedColor)
                {
                    ImGui::PopStyleColor(pushedColor);
                    pushedColor = 0;
                }
            }
            ImGui::ScrollWhenDraggingOnVoid();
            ImGui::EndChild();
        }
        else
        {
            // T12: no-split + empty filter used to render a blank area
            // with no explanation (split shows "No classes match...").
            ImGui::TextDisabled("No classes match the filter");
        }
        // WS8: the one-shot sub-tab restore was consumed by MethodViewer
        // above (if any method was open); clear it so a later user click
        // on another sub-tab is never overridden. splitJustEnabled is
        // NOT cleared here — DrawSplitLayout() consumes it, and on a
        // narrow window (< 480 px) split never renders, so the pending
        // auto-select must survive until the window is wide enough.
        restoreMethodTabs = false;
        ImGui::EndTabItem();
    }
}
void ClassesTab::DrawTabMap()
{
    for (auto it = tabMap.begin(); it != tabMap.end();)
    {
        auto &[object, visible] = *it;
        char buff[32]{0};
        std::snprintf(buff, sizeof(buff), "[%p]", object);

        if (!visible)
        {
            it = tabMap.erase(it);
            dataMap.erase(object);
        }
        else
        {
            if (ImGui::BeginTabItem(buff, &visible))
            {
                ImGuiJson(object);
                ImGui::EndTabItem();
            }
            ++it;
        }
    }
}

void ensureIfValueType(Il2CppObject *currentObj, std::vector<std::string> &paths, Il2CppObject *rootObj)
{
    if (currentObj == rootObj)
        return;
    // UNITY-AUDIT §4.3(d): currentObj null masih crash (currentObj->klass).
    if (!currentObj || !currentObj->klass)
        return;
    bool isValueType = Il2cpp::GetClassType(currentObj->klass)->isValueType();
    if (isValueType)
    {
        if (paths.size() > 1)
        {
            auto pathsButLast = std::vector(paths.begin(), paths.end() - 1);
            auto [beforeObject, j] = rootObj->dump(pathsButLast, true);

            auto path = paths.rbegin();
            std::istringstream iss(path->c_str());
            std::string _, val;
            iss >> _ >> val;
            void *unboxed = Il2cpp::GetUnboxedValue(currentObj);
            // object->setField(val.c_str(), unboxed);
            // UNITY-AUDIT §4.3(e): dump() bisa mengembalikan null.
            if (!beforeObject || !beforeObject->klass)
                return;
            auto f = beforeObject->klass->getField(val.c_str());
            if (!f)
                return;
            Il2cpp::SetFieldValue(beforeObject, f, unboxed);
            ensureIfValueType(beforeObject, pathsButLast, rootObj);
        }
        else
        {
            auto path = paths.begin();

            std::istringstream iss(path->c_str());
            std::string _, val;
            iss >> _ >> val;
            void *unboxed = Il2cpp::GetUnboxedValue(currentObj);
            // object->setField(val.c_str(), unboxed);
            // UNITY-AUDIT §4.3(e): guard seperti cabang beforeObject.
            if (!rootObj || !rootObj->klass)
                return;
            auto f = rootObj->klass->getField(val.c_str());
            if (!f)
                return;
            Il2cpp::SetFieldValue(rootObj, f, unboxed);
        }
    }
}

void ClassesTab::ImGuiJson(Il2CppObject *rootObj)
{
    // auto &paths = tool.dataMap[object].second;
    auto &paths = getJsonPaths(rootObj);

    int indentCounter = 0;
    auto currentObj = dataMap[rootObj].first.first;
    for (auto it = paths.begin() + (paths.size() > 3 ? paths.size() - 4 : 0); it != paths.end(); ++it)
    {
        const bool isLast = std::next(it) == paths.end();
        auto key = it->c_str();
        ImGui::PushID(indentCounter);

        bool buttonPressed = false;
        // UNITY-AUDIT §4.3(d): currentObj bisa null (dataMap).
        bool isValueType = currentObj && currentObj->klass &&
                           Il2cpp::GetClassType(currentObj->klass)->isValueType();
        if (isLast && isValueType)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(222, 222, 222, 255));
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
            char buttonLabel[32]{0};
            std::snprintf(buttonLabel, sizeof(buttonLabel), "Save");
            if (ImGui::Button(buttonLabel,
                              ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x, 0)))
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
            if (ImGui::IsItemHeld())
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
            paths.erase(it, paths.end());
            dataMap[rootObj].first = rootObj->dump(paths);
            break;
        }
    }
    if (indentCounter)
        ImGui::Unindent(10.f * indentCounter);

    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(100, 200, 20, 128));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(100, 200, 20, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(100, 200, 20, 255));
    static bool doRefresh = false;
    if (ImGui::Button("Refresh", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
    {
        doRefresh = true;
    }
    if (doRefresh)
    {
        doRefresh = false;
        dataMap[rootObj].first = rootObj->dump(paths);
    }
    ImGui::PopStyleColor(3);

    ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(0, 255, 100, 255));
    ImGui::Separator();
    ImGui::PopStyleColor();
    static PopUpSelector poper;
    if (ImGui::BeginTable("sometable", 1))
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::BeginChild("ChildJson",
                          ImVec2(0, ImGui::GetContentRegionAvail().y - (ImGui::GetFontSize() * 1.8f) * 2.f), 0,
                          ImGuiWindowFlags_HorizontalScrollbar);

        const nlohmann::ordered_json &current = getJsonObject(rootObj);
        if (current.empty())
        {
            ImGui::Text("Empty");
        }

        for (auto &[key, value] : current.items())
        {
            // int count = 0;
            if (value.is_object() || value.is_array())
            {
                if (value.is_array() && value.size() == 0)
                {
                    ImGui::Text("%s = [Empty]", key.c_str());
                }
                else if (ImGui::Button(key.c_str(), ImVec2(key.length() <= 3 ? ImGui::GetContentRegionAvail().x -
                                                                                   ImGui::GetStyle().FramePadding.x
                                                                             : 0,
                                                           0)))
                {
                    try
                    {
                        paths.push_back(key);
                        // LOGD("%s", object->dump(paths).dump().c_str());
                        dataMap[rootObj].first = rootObj->dump(paths);
                        break;
                    }
                    catch (nlohmann::json::exception &e)
                    {
                        LOGE("Json exception %s", e.what());
                    }
                    catch (std::exception &e)
                    {
                        LOGE("Exception %s", e.what());
                    }
                }
            }
            else if (value.is_string())
            {
                auto text = value.get<std::string>();
                ImGui::Text("%s = %s", key.c_str(), text.c_str());
                if (ImGui::IsItemClicked())
                {
                    std::istringstream iss(key);
                    std::string type, val;
                    iss >> type >> val;
                    if (strcmp(type.c_str(), "String") == 0)
                    {
                        Keyboard::Open(
                            text.c_str(),
                            [type = std::move(type), val = std::move(val), currentObj](const std::string &value)
                            {
                                LOGD("%s", value.c_str());
                                auto f = currentObj->klass->getField(val.c_str());
                                auto newStr = Il2cpp::NewString(value.c_str());
                                // Il2cpp::SetFieldValueObject(currentObj, f, newStr);
                                Il2cpp::SetFieldValue(currentObj, f, newStr);
                                doRefresh = true;
                            });
                    }
                    else
                    {
                        auto field = currentObj->klass->getField(val.c_str());
                        auto fieldType = field->getType();
                        if (fieldType->isEnum())
                        {
                            poper.Open(
                                "EnumSelector",
                                [fieldType, currentObj, field](const std::string &result)
                                {
                                    auto enumClass = fieldType->getClass();
                                    auto enumField = enumClass ? enumClass->getField(result.c_str()) : nullptr;
                                    if (!enumField)
                                    {
                                        LOGE("Enum field not found: %s", result.c_str());
                                        return;
                                    }
                                    int value = enumField->getStaticValue<int>();
                                    Il2cpp::SetFieldValue(currentObj, field, &value);
                                    doRefresh = true;
                                },
                                fieldType);
                        }
                    }
                }
            }
            else if (value.is_boolean())
            {
                ImGui::Text("%s = %s", key.c_str(), value.get<bool>() ? "True" : "False");
                if (ImGui::IsItemClicked())
                {
                    std::istringstream iss(key);
                    std::string _, val;
                    iss >> _ >> val;
                    poper.Open("BooleanSelector",
                               [currentObj, val, &paths, rootObj](const std::string &value)
                               {
                                   bool b = value == "True";
                                   // split key by space
                                   currentObj->setField(val.c_str(), (int)b);
                                   ensureIfValueType(currentObj, paths, rootObj);
                                   doRefresh = true;
                               });
                }
            }
            else if (value.is_number_float())
            {
                ImGui::Text("%s = %f", key.c_str(), value.get<float>());

                if (ImGui::IsItemClicked())
                {
                    std::istringstream iss(key);
                    std::string type, val;
                    iss >> type >> val;
                    Keyboard::Open(std::to_string(value.get<float>()).c_str(),
                                   [type, currentObj, val, &paths, rootObj](const std::string &text)
                                   {
                                       if (strcmp(type.c_str(), "Single") == 0)
                                       {
                                           float value = std::stof(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "Double") == 0)
                                       {
                                           double value = std::stod(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       ensureIfValueType(currentObj, paths, rootObj);
                                       doRefresh = true;
                                   });
                }
            }
            else if (value.is_number())
            {
                ImGui::Text("%s = %d", key.c_str(), value.get<int>());
                if (ImGui::IsItemClicked())
                {
                    std::istringstream iss(key);
                    std::string type, val;
                    iss >> type >> val;
                    Keyboard::Open(std::to_string(value.get<int>()).c_str(),
                                   [type, currentObj, val, &paths, rootObj](const std::string &text)
                                   {
                                       if (strcmp(type.c_str(), "Int16") == 0)
                                       {
                                           int16_t value = std::stoi(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "UInt16") == 0)
                                       {
                                           uint16_t value = std::stoi(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "Int32") == 0)
                                       {
                                           int32_t value = std::stoi(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "UInt32") == 0)
                                       {
                                           uint32_t value = std::stoul(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "Int64") == 0)
                                       {
                                           int64_t value = std::stoll(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       else if (strcmp(type.c_str(), "UInt64") == 0)
                                       {
                                           uint64_t value = std::stoull(text);
                                           currentObj->setField(val.c_str(), value);
                                       }
                                       ensureIfValueType(currentObj, paths, rootObj);
                                       doRefresh = true;
                                   });
                }
            }
            else
            {
                ImGui::Text("Unk %s %s", key.c_str(), value.type_name());
            }
            // constexpr ImU32 colors[8] = {
            //     IM_COL32(255,50,50,255),     IM_COL32(0, 255, 0, 255),   IM_COL32(0, 0, 255, 255),
            //     IM_COL32(255, 255, 0, 255),   IM_COL32(255, 0, 255, 255), IM_COL32(0, 255, 255, 255),
            //     IM_COL32(255, 255, 255, 255), IM_COL32(0, 0, 0, 255),
            // };
            // ImGui::PushStyleColor(ImGuiCol_Separator, colors[paths.size() % 8]);
            ImGui::Separator();
            // ImGui::PopStyleColor();
        }

        ImGui::ScrollWhenDraggingOnVoid();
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

            auto &methods = buildMethodMap(currentObj->klass);
            if (methods.empty())
            {
                ImGui::Text("No methods for class %s", currentObj->klass->getName());
            }
            else
            {
                int j = 0;
                for (auto &[method, paramsInfo] : methods)
                {
                    ImGui::PushID(method + j++);
                    MethodViewer(currentObj->klass, method, paramsInfo, currentObj, true);
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }
            ImGui::EndPopup();
        }

        if (ImGui::Button("Dump to file",
                          ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x, 0)))
        {
            ImGui::OpenPopup("ProceedPopUp");
        }
        if (ImGui::BeginPopup("ProceedPopUp"))
        {
            char fileName[256]{0};
            snprintf(fileName, sizeof(fileName), "dump_%s (%p).json", currentObj->klass->getName(), currentObj);
            ImGui::Text("File will be saved as %s", fileName);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 50, 255));
            ImGui::TextWrapped("Note: This may take a while depending on the size of the object");
            ImGui::Text("Do not touch the screen if it's freezing!");
            ImGui::PopStyleColor();
            if (ImGui::Button("Proceed", ImVec2(ImGui::GetContentRegionAvail().x, 0)))
            {
                // T28: the old code only LOGD("Done save") and closed the
                // popup — the user never learned the path, size, or even
                // whether the write worked (FileWriter reports no error).
                // Verify on disk AFTER the FileWriter is destroyed
                // (flush happens on close), and keep the result on screen.
                const std::string savedName(fileName);
                size_t jsonBytes = 0;
                ChangeMaxListArraySize(9999,
                                       [&object = currentObj, &jsonBytes, &savedName]()
                                       {
                                           Util::FileWriter file(savedName);
                                           std::vector<uintptr_t> visited{};
                                           nlohmann::ordered_json j = object->dump(visited, 9999);
                                           const std::string text = j.dump(2, ' ');
                                           file.write(text.c_str());
                                           jsonBytes = text.size();
                                           LOGD("Done save");
                                           ImGui::CloseCurrentPopup();
                                       });
                const std::string fullPath = Il2cpp::getDataPath() + "/" + savedName;
                std::error_code ec;
                const auto diskSize = std::filesystem::file_size(fullPath, ec);
                if (!ec && diskSize > 0)
                {
                    char statusBuf[640]{0};
                    std::snprintf(statusBuf, sizeof(statusBuf),
                                  "Disimpan: %s (%zu byte di disk, %zu byte JSON) - %s",
                                  savedName.c_str(), (size_t)diskSize, jsonBytes, fullPath.c_str());
                    objectDumpStatus = statusBuf;
                }
                else
                {
                    objectDumpStatus = "GAGAL menyimpan " + savedName +
                                       " - file tidak tertulis (periksa ruang penyimpanan / izin). Lokasi: " +
                                       fullPath;
                    LOGE("Dump to file failed: %s", fullPath.c_str());
                }
            }
            ImGui::EndPopup();
        }
        // T28: result of the last "Dump to file" stays visible here.
        if (!objectDumpStatus.empty())
        {
            ImGui::TextWrapped("%s", objectDumpStatus.c_str());
        }
        poper.Update();
        ImGui::EndChild();
        ImGui::EndTable();
    }
}

void ClassesTab::FilterClasses(const std::string &filter)
{
    filteredClasses.clear();
    classes.clear();
    methodMap.clear(); // is this necessary?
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
        classes = selectedImage->getClasses();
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

    for (int i = 0; i < classes.size() && filteredClasses.size() < (showAllClasses ? classes.size() : MAX_CLASSES); i++)
    {
        auto klass = classes[i];

        if (/* Il2cpp::GetClassIsStatic(klass) || */ Il2cpp::GetClassIsEnum(klass))
            continue;

        // List display options (§9.7): filter here, inside the loop,
        // so the MAX_CLASSES cap counts only classes that stay visible.
        if (optionsHideSystem && IsSystemClass(klass))
            continue;
        if (optionsFavoritesOnly && !IsFavorite(klass))
            continue;

        if (filterByClass)
        {
            // if (klass->getFullName().find(filter) != std::string::npos)
            if (finder(klass->getFullName(), filter))
            {
                filteredClasses.push_back(klass);
                for (auto m : klass->getMethods())
                {
                    auto paramsInfo = m->getParamsInfo();
                    methodMap[klass].push_back({m, paramsInfo});
                }
            }
        }
        else if (filterByMethod)
        {
            bool found = false;
            for (auto m : klass->getMethods())
            {
                // if (std::string(m->getName()).find(filter) != std::string::npos)
                if (finder(m->getName(), filter))
                {
                    found = true;
                    auto paramsInfo = m->getParamsInfo();
                    methodMap[klass].push_back({m, paramsInfo});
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
                // if (std::string(f->getName()).find(filter) != std::string::npos)
                if (finder(f->getName(), filter))
                {
                    found = true;
                }
            }
            if (found)
            {
                filteredClasses.push_back(klass);
                for (auto m : klass->getMethods())
                {
                    auto paramsInfo = m->getParamsInfo();
                    methodMap[klass].push_back({m, paramsInfo});
                }
            }
        }
    }
    // List display options (§9.7): alphabetical order, applied after
    // the filter loop. DrawSplitLayout() pins favorites on top but
    // preserves this order inside each group, so both views stay A-Z.
    if (optionsSortAZ)
    {
        std::sort(filteredClasses.begin(), filteredClasses.end(),
                  [](Class a, Class b) { return a->getFullName() < b->getFullName(); });
    }
    // Drop a split-layout selection that the new filter no longer shows.
    if (selectedClass &&
        std::find(filteredClasses.begin(), filteredClasses.end(), selectedClass) == filteredClasses.end())
    {
        selectedClass = nullptr;
    }
    Tool::ConfigSave();
}

void to_json(nlohmann::ordered_json &j, const ClassesTab &p)
{
    j["filter"] = p.filter;
    j["filterByClass"] = p.filterByClass;
    j["filterByField"] = p.filterByField;
    j["filterByMethod"] = p.filterByMethod;
    j["showAllClasses"] = p.showAllClasses;
    j["includeAllImages"] = p.includeAllImages;
    j["caseSensitive"] = p.caseSensitive;
    j["selectedImage"] = p.selectedImage->getName();
    j["splitLayout"] = p.splitLayout;
    j["favorites"] = p.favorites;
    j["optionsSortAZ"] = p.optionsSortAZ;
    j["optionsFavoritesOnly"] = p.optionsFavoritesOnly;
    j["optionsHideSystem"] = p.optionsHideSystem;
}

void from_json(const nlohmann::ordered_json &j, ClassesTab &p)
{
    j.at("filter").get_to(p.filter);
    j.at("filterByClass").get_to(p.filterByClass);
    j.at("filterByField").get_to(p.filterByField);
    j.at("filterByMethod").get_to(p.filterByMethod);
    j.at("showAllClasses").get_to(p.showAllClasses);
    j.at("includeAllImages").get_to(p.includeAllImages);
    j.at("caseSensitive").get_to(p.caseSensitive);
    // New fields: read defensively so old class_tabs.json files still load.
    if (j.contains("splitLayout"))
    {
        j.at("splitLayout").get_to(p.splitLayout);
    }
    if (j.contains("favorites"))
    {
        try
        {
            p.favorites = j.at("favorites").get<std::set<std::string>>();
        }
        catch (const std::exception &e)
        {
            LOGE("ClassesTab favorites parse error: %s", e.what());
            p.favorites.clear();
        }
    }
    // List display options (§9.7): defensive reads, old files lack them.
    if (j.contains("optionsSortAZ"))
        j.at("optionsSortAZ").get_to(p.optionsSortAZ);
    if (j.contains("optionsFavoritesOnly"))
        j.at("optionsFavoritesOnly").get_to(p.optionsFavoritesOnly);
    if (j.contains("optionsHideSystem"))
        j.at("optionsHideSystem").get_to(p.optionsHideSystem);
    std::string selectedImage = j.at("selectedImage").get<std::string>();
    if (selectedImage.ends_with(".dll"))
    {
        selectedImage.erase(selectedImage.size() - 4);
    }
    auto assembly = Il2cpp::GetAssembly(selectedImage.c_str());
    if (assembly)
    {
        auto image = assembly->getImage();
        if (image)
        {
            p.selectedImage = image;
        }
    }
}

std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> ClassesTab::objectMap;
std::unordered_map<Il2CppClass *, std::vector<Il2CppObject *>> ClassesTab::newObjectMap;
std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> ClassesTab::savedSet;
std::unordered_map<MethodInfo *, ClassesTab::OriginalMethodBytes> ClassesTab::oMap;
std::unordered_map<Il2CppClass *, bool> ClassesTab::states;
PopUpSelector ClassesTab::poper;
