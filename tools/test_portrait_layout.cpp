#include "Tool/WorkspaceUI.h"
#include "imgui/imgui_internal.h"
#include <cassert>
#include <cstdio>

int main() {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {480, 900};
    unsigned char *pixels; int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    bool enabled = true;
    float cardHeight = 0;
    for (int frame = 0; frame < 4; ++frame) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({340, 850});
        ImGui::Begin("Portrait");
        WorkspaceUI::BeginCard("AutoHeight", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
        WorkspaceUI::Heading("DISPLAY");
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        WorkspaceUI::ToggleSwitch("Long", "A long settings label that must wrap inside this narrow card", &enabled);
        assert(ImGui::GetItemRectMax().x <= right + 1.f);
        cardHeight = ImGui::GetWindowHeight();
        WorkspaceUI::EndCard();
        if (frame == 1) ImGui::OpenPopup("Inspector");
        if (frame >= 1) {
            assert(ImGui::BeginPopupModal("Inspector"));
            ImGui::TextUnformatted("Keep this inspector through a managed scan");
            ImGui::EndPopup();
        }
        ImGui::End();
        ImGui::Render();
        // The renderer reuses this draw data instead of advancing an incomplete
        // frame when the runtime gate is busy. The popup must remain registered.
        assert(ImGui::GetDrawData()->Valid);
    }
    assert(cardHeight > 30 && cardHeight < 200);
    std::printf("PASS: portrait controls fit; card height %.1f; inspector survives retained frames\n", cardHeight);
    ImGui::DestroyContext();
}
