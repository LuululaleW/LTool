#pragma once
#include <jni.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

bool SurfaceOverlayActive();

namespace SurfaceOverlay
{
bool Install(JNIEnv *env);
jclass AccountVaultClass();
const unsigned char *OverlayDexBytes(size_t &sizeOut);
void UpdatePointerGestures();
bool ActivityBridgeReady();
bool DispatchActivityTouch(float x, float y, float endX, float endY, int durationMs, int moveCount);
bool DispatchActivityKey(int keyCode);
bool DispatchPointerEvent(int pointerId, int actionKind, float x, float y);
bool SampleActivityPixels(const std::vector<std::pair<float, float>> &pts,
                          std::vector<uint32_t> &outArgb, int &outW, int &outH, uint32_t &outFrameHash);
bool GetActivityViewBounds(int &x, int &y, int &w, int &h);
std::string CaptureActivityScreen();
bool ShowTextInput(uint64_t request, const std::string &initial, bool multiline, bool secret);
bool EditTextInput(uint64_t request, const std::string &text, int action);
} // namespace SurfaceOverlay
