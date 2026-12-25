#include "../app/src/main/jni/Il2cpp/ObjectSearchPlan.h"

struct Class { int mask; };
static Class query{1}, implementation{1}, inheritedImplementation{3}, unrelated{2};
static Class *const classes[] = {nullptr, &query, &implementation, &unrelated, &inheritedImplementation};
static Class *scanned[8];
static int count, enumerations, comparisons;

static int CheckSearch() {
    auto enumerate = [](auto visit) {
        ++enumerations;
        for (auto candidate : classes) if (!visit(candidate)) return;
    };
    auto assignable = [](Class *requested, Class *candidate) {
        ++comparisons;
        return (candidate->mask & requested->mask) == requested->mask;
    };
    auto scan = [](Class *candidate) { scanned[count++] = candidate; return true; };
    using Il2cpp::GC::Detail::VisitSearchClasses;
    VisitSearchClasses(&implementation, false, enumerate, assignable, scan);
    if (count != 1 || scanned[0] != &implementation || enumerations || comparisons) return 1;
    count = 0;
    VisitSearchClasses(&query, true, enumerate, assignable, scan);
    if (enumerations != 1 || count != 2 || scanned[0] != &implementation || scanned[1] != &inheritedImplementation) return 2;
    if (comparisons != 3) return 3; // Null and requested interface are not compared/scanned.
    count = 0;
    VisitSearchClasses(&query, true, enumerate, assignable, [](Class *candidate) {
        scanned[count++] = candidate;
        return false; // Aggregation budget is exhausted.
    });
    if (count != 1 || scanned[0] != &implementation) return 4;
    count = 0;
    VisitSearchClasses(static_cast<Class *>(nullptr), true, enumerate, assignable, scan);
    if (count || enumerations != 2) return 5;
    Class noImplementations{8};
    VisitSearchClasses(&noImplementations, true, enumerate, assignable, scan);
    if (count) return 6;
    return 0;
}
#if defined(_WIN32)
extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);
extern "C" void mainCRTStartup() { ExitProcess(CheckSearch()); }
#else
int main() { return CheckSearch(); }
#endif
