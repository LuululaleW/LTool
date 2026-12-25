# Build & packaging design — LibTool Classic 1.0.0

Status: implemented 2026-12-25. Scope: make the source tree buildable,
packageable, testable and consistent; no new runtime features.

## Goals

- One Python entry point (`tools/build.py`) for native build, overlay DEX
  regeneration, module packaging, static checks and tests on Linux/macOS/Windows.
- Release archive (`dist/`) reproducible from `artifacts/` without the old
  Windows-only PowerShell scripts.
- Active tree free of stripped LibTool AI code and stale 0.2.x/0.3.x files
  (moved to `archive/`, nothing deleted).
- Module ZIP layout, checksums and metadata match `module/module.prop`.

## Non-goals

- No feature work (tabs, engines, AI/MCP/Network/Bot).
- No AGP/NDK/SDK upgrade.
- No change to compiled third-party libraries.

## Decisions

| Topic | Decision |
|---|---|
| Build orchestrator | `tools/build.py` with subcommands `all,native,overlay,package,source,check,test`; wrappers `tools/build.sh` and `tools/build.bat` |
| NDK discovery | `--ndk` or `ANDROID_NDK_HOME` / `ANDROID_NDK_ROOT`, else newest SDK `ndk/` dir |
| readelf discovery | NDK `toolchains/llvm/prebuilt/*/bin/llvm-readelf*`, else `PATH` (`llvm-readelf`, `readelf`) |
| Packaging output | `dist/LibTool-Classic-MultiEngine-<version>.zip` + `.sha256`; verification JSON in `artifacts/` |
| Loader inputs | `artifacts/zygisk/<abi>/libLoader.so` first, fallback `zygisk-loader/build/libs/<abi>/libLoader.so` |
| Payload input | `artifacts/arm64-v8a/libTool.so` (must be built with NDK first) |
| Overlay rebuild | Only when `overlay-java/*.java` is newer than `overlay_dex.hpp`; skipped cleanly when SDK/JDK missing but header exists |
| `Tool/AI` rename | Moved to `Tool/Core`, namespace `AI` -> `Core`, includes/paths updated (25 files + `Android.mk`); two pre-existing broken `#include "AI/..."` paths fixed |
| Legacy files | `CueMenu*`, `NetworkManager*`, `NetworkBridge.java`, 11 legacy doc pairs, old `tools/source-files.txt` -> `archive/legacy/` or `archive/docs/` |
| Source packaging | `tools/package_source.py` walks the tree (skips build/artifacts/dist/archive-free) instead of relying on the stale manifest |
| Version sync | `module/module.prop` (1.0.0 / 10000) matched in `app/build.gradle` (`versionName 1.0.0`, `versionCode 10000`, `abiFilters 'arm64-v8a'`) |
| Repository | `build.gradle` `jcenter()` -> `mavenCentral()`; `dist/`, `artifacts/`, `build/` ignored |
| Strings | Overlay title `LibTool Classic###LibToolStartup`; module script texts refer to LibTool Classic |

## Verification

- `python3 tools/build.py check` — metadata, required files, stale strings,
  namespace/include sweep, Android.mk sources, loader/payload ELF checks and
  exports, `sh -n` scripts.
- `python3 tools/build.py test` — header/policy C++ tests, portrait layout and
  field-performance ImGui tests, `tools/test_packaging.py`; `--full-tests` adds
  `test_workspace_ui.py` render fixtures.
- Requires NDK for `native`, then `package` produces the module ZIP; not run in
  the environment where this was written (no NDK installed).

## Left to the builder

- Run `python3 tools/build.py` on a machine with Android NDK r23+ and confirm
  the first `libTool.so` build (pre-existing code was not compiled here).
- Decide whether to delete `archive/` after a release (requires owner approval).
- APK has no Java activity; manifest launcher entry removed (module runs via Zygisk loader).
