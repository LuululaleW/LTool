// app/src/main/jni/Tool/ScriptEngine.cpp
#include "Tool/ScriptEngine.h"
#include "Tool/Core/Internal.h"
#include "Tool/Core/LuaNativeApi.h"
#include "Tool/Core/Native.h"
#include "Tool/Frida.h"
#include "Tool/ReferenceFeatures.h"
#include "Tool/WorkspaceUI.h"
#include "Tool/Tool.h"
#include "Il2cpp/Il2cpp.h"
#include "Il2cpp/il2cpp-class.h"
#include "Il2cpp/il2cpp-tabledefs.h"
#include "KittyMemory/KittyMemory.h"
#include "KittyMemory/MemoryPatch.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C"
{
#include "Tool/Core/vendor/lua/src/lauxlib.h"
#include "Tool/Core/vendor/lua/src/lua.h"
#include "Tool/Core/vendor/lua/src/lualib.h"
}

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject *(*il2cpp_gchandle_get_target)(Il2CppGCHandle);
extern bool (*il2cpp_class_is_assignable_from)(Il2CppClass *, Il2CppClass *);
extern Il2CppType *(*il2cpp_class_enum_basetype)(Il2CppClass *);
extern PropertyInfo *(*il2cpp_class_get_property_from_name)(Il2CppClass *, const char *);
extern Il2CppClass *(*il2cpp_class_get_element_class)(Il2CppClass *);

namespace ScriptEngine
{
namespace
{
    constexpr size_t kMaxVmMemory = 64 * 1024 * 1024;
    constexpr size_t kMaxLogs = 4096;
    constexpr size_t kMaxPopups = 32;
    constexpr size_t kMaxPatches = 1024;
    constexpr size_t kMaxPatchBytes = 4096;
    constexpr size_t kMaxHooks = 256;

    const char *kMetaClass = "LibTool.Class";
    const char *kMetaType = "LibTool.Type";
    const char *kMetaObject = "LibTool.Object";
    const char *kMetaMethod = "LibTool.Method";

    struct ClassBox { Il2CppClass *klass = nullptr; };
    struct TypeBox { Il2CppType *type = nullptr; };
    struct ObjectBox
    {
        Il2CppGCHandle handle = 0;
        Il2CppObject *raw = nullptr;
        Il2CppObject *get() const
        {
            if (handle && il2cpp_gchandle_get_target)
                return il2cpp_gchandle_get_target(handle);
            return raw;
        }
    };
    struct MethodBox
    {
        MethodInfo *method = nullptr;
        Il2CppGCHandle instanceHandle = 0;
        Il2CppObject *instanceRaw = nullptr;
        Il2CppObject *instance() const
        {
            if (instanceHandle && il2cpp_gchandle_get_target)
                return il2cpp_gchandle_get_target(instanceHandle);
            return instanceRaw;
        }
    };

    struct ScriptPatchRecord
    {
        uintptr_t address = 0;
        std::vector<uint8_t> original;
        std::vector<uint8_t> replacement;
        bool active = false;
    };

    struct ScriptHookRecord
    {
        uint64_t fridaId = 0;
        MethodInfo *method = nullptr;
        int beforeRef = LUA_NOREF;
        int afterRef = LUA_NOREF;
    };

    struct StateHolder
    {
        std::recursive_mutex vmMtx;
        lua_State *L = nullptr;
        size_t allocated = 0;
        std::atomic<bool> *activeCancel = nullptr;
        std::chrono::steady_clock::time_point deadline{};
        bool hasDeadline = false;
        bool allowChanges = false;
        int updateRef = LUA_NOREF;
        thread_local static int renderThreadFlag;

        std::mutex logMtx;
        std::deque<std::string> logs;

        std::mutex popupMtx;
        std::deque<PopupMessage> popups;

        std::mutex patchMtx;
        uint64_t nextPatchId = 1;
        std::map<uint64_t, ScriptPatchRecord> patches;

        std::mutex hookMtx;
        uint64_t nextScriptHookId = 1;
        std::map<uint64_t, ScriptHookRecord> hooks;
    };

    thread_local int StateHolder::renderThreadFlag = 0;

    StateHolder &Host()
    {
        static auto *h = new StateHolder;
        return *h;
    }

    void *LuaAlloc(void *, void *ptr, size_t oldSize, size_t newSize)
    {
        auto &h = Host();
        if (!ptr) oldSize = 0;
        if (!newSize)
        {
            h.allocated -= std::min(h.allocated, oldSize);
            std::free(ptr);
            return nullptr;
        }
        size_t base = h.allocated - std::min(h.allocated, oldSize);
        if (newSize > kMaxVmMemory || base > kMaxVmMemory - newSize)
            return nullptr;
        void *out = std::realloc(ptr, newSize);
        if (out)
            h.allocated = base + newSize;
        return out;
    }

    void LuaTimeoutHook(lua_State *L, lua_Debug *)
    {
        auto &h = Host();
        if (h.activeCancel && h.activeCancel->load())
            luaL_error(L, "Script execution cancelled.");
        if (h.hasDeadline && std::chrono::steady_clock::now() > h.deadline)
            luaL_error(L, "Script call exceeded 5-second budget.");
    }

    void PushLog(const std::string &msg)
    {
        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.logMtx);
        if (h.logs.size() >= kMaxLogs)
            h.logs.pop_front();
        h.logs.push_back(msg);
    }

    std::string ValidScriptPath(const std::string &stem)
    {
        if (stem.empty() || stem.size() > 64 ||
            stem.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
            throw std::runtime_error("Script name: 1..64 letters, digits, '_' or '-'.");
        auto base = Core::PrivateDirectory();
        if (base.empty())
            throw std::runtime_error("Private storage unavailable.");
        std::string dir = base + "/scripts";
        if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
            throw std::runtime_error("Could not create scripts directory.");
        return dir + "/" + stem + ".lua";
    }

    void PushClass(lua_State *L, Il2CppClass *klass);
    void PushType(lua_State *L, Il2CppType *type);
    void PushObject(lua_State *L, Il2CppObject *obj);
    void PushMethod(lua_State *L, MethodInfo *method, Il2CppObject *instance);

    Il2CppClass *CheckClass(lua_State *L, int idx)
    {
        auto *b = static_cast<ClassBox *>(luaL_checkudata(L, idx, kMetaClass));
        if (!b || !b->klass) luaL_error(L, "Invalid Class");
        return b->klass;
    }

    TypeBox *TestType(lua_State *L, int idx)
    {
        return static_cast<TypeBox *>(luaL_testudata(L, idx, kMetaType));
    }

    ObjectBox *TestObject(lua_State *L, int idx)
    {
        return static_cast<ObjectBox *>(luaL_testudata(L, idx, kMetaObject));
    }

    MethodBox *TestMethod(lua_State *L, int idx)
    {
        return static_cast<MethodBox *>(luaL_testudata(L, idx, kMetaMethod));
    }

    ClassBox *TestClass(lua_State *L, int idx)
    {
        return static_cast<ClassBox *>(luaL_testudata(L, idx, kMetaClass));
    }

    bool ParseUint64(lua_State *L, int idx, uint64_t &out)
    {
        if (lua_isinteger(L, idx))
        {
            out = static_cast<uint64_t>(lua_tointeger(L, idx));
            return true;
        }
        if (lua_isnumber(L, idx))
        {
            out = static_cast<uint64_t>(lua_tonumber(L, idx));
            return true;
        }
        if (lua_type(L, idx) == LUA_TSTRING)
        {
            const char *s = lua_tostring(L, idx);
            if (!s || !*s) return false;
            try {
                size_t end = 0;
                out = std::stoull(s, &end, 0);
                return end == std::strlen(s);
            } catch (...) {
                return false;
            }
        }
        return false;
    }

    std::string ValueToString(lua_State *L, int idx)
    {
        idx = lua_absindex(L, idx);
        if (lua_type(L, idx) == LUA_TSTRING)
            return lua_tostring(L, idx);
        lua_getglobal(L, "tostring");
        if (lua_isfunction(L, -1))
        {
            lua_pushvalue(L, idx);
            if (lua_pcall(L, 1, 1, 0) == LUA_OK)
            {
                const char *s = lua_tostring(L, -1);
                std::string res = s ? s : "";
                lua_pop(L, 1);
                return res;
            }
            lua_pop(L, 1);
        }
        else
        {
            lua_pop(L, 1);
        }
        return luaL_typename(L, idx);
    }

    void PushIl2CppValue(lua_State *L, Il2CppObject *valObj, Il2CppType *type)
    {
        if (!valObj)
        {
            lua_pushnil(L);
            return;
        }
        if (!type)
            type = Il2cpp::GetClassType(valObj->klass);
        if (!type)
        {
            PushObject(L, valObj);
            return;
        }
        if (type->type == IL2CPP_TYPE_STRING)
        {
            auto s = reinterpret_cast<Il2CppString *>(valObj)->to_string();
            lua_pushlstring(L, s.data(), s.size());
            return;
        }
        if (type->type == IL2CPP_TYPE_BOOLEAN)
        {
            lua_pushboolean(L, Il2cpp::GetUnboxedValue<bool>(valObj) ? 1 : 0);
            return;
        }
        if (type->type == IL2CPP_TYPE_I1) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<int8_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_U1) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<uint8_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_I2) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<int16_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_U2) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<uint16_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_CHAR)
        {
            uint16_t ch = Il2cpp::GetUnboxedValue<uint16_t>(valObj);
            std::string utf8;
            if (ch < 0x80) utf8.push_back(static_cast<char>(ch));
            else if (ch < 0x800) { utf8.push_back(static_cast<char>(0xC0 | (ch >> 6))); utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F))); }
            else { utf8.push_back(static_cast<char>(0xE0 | (ch >> 12))); utf8.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F))); utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F))); }
            lua_pushlstring(L, utf8.data(), utf8.size());
            return;
        }
        if (type->type == IL2CPP_TYPE_I4) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<int32_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_U4) { lua_pushinteger(L, static_cast<lua_Integer>(Il2cpp::GetUnboxedValue<uint32_t>(valObj))); return; }
        if (type->type == IL2CPP_TYPE_I8 || type->type == IL2CPP_TYPE_I) { lua_pushinteger(L, Il2cpp::GetUnboxedValue<int64_t>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_U8 || type->type == IL2CPP_TYPE_U)
        {
            uint64_t v = Il2cpp::GetUnboxedValue<uint64_t>(valObj);
            if (v > static_cast<uint64_t>(std::numeric_limits<lua_Integer>::max()))
            {
                std::string s = std::to_string(v);
                lua_pushlstring(L, s.data(), s.size());
            }
            else
            {
                lua_pushinteger(L, static_cast<lua_Integer>(v));
            }
            return;
        }
        if (type->type == IL2CPP_TYPE_R4) { lua_pushnumber(L, Il2cpp::GetUnboxedValue<float>(valObj)); return; }
        if (type->type == IL2CPP_TYPE_R8) { lua_pushnumber(L, Il2cpp::GetUnboxedValue<double>(valObj)); return; }
        if (type->isEnum())
        {
            auto *baseType = il2cpp_class_enum_basetype ? il2cpp_class_enum_basetype(type->getClass()) : nullptr;
            if (baseType && (baseType->type == IL2CPP_TYPE_I8 || baseType->type == IL2CPP_TYPE_U8))
                lua_pushinteger(L, Il2cpp::GetUnboxedValue<int64_t>(valObj));
            else
                lua_pushinteger(L, Il2cpp::GetUnboxedValue<int32_t>(valObj));
            return;
        }
        PushObject(L, valObj);
    }

    Il2CppObject *LuaToBoxedParam(lua_State *L, int idx, Il2CppType *type, std::string &errOut)
    {
        if (!type) { errOut = "Missing parameter type."; return nullptr; }
        Il2CppClass *klass = type->getClass();
        int ltype = lua_type(L, idx);
        if (ltype == LUA_TNIL)
        {
            if (type->isValueType()) { errOut = "Cannot pass nil for value type."; return nullptr; }
            return nullptr;
        }
        if (type->type == IL2CPP_TYPE_STRING)
        {
            if (ltype != LUA_TSTRING) { errOut = "Expected string."; return nullptr; }
            return reinterpret_cast<Il2CppObject *>(Il2cpp::NewString(lua_tostring(L, idx)));
        }
        if (type->type == IL2CPP_TYPE_BOOLEAN)
        {
            bool v = (ltype == LUA_TBOOLEAN) ? (lua_toboolean(L, idx) != 0)
                   : (ltype == LUA_TSTRING && (std::string(lua_tostring(L, idx)) == "true" || std::string(lua_tostring(L, idx)) == "True"));
            if (ltype != LUA_TBOOLEAN && ltype != LUA_TSTRING) { errOut = "Expected boolean."; return nullptr; }
            return ValueType<uint8_t>{static_cast<uint8_t>(v ? 1 : 0)}.box(klass);
        }
        if (type->isEnum())
        {
            if (ltype == LUA_TNUMBER)
            {
                lua_Integer iv = lua_tointeger(L, idx);
                return ValueType<int32_t>{static_cast<int32_t>(iv)}.box(klass);
            }
            if (ltype == LUA_TSTRING && klass)
            {
                auto *f = klass->getField(lua_tostring(L, idx));
                if (!f) { errOut = "Unknown enum field."; return nullptr; }
                int32_t val = 0;
                Il2cpp::GetFieldStaticValue(f, &val);
                return ValueType<int32_t>{val}.box(klass);
            }
            if (auto *ob = TestObject(L, idx))
            {
                if (ob->get() && (!klass || ob->get()->klass == klass)) return ob->get();
            }
            errOut = "Expected enum integer, name or boxed value.";
            return nullptr;
        }
        if (type->type == IL2CPP_TYPE_CHAR)
        {
            const char *s = lua_tostring(L, idx);
            if (!s || !*s) { errOut = "Expected non-empty char string."; return nullptr; }
            return ValueType<uint16_t>{static_cast<uint16_t>(static_cast<unsigned char>(s[0]))}.box(klass);
        }
        if (type->type == IL2CPP_TYPE_I1 || type->type == IL2CPP_TYPE_U1 ||
            type->type == IL2CPP_TYPE_I2 || type->type == IL2CPP_TYPE_U2 ||
            type->type == IL2CPP_TYPE_I4 || type->type == IL2CPP_TYPE_U4 ||
            type->type == IL2CPP_TYPE_I8 || type->type == IL2CPP_TYPE_U8 ||
            type->type == IL2CPP_TYPE_I || type->type == IL2CPP_TYPE_U)
        {
            if (ltype == LUA_TNUMBER)
            {
                if (type->type == IL2CPP_TYPE_U8 || type->type == IL2CPP_TYPE_U)
                {
                    uint64_t v = static_cast<uint64_t>(lua_tointeger(L, idx));
                    return ValueType<uint64_t>{v}.box(klass);
                }
                if (type->type == IL2CPP_TYPE_I8 || type->type == IL2CPP_TYPE_I)
                {
                    int64_t v = static_cast<int64_t>(lua_tointeger(L, idx));
                    return ValueType<int64_t>{v}.box(klass);
                }
                int64_t v = static_cast<int64_t>(lua_isinteger(L, idx) ? lua_tointeger(L, idx) : static_cast<lua_Integer>(lua_tonumber(L, idx)));
                switch (type->type)
                {
                    case IL2CPP_TYPE_I1: return ValueType<int8_t>{static_cast<int8_t>(v)}.box(klass);
                    case IL2CPP_TYPE_U1: return ValueType<uint8_t>{static_cast<uint8_t>(v)}.box(klass);
                    case IL2CPP_TYPE_I2: return ValueType<int16_t>{static_cast<int16_t>(v)}.box(klass);
                    case IL2CPP_TYPE_U2: return ValueType<uint16_t>{static_cast<uint16_t>(v)}.box(klass);
                    case IL2CPP_TYPE_U4: return ValueType<uint32_t>{static_cast<uint32_t>(v)}.box(klass);
                    default: return ValueType<int32_t>{static_cast<int32_t>(v)}.box(klass);
                }
            }
            if (ltype == LUA_TSTRING && (type->type == IL2CPP_TYPE_U8 || type->type == IL2CPP_TYPE_I8))
            {
                uint64_t v = 0;
                if (ParseUint64(L, idx, v))
                    return ValueType<uint64_t>{v}.box(klass);
            }
            errOut = std::string("Expected integer for ") + (type->getName() ? type->getName() : "?");
            return nullptr;
        }
        if (type->type == IL2CPP_TYPE_R4)
        {
            if (ltype != LUA_TNUMBER) { errOut = "Expected float number."; return nullptr; }
            return ValueType<float>{static_cast<float>(lua_tonumber(L, idx))}.box(klass);
        }
        if (type->type == IL2CPP_TYPE_R8)
        {
            if (ltype != LUA_TNUMBER) { errOut = "Expected double number."; return nullptr; }
            return ValueType<double>{static_cast<double>(lua_tonumber(L, idx))}.box(klass);
        }
        if (auto *ob = TestObject(L, idx))
        {
            auto *target = ob->get();
            if (!target) { errOut = "Referenced object was collected or null."; return nullptr; }
            if (klass && il2cpp_class_is_assignable_from && !il2cpp_class_is_assignable_from(klass, target->klass))
            {
                errOut = "Object is not assignable to expected parameter class.";
                return nullptr;
            }
            return target;
        }
        errOut = std::string("Unsupported Lua argument for type ") + (type->getName() ? type->getName() : "<unknown>");
        return nullptr;
    }

    int InvokeMethodImpl(lua_State *L, MethodInfo *method, Il2CppObject *boundInstance, int firstArgIdx)
    {
        if (!method) return luaL_error(L, "Invalid method.");
        if (!Il2cpp::EnsureAttached()) return luaL_error(L, "IL2CPP thread unavailable.");
        bool isStatic = Il2cpp::GetIsMethodStatic(method);
        void *recv = nullptr;
        int argIdx = firstArgIdx;
        int top = lua_gettop(L);

        if (!isStatic)
        {
            if (boundInstance)
            {
                // Tolerate redundant colon self if caller passed method:invoke(obj, ...)
                if (argIdx <= top)
                {
                    if (auto *ob = TestObject(L, argIdx))
                    {
                        if (ob->get() == boundInstance)
                            ++argIdx;
                    }
                    else if (TestMethod(L, argIdx) && std::strcmp(method->getName(), ".ctor") != 0)
                    {
                        // ignore accidental colon self on Method? only if arg count matches
                    }
                }
                recv = Il2cpp::GetClassType(boundInstance->klass)->isValueType() ? Il2cpp::GetUnboxedValue(boundInstance)
                                                                                 : static_cast<void *>(boundInstance);
            }
            else
            {
                if (argIdx > top) return luaL_error(L, "Instance method requires receiver as first argument.");
                auto *ob = TestObject(L, argIdx++);
                if (!ob || !ob->get()) return luaL_error(L, "Invalid receiver Object.");
                auto *o = ob->get();
                if (method->getClass() && il2cpp_class_is_assignable_from &&
                    !il2cpp_class_is_assignable_from(method->getClass(), o->klass))
                    return luaL_error(L, "Receiver object class is incompatible.");
                recv = Il2cpp::GetClassType(o->klass)->isValueType() ? Il2cpp::GetUnboxedValue(o) : static_cast<void *>(o);
            }
        }

        auto params = method->getParamsInfo();
        int supplied = top - argIdx + 1;
        if (supplied != static_cast<int>(params.size()))
            return luaL_error(L, "Expected %d arguments for %s, got %d.", static_cast<int>(params.size()), method->getName(), supplied);

        std::vector<Il2CppObject *> boxed(params.size(), nullptr);
        std::vector<std::shared_ptr<Il2CppObject>> owners;
        for (size_t i = 0; i < params.size(); ++i)
        {
            std::string err;
            boxed[i] = LuaToBoxedParam(L, argIdx + static_cast<int>(i), params[i].second, err);
            if (!err.empty())
                return luaL_error(L, "Arg %zu: %s", i + 1, err.c_str());
            if (boxed[i]) owners.push_back(Il2cpp::GC::RetainObject(boxed[i]));
        }

        Il2CppException *exc = nullptr;
        Il2CppObject *res = Il2cpp::RuntimeInvokeConvertArgs(
            method, recv, boxed.empty() ? nullptr : boxed.data(), static_cast<int>(boxed.size()), &exc);
        if (exc)
            return luaL_error(L, "Managed exception in %s", method->getName());
        auto *retType = Il2cpp::GetMethodReturnType(method);
        if (!retType || retType->type == IL2CPP_TYPE_VOID)
        {
            lua_pushnil(L);
            return 1;
        }
        PushIl2CppValue(L, res, retType);
        return 1;
    }

    // ---- Class userdata ----
    int Class_ToString(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        lua_pushfstring(L, "Class(%s)", k->getFullName().c_str());
        return 1;
    }

    int Class_Method(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        const char *name = luaL_checkstring(L, 2);
        int count = lua_isnoneornil(L, 3) ? -1 : static_cast<int>(luaL_checkinteger(L, 3));
        auto *m = Il2cpp::GetClassMethod(k, name, count);
        if (!m && count == -1)
        {
            for (auto *cand : k->getMethods(nullptr, true))
            {
                if (cand->getName() && std::strcmp(cand->getName(), name) == 0) { m = cand; break; }
            }
        }
        if (!m) { lua_pushnil(L); return 1; }
        PushMethod(L, m, nullptr);
        return 1;
    }

    int Class_FindObjects(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        auto objs = Il2cpp::GC::FindObjects(k);
        lua_createtable(L, static_cast<int>(objs.size()), 0);
        for (size_t i = 0; i < objs.size(); ++i)
        {
            PushObject(L, objs[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    int Class_NewArray(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        lua_Integer len = luaL_checkinteger(L, 2);
        if (len < 0 || len > 1000000) return luaL_error(L, "Invalid array length.");
        auto *arr = Il2cpp::ArrayNew(k, static_cast<il2cpp_array_size_t>(len));
        if (!arr) return luaL_error(L, "Array allocation failed.");
        PushObject(L, reinterpret_cast<Il2CppObject *>(arr));
        return 1;
    }

    int Class_NewInstance(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        int nargs = lua_gettop(L) - 1;
        auto *obj = k->New();
        if (!obj) return luaL_error(L, "Failed to allocate %s", k->getName());
        auto owner = Il2cpp::GC::RetainObject(obj);
        if (nargs > 0)
        {
            auto *ctor = Il2cpp::GetClassMethod(k, ".ctor", nargs);
            if (!ctor) return luaL_error(L, "No matching .ctor with %d arguments", nargs);
            InvokeMethodImpl(L, ctor, obj, 2);
            lua_pop(L, 1);
        }
        else if (auto *ctor0 = Il2cpp::GetClassMethod(k, ".ctor", 0))
        {
            Il2CppException *exc = nullptr;
            Il2cpp::RuntimeInvokeConvertArgs(ctor0, obj, nullptr, 0, &exc);
            if (exc) return luaL_error(L, "Constructor raised managed exception.");
        }
        PushObject(L, obj);
        return 1;
    }

    int Class_Cast(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        auto *ob = TestObject(L, 2);
        if (!ob || !ob->get()) { lua_pushnil(L); return 1; }
        if (il2cpp_class_is_assignable_from && !il2cpp_class_is_assignable_from(k, ob->get()->klass))
        {
            lua_pushnil(L);
            return 1;
        }
        PushObject(L, ob->get());
        return 1;
    }

    int Class_Check(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        auto *ob = TestObject(L, 2);
        bool ok = ob && ob->get() && il2cpp_class_is_assignable_from && il2cpp_class_is_assignable_from(k, ob->get()->klass);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    int Class_Index(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        const char *key = luaL_checkstring(L, 2);
        if (std::strcmp(key, "name") == 0) { lua_pushstring(L, k->getName() ? k->getName() : ""); return 1; }
        if (std::strcmp(key, "namespace") == 0) { lua_pushstring(L, k->getNamespace() ? k->getNamespace() : ""); return 1; }
        if (std::strcmp(key, "fullName") == 0) { lua_pushstring(L, k->getFullName().c_str()); return 1; }
        if (std::strcmp(key, "address") == 0) { lua_pushinteger(L, reinterpret_cast<lua_Integer>(k)); return 1; }
        if (std::strcmp(key, "type") == 0) { PushType(L, Il2cpp::GetClassType(k)); return 1; }
        if (std::strcmp(key, "parent") == 0)
        {
            auto *p = Il2cpp::GetClassParent(k);
            if (p) PushClass(L, p); else lua_pushnil(L);
            return 1;
        }
        if (std::strcmp(key, "image") == 0)
        {
            auto *img = k->getImage();
            lua_pushstring(L, img && img->getName() ? img->getName() : "");
            return 1;
        }
        if (std::strcmp(key, "fields") == 0)
        {
            auto fields = k->getFields(true);
            lua_createtable(L, static_cast<int>(fields.size()), 0);
            for (size_t i = 0; i < fields.size(); ++i)
            {
                lua_newtable(L);
                lua_pushstring(L, fields[i]->getName()); lua_setfield(L, -2, "name");
                lua_pushstring(L, fields[i]->getType()->getName()); lua_setfield(L, -2, "type");
                lua_pushinteger(L, static_cast<lua_Integer>(fields[i]->getOffset())); lua_setfield(L, -2, "offset");
                lua_pushboolean(L, (Il2cpp::GetFieldFlags(fields[i]) & FIELD_ATTRIBUTE_STATIC) != 0); lua_setfield(L, -2, "isStatic");
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        }
        if (std::strcmp(key, "methods") == 0)
        {
            auto methods = k->getMethods(nullptr, true);
            lua_createtable(L, static_cast<int>(methods.size()), 0);
            for (size_t i = 0; i < methods.size(); ++i)
            {
                PushMethod(L, methods[i], nullptr);
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        }
        lua_getmetatable(L, 1);
        lua_pushvalue(L, 2);
        lua_rawget(L, -2);
        if (!lua_isnil(L, -1)) return 1;
        lua_pop(L, 2);

        if (auto *f = k->getField(key))
        {
            if (Il2cpp::GetFieldFlags(f) & FIELD_ATTRIBUTE_STATIC)
            {
                auto *ft = f->getType();
                if (ft->isPrimitive() || ft->isEnum())
                {
                    uint64_t raw[4]{};
                    Il2cpp::GetFieldStaticValue(f, raw);
                    PushIl2CppValue(L, Il2cpp::GetBoxedValue(ft->getClass(), raw), ft);
                    return 1;
                }
                Il2CppObject *val = nullptr;
                Il2cpp::GetFieldStaticValue(f, &val);
                PushIl2CppValue(L, val, ft);
                return 1;
            }
        }
        if (auto *p = il2cpp_class_get_property_from_name ? il2cpp_class_get_property_from_name(k, key) : nullptr)
        {
            if (auto *gm = Il2cpp::GetPropertyGetMethod(p))
            {
                if (Il2cpp::GetIsMethodStatic(gm) && Il2cpp::GetMethodParamCount(gm) == 0)
                {
                    Il2CppException *exc = nullptr;
                    auto *res = Il2cpp::RuntimeInvokeConvertArgs(gm, nullptr, nullptr, 0, &exc);
                    if (exc) return luaL_error(L, "Static property getter exception.");
                    PushIl2CppValue(L, res, Il2cpp::GetMethodReturnType(gm));
                    return 1;
                }
            }
        }
        for (auto *m : k->getMethods(nullptr, true))
        {
            if (m->getName() && std::strcmp(m->getName(), key) == 0)
            {
                PushMethod(L, m, nullptr);
                return 1;
            }
        }
        lua_pushnil(L);
        return 1;
    }

    int Class_NewIndex(lua_State *L)
    {
        auto *k = CheckClass(L, 1);
        const char *key = luaL_checkstring(L, 2);
        auto *f = k->getField(key);
        if (!f || !(Il2cpp::GetFieldFlags(f) & FIELD_ATTRIBUTE_STATIC))
            return luaL_error(L, "Static writable field '%s' not found.", key);
        std::string err;
        Il2CppObject *boxed = LuaToBoxedParam(L, 3, f->getType(), err);
        if (!err.empty()) return luaL_error(L, "%s", err.c_str());
        auto *ft = f->getType();
        if (ft->isPrimitive() || ft->isEnum() || ft->isValueType())
            Il2cpp::SetFieldStaticValue(f, Il2cpp::GetUnboxedValue(boxed));
        else
            Il2cpp::SetFieldStaticValue(f, &boxed);
        return 0;
    }

    void PushClass(lua_State *L, Il2CppClass *klass)
    {
        if (!klass) { lua_pushnil(L); return; }
        auto *b = static_cast<ClassBox *>(lua_newuserdatauv(L, sizeof(ClassBox), 0));
        b->klass = klass;
        luaL_setmetatable(L, kMetaClass);
    }

    // ---- Type userdata ----
    int Type_ToString(lua_State *L)
    {
        auto *tb = static_cast<TypeBox *>(luaL_checkudata(L, 1, kMetaType));
        lua_pushfstring(L, "Type(%s)", tb->type && tb->type->getName() ? tb->type->getName() : "<null>");
        return 1;
    }

    int Type_Index(lua_State *L)
    {
        auto *tb = static_cast<TypeBox *>(luaL_checkudata(L, 1, kMetaType));
        const char *key = luaL_checkstring(L, 2);
        if (!tb->type) { lua_pushnil(L); return 1; }
        if (std::strcmp(key, "name") == 0) { lua_pushstring(L, tb->type->getName() ? tb->type->getName() : ""); return 1; }
        if (std::strcmp(key, "address") == 0) { lua_pushinteger(L, reinterpret_cast<lua_Integer>(tb->type)); return 1; }
        if (std::strcmp(key, "class") == 0) { PushClass(L, tb->type->getClass()); return 1; }
        if (std::strcmp(key, "object") == 0) { PushObject(L, Il2cpp::GetTypeObject(tb->type)); return 1; }
        lua_pushnil(L);
        return 1;
    }

    void PushType(lua_State *L, Il2CppType *type)
    {
        if (!type) { lua_pushnil(L); return; }
        auto *tb = static_cast<TypeBox *>(lua_newuserdatauv(L, sizeof(TypeBox), 0));
        tb->type = type;
        luaL_setmetatable(L, kMetaType);
    }

    // ---- Object userdata ----
    int Object_GC(lua_State *L)
    {
        auto *ob = static_cast<ObjectBox *>(luaL_checkudata(L, 1, kMetaObject));
        if (ob->handle && il2cpp_gchandle_free)
        {
            il2cpp_gchandle_free(ob->handle);
            ob->handle = 0;
        }
        return 0;
    }

    int Object_ToString(lua_State *L)
    {
        auto *ob = static_cast<ObjectBox *>(luaL_checkudata(L, 1, kMetaObject));
        auto *obj = ob->get();
        if (!obj) { lua_pushliteral(L, "Object(null)"); return 1; }
        lua_pushfstring(L, "%s(%p)", obj->klass->getName(), obj);
        return 1;
    }

    int Object_Len(lua_State *L)
    {
        auto *ob = static_cast<ObjectBox *>(luaL_checkudata(L, 1, kMetaObject));
        auto *obj = ob->get();
        if (!obj || !Il2cpp::GetClassType(obj->klass)->isArray())
            return luaL_error(L, "Length operator only valid on arrays.");
        lua_pushinteger(L, Il2cpp::GetArrayLength(reinterpret_cast<_Il2CppArray *>(obj)));
        return 1;
    }

    int Object_Index(lua_State *L)
    {
        auto *ob = static_cast<ObjectBox *>(luaL_checkudata(L, 1, kMetaObject));
        auto *obj = ob->get();
        if (!obj) return luaL_error(L, "Null or collected Object.");
        if (lua_isinteger(L, 2))
        {
            if (!Il2cpp::GetClassType(obj->klass)->isArray())
                return luaL_error(L, "Numeric indexing only valid on arrays.");
            lua_Integer idx1 = lua_tointeger(L, 2);
            auto *arr = reinterpret_cast<_Il2CppArray *>(obj);
            uint32_t len = Il2cpp::GetArrayLength(arr);
            if (idx1 < 1 || idx1 > static_cast<lua_Integer>(len))
                return luaL_error(L, "Array index %d out of bounds (1..%u).", static_cast<int>(idx1), len);
            auto *getItem = obj->klass->getMethod("System.Collections.IList.get_Item", 1);
            if (!getItem) return luaL_error(L, "IList.get_Item unavailable.");
            int32_t zeroIdx = static_cast<int32_t>(idx1 - 1);
            void *args[] = {&zeroIdx};
            Il2CppException *exc = nullptr;
            auto *elem = Il2cpp::RuntimeInvoke(getItem, obj, args, &exc);
            if (exc) return luaL_error(L, "Array access exception.");
            auto *elemClass = il2cpp_class_get_element_class ? il2cpp_class_get_element_class(obj->klass) : nullptr;
            PushIl2CppValue(L, elem, elemClass ? Il2cpp::GetClassType(elemClass) : nullptr);
            return 1;
        }
        const char *key = luaL_checkstring(L, 2);
        if (std::strcmp(key, "address") == 0) { lua_pushinteger(L, reinterpret_cast<lua_Integer>(obj)); return 1; }
        if (std::strcmp(key, "class") == 0) { PushClass(L, obj->klass); return 1; }
        if (std::strcmp(key, "type") == 0) { PushType(L, Il2cpp::GetClassType(obj->klass)); return 1; }
        if (std::strcmp(key, "parent") == 0) { PushClass(L, Il2cpp::GetClassParent(obj->klass)); return 1; }
        if (std::strcmp(key, "fields") == 0)
        {
            auto fields = obj->klass->getFields(true);
            lua_createtable(L, static_cast<int>(fields.size()), 0);
            for (size_t i = 0; i < fields.size(); ++i)
            {
                lua_newtable(L);
                lua_pushstring(L, fields[i]->getName()); lua_setfield(L, -2, "name");
                lua_pushstring(L, fields[i]->getType()->getName()); lua_setfield(L, -2, "type");
                lua_pushinteger(L, static_cast<lua_Integer>(fields[i]->getOffset())); lua_setfield(L, -2, "offset");
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        }
        if (std::strcmp(key, "methods") == 0)
        {
            auto methods = obj->klass->getMethods(nullptr, true);
            lua_createtable(L, static_cast<int>(methods.size()), 0);
            for (size_t i = 0; i < methods.size(); ++i)
            {
                PushMethod(L, methods[i], obj);
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        }
        if (auto *f = obj->klass->getField(key))
        {
            auto *ft = f->getType();
            auto *boxed = Il2cpp::GetFieldValueObject(obj, f);
            PushIl2CppValue(L, boxed, ft);
            return 1;
        }
        if (auto *p = il2cpp_class_get_property_from_name ? il2cpp_class_get_property_from_name(obj->klass, key) : nullptr)
        {
            if (auto *gm = Il2cpp::GetPropertyGetMethod(p))
            {
                if (Il2cpp::GetMethodParamCount(gm) == 0)
                {
                    Il2CppException *exc = nullptr;
                    void *recv = Il2cpp::GetClassType(obj->klass)->isValueType() ? Il2cpp::GetUnboxedValue(obj) : obj;
                    auto *res = Il2cpp::RuntimeInvokeConvertArgs(gm, recv, nullptr, 0, &exc);
                    if (exc) return luaL_error(L, "Property getter exception.");
                    PushIl2CppValue(L, res, Il2cpp::GetMethodReturnType(gm));
                    return 1;
                }
            }
        }
        for (auto *m : obj->klass->getMethods(nullptr, true))
        {
            if (m->getName() && std::strcmp(m->getName(), key) == 0)
            {
                PushMethod(L, m, obj);
                return 1;
            }
        }
        lua_pushnil(L);
        return 1;
    }

    int Object_NewIndex(lua_State *L)
    {
        auto *ob = static_cast<ObjectBox *>(luaL_checkudata(L, 1, kMetaObject));
        auto *obj = ob->get();
        if (!obj) return luaL_error(L, "Null or collected Object.");
        if (lua_isinteger(L, 2))
        {
            if (!Il2cpp::GetClassType(obj->klass)->isArray())
                return luaL_error(L, "Numeric indexing only valid on arrays.");
            lua_Integer idx1 = lua_tointeger(L, 2);
            auto *arr = reinterpret_cast<_Il2CppArray *>(obj);
            uint32_t len = Il2cpp::GetArrayLength(arr);
            if (idx1 < 1 || idx1 > static_cast<lua_Integer>(len))
                return luaL_error(L, "Array index out of bounds.");
            auto *elemClass = il2cpp_class_get_element_class ? il2cpp_class_get_element_class(obj->klass) : nullptr;
            auto *elemType = elemClass ? Il2cpp::GetClassType(elemClass) : nullptr;
            std::string err;
            Il2CppObject *boxed = LuaToBoxedParam(L, 3, elemType, err);
            if (!err.empty()) return luaL_error(L, "%s", err.c_str());
            auto *setItem = obj->klass->getMethod("System.Collections.IList.set_Item", 2);
            if (!setItem) return luaL_error(L, "IList.set_Item unavailable.");
            int32_t zeroIdx = static_cast<int32_t>(idx1 - 1);
            void *args[] = {&zeroIdx, boxed};
            Il2CppException *exc = nullptr;
            Il2cpp::RuntimeInvoke(setItem, obj, args, &exc);
            if (exc) return luaL_error(L, "Array element write exception.");
            return 0;
        }
        const char *key = luaL_checkstring(L, 2);
        if (auto *f = obj->klass->getField(key))
        {
            auto *ft = f->getType();
            std::string err;
            Il2CppObject *boxed = LuaToBoxedParam(L, 3, ft, err);
            if (!err.empty()) return luaL_error(L, "%s", err.c_str());
            if (ft->isPrimitive() || ft->isEnum() || ft->isValueType())
                Il2cpp::SetFieldValue(obj, f, Il2cpp::GetUnboxedValue(boxed));
            else
                Il2cpp::SetFieldValue(obj, f, boxed);
            return 0;
        }
        if (auto *p = il2cpp_class_get_property_from_name ? il2cpp_class_get_property_from_name(obj->klass, key) : nullptr)
        {
            if (auto *sm = Il2cpp::GetPropertySetMethod(p))
            {
                if (Il2cpp::GetMethodParamCount(sm) == 1)
                {
                    std::string err;
                    auto *pt = Il2cpp::GetMethodParam(sm, 0);
                    Il2CppObject *boxed = LuaToBoxedParam(L, 3, pt, err);
                    if (!err.empty()) return luaL_error(L, "%s", err.c_str());
                    Il2CppObject *args[] = {boxed};
                    Il2CppException *exc = nullptr;
                    Il2cpp::RuntimeInvokeConvertArgs(sm, obj, args, 1, &exc);
                    if (exc) return luaL_error(L, "Property setter exception.");
                    return 0;
                }
            }
        }
        return luaL_error(L, "Writable field or property '%s' not found.", key);
    }

    void PushObject(lua_State *L, Il2CppObject *obj)
    {
        if (!obj) { lua_pushnil(L); return; }
        auto *ob = static_cast<ObjectBox *>(lua_newuserdatauv(L, sizeof(ObjectBox), 0));
        ob->raw = obj;
        ob->handle = il2cpp_gchandle_new ? il2cpp_gchandle_new(obj, false) : 0;
        luaL_setmetatable(L, kMetaObject);
    }

    // ---- Hook context & Frida bridge ----
    uint64_t InstallLuaHookImpl(lua_State *L, MethodInfo *method, int beforeIdx, int afterIdx)
    {
        auto &h = Host();
        if (!method || !method->methodPointer)
            luaL_error(L, "Target method has no native body.");
        {
            std::lock_guard<std::mutex> lock(h.hookMtx);
            if (h.hooks.size() >= kMaxHooks)
                luaL_error(L, "Lua hook limit (%zu) reached.", kMaxHooks);
        }
        int beforeRef = LUA_NOREF;
        int afterRef = LUA_NOREF;
        if (beforeIdx > 0 && lua_isfunction(L, beforeIdx))
        {
            lua_pushvalue(L, beforeIdx);
            beforeRef = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        if (afterIdx > 0 && lua_isfunction(L, afterIdx))
        {
            lua_pushvalue(L, afterIdx);
            afterRef = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        if (beforeRef == LUA_NOREF && afterRef == LUA_NOREF)
            luaL_error(L, "Provide at least one callback function (before / after).");

        uint64_t scriptHookId = 0;
        {
            std::lock_guard<std::mutex> lock(h.hookMtx);
            scriptHookId = h.nextScriptHookId++;
            h.hooks[scriptHookId] = ScriptHookRecord{0, method, beforeRef, afterRef};
        }

        auto runLuaCb = [scriptHookId](Frida::HookContext &hctx, bool isAfter)
        {
            auto &host = Host();
            std::lock_guard<std::recursive_mutex> vmLock(host.vmMtx);
            if (!host.L) return;
            int cbRef = LUA_NOREF;
            {
                std::lock_guard<std::mutex> hlock(host.hookMtx);
                auto it = host.hooks.find(scriptHookId);
                if (it == host.hooks.end()) return;
                cbRef = isAfter ? it->second.afterRef : it->second.beforeRef;
            }
            if (cbRef == LUA_NOREF) return;

            lua_State *VM = host.L;
            int top = lua_gettop(VM);
            lua_rawgeti(VM, LUA_REGISTRYINDEX, cbRef);

            lua_newtable(VM);
            lua_newtable(VM); // x / args
            for (int i = 0; i < 9; ++i)
            {
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.x[i]));
                lua_rawseti(VM, -2, i + 1);
            }
            lua_pushvalue(VM, -1);
            lua_setfield(VM, -3, "args");
            lua_setfield(VM, -2, "x");

            lua_newtable(VM); // q
            for (int i = 0; i < 8; ++i)
            {
                lua_newtable(VM);
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.q[i * 2]));
                lua_rawseti(VM, -2, 1);
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.q[i * 2 + 1]));
                lua_rawseti(VM, -2, 2);
                lua_rawseti(VM, -2, i + 1);
            }
            lua_setfield(VM, -2, "q");

            lua_pushinteger(VM, static_cast<lua_Integer>(hctx.sp)); lua_setfield(VM, -2, "sp");
            lua_pushinteger(VM, static_cast<lua_Integer>(hctx.lr)); lua_setfield(VM, -2, "lr");
            lua_pushboolean(VM, hctx.returning ? 1 : 0); lua_setfield(VM, -2, "returning");
            PushMethod(VM, hctx.method, nullptr); lua_setfield(VM, -2, "method");

            if (isAfter)
            {
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[0]));
                lua_setfield(VM, -2, "retval");
                lua_newtable(VM);
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[0])); lua_rawseti(VM, -2, 1);
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[1])); lua_rawseti(VM, -2, 2);
                lua_setfield(VM, -2, "return_x");
                lua_newtable(VM);
                for (int i = 0; i < 4; ++i)
                {
                    lua_newtable(VM);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnQ[i * 2])); lua_rawseti(VM, -2, 1);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnQ[i * 2 + 1])); lua_rawseti(VM, -2, 2);
                    lua_rawseti(VM, -2, i + 1);
                }
                lua_setfield(VM, -2, "return_q");
            }

            host.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            host.hasDeadline = true;
            if (lua_pcall(VM, 1, 0, 0) != LUA_OK)
            {
                const char *err = lua_tostring(VM, -1);
                PushLog(std::string("[hook error] ") + (err ? err : "failed"));
                lua_settop(VM, top);
                host.hasDeadline = false;
                return;
            }
            host.hasDeadline = false;

            // Read back any mutations on ctx table if user passed it cleanly (note ctx was consumed by pcall;
            // wait — let's keep a copy of ctx on stack before pcall!)
            lua_settop(VM, top);
        };
        (void)runLuaCb;

        // Clean implementation keeping ctx copy on stack across lua_pcall so mutations copy back!
        Frida::HookCallback beforeCb;
        Frida::HookCallback afterCb;
        auto makeCb = [scriptHookId](bool isAfter) -> Frida::HookCallback
        {
            return [scriptHookId, isAfter](Frida::HookContext &hctx)
            {
                auto &host = Host();
                std::lock_guard<std::recursive_mutex> vmLock(host.vmMtx);
                if (!host.L) return;
                int cbRef = LUA_NOREF;
                {
                    std::lock_guard<std::mutex> hlock(host.hookMtx);
                    auto it = host.hooks.find(scriptHookId);
                    if (it == host.hooks.end()) return;
                    cbRef = isAfter ? it->second.afterRef : it->second.beforeRef;
                }
                if (cbRef == LUA_NOREF) return;

                lua_State *VM = host.L;
                int top = lua_gettop(VM);
                lua_newtable(VM); // ctx table at (top + 1)
                int ctxIdx = top + 1;

                lua_newtable(VM); // x
                for (int i = 0; i < 9; ++i)
                {
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.x[i]));
                    lua_rawseti(VM, -2, i + 1);
                }
                lua_pushvalue(VM, -1);
                lua_setfield(VM, ctxIdx, "args");
                lua_setfield(VM, ctxIdx, "x");

                lua_newtable(VM); // q
                for (int i = 0; i < 8; ++i)
                {
                    lua_newtable(VM);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.q[i * 2])); lua_rawseti(VM, -2, 1);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.q[i * 2 + 1])); lua_rawseti(VM, -2, 2);
                    lua_rawseti(VM, -2, i + 1);
                }
                lua_setfield(VM, ctxIdx, "q");

                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.sp)); lua_setfield(VM, ctxIdx, "sp");
                lua_pushinteger(VM, static_cast<lua_Integer>(hctx.lr)); lua_setfield(VM, ctxIdx, "lr");
                lua_pushboolean(VM, isAfter ? 1 : 0); lua_setfield(VM, ctxIdx, "returning");
                PushMethod(VM, hctx.method, nullptr); lua_setfield(VM, ctxIdx, "method");

                uint64_t initialRetVal = hctx.returnX[0];
                if (isAfter)
                {
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[0]));
                    lua_setfield(VM, ctxIdx, "retval");
                    lua_newtable(VM);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[0])); lua_rawseti(VM, -2, 1);
                    lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnX[1])); lua_rawseti(VM, -2, 2);
                    lua_setfield(VM, ctxIdx, "return_x");
                    lua_newtable(VM);
                    for (int i = 0; i < 4; ++i)
                    {
                        lua_newtable(VM);
                        lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnQ[i * 2])); lua_rawseti(VM, -2, 1);
                        lua_pushinteger(VM, static_cast<lua_Integer>(hctx.returnQ[i * 2 + 1])); lua_rawseti(VM, -2, 2);
                        lua_rawseti(VM, -2, i + 1);
                    }
                    lua_setfield(VM, ctxIdx, "return_q");
                }

                // Convenience helpers: ctx:setParam(index, value), ctx:setReturn(val) / ctx:returnValue()
                lua_pushcfunction(VM, [](lua_State *S) -> int {
                    luaL_checktype(S, 1, LUA_TTABLE);
                    lua_Integer regIdx = luaL_checkinteger(S, 2);
                    if (regIdx < 1 || regIdx > 9) return luaL_error(S, "setParam index must be 1..9");
                    uint64_t val = 0;
                    if (lua_isboolean(S, 3)) val = lua_toboolean(S, 3) ? 1 : 0;
                    else if (auto *ob = TestObject(S, 3)) val = reinterpret_cast<uint64_t>(ob->get());
                    else if (!ParseUint64(S, 3, val)) val = 0;
                    lua_getfield(S, 1, "x");
                    lua_pushinteger(S, static_cast<lua_Integer>(val));
                    lua_rawseti(S, -2, regIdx);
                    lua_pop(S, 1);
                    return 0;
                });
                lua_setfield(VM, ctxIdx, "setParam");

                lua_pushcfunction(VM, [](lua_State *S) -> int {
                    luaL_checktype(S, 1, LUA_TTABLE);
                    if (lua_gettop(S) >= 2)
                    {
                        uint64_t val = 0;
                        if (lua_isboolean(S, 2)) val = lua_toboolean(S, 2) ? 1 : 0;
                        else if (auto *ob = TestObject(S, 2)) val = reinterpret_cast<uint64_t>(ob->get());
                        else if (!ParseUint64(S, 2, val)) val = 0;
                        lua_pushinteger(S, static_cast<lua_Integer>(val));
                        lua_setfield(S, 1, "retval");
                        return 0;
                    }
                    lua_getfield(S, 1, "retval");
                    return 1;
                });
                lua_setfield(VM, ctxIdx, "returnValue");

                lua_rawgeti(VM, LUA_REGISTRYINDEX, cbRef);
                lua_pushvalue(VM, ctxIdx);
                host.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                host.hasDeadline = true;
                int callRes = lua_pcall(VM, 1, 0, 0);
                host.hasDeadline = false;
                if (callRes != LUA_OK)
                {
                    const char *err = lua_tostring(VM, -1);
                    PushLog(std::string("[hook error] ") + (err ? err : "failed"));
                    lua_settop(VM, top);
                    return;
                }

                // Write modified registers back into HookContext
                lua_getfield(VM, ctxIdx, "x");
                if (lua_istable(VM, -1))
                {
                    for (int i = 0; i < 9; ++i)
                    {
                        lua_rawgeti(VM, -1, i + 1);
                        uint64_t v = 0;
                        if (ParseUint64(VM, -1, v) && v != hctx.x[i])
                        {
                            hctx.x[i] = v;
                            hctx.argsModified = true;
                        }
                        lua_pop(VM, 1);
                    }
                }
                lua_pop(VM, 1);

                lua_getfield(VM, ctxIdx, "q");
                if (lua_istable(VM, -1))
                {
                    for (int i = 0; i < 8; ++i)
                    {
                        lua_rawgeti(VM, -1, i + 1);
                        if (lua_istable(VM, -1))
                        {
                            lua_rawgeti(VM, -1, 1);
                            lua_rawgeti(VM, -2, 2);
                            uint64_t lo = 0, hi = 0;
                            if (ParseUint64(VM, -2, lo) && lo != hctx.q[i * 2]) { hctx.q[i * 2] = lo; hctx.argsModified = true; }
                            if (ParseUint64(VM, -1, hi) && hi != hctx.q[i * 2 + 1]) { hctx.q[i * 2 + 1] = hi; hctx.argsModified = true; }
                            lua_pop(VM, 2);
                        }
                        lua_pop(VM, 1);
                    }
                }
                lua_pop(VM, 1);

                if (isAfter)
                {
                    lua_getfield(VM, ctxIdx, "return_x");
                    if (lua_istable(VM, -1))
                    {
                        for (int i = 0; i < 2; ++i)
                        {
                            lua_rawgeti(VM, -1, i + 1);
                            uint64_t v = 0;
                            if (ParseUint64(VM, -1, v) && v != hctx.returnX[i])
                            {
                                hctx.returnX[i] = v;
                                hctx.retModified = true;
                            }
                            lua_pop(VM, 1);
                        }
                    }
                    lua_pop(VM, 1);

                    lua_getfield(VM, ctxIdx, "retval");
                    uint64_t rv = 0;
                    if (ParseUint64(VM, -1, rv) && rv != initialRetVal)
                    {
                        hctx.returnX[0] = rv;
                        hctx.retModified = true;
                    }
                    lua_pop(VM, 1);

                    lua_getfield(VM, ctxIdx, "return_q");
                    if (lua_istable(VM, -1))
                    {
                        for (int i = 0; i < 4; ++i)
                        {
                            lua_rawgeti(VM, -1, i + 1);
                            if (lua_istable(VM, -1))
                            {
                                lua_rawgeti(VM, -1, 1);
                                lua_rawgeti(VM, -2, 2);
                                uint64_t lo = 0, hi = 0;
                                if (ParseUint64(VM, -2, lo) && lo != hctx.returnQ[i * 2]) { hctx.returnQ[i * 2] = lo; hctx.retModified = true; }
                                if (ParseUint64(VM, -1, hi) && hi != hctx.returnQ[i * 2 + 1]) { hctx.returnQ[i * 2 + 1] = hi; hctx.retModified = true; }
                                lua_pop(VM, 2);
                            }
                            lua_pop(VM, 1);
                        }
                    }
                    lua_pop(VM, 1);
                }
                lua_settop(VM, top);
            };
        };

        if (beforeRef != LUA_NOREF) beforeCb = makeCb(false);
        if (afterRef != LUA_NOREF) afterCb = makeCb(true);
        uint64_t fridaId = Frida::InstallHook(method, beforeCb, afterCb, true);
        if (!fridaId)
        {
            std::lock_guard<std::mutex> lock(h.hookMtx);
            if (beforeRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, beforeRef);
            if (afterRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, afterRef);
            h.hooks.erase(scriptHookId);
            luaL_error(L, "Could not attach hook to %s.", method->getName());
        }
        std::lock_guard<std::mutex> lock(h.hookMtx);
        h.hooks[scriptHookId].fridaId = fridaId;
        return scriptHookId;
    }

    bool RemoveLuaHookById(lua_State *L, uint64_t scriptHookId)
    {
        auto &h = Host();
        ScriptHookRecord rec{};
        {
            std::lock_guard<std::mutex> lock(h.hookMtx);
            auto it = h.hooks.find(scriptHookId);
            if (it == h.hooks.end()) return false;
            rec = it->second;
            h.hooks.erase(it);
        }
        if (rec.fridaId) Frida::RemoveHook(rec.fridaId);
        if (L)
        {
            if (rec.beforeRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, rec.beforeRef);
            if (rec.afterRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, rec.afterRef);
        }
        return true;
    }

    // ---- Method userdata ----
    int Method_GC(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        if (mb->instanceHandle && il2cpp_gchandle_free)
        {
            il2cpp_gchandle_free(mb->instanceHandle);
            mb->instanceHandle = 0;
        }
        return 0;
    }

    int Method_ToString(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        if (!mb->method) { lua_pushliteral(L, "Method(null)"); return 1; }
        lua_pushstring(L, Il2cpp::GetMethodSignature(mb->method).c_str());
        return 1;
    }

    int Method_Call(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        return InvokeMethodImpl(L, mb->method, mb->instance(), 2);
    }

    int Method_Overload(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        if (!mb->method) return luaL_error(L, "Invalid method.");
        int n = lua_gettop(L) - 1;
        std::vector<std::string> wanted;
        for (int i = 0; i < n; ++i)
            wanted.emplace_back(luaL_checkstring(L, i + 2));
        auto *klass = mb->method->getClass();
        if (!klass) return luaL_error(L, "Method class unavailable.");
        for (auto *cand : klass->getMethods(nullptr, true))
        {
            if (!cand->getName() || std::strcmp(cand->getName(), mb->method->getName()) != 0) continue;
            auto p = cand->getParamsInfo();
            if (p.size() != wanted.size()) continue;
            bool match = true;
            for (size_t i = 0; i < p.size(); ++i)
            {
                const char *pn = p[i].second ? p[i].second->getName() : "";
                if (!pn || wanted[i] != pn) { match = false; break; }
            }
            if (match) { PushMethod(L, cand, mb->instance()); return 1; }
        }
        lua_pushnil(L);
        return 1;
    }

    int Method_OnBefore(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        luaL_checktype(L, 2, LUA_TFUNCTION);
        uint64_t id = InstallLuaHookImpl(L, mb->method, 2, 0);
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    int Method_OnAfter(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        luaL_checktype(L, 2, LUA_TFUNCTION);
        uint64_t id = InstallLuaHookImpl(L, mb->method, 0, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    int Method_ClearHooks(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        if (!mb->method) return 0;
        std::vector<uint64_t> ids;
        {
            auto &h = Host();
            std::lock_guard<std::mutex> lock(h.hookMtx);
            for (const auto &kv : h.hooks)
                if (kv.second.method == mb->method)
                    ids.push_back(kv.first);
        }
        for (uint64_t id : ids) RemoveLuaHookById(L, id);
        return 0;
    }

    int Method_Index(lua_State *L)
    {
        auto *mb = static_cast<MethodBox *>(luaL_checkudata(L, 1, kMetaMethod));
        const char *key = luaL_checkstring(L, 2);
        if (!mb->method) { lua_pushnil(L); return 1; }
        if (std::strcmp(key, "name") == 0) { lua_pushstring(L, mb->method->getName() ? mb->method->getName() : ""); return 1; }
        if (std::strcmp(key, "address") == 0) { lua_pushinteger(L, reinterpret_cast<lua_Integer>(mb->method->methodPointer)); return 1; }
        if (std::strcmp(key, "handle") == 0) { lua_pushinteger(L, reinterpret_cast<lua_Integer>(mb->method)); return 1; }
        if (std::strcmp(key, "instance") == 0) { PushObject(L, mb->instance()); return 1; }
        if (std::strcmp(key, "returnType") == 0) { PushType(L, Il2cpp::GetMethodReturnType(mb->method)); return 1; }
        if (std::strcmp(key, "parameters") == 0)
        {
            auto params = mb->method->getParamsInfo();
            lua_createtable(L, static_cast<int>(params.size()), 0);
            for (size_t i = 0; i < params.size(); ++i)
            {
                lua_newtable(L);
                lua_pushstring(L, params[i].first ? params[i].first : ""); lua_setfield(L, -2, "name");
                PushType(L, params[i].second); lua_setfield(L, -2, "type");
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            return 1;
        }
        lua_getmetatable(L, 1);
        lua_pushvalue(L, 2);
        lua_rawget(L, -2);
        return 1;
    }

    void PushMethod(lua_State *L, MethodInfo *method, Il2CppObject *instance)
    {
        if (!method) { lua_pushnil(L); return; }
        auto *mb = static_cast<MethodBox *>(lua_newuserdatauv(L, sizeof(MethodBox), 0));
        mb->method = method;
        mb->instanceRaw = instance;
        mb->instanceHandle = (instance && il2cpp_gchandle_new) ? il2cpp_gchandle_new(instance, false) : 0;
        luaL_setmetatable(L, kMetaMethod);
    }

    // ---- Globals & tables ----
    int Lua_Print(lua_State *L)
    {
        std::string line;
        int top = lua_gettop(L);
        for (int i = 1; i <= top; ++i)
        {
            if (i > 1) line += ' ';
            line += ValueToString(L, i);
        }
        PushLog(line);
        return 0;
    }

    int Lua_SetUpdateCallback(lua_State *L)
    {
        auto &h = Host();
        if (h.updateRef != LUA_NOREF)
        {
            luaL_unref(L, LUA_REGISTRYINDEX, h.updateRef);
            h.updateRef = LUA_NOREF;
        }
        if (!lua_isnoneornil(L, 1))
        {
            luaL_checktype(L, 1, LUA_TFUNCTION);
            lua_pushvalue(L, 1);
            h.updateRef = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        return 0;
    }

    int Lua_Hook(lua_State *L)
    {
        MethodInfo *method = nullptr;
        int beforeIdx = 0, afterIdx = 0;
        if (lua_istable(L, 1))
        {
            lua_getfield(L, 1, "method");
            if (auto *mb = TestMethod(L, -1)) method = mb->method;
            lua_pop(L, 1);
            lua_getfield(L, 1, "before");
            if (lua_isfunction(L, -1)) beforeIdx = lua_absindex(L, -1); else lua_pop(L, 1);
            lua_getfield(L, 1, "after");
            if (lua_isfunction(L, -1)) afterIdx = lua_absindex(L, -1); else lua_pop(L, 1);
        }
        else if (auto *mb = TestMethod(L, 1))
        {
            method = mb->method;
            if (lua_isfunction(L, 2)) beforeIdx = 2;
            if (lua_isfunction(L, 3)) afterIdx = 3;
        }
        if (!method)
        {
            lua_pushnil(L);
            lua_pushliteral(L, "hook requires a Method.");
            return 2;
        }
        try
        {
            uint64_t id = InstallLuaHookImpl(L, method, beforeIdx, afterIdx);
            lua_newtable(L);
            lua_pushinteger(L, static_cast<lua_Integer>(id));
            lua_setfield(L, -2, "id");
            lua_pushinteger(L, static_cast<lua_Integer>(id));
            lua_pushcclosure(L, [](lua_State *S) -> int {
                uint64_t hid = static_cast<uint64_t>(lua_tointeger(S, lua_upvalueindex(1)));
                lua_pushboolean(S, RemoveLuaHookById(S, hid) ? 1 : 0);
                return 1;
            }, 1);
            lua_setfield(L, -2, "remove");
            lua_pushnil(L);
            return 2;
        }
        catch (const std::exception &e)
        {
            lua_pushnil(L);
            lua_pushstring(L, e.what());
            return 2;
        }
    }

    int Lua_FindClassFn(lua_State *L)
    {
        if (!Il2cpp::IsDumperReady()) { lua_pushnil(L); return 1; }
        if (lua_gettop(L) >= 2 && lua_type(L, 1) == LUA_TSTRING && lua_type(L, 2) == LUA_TSTRING)
        {
            std::string ns = lua_tostring(L, 1);
            std::string name = lua_tostring(L, 2);
            std::string full = ns.empty() ? name : (ns + "." + name);
            PushClass(L, Il2cpp::FindClass(full.c_str()));
            return 1;
        }
        const char *name = luaL_checkstring(L, 1);
        PushClass(L, Il2cpp::FindClass(name));
        return 1;
    }

    int Lua_ClassFromObject(lua_State *L)
    {
        auto *ob = TestObject(L, 1);
        if (!ob || !ob->get()) { lua_pushnil(L); return 1; }
        PushClass(L, ob->get()->klass);
        return 1;
    }

    int Lua_TypeFromName(lua_State *L)
    {
        if (!Il2cpp::IsDumperReady()) { lua_pushnil(L); return 1; }
        const char *name = luaL_checkstring(L, 1);
        auto *k = Il2cpp::FindClass(name);
        PushType(L, k ? Il2cpp::GetClassType(k) : nullptr);
        return 1;
    }

    int Lua_ObjectFromAddress(lua_State *L)
    {
        uint64_t addr = 0;
        if (!ParseUint64(L, 1, addr) || !addr)
            return luaL_error(L, "Invalid object address.");
        auto *obj = reinterpret_cast<Il2CppObject *>(addr);
        if (!ReferenceUI::ObjectReadable(obj))
            return luaL_error(L, "Object address is unreadable.");
        PushObject(L, obj);
        return 1;
    }

    int Lua_MethodFromAddress(lua_State *L)
    {
        uint64_t addr = 0;
        if (!ParseUint64(L, 1, addr) || !addr)
            return luaL_error(L, "Invalid MethodInfo address.");
        Il2CppObject *recv = nullptr;
        if (auto *ob = TestObject(L, 2)) recv = ob->get();
        PushMethod(L, reinterpret_cast<MethodInfo *>(addr), recv);
        return 1;
    }

    int Il2cpp_AllImages(lua_State *L)
    {
        if (!Il2cpp::IsDumperReady()) { lua_createtable(L, 0, 0); return 1; }
        auto images = Il2cpp::GetImages();
        lua_createtable(L, static_cast<int>(images.size()), 0);
        for (size_t i = 0; i < images.size(); ++i)
        {
            lua_pushstring(L, images[i] && images[i]->getName() ? images[i]->getName() : "");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    int Il2cpp_FindObjects(lua_State *L)
    {
        if (!Il2cpp::IsDumperReady()) { lua_createtable(L, 0, 0); return 1; }
        Il2CppClass *k = nullptr;
        if (auto *cb = TestClass(L, 1)) k = cb->klass;
        else if (lua_type(L, 1) == LUA_TSTRING) k = Il2cpp::FindClass(lua_tostring(L, 1));
        if (!k) return luaL_error(L, "Expected Class or class name.");
        auto objs = Il2cpp::GC::FindObjects(k);
        lua_createtable(L, static_cast<int>(objs.size()), 0);
        for (size_t i = 0; i < objs.size(); ++i)
        {
            PushObject(L, objs[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    int Il2cpp_NewArray(lua_State *L)
    {
        Il2CppClass *k = nullptr;
        if (auto *cb = TestClass(L, 1)) k = cb->klass;
        else if (lua_type(L, 1) == LUA_TSTRING) k = Il2cpp::FindClass(lua_tostring(L, 1));
        if (!k) return luaL_error(L, "Expected Class or class name.");
        lua_Integer len = luaL_checkinteger(L, 2);
        if (len < 0 || len > 1000000) return luaL_error(L, "Invalid array length.");
        PushObject(L, reinterpret_cast<Il2CppObject *>(Il2cpp::ArrayNew(k, static_cast<il2cpp_array_size_t>(len))));
        return 1;
    }

    int Il2cpp_DumpObject(lua_State *L)
    {
        auto *ob = TestObject(L, 1);
        auto *obj = ob ? ob->get() : nullptr;
        if (!obj) return luaL_error(L, "Expected valid Object.");
        const char *filename = luaL_optstring(L, 2, "object_dump.json");
        std::string safe(filename);
        if (safe.empty() || safe.find('/') != std::string::npos || safe.find('\\') != std::string::npos ||
            safe.find("..") != std::string::npos)
            return luaL_error(L, "Filename must be a single filename inside dumps directory.");
        std::string base = Core::PrivateDirectory();
        if (base.empty()) return luaL_error(L, "Private storage unavailable.");
        std::string dir = base + "/dumps";
        if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
            return luaL_error(L, "Could not create dumps directory.");
        std::string path = dir + "/" + safe;
        std::string tmp = path + ".tmp";
        std::vector<uintptr_t> visited;
        auto dumped = obj->dump(visited, 4);
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << dumped.dump(2);
        out.close();
        if (!out || rename(tmp.c_str(), path.c_str()) != 0)
        {
            remove(tmp.c_str());
            return luaL_error(L, "Failed to write dump file.");
        }
        lua_pushlstring(L, path.data(), path.size());
        return 1;
    }

    int Il2cpp_Perform(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        auto &h = Host();
        if (StateHolder::renderThreadFlag > 0)
        {
            lua_pushvalue(L, 1);
            if (lua_pcall(L, 0, 0, 0) != LUA_OK)
            {
                const char *err = lua_tostring(L, -1);
                lua_pushboolean(L, 0);
                lua_pushstring(L, err ? err : "perform failed");
                return 2;
            }
            lua_pushboolean(L, 1);
            return 1;
        }
        lua_pushvalue(L, 1);
        int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
        std::string errMsg;
        std::atomic<bool> localCancel{false};
        auto status = Core::OnMain([&h, L, fnRef, &errMsg]() -> Core::Json {
            std::lock_guard<std::recursive_mutex> lock(h.vmMtx);
            int top = lua_gettop(L);
            lua_rawgeti(L, LUA_REGISTRYINDEX, fnRef);
            if (lua_pcall(L, 0, 0, 0) != LUA_OK)
            {
                const char *e = lua_tostring(L, -1);
                errMsg = e ? e : "Lua callback failed";
            }
            lua_settop(L, top);
            return {{"ok", errMsg.empty()}};
        }, localCancel);
        luaL_unref(L, LUA_REGISTRYINDEX, fnRef);
        if (status.contains("error"))
        {
            lua_pushboolean(L, 0);
            lua_pushstring(L, status["error"].get<std::string>().c_str());
            return 2;
        }
        if (!errMsg.empty())
        {
            lua_pushboolean(L, 0);
            lua_pushstring(L, errMsg.c_str());
            return 2;
        }
        lua_pushboolean(L, 1);
        return 1;
    }

    int Il2cpp_PerformAsync(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        lua_pushvalue(L, 1);
        int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
        std::thread([fnRef]() {
            auto &h = Host();
            std::atomic<bool> cancel{false};
            Core::OnMain([&h, fnRef]() -> Core::Json {
                std::lock_guard<std::recursive_mutex> lock(h.vmMtx);
                if (!h.L) return {{"ok", false}};
                int top = lua_gettop(h.L);
                lua_rawgeti(h.L, LUA_REGISTRYINDEX, fnRef);
                if (lua_pcall(h.L, 0, 0, 0) != LUA_OK)
                {
                    const char *e = lua_tostring(h.L, -1);
                    PushLog(std::string("[performAsync error] ") + (e ? e : "failed"));
                }
                lua_rawgeti(h.L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
                lua_pop(h.L, 1);
                luaL_unref(h.L, LUA_REGISTRYINDEX, fnRef);
                lua_settop(h.L, top);
                return {{"ok", true}};
            }, cancel);
        }).detach();
        return 0;
    }

    // ---- tool.* helpers ----
    int Tool_Call(lua_State *L)
    {
        const char *name = luaL_checkstring(L, 1);
        size_t len = 0;
        const char *json = luaL_optlstring(L, 2, "{}", &len);
        std::atomic<bool> cancel{false};
        Core::Config cfg;
        cfg.tools = true;
        cfg.readOnly = !Host().allowChanges;
        cfg.manualActions = true;
        std::string res;
        try
        {
            res = Core::Execute(name, Core::Parse(std::string(json, len)), cfg, cancel).dump();
        }
        catch (const std::exception &e)
        {
            res = Core::Json{{"error", e.what()}}.dump();
        }
        lua_pushlstring(L, res.data(), res.size());
        return 1;
    }

    int Tool_Read(lua_State *L)
    {
        uint64_t addr = 0;
        if (!ParseUint64(L, 1, addr) || !addr) { lua_pushnil(L); lua_pushliteral(L, "Invalid address"); return 2; }
        lua_Integer count = luaL_checkinteger(L, 2);
        if (count < 1 || count > static_cast<lua_Integer>(kMaxPatchBytes))
        {
            lua_pushnil(L);
            lua_pushliteral(L, "Read count must be 1..4096");
            return 2;
        }
        std::vector<uint8_t> buf(static_cast<size_t>(count));
        if (!Core::Native::Read(static_cast<uintptr_t>(addr), buf.data(), buf.size()))
        {
            lua_pushnil(L);
            lua_pushliteral(L, "Address unreadable");
            return 2;
        }
        static const char *hexDigits = "0123456789abcdef";
        std::string out;
        out.reserve(buf.size() * 2);
        for (uint8_t b : buf) { out.push_back(hexDigits[b >> 4]); out.push_back(hexDigits[b & 0xF]); }
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }

    int Tool_Patch(lua_State *L)
    {
        uint64_t addr = 0;
        if (!ParseUint64(L, 1, addr) || !addr) { lua_pushnil(L); lua_pushliteral(L, "Invalid address"); return 2; }
        const char *hex = luaL_checkstring(L, 2);
        std::string clean;
        for (const char *p = hex; *p; ++p)
            if (!std::isspace(static_cast<unsigned char>(*p))) clean.push_back(*p);
        if (clean.empty() || (clean.size() % 2) != 0 || clean.size() > kMaxPatchBytes * 2 ||
            clean.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        {
            lua_pushnil(L); lua_pushliteral(L, "Invalid hex bytes"); return 2;
        }
        std::vector<uint8_t> rep(clean.size() / 2);
        for (size_t i = 0; i < rep.size(); ++i)
            rep[i] = static_cast<uint8_t>(std::stoul(clean.substr(i * 2, 2), nullptr, 16));

        std::vector<uint8_t> orig(rep.size());
        if (!Core::Native::Read(static_cast<uintptr_t>(addr), orig.data(), orig.size()))
        {
            lua_pushnil(L); lua_pushliteral(L, "Address unreadable"); return 2;
        }

        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.patchMtx);
        if (h.patches.size() >= kMaxPatches)
        {
            lua_pushnil(L); lua_pushliteral(L, "Patch limit reached"); return 2;
        }
        for (const auto &kv : h.patches)
        {
            if (!kv.second.active) continue;
            uintptr_t s1 = kv.second.address, e1 = s1 + kv.second.replacement.size();
            uintptr_t s2 = static_cast<uintptr_t>(addr), e2 = s2 + rep.size();
            if (s1 < e2 && s2 < e1)
            {
                lua_pushnil(L); lua_pushliteral(L, "Overlaps active patch"); return 2;
            }
        }
        if (!MemoryPatch(static_cast<uintptr_t>(addr), rep.data(), rep.size()).Modify())
        {
            lua_pushnil(L); lua_pushliteral(L, "Memory patch failed"); return 2;
        }
        uint64_t id = h.nextPatchId++;
        h.patches[id] = ScriptPatchRecord{static_cast<uintptr_t>(addr), std::move(orig), std::move(rep), true};
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    int Tool_RestorePatch(lua_State *L)
    {
        uint64_t id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.patchMtx);
        auto it = h.patches.find(id);
        if (it == h.patches.end() || !it->second.active)
        {
            lua_pushboolean(L, 0); lua_pushliteral(L, "Unknown or already restored patch ID"); return 2;
        }
        std::vector<uint8_t> cur(it->second.replacement.size());
        if (!Core::Native::Read(it->second.address, cur.data(), cur.size()) || cur != it->second.replacement)
        {
            lua_pushboolean(L, 0); lua_pushliteral(L, "Memory no longer matches patch bytes"); return 2;
        }
        if (!MemoryPatch(it->second.address, it->second.original.data(), it->second.original.size()).Modify())
        {
            lua_pushboolean(L, 0); lua_pushliteral(L, "Failed to restore memory"); return 2;
        }
        it->second.active = false;
        lua_pushboolean(L, 1);
        return 1;
    }

    int Tool_Bits32(lua_State *L) { float v = static_cast<float>(luaL_checknumber(L, 1)); uint32_t b = 0; std::memcpy(&b, &v, 4); lua_pushinteger(L, b); return 1; }
    int Tool_Bits64(lua_State *L) { double v = luaL_checknumber(L, 1); uint64_t b = 0; std::memcpy(&b, &v, 8); lua_pushinteger(L, static_cast<lua_Integer>(b)); return 1; }
    int Tool_Float32(lua_State *L) { uint32_t b = static_cast<uint32_t>(luaL_checkinteger(L, 1)); float v = 0; std::memcpy(&v, &b, 4); lua_pushnumber(L, v); return 1; }
    int Tool_Float64(lua_State *L) { uint64_t b = static_cast<uint64_t>(luaL_checkinteger(L, 1)); double v = 0; std::memcpy(&v, &b, 8); lua_pushnumber(L, v); return 1; }
    int Tool_Log(lua_State *L) { PushLog(ValueToString(L, 1)); return 0; }
    int Tool_Popup(lua_State *L)
    {
        const char *title = luaL_checkstring(L, 1);
        const char *msg = luaL_checkstring(L, 2);
        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.popupMtx);
        if (h.popups.size() < kMaxPopups)
            h.popups.push_back({title, msg});
        return 0;
    }

    void EnsureVM()
    {
        auto &h = Host();
        if (h.L) return;
        lua_State *L = lua_newstate(LuaAlloc, nullptr);
        if (!L) throw std::runtime_error("Could not initialize Lua 5.4 VM.");
        luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
        luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
        luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
        luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);
        luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1); lua_pop(L, 1);
        for (const char *blocked : {"dofile", "loadfile"})
        {
            lua_pushnil(L);
            lua_setglobal(L, blocked);
        }
        lua_sethook(L, LuaTimeoutHook, LUA_MASKCOUNT, 2000);

        // Class metatable
        luaL_newmetatable(L, kMetaClass);
        lua_pushcfunction(L, Class_ToString); lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, Class_Index); lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, Class_NewIndex); lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, Class_NewInstance); lua_setfield(L, -2, "__call");
        lua_pushcfunction(L, Class_Method); lua_setfield(L, -2, "method");
        lua_pushcfunction(L, Class_FindObjects); lua_setfield(L, -2, "findObjects");
        lua_pushcfunction(L, Class_NewArray); lua_setfield(L, -2, "newArray");
        lua_pushcfunction(L, Class_NewInstance); lua_setfield(L, -2, "new");
        lua_pushcfunction(L, Class_NewInstance); lua_setfield(L, -2, "NewObject");
        lua_pushcfunction(L, Class_Cast); lua_setfield(L, -2, "cast");
        lua_pushcfunction(L, Class_Check); lua_setfield(L, -2, "check");
        lua_pop(L, 1);

        // Type metatable
        luaL_newmetatable(L, kMetaType);
        lua_pushcfunction(L, Type_ToString); lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, Type_Index); lua_setfield(L, -2, "__index");
        lua_pop(L, 1);

        // Object metatable
        luaL_newmetatable(L, kMetaObject);
        lua_pushcfunction(L, Object_GC); lua_setfield(L, -2, "__gc");
        lua_pushcfunction(L, Object_ToString); lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, Object_Len); lua_setfield(L, -2, "__len");
        lua_pushcfunction(L, Object_Index); lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, Object_NewIndex); lua_setfield(L, -2, "__newindex");
        lua_pop(L, 1);

        // Method metatable
        luaL_newmetatable(L, kMetaMethod);
        lua_pushcfunction(L, Method_GC); lua_setfield(L, -2, "__gc");
        lua_pushcfunction(L, Method_ToString); lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, Method_Call); lua_setfield(L, -2, "__call");
        lua_pushcfunction(L, Method_Index); lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, Method_Call); lua_setfield(L, -2, "invoke");
        lua_pushcfunction(L, Method_Overload); lua_setfield(L, -2, "overload");
        lua_pushcfunction(L, Method_OnBefore); lua_setfield(L, -2, "onBefore");
        lua_pushcfunction(L, Method_OnAfter); lua_setfield(L, -2, "onAfter");
        lua_pushcfunction(L, Method_ClearHooks); lua_setfield(L, -2, "clearHooks");
        lua_pop(L, 1);

        // Global constructors/tables: Class, Type, Object, Method
        lua_newtable(L);
        lua_pushcfunction(L, Lua_FindClassFn); lua_setfield(L, -2, "fromName");
        lua_pushcfunction(L, Lua_ClassFromObject); lua_setfield(L, -2, "fromObject");
        lua_newtable(L);
        lua_pushcfunction(L, [](lua_State *S) -> int {
            lua_remove(S, 1);
            return Lua_FindClassFn(S);
        });
        lua_setfield(L, -2, "__call");
        lua_setmetatable(L, -2);
        lua_setglobal(L, "Class");

        lua_newtable(L);
        lua_pushcfunction(L, Lua_TypeFromName); lua_setfield(L, -2, "fromName");
        lua_newtable(L);
        lua_pushcfunction(L, [](lua_State *S) -> int {
            lua_remove(S, 1);
            return Lua_TypeFromName(S);
        });
        lua_setfield(L, -2, "__call");
        lua_setmetatable(L, -2);
        lua_setglobal(L, "Type");

        lua_newtable(L);
        lua_pushcfunction(L, Lua_ObjectFromAddress); lua_setfield(L, -2, "fromAddress");
        lua_newtable(L);
        lua_pushcfunction(L, [](lua_State *S) -> int {
            lua_remove(S, 1);
            return Lua_ObjectFromAddress(S);
        });
        lua_setfield(L, -2, "__call");
        lua_setmetatable(L, -2);
        lua_setglobal(L, "Object");

        lua_newtable(L);
        lua_pushcfunction(L, Lua_MethodFromAddress); lua_setfield(L, -2, "fromAddress");
        lua_setglobal(L, "Method");

        // il2cpp table
        lua_newtable(L);
        lua_pushcfunction(L, Il2cpp_AllImages); lua_setfield(L, -2, "allImages");
        lua_pushcfunction(L, Lua_FindClassFn); lua_setfield(L, -2, "findClass");
        lua_pushcfunction(L, Il2cpp_FindObjects); lua_setfield(L, -2, "findObjects");
        lua_pushcfunction(L, Il2cpp_NewArray); lua_setfield(L, -2, "newArray");
        lua_pushcfunction(L, Il2cpp_DumpObject); lua_setfield(L, -2, "dumpObject");
        lua_pushcfunction(L, Il2cpp_Perform); lua_setfield(L, -2, "perform");
        lua_pushcfunction(L, Il2cpp_PerformAsync); lua_setfield(L, -2, "performAsync");
        lua_setglobal(L, "il2cpp");

        // tool table
        lua_newtable(L);
        lua_pushcfunction(L, Tool_Call); lua_setfield(L, -2, "call");
        lua_pushcfunction(L, Tool_Read); lua_setfield(L, -2, "read");
        lua_pushcfunction(L, Tool_Patch); lua_setfield(L, -2, "patch");
        lua_pushcfunction(L, Tool_RestorePatch); lua_setfield(L, -2, "restorePatch");
        lua_pushcfunction(L, Tool_Bits32); lua_setfield(L, -2, "bits32");
        lua_pushcfunction(L, Tool_Bits64); lua_setfield(L, -2, "bits64");
        lua_pushcfunction(L, Tool_Float32); lua_setfield(L, -2, "float32");
        lua_pushcfunction(L, Tool_Float64); lua_setfield(L, -2, "float64");
        lua_pushcfunction(L, Tool_Log); lua_setfield(L, -2, "log");
        lua_pushcfunction(L, Tool_Popup); lua_setfield(L, -2, "popup");
        lua_setglobal(L, "tool");

        lua_pushcfunction(L, Lua_Print); lua_setglobal(L, "print");
        lua_pushcfunction(L, Lua_SetUpdateCallback); lua_setglobal(L, "setUpdateCallback");
        lua_pushcfunction(L, Lua_Hook); lua_setglobal(L, "hook");

        Core::LuaNativeOptions nopts;
        nopts.allowWrites = []() { return true; };
        nopts.logFn = [](const std::string &msg) { PushLog(msg); };
        nopts.enableHooks = true;
        nopts.vmMtx = &h.vmMtx;
        nopts.getLiveState = []() -> lua_State * { return Host().L; };
        Core::RegisterUniversalLuaApis(L, nopts);

        h.L = L;
    }
} // namespace

    std::string Run(const std::string &source, bool allowChanges, std::atomic<bool> &cancel)
    {
        if (source.empty())
            return "Error: Empty script.";
        auto &h = Host();
        std::lock_guard<std::recursive_mutex> lock(h.vmMtx);
        try
        {
            EnsureVM();
            h.allowChanges = allowChanges;
            h.activeCancel = &cancel;
            h.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            h.hasDeadline = true;
            int top = lua_gettop(h.L);
            if (luaL_loadbufferx(h.L, source.data(), source.size(), "LibToolScript", "t") != LUA_OK)
            {
                std::string err = lua_tostring(h.L, -1) ? lua_tostring(h.L, -1) : "Syntax error.";
                lua_settop(h.L, top);
                h.hasDeadline = false;
                h.activeCancel = nullptr;
                PushLog("[error] " + err);
                return "Syntax error: " + err;
            }
            int res = lua_pcall(h.L, 0, LUA_MULTRET, 0);
            h.hasDeadline = false;
            h.activeCancel = nullptr;
            if (res != LUA_OK)
            {
                std::string err = lua_tostring(h.L, -1) ? lua_tostring(h.L, -1) : "Runtime error.";
                lua_settop(h.L, top);
                PushLog("[error] " + err);
                return "Runtime error: " + err;
            }
            int nret = lua_gettop(h.L) - top;
            std::string summary = "OK";
            if (nret > 0)
            {
                summary.clear();
                for (int i = 1; i <= nret; ++i)
                {
                    if (i > 1) summary += ", ";
                    summary += ValueToString(h.L, top + i);
                }
            }
            lua_settop(h.L, top);
            return summary;
        }
        catch (const std::exception &e)
        {
            h.hasDeadline = false;
            h.activeCancel = nullptr;
            return std::string("Error: ") + e.what();
        }
    }

    void TickUpdate(float deltaSeconds)
    {
        auto &h = Host();
        std::unique_lock<std::recursive_mutex> lock(h.vmMtx, std::try_to_lock);
        if (!lock.owns_lock() || !h.L || h.updateRef == LUA_NOREF) return;
        StateHolder::renderThreadFlag++;
        int top = lua_gettop(h.L);
        lua_rawgeti(h.L, LUA_REGISTRYINDEX, h.updateRef);
        lua_pushnumber(h.L, deltaSeconds);
        h.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        h.hasDeadline = true;
        if (lua_pcall(h.L, 1, 0, 0) != LUA_OK)
        {
            const char *err = lua_tostring(h.L, -1);
            PushLog(std::string("[update error] ") + (err ? err : "failed"));
            luaL_unref(h.L, LUA_REGISTRYINDEX, h.updateRef);
            h.updateRef = LUA_NOREF;
        }
        h.hasDeadline = false;
        lua_settop(h.L, top);
        StateHolder::renderThreadFlag--;
    }

    void StopUpdate()
    {
        auto &h = Host();
        std::lock_guard<std::recursive_mutex> lock(h.vmMtx);
        if (h.L && h.updateRef != LUA_NOREF)
        {
            luaL_unref(h.L, LUA_REGISTRYINDEX, h.updateRef);
            h.updateRef = LUA_NOREF;
        }
    }

    bool HasUpdateCallback()
    {
        auto &h = Host();
        return h.L && h.updateRef != LUA_NOREF;
    }

    void ResetVM()
    {
        auto &h = Host();
        lua_State *oldL = nullptr;
        {
            std::lock_guard<std::recursive_mutex> lock(h.vmMtx);
            {
                std::lock_guard<std::mutex> hlock(h.hookMtx);
                h.hooks.clear();
            }
            h.updateRef = LUA_NOREF;
            oldL = h.L;
            h.L = nullptr;
            h.allocated = 0;
        }
        Core::ClearUniversalLuaHooks(oldL);
        Frida::ClearAllScriptHooks();
        if (oldL)
        {
            lua_close(oldL);
        }
        PushLog("[vm] Lua VM reset.");
    }

    std::vector<std::string> GetLogs()
    {
        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.logMtx);
        return {h.logs.begin(), h.logs.end()};
    }

    void ClearLogs()
    {
        auto &h = Host();
        std::lock_guard<std::mutex> lock(h.logMtx);
        h.logs.clear();
    }

    void AppendLog(const std::string &line)
    {
        PushLog(line);
    }

    void DrawPopups()
    {
        auto &h = Host();
        static PopupMessage current{};
        static bool showing = false;
        if (!showing)
        {
            std::lock_guard<std::mutex> lock(h.popupMtx);
            if (!h.popups.empty())
            {
                current = std::move(h.popups.front());
                h.popups.pop_front();
                showing = true;
                ImGui::OpenPopup("LuaScriptPopup###LuaPopup");
            }
        }
        if (showing)
        {
            if (ImGui::BeginPopupModal("LuaScriptPopup###LuaPopup", &showing, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::TextColored(WorkspaceUI::Colors().accentText, "%s", current.title.c_str());
                ImGui::Separator();
                ImGui::TextWrapped("%s", current.message.c_str());
                ImGui::Spacing();
                WorkspaceUI::PushProminentButton();
                bool closeOk = ImGui::Button("OK", ImVec2(ImGui::GetFontSize() * 6.f, 0));
                WorkspaceUI::PopProminentButton();
                if (closeOk)
                {
                    showing = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }
    }

    std::vector<std::string> ListScripts()
    {
        std::vector<std::string> names;
        auto base = Core::PrivateDirectory();
        if (base.empty()) return names;
        std::string dirPath = base + "/scripts";
        if (auto *dir = opendir(dirPath.c_str()))
        {
            int count = 0;
            while (auto *entry = readdir(dir))
            {
                if (++count > 256) break;
                std::string fn(entry->d_name);
                if (fn.size() > 4 && fn.substr(fn.size() - 4) == ".lua")
                    names.push_back(fn.substr(0, fn.size() - 4));
            }
            closedir(dir);
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    std::string ReadScript(const std::string &stem, std::string &errorOut)
    {
        try
        {
            auto path = ValidScriptPath(stem);
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            auto len = file.tellg();
            if (!file || len < 0)
                throw std::runtime_error("Cannot read script.");
            std::string buf(static_cast<size_t>(len), '\0');
            file.seekg(0);
            file.read(buf.data(), len);
            if (!file) throw std::runtime_error("Read failed.");
            errorOut.clear();
            return buf;
        }
        catch (const std::exception &e)
        {
            errorOut = e.what();
            return "";
        }
    }

    bool WriteScript(const std::string &stem, const std::string &content, std::string &errorOut)
    {
        try
        {
            auto path = ValidScriptPath(stem);
            auto tmp = path + ".tmp";
            std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
            file.write(content.data(), static_cast<std::streamsize>(content.size()));
            file.close();
            if (!file || chmod(tmp.c_str(), 0600) != 0 || rename(tmp.c_str(), path.c_str()) != 0)
            {
                remove(tmp.c_str());
                throw std::runtime_error("Could not write script.");
            }
            errorOut.clear();
            return true;
        }
        catch (const std::exception &e)
        {
            errorOut = e.what();
            return false;
        }
    }

    bool DeleteScript(const std::string &stem, std::string &errorOut)
    {
        try
        {
            auto path = ValidScriptPath(stem);
            if (remove(path.c_str()) != 0)
                throw std::runtime_error("Could not delete script.");
            errorOut.clear();
            return true;
        }
        catch (const std::exception &e)
        {
            errorOut = e.what();
            return false;
        }
    }

    bool RenameScript(const std::string &oldStem, const std::string &newStem, std::string &errorOut)
    {
        try
        {
            auto oldPath = ValidScriptPath(oldStem);
            auto newPath = ValidScriptPath(newStem);
            if (rename(oldPath.c_str(), newPath.c_str()) != 0)
                throw std::runtime_error("Could not rename script.");
            errorOut.clear();
            return true;
        }
        catch (const std::exception &e)
        {
            errorOut = e.what();
            return false;
        }
    }
} // namespace ScriptEngine
