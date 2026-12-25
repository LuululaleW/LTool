#include "CrashLog.h"
#include "Tool/Core/Internal.h"
#include <android/log.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <unwind.h>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr const char *kTag = "LibToolCrash";
char g_dir[512] = {};
struct sigaction g_oldSEGV {}, g_oldABRT {}, g_oldBUS {}, g_oldILL {}, g_oldFPE {};
volatile sig_atomic_t g_busy = 0;

// Best-effort async-signal-safe output: logcat plus an optional file descriptor.
void emit(int fd, const char *s) {
    __android_log_write(ANDROID_LOG_FATAL, kTag, s);
    if (fd >= 0) {
        size_t n = strlen(s);
        ssize_t w = write(fd, s, n);
        (void)w;
    }
}

struct UnwindState {
    void **frames;
    int count;
    int max;
};
_Unwind_Reason_Code collectFrame(_Unwind_Context *ctx, void *arg) {
    auto *s = static_cast<UnwindState *>(arg);
    if (s->count >= s->max)
        return _URC_END_OF_STACK;
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc)
        s->frames[s->count++] = reinterpret_cast<void *>(pc);
    return _URC_NO_REASON;
}

struct sigaction *oldFor(int sig) {
    switch (sig) {
    case SIGSEGV: return &g_oldSEGV;
    case SIGABRT: return &g_oldABRT;
    case SIGBUS: return &g_oldBUS;
    case SIGILL: return &g_oldILL;
    case SIGFPE: return &g_oldFPE;
    default: return nullptr;
    }
}

void handler(int sig, siginfo_t *info, void *uctx) {
    if (g_busy) {
        signal(sig, SIG_DFL);
        raise(sig);
        _exit(128 + sig);
    }
    g_busy = 1;

    long t = static_cast<long>(time(nullptr));
    char path[640];
    snprintf(path, sizeof path, "%s/crash-%ld-%d.log", g_dir, t, static_cast<int>(getpid()));
    int fd = g_dir[0] ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600) : -1;

    char line[512];
    snprintf(line, sizeof line,
             "==== LibTool crash ==== signal=%d fault_addr=%p pid=%d tid=%d time=%ld",
             sig, info ? info->si_addr : nullptr, static_cast<int>(getpid()),
             static_cast<int>(gettid()), t);
    emit(fd, line);

    void *frames[96];
    UnwindState us{frames, 0, 96};
    _Unwind_Backtrace(collectFrame, &us);
    int n = us.count;
    for (int i = 0; i < n; ++i) {
        Dl_info di {};
        unsigned long pc = reinterpret_cast<unsigned long>(frames[i]);
        if (dladdr(frames[i], &di) && di.dli_fname) {
            const char *base = strrchr(di.dli_fname, '/');
            base = base ? base + 1 : di.dli_fname;
            unsigned long off = pc - reinterpret_cast<unsigned long>(di.dli_fbase);
            snprintf(line, sizeof line, "  #%02d pc %012lx  %s+0x%lx", i, off, base, off);
        } else {
            snprintf(line, sizeof line, "  #%02d pc %012lx", i, pc);
        }
        emit(fd, line);
    }
    if (fd >= 0) {
        emit(fd, "==== end backtrace ====");
        close(fd);
    }

    // Chain to the previous (Unity/Android) handler so a tombstone is still made.
    struct sigaction *old = oldFor(sig);
    if (old) {
        if ((old->sa_flags & SA_SIGINFO) && old->sa_sigaction)
            old->sa_sigaction(sig, info, uctx);
        else if (old->sa_handler && old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN)
            old->sa_handler(sig);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void installOne(int sig, struct sigaction *old) {
    struct sigaction sa {};
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, old);
}

void rearmOne(int sig, struct sigaction *old) {
    struct sigaction cur {};
    if (sigaction(sig, nullptr, &cur) != 0)
        return;
    if ((cur.sa_flags & SA_SIGINFO) && cur.sa_sigaction == handler)
        return; // still ours
    // Unity/Android replaced us; remember its handler for chaining and retake.
    installOne(sig, old);
}
} // namespace

namespace CrashLog {
void Install() {
    static bool done = false;
    if (done)
        return;
    done = true;

    auto dir = Core::PrivateDirectory();
    if (!dir.empty())
        snprintf(g_dir, sizeof g_dir, "%s", dir.c_str());

    static char stackMem[65536];
    stack_t alt {};
    alt.ss_sp = stackMem;
    alt.ss_size = sizeof stackMem;
    alt.ss_flags = 0;
    sigaltstack(&alt, nullptr);

    installOne(SIGSEGV, &g_oldSEGV);
    installOne(SIGABRT, &g_oldABRT);
    installOne(SIGBUS, &g_oldBUS);
    installOne(SIGILL, &g_oldILL);
    installOne(SIGFPE, &g_oldFPE);
    __android_log_print(ANDROID_LOG_INFO, kTag, "Crash logging installed; dir=%s",
                        g_dir[0] ? g_dir : "(logcat only)");
}

void ReArm() {
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(2))
        return;
    last = now;
    rearmOne(SIGSEGV, &g_oldSEGV);
    rearmOne(SIGABRT, &g_oldABRT);
    rearmOne(SIGBUS, &g_oldBUS);
    rearmOne(SIGILL, &g_oldILL);
    rearmOne(SIGFPE, &g_oldFPE);
}
} // namespace CrashLog