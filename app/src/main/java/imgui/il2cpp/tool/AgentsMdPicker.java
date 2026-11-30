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
 * Pick an AGENTS.md file from phone storage (REDESIGN §9.2).
 *
 * Flow (Storage Access Framework):
 *   1. AI tab button "Pilih file agents.md" -> pickAgentsMd(activity).
 *   2. System picker (ACTION_OPEN_DOCUMENT, text/*) returns a Uri.
 *   3. MainActivity.onActivityResult() forwards to onActivityResult()
 *      here (see the wiring snippet in the rebuild report).
 *   4. The document is COPIED into app-private storage
 *      (getFilesDir()/agents-md/AGENTS.md) — native code cannot open a
 *      content:// Uri, it needs a real filesystem path.
 *   5. The real path + the original display path are forwarded to
 *      native code via setAgentsMdPath() (JNI, implemented in Main.cpp)
 *      and mirrored into AiAgentConfig prefs. Native
 *      AiAgent::LoadAgentsMd() then reads the picked file; with no
 *      pick it falls back to <dataPath>/AGENTS.md as before.
 *
 * There is NO separate AGENTS.md editor layer anymore: the AI tab
 * only has the "Pilih file agents.md" button + the chosen path.
 *
 * @Keep: dipanggil dari MainActivity (Java) dan dari native via JNI;
 * R8 tidak boleh men-strip/mengubah nama class ini.
 */
@Keep
public class AgentsMdPicker {
    private static final String TAG = "AgentsMdPicker";

    public static final int PICK_AGENTS_MD = 0xA102;

    // Implemented in Main.cpp (JNI): AiAgent::SetAgentsMdPath(real, display).
    // Declared HERE (not in NativeMethods.java) so this picker is
    // self-contained; the JNI name is
    // Java_imgui_il2cpp_tool_AgentsMdPicker_setAgentsMdPath.
    public static native void setAgentsMdPath(String realPath, String displayPath);

    /** Launch the system file picker for an AGENTS.md (text) file. */
    public static void pickAgentsMd(Activity activity) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("text/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES,
                new String[]{"text/plain", "text/markdown", "text/x-markdown"});
        activity.startActivityForResult(intent, PICK_AGENTS_MD);
    }

    /**
     * Handle the picker result. Returns true if this requestCode was
     * ours (handled or dismissed), false otherwise. Call from
     * MainActivity.onActivityResult() and return early when true.
     */
    public static boolean onActivityResult(Context ctx, int requestCode, int resultCode, Intent data) {
        if (requestCode != PICK_AGENTS_MD) return false;
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            Log.i(TAG, "AGENTS.md pick cancelled");
            return true;
        }
        Uri uri = data.getData();
        // Keep read access across restarts (best effort — the copied
        // file below is what native actually reads).
        try {
            ctx.getContentResolver().takePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "takePersistableUriPermission failed (non-fatal)", e);
        }
        String realPath = importAgentsMd(ctx, uri);
        if (realPath == null) {
            Log.e(TAG, "import AGENTS.md failed for " + uri);
            // J8 (SWEEP): gagal impor tidak boleh hanya masuk logcat —
            // beri tahu user lewat toast (native tidak pernah tahu).
            showImportFailedToast(ctx);
            return true;
        }
        String displayPath = resolveDisplayPath(ctx, uri);
        new AiAgentConfig(ctx).setAgentsMdPath(realPath);
        new AiAgentConfig(ctx).setAgentsMdDisplayPath(displayPath);
        setAgentsMdPath(realPath, displayPath);
        Log.i(TAG, "AGENTS.md picked: " + displayPath + " -> " + realPath);
        return true;
    }

    /** Toast saat impor gagal (J8): user melihat alasannya, bukan diam. */
    private static void showImportFailedToast(Context ctx) {
        try {
            Toast.makeText(ctx, "Gagal mengimpor AGENTS.md — coba file lain atau periksa izin.",
                    Toast.LENGTH_LONG).show();
        } catch (Exception ignored) {
        }
    }

    /**
     * Copy the picked document into app-private storage and return the
     * real path, or null on failure. The original document is never
     * executed/read in place (storage permissions are unreliable).
     */
    public static String importAgentsMd(Context ctx, Uri uri) {
        if (uri == null) return null;
        File dir = new File(ctx.getFilesDir(), "agents-md");
        if (!dir.mkdirs() && !dir.isDirectory()) {
            Log.e(TAG, "cannot create agents-md dir");
            return null;
        }
        File dst = new File(dir, "AGENTS.md");
        try (InputStream in = ctx.getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(dst)) {
            if (in == null) return null;
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            out.flush();
        } catch (IOException e) {
            Log.e(TAG, "import AGENTS.md failed", e);
            return null;
        }
        return dst.getAbsolutePath();
    }

    /**
     * Best-effort human-readable path for the UI, e.g.
     * "/storage/emulated/0/Download/AGENTS.md". A SAF Uri is usually
     * NOT a filesystem path, so: file:// Uris give their path, the
     * display name is resolved for content:// Uris under the common
     * Download/Documents trees when possible, otherwise the file name
     * alone (or the raw Uri as a last resort).
     */
    public static String resolveDisplayPath(Context ctx, Uri uri) {
        if (uri == null) return "";
        if (ContentResolver.SCHEME_FILE.equals(uri.getScheme())) {
            return uri.getPath();
        }
        String name = queryDisplayName(ctx, uri);
        if (name == null || name.isEmpty()) name = "AGENTS.md";
        // Downloads provider: document id "raw:/storage/.../AGENTS.md"
        // or "msf:123" — only the raw form yields a real path.
        String docId = null;
        try {
            docId = android.provider.DocumentsContract.getDocumentId(uri);
        } catch (IllegalArgumentException ignored) {
        }
        if (docId != null && docId.startsWith("raw:")) {
            return docId.substring(4);
        }
        if (docId != null && docId.startsWith("primary:")) {
            return "/storage/emulated/0/" + docId.substring(8);
        }
        return name;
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
