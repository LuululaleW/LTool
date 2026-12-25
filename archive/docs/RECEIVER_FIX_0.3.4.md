# LibTool AI 0.3.4 - receiver validation and reference arguments

## Observed evidence

Read-only ADB inspection connected to the existing MuMu instance at `127.0.0.1:16448`. No game launch, module installation, reboot or UI reproduction was performed.

Existing LibTool logs repeatedly record `Object scan class=Buff_Challengers backend=modern allocate/finalize count=4 truncated=0` followed by `Object labels class=Buff_Challengers named=4 error=`. Discovery therefore succeeded on those runs. The automatic receiver picker subsequently applied a separate validation path, using `/proc/self/mem` and a catalog of image-definition classes, even though the snapshot already held strong GC handles. Either optional probe could reject an otherwise retained runtime object. The logs do not identify which probe rejected these objects.

The recorded crash contains UnityMain/Houdini SIGSEGV at `0xdead1049`, along with delayed Java finalization. It does not provide a LibTool argument-renderer frame proving the cause of the crash on expansion. The changes below remove risky work on parameter expansion, but the crash outcome needs a fresh user-run test.

## Changed behavior

- Runtime-retained objects are recognized through a weak owner registry. Existing strong snapshot/selection owners remain responsible for lifetime. Registry publication occurs only after the liveness scan resumes the GC world, avoiding taking this mutex while render threads may be suspended.
- Automatic receiver selection accepts GC-owned results. Unknown/manual pointers still use conservative validation and runtime class compatibility checks. Validation failure is reported separately from a successful scan finding zero objects.
- Expanding a method draws its object argument controls without automatically scanning each argument class. Opening an argument picker or pressing Find Objects starts its scan. Parameter scans do not invoke game-defined `ToString()` methods. Receiver scans retain the existing optional cached labels.
- Reference arguments distinguish unassigned from an explicitly selected Null Object. Strings also have an explicit Null String option; literal text `null` remains a string. Value-type arguments reject null. The receiver `this` cannot be null.
- Parameter pickers expose Create for concrete, non-generic, non-array managed classes. This allocates a managed object and retains it; it does **not** run a constructor or create a Unity-native entity/component. Abstract/interface types are disabled. Use an existing initialized instance when the game expects one.
- Discovered result lists use ImGui clipping rather than a 100-row display cutoff. All results within the existing snapshot limit of 1024 remain selectable/filterable, including the reference screenshot's 784-row case when runtime discovery supplies those results. This is not a claim of full heap enumeration.
- Selected arguments, temporary boxed values and strings retain GC ownership across calls. Managed invocation exceptions become caller notifications. Method/parameter labels use bounded strings and stable method/index keys, and unresolved type metadata is guarded.

The blue theme, module app picker, ARM64 payload and ARM64/x86_64 Zygisk shims remain. No LibTool account, key screen or license gate was added. Optional AI-provider login remains separate.

## Validation and limits

Native compilation and package checks are recorded in `artifacts/validation-0.3.4.json`. The module and source package are checked for CRC, payload identity, ELF architecture/alignment and required exports. Existing diagnostic logs are excluded from the source archive.

No new build was installed or tested in MuMu. Receiver selection, expanding ApplyBuff_AddStats, the Unit/Buff_Use argument pickers and actual method calls still require runtime testing by the user. Liveness searches cover runtime-reachable objects using the existing Unity API, not every allocation. Native faults and game-specific thread requirements cannot be caught as managed exceptions.
