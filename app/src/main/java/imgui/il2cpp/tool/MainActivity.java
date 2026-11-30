package imgui.il2cpp.tool;


import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.PixelFormat;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.view.Gravity;
import android.view.Display;
import android.graphics.Rect;
import android.graphics.Point;
import androidx.annotation.Keep;

import java.io.File;

public class MainActivity extends Activity {
    static {
        System.loadLibrary("Tool");
    }

    // Render mode saved by the native Settings tab ("renderMode" in
    // tool_conf.json is mirrored here under the same key name):
    //   0 = EGL Hook (no overlay view in the Java app; falls back to
    //       GLSurfaceView here because there is no game EGL to hook),
    //   1 = Overlay GLSurfaceView (default, GlViewWrapper),
    //   2 = SurfaceView EGL (SurfaceViewWrapper, own EGL thread).
    public static final String PREFS_NAME = "libtool_prefs";
    public static final String PREF_RENDER_MODE = "libtool_render_mode";
    public static final int RENDER_MODE_EGL_HOOK = 0;
    public static final int RENDER_MODE_GLSURFACEVIEW = 1;
    public static final int RENDER_MODE_SURFACEVIEW = 2;

    private static View currentOverlayView;
    private static WindowManager currentOverlayWm;

    //Thanks to @P0K0 on youtube!;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Register this Activity with the native lib (render-mode bridge).
        // Guarded: if the native entry is missing, the app still starts.
        try {
            NativeMethods.setActivityContext(this);
        } catch (Throwable ignored) {
        }
        startMain(this);
    }

    @Keep
    public static void startMain(Context ctx) {
        Handler handler = new Handler(Looper.getMainLooper());
        handler.postDelayed(() -> {
            startMenu(ctx);
        }, 100);
    }

    /** Persist the render mode chosen from the native Settings tab.
     *  Called from native code via the JNI bridge in Main.cpp
     *  (WithMainActivity). @Keep: R8 (release, minifyEnabled) must not
     *  strip/rename this — it is only referenced from native code.
     *  The mode is read from these prefs on every startMenu() call. */
    @Keep
    public static void setRenderMode(Context ctx, int mode) {
        try {
            ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                    .edit().putInt(PREF_RENDER_MODE, mode).apply();
        } catch (Exception ignored) {
        }
    }

    /** Remove the current overlay view (if any) and add it again, e.g. after
     *  the render mode changed. Safe to call from the UI thread.
     *  @Keep: called only from native code via the JNI bridge (Main.cpp),
     *  so R8 must not strip/rename it. */
    @Keep
    public static void restartOverlay(Context ctx) {
        if (currentOverlayView != null && currentOverlayWm != null) {
            try {
                currentOverlayWm.removeView(currentOverlayView);
            } catch (Exception ignored) {
            }
            currentOverlayView = null;
            currentOverlayWm = null;
        }
        startMenu(ctx);
    }

    /** Download opencode via OpencodeInstaller (background thread).
     *  Called from native code via the JNI bridge (Main.cpp,
     *  InstallOpencodeViaJava) from the AI Agent tab. Progress, success
     *  and failure are reported back to native through
     *  NativeMethods.setOpencodeInstallStatus(String) so the menu can
     *  show them. The binary lands in getExternalFilesDir()/opencode —
     *  the APP's folder, not the game's data folder (see DESIGN.md for
     *  how to use it from injected mode). @Keep: called only from
     *  native code, so R8 must not strip/rename it. */
    @Keep
    public static void installOpencode(Context ctx) {
        try {
            final Context appCtx = ctx.getApplicationContext();
            NativeMethods.setOpencodeInstallStatus("Mengunduh opencode... (~270 MB)");
            OpencodeInstaller.installAsync(appCtx, new OpencodeInstaller.Callback() {
                private long lastMb = -1;

                @Override
                public void onProgress(long downloadedBytes, long totalBytes) {
                    // Throttle: laporkan ke native hanya tiap 1 MB (callback
                    // mentah datang per buffer baca, ribuan kali).
                    long mb = downloadedBytes / (1024 * 1024);
                    if (mb != lastMb) {
                        lastMb = mb;
                        NativeMethods.setOpencodeInstallStatus("Mengunduh opencode: " + mb + " MB"
                                + (totalBytes > 0 ? " / " + (totalBytes / (1024 * 1024)) + " MB" : ""));
                    }
                }

                @Override
                public void onDone(File bin) {
                    try {
                        new AiAgentConfig(appCtx).setOpencodePath(bin.getAbsolutePath());
                    } catch (Exception ignored) {
                    }
                    NativeMethods.setOpencodeInstallStatus("installed: " + bin.getAbsolutePath());
                }

                @Override
                public void onError(String message) {
                    NativeMethods.setOpencodeInstallStatus("FAILED: " + message);
                }
            });
        } catch (Throwable t) {
            try {
                NativeMethods.setOpencodeInstallStatus("FAILED: " + t.getMessage());
            } catch (Throwable ignored) {
            }
        }
    }

    /** Launch the SAF AGENTS.md picker. Called from native code via the
     *  JNI bridge (Main.cpp, AiAgent::PickAgentsMdViaJava). @Keep: called
     *  only from native code, so R8 must not strip/rename it. */
    @Keep
    public static void pickAgentsMd(Context ctx) {
        if (!(ctx instanceof Activity)) return;
        Activity activity = (Activity) ctx;
        activity.runOnUiThread(() -> AgentsMdPicker.pickAgentsMd(activity));
    }

    /** Launch the SAF .lua script picker (gap-audit A3).
     *  Called from native code via the JNI bridge (Main.cpp,
     *  LuaScriptPickerViaJava). @Keep: called only from native code,
     *  so R8 must not strip/rename it. */
    @Keep
    public static void pickLuaScript(Context ctx) {
        if (!(ctx instanceof Activity)) return;
        Activity activity = (Activity) ctx;
        activity.runOnUiThread(() -> LuaScriptPicker.pickLuaScript(activity));
    }

    /** Show the soft keyboard for the overlay view. Called from native code
     *  via the JNI bridge (Main.cpp, SyncKeyboardWithImGui) when ImGui
     *  reports io.WantTextInput — i.e. an InputText in any tab (Tools,
     *  Generator, Lua, AI Agent, Settings) became active. Without this,
     *  tapping an InputText never opens the keyboard (uji HP 30 Nov
     *  14:28 WIB): the view must hold focus AND the IME must be asked
     *  explicitly, because ImGui has no Android input connection of its
     *  own. @Keep: called only from native code, so R8 must not
     *  strip/rename it. */
    @Keep
    public static void showKeyboard(Context ctx) {
        if (!(ctx instanceof Activity)) return;
        Activity activity = (Activity) ctx;
        activity.runOnUiThread(() -> {
            try {
                View view = currentOverlayView;
                if (view == null) return;
                view.requestFocus();
                view.requestFocusFromTouch();
                InputMethodManager imm = (InputMethodManager)
                        activity.getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm != null) {
                    imm.showSoftInput(view, InputMethodManager.SHOW_IMPLICIT);
                }
            } catch (Exception ignored) {
            }
        });
    }

    /** Hide the soft keyboard. Called from native code via the JNI bridge
     *  (Main.cpp, SyncKeyboardWithImGui) when no InputText is active any
     *  more. @Keep: called only from native code, so R8 must not
     *  strip/rename it. */
    @Keep
    public static void hideKeyboard(Context ctx) {
        if (!(ctx instanceof Activity)) return;
        Activity activity = (Activity) ctx;
        activity.runOnUiThread(() -> {
            try {
                View view = currentOverlayView;
                if (view == null) return;
                InputMethodManager imm = (InputMethodManager)
                        activity.getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm != null) {
                    imm.hideSoftInputFromWindow(view.getWindowToken(), 0);
                }
                view.clearFocus();
            } catch (Exception ignored) {
            }
        });
    }

    @Override
    protected void onPause() {
        super.onPause();
        // J7 (SWEEP): hentikan render saat aplikasi di-background —
        // GLSurfaceView wajib onPause/onResume (dokumen Android);
        // SurfaceViewWrapper punya pauseRendering()/resumeRendering()
        // yang selama ini tidak punya pemanggil sama sekali.
        try {
            View view = currentOverlayView;
            if (view instanceof android.opengl.GLSurfaceView) {
                ((android.opengl.GLSurfaceView) view).onPause();
            } else if (view instanceof SurfaceViewWrapper) {
                ((SurfaceViewWrapper) view).pauseRendering();
            }
        } catch (Throwable ignored) {
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        try {
            View view = currentOverlayView;
            if (view instanceof android.opengl.GLSurfaceView) {
                ((android.opengl.GLSurfaceView) view).onResume();
            } else if (view instanceof SurfaceViewWrapper) {
                ((SurfaceViewWrapper) view).resumeRendering();
            }
        } catch (Throwable ignored) {
        }
    }

    @Override
    protected void onDestroy() {
        // J7: lepas overlay saat Activity dihancurkan — view statik tidak
        // boleh menunjuk Activity lama setelah rotasi/recreate. Semua
        // removeView dibungkus try/catch seperti restartOverlay (race
        // dengan restartOverlay yang sudah ditelan catch di sana).
        try {
            if (currentOverlayView != null && currentOverlayWm != null) {
                currentOverlayWm.removeView(currentOverlayView);
            }
        } catch (Throwable ignored) {
        } finally {
            currentOverlayView = null;
            currentOverlayWm = null;
        }
        super.onDestroy();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (AgentsMdPicker.onActivityResult(this, requestCode, resultCode, data)) return;
        if (LuaScriptPicker.onActivityResult(this, requestCode, resultCode, data)) return;
        // (existing handlers, if any, go here)
    }

    public static void startMenu(Context ctx) {
        WindowManager wm = ((Activity) ctx).getWindowManager();
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                                                ViewGroup.LayoutParams.MATCH_PARENT,
                                                ViewGroup.LayoutParams.MATCH_PARENT,
                                                0, 0,
                                                WindowManager.LayoutParams.TYPE_APPLICATION,
                                                // REDESIGN §1 Lapisan A: FLAG_NOT_TOUCHABLE |
                                                // FLAG_NOT_FOCUSABLE DICABUT. Flag itu benar
                                                // untuk mode inject (overlay di atas game;
                                                // game yang menerima sentuhan, input di-hook
                                                // di level libinput), tapi SALAH untuk jendela
                                                // APK sendiri: tidak ada game di bawahnya, jadi
                                                // sentuhan jatuh ke Activity kosong dan hilang.
                                                // Tanpa FLAG_NOT_FOCUSABLE, keyboard juga bisa
                                                // muncul untuk kolom InputText (editor Lua,
                                                // Base URL AI). FLAG_LAYOUT_NO_LIMITS
                                                // dipertahankan.
                                                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
                                                PixelFormat.TRANSPARENT);
        // (SWEEP-J16): flag gravitasi bertentangan dihapus — CENTER_VERTICAL
        // bertentangan dengan TOP (TOP menang); sisakan TOP + CENTER_HORIZONTAL.
        lp.gravity = Gravity.TOP | Gravity.CENTER_HORIZONTAL;
        lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        // J4 (SWEEP): ADJUST_NOTHING membuat keyboard menutupi kolom yang
        // sedang diedit (editor Lua, Base URL/Model AI di bawah jendela).
        // ADJUST_RESIZE dipilih (bukan ADJUST_PAN): jendela overlay
        // di-resize supaya kolom tetap terlihat, tanpa menggeser seluruh
        // menu ImGui seperti PAN — koordinat overlay tetap stabil.
        lp.softInputMode = WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE;

        int renderMode = RENDER_MODE_GLSURFACEVIEW;
        try {
            SharedPreferences prefs = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            renderMode = prefs.getInt(PREF_RENDER_MODE, RENDER_MODE_GLSURFACEVIEW);
        } catch (Exception ignored) {
        }

        View view;
        if (renderMode == RENDER_MODE_SURFACEVIEW) {
            try {
                view = new SurfaceViewWrapper(ctx);
            } catch (Exception e) {
                // Fall back to the proven GLSurfaceView overlay.
                view = new GlViewWrapper(ctx);
            }
        } else {
            view = new GlViewWrapper(ctx);
        }

        Display display = wm.getDefaultDisplay();
        Point size = new Point();
        display.getRealSize(size);
        int screenWidth = size.x;
        int screenHeight = size.y;

        lp.width = screenWidth;
        lp.height = screenHeight;

        wm.addView(view, lp);
        currentOverlayView = view;
        currentOverlayWm = wm;

        // J13 (SWEEP): tinggi jendela dihitung SETELAH view ditambah ke
        // WindowManager — getWindowVisibleDisplayFrame sebelum addView
        // selalu mengembalikan rect.top = 0 (status bar tidak terkurangi)
        // sehingga komputasi lama mati/menyesatkan. Bila status bar
        // ternyata memakan ruang, perkecil tinggi lalu update layout.
        try {
            Rect rect = new Rect();
            view.getWindowVisibleDisplayFrame(rect);
            int statusBarHeight = rect.top;
            if (statusBarHeight > 0 && statusBarHeight < screenHeight) {
                lp.height = screenHeight - statusBarHeight;
                wm.updateViewLayout(view, lp);
            }
        } catch (Exception ignored) {
        }
    }
}
