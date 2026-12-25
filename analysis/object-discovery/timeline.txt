# Timeline - 15 November 2026, Asia/Bangkok

1. User supplied zero-versus-four instance screenshots.
2. Read current source and extracted the supplied v721-family ARM64 reference.
3. Confirmed the user-provided IDA directory. Connected IDA binary-open/list requests timed out after 300 seconds; no completed Hex-Rays output was obtained.
4. Used reproducible offline ARM64 disassembly to resolve liveness API globals and finder callbacks.
5. Confirmed both tools traverse static roots and share the older allocator callback pattern; rejected that pattern as a sufficient differential explanation.
6. Implemented missing legacy compatibility, retained results, cached managed labels and clearer diagnostics in owned source.
7. Built and packaged locally. Live four-instance acceptance remains unverified and reserved for the user.

- 2026-11-16: Deep IDA investigation opened a copied database, decompiled finder/callbacks/picker/interface enumeration, confirmed runtime liveness and explicit interface aggregation, and recorded screenshot 0.3.4 versus packaged 0.3.5 distinction. Product source, crash logger and release ZIPs unchanged; no device testing. See 2026-11-16_reverse-finder-deep-report.md.

- 2026-11-16: Read-only MuMu log inspection recovered PID 1936 Unit search start and GLThread Houdini 0xdead1049 failure. Pulled readable runtime libraries; resolved guest IL2CPP 0x7904E4 call to sigsuspend. IDA traced reference attach/VM-registration and render callers. Root/private logger access unavailable. No reproduction, product changes or new build. See 2026-11-16_reverse-finder-crash-report.md.
