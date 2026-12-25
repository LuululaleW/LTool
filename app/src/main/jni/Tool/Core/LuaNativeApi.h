// app/src/main/jni/Tool/Core/LuaNativeApi.h
#pragma once

extern "C"
{
#include "vendor/lua/src/lua.h"
}
#include <functional>
#include <mutex>
#include <string>

namespace Core
{
struct LuaNativeOptions
{
    std::function<bool()> allowWrites;
    std::function<void(const std::string &)> logFn;
    bool enableHooks = true;
    std::recursive_mutex *vmMtx = nullptr;
    std::function<lua_State *()> getLiveState;
};

void RegisterUniversalLuaApis(lua_State *L, const LuaNativeOptions &opts);
void ClearUniversalLuaHooks(lua_State *ownerKey);
void RestoreAllUniversalPatches();
} // namespace Core
