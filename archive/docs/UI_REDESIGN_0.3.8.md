# Native blue UI redesign — 0.3.8

The supplied `LibTool-AI-WebUI-Redesign` is a static browser mock. This release adapts its presentation to the native ImGui overlay. It does not embed the mock or use its simulated game data.

Implemented:

- Blue palette, opaque rounded cards, vector navigation icons and active-tab underline.
- Resizable class/inspector split. Compact windows open the inspector in a bounded modal sheet.
- Class image selection, filters, list clipping and existing method controls retain their runtime actions.
- Object-result panels use their available local width; filter controls wrap instead of forcing screen-wide popups.
- Fixed, Resizable and Fullscreen window modes, with viewport clamping and window-size restoration.
- Lua editor/output cards, scene explorer and patch workspace cards, plus matching Trace, Strings, Dumper and Settings presentation.
- AI role bubbles, wrapped session controls and stacked provider/model fields. Existing provider login, model discovery and persistence remain.

The tool has no account/license gate. Optional provider authentication is unchanged. The mock's fake script compiler, fake hierarchy data and simulated patch/call/dump behavior are not included.

Preserved: 0.3.7 GC coordination, liveness/interface search routing, render-thread lease ordering, main-thread dispatcher behavior and Qoder's crash logger. Runtime code hashes and the method caller were compared against the previous source package.

Validation: ARM64 native build; offline ImGui layouts using the existing Roboto font at compact, wide and default native text sizes; module ELF exports/alignment, checksums and ZIP CRC; matching source/payload readback. Offline screenshots are fixtures of the presentation helpers, not MuMu gameplay evidence. MuMu installation and runtime testing are left to the user.

Build on Windows: `./build-zygisk.ps1 -RebuildCore -Jobs 2`, then `python tools/package_source.py`.

Optional offline UI check: `python tools/test_workspace_ui.py` (Windows requires Ubuntu WSL with g++; Linux requires g++). Images and results are written under `build/ui-preview/`.
