#include "Tool/MultiCallPolicy.h"
#include "Tool/InspectorRows.h"
#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    // 1. Default is never auto-ticked; single instance cannot be ticked or stay ticked.
    int activeSlot = MultiCallPolicy::kNoTickAllSlot;
    assert(!MultiCallPolicy::SetTickAllSlot(activeSlot, MultiCallPolicy::kThisSlot, true, 1));
    assert(activeSlot == MultiCallPolicy::kNoTickAllSlot);
    assert(!MultiCallPolicy::SetTickAllSlot(activeSlot, 0, true, 0));
    assert(activeSlot == MultiCallPolicy::kNoTickAllSlot);

    // 2. Four setups (this=-1, p0=0, p1=1, p2=2): only ONE Tick-All active at any moment.
    assert(MultiCallPolicy::SetTickAllSlot(activeSlot, MultiCallPolicy::kThisSlot, true, 4));
    assert(activeSlot == MultiCallPolicy::kThisSlot);
    assert(MultiCallPolicy::SetTickAllSlot(activeSlot, 2, true, 164));
    assert(activeSlot == 2); // switching clears -1 automatically
    assert(MultiCallPolicy::SetTickAllSlot(activeSlot, 1, true, 5));
    assert(activeSlot == 1);
    MultiCallPolicy::NormalizeTickAllSlot(activeSlot, 1, 1);
    assert(activeSlot == MultiCallPolicy::kNoTickAllSlot);

    // 3. 164-unit summon partitioning into bounded chunks (<=16 per frame).
    auto chunks = MultiCallPolicy::MakeBatchChunks(164, MultiCallPolicy::kDefaultChunkSize);
    assert(chunks.size() == 11);
    size_t seen = 0;
    for (const auto &[start, end] : chunks) {
        assert(start == seen);
        assert(end > start && (end - start) <= 16);
        seen = end;
    }
    assert(seen == 164);

    // Caller dispatches all 650 calls, with one pause between adjacent calls.
    size_t dispatched = 0;
    int elapsedMs = 0;
    MultiCallPolicy::RunBatch(650, 1000,
        [&](size_t start, size_t end) {
            assert(start == dispatched && end == start + 1);
            assert(elapsedMs == static_cast<int>(start) * 1000);
            dispatched = end;
        },
        [] { return false; },
        [&](int milliseconds) { elapsedMs += milliseconds; });
    assert(dispatched == 650 && elapsedMs == 649000);

    dispatched = 0;
    MultiCallPolicy::RunBatch(650, 0,
        [&](size_t start, size_t end) {
            assert(start == dispatched && end - start <= MultiCallPolicy::kDefaultChunkSize);
            dispatched = end;
        },
        [] { return false; },
        [](int) {});
    assert(dispatched == 650);

    dispatched = 0;
    elapsedMs = 0;
    MultiCallPolicy::RunBatch(650, 1000,
        [&](size_t, size_t end) { dispatched = end; },
        [&] { return elapsedMs >= 50; },
        [&](int milliseconds) { elapsedMs += milliseconds; });
    assert(dispatched == 1 && elapsedMs == 50);
    std::puts("PASS: Caller dispatches 650 calls with 649 rests of 1000 ms, or 650 with zero Rest. Cancellation verified.");

    // 4. Field value category filter classification check (Int, Float, Bool, String, Object, Others).
    nlohmann::ordered_json snap = nlohmann::ordered_json::object();
    snap["System.Int32 hp"] = 100;
    snap["System.Single speed"] = 4.5f;
    snap["System.Boolean alive"] = true;
    snap["System.String title"] = "Player";
    snap["UnityEngine.Transform tr"] = {{"__ref", "Transform"}, {"__addr", "0x1000"}};
    snap["CustomStruct extra"] = nullptr;

    InspectorUI::Rows rows;
    rows.Build(snap, false, "");
    assert(rows.rows.size() == 6);
    rows.Filter("", InspectorUI::FieldKind::Int);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "hp");
    rows.Filter("", InspectorUI::FieldKind::Float);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "speed");
    rows.Filter("", InspectorUI::FieldKind::Bool);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "alive");
    rows.Filter("", InspectorUI::FieldKind::String);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "title");
    rows.Filter("", InspectorUI::FieldKind::Object);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "tr");
    rows.Filter("", InspectorUI::FieldKind::Others);
    assert(rows.visible.size() == 1 && rows.rows[rows.visible[0]].name == "extra");

    std::printf("PASS: MultiCall exclusive Tick-All, 164-unit chunking (11 chunks), and field filters verified.\n");
    return 0;
}
