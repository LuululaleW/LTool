# LibTool Classic (Multi-Engine) 1.0.0

Zygisk module for Android ARM64 with an ImGui overlay, IL2CPP dumper/hooker and
native ELF patching. Seven tabs: Tools, Scripting, Explorer, Patches, Tracer,
Dumper, Settings. Engine support: Unity IL2CPP, Unreal 4/5, Godot, Cocos2d-x,
GameMaker, Mono, Haxe/Lime, LibGDX, Defold, Ethanon, NativeActivity and raw ELF.
No AI, Bot or Mod Menu.

- Module ID: `zygisk_libtool_classic` — version `1.0.0`, versionCode `10000`
- Payload: `arm64-v8a` only; x86_64 loader shim for ARM64 NativeBridge (Nox, MuMu)
- Module changelog: [module/CHANGELOG.md](module/CHANGELOG.md)

## Source layout

```
app/                      Android Gradle project + native sources (app/src/main/jni)
zygisk-loader/            Zygisk loader (loader.cpp, Loader.mk, Application.mk)
module/                   Flashable module template (scripts, webroot, webui, licenses)
overlay-java/             Overlay.java -> DEX embedded as Menu/generated/overlay_dex.hpp
tools/                    Build, packaging, checks and standalone tests (Python + C++)
artifacts/                Build output (not committed): payload + loader binaries
dist/                     Packaged module and source ZIPs (not committed)
archive/                  Legacy files moved out of the active tree (docs, CueMenu, Network*)
analysis/                 Static ARM64 object-discovery notes and helper scripts
```

Inside `app/src/main/jni`, helpers that used to live under `Tool/AI` now live
under `Tool/Core` (namespace `Core`). They are core runtime helpers: JSON
config, native read/write, Lua API, Unreal/Ethanon tools, main-thread
dispatch. Third-party static libraries (Frida Gum, Dobby, AsmJit, ImGui, Lua
5.4, KittyMemory, xdl, nlohmann/json) are unchanged.

## Build

Requirements:

- Android NDK (r23+ recommended) for `libTool.so` and the loaders — set
  `ANDROID_NDK_HOME` or `ANDROID_NDK_ROOT`, or pass `--ndk PATH`.
- Android SDK with `platforms/android-*/android.jar` and `build-tools/*/lib/d8.jar`
  plus a JDK on `PATH` — only needed to rebuild `overlay_dex.hpp` when
  `overlay-java/*.java` changes. Set `ANDROID_HOME`/`ANDROID_SDK_ROOT` or `--sdk PATH`.
- Python 3.9+.
- `g++` or `clang++` for the C++ tests.

One command:

```sh
python3 tools/build.py            # native -> overlay -> package -> check
python3 tools/build.py native     # build libTool.so + both loaders into artifacts/
python3 tools/build.py overlay    # rebuild overlay_dex.hpp if sources changed (or skip)
python3 tools/build.py package    # validate ELF + exports, write dist/LibTool-Classic-MultiEngine-1.0.0.zip
python3 tools/build.py source     # write dist/LibTool-Classic-MultiEngine-1.0.0-source.zip
python3 tools/build.py check      # static consistency checks (works without NDK)
python3 tools/build.py test       # compile and run tools/ standalone tests
python3 tools/build.py --full-tests test   # also run the ImGui render fixtures
```

Windows: `tools\build.bat` forwards to the same script (`py tools\build.py ...`).
`tools/build.sh` is the POSIX wrapper.

What the steps do:

1. **native** — runs `ndk-build` on `app/src/main/jni` (arm64-v8a, 16 KiB page
   aligned) and on `zygisk-loader` (arm64-v8a + x86_64), then copies
   `libTool.so` to `artifacts/arm64-v8a/` and the loaders to
   `artifacts/zygisk/<abi>/`.
2. **overlay** — regenerates `app/src/main/jni/Menu/generated/overlay_dex.hpp`
   from `overlay-java/*.java` with `javac --release 8` and D8 `--min-api 26`.
   Skipped when the header is newer than every `.java`.
3. **package** — `tools/package_zygisk.py` validates the payload/loader ELF
   headers and exports (`JNI_OnLoad`, `zygisk_module_entry`), computes
   `payload.sha256`, builds a deterministic ZIP and writes
   `dist/LibTool-Classic-MultiEngine-1.0.0.zip` (+ `.sha256`) and
   `artifacts/zygisk-build-verification.json`. Loaders are taken from
   `artifacts/zygisk/<abi>/` when present, otherwise from the prebuilt
   `zygisk-loader/build/libs/<abi>/libLoader.so`. The payload must be built first.
4. **check** — verifies module metadata vs Gradle, required module files,
   absence of stale `LibTool AI` strings and `Tool/AI` references, Android.mk
   sources, loader/payload ELF headers and exports, `overlay_dex.hpp`, and
   `sh -n` for module scripts.
5. **test** — compiles the header/policy tests and ImGui layout tests with
   `-std=c++17 -O2`, then runs `tools/test_packaging.py`.

NDK `llvm-readelf` is located automatically from the NDK toolchain, or from
`PATH` (`llvm-readelf` / `readelf`) when no NDK is passed.

## Module packaging and install

`dist/LibTool-Classic-MultiEngine-1.0.0.zip` contains `module.prop`, `customize.sh`,
`configure.sh`, `action.sh`, `zygisk-provider.sh`, `targets.txt`, `delay.txt`,
`payload/arm64-v8a.so`, `zygisk/{arm64-v8a,x86_64}.so`, `webroot/`, `webui/`,
`licenses/`, `CHANGELOG.md`, `README.txt`, `LICENSE` and `payload.sha256`.
`customize.sh` checks every immutable file against `payload.sha256` and aborts
on mismatch. See [MODULE_SETUP.txt](MODULE_SETUP.txt) for install and WebUI usage.

## Known constraints

- The APK has no Java activity; the unused `MainActivity` entry was removed
  from `AndroidManifest.xml`. The module runs through the Zygisk loader and
  does not depend on launching the APK.
- `module/webroot` texts are Vietnamese; `configure.sh --delay` is 0–180 s and
  `targets.txt` accepts exact process names `[A-Za-z0-9_.:]` (one per line, `#`
  comments allowed in the WebUI).
- Legacy `CueMenu*`, `NetworkManager*`, `NetworkBridge.java` and 0.2.x–0.3.x
  docs were moved to `archive/` (still present, not compiled).
- `python3 tools/build_webui_labels.py --sdk <sdk>` regenerates
  `module/webui/app-labels.dex` (the old PowerShell script is in `archive/legacy/`).
