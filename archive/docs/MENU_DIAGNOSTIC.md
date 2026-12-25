# Menu startup investigation

The user confirmed the module is enabled and com.chillyroom.zhmr.gp is selected. Package inspection confirms ARM64 and extracted native libraries. Earlier logs from com.ChillyRoom.DungeonShooter.vn reached JNI_OnLoad; those logs do not establish rendering in the currently selected game. The current boot's retained log contains no LibToolAILoader messages. Reading the game maps from the ADB shell is denied.

The release core suppressed its startup logs and did not check EGL hook installation. The diagnostic build adds bounded stage messages under LibToolAIStartup and loader messages under LibToolAILoader. An unresolved or failed EGL hook now exits that setup path rather than being reported as initialized. No account or license authentication was added.

Install artifacts/LibTool-AI-0.2.1-MuMu-menu-diagnostic.zip yourself, reboot, confirm the target selection, then reopen the game and leave it running. Capture logcat with:

```sh
adb -s 127.0.0.1:16384 logcat -d -s LibToolAILoader:I LibToolAIStartup:I
```

The last stage distinguishes absent Zygisk dispatch, target configuration, IL2CPP mapping wait, payload loading, EGL hook resolution/installation, first hooked frame, menu initialization, and first submitted ImGui draw. JNI_OnLoad success alone does not prove the render hook executes.

Local native builds, ELF/export/16 KiB alignment checks, ZIP CRC/checksums, and packaged stage markers passed. This diagnostic build has not been installed or runtime tested. The precise runtime stopping point remains unconfirmed.
