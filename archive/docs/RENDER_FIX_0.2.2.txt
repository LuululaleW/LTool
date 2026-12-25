# MuMu menu renderer 0.2.2

## Observed failure

The diagnostic module selected com.chillyroom.zhmr.gp, loaded the ARM64 payload, and reached JNI_OnLoad. Dobby reported successful installation at eglSwapBuffers, but no first-hooked-frame message appeared. ImGui setup was exclusively called by that unused callback. These logs establish the failed execution path; they do not establish the emulator's internal reason for bypassing the hook.

## Change

Injected mode now registers the source-owned Java GLSurfaceView bridge from the earlier local rewrite. It renders the current Dear ImGui menu and AI implementation on its own transparent activity surface. Each Java frame calls the registered native renderer directly. Game EGL hooks and Unity input hooks are not installed while this surface is active. The bridge attaches on the Android main thread, follows activity lifecycle events, recreates GL backend resources, queues input onto the render thread, and publishes active window bounds for touch pass-through outside the menu.

The existing NativeMethods-host path remains. A synchronous surface-install failure falls back to the checked legacy EGL hook. Surface mode requires Android 8 or newer and OpenGL ES 3. JNI/native startup stages remain logged under LibToolAIStartup; Java attachment stages use LibToolRewrite.

Assembly selection now tolerates games without Assembly-CSharp. Failed thread attachment or missing images produces a visible startup status. Surface context recreation preserves tool initialization and avoids duplicate metadata and AI initialization. LibTool license authentication remains absent; optional AI-provider credentials retain their existing behavior.

## Build and verification

Run build-zygisk.ps1 -RebuildCore. Java source lives under overlay-java. Regenerate the embedded DEX after Java edits using python tools/build_overlay.py --sdk PATH_TO_SDK, with JDK and Android SDK build-tools installed.

Native compilation/linking, DEX generation, JNI signature inspection, ELF ABI/export/16 KiB alignment, ZIP CRC, immutable checksums, packaged DEX identity, and source archive verification were performed locally. No device installation, launch, injection, reboot, or runtime test was performed for this revision. Actual visibility and interaction remain for user testing.
