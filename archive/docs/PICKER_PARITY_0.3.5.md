# LibTool AI 0.3.5 - object picker behavior

## Changes

The reference-finder analysis identifies IL2CPP liveness traversal. The current Qoder checkout instead used Resources.FindObjectsOfTypeAll for every class. This release restores liveness as the primary picker search, dispatched through Qoder's Unity main-thread path. Unity registry lookup is used only if liveness raises a recoverable error and the requested class derives from UnityEngine.Object. An empty successful liveness result is not silently replaced with a different object population. Ordinary managed classes can use liveness again.

Reference arguments now resolve virtual ToString labels on the Unity thread, like receiver objects. Label work proceeds through the bounded snapshot in chunks of at most 16 objects and approximately 8 ms between calls per dispatch. A single executing game method cannot be forcibly interrupted; ToString can have game-defined costs and side effects. Missing/failed labels fall back to class/address. The former first-64-object cutoff is removed. Snapshots remain limited to 1024 objects.

Snapshots sort cached labels naturally, so Lv.1 precedes Lv.2 and Lv.10. Equal or absent labels retain discovery order. Inline stepping uses the same discovered order, then appends saved/collected extras. This is deterministic default behavior, not proof of the original tool's unknown sorting algorithm.

Receivers and reference arguments automatically scan and choose the first validated result after the scan completes. An inspected receiver, manually chosen object, explicit Null Object, or deliberate Clear is preserved. Null/Create controls remain. Create still allocates a managed object without running a constructor or creating a Unity-native component.

## Preserved

Qoder's CrashLog.cpp and CrashLog.h are unchanged byte for byte. CrashLog Install/ReArm wiring and build inclusion remain. The Unity-thread dispatcher remains in use. GC snapshot and selected-object ownership, blue UI, app selection, provider AI integration, and absence of a LibTool account/license gate remain.

## Verification limits

Native build, ELF/export/alignment checks, ZIP checksums and source/module payload identity are checked locally. The validation JSON also records logger hashes and portable ordering checks. No installation, reboot, app launch, ADB interaction or new runtime test is performed for this release.

Exact live object counts, object names, selection and calls require user testing in the same game state. This release does not force a count of 155 or filter ten arbitrary objects out of a 165-object result. The analyzed reference binary is from the supplied v721 family; screenshots alone do not establish identical internals across every cracked version.
