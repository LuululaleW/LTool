# LibTool AI 0.3.1 - Inline instance picker

Adds the missing control shown under `GameManager this` in the supplied screenshots. Blue theme and the auth-free tool remain unchanged. No installation, game interaction or provider runtime testing was performed.

## Behavior

- Every non-static method Caller shows a `ClassName this` row with previous/next arrows, an inline dropdown, selected index/count, type and address.
- The row also appears inside inspected-object tabs. The inspected object is selected initially. Switching the row changes the actual receiver of both Call and Call in Main Thread. Clearing it leaves the method unassigned; the old inspected receiver is not silently reused.
- Each inspected-object context keeps its own receiver selection for a method. Object-valued parameters use the same inline controls. Primitive, string and enum editors retain their existing behavior.
- Arrows cycle through up to 1,024 unique, compatible discovered/created/saved/trace-collected candidates in stable address order. Previous/next wraps at either end. With no candidates, arrows are disabled.
- Opening the dropdown starts the initial object scan asynchronously. Find Objects refreshes it. Completion is published on the render thread even after the dropdown closes.
- The dropdown retains filtering, manual address selection and existing constructor Create controls. Inspected callers also offer Use inspected instance and Clear selection.
- Selected objects are retained with a shared IL2CPP GC handle while referenced by caller state or an active copied call frame. Changing or clearing the selection releases its ownership. Addresses are not persisted across game restarts.
- Selection checks readability and class compatibility. The existing Safer Inspector limitations still apply: raw scan results can become stale before selection, and a managed Unity object may outlive its destroyed native counterpart.
- Labels show the type/address; they do not run arbitrary managed `ToString()` methods while drawing the menu.

## Build and validation boundary

```powershell
./build-zygisk.ps1 -RebuildCore -Jobs 2
python tools/package_source.py
```

Module: `artifacts/LibTool-AI-0.3.1-MuMu-InstancePicker.zip`.
Source: `artifacts/LibTool-AI-0.3.1-MuMu-InstancePicker-source.zip`.
Injectable ARM64 core: `artifacts/arm64-v8a/libTool.so`.

Validation covers native compilation/linking, ELF exports/ABI/alignment, ZIP CRC/checksums, source readback and matching source/module payloads. It does not establish live menu interaction or game acceptance; runtime testing remains with the user.
