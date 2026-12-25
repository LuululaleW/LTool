#pragma once

namespace Il2cpp::GC::Detail {
// The reference expands interface queries into assignable metadata classes.
// Enumerate must stop when its visitor returns false; Scan false means limit reached.
template <typename Class, typename Enumerate, typename Assignable, typename Scan>
void VisitSearchClasses(Class requested, bool isInterface, Enumerate enumerate,
                        Assignable assignable, Scan scan) {
    if (!requested) return;
    if (!isInterface) { scan(requested); return; }
    enumerate([&](Class candidate) {
        if (!candidate || candidate == requested || !assignable(requested, candidate)) return true;
        return scan(candidate);
    });
}
}
