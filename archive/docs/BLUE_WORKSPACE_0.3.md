# LibTool AI 0.3.0 - Blue workspace

This release adds controls visible in the supplied Android LibTool screenshots. It uses the current Android source and existing runtime backends. It does not contain the original tool's account or license gate. AI provider login stays optional and encrypted.

## UI

- Fixed blue theme with dark navy panels, blue selection, consistent spacing, rounded controls and a floating LT Open/Hide button.
- Initial window fills 92% of display width and 88% of height. Fullscreen/window switching remains available.
- Tools has a resizable split class list/detail panel and a single-column alternative. The class list uses ImGui clipping for large result sets.
- Top-level Tools, Scripting, Explorer, Patches, Trace, Strings, Dumper, AI and Settings tabs.
- AI separates Chat from Connection & tools. Provider setup scrolls independently from the conversation.
- Settings remembers scale, English/Vietnamese navigation, visible optional tabs, toggler visibility, touch passthrough, FPS counter, overlay FPS limit and inspector/manual-call options.
- Language selection translates navigation and display section labels. Tool controls, game metadata and diagnostic text remain English. Vietnamese font glyphs are included.

## Added controls

| Area | Behavior |
| --- | --- |
| Scripting | Lua editor, named save/load, Run/Stop, output and explicit Allow script changes. Scripts are stored under the target app's private `files/libtool-ai/scripts` directory. |
| Explorer | Refreshable, read-only scene hierarchy snapshot using Unity scene APIs on the Unity thread. Shows object names, nesting and child counts; name filtering. |
| Caller | Call Count from 1 to 100 and separate Call in Main Thread. Existing argument controls and result history remain. |
| Static Fields | Enumerate up to 256 static fields; read values or write a JSON value through the existing typed IL2CPP setter. Readonly/literal fields cannot be edited. |
| Patcher | Manual ARM64 instruction hex and Redirect to a compatible, non-generic method in the same class. Existing return/NOP patch controls remain. |
| Patches | Lists new redirect/manual patches and provides checked Restore. Existing return-patch entries link conceptually to the method's Patcher controls. |
| Hooker | Separate method tab for bool/integer/IntPtr/float/double return overrides after the original runs. Detach and inspect bounded hit/register samples. |
| Object selector | Filter results and select a manually entered address from this class's discovered, created or saved objects. Background scan publishes completed results on the render thread. |
| Settings | Safer Inspector performs readable-header and known-class checks; Disable main thread calls controls the manual Caller button. |
| Rendering | Saved Surface/EGL selection applied on next game restart. Surface remains default and recommended for MuMu. FPS limiter applies to LibTool's dedicated surface, not the game's frame rate. |

## Scripting API

The editor reuses the existing sandboxed Lua engine. Tool arguments are JSON strings and tool results are JSON strings. No provider connection is required.

```lua
local result = tool.json_decode(tool.call('list_images', '{}'))
print(tool.json_encode(result))
return result
```

A text popup can use the existing generated-menu backend:

```lua
return tool.call('create_menu', tool.json_encode({
    title = 'Script result',
    text = 'The script finished.',
    controls = {}
}))
```

Sandbox limits: 32 KiB source, 8 MiB Lua heap, 10-second execution deadline, 64 tool calls. File/OS libraries and recursive Lua/batch invocation are not exposed. Stop cancels work that has not started; an already running managed method cannot be interrupted safely. Scripts that need writes require Allow script changes. Manually installed return hooks keep their explicit permission independently from AI read-only mode; provider-originated hooks retain the existing AI policy.

## Runtime limits

- Explorer caps snapshots at 512 objects, 16 levels and 32 scenes. Traversal checks a 40 ms time budget between managed calls. A single managed call can exceed that budget. Snapshot data contains values, not retained object addresses; object editing stays in Tools.
- Unity main-thread actions require the existing synchronization-context dispatcher. They return an error if that dispatcher is unavailable; they do not silently run on another thread.
- Main-thread Caller invocation is synchronous and may hold menu rendering until it finishes. Call Count repeats the action, including its side effects.
- Redirect requires matching return type, parameter types and static/instance status, plus sufficient space before the next indexed method. It excludes generic/inflated methods. It is a native ARM64 branch replacement, not a managed method-body transplant.
- New manual patches use the existing checked patch backend: original bytes, readback, instruction-cache flush and restoration of page protections. Restore refuses unexpected external byte changes.
- Safer Inspector reduces obvious stale-pointer failures. A readable header does not prove that an object is still alive. Existing object results use the source's raw-pointer model.
- EGL is optional and depends on the game's presentation path. The original Surface path and Java credential vault remain available; switching the renderer does not require clearing provider credentials.
- The supplied screenshots do not show Explorer, Scripting or Hooker internals. These are implemented usable equivalents, not a claim of full original-tool parity.

## Build and verification

```powershell
python tools/build_overlay.py --sdk '<Android SDK path>'
./build-ai.ps1 -Jobs 2
./build-zygisk.ps1 -Jobs 2
python tools/test_model_policy.py
```

Expected module: `artifacts/LibTool-AI-0.3.0-MuMu-BlueWorkspace.zip`.
Injectable payload: `artifacts/arm64-v8a/libTool.so`.
Module contains ARM64 payload plus ARM64 and x86_64 Zygisk loaders; the MuMu x86_64 loader uses NativeBridge for the ARM64 payload.

Local native/Java compilation and package checks are separate from live runtime validation. Installation, MuMu interaction, provider calls and game testing are left to the user.
