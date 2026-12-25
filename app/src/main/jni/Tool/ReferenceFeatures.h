#pragma once
#include "Il2cpp/Il2cpp.h"
#include <atomic>
#include <string>
#include <vector>
namespace ReferenceUI {
inline std::atomic<int> maxFps{60};
inline std::atomic<bool> passthrough{true};
inline bool hideFps = true, showToggler = true, transparentToggler = false;
inline bool increaseContrast = false, reduceTransparency = false;
inline std::atomic<bool> menuOpen{true};
inline bool saferInspector = true, disableMainCalls = false;
inline bool includeProperties = false;
inline int arrayMaxLength = 16;
inline int loaderDelayObserved = -1;
inline int startupDelayOverride = -1;
inline bool traceSortByHits = true;
inline bool traceDisplayAddress = false;
inline bool traceDisplayClass = true;
inline bool showScripting = true, showExplorer = true, showPatches = true, showTrace = true;
inline bool showDumper = true;
inline int language = 0;
const char *Label(const char *english, const char *vietnamese);
void ApplyBlueTheme(int themeIndex = 0);
void Poll();
void DrawOverlayTick();
struct EspVec3 { float x = 0.f, y = 0.f, z = 0.f; };
struct EspRect { float x = 0.f, y = 0.f, w = 1.f, h = 1.f; };
struct EspBounds { EspVec3 center{}; EspVec3 extents{}; };
struct UnityViewportMapping {
    float ox = 0.f, oy = 0.f;
    float sx = 1.f, sy = 1.f;
};
struct EspCameraInfo {
    Il2CppObject *cam = nullptr;
    int32_t instanceId = 0;
    std::string name;
    bool isMain = false;
    bool hasTargetTex = false;
    bool orthographic = false;
    bool isAuxName = false;
    bool hasPose = false;
    bool hasVP = false;
    int32_t cullingMask = -1;
    float depth = 0.f;
    float nearClip = 0.01f;
    float farClip = 10000.f;
    float pixW = 1920.f, pixH = 1080.f;
    EspRect rect{0.f, 0.f, 1.f, 1.f};
    EspVec3 pos{0.f, 0.f, 0.f};
    EspVec3 fwd{0.f, 0.f, 1.f};
    float vpMat[16]{}; // Column-major Projection * WorldToCamera
};
struct EspRenderCameraCache {
    bool valid = false;
    bool hasVP = false;
    bool orthographic = false;
    float nearClip = 0.01f;
    float farClip = 10000.f;
    EspRect rect{0.f, 0.f, 1.f, 1.f};
    UnityViewportMapping viewMap{};
    EspVec3 pos{0.f, 0.f, 0.f};
    EspVec3 fwd{0.f, 0.f, 1.f};
    float vpMat[16]{};
    std::string cameraName;
    std::string projectionMode;
};
struct EspAffineCalibration {
    bool enabled = false;
    float a = 1.f, b = 0.f, tx = 0.f;
    float c = 0.f, d = 1.f, ty = 0.f;
    float rmsError = 0.f;
};
void EspSetAffineCalibration(const EspAffineCalibration &cal);
EspAffineCalibration EspGetAffineCalibration();
UnityViewportMapping GetUnityViewportMapping();
std::vector<EspCameraInfo> EspEnumerateCameras();
const EspCameraInfo *EspSelectCameraForLayer(const std::vector<EspCameraInfo> &cameras, int32_t layer, int32_t preferredCamId = 0);
bool EspProjectWorld(const EspCameraInfo &ci, const UnityViewportMapping &viewMap, const EspVec3 &wp,
                     float &outNx, float &outNy, float &outZ, const char **outMode = nullptr);
bool EspQueryMergedBounds(Il2CppObject *go, const EspVec3 &worldPos, EspBounds &outBounds, bool &outHasDirect);
const char *EspProjectionModeName();
EspRenderCameraCache EspGetRenderCameraCache();
void EspUpdateRenderCameraCache(const EspCameraInfo &ci, const UnityViewportMapping &viewMap);
bool EspProjectWithCachedCamera(const EspRenderCameraCache &cam, const EspVec3 &wp,
                                float displayW, float displayH, float &outX, float &outY, float &outZ);
void EspClearVisualCache();
void TickEspOnMain();
void DrawEspOverlay();
void DrawScripting();
void DrawExplorer();
void DrawPatches();
void DrawTrace();
void RestoreAll();
void DrawHooker(MethodInfo *method);
void DrawStaticFields(Il2CppClass *klass);
bool HasOwnedChange(MethodInfo *method);
bool DrawPatchBanner(MethodInfo *method);
bool DrawPatchExtras(MethodInfo *method, bool openAdvanced = false);
bool ObjectReadable(Il2CppObject *object);
bool IsUnityObjectAlive(Il2CppObject *object);
Il2CppObject *Invoke(MethodInfo *, void *, Il2CppObject **, int, bool);
void ClearFollowedGameObjects();
void FreeMemoryCaches();
}
