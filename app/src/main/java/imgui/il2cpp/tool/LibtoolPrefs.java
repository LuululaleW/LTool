package imgui.il2cpp.tool;

import android.content.Context;
import android.content.SharedPreferences;

import androidx.annotation.Keep;

// LibtoolPrefs — penyimpanan pengaturan menu di sisi Java.
//
// MASALAH (30 Nov 2026, fix round 2 / workstream 3): di mode demo (APK
// tanpa game) tool_conf.json TIDAK BISA ditulis — Util::FileWriter
// memanggil Il2cpp::getDataPath() yang butuh UnityEngine.Application
// (crash tanpa game) — jadi semua ConfigSet di Settings di-guard
// `if (!Demo::IsDemoMode())` dan tema/bg/scale kembali ke default
// tiap restart (selalu Royal Violet + Plexus).
//
// SOLUSI: dokumen config utuh disimpan sebagai SATU string JSON di
// SharedPreferences "libtool_prefs" (file prefs YANG SAMA dengan render
// mode — MainActivity.setRenderMode). Native (Main.cpp, ConfigSet /
// ConfigInit) menulis/membaca dokumen lewat bridge JNI
// WithLibtoolPrefs, cermin persis pola AiAgentConfig (API key) dan
// MainActivity (render mode). Tidak ada file baru, tidak ada izin baru,
// tidak ada secret di sini (hanya pengaturan UI: tema, warna, bg,
// scale, render mode) — jadi tidak ada yang perlu disembunyikan dari
// logcat selain tidak me-log isi dokumen.
//
// Kunci:
//   libtool_tool_conf_json — dokumen tool_conf.json (dipakai Main.cpp).
//   libtool_esp_conf_json  — dokumen esp_config.json (dipakai DemoMode.cpp:
//     pengaturan ESP demo — SaveEspSettings/LoadEspSettings).
//   libtool_demo_ui_json   — UI Tools demo (split layout, urutan, favorit,
//     class terpilih — SaveDemoUiSettings/LoadDemoUiSettings di DemoMode.cpp).
// @Keep: semua method static di bawah hanya dipanggil dari native code,
// jadi R8 (release, minifyEnabled) tidak boleh strip/rename.
// J2 (SWEEP): class ini juga di-keep UTUH di proguard-rules.pro —
// Main.cpp mencari class ini by-name (FindClass
// "imgui/il2cpp/tool/LibtoolPrefs"); bila R8 me-rename class-nya,
// seluruh persistensi demo WS3 hilang diam-diam di build release.
@Keep
public class LibtoolPrefs {
    public static final String PREFS_NAME = "libtool_prefs";
    public static final String KEY_TOOL_CONF_JSON = "libtool_tool_conf_json";
    public static final String KEY_ESP_CONF_JSON = "libtool_esp_conf_json";
    public static final String KEY_DEMO_UI_JSON = "libtool_demo_ui_json";

    private final SharedPreferences prefs;

    public LibtoolPrefs(Context ctx) {
        prefs = ctx.getApplicationContext().getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
    }

    public void setToolConfJson(String json) {
        prefs.edit().putString(KEY_TOOL_CONF_JSON, json == null ? "" : json).apply();
    }

    public String getToolConfJson() {
        return prefs.getString(KEY_TOOL_CONF_JSON, "");
    }

    public void setEspConfJson(String json) {
        prefs.edit().putString(KEY_ESP_CONF_JSON, json == null ? "" : json).apply();
    }

    public String getEspConfJson() {
        return prefs.getString(KEY_ESP_CONF_JSON, "");
    }

    public void setDemoUiJson(String json) {
        prefs.edit().putString(KEY_DEMO_UI_JSON, json == null ? "" : json).apply();
    }

    public String getDemoUiJson() {
        return prefs.getString(KEY_DEMO_UI_JSON, "");
    }

    // ---- Static JNI bridge (called ONLY from native code, Main.cpp) ----
    @Keep
    public static void saveToolConfJsonFromNative(Context ctx, String json) {
        new LibtoolPrefs(ctx).setToolConfJson(json);
    }

    @Keep
    public static String loadToolConfJsonFromNative(Context ctx) {
        return new LibtoolPrefs(ctx).getToolConfJson();
    }

    @Keep
    public static void saveEspConfJsonFromNative(Context ctx, String json) {
        new LibtoolPrefs(ctx).setEspConfJson(json);
    }

    @Keep
    public static String loadEspConfJsonFromNative(Context ctx) {
        return new LibtoolPrefs(ctx).getEspConfJson();
    }

    @Keep
    public static void saveDemoUiJsonFromNative(Context ctx, String json) {
        new LibtoolPrefs(ctx).setDemoUiJson(json);
    }

    @Keep
    public static String loadDemoUiJsonFromNative(Context ctx) {
        return new LibtoolPrefs(ctx).getDemoUiJson();
    }
}
