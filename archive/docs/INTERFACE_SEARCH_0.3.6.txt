# LibTool AI 0.3.6 - interface object search

## Behavior

The implementation follows the supplied reference's finder and interface branch, documented in analysis/object-discovery/2026-11-16_reverse-finder-deep-report.md. Ordinary class queries run one legacy/modern IL2CPP liveness traversal from static roots. Interface queries enumerate metadata classes across loaded images, select classes assignable to the requested interface (excluding the interface itself), run liveness per selected class and append results in traversal order. The queried interface is never passed directly as the sole liveness filter. Metadata class identities are visited once; object batches preserve traversal order without numeric/name sorting or deduplication. Searches use a shared 1024-result picker budget (4096 maximum API budget) and report truncation; the supplied reference has no equivalent demonstrated cap.

The picker no longer substitutes Unity's object registry after a liveness error. It reports an error instead of returning a different object population. FindUnityObjectsSnapshot remains available for unrelated callers, but the picker does not use it. Explicit searches retain Qoder's Unity-thread dispatch and the existing GC ownership of results and selections.

## Expansion regression

The user reported that 0.3.5 crashes while opening or expanding a method. That release introduced automatic discovery and automatic ToString labeling from method rendering, plus automatic default selection. This release removes those triggers. Expanding a method and opening a picker draw cached data only. Press Find Objects to run discovery and cached name resolution. Receivers and parameters remain unassigned until explicitly selected, with inspected receivers and deliberate Null/Clear selections preserved. Empty receiver rows expose a Find Objects button. The method renderer does not automatically queue GC-world stops or game-defined ToString calls.

Names are resolved after an explicit search on the Unity thread in bounded batches. Metadata guards cover unresolved return type/name values. A single game-defined method cannot be safely interrupted, so this does not guarantee ToString or the runtime traversal cannot fault. Without the new crash report or a new runtime test, the exact native cause of the reported crash remains unproven.

## Preservation and validation

Qoder's CrashLog.cpp and CrashLog.h are unchanged byte for byte. Install/ReArm integration is preserved. Blue theme, app picker and optional AI-provider authentication remain. LibTool itself has no account, license or key screen.

The production search-plan helper has a portable C++ regression check covering ordinary classes, assignable interface implementations (including inherited compatibility), null/self/unrelated exclusion, empty results and early stop. Source checks ensure no automatic scan remains in method or combo rendering. Native compilation, ARM64 payload identity, ELF/export/alignment checks, ZIP checksums and source archive readback are recorded in artifacts/validation-0.3.6.json.

No installation, reboot, game launch, ADB access or emulator runtime testing is performed for this release. The user retains runtime testing. No exact count of 784 is forced; actual objects depend on game state and runtime reachability. Full reference parity and a verified crash fix are not claimed.
