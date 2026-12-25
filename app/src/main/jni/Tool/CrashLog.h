#pragma once
namespace CrashLog {
// Install native fault handlers that record a backtrace to logcat and a private
// crash file, then chain to the previous handler so a tombstone is still made.
void Install();
// Re-install our handlers if Unity/Android displaced them (throttled). Call
// periodically from the render thread so faults stay captured.
void ReArm();
} // namespace CrashLog