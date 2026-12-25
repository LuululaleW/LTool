package dev.libtool.webui;

import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Looper;
import org.json.JSONObject;

public final class AppLabels {
    private AppLabels() {}

    @SuppressWarnings("deprecation")
    public static void main(String[] packageNames) throws Exception {
        Looper.prepareMainLooper();
        Class<?> activityThread = Class.forName("android.app.ActivityThread");
        Object thread = activityThread.getMethod("systemMain").invoke(null);
        Context context = (Context) activityThread.getMethod("getSystemContext").invoke(thread);
        PackageManager packages = context.getPackageManager();
        JSONObject labels = new JSONObject();
        for (String name : packageNames) {
            try {
                ApplicationInfo info = packages.getApplicationInfo(name, 0);
                labels.put(name, packages.getApplicationLabel(info).toString());
            } catch (PackageManager.NameNotFoundException ignored) {
                // It may have been uninstalled after the WebUI fetched the list.
            }
        }
        System.out.println(labels);
    }
}
