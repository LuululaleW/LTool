# Libtool 1.0-dev — R8/ProGuard rules (gap-audit B4, 30 Nov 2026).
#
# minifyEnabled=true on release, but proguardFiles was never wired in
# build.gradle, so the old rules file (default template + a stale keep
# for com.android.support.MainActivity, wrong package) was dead.
# Everything below is called from native C++ via GetStaticMethodID or
# from the Android framework — R8 cannot see those calls, so without
# these keeps the release build silently strips/renames them and the
# feature fails with no error (Copy/Export, pickers, API-key bridge).

# All Java entry points called from native code or the framework.
-keep class imgui.il2cpp.tool.MainActivity { *; }
-keep class imgui.il2cpp.tool.NativeMethods { *; }
-keep class imgui.il2cpp.tool.AiAgentConfig { *; }
-keep class imgui.il2cpp.tool.AgentsMdPicker { *; }
-keep class imgui.il2cpp.tool.LuaScriptPicker { *; }
-keep class imgui.il2cpp.tool.ClipboardHelper { *; }
-keep class imgui.il2cpp.tool.OpencodeInstaller { *; }
-keep class imgui.il2cpp.tool.LibtoolPrefs { *; }
-keep class imgui.il2cpp.tool.GlViewWrapper { *; }
-keep class imgui.il2cpp.tool.SurfaceViewWrapper { *; }

# Native method declarations (implemented in C++ via JNI).
-keepclasseswithmembernames class * {
    native <methods>;
}

# Keep line numbers for release stack traces (cheap, useful).
-keepattributes SourceFile,LineNumberTable
-renamesourcefileattribute SourceFile
