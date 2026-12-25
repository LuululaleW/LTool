#include <sys/types.h>
#include <android/dlext.h>
#include <android/log.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <jni.h>
#include <memory>
#include <new>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>
#include "zygisk.hpp"

#define LOGI(...)                                                              \
  __android_log_print(ANDROID_LOG_INFO, "LibToolAILoader", __VA_ARGS__)
#define LOGE(...)                                                              \
  __android_log_print(ANDROID_LOG_ERROR, "LibToolAILoader", __VA_ARGS__)

namespace {
constexpr size_t kMaxPayload = 64 * 1024 * 1024;
constexpr unsigned kWaitSeconds = 120;
constexpr unsigned kDefaultDelaySeconds = 15;
constexpr unsigned kMaxDelaySeconds = 180;

unsigned parseDelaySeconds(const std::vector<unsigned char> &bytes, unsigned fallback) {
  size_t i = 0;
  while (i < bytes.size() &&
         (bytes[i] == ' ' || bytes[i] == '\t' || bytes[i] == '\r' || bytes[i] == '\n'))
    ++i;
  if (i >= bytes.size() || bytes[i] < '0' || bytes[i] > '9')
    return fallback;
  unsigned long long value = 0;
  while (i < bytes.size() && bytes[i] >= '0' && bytes[i] <= '9') {
    value = value * 10ULL + static_cast<unsigned long long>(bytes[i] - '0');
    if (value >= kMaxDelaySeconds)
      return kMaxDelaySeconds;
    ++i;
  }
  return static_cast<unsigned>(value);
}

bool readPathFile(const char *path, size_t maximum, std::vector<unsigned char> &out) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0)
    return false;
  struct stat st{};
  bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 &&
            static_cast<uint64_t>(st.st_size) <= maximum;
  if (ok) {
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
      ssize_t n = read(fd, out.data() + done, out.size() - done);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0) {
        ok = false;
        break;
      }
      done += static_cast<size_t>(n);
    }
  }
  close(fd);
  if (!ok)
    out.clear();
  return ok;
}

// Read while the module directory is accessible, before app specialization.
bool readFile(int dir, const char *name, size_t maximum,
              std::vector<unsigned char> &out) {
  int fd = openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0)
    return false;
  struct stat st{};
  bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 &&
            static_cast<uint64_t>(st.st_size) <= maximum;
  if (ok) {
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
      ssize_t n = read(fd, out.data() + done, out.size() - done);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0) {
        ok = false;
        break;
      }
      done += static_cast<size_t>(n);
    }
  }
  close(fd);
  if (!ok)
    out.clear();
  return ok;
}

bool allowed(const std::vector<unsigned char> &text, const char *process) {
  std::string input(text.begin(), text.end());
  size_t start = 0;
  while (start < input.size()) {
    size_t end = input.find('\n', start);
    if (end == std::string::npos)
      end = input.size();
    std::string line = input.substr(start, end - start);
    size_t comment = line.find('#');
    if (comment != std::string::npos)
      line.resize(comment);
    size_t first = line.find_first_not_of(" \t\r");
    size_t last = line.find_last_not_of(" \t\r");
    if (first != std::string::npos &&
        line.substr(first, last - first + 1) == process)
      return true;
    start = end + 1;
  }
  return false;
}

bool validPayload(const std::vector<unsigned char> &bytes) {
#if defined(__aarch64__) || defined(__x86_64__)
  if (bytes.size() < sizeof(Elf64_Ehdr))
    return false;
  Elf64_Ehdr eh{};
  memcpy(&eh, bytes.data(), sizeof(eh));
  return memcmp(eh.e_ident, ELFMAG, SELFMAG) == 0 &&
         eh.e_ident[EI_CLASS] == ELFCLASS64 &&
         eh.e_ident[EI_DATA] == ELFDATA2LSB && eh.e_machine == EM_AARCH64 &&
         eh.e_type == ET_DYN;
#else
  if (bytes.size() < sizeof(Elf32_Ehdr))
    return false;
  Elf32_Ehdr eh{};
  memcpy(&eh, bytes.data(), sizeof(eh));
  return memcmp(eh.e_ident, ELFMAG, SELFMAG) == 0 &&
         eh.e_ident[EI_CLASS] == ELFCLASS32 &&
         eh.e_ident[EI_DATA] == ELFDATA2LSB && eh.e_machine == EM_ARM &&
         eh.e_type == ET_DYN;
#endif
}

constexpr const char *kPayloadEntryName = "payload/arm64-v8a.so";

constexpr const char *kGuestArchLabel = "ARM64";

enum class DetectedEngine {
  None = 0,
  Il2cpp,
  Godot,
  Cocos2dx,
  Unreal,
  Mono,
  HaxeLime,
  LibGdx,
  Defold,
  GameMaker,
  NativeActivity,
  Auto,
};

const char *engineEnvValue(DetectedEngine engine) {
  switch (engine) {
  case DetectedEngine::Il2cpp:
    return "il2cpp";
  case DetectedEngine::Godot:
    return "godot";
  case DetectedEngine::Cocos2dx:
    return "cocos2dx";
  case DetectedEngine::Unreal:
    return "unreal";
  case DetectedEngine::Mono:
    return "mono";
  case DetectedEngine::HaxeLime:
    return "haxe";
  case DetectedEngine::LibGdx:
    return "libgdx";
  case DetectedEngine::Defold:
    return "defold";
  case DetectedEngine::GameMaker:
    return "gamemaker";
  case DetectedEngine::NativeActivity:
    return "native_activity";
  case DetectedEngine::Auto:
  case DetectedEngine::None:
  default:
    return "auto";
  }
}

uint16_t readLe16(const unsigned char *p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readLe32(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool endsWith(const std::string &s, const char *suffix) {
  size_t len = strlen(suffix);
  return s.size() >= len && s.compare(s.size() - len, len, suffix) == 0;
}

bool startsWith(const std::string &s, const char *prefix) {
  size_t len = strlen(prefix);
  return s.size() >= len && s.compare(0, len, prefix) == 0;
}

// Inspect mapped base.apk/split_config.*.apk ZIP central directory for native libs.
// Crucial under MuMu Houdini when extractNativeLibs=false keeps guest .so in anonymous arenas.
DetectedEngine probeApkNativeLibs(const std::string &apkPath, bool *hasAnyNativeLib = nullptr) {
  if (hasAnyNativeLib)
    *hasAnyNativeLib = false;
  int fd = open(apkPath.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return DetectedEngine::None;
  struct stat st{};
  if (fstat(fd, &st) != 0 || st.st_size < 22) {
    close(fd);
    return DetectedEngine::None;
  }
  uint64_t fileSize = static_cast<uint64_t>(st.st_size);
  size_t tailSize = static_cast<size_t>(fileSize < 66000ULL ? fileSize : 66000ULL);
  std::vector<unsigned char> tail(tailSize);
  if (pread(fd, tail.data(), tailSize, static_cast<off_t>(fileSize - tailSize)) !=
      static_cast<ssize_t>(tailSize)) {
    close(fd);
    return DetectedEngine::None;
  }
  off_t eocdOffset = -1;
  for (size_t i = tailSize; i >= 22; --i) {
    size_t pos = i - 22;
    if (tail[pos] == 0x50 && tail[pos + 1] == 0x4b && tail[pos + 2] == 0x05 &&
        tail[pos + 3] == 0x06) {
      uint16_t commentLen = readLe16(&tail[pos + 20]);
      if (pos + 22 + commentLen <= tailSize) {
        eocdOffset = static_cast<off_t>(pos);
        break;
      }
    }
  }
  if (eocdOffset < 0) {
    close(fd);
    return DetectedEngine::None;
  }
  uint32_t cdSize = readLe32(&tail[static_cast<size_t>(eocdOffset) + 12]);
  uint32_t cdOffset = readLe32(&tail[static_cast<size_t>(eocdOffset) + 16]);
  if (cdSize == 0 || cdSize > 32U * 1024U * 1024U ||
      static_cast<uint64_t>(cdOffset) + cdSize > fileSize) {
    close(fd);
    return DetectedEngine::None;
  }
  std::vector<unsigned char> cd(cdSize);
  size_t done = 0;
  while (done < cdSize) {
    ssize_t n = pread(fd, cd.data() + done, cdSize - done,
                      static_cast<off_t>(cdOffset + done));
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    done += static_cast<size_t>(n);
  }
  close(fd);
  if (done != cdSize)
    return DetectedEngine::None;

  DetectedEngine detected = DetectedEngine::None;
  size_t pos = 0;
  while (pos + 46 <= cd.size()) {
    if (cd[pos] != 0x50 || cd[pos + 1] != 0x4b || cd[pos + 2] != 0x01 ||
        cd[pos + 3] != 0x02)
      break;
    uint16_t nameLen = readLe16(&cd[pos + 28]);
    uint16_t extraLen = readLe16(&cd[pos + 30]);
    uint16_t commentLen = readLe16(&cd[pos + 32]);
    size_t nextPos = pos + 46 + nameLen + extraLen + commentLen;
    if (nextPos > cd.size())
      break;
    std::string entry(reinterpret_cast<const char *>(&cd[pos + 46]), nameLen);
    if (startsWith(entry, "lib/arm64-v8a/") && endsWith(entry, ".so")) {
      if (hasAnyNativeLib)
        *hasAnyNativeLib = true;
      std::string base = entry.substr(strlen("lib/arm64-v8a/"));
      if (base == "libil2cpp.so") {
        return DetectedEngine::Il2cpp;
      }
      if (base == "libgodot_android.so" && detected == DetectedEngine::None) {
        detected = DetectedEngine::Godot;
      } else if ((base == "libcocos2dcpp.so" || base == "libcocos2dlua.so" ||
                  base == "libcocos2djs.so" || base == "libcocos.so" ||
                  base == "libcocos2d.so") &&
                 detected == DetectedEngine::None) {
        detected = DetectedEngine::Cocos2dx;
      } else if ((base == "libUE4.so" || base == "libUnreal.so") &&
                 detected == DetectedEngine::None) {
        detected = DetectedEngine::Unreal;
      } else if ((base == "libmonobdwgc-2.0.so" || base == "libmono.so") &&
                 detected == DetectedEngine::None) {
        detected = DetectedEngine::Mono;
      } else if ((base == "libApplicationMain.so" || base == "liblime.so") &&
                 detected == DetectedEngine::None) {
        detected = DetectedEngine::HaxeLime;
      } else if ((base == "libgdx.so" || base == "libgdx-box2d.so" ||
                  base == "libgdx-freetype.so") &&
                 detected == DetectedEngine::None) {
        detected = DetectedEngine::LibGdx;
      } else if (base == "libdmengine.so" && detected == DetectedEngine::None) {
        detected = DetectedEngine::Defold;
      } else if (base == "libyoyo.so" && detected == DetectedEngine::None) {
        detected = DetectedEngine::GameMaker;
      }
    }
    pos = nextPos;
  }
  return detected;
}

DetectedEngine scanMappedEngine(std::vector<std::string> *apkPathsOut) {
  FILE *maps = fopen("/proc/self/maps", "re");
  if (!maps)
    return DetectedEngine::None;
  char line[4096];
  DetectedEngine found = DetectedEngine::None;
  while (fgets(line, sizeof(line), maps)) {
    char *path = strchr(line, '/');
    if (!path)
      continue;
    size_t len = strlen(path);
    while (len > 0 && (path[len - 1] == '\n' || path[len - 1] == '\r'))
      path[--len] = '\0';

    if (apkPathsOut && strstr(path, "/data/app/") && endsWith(path, ".apk")) {
      std::string apk(path);
      bool dup = false;
      for (const auto &existing : *apkPathsOut) {
        if (existing == apk) {
          dup = true;
          break;
        }
      }
      if (!dup)
        apkPathsOut->push_back(std::move(apk));
    }

    char *slash = strrchr(path, '/');
    const char *base = slash ? (slash + 1) : path;
    auto isName = [&](const char *target) {
      size_t tlen = strlen(target);
      if (strcmp(base, target) == 0)
        return true;
      return strncmp(base, target, tlen) == 0 &&
             strcmp(base + tlen, " (deleted)") == 0;
    };

    // Exact file basename; do not trigger loading or call IL2CPP APIs.
    if (isName("libil2cpp.so") || isName("global-metadata.dat")) {
      found = DetectedEngine::Il2cpp;
      break;
    }
    if (found == DetectedEngine::None) {
      if (isName("libgodot_android.so"))
        found = DetectedEngine::Godot;
      else if (isName("libcocos2dcpp.so") || isName("libcocos2dlua.so") ||
               isName("libcocos2djs.so") || isName("libcocos.so") ||
               isName("libcocos2d.so"))
        found = DetectedEngine::Cocos2dx;
      else if (isName("libUE4.so") || isName("libUnreal.so"))
        found = DetectedEngine::Unreal;
      else if (isName("libmonobdwgc-2.0.so") || isName("libmono.so"))
        found = DetectedEngine::Mono;
      else if (isName("libApplicationMain.so") || isName("liblime.so"))
        found = DetectedEngine::HaxeLime;
      else if (isName("libgdx.so") || isName("libgdx-box2d.so"))
        found = DetectedEngine::LibGdx;
      else if (isName("libdmengine.so"))
        found = DetectedEngine::Defold;
      else if (isName("libyoyo.so"))
        found = DetectedEngine::GameMaker;
    }
  }
  fclose(maps);
  return found;
}

struct Work {
  JavaVM *vm = nullptr;
  std::vector<unsigned char> payload;
  std::string appDataDir;
  unsigned delaySeconds = kDefaultDelaySeconds;
#if defined(__x86_64__) || defined(__i386__)
  using Initialized = bool (*)();
  using LoadExt = void *(*)(const char *, int, void *);
  using Trampoline = void *(*)(void *, const char *, const char *, uint32_t);
  using GetNamespace = void *(*)(const char *);
  using GetError = const char *(*)();
  using CreateNamespace = void *(*)(const char *, const char *, const char *,
                                    uint64_t, const char *, void *);
  using LoadLegacy = void *(*)(const char *, int);
  Initialized initialized = nullptr;
  LoadExt load = nullptr;
  Trampoline trampoline = nullptr;
  GetNamespace getNamespace = nullptr;
  GetError error = nullptr;
  CreateNamespace createNamespace = nullptr;
  LoadLegacy loadLegacy = nullptr;
  void *bridgeHandle = nullptr;

  bool prepareBridge() {
    // Resolve while the process still has access to ART's platform namespace.
#if defined(__x86_64__)
    bridgeHandle = dlopen("/apex/com.android.art/lib64/libnativebridge.so",
                          RTLD_NOW | RTLD_NOLOAD);
#else
    bridgeHandle = dlopen("/apex/com.android.art/lib/libnativebridge.so",
                          RTLD_NOW | RTLD_NOLOAD);
#endif
    if (!bridgeHandle)
      bridgeHandle = dlopen("libnativebridge.so", RTLD_NOW | RTLD_NOLOAD);
    if (!bridgeHandle) {
      LOGE("NativeBridge library unavailable: %s", dlerror());
      return false;
    }
    initialized = reinterpret_cast<Initialized>(
        dlsym(bridgeHandle, "NativeBridgeInitialized"));
    load = reinterpret_cast<LoadExt>(
        dlsym(bridgeHandle, "NativeBridgeLoadLibraryExt"));
    trampoline = reinterpret_cast<Trampoline>(
        dlsym(bridgeHandle, "NativeBridgeGetTrampoline"));
    getNamespace = reinterpret_cast<GetNamespace>(
        dlsym(bridgeHandle, "NativeBridgeGetExportedNamespace"));
    error =
        reinterpret_cast<GetError>(dlsym(bridgeHandle, "NativeBridgeGetError"));
    createNamespace = reinterpret_cast<CreateNamespace>(
        dlsym(bridgeHandle, "NativeBridgeCreateNamespace"));
    loadLegacy = reinterpret_cast<LoadLegacy>(
        dlsym(bridgeHandle, "NativeBridgeLoadLibrary"));
    return initialized && load && trampoline;
  }
#endif
};

void *loadWorker(void *raw) {
  std::unique_ptr<Work> work(static_cast<Work *>(raw));
  LOGI("Worker detecting game engine mapping (il2cpp/godot/cocos2dx/unreal/auto)");
  DetectedEngine engine = DetectedEngine::None;
  DetectedEngine apkHint = DetectedEngine::None;
  bool apkHasIl2cpp = false;
  bool apkHasNativeLib = false;
  bool apkProbed = false;
  unsigned readyTicks = 0;

  for (unsigned i = 0; i < kWaitSeconds * 4; ++i) {
    std::vector<std::string> apkPaths;
    engine = scanMappedEngine(apkProbed ? nullptr : &apkPaths);
    if (engine != DetectedEngine::None)
      break;

    if (!apkProbed && !apkPaths.empty()) {
      apkProbed = true;
      for (const auto &apk : apkPaths) {
        bool anyLib = false;
        DetectedEngine probed = probeApkNativeLibs(apk, &anyLib);
        if (anyLib)
          apkHasNativeLib = true;
        if (probed == DetectedEngine::Il2cpp) {
          apkHasIl2cpp = true;
          apkHint = DetectedEngine::Il2cpp;
          break;
        }
        if (probed != DetectedEngine::None && apkHint == DetectedEngine::None)
          apkHint = probed;
      }
      if (apkHasIl2cpp) {
        LOGI("APK metadata indicates IL2CPP; waiting for libil2cpp.so/global-metadata.dat");
      } else if (apkHint != DetectedEngine::None) {
        LOGI("APK metadata indicates %s engine", engineEnvValue(apkHint));
      }
    }

#if defined(__x86_64__) || defined(__i386__)
    const bool bridgeReady = work->initialized && work->initialized();
#else
    const bool bridgeReady = true;
#endif
    if (bridgeReady && apkProbed) {
      if (apkHint == DetectedEngine::Godot) {
        engine = DetectedEngine::Godot;
        break;
      }
      if (apkHint != DetectedEngine::None && !apkHasIl2cpp && readyTicks >= 6) {
        engine = apkHint;
        break;
      }
      if (!apkHasIl2cpp && apkHasNativeLib && readyTicks >= 8) {
        engine = DetectedEngine::Auto;
        break;
      }
      if (!apkHasIl2cpp && !apkHasNativeLib && readyTicks >= 24) {
        engine = DetectedEngine::Auto;
        break;
      }
      ++readyTicks;
    }
    usleep(250000);
  }
  if (engine == DetectedEngine::None) {
    LOGE("No supported game engine mapped within %u seconds; skipped", kWaitSeconds);
    return nullptr;
  }

  unsigned waitSec = work->delaySeconds;
  bool fromAppOverride = false;
  if (!work->appDataDir.empty()) {
    std::string overridePath = work->appDataDir + "/files/libtool-ai/startup-delay";
    std::vector<unsigned char> appDelayBytes;
    if (readPathFile(overridePath.c_str(), 64, appDelayBytes)) {
      waitSec = parseDelaySeconds(appDelayBytes, work->delaySeconds);
      fromAppOverride = true;
    }
  }
  if (waitSec > kMaxDelaySeconds)
    waitSec = kMaxDelaySeconds;

  setenv("LIBTOOL_LOADER_ENGINE", engineEnvValue(engine), 1);

  if (engine == DetectedEngine::Godot) {
    // Load payload immediately before Godot's GodotLib_setup initializes Vulkan so
    // render-compatibility hooks can attach on time; defer UI overlay instead.
    char overlayDelayEnv[16];
    snprintf(overlayDelayEnv, sizeof(overlayDelayEnv), "%u", waitSec);
    setenv("LIBTOOL_OVERLAY_DELAY", overlayDelayEnv, 1);
    setenv("LIBTOOL_LOADER_DELAYED", "0", 1);
    LOGI("Detected godot engine; loading payload immediately (overlay delay %u s, %s)",
         waitSec, fromAppOverride ? "per-app override" : "module delay");
  } else {
    unsigned elapsedGraceSec = readyTicks / 4;
    unsigned remainingWaitSec =
        (engine == DetectedEngine::Il2cpp)
            ? waitSec
            : (waitSec > elapsedGraceSec ? (waitSec - elapsedGraceSec) : 0);
    LOGI("Detected %s engine; waiting %u second(s) before payload (%s)",
         engineEnvValue(engine), remainingWaitSec,
         fromAppOverride ? "per-app override" : "module delay");
    if (remainingWaitSec > 0)
      sleep(remainingWaitSec);
    char delayEnv[16];
    snprintf(delayEnv, sizeof(delayEnv), "%u", waitSec);
    setenv("LIBTOOL_LOADER_DELAYED", delayEnv, 1);
  }
#if defined(__x86_64__) || defined(__i386__)
  if (!work->initialized || !work->initialized()) {
    LOGE("NativeBridge not initialized; skipping %s payload", kGuestArchLabel);
    return nullptr;
  }
#endif
  JNIEnv *env = nullptr;
  if (work->vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
    LOGE("AttachCurrentThread failed");
    return nullptr;
  }
  // No module path needs access after specialization. For NativeBridge use an
  // app-private regular file so payload self-inspection can reopen its
  // pathname without exposing obvious tool names in /proc/self/maps.
#if defined(__x86_64__) || defined(__i386__)
  std::string directory = work->appDataDir + "/files/.nb_cache";
  if (mkdir((work->appDataDir + "/files").c_str(), 0700) < 0 &&
      errno != EEXIST) {
    LOGE("Cannot prepare app files directory: %s", strerror(errno));
    work->vm->DetachCurrentThread();
    return nullptr;
  }
  if (mkdir(directory.c_str(), 0700) < 0 && errno != EEXIST) {
    LOGE("Cannot prepare payload directory: %s", strerror(errno));
    work->vm->DetachCurrentThread();
    return nullptr;
  }
  std::string payloadPath = directory + "/libmod.so";
  std::string pendingPath = payloadPath + ".pending";
  unlink(pendingPath.c_str());
  int fd = open(pendingPath.c_str(),
                O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0700);
#else
  int fd = static_cast<int>(
      syscall(__NR_memfd_create, "jit-cache", 1 /* MFD_CLOEXEC */));
#endif
  if (fd < 0) {
    LOGE("Payload backing file creation failed: %s", strerror(errno));
    work->vm->DetachCurrentThread();
    return nullptr;
  }
  size_t done = 0;
  while (done < work->payload.size()) {
    ssize_t n =
        write(fd, work->payload.data() + done, work->payload.size() - done);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    done += static_cast<size_t>(n);
  }
  if (done != work->payload.size() || lseek(fd, 0, SEEK_SET) < 0) {
    LOGE("Payload backing file write failed: %s", strerror(errno));
    close(fd);
    work->vm->DetachCurrentThread();
    return nullptr;
  }
#if defined(__x86_64__) || defined(__i386__)
  if (fchmod(fd, 0500) < 0 ||
      rename(pendingPath.c_str(), payloadPath.c_str()) < 0) {
    LOGE("Cannot commit private payload: %s", strerror(errno));
    close(fd);
    work->vm->DetachCurrentThread();
    return nullptr;
  }
  void *clnsNs = nullptr;
  const char *clnsName = nullptr;
  void *defaultNs = nullptr;
  const char *defaultName = nullptr;
  if (work->getNamespace) {
    static const char *const kClnsCandidates[] = {
        "clns-7", "clns-8", "clns-6", "clns-9", "clns-5", "clns-4", "clns-3"};
    for (const char *name : kClnsCandidates) {
      if (void *ns = work->getNamespace(name)) {
        clnsNs = ns;
        clnsName = name;
        break;
      }
    }
    static const char *const kDefaultCandidates[] = {
        "(default)", "default", "classloader-namespace"};
    for (const char *name : kDefaultCandidates) {
      if (void *ns = work->getNamespace(name)) {
        defaultNs = ns;
        defaultName = name;
        break;
      }
    }
  }
  LOGI("NativeBridge namespaces: clns=%s(%p) default=%s(%p)",
       clnsName ? clnsName : "none", clnsNs,
       defaultName ? defaultName : "none", defaultNs);

#if defined(__x86_64__)
  const std::string sysLibPath =
      "/system/lib64/arm64:/system_ext/lib64/arm64:/vendor/lib64/arm64:"
      "/product/lib64/arm64:/apex/com.android.runtime/lib64/bionic/arm64:"
      "/apex/com.android.art/lib64/arm64";
#else
  const std::string sysLibPath =
      "/system/lib/arm:/system_ext/lib/arm:/vendor/lib/arm:"
      "/product/lib/arm:/apex/com.android.runtime/lib/bionic/arm:"
      "/apex/com.android.art/lib/arm";
#endif
  const std::string searchPath = directory + ":" + sysLibPath;
  const std::string permittedPath = directory + ":/data:" + sysLibPath;

  LOGI("Loading %s payload through NativeBridge from %s",
       kGuestArchLabel, payloadPath.c_str());

  void *handle = nullptr;
  auto tryLoad = [&](const char *label, void *ns, bool legacy) {
    if (handle)
      return;
    void *res = legacy ? work->loadLegacy(payloadPath.c_str(), RTLD_NOW)
                       : work->load(payloadPath.c_str(), RTLD_NOW, ns);
    if (res) {
      handle = res;
      LOGI("NativeBridge load succeeded via %s", label);
    } else {
      const char *message = work->error ? work->error() : nullptr;
      LOGE("NativeBridge %s failed: %s", label,
           message ? message : "no bridge error available");
    }
  };

  if (clnsNs)
    tryLoad(clnsName ? clnsName : "clns", clnsNs, false);

  if (!handle && work->createNamespace) {
    void *parent = clnsNs ? clnsNs
                          : (defaultNs ? defaultNs : reinterpret_cast<void *>(3));
    void *sharedNs = work->createNamespace(
        "nb_cache_ns", searchPath.c_str(), searchPath.c_str(),
        2 /* ANDROID_NAMESPACE_TYPE_SHARED */, permittedPath.c_str(), parent);
    if (sharedNs)
      tryLoad("nb_cache_ns(SHARED)", sharedNs, false);
    else
      LOGE("Could not create nb_cache_ns(SHARED)");
  }

  if (!handle && work->createNamespace) {
    void *regNs = work->createNamespace(
        "nb_cache_reg_ns", searchPath.c_str(), searchPath.c_str(),
        0 /* ANDROID_NAMESPACE_TYPE_REGULAR */, permittedPath.c_str(),
        defaultNs);
    if (regNs)
      tryLoad("nb_cache_reg_ns(REGULAR)", regNs, false);
    else
      LOGE("Could not create nb_cache_reg_ns(REGULAR)");
  }

  if (!handle && defaultNs)
    tryLoad(defaultName ? defaultName : "default", defaultNs, false);

  if (!handle)
    tryLoad("key(3)", reinterpret_cast<void *>(3), false);

  if (!handle && work->loadLegacy)
    tryLoad("bridge legacy", nullptr, true);
#else
  android_dlextinfo ext{};
  ext.flags = ANDROID_DLEXT_USE_LIBRARY_FD;
  ext.library_fd = fd;
  void *handle = android_dlopen_ext("libmod.so", RTLD_NOW | RTLD_LOCAL, &ext);
#endif
  close(fd);
  if (!handle) {
#if defined(__x86_64__) || defined(__i386__)
    const char *error = work->error ? work->error() : nullptr;
    LOGE("NativeBridge payload load failed: %s",
         error ? error : "no bridge error available");
#else
    LOGE("android_dlopen_ext failed: %s", dlerror());
#endif
    work->vm->DetachCurrentThread();
    return nullptr;
  }
  // dlopen runs ELF constructors but does not invoke JNI_OnLoad.
#if defined(__x86_64__) || defined(__i386__)
  auto onLoad = reinterpret_cast<jint (*)(JavaVM *, void *)>(
      work->trampoline(handle, "JNI_OnLoad", nullptr, 0));
#else
  auto onLoad =
      reinterpret_cast<jint (*)(JavaVM *, void *)>(dlsym(handle, "JNI_OnLoad"));
#endif
  if (!onLoad) {
    LOGE("Loaded payload but JNI_OnLoad missing: %s", dlerror());
  } else {
    jint version = onLoad(work->vm, nullptr);
    if (version != JNI_VERSION_1_6 || env->ExceptionCheck()) {
      LOGE("JNI_OnLoad failed or unexpected result: 0x%x", version);
      if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
      }
    } else {
#if defined(__x86_64__) || defined(__i386__)
      LOGI(
          "%s payload loaded through NativeBridge; JNI_OnLoad returned 0x%x",
          kGuestArchLabel, version);
#else
      LOGI("Payload loaded (%s); JNI_OnLoad returned 0x%x. UI/IL2CPP behavior "
           "remains unverified.",
           kGuestArchLabel, version);
#endif
    }
  }
  // Hooks retain the guest library for the lifetime of this process.
  work->vm->DetachCurrentThread();
#if defined(__x86_64__) || defined(__i386__)
  work->payload.clear();
  work->payload.shrink_to_fit();

#endif
  return nullptr;
}
} // namespace

class LibToolLoader final : public zygisk::ModuleBase {
public:
  void onLoad(zygisk::Api *api, JNIEnv *env) override {
    LOGI("Diagnostic loader entered, pid=%d", getpid());
    api_ = api;
    env_ = env;
  }

  void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
    selected_ = false;
    if (!args->nice_name || args->uid < 10000 || args->uid % 100000 >= 90000 ||
        (args->is_child_zygote && *args->is_child_zygote)) {
      unload();
      return;
    }
    int dir = api_->getModuleDir();
    if (dir < 0) {
      unload();
      return;
    }
    std::vector<unsigned char> targets;
    bool haveTargets = readFile(dir, "targets.txt", 65536, targets);
    if (!haveTargets) {
      LOGE("Target configuration missing, empty, or unreadable; skipped");
      close(dir);
      unload();
      return;
    }
    const char *process = env_->GetStringUTFChars(args->nice_name, nullptr);
    if (!process) {
      close(dir);
      unload();
      return;
    }
    bool match = allowed(targets, process);
    if (match)
      LOGI("Selected process: %s", process);
    env_->ReleaseStringUTFChars(args->nice_name, process);
    if (!match) {
      close(dir);
      unload();
      return;
    }
    work_ = std::make_unique<Work>();
    std::vector<unsigned char> moduleDelay;
    if (readFile(dir, "delay.txt", 256, moduleDelay))
      work_->delaySeconds = parseDelaySeconds(moduleDelay, kDefaultDelaySeconds);
    bool ok =
        env_->GetJavaVM(&work_->vm) == JNI_OK &&
        readFile(dir, kPayloadEntryName, kMaxPayload, work_->payload) &&
        validPayload(work_->payload);
    if (ok && args->app_data_dir) {
      const char *data = env_->GetStringUTFChars(args->app_data_dir, nullptr);
      if (data) {
        work_->appDataDir = data;
        env_->ReleaseStringUTFChars(args->app_data_dir, data);
      }
    }
#if defined(__x86_64__) || defined(__i386__)
    if (ok)
      ok = !work_->appDataDir.empty() && work_->prepareBridge();
#endif
    close(dir);
    if (!ok) {
      LOGE("Could not prepare %s payload or JavaVM", kGuestArchLabel);
      work_.reset();
      unload();
      return;
    }
    selected_ = true;
  }

  void postAppSpecialize(const zygisk::AppSpecializeArgs *) override {
    if (!selected_)
      return;
    pthread_attr_t attr;
    int rc = pthread_attr_init(&attr);
    if (rc == 0) {
      rc = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
      if (rc == 0) {
        pthread_t thread;
        // Release before starting: the worker may finish before pthread_create
        // returns.
        Work *raw = work_.release();
        rc = pthread_create(&thread, &attr, loadWorker, raw);
        if (rc != 0)
          work_.reset(raw);
      }
      pthread_attr_destroy(&attr);
    }
    if (rc != 0) {
      LOGE("Worker creation failed: %s", strerror(rc));
      work_.reset();
      unload();
    }
    // Worker code lives in this module. Keep it mapped for selected processes.
  }

  void preServerSpecialize(zygisk::ServerSpecializeArgs *) override {
    unload();
  }

private:
  void unload() { api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY); }
  zygisk::Api *api_ = nullptr;
  JNIEnv *env_ = nullptr;
  bool selected_ = false;
  std::unique_ptr<Work> work_;
};

REGISTER_ZYGISK_MODULE(LibToolLoader)
