// app/src/main/jni/Tool/Core/LuaNativeApi.cpp
#include "LuaNativeApi.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/xdl/include/xdl.h"
#include "Native.h"
#include "Tool/Frida.h"
#include "Tool/NativeEngine.h"
#include "UnrealTools.h"

extern "C"
{
#include "vendor/lua/src/lauxlib.h"
#include "vendor/lua/src/lua.h"
}

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Core
{
namespace
{
constexpr const char *kOptKey = "__libtool_native_opts";
constexpr const char *kOptMeta = "LibTool.NativeOptsHolder";
constexpr size_t kMaxAobScanBytes = 128ULL * 1024ULL * 1024ULL;
constexpr size_t kMaxReadBytes = 65536;
constexpr size_t kMaxPatchBytes = 4096;

struct OptHolder
{
    std::shared_ptr<LuaNativeOptions> opts;
};

int OptHolderGC(lua_State *L)
{
    auto *h = static_cast<OptHolder *>(lua_touserdata(L, 1));
    if (h)
        h->~OptHolder();
    return 0;
}

std::shared_ptr<LuaNativeOptions> GetOpts(lua_State *L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, kOptKey);
    auto *h = static_cast<OptHolder *>(lua_touserdata(L, -1));
    std::shared_ptr<LuaNativeOptions> res = h ? h->opts : nullptr;
    lua_pop(L, 1);
    return res;
}

bool CanWrite(lua_State *L, std::string &errOut)
{
    auto o = GetOpts(L);
    if (!o || !o->allowWrites || !o->allowWrites())
    {
        errOut = "Write/mutation disabled (enable changes / mutations).";
        return false;
    }
    return true;
}

void EmitLog(const std::shared_ptr<LuaNativeOptions> &opts, const std::string &msg)
{
    if (opts && opts->logFn)
        opts->logFn(msg);
}

std::string Lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string HexStr(uintptr_t v)
{
    char buf[32]{};
    snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(v));
    return std::string(buf);
}

bool ParseHexString(const std::string &hex, std::vector<unsigned char> &out)
{
    out.clear();
    std::string clean;
    clean.reserve(hex.size());
    for (char c : hex)
    {
        if (std::isspace(static_cast<unsigned char>(c)))
            continue;
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
        clean.push_back(c);
    }
    if (clean.empty() || (clean.size() % 2) != 0 || clean.size() > kMaxPatchBytes * 2)
        return false;
    out.resize(clean.size() / 2);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<unsigned char>(std::strtoul(clean.substr(i * 2, 2).c_str(), nullptr, 16));
    return true;
}

bool ResolveModuleInfo(const std::string &filter, NativeEngine::LibraryInfo &out)
{
    auto libs = NativeEngine::EnumerateLibraries(false);
    if (filter.empty())
    {
        std::string prim = NativeEngine::DefaultModuleName();
        for (const auto &l : libs)
        {
            if (l.name == prim)
            {
                out = l;
                return true;
            }
        }
        return false;
    }
    const std::string low = Lower(filter);
    for (const auto &l : libs)
    {
        if (l.name == filter || Lower(l.name) == low)
        {
            out = l;
            return true;
        }
    }
    for (const auto &l : libs)
    {
        if (Lower(l.name).find(low) != std::string::npos || Lower(l.path).find(low) != std::string::npos)
        {
            out = l;
            return true;
        }
    }
    return false;
}

bool IsCrossIsaMachine(uint16_t machine)
{
#if defined(__aarch64__)
    return machine == EM_X86_64 || machine == EM_386;
#elif defined(__arm__)
    return machine == EM_X86_64 || machine == EM_386 || machine == EM_AARCH64;
#else
    (void)machine;
    return false;
#endif
}

uint16_t MachineAtAddress(uintptr_t addr)
{
    for (const auto &l : NativeEngine::EnumerateLibraries(false))
    {
        if (l.base != 0 && l.size != 0 && addr >= l.base && addr < l.base + l.size)
            return l.elfMachine;
    }
    return 0;
}

bool ResolveSymbolAddress(const std::string &symName, const std::string &modFilter,
                          uintptr_t &outAddr, NativeEngine::SymbolInfo *outInfo = nullptr)
{
    outAddr = 0;
    std::string modName = modFilter.empty() ? NativeEngine::DefaultModuleName() : modFilter;
    auto syms = NativeEngine::LoadSymbolsForLibrary(modName, false);
    const std::string low = Lower(symName);
    for (const auto &s : syms)
    {
        if (s.rawName == symName || s.demangled == symName || s.methodName == symName)
        {
            if (outInfo)
                *outInfo = s;
            if (s.runtimeAddr != 0)
            {
                outAddr = s.runtimeAddr;
                return true;
            }
        }
    }
    for (const auto &s : syms)
    {
        if (s.runtimeAddr != 0 &&
            (Lower(s.demangled).find(low) != std::string::npos ||
             Lower(s.rawName).find(low) != std::string::npos))
        {
            if (outInfo)
                *outInfo = s;
            outAddr = s.runtimeAddr;
            return true;
        }
    }
    if (void *h = xdl_open(modName.c_str(), XDL_DEFAULT))
    {
        void *p = xdl_sym(h, symName.c_str(), nullptr);
        if (!p)
            p = xdl_dsym(h, symName.c_str(), nullptr);
        xdl_close(h);
        if (p)
        {
            outAddr = reinterpret_cast<uintptr_t>(p);
            return true;
        }
    }
    if (void *h = dlopen(modName.c_str(), RTLD_NOW | RTLD_NOLOAD))
    {
        void *p = dlsym(h, symName.c_str());
        dlclose(h);
        if (p)
        {
            outAddr = reinterpret_cast<uintptr_t>(p);
            return true;
        }
    }
    return false;
}

bool ParseAddressArg(lua_State *L, int idx, uintptr_t &outAddr, std::string *errOut = nullptr)
{
    outAddr = 0;
    int t = lua_type(L, idx);
    if (t == LUA_TNUMBER)
    {
        outAddr = static_cast<uintptr_t>(static_cast<uint64_t>(lua_tointeger(L, idx)));
        return outAddr != 0;
    }
    if (t == LUA_TSTRING)
    {
        std::string s = lua_tostring(L, idx);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
            s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
            s.pop_back();
        if (s.empty())
        {
            if (errOut)
                *errOut = "Empty address string";
            return false;
        }
        size_t plus = s.find('+');
        if (plus != std::string::npos)
        {
            std::string mod = s.substr(0, plus);
            std::string offStr = s.substr(plus + 1);
            NativeEngine::LibraryInfo li;
            if (!ResolveModuleInfo(mod, li) || li.base == 0)
            {
                if (errOut)
                    *errOut = "Module base unavailable for: " + mod;
                return false;
            }
            uint64_t off = std::strtoull(offStr.c_str(), nullptr, 0);
            outAddr = li.base + static_cast<uintptr_t>(off);
            return outAddr != 0;
        }
        if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0 ||
            std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); }))
        {
            outAddr = static_cast<uintptr_t>(std::strtoull(s.c_str(), nullptr, 0));
            return outAddr != 0;
        }
        if (ResolveSymbolAddress(s, "", outAddr))
            return true;
        if (errOut)
            *errOut = "Could not resolve target: " + s;
        return false;
    }
    if (errOut)
        *errOut = "Expected integer address, '0x...' string, or 'module+0xoff'";
    return false;
}

// ---- Patch tracking ----
struct PatchRecord
{
    uint64_t id = 0;
    uintptr_t addr = 0;
    std::vector<unsigned char> original;
    std::vector<unsigned char> patched;
};
std::mutex gPatchMtx;
uint64_t gNextPatchId = 1;
std::map<uint64_t, PatchRecord> gPatches;

// ---- Hook tracking ----
struct HookRecord
{
    uint64_t id = 0;
    uint64_t fridaId = 0;
    lua_State *ownerKey = nullptr;
    uintptr_t addr = 0;
    int beforeRef = LUA_NOREF;
    int afterRef = LUA_NOREF;
    std::shared_ptr<LuaNativeOptions> opts;
};
std::mutex gHookMtx;
uint64_t gNextHookId = 1;
std::map<uint64_t, std::shared_ptr<HookRecord>> gHooks;

// ---- JSON <-> Lua bridge ----
void PushJsonToLua(lua_State *L, const Json &j)
{
    if (j.is_null())
        lua_pushnil(L);
    else if (j.is_boolean())
        lua_pushboolean(L, j.get<bool>() ? 1 : 0);
    else if (j.is_number_integer())
        lua_pushinteger(L, static_cast<lua_Integer>(j.get<int64_t>()));
    else if (j.is_number_unsigned())
        lua_pushinteger(L, static_cast<lua_Integer>(j.get<uint64_t>()));
    else if (j.is_number_float())
        lua_pushnumber(L, j.get<double>());
    else if (j.is_string())
    {
        const auto &s = j.get_ref<const std::string &>();
        lua_pushlstring(L, s.data(), s.size());
    }
    else if (j.is_array())
    {
        lua_createtable(L, static_cast<int>(j.size()), 0);
        for (size_t i = 0; i < j.size(); ++i)
        {
            PushJsonToLua(L, j[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }
    else if (j.is_object())
    {
        lua_createtable(L, 0, static_cast<int>(j.size()));
        for (auto it = j.begin(); it != j.end(); ++it)
        {
            PushJsonToLua(L, it.value());
            lua_setfield(L, -2, it.key().c_str());
        }
    }
    else
        lua_pushnil(L);
}

Json LuaToJsonValue(lua_State *L, int idx, int depth = 0)
{
    if (depth > 16)
        return nullptr;
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx))
    {
    case LUA_TNIL:
        return nullptr;
    case LUA_TBOOLEAN:
        return lua_toboolean(L, idx) != 0;
    case LUA_TNUMBER:
        if (lua_isinteger(L, idx))
            return static_cast<int64_t>(lua_tointeger(L, idx));
        return lua_tonumber(L, idx);
    case LUA_TSTRING:
    {
        size_t len = 0;
        const char *s = lua_tolstring(L, idx, &len);
        return std::string(s, len);
    }
    case LUA_TTABLE:
    {
        lua_Integer n = luaL_len(L, idx);
        bool isArr = (n > 0);
        if (isArr)
        {
            Json arr = Json::array();
            for (lua_Integer i = 1; i <= n; ++i)
            {
                lua_rawgeti(L, idx, i);
                arr.push_back(LuaToJsonValue(L, -1, depth + 1));
                lua_pop(L, 1);
            }
            return arr;
        }
        Json obj = Json::object();
        lua_pushnil(L);
        while (lua_next(L, idx) != 0)
        {
            std::string key;
            if (lua_type(L, -2) == LUA_TSTRING)
                key = lua_tostring(L, -2);
            else if (lua_isinteger(L, -2))
                key = std::to_string(lua_tointeger(L, -2));
            else
            {
                lua_pop(L, 1);
                continue;
            }
            obj[key] = LuaToJsonValue(L, -1, depth + 1);
            lua_pop(L, 1);
        }
        return obj;
    }
    default:
        return nullptr;
    }
}

void PushEngineSummary(lua_State *L)
{
    uint16_t mach = 0;
    for (const auto &l : NativeEngine::EnumerateLibraries(false))
    {
        if (l.name == NativeEngine::PrimaryLibName())
        {
            mach = l.elfMachine;
            break;
        }
    }
    lua_createtable(L, 0, 9);
    lua_pushstring(L, NativeEngine::EngineName());
    lua_setfield(L, -2, "name");
    lua_pushstring(L, NativeEngine::EngineShortName());
    lua_setfield(L, -2, "short_name");
    lua_pushstring(L, NativeEngine::EngineVersion().c_str());
    lua_setfield(L, -2, "version");
    lua_pushstring(L, NativeEngine::PrimaryLibName().c_str());
    lua_setfield(L, -2, "primary");
    lua_pushinteger(L, static_cast<lua_Integer>(NativeEngine::PrimaryLibBase()));
    lua_setfield(L, -2, "base");
    lua_pushinteger(L, static_cast<lua_Integer>(NativeEngine::PrimaryLibSize()));
    lua_setfield(L, -2, "size");
    lua_pushstring(L, NativeEngine::ElfMachineName(mach));
    lua_setfield(L, -2, "arch");
    lua_pushstring(L, NativeEngine::PackageName().c_str());
    lua_setfield(L, -2, "package");
    lua_pushboolean(L, Il2cpp::IsDumperReady() ? 1 : 0);
    lua_setfield(L, -2, "is_il2cpp");
}

// ---- Native.* bindings ----
int Native_Engine(lua_State *L)
{
    PushEngineSummary(L);
    return 1;
}

int Native_Refresh(lua_State *L)
{
    NativeEngine::Refresh();
    PushEngineSummary(L);
    return 1;
}

int Native_Libs(lua_State *L)
{
    std::string filter = Lower(luaL_optstring(L, 1, ""));
    bool appOnly = lua_toboolean(L, 2) != 0;
    auto libs = NativeEngine::EnumerateLibraries(false);
    lua_createtable(L, static_cast<int>(libs.size()), 0);
    int outIdx = 1;
    for (const auto &l : libs)
    {
        if (appOnly && !l.isAppLib)
            continue;
        if (!filter.empty() && Lower(l.name).find(filter) == std::string::npos &&
            Lower(l.path).find(filter) == std::string::npos)
            continue;
        lua_createtable(L, 0, 7);
        lua_pushstring(L, l.name.c_str()); lua_setfield(L, -2, "name");
        lua_pushstring(L, l.path.c_str()); lua_setfield(L, -2, "path");
        lua_pushinteger(L, static_cast<lua_Integer>(l.base)); lua_setfield(L, -2, "base");
        lua_pushinteger(L, static_cast<lua_Integer>(l.size)); lua_setfield(L, -2, "size");
        lua_pushstring(L, NativeEngine::ElfMachineName(l.elfMachine)); lua_setfield(L, -2, "arch");
        lua_pushboolean(L, l.isAppLib ? 1 : 0); lua_setfield(L, -2, "app_lib");
        lua_pushboolean(L, l.fromApk ? 1 : 0); lua_setfield(L, -2, "from_apk");
        lua_rawseti(L, -2, outIdx++);
    }
    return 1;
}

int Native_Select(lua_State *L)
{
    std::string mod = luaL_optstring(L, 1, "");
    if (lua_type(L, 2) == LUA_TSTRING)
    {
        std::string eng = lua_tostring(L, 2);
        std::string resolvedEng;
        if (!eng.empty() && !NativeEngine::SetEngineOverrideByName(eng, &resolvedEng))
        {
            lua_pushboolean(L, 0);
            lua_pushstring(L, ("Unknown engine: " + eng).c_str());
            return 2;
        }
    }
    std::string resolved;
    bool ok = NativeEngine::SelectPrimaryLibrary(mod, false, &resolved);
    lua_pushboolean(L, ok ? 1 : 0);
    lua_pushstring(L, ok ? resolved.c_str() : "");
    return 2;
}

int Native_Base(lua_State *L)
{
    std::string mod = luaL_optstring(L, 1, "");
    NativeEngine::LibraryInfo li;
    if (!ResolveModuleInfo(mod, li) || li.base == 0)
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(li.base));
    return 1;
}

int Native_Size(lua_State *L)
{
    std::string mod = luaL_optstring(L, 1, "");
    NativeEngine::LibraryInfo li;
    if (!ResolveModuleInfo(mod, li) || li.size == 0)
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(li.size));
    return 1;
}

int Native_Arch(lua_State *L)
{
    std::string mod = luaL_optstring(L, 1, "");
    NativeEngine::LibraryInfo li;
    if (!ResolveModuleInfo(mod, li))
    {
        lua_pushstring(L, "unknown");
        return 1;
    }
    lua_pushstring(L, NativeEngine::ElfMachineName(li.elfMachine));
    return 1;
}

int Native_Symbol(lua_State *L)
{
    std::string symName = luaL_checkstring(L, 1);
    std::string mod = luaL_optstring(L, 2, "");
    uintptr_t addr = 0;
    NativeEngine::SymbolInfo info;
    if (!ResolveSymbolAddress(symName, mod, addr, &info) || addr == 0)
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(addr));
    lua_pushinteger(L, static_cast<lua_Integer>(info.rva));
    lua_pushstring(L, info.rawName.c_str());
    lua_pushstring(L, info.demangled.c_str());
    return 4;
}

int Native_Symbols(lua_State *L)
{
    std::string query = Lower(luaL_optstring(L, 1, ""));
    std::string mod = luaL_optstring(L, 2, "");
    int limit = std::clamp(static_cast<int>(luaL_optinteger(L, 3, 64)), 1, 500);
    bool funcsOnly = lua_isnoneornil(L, 4) ? true : (lua_toboolean(L, 4) != 0);
    std::string resolvedMod = mod.empty() ? NativeEngine::DefaultModuleName() : mod;
    NativeEngine::LibraryInfo li;
    if (ResolveModuleInfo(resolvedMod, li))
        resolvedMod = li.name;
    auto syms = NativeEngine::LoadSymbolsForLibrary(resolvedMod, false);
    lua_createtable(L, std::min<int>(limit, static_cast<int>(syms.size())), 0);
    int outIdx = 1;
    for (const auto &s : syms)
    {
        if (funcsOnly && !s.isFunction)
            continue;
        if (!query.empty() && Lower(s.demangled).find(query) == std::string::npos &&
            Lower(s.rawName).find(query) == std::string::npos)
            continue;
        lua_createtable(L, 0, 7);
        lua_pushstring(L, s.demangled.c_str()); lua_setfield(L, -2, "name");
        lua_pushstring(L, s.rawName.c_str()); lua_setfield(L, -2, "raw");
        lua_pushstring(L, s.className.c_str()); lua_setfield(L, -2, "class");
        lua_pushstring(L, s.methodName.c_str()); lua_setfield(L, -2, "method");
        lua_pushinteger(L, static_cast<lua_Integer>(s.rva)); lua_setfield(L, -2, "rva");
        lua_pushinteger(L, static_cast<lua_Integer>(s.runtimeAddr)); lua_setfield(L, -2, "address");
        lua_pushboolean(L, s.isFunction ? 1 : 0); lua_setfield(L, -2, "is_function");
        lua_rawseti(L, -2, outIdx++);
        if (outIdx > limit)
            break;
    }
    return 1;
}

bool ParseAobPattern(const std::string &pat, std::vector<uint8_t> &bytes, std::vector<uint8_t> &mask)
{
    bytes.clear();
    mask.clear();
    std::string tok;
    auto flushTok = [&]() -> bool {
        if (tok.empty())
            return true;
        if (tok == "?" || tok == "??" || tok == "*" || tok == "**")
        {
            bytes.push_back(0);
            mask.push_back(0);
            tok.clear();
            return true;
        }
        if (tok.size() == 2 &&
            std::isxdigit(static_cast<unsigned char>(tok[0])) &&
            std::isxdigit(static_cast<unsigned char>(tok[1])))
        {
            bytes.push_back(static_cast<uint8_t>(std::strtoul(tok.c_str(), nullptr, 16)));
            mask.push_back(1);
            tok.clear();
            return true;
        }
        return false;
    };
    for (char c : pat)
    {
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == ':')
        {
            if (!flushTok())
                return false;
        }
        else
        {
            tok.push_back(c);
            if (tok.size() == 2 && tok != "??" && tok != "**" &&
                !(std::isxdigit(static_cast<unsigned char>(tok[0])) &&
                  std::isxdigit(static_cast<unsigned char>(tok[1]))))
                return false;
        }
    }
    if (!flushTok())
        return false;
    return !bytes.empty() && bytes.size() <= 256;
}

void ScanRangeForAob(uintptr_t rangeStart, size_t rangeSize, uintptr_t baseRef,
                     const std::vector<uint8_t> &pat, const std::vector<uint8_t> &mask,
                     int limit, size_t &scannedTotal, std::vector<std::pair<uintptr_t, uintptr_t>> &hits)
{
    const size_t patLen = pat.size();
    if (patLen == 0 || rangeSize < patLen)
        return;
    std::vector<unsigned char> buf(65536 + patLen);
    size_t stepChunk = 65536;
    uintptr_t rangeEnd = rangeStart + rangeSize;
    for (uintptr_t cur = rangeStart; cur + patLen <= rangeEnd &&
                                    static_cast<int>(hits.size()) < limit &&
                                    scannedTotal < kMaxAobScanBytes;)
    {
        size_t toRead = std::min<size_t>(buf.size(), rangeEnd - cur);
        if (!Native::Read(cur, buf.data(), toRead))
            break;
        scannedTotal += toRead;
        size_t limitPos = toRead - patLen;
        for (size_t i = 0; i <= limitPos && static_cast<int>(hits.size()) < limit; ++i)
        {
            if (mask[0] && buf[i] != pat[0])
                continue;
            bool ok = true;
            for (size_t k = 1; k < patLen; ++k)
            {
                if (mask[k] && buf[i + k] != pat[k])
                {
                    ok = false;
                    break;
                }
            }
            if (ok)
            {
                uintptr_t found = cur + i;
                hits.emplace_back(found, (found >= baseRef) ? (found - baseRef) : 0);
            }
        }
        if (toRead < stepChunk)
            break;
        cur += stepChunk - (patLen - 1);
    }
}

int Native_Aob(lua_State *L)
{
    std::string pattern = luaL_checkstring(L, 1);
    std::string mod = luaL_optstring(L, 2, "");
    int limit = std::clamp(static_cast<int>(luaL_optinteger(L, 3, 32)), 1, 256);

    std::vector<uint8_t> pat, mask;
    if (!ParseAobPattern(pattern, pat, mask))
        return luaL_error(L, "Invalid AOB pattern (expected space-separated hex/?? bytes, 1..256 bytes).");

    NativeEngine::LibraryInfo li;
    if (!ResolveModuleInfo(mod, li) || li.base == 0 || li.size == 0)
    {
        lua_createtable(L, 0, 0);
        return 1;
    }

    std::vector<std::pair<uintptr_t, size_t>> ranges;
    {
        std::ifstream maps("/proc/self/maps");
        std::string line;
        uintptr_t lo = li.base;
        uintptr_t hi = li.base + li.size;
        while (std::getline(maps, line))
        {
            unsigned long s = 0, e = 0;
            char perms[5]{};
            if (sscanf(line.c_str(), "%lx-%lx %4s", &s, &e, perms) != 3)
                continue;
            if (perms[0] != 'r')
                continue;
            uintptr_t rs = std::max<uintptr_t>(lo, static_cast<uintptr_t>(s));
            uintptr_t re = std::min<uintptr_t>(hi, static_cast<uintptr_t>(e));
            if (re > rs)
                ranges.emplace_back(rs, static_cast<size_t>(re - rs));
        }
    }
    if (ranges.empty())
        ranges.emplace_back(li.base, li.size);

    std::vector<std::pair<uintptr_t, uintptr_t>> hits;
    size_t scanned = 0;
    for (const auto &r : ranges)
    {
        if (static_cast<int>(hits.size()) >= limit || scanned >= kMaxAobScanBytes)
            break;
        ScanRangeForAob(r.first, r.second, li.base, pat, mask, limit, scanned, hits);
    }

    lua_createtable(L, static_cast<int>(hits.size()), 0);
    for (size_t i = 0; i < hits.size(); ++i)
    {
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(hits[i].first)); lua_setfield(L, -2, "address");
        lua_pushinteger(L, static_cast<lua_Integer>(hits[i].second)); lua_setfield(L, -2, "offset");
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int Native_AobRange(lua_State *L)
{
    uintptr_t start = 0;
    std::string err;
    if (!ParseAddressArg(L, 1, start, &err))
        return luaL_error(L, "%s", err.c_str());
    size_t size = static_cast<size_t>(std::max<lua_Integer>(0, luaL_checkinteger(L, 2)));
    std::string pattern = luaL_checkstring(L, 3);
    int limit = std::clamp(static_cast<int>(luaL_optinteger(L, 4, 32)), 1, 256);

    std::vector<uint8_t> pat, mask;
    if (!ParseAobPattern(pattern, pat, mask))
        return luaL_error(L, "Invalid AOB pattern.");

    std::vector<std::pair<uintptr_t, uintptr_t>> hits;
    size_t scanned = 0;
    ScanRangeForAob(start, std::min(size, kMaxAobScanBytes), start, pat, mask, limit, scanned, hits);

    lua_createtable(L, static_cast<int>(hits.size()), 0);
    for (size_t i = 0; i < hits.size(); ++i)
    {
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(hits[i].first)); lua_setfield(L, -2, "address");
        lua_pushinteger(L, static_cast<lua_Integer>(hits[i].second)); lua_setfield(L, -2, "offset");
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int Native_Call(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
        return luaL_error(L, "%s", err.c_str());
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr, &err) || addr < 0x10000)
        return luaL_error(L, "%s", err.empty() ? "Invalid target address" : err.c_str());
    uint16_t mach = MachineAtAddress(addr);
    if (IsCrossIsaMachine(mach))
    {
        return luaL_error(L, "Cross-ISA Native.call unsupported: target is %s",
                          NativeEngine::ElfMachineName(mach));
    }
    std::string retType = Lower(luaL_optstring(L, 2, "u64"));
    uint64_t a[8]{};
    int argc = lua_gettop(L);
    for (int i = 3; i <= argc && (i - 3) < 8; ++i)
    {
        int t = lua_type(L, i);
        if (t == LUA_TBOOLEAN)
            a[i - 3] = lua_toboolean(L, i) ? 1ULL : 0ULL;
        else if (t == LUA_TSTRING)
            a[i - 3] = reinterpret_cast<uintptr_t>(lua_tostring(L, i));
        else if (t == LUA_TNUMBER)
        {
            if (lua_isinteger(L, i))
                a[i - 3] = static_cast<uint64_t>(lua_tointeger(L, i));
            else
            {
                double d = lua_tonumber(L, i);
                std::memcpy(&a[i - 3], &d, sizeof(d));
            }
        }
    }

    if (retType == "f32" || retType == "float")
    {
        using FnF32 = float (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
        float r = reinterpret_cast<FnF32>(addr)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
        lua_pushnumber(L, r);
        return 1;
    }
    if (retType == "f64" || retType == "double")
    {
        using FnF64 = double (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
        double r = reinterpret_cast<FnF64>(addr)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
        lua_pushnumber(L, r);
        return 1;
    }
    using FnU64 = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    uint64_t res = reinterpret_cast<FnU64>(addr)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    if (retType == "void")
        return 0;
    if (retType == "bool")
    {
        lua_pushboolean(L, (res & 0xff) != 0 ? 1 : 0);
        return 1;
    }
    if (retType == "i32" || retType == "int")
    {
        lua_pushinteger(L, static_cast<int32_t>(static_cast<uint32_t>(res)));
        return 1;
    }
    if (retType == "u32")
    {
        lua_pushinteger(L, static_cast<lua_Integer>(static_cast<uint32_t>(res)));
        return 1;
    }
    if (retType == "cstr" || retType == "string")
    {
        if (res < 0x10000)
        {
            lua_pushnil(L);
            return 1;
        }
        char buf[512]{};
        size_t len = 0;
        while (len < sizeof(buf) - 1)
        {
            if (!Native::Read(static_cast<uintptr_t>(res) + len, &buf[len], 1))
                break;
            if (buf[len] == '\0')
                break;
            ++len;
        }
        lua_pushlstring(L, buf, len);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(res));
    return 1;
}

// ---- Memory.* bindings ----
template <typename T, bool IsFloat = false>
int MemReadScalar(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    T val{};
    if (!Native::Read(addr, &val, sizeof(T)))
    {
        lua_pushnil(L);
        return 1;
    }
    if constexpr (IsFloat)
        lua_pushnumber(L, static_cast<lua_Number>(val));
    else
        lua_pushinteger(L, static_cast<lua_Integer>(val));
    return 1;
}

template <typename T, bool IsFloat = false>
int MemWriteScalar(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    T val = IsFloat ? static_cast<T>(luaL_checknumber(L, 2))
                    : static_cast<T>(luaL_checkinteger(L, 2));
    std::vector<unsigned char> b(sizeof(T));
    std::memcpy(b.data(), &val, sizeof(T));
    int prot = Native::Protection(addr, sizeof(T));
    lua_pushboolean(L, (prot >= 0 && Native::Write(addr, b, prot)) ? 1 : 0);
    return 1;
}

int Mem_ReadPtr(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    int width = static_cast<int>(luaL_optinteger(L, 2, sizeof(void *)));
    if (width == 4)
    {
        uint32_t v = 0;
        if (!Native::Read(addr, &v, 4))
        {
            lua_pushnil(L);
            return 1;
        }
        lua_pushinteger(L, static_cast<lua_Integer>(v));
        return 1;
    }
    uint64_t v = 0;
    if (!Native::Read(addr, &v, 8))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(v));
    return 1;
}

int Mem_WritePtr(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uint64_t v = static_cast<uint64_t>(luaL_checkinteger(L, 2));
    int width = static_cast<int>(luaL_optinteger(L, 3, sizeof(void *)));
    size_t n = (width == 4) ? 4 : 8;
    std::vector<unsigned char> b(n);
    std::memcpy(b.data(), &v, n);
    int prot = Native::Protection(addr, n);
    lua_pushboolean(L, (prot >= 0 && Native::Write(addr, b, prot)) ? 1 : 0);
    return 1;
}

int Mem_ReadBytes(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_Integer len = luaL_checkinteger(L, 2);
    if (len <= 0 || static_cast<size_t>(len) > kMaxReadBytes)
    {
        lua_pushnil(L);
        return 1;
    }
    std::vector<char> buf(static_cast<size_t>(len));
    if (!Native::Read(addr, buf.data(), buf.size()))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, buf.data(), buf.size());
    return 1;
}

int Mem_ReadHex(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_Integer len = luaL_checkinteger(L, 2);
    if (len <= 0 || static_cast<size_t>(len) > kMaxReadBytes)
    {
        lua_pushnil(L);
        return 1;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    if (!Native::Read(addr, buf.data(), buf.size()))
    {
        lua_pushnil(L);
        return 1;
    }
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(buf.size() * 2);
    for (uint8_t b : buf)
    {
        out.push_back(kHex[(b >> 4) & 0xf]);
        out.push_back(kHex[b & 0xf]);
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int Mem_ReadCString(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    size_t maxLen = static_cast<size_t>(std::clamp<lua_Integer>(luaL_optinteger(L, 2, 256), 1, 4096));
    std::string s;
    s.reserve(std::min<size_t>(maxLen, 128));
    char ch = 0;
    for (size_t i = 0; i < maxLen; ++i)
    {
        if (!Native::Read(addr + i, &ch, 1))
        {
            if (i == 0)
            {
                lua_pushnil(L);
                return 1;
            }
            break;
        }
        if (ch == '\0')
            break;
        s.push_back(ch);
    }
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int Mem_ReadUtf16(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    size_t maxChars = static_cast<size_t>(std::clamp<lua_Integer>(luaL_optinteger(L, 2, 128), 1, 2048));
    std::string out;
    for (size_t i = 0; i < maxChars; ++i)
    {
        uint16_t u = 0;
        if (!Native::Read(addr + i * 2, &u, 2))
        {
            if (i == 0)
            {
                lua_pushnil(L);
                return 1;
            }
            break;
        }
        if (u == 0)
            break;
        if (u < 0x80)
            out.push_back(static_cast<char>(u));
        else if (u < 0x800)
        {
            out.push_back(static_cast<char>(0xc0 | (u >> 6)));
            out.push_back(static_cast<char>(0x80 | (u & 0x3f)));
        }
        else
        {
            out.push_back(static_cast<char>(0xe0 | (u >> 12)));
            out.push_back(static_cast<char>(0x80 | ((u >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (u & 0x3f)));
        }
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int Mem_WriteBytes(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    size_t len = 0;
    const char *raw = luaL_checklstring(L, 2, &len);
    if (len == 0 || len > kMaxPatchBytes)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::vector<unsigned char> b(reinterpret_cast<const unsigned char *>(raw),
                                 reinterpret_cast<const unsigned char *>(raw) + len);
    int prot = Native::Protection(addr, b.size());
    lua_pushboolean(L, (prot >= 0 && Native::Write(addr, b, prot)) ? 1 : 0);
    return 1;
}

int Mem_WriteHex(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::vector<unsigned char> want;
    if (!ParseHexString(luaL_checkstring(L, 2), want))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    int prot = Native::Protection(addr, want.size());
    lua_pushboolean(L, (prot >= 0 && Native::Write(addr, want, prot)) ? 1 : 0);
    return 1;
}

int Mem_WriteCString(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    size_t len = 0;
    const char *s = luaL_checklstring(L, 2, &len);
    if (len >= kMaxPatchBytes)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::vector<unsigned char> b(len + 1, 0);
    if (len > 0)
        std::memcpy(b.data(), s, len);
    int prot = Native::Protection(addr, b.size());
    lua_pushboolean(L, (prot >= 0 && Native::Write(addr, b, prot)) ? 1 : 0);
    return 1;
}

int Mem_PtrChain(lua_State *L)
{
    uintptr_t cur = 0;
    if (!ParseAddressArg(L, 1, cur))
    {
        lua_pushnil(L);
        return 1;
    }
    luaL_checktype(L, 2, LUA_TTABLE);
    int width = static_cast<int>(luaL_optinteger(L, 3, sizeof(void *)));
    lua_Integer n = luaL_len(L, 2);
    for (lua_Integer i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, 2, i);
        int64_t off = lua_tointeger(L, -1);
        lua_pop(L, 1);
        cur = static_cast<uintptr_t>(static_cast<int64_t>(cur) + off);
        if (i < n)
        {
            if (width == 4)
            {
                uint32_t next = 0;
                if (!Native::Read(cur, &next, 4) || next < 0x10000)
                {
                    lua_pushnil(L);
                    return 1;
                }
                cur = next;
            }
            else
            {
                uint64_t next = 0;
                if (!Native::Read(cur, &next, 8) || next < 0x10000)
                {
                    lua_pushnil(L);
                    return 1;
                }
                cur = static_cast<uintptr_t>(next);
            }
        }
    }
    lua_pushinteger(L, static_cast<lua_Integer>(cur));
    return 1;
}

int Mem_Patch(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr, &err))
    {
        lua_pushboolean(L, 0);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    std::vector<unsigned char> want;
    if (!ParseHexString(luaL_checkstring(L, 2), want))
    {
        lua_pushboolean(L, 0);
        lua_pushliteral(L, "Invalid hex bytes");
        return 2;
    }
    std::vector<unsigned char> orig(want.size());
    if (!Native::Read(addr, orig.data(), orig.size()))
    {
        lua_pushboolean(L, 0);
        lua_pushliteral(L, "Target address unreadable");
        return 2;
    }
    int prot = Native::Protection(addr, want.size());
    if (prot < 0 || !Native::Write(addr, want, prot))
    {
        lua_pushboolean(L, 0);
        lua_pushliteral(L, "Memory write failed");
        return 2;
    }
    std::lock_guard<std::mutex> lock(gPatchMtx);
    uint64_t id = gNextPatchId++;
    gPatches[id] = PatchRecord{id, addr, std::move(orig), std::move(want)};
    lua_pushboolean(L, 1);
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 2;
}

int Mem_Restore(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    uint64_t argVal = 0;
    if (lua_type(L, 1) == LUA_TNUMBER)
        argVal = static_cast<uint64_t>(lua_tointeger(L, 1));
    else
    {
        uintptr_t addr = 0;
        if (!ParseAddressArg(L, 1, addr))
        {
            lua_pushboolean(L, 0);
            return 1;
        }
        argVal = static_cast<uint64_t>(addr);
    }

    PatchRecord rec{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(gPatchMtx);
        auto byId = gPatches.find(argVal);
        if (byId != gPatches.end())
        {
            rec = byId->second;
            gPatches.erase(byId);
            found = true;
        }
        else
        {
            for (auto it = gPatches.begin(); it != gPatches.end(); ++it)
            {
                if (it->second.addr == static_cast<uintptr_t>(argVal))
                {
                    rec = it->second;
                    gPatches.erase(it);
                    found = true;
                    break;
                }
            }
        }
    }
    if (!found)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    int prot = Native::Protection(rec.addr, rec.original.size());
    bool ok = prot >= 0 && Native::Write(rec.addr, rec.original, prot);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int Mem_RestoreAll(lua_State *L)
{
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    std::vector<PatchRecord> list;
    {
        std::lock_guard<std::mutex> lock(gPatchMtx);
        for (const auto &kv : gPatches)
            list.push_back(kv.second);
        gPatches.clear();
    }
    int restored = 0;
    for (const auto &rec : list)
    {
        int prot = Native::Protection(rec.addr, rec.original.size());
        if (prot >= 0 && Native::Write(rec.addr, rec.original, prot))
            ++restored;
    }
    lua_pushinteger(L, restored);
    return 1;
}

int Mem_ListPatches(lua_State *L)
{
    std::lock_guard<std::mutex> lock(gPatchMtx);
    lua_createtable(L, static_cast<int>(gPatches.size()), 0);
    int idx = 1;
    for (const auto &kv : gPatches)
    {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, static_cast<lua_Integer>(kv.second.id)); lua_setfield(L, -2, "id");
        lua_pushinteger(L, static_cast<lua_Integer>(kv.second.addr)); lua_setfield(L, -2, "address");
        lua_pushinteger(L, static_cast<lua_Integer>(kv.second.patched.size())); lua_setfield(L, -2, "size");
        lua_rawseti(L, -2, idx++);
    }
    return 1;
}

int Mem_Prot(lua_State *L)
{
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr))
    {
        lua_pushnil(L);
        return 1;
    }
    int p = Native::Protection(addr, 4);
    if (p < 0)
    {
        lua_pushnil(L);
        return 1;
    }
    char out[4]{};
    out[0] = (p & 1) ? 'r' : '-';
    out[1] = (p & 2) ? 'w' : '-';
    out[2] = (p & 4) ? 'x' : '-';
    lua_pushstring(L, out);
    return 1;
}

int Mem_Status(lua_State *L)
{
    size_t nPatches = 0;
    {
        std::lock_guard<std::mutex> lock(gPatchMtx);
        nPatches = gPatches.size();
    }
    PushEngineSummary(L);
    lua_pushinteger(L, static_cast<lua_Integer>(nPatches));
    lua_setfield(L, -2, "active_patches");
    return 1;
}

// ---- Hook.* bindings ----
int Hook_Attach(lua_State *L)
{
    auto o = GetOpts(L);
    if (!o || !o->enableHooks || !o->vmMtx || !o->getLiveState)
    {
        lua_pushnil(L);
        lua_pushliteral(L, "Inline Hook.attach unavailable in one-shot run_lua; use Scripting tab or run_ui_lua.");
        return 2;
    }
    std::string err;
    if (!CanWrite(L, err))
    {
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    uintptr_t addr = 0;
    if (!ParseAddressArg(L, 1, addr, &err) || addr < 0x10000)
    {
        lua_pushnil(L);
        lua_pushstring(L, err.empty() ? "Invalid hook target" : err.c_str());
        return 2;
    }
    uint16_t mach = MachineAtAddress(addr);
    if (IsCrossIsaMachine(mach))
    {
        std::string msg = std::string("Cross-ISA inline hook unsupported: target module is ") +
                          NativeEngine::ElfMachineName(mach);
        lua_pushnil(L);
        lua_pushstring(L, msg.c_str());
        return 2;
    }
    bool hasBefore = lua_isfunction(L, 2);
    bool hasAfter = lua_isfunction(L, 3);
    if (!hasBefore && !hasAfter)
    {
        lua_pushnil(L);
        lua_pushliteral(L, "Hook.attach expects at least one callback function (onEnter / onLeave).");
        return 2;
    }

    int beforeRef = LUA_NOREF;
    int afterRef = LUA_NOREF;
    if (hasBefore)
    {
        lua_pushvalue(L, 2);
        beforeRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    if (hasAfter)
    {
        lua_pushvalue(L, 3);
        afterRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }

    auto rec = std::make_shared<HookRecord>();
    rec->ownerKey = L;
    rec->addr = addr;
    rec->beforeRef = beforeRef;
    rec->afterRef = afterRef;
    rec->opts = o;
    {
        std::lock_guard<std::mutex> lock(gHookMtx);
        rec->id = gNextHookId++;
        gHooks[rec->id] = rec;
    }

    auto dispatchSafe = [rec](Frida::HookContext &hctx, bool isAfter) {
        int cbRef = isAfter ? rec->afterRef : rec->beforeRef;
        if (cbRef == LUA_NOREF || !rec->opts || !rec->opts->vmMtx || !rec->opts->getLiveState)
            return;
        std::lock_guard<std::recursive_mutex> vlock(*rec->opts->vmMtx);
        lua_State *liveL = rec->opts->getLiveState();
        if (!liveL || liveL != rec->ownerKey)
            return;
        int top = lua_gettop(liveL);
        lua_rawgeti(liveL, LUA_REGISTRYINDEX, cbRef);
        if (!lua_isfunction(liveL, -1))
        {
            lua_settop(liveL, top);
            return;
        }

        lua_createtable(liveL, 0, 28);
        int tblIdx = lua_gettop(liveL);
        uint64_t origX[9]{};
        double origD[8]{};
        float origF[8]{};
        for (int i = 0; i < 9; ++i)
        {
            origX[i] = hctx.x[i];
            char k[4]{};
            snprintf(k, sizeof(k), "x%d", i);
            lua_pushinteger(liveL, static_cast<lua_Integer>(origX[i]));
            lua_setfield(liveL, tblIdx, k);
        }
        lua_pushinteger(liveL, static_cast<lua_Integer>(hctx.sp)); lua_setfield(liveL, tblIdx, "sp");
        lua_pushinteger(liveL, static_cast<lua_Integer>(hctx.lr)); lua_setfield(liveL, tblIdx, "lr");
        for (int i = 0; i < 8; ++i)
        {
            std::memcpy(&origD[i], &hctx.q[i * 2], sizeof(double));
            std::memcpy(&origF[i], &hctx.q[i * 2], sizeof(float));
            char dk[4]{}, fk[4]{};
            snprintf(dk, sizeof(dk), "d%d", i);
            snprintf(fk, sizeof(fk), "f%d", i);
            lua_pushnumber(liveL, origD[i]); lua_setfield(liveL, tblIdx, dk);
            lua_pushnumber(liveL, origF[i]); lua_setfield(liveL, tblIdx, fk);
        }
        uint64_t origRetX = hctx.returnX[0];
        double origRetD = 0.0;
        float origRetF = 0.f;
        if (isAfter)
        {
            std::memcpy(&origRetD, &hctx.returnQ[0], sizeof(double));
            std::memcpy(&origRetF, &hctx.returnQ[0], sizeof(float));
            lua_pushinteger(liveL, static_cast<lua_Integer>(origRetX)); lua_setfield(liveL, tblIdx, "ret");
            lua_pushnumber(liveL, origRetF); lua_setfield(liveL, tblIdx, "retFloat");
            lua_pushnumber(liveL, origRetD); lua_setfield(liveL, tblIdx, "retDouble");
        }

        // Duplicate table & fn so table survives lua_pcall: stack [fn, tbl] -> push fn, push tbl -> call 1
        lua_pushvalue(liveL, tblIdx - 1);
        lua_pushvalue(liveL, tblIdx);
        if (lua_pcall(liveL, 1, 0, 0) != LUA_OK)
        {
            const char *msg = lua_tostring(liveL, -1);
            EmitLog(rec->opts, std::string("[hook error] ") + (msg ? msg : "failed"));
            lua_settop(liveL, top);
            return;
        }

        if (!isAfter)
        {
            for (int i = 0; i < 9; ++i)
            {
                char k[4]{};
                snprintf(k, sizeof(k), "x%d", i);
                lua_getfield(liveL, tblIdx, k);
                if (lua_isinteger(liveL, -1))
                {
                    uint64_t nv = static_cast<uint64_t>(lua_tointeger(liveL, -1));
                    if (nv != origX[i])
                    {
                        hctx.x[i] = nv;
                        hctx.argsModified = true;
                    }
                }
                lua_pop(liveL, 1);
            }
            for (int i = 0; i < 8; ++i)
            {
                char dk[4]{}, fk[4]{};
                snprintf(dk, sizeof(dk), "d%d", i);
                snprintf(fk, sizeof(fk), "f%d", i);
                lua_getfield(liveL, tblIdx, dk);
                if (lua_isnumber(liveL, -1))
                {
                    double nv = lua_tonumber(liveL, -1);
                    if (nv != origD[i])
                    {
                        std::memcpy(&hctx.q[i * 2], &nv, sizeof(nv));
                        hctx.argsModified = true;
                    }
                }
                lua_pop(liveL, 1);
                lua_getfield(liveL, tblIdx, fk);
                if (lua_isnumber(liveL, -1))
                {
                    float nv = static_cast<float>(lua_tonumber(liveL, -1));
                    if (nv != origF[i])
                    {
                        std::memcpy(&hctx.q[i * 2], &nv, sizeof(nv));
                        hctx.argsModified = true;
                    }
                }
                lua_pop(liveL, 1);
            }
        }
        else
        {
            lua_getfield(liveL, tblIdx, "ret");
            if (lua_isinteger(liveL, -1))
            {
                uint64_t nv = static_cast<uint64_t>(lua_tointeger(liveL, -1));
                if (nv != origRetX)
                {
                    hctx.returnX[0] = nv;
                    hctx.retModified = true;
                }
            }
            lua_pop(liveL, 1);
            lua_getfield(liveL, tblIdx, "retFloat");
            if (lua_isnumber(liveL, -1))
            {
                float nv = static_cast<float>(lua_tonumber(liveL, -1));
                if (nv != origRetF)
                {
                    std::memcpy(&hctx.returnQ[0], &nv, sizeof(nv));
                    hctx.retModified = true;
                }
            }
            lua_pop(liveL, 1);
            lua_getfield(liveL, tblIdx, "retDouble");
            if (lua_isnumber(liveL, -1))
            {
                double nv = lua_tonumber(liveL, -1);
                if (nv != origRetD)
                {
                    std::memcpy(&hctx.returnQ[0], &nv, sizeof(nv));
                    hctx.retModified = true;
                }
            }
            lua_pop(liveL, 1);
        }
        lua_settop(liveL, top);
    };

    Frida::HookCallback beforeCb;
    Frida::HookCallback afterCb;
    if (hasBefore)
        beforeCb = [dispatchSafe](Frida::HookContext &ctx) { dispatchSafe(ctx, false); };
    if (hasAfter)
        afterCb = [dispatchSafe](Frida::HookContext &ctx) { dispatchSafe(ctx, true); };

    uint64_t fridaId = Frida::InstallRawHook(addr, std::move(beforeCb), std::move(afterCb));
    if (fridaId == 0)
    {
        {
            std::lock_guard<std::mutex> lock(gHookMtx);
            gHooks.erase(rec->id);
        }
        if (beforeRef != LUA_NOREF)
            luaL_unref(L, LUA_REGISTRYINDEX, beforeRef);
        if (afterRef != LUA_NOREF)
            luaL_unref(L, LUA_REGISTRYINDEX, afterRef);
        lua_pushnil(L);
        lua_pushliteral(L, "Frida::InstallRawHook failed at target address.");
        return 2;
    }
    rec->fridaId = fridaId;
    lua_pushinteger(L, static_cast<lua_Integer>(rec->id));
    return 1;
}

void UnrefHookCallbacks(const std::shared_ptr<HookRecord> &rec)
{
    if (!rec || !rec->opts || !rec->opts->vmMtx || !rec->opts->getLiveState)
        return;
    std::lock_guard<std::recursive_mutex> vlock(*rec->opts->vmMtx);
    lua_State *liveL = rec->opts->getLiveState();
    if (!liveL || liveL != rec->ownerKey)
        return;
    if (rec->beforeRef != LUA_NOREF)
    {
        luaL_unref(liveL, LUA_REGISTRYINDEX, rec->beforeRef);
        rec->beforeRef = LUA_NOREF;
    }
    if (rec->afterRef != LUA_NOREF)
    {
        luaL_unref(liveL, LUA_REGISTRYINDEX, rec->afterRef);
        rec->afterRef = LUA_NOREF;
    }
}

int Hook_Detach(lua_State *L)
{
    uint64_t id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
    std::shared_ptr<HookRecord> rec;
    {
        std::lock_guard<std::mutex> lock(gHookMtx);
        auto it = gHooks.find(id);
        if (it == gHooks.end())
        {
            lua_pushboolean(L, 0);
            return 1;
        }
        rec = it->second;
        gHooks.erase(it);
    }
    bool ok = rec && rec->fridaId ? Frida::RemoveHook(rec->fridaId) : false;
    UnrefHookCallbacks(rec);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int Hook_DetachAll(lua_State *L)
{
    ClearUniversalLuaHooks(L);
    return 0;
}

int Hook_List(lua_State *L)
{
    std::lock_guard<std::mutex> lock(gHookMtx);
    lua_createtable(L, static_cast<int>(gHooks.size()), 0);
    int idx = 1;
    for (const auto &kv : gHooks)
    {
        if (kv.second->ownerKey != L)
            continue;
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(kv.second->id)); lua_setfield(L, -2, "id");
        lua_pushinteger(L, static_cast<lua_Integer>(kv.second->addr)); lua_setfield(L, -2, "address");
        lua_rawseti(L, -2, idx++);
    }
    return 1;
}

// ---- UE.* Unreal Engine 4/5 bridge ----
int RunUnrealToolLua(lua_State *L, const std::string &toolName, const Json &args)
{
    auto o = GetOpts(L);
    Config cfg;
    cfg.tools = true;
    cfg.expertTools = true;
    cfg.manualActions = true;
    cfg.readOnly = !(o && o->allowWrites && o->allowWrites());
    std::atomic<bool> cancel{false};
    try
    {
        Json res = Core::Unreal::ExecuteUnrealTool(toolName, args, cfg, cancel);
        PushJsonToLua(L, res);
        return 1;
    }
    catch (const std::exception &e)
    {
        lua_pushnil(L);
        lua_pushstring(L, e.what());
        return 2;
    }
}

int UE_Status(lua_State *L) { return RunUnrealToolLua(L, "ue_status", Json::object()); }
int UE_Scan(lua_State *L)
{
    bool force = lua_toboolean(L, 1) != 0;
    return RunUnrealToolLua(L, "ue_scan", {{"force", force}});
}
int UE_World(lua_State *L) { return RunUnrealToolLua(L, "ue_world", Json::object()); }
int UE_Search(lua_State *L)
{
    std::string q = luaL_optstring(L, 1, "");
    int lim = static_cast<int>(luaL_optinteger(L, 2, 40));
    return RunUnrealToolLua(L, "ue_search", {{"query", q}, {"limit", lim}});
}
int UE_Inspect(lua_State *L)
{
    std::string cls = luaL_checkstring(L, 1);
    return RunUnrealToolLua(L, "ue_inspect", {{"class", cls}});
}
int UE_FindObjects(lua_State *L)
{
    std::string cls = luaL_optstring(L, 1, "");
    int lim = static_cast<int>(luaL_optinteger(L, 2, 40));
    return RunUnrealToolLua(L, "ue_find_objects", {{"class", cls}, {"limit", lim}});
}
int UE_ReadProps(lua_State *L)
{
    uintptr_t addr = 0;
    std::string err;
    if (!ParseAddressArg(L, 1, addr, &err))
        return luaL_error(L, "%s", err.c_str());
    std::string flt = luaL_optstring(L, 2, "");
    Json args = {{"address", HexStr(addr)}};
    if (!flt.empty())
    {
        args["property"] = flt;
        args["filter"] = flt;
    }
    return RunUnrealToolLua(L, "ue_read_props", args);
}
int UE_WriteProp(lua_State *L)
{
    uintptr_t addr = 0;
    std::string err;
    if (!ParseAddressArg(L, 1, addr, &err))
        return luaL_error(L, "%s", err.c_str());
    std::string prop = luaL_checkstring(L, 2);
    Json val = LuaToJsonValue(L, 3);
    return RunUnrealToolLua(L, "ue_write_prop", {{"address", HexStr(addr)}, {"property", prop}, {"value", val}});
}
int UE_Invoke(lua_State *L)
{
    uintptr_t addr = 0;
    std::string err;
    if (!ParseAddressArg(L, 1, addr, &err))
        return luaL_error(L, "%s", err.c_str());
    std::string fn = luaL_checkstring(L, 2);
    Json params = lua_istable(L, 3) ? LuaToJsonValue(L, 3) : Json::object();
    return RunUnrealToolLua(L, "ue_invoke", {{"address", HexStr(addr)}, {"function", fn}, {"args", params}});
}
int UE_Dump(lua_State *L)
{
    std::string dir = luaL_optstring(L, 1, "");
    Json args = Json::object();
    if (!dir.empty())
        args["dir"] = dir;
    return RunUnrealToolLua(L, "ue_dump", args);
}
} // namespace

void RegisterUniversalLuaApis(lua_State *L, const LuaNativeOptions &opts)
{
    if (!L)
        return;

    if (luaL_newmetatable(L, kOptMeta))
    {
        lua_pushcfunction(L, OptHolderGC);
        lua_setfield(L, -2, "__gc");
    }
    lua_pop(L, 1);

    void *mem = lua_newuserdatauv(L, sizeof(OptHolder), 0);
    auto *holder = new (mem) OptHolder{std::make_shared<LuaNativeOptions>(opts)};
    (void)holder;
    luaL_setmetatable(L, kOptMeta);
    lua_setfield(L, LUA_REGISTRYINDEX, kOptKey);

    // Native table
    lua_newtable(L);
    lua_pushcfunction(L, Native_Engine); lua_setfield(L, -2, "engine");
    lua_pushcfunction(L, Native_Refresh); lua_setfield(L, -2, "refresh");
    lua_pushcfunction(L, Native_Libs); lua_setfield(L, -2, "libs");
    lua_pushcfunction(L, Native_Select); lua_setfield(L, -2, "select");
    lua_pushcfunction(L, Native_Base); lua_setfield(L, -2, "base");
    lua_pushcfunction(L, Native_Size); lua_setfield(L, -2, "size");
    lua_pushcfunction(L, Native_Arch); lua_setfield(L, -2, "arch");
    lua_pushcfunction(L, Native_Symbol); lua_setfield(L, -2, "symbol");
    lua_pushcfunction(L, Native_Symbols); lua_setfield(L, -2, "symbols");
    lua_pushcfunction(L, Native_Aob); lua_setfield(L, -2, "aob");
    lua_pushcfunction(L, Native_AobRange); lua_setfield(L, -2, "aobRange");
    lua_pushcfunction(L, Native_Call); lua_setfield(L, -2, "call");
    lua_setglobal(L, "Native");

    // Memory table
    lua_newtable(L);
    lua_pushcfunction(L, MemReadScalar<int8_t>); lua_setfield(L, -2, "readI8");
    lua_pushcfunction(L, MemReadScalar<uint8_t>); lua_setfield(L, -2, "readU8");
    lua_pushcfunction(L, MemReadScalar<int16_t>); lua_setfield(L, -2, "readI16");
    lua_pushcfunction(L, MemReadScalar<uint16_t>); lua_setfield(L, -2, "readU16");
    lua_pushcfunction(L, MemReadScalar<int32_t>); lua_setfield(L, -2, "readI32");
    lua_pushcfunction(L, MemReadScalar<int32_t>); lua_setfield(L, -2, "readInt");
    lua_pushcfunction(L, MemReadScalar<uint32_t>); lua_setfield(L, -2, "readU32");
    lua_pushcfunction(L, MemReadScalar<int64_t>); lua_setfield(L, -2, "readI64");
    lua_pushcfunction(L, MemReadScalar<uint64_t>); lua_setfield(L, -2, "readU64");
    lua_pushcfunction(L, (MemReadScalar<float, true>)); lua_setfield(L, -2, "readF32");
    lua_pushcfunction(L, (MemReadScalar<float, true>)); lua_setfield(L, -2, "readFloat");
    lua_pushcfunction(L, (MemReadScalar<double, true>)); lua_setfield(L, -2, "readF64");
    lua_pushcfunction(L, (MemReadScalar<double, true>)); lua_setfield(L, -2, "readDouble");
    lua_pushcfunction(L, Mem_ReadPtr); lua_setfield(L, -2, "readPtr");
    lua_pushcfunction(L, Mem_ReadBytes); lua_setfield(L, -2, "readBytes");
    lua_pushcfunction(L, Mem_ReadHex); lua_setfield(L, -2, "readHex");
    lua_pushcfunction(L, Mem_ReadCString); lua_setfield(L, -2, "readCString");
    lua_pushcfunction(L, Mem_ReadCString); lua_setfield(L, -2, "readString");
    lua_pushcfunction(L, Mem_ReadUtf16); lua_setfield(L, -2, "readUtf16");

    lua_pushcfunction(L, MemWriteScalar<int8_t>); lua_setfield(L, -2, "writeI8");
    lua_pushcfunction(L, MemWriteScalar<uint8_t>); lua_setfield(L, -2, "writeU8");
    lua_pushcfunction(L, MemWriteScalar<int16_t>); lua_setfield(L, -2, "writeI16");
    lua_pushcfunction(L, MemWriteScalar<uint16_t>); lua_setfield(L, -2, "writeU16");
    lua_pushcfunction(L, MemWriteScalar<int32_t>); lua_setfield(L, -2, "writeI32");
    lua_pushcfunction(L, MemWriteScalar<int32_t>); lua_setfield(L, -2, "writeInt");
    lua_pushcfunction(L, MemWriteScalar<uint32_t>); lua_setfield(L, -2, "writeU32");
    lua_pushcfunction(L, MemWriteScalar<int64_t>); lua_setfield(L, -2, "writeI64");
    lua_pushcfunction(L, MemWriteScalar<uint64_t>); lua_setfield(L, -2, "writeU64");
    lua_pushcfunction(L, (MemWriteScalar<float, true>)); lua_setfield(L, -2, "writeF32");
    lua_pushcfunction(L, (MemWriteScalar<float, true>)); lua_setfield(L, -2, "writeFloat");
    lua_pushcfunction(L, (MemWriteScalar<double, true>)); lua_setfield(L, -2, "writeF64");
    lua_pushcfunction(L, (MemWriteScalar<double, true>)); lua_setfield(L, -2, "writeDouble");
    lua_pushcfunction(L, Mem_WritePtr); lua_setfield(L, -2, "writePtr");
    lua_pushcfunction(L, Mem_WriteBytes); lua_setfield(L, -2, "writeBytes");
    lua_pushcfunction(L, Mem_WriteHex); lua_setfield(L, -2, "writeHex");
    lua_pushcfunction(L, Mem_WriteCString); lua_setfield(L, -2, "writeCString");

    lua_pushcfunction(L, Mem_PtrChain); lua_setfield(L, -2, "ptrChain");
    lua_pushcfunction(L, Mem_Patch); lua_setfield(L, -2, "patch");
    lua_pushcfunction(L, Mem_Restore); lua_setfield(L, -2, "restore");
    lua_pushcfunction(L, Mem_RestoreAll); lua_setfield(L, -2, "restoreAll");
    lua_pushcfunction(L, Mem_ListPatches); lua_setfield(L, -2, "listPatches");
    lua_pushcfunction(L, Mem_Prot); lua_setfield(L, -2, "prot");
    lua_pushcfunction(L, Mem_Status); lua_setfield(L, -2, "status");
    lua_setglobal(L, "Memory");

    // Hook table
    lua_newtable(L);
    lua_pushcfunction(L, Hook_Attach); lua_setfield(L, -2, "attach");
    lua_pushcfunction(L, Hook_Detach); lua_setfield(L, -2, "detach");
    lua_pushcfunction(L, Hook_DetachAll); lua_setfield(L, -2, "detachAll");
    lua_pushcfunction(L, Hook_List); lua_setfield(L, -2, "list");
    lua_setglobal(L, "Hook");

    // UE table
    lua_newtable(L);
    lua_pushcfunction(L, UE_Status); lua_setfield(L, -2, "status");
    lua_pushcfunction(L, UE_Scan); lua_setfield(L, -2, "scan");
    lua_pushcfunction(L, UE_World); lua_setfield(L, -2, "world");
    lua_pushcfunction(L, UE_Search); lua_setfield(L, -2, "search");
    lua_pushcfunction(L, UE_Inspect); lua_setfield(L, -2, "inspect");
    lua_pushcfunction(L, UE_FindObjects); lua_setfield(L, -2, "findObjects");
    lua_pushcfunction(L, UE_ReadProps); lua_setfield(L, -2, "readProps");
    lua_pushcfunction(L, UE_WriteProp); lua_setfield(L, -2, "writeProp");
    lua_pushcfunction(L, UE_Invoke); lua_setfield(L, -2, "invoke");
    lua_pushcfunction(L, UE_Dump); lua_setfield(L, -2, "dump");
    lua_setglobal(L, "UE");
}

void ClearUniversalLuaHooks(lua_State *ownerKey)
{
    if (!ownerKey)
        return;
    std::vector<std::shared_ptr<HookRecord>> mine;
    {
        std::lock_guard<std::mutex> lock(gHookMtx);
        for (auto it = gHooks.begin(); it != gHooks.end();)
        {
            if (it->second && it->second->ownerKey == ownerKey)
            {
                mine.push_back(it->second);
                it = gHooks.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    for (const auto &rec : mine)
    {
        if (rec->fridaId)
            Frida::RemoveHook(rec->fridaId);
        UnrefHookCallbacks(rec);
    }
}

void RestoreAllUniversalPatches()
{
    std::vector<PatchRecord> list;
    {
        std::lock_guard<std::mutex> lock(gPatchMtx);
        for (const auto &kv : gPatches)
            list.push_back(kv.second);
        gPatches.clear();
    }
    for (const auto &rec : list)
    {
        int prot = Native::Protection(rec.addr, rec.original.size());
        if (prot >= 0)
            Native::Write(rec.addr, rec.original, prot);
    }
}
} // namespace Core
