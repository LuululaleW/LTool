// Android-LibTool-New/app/src/main/jni/Includes/CrashLogger.h
// C++17 / CrashLogger.h / Android ARM64 / Overwrite-on-launch boot-step & signal crash logger
#pragma once

#include <android/log.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <mutex>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>

namespace CrashLogger
{
namespace detail
{
inline std::mutex &LogMtx()
{
    static std::mutex m;
    return m;
}

inline char gPrimaryPath[512] = {0};
inline char gMirrorPath[512] = {0};
inline char gEdition[64] = "Unknown";
inline char gLastStep[256] = "NATIVE_UNINITIALIZED";
inline struct timespec gStartTs{};
inline std::atomic<bool> gInited{false};
inline std::atomic<bool> gHandlerInstalled{false};
inline std::atomic_flag gInCrash = ATOMIC_FLAG_INIT;
inline struct sigaction gOldActs[32];

inline const char *SafeBaseName(const char *p)
{
    if (!p) return "?";
    const char *last = p;
    for (const char *c = p; *c; ++c)
    {
        if (*c == '/') last = c + 1;
    }
    return last;
}

inline void RawAppendFile(const char *path, const char *data, size_t len)
{
    if (!path || !path[0] || !data || len == 0)
        return;
    int fd = ::open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    size_t off = 0;
    while (off < len)
    {
        ssize_t w = ::write(fd, data + off, len - off);
        if (w <= 0) break;
        off += static_cast<size_t>(w);
    }
    ::fsync(fd);
    ::close(fd);
}

inline void RawWriteAllPaths(const char *data, size_t len)
{
    RawAppendFile(gPrimaryPath, data, len);
    if (gMirrorPath[0] && std::strcmp(gMirrorPath, gPrimaryPath) != 0)
        RawAppendFile(gMirrorPath, data, len);
}

inline char *AppendStr(char *dst, char *end, const char *s)
{
    if (!s) s = "(null)";
    while (*s && dst + 1 < end)
        *dst++ = *s++;
    *dst = '\0';
    return dst;
}

inline char *AppendHex64(char *dst, char *end, uint64_t val)
{
    dst = AppendStr(dst, end, "0x");
    static constexpr char kHex[] = "0123456789abcdef";
    bool started = false;
    for (int shift = 60; shift >= 0; shift -= 4)
    {
        int d = static_cast<int>((val >> shift) & 0xF);
        if (d != 0 || started || shift == 0)
        {
            started = true;
            if (dst + 1 < end)
                *dst++ = kHex[d];
        }
    }
    *dst = '\0';
    return dst;
}

inline char *AppendDec64(char *dst, char *end, int64_t val)
{
    if (val < 0)
    {
        if (dst + 1 < end) *dst++ = '-';
        val = -val;
    }
    char rev[24];
    int n = 0;
    uint64_t u = static_cast<uint64_t>(val);
    do
    {
        rev[n++] = static_cast<char>('0' + (u % 10));
        u /= 10;
    } while (u > 0 && n < 24);
    while (n > 0 && dst + 1 < end)
        *dst++ = rev[--n];
    *dst = '\0';
    return dst;
}

inline const char *SigName(int sig)
{
    switch (sig)
    {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS:  return "SIGBUS";
    case SIGFPE:  return "SIGFPE";
    case SIGILL:  return "SIGILL";
    default:      return "SIGNAL";
    }
}

inline void SignalHandler(int sig, siginfo_t *info, void *ucontextVoid)
{
    if (gInCrash.test_and_set())
    {
        _exit(128 + sig);
    }

    uint64_t pc = 0, lr = 0, sp = 0, fp = 0;
    if (ucontextVoid)
    {
#if defined(__aarch64__)
        auto *uc = reinterpret_cast<ucontext_t *>(ucontextVoid);
        pc = static_cast<uint64_t>(uc->uc_mcontext.pc);
        fp = static_cast<uint64_t>(uc->uc_mcontext.regs[29]);
        lr = static_cast<uint64_t>(uc->uc_mcontext.regs[30]);
        sp = static_cast<uint64_t>(uc->uc_mcontext.sp);
#endif
    }

    char tname[32] = {0};
    ::prctl(PR_GET_NAME, reinterpret_cast<unsigned long>(tname), 0, 0, 0);
    tname[15] = '\0';

    uint64_t faultAddr = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0ULL;
    int siCode = info ? info->si_code : 0;

    // 1. Async-signal-safe minimal crash record flushed immediately BEFORE dladdr!
    char buf[1024];
    char *p = buf;
    char *end = buf + sizeof(buf);
    p = AppendStr(p, end, "\n[FATAL NATIVE CRASH]\nEdition: ");
    p = AppendStr(p, end, gEdition);
    p = AppendStr(p, end, "\nThread: ");
    p = AppendStr(p, end, tname[0] ? tname : "?");
    p = AppendStr(p, end, "\nSignal: ");
    p = AppendStr(p, end, SigName(sig));
    p = AppendStr(p, end, " (");
    p = AppendDec64(p, end, sig);
    p = AppendStr(p, end, "), si_code=");
    p = AppendDec64(p, end, siCode);
    p = AppendStr(p, end, ", fault_addr=");
    p = AppendHex64(p, end, faultAddr);
    p = AppendStr(p, end, "\nPC=");
    p = AppendHex64(p, end, pc);
    p = AppendStr(p, end, " LR=");
    p = AppendHex64(p, end, lr);
    p = AppendStr(p, end, " SP=");
    p = AppendHex64(p, end, sp);
    p = AppendStr(p, end, " FP=");
    p = AppendHex64(p, end, fp);
    p = AppendStr(p, end, "\nLastCompletedStep: ");
    p = AppendStr(p, end, gLastStep);
    p = AppendStr(p, end, "\n");
    RawWriteAllPaths(buf, static_cast<size_t>(p - buf));

    // 2. Best-effort module + offset resolution & x29 frame backtrace
    Dl_info dliPc{}, dliLr{};
    char symBuf[2048];
    char *sp2 = symBuf;
    char *end2 = symBuf + sizeof(symBuf);
    if (pc && ::dladdr(reinterpret_cast<void *>(pc), &dliPc) && dliPc.dli_fname)
    {
        uintptr_t base = reinterpret_cast<uintptr_t>(dliPc.dli_fbase);
        sp2 = AppendStr(sp2, end2, "PC_Module: ");
        sp2 = AppendStr(sp2, end2, SafeBaseName(dliPc.dli_fname));
        sp2 = AppendStr(sp2, end2, "+");
        sp2 = AppendHex64(sp2, end2, pc >= base ? (pc - base) : pc);
        if (dliPc.dli_sname)
        {
            sp2 = AppendStr(sp2, end2, " (");
            sp2 = AppendStr(sp2, end2, dliPc.dli_sname);
            sp2 = AppendStr(sp2, end2, ")");
        }
        sp2 = AppendStr(sp2, end2, "\n");
    }
    if (lr && ::dladdr(reinterpret_cast<void *>(lr), &dliLr) && dliLr.dli_fname)
    {
        uintptr_t base = reinterpret_cast<uintptr_t>(dliLr.dli_fbase);
        sp2 = AppendStr(sp2, end2, "LR_Module: ");
        sp2 = AppendStr(sp2, end2, SafeBaseName(dliLr.dli_fname));
        sp2 = AppendStr(sp2, end2, "+");
        sp2 = AppendHex64(sp2, end2, lr >= base ? (lr - base) : lr);
        if (dliLr.dli_sname)
        {
            sp2 = AppendStr(sp2, end2, " (");
            sp2 = AppendStr(sp2, end2, dliLr.dli_sname);
            sp2 = AppendStr(sp2, end2, ")");
        }
        sp2 = AppendStr(sp2, end2, "\n");
    }
    uint64_t curFp = fp;
    for (int depth = 0; depth < 10 && sp && curFp >= sp && curFp < sp + 0x400000ULL && (curFp & 7ULL) == 0ULL; ++depth)
    {
        uint64_t nextFp = *reinterpret_cast<const uint64_t *>(curFp);
        uint64_t retAddr = *reinterpret_cast<const uint64_t *>(curFp + 8ULL);
        if (retAddr < 0x10000ULL)
            break;
        sp2 = AppendStr(sp2, end2, "BT#");
        sp2 = AppendDec64(sp2, end2, depth);
        sp2 = AppendStr(sp2, end2, ": ");
        Dl_info dliBt{};
        if (::dladdr(reinterpret_cast<void *>(retAddr), &dliBt) && dliBt.dli_fname)
        {
            uintptr_t base = reinterpret_cast<uintptr_t>(dliBt.dli_fbase);
            sp2 = AppendStr(sp2, end2, SafeBaseName(dliBt.dli_fname));
            sp2 = AppendStr(sp2, end2, "+");
            sp2 = AppendHex64(sp2, end2, retAddr >= base ? (retAddr - base) : retAddr);
        }
        else
        {
            sp2 = AppendHex64(sp2, end2, retAddr);
        }
        sp2 = AppendStr(sp2, end2, "\n");
        if (nextFp <= curFp || nextFp >= sp + 0x400000ULL)
            break;
        curFp = nextFp;
    }
    if (sp2 > symBuf)
        RawWriteAllPaths(symBuf, static_cast<size_t>(sp2 - symBuf));

    // Re-raise via previous handler or default termination
    if (sig >= 0 && sig < 32)
        ::sigaction(sig, &gOldActs[sig], nullptr);
    ::raise(sig);
    _exit(128 + sig);
}

inline std::string QueryJavaStaticString(JavaVM *vm, const char *methodName)
{
    std::string out;
    if (!vm || !methodName) return out;
    JNIEnv *env = nullptr;
    bool attached = false;
    jint r = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED)
    {
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
            attached = true;
        else
            return out;
    }
    if (env)
    {
        if (jclass cls = env->FindClass("com/LunariteStudio/UnityPlayerActivity"))
        {
            if (jmethodID mid = env->GetStaticMethodID(cls, methodName, "()Ljava/lang/String;"))
            {
                if (jstring js = static_cast<jstring>(env->CallStaticObjectMethod(cls, mid)))
                {
                    const char *utf = env->GetStringUTFChars(js, nullptr);
                    if (utf)
                    {
                        out = utf;
                        env->ReleaseStringUTFChars(js, utf);
                    }
                    env->DeleteLocalRef(js);
                }
            }
            env->DeleteLocalRef(cls);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();
    }
    if (attached)
        vm->DetachCurrentThread();
    return out;
}

inline std::string ReadCmdlinePkg()
{
    int fd = ::open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[256] = {0};
    ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return {};
    std::string s(buf);
    auto col = s.find(':');
    if (col != std::string::npos) s.resize(col);
    return s;
}
} // namespace detail

inline void Step(const char *stepMsg)
{
    if (!stepMsg || !stepMsg[0]) return;
    std::lock_guard<std::mutex> lk(detail::LogMtx());

    std::strncpy(detail::gLastStep, stepMsg, sizeof(detail::gLastStep) - 1);
    detail::gLastStep[sizeof(detail::gLastStep) - 1] = '\0';

    long long ms = 0;
    if (detail::gStartTs.tv_sec != 0 || detail::gStartTs.tv_nsec != 0)
    {
        struct timespec now{};
        ::clock_gettime(CLOCK_MONOTONIC, &now);
        ms = (now.tv_sec - detail::gStartTs.tv_sec) * 1000LL
           + (now.tv_nsec - detail::gStartTs.tv_nsec) / 1000000LL;
        if (ms < 0) ms = 0;
    }

    char line[384];
    int n = std::snprintf(line, sizeof(line), "[+native %lldms] %s\n", ms, stepMsg);
    if (n > 0)
    {
        size_t len = std::min(static_cast<size_t>(n), sizeof(line) - 1);
        detail::RawWriteAllPaths(line, len);
    }
    __android_log_print(ANDROID_LOG_INFO, "WSCrashLog", "%s", stepMsg);
}

inline void Init(JavaVM *vm, const char *editionName)
{
    if (detail::gInited.exchange(true))
        return;

    std::lock_guard<std::mutex> lk(detail::LogMtx());
    ::clock_gettime(CLOCK_MONOTONIC, &detail::gStartTs);
    if (editionName && editionName[0])
    {
        std::strncpy(detail::gEdition, editionName, sizeof(detail::gEdition) - 1);
        detail::gEdition[sizeof(detail::gEdition) - 1] = '\0';
    }

    std::string p = detail::QueryJavaStaticString(vm, "getCrashLogPath");
    std::string m = detail::QueryJavaStaticString(vm, "getCrashLogMirrorPath");
    if (p.empty())
    {
        std::string pkg = detail::ReadCmdlinePkg();
        if (pkg.empty()) pkg = "com.LunariteStudio.WastelandStory";
        p = "/sdcard/Android/data/" + pkg + "/files/ws_crash_log.txt";
    }
    if (m.empty())
        m = "/sdcard/Download/WastelandStory_crash_log.txt";

    std::strncpy(detail::gPrimaryPath, p.c_str(), sizeof(detail::gPrimaryPath) - 1);
    detail::gPrimaryPath[sizeof(detail::gPrimaryPath) - 1] = '\0';
    std::strncpy(detail::gMirrorPath, m.c_str(), sizeof(detail::gMirrorPath) - 1);
    detail::gMirrorPath[sizeof(detail::gMirrorPath) - 1] = '\0';

    // Install POSIX crash handlers for fatal abort/fault signals.
    // Never intercept SIGSEGV or overwrite the Java main thread's sigaltstack:
    // ART libsigchain, BoehmGC (libil2cpp), and Houdini rely on their own SIGSEGV handlers/stacks.
    if (!detail::gHandlerInstalled.exchange(true))
    {
        struct sigaction sa{};
        sa.sa_sigaction = detail::SignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO;

        static constexpr int kSigs[] = {SIGABRT, SIGBUS, SIGFPE, SIGILL};
        for (int s : kSigs)
            ::sigaction(s, &sa, &detail::gOldActs[s]);
    }

    char edLine[128];
    int n = std::snprintf(edLine, sizeof(edLine), "Edition: %s\n", detail::gEdition);
    if (n > 0)
        detail::RawWriteAllPaths(edLine, static_cast<size_t>(n));
}
} // namespace CrashLogger
