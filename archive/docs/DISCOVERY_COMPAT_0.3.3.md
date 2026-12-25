# LibTool AI 0.3.3 - Discovery compatibility

The user's comparison showed zero Buff_Challengers instances in 0.3.2, while the reference displayed four level-specific objects and a description result. This release fixes confirmed backend gaps. It does not claim that the four instances were found in a live test.

## Changes

- Use the legacy liveness begin/end route when both exports exist, matching the branch preference observed in the supplied reference binary. Otherwise use the modern allocate/finalize route after checking its complete API set.
- Retain up to 1,024 picker results with IL2CPP GC handles while the scan's cache is alive. Capture handles during traversal, before restarting the GC world; refresh replaces the cache. The selected caller instance also retains its existing independent ownership.
- Preserve buffers during modern callback resizing with realloc/free. The reference shares the old fresh-allocation callback pattern; this is a robustness fix, not proof of the screenshot's cause.
- Cache readable labels through the actual virtual ToString method on the Unity thread. Names such as level descriptions can appear when the game's implementation returns them. This is performed after discovery, not on every render frame.
- Label resolution caps at 64 objects, accepts strings up to 1,024 UTF-16 code units and checks a 40 ms budget between managed calls. A running managed method cannot be preempted. Missing dispatcher support, errors or unformatted entries retain the type/address fallback. Long CJK text still depends on available font glyphs.
- Display the discovery backend and result count in the selector. Startup logs tagged LibToolAIStartup record class, backend, count, truncation and label-resolution status. Missing APIs and scan failures appear as errors, rather than being presented as a successful empty scan.
- Expose Show all classes beside Matches. The existing optional 500-class cap remains available; it is a UI limit and does not explain missing instances of an already selected class.
- Preserve automatic discovery/default selection, hidden empty pickers, blue theme and removed tool authentication. Optional AI-provider login is unchanged.

## Reference evidence

[Static comparison report](analysis/object-discovery/2026-11-15_reverse-object-discovery-report.md). The screenshots show version 652; the available native reference is the supplied v721-family ARM64 binary. Their exact build identity is not assumed. Both the available reference and our finder use a traversal from static roots; neither inspected path demonstrates an unrestricted whole-heap finder.

The reference screenshot appears to show the blue menu underneath the original overlay. This suggests both tools may have been loaded together; it is not proof that concurrent scans caused the mismatch. For the user-run comparison, load one tool per game process and compare the same game state.

## Build and validation

```powershell
./build-zygisk.ps1 -RebuildCore -Jobs 2
python tools/package_source.py
```

Module: `artifacts/LibTool-AI-0.3.3-MuMu-DiscoveryCompat.zip`.
Source: `artifacts/LibTool-AI-0.3.3-MuMu-DiscoveryCompat-source.zip`.
ARM64 injectable core: `artifacts/arm64-v8a/libTool.so`.

Native build and packaging checks are offline validation. No module installation, game launch, live object discovery, ToString invocation or provider operation was performed by the agent. Runtime testing remains with the user.
