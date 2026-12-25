# LibTool object-discovery comparison

Prepared 15 November 2026, Asia/Bangkok. Flavor: null.

## Result and scope

0.3.2 lacked the reference's legacy liveness branch and readable managed object labels. It also handed unretained raw result pointers from a worker to the UI. Those gaps are addressed in 0.3.3. The exact cause of the screenshot's zero-versus-four mismatch is not proved without separate runtime observations.

Scope: [scope.md](scope.md). Timeline: [timeline.md](timeline.md). No live device or provider test was performed.

## Evidence

### E-001 - User screenshots

- source_ref: codex-clipboard-1ea4ded1-f86c-4b73-85fb-7eb9b229aef5.png; codex-clipboard-964a979c-74c8-4cfa-94bf-f0bb07ad00c1.png; codex-clipboard-e3c928b1-38d2-4dc1-becb-54c6c79ebe26.png, supplied in this chat.
- content_hash: n/a; screenshots are observations, not binary identity evidence.
- repro_command: Visual comparison only; no application execution performed.
- observation: 0.3.2 shows no Buff_Challengers results. Reference title identifies v1.1.0-652, lists four level-labeled objects and displays a method description result. The blue overlay appears visible beneath the reference menu.

### E-002 - Immutable 0.3.2 source

- source_ref: artifacts/LibTool-AI-0.3.2-MuMu-AutoInstances-source.zip, entry Android-LibTool-New/app/src/main/jni/Il2cpp/Il2cpp.cpp, GC::FindObjects.
- content_hash: n/a; source archive retains the complete original file for reproduction.
- repro_command: Open the ZIP entry and inspect GC::FindObjects. Inspect Tool/ClassesTab.cpp for the worker handoff and preview formatting.
- observation: Only the modern stop/allocate/from-statics/finalize/start/free path is used. Callback resizes allocate a fresh buffer without copying previous contents. Objects are returned as raw pointers. Picker labels show type/address.

### E-003 - Available reference binary

- source_ref: C:/Users/LOQ/Downloads/Lib721BypassBuild.zip, entry lib/arm64-v8a/libTool.so.
- artifact_path: reference-libTool-arm64.so in this local analysis directory; the proprietary reference payload is excluded from the new source package.
- content_hash: a7d753e217bd95245ffd9856792ba4cb574a5f916b44fe37e7a335512391daa3.
- repro_command: Extract that ZIP entry to reference-libTool-arm64.so, then run python find_refs.py and python find_api_refs.py from the project root. Scripts require Python capstone. Read reference-finder.s.
- observation: Finder 0x5a26b0 checks the legacy begin pointer at 0xa1f600 first. Its legacy branch calls begin, the from-statics pointer at 0xa1f5a0 and end at 0xa1f620. Its modern branch uses allocate at 0xa1f580, callback 0x5a8b5c, allocator callback 0x5a8c8c, from-statics, finalize, start-world and free-struct.
- observation: Callback 0x5a8c8c frees a non-null pointer for zero size; otherwise it passes the new size to an allocation function at global 0xa1ef80. It does not preserve the supplied old buffer. Thus the callback pattern is shared, not a proved differentiator.
- limit: This binary is the previously supplied v721-family artifact. It is not asserted byte-identical to the screenshot's v652 build. IDA MCP timed out; these observations come from static ARM64 disassembly, not successful Hex-Rays decompilation.

### E-004 - Current fix

- source_ref: app/src/main/jni/Il2cpp/Il2cpp.h, Il2cpp.cpp and Tool/ClassesTab.cpp.
- content_hash: n/a; exact compiled payload hash is recorded in artifacts/validation-0.3.3.json.
- repro_command: ./build-zygisk.ps1 -RebuildCore -Jobs 2; python tools/package_source.py.
- observation: Retained ObjectSnapshot, checked legacy/modern branches, actual managed ToString label cache, backend/count/error logging and visible Show all classes control.

## Findings

### F-001 - Missing legacy finder branch

- severity: n/a_re; evidence_ids: E-002, E-003; confidence: high; location: GC::FindObjects; status: implemented in 0.3.3, runtime unverified.
- 0.3.2 did not match the available reference's API compatibility selection. This is a credible compatibility gap, not proof of the four-instance root cause.

### F-002 - Unretained discovery handoff

- severity: n/a_re; evidence_ids: E-002; confidence: high; location: scan callback and future result; status: implemented in 0.3.3.
- Selecting one object created a GC handle only after discovery. Other raw results had no tool-owned lifetime guarantee between traversal and UI selection. 0.3.3 captures handles while traversing and keeps them in the scan snapshot.

### F-003 - Missing readable labels

- severity: n/a_re; evidence_ids: E-001, E-002; confidence: high; location: picker preview and result list; status: implemented in 0.3.3 with bounded formatting and fallback.
- Level-specific descriptions could not be distinguished by name in our UI. The new label path uses virtual ToString on the Unity thread. Whether a particular game returns the screenshot's same label is runtime-dependent.

### F-004 - Shared allocator pattern

- severity: n/a_re; evidence_ids: E-002, E-003; confidence: high for code pattern, unproved as screenshot cause; status: robustness fix in 0.3.3.
- Both inspected implementations omit old-buffer preservation during resize. The new modern callback uses realloc/free. This must not be presented as a proven difference explaining the screenshots.

### F-005 - Optional class cap

- severity: n/a_re; evidence_ids: E-001, E-002; confidence: high; location: MAX_CLASSES / showAllClasses; status: opt-out control exposed beside Matches.
- The 500-class display limit already had a Show All Classes option. It does not prevent finding instances of Buff_Challengers after that class has been selected.

### F-006 - Possible comparison interference

- severity: n/a_re; evidence_ids: E-001; confidence: medium for simultaneous overlays, low for causation; status: runtime confound.
- The screenshot appears to contain both overlays. Concurrent liveness traversals from separate modules may interfere. Compare separate game processes with one tool loaded; no such test was performed here.

## Call path

P-001, path_type=callflow: Caller becomes visible; a worker discovers objects using the selected liveness API; callbacks retain object handles; bounded Unity-thread formatting resolves labels; the render thread publishes the snapshot; the selected retained object becomes the method receiver. Evidence E-003 establishes the reference API branch pattern. E-004 records the new implementation.

## Validation and unresolved acceptance

Native compile/link and ELF/ZIP/source readback checks are local verification. The supplied reference uses the same static-root traversal family; no unrestricted whole-heap enumeration was demonstrated. Live acceptance remains: with only our module loaded, open the same game state, select Buff_Challengers, inspect backend/count logs, check for four instances, and call Give_Me_Desc on each chosen instance. Testing is reserved for the user.
