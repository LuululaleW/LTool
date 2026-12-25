#pragma once
#include <android/log.h>
// Keep startup diagnostics available without enabling verbose UI or provider logs.
#define STARTUP_LOG(...) __android_log_print(ANDROID_LOG_INFO, "LibToolAIStartup", __VA_ARGS__)
