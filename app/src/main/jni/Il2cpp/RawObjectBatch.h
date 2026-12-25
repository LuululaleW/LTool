#pragma once

namespace Il2cpp::GC::Detail {
// Stack storage stays visible to IL2CPP's conservative collector until handles exist.
// The stopped-world callback must not allocate, lock or call back into the GC.
template <typename Object, unsigned Capacity> struct RawObjectBatch {
    Object *objects[Capacity]{};
    unsigned size = 0;
    bool truncated = false;
    void Append(Object **input, int count, unsigned limit) noexcept {
        if (!input || count <= 0) return;
        if (limit > Capacity) limit = Capacity;
        for (int i = 0; i < count; ++i) {
            if (!input[i]) continue;
            if (size == limit) { truncated = true; return; }
            objects[size++] = input[i];
        }
    }
};
}
