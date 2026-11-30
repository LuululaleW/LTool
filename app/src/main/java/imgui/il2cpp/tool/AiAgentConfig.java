package imgui.il2cpp.tool;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Stores AI-agent settings on the Java side.
 *
 * SECURITY — read this before touching this file:
 *  - The API key lives ONLY in app-private SharedPreferences
 *    ("libtool_ai" prefs, key "libtool_ai_api_key"). It is NEVER written
 *    to a JSON/config file, NEVER written to logcat, and NEVER passed to
 *    native code except in-memory for a single request.
 *  - Base URL and local-binary path are NOT secrets, so plain prefs are
 *    fine for them.
 *  - Picking a local AI binary: ACTION_OPEN_DOCUMENT lets the user choose
 *    any executable from storage; it is copied into the app-private
 *    getFilesDir()/local-ai/ directory and chmod +x'ed. The original
 *    document is never executed in place (storage permissions are
 *    unreliable for exec).
 *
 * The native side (AiAgent::Config) mirrors baseUrl/model/paths but
 * never sees the key except as a transient parameter.
 */
public class AiAgentConfig {
    private static final String TAG = "AiAgentConfig";
    private static final String PREFS = "libtool_ai";
    private static final String KEY_API_KEY = "libtool_ai_api_key";
    private static final String KEY_BASE_URL = "libtool_ai_base_url";
    private static final String KEY_LOCAL_BINARY = "libtool_ai_local_binary";
    private static final String KEY_PROVIDER_KIND = "libtool_ai_provider_kind";
    private static final String KEY_MODEL = "libtool_ai_model";
    private static final String KEY_OPENCODE_PATH = "libtool_ai_opencode_path";

    public static final int PICK_LOCAL_AI_BINARY = 0xA101;

    private final SharedPreferences prefs;

    public AiAgentConfig(Context ctx) {
        prefs = ctx.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    // ---- API key: SharedPreferences only, never logged ----
    public void setApiKey(String apiKey) {
        prefs.edit().putString(KEY_API_KEY, apiKey == null ? "" : apiKey).apply();
    }

    public String getApiKey() {
        return prefs.getString(KEY_API_KEY, "");
    }

    public boolean hasApiKey() {
        String k = getApiKey();
        return k != null && !k.isEmpty();
    }

    public void clearApiKey() {
        prefs.edit().remove(KEY_API_KEY).apply();
    }

    // ---- Base URL / model / provider kind (not secrets) ----
    public void setBaseUrl(String url) {
        prefs.edit().putString(KEY_BASE_URL, url == null ? "" : url.trim()).apply();
    }

    public String getBaseUrl() {
        return prefs.getString(KEY_BASE_URL, "http://127.0.0.1:11434/v1");
    }

    public void setModel(String model) {
        prefs.edit().putString(KEY_MODEL, model == null ? "" : model.trim()).apply();
    }

    public String getModel() {
        return prefs.getString(KEY_MODEL, "");
    }

    /** 0 = Opencode, 1 = CustomOpenAI, 2 = LocalServer (mirrors AiAgent::ProviderKind). */
    public void setProviderKind(int kind) {
        prefs.edit().putInt(KEY_PROVIDER_KIND, kind).apply();
    }

    public int getProviderKind() {
        return prefs.getInt(KEY_PROVIDER_KIND, 0);
    }

    public void setOpencodePath(String path) {
        prefs.edit().putString(KEY_OPENCODE_PATH, path == null ? "" : path).apply();
    }

    public String getOpencodePath() {
        String p = prefs.getString(KEY_OPENCODE_PATH, "");
        if (p != null && !p.isEmpty()) return p;
        return ""; // caller falls back to AiAgent::DefaultOpencodePath()
    }

    // ---- Local AI binary from storage ----
    public String getLocalBinaryPath() {
        return prefs.getString(KEY_LOCAL_BINARY, "");
    }

    public void setLocalBinaryPath(String path) {
        prefs.edit().putString(KEY_LOCAL_BINARY, path == null ? "" : path).apply();
    }

    /** Launch the system file picker for an executable. Handle the result in onActivityResult. */
    public static void pickLocalBinary(Activity activity) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        activity.startActivityForResult(intent, PICK_LOCAL_AI_BINARY);
    }

    /**
     * Copy the picked document into app-private storage and make it
     * executable. Returns the new private path, or null on failure.
     * Call from onActivityResult with the returned Uri.
     */
    public String importLocalBinary(Context ctx, Uri uri) {
        if (uri == null) return null;
        File dir = new File(ctx.getFilesDir(), "local-ai");
        if (!dir.mkdirs() && !dir.isDirectory()) {
            Log.e(TAG, "cannot create local-ai dir");
            return null;
        }
        String name = "local-ai";
        String last = uri.getLastPathSegment();
        if (last != null && !last.contains("/") && !last.contains("..")) name = last;
        File dst = new File(dir, name);
        try (InputStream in = ctx.getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(dst)) {
            if (in == null) return null;
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            out.flush();
        } catch (IOException e) {
            Log.e(TAG, "import local binary failed", e);
            return null;
        }
        if (!dst.setExecutable(true, true)) {
            Log.w(TAG, "setExecutable failed for " + dst.getAbsolutePath());
        }
        String path = dst.getAbsolutePath();
        setLocalBinaryPath(path);
        return path;
    }
}
