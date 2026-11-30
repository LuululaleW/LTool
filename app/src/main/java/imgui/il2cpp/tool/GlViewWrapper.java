package imgui.il2cpp.tool;

import android.content.Context;
import android.graphics.PixelFormat;
import android.opengl.GLSurfaceView;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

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
    // Melacak SATU pointer aktif (activePointerId): jari pertama yang
    // menyentuh; bila jari aktif diangkat sementara jari lain masih
    // menempel (ACTION_POINTER_UP), pindah ke jari yang tersisa supaya
    // koordinat tidak meloncat (J15 — dulu getX(0)/getY(0) mentah: setelah
    // jari pertama diangkat, indeks 0 jadi jari kedua). Multi-touch
    // (pinch / drag dua jari) belum diteruskan di v2 — ImGui menu ini
    // hanya butuh tap/drag satu jari, jadi batasan ini diterima.
    // ACTION_DOWN=0, ACTION_UP=1, ACTION_MOVE=2, ACTION_CANCEL=3
    // (nilai diteruskan mentah; pemetaan down/up ada di JNI Main.cpp).
    // Keyboard (uji HP 30 Nov 14:28 WIB): override ini TIDAK memanggil
    // super.onTouchEvent, jadi logika fokus-saat-sentuh bawaan View tidak
    // pernah jalan — view tidak pernah fokus dan IME tidak pernah dibuka.
    // Karena itu ACTION_DOWN meminta fokus secara eksplisit di sini.
    private int activePointerId = -1;

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        int actionIndex = event.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN) {
            requestFocusFromTouch();
            activePointerId = event.getPointerId(0);
        } else if (action == MotionEvent.ACTION_POINTER_UP
                && event.getPointerId(actionIndex) == activePointerId) {
            activePointerId = -1;
            for (int i = 0; i < event.getPointerCount(); i++) {
                if (i != actionIndex) {
                    activePointerId = event.getPointerId(i);
                    break;
                }
            }
        }
        int idx = activePointerId >= 0 ? event.findPointerIndex(activePointerId) : 0;
        if (idx < 0) idx = 0;
        NativeMethods.onTouchEvent(action, event.getX(idx), event.getY(idx));
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            activePointerId = -1;
        }
        return true;
    }

    // Keyboard: tanpa ini Android tidak menganggap view ini editor teks dan
    // tidak pernah membuka IME. Mengembalikan ImGuiInputConnection yang
    // meneruskan ketikan ke native (Main.cpp onTextInput/onKeyEvent).
    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        outAttrs.inputType = EditorInfo.TYPE_CLASS_TEXT
                | EditorInfo.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN
                | EditorInfo.IME_ACTION_DONE;
        outAttrs.initialCapsMode = 0;
        return new ImGuiInputConnection(this);
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return true;
    }

    // Hardware keyboard / tombol yang lolos dari IME: teruskan ke native.
    // Native mengembalikan false untuk BACK (dan bila tidak ada InputText
    // aktif) supaya sistem tetap menanganinya.
    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (NativeMethods.onKeyEvent(keyCode, KeyEvent.ACTION_DOWN, event.getUnicodeChar())) {
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (NativeMethods.onKeyEvent(keyCode, KeyEvent.ACTION_UP, event.getUnicodeChar())) {
            return true;
        }
        return super.onKeyUp(keyCode, event);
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
