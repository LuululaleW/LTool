// app/src/main/jni/Tool/FieldPatches.cpp
#include "FieldPatches.h"
#include "FieldPatchBudget.h"
#include "Tool.h"
#include "ReferenceFeatures.h"
#include "imgui/imgui.h"
#include <future>
#include <mutex>
#include <algorithm>
#include <cstring>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace FieldPatches {
namespace {
using Write = std::function<void(Il2CppObject *)>;

struct Target {
    std::shared_ptr<Il2CppObject> owner;
    uint64_t origBits = 0;
    std::shared_ptr<Il2CppObject> origObj;
    bool captured = false;
};

struct ScalarLayout {
    bool isString = false;
    bool fastOffsetValid = false;
    uintptr_t offset = 0;
    uint8_t width = 0;
    uintptr_t cachedPtrOffset = 0;
    bool isUnityObject = false;
};

struct Rule {
    uint64_t id = 0;
    Il2CppClass *klass = nullptr;
    FieldInfo *field = nullptr;
    Il2CppObject *instance = nullptr;
    Core::Json value;
    Write write;
    ScalarLayout layout;
    uint64_t scalarBits = 0;
    std::shared_ptr<Il2CppObject> stringTargetOwner;
    std::vector<Target> targets;
    std::unordered_set<Il2CppObject *> membership;
    size_t capturedCount = 0;
    std::string error;
    bool truncated = false;
    bool restoring = false;
};

std::mutex mutex;
std::vector<Rule> rules;
std::future<Core::Json> job;
bool running = false;
uint64_t nextId = 1;
Core::Clock::time_point nextScan;
Core::Clock::time_point nextTick;
WorkCursor workCursor;
bool planDirty = true;
size_t lastVisits = 0, lastWrites = 0;
constexpr size_t kMaxAllInstances = 0; // 0 = unlimited

uint8_t ScalarWidthForType(Il2CppType *type)
{
    if (!type) return 0;
    int t = type->type;
    if (type->isEnum()) {
        auto *ek = Il2cpp::GetClassFromType(type);
        auto *bt = ek ? Il2cpp::GetBaseType(ek) : nullptr;
        t = bt ? bt->type : IL2CPP_TYPE_I4;
    }
    switch (t) {
        case IL2CPP_TYPE_BOOLEAN:
        case IL2CPP_TYPE_I1:
        case IL2CPP_TYPE_U1: return 1;
        case IL2CPP_TYPE_I2:
        case IL2CPP_TYPE_U2:
        case IL2CPP_TYPE_CHAR: return 2;
        case IL2CPP_TYPE_I4:
        case IL2CPP_TYPE_U4:
        case IL2CPP_TYPE_R4: return 4;
        case IL2CPP_TYPE_I8:
        case IL2CPP_TYPE_U8:
        case IL2CPP_TYPE_R8: return 8;
        default: return 0;
    }
}

void InitUnityMeta(Il2CppClass *klass, ScalarLayout &out)
{
    static std::once_flag once;
    static Il2CppClass *unityObj = nullptr;
    static uintptr_t ptrOff = 0;
    std::call_once(once, []() {
        unityObj = Il2cpp::FindClass("UnityEngine.Object");
        if (unityObj) {
            if (auto *f = unityObj->getField("m_CachedPtr")) {
                ptrOff = Il2cpp::GetFieldOffset(f);
            }
        }
    });
    if (unityObj && ptrOff >= sizeof(Il2CppObject) && klass && Il2cpp::IsClassParentOf(klass, unityObj)) {
        out.isUnityObject = true;
        out.cachedPtrOffset = ptrOff;
    }
}

ScalarLayout InspectLayout(Il2CppClass *klass, FieldInfo *field)
{
    ScalarLayout layout;
    if (!klass || !field) return layout;
    auto *ft = Il2cpp::GetFieldType(field);
    if (!ft) return layout;
    InitUnityMeta(klass, layout);
    const uintptr_t off = Il2cpp::GetFieldOffset(field);
    const int32_t instSize = Il2cpp::GetClassSize(klass);
    layout.isString = (ft->type == IL2CPP_TYPE_STRING);
    if (layout.isString) {
        if (off >= sizeof(Il2CppObject) && instSize > 0 && off <= static_cast<size_t>(instSize) &&
            sizeof(void *) <= static_cast<size_t>(instSize) - off) {
            layout.offset = off;
            layout.width = sizeof(void *);
            layout.fastOffsetValid = true;
        }
        return layout;
    }
    uint8_t w = ScalarWidthForType(ft);
    if (w > 0 && off >= sizeof(Il2CppObject) && instSize > 0 && off <= static_cast<size_t>(instSize) &&
        w <= static_cast<size_t>(instSize) - off) {
        layout.offset = off;
        layout.width = w;
        layout.fastOffsetValid = true;
    }
    return layout;
}

// Fast GC-safe check usable inside tight Tick() loop without rebuilding class caches.
bool IsLiveTargetFast(Il2CppObject *obj, const ScalarLayout &layout)
{
    if (!obj || !obj->klass) return false;
    if (!layout.isUnityObject) return true;
    uintptr_t nativePtr = 0;
    std::memcpy(&nativePtr, reinterpret_cast<const uint8_t *>(obj) + layout.cachedPtrOffset, sizeof(nativePtr));
    return nativePtr != 0;
}

bool WriteRuleToTarget(const Rule &rule, Il2CppObject *obj)
{
    if (rule.layout.fastOffsetValid && !rule.layout.isString) {
        return WriteChanged(reinterpret_cast<uint8_t *>(obj) + rule.layout.offset, &rule.scalarBits, rule.layout.width);
    }
    if (rule.layout.isString && rule.layout.fastOffsetValid) {
        Il2CppObject *cur = nullptr;
        std::memcpy(&cur, reinterpret_cast<const uint8_t *>(obj) + rule.layout.offset, sizeof(cur));
        if (cur == rule.stringTargetOwner.get()) return false;
        Il2cpp::SetFieldValue(obj, rule.field, rule.stringTargetOwner.get());
        return true;
    }
    rule.write(obj);
    return true;
}

void RestoreRuleTarget(const Rule &rule, const Target &t)
{
    if (!t.captured) return;
    Il2CppObject *obj = t.owner.get();
    if (!obj || !ReferenceUI::ObjectReadable(obj)) return;
    if (rule.layout.fastOffsetValid && !rule.layout.isString) {
        std::memcpy(reinterpret_cast<uint8_t *>(obj) + rule.layout.offset, &t.origBits, rule.layout.width);
        return;
    }
    if (rule.layout.isString) {
        Il2cpp::SetFieldValue(obj, rule.field, t.origObj.get());
        return;
    }
    if (t.origObj) {
        Il2cpp::SetFieldValue(obj, rule.field, Il2cpp::GetUnboxedValue(t.origObj.get()));
    }
}

Target CaptureTarget(const Rule &rule, const std::shared_ptr<Il2CppObject> &owner)
{
    Target t;
    t.owner = owner;
    t.captured = true;
    Il2CppObject *obj = owner.get();
    if (rule.layout.fastOffsetValid && !rule.layout.isString) {
        std::memcpy(&t.origBits, reinterpret_cast<const uint8_t *>(obj) + rule.layout.offset, rule.layout.width);
    } else if (rule.layout.isString) {
        t.origObj = Il2cpp::GC::RetainObject(Il2cpp::GetFieldValueObject(obj, rule.field));
    } else {
        auto *val = Il2cpp::GetFieldValueObject(obj, rule.field);
        if (val) t.origObj = Il2cpp::GC::RetainObject(val);
    }
    return t;
}

struct DiscoveredPool {
    std::vector<std::shared_ptr<Il2CppObject>> owners;
    bool truncated = false;
};

DiscoveredPool DiscoverClassOwners(Il2CppClass *klass)
{
    DiscoveredPool pool;
    static Il2CppClass *unityObj = Il2cpp::FindClass("UnityEngine.Object");
    if (unityObj && Il2cpp::IsClassParentOf(klass, unityObj)) {
        try {
            auto unitySnap = Il2cpp::GC::FindUnityObjectsSnapshot(klass, kMaxAllInstances);
            pool.truncated = unitySnap.truncated;
            pool.owners.reserve(unitySnap.objects.size());
            for (auto &o : unitySnap.objects) {
                if (o && ReferenceUI::IsUnityObjectAlive(o.get()) && ReferenceUI::ObjectReadable(o.get()))
                    pool.owners.push_back(std::move(o));
            }
            if (!pool.owners.empty()) return pool;
        } catch (...) {
            // Fall through to GC snapshot when FindObjectsOfTypeAll is unavailable.
        }
    }
    auto snap = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, kMaxAllInstances);
    pool.truncated = snap.truncated;
    pool.owners.reserve(snap.objects.size());
    for (auto &o : snap.objects) {
        if (o && ReferenceUI::ObjectReadable(o.get()) && ReferenceUI::IsUnityObjectAlive(o.get()))
            pool.owners.push_back(std::move(o));
    }
    return pool;
}

struct ClassCache {
    DiscoveredPool pool;
    std::unordered_set<Il2CppObject *> known;
    Core::Clock::time_point due;
    int interval = 3;
};
std::map<Il2CppClass *, ClassCache> classCaches;
void RebuildWorkPlan() {
    std::vector<size_t> sizes;
    sizes.reserve(rules.size());
    for (const auto &rule : rules) sizes.push_back(rule.error.empty() ? rule.targets.size() : 0);
    workCursor.Build(sizes);
    planDirty = false;
}
void QueueTarget(Rule &rule, const std::shared_ptr<Il2CppObject> &owner) {
    if (!owner || !rule.membership.insert(owner.get()).second) return;
    Target target; target.owner = owner;
    rule.targets.push_back(std::move(target));
    planDirty = true;
}
void PruneClassCaches() {
    std::set<Il2CppClass *> active;
    for (const auto &rule : rules) if (!rule.instance && !rule.restoring) active.insert(rule.klass);
    for (auto it = classCaches.begin(); it != classCaches.end();)
        if (!active.count(it->first)) it = classCaches.erase(it); else ++it;
    planDirty = true;
}
void PrepareRuleValueAndTargets(Rule &rule, const DiscoveredPool &pool)
{
    rule.layout = InspectLayout(rule.klass, rule.field);
    auto encoded = Core::Native::PrepareFieldWrite(rule.field, rule.value);
    rule.write = std::move(encoded.write);
    rule.scalarBits = encoded.scalarBits;
    rule.stringTargetOwner = std::move(encoded.reference);
    rule.targets.reserve(pool.owners.size());
    rule.membership.reserve(pool.owners.size());
    for (const auto &owner : pool.owners) QueueTarget(rule, owner);
    rule.truncated = pool.truncated;
    // Originals are captured immediately before the first budgeted write.
    // Preparing or rejecting a rule never touches the inspected object's data.
}

void Start(std::function<Core::Json()> work)
{
    if (running) return;
    bool expected = false;
    if (!Core::Shared().busy.compare_exchange_strong(expected, true)) {
        Tool::AddNotification("Field patch", "Wait for the current operation.", false, 3);
        return;
    }
    try {
        job = std::async(std::launch::async, [work = std::move(work)] {
            // Acquire the render gate before dispatching any GC traversal.
            // The renderer reuses its completed frame while the world pauses.
            std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex());
            Il2cpp::RuntimeThreadLease lease;
            if (!lease) return Core::Json{{"error", "Could not attach to IL2CPP."}};
            std::atomic<bool> cancel{false};
            return Core::OnMain(work, cancel);
        });
        running = true;
    } catch (...) {
        Core::Shared().busy = false;
        Tool::AddNotification("Field patch", "Could not start operation.", false, 3);
    }
}

std::string ValueToLuaExpr(FieldInfo *field, const Core::Json &val)
{
    auto *ft = Il2cpp::GetFieldType(field);
    if (val.is_null()) return "nil";
    if (val.is_boolean()) return val.get<bool>() ? "true" : "false";
    if (ft && ft->isEnum() && val.is_string()) {
        if (auto *ec = Il2cpp::GetClassFromType(ft)) {
            if (auto *ef = ec->getField(val.get_ref<const std::string &>().c_str())) {
                int64_t ev = 0;
                Il2cpp::GetFieldStaticValue(ef, &ev);
                return std::to_string(ev);
            }
        }
    }
    if (val.is_string()) return val.dump();
    return val.dump();
}
} // namespace

bool Busy() { return running; }
bool Active() { std::lock_guard<std::mutex> lock(mutex); return !rules.empty(); }

Core::Json StatusJson()
{
    std::lock_guard<std::mutex> lock(mutex);
    Core::Json list = Core::Json::array();
    for (const auto &rule : rules)
    {
        list.push_back({{"id", rule.id},
                        {"class", rule.klass ? Core::Native::Name(rule.klass) : ""},
                        {"field", rule.field ? Il2cpp::GetFieldName(rule.field) : ""},
                        {"all_instances", rule.instance == nullptr},
                        {"value", rule.value},
                        {"targets", rule.targets.size()},
                        {"captured", rule.capturedCount},
                        {"truncated", rule.truncated},
                        {"restoring", rule.restoring},
                        {"error", rule.error}});
    }
    return {{"busy", running}, {"rules", list}, {"count", rules.size()}};
}

void ApplyForClass(Il2CppClass *klass, Il2CppObject *object, Values values, bool allInstances)
{
    if ((!object && (!klass || !allInstances)) || values.empty()) return;
    auto owner = object ? Il2cpp::GC::RetainObject(object) : std::shared_ptr<Il2CppObject>{};
    Start([klass, owner, values = std::move(values), allInstances]() -> Core::Json {
        Il2CppClass *targetKlass = klass;
        if (owner) {
            if (!ReferenceUI::ObjectReadable(owner.get()))
                throw std::runtime_error("Object is no longer readable.");
            targetKlass = owner->klass;
        }
        if (!targetKlass) throw std::runtime_error("Target class unavailable.");
        if (Il2cpp::GetClassIsValueType(targetKlass))
            throw std::runtime_error("Inspect the owning reference object to patch its fields.");

        // Reject large/conflicting requests before discovery and target allocation.
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (values.size() > 128 || rules.size() + values.size() > 128)
                throw std::runtime_error("At most 128 active field patches.");
            for (const auto &active : rules)
                if (values.count(active.field) && (!active.instance || allInstances || active.instance == owner.get()))
                    throw std::runtime_error("Restore the existing patch for this field and scope before replacing it.");
        }
        for (const auto &[field, value] : values)
            if (!Core::Native::PatchableField(field))
                throw std::runtime_error("Select writable scalar, enum or string instance fields.");
        // Single shared instance discovery across ALL fields passed to Apply().
        DiscoveredPool pool;
        if (allInstances) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                auto cached = classCaches.find(targetKlass);
                if (cached != classCaches.end()) pool = cached->second.pool;
            }
            if (pool.owners.empty()) pool = DiscoverClassOwners(targetKlass);
        } else if (owner) {
            pool.owners.push_back(owner);
        }
        if (pool.owners.empty()) throw std::runtime_error("No live instances found.");

        std::vector<Rule> prepared;
        prepared.reserve(values.size());
        std::vector<std::pair<std::string, std::string>> recPairs;
        for (const auto &[field, value] : values) {
            Rule r;
            r.klass = targetKlass;
            r.field = field;
            r.instance = allInstances ? nullptr : owner.get();
            r.value = value;
            PrepareRuleValueAndTargets(r, pool);
            prepared.push_back(std::move(r));
            const char *fn = Il2cpp::GetFieldName(field);
            if (fn) recPairs.emplace_back(fn, ValueToLuaExpr(field, value));
        }

        {
            std::lock_guard<std::mutex> lock(mutex);
            if (rules.size() + prepared.size() > 128)
                throw std::runtime_error("At most 128 active field patches.");
            for (const auto &rule : prepared) {
                for (const auto &active : rules) {
                    if (active.field != rule.field) continue;
                    if (!active.instance || !rule.instance || active.instance == rule.instance)
                        throw std::runtime_error("Restore the existing patch for this field and scope before replacing it.");
                }
            }
            for (auto &rule : prepared) {
                rule.id = nextId++;
                rules.push_back(std::move(rule));
                planDirty = true;
            }
            if (allInstances && !classCaches.count(targetKlass)) {
                ClassCache cache; cache.pool = pool;
                for (const auto &entry : pool.owners) cache.known.insert(entry.get());
                cache.due = Core::Clock::now() + std::chrono::seconds(3);
                classCaches.emplace(targetKlass, std::move(cache));
            }
            nextScan = Core::Clock::now() + std::chrono::seconds(3);
        }

        (void)recPairs;

        std::string msg = "Scheduled " + std::to_string(prepared.size()) + " field(s) across " +
                          std::to_string(pool.owners.size()) + " instance(s).";
        if (pool.truncated) msg += " (capped at limit)";
        return {{"message", msg}};
    });
}

void Apply(Il2CppObject *object, Values values, bool allInstances)
{
    if (!object || values.empty()) return;
    ApplyForClass(object->klass, object, std::move(values), allInstances);
}

void UpdateOrApplySingle(Il2CppClass *klass, FieldInfo *field, const Core::Json &value, bool allInstances,
                         Il2CppObject *instance)
{
    if (!klass || !field) return;
    uint64_t id = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto &rule : rules)
            if (rule.klass == klass && rule.field == field &&
                ((allInstances && !rule.instance) || (!allInstances && rule.instance == instance))) { id = rule.id; break; }
    }
    if (!id) { Values values{{field, value}}; ApplyForClass(klass, instance, std::move(values), allInstances); return; }
    Start([id, field, value]() -> Core::Json {
        auto encoded = Core::Native::PrepareFieldWrite(field, value);
        std::lock_guard<std::mutex> lock(mutex);
        auto found = std::find_if(rules.begin(), rules.end(), [id](const Rule &rule) { return rule.id == id; });
        if (found == rules.end()) throw std::runtime_error("Field patch was restored before the update.");
        if (found->restoring) throw std::runtime_error("Wait for the field restore to finish.");
        found->value = value;
        found->write = std::move(encoded.write);
        found->scalarBits = encoded.scalarBits;
        found->stringTargetOwner = std::move(encoded.reference);
        found->error.clear();
        planDirty = true;
        return {{"message", "Field patch update scheduled."}};
    });
}

void RestoreByField(Il2CppClass *klass, FieldInfo *field, bool allInstances)
{
    uint64_t foundId = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto &rule : rules) {
            if (rule.klass == klass && rule.field == field && (!allInstances || !rule.instance)) {
                foundId = rule.id;
                break;
            }
        }
    }
    if (foundId) Restore(foundId);
}

void Tick()
{
    const auto begin = Core::Clock::now();
    if (begin < nextTick) return;
    nextTick = begin + std::chrono::milliseconds(8);
    std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
    if (!lock.owns_lock() || rules.empty()) return;
    if (planDirty) RebuildWorkPlan();
    lastWrites = 0;
    lastVisits = workCursor.Run(512, [&] {
        return Core::Clock::now() - begin < std::chrono::microseconds(500);
    }, [&](size_t group, size_t item) {
        auto &rule = rules[group];
        if (!rule.error.empty()) return;
        auto &target = rule.targets[item];
        auto *obj = target.owner.get();
        if (rule.restoring) {
            if (target.captured) {
                try {
                    if (IsLiveTargetFast(obj, rule.layout)) RestoreRuleTarget(rule, target);
                    target.captured = false;
                    target.origObj.reset();
                    --rule.capturedCount;
                } catch (const std::exception &error) {
                    rule.error = error.what(); planDirty = true;
                }
            }
            return;
        }
        if (!IsLiveTargetFast(obj, rule.layout)) return;
        try {
            if (ApplyVisit(target, [&](const Target &original) {
                auto captured = CaptureTarget(rule, original.owner);
                ++rule.capturedCount;
                return captured;
            }, [&](const Target &) { return WriteRuleToTarget(rule, obj); })) ++lastWrites;
        } catch (const std::exception &error) {
            rule.error = error.what();
            planDirty = true;
        }
    });
    const auto before = rules.size();
    rules.erase(std::remove_if(rules.begin(), rules.end(), [](const Rule &rule) {
        return rule.restoring && rule.capturedCount == 0;
    }), rules.end());
    if (rules.size() != before) PruneClassCaches();
}

void Restore(uint64_t id)
{
    Start([id]() -> Core::Json {
        std::lock_guard<std::mutex> lock(mutex);
        auto found = std::find_if(rules.begin(), rules.end(), [id](const Rule &rule) { return rule.id == id; });
        if (found == rules.end()) return {{"message", "Patch was already restored."}};
        found->restoring = true;
        found->error.clear();
        PruneClassCaches();
        return {{"message", "Original field values queued for restore."}};
    });
}

void RestoreAll()
{
    Start([]() -> Core::Json {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto &rule : rules) { rule.restoring = true; rule.error.clear(); }
        PruneClassCaches();
        return {{"message", "Original field values queued for restore."}};
    });
}

void RestoreAllOnMain()
{
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto &rule : rules)
        for (const auto &target : rule.targets) RestoreRuleTarget(rule, target);
    rules.clear();
    classCaches.clear();
    planDirty = true;
}

void Poll()
{
    if (running) {
        if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Core::Json result;
        try { result = job.get(); }
        catch (const std::exception &error) { result = {{"error", error.what()}}; }
        running = false;
        Core::Shared().busy = false;
        if (result.contains("message") || result.contains("error"))
            Tool::AddNotification("Field patch", result.value("error", result.value("message", "")),
                                  !result.contains("error"), 4);
    }
    if (Core::Shared().busy) return;

    Il2CppClass *selected = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (Core::Clock::now() < nextScan) return;
        auto oldest = Core::Clock::time_point::max();
        auto earliest = Core::Clock::time_point::max();
        for (const auto &[klass, cache] : classCaches)
        {
            earliest = std::min(earliest, cache.due);
            if (cache.due < oldest && cache.due <= Core::Clock::now()) { oldest = cache.due; selected = klass; }
        }
        nextScan = selected ? Core::Clock::now() + std::chrono::seconds(3) : earliest;
    }
    if (!selected) return;
    Start([selected]() -> Core::Json {
        DiscoveredPool discovered;
        try { discovered = DiscoverClassOwners(selected); }
        catch (const std::exception &error) {
            std::lock_guard<std::mutex> lock(mutex);
            auto cached = classCaches.find(selected);
            if (cached != classCaches.end()) cached->second.due = Core::Clock::now() + std::chrono::seconds(30);
            return {{"error", error.what()}};
        }
        std::lock_guard<std::mutex> lock(mutex);
        auto cached = classCaches.find(selected);
        if (cached == classCaches.end()) return {{"ok", true}};
        auto &cache = cached->second;
        std::vector<std::shared_ptr<Il2CppObject>> added;
        auto first = std::find_if(rules.begin(), rules.end(), [selected](const Rule &r) { return r.klass == selected && !r.instance; });
        if (first == rules.end()) return {{"ok", true}};
        cache.pool.owners.erase(std::remove_if(cache.pool.owners.begin(), cache.pool.owners.end(), [&](const auto &owner) {
            if (IsLiveTargetFast(owner.get(), first->layout)) return false;
            cache.known.erase(owner.get()); return true;
        }), cache.pool.owners.end());
        for (const auto &owner : discovered.owners) {
            if (!owner || cache.known.count(owner.get())) continue;
            cache.known.insert(owner.get()); cache.pool.owners.push_back(owner); added.push_back(owner);
        }
        cache.pool.truncated = cache.pool.truncated || discovered.truncated;
        for (auto &rule : rules) {
            if (rule.klass != selected || rule.instance || rule.restoring) continue;
            rule.targets.erase(std::remove_if(rule.targets.begin(), rule.targets.end(), [&](const Target &target) {
                if (IsLiveTargetFast(target.owner.get(), rule.layout)) return false;
                rule.membership.erase(target.owner.get());
                if (target.captured) --rule.capturedCount;
                return true;
            }), rule.targets.end());
            // Fan out only new class instances, not every existing object.
            for (const auto &owner : added) QueueTarget(rule, owner);
            rule.truncated = cache.pool.truncated;
        }
        planDirty = true;
        cache.interval = DiscoveryInterval(cache.interval, !added.empty());
        cache.due = Core::Clock::now() + std::chrono::seconds(cache.interval);
        auto earliest = Core::Clock::time_point::max();
        for (const auto &[klass, item] : classCaches) earliest = std::min(earliest, item.due);
        nextScan = std::max(Core::Clock::now() + std::chrono::seconds(3), earliest);
        return {{"ok", true}};
    });
}

void Draw()
{
    struct Row { uint64_t id; std::string label, scope, value, error; size_t count, applied; bool truncated, restoring; };
    std::vector<Row> rows;
    size_t checked = 0, written = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        checked = lastVisits; written = lastWrites;
        for (const auto &rule : rules)
            rows.push_back({rule.id, rule.klass->getFullName() + "::" + Il2cpp::GetFieldName(rule.field),
                            rule.instance ? "This instance" : "For all instances",
                            rule.value.is_string() ? rule.value.get_ref<const std::string &>().substr(0, 256) : rule.value.dump(), rule.error, rule.targets.size(), rule.capturedCount, rule.truncated, rule.restoring});
    }
    if (rows.empty()) return;
    ImGui::SeparatorText("Field patches");
    ImGui::TextWrapped("%zu field rules. Budgeted checking; unchanged values are not rewritten.", rows.size());
    ImGui::TextDisabled("Last pass: %zu checked / %zu written. Discovery backs off from 3 to 30s.", checked, written);
    ImGui::BeginDisabled(running || Core::Shared().busy.load());
    if (ImGui::SmallButton("Restore all fields")) RestoreAll();
    ImGui::SameLine();
    if (ImGui::SmallButton("Find new instances now")) {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto &[klass, cache] : classCaches) { cache.due = Core::Clock::now(); cache.interval = 3; }
        nextScan = Core::Clock::now();
    }
    ImGui::EndDisabled();
    for (const auto &row : rows) {
        ImGui::PushID(static_cast<int>(row.id));
        ImGui::TextWrapped("%s = %s", row.label.c_str(), row.value.c_str());
        ImGui::TextDisabled("%s / %zu instances / %zu initialized%s", row.scope.c_str(), row.count, row.applied,
                            row.truncated ? " (limit reached)" : "");
        if (!row.error.empty()) ImGui::TextWrapped("%s", row.error.c_str());
        if (row.restoring) ImGui::TextDisabled("Restoring original values...");
        ImGui::BeginDisabled(running || Core::Shared().busy.load() || (row.restoring && row.error.empty()));
        if (ImGui::SmallButton("Restore field")) Restore(row.id);
        ImGui::EndDisabled();
        ImGui::PopID();
    }
}
} // namespace FieldPatches
