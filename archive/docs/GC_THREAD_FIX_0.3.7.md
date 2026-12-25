# LibTool AI 0.3.7 - GC thread coordination

## Changed native behavior

The recorded MuMu guest fault was in IL2CPP thread suspension/sigsuspend under Houdini. The preceding implementation kept the custom render thread registered after initialization and attached the picker worker before it waited for Unity to execute a GC stop. Moving traversal to Unity's dispatcher alone did not remove these suspension targets.

This release scopes tool-owned IL2CPP registration to active render/AI work. It preserves existing engine-owned registrations. A shared recursive runtime gate coordinates these paths. Render frames use try-lock and skip managed drawing while a worker owns the gate. Their scoped registration detaches before the frame releases the gate. The picker worker acquires the gate while unregistered, then dispatches traversal to Unity and waits without registering itself. The gate remains held through name resolution, keeping the renderer from reattaching during that work. A search may briefly hide or pause the overlay while the game continues outside the traversal pause.

Dispatcher callers temporarily release only registrations owned by a tool lease before waiting, then restore them after completion. The queue locks are released before restoration. Nested leases and engine-owned threads are preserved. AI metadata entry points also scope their registrations; AI managed-object lookup now shares the core finder instead of maintaining a second GC-stop implementation. Unchanged legacy/game-owned runtime paths are not claimed to have been globally rewritten.

New registrations check il2cpp_is_vm_thread when available, following the reference attach helper, with a two-second failure bound instead of an unbounded wait. Registration or restoration failure is reported rather than silently continuing the dispatch as successful.

The stopped-world callback now copies pointers into a bounded fixed array on the attached traversing thread's stack. It does not allocate GC handles, take registry locks or allocate vector storage. After liveness cleanup resumes the world, raw entries remain on that stack while conversion to owned GC handles completes. This relies on the target IL2CPP conservative stack-root behavior, matching this Unity/Boehm runtime; it is not a general promise for unrelated moving/precise collectors. The reference's callback also copies pointers only.

## Retained behavior

The starting checkout had routed search back to Unity registry lookup as a workaround. This release connects the coordinated liveness implementation for ordinary managed classes again, restoring the managed-object search domain. Interface queries still enumerate assignable metadata classes and aggregate results. Find Objects remains explicit; no search starts from method expansion or combo opening. GC-world suspension itself is not disabled or bypassed, and VM signal handlers are not patched. Native traversal limits and truncation reporting remain.

Qoder's CrashLog.cpp and CrashLog.h are unchanged byte for byte. Install/ReArm calls remain. Tool account/license/key screens remain absent; optional provider credentials are unchanged. The blue theme, action picker, ARM64 core and both Zygisk shims remain.

## Verification and limits

The portable C++ policy checks cover owned versus engine-owned registrations, nested leases, pause/resume, failed reattachment, raw batch ordering, duplicates/nulls, limits and truncation. Native compilation and package/source identity checks are recorded in artifacts/validation-0.3.7.json. Source contracts check worker/renderer/dispatcher ordering and the absence of runtime calls in the GC callback.

No ADB connection, installation, reboot, game launch or emulator runtime test is performed for this release. The user retains testing. This implements a native coordination fix for the identified exposure; it is not a verified claim that every Houdini suspension fault is eliminated. Other game-owned/native-bridge threads and game-defined ToString calls can still fail. Per-frame attach/detach and serialized runtime access can affect performance and need device assessment. Existing logged failures lacked a complete initiating-thread stack, so the end-to-end crash outcome remains unverified.
