// LuaRunner — see LuaRunner.h for the contract.
// Threading: draw thread ONLY. lua_State is not thread-safe.
#include "LuaRunner.h"

#include "Il2cpp/Il2cpp.h"
#include "Includes/Logger.h"
#include "Patcher.h"
#include "Tool/Util.h"

extern "C"
{
#include "../lua/src/lua.h"
#include "../lua/src/lauxlib.h"
#include "../lua/src/lualib.h"
}

#include <cstring>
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

        // Original bytes overwritten by patchReturnTrue, keyed by method,
        // so tool.restorePatch() can undo the patch in-session.
        std::unordered_map<MethodInfo *, std::vector<uint8_t>> g_patched;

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
            auto retType = method->getReturnType();
            if (strcmp(retType->getName(), "System.Boolean") != 0)
            {
                AppendLog(std::string("patchReturnTrue: return type is ") + retType->getName() +
                          ", only System.Boolean is supported");
                lua_pushboolean(ls, 0);
                return 1;
            }
            if (g_patched.find(method) != g_patched.end())
            {
                AppendLog("patchReturnTrue: already patched by LuaRunner (use tool.restorePatch to undo)");
                lua_pushboolean(ls, 1);
                return 1;
            }
            // Same sequence as ClassesTab::PatcherView for a bool return:
            // movBool(true); ret(); patch() writes the bytes and returns
            // the originals, which we keep for restorePatch().
            Patcher p{method};
            p.movBool(true);
            p.ret();
            g_patched[method] = p.patch();
            AppendLog(std::string("patched ") + className + "::" + methodName +
                      " -> always true (restart game or tool.restorePatch to undo)");
            lua_pushboolean(ls, 1);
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
            lua_pushcfunction(ls, LuaRestorePatch);
            lua_setfield(ls, -2, "restorePatch");
            lua_setglobal(ls, "tool");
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
            return false;
        }
        status = lua_pcall(L, 0, 0, 0);
        if (status != LUA_OK)
        {
            g_lastError = lua_tostring(L, -1) ? lua_tostring(L, -1) : "runtime error";
            AppendLog("Lua runtime error: " + g_lastError);
            lua_pop(L, 1);
            return false;
        }
        return true;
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
            return false;
        }
        status = lua_pcall(L, 0, 0, 0);
        if (status != LUA_OK)
        {
            g_lastError = lua_tostring(L, -1) ? lua_tostring(L, -1) : "runtime error";
            AppendLog("Lua runtime error: " + g_lastError);
            lua_pop(L, 1);
            return false;
        }
        return true;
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
} // namespace LuaRunner
