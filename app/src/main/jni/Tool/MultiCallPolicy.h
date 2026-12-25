#pragma once

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace MultiCallPolicy {

// Exclusive Tick-All slot constants:
//   -2 = no slot has Tick-All active
//   -1 = `this` instance slot
//  >=0 = parameter index k
constexpr int kNoTickAllSlot = -2;
constexpr int kThisSlot = -1;
constexpr size_t kDefaultChunkSize = 16;

// Never auto-enable Tick All; clear it if available candidate count drops to <= 1.
inline void NormalizeTickAllSlot(int &activeSlot, int slot, size_t candidateCount) {
    if (candidateCount <= 1 && activeSlot == slot) {
        activeSlot = kNoTickAllSlot;
    }
}

// Exclusively enable `slot` if `checked && candidateCount > 1`; clear if unchecked or insufficient candidates.
inline bool SetTickAllSlot(int &activeSlot, int slot, bool checked, size_t candidateCount) {
    if (!checked) {
        if (activeSlot == slot) activeSlot = kNoTickAllSlot;
        return false;
    }
    if (candidateCount <= 1) {
        if (activeSlot == slot) activeSlot = kNoTickAllSlot;
        return false;
    }
    activeSlot = slot;
    return true;
}

inline std::vector<std::pair<size_t, size_t>> MakeBatchChunks(size_t totalCalls, size_t maxPerChunk = kDefaultChunkSize) {
    std::vector<std::pair<size_t, size_t>> chunks;
    if (totalCalls == 0) return chunks;
    const size_t step = std::max<size_t>(1, maxPerChunk);
    chunks.reserve((totalCalls + step - 1) / step);
    for (size_t start = 0; start < totalCalls; start += step) {
        chunks.emplace_back(start, std::min(totalCalls, start + step));
    }
    return chunks;
}


// The Caller worker supplies the runtime dispatch and waits without holding a runtime lock.
template<class Dispatch, class IsCancelled, class Wait>
void RunBatch(size_t totalCalls, int intervalMs, Dispatch dispatch, IsCancelled isCancelled, Wait wait) {
    if (intervalMs > 0) {
        for (size_t index = 0; index < totalCalls && !isCancelled(); ++index) {
            dispatch(index, index + 1);
            if (index + 1 == totalCalls) break;
            for (int remaining = intervalMs; remaining > 0 && !isCancelled();) {
                const int slice = std::min(50, remaining);
                wait(slice);
                remaining -= slice;
            }
        }
        return;
    }

    for (const auto &chunk : MakeBatchChunks(totalCalls)) {
        if (isCancelled()) break;
        dispatch(chunk.first, chunk.second);
        if (chunk.second < totalCalls) wait(2);
    }
}
} // namespace MultiCallPolicy
