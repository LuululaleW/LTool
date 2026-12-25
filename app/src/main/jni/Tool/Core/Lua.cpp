#include "Internal.h"
#include "LuaNativeApi.h"
#include <cstdlib>
#include <stdexcept>
extern "C"
{
#include "vendor/lua/src/lauxlib.h"
#include "vendor/lua/src/lua.h"
#include "vendor/lua/src/lualib.h"
}

namespace Core
{
namespace
{
struct Context
{
    Config config;
    std::atomic<bool> *cancel;
    Clock::time_point deadline;
    size_t allocated = 0;
    int calls = 0;
    std::string output;
};
Context *GetContext(lua_State *L)
{
    return *static_cast<Context **>(lua_getextraspace(L));
}
void *Allocate(void *ud, void *ptr, size_t oldSize, size_t newSize)
{
    auto &c = *static_cast<Context *>(ud);
    if (!ptr)
        oldSize = 0;
    if (!newSize)
    {
        c.allocated -= std::min(c.allocated, oldSize);
        free(ptr);
        return nullptr;
    }
    size_t base = c.allocated - std::min(c.allocated, oldSize);
    if (newSize > 32 * 1024 * 1024 || base > 32 * 1024 * 1024 - newSize)
        return nullptr;
    auto out = realloc(ptr, newSize);
    if (out)
        c.allocated = base + newSize;
    return out;
}
void Hook(lua_State *L, lua_Debug *)
{
    auto c = GetContext(L);
    if (*c->cancel || Clock::now() > c->deadline)
        luaL_error(L, "Lua cancelled or time budget exceeded.");
}
Json FromLuaValue(lua_State *L, int index, int depth, int &nodes, size_t &bytes)
{
    if (++nodes > 8192)
        throw std::runtime_error("JSON node limit: 8192.");
    if (depth > 16)
        throw std::runtime_error("JSON nesting limit: 16.");
    index = lua_absindex(L, index);
    switch (lua_type(L, index))
    {
    case LUA_TNIL:
        return nullptr;
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        if (lua_isinteger(L, index))
            return lua_tointeger(L, index);
        else
            return lua_tonumber(L, index);
    case LUA_TSTRING:
    {
        size_t size;
        auto s = lua_tolstring(L, index, &size);
        bytes += size;
        if (bytes > 65536)
            throw std::runtime_error("JSON strings exceeded 64 KiB.");
        return std::string(s, size);
    }
    case LUA_TTABLE:
    {
        auto length = lua_rawlen(L, index);
        if (length > 1024)
            throw std::runtime_error("Table limit: 1024.");
        Json out = length ? Json::array() : Json::object();
        int count = 0;
        lua_pushnil(L);
        while (lua_next(L, index) != 0)
        {
            if (++count > 1024)
                throw std::runtime_error("Table limit: 1024.");
            if (length)
            {
                if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 ||
                    lua_tointeger(L, -2) > static_cast<lua_Integer>(length))
                    throw std::runtime_error("Mixed tables cannot be encoded as JSON.");
            }
            else
            {
                if (lua_type(L, -2) != LUA_TSTRING)
                    throw std::runtime_error("Object keys must be strings.");
                size_t size;
                auto key = lua_tolstring(L, -2, &size);
                bytes += size;
                if (bytes > 65536)
                    throw std::runtime_error("JSON keys exceeded 64 KiB.");
                out[key] = FromLuaValue(L, -1, depth + 1, nodes, bytes);
            }
            lua_pop(L, 1);
        }
        if (length)
            for (size_t i = 1; i <= length; ++i)
            {
                lua_rawgeti(L, index, i);
                out.push_back(FromLuaValue(L, -1, depth + 1, nodes, bytes));
                lua_pop(L, 1);
            }
        return out;
    }
    default:
        throw std::runtime_error("Only JSON-compatible Lua values are supported.");
    }
}
Json FromLua(lua_State *L, int index)
{
    int nodes = 0;
    size_t bytes = 0;
    return FromLuaValue(L, index, 0, nodes, bytes);
}
void ToLua(lua_State *L, const Json &value, int depth = 0)
{
    if (depth > 16)
        throw std::runtime_error("JSON nesting limit: 16.");
    if (value.is_null())
        lua_pushnil(L);
    else if (value.is_boolean())
        lua_pushboolean(L, value.get<bool>());
    else if (value.is_number_integer())
        lua_pushinteger(L, value.get<lua_Integer>());
    else if (value.is_number())
        lua_pushnumber(L, value.get<double>());
    else if (value.is_string())
    {
        auto &text = value.get_ref<const std::string &>();
        lua_pushlstring(L, text.data(), text.size());
    }
    else
    {
        if (value.size() > 1024)
            throw std::runtime_error("JSON container limit: 1024.");
        lua_newtable(L);
        if (value.is_array())
        {
            int i = 1;
            for (const auto &item : value)
            {
                ToLua(L, item, depth + 1);
                lua_rawseti(L, -2, i++);
            }
        }
        else
            for (auto &item : value.items())
            {
                ToLua(L, item.value(), depth + 1);
                lua_setfield(L, -2, item.key().c_str());
            }
    }
}
int Call(lua_State *L)
{
    auto name = luaL_checkstring(L, 1);
    size_t size = 0;
    auto json = luaL_optlstring(L, 2, "{}", &size);
    auto c = GetContext(L);
    if (++c->calls > 64 || size > 65536 || Clock::now() > c->deadline || *c->cancel)
    {
        lua_pushliteral(L, "{\"error\":\"Lua call limit or time budget reached\"}");
        return 1;
    }
    std::string result;
    try
    {
        std::string tool(name);
        if (tool == "run_lua" || tool == "lua_probe" || tool == "batch" ||
            tool == "mcp_workflow" || tool == "game_mod")
            result = "{\"error\":\"Recursive Lua, workflow, and batch calls are disabled in Lua\"}";
        else
            result = Execute(tool, Parse(std::string(json, size)), c->config, *c->cancel).dump();
    }
    catch (const std::exception &)
    {
        result = "{\"error\":\"Invalid Lua tool arguments\"}";
    }
    if (result.size() > 65536)
        result = "{\"error\":\"Tool result exceeded Lua limit\"}";
    lua_pushlstring(L, result.data(), result.size());
    return 1;
}
int Encode(lua_State *L)
{
    auto top = lua_gettop(L);
    try
    {
        auto result = FromLua(L, 1).dump();
        if (result.size() > 65536)
            throw std::runtime_error("JSON too large.");
        lua_pushlstring(L, result.data(), result.size());
        return 1;
    }
    catch (...)
    {
        lua_settop(L, top);
        lua_pushnil(L);
        lua_pushliteral(L, "Invalid JSON value or size.");
        return 2;
    }
}
int Decode(lua_State *L)
{
    size_t size;
    auto text = luaL_checklstring(L, 1, &size);
    if (size > 65536)
    {
        lua_pushnil(L);
        return 1;
    }
    auto top = lua_gettop(L);
    try
    {
        auto json = Parse(std::string(text, size));
        ToLua(L, json);
        return 1;
    }
    catch (...)
    {
        lua_settop(L, top);
        lua_pushnil(L);
        lua_pushliteral(L, "Invalid JSON or nesting.");
        return 2;
    }
}
int Print(lua_State *L)
{
    auto c = GetContext(L);
    for (int i = 1; i <= lua_gettop(L); ++i)
    {
        size_t length = 0;
        const char *text = lua_tolstring(L, i, &length);
        if (c->output.size() < 32768)
        {
            if (i > 1)
                c->output += '\t';
            if (text)
                c->output.append(text, std::min(length, 32768 - c->output.size()));
            else
                c->output += luaL_typename(L, i);
        }
    }
    if (c->output.size() < 32768)
        c->output += '\n';
    return 0;
}
int SetupAndRun(lua_State *L)
{
    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);
    for (const char *name : {"dofile", "loadfile", "load", "collectgarbage"})
    {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    lua_pushcfunction(L, Print);
    lua_setglobal(L, "print");
    lua_newtable(L);
    lua_pushcfunction(L, Call);
    lua_setfield(L, -2, "call");
    lua_pushcfunction(L, Encode);
    lua_setfield(L, -2, "json_encode");
    lua_pushcfunction(L, Decode);
    lua_setfield(L, -2, "json_decode");
    lua_setglobal(L, "tool");

    Context *c = GetContext(L);
    LuaNativeOptions nopts;
    nopts.allowWrites = [c]() { return !c->config.readOnly; };
    nopts.logFn = [c](const std::string &s) {
        if (c->output.size() < 32768)
        {
            c->output.append(s.substr(0, 32768 - c->output.size()));
            if (c->output.size() < 32768)
                c->output.push_back('\n');
        }
    };
    nopts.enableHooks = false;
    RegisterUniversalLuaApis(L, nopts);

    static const char *kBridgePrelude = R"LUA(
local function _jcall(n, a) return tool.json_decode(tool.call(n, tool.json_encode(a or {}))) end
local _obj_mt
_obj_mt = {
  __index = function(self, k)
    local r = _jcall("read_field", {class=self._class, image=self._image, field=k, object_id=self._id})
    if r and not r.error then return r.value end
    return function(_, ...)
      local res = _jcall("invoke_method", {class=self._class, image=self._image, object_id=self._id, method=k, arguments={...}})
      return res and res.result
    end
  end,
  __newindex = function(self, k, v)
    local r = _jcall("write_field", {class=self._class, image=self._image, field=k, object_id=self._id, value=v})
    if r and r.error then error(r.error) end
  end
}
local _cls_mt = {
  __index = function(self, k)
    if k == "findObjects" then
      return function(c, scope, limit)
        local r = _jcall("find_objects", {class=c._name, image=c._image, scope=scope or "unity", limit=limit or 32})
        local out = {}
        for i, o in ipairs(r.objects or {}) do
          out[i] = setmetatable({_id=o.object_id, _class=o.class or c._name, _image=c._image}, _obj_mt)
        end
        return out
      end
    end
    local r = _jcall("read_field", {class=self._name, image=self._image, field=k})
    if r and not r.error then return r.value end
    return function(_, ...)
      local res = _jcall("invoke_method", {class=self._name, image=self._image, method=k, arguments={...}})
      return res and res.result
    end
  end,
  __newindex = function(self, k, v)
    local r = _jcall("write_field", {class=self._name, image=self._image, field=k, value=v})
    if r and r.error then error(r.error) end
  end
}
Class = {
  fromName = function(n, img) return setmetatable({_name=n, _image=img or ""}, _cls_mt) end,
  search = function(pat, lim)
    local r = _jcall("find_classes", {query=pat or "", limit=lim or 32})
    local out = {}
    for i, c in ipairs(r.classes or {}) do out[i] = c.class end
    return out
  end
}
function collectionItems(obj, limit, offset)
  if type(obj) ~= "table" or not obj._id then return {count=0, elements={}} end
  return _jcall("inspect_collection", {object_id=obj._id, limit=limit or 50, offset=offset or 0})
end
Patch = {
  method = function(c, m, mode, val) return _jcall("patch_method", {class=c._name, image=c._image, method=m, mode=mode or "return", return_value=val}) end,
  restore = function(c, m) return _jcall("restore_patch", {class=c._name, image=c._image, method=m}) end
}
)LUA";
    if (luaL_dostring(L, kBridgePrelude) != LUA_OK)
        return lua_error(L);
    size_t size;
    auto source = lua_tolstring(L, 1, &size);
    if (luaL_loadbufferx(L, source, size, "AI script", "t") != LUA_OK)
        return lua_error(L);
    lua_call(L, 0, 1);
    return 1;
}
} // namespace
Json Lua(const std::string &source, bool probe, const Config &config, std::atomic<bool> &cancel)
{
    if (source.empty())
        return {{"error", "Lua source cannot be empty."}};
    Context context;
    context.config = config;
    if (probe)
        context.config.readOnly = true;
    context.cancel = &cancel;
    context.deadline = Clock::now() + std::chrono::seconds(10);
    auto L = lua_newstate(Allocate, &context);
    if (!L)
        return {{"error", "Could not allocate Lua VM."}};
    *static_cast<Context **>(lua_getextraspace(L)) = &context;
    lua_sethook(L, Hook, LUA_MASKCOUNT, 1000);
    lua_pushcfunction(L, SetupAndRun);
    lua_pushlstring(L, source.data(), source.size());
    auto status = lua_pcall(L, 1, 1, 0);
    Json result = {{"output", context.output}, {"tool_calls", context.calls}};
    if (status != LUA_OK)
    {
        auto error = lua_tostring(L, -1);
        result["error"] = error ? std::string(error).substr(0, 4096) : "Lua failed.";
    }
    else
        try
        {
            result["result"] = FromLua(L, -1);
        }
        catch (...)
        {
            result["result"] = "Return value was not JSON-compatible.";
        }
    lua_close(L);
    return result;
}
} // namespace Core
