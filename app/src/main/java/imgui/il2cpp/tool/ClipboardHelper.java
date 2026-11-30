package imgui.il2cpp.tool;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;

import androidx.annotation.Keep;

import java.io.File;

// ClipboardHelper — Libtool 1.0-dev (Generator + Lua, REDESIGN.md §9.4)
//
// Dipakai dari native (ModMenuGenerator::CopyToClipboard / ExportText)
// lewat JNI, dengan Activity yang didaftarkan Main.cpp
// (ModMenuGenerator::SetJavaBridge). Semua method static dan
// null-safe: gagal diam-diam (return false / null) bila Context
// null atau layanan tidak tersedia — native yang memutuskan fallback
// (mis. ExportText jatuh kembali ke getDataPath()).
public class ClipboardHelper {

    // Salin teks ke clipboard Android. Dipanggil native saat user
    // menekan tombol "Copy" pada preview hasil generate.
    // @Keep: hanya dipanggil dari native via GetStaticMethodID —
    // R8 tidak melihat call ini dan akan men-strip method tanpa @Keep.
    @Keep
    public static boolean copyToClipboard(Context context, String text) {
        if (context == null || text == null)
            return false;
        try {
            ClipboardManager cm =
                    (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
            if (cm == null)
                return false;
            cm.setPrimaryClip(ClipData.newPlainText("Libtool", text));
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    // Path absolut getExternalFilesDir(null) — folder file aplikasi
    // yang bisa dijangkau user (mis. lewat file manager), dipakai
    // native untuk Export hasil generate (.cpp / .lua).
    // Null bila Context null atau direktori tidak tersedia.
    // @Keep: hanya dipanggil dari native via GetStaticMethodID.
    @Keep
    public static String getExternalFilesDirPath(Context context) {
        if (context == null)
            return null;
        try {
            File dir = context.getExternalFilesDir(null);
            return dir != null ? dir.getAbsolutePath() : null;
        } catch (Exception e) {
            return null;
        }
    }
}
