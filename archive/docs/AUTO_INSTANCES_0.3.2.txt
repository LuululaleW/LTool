# LibTool AI 0.3.2 - Automatic instance detection

Fixes the empty instance preview shown despite available Find Objects results. Blue theme, removed tool authentication and existing provider login remain unchanged.

- Opening a non-static method Caller starts the class's first instance scan asynchronously. Opening the dropdown or pressing Find Objects is no longer required.
- Existing cached results are considered immediately. Once discovery finishes, the first compatible readable result is selected and shown with its type/address and index/count.
- The default is selected only when the field has never been explicitly assigned or cleared. An inspected object remains preselected, and manual choices remain intact.
- Classes with no candidates show status and a Refresh instances action. The label/arrows/dropdown picker is hidden until an instance exists. Constructor callers retain a separate Create instance action.
- Instance method Call buttons stay disabled while no receiver is selected. Static methods remain callable without any receiver picker.
- Empty classes are checked again when a picker for that class returns after being absent for a frame. Refresh instances also requests discovery; there is no continuous per-frame heap scan.
- Picker scans share the existing AI/tool busy guard and run one at a time because the underlying IL2CPP liveness walk stops the GC world. A class waiting behind another scan starts on a later visible frame. Completed scans are published and release the busy guard even if their original dropdown or Caller tab closed. Manual calls wait while a scan or another AI/tool task is active.

The underlying liveness walk finds managed objects reachable through the runtime's static-root traversal. This is not a guarantee to enumerate every transient object. Existing raw-result/readability and destroyed Unity native-object limitations still apply.

Module: `artifacts/LibTool-AI-0.3.2-MuMu-AutoInstances.zip`.
Source: `artifacts/LibTool-AI-0.3.2-MuMu-AutoInstances-source.zip`.

Local verification: native compile/link, ELF exports/ABI/alignment, module CRC/checksums, source readback and matching module/source payload. No device installation, game interaction or live provider test. Runtime testing remains with the user.
