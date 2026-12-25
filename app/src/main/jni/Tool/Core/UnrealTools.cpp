// app/src/main/jni/Tool/Core/UnrealTools.cpp
#include "UnrealTools.h"
#include "Native.h"
#include "Tool/Frida.h"
#include "Tool/Keyboard.h"
#include "Tool/NativeEngine.h"
#include "Tool/Tool.h"
#include "Tool/WorkspaceUI.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <pthread.h>
#include <sstream>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace Core::Unreal
{
namespace
{

struct UeLayout
{
    std::string libName;
    uintptr_t libBase = 0;
    size_t libSize = 0;

    uintptr_t gobjectsAddr = 0;
    uintptr_t gnamesAddr = 0;
    uintptr_t gworldAddr = 0;
    uintptr_t processEventAddr = 0;
    int processEventIndex = -1;
    bool processEventVerified = false;

    bool chunkedGObjects = true;
    bool useFNamePool = true;
    bool useFProperty = true;

    // UObject offsets (ARM64 LP64 defaults for UE4.25 - UE5.4)
    size_t objVtable = 0x00;
    size_t objFlags = 0x08;
    size_t objIndex = 0x0C;
    size_t objClass = 0x10;
    size_t objName = 0x18;
    size_t objOuter = 0x20;

    // UStruct offsets
    size_t structSuper = 0x40;
    size_t structChildren = 0x48;
    size_t structChildProps = 0x50;
    size_t structSize = 0x58;

    // UClass offsets
    size_t classCdo = 0x118;

    // UFunction offsets
    size_t funcFlags = 0xB0;
    size_t funcNumParms = 0xB4;
    size_t funcParmsSize = 0xB6;
    size_t funcPtr = 0xD8;

    // FField / FProperty (UE4.25+)
    size_t ffClass = 0x08;
    size_t ffNext = 0x20;
    size_t ffName = 0x28;
    size_t fpElemSize = 0x3C;
    size_t fpFlags = 0x40;
    size_t fpOffset = 0x4C;
    size_t fpSubTypeBase = 0x70;

    // UField / UProperty (UE4.0 - UE4.24 fallback)
    size_t ufNext = 0x28;
    size_t upElemSize = 0x34;
    size_t upFlags = 0x38;
    size_t upOffset = 0x44;
    size_t upSubTypeBase = 0x68;

    // UEnum offsets
    size_t enumNames = 0x40;
};

struct UeProp
{
    std::string name;
    std::string type;
    std::string subType;
    uintptr_t propAddr = 0;
    size_t offset = 0;
    size_t size = 0;
    uint64_t flags = 0;
    uint8_t boolByteOffset = 0;
    uint8_t boolByteMask = 0xFF;
    uintptr_t structAddr = 0;
    uintptr_t classAddr = 0;
    uintptr_t enumAddr = 0;
};

struct UeFunc
{
    std::string name;
    uintptr_t addr = 0;
    uintptr_t nativePtr = 0;
    uint32_t flags = 0;
    uint8_t numParms = 0;
    uint16_t parmsSize = 0;
    std::vector<UeProp> params;
};

struct UeEnumItem
{
    std::string name;
    int64_t value = 0;
};

struct UeTypeEntry
{
    uintptr_t addr = 0;
    std::string name;
    std::string fullName;
    std::string kind; // "class", "struct", "enum", "function"
    std::string superName;
    uintptr_t superAddr = 0;
    size_t size = 0;
};

struct MemSeg
{
    uintptr_t start = 0;
    uintptr_t end = 0;
    bool read = false;
    bool write = false;
    bool exec = false;
    std::string name;
};

std::mutex gMtx;
UeLayout gLayout;
bool gScanned = false;
int32_t gCachedNumObjects = 0;
std::vector<UeTypeEntry> gTypes;
std::unordered_map<std::string, uintptr_t> gByName;
std::unordered_map<std::string, uintptr_t> gByFullName;
std::unordered_map<uint32_t, std::string> gFNameCache;
std::string gLastError;

std::string Lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string CurrentThreadNameLower()
{
    char tname[32]{};
    if (prctl(PR_GET_NAME, tname, 0, 0, 0) != 0)
        return {};
    tname[sizeof(tname) - 1] = '\0';
    return Lower(std::string(tname));
}

bool IsWorkerOrRenderThread()
{
    std::string tn = CurrentThreadNameLower();
    if (tn.empty())
        return false;
    static const char *const kBad[] = {
        "render", "rhi", "taskgraph", "worker", "audio", "http", "binder", "hwui", "glthread", "async"
    };
    for (const char *b : kBad)
    {
        if (tn.find(b) != std::string::npos)
            return true;
    }
    return false;
}

bool IsLikelyGameThread()
{
    if (IsWorkerOrRenderThread())
        return false;
    std::string tn = CurrentThreadNameLower();
    if (tn.find("gamethread") != std::string::npos || tn.find("game thread") != std::string::npos ||
        tn.find("ue4") != std::string::npos || tn.find("main") != std::string::npos)
        return true;
    return syscall(SYS_gettid) == getpid();
}

struct PendingPeInvoke
{
    uintptr_t obj = 0;
    uintptr_t fn = 0;
    void *parms = nullptr;
    uintptr_t peAddr = 0;
    bool done = false;
};

std::mutex gPeJobMtx;
std::condition_variable gPeJobCv;
std::atomic<bool> gHasPeJob{false};
PendingPeInvoke *gActivePeJob = nullptr;
uint64_t gPeHookId = 0;
uintptr_t gPeHookedAddr = 0;

bool DispatchProcessEventSafe(uintptr_t peAddr, uintptr_t objAddr, uintptr_t fnAddr, void *parms,
                              bool useGameThread, int timeoutMs, std::string &errOut)
{
    using ProcessEventFn = void (*)(void *, void *, void *);
    auto fnPtr = reinterpret_cast<ProcessEventFn>(peAddr);
    if (!useGameThread || IsLikelyGameThread())
    {
        fnPtr(reinterpret_cast<void *>(objAddr), reinterpret_cast<void *>(fnAddr), parms);
        return true;
    }

    static std::mutex sInvokeSerialMtx;
    std::lock_guard<std::mutex> serialLock(sInvokeSerialMtx);

    if (gPeHookId != 0 && gPeHookedAddr != peAddr)
    {
        Frida::RemoveHook(gPeHookId);
        gPeHookId = 0;
        gPeHookedAddr = 0;
    }
    if (gPeHookId == 0)
    {
        gPeHookId = Frida::InstallRawHook(
            peAddr,
            [](Frida::HookContext &) {
                if (!gHasPeJob.load(std::memory_order_acquire))
                    return;
                if (IsWorkerOrRenderThread())
                    return;
                PendingPeInvoke *job = nullptr;
                {
                    std::lock_guard<std::mutex> lk(gPeJobMtx);
                    if (!gActivePeJob || gActivePeJob->done)
                        return;
                    job = gActivePeJob;
                    gHasPeJob.store(false, std::memory_order_release);
                }
                auto execFn = reinterpret_cast<ProcessEventFn>(job->peAddr);
                execFn(reinterpret_cast<void *>(job->obj), reinterpret_cast<void *>(job->fn), job->parms);
                {
                    std::lock_guard<std::mutex> lk(gPeJobMtx);
                    job->done = true;
                }
                gPeJobCv.notify_all();
            },
            nullptr);
        if (gPeHookId != 0)
            gPeHookedAddr = peAddr;
    }

    if (gPeHookId == 0)
    {
        if (!IsWorkerOrRenderThread())
        {
            fnPtr(reinterpret_cast<void *>(objAddr), reinterpret_cast<void *>(fnAddr), parms);
            return true;
        }
        errOut = "Could not attach GameThread dispatcher; pass direct=true to force.";
        return false;
    }

    PendingPeInvoke job{objAddr, fnAddr, parms, peAddr, false};
    std::unique_lock<std::mutex> lk(gPeJobMtx);
    gActivePeJob = &job;
    gHasPeJob.store(true, std::memory_order_release);
    const bool completed = gPeJobCv.wait_for(
        lk, std::chrono::milliseconds(std::clamp(timeoutMs, 50, 10000)), [&job] { return job.done; });
    gHasPeJob.store(false, std::memory_order_release);
    gActivePeJob = nullptr;
    if (!completed)
    {
        errOut = "Timed out waiting for Unreal GameThread tick (game paused? pass direct=true to force).";
        return false;
    }
    return true;
}

template <class T> bool ReadT(uintptr_t addr, T &out)
{
    if (addr < 0x10000)
        return false;
    return Core::Native::Read(addr, &out, sizeof(T));
}

bool ReadPtr(uintptr_t addr, uintptr_t &out)
{
    uint64_t v = 0;
    if (!ReadT(addr, v))
        return false;
    out = static_cast<uintptr_t>(v);
    return true;
}

std::vector<MemSeg> ReadProcMaps()
{
    std::vector<MemSeg> out;
    std::ifstream in("/proc/self/maps");
    std::string line;
    while (std::getline(in, line))
    {
        unsigned long s = 0, e = 0;
        char perms[8]{};
        char dev[32]{};
        unsigned long long off = 0;
        unsigned long inode = 0;
        int n = 0;
        if (sscanf(line.c_str(), "%lx-%lx %7s %llx %31s %lu %n", &s, &e, perms, &off, dev, &inode, &n) < 6)
            continue;
        if (perms[0] != 'r')
            continue;
        std::string tail = (n > 0 && n < static_cast<int>(line.size())) ? line.substr(static_cast<size_t>(n)) : "";
        while (!tail.empty() && (tail[0] == ' ' || tail[0] == '\t'))
            tail.erase(tail.begin());
        out.push_back({static_cast<uintptr_t>(s), static_cast<uintptr_t>(e),
                       perms[0] == 'r', perms[1] == 'w', perms[2] == 'x', tail});
    }
    return out;
}

std::string ReadFNameUnlocked(uint32_t compIdx)
{
    auto it = gFNameCache.find(compIdx);
    if (it != gFNameCache.end())
        return it->second;

    if (!gLayout.gnamesAddr)
        return {};

    std::string result;
    if (gLayout.useFNamePool)
    {
        const uint32_t blockIdx = compIdx >> 16;
        const uint32_t offsetUnits = compIdx & 0xFFFFu;
        if (blockIdx >= 8192)
            return {};
        uintptr_t blockPtr = 0;
        if (!ReadPtr(gLayout.gnamesAddr + 0x10 + static_cast<uintptr_t>(blockIdx) * sizeof(void *), blockPtr) ||
            blockPtr < 0x10000)
            return {};

        const uintptr_t entryAddr = blockPtr + static_cast<uintptr_t>(offsetUnits) * 2u;
        uint16_t header = 0;
        if (!ReadT(entryAddr, header))
            return {};
        const bool isWide = (header & 1u) != 0;
        const uint32_t len = static_cast<uint32_t>(header >> 6);
        if (len == 0 || len > 256)
            return {};

        if (!isWide)
        {
            char buf[257]{};
            if (!Core::Native::Read(entryAddr + 2, buf, len))
                return {};
            buf[len] = '\0';
            for (uint32_t i = 0; i < len; ++i)
            {
                unsigned char c = static_cast<unsigned char>(buf[i]);
                if (c < 0x20 || c > 0x7E)
                    return {};
            }
            result.assign(buf, len);
        }
        else
        {
            std::vector<uint16_t> wbuf(len);
            if (!Core::Native::Read(entryAddr + 2, wbuf.data(), len * 2))
                return {};
            for (uint16_t ch : wbuf)
            {
                if (ch < 0x20 || ch > 0x7E)
                    result.push_back('?');
                else
                    result.push_back(static_cast<char>(ch));
            }
        }
    }
    else
    {
        // Legacy UE4 (< 4.23) TNameEntryArray
        const uint32_t chunkIdx = compIdx / 16384u;
        const uint32_t inChunk = compIdx % 16384u;
        if (chunkIdx >= 1024)
            return {};
        uintptr_t chunksPtr = 0;
        if (!ReadPtr(gLayout.gnamesAddr, chunksPtr) || chunksPtr < 0x10000)
            return {};
        uintptr_t chunk = 0;
        if (!ReadPtr(chunksPtr + static_cast<uintptr_t>(chunkIdx) * sizeof(void *), chunk) || chunk < 0x10000)
            return {};
        uintptr_t entry = 0;
        if (!ReadPtr(chunk + static_cast<uintptr_t>(inChunk) * sizeof(void *), entry) || entry < 0x10000)
            return {};

        char buf[192]{};
        if (!Core::Native::Read(entry + 0x10, buf, sizeof(buf) - 1))
            return {};
        buf[sizeof(buf) - 1] = '\0';
        size_t len = std::strlen(buf);
        if (len == 0 || len >= sizeof(buf) - 1)
            return {};
        for (size_t i = 0; i < len; ++i)
        {
            unsigned char c = static_cast<unsigned char>(buf[i]);
            if (c < 0x20 || c > 0x7E)
                return {};
        }
        result.assign(buf, len);
    }

    if (gFNameCache.size() < 65536 && !result.empty())
        gFNameCache.emplace(compIdx, result);
    return result;
}

std::string ReadFNamePairUnlocked(uintptr_t addr)
{
    uint32_t compIdx = 0;
    int32_t number = 0;
    if (!ReadT(addr, compIdx))
        return {};
    std::string base = ReadFNameUnlocked(compIdx);
    if (base.empty())
        return {};
    if (ReadT(addr + 4, number) && number > 0)
        return base + "_" + std::to_string(number - 1);
    return base;
}

int32_t GetObjectCountUnlocked()
{
    if (!gLayout.gobjectsAddr)
        return 0;
    if (gLayout.chunkedGObjects)
    {
        int32_t numElements = 0;
        if (!ReadT(gLayout.gobjectsAddr + 0x14, numElements))
            return 0;
        return std::clamp(numElements, 0, 500000);
    }
    int32_t numElements = 0;
    if (!ReadT(gLayout.gobjectsAddr + 0x0C, numElements))
        return 0;
    return std::clamp(numElements, 0, 500000);
}

uintptr_t GetObjectByIndexUnlocked(int32_t idx)
{
    if (idx < 0 || !gLayout.gobjectsAddr)
        return 0;
    constexpr int32_t kChunkElems = 64 * 1024;
    if (gLayout.chunkedGObjects)
    {
        uintptr_t chunksPtr = 0;
        if (!ReadPtr(gLayout.gobjectsAddr, chunksPtr) || chunksPtr < 0x10000)
            return 0;
        uintptr_t chunk = 0;
        if (!ReadPtr(chunksPtr + static_cast<uintptr_t>(idx / kChunkElems) * sizeof(void *), chunk) || chunk < 0x10000)
            return 0;
        uintptr_t itemAddr = chunk + static_cast<uintptr_t>(idx % kChunkElems) * 0x18u;
        uintptr_t obj = 0;
        if (!ReadPtr(itemAddr, obj) || obj < 0x10000)
            return 0;
        return obj;
    }
    uintptr_t itemsPtr = 0;
    if (!ReadPtr(gLayout.gobjectsAddr, itemsPtr) || itemsPtr < 0x10000)
        return 0;
    uintptr_t obj = 0;
    if (!ReadPtr(itemsPtr + static_cast<uintptr_t>(idx) * 0x18u, obj) || obj < 0x10000)
        return 0;
    return obj;
}

std::string GetObjNameUnlocked(uintptr_t obj)
{
    if (obj < 0x10000)
        return {};
    return ReadFNamePairUnlocked(obj + gLayout.objName);
}

uintptr_t GetObjClassUnlocked(uintptr_t obj)
{
    uintptr_t cls = 0;
    if (!ReadPtr(obj + gLayout.objClass, cls) || cls < 0x10000)
        return 0;
    return cls;
}

std::string GetObjFullNameUnlocked(uintptr_t obj)
{
    if (obj < 0x10000)
        return {};
    uintptr_t cls = GetObjClassUnlocked(obj);
    std::string clsName = cls ? GetObjNameUnlocked(cls) : "Object";
    std::string chain = GetObjNameUnlocked(obj);
    uintptr_t outer = 0;
    ReadPtr(obj + gLayout.objOuter, outer);
    int guard = 0;
    while (outer >= 0x10000 && guard++ < 8)
    {
        std::string on = GetObjNameUnlocked(outer);
        if (on.empty())
            break;
        chain = on + "." + chain;
        uintptr_t nextOuter = 0;
        if (!ReadPtr(outer + gLayout.objOuter, nextOuter) || nextOuter == outer)
            break;
        outer = nextOuter;
    }
    return clsName + " " + chain;
}

bool IsLiveUObjectUnlocked(uintptr_t obj)
{
    if (obj < 0x10000)
        return false;
    uintptr_t vtable = 0, cls = 0;
    if (!ReadPtr(obj + gLayout.objVtable, vtable) || vtable < 0x10000)
        return false;
    if (!ReadPtr(obj + gLayout.objClass, cls) || cls < 0x10000)
        return false;
    return !GetObjNameUnlocked(cls).empty() && !GetObjNameUnlocked(obj).empty();
}

bool IsClassOrChildUnlocked(uintptr_t cls, uintptr_t targetClass)
{
    int guard = 0;
    while (cls >= 0x10000 && guard++ < 32)
    {
        if (cls == targetClass)
            return true;
        uintptr_t sup = 0;
        if (!ReadPtr(cls + gLayout.structSuper, sup) || sup == cls)
            break;
        cls = sup;
    }
    return false;
}

bool LooksLikeFNameBlock(uintptr_t blockPtr)
{
    if (blockPtr < 0x10000)
        return false;
    uint16_t hdr0 = 0;
    if (!ReadT(blockPtr, hdr0))
        return false;
    if ((hdr0 & 1u) != 0 || (hdr0 >> 6) != 4u)
        return false;
    char s0[5]{};
    if (!Core::Native::Read(blockPtr + 2, s0, 4) || std::memcmp(s0, "None", 4) != 0)
        return false;

    // Next entry sits at 2-byte aligned offset 2 + 4 = 6
    uint16_t hdr1 = 0;
    if (!ReadT(blockPtr + 6, hdr1))
        return false;
    uint32_t l1 = (hdr1 >> 6);
    if ((hdr1 & 1u) != 0 || l1 < 3 || l1 > 64)
        return false;
    char s1[65]{};
    if (!Core::Native::Read(blockPtr + 8, s1, l1))
        return false;
    for (uint32_t i = 0; i < l1; ++i)
    {
        unsigned char c = static_cast<unsigned char>(s1[i]);
        if (c < 0x20 || c > 0x7E)
            return false;
    }
    return true;
}

uintptr_t ScanFNamePoolInData(const std::vector<MemSeg> &segs, const std::string &modName, bool &outPoolMode)
{
    for (const auto &seg : segs)
    {
        if (!seg.write || seg.end <= seg.start)
            continue;
        if (!modName.empty() && seg.name.find(modName) == std::string::npos)
            continue;
        const size_t segSz = seg.end - seg.start;
        if (segSz > 48 * 1024 * 1024)
            continue;
        std::vector<uint8_t> buf(segSz);
        if (!Core::Native::Read(seg.start, buf.data(), segSz))
            continue;

        for (size_t off = 0x10; off + 32 <= segSz; off += sizeof(void *))
        {
            uintptr_t candBlock = 0;
            std::memcpy(&candBlock, buf.data() + off, sizeof(candBlock));
            if (LooksLikeFNameBlock(candBlock))
            {
                uintptr_t candBlock2 = 0;
                if (off + sizeof(void *) <= segSz)
                {
                    std::memcpy(&candBlock2, buf.data() + off + sizeof(void *), sizeof(candBlock2));
                }
                // Extra check: candidate +0x10 should be block 0, i.e., FNamePool at (seg.start + off - 0x10)
                uint32_t currentBlock = 0;
                std::memcpy(&currentBlock, buf.data() + off - 8, sizeof(currentBlock));
                if (currentBlock <= 2048)
                {
                    outPoolMode = true;
                    return seg.start + off - 0x10;
                }
            }
        }
    }
    return 0;
}

uintptr_t ScanGObjectsInData(const std::vector<MemSeg> &segs, const std::string &modName, bool &outChunked)
{
    for (const auto &seg : segs)
    {
        if (!seg.write || seg.end <= seg.start)
            continue;
        if (!modName.empty() && seg.name.find(modName) == std::string::npos)
            continue;
        const size_t segSz = seg.end - seg.start;
        if (segSz > 48 * 1024 * 1024)
            continue;
        std::vector<uint8_t> buf(segSz);
        if (!Core::Native::Read(seg.start, buf.data(), segSz))
            continue;

        for (size_t off = 0; off + 0x20 <= segSz; off += sizeof(void *))
        {
            uintptr_t p = 0;
            std::memcpy(&p, buf.data() + off, sizeof(p));
            if (p < 0x10000)
                continue;

            int32_t maxEl = 0, numEl = 0, maxCh = 0, numCh = 0;
            std::memcpy(&maxEl, buf.data() + off + 0x10, 4);
            std::memcpy(&numEl, buf.data() + off + 0x14, 4);
            std::memcpy(&maxCh, buf.data() + off + 0x18, 4);
            std::memcpy(&numCh, buf.data() + off + 0x1C, 4);
            if (numEl >= 1000 && numEl <= maxEl && maxEl <= 4000000 &&
                numCh >= 1 && numCh <= maxCh && maxCh <= 256)
            {
                uintptr_t chunk0 = 0, obj0 = 0, obj1 = 0;
                if (ReadPtr(p, chunk0) && chunk0 >= 0x10000 &&
                    ReadPtr(chunk0, obj0) && ReadPtr(chunk0 + 0x18, obj1) &&
                    IsLiveUObjectUnlocked(obj0) && IsLiveUObjectUnlocked(obj1))
                {
                    outChunked = true;
                    return seg.start + off;
                }
            }
        }
    }
    return 0;
}

uintptr_t ScanGWorldInData(const std::vector<MemSeg> &segs, const std::string &modName)
{
    for (const auto &seg : segs)
    {
        if (!seg.write || seg.end <= seg.start)
            continue;
        if (!modName.empty() && seg.name.find(modName) == std::string::npos)
            continue;
        const size_t segSz = seg.end - seg.start;
        if (segSz > 48 * 1024 * 1024)
            continue;
        std::vector<uint8_t> buf(segSz);
        if (!Core::Native::Read(seg.start, buf.data(), segSz))
            continue;

        for (size_t off = 0; off + sizeof(void *) <= segSz; off += sizeof(void *))
        {
            uintptr_t ptr = 0;
            std::memcpy(&ptr, buf.data() + off, sizeof(ptr));
            if (ptr < 0x10000 || (ptr & 0x7u) != 0)
                continue;
            uintptr_t cls = GetObjClassUnlocked(ptr);
            if (!cls)
                continue;
            std::string cname = GetObjNameUnlocked(cls);
            if (cname == "World" || cname == "UWorld")
            {
                return seg.start + off;
            }
        }
    }
    return 0;
}

void RebuildCatalogUnlocked()
{
    gTypes.clear();
    gByName.clear();
    gByFullName.clear();

    gCachedNumObjects = GetObjectCountUnlocked();
    if (gCachedNumObjects <= 0)
        return;

    for (int32_t i = 0; i < gCachedNumObjects; ++i)
    {
        uintptr_t obj = GetObjectByIndexUnlocked(i);
        if (!obj)
            continue;
        uintptr_t cls = GetObjClassUnlocked(obj);
        if (!cls)
            continue;
        std::string clsName = GetObjNameUnlocked(cls);
        if (clsName.empty())
            continue;

        std::string kind;
        if (clsName == "Class" || clsName == "BlueprintGeneratedClass" || clsName == "WidgetBlueprintGeneratedClass")
            kind = "class";
        else if (clsName == "ScriptStruct" || clsName == "UserDefinedStruct")
            kind = "struct";
        else if (clsName == "Enum" || clsName == "UserDefinedEnum")
            kind = "enum";
        else if (clsName == "Function")
            kind = "function";
        else
            continue;

        std::string name = GetObjNameUnlocked(obj);
        if (name.empty())
            continue;
        std::string fullName = GetObjFullNameUnlocked(obj);

        UeTypeEntry entry;
        entry.addr = obj;
        entry.name = name;
        entry.fullName = fullName;
        entry.kind = kind;
        if (kind == "class" || kind == "struct")
        {
            ReadPtr(obj + gLayout.structSuper, entry.superAddr);
            if (entry.superAddr >= 0x10000)
                entry.superName = GetObjNameUnlocked(entry.superAddr);
            uint32_t sz = 0;
            if (ReadT(obj + gLayout.structSize, sz))
                entry.size = sz;
        }
        gByName.emplace(name, obj);
        if (!fullName.empty())
            gByFullName.emplace(fullName, obj);
        gTypes.push_back(std::move(entry));
    }

    // Match ProcessEvent in UObject vtable if symbol found
    if (gLayout.processEventAddr && gLayout.processEventIndex < 0 && !gTypes.empty())
    {
        uintptr_t sampleObj = gTypes.front().addr;
        uintptr_t vt = 0;
        if (ReadPtr(sampleObj, vt) && vt >= 0x10000)
        {
            for (int idx = 0; idx < 128; ++idx)
            {
                uintptr_t fn = 0;
                if (ReadPtr(vt + static_cast<uintptr_t>(idx) * sizeof(void *), fn) && fn == gLayout.processEventAddr)
                {
                    gLayout.processEventIndex = idx;
                    gLayout.processEventVerified = true;
                    break;
                }
            }
        }
    }
}

void AutoDiscoverUnlocked(const std::string &moduleOverride, bool force)
{
    if (gScanned && !force && !gLayout.libName.empty())
        return;

    gLastError.clear();
    gFNameCache.clear();

    auto libs = NativeEngine::EnumerateLibraries(true);
    std::string wanted = moduleOverride;
    if (wanted.empty())
    {
        for (const auto &l : libs)
        {
            if (l.name == "libUE4.so" || l.name == "libUnreal.so")
            {
                wanted = l.name;
                break;
            }
        }
        if (wanted.empty())
            wanted = NativeEngine::PrimaryLibName();
    }

    gLayout.libName = wanted;
    gLayout.libBase = 0;
    gLayout.libSize = 0;
    for (const auto &l : libs)
    {
        if (l.name == wanted || l.path.find(wanted) != std::string::npos)
        {
            gLayout.libName = l.name;
            gLayout.libBase = l.base;
            gLayout.libSize = l.size;
            break;
        }
    }

    if (gLayout.libBase == 0)
    {
        gLastError = "Unreal library not mapped in process (" + wanted + ").";
        gScanned = true;
        return;
    }

    void *handle = dlopen(gLayout.libName.c_str(), RTLD_NOLOAD);
    if (!handle)
        handle = RTLD_DEFAULT;

    auto resolveSym = [&](std::initializer_list<const char *> names) -> uintptr_t {
        for (const char *s : names)
        {
            if (void *p = dlsym(handle, s))
                return reinterpret_cast<uintptr_t>(p);
        }
        auto syms = NativeEngine::LoadSymbolsForLibrary(gLayout.libName, false);
        for (const auto &sym : syms)
        {
            for (const char *want : names)
            {
                if (sym.rawName == want || sym.demangled.find(want) != std::string::npos)
                    return sym.runtimeAddr;
            }
        }
        return 0;
    };

    if (!gLayout.gobjectsAddr || force)
    {
        if (uintptr_t a = resolveSym({"GUObjectArray", "_Z13GUObjectArray"}))
            gLayout.gobjectsAddr = a;
    }
    if (!gLayout.gnamesAddr || force)
    {
        if (uintptr_t a = resolveSym({"NamePoolData", "_ZN5FName12NamePoolDataE"}))
        {
            gLayout.gnamesAddr = a;
            gLayout.useFNamePool = true;
        }
        else if (uintptr_t b = resolveSym({"GNames"}))
        {
            gLayout.gnamesAddr = b;
            gLayout.useFNamePool = false;
        }
    }
    if (!gLayout.gworldAddr || force)
    {
        if (uintptr_t a = resolveSym({"GWorld"}))
            gLayout.gworldAddr = a;
    }
    if (!gLayout.processEventAddr || force)
    {
        if (uintptr_t a = resolveSym({"_ZN7UObject12ProcessEventEP9UFunctionPv", "UObject::ProcessEvent"}))
        {
            gLayout.processEventAddr = a;
            gLayout.processEventVerified = true;
        }
    }

    auto segs = ReadProcMaps();
    if (!gLayout.gnamesAddr)
    {
        bool pool = true;
        uintptr_t found = ScanFNamePoolInData(segs, gLayout.libName, pool);
        if (found)
        {
            gLayout.gnamesAddr = found;
            gLayout.useFNamePool = pool;
        }
    }
    if (!gLayout.gobjectsAddr && gLayout.gnamesAddr)
    {
        bool chunked = true;
        uintptr_t found = ScanGObjectsInData(segs, gLayout.libName, chunked);
        if (found)
        {
            gLayout.gobjectsAddr = found;
            gLayout.chunkedGObjects = chunked;
        }
    }
    if (!gLayout.gworldAddr && gLayout.gnamesAddr && gLayout.gobjectsAddr)
    {
        gLayout.gworldAddr = ScanGWorldInData(segs, gLayout.libName);
    }

    RebuildCatalogUnlocked();
    if (!gLayout.gobjectsAddr || !gLayout.gnamesAddr)
    {
        gLastError = "Could not auto-locate all UE globals; use ue_set_offsets or Manual RVA Overrides.";
    }
    gScanned = true;
}

uintptr_t ResolveTypeAddrUnlocked(const Json &args)
{
    if (args.contains("address") && !args["address"].is_null())
    {
        auto s = args["address"].is_string() ? args["address"].get<std::string>() : std::to_string(args["address"].get<uint64_t>());
        return static_cast<uintptr_t>(std::stoull(s, nullptr, 0));
    }
    std::string name = args.contains("class") ? args["class"].get<std::string>() : args.at("name").get<std::string>();
    if (auto it = gByFullName.find(name); it != gByFullName.end())
        return it->second;
    if (auto it = gByName.find(name); it != gByName.end())
        return it->second;
    std::string q = Lower(name);
    for (const auto &t : gTypes)
    {
        if (Lower(t.name) == q)
            return t.addr;
    }
    return 0;
}

std::vector<UeProp> ReadStructPropsUnlocked(uintptr_t structAddr)
{
    std::vector<UeProp> out;
    if (gLayout.useFProperty)
    {
        uintptr_t field = 0;
        ReadPtr(structAddr + gLayout.structChildProps, field);
        int guard = 0;
        while (field >= 0x10000 && guard++ < 512)
        {
            UeProp p;
            p.propAddr = field;
            p.name = ReadFNamePairUnlocked(field + gLayout.ffName);
            uintptr_t ffCls = 0;
            if (ReadPtr(field + gLayout.ffClass, ffCls) && ffCls >= 0x10000)
                p.type = ReadFNamePairUnlocked(ffCls);

            uint32_t es = 0, off = 0;
            uint64_t flags = 0;
            ReadT(field + gLayout.fpElemSize, es);
            ReadT(field + gLayout.fpFlags, flags);
            ReadT(field + gLayout.fpOffset, off);
            p.size = es;
            p.flags = flags;
            p.offset = off;

            if (p.type == "BoolProperty")
            {
                uint8_t fsz = 0, boff = 0, bmask = 0xFF, fmask = 0xFF;
                ReadT(field + gLayout.fpSubTypeBase, fsz);
                ReadT(field + gLayout.fpSubTypeBase + 1, boff);
                ReadT(field + gLayout.fpSubTypeBase + 2, bmask);
                ReadT(field + gLayout.fpSubTypeBase + 3, fmask);
                (void)fsz;
                (void)bmask;
                p.boolByteOffset = boff;
                p.boolByteMask = fmask ? fmask : 0xFF;
            }
            else if (p.type == "ObjectProperty" || p.type == "ClassProperty" || p.type == "WeakObjectProperty")
            {
                ReadPtr(field + gLayout.fpSubTypeBase, p.classAddr);
                if (p.classAddr >= 0x10000)
                    p.subType = GetObjNameUnlocked(p.classAddr);
            }
            else if (p.type == "StructProperty")
            {
                ReadPtr(field + gLayout.fpSubTypeBase, p.structAddr);
                if (p.structAddr >= 0x10000)
                    p.subType = GetObjNameUnlocked(p.structAddr);
            }
            else if (p.type == "EnumProperty")
            {
                ReadPtr(field + gLayout.fpSubTypeBase + sizeof(void *), p.enumAddr);
                if (p.enumAddr >= 0x10000)
                    p.subType = GetObjNameUnlocked(p.enumAddr);
            }
            else if (p.type == "ByteProperty")
            {
                ReadPtr(field + gLayout.fpSubTypeBase, p.enumAddr);
                if (p.enumAddr >= 0x10000)
                    p.subType = GetObjNameUnlocked(p.enumAddr);
            }

            if (!p.name.empty())
                out.push_back(std::move(p));
            uintptr_t next = 0;
            if (!ReadPtr(field + gLayout.ffNext, next) || next == field)
                break;
            field = next;
        }
    }
    return out;
}

std::vector<UeFunc> ReadStructFuncsUnlocked(uintptr_t structAddr)
{
    std::vector<UeFunc> out;
    uintptr_t child = 0;
    ReadPtr(structAddr + gLayout.structChildren, child);
    int guard = 0;
    while (child >= 0x10000 && guard++ < 512)
    {
        uintptr_t cls = GetObjClassUnlocked(child);
        std::string cn = cls ? GetObjNameUnlocked(cls) : "";
        if (cn == "Function")
        {
            UeFunc fn;
            fn.addr = child;
            fn.name = GetObjNameUnlocked(child);
            ReadT(child + gLayout.funcFlags, fn.flags);
            ReadT(child + gLayout.funcNumParms, fn.numParms);
            ReadT(child + gLayout.funcParmsSize, fn.parmsSize);
            ReadPtr(child + gLayout.funcPtr, fn.nativePtr);
            fn.params = ReadStructPropsUnlocked(child);
            if (!fn.name.empty())
                out.push_back(std::move(fn));
        }
        uintptr_t next = 0;
        if (!ReadPtr(child + gLayout.ufNext, next) || next == child)
            break;
        child = next;
    }
    return out;
}

std::vector<UeProp> CollectChainPropsUnlocked(uintptr_t structAddr)
{
    std::vector<UeProp> all;
    std::unordered_set<std::string> seen;
    uintptr_t cur = structAddr;
    int guard = 0;
    while (cur >= 0x10000 && guard++ < 24)
    {
        for (auto &p : ReadStructPropsUnlocked(cur))
        {
            if (seen.insert(p.name).second)
                all.push_back(std::move(p));
        }
        uintptr_t sup = 0;
        if (!ReadPtr(cur + gLayout.structSuper, sup) || sup == cur)
            break;
        cur = sup;
    }
    std::sort(all.begin(), all.end(), [](const UeProp &a, const UeProp &b) { return a.offset < b.offset; });
    return all;
}

Json ReadPropValueUnlocked(uintptr_t objAddr, const UeProp &p)
{
    const uintptr_t addr = objAddr + p.offset;
    if (p.type == "BoolProperty")
    {
        uint8_t b = 0;
        if (!ReadT(addr + p.boolByteOffset, b))
            return nullptr;
        return (b & p.boolByteMask) != 0;
    }
    if (p.type == "Int8Property")
    {
        int8_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "ByteProperty")
    {
        uint8_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "Int16Property")
    {
        int16_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "UInt16Property")
    {
        uint16_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "IntProperty")
    {
        int32_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "UInt32Property")
    {
        uint32_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "Int64Property")
    {
        int64_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "UInt64Property")
    {
        uint64_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "FloatProperty")
    {
        float v = 0.f;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "DoubleProperty")
    {
        double v = 0.0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "EnumProperty")
    {
        int32_t v = 0;
        return ReadT(addr, v) ? Json(v) : Json(nullptr);
    }
    if (p.type == "NameProperty")
    {
        return ReadFNamePairUnlocked(addr);
    }
    if (p.type == "StrProperty")
    {
        uintptr_t dataPtr = 0;
        int32_t count = 0;
        ReadPtr(addr, dataPtr);
        ReadT(addr + 8, count);
        if (!dataPtr || count <= 0 || count > 1024)
            return "";
        std::vector<uint16_t> u16(static_cast<size_t>(count));
        if (!Core::Native::Read(dataPtr, u16.data(), static_cast<size_t>(count) * 2))
            return "";
        std::string s;
        for (uint16_t c : u16)
        {
            if (c == 0)
                break;
            s.push_back((c < 0x80) ? static_cast<char>(c) : '?');
        }
        return s;
    }
    if (p.type == "ObjectProperty" || p.type == "ClassProperty")
    {
        uintptr_t target = 0;
        if (!ReadPtr(addr, target) || target < 0x10000)
            return nullptr;
        return {{"address", Core::Native::Hex(target)}, {"name", GetObjNameUnlocked(target)}};
    }
    if (p.type == "ArrayProperty")
    {
        uintptr_t dataPtr = 0;
        int32_t count = 0, maxC = 0;
        ReadPtr(addr, dataPtr);
        ReadT(addr + 8, count);
        ReadT(addr + 12, maxC);
        return {{"data", Core::Native::Hex(dataPtr)}, {"count", count}, {"max", maxC}};
    }
    if (p.type == "StructProperty")
    {
        if (p.subType == "Vector" || p.subType == "Rotator")
        {
            float v[3]{};
            if (p.size == 24)
            {
                double d[3]{};
                if (!Core::Native::Read(addr, d, sizeof(d)))
                    return nullptr;
                return p.subType == "Vector"
                           ? Json{{"x", d[0]}, {"y", d[1]}, {"z", d[2]}}
                           : Json{{"pitch", d[0]}, {"yaw", d[1]}, {"roll", d[2]}};
            }
            if (!Core::Native::Read(addr, v, sizeof(v)))
                return nullptr;
            return p.subType == "Vector"
                       ? Json{{"x", v[0]}, {"y", v[1]}, {"z", v[2]}}
                       : Json{{"pitch", v[0]}, {"yaw", v[1]}, {"roll", v[2]}};
        }
        if (p.subType == "LinearColor")
        {
            float c[4]{};
            if (!Core::Native::Read(addr, c, sizeof(c)))
                return nullptr;
            return {{"r", c[0]}, {"g", c[1]}, {"b", c[2]}, {"a", c[3]}};
        }
    }
    return {{"type", p.type}, {"sub_type", p.subType}, {"address", Core::Native::Hex(addr)}, {"size", p.size}};
}

bool WritePropValueUnlocked(uintptr_t objAddr, const UeProp &p, const Json &val, std::string &errOut)
{
    const uintptr_t addr = objAddr + p.offset;
    auto writeBytes = [&](const void *src, size_t len) -> bool {
        int prot = Core::Native::Protection(addr, len);
        if (prot < 0 || (prot & PROT_WRITE) == 0)
        {
            errOut = "Target memory address is not writable.";
            return false;
        }
        std::vector<unsigned char> bytes(len);
        std::memcpy(bytes.data(), src, len);
        if (!Core::Native::Write(addr, bytes, prot))
        {
            errOut = "Memory write failed.";
            return false;
        }
        return true;
    };

    if (p.type == "BoolProperty")
    {
        bool bval = val.is_boolean() ? val.get<bool>() : (val.get<int64_t>() != 0);
        uint8_t cur = 0;
        if (!ReadT(addr + p.boolByteOffset, cur))
        {
            errOut = "Cannot read current bitfield byte.";
            return false;
        }
        uint8_t next = bval ? (cur | p.boolByteMask) : (cur & ~p.boolByteMask);
        const uintptr_t baddr = addr + p.boolByteOffset;
        int prot = Core::Native::Protection(baddr, 1);
        if (prot < 0 || (prot & PROT_WRITE) == 0)
        {
            errOut = "Bitfield byte not writable.";
            return false;
        }
        return Core::Native::Write(baddr, {next}, prot);
    }
    if (p.type == "Int8Property") { int8_t v = val.get<int8_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "ByteProperty") { uint8_t v = val.get<uint8_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "Int16Property") { int16_t v = val.get<int16_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "UInt16Property") { uint16_t v = val.get<uint16_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "IntProperty" || p.type == "EnumProperty") { int32_t v = val.get<int32_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "UInt32Property") { uint32_t v = val.get<uint32_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "Int64Property") { int64_t v = val.get<int64_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "UInt64Property") { uint64_t v = val.get<uint64_t>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "FloatProperty") { float v = val.get<float>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "DoubleProperty") { double v = val.get<double>(); return writeBytes(&v, sizeof(v)); }
    if (p.type == "ObjectProperty" || p.type == "ClassProperty")
    {
        uint64_t pv = 0;
        if (val.is_string())
            pv = std::stoull(val.get<std::string>(), nullptr, 0);
        else if (!val.is_null())
            pv = val.get<uint64_t>();
        return writeBytes(&pv, sizeof(pv));
    }
    if (p.type == "StructProperty" && (p.subType == "Vector" || p.subType == "Rotator") && val.is_object())
    {
        const char *k0 = (p.subType == "Vector") ? "x" : "pitch";
        const char *k1 = (p.subType == "Vector") ? "y" : "yaw";
        const char *k2 = (p.subType == "Vector") ? "z" : "roll";
        if (p.size == 24)
        {
            double d[3]{val.value(k0, 0.0), val.value(k1, 0.0), val.value(k2, 0.0)};
            return writeBytes(d, sizeof(d));
        }
        float f[3]{val.value(k0, 0.f), val.value(k1, 0.f), val.value(k2, 0.f)};
        return writeBytes(f, sizeof(f));
    }
    errOut = "Unsupported property write type: " + p.type;
    return false;
}

std::string StatusJsonUnlockedStr(const UeLayout &l)
{
    std::ostringstream oss;
    oss << "lib=" << l.libName << " base=" << Core::Native::Hex(l.libBase)
        << " GObjects=" << Core::Native::Hex(l.gobjectsAddr)
        << " GNames=" << Core::Native::Hex(l.gnamesAddr)
        << " GWorld=" << Core::Native::Hex(l.gworldAddr);
    return oss.str();
}

} // namespace

Json QuickStatus()
{
    std::lock_guard<std::mutex> lock(gMtx);
    return {{"scanned", gScanned},
            {"library", gLayout.libName},
            {"base", Core::Native::Hex(gLayout.libBase)},
            {"gobjects", Core::Native::Hex(gLayout.gobjectsAddr)},
            {"gnames", Core::Native::Hex(gLayout.gnamesAddr)},
            {"gworld", Core::Native::Hex(gLayout.gworldAddr)},
            {"process_event", Core::Native::Hex(gLayout.processEventAddr)},
            {"process_event_index", gLayout.processEventIndex},
            {"process_event_verified", gLayout.processEventVerified},
            {"num_objects", gCachedNumObjects},
            {"indexed_types", gTypes.size()},
            {"error", gLastError}};
}

bool IsUnrealTool(const std::string &name)
{
    return name == "ue_status" || name == "ue_scan" || name == "ue_set_offsets" ||
           name == "ue_search" || name == "ue_inspect" || name == "ue_world" ||
           name == "ue_find_objects" || name == "ue_read_props" || name == "ue_write_prop" ||
           name == "ue_invoke" || name == "ue_dump";
}

Json ExecuteUnrealTool(const std::string &name, const Json &args, const Config &config, std::atomic<bool> &cancel)
{
    (void)config;
    (void)cancel;
    std::unique_lock<std::mutex> lock(gMtx);

    if (name == "ue_status")
    {
        return {{"scanned", gScanned},
                {"library", gLayout.libName},
                {"base", Core::Native::Hex(gLayout.libBase)},
                {"size", gLayout.libSize},
                {"gobjects", Core::Native::Hex(gLayout.gobjectsAddr)},
                {"gnames", Core::Native::Hex(gLayout.gnamesAddr)},
                {"gworld", Core::Native::Hex(gLayout.gworldAddr)},
                {"process_event", Core::Native::Hex(gLayout.processEventAddr)},
                {"process_event_index", gLayout.processEventIndex},
                {"process_event_verified", gLayout.processEventVerified},
                {"chunked_gobjects", gLayout.chunkedGObjects},
                {"fname_pool", gLayout.useFNamePool},
                {"use_fproperty", gLayout.useFProperty},
                {"num_objects", gCachedNumObjects},
                {"indexed_types", gTypes.size()},
                {"error", gLastError}};
    }

    if (name == "ue_scan")
    {
        AutoDiscoverUnlocked(args.value("module", std::string()), args.value("force", true));
        return {{"scanned", gScanned},
                {"library", gLayout.libName},
                {"base", Core::Native::Hex(gLayout.libBase)},
                {"gobjects", Core::Native::Hex(gLayout.gobjectsAddr)},
                {"gnames", Core::Native::Hex(gLayout.gnamesAddr)},
                {"gworld", Core::Native::Hex(gLayout.gworldAddr)},
                {"process_event", Core::Native::Hex(gLayout.processEventAddr)},
                {"process_event_verified", gLayout.processEventVerified},
                {"num_objects", gCachedNumObjects},
                {"indexed_types", gTypes.size()},
                {"error", gLastError}};
    }

    if (name == "ue_set_offsets")
    {
        if (args.contains("module") && args["module"].is_string())
            gLayout.libName = args["module"].get<std::string>();
        AutoDiscoverUnlocked(gLayout.libName, false);
        auto parseRva = [&](const char *key) -> uintptr_t {
            if (!args.contains(key) || args[key].is_null())
                return 0;
            std::string s = args[key].is_string() ? args[key].get<std::string>() : std::to_string(args[key].get<uint64_t>());
            uintptr_t v = static_cast<uintptr_t>(std::stoull(s, nullptr, 0));
            return (v < 0x10000000ULL && gLayout.libBase) ? (gLayout.libBase + v) : v;
        };
        if (uintptr_t a = parseRva("gobjects_rva")) gLayout.gobjectsAddr = a;
        if (uintptr_t a = parseRva("gnames_rva")) gLayout.gnamesAddr = a;
        if (uintptr_t a = parseRva("gworld_rva")) gLayout.gworldAddr = a;
        if (uintptr_t a = parseRva("process_event_rva"))
        {
            gLayout.processEventAddr = a;
            gLayout.processEventVerified = true;
        }
        if (args.contains("process_event_index"))
            gLayout.processEventIndex = args["process_event_index"].get<int>();
        if (args.contains("chunked_gobjects"))
            gLayout.chunkedGObjects = args["chunked_gobjects"].get<bool>();
        if (args.contains("fname_pool"))
            gLayout.useFNamePool = args["fname_pool"].get<bool>();
        if (args.contains("use_fproperty"))
            gLayout.useFProperty = args["use_fproperty"].get<bool>();
        gFNameCache.clear();
        RebuildCatalogUnlocked();
        return {{"ok", true},
                {"num_objects", gCachedNumObjects},
                {"indexed_types", gTypes.size()},
                {"summary", StatusJsonUnlockedStr(gLayout)}};
    }

    if (!gScanned)
        AutoDiscoverUnlocked({}, false);
    if (!gLayout.gobjectsAddr || !gLayout.gnamesAddr)
        throw std::runtime_error(gLastError.empty() ? "Unreal globals not initialized; run ue_scan or ue_set_offsets." : gLastError);

    if (name == "ue_search")
    {
        std::string query = Lower(args.value("query", std::string()));
        std::string kind = Lower(args.value("kind", "all"));
        int offset = std::max(0, args.value("offset", 0));
        int limit = std::clamp(args.value("limit", 50), 1, 200);
        Json matches = Json::array();
        int total = 0;
        for (const auto &t : gTypes)
        {
            if (kind != "all" && t.kind != kind)
                continue;
            if (!query.empty() && Lower(t.name).find(query) == std::string::npos &&
                Lower(t.fullName).find(query) == std::string::npos)
                continue;
            if (total >= offset && static_cast<int>(matches.size()) < limit)
            {
                matches.push_back({{"name", t.name},
                                   {"full_name", t.fullName},
                                   {"kind", t.kind},
                                   {"super", t.superName},
                                   {"size", t.size},
                                   {"address", Core::Native::Hex(t.addr)}});
            }
            ++total;
        }
        return {{"total", total}, {"offset", offset}, {"results", std::move(matches)}};
    }

    if (name == "ue_inspect")
    {
        uintptr_t addr = ResolveTypeAddrUnlocked(args);
        if (!addr)
            throw std::runtime_error("Unreal class/struct/enum not found.");
        std::string nm = GetObjNameUnlocked(addr);
        uintptr_t cls = GetObjClassUnlocked(addr);
        std::string kindName = cls ? GetObjNameUnlocked(cls) : "";

        if (kindName == "Enum" || kindName == "UserDefinedEnum")
        {
            uintptr_t arrData = 0;
            int32_t arrCount = 0;
            ReadPtr(addr + gLayout.enumNames, arrData);
            ReadT(addr + gLayout.enumNames + 8, arrCount);
            arrCount = std::clamp(arrCount, 0, 512);
            Json items = Json::array();
            for (int32_t i = 0; i < arrCount; ++i)
            {
                std::string ename = ReadFNamePairUnlocked(arrData + static_cast<uintptr_t>(i) * 16);
                int64_t eval = 0;
                ReadT(arrData + static_cast<uintptr_t>(i) * 16 + 8, eval);
                items.push_back({{"name", ename}, {"value", eval}});
            }
            return {{"name", nm}, {"kind", "enum"}, {"address", Core::Native::Hex(addr)}, {"values", items}};
        }

        uintptr_t sup = 0;
        ReadPtr(addr + gLayout.structSuper, sup);
        uint32_t sz = 0;
        ReadT(addr + gLayout.structSize, sz);

        Json propsJson = Json::array();
        for (const auto &p : ReadStructPropsUnlocked(addr))
        {
            propsJson.push_back({{"name", p.name},
                                 {"type", p.type},
                                 {"sub_type", p.subType},
                                 {"offset", p.offset},
                                 {"offset_hex", Core::Native::Hex(p.offset)},
                                 {"size", p.size},
                                 {"bool_mask", p.boolByteMask}});
        }

        Json funcsJson = Json::array();
        for (const auto &f : ReadStructFuncsUnlocked(addr))
        {
            Json fparams = Json::array();
            for (const auto &fp : f.params)
            {
                fparams.push_back({{"name", fp.name},
                                   {"type", fp.type},
                                   {"sub_type", fp.subType},
                                   {"offset", fp.offset},
                                   {"is_out", (fp.flags & 0x100ULL) != 0},
                                   {"is_return", (fp.flags & 0x400ULL) != 0}});
            }
            funcsJson.push_back({{"name", f.name},
                                 {"address", Core::Native::Hex(f.addr)},
                                 {"native_rva", (f.nativePtr >= gLayout.libBase) ? Core::Native::Hex(f.nativePtr - gLayout.libBase) : "0x0"},
                                 {"parms_size", f.parmsSize},
                                 {"params", std::move(fparams)}});
        }

        return {{"name", nm},
                {"kind", kindName},
                {"address", Core::Native::Hex(addr)},
                {"super", (sup >= 0x10000) ? GetObjNameUnlocked(sup) : ""},
                {"size", sz},
                {"properties", std::move(propsJson)},
                {"functions", std::move(funcsJson)}};
    }

    if (name == "ue_world")
    {
        uintptr_t world = 0;
        if (gLayout.gworldAddr)
            ReadPtr(gLayout.gworldAddr, world);
        if (world < 0x10000)
            throw std::runtime_error("GWorld pointer is null or unlocated.");

        uintptr_t worldCls = GetObjClassUnlocked(world);
        auto props = CollectChainPropsUnlocked(worldCls);
        auto findProp = [&](const char *pname) -> uintptr_t {
            for (const auto &p : props)
            {
                if (p.name == pname)
                {
                    uintptr_t v = 0;
                    ReadPtr(world + p.offset, v);
                    return v;
                }
            }
            return 0;
        };
        uintptr_t pLevel = findProp("PersistentLevel");
        uintptr_t gi = findProp("OwningGameInstance");
        uintptr_t gs = findProp("GameState");
        uintptr_t pc = 0, pawn = 0, camMgr = 0;
        if (gi >= 0x10000)
        {
            auto giProps = CollectChainPropsUnlocked(GetObjClassUnlocked(gi));
            for (const auto &p : giProps)
            {
                if (p.name == "LocalPlayers")
                {
                    uintptr_t lpData = 0;
                    int32_t lpCount = 0;
                    ReadPtr(gi + p.offset, lpData);
                    ReadT(gi + p.offset + 8, lpCount);
                    if (lpData >= 0x10000 && lpCount > 0)
                    {
                        uintptr_t lp0 = 0;
                        ReadPtr(lpData, lp0);
                        if (lp0 >= 0x10000)
                        {
                            for (const auto &lpp : CollectChainPropsUnlocked(GetObjClassUnlocked(lp0)))
                            {
                                if (lpp.name == "PlayerController")
                                    ReadPtr(lp0 + lpp.offset, pc);
                            }
                        }
                    }
                }
            }
        }
        if (pc >= 0x10000)
        {
            for (const auto &pcp : CollectChainPropsUnlocked(GetObjClassUnlocked(pc)))
            {
                if (pcp.name == "AcknowledgedPawn" || pcp.name == "Pawn")
                {
                    uintptr_t cand = 0;
                    if (ReadPtr(pc + pcp.offset, cand) && cand >= 0x10000)
                        pawn = cand;
                }
                else if (pcp.name == "PlayerCameraManager")
                    ReadPtr(pc + pcp.offset, camMgr);
            }
        }
        return {{"gworld_slot", Core::Native::Hex(gLayout.gworldAddr)},
                {"world", Core::Native::Hex(world)},
                {"world_name", GetObjNameUnlocked(world)},
                {"persistent_level", Core::Native::Hex(pLevel)},
                {"game_instance", Core::Native::Hex(gi)},
                {"game_state", Core::Native::Hex(gs)},
                {"player_controller", Core::Native::Hex(pc)},
                {"pawn", Core::Native::Hex(pawn)},
                {"camera_manager", Core::Native::Hex(camMgr)}};
    }

    if (name == "ue_find_objects")
    {
        uintptr_t clsAddr = ResolveTypeAddrUnlocked(args);
        if (!clsAddr)
            throw std::runtime_error("Target UClass not found.");
        std::string filter = Lower(args.value("filter", std::string()));
        bool includeCdo = args.value("include_cdo", true);
        int offset = std::max(0, args.value("offset", 0));
        int limit = std::clamp(args.value("limit", 40), 1, 100);

        uintptr_t cdo = 0;
        ReadPtr(clsAddr + gLayout.classCdo, cdo);

        Json results = Json::array();
        int total = 0;
        int32_t cnt = GetObjectCountUnlocked();
        for (int32_t i = 0; i < cnt; ++i)
        {
            uintptr_t obj = GetObjectByIndexUnlocked(i);
            if (!obj)
                continue;
            uintptr_t oc = GetObjClassUnlocked(obj);
            if (!oc || !IsClassOrChildUnlocked(oc, clsAddr))
                continue;
            bool isCdo = (obj == cdo);
            if (isCdo && !includeCdo)
                continue;
            std::string nm = GetObjNameUnlocked(obj);
            std::string cnm = GetObjNameUnlocked(oc);
            if (!filter.empty() && Lower(nm).find(filter) == std::string::npos &&
                Lower(cnm).find(filter) == std::string::npos)
                continue;
            if (total >= offset && static_cast<int>(results.size()) < limit)
            {
                results.push_back({{"address", Core::Native::Hex(obj)},
                                   {"name", nm},
                                   {"class", cnm},
                                   {"is_cdo", isCdo}});
            }
            ++total;
        }
        return {{"class", GetObjNameUnlocked(clsAddr)}, {"total", total}, {"offset", offset}, {"objects", std::move(results)}};
    }

    if (name == "ue_read_props")
    {
        uintptr_t objAddr = static_cast<uintptr_t>(std::stoull(args.at("address").get<std::string>(), nullptr, 0));
        if (!IsLiveUObjectUnlocked(objAddr))
            throw std::runtime_error("Target address is not a readable live UObject.");
        uintptr_t cls = args.contains("class") ? ResolveTypeAddrUnlocked(args) : GetObjClassUnlocked(objAddr);
        if (!cls)
            throw std::runtime_error("Cannot resolve UClass.");
        std::string wantProp = args.value("property", std::string());
        std::string wantFilter = args.value("filter", std::string());
        auto props = CollectChainPropsUnlocked(cls);
        bool exactMatch = false;
        if (!wantProp.empty())
        {
            for (const auto &p : props)
            {
                if (p.name == wantProp)
                {
                    exactMatch = true;
                    break;
                }
            }
        }
        const std::string subQuery = Lower(!wantFilter.empty() ? wantFilter : (!exactMatch ? wantProp : std::string()));
        Json out = Json::object();
        for (const auto &p : props)
        {
            if (exactMatch && p.name != wantProp)
                continue;
            if (!exactMatch && !subQuery.empty() && Lower(p.name).find(subQuery) == std::string::npos)
                continue;
            out[p.name] = ReadPropValueUnlocked(objAddr, p);
        }
        return {{"address", Core::Native::Hex(objAddr)},
                {"class", GetObjNameUnlocked(cls)},
                {"properties", std::move(out)}};
    }

    if (name == "ue_write_prop")
    {
        uintptr_t objAddr = static_cast<uintptr_t>(std::stoull(args.at("address").get<std::string>(), nullptr, 0));
        if (!IsLiveUObjectUnlocked(objAddr))
            throw std::runtime_error("Target address is not a readable live UObject.");
        uintptr_t cls = args.contains("class") ? ResolveTypeAddrUnlocked(args) : GetObjClassUnlocked(objAddr);
        std::string propName = args.at("property").get<std::string>();
        auto props = CollectChainPropsUnlocked(cls);
        for (const auto &p : props)
        {
            if (p.name == propName)
            {
                Json before = ReadPropValueUnlocked(objAddr, p);
                std::string err;
                if (!WritePropValueUnlocked(objAddr, p, args.at("value"), err))
                    throw std::runtime_error(err);
                Json after = ReadPropValueUnlocked(objAddr, p);
                return {{"ok", true}, {"property", p.name}, {"before", before}, {"after", after}};
            }
        }
        throw std::runtime_error("Property not found on class chain: " + propName);
    }

    if (name == "ue_invoke")
    {
        if (!gLayout.processEventVerified || !gLayout.processEventAddr)
            throw std::runtime_error("ProcessEvent address is unverified; set it with ue_set_offsets first.");
        uintptr_t cls = args.contains("class") ? ResolveTypeAddrUnlocked(args) : 0;
        uintptr_t objAddr = 0;
        if (args.value("use_cdo", false))
        {
            if (!cls)
                throw std::runtime_error("use_cdo requires class.");
            ReadPtr(cls + gLayout.classCdo, objAddr);
        }
        else
        {
            objAddr = static_cast<uintptr_t>(std::stoull(args.at("address").get<std::string>(), nullptr, 0));
        }
        if (!IsLiveUObjectUnlocked(objAddr))
            throw std::runtime_error("Receiver is not a live UObject.");
        if (!cls)
            cls = GetObjClassUnlocked(objAddr);

        std::string fnName = args.at("function").get<std::string>();
        UeFunc found;
        bool hasFn = false;
        uintptr_t cur = cls;
        int guard = 0;
        while (cur >= 0x10000 && guard++ < 24 && !hasFn)
        {
            for (const auto &f : ReadStructFuncsUnlocked(cur))
            {
                if (f.name == fnName)
                {
                    found = f;
                    hasFn = true;
                    break;
                }
            }
            uintptr_t sup = 0;
            if (!ReadPtr(cur + gLayout.structSuper, sup) || sup == cur)
                break;
            cur = sup;
        }
        if (!hasFn)
            throw std::runtime_error("UFunction not found: " + fnName);

        size_t bufSz = std::max<size_t>(found.parmsSize, 64);
        for (const auto &p : found.params)
        {
            if (p.offset > 65536 || p.size > 65536)
                throw std::runtime_error("Corrupt UFunction parameter offset/size for " + p.name);
            size_t reqEnd = p.offset + std::max<size_t>(p.size, 16) + 32;
            if (reqEnd > bufSz)
                bufSz = reqEnd;
        }
        std::vector<uint8_t> parms(bufSz, 0);
        const Json inArgs = args.contains("args") && args["args"].is_object()
                                ? args["args"]
                                : (args.contains("params") && args["params"].is_object() ? args["params"] : Json::object());

        for (const auto &p : found.params)
        {
            if (p.flags & 0x400ULL) // CPF_ReturnParm
                continue;
            if (p.offset > parms.size() || std::max<size_t>(p.size, 1) > parms.size() - p.offset)
                continue;
            if (inArgs.is_object() && inArgs.contains(p.name))
            {
                std::string err;
                WritePropValueUnlocked(reinterpret_cast<uintptr_t>(parms.data()), p, inArgs[p.name], err);
            }
        }

        const uintptr_t peAddr = gLayout.processEventAddr;
        const bool directCall = args.value("direct", false);
        const int timeoutMs = args.value("timeout_ms", 1500);
        std::string invokeErr;
        lock.unlock();
        bool invoked = DispatchProcessEventSafe(peAddr, objAddr, found.addr, parms.data(), !directCall, timeoutMs, invokeErr);
        lock.lock();
        if (!invoked)
            throw std::runtime_error(invokeErr.empty() ? "ProcessEvent dispatch failed." : invokeErr);

        Json outParams = Json::object();
        Json retVal = nullptr;
        for (const auto &p : found.params)
        {
            if (p.offset > parms.size() || std::max<size_t>(p.size, 1) > parms.size() - p.offset)
                continue;
            if (p.flags & 0x400ULL)
                retVal = ReadPropValueUnlocked(reinterpret_cast<uintptr_t>(parms.data()), p);
            else if (p.flags & 0x100ULL)
                outParams[p.name] = ReadPropValueUnlocked(reinterpret_cast<uintptr_t>(parms.data()), p);
        }
        return {{"called", fnName}, {"return_value", retVal}, {"out_params", outParams}};
    }

    // ue_dump
    std::string outDir = args.value("dir", NativeEngine::AppDataDir());
    if (outDir.empty())
        outDir = "/data/local/tmp";
    std::string hdrPath = outDir + "/ue_sdk_dump.hpp";
    std::string offPath = outDir + "/ue_offsets.txt";

    std::ofstream offOut(offPath, std::ios::trunc);
    if (!offOut.is_open())
        throw std::runtime_error("Cannot open dump output: " + offPath);
    offOut << "// LibTool AI Unreal Engine Dump\n"
           << "Library: " << gLayout.libName << " (Base: " << Core::Native::Hex(gLayout.libBase) << ")\n"
           << "GObjects: " << Core::Native::Hex(gLayout.gobjectsAddr)
           << " (RVA: " << Core::Native::Hex(gLayout.gobjectsAddr - gLayout.libBase) << ")\n"
           << "GNames:   " << Core::Native::Hex(gLayout.gnamesAddr)
           << " (RVA: " << Core::Native::Hex(gLayout.gnamesAddr - gLayout.libBase) << ")\n"
           << "GWorld:   " << Core::Native::Hex(gLayout.gworldAddr)
           << " (RVA: " << (gLayout.gworldAddr ? Core::Native::Hex(gLayout.gworldAddr - gLayout.libBase) : "0x0") << ")\n"
           << "ProcessEvent: " << Core::Native::Hex(gLayout.processEventAddr)
           << " (Index: " << gLayout.processEventIndex << ", Verified: " << (gLayout.processEventVerified ? "true" : "false") << ")\n"
           << "Objects: " << gCachedNumObjects << " | Indexed Types: " << gTypes.size() << "\n";
    offOut.close();

    std::ofstream hdrOut(hdrPath, std::ios::trunc);
    if (!hdrOut.is_open())
        throw std::runtime_error("Cannot open SDK header output: " + hdrPath);
    hdrOut << "#pragma once\n// LibTool AI Unreal Engine SDK Dump (" << gTypes.size() << " types)\n\n";
    size_t writtenTypes = 0;
    for (const auto &t : gTypes)
    {
        if (t.kind != "class" && t.kind != "struct")
            continue;
        hdrOut << (t.kind == "class" ? "class " : "struct ") << t.name;
        if (!t.superName.empty())
            hdrOut << " : public " << t.superName;
        hdrOut << " // Size: 0x" << std::hex << t.size << std::dec << "\n{\npublic:\n";
        for (const auto &p : ReadStructPropsUnlocked(t.addr))
        {
            hdrOut << "    " << p.type;
            if (!p.subType.empty())
                hdrOut << "<" << p.subType << ">";
            hdrOut << " " << p.name << "; // +0x" << std::hex << p.offset << std::dec << " (0x" << p.size << ")\n";
        }
        for (const auto &f : ReadStructFuncsUnlocked(t.addr))
        {
            hdrOut << "    void " << f.name << "(); // Func @ " << Core::Native::Hex(f.addr) << "\n";
        }
        hdrOut << "};\n\n";
        if (++writtenTypes >= 15000)
            break;
    }
    hdrOut.close();

    return {{"ok", true},
            {"offsets_path", offPath},
            {"sdk_header_path", hdrPath},
            {"dumped_types", writtenTypes}};
}

void DrawUnrealTab()
{
    static char gobjBuf[32] = "0x0";
    static char gnamesBuf[32] = "0x0";
    static char gworldBuf[32] = "0x0";
    static char peIdxBuf[16] = "-1";
    static ImGuiTextFilter typeFilter;
    static int selectedTypeIdx = -1;
    static std::string statusLine;

    UeLayout layoutCopy;
    int32_t objCount = 0;
    std::vector<UeTypeEntry> typesCopy;
    bool scannedCopy = false;
    {
        std::lock_guard<std::mutex> lock(gMtx);
        layoutCopy = gLayout;
        objCount = gCachedNumObjects;
        typesCopy = gTypes;
        scannedCopy = gScanned;
    }

    WorkspaceUI::BeginCard("UnrealStatusCard", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
    WorkspaceUI::Heading("UNREAL ENGINE INSPECTOR (UE4 / UE5)");
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Module: %s (%s)  |  Objects: %d  |  Types: %zu",
                       layoutCopy.libName.empty() ? "auto" : layoutCopy.libName.c_str(),
                       Core::Native::Hex(layoutCopy.libBase).c_str(), objCount, typesCopy.size());

    WorkspaceUI::StatusChip(("GObjects: " + Core::Native::Hex(layoutCopy.gobjectsAddr)).c_str(),
                            layoutCopy.gobjectsAddr ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Warn);
    ImGui::SameLine(0, 6.f);
    WorkspaceUI::StatusChip(("GNames: " + Core::Native::Hex(layoutCopy.gnamesAddr)).c_str(),
                            layoutCopy.gnamesAddr ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Warn);
    ImGui::SameLine(0, 6.f);
    WorkspaceUI::StatusChip(("GWorld: " + Core::Native::Hex(layoutCopy.gworldAddr)).c_str(),
                            layoutCopy.gworldAddr ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Neutral);

    WorkspaceUI::PushProminentButton();
    if (ImGui::Button("Scan UE Runtime"))
    {
        std::lock_guard<std::mutex> lock(gMtx);
        AutoDiscoverUnlocked({}, true);
        statusLine = gLastError.empty() ? StatusJsonUnlockedStr(gLayout) : gLastError;
    }
    WorkspaceUI::PopProminentButton();
    ImGui::SameLine();
    ImGui::BeginDisabled(!scannedCopy || !layoutCopy.gobjectsAddr || !layoutCopy.gnamesAddr);
    if (ImGui::Button("Dump UE SDK (.hpp)"))
    {
        try
        {
            Config cfg{};
            std::atomic<bool> cancel{false};
            Json r = ExecuteUnrealTool("ue_dump", Json::object(), cfg, cancel);
            statusLine = "Dumped " + std::to_string(r.value("dumped_types", 0)) + " types -> " +
                         r.value("sdk_header_path", std::string());
            Tool::AddNotification("Unreal SDK", statusLine, true, 4.f);
        }
        catch (const std::exception &ex)
        {
            statusLine = ex.what();
        }
    }
    ImGui::EndDisabled();

    if (!statusLine.empty())
        ImGui::TextWrapped("%s", statusLine.c_str());

    if (ImGui::CollapsingHeader("Manual RVA Overrides (optional)"))
    {
        Keyboard::InputText("GObjects RVA", gobjBuf, sizeof(gobjBuf));
        Keyboard::InputText("GNames RVA", gnamesBuf, sizeof(gnamesBuf));
        Keyboard::InputText("GWorld RVA", gworldBuf, sizeof(gworldBuf));
        Keyboard::InputText("ProcessEvent Index", peIdxBuf, sizeof(peIdxBuf));
        if (ImGui::Button("Apply & Rescan"))
        {
            try
            {
                Json ov = {{"gobjects_rva", std::string(gobjBuf)},
                           {"gnames_rva", std::string(gnamesBuf)},
                           {"gworld_rva", std::string(gworldBuf)},
                           {"process_event_index", std::stoi(peIdxBuf)}};
                Config cfg{};
                std::atomic<bool> cancel{false};
                ExecuteUnrealTool("ue_set_offsets", ov, cfg, cancel);
                statusLine = "Applied overrides.";
            }
            catch (const std::exception &ex)
            {
                statusLine = ex.what();
            }
        }
    }
    WorkspaceUI::EndCard();
    ImGui::Spacing();

    Keyboard::FilterDraw(typeFilter, "Filter UE classes / structs / enums", -1.f, "Actor, PlayerController, Character...");
    ImGui::BeginChild("UeTypeList", {ImGui::GetContentRegionAvail().x * 0.45f, -1.f}, ImGuiChildFlags_Border);
    int shown = 0;
    for (int i = 0; i < static_cast<int>(typesCopy.size()); ++i)
    {
        const auto &t = typesCopy[i];
        if (t.kind == "function")
            continue;
        if (typeFilter.IsActive() && !typeFilter.PassFilter(t.name.c_str()))
            continue;
        char lbl[192]{};
        snprintf(lbl, sizeof(lbl), "[%s] %s", t.kind.c_str(), t.name.c_str());
        if (ImGui::Selectable(lbl, selectedTypeIdx == i))
            selectedTypeIdx = i;
        if (++shown >= 400)
            break;
    }
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("UeTypeDetail", {0, -1.f}, ImGuiChildFlags_Border);
    if (selectedTypeIdx >= 0 && selectedTypeIdx < static_cast<int>(typesCopy.size()))
    {
        const auto &sel = typesCopy[selectedTypeIdx];
        ImGui::TextColored(WorkspaceUI::Colors().brand, "%s (%s)", sel.name.c_str(), sel.kind.c_str());
        if (!sel.superName.empty())
            ImGui::TextDisabled("Super: %s  |  Size: 0x%zx", sel.superName.c_str(), sel.size);
        ImGui::Separator();
        std::lock_guard<std::mutex> lock(gMtx);
        for (const auto &p : ReadStructPropsUnlocked(sel.addr))
        {
            ImGui::Text("+0x%04zx  %s  %s", p.offset, p.type.c_str(), p.name.c_str());
        }
        ImGui::Separator();
        for (const auto &f : ReadStructFuncsUnlocked(sel.addr))
        {
            ImGui::TextDisabled("fn %s (parms=%u)", f.name.c_str(), static_cast<unsigned>(f.parmsSize));
        }
    }
    else
    {
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Run Scan UE Runtime, then select a UClass/UStruct.");
    }
    ImGui::EndChild();
}

} // namespace Core::Unreal
