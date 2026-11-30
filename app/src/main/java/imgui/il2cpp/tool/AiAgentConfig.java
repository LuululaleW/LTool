package imgui.il2cpp.tool;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import androidx.annotation.Keep;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

/**
 * Stores AI-agent settings on the Java side.
 *
 * SECURITY — read this before touching this file:
 *  - Each custom provider's API key lives ONLY in app-private
 *    SharedPreferences ("libtool_ai" prefs, key
 *    "provider_key_&lt;name&gt;"). It is NEVER written to a JSON/config
 *    file, NEVER written to logcat, and NEVER passed to native code
 *    except in-memory for a single request/run.
 *  - Provider names, types, base URLs and model ids are NOT secrets —
 *    they live in ai_agent.json on the native side.
 *  - There is NO single/global API key any more (removed 30 Nov 12:xx
 *    WIB with the direct-chat mode), and NO local-AI-binary picker
 *    (also removed — koreksi user 12:02 WIB).
 *
 * The native side (AiAgent::Config) mirrors the provider list but
 * never sees a key except as a transient parameter.
 */
public class AiAgentConfig {
    private static final String TAG = "AiAgentConfig";
    private static final String PREFS = "libtool_ai";
    private static final String KEY_PROVIDER_KEY_PREFIX = "provider_key_";
    private static final String KEY_OPENCODE_PATH = "libtool_ai_opencode_path";
    private static final String KEY_AGENTS_MD_PATH = "libtool_ai_agents_md_path";
    private static final String KEY_AGENTS_MD_DISPLAY = "libtool_ai_agents_md_display";

    private final SharedPreferences prefs;

    public AiAgentConfig(Context ctx) {
        prefs = ctx.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    // ---- Per-provider API key: SharedPreferences only, never logged ----
    // One key per provider name, so providers never share a key.
    private static String providerKeyPref(String providerName) {
        return KEY_PROVIDER_KEY_PREFIX + (providerName == null ? "" : providerName);
    }

    public void setProviderApiKey(String providerName, String apiKey) {
        prefs.edit().putString(providerKeyPref(providerName), apiKey == null ? "" : apiKey).apply();
    }

    public String getProviderApiKey(String providerName) {
        return prefs.getString(providerKeyPref(providerName), "");
    }

    public boolean hasProviderApiKey(String providerName) {
        String k = getProviderApiKey(providerName);
        return k != null && !k.isEmpty();
    }

    public void clearProviderApiKey(String providerName) {
        prefs.edit().remove(providerKeyPref(providerName)).apply();
    }

    // ---- Static JNI bridge (called ONLY from native code, Main.cpp) ----
    // The "Add a custom provider" dialog edits the key in a password
    // field; native code has no SharedPreferences access, so it calls
    // these statics via the JNI bridge (WithAiAgentConfig pattern,
    // Activity registered by MainActivity.onCreate).
    // @Keep: R8 must not strip/rename them — they are only referenced
    // from native code. The key is NEVER logged here.
    @Keep
    public static void setProviderApiKeyFromNative(Context ctx, String providerName, String apiKey) {
        new AiAgentConfig(ctx).setProviderApiKey(providerName, apiKey);
    }

    @Keep
    public static String getProviderApiKeyFromNative(Context ctx, String providerName) {
        return new AiAgentConfig(ctx).getProviderApiKey(providerName);
    }

    @Keep
    public static boolean hasProviderApiKeyFromNative(Context ctx, String providerName) {
        return new AiAgentConfig(ctx).hasProviderApiKey(providerName);
    }

    @Keep
    public static void clearProviderApiKeyFromNative(Context ctx, String providerName) {
        new AiAgentConfig(ctx).clearProviderApiKey(providerName);
    }

    // ---- Opencode path bridge (gap-audit B2) ----
    // Called ONLY from native code (Main.cpp, AiAgent::GetOpencodePathFromJava).
    // Returns the path the installer saved, or "" when nothing installed.
    @Keep
    public static String getOpencodePathFromNative(Context ctx) {
        return new AiAgentConfig(ctx).getOpencodePath();
    }

    // ---- Native HTTP client (gap-audit A1) ----
    // Called ONLY from native code (Main.cpp, AiAgent::HttpGet) via
    // HttpURLConnection — the native lib has no HTTP client of its own.
    // Contract, mirroring AiAgent.h:
    //   2xx            -> response body
    //   other status   -> "HTTP_<code>: <error body>"
    //   exception      -> null (native falls back to the curl command)
    // The API key travels only as an Authorization header, never logged.
    // Timeouts: connect 15 s, read 30 s (GET).
    // (httpPostJsonFromNative DIHAPUS 30 Nov 12:xx WIB — tidak ada lagi
    // chat custom /chat/completions dari native; opencode yang jalan.)
    // (AUDIT-OPENCODE P1-4, 30 Nov 16:34 WIB): anthropic=true mengirim
    // header x-api-key + anthropic-version (API models Anthropic asli
    // menolak Authorization: Bearer); false = Bearer seperti biasa.
    @Keep
    public static String httpGetFromNative(Context ctx, String url, String apiKey, boolean anthropic) {
        HttpURLConnection conn = null;
        try {
            conn = (HttpURLConnection) new URL(url).openConnection();
            conn.setRequestMethod("GET");
            conn.setConnectTimeout(15000);
            conn.setReadTimeout(30000);
            conn.setRequestProperty("Accept", "application/json");
            if (apiKey != null && !apiKey.isEmpty()) {
                if (anthropic) {
                    conn.setRequestProperty("x-api-key", apiKey);
                    conn.setRequestProperty("anthropic-version", "2023-06-01");
                } else {
                    conn.setRequestProperty("Authorization", "Bearer " + apiKey);
                }
            }
            return readHttpResult(conn);
        } catch (Exception e) {
            Log.w(TAG, "httpGet failed: " + url, e);
            return null;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private static String readHttpResult(HttpURLConnection conn) throws IOException {
        int code = conn.getResponseCode();
        InputStream in = (code >= 200 && code < 300) ? conn.getInputStream() : conn.getErrorStream();
        String body = "";
        if (in != null) {
            StringBuilder sb = new StringBuilder();
            try (BufferedReader r = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8))) {
                char[] buf = new char[8192];
                int n;
                while ((n = r.read(buf)) != -1) sb.append(buf, 0, n);
            }
            body = sb.toString();
        }
        if (code >= 200 && code < 300) return body;
        return "HTTP_" + code + ": " + body;
    }

    public void setOpencodePath(String path) {
        prefs.edit().putString(KEY_OPENCODE_PATH, path == null ? "" : path).apply();
    }

    public String getOpencodePath() {
        String p = prefs.getString(KEY_OPENCODE_PATH, "");
        if (p != null && !p.isEmpty()) return p;
        return ""; // caller falls back to AiAgent::DefaultOpencodePath()
    }

    // ---- AGENTS.md picked from storage (REDESIGN §9.2) ----
    // Mirror of the native ai_agent.json fields (agentsMdPath /
    // agentsMdDisplayPath) — Java-side record of the SAF pick, so the
    // chosen path survives even if native config is reset. The real
    // path is the app-private copy (getFilesDir()/agents-md/AGENTS.md);
    // the display path is the original storage path shown in the UI.
    public void setAgentsMdPath(String path) {
        prefs.edit().putString(KEY_AGENTS_MD_PATH, path == null ? "" : path).apply();
    }

    public String getAgentsMdPath() {
        return prefs.getString(KEY_AGENTS_MD_PATH, "");
    }

    public void setAgentsMdDisplayPath(String path) {
        prefs.edit().putString(KEY_AGENTS_MD_DISPLAY, path == null ? "" : path).apply();
    }

    public String getAgentsMdDisplayPath() {
        return prefs.getString(KEY_AGENTS_MD_DISPLAY, "");
    }
}
