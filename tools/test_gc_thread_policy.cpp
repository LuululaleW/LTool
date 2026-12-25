#include "../app/src/main/jni/Il2cpp/RuntimeThreadPolicy.h"
#include "../app/src/main/jni/Il2cpp/RawObjectBatch.h"

struct Api {
    static inline int object, engine;
    static inline int *current = nullptr;
    static inline void *owner = nullptr;
    static inline int attaches = 0, detaches = 0;
    static inline bool fail = false;
    static int *Current() { return current; }
    static void *&Owner() { return owner; }
    static bool AttachReady() { ++attaches; if (fail) return false; current = &object; return true; }
    static void Detach(int *thread) { if (current == thread) current = nullptr; ++detaches; }
};
using Lease = Il2cpp::Detail::ThreadLease<Api>;
static int Check() {
    {
        Lease lease;
        if (!lease || Api::attaches != 1 || Api::owner != &lease) return 1;
        { Lease nested; if (!nested || Api::attaches != 1) return 2; }
        if (Api::detaches) return 3;
        {
            Lease::Pause waiting;
            if (Api::current || Api::detaches != 1) return 4;
            if (!waiting.Resume() || !Api::current || Api::attaches != 2) return 5;
            if (!waiting.Resume() || Api::attaches != 2) return 6;
        }
        if (!Api::current) return 7;
    }
    if (Api::current || Api::owner || Api::detaches != 2) return 8;
    Api::current = &Api::engine;
    { Lease engineOwned; { Lease::Pause waiting; if (Api::current != &Api::engine) return 9; } }
    if (Api::current != &Api::engine || Api::detaches != 2) return 10;
    Api::current = nullptr; Api::fail = true;
    { Lease failed; if (failed || Api::owner || Api::current) return 11; }
    Api::fail = false;
    {
        Lease lease;
        Lease::Pause waiting;
        Api::fail = true;
        if (waiting.Resume() || lease || Api::current) return 12;
    }
    Api::fail = false;
    if (Api::owner) return 13;
    static int a, b, c;
    static int *first[] = {&a, nullptr, &b};
    static int *second[] = {&c, &a};
    static Il2cpp::GC::Detail::RawObjectBatch<int, 4> batch;
    batch.Append(nullptr, 1, 4); batch.Append(first, -1, 4);
    if (batch.size) return 14;
    batch.Append(first, 3, 4); batch.Append(second, 2, 4);
    if (batch.size != 4 || batch.truncated || batch.objects[0] != &a || batch.objects[1] != &b || batch.objects[2] != &c || batch.objects[3] != &a) return 15;
    batch.Append(first, 1, 4);
    if (batch.size != 4 || !batch.truncated) return 16;
    static Il2cpp::GC::Detail::RawObjectBatch<int, 2> small;
    small.Append(first, 3, 100);
    if (small.size != 2 || small.truncated) return 17;
    small.Append(second, 2, 100);
    if (!small.truncated || small.size != 2) return 18;
    static Il2cpp::GC::Detail::RawObjectBatch<int, 2> zero;
    zero.Append(first, 3, 0);
    if (zero.size || !zero.truncated) return 19;
    return 0;
}
#if defined(_WIN32)
extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);
extern "C" void mainCRTStartup() { ExitProcess(Check()); }
#else
int main() { return Check(); }
#endif
