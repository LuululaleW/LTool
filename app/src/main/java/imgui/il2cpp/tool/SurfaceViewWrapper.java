package imgui.il2cpp.tool;

import android.content.Context;
import android.graphics.PixelFormat;
import android.opengl.EGL14;
import android.opengl.EGLExt;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.util.Log;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

/**
 * Raw SurfaceView overlay for the ImGui menu, mirroring GlViewWrapper but
 * without GLSurfaceView: this class owns its EGL display/context and its own
 * render thread, so pause/resume is explicit and it never fights the
 * GLSurfaceView render thread. The thread calls the same JNI entry points
 * (NativeMethods.onSurfaceCreate / onSurfaceChanged / onDrawFrame).
 */
public class SurfaceViewWrapper extends SurfaceView implements SurfaceHolder.Callback {

    private static final String TAG = "SurfaceViewWrapper";

    private Thread renderThread;
    private volatile boolean running;
    private volatile boolean paused;
    private volatile boolean surfaceReady;
    private volatile boolean nativeSurfaceCreated;
    private volatile int surfaceWidth;
    private volatile int surfaceHeight;

    private EGLDisplay eglDisplay = EGL14.EGL_NO_DISPLAY;
    private EGLContext eglContext = EGL14.EGL_NO_CONTEXT;
    private EGLSurface eglSurface = EGL14.EGL_NO_SURFACE;

    public SurfaceViewWrapper(Context context) {
        super(context);
        getHolder().setFormat(PixelFormat.TRANSPARENT);
        setZOrderOnTop(true);
        getHolder().addCallback(this);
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

    /** Pause rendering (e.g. activity onPause). The thread is stopped. */
    public void pauseRendering() {
        paused = true;
        stopRenderThread();
    }

    /** Resume rendering (e.g. activity onResume). The thread is restarted. */
    public void resumeRendering() {
        paused = false;
        if (surfaceReady) {
            startRenderThread();
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surfaceReady = true;
        if (!paused) {
            startRenderThread();
        }
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        surfaceWidth = width;
        surfaceHeight = height;
        if (!paused && surfaceReady) {
            startRenderThread();
        }
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        stopRenderThread();
    }

    private synchronized void startRenderThread() {
        if (renderThread != null && renderThread.isAlive()) {
            return;
        }
        running = true;
        renderThread = new Thread(this::renderLoop, "Libtool-SurfaceView");
        renderThread.start();
    }

    private synchronized void stopRenderThread() {
        running = false;
        Thread t = renderThread;
        renderThread = null;
        if (t != null) {
            try {
                t.join(1000);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
    }

    private boolean initEgl() {
        eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        if (eglDisplay == EGL14.EGL_NO_DISPLAY) {
            Log.e(TAG, "eglGetDisplay failed");
            return false;
        }
        int[] version = new int[2];
        if (!EGL14.eglInitialize(eglDisplay, version, 0, version, 1)) {
            Log.e(TAG, "eglInitialize failed");
            return false;
        }
        int[] configAttribs = {
                EGL14.EGL_RENDERABLE_TYPE, EGLExt.EGL_OPENGL_ES3_BIT_KHR,
                EGL14.EGL_RED_SIZE, 8,
                EGL14.EGL_GREEN_SIZE, 8,
                EGL14.EGL_BLUE_SIZE, 8,
                EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_DEPTH_SIZE, 16,
                EGL14.EGL_STENCIL_SIZE, 0,
                EGL14.EGL_NONE
        };
        EGLConfig[] configs = new EGLConfig[1];
        int[] numConfigs = new int[1];
        if (!EGL14.eglChooseConfig(eglDisplay, configAttribs, 0, configs, 0, 1, numConfigs, 0)
                || numConfigs[0] == 0) {
            Log.e(TAG, "eglChooseConfig failed");
            return false;
        }
        int[] contextAttribs = {EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE};
        eglContext = EGL14.eglCreateContext(eglDisplay, configs[0], EGL14.EGL_NO_CONTEXT, contextAttribs, 0);
        if (eglContext == EGL14.EGL_NO_CONTEXT) {
            Log.e(TAG, "eglCreateContext failed");
            return false;
        }
        eglSurface = EGL14.eglCreateWindowSurface(eglDisplay, configs[0], getHolder().getSurface(), null, 0);
        if (eglSurface == EGL14.EGL_NO_SURFACE) {
            Log.e(TAG, "eglCreateWindowSurface failed");
            return false;
        }
        if (!EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)) {
            Log.e(TAG, "eglMakeCurrent failed");
            return false;
        }
        return true;
    }

    private void releaseEgl() {
        if (eglDisplay != EGL14.EGL_NO_DISPLAY) {
            EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            if (eglSurface != EGL14.EGL_NO_SURFACE) {
                EGL14.eglDestroySurface(eglDisplay, eglSurface);
                eglSurface = EGL14.EGL_NO_SURFACE;
            }
            if (eglContext != EGL14.EGL_NO_CONTEXT) {
                EGL14.eglDestroyContext(eglDisplay, eglContext);
                eglContext = EGL14.EGL_NO_CONTEXT;
            }
            EGL14.eglTerminate(eglDisplay);
            eglDisplay = EGL14.EGL_NO_DISPLAY;
        }
    }

    private void renderLoop() {
        if (!initEgl()) {
            releaseEgl();
            running = false;
            return;
        }
        if (!nativeSurfaceCreated) {
            nativeSurfaceCreated = true;
            NativeMethods.onSurfaceCreate();
        }
        int lastWidth = 0;
        int lastHeight = 0;
        while (running && surfaceReady) {
            int w = surfaceWidth;
            int h = surfaceHeight;
            if (w > 0 && h > 0 && (w != lastWidth || h != lastHeight)) {
                lastWidth = w;
                lastHeight = h;
                NativeMethods.onSurfaceChanged(w, h);
            }
            NativeMethods.onDrawFrame();
            if (!EGL14.eglSwapBuffers(eglDisplay, eglSurface)) {
                Log.e(TAG, "eglSwapBuffers failed: 0x" + Integer.toHexString(EGL14.eglGetError()));
                break;
            }
        }
        releaseEgl();
    }
}
