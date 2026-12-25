// app/src/main/jni/Tool/Core/UnrealTools.h
#pragma once

#include "Internal.h"
#include <atomic>
#include <string>

namespace Core::Unreal
{

bool IsUnrealTool(const std::string &name);
Json ExecuteUnrealTool(const std::string &name, const Json &args, const Config &config, std::atomic<bool> &cancel);
Json QuickStatus();
void DrawUnrealTab();

} // namespace Core::Unreal
