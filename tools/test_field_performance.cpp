#include "Tool/InspectorRows.h"
#include "Tool/FieldPatchBudget.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <vector>

int main() {
    using Json = nlohmann::ordered_json;
    auto snapshot = std::make_shared<Json>(Json::object());
    auto &members = snapshot->get_ref<Json::object_t &>();
    members.reserve(10002);
    for (int i = 0; i < 10000; ++i) members.emplace_back("Single Field_" + std::to_string(i), i);
    const std::string large(1000000, 'x');
    members.emplace_back("String Huge", "start\n" + large);
    members.emplace_back("String Unicode", std::string(255, 'x') + "\xc3\xa9\nrest");
    InspectorUI::Rows rows;
    const auto begin = std::chrono::steady_clock::now();
    rows.Build(*snapshot, false, "");
    rows.Filter("");
    assert(rows.rows.size() == 10002 && rows.visible.size() == 10002);
    assert(rows.rows[10000].preview.size() <= 260);
    assert(rows.rows[10000].preview.find('\n') == std::string::npos);
    assert(rows.rows[10001].preview.size() == 259); // complete UTF-8 boundary + ellipsis
    assert(rows.rows[10000].value->get_ref<const std::string &>().size() == large.size() + 6);
    rows.Filter("  FIELD_9999 ");
    assert(rows.visible.size() == 1 && rows.visible[0] == 9999);
    const auto *indices = rows.visible.data();
    for (int frame = 0; frame < 1000; ++frame) rows.Filter("  FIELD_9999 ");
    assert(indices == rows.visible.data() && rows.visible.size() == 1);
    rows.Filter("");
    const auto buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();

    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr; io.DisplaySize = {1280, 720}; io.DeltaTime = 1.f / 60.f;
    unsigned char *pixels; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGuiWindow *inner = nullptr;
    int maximumRendered = 0, lastRendered = -1;
    for (int frame = 0; frame < 120; ++frame) {
        ImGui::NewFrame();
        if (frame == 4 && inner) ImGui::SetScrollY(inner, inner->ScrollMax.y);
        ImGui::SetNextWindowPos({0, 0}); ImGui::SetNextWindowSize({1200, 650});
        ImGui::Begin("WideObject", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
        int rendered = 0;
        if (ImGui::BeginTable("Fields", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, {0, 580})) {
            inner = ImGui::GetCurrentWindow();
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Type"); ImGui::TableSetupColumn("Name"); ImGui::TableSetupColumn("Value");
            ImGui::TableHeadersRow();
            const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.visible.size()), rowHeight);
            while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto &row = rows.rows[rows.visible[i]];
                ImGui::TableNextRow(0, rowHeight);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(row.type.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(row.name.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(row.preview.c_str());
                ++rendered; lastRendered = i;
            }
            ImGui::EndTable();
        }
        ImGui::End(); ImGui::Render();
        maximumRendered = std::max(maximumRendered, rendered);
        assert(rendered < 100); // viewport bound, independent of total field count
    }
    assert(lastRendered == 10001);
    ImGui::DestroyContext();

    FieldPatches::WorkCursor work;
    work.Build({0, 1, 10000, 7, 0});
    assert(work.Total() == 10008);
    std::vector<int> visits(work.Total(), 0);
    size_t remaining = work.Total(), batches = 0;
    while (remaining) {
        const auto done = work.Run(std::min<size_t>(remaining, 512), [] { return true; }, [&](size_t group, size_t item) {
            const size_t index = group == 1 ? item : group == 2 ? item + 1 : item + 10001;
            assert(index < visits.size()); ++visits[index];
        });
        assert(done <= 512 && done > 0); remaining -= done; ++batches;
    }
    for (int visited : visits) assert(visited == 1);
    size_t clockChecks = 0;
    assert(work.Run(512, [&] { return clockChecks++ < 4; }, [](size_t, size_t) {}) == 4);
    work.Build({0, 0});
    assert(work.Run(512, [] { return true; }, [](size_t, size_t) { assert(false); }) == 0);

    struct Target { int *value; int original = 0; bool captured = false; };
    int live = 7, desired = 42, captures = 0;
    Target target{&live};
    auto capture = [&](const Target &t) { ++captures; return Target{t.value, *t.value, true}; };
    auto write = [&](const Target &t) { return FieldPatches::WriteChanged(t.value, &desired, sizeof(desired)); };
    assert(FieldPatches::ApplyVisit(target, capture, write));
    assert(live == 42 && target.original == 7 && captures == 1);
    for (int i = 0; i < 1000; ++i) assert(!FieldPatches::ApplyVisit(target, capture, write));
    desired = 99;
    assert(FieldPatches::ApplyVisit(target, capture, write) && captures == 1);
    live = target.original; assert(live == 7);
    assert(FieldPatches::DiscoveryInterval(3, false) == 6);
    assert(FieldPatches::DiscoveryInterval(24, false) == 30);
    assert(FieldPatches::DiscoveryInterval(30, true) == 3);
    std::cout << "PASS: 10002 fields; max " << maximumRendered << " rows rendered/frame; snapshot/cache test " << buildMs
              << " ms; 10008 patch targets in " << batches << " bounded batches; capture-before-write, dirty writes, fairness and backoff verified\n";
}
