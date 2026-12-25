#include "PopUpSelector.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-tabledefs.h"
#include "Includes/Logger.h"
#include "Tool/Keyboard.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

void PopUpSelector::Open(const std::string &type, const std::function<void(const std::string &)> &callback, void *data)
{
    LOGD("Open %s", type.c_str());
    lastCallback = callback;
    needOpen = type;
    userData = data;
}

void PopUpSelector::Update()
{
    static ImGuiIO &io = ImGui::GetIO();
    if (!needOpen.empty())
    {
        ImGui::OpenPopup(needOpen.c_str());
        needOpen = "";
    }
    if (lastCallback)
    {
        if (ImGui::BeginPopup("BooleanSelector"))
        {
            if (ImGui::Button("True"))
            {
                Do("True");
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::Button("False"))
            {
                Do("False");
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSizeConstraints(ImVec2(io.DisplaySize.x * 0.6f, 0.f), ImVec2(io.DisplaySize.x * 0.9f, io.DisplaySize.y * 0.6f));
        if (ImGui::BeginPopup("EnumSelector")) // assume the current type is enum
        {
            static std::string enumFilter;
            ImGui::SetNextItemWidth(-1);
            Keyboard::InputString("##EnumPopupSearch", "Filter enum name or value...", enumFilter);
            std::string needle = enumFilter;
            for (char &c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

            Il2CppType *type = (Il2CppType *)userData;
            auto klass = type ? type->getClass() : nullptr;
            struct EnumEntry { const char *name; int64_t val; };
            std::vector<EnumEntry> matched;
            if (klass) {
                for (auto field : klass->getFields()) {
                    auto fieldType = field->getType();
                    if (!(Il2cpp::GetTypeIsStatic(fieldType) || (Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC)))
                        continue;
                    const char *fieldName = field->getName();
                    if (!fieldName) continue;
                    int64_t ev = 0;
                    Il2cpp::GetFieldStaticValue(field, &ev);
                    if (!needle.empty()) {
                        std::string hay = std::string(fieldName) + " " + std::to_string(ev);
                        for (char &c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (hay.find(needle) == std::string::npos) continue;
                    }
                    matched.push_back({fieldName, ev});
                }
            }

            ImGui::TextDisabled("%zu value(s)", matched.size());
            float listH = std::min(io.DisplaySize.y * 0.42f, std::max(ImGui::GetFrameHeightWithSpacing() * 2.f,
                                   ImGui::GetFrameHeightWithSpacing() * static_cast<float>(matched.size()) + 8.f));
            ImGui::BeginChild("##EnumSelectorList", {std::max(180.f, io.DisplaySize.x * 0.55f), listH}, ImGuiChildFlags_Border);
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(matched.size()), ImGui::GetFrameHeightWithSpacing());
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    const auto &e = matched[r];
                    std::string rowLbl = std::string(e.name) + " (" + std::to_string(e.val) + ")";
                    if (ImGui::Selectable(rowLbl.c_str(), false)) {
                        Do(e.name);
                        ImGui::CloseCurrentPopup();
                    }
                }
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
    }
}
