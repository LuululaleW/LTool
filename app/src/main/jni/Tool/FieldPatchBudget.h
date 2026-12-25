#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

namespace FieldPatches {
inline bool WriteChanged(void *destination, const void *value, size_t width) {
    if (!std::memcmp(destination, value, width)) return false;
    std::memcpy(destination, value, width);
    return true;
}
template<class Target, class Capture, class Write>
bool ApplyVisit(Target &target, Capture capture, Write write) {
    if (!target.captured) target = capture(target);
    return write(target);
}
inline int DiscoveryInterval(int previous, bool added) { return added ? 3 : std::min(30, previous * 2); }
// A compiled work list: no per-tick target-list rebuild or nested full sweep.
class WorkCursor {
    std::vector<size_t> ends;
    size_t position = 0;
public:
    void Build(const std::vector<size_t> &counts) {
        ends.clear(); ends.reserve(counts.size());
        size_t total = 0;
        for (auto count : counts) { total += count; ends.push_back(total); }
        position = total ? position % total : 0;
    }
    size_t Total() const { return ends.empty() ? 0 : ends.back(); }
    template<class Continue, class Visit>
    size_t Run(size_t maximum, Continue keepGoing, Visit visit) {
        const size_t total = Total(), limit = std::min(maximum, total);
        size_t done = 0;
        while (done < limit && keepGoing()) {
            const size_t group = static_cast<size_t>(std::upper_bound(ends.begin(), ends.end(), position) - ends.begin());
            const size_t item = position - (group ? ends[group - 1] : 0);
            position = (position + 1 == total) ? 0 : position + 1;
            visit(group, item);
            ++done;
        }
        return done;
    }
};
}
