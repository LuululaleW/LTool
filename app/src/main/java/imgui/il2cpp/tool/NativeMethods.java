package imgui.il2cpp.tool;

import android.content.Context;

public class NativeMethods {
    public static native void onDrawFrame();

    public static native void onSurfaceChanged(int width, int height);

    public static native void onSurfaceCreate();

    // Registers the Activity with the native lib so the Settings tab can
    // mirror the render mode into Java prefs / restart the overlay
    // (see Main.cpp: WithMainActivity). Implemented in Main.cpp.
    public static native void setActivityContext(Context context);

    // Reports OpencodeInstaller progress/result back to native code
    // (MainActivity.installOpencode -> Main.cpp). The status string is
    // shown in the AI Agent tab. Implemented in Main.cpp.
    public static native void setOpencodeInstallStatus(String status);

    // Touch bridge Java -> native (REDESIGN §1 Lapisan B): called from
    // GlViewWrapper / SurfaceViewWrapper.onTouchEvent with the FIRST
    // pointer only (multi-touch is not forwarded in v2). `action` is the
    // raw MotionEvent action (ACTION_DOWN=0, ACTION_UP=1, ACTION_MOVE=2,
    // ACTION_CANCEL=3); x/y are view pixels. Implemented in Main.cpp as
    // Java_imgui_il2cpp_tool_NativeMethods_onTouchEvent — it feeds
    // ImGuiIO via AddMousePosEvent / AddMouseButtonEvent and is only
    // called in demo/Java mode (useJava); injected mode keeps using the
    // libinput hook and never calls this.
    public static native void onTouchEvent(int action, float x, float y);
}
