#include "../app/src/main/jni/Tool/ObjectPickerOrder.h"

// Freestanding Windows entry permits testing with the bundled NDK compiler.
static int CheckOrder() {
    static const char *const ordered[] = {"", "0", "1", "2", "10", "10000000000000000000000000000000",
        "Unit", "Unit 2", "Unit 10", "???? Lv.1", "???? Lv.2", "???? Lv.4", "???? Lv.10"};
    // Test numeric runs, equality and strict weak ordering without assuming this fixture is sorted.
    if (!PickerNameLess("???? Lv.1", "???? Lv.4")) return 1;
    if (!PickerNameLess("???? Lv.2", "???? Lv.10")) return 2;
    if (PickerNameLess("Lv.01", "Lv.1") || PickerNameLess("Lv.1", "Lv.01")) return 3;
    if (!PickerNameLess("99999999999999999999999999999", "100000000000000000000000000000")) return 4;
    if (!PickerNameLess("", "Unit") || PickerNameLess("Unit", "")) return 5;
    for (auto a : ordered) {
        if (PickerNameLess(a, a)) return 6;
        for (auto b : ordered) {
            if (PickerNameLess(a, b) && PickerNameLess(b, a)) return 7;
            for (auto c : ordered)
                if (PickerNameLess(a, b) && PickerNameLess(b, c) && !PickerNameLess(a, c)) return 8;
        }
    }
    return 0;
}

#if defined(_WIN32)
extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);
extern "C" void mainCRTStartup() { ExitProcess(CheckOrder()); }
#else
int main() { return CheckOrder(); }
#endif
