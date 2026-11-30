// LuaRunner — run Lua scripts inside Libtool against the live IL2CPP runtime.
//
// Lua 5.4.7, vendored in ../lua/src (see lua/README-LUA.txt).
// One lua_State, owned by this module. Call ONLY from the ImGui draw
// thread (lua_State is not thread-safe).
//
// Example script (paste into the Lua tab, press Run):
//   ---------------------------------------------------------------
//   tool.log("hello from Lua, game: " .. tool.findClass("UnityEngine.Application"))
//
//   -- list methods of a class
//   for i, m in ipairs(tool.getMethods("UnityEngine.Application")) do
//       tool.log(i .. ": " .. m)
//   end
//
//   -- call PurchaseById (static, one string arg) and print the result
//   local r = tool.call("StoreManager", "PurchaseById", {"com.game.gems100"})
//   tool.log("PurchaseById -> " .. tostring(r))
//
//   -- force a bool method to always return true (real patch, see .cpp)
//   tool.patchReturnTrue("StoreManager", "IsPremiumUnlocked")
//   ---------------------------------------------------------------
//
// Binding surface (global table `tool`):
//   tool.log(msg)                              -> nil
//   tool.findClass(name)                       -> string full name | nil
//   tool.getMethods(className)                 -> table of method names
//   tool.call(class, method, argsTable?)       -> string (ToString) | nil
//   tool.patchReturnTrue(class, method)        -> bool
//   tool.restorePatch(class, method)           -> bool (undo patchReturnTrue)
//
// Limits (honest, by design):
//   * tool.call supports string / number / boolean / enum-name args only,
//     matching the types ClassesTab::CallerView already boxes. Object
//     args are NOT supported from Lua.
//   * Instance methods run against the FIRST live object found by
//     Il2cpp::GC::FindObjects. If no live instance exists, tool.call
//     returns nil + logs "no live instance" — it does NOT invent one.
//   * patchReturnTrue only works on methods returning System.Boolean
//     and does NOT restore automatically; use tool.restorePatch or
//     restart the game. It also refuses a method that is already
//     patched by this module (original bytes are kept for restore).
#pragma once

#include <string>

namespace LuaRunner
{
    bool Init();
    void Shutdown();
    bool IsReady();

    // Run code. On failure returns false; see LastError() / GetOutputLog().
    bool RunString(const std::string &code);
    bool RunFile(const std::string &path);

    std::string LastError();
    std::string GetOutputLog();
    void ClearOutput();
    void Log(const std::string &msg);

    // Script editor persistence: <persistentDataPath>/lua_script.lua
    std::string GetScript();
    void SetScript(const std::string &script);
    bool SaveScript();
    bool LoadScript();
    std::string ScriptPath();
} // namespace LuaRunner
