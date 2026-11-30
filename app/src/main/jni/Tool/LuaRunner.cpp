// LuaRunner — see LuaRunner.h for the contract.
// Threading: draw thread ONLY. lua_State is not thread-safe.
#include "LuaRunner.h"

#include "Il2cpp/Il2cpp.h"
#include "Includes/Logger.h"
#include "KittyMemory/KittyMemory.h"
#include "ModMenuGenerator.h"
#include "Patcher.h"
#include "Tool/Disassembler.h"
#include "Tool/Util.h"

extern "C"
{
#include "../lua/src/lua.h"
#include "../lua/src/lauxlib.h"
#include "../lua/src/lualib.h"
}

#include <cstring>
#include <sys/mman.h>
#include <unordered_map>
#include <vector>

namespace LuaRunner
{
    namespace
    {
        lua_State *L = nullptr;
        std::string g_lastError;
        std::string g_outputLog;
        std::string g_script;
        bool g_ready = false;

        // Original bytes overwritten by tool.patch* (see below), keyed
        // by method, so tool.restorePatch() can undo the patch in-session.
        std::unordered_map<MethodInfo *, std::vector<uint8_t>> g_patched;

        // Menu dari script: hasil parse tabel global `menu` setelah
        // RunString/RunFile berhasil (lihat LuaRunner.h).
        std::vector<ScriptMenuItem> g_scriptMenu;

        // Forward declarations (dipakai binding patch di bawah).
        bool ApplyLuaPatch(MethodInfo *method, Patcher &p, const std::string &desc);
        MethodInfo *FindLuaMethod(lua_State *ls, const char *className, const char *methodName);
        const char *SafeReturnTypeName(MethodInfo *method);

        void AppendLog(const std::string &line)
        {
            g_outputLog += line;
            if (line.empty() || line.back() != '\n')
                g_outputLog += '\n';
            LOGD("[Lua] %s", line.c_str());
        }

        // Convert a RuntimeInvoke result to a display string, mirroring
        // ClassesTab::CallerView's result handling.
        std::string ResultToString(Il2CppObject *result)
        {
            if (!result)
                return std::string();
            auto resultType = Il2cpp::GetClassType(result->klass);
            if (resultType->isPrimitive())
            {
                std::vector<uintptr_t> visited;
                auto j = result->dump(visited, 1);
                return j.begin().value().dump();
            }
            if (strcmp(resultType->getName(), "System.String") == 0)
                return ((Il2CppString *)result)->to_string();
            if (resultType->isEnum())
                return result->invoke_method<Il2CppString *>("ToString")->to_string();
            auto toString = result->klass->getMethod("ToString", 0);
            if (toString)
            {
                Il2CppString *str = nullptr;
                if (resultType->isValueType())
                {
                    auto thizz = Il2cpp::GetUnboxedValue(result);
                    str = (Il2CppString *)Il2cpp::RuntimeInvokeConvertArgs(toString, thizz, nullptr, 0);
                }
                else
                {
                    str = toString->invoke_static<Il2CppString *>(result);
                }
                if (str)
                    return str->to_string();
                return "the call returned null";
            }
            char buf[32]{0};
            snprintf(buf, sizeof(buf), "%p", result);
            return buf;
        }

        // Box one Lua value into the Il2CppObject* RuntimeInvokeConvertArgs
        // expects, following ClassesTab::CallerView's per-type boxing.
        // Returns nullptr + sets err on unsupported type/value.
        Il2CppObject *BoxArg(lua_State *ls, int idx, Il2CppType *type, std::string &err)
        {
            const char *typeName = type->getName();
            int lt = lua_type(ls, idx);
            if (strcmp(typeName, "System.String") == 0)
            {
                if (lt != LUA_TSTRING)
                {
                    err = "arg for System.String must be a string";
                    return nullptr;
                }
                return Il2cpp::NewString(lua_tostring(ls, idx));
            }
            if (strcmp(typeName, "System.Boolean") == 0)
            {
                if (lt != LUA_TBOOLEAN)
                {
                    err = "arg for System.Boolean must be a boolean";
                    return nullptr;
                }
                // CallerView boxes bool as int 1/0 (raw bool sometimes crashes).
                ValueType<int> v{lua_toboolean(ls, idx) ? 1 : 0};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.Int32") == 0 || strcmp(typeName, "System.Int16") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for integer type must be a number";
                    return nullptr;
                }
                ValueType<int> v{(int)lua_tointeger(ls, idx)};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.Int64") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for System.Int64 must be a number";
                    return nullptr;
                }
                ValueType<long> v{(long)lua_tointeger(ls, idx)};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.UInt32") == 0 || strcmp(typeName, "System.UInt16") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for unsigned integer type must be a number";
                    return nullptr;
                }
                ValueType<unsigned int> v{(unsigned int)lua_tointeger(ls, idx)};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.UInt64") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for System.UInt64 must be a number";
                    return nullptr;
                }
                ValueType<unsigned long> v{(unsigned long)lua_tointeger(ls, idx)};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.Single") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for System.Single must be a number";
                    return nullptr;
                }
                ValueType<float> v{(float)lua_tonumber(ls, idx)};
                return v.box(type->getClass());
            }
            if (strcmp(typeName, "System.Double") == 0)
            {
                if (lt != LUA_TNUMBER)
                {
                    err = "arg for System.Double must be a number";
                    return nullptr;
                }
                ValueType<double> v{(double)lua_tonumber(ls, idx)};
                return v.box(type->getClass());
            }
            if (type->isEnum())
            {
                // Enum by field name, e.g. tool.call("X", "SetMode", {"Hard"})
                if (lt != LUA_TSTRING)
                {
                    err = "arg for enum must be the field name string";
                    return nullptr;
                }
                auto field = type->getClass()->getField(lua_tostring(ls, idx));
                if (!field)
                {
                    err = std::string("unknown enum field: ") + lua_tostring(ls, idx);
                    return nullptr;
                }
                return field->getStaticValue<ValueType<int>>().box(type->getClass());
            }
            err = std::string("unsupported arg type from Lua: ") + typeName +
                  " (only string/number/boolean/enum-name are supported)";
            return nullptr;
        }

        int LuaLog(lua_State *ls)
        {
            const char *msg = luaL_checkstring(ls, 1);
            AppendLog(msg);
            return 0;
        }

        int LuaFindClass(lua_State *ls)
        {
            const char *name = luaL_checkstring(ls, 1);
            auto klass = Il2cpp::FindClass(name);
            if (!klass)
            {
                lua_pushnil(ls);
                return 1;
            }
            lua_pushstring(ls, klass->getFullName().c_str());
            return 1;
        }

        int LuaGetMethods(lua_State *ls)
        {
            const char *name = luaL_checkstring(ls, 1);
            auto klass = Il2cpp::FindClass(name);
            lua_newtable(ls);
            if (!klass)
            {
                AppendLog(std::string("getMethods: class not found: ") + name);
                return 1;
            }
            auto methods = klass->getMethods();
            int i = 1;
            for (auto m : methods)
            {
                lua_pushstring(ls, m->getName());
                lua_rawseti(ls, -2, i++);
            }
            return 1;
        }

        int LuaCall(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            // args table is optional; arg count selects the overload.
            int argCount = 0;
            if (lua_istable(ls, 3))
                argCount = (int)lua_rawlen(ls, 3);
            else if (!lua_isnoneornil(ls, 3))
                return luaL_error(ls, "tool.call: 3rd arg must be a table or nil");

            auto method = Il2cpp::FindMethod(className, methodName, (size_t)argCount);
            if (!method)
            {
                std::string err = std::string("method not found: ") + className + "::" + methodName + " (" +
                                  std::to_string(argCount) + " args)";
                AppendLog(err);
                lua_pushnil(ls);
                return 1;
            }
            auto paramsInfo = method->getParamsInfo();
            if ((int)paramsInfo.size() != argCount)
            {
                std::string err = "tool.call: overload has " + std::to_string(paramsInfo.size()) +
                                  " params, got " + std::to_string(argCount);
                AppendLog(err);
                lua_pushnil(ls);
                return 1;
            }

            bool isStatic = Il2cpp::GetIsMethodStatic(method);
            Il2CppObject *thiz = nullptr;
            if (!isStatic)
            {
                auto klass = method->getClass();
                auto objects = Il2cpp::GC::FindObjects(klass);
                if (objects.empty())
                {
                    std::string err = std::string("no live instance of ") + className +
                                      " — instance method cannot be called (start the game "
                                      "flow that creates one, then retry)";
                    AppendLog(err);
                    lua_pushnil(ls);
                    return 1;
                }
                thiz = objects.front();
            }

            std::vector<Il2CppObject *> boxed(argCount, nullptr);
            for (int k = 0; k < argCount; k++)
            {
                lua_rawgeti(ls, 3, k + 1);
                std::string err;
                boxed[k] = BoxArg(ls, -1, paramsInfo[k].second, err);
                lua_pop(ls, 1);
                if (!err.empty())
                {
                    AppendLog("tool.call: " + err);
                    lua_pushnil(ls);
                    return 1;
                }
            }

            Il2CppObject *result = nullptr;
            Il2CppObject **params = argCount > 0 ? boxed.data() : nullptr;
            if (thiz && Il2cpp::GetClassType(thiz->klass)->isValueType())
            {
                auto thizz = Il2cpp::GetUnboxedValue(thiz);
                result = Il2cpp::RuntimeInvokeConvertArgs(method, thizz, params, argCount);
            }
            else
            {
                result = Il2cpp::RuntimeInvokeConvertArgs(method, thiz, params, argCount);
            }
            if (!result || strcmp(method->getName(), ".ctor") == 0)
            {
                AppendLog("tool.call: returned null");
                lua_pushnil(ls);
                return 1;
            }
            lua_pushstring(ls, ResultToString(result).c_str());
            return 1;
        }

        int LuaPatchReturnTrue(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            auto method = Il2cpp::FindMethod(className, methodName);
            if (!method)
            {
                AppendLog(std::string("patchReturnTrue: method not found: ") + className + "::" + methodName);
                lua_pushboolean(ls, 0);
                return 1;
            }
            const char *retName = SafeReturnTypeName(method);
            if (strcmp(retName, "System.Boolean") != 0)
            {
                AppendLog(std::string("patchReturnTrue: return type is ") + retName +
                          ", only System.Boolean is supported");
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            p.movBool(true);
            p.ret();
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName +
                                               " -> always true (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        // Tulis byte patch (sudah dirakit di Patcher) ke method dan
        // simpan byte asli di g_patched agar tool.restorePatch() bisa
        // mengembalikan. False bila method sudah di-patch modul ini.
        bool ApplyLuaPatch(MethodInfo *method, Patcher &p, const std::string &desc)
        {
            if (g_patched.find(method) != g_patched.end())
            {
                AppendLog(desc + " — already patched by LuaRunner (use tool.restorePatch to undo)");
                return false;
            }
            // HARNESS: the old code recorded p.patch() blindly — on a
            // refused patch that is an EMPTY vector, so a later
            // restorePatch would "succeed" while restoring nothing.
            // Only record a patch that actually landed.
            std::vector<uint8_t> orig = p.patch();
            if (orig.empty())
            {
                AppendLog(desc + " — patch failed (see log)");
                return false;
            }
            g_patched[method] = orig;
            AppendLog(desc);
            return true;
        }

        MethodInfo *FindLuaMethod(lua_State *ls, const char *className, const char *methodName)
        {
            auto method = Il2cpp::FindMethod(className, methodName);
            if (!method)
                AppendLog(std::string("method not found: ") + className + "::" + methodName);
            return method;
        }

        // True bila return type method salah satu tipe integer IL2CPP.
        // HARNESS (30 Nov, fix round 2, F17): getReturnType() can return
        // null (unresolved metadata) — every LuaPatch* below called
        // ->getName() on it unconditionally (UBSan "member call on null
        // pointer", proven by tests-host/test_lua_restore). Centralise
        // the null-safe name here; unknown type reads as "" and the
        // patch is refused by the type check instead of crashing.
        const char *SafeReturnTypeName(MethodInfo *method)
        {
            auto *rt = method ? method->getReturnType() : nullptr;
            return rt && rt->getName() ? rt->getName() : "";
        }

        bool IsIntReturnType(const char *retName)
        {
            if (!retName)
                return false;
            return strcmp(retName, "System.Int16") == 0 || strcmp(retName, "System.Int32") == 0 ||
                   strcmp(retName, "System.Int64") == 0 || strcmp(retName, "System.UInt16") == 0 ||
                   strcmp(retName, "System.UInt32") == 0 || strcmp(retName, "System.UInt64") == 0 ||
                   strcmp(retName, "System.SByte") == 0 || strcmp(retName, "System.Byte") == 0;
        }

        bool Is64BitReturnType(const char *retName)
        {
            return strcmp(retName, "System.Int64") == 0 || strcmp(retName, "System.UInt64") == 0;
        }

        bool IsUnsignedReturnType(const char *retName)
        {
            return strncmp(retName, "System.UInt", 11) == 0 || strcmp(retName, "System.Byte") == 0;
        }

        int LuaPatchReturnFalse(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            auto method = FindLuaMethod(ls, className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            const char *retName = SafeReturnTypeName(method);
            if (strcmp(retName, "System.Boolean") != 0)
            {
                AppendLog(std::string("patchReturnFalse: return type is ") + retName +
                          ", only System.Boolean is supported");
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            p.movBool(false);
            p.ret();
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName +
                                               " -> always false (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        int LuaPatchReturnInt(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            lua_Integer value = luaL_checkinteger(ls, 3);
            auto method = FindLuaMethod(ls, className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            const char *retName = SafeReturnTypeName(method);
            if (!IsIntReturnType(retName))
            {
                AppendLog(std::string("patchReturnInt: return type is ") + retName +
                          ", only integer return types are supported");
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            if (Is64BitReturnType(retName))
            {
                if (IsUnsignedReturnType(retName))
                    p.movUInt64(static_cast<uint64_t>(value));
                else
                    p.movInt64(static_cast<int64_t>(value));
            }
            else
            {
                if (IsUnsignedReturnType(retName))
                    p.movUInt32(static_cast<uint32_t>(value));
                else
                    p.movInt32(static_cast<int32_t>(value));
            }
            p.ret();
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName + " -> " +
                                               std::to_string((long long)value) +
                                               " (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        int LuaPatchReturnFloat(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            lua_Number value = luaL_checknumber(ls, 3);
            auto method = FindLuaMethod(ls, className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            const char *retName = SafeReturnTypeName(method);
            if (strcmp(retName, "System.Single") != 0 && strcmp(retName, "System.Double") != 0)
            {
                AppendLog(std::string("patchReturnFloat: return type is ") + retName +
                          ", only System.Single / System.Double are supported");
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            p.movFloat(static_cast<float>(value));
            p.ret();
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName + " -> " +
                                               std::to_string((double)value) +
                                               " (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        int LuaPatchReturnNull(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            auto method = FindLuaMethod(ls, className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            p.movPtr(nullptr);
            p.ret();
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName +
                                               " -> null (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        int LuaPatchSkip(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            auto method = FindLuaMethod(ls, className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            Patcher p{method};
            p.ret(); // ret saja — badan method dilewati
            bool ok = ApplyLuaPatch(method, p, std::string("patched ") + className + "::" + methodName +
                                               " -> skipped (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, ok ? 1 : 0);
            return 1;
        }

        int LuaRestorePatch(lua_State *ls)
        {
            const char *className = luaL_checkstring(ls, 1);
            const char *methodName = luaL_checkstring(ls, 2);
            auto method = Il2cpp::FindMethod(className, methodName);
            if (!method)
            {
                lua_pushboolean(ls, 0);
                return 1;
            }
            auto it = g_patched.find(method);
            if (it == g_patched.end())
            {
                AppendLog("restorePatch: no LuaRunner patch recorded for this method");
                lua_pushboolean(ls, 0);
                return 1;
            }
            // HARNESS (30 Nov, fix round 2): the old code memcpy'd the
            // original bytes back with no null check on methodPointer and
            // no page-protection change. If the game unloaded after the
            // patch, methodPointer is stale/unmapped and the memcpy
            // segfaults the draw thread (proven by
            // tests-host/test_lua_restore). Refuse when there is nothing
            // valid to restore or the code is no longer readable, and
            // make the page writable first (like Patcher::patch()).
            if (!method->methodPointer || it->second.empty())
            {
                AppendLog("restorePatch: no valid patch recorded / method has no code address");
                g_patched.erase(it);
                lua_pushboolean(ls, 0);
                return 1;
            }
            if (!Disassembler::IsReadable(method->methodPointer, it->second.size()))
            {
                AppendLog("restorePatch: method code is no longer readable (game unloaded?)");
                lua_pushboolean(ls, 0);
                return 1;
            }
            if (!KittyMemory::ProtectAddr(method->methodPointer, it->second.size(),
                                          PROT_READ | PROT_WRITE | PROT_EXEC))
            {
                AppendLog("restorePatch: cannot make method code writable");
                lua_pushboolean(ls, 0);
                return 1;
            }
            memcpy(method->methodPointer, it->second.data(), it->second.size());
            g_patched.erase(it);
            AppendLog(std::string("restored ") + className + "::" + methodName);
            lua_pushboolean(ls, 1);
            return 1;
        }

        void RegisterToolTable(lua_State *ls)
        {
            lua_newtable(ls);
            lua_pushcfunction(ls, LuaLog);
            lua_setfield(ls, -2, "log");
            lua_pushcfunction(ls, LuaFindClass);
            lua_setfield(ls, -2, "findClass");
            lua_pushcfunction(ls, LuaGetMethods);
            lua_setfield(ls, -2, "getMethods");
            lua_pushcfunction(ls, LuaCall);
            lua_setfield(ls, -2, "call");
            lua_pushcfunction(ls, LuaPatchReturnTrue);
            lua_setfield(ls, -2, "patchReturnTrue");
            lua_pushcfunction(ls, LuaPatchReturnFalse);
            lua_setfield(ls, -2, "patchReturnFalse");
            lua_pushcfunction(ls, LuaPatchReturnInt);
            lua_setfield(ls, -2, "patchReturnInt");
            lua_pushcfunction(ls, LuaPatchReturnFloat);
            lua_setfield(ls, -2, "patchReturnFloat");
            lua_pushcfunction(ls, LuaPatchReturnNull);
            lua_setfield(ls, -2, "patchReturnNull");
            lua_pushcfunction(ls, LuaPatchSkip);
            lua_setfield(ls, -2, "patchSkip");
            lua_pushcfunction(ls, LuaRestorePatch);
            lua_setfield(ls, -2, "restorePatch");
            lua_setglobal(ls, "tool");
        }

        // ---- Menu dari script (tabel global `menu`) ----
        // Pembaca field satu item menu. `idx` = indeks stack tabel item.
        // Semua fungsi menyeimbangkan stack sendiri (nilai sementara di-pop).

        std::string GetMenuStringField(lua_State *ls, int idx, const char *key, const std::string &fallback)
        {
            lua_getfield(ls, idx, key);
            std::string v = fallback;
            if (lua_isstring(ls, -1))
                v = lua_tostring(ls, -1);
            lua_pop(ls, 1);
            return v;
        }

        double GetMenuNumberField(lua_State *ls, int idx, const char *key, double fallback)
        {
            lua_getfield(ls, idx, key);
            double v = fallback;
            if (lua_isnumber(ls, -1))
                v = lua_tonumber(ls, -1);
            lua_pop(ls, 1);
            return v;
        }

        bool GetMenuBoolField(lua_State *ls, int idx, const char *key, bool fallback)
        {
            lua_getfield(ls, idx, key);
            bool v = fallback;
            if (lua_isboolean(ls, -1))
                v = lua_toboolean(ls, -1) != 0;
            lua_pop(ls, 1);
            return v;
        }

        // Ambil field fungsi sebagai registry ref (>= 0), atau -1 bila
        // field tidak ada / bukan fungsi. luaL_ref mem-pop nilainya.
        int GetMenuFunctionRef(lua_State *ls, int idx, const char *key)
        {
            lua_getfield(ls, idx, key);
            if (!lua_isfunction(ls, -1))
            {
                lua_pop(ls, 1);
                return -1;
            }
            return luaL_ref(ls, LUA_REGISTRYINDEX);
        }

        void ClearScriptMenu()
        {
            if (!L)
            {
                g_scriptMenu.clear();
                return;
            }
            for (auto &it : g_scriptMenu)
            {
                if (it.onToggleRef >= 0)
                    luaL_unref(L, LUA_REGISTRYINDEX, it.onToggleRef);
                if (it.onPressRef >= 0)
                    luaL_unref(L, LUA_REGISTRYINDEX, it.onPressRef);
                if (it.onChangeRef >= 0)
                    luaL_unref(L, LUA_REGISTRYINDEX, it.onChangeRef);
            }
            g_scriptMenu.clear();
        }

        // Baca global `menu` (tabel array) menjadi g_scriptMenu.
        // Dipanggil setelah RunString/RunFile BERHASIL. Bila global
        // tidak ada / bukan tabel / kosong, menu lama tetap dihapus dan
        // hasilnya "tidak ada menu" (bukan error).
        void ParseScriptMenu()
        {
            ClearScriptMenu();
            if (!L)
                return;
            lua_getglobal(L, "menu");
            if (!lua_istable(L, -1))
            {
                lua_pop(L, 1);
                return;
            }
            size_t n = lua_rawlen(L, -1);
            for (size_t i = 1; i <= n; i++)
            {
                lua_rawgeti(L, -1, (int)i);
                if (!lua_istable(L, -1))
                {
                    lua_pop(L, 1);
                    continue;
                }
                ScriptMenuItem item;
                item.type = GetMenuStringField(L, -1, "type", "toggle");
                if (item.type != "toggle" && item.type != "button" && item.type != "slider")
                {
                    lua_pop(L, 1);
                    continue;
                }
                item.label = GetMenuStringField(L, -1, "label", "");
                if (item.label.empty())
                    item.label = GetMenuStringField(L, -1, "name", "");
                if (item.label.empty())
                    item.label = "(tanpa label)";
                if (item.type == "slider")
                {
                    item.minValue = GetMenuNumberField(L, -1, "min", 0.0);
                    item.maxValue = GetMenuNumberField(L, -1, "max", 1.0);
                    item.sliderValue = GetMenuNumberField(L, -1, "value", item.minValue);
                    if (item.sliderValue < item.minValue)
                        item.sliderValue = item.minValue;
                    if (item.sliderValue > item.maxValue)
                        item.sliderValue = item.maxValue;
                }
                else
                {
                    item.value = GetMenuBoolField(L, -1, "value", false);
                }
                item.onToggleRef = GetMenuFunctionRef(L, -1, "onToggle");
                item.onPressRef = GetMenuFunctionRef(L, -1, "onPress");
                item.onChangeRef = GetMenuFunctionRef(L, -1, "onChange");
                // Alias generik `action`: dipakai sebagai handler sesuai
                // type bila handler spesifik tidak ada.
                if (item.onToggleRef < 0 && item.onPressRef < 0 && item.onChangeRef < 0)
                {
                    int actionRef = GetMenuFunctionRef(L, -1, "action");
                    if (actionRef >= 0)
                    {
                        if (item.type == "toggle")
                            item.onToggleRef = actionRef;
                        else if (item.type == "button")
                            item.onPressRef = actionRef;
                        else
                            item.onChangeRef = actionRef;
                    }
                }
                g_scriptMenu.push_back(item);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            if (!g_scriptMenu.empty())
                AppendLog("menu dari script: " + std::to_string(g_scriptMenu.size()) + " item");
        }

        // pcall chunk yang sudah di-load (di atas stack). Sukses ->
        // ParseScriptMenu(); gagal -> log + menu lama dihapus.
        bool RunLoadedChunk()
        {
            int status = lua_pcall(L, 0, 0, 0);
            if (status != LUA_OK)
            {
                g_lastError = lua_tostring(L, -1) ? lua_tostring(L, -1) : "runtime error";
                AppendLog("Lua runtime error: " + g_lastError);
                lua_pop(L, 1);
                ClearScriptMenu();
                return false;
            }
            ParseScriptMenu();
            return true;
        }
    } // namespace

    bool Init()
    {
        if (g_ready)
            return true;
        L = luaL_newstate();
        if (!L)
        {
            g_lastError = "luaL_newstate failed (out of memory?)";
            return false;
        }
        luaL_openlibs(L);
        RegisterToolTable(L);
        g_ready = true;
        LoadScript(); // best-effort: keep last edited script across runs
        return true;
    }

    void Shutdown()
    {
        if (L)
        {
            ClearScriptMenu();
            lua_close(L);
            L = nullptr;
        }
        g_ready = false;
        g_patched.clear();
    }

    bool IsReady() { return g_ready && L != nullptr; }

    bool RunString(const std::string &code)
    {
        if (!IsReady() && !Init())
            return false;
        g_lastError.clear();
        int status = luaL_loadstring(L, code.c_str());
        if (status != LUA_OK)
        {
            g_lastError = lua_tostring(L, -1) ? lua_tostring(L, -1) : "load error";
            AppendLog("Lua load error: " + g_lastError);
            lua_pop(L, 1);
            ClearScriptMenu();
            return false;
        }
        return RunLoadedChunk();
    }

    bool RunFile(const std::string &path)
    {
        if (!IsReady() && !Init())
            return false;
        g_lastError.clear();
        int status = luaL_loadfile(L, path.c_str());
        if (status != LUA_OK)
        {
            g_lastError = lua_tostring(L, -1) ? lua_tostring(L, -1) : "load error";
            AppendLog("Lua load error (" + path + "): " + g_lastError);
            lua_pop(L, 1);
            ClearScriptMenu();
            return false;
        }
        // Chunk file yang berhasil dijalankan juga memproses tabel
        // global `menu` yang didefinisikannya (sama seperti RunString).
        return RunLoadedChunk();
    }

    std::string LastError() { return g_lastError; }
    std::string GetOutputLog() { return g_outputLog; }
    void ClearOutput() { g_outputLog.clear(); }
    void Log(const std::string &msg) { AppendLog(msg); }

    std::string ScriptPath() { return Il2cpp::getDataPath() + "/lua_script.lua"; }

    std::string GetScript() { return g_script; }
    void SetScript(const std::string &script) { g_script = script; }

    bool SaveScript()
    {
        Util::FileWriter w("lua_script.lua");
        if (!w.exists())
            return false;
        w.write(g_script.c_str());
        return true;
    }

    bool LoadScript()
    {
        Util::FileReader r("lua_script.lua");
        if (!r.exists())
        {
            g_script = "-- Libtool Lua script\n"
                       "-- tool.log(\"hello\")\n"
                       "-- local r = tool.call(\"StoreManager\", \"PurchaseById\", {\"com.game.gems100\"})\n"
                       "-- tool.log(\"result: \" .. tostring(r))\n";
            return false;
        }
        g_script = r.read();
        return true;
    }

    // ---- Menu dari script ----

    bool HasScriptMenu() { return !g_scriptMenu.empty(); }

    const std::vector<ScriptMenuItem> &GetScriptMenu() { return g_scriptMenu; }

    void ScriptMenuToggle(size_t index, bool on)
    {
        if (!IsReady() || index >= g_scriptMenu.size())
            return;
        // Salin label dulu: handler Lua bisa saja menjalankan ulang
        // script dan mengganti g_scriptMenu di tengah pcall.
        std::string label = g_scriptMenu[index].label;
        int ref = g_scriptMenu[index].onToggleRef;
        g_scriptMenu[index].value = on;
        if (ref < 0)
            return;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        lua_pushboolean(L, on ? 1 : 0);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK)
        {
            std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
            AppendLog("menu onToggle error (" + label + "): " + err);
            lua_pop(L, 1);
        }
    }

    void ScriptMenuPress(size_t index)
    {
        if (!IsReady() || index >= g_scriptMenu.size())
            return;
        std::string label = g_scriptMenu[index].label;
        int ref = g_scriptMenu[index].onPressRef;
        if (ref < 0)
            return;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        if (lua_pcall(L, 0, 0, 0) != LUA_OK)
        {
            std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
            AppendLog("menu onPress error (" + label + "): " + err);
            lua_pop(L, 1);
        }
    }

    void ScriptMenuSlider(size_t index, double value)
    {
        if (!IsReady() || index >= g_scriptMenu.size())
            return;
        std::string label = g_scriptMenu[index].label;
        int ref = g_scriptMenu[index].onChangeRef;
        g_scriptMenu[index].sliderValue = value;
        if (ref < 0)
            return;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        lua_pushnumber(L, value);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK)
        {
            std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
            AppendLog("menu onChange error (" + label + "): " + err);
            lua_pop(L, 1);
        }
    }

    // ---- Generate script dari patch Tools (satu sumber: Features()) ----

    std::string GenerateScriptFromPatches(const std::string &projectName,
                                          ModMenuGenerator::LuaTarget target)
    {
        return ModMenuGenerator::GenerateLuaScript(projectName, target);
    }

    bool SaveGeneratedScript(const std::string &projectName, std::string &outPath,
                             ModMenuGenerator::LuaTarget target)
    {
        return ModMenuGenerator::ExportLuaScript(projectName, outPath, target);
    }
} // namespace LuaRunner
