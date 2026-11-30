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
}
