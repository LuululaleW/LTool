package imgui.il2cpp.tool;

import android.content.Context;
import android.graphics.PixelFormat;
import android.opengl.GLSurfaceView;
import android.view.MotionEvent;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class GlViewWrapper extends GLSurfaceView implements GLSurfaceView.Renderer {

    public GlViewWrapper(Context context) {
        super(context);
        setEGLContextClientVersion(3);
        setEGLConfigChooser(8, 8, 8, 8, 16, 0);
        getHolder().setFormat(PixelFormat.TRANSPARENT);
        setZOrderOnTop(true);
        setRenderer(this);
        // Sentuhan harus bisa masuk ke view ini (dan fokus untuk keyboard
        // InputText) — lihat REDESIGN §1 Lapisan A/B.
        setFocusable(true);
        setFocusableInTouchMode(true);
    }

    // REDESIGN §1 Lapisan B: jembatan sentuh Java -> native (ImGui).
    // Meneruskan pointer PERTAMA saja (getX(0)/getY(0)); multi-touch
    // (pinch / drag dua jari) belum diteruskan di v2 — ImGui menu ini
    // hanya butuh tap/drag satu jari, jadi batasan ini diterima.
    // ACTION_DOWN=0, ACTION_UP=1, ACTION_MOVE=2, ACTION_CANCEL=3
    // (nilai diteruskan mentah; pemetaan down/up ada di JNI Main.cpp).
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        NativeMethods.onTouchEvent(event.getActionMasked(), event.getX(0), event.getY(0));
        return true;
    }

    @Override
    public void onSurfaceCreated(GL10 gl, EGLConfig config) {
        NativeMethods.onSurfaceCreate();
    }

    @Override
    public void onSurfaceChanged(GL10 gl, int width, int height) {
        NativeMethods.onSurfaceChanged(width, height);
    }

    @Override
    public void onDrawFrame(GL10 gl) {
        NativeMethods.onDrawFrame();
    }
}
