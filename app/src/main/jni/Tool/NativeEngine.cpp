// app/src/main/jni/Tool/NativeEngine.cpp
#include "NativeEngine.h"
#include "Dobby/include/dobby.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/xdl/include/xdl.h"
#include "Includes/StartupLog.h"
#include "Keyboard.h"
#include "Tool.h"
#include "WorkspaceUI.h"
#include "Tool/Core/Internal.h"
#include "Tool/Core/Native.h"
#include "Tool/Core/UnrealTools.h"
#include "imgui/imgui.h"
#include "json/json.hpp"

#define cs_open _frida_cs_open
#define cs_disasm _frida_cs_disasm
#define cs_free _frida_cs_free
#define cs_close _frida_cs_close
#include "frida-gum.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <dlfcn.h>
#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <fstream>
#include <string_view>
#include <iomanip>
#include <jni.h>
#include <link.h>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <zlib.h>

namespace NativeEngine
{
namespace
{
using Tool::dumpPaths;
using Tool::selectedPathIdx;
using Tool::InitDumpPaths;
std::mutex gMtx;
bool gInitialized = false;
EngineKind gKind = EngineKind::Unknown;
EngineKind gEngineOverride = EngineKind::Unknown;
std::string gPrimaryLibOverride;
std::string gVersion;
std::string gPackageName;
std::string gPrimaryLibName;
uintptr_t gPrimaryBase = 0;
size_t gPrimarySize = 0;
std::vector<LibraryInfo> gLibraries;
std::vector<AssetEntry> gAssets;
bool gAssetsLoaded = false;
std::string gPrimaryApkPath;
std::unordered_map<std::string, std::vector<SymbolInfo>> gSymbolCache;
std::atomic<uint64_t> gSelectionGen{1};

struct NativePatchEntry
{
    uintptr_t addr = 0;
    std::string libName;
    std::string symName;
    std::vector<unsigned char> original;
    std::vector<unsigned char> patched;
    int prot = 0;
    std::string label;
};
std::map<uintptr_t, NativePatchEntry> gNativePatches;

struct NativeTraceEntry
{
    uintptr_t addr = 0;
    std::string name;
    void *originalFn = nullptr;
    std::atomic<uint64_t> hits{0};
    bool active = false;
};
std::mutex gTraceMtx;
std::map<uintptr_t, std::unique_ptr<NativeTraceEntry>> gNativeTraces;

struct NativeStringHit
{
    uintptr_t offset = 0;
    uintptr_t addr = 0;
    std::string text;
};
std::vector<NativeStringHit> gStringHits;
std::string gStringScannedLib;
std::string gStringScanError;

// Early Godot compatibility hook state
std::atomic<bool> gGodotCompatStarted{false};
using GodotSetupFn = jboolean (*)(JNIEnv *, jclass, jobjectArray, jobject);
GodotSetupFn gOrigGodotSetup = nullptr;
using SwappyInitFn = bool (*)(void *, void *, void *, void *, void *, uint64_t *);
SwappyInitFn gOrigSwappyInit = nullptr;

std::string Lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool StartsWith(const std::string &s, const char *p)
{
    size_t n = std::strlen(p);
    return s.size() >= n && s.compare(0, n, p) == 0;
}

bool EndsWith(const std::string &s, const char *suf)
{
    size_t n = std::strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

bool IsSystemLibraryPath(const std::string &path, const std::string &name)
{
    if (name == "libart.so" || name == "libhoudini.so" || name == "libndk_translation.so" ||
        name == "libTool.so" || name == "libLoader.so" || name == "libhwui.so")
        return true;
    return StartsWith(path, "/system/") || StartsWith(path, "/apex/") ||
           StartsWith(path, "/vendor/") || StartsWith(path, "/product/") ||
           StartsWith(path, "/system_ext/");
}

bool IsAppLibraryPath(const std::string &path, const std::string &name)
{
    if (IsSystemLibraryPath(path, name))
        return false;
    if (path.find("/data/app/") != std::string::npos ||
        path.find("/mnt/expand/") != std::string::npos ||
        path.find("/data/local/") != std::string::npos)
        return true;
    return !gPackageName.empty() && path.find(gPackageName) != std::string::npos;
}

int AbiPriority(const std::string &pathOrEntry)
{
    if (pathOrEntry.find("arm64-v8a") != std::string::npos || pathOrEntry.find("/arm64/") != std::string::npos)
        return 4;
    if (pathOrEntry.find("armeabi-v7a") != std::string::npos || pathOrEntry.find("/arm/") != std::string::npos)
        return 3;
    if (pathOrEntry.find("x86_64") != std::string::npos)
        return 2;
    if (pathOrEntry.find("/x86/") != std::string::npos || pathOrEntry.find("lib/x86/") != std::string::npos)
        return 1;
    return 0;
}

std::string Basename(const std::string &path)
{
    size_t p = path.find_last_of('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string HexAddr(uintptr_t v)
{
    std::ostringstream os;
    os << "0x" << std::hex << v;
    return os.str();
}

uint16_t Le16(const unsigned char *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t Le32(const unsigned char *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

std::string ReadProcCmdline()
{
    char buf[256]{};
    FILE *fp = fopen("/proc/self/cmdline", "re");
    if (!fp)
        return {};
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    if (n == 0)
        return {};
    return std::string(buf);
}

bool ReadFileExact(int fd, off_t off, void *dst, size_t len)
{
    auto *out = static_cast<unsigned char *>(dst);
    size_t done = 0;
    while (done < len)
    {
        ssize_t n = pread(fd, out + done, len - done, off + static_cast<off_t>(done));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        done += static_cast<size_t>(n);
    }
    return true;
}

struct ZipRecord
{
    std::string name;
    uint16_t method = 0;
    uint32_t compSize = 0;
    uint32_t uncompSize = 0;
    uint32_t localHeaderOffset = 0;
};

bool ParseZipCentralDir(const std::string &apkPath, std::vector<ZipRecord> &outRecords)
{
    outRecords.clear();
    int fd = open(apkPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < 22)
    {
        close(fd);
        return false;
    }
    uint64_t fileSize = static_cast<uint64_t>(st.st_size);
    size_t tailSize = static_cast<size_t>(std::min<uint64_t>(fileSize, 66000ULL));
    std::vector<unsigned char> tail(tailSize);
    if (!ReadFileExact(fd, static_cast<off_t>(fileSize - tailSize), tail.data(), tailSize))
    {
        close(fd);
        return false;
    }
    off_t eocdPos = -1;
    for (size_t i = tailSize; i >= 22; --i)
    {
        size_t pos = i - 22;
        if (tail[pos] == 0x50 && tail[pos + 1] == 0x4b && tail[pos + 2] == 0x05 && tail[pos + 3] == 0x06)
        {
            uint16_t cmt = Le16(&tail[pos + 20]);
            if (pos + 22 + cmt <= tailSize)
            {
                eocdPos = static_cast<off_t>(pos);
                break;
            }
        }
    }
    if (eocdPos < 0)
    {
        close(fd);
        return false;
    }
    uint32_t cdSize = Le32(&tail[static_cast<size_t>(eocdPos) + 12]);
    uint32_t cdOffset = Le32(&tail[static_cast<size_t>(eocdPos) + 16]);
    if (cdSize == 0 || cdSize > 32U * 1024U * 1024U || static_cast<uint64_t>(cdOffset) + cdSize > fileSize)
    {
        close(fd);
        return false;
    }
    std::vector<unsigned char> cd(cdSize);
    bool ok = ReadFileExact(fd, static_cast<off_t>(cdOffset), cd.data(), cdSize);
    close(fd);
    if (!ok)
        return false;

    size_t pos = 0;
    while (pos + 46 <= cd.size())
    {
        if (cd[pos] != 0x50 || cd[pos + 1] != 0x4b || cd[pos + 2] != 0x01 || cd[pos + 3] != 0x02)
            break;
        uint16_t method = Le16(&cd[pos + 10]);
        uint32_t compSize = Le32(&cd[pos + 20]);
        uint32_t uncompSize = Le32(&cd[pos + 24]);
        uint16_t nameLen = Le16(&cd[pos + 28]);
        uint16_t extraLen = Le16(&cd[pos + 30]);
        uint16_t cmtLen = Le16(&cd[pos + 32]);
        uint32_t localOff = Le32(&cd[pos + 42]);
        size_t nextPos = pos + 46 + nameLen + extraLen + cmtLen;
        if (nextPos > cd.size())
            break;
        ZipRecord rec;
        rec.name.assign(reinterpret_cast<const char *>(&cd[pos + 46]), nameLen);
        rec.method = method;
        rec.compSize = compSize;
        rec.uncompSize = uncompSize;
        rec.localHeaderOffset = localOff;
        outRecords.push_back(std::move(rec));
        pos = nextPos;
    }
    return !outRecords.empty();
}

bool ExtractZipRecord(const std::string &apkPath, const ZipRecord &rec,
                      std::vector<unsigned char> &out, size_t maxBytes)
{
    out.clear();
    if (rec.uncompSize == 0 || rec.uncompSize > maxBytes || rec.compSize > maxBytes * 2)
        return false;
    int fd = open(apkPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    unsigned char lfh[30]{};
    if (!ReadFileExact(fd, static_cast<off_t>(rec.localHeaderOffset), lfh, sizeof(lfh)) ||
        lfh[0] != 0x50 || lfh[1] != 0x4b || lfh[2] != 0x03 || lfh[3] != 0x04)
    {
        close(fd);
        return false;
    }
    uint16_t nameLen = Le16(&lfh[26]);
    uint16_t extraLen = Le16(&lfh[28]);
    off_t dataOff = static_cast<off_t>(rec.localHeaderOffset) + 30 + nameLen + extraLen;
    if (rec.method == 0)
    {
        out.resize(rec.uncompSize);
        bool ok = ReadFileExact(fd, dataOff, out.data(), rec.uncompSize);
        close(fd);
        if (!ok)
            out.clear();
        return ok;
    }
    if (rec.method != 8)
    {
        close(fd);
        return false;
    }
    std::vector<unsigned char> comp(rec.compSize);
    bool ok = ReadFileExact(fd, dataOff, comp.data(), rec.compSize);
    close(fd);
    if (!ok)
        return false;

    out.resize(rec.uncompSize);
    z_stream zs{};
    zs.next_in = comp.data();
    zs.avail_in = static_cast<uInt>(comp.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
    {
        out.clear();
        return false;
    }
    int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
    {
        out.clear();
        return false;
    }
    out.resize(zs.total_out);
    return true;
}

bool ReadZipEntryDataOffset(const std::string &apkPath, const ZipRecord &rec, uint64_t &outDataOff)
{
    int fd = open(apkPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    unsigned char lfh[30]{};
    bool ok = ReadFileExact(fd, static_cast<off_t>(rec.localHeaderOffset), lfh, sizeof(lfh)) &&
              lfh[0] == 0x50 && lfh[1] == 0x4b && lfh[2] == 0x03 && lfh[3] == 0x04;
    close(fd);
    if (!ok)
        return false;
    uint16_t nameLen = Le16(&lfh[26]);
    uint16_t extraLen = Le16(&lfh[28]);
    outDataOff = static_cast<uint64_t>(rec.localHeaderOffset) + 30ULL + nameLen + extraLen;
    return true;
}

bool ReadElfProbeFromFileOffset(const std::string &filePath, uint64_t fileOff,
                                  std::vector<unsigned char> &outHead, size_t &outSpan, uint16_t &outMachine)
{
    outHead.clear();
    outSpan = 0;
    outMachine = 0;
    int fd = open(filePath.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    outHead.resize(16384);
    ssize_t n = pread(fd, outHead.data(), outHead.size(), static_cast<off_t>(fileOff));
    close(fd);
    if (n < static_cast<ssize_t>(sizeof(Elf32_Ehdr)))
    {
        outHead.clear();
        return false;
    }
    outHead.resize(static_cast<size_t>(n));
    if (std::memcmp(outHead.data(), ELFMAG, SELFMAG) != 0)
        return false;
    if (outHead[EI_CLASS] == ELFCLASS64 && outHead.size() >= sizeof(Elf64_Ehdr))
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, outHead.data(), sizeof(eh));
        outMachine = eh.e_machine;
        if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize <= outHead.size())
        {
            uintptr_t hi = 0;
            for (uint16_t i = 0; i < eh.e_phnum; ++i)
            {
                Elf64_Phdr ph{};
                std::memcpy(&ph, outHead.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(Elf64_Phdr));
                if (ph.p_type == PT_LOAD)
                    hi = std::max<uintptr_t>(hi, static_cast<uintptr_t>(ph.p_vaddr + ph.p_memsz));
            }
            outSpan = hi;
        }
        return true;
    }
    if (outHead[EI_CLASS] == ELFCLASS32 && outHead.size() >= sizeof(Elf32_Ehdr))
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, outHead.data(), sizeof(eh));
        outMachine = eh.e_machine;
        if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize <= outHead.size())
        {
            uintptr_t hi = 0;
            for (uint16_t i = 0; i < eh.e_phnum; ++i)
            {
                Elf32_Phdr ph{};
                std::memcpy(&ph, outHead.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(Elf32_Phdr));
                if (ph.p_type == PT_LOAD)
                    hi = std::max<uintptr_t>(hi, static_cast<uintptr_t>(ph.p_vaddr + ph.p_memsz));
            }
            outSpan = hi;
        }
        return true;
    }
    return false;
}

// Quickly extract exported symbol {name, rva} pairs from raw ELF64/32 bytes so we can
// probe xdl/dlopen/dladdr/RTLD_DEFAULT when /proc/self/maps hides guest libraries (MuMu libnb / Houdini).
bool IsGenericRuntimeSymbol(const std::string &s)
{
    return s == "JNI_OnLoad" || s == "JNI_OnUnload" || s == "_init" || s == "_fini" ||
           s == "__bss_start" || s == "_edata" || s == "_end" || s == "malloc" || s == "free" ||
           StartsWith(s, "_Znam") || StartsWith(s, "_Znwm") || StartsWith(s, "_Zdl") || StartsWith(s, "_Zda");
}

std::vector<std::pair<std::string, uintptr_t>> ExtractProbeExportsFromElfBytes(const std::vector<unsigned char> &elf)
{
    std::vector<std::pair<std::string, uintptr_t>> names;
    if (elf.size() < sizeof(Elf32_Ehdr) || std::memcmp(elf.data(), ELFMAG, SELFMAG) != 0)
        return names;
    if (elf[EI_CLASS] == ELFCLASS64 && elf.size() >= sizeof(Elf64_Ehdr))
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_shoff == 0 || eh.e_shentsize < sizeof(Elf64_Shdr) || eh.e_shnum == 0 ||
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize > elf.size())
            return names;

        std::vector<Elf64_Shdr> secs(eh.e_shnum);
        for (uint16_t i = 0; i < eh.e_shnum; ++i)
            std::memcpy(&secs[i], elf.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf64_Shdr));

        for (const auto &sh : secs)
        {
            if (sh.sh_type != SHT_DYNSYM || sh.sh_link >= secs.size())
                continue;
            const auto &strSh = secs[sh.sh_link];
            if (sh.sh_offset + sh.sh_size > elf.size() || strSh.sh_offset + strSh.sh_size > elf.size())
                continue;
            size_t count = sh.sh_size / sizeof(Elf64_Sym);
            const char *strTab = reinterpret_cast<const char *>(elf.data() + strSh.sh_offset);
            for (size_t i = 0; i < count && names.size() < 32; ++i)
            {
                Elf64_Sym sym{};
                std::memcpy(&sym, elf.data() + sh.sh_offset + i * sizeof(Elf64_Sym), sizeof(Elf64_Sym));
                if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0 || sym.st_name >= strSh.sh_size)
                    continue;
                unsigned char bind = ELF64_ST_BIND(sym.st_info);
                unsigned char type = ELF64_ST_TYPE(sym.st_info);
                if ((bind == STB_GLOBAL || bind == STB_WEAK) && (type == STT_FUNC || type == STT_OBJECT))
                {
                    const char *s = strTab + sym.st_name;
                    if (s[0] != '\0')
                        names.emplace_back(s, static_cast<uintptr_t>(sym.st_value));
                }
            }
            break;
        }
    }
    else if (elf[EI_CLASS] == ELFCLASS32 && elf.size() >= sizeof(Elf32_Ehdr))
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_shoff == 0 || eh.e_shentsize < sizeof(Elf32_Shdr) || eh.e_shnum == 0 ||
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize > elf.size())
            return names;

        std::vector<Elf32_Shdr> secs(eh.e_shnum);
        for (uint16_t i = 0; i < eh.e_shnum; ++i)
            std::memcpy(&secs[i], elf.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf32_Shdr));

        for (const auto &sh : secs)
        {
            if (sh.sh_type != SHT_DYNSYM || sh.sh_link >= secs.size())
                continue;
            const auto &strSh = secs[sh.sh_link];
            if (sh.sh_offset + sh.sh_size > elf.size() || strSh.sh_offset + strSh.sh_size > elf.size())
                continue;
            size_t count = sh.sh_size / sizeof(Elf32_Sym);
            const char *strTab = reinterpret_cast<const char *>(elf.data() + strSh.sh_offset);
            for (size_t i = 0; i < count && names.size() < 32; ++i)
            {
                Elf32_Sym sym{};
                std::memcpy(&sym, elf.data() + sh.sh_offset + i * sizeof(Elf32_Sym), sizeof(Elf32_Sym));
                if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0 || sym.st_name >= strSh.sh_size)
                    continue;
                unsigned char bind = ELF32_ST_BIND(sym.st_info);
                unsigned char type = ELF32_ST_TYPE(sym.st_info);
                if ((bind == STB_GLOBAL || bind == STB_WEAK) && (type == STT_FUNC || type == STT_OBJECT))
                {
                    const char *s = strTab + sym.st_name;
                    if (s[0] != '\0')
                        names.emplace_back(s, static_cast<uintptr_t>(sym.st_value));
                }
            }
            break;
        }
    }
    return names;
}

size_t ElfLoadSpanFromBytes(const std::vector<unsigned char> &elf)
{
    if (elf.size() < sizeof(Elf32_Ehdr) || std::memcmp(elf.data(), ELFMAG, SELFMAG) != 0)
        return 0;
    if (elf[EI_CLASS] == ELFCLASS64 && elf.size() >= sizeof(Elf64_Ehdr))
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize > elf.size())
            return 0;
        uintptr_t hi = 0;
        for (uint16_t i = 0; i < eh.e_phnum; ++i)
        {
            Elf64_Phdr ph{};
            std::memcpy(&ph, elf.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(Elf64_Phdr));
            if (ph.p_type == PT_LOAD)
                hi = std::max<uintptr_t>(hi, static_cast<uintptr_t>(ph.p_vaddr + ph.p_memsz));
        }
        return hi;
    }
    if (elf[EI_CLASS] == ELFCLASS32 && elf.size() >= sizeof(Elf32_Ehdr))
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize > elf.size())
            return 0;
        uintptr_t hi = 0;
        for (uint16_t i = 0; i < eh.e_phnum; ++i)
        {
            Elf32_Phdr ph{};
            std::memcpy(&ph, elf.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(Elf32_Phdr));
            if (ph.p_type == PT_LOAD)
                hi = std::max<uintptr_t>(hi, static_cast<uintptr_t>(ph.p_vaddr + ph.p_memsz));
        }
        return hi;
    }
    return 0;
}

uintptr_t ProbeRuntimeBaseViaDlopen(const std::string &soname, const std::string &fullPath,
                                    const std::string &apkPath, const std::string &apkEntry,
                                    const std::vector<std::pair<std::string, uintptr_t>> &probeSyms)
{
    std::vector<std::string> targets;
    targets.push_back(soname);
    if (!fullPath.empty() && fullPath.find(".apk!") == std::string::npos && fullPath != soname)
        targets.push_back(fullPath);
    if (!apkPath.empty() && !apkEntry.empty())
        targets.push_back(apkPath + "!/" + apkEntry);

    for (const auto &target : targets)
    {
        if (void *xh = xdl_open(target.c_str(), XDL_DEFAULT))
        {
            xdl_info_t xinfo{};
            if (xdl_info(xh, XDL_DI_DLINFO, &xinfo) == 0 && xinfo.dli_fbase)
            {
                uintptr_t base = reinterpret_cast<uintptr_t>(xinfo.dli_fbase);
                xdl_close(xh);
                return base;
            }
            xdl_close(xh);
        }
    }

    uintptr_t base = 0;
    for (const auto &target : targets)
    {
        void *h = dlopen(target.c_str(), RTLD_NOW | RTLD_NOLOAD);
        if (!h)
            continue;
        for (const auto &kv : probeSyms)
        {
            void *sym = dlsym(h, kv.first.c_str());
            if (!sym)
                continue;
            Dl_info info{};
            if (dladdr(sym, &info) && info.dli_fbase)
            {
                base = reinterpret_cast<uintptr_t>(info.dli_fbase);
                break;
            }
            uintptr_t saddr = reinterpret_cast<uintptr_t>(sym);
            if (kv.second != 0 && saddr > kv.second)
            {
                uintptr_t cand = saddr - kv.second;
                if (cand >= 0x10000 && (cand & 0xfffULL) == 0)
                {
                    base = cand;
                    break;
                }
            }
        }
        dlclose(h);
        if (base != 0)
            return base;
    }

    std::unordered_map<uintptr_t, int> candHits;
    for (const auto &kv : probeSyms)
    {
        if (kv.first.size() < 10 || kv.second == 0 || IsGenericRuntimeSymbol(kv.first))
            continue;
        void *sym = dlsym(RTLD_DEFAULT, kv.first.c_str());
        if (!sym)
            continue;
        uintptr_t saddr = reinterpret_cast<uintptr_t>(sym);
        if (saddr <= kv.second)
            continue;
        uintptr_t cand = saddr - kv.second;
        if (cand < 0x10000 || (cand & 0xfffULL) != 0)
            continue;
        Dl_info info{};
        if (dladdr(sym, &info) && reinterpret_cast<uintptr_t>(info.dli_fbase) == cand)
            return cand;
        if (++candHits[cand] >= 2)
            return cand;
    }
    return 0;
}

// Safely scan process VMAs (including MuMu libnb / Houdini anonymous guest arenas)
// for a mapped ELF image whose header, Phdrs, and relocated PT_LOAD bytes match elfBytes.
uintptr_t FindLoadedElfBaseInMemory(const std::vector<unsigned char> &elfBytes, bool fullArenaScan)
{
    if (elfBytes.size() < sizeof(Elf32_Ehdr) || std::memcmp(elfBytes.data(), ELFMAG, SELFMAG) != 0)
        return 0;

    bool is64 = (elfBytes[EI_CLASS] == ELFCLASS64);
    if (!is64 && elfBytes[EI_CLASS] != ELFCLASS32)
        return 0;

    size_t hdrLen = is64 ? sizeof(Elf64_Ehdr) : sizeof(Elf32_Ehdr);
    if (elfBytes.size() < hdrLen)
        return 0;

    uint64_t phoff = 0;
    size_t phlen = 0;
    bool hasSample = false;
    uint64_t sampleVaddr = 0;
    uint64_t sampleFileOff = 0;

    auto pickSample = [&](uint64_t vaddr, uint64_t offset, uint64_t filesz) -> bool {
        if (filesz < 64 || offset + filesz > elfBytes.size())
            return false;
        for (uint64_t rel = 0; rel + 32 <= filesz && rel < 65536; rel += 32)
        {
            const unsigned char *p = elfBytes.data() + offset + rel;
            bool allSame = true;
            for (size_t k = 1; k < 32; ++k)
            {
                if (p[k] != p[0])
                {
                    allSame = false;
                    break;
                }
            }
            if (!allSame)
            {
                sampleVaddr = vaddr + rel;
                sampleFileOff = offset + rel;
                return true;
            }
        }
        return false;
    };

    if (is64)
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, elfBytes.data(), sizeof(eh));
        if (eh.e_phoff == 0 || eh.e_phnum == 0 || eh.e_phentsize < sizeof(Elf64_Phdr) ||
            eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize > elfBytes.size())
            return 0;
        phoff = eh.e_phoff;
        phlen = std::min<size_t>(256, static_cast<size_t>(eh.e_phnum) * eh.e_phentsize);
        for (int pass = 0; pass < 2 && !hasSample; ++pass)
        {
            for (uint16_t i = 0; i < eh.e_phnum; ++i)
            {
                Elf64_Phdr ph{};
                std::memcpy(&ph, elfBytes.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(ph));
                if (ph.p_type != PT_LOAD || (ph.p_flags & PF_W) != 0 || ph.p_filesz < 64)
                    continue;
                if (pass == 0 && ph.p_vaddr == ph.p_offset)
                    continue;
                if (pass == 1 && ph.p_vaddr < 0x1000)
                    continue;
                if (pickSample(ph.p_vaddr, ph.p_offset, ph.p_filesz))
                {
                    hasSample = true;
                    break;
                }
            }
        }
    }
    else
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, elfBytes.data(), sizeof(eh));
        if (eh.e_phoff == 0 || eh.e_phnum == 0 || eh.e_phentsize < sizeof(Elf32_Phdr) ||
            eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize > elfBytes.size())
            return 0;
        phoff = eh.e_phoff;
        phlen = std::min<size_t>(256, static_cast<size_t>(eh.e_phnum) * eh.e_phentsize);
        for (int pass = 0; pass < 2 && !hasSample; ++pass)
        {
            for (uint16_t i = 0; i < eh.e_phnum; ++i)
            {
                Elf32_Phdr ph{};
                std::memcpy(&ph, elfBytes.data() + eh.e_phoff + i * eh.e_phentsize, sizeof(ph));
                if (ph.p_type != PT_LOAD || (ph.p_flags & PF_W) != 0 || ph.p_filesz < 64)
                    continue;
                if (pass == 0 && ph.p_vaddr == ph.p_offset)
                    continue;
                if (pass == 1 && ph.p_vaddr < 0x1000)
                    continue;
                if (pickSample(ph.p_vaddr, ph.p_offset, ph.p_filesz))
                {
                    hasSample = true;
                    break;
                }
            }
        }
    }

    const uintptr_t selfLo = reinterpret_cast<uintptr_t>(elfBytes.data());
    const uintptr_t selfHi = selfLo + elfBytes.size();

    auto verifyCandidate = [&](uintptr_t cand) -> bool {
        if (cand < 0x10000 || (cand & 0xfffULL) != 0)
            return false;
        if (cand >= selfLo && cand < selfHi)
            return false;
        unsigned char hdrBuf[sizeof(Elf64_Ehdr)]{};
        if (!Core::Native::Read(cand, hdrBuf, hdrLen) || std::memcmp(hdrBuf, elfBytes.data(), hdrLen) != 0)
            return false;
        std::vector<unsigned char> phBuf(phlen);
        if (!Core::Native::Read(cand + static_cast<uintptr_t>(phoff), phBuf.data(), phlen) ||
            std::memcmp(phBuf.data(), elfBytes.data() + phoff, phlen) != 0)
            return false;
        if (hasSample)
        {
            unsigned char sBuf[32]{};
            if (!Core::Native::Read(cand + static_cast<uintptr_t>(sampleVaddr), sBuf, sizeof(sBuf)) ||
                std::memcmp(sBuf, elfBytes.data() + sampleFileOff, sizeof(sBuf)) != 0)
                return false;
        }
        return true;
    };

    struct VmaRange
    {
        uintptr_t start = 0;
        uintptr_t end = 0;
        bool arenaCandidate = false;
    };
    std::vector<VmaRange> vmas;
    {
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line))
        {
            unsigned long start = 0, end = 0, off = 0, inode = 0;
            char perms[5] = {}, dev[32] = {};
            int n = 0;
            if (sscanf(line.c_str(), "%lx-%lx %4s %lx %31s %lu %n", &start, &end, perms, &off, dev, &inode, &n) < 6)
                continue;
            if (perms[0] != 'r' || end <= start || (end - start) < 4096)
                continue;
            std::string path = (n > 0 && n < static_cast<int>(line.size())) ? line.substr(static_cast<size_t>(n)) : "";
            while (!path.empty() && (path.back() == '\n' || path.back() == '\r'))
                path.pop_back();
            while (!path.empty() && (path.front() == ' ' || path.front() == '\t'))
                path.erase(path.begin());

            if (StartsWith(path, "/system/") || StartsWith(path, "/apex/") ||
                StartsWith(path, "/vendor/") || StartsWith(path, "/product/") ||
                StartsWith(path, "/system_ext/") || StartsWith(path, "/dev/") ||
                path == "[stack]" || path == "[vvar]" || path == "[vdso]")
                continue;

            bool isAnon = path.empty() || StartsWith(path, "[anon:") ||
                          StartsWith(path, "/memfd:") || path.find("libnb") != std::string::npos;
            if (perms[3] == 's' && !isAnon && !EndsWith(path, ".apk"))
                continue;

            size_t span = static_cast<size_t>(end - start);
            bool arenaCand = isAnon && span >= 65536 && span <= (2048ULL << 20);
            vmas.push_back({static_cast<uintptr_t>(start), static_cast<uintptr_t>(end), arenaCand});
        }
    }

    // Fast pass: test the start of every candidate VMA (catches normal maps & 1-VMA mappings in <1ms)
    for (const auto &v : vmas)
    {
        if (verifyCandidate(v.start))
            return v.start;
    }
    if (!fullArenaScan)
        return 0;

    // Arena scan pass: walk page-aligned offsets inside anonymous/libnb/memfd arenas for ELF magic
    std::vector<unsigned char> chunk(65536);
    size_t totalScanned = 0;
    constexpr size_t kMaxScanBytes = 512ULL << 20;
    for (const auto &v : vmas)
    {
        if (!v.arenaCandidate || totalScanned >= kMaxScanBytes)
            continue;
        for (uintptr_t cur = v.start; cur + 4096 <= v.end && totalScanned < kMaxScanBytes;)
        {
            size_t toRead = std::min<size_t>(chunk.size(), v.end - cur);
            totalScanned += toRead;
            if (Core::Native::Read(cur, chunk.data(), toRead))
            {
                for (size_t off = 0; off + 4096 <= toRead; off += 4096)
                {
                    if (chunk[off] == 0x7f && chunk[off + 1] == 'E' &&
                        chunk[off + 2] == 'L' && chunk[off + 3] == 'F')
                    {
                        uintptr_t cand = cur + off;
                        if (verifyCandidate(cand))
                            return cand;
                    }
                }
            }
            cur += toRead;
        }
    }
    return 0;
}

std::string Demangle(const std::string &mangled)
{
    if (!StartsWith(mangled, "_Z"))
        return mangled;
    int status = 0;
    char *dem = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
    if (status == 0 && dem)
    {
        std::string res(dem);
        std::free(dem);
        return res;
    }
    if (dem)
        std::free(dem);
    return mangled;
}

void SplitClassAndMethod(const std::string &demangled, const std::string &raw,
                         std::string &outClass, std::string &outMethod)
{
    if (StartsWith(raw, "Java_"))
    {
        outClass = "JNI";
        outMethod = raw;
        return;
    }
    if (StartsWith(raw, "il2cpp_"))
    {
        outClass = "IL2CPP_API";
        outMethod = raw;
        return;
    }
    // Strip parameter list when locating Class::Method
    int angle = 0;
    size_t parenPos = std::string::npos;
    for (size_t i = 0; i < demangled.size(); ++i)
    {
        char c = demangled[i];
        if (c == '<') ++angle;
        else if (c == '>' && angle > 0) --angle;
        else if (c == '(' && angle == 0) { parenPos = i; break; }
    }
    std::string head = parenPos == std::string::npos ? demangled : demangled.substr(0, parenPos);
    // Find last :: outside <>
    angle = 0;
    size_t lastScope = std::string::npos;
    for (size_t i = 0; i + 1 < head.size(); ++i)
    {
        char c = head[i];
        if (c == '<') ++angle;
        else if (c == '>' && angle > 0) --angle;
        else if (angle == 0 && c == ':' && head[i + 1] == ':')
            lastScope = i;
    }
    if (lastScope == std::string::npos)
    {
        outClass = "Global";
        outMethod = demangled;
        return;
    }
    outClass = head.substr(0, lastScope);
    // Trim return type prefix if present before class name (space outside <>)
    angle = 0;
    size_t lastSpace = std::string::npos;
    for (size_t i = 0; i < outClass.size(); ++i)
    {
        char c = outClass[i];
        if (c == '<') ++angle;
        else if (c == '>' && angle > 0) --angle;
        else if (angle == 0 && c == ' ')
            lastSpace = i;
    }
    if (lastSpace != std::string::npos)
        outClass = outClass.substr(lastSpace + 1);
    if (outClass.empty())
        outClass = "Global";
    outMethod = demangled.substr(lastScope + 2);
}

bool LoadLibraryBytes(const LibraryInfo &lib, std::vector<unsigned char> &outBytes)
{
    outBytes.clear();
    if (!lib.path.empty() && lib.path.find(".apk!") == std::string::npos)
    {
        std::ifstream f(lib.path, std::ios::binary | std::ios::ate);
        if (f.is_open())
        {
            auto sz = f.tellg();
            if (sz > 0 && sz <= 384LL * 1024LL * 1024LL)
            {
                outBytes.resize(static_cast<size_t>(sz));
                f.seekg(0);
                if (f.read(reinterpret_cast<char *>(outBytes.data()), sz))
                    return true;
                outBytes.clear();
            }
        }
    }
    if (!lib.apkPath.empty() && !lib.apkEntry.empty())
    {
        std::vector<ZipRecord> recs;
        if (ParseZipCentralDir(lib.apkPath, recs))
        {
            for (const auto &r : recs)
            {
                if (r.name == lib.apkEntry)
                    return ExtractZipRecord(lib.apkPath, r, outBytes, 384U * 1024U * 1024U);
            }
        }
    }
    return false;
}

void ParseElfSymbolsFromBytes(const std::vector<unsigned char> &elf, const LibraryInfo &lib,
                              std::vector<SymbolInfo> &outSyms)
{
    outSyms.clear();
    if (elf.size() < sizeof(Elf64_Ehdr) || std::memcmp(elf.data(), ELFMAG, SELFMAG) != 0)
        return;

    auto addSym = [&](const char *raw, uintptr_t rva, size_t size, unsigned char info, bool isExp) {
        if (!raw || !*raw || rva == 0)
            return;
        unsigned char type = ELF64_ST_TYPE(info);
        if (type != STT_FUNC && type != STT_OBJECT && type != STT_GNU_IFUNC)
            return;
        SymbolInfo s;
        s.rawName = raw;
        s.demangled = Demangle(s.rawName);
        SplitClassAndMethod(s.demangled, s.rawName, s.className, s.methodName);
        s.library = lib.name;
        s.rva = rva;
        s.runtimeAddr = lib.base ? (lib.base + rva) : 0;
        s.size = size;
        s.isFunction = (type == STT_FUNC || type == STT_GNU_IFUNC);
        s.isExport = isExp;
        outSyms.push_back(std::move(s));
    };

    if (elf[EI_CLASS] == ELFCLASS64)
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_shoff == 0 || eh.e_shentsize < sizeof(Elf64_Shdr) || eh.e_shnum == 0 ||
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize > elf.size())
            return;
        std::vector<Elf64_Shdr> secs(eh.e_shnum);
        for (uint16_t i = 0; i < eh.e_shnum; ++i)
            std::memcpy(&secs[i], elf.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf64_Shdr));

        std::unordered_set<std::string> seen;
        for (uint32_t targetType : {SHT_SYMTAB, SHT_DYNSYM})
        {
            for (const auto &sh : secs)
            {
                if (sh.sh_type != targetType || sh.sh_link >= secs.size())
                    continue;
                const auto &strSh = secs[sh.sh_link];
                if (sh.sh_offset + sh.sh_size > elf.size() || strSh.sh_offset + strSh.sh_size > elf.size())
                    continue;
                size_t count = sh.sh_size / sizeof(Elf64_Sym);
                const char *strTab = reinterpret_cast<const char *>(elf.data() + strSh.sh_offset);
                for (size_t i = 0; i < count; ++i)
                {
                    Elf64_Sym sym{};
                    std::memcpy(&sym, elf.data() + sh.sh_offset + i * sizeof(Elf64_Sym), sizeof(Elf64_Sym));
                    if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0 || sym.st_name >= strSh.sh_size)
                        continue;
                    const char *name = strTab + sym.st_name;
                    if (!name || !*name)
                        continue;
                    if (!seen.insert(name).second)
                        continue;
                    addSym(name, static_cast<uintptr_t>(sym.st_value), static_cast<size_t>(sym.st_size),
                           sym.st_info, targetType == SHT_DYNSYM);
                }
            }
        }
    }
    else if (elf[EI_CLASS] == ELFCLASS32 && elf.size() >= sizeof(Elf32_Ehdr))
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, elf.data(), sizeof(eh));
        if (eh.e_shoff == 0 || eh.e_shentsize < sizeof(Elf32_Shdr) || eh.e_shnum == 0 ||
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize > elf.size())
            return;
        std::vector<Elf32_Shdr> secs(eh.e_shnum);
        for (uint16_t i = 0; i < eh.e_shnum; ++i)
            std::memcpy(&secs[i], elf.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf32_Shdr));

        std::unordered_set<std::string> seen;
        for (uint32_t targetType : {SHT_SYMTAB, SHT_DYNSYM})
        {
            for (const auto &sh : secs)
            {
                if (sh.sh_type != targetType || sh.sh_link >= secs.size())
                    continue;
                const auto &strSh = secs[sh.sh_link];
                if (sh.sh_offset + sh.sh_size > elf.size() || strSh.sh_offset + strSh.sh_size > elf.size())
                    continue;
                size_t count = sh.sh_size / sizeof(Elf32_Sym);
                const char *strTab = reinterpret_cast<const char *>(elf.data() + strSh.sh_offset);
                for (size_t i = 0; i < count; ++i)
                {
                    Elf32_Sym sym{};
                    std::memcpy(&sym, elf.data() + sh.sh_offset + i * sizeof(Elf32_Sym), sizeof(Elf32_Sym));
                    if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0 || sym.st_name >= strSh.sh_size)
                        continue;
                    const char *name = strTab + sym.st_name;
                    if (!name || !*name)
                        continue;
                    if (!seen.insert(name).second)
                        continue;
                    addSym(name, static_cast<uintptr_t>(sym.st_value), static_cast<size_t>(sym.st_size),
                           sym.st_info, targetType == SHT_DYNSYM);
                }
            }
        }
    }
    std::sort(outSyms.begin(), outSyms.end(),
              [](const SymbolInfo &a, const SymbolInfo &b) { return a.rva < b.rva; });
}

std::string FindAsciiVersionInBytes(const std::vector<unsigned char> &bytes, const char *prefix)
{
    size_t plen = std::strlen(prefix);
    auto it = std::search(bytes.begin(), bytes.end(), prefix, prefix + plen);
    if (it == bytes.end())
        return {};
    size_t pos = static_cast<size_t>(it - bytes.begin());
    size_t end = pos;
    while (end < bytes.size() && end - pos < 96 && bytes[end] >= 0x20 && bytes[end] <= 0x7e)
        ++end;
    return std::string(reinterpret_cast<const char *>(bytes.data() + pos), end - pos);
}

std::string ClassifyAsset(const std::string &path)
{
    std::string low = Lower(path);
    if (EndsWith(low, ".gdc") || EndsWith(low, ".gd") || EndsWith(low, ".gd.remap"))
        return "gdscript";
    if (EndsWith(low, ".scn") || EndsWith(low, ".tscn") || EndsWith(low, ".tscn.remap"))
        return "scene";
    if (EndsWith(low, ".gdshader") || EndsWith(low, ".glsl") || EndsWith(low, ".frag") ||
        EndsWith(low, ".vert") || EndsWith(low, ".spv"))
        return "shader";
    if (EndsWith(low, ".atlas") || EndsWith(low, ".fnt") || EndsWith(low, ".tmx") ||
        EndsWith(low, ".skel") || EndsWith(low, ".spine"))
        return "atlas";
    if (EndsWith(low, ".tres") || EndsWith(low, ".res") || EndsWith(low, "project.binary") ||
        EndsWith(low, ".pck") || EndsWith(low, ".pak"))
        return "resource";
    if (EndsWith(low, ".lua") || EndsWith(low, ".luac"))
        return "lua";
    if (EndsWith(low, ".js") || EndsWith(low, ".jsc"))
        return "js";
    if (EndsWith(low, ".csb") || EndsWith(low, ".json") || EndsWith(low, ".cfg") ||
        EndsWith(low, ".xml") || EndsWith(low, ".ini"))
        return "config";
    return "";
}

void CollectLibrariesLocked()
{
    gLibraries.clear();
    gAssets.clear();
    gAssetsLoaded = false;
    gPrimaryApkPath.clear();
    std::map<std::string, LibraryInfo> byName;

    // 1. xdl_iterate_phdr for guest-linker loaded libraries
    struct XdlCtx
    {
        std::map<std::string, LibraryInfo> *byName;
    } ctx{&byName};
    xdl_iterate_phdr(
        [](struct dl_phdr_info *info, size_t, void *data) -> int {
            auto *c = static_cast<XdlCtx *>(data);
            std::string full = info->dlpi_name ? info->dlpi_name : "";
            if (full.empty())
                return 0;
            std::string base = Basename(full);
            if (!EndsWith(base, ".so"))
                return 0;
            uintptr_t hi = 0;
            for (int i = 0; i < info->dlpi_phnum; ++i)
                if (info->dlpi_phdr[i].p_type == PT_LOAD)
                    hi = std::max<uintptr_t>(hi, info->dlpi_phdr[i].p_vaddr + info->dlpi_phdr[i].p_memsz);
            LibraryInfo lib;
            lib.name = base;
            lib.path = full;
            lib.base = static_cast<uintptr_t>(info->dlpi_addr);
            lib.size = hi;
            lib.isAppLib = IsAppLibraryPath(full, base);
            (*c->byName)[base] = std::move(lib);
            return 0;
        },
        &ctx, XDL_DEFAULT);

    // 1b. Standard bionic dl_iterate_phdr to pick up any NativeBridge/guest mappings missed by xdl
    dl_iterate_phdr(
        [](struct dl_phdr_info *info, size_t, void *data) -> int {
            auto *c = static_cast<XdlCtx *>(data);
            std::string full = info->dlpi_name ? info->dlpi_name : "";
            if (full.empty())
                return 0;
            std::string base = Basename(full);
            if (!EndsWith(base, ".so"))
                return 0;
            uintptr_t hi = 0;
            for (int i = 0; i < info->dlpi_phnum; ++i)
                if (info->dlpi_phdr[i].p_type == PT_LOAD)
                    hi = std::max<uintptr_t>(hi, info->dlpi_phdr[i].p_vaddr + info->dlpi_phdr[i].p_memsz);
            auto &lib = (*c->byName)[base];
            if (lib.name.empty())
            {
                lib.name = base;
                lib.path = full;
                lib.base = static_cast<uintptr_t>(info->dlpi_addr);
                lib.size = hi;
                lib.isAppLib = IsAppLibraryPath(full, base);
            }
            else if (lib.base == 0 && info->dlpi_addr != 0)
            {
                lib.base = static_cast<uintptr_t>(info->dlpi_addr);
                if (lib.size == 0)
                    lib.size = hi;
            }
            return 0;
        },
        &ctx);

    // 2. /proc/self/maps for file-backed libs, app APKs (with exact VMA offsets), and install directories
    struct ApkVma
    {
        std::string path;
        uintptr_t start = 0;
        uintptr_t end = 0;
        uint64_t fileOff = 0;
        bool exec = false;
    };
    std::vector<ApkVma> apkVmas;
    std::vector<std::string> apkPaths;
    std::vector<std::string> appInstallDirs;
    auto addUnique = [](std::vector<std::string> &vec, const std::string &val) {
        if (!val.empty() && std::find(vec.begin(), vec.end(), val) == vec.end())
            vec.push_back(val);
    };
    auto recordInstallDir = [&](const std::string &p) {
        size_t slash = p.find_last_of('/');
        if (slash == std::string::npos || slash == 0)
            return;
        std::string dir = p.substr(0, slash);
        size_t oatPos = dir.find("/oat/");
        if (oatPos != std::string::npos)
            dir = dir.substr(0, oatPos);
        size_t libPos = dir.find("/lib/");
        if (libPos != std::string::npos)
            dir = dir.substr(0, libPos);
        addUnique(appInstallDirs, dir);
    };
    {
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line))
        {
            unsigned long start = 0, end = 0, off = 0, inode = 0;
            char perms[5] = {}, dev[32] = {};
            int n = 0;
            if (sscanf(line.c_str(), "%lx-%lx %4s %lx %31s %lu %n", &start, &end, perms, &off, dev, &inode, &n) < 6)
                continue;
            if (perms[0] != 'r')
                continue;
            std::string path = (n > 0 && n < static_cast<int>(line.size())) ? line.substr(static_cast<size_t>(n)) : "";
            while (!path.empty() && (path.back() == '\n' || path.back() == '\r'))
                path.pop_back();
            while (!path.empty() && (path.front() == ' ' || path.front() == '\t'))
                path.erase(path.begin());
            if (path.empty() || path[0] != '/')
                continue;
            bool inAppDir = (path.find("/data/app/") != std::string::npos ||
                             path.find("/mnt/expand/") != std::string::npos);
            if (inAppDir && EndsWith(path, ".apk"))
            {
                addUnique(apkPaths, path);
                recordInstallDir(path);
                apkVmas.push_back({path, static_cast<uintptr_t>(start), static_cast<uintptr_t>(end),
                                   static_cast<uint64_t>(off), perms[2] == 'x'});
                continue;
            }
            if (inAppDir && (EndsWith(path, ".odex") || EndsWith(path, ".vdex") || EndsWith(path, ".art")))
            {
                recordInstallDir(path);
                continue;
            }
            std::string base = Basename(path);
            if (!EndsWith(base, ".so"))
                continue;
            if (inAppDir)
                recordInstallDir(path);
            auto &lib = byName[base];
            if (lib.name.empty())
            {
                lib.name = base;
                lib.path = path;
                lib.base = static_cast<uintptr_t>(start);
                lib.size = static_cast<size_t>(end - start);
                lib.isAppLib = IsAppLibraryPath(path, base);
            }
            else if (static_cast<uintptr_t>(end) > lib.base &&
                     static_cast<uintptr_t>(end) - lib.base <= (384ULL << 20) &&
                     static_cast<uintptr_t>(end) - lib.base > lib.size)
            {
                lib.size = static_cast<size_t>(end - lib.base);
            }
        }
    }

    // 3. Scan install directories for sibling split APKs & extracted lib/<abi>/*.so files (Houdini/unpacked libs)
    for (const auto &dir : appInstallDirs)
    {
        if (DIR *dp = opendir(dir.c_str()))
        {
            struct dirent *ent = nullptr;
            while ((ent = readdir(dp)) != nullptr)
            {
                if (ent->d_name[0] == '.')
                    continue;
                std::string fname = ent->d_name;
                if (EndsWith(fname, ".apk"))
                    addUnique(apkPaths, dir + "/" + fname);
            }
            closedir(dp);
        }
        for (const char *sub : {"arm64-v8a", "arm64", "armeabi-v7a", "arm", "x86_64", "x86"})
        {
            std::string libDir = dir + "/lib/" + sub;
            DIR *ldp = opendir(libDir.c_str());
            if (!ldp)
                continue;
            struct dirent *ent = nullptr;
            while ((ent = readdir(ldp)) != nullptr)
            {
                if (ent->d_name[0] == '.')
                    continue;
                std::string soname = ent->d_name;
                if (!EndsWith(soname, ".so"))
                    continue;
                std::string fullPath = libDir + "/" + soname;
                auto &lib = byName[soname];
                lib.name = soname;
                if (lib.path.empty() || lib.path.find(".apk!") != std::string::npos ||
                    AbiPriority(fullPath) > AbiPriority(lib.path))
                {
                    lib.path = fullPath;
                }
                if (!IsSystemLibraryPath(fullPath, soname))
                    lib.isAppLib = true;
                if (lib.base == 0 || lib.size == 0)
                {
                    std::vector<unsigned char> elfBytes;
                    if (LoadLibraryBytes(lib, elfBytes))
                    {
                        if (lib.size == 0)
                            lib.size = ElfLoadSpanFromBytes(elfBytes);
                        if (lib.base == 0)
                        {
                            auto probes = ExtractProbeExportsFromElfBytes(elfBytes);
                            lib.base = ProbeRuntimeBaseViaDlopen(soname, fullPath, lib.apkPath, lib.apkEntry, probes);
                            if (lib.base == 0)
                                lib.base = FindLoadedElfBaseInMemory(elfBytes, false);
                        }
                    }
                }
            }
            closedir(ldp);
        }
    }

    // 4. Scan all discovered APKs (base.apk + split_config.*.apk, multi-ABI priority)
    for (const auto &apk : apkPaths)
    {
        if (EndsWith(apk, "/base.apk"))
        {
            gPrimaryApkPath = apk;
            break;
        }
    }
    if (gPrimaryApkPath.empty() && !apkPaths.empty())
        gPrimaryApkPath = apkPaths.front();

    std::unordered_map<std::string, int> bestApkAbiRank;
    for (const auto &apk : apkPaths)
    {
        std::vector<ZipRecord> recs;
        if (!ParseZipCentralDir(apk, recs))
            continue;
        for (const auto &r : recs)
        {
            int rank = 0;
            if (StartsWith(r.name, "lib/arm64-v8a/"))
                rank = 4;
            else if (StartsWith(r.name, "lib/armeabi-v7a/"))
                rank = 3;
            else if (StartsWith(r.name, "lib/x86_64/"))
                rank = 2;
            else if (StartsWith(r.name, "lib/x86/"))
                rank = 1;

            if (rank > 0 && EndsWith(r.name, ".so"))
            {
                std::string soname = Basename(r.name);
                if (bestApkAbiRank.count(soname) && bestApkAbiRank[soname] > rank)
                    continue;
                bestApkAbiRank[soname] = rank;
                auto &lib = byName[soname];
                lib.name = soname;
                if (lib.path.empty())
                    lib.path = apk + "!" + r.name;
                lib.apkPath = apk;
                lib.apkEntry = r.name;
                lib.fromApk = true;
                if (!IsSystemLibraryPath(r.name, soname))
                    lib.isAppLib = true;

                // Fast path for STORE-compressed (extractNativeLibs=false) libs: read header + match APK VMA offset directly
                if (r.method == 0)
                {
                    uint64_t dataOff = 0;
                    if (ReadZipEntryDataOffset(apk, r, dataOff))
                    {
                        lib.apkDataOffset = dataOff;
                        std::vector<unsigned char> headBytes;
                        size_t elfSpan = 0;
                        uint16_t elfMachine = 0;
                        if (ReadElfProbeFromFileOffset(apk, dataOff, headBytes, elfSpan, elfMachine))
                        {
                            if (lib.elfMachine == 0)
                                lib.elfMachine = elfMachine;
                            if (lib.size == 0 && elfSpan != 0)
                                lib.size = elfSpan;
                            if (lib.base == 0 && headBytes.size() >= sizeof(Elf32_Ehdr))
                            {
                                size_t hdrLen = (headBytes[EI_CLASS] == ELFCLASS64) ? sizeof(Elf64_Ehdr) : sizeof(Elf32_Ehdr);
                                auto matchesHeader = [&](uintptr_t cand) -> bool {
                                    if (cand < 0x10000 || (cand & 0xfffULL) != 0)
                                        return false;
                                    unsigned char liveHdr[sizeof(Elf64_Ehdr)]{};
                                    return Core::Native::Read(cand, liveHdr, hdrLen) &&
                                           std::memcmp(liveHdr, headBytes.data(), hdrLen) == 0;
                                };
                                for (const auto &v : apkVmas)
                                {
                                    if (v.path != apk)
                                        continue;
                                    if (v.fileOff == dataOff && matchesHeader(v.start))
                                    {
                                        lib.base = v.start;
                                        break;
                                    }
                                    if (v.exec && v.fileOff > dataOff && v.fileOff < dataOff + r.uncompSize)
                                    {
                                        uint64_t relOff = v.fileOff - dataOff;
                                        if (headBytes[EI_CLASS] == ELFCLASS64 && headBytes.size() >= sizeof(Elf64_Ehdr))
                                        {
                                            Elf64_Ehdr eh{};
                                            std::memcpy(&eh, headBytes.data(), sizeof(eh));
                                            if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize <= headBytes.size())
                                            {
                                                for (uint16_t pi = 0; pi < eh.e_phnum; ++pi)
                                                {
                                                    Elf64_Phdr ph{};
                                                    std::memcpy(&ph, headBytes.data() + eh.e_phoff + pi * eh.e_phentsize, sizeof(ph));
                                                    if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X) != 0 &&
                                                        ((ph.p_offset & ~0xfffULL) == relOff || (ph.p_offset & ~0x3fffULL) == relOff))
                                                    {
                                                        uintptr_t cand = v.start - static_cast<uintptr_t>(ph.p_vaddr & ~0xfffULL);
                                                        if (matchesHeader(cand))
                                                        {
                                                            lib.base = cand;
                                                            break;
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        else if (headBytes[EI_CLASS] == ELFCLASS32 && headBytes.size() >= sizeof(Elf32_Ehdr))
                                        {
                                            Elf32_Ehdr eh{};
                                            std::memcpy(&eh, headBytes.data(), sizeof(eh));
                                            if (eh.e_phoff + static_cast<uint64_t>(eh.e_phnum) * eh.e_phentsize <= headBytes.size())
                                            {
                                                for (uint16_t pi = 0; pi < eh.e_phnum; ++pi)
                                                {
                                                    Elf32_Phdr ph{};
                                                    std::memcpy(&ph, headBytes.data() + eh.e_phoff + pi * eh.e_phentsize, sizeof(ph));
                                                    if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X) != 0 &&
                                                        ((ph.p_offset & ~0xfffULL) == relOff || (ph.p_offset & ~0x3fffULL) == relOff))
                                                    {
                                                        uintptr_t cand = v.start - static_cast<uintptr_t>(ph.p_vaddr & ~0xfffULL);
                                                        if (matchesHeader(cand))
                                                        {
                                                            lib.base = cand;
                                                            break;
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        if (lib.base != 0)
                                            break;
                                    }
                                }
                            }
                        }
                    }
                }

                if (lib.base == 0 || lib.size == 0)
                {
                    std::vector<unsigned char> elfBytes;
                    if (ExtractZipRecord(apk, r, elfBytes, 384U * 1024U * 1024U))
                    {
                        if (lib.size == 0)
                            lib.size = ElfLoadSpanFromBytes(elfBytes);
                        if (lib.elfMachine == 0 && elfBytes.size() >= sizeof(Elf32_Ehdr))
                            lib.elfMachine = Le16(&elfBytes[18]);
                        if (lib.base == 0)
                        {
                            auto probes = ExtractProbeExportsFromElfBytes(elfBytes);
                            lib.base = ProbeRuntimeBaseViaDlopen(soname, lib.path, lib.apkPath, lib.apkEntry, probes);
                            if (lib.base == 0)
                                lib.base = FindLoadedElfBaseInMemory(elfBytes, false);
                        }
                    }
                }
            }
            else if (StartsWith(r.name, "assets/"))
            {
                std::string kind = ClassifyAsset(r.name);
                if (!kind.empty())
                {
                    AssetEntry ae;
                    ae.path = r.name;
                    ae.kind = kind;
                    ae.compressedSize = r.compSize;
                    ae.uncompressedSize = r.uncompSize;
                    ae.method = r.method;
                    ae.localHeaderOffset = r.localHeaderOffset;
                    gAssets.push_back(std::move(ae));
                }
            }
        }
    }
    gAssetsLoaded = !gAssets.empty();

    for (auto &kv : byName)
    {
        if (kv.second.elfMachine == 0 && kv.second.base != 0)
        {
            unsigned char ehdr[20]{};
            if (Core::Native::Read(kv.second.base, ehdr, sizeof(ehdr)) && std::memcmp(ehdr, ELFMAG, SELFMAG) == 0)
                kv.second.elfMachine = Le16(&ehdr[18]);
        }
        gLibraries.push_back(std::move(kv.second));
    }

    std::sort(gLibraries.begin(), gLibraries.end(), [](const LibraryInfo &a, const LibraryInfo &b) {
        if (a.isAppLib != b.isAppLib)
            return a.isAppLib > b.isAppLib;
        if (a.size != b.size)
            return a.size > b.size;
        return a.name < b.name;
    });
}

void ClassifyEngineLocked()
{
    gKind = EngineKind::Unknown;
    gPrimaryLibName.clear();
    gPrimaryBase = 0;
    gPrimarySize = 0;
    gVersion.clear();

    auto findLib = [&](const char *exactName) -> const LibraryInfo * {
        for (const auto &l : gLibraries)
            if (l.name == exactName)
                return &l;
        return nullptr;
    };
    auto findPrefix = [&](const char *prefix) -> const LibraryInfo * {
        for (const auto &l : gLibraries)
            if (StartsWith(l.name, prefix) && l.isAppLib)
                return &l;
        return nullptr;
    };

    if (Il2cpp::IsDumperReady() || findLib("libil2cpp.so"))
    {
        gKind = EngineKind::UnityIL2CPP;
        if (const auto *l = findLib("libil2cpp.so"))
        {
            gPrimaryLibName = l->name;
            gPrimaryBase = l->base;
            gPrimarySize = l->size;
        }
        else
        {
            gPrimaryLibName = "libil2cpp.so";
        }
        return;
    }

    if (const auto *l = findLib("libgodot_android.so"))
    {
        gKind = EngineKind::Godot;
        gPrimaryLibName = l->name;
        gPrimaryBase = l->base;
        gPrimarySize = l->size;
        std::vector<unsigned char> bytes;
        if (LoadLibraryBytes(*l, bytes))
            gVersion = FindAsciiVersionInBytes(bytes, "Godot Engine v");
        return;
    }

    for (const char *ccName : {"libcocos2dcpp.so", "libcocos2dlua.so", "libcocos2djs.so", "libcocos.so", "libcocos2d.so"})
    {
        if (const auto *l = findLib(ccName))
        {
            gKind = EngineKind::Cocos2dx;
            gPrimaryLibName = l->name;
            gPrimaryBase = l->base;
            gPrimarySize = l->size;
            std::vector<unsigned char> bytes;
            if (LoadLibraryBytes(*l, bytes))
            {
                gVersion = FindAsciiVersionInBytes(bytes, "cocos2d-x-");
                if (gVersion.empty())
                    gVersion = FindAsciiVersionInBytes(bytes, "Cocos2d-x");
            }
            return;
        }
    }
    if (const auto *cc = findPrefix("libcocos"))
    {
        gKind = EngineKind::Cocos2dx;
        gPrimaryLibName = cc->name;
        gPrimaryBase = cc->base;
        gPrimarySize = cc->size;
        return;
    }

    for (const char *ueName : {"libUE4.so", "libUnreal.so"})
    {
        if (const auto *l = findLib(ueName))
        {
            gKind = EngineKind::Unreal;
            gPrimaryLibName = l->name;
            gPrimaryBase = l->base;
            gPrimarySize = l->size;
            return;
        }
    }

    for (const char *monoName : {"libmonobdwgc-2.0.so", "libmono.so"})
    {
        if (const auto *l = findLib(monoName))
        {
            gKind = EngineKind::Mono;
            gPrimaryLibName = l->name;
            gPrimaryBase = l->base;
            gPrimarySize = l->size;
            return;
        }
    }

    for (const char *haxeName : {"libApplicationMain.so", "liblime.so"})
    {
        if (const auto *l = findLib(haxeName))
        {
            gKind = EngineKind::HaxeLime;
            gPrimaryLibName = l->name;
            gPrimaryBase = l->base;
            gPrimarySize = l->size;
            if (const auto *lime = findLib("liblime.so"))
            {
                std::vector<unsigned char> bytes;
                if (LoadLibraryBytes(*lime, bytes))
                    gVersion = FindAsciiVersionInBytes(bytes, "Lime ");
            }
            return;
        }
    }

    if (const auto *l = findLib("libdmengine.so"))
    {
        gKind = EngineKind::Defold;
        gPrimaryLibName = l->name;
        gPrimaryBase = l->base;
        gPrimarySize = l->size;
        return;
    }

    if (const auto *l = findLib("libyoyo.so"))
    {
        gKind = EngineKind::GameMaker;
        gPrimaryLibName = l->name;
        gPrimaryBase = l->base;
        gPrimarySize = l->size;
        return;
    }

    if (const auto *machine = findLib("libmachine.so"); machine && machine->isAppLib)
    {
        std::vector<unsigned char> bytes;
        if (LoadLibraryBytes(*machine, bytes))
        {
            const std::string_view image(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            if (image.find("Ethanon") != std::string_view::npos && image.find("GS2DJNI") != std::string_view::npos)
            {
                gKind = EngineKind::Ethanon;
                gPrimaryLibName = machine->name;
                gPrimaryBase = machine->base;
                gPrimarySize = machine->size;
                return;
            }
        }
    }

    if (const auto *l = findLib("libApplication.so"))
    {
        gKind = EngineKind::Ethanon;
        gPrimaryLibName = l->name;
        gPrimaryBase = l->base;
        gPrimarySize = l->size;
        // Try to extract Ethanon version from binary
        std::vector<unsigned char> bytes;
        if (LoadLibraryBytes(*l, bytes) && bytes.size() >= 4)
        {
            // Ethanon embeds "Ethanon" string or version near the start
            gVersion = FindAsciiVersionInBytes(bytes, "Ethanon ");
            if (gVersion.empty())
                gVersion = "Ethanon Engine";
        }
        return;
    }

    if (const auto *l = findLib("libgdx.so"))
    {
        gKind = EngineKind::LibGdx;
        // Prefer game-specific native lib if one exists alongside libgdx.so
        const LibraryInfo *appCustom = nullptr;
        for (const auto &c : gLibraries)
        {
            if (c.isAppLib && c.name != "libc++_shared.so" && !StartsWith(c.name, "libgdx"))
            {
                appCustom = &c;
                break;
            }
        }
        const LibraryInfo *picked = appCustom ? appCustom : l;
        gPrimaryLibName = picked->name;
        gPrimaryBase = picked->base;
        gPrimarySize = picked->size;
        return;
    }

    // Fallback: pick largest app .so (excluding libc++_shared.so if another exists)
    const LibraryInfo *fallback = nullptr;
    for (const auto &l : gLibraries)
    {
        if (!l.isAppLib)
            continue;
        if (l.name == "libc++_shared.so" && fallback)
            continue;
        if (!fallback || (fallback->name == "libc++_shared.so") || l.size > fallback->size)
            fallback = &l;
    }
    if (fallback)
    {
        bool isNativeActivity = false;
        if (void *dlh = dlopen(fallback->name.c_str(), RTLD_NOW | RTLD_NOLOAD))
        {
            if (dlsym(dlh, "ANativeActivity_onCreate") || dlsym(dlh, "android_main"))
                isNativeActivity = true;
            dlclose(dlh);
        }
        if (!isNativeActivity)
        {
            std::vector<unsigned char> bytes;
            if (LoadLibraryBytes(*fallback, bytes) && bytes.size() >= sizeof(Elf64_Ehdr) &&
                std::memcmp(bytes.data(), ELFMAG, SELFMAG) == 0 && bytes[EI_CLASS] == ELFCLASS64)
            {
                Elf64_Ehdr eh{};
                std::memcpy(&eh, bytes.data(), sizeof(eh));
                if (eh.e_shoff && eh.e_shentsize >= sizeof(Elf64_Shdr) &&
                    eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize <= bytes.size())
                {
                    for (uint16_t i = 0; i < eh.e_shnum; ++i)
                    {
                        Elf64_Shdr sh{};
                        std::memcpy(&sh, bytes.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(sh));
                        if (sh.sh_type != SHT_DYNSYM || sh.sh_link >= eh.e_shnum)
                            continue;
                        Elf64_Shdr strSh{};
                        std::memcpy(&strSh, bytes.data() + eh.e_shoff + sh.sh_link * eh.e_shentsize, sizeof(strSh));
                        if (strSh.sh_offset + strSh.sh_size <= bytes.size())
                        {
                            const auto *beg = bytes.data() + strSh.sh_offset;
                            const auto *end = beg + strSh.sh_size;
                            const char *na = "ANativeActivity_onCreate";
                            const char *nb = "android_main";
                            if (std::search(beg, end, na, na + std::strlen(na)) != end ||
                                std::search(beg, end, nb, nb + std::strlen(nb)) != end)
                                isNativeActivity = true;
                        }
                        break;
                    }
                }
            }
        }
        gKind = isNativeActivity ? EngineKind::NativeActivity : EngineKind::GenericNative;
        gPrimaryLibName = fallback->name;
        gPrimaryBase = fallback->base;
        gPrimarySize = fallback->size;
    }
    else if (!gLibraries.empty())
    {
        gKind = EngineKind::GenericNative;
        gPrimaryLibName = gLibraries.front().name;
        gPrimaryBase = gLibraries.front().base;
        gPrimarySize = gLibraries.front().size;
    }
}

void ApplyManualOverridesLocked()
{
    if (gEngineOverride != EngineKind::Unknown)
        gKind = gEngineOverride;
    if (!gPrimaryLibOverride.empty())
    {
        for (const auto &l : gLibraries)
        {
            if (l.name == gPrimaryLibOverride)
            {
                gPrimaryLibName = l.name;
                gPrimaryBase = l.base;
                gPrimarySize = l.size;
                break;
            }
        }
    }
}

jboolean HookedGodotSetup(JNIEnv *env, jclass clazz, jobjectArray cmdline, jobject godotTts)
{
    jobjectArray patchedCmdline = cmdline;
    if (env)
    {
        jsize len = cmdline ? env->GetArrayLength(cmdline) : 0;
        bool hasDriverFlag = false;
        std::string currentArgs;
        for (jsize i = 0; i < len; ++i)
        {
            auto sObj = static_cast<jstring>(env->GetObjectArrayElement(cmdline, i));
            if (!sObj)
                continue;
            const char *chars = env->GetStringUTFChars(sObj, nullptr);
            if (chars)
            {
                if (!currentArgs.empty())
                    currentArgs += " ";
                currentArgs += chars;
                if (std::strcmp(chars, "--rendering-driver") == 0)
                    hasDriverFlag = true;
                env->ReleaseStringUTFChars(sObj, chars);
            }
            env->DeleteLocalRef(sObj);
        }
        STARTUP_LOG("GodotLib_setup intercepted (args=[%s])", currentArgs.c_str());
        if (!hasDriverFlag)
        {
            jclass strCls = env->FindClass("java/lang/String");
            if (strCls)
            {
                jobjectArray nextArr = env->NewObjectArray(len + 2, strCls, nullptr);
                if (nextArr)
                {
                    for (jsize i = 0; i < len; ++i)
                    {
                        jobject elem = env->GetObjectArrayElement(cmdline, i);
                        env->SetObjectArrayElement(nextArr, i, elem);
                        if (elem)
                            env->DeleteLocalRef(elem);
                    }
                    jstring flag = env->NewStringUTF("--rendering-driver");
                    jstring val = env->NewStringUTF("opengl3");
                    if (flag)
                    {
                        env->SetObjectArrayElement(nextArr, len, flag);
                        env->DeleteLocalRef(flag);
                    }
                    if (val)
                    {
                        env->SetObjectArrayElement(nextArr, len + 1, val);
                        env->DeleteLocalRef(val);
                    }
                    patchedCmdline = nextArr;
                    STARTUP_LOG("Injected Godot --rendering-driver opengl3 for MuMu compatibility");
                }
                env->DeleteLocalRef(strCls);
            }
        }
        if (env->ExceptionCheck())
        {
            env->ExceptionDescribe();
            env->ExceptionClear();
            patchedCmdline = cmdline;
        }
    }
    jboolean res = gOrigGodotSetup ? gOrigGodotSetup(env, clazz, patchedCmdline, godotTts) : JNI_FALSE;
    STARTUP_LOG("GodotLib_setup returned %d", static_cast<int>(res));
    return res;
}

bool HookedSwappyInit(void *a, void *b, void *c, void *d, void *e, uint64_t *f)
{
    STARTUP_LOG("SwappyVk_initAndGetRefreshCycleDuration bypassed for MuMu Vulkan stability");
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    (void)e;
    (void)f;
    return false;
}

void OnNativeDobbyTrace(void *address, DobbyRegisterContext *)
{
    std::lock_guard<std::mutex> lock(gTraceMtx);
    auto it = gNativeTraces.find(reinterpret_cast<uintptr_t>(address));
    if (it != gNativeTraces.end() && it->second)
        it->second->hits.fetch_add(1, std::memory_order_relaxed);
}

bool ToggleNativeTrace(const SymbolInfo &sym)
{
    if (!sym.runtimeAddr)
        return false;
    std::lock_guard<std::mutex> lock(gTraceMtx);
    auto it = gNativeTraces.find(sym.runtimeAddr);
    void *target = reinterpret_cast<void *>(sym.runtimeAddr);

    if (it != gNativeTraces.end() && it->second && it->second->active)
    {
        DobbyDestroy(target);
        it->second->active = false;
        return true;
    }

    auto entry = std::make_unique<NativeTraceEntry>();
    entry->addr = sym.runtimeAddr;
    entry->name = sym.demangled;
    entry->active = true;

    if (DobbyInstrument(target, OnNativeDobbyTrace) != 0)
        return false;

    gNativeTraces[sym.runtimeAddr] = std::move(entry);
    return true;
}

bool ApplyNativeBytesPatch(const SymbolInfo &sym, const std::vector<unsigned char> &bytes, const std::string &label)
{
    if (!sym.runtimeAddr || bytes.empty())
        return false;
    std::vector<unsigned char> orig(bytes.size());
    if (!Core::Native::Read(sym.runtimeAddr, orig.data(), orig.size()))
        return false;
    int prot = Core::Native::Protection(sym.runtimeAddr, bytes.size());
    if (!Core::Native::Write(sym.runtimeAddr, bytes, prot))
        return false;
    auto it = gNativePatches.find(sym.runtimeAddr);
    if (it == gNativePatches.end())
        gNativePatches[sym.runtimeAddr] = {sym.runtimeAddr, sym.library, sym.demangled, orig, bytes, prot, label};
    else
    {
        it->second.patched = bytes;
        it->second.label = label;
    }
    return true;
}

bool RestoreNativePatch(uintptr_t addr)
{
    auto it = gNativePatches.find(addr);
    if (it == gNativePatches.end())
        return false;
    if (!Core::Native::Write(it->second.addr, it->second.original, it->second.prot))
        return false;
    gNativePatches.erase(it);
    return true;
}

std::vector<unsigned char> ParseHexString(const std::string &hexText)
{
    std::string clean;
    for (char c : hexText)
    {
        if (std::isxdigit(static_cast<unsigned char>(c)))
            clean.push_back(c);
    }
    std::vector<unsigned char> out;
    if (clean.size() < 2 || (clean.size() % 2) != 0)
        return out;
    for (size_t i = 0; i < clean.size(); i += 2)
        out.push_back(static_cast<unsigned char>(std::strtoul(clean.substr(i, 2).c_str(), nullptr, 16)));
    return out;
}
} // namespace

static int FindLibraryIndexLocked(const std::string &query)
{
    if (query.empty() || gLibraries.empty())
        return -1;
    for (int i = 0; i < static_cast<int>(gLibraries.size()); ++i)
        if (gLibraries[i].name == query)
            return i;
    const std::string qLow = Lower(query);
    for (int i = 0; i < static_cast<int>(gLibraries.size()); ++i)
        if (Lower(gLibraries[i].name) == qLow)
            return i;
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int i = 0; i < static_cast<int>(gLibraries.size()); ++i)
        {
            if (pass == 0 && !gLibraries[i].isAppLib)
                continue;
            if (Lower(gLibraries[i].name).find(qLow) != std::string::npos ||
                Lower(gLibraries[i].path).find(qLow) != std::string::npos)
                return i;
        }
    }
    return -1;
}

void InstallEarlyGodotCompat()
{
    bool expected = false;
    if (!gGodotCompatStarted.compare_exchange_strong(expected, true))
        return;

    const char *envEngine = std::getenv("LIBTOOL_LOADER_ENGINE");
    bool isGodot = envEngine && std::strcmp(envEngine, "godot") == 0;
    if (!isGodot)
    {
        void *h = dlopen("libgodot_android.so", RTLD_NOW | RTLD_NOLOAD);
        if (h)
        {
            dlclose(h);
            isGodot = true;
        }
    }
    if (!isGodot)
        return;

    char nemuProp[PROP_VALUE_MAX]{};
    __system_property_get("ro.nemu", nemuProp);
    const bool isMumu = (nemuProp[0] == '1');
    if (!isMumu)
    {
        STARTUP_LOG("Godot detected on non-MuMu host; Vulkan compat override skipped");
        return;
    }

    std::thread([]() {
        void *handle = nullptr;
        bool usedXdl = false;
        for (int i = 0; i < 5000 && !handle; ++i)
        {
            handle = dlopen("libgodot_android.so", RTLD_NOW | RTLD_NOLOAD);
            if (!handle)
            {
                handle = xdl_open("libgodot_android.so", XDL_DEFAULT);
                if (handle)
                    usedXdl = true;
            }
            if (!handle)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (!handle)
        {
            STARTUP_LOG("Godot compat: libgodot_android.so did not map within 10s");
            return;
        }
        auto resolveSym = [&](const char *name) -> void * {
            if (!usedXdl)
                return dlsym(handle, name);
            void *s = xdl_sym(handle, name, nullptr);
            if (!s)
                s = xdl_dsym(handle, name, nullptr);
            return s;
        };
        STARTUP_LOG("Godot compat: resolved libgodot_android.so (%s) handle=%p",
                    usedXdl ? "xdl" : "dlopen", handle);
        void *setupSym = resolveSym("Java_org_godotengine_godot_GodotLib_setup");
        if (setupSym)
        {
            void *orig = nullptr;
            int rc = DobbyHook(setupSym, reinterpret_cast<void *>(HookedGodotSetup), &orig);
            gOrigGodotSetup = reinterpret_cast<GodotSetupFn>(orig);
            STARTUP_LOG("GodotLib_setup hook rc=%d sym=%p orig=%p", rc, setupSym, orig);
        }
        else
        {
            STARTUP_LOG("GodotLib_setup symbol missing in libgodot_android.so");
        }
        void *swappySym = resolveSym("SwappyVk_initAndGetRefreshCycleDuration");
        if (swappySym)
        {
            void *orig = nullptr;
            int rc = DobbyHook(swappySym, reinterpret_cast<void *>(HookedSwappyInit), &orig);
            gOrigSwappyInit = reinterpret_cast<SwappyInitFn>(orig);
            STARTUP_LOG("SwappyVk_init hook rc=%d sym=%p", rc, swappySym);
        }
        if (usedXdl)
            xdl_close(handle);
        else
            dlclose(handle);
    }).detach();
}

static bool EnsureLibraryBaseResolved(const std::string &libName)
{
    LibraryInfo targetLib;
    {
        std::lock_guard<std::mutex> lock(gMtx);
        int idx = FindLibraryIndexLocked(libName);
        if (idx < 0 || gLibraries[idx].base != 0)
            return false;
        targetLib = gLibraries[idx];
    }
    std::vector<unsigned char> elfBytes;
    if (!LoadLibraryBytes(targetLib, elfBytes))
        return false;
    auto probes = ExtractProbeExportsFromElfBytes(elfBytes);
    uintptr_t foundBase = ProbeRuntimeBaseViaDlopen(
        targetLib.name, targetLib.path, targetLib.apkPath, targetLib.apkEntry, probes);
    if (foundBase == 0)
        foundBase = FindLoadedElfBaseInMemory(elfBytes, true);
    if (foundBase == 0)
        return false;
    size_t foundSize = (targetLib.size == 0) ? ElfLoadSpanFromBytes(elfBytes) : targetLib.size;

    std::lock_guard<std::mutex> lock(gMtx);
    for (auto &l : gLibraries)
    {
        if (l.name == targetLib.name)
        {
            l.base = foundBase;
            if (l.size == 0 && foundSize != 0)
                l.size = foundSize;
            break;
        }
    }
    if (gPrimaryLibName == targetLib.name)
    {
        gPrimaryBase = foundBase;
        if (gPrimarySize == 0 && foundSize != 0)
            gPrimarySize = foundSize;
    }
    gSymbolCache.erase(targetLib.name);
    gSelectionGen.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool Initialize()
{
    std::string primaryToResolve;
    {
        std::lock_guard<std::mutex> lock(gMtx);
        if (gPackageName.empty())
            gPackageName = ReadProcCmdline();
        CollectLibrariesLocked();
        ClassifyEngineLocked();
        ApplyManualOverridesLocked();
        // Handle LIBTOOL_LOADER_ENGINE env override for Ethanon
        const char *envEngine = std::getenv("LIBTOOL_LOADER_ENGINE");
        if (gKind != EngineKind::Ethanon && envEngine && std::strcmp(envEngine, "ethanon") == 0)
        {
            gKind = EngineKind::Ethanon;
            gPrimaryLibName = "libApplication.so";
            gPrimaryBase = 0;
            gPrimarySize = 0;
            for (const auto &l : gLibraries)
            {
                if (l.name == "libApplication.so")
                {
                    gPrimaryBase = l.base;
                    gPrimarySize = l.size;
                    break;
                }
            }
            std::vector<unsigned char> bytes;
            if (!gPrimaryLibName.empty())
            {
                for (const auto &l : gLibraries)
                {
                    if (l.name == "libApplication.so")
                    {
                        if (LoadLibraryBytes(l, bytes) && bytes.size() >= 4)
                        {
                            gVersion = FindAsciiVersionInBytes(bytes, "Ethanon ");
                            if (gVersion.empty())
                                gVersion = "Ethanon Engine";
                        }
                        break;
                    }
                }
            }
        }
        gInitialized = true;
        if (gPrimaryBase == 0 && !gPrimaryLibName.empty())
            primaryToResolve = gPrimaryLibName;
    }
    if (!primaryToResolve.empty())
        EnsureLibraryBaseResolved(primaryToResolve);

    STARTUP_LOG("NativeEngine initialized: kind=%s version=%s primary=%s base=0x%llx size=%zu libs=%zu assets=%zu",
                EngineName(), gVersion.c_str(), gPrimaryLibName.c_str(),
                static_cast<unsigned long long>(gPrimaryBase), gPrimarySize,
                gLibraries.size(), gAssets.size());
    return true;
}

void Refresh()
{
    std::string primaryToResolve;
    {
        std::lock_guard<std::mutex> lock(gMtx);
        gSymbolCache.clear();
        CollectLibrariesLocked();
        ClassifyEngineLocked();
        ApplyManualOverridesLocked();
        gSelectionGen.fetch_add(1, std::memory_order_relaxed);
        if (gPrimaryBase == 0 && !gPrimaryLibName.empty())
            primaryToResolve = gPrimaryLibName;
    }
    if (!primaryToResolve.empty())
        EnsureLibraryBaseResolved(primaryToResolve);
}

uint64_t SelectionGeneration()
{
    return gSelectionGen.load(std::memory_order_relaxed);
}

EngineKind Kind() { return gKind; }
const char *ElfMachineName(uint16_t machine)
{
    switch (machine)
    {
    case EM_AARCH64: return "arm64";
    case EM_ARM: return "arm";
    case EM_X86_64: return "x86_64";
    case EM_386: return "x86";
    default: return "unknown";
    }
}
void SetEngineOverride(EngineKind kind)
{
    std::lock_guard<std::mutex> lock(gMtx);
    gEngineOverride = kind;
    ClassifyEngineLocked();
    ApplyManualOverridesLocked();
    gSelectionGen.fetch_add(1, std::memory_order_relaxed);
}
bool SetEngineOverrideByName(const std::string &engineName, std::string *outResolvedEngine)
{
    std::string k = Lower(engineName);
    EngineKind target = EngineKind::Unknown;
    bool matched = true;
    if (k.empty() || k == "auto" || k == "unknown")
        target = EngineKind::Unknown;
    else if (k == "unity" || k == "il2cpp" || k == "unity_il2cpp" || k == "unity il2cpp")
        target = EngineKind::UnityIL2CPP;
    else if (k == "godot" || k == "godot engine")
        target = EngineKind::Godot;
    else if (k == "cocos" || k == "cocos2dx" || k == "cocos2d-x")
        target = EngineKind::Cocos2dx;
    else if (k == "unreal" || k == "ue4" || k == "ue5" || k == "unreal engine")
        target = EngineKind::Unreal;
    else if (k == "mono" || k == "unity mono")
        target = EngineKind::Mono;
    else if (k == "haxe" || k == "lime" || k == "haxe_lime" || k == "haxe / lime")
        target = EngineKind::HaxeLime;
    else if (k == "libgdx" || k == "gdx")
        target = EngineKind::LibGdx;
    else if (k == "defold")
        target = EngineKind::Defold;
    else if (k == "gamemaker" || k == "yoyo")
        target = EngineKind::GameMaker;
    else if (k == "ethanon" || k == "ethanon engine")
        target = EngineKind::Ethanon;
    else if (k == "native_activity" || k == "nativeactivity" || k == "native c++")
        target = EngineKind::NativeActivity;
    else if (k == "generic" || k == "native" || k == "generic_native" || k == "native elf")
        target = EngineKind::GenericNative;
    else
        matched = false;

    if (!matched)
        return false;
    SetEngineOverride(target);
    if (outResolvedEngine)
        *outResolvedEngine = EngineName();
    return true;
}
EngineKind EngineOverride()
{
    std::lock_guard<std::mutex> lock(gMtx);
    return gEngineOverride;
}
bool SelectPrimaryLibrary(const std::string &libName, bool refreshFirst, std::string *outResolvedName)
{
    if (refreshFirst || !gInitialized)
        Refresh();

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        bool needRefresh = false;
        std::string selectedName;
        bool needBaseResolve = false;
        {
            std::lock_guard<std::mutex> lock(gMtx);
            if (libName.empty())
            {
                gPrimaryLibOverride.clear();
                ClassifyEngineLocked();
                ApplyManualOverridesLocked();
                gSelectionGen.fetch_add(1, std::memory_order_relaxed);
                selectedName = gPrimaryLibName;
                needBaseResolve = (gPrimaryBase == 0 && !gPrimaryLibName.empty());
            }
            else
            {
                int idx = FindLibraryIndexLocked(libName);
                if (idx >= 0)
                {
                    gPrimaryLibOverride = gLibraries[idx].name;
                    ClassifyEngineLocked();
                    ApplyManualOverridesLocked();
                    gSelectionGen.fetch_add(1, std::memory_order_relaxed);
                    selectedName = gPrimaryLibName;
                    needBaseResolve = (gPrimaryBase == 0 && !gPrimaryLibName.empty());
                }
                else
                {
                    needRefresh = (!refreshFirst && attempt == 0);
                }
            }
        }
        if (!selectedName.empty())
        {
            if (needBaseResolve)
                EnsureLibraryBaseResolved(selectedName);
            if (outResolvedName)
                *outResolvedName = selectedName;
            return true;
        }
        if (!needRefresh)
            break;
        Refresh();
    }
    return false;
}
void SetPrimaryLibrary(const std::string &libName)
{
    SelectPrimaryLibrary(libName, false, nullptr);
}
bool IsIl2cpp()
{
    if (gEngineOverride != EngineKind::Unknown)
        return gEngineOverride == EngineKind::UnityIL2CPP && Il2cpp::IsDumperReady();
    return gKind == EngineKind::UnityIL2CPP || Il2cpp::IsDumperReady();
}

const char *EngineNameForKind(EngineKind k)
{
    switch (k)
    {
    case EngineKind::UnityIL2CPP: return "Unity IL2CPP";
    case EngineKind::Godot: return "Godot Engine";
    case EngineKind::Cocos2dx: return "Cocos2d-x";
    case EngineKind::Unreal: return "Unreal Engine";
    case EngineKind::Mono: return "Unity Mono";
    case EngineKind::HaxeLime: return "Haxe / Lime";
    case EngineKind::LibGdx: return "LibGDX";
    case EngineKind::Defold: return "Defold";
    case EngineKind::GameMaker: return "GameMaker";
    case EngineKind::Ethanon: return "Ethanon Engine";
    case EngineKind::NativeActivity: return "Native C++ (NativeActivity)";
    case EngineKind::GenericNative: return "Native ELF";
    case EngineKind::Unknown:
    default: return "Auto (Detected)";
    }
}

const char *EngineName()
{
    if (gKind == EngineKind::Unknown)
        return "Unknown";
    return EngineNameForKind(gKind);
}

const char *EngineShortName()
{
    switch (gKind)
    {
    case EngineKind::UnityIL2CPP: return "IL2CPP";
    case EngineKind::Godot: return "Godot";
    case EngineKind::Cocos2dx: return "Cocos2d-x";
    case EngineKind::Unreal: return "Unreal";
    case EngineKind::Mono: return "Mono";
    case EngineKind::HaxeLime: return "Haxe/Lime";
    case EngineKind::LibGdx: return "LibGDX";
    case EngineKind::Defold: return "Defold";
    case EngineKind::GameMaker: return "GameMaker";
    case EngineKind::Ethanon: return "Ethanon";
    case EngineKind::NativeActivity: return "NativeC++";
    case EngineKind::GenericNative: return "Native";
    case EngineKind::Unknown:
    default: return "Native";
    }
}

const char *WorkspaceLabel()
{
    switch (gKind)
    {
    case EngineKind::UnityIL2CPP: return "Unity workspace";
    case EngineKind::Godot: return "Godot workspace";
    case EngineKind::Cocos2dx: return "Cocos2d-x workspace";
    case EngineKind::Unreal: return "Unreal workspace";
    case EngineKind::Mono: return "Mono workspace";
    case EngineKind::HaxeLime: return "Haxe / Lime workspace";
    case EngineKind::LibGdx: return "LibGDX workspace";
    case EngineKind::Defold: return "Defold workspace";
    case EngineKind::GameMaker: return "GameMaker workspace";
    case EngineKind::Ethanon: return "Ethanon workspace";
    case EngineKind::NativeActivity: return "Native C++ workspace";
    case EngineKind::GenericNative:
    case EngineKind::Unknown:
    default: return "Native workspace";
    }
}

const std::string &EngineVersion() { return gVersion; }
const std::string &PrimaryLibName() { return gPrimaryLibName; }
uintptr_t PrimaryLibBase() { return gPrimaryBase; }
size_t PrimaryLibSize() { return gPrimarySize; }

std::string DefaultModuleName()
{
    if (!gPrimaryLibName.empty())
        return gPrimaryLibName;
    return "libil2cpp.so";
}

std::string PackageName()
{
    if (!gPackageName.empty())
        return gPackageName;
    gPackageName = ReadProcCmdline();
    return gPackageName;
}

std::string AppDataDir()
{
    std::string pkg = PackageName();
    return pkg.empty() ? std::string("/data/local/tmp") : ("/data/user/0/" + pkg + "/files");
}

std::vector<LibraryInfo> EnumerateLibraries(bool refresh)
{
    if (refresh || !gInitialized)
        Refresh();
    std::lock_guard<std::mutex> lock(gMtx);
    return gLibraries;
}

std::vector<SymbolInfo> LoadSymbolsForLibrary(const std::string &libName, bool forceReload)
{
    if (!gInitialized)
        Initialize();
    LibraryInfo targetLib;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        bool needRefresh = false;
        {
            std::lock_guard<std::mutex> lock(gMtx);
            int idx = FindLibraryIndexLocked(libName);
            if (idx >= 0)
            {
                targetLib = gLibraries[idx];
                if (!forceReload && targetLib.base != 0)
                {
                    auto cit2 = gSymbolCache.find(targetLib.name);
                    if (cit2 != gSymbolCache.end())
                        return cit2->second;
                }
                break;
            }
            needRefresh = (attempt == 0);
        }
        if (!needRefresh)
            break;
        Refresh();
    }
    std::vector<SymbolInfo> syms;
    if (targetLib.name.empty())
        return syms;
    if (targetLib.base == 0 && EnsureLibraryBaseResolved(targetLib.name))
    {
        std::lock_guard<std::mutex> lock(gMtx);
        int idx = FindLibraryIndexLocked(targetLib.name);
        if (idx >= 0)
            targetLib = gLibraries[idx];
    }
    if (!forceReload)
    {
        std::lock_guard<std::mutex> lock(gMtx);
        auto cit = gSymbolCache.find(targetLib.name);
        if (cit != gSymbolCache.end() && (targetLib.base == 0 || !cit->second.empty() && cit->second.front().runtimeAddr != 0))
            return cit->second;
    }
    std::vector<unsigned char> elfBytes;
    if (LoadLibraryBytes(targetLib, elfBytes))
        ParseElfSymbolsFromBytes(elfBytes, targetLib, syms);

    std::lock_guard<std::mutex> lock(gMtx);
    gSymbolCache[targetLib.name] = syms;
    return syms;
}

std::vector<AssetEntry> ListEngineAssets(const std::string &kindFilter, size_t maxEntries)
{
    if (!gInitialized)
        Initialize();
    std::lock_guard<std::mutex> lock(gMtx);
    std::vector<AssetEntry> out;
    for (const auto &a : gAssets)
    {
        if (!kindFilter.empty() && a.kind != kindFilter)
            continue;
        out.push_back(a);
        if (out.size() >= maxEntries)
            break;
    }
    return out;
}

bool ReadApkEntryBytes(const std::string &entryPath, std::vector<unsigned char> &outBytes, size_t maxBytes)
{
    std::string apk;
    ZipRecord target{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(gMtx);
        apk = gPrimaryApkPath;
        for (const auto &a : gAssets)
        {
            if (a.path == entryPath)
            {
                target.name = a.path;
                target.method = a.method;
                target.compSize = a.compressedSize;
                target.uncompSize = a.uncompressedSize;
                target.localHeaderOffset = a.localHeaderOffset;
                found = true;
                break;
            }
        }
    }
    if (apk.empty() || !found)
        return false;
    return ExtractZipRecord(apk, target, outBytes, maxBytes);
}

bool DumpEngine(const std::string &outDir, const std::string &libName, bool alsoJson, bool includeAssets,
                std::function<void(const DumpProgress &)> progressCb,
                std::string *outHeaderPath, std::string *outJsonPath)
{
    if (!gInitialized)
        Initialize();

    std::string targetName = libName.empty() ? DefaultModuleName() : libName;
    auto libs = EnumerateLibraries(false);
    LibraryInfo chosen{};
    for (const auto &l : libs)
    {
        if (l.name == targetName)
        {
            chosen = l;
            break;
        }
    }
    if (chosen.name.empty() && !libs.empty())
        chosen = libs.front();

    auto report = [&](const std::string &stage, const std::string &item, int cur, int tot, float frac) {
        if (progressCb)
            progressCb({stage, item, cur, tot, frac});
    };

    report("Parsing ELF symbols", chosen.name, 0, 1, 0.1f);
    auto syms = LoadSymbolsForLibrary(chosen.name, false);
    auto assets = includeAssets ? ListEngineAssets("", 16384) : std::vector<AssetEntry>{};

    std::string pkg = PackageName();
    if (pkg.empty())
        pkg = "app";
    std::string engineSlug = Lower(EngineShortName());
    for (char &c : engineSlug)
        if (!std::isalnum(static_cast<unsigned char>(c)))
            c = '_';
    std::string archSuffix = (sizeof(void *) == 8) ? "_64bit" : "_32bit";
    std::string headerPath = outDir + "/" + pkg + "_" + engineSlug + archSuffix + ".h";
    std::string jsonPath = outDir + "/" + pkg + "_" + engineSlug + archSuffix + ".json";
    if (outHeaderPath)
        *outHeaderPath = headerPath;
    if (outJsonPath)
        *outJsonPath = jsonPath;

    std::ofstream hdr(headerPath, std::ios::trunc);
    if (!hdr.is_open())
        return false;

    hdr << "// Generated by LibTool AI Multi-Engine Dumper\n";
    hdr << "// Package: " << pkg << "\n";
    hdr << "// Engine: " << EngineName();
    if (!gVersion.empty())
        hdr << " (" << gVersion << ")";
    hdr << "\n";
    hdr << "// Library: " << chosen.name << "  Base: " << HexAddr(chosen.base)
        << "  Size: 0x" << std::hex << chosen.size << std::dec << "\n";
    hdr << "// Symbols: " << syms.size() << "  Engine Assets: " << assets.size() << "\n\n";

    std::map<std::string, std::vector<const SymbolInfo *>> grouped;
    for (const auto &s : syms)
        grouped[s.className].push_back(&s);

    int totalGroups = static_cast<int>(grouped.size());
    int idx = 0;
    for (const auto &kv : grouped)
    {
        ++idx;
        if (idx % 32 == 0 || idx == totalGroups)
            report("Writing header dump", kv.first, idx, totalGroups,
                   0.2f + 0.5f * (static_cast<float>(idx) / std::max(1, totalGroups)));
        hdr << "// Namespace / Class: " << kv.first << "\n";
        hdr << "class " << kv.first << " {\n";
        for (const auto *s : kv.second)
        {
            hdr << "    // RVA: " << HexAddr(s->rva) << "  VA: " << HexAddr(s->runtimeAddr)
                << "  Size: 0x" << std::hex << s->size << std::dec
                << (s->isExport ? "  [export]" : "  [symtab]") << "\n";
            hdr << "    " << s->demangled << "; // raw: " << s->rawName << "\n";
        }
        hdr << "};\n\n";
    }

    if (!assets.empty())
    {
        hdr << "// ==========================================================================\n";
        hdr << "// APK Engine Assets (" << assets.size() << " entries)\n";
        hdr << "// ==========================================================================\n";
        for (const auto &a : assets)
        {
            hdr << "// [" << a.kind << "] " << a.path << " (" << a.uncompressedSize << " bytes)\n";
        }
    }
    hdr.close();

    if (alsoJson)
    {
        report("Writing JSON metadata", chosen.name, 0, 1, 0.8f);
        nlohmann::json root;
        root["package"] = pkg;
        root["engine"] = EngineName();
        root["engineShort"] = EngineShortName();
        root["engineVersion"] = gVersion;
        root["primaryLibrary"] = chosen.name;
        root["baseAddress"] = HexAddr(chosen.base);
        root["size"] = chosen.size;
        root["symbolCount"] = syms.size();
        root["assetCount"] = assets.size();

        nlohmann::json libsJson = nlohmann::json::array();
        for (const auto &l : libs)
        {
            if (!l.isAppLib)
                continue;
            libsJson.push_back({{"name", l.name},
                                {"base", HexAddr(l.base)},
                                {"size", l.size},
                                {"path", l.path}});
        }
        root["appLibraries"] = libsJson;

        nlohmann::json classesJson = nlohmann::json::object();
        for (const auto &kv : grouped)
        {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto *s : kv.second)
            {
                arr.push_back({{"raw", s->rawName},
                               {"demangled", s->demangled},
                               {"method", s->methodName},
                               {"rva", HexAddr(s->rva)},
                               {"va", HexAddr(s->runtimeAddr)},
                               {"size", s->size},
                               {"isFunction", s->isFunction},
                               {"isExport", s->isExport}});
            }
            classesJson[kv.first] = std::move(arr);
        }
        root["classes"] = std::move(classesJson);

        if (!assets.empty())
        {
            nlohmann::json assetsJson = nlohmann::json::array();
            for (const auto &a : assets)
            {
                assetsJson.push_back({{"path", a.path},
                                      {"kind", a.kind},
                                      {"size", a.uncompressedSize}});
            }
            root["assets"] = std::move(assetsJson);
        }

        std::ofstream jf(jsonPath, std::ios::trunc);
        if (!jf.is_open())
            return false;
        jf << root.dump(2);
        jf.close();
    }

    report("Complete", chosen.name, 1, 1, 1.0f);
    return true;
}

static int DrawSearchableLibraryPicker(const char *label, const char *filterId, const char *comboId,
                                       const std::vector<LibraryInfo> &libs, std::string &selectedName,
                                       ImGuiTextFilter &filter, bool &appOnly, uint64_t &seenGen)
{
    uint64_t curGen = SelectionGeneration();
    if (seenGen != curGen)
    {
        seenGen = curGen;
        if (!gPrimaryLibName.empty())
            selectedName = gPrimaryLibName;
    }

    auto findByName = [&](const std::string &n) -> int {
        if (n.empty())
            return -1;
        for (int i = 0; i < static_cast<int>(libs.size()); ++i)
            if (libs[i].name == n)
                return i;
        return -1;
    };

    int curIdx = findByName(selectedName);
    if (curIdx < 0 && !gPrimaryLibName.empty())
        curIdx = findByName(gPrimaryLibName);
    if (curIdx < 0 && !libs.empty())
        curIdx = 0;
    if (curIdx >= 0)
        selectedName = libs[curIdx].name;

    ImGui::TextColored(WorkspaceUI::Colors().dim, "%s", label);
    ImGui::SameLine();
    bool filterChanged = Keyboard::FilterDraw(filter, filterId, ImGui::GetFontSize() * 11.5f, "Search lib...");
    ImGui::SameLine();
    std::string appChk = std::string("App only##") + filterId;
    bool appChanged = ImGui::Checkbox(appChk.c_str(), &appOnly);

    std::vector<int> visible;
    visible.reserve(libs.size());
    for (int i = 0; i < static_cast<int>(libs.size()); ++i)
    {
        if (appOnly && !libs[i].isAppLib)
            continue;
        if (filter.IsActive() &&
            !filter.PassFilter(libs[i].name.c_str()) &&
            !filter.PassFilter(libs[i].path.c_str()))
            continue;
        visible.push_back(i);
    }

    if ((filterChanged || appChanged) && !visible.empty())
    {
        if (std::find(visible.begin(), visible.end(), curIdx) == visible.end())
        {
            curIdx = visible.front();
            selectedName = libs[curIdx].name;
        }
    }

    std::string preview = "None";
    if (curIdx >= 0 && curIdx < static_cast<int>(libs.size()))
    {
        preview = libs[curIdx].name + (libs[curIdx].isAppLib ? " [app]" : "") +
                  " (" + HexAddr(libs[curIdx].base) + ")";
    }

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.5f);
    if (ImGui::BeginCombo(comboId, preview.c_str()))
    {
        if (visible.empty())
        {
            ImGui::TextDisabled("No libraries match filter");
        }
        else
        {
            for (int idx : visible)
            {
                std::string row = libs[idx].name + (libs[idx].isAppLib ? " [app]" : "") +
                                  " (" + HexAddr(libs[idx].base) + ")";
                bool sel = (idx == curIdx);
                if (ImGui::Selectable(row.c_str(), sel))
                {
                    curIdx = idx;
                    selectedName = libs[idx].name;
                }
                if (sel)
                    ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextColored(WorkspaceUI::Colors().dim, "(%zu/%zu)", visible.size(), libs.size());
    return curIdx;
}

void DrawToolsTab()
{
    if (!gInitialized)
        Initialize();

    auto libs = EnumerateLibraries(false);
    static std::string selectedLibName;
    static ImGuiTextFilter pickerFilter;
    static bool pickerAppOnly = false;
    static uint64_t pickerSeenGen = 0;

    // Header bar
    WorkspaceUI::BeginCard("NativeEngineBanner", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
    WorkspaceUI::StatusChip(EngineName(), WorkspaceUI::ChipTone::Ok);
    if (!gVersion.empty())
    {
        ImGui::SameLine(0, 6.f);
        WorkspaceUI::StatusChip(gVersion.c_str(), WorkspaceUI::ChipTone::Neutral);
    }
    ImGui::SameLine(0, 8.f);
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Primary: %s (%s)",
                       gPrimaryLibName.empty() ? "none" : gPrimaryLibName.c_str(),
                       HexAddr(gPrimaryBase).c_str());
    ImGui::SameLine(0, 10.f);
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Engine:");
    ImGui::SameLine(0, 4.f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.f);
    static const EngineKind kEngineChoices[] = {
        EngineKind::Unknown,        EngineKind::UnityIL2CPP, EngineKind::Godot,
        EngineKind::Cocos2dx,       EngineKind::Unreal,      EngineKind::Mono,
        EngineKind::HaxeLime,       EngineKind::LibGdx,      EngineKind::Defold,
        EngineKind::GameMaker,      EngineKind::Ethanon,     EngineKind::NativeActivity,
        EngineKind::GenericNative,
    };
    const EngineKind curOverride = EngineOverride();
    if (ImGui::BeginCombo("##EngineModeSwitch", EngineNameForKind(curOverride)))
    {
        for (EngineKind k : kEngineChoices)
        {
            bool sel = (curOverride == k);
            if (ImGui::Selectable(EngineNameForKind(k), sel))
                SetEngineOverride(k);
            if (sel)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, 8.f);
    if (ImGui::SmallButton("Refresh"))
    {
        Refresh();
        libs = EnumerateLibraries(false);
        selectedLibName = gPrimaryLibName;
    }
    WorkspaceUI::EndCard();
    ImGui::Spacing();

    if (ImGui::BeginTabBar("NativeToolsSubTabs", ImGuiTabBarFlags_FittingPolicyScroll))
    {
        if (Kind() == EngineKind::Unreal && ImGui::BeginTabItem("Unreal Inspector"))
        {
            Core::Unreal::DrawUnrealTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Symbols & Patcher"))
        {
            int selectedLibIdx = DrawSearchableLibraryPicker(
                "Library", "##NativeLibSearch", "##NativeLibPick",
                libs, selectedLibName, pickerFilter, pickerAppOnly, pickerSeenGen);
            if (selectedLibIdx >= 0 && libs[selectedLibIdx].name != gPrimaryLibName)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Set Primary"))
                {
                    SetPrimaryLibrary(libs[selectedLibIdx].name);
                    Tool::AddNotification("Engine", ("Primary library: " + libs[selectedLibIdx].name).c_str(), true, 2.5f);
                }
            }

            static ImGuiTextFilter symFilter;
            static bool funcsOnly = true;
            static int selectedSymIdx = -1;
            static std::string lastLoadedLib;
            static std::vector<SymbolInfo> curSyms;
            static std::string disasmCacheAddr;
            static std::vector<std::string> disasmLines;
            static char customHexBuf[128] = "20 00 80 D2 C0 03 5F D6";

            if (selectedLibIdx >= 0 && lastLoadedLib != libs[selectedLibIdx].name)
            {
                lastLoadedLib = libs[selectedLibIdx].name;
                curSyms = LoadSymbolsForLibrary(lastLoadedLib, false);
                selectedSymIdx = -1;
                disasmCacheAddr.clear();
                disasmLines.clear();
            }

            Keyboard::FilterDraw(symFilter, "Search symbols", ImGui::GetFontSize() * 14.f, "Class / method / JNI...");
            ImGui::SameLine();
            ImGui::Checkbox("Functions only", &funcsOnly);

            std::vector<int> filtered;
            filtered.reserve(curSyms.size());
            for (int i = 0; i < static_cast<int>(curSyms.size()); ++i)
            {
                if (funcsOnly && !curSyms[i].isFunction)
                    continue;
                if (symFilter.IsActive() &&
                    !symFilter.PassFilter(curSyms[i].demangled.c_str()) &&
                    !symFilter.PassFilter(curSyms[i].rawName.c_str()))
                    continue;
                filtered.push_back(i);
            }
            ImGui::TextColored(WorkspaceUI::Colors().dim, "Showing %zu of %zu symbols in %s",
                               filtered.size(), curSyms.size(), lastLoadedLib.c_str());

            bool split = WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
            if (split && ImGui::BeginTable("NativeSymSplit", 2, ImGuiTableFlags_Resizable))
            {
                ImGui::TableSetupColumn("List", ImGuiTableColumnFlags_WidthStretch, 0.52f);
                ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, 0.48f);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
            }

            ImGui::BeginChild("NativeSymList", {0, split ? -1.f : ImGui::GetContentRegionAvail().y * 0.48f},
                              ImGuiChildFlags_Border);
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(filtered.size()));
            while (clipper.Step())
            {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
                {
                    int idx = filtered[row];
                    const auto &s = curSyms[idx];
                    char label[256]{};
                    snprintf(label, sizeof(label), "[+%s] %s##sym%d",
                             HexAddr(s.rva).c_str(), s.demangled.c_str(), idx);
                    bool sel = (selectedSymIdx == idx);
                    if (ImGui::Selectable(label, sel))
                    {
                        selectedSymIdx = idx;
                        disasmCacheAddr.clear();
                    }
                }
            }
            ImGui::EndChild();

            if (split)
                ImGui::TableNextColumn();

            ImGui::BeginChild("NativeSymDetail", {0, -1.f}, ImGuiChildFlags_Border);
            if (selectedSymIdx >= 0 && selectedSymIdx < static_cast<int>(curSyms.size()))
            {
                const auto &s = curSyms[selectedSymIdx];
                ImGui::TextWrapped("%s", s.demangled.c_str());
                ImGui::TextColored(WorkspaceUI::Colors().dim, "Raw: %s", s.rawName.c_str());
                ImGui::Text("Class: %s  |  RVA: %s  |  VA: %s",
                            s.className.c_str(), HexAddr(s.rva).c_str(), HexAddr(s.runtimeAddr).c_str());

                // Quick ARM64 patch buttons & Trace
                if (s.runtimeAddr && s.isFunction)
                {
                    if (ImGui::SmallButton("Patch: Ret 1 (True)"))
                    {
                        bool ok = ApplyNativeBytesPatch(s, {0x20, 0x00, 0x80, 0x52, 0xC0, 0x03, 0x5F, 0xD6}, "Ret 1");
                        Tool::AddNotification("Native Patch", ok ? "Patched MOV W0,#1; RET" : "Patch failed", ok, 3.f);
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Patch: Ret 0 (False)"))
                    {
                        bool ok = ApplyNativeBytesPatch(s, {0x00, 0x00, 0x80, 0x52, 0xC0, 0x03, 0x5F, 0xD6}, "Ret 0");
                        Tool::AddNotification("Native Patch", ok ? "Patched MOV W0,#0; RET" : "Patch failed", ok, 3.f);
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Patch: NOP+RET"))
                    {
                        bool ok = ApplyNativeBytesPatch(s, {0xC0, 0x03, 0x5F, 0xD6}, "RET");
                        Tool::AddNotification("Native Patch", ok ? "Patched RET" : "Patch failed", ok, 3.f);
                    }
                    if (gNativePatches.count(s.runtimeAddr))
                    {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Restore"))
                        {
                            bool ok = RestoreNativePatch(s.runtimeAddr);
                            Tool::AddNotification("Native Patch", ok ? "Restored original bytes" : "Restore failed", ok, 3.f);
                        }
                    }

                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
                    Keyboard::InputText("##CustomHexPatch", customHexBuf, sizeof(customHexBuf));
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Apply Hex"))
                    {
                        auto bytes = ParseHexString(customHexBuf);
                        bool ok = !bytes.empty() && ApplyNativeBytesPatch(s, bytes, "Custom Hex");
                        Tool::AddNotification("Native Patch", ok ? "Applied custom bytes" : "Invalid hex or write failed", ok, 3.f);
                    }

                    bool traceActive = false;
                    uint64_t traceHits = 0;
                    {
                        std::lock_guard<std::mutex> tl(gTraceMtx);
                        auto tit = gNativeTraces.find(s.runtimeAddr);
                        if (tit != gNativeTraces.end() && tit->second)
                        {
                            traceActive = tit->second->active;
                            traceHits = tit->second->hits.load(std::memory_order_relaxed);
                        }
                    }
                    if (ImGui::SmallButton(traceActive ? "Stop Trace" : "Trace Calls"))
                        ToggleNativeTrace(s);
                    ImGui::SameLine();
                    ImGui::Text("Hits: %llu", static_cast<unsigned long long>(traceHits));

                    // Capstone ARM64 disassembly preview
                    std::string vaHex = HexAddr(s.runtimeAddr);
                    if (disasmCacheAddr != vaHex)
                    {
                        disasmCacheAddr = vaHex;
                        disasmLines.clear();
                        std::vector<unsigned char> code(128);
                        if (Core::Native::Read(s.runtimeAddr, code.data(), code.size()))
                        {
                            csh handle = 0;
                            if (cs_open(CS_ARCH_ARM64, CS_MODE_ARM, &handle) == CS_ERR_OK)
                            {
                                cs_insn *insns = nullptr;
                                size_t n = cs_disasm(handle, code.data(), code.size(), s.runtimeAddr, 24, &insns);
                                for (size_t i = 0; i < n; ++i)
                                {
                                    char row[160]{};
                                    snprintf(row, sizeof(row), "0x%llx:  %-8s %s",
                                             static_cast<unsigned long long>(insns[i].address),
                                             insns[i].mnemonic, insns[i].op_str);
                                    disasmLines.emplace_back(row);
                                    if (std::strcmp(insns[i].mnemonic, "ret") == 0)
                                        break;
                                }
                                cs_free(insns, n);
                                cs_close(&handle);
                            }
                        }
                    }
                    ImGui::Separator();
                    for (const auto &line : disasmLines)
                        ImGui::TextUnformatted(line.c_str());
                }
                else if (!s.runtimeAddr)
                {
                    ImGui::TextColored(WorkspaceUI::Colors().warn,
                                       "Runtime base unavailable; patch/trace disabled for this library.");
                }
            }
            else
            {
                ImGui::TextColored(WorkspaceUI::Colors().dim, "Select a symbol to disassemble, patch, or trace.");
            }
            ImGui::EndChild();

            if (split)
                ImGui::EndTable();

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Engine Assets"))
        {
            static ImGuiTextFilter assetFilter;
            static int kindIdx = 0;
            const char *kinds[] = {"All", "gdscript", "scene", "shader", "resource", "lua", "js", "config"};
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
            ImGui::Combo("Type", &kindIdx, kinds, IM_ARRAYSIZE(kinds));
            ImGui::SameLine();
            Keyboard::FilterDraw(assetFilter, "Filter assets", ImGui::GetFontSize() * 16.f, "scripts / scenes...");

            auto assets = ListEngineAssets(kindIdx == 0 ? "" : kinds[kindIdx]);
            static int selectedAssetIdx = -1;
            static std::string previewText;
            static std::string previewPath;

            std::vector<int> filteredAssets;
            for (int i = 0; i < static_cast<int>(assets.size()); ++i)
            {
                if (assetFilter.IsActive() && !assetFilter.PassFilter(assets[i].path.c_str()))
                    continue;
                filteredAssets.push_back(i);
            }
            ImGui::TextColored(WorkspaceUI::Colors().dim, "%zu assets matching", filteredAssets.size());

            ImGui::BeginChild("NativeAssetList", {0, ImGui::GetContentRegionAvail().y * 0.55f}, ImGuiChildFlags_Border);
            ImGuiListClipper aClip;
            aClip.Begin(static_cast<int>(filteredAssets.size()));
            while (aClip.Step())
            {
                for (int r = aClip.DisplayStart; r < aClip.DisplayEnd; ++r)
                {
                    int idx = filteredAssets[r];
                    const auto &a = assets[idx];
                    char lbl[320]{};
                    snprintf(lbl, sizeof(lbl), "[%s] %s (%u B)##asset%d",
                             a.kind.c_str(), a.path.c_str(), a.uncompressedSize, idx);
                    if (ImGui::Selectable(lbl, selectedAssetIdx == idx))
                    {
                        selectedAssetIdx = idx;
                        previewPath = a.path;
                        previewText.clear();
                        std::vector<unsigned char> raw;
                        if (ReadApkEntryBytes(a.path, raw, 64 * 1024))
                        {
                            size_t printable = 0;
                            for (unsigned char c : raw)
                                if (c == '\n' || c == '\r' || c == '\t' || (c >= 0x20 && c <= 0x7e))
                                    ++printable;
                            if (!raw.empty() && printable * 100 / raw.size() >= 80)
                                previewText.assign(raw.begin(), raw.end());
                            else
                                previewText = "<Binary Godot/Cocos compiled resource: " +
                                              std::to_string(a.uncompressedSize) + " bytes>";
                        }
                        else
                        {
                            previewText = "<Asset larger than 64 KiB preview cap or compressed differently>";
                        }
                    }
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("NativeAssetPreview", {0, -1.f}, ImGuiChildFlags_Border);
            if (!previewPath.empty())
            {
                ImGui::TextColored(WorkspaceUI::Colors().brand, "%s", previewPath.c_str());
                ImGui::Separator();
                ImGui::TextUnformatted(previewText.c_str());
            }
            else
            {
                ImGui::TextColored(WorkspaceUI::Colors().dim, "Select an asset entry to inspect.");
            }
            ImGui::EndChild();

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Libraries"))
        {
            static ImGuiTextFilter libFilter;
            Keyboard::FilterDraw(libFilter, "Filter libraries", -1.f, "libgodot, libcocos...");
            ImGui::BeginChild("NativeLibsScroll", {0, -1.f}, ImGuiChildFlags_Border);
            for (int i = 0; i < static_cast<int>(libs.size()); ++i)
            {
                const auto &l = libs[i];
                if (libFilter.IsActive() && !libFilter.PassFilter(l.name.c_str()) &&
                    !libFilter.PassFilter(l.path.c_str()))
                    continue;
                WorkspaceUI::BeginCard(("LibCard" + std::to_string(i)).c_str(), {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
                ImGui::Text("%s", l.name.c_str());
                if (l.isAppLib)
                {
                    ImGui::SameLine();
                    WorkspaceUI::StatusChip("APP", WorkspaceUI::ChipTone::Ok);
                }
                if (l.name == gPrimaryLibName)
                {
                    ImGui::SameLine();
                    WorkspaceUI::StatusChip("PRIMARY", WorkspaceUI::ChipTone::Ok);
                }
                else
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("Set Primary##lib" + std::to_string(i)).c_str()))
                    {
                        SetPrimaryLibrary(l.name);
                        selectedLibName = l.name;
                        Tool::AddNotification("Engine", ("Primary library: " + l.name).c_str(), true, 2.5f);
                    }
                }
                ImGui::TextColored(WorkspaceUI::Colors().dim, "Base: %s  |  Size: 0x%zx  |  %s",
                                   HexAddr(l.base).c_str(), l.size, l.path.c_str());
                WorkspaceUI::EndCard();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void DrawNativeDumpCard()
{
    if (!gInitialized)
        Initialize();
    if (dumpPaths.empty())
        InitDumpPaths();

    auto libs = EnumerateLibraries(false);
    static std::string dumpLibName;
    static ImGuiTextFilter dumpLibFilter;
    static bool dumpAppOnly = false;
    static uint64_t dumpSeenGen = 0;

    static std::atomic<bool> isDumping{false};
    static bool alsoJson = true;
    static bool includeAssets = true;
    static std::atomic<float> dumpProgress{0.f};
    static std::mutex statusMtx;
    static std::string dumpStatus = "idle";

    WorkspaceUI::BeginCard("NativeMultiDumpCard", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
    WorkspaceUI::Heading("MULTI-ENGINE DUMPER");
    WorkspaceUI::StatusChip(EngineName(), WorkspaceUI::ChipTone::Ok);
    if (!gVersion.empty())
    {
        ImGui::SameLine(0, 6.f);
        WorkspaceUI::StatusChip(gVersion.c_str(), WorkspaceUI::ChipTone::Neutral);
    }

    const char *curPath = dumpPaths.empty() ? "/data/local/tmp" : dumpPaths[selectedPathIdx].c_str();
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Dump location");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##NativeDumpPath", curPath))
    {
        for (int i = 0; i < static_cast<int>(dumpPaths.size()); ++i)
        {
            bool sel = (i == selectedPathIdx);
            if (ImGui::Selectable(dumpPaths[i].c_str(), sel))
                selectedPathIdx = i;
            if (sel)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    int dumpLibIdx = DrawSearchableLibraryPicker(
        "Target library", "##NativeDumpLibSearch", "##NativeDumpLib",
        libs, dumpLibName, dumpLibFilter, dumpAppOnly, dumpSeenGen);

    std::string statusCopy;
    {
        std::lock_guard<std::mutex> sl(statusMtx);
        statusCopy = dumpStatus;
    }
    ImGui::TextColored(WorkspaceUI::Colors().dim, "Status");
    ImGui::SameLine();
    WorkspaceUI::StatusChip(statusCopy.c_str(), isDumping ? WorkspaceUI::ChipTone::Ok : WorkspaceUI::ChipTone::Neutral);

    ImGui::BeginDisabled(isDumping.load());
    WorkspaceUI::ToggleSwitch("swNativeDumpJson", "Export structured JSON (.json)", &alsoJson, isDumping.load());
    WorkspaceUI::ToggleSwitch("swNativeDumpAssets", "Include APK scripts/scenes manifest", &includeAssets, isDumping.load());
    ImGui::EndDisabled();

    if (isDumping.load())
    {
        WorkspaceUI::ProgressBarPill(dumpProgress.load(), statusCopy.c_str());
    }
    else
    {
        WorkspaceUI::PushProminentButton();
        if (ImGui::Button("Dump Engine Symbols & Assets", {-1, 0}) && dumpLibIdx >= 0 && dumpLibIdx < static_cast<int>(libs.size()))
        {
            isDumping = true;
            dumpProgress = 0.05f;
            {
                std::lock_guard<std::mutex> sl(statusMtx);
                dumpStatus = "starting...";
            }
            std::string outDir = dumpPaths.empty() ? "/data/local/tmp" : dumpPaths[selectedPathIdx];
            std::string libName = libs[dumpLibIdx].name;
            bool jsonFlag = alsoJson;
            bool assetsFlag = includeAssets;
            std::thread([outDir, libName, jsonFlag, assetsFlag]() {
                std::string hdrOut, jsonOut;
                bool ok = DumpEngine(
                    outDir, libName, jsonFlag, assetsFlag,
                    [](const DumpProgress &p) {
                        dumpProgress = p.progress;
                        std::lock_guard<std::mutex> sl(statusMtx);
                        dumpStatus = p.stage + ": " + p.currentItem;
                    },
                    &hdrOut, &jsonOut);
                {
                    std::lock_guard<std::mutex> sl(statusMtx);
                    dumpStatus = ok ? ("done -> " + Basename(hdrOut)) : "failed";
                }
                isDumping = false;
                Tool::AddNotification("Multi-Engine Dump",
                                      ok ? ("Saved " + hdrOut) : "Dump failed (check storage path)",
                                      ok, 5.0f);
            }).detach();
        }
        WorkspaceUI::PopProminentButton();
    }
    ImGui::TextColored(WorkspaceUI::Colors().dim,
                       "Exports demangled ELF symbols (.h + .json) and APK scripts/scenes for Godot, Cocos2d-x, Unreal & native libs.");
    WorkspaceUI::EndCard();
}

void DrawDumperTab()
{
    DrawNativeDumpCard();
}

void DrawStringsTab()
{
    if (!gInitialized)
        Initialize();

    auto libs = EnumerateLibraries(false);
    static std::string strLibName;
    static ImGuiTextFilter strLibFilter;
    static bool strAppOnly = false;
    static uint64_t strSeenGen = 0;
    static char queryBuf[128] = "";
    static int minLen = 5;

    WorkspaceUI::BeginCard("NativeStringsCard", {0, 0}, 0, ImGuiChildFlags_AutoResizeY);
    WorkspaceUI::Heading("NATIVE BINARY STRINGS", "Scans ELF .rodata/.data safely without IL2CPP");
    int modIdx = DrawSearchableLibraryPicker(
        "Library", "##NativeStrLibSearch", "##NativeStrLib",
        libs, strLibName, strLibFilter, strAppOnly, strSeenGen);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
    Keyboard::InputTextWithHint("##NativeStrQuery", "Filter substring...", queryBuf, sizeof(queryBuf));
    ImGui::SameLine();
    if (ImGui::SmallButton("Scan Strings") && modIdx >= 0 && modIdx < static_cast<int>(libs.size()))
    {
        gStringHits.clear();
        gStringScanError.clear();
        const auto &lib = libs[modIdx];
        gStringScannedLib = lib.name;
        std::vector<unsigned char> elfBytes;
        if (!LoadLibraryBytes(lib, elfBytes))
        {
            gStringScanError = "Could not open library bytes for " + lib.name;
        }
        else if (elfBytes.size() >= sizeof(Elf64_Ehdr) && elfBytes[EI_CLASS] == ELFCLASS64)
        {
            Elf64_Ehdr eh{};
            std::memcpy(&eh, elfBytes.data(), sizeof(eh));
            std::vector<Elf64_Shdr> secs(eh.e_shnum);
            if (eh.e_shoff && eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * sizeof(Elf64_Shdr) <= elfBytes.size())
            {
                for (uint16_t i = 0; i < eh.e_shnum; ++i)
                    std::memcpy(&secs[i], elfBytes.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf64_Shdr));
            }
            const std::string needle = Lower(queryBuf);
            for (const auto &sh : secs)
            {
                if (sh.sh_type != SHT_PROGBITS || (sh.sh_flags & SHF_EXECINSTR) ||
                    !(sh.sh_flags & SHF_ALLOC) || sh.sh_offset + sh.sh_size > elfBytes.size())
                    continue;
                size_t i = 0;
                const unsigned char *p = elfBytes.data() + sh.sh_offset;
                while (i < sh.sh_size && gStringHits.size() < 2000)
                {
                    size_t s = i;
                    while (i < sh.sh_size && p[i] >= 0x20 && p[i] <= 0x7e)
                        ++i;
                    if (static_cast<int>(i - s) >= minLen && i < sh.sh_size && p[i] == 0)
                    {
                        std::string txt(reinterpret_cast<const char *>(p + s), i - s);
                        if (needle.empty() || Lower(txt).find(needle) != std::string::npos)
                        {
                            uintptr_t rva = static_cast<uintptr_t>(sh.sh_addr + s);
                            gStringHits.push_back({rva, lib.base ? (lib.base + rva) : 0, txt.substr(0, 240)});
                        }
                    }
                    ++i;
                }
            }
        }
    }
    WorkspaceUI::EndCard();

    if (!gStringScanError.empty())
        ImGui::TextColored(WorkspaceUI::Colors().danger, "%s", gStringScanError.c_str());
    else
        ImGui::TextColored(WorkspaceUI::Colors().dim, "Matches: %zu (%s)", gStringHits.size(), gStringScannedLib.c_str());

    ImGui::BeginChild("NativeStrList", {0, -1.f}, ImGuiChildFlags_Border);
    ImGuiListClipper sClip;
    sClip.Begin(static_cast<int>(gStringHits.size()));
    while (sClip.Step())
    {
        for (int r = sClip.DisplayStart; r < sClip.DisplayEnd; ++r)
        {
            const auto &hit = gStringHits[r];
            ImGui::Text("[+%s] %s", HexAddr(hit.offset).c_str(), hit.text.c_str());
        }
    }
    ImGui::EndChild();
}

std::vector<BinaryStringHit> ScanBinaryStrings(const std::string &query, bool caseSensitive,
                                               bool uniqueOnly, size_t maxResults, int minLen)
{
    if (!gInitialized)
        Initialize();
    std::vector<BinaryStringHit> out;
    auto libs = EnumerateLibraries(false);
    if (libs.empty())
        return out;

    const LibraryInfo *targetLib = nullptr;
    for (const auto &lib : libs)
    {
        if (!gPrimaryLibName.empty() && lib.name == gPrimaryLibName)
        {
            targetLib = &lib;
            break;
        }
    }
    if (!targetLib)
    {
        for (const auto &lib : libs)
        {
            if (lib.isAppLib)
            {
                targetLib = &lib;
                break;
            }
        }
    }
    if (!targetLib)
        targetLib = &libs.front();

    std::vector<unsigned char> elfBytes;
    if (!LoadLibraryBytes(*targetLib, elfBytes) || elfBytes.size() < 64)
        return out;

    const std::string needle = caseSensitive ? query : Lower(query);
    std::unordered_set<std::string> seen;
    const size_t minLength = static_cast<size_t>(std::max(1, minLen));

    auto scanSection = [&](const unsigned char *p, uint64_t shSize, uint64_t shAddr) {
        size_t i = 0;
        while (i < shSize && out.size() < maxResults)
        {
            size_t s = i;
            while (i < shSize && p[i] >= 0x20 && p[i] <= 0x7e)
                ++i;
            if (i - s >= minLength && i < shSize && p[i] == 0)
            {
                std::string txt(reinterpret_cast<const char *>(p + s), i - s);
                bool match = needle.empty() ||
                             (caseSensitive ? (txt.find(needle) != std::string::npos)
                                            : (Lower(txt).find(needle) != std::string::npos));
                if (match && (!uniqueOnly || seen.insert(txt).second))
                {
                    uintptr_t rva = static_cast<uintptr_t>(shAddr + s);
                    out.push_back({rva, targetLib->base ? (targetLib->base + rva) : 0, txt.substr(0, 512)});
                }
            }
            ++i;
        }
    };

    if (elfBytes.size() >= sizeof(Elf64_Ehdr) && elfBytes[EI_CLASS] == ELFCLASS64)
    {
        Elf64_Ehdr eh{};
        std::memcpy(&eh, elfBytes.data(), sizeof(eh));
        if (eh.e_shoff && eh.e_shentsize >= sizeof(Elf64_Shdr) &&
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize <= elfBytes.size())
        {
            for (uint16_t i = 0; i < eh.e_shnum && out.size() < maxResults; ++i)
            {
                Elf64_Shdr sh{};
                std::memcpy(&sh, elfBytes.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf64_Shdr));
                if (sh.sh_type == SHT_PROGBITS && !(sh.sh_flags & SHF_EXECINSTR) &&
                    (sh.sh_flags & SHF_ALLOC) && sh.sh_offset + sh.sh_size <= elfBytes.size())
                {
                    scanSection(elfBytes.data() + sh.sh_offset, sh.sh_size, sh.sh_addr);
                }
            }
        }
    }
    else if (elfBytes.size() >= sizeof(Elf32_Ehdr) && elfBytes[EI_CLASS] == ELFCLASS32)
    {
        Elf32_Ehdr eh{};
        std::memcpy(&eh, elfBytes.data(), sizeof(eh));
        if (eh.e_shoff && eh.e_shentsize >= sizeof(Elf32_Shdr) &&
            eh.e_shoff + static_cast<uint64_t>(eh.e_shnum) * eh.e_shentsize <= elfBytes.size())
        {
            for (uint16_t i = 0; i < eh.e_shnum && out.size() < maxResults; ++i)
            {
                Elf32_Shdr sh{};
                std::memcpy(&sh, elfBytes.data() + eh.e_shoff + i * eh.e_shentsize, sizeof(Elf32_Shdr));
                if (sh.sh_type == SHT_PROGBITS && !(sh.sh_flags & SHF_EXECINSTR) &&
                    (sh.sh_flags & SHF_ALLOC) &&
                    static_cast<uint64_t>(sh.sh_offset) + sh.sh_size <= elfBytes.size())
                {
                    scanSection(elfBytes.data() + sh.sh_offset, sh.sh_size, sh.sh_addr);
                }
            }
        }
    }

    return out;
}
} // namespace NativeEngine
