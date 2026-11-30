package imgui.il2cpp.tool;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;
import android.widget.Toast;

import androidx.annotation.Keep;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Pick a finished .lua script from phone storage (gap-audit A3,
 * 30 Nov 11:53 WIB) — same SAF pattern as AgentsMdPicker:
 *
 *   1. Lua tab button "Pilih file .lua" -> pickLuaScript(activity).
 *   2. System picker (ACTION_OPEN_DOCUMENT, text/*) returns a Uri.
 *   3. MainActivity.onActivityResult() forwards to onActivityResult()
 *      here.
 *   4. The document is COPIED into app-private storage
 *      (getFilesDir()/lua-scripts/<name>.lua) — native code cannot open
 *      a content:// Uri, it needs a real filesystem path.
 *   5. The real path is forwarded to native code via
 *      setLuaScriptPath() (JNI, implemented in Main.cpp); the Lua tab
 *      picks it up next frame and fills the path field.
 */
@Keep
public class LuaScriptPicker {
    private static final String TAG = "LuaScriptPicker";

    public static final int PICK_LUA_SCRIPT = 0xA103;

    // Implemented in Main.cpp (JNI): SetPickedLuaPath(realPath).
    // Declared HERE (not in NativeMethods.java) so this picker is
    // self-contained; the JNI name is
    // Java_imgui_il2cpp_tool_LuaScriptPicker_setLuaScriptPath.
    public static native void setLuaScriptPath(String realPath);

    /** Launch the system file picker for a .lua (text) file. */
    public static void pickLuaScript(Activity activity) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("text/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES,
                new String[]{"text/plain", "text/x-lua", "application/x-lua"});
        activity.startActivityForResult(intent, PICK_LUA_SCRIPT);
    }

    /**
     * Handle the picker result. Returns true if this requestCode was
     * ours (handled or dismissed), false otherwise. Call from
     * MainActivity.onActivityResult() and return early when true.
     */
    public static boolean onActivityResult(Context ctx, int requestCode, int resultCode, Intent data) {
        if (requestCode != PICK_LUA_SCRIPT) return false;
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            Log.i(TAG, "Lua script pick cancelled");
            return true;
        }
        Uri uri = data.getData();
        try {
            ctx.getContentResolver().takePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "takePersistableUriPermission failed (non-fatal)", e);
        }
        String realPath = importLuaScript(ctx, uri);
        if (realPath == null) {
            Log.e(TAG, "import Lua script failed for " + uri);
            // J8 (SWEEP): gagal impor tidak boleh hanya masuk logcat —
            // beri tahu user lewat toast (native tidak pernah tahu).
            try {
                Toast.makeText(ctx, "Gagal mengimpor script .lua — coba file lain atau periksa izin.",
                        Toast.LENGTH_LONG).show();
            } catch (Exception ignored) {
            }
            return true;
        }
        setLuaScriptPath(realPath);
        Log.i(TAG, "Lua script picked: " + realPath);
        return true;
    }

    /**
     * Copy the picked document into app-private storage and return the
     * real path, or null on failure. The original document is never
     * read in place (storage permissions are unreliable).
     */
    public static String importLuaScript(Context ctx, Uri uri) {
        if (uri == null) return null;
        File dir = new File(ctx.getFilesDir(), "lua-scripts");
        if (!dir.mkdirs() && !dir.isDirectory()) {
            Log.e(TAG, "cannot create lua-scripts dir");
            return null;
        }
        String name = queryDisplayName(ctx, uri);
        if (name == null || name.isEmpty() || name.contains("/") || name.contains("..")) {
            name = "script.lua";
        }
        File dst = new File(dir, name);
        try (InputStream in = ctx.getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(dst)) {
            if (in == null) return null;
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            out.flush();
        } catch (IOException e) {
            Log.e(TAG, "import Lua script failed", e);
            return null;
        }
        return dst.getAbsolutePath();
    }

    private static String queryDisplayName(Context ctx, Uri uri) {
        try (Cursor c = ctx.getContentResolver().query(
                uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) return c.getString(idx);
            }
        } catch (Exception e) {
            Log.w(TAG, "query DISPLAY_NAME failed", e);
        }
        String last = uri.getLastPathSegment();
        if (last != null) {
            int slash = last.lastIndexOf('/');
            if (slash >= 0 && slash + 1 < last.length()) return last.substring(slash + 1);
            return last;
        }
        return null;
    }
}
