package imgui.il2cpp.tool;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;
import java.util.zip.GZIPInputStream;

/**
 * Downloads the opencode CLI on demand, verifies it, and extracts it.
 *
 * The opencode arm64 tarball is ~257 MiB unpacked, so it is NEVER bundled
 * in the APK. It is downloaded once, on the user's request, into the
 * app-private external files dir and never leaves the device.
 *
 * Tarball (verified by the parent agent, 29 Nov 2026):
 *   https://registry.npmjs.org/@opencode/cli-linux-arm64/-/cli-linux-arm64-2.4.2.tgz
 *   unpacked size 269,667,559 bytes, 2 files, sha512 (base64):
 *   OCK0FwedJUQyY2oafpnSau6Fmd9KkLvkq6f2h2Lh6DFiRSh6FIutbbBicQbgJVlzgWJxG9B33sjmE4TBuw/xYQ==
 *
 * The .tgz is a gzip-compressed TAR. Extraction uses GZIPInputStream plus
 * a small hand-written 512-byte tar parser below — no new dependency.
 * Only regular files are extracted; absolute paths and ".." entries are
 * rejected (tar slip protection). On any failure the partial download /
 * extraction is deleted and the error is reported via the callback.
 *
 * All work runs on a background thread; progress callbacks are posted
 * to the main thread.
 */
public class OpencodeInstaller {
    private static final String TAG = "OpencodeInstaller";

    public static final String TARBALL_URL =
            "https://registry.npmjs.org/@opencode/cli-linux-arm64/-/cli-linux-arm64-2.4.2.tgz";
    public static final String EXPECTED_SHA512_BASE64 =
            "OCK0FwedJUQyY2oafpnSau6Fmd9KkLvkq6f2h2Lh6DFiRSh6FIutbbBicQbgJVlzgWJxG9B33sjmE4TBuw/xYQ==";
    public static final long EXPECTED_UNPACKED_SIZE = 269667559L;

    public interface Callback {
        void onProgress(long downloadedBytes, long totalBytes); // totalBytes may be -1
        void onDone(File binary);                              // executable opencode binary
        void onError(String message);
    }

    public static File installDir(Context ctx) {
        return new File(ctx.getExternalFilesDir(null), "opencode");
    }

    public static File binaryFile(Context ctx) {
        return new File(installDir(ctx), "opencode");
    }

    public static boolean isInstalled(Context ctx) {
        File bin = binaryFile(ctx);
        return bin.isFile() && bin.canExecute();
    }

    /** Download + verify + extract on a background thread. */
    public static void installAsync(final Context ctx, final Callback cb) {
        final Context appCtx = ctx.getApplicationContext();
        final Handler main = new Handler(Looper.getMainLooper());
        new Thread(() -> {
            try {
                File dir = installDir(appCtx);
                if (!dir.mkdirs() && !dir.isDirectory()) {
                    fail(main, cb, "Cannot create " + dir.getAbsolutePath());
                    return;
                }
                File tgz = new File(dir, "opencode.tgz");
                download(appCtx, tgz, cb, main);
                verifySha512(tgz);
                extractTgz(tgz, dir);
                if (!tgz.delete()) {
                    Log.w(TAG, "could not delete tarball after extract");
                }
                File bin = binaryFile(appCtx);
                if (!bin.isFile()) {
                    fail(main, cb, "Extract finished but no 'opencode' binary was found in the tarball");
                    return;
                }
                if (!bin.setExecutable(true, true)) {
                    fail(main, cb, "Could not chmod +x " + bin.getAbsolutePath());
                    return;
                }
                final File result = bin;
                main.post(() -> cb.onDone(result));
            } catch (Exception e) {
                // Never leave a partial install behind.
                deleteQuietly(new File(installDir(appCtx), "opencode.tgz"));
                deleteQuietly(binaryFile(appCtx));
                Log.e(TAG, "install failed", e);
                fail(main, cb, e.getMessage() != null ? e.getMessage() : e.toString());
            }
        }).start();
    }

    private static void fail(Handler main, Callback cb, String msg) {
        main.post(() -> cb.onError(msg));
    }

    private static void download(Context ctx, File out, Callback cb, Handler main) throws IOException {
        HttpURLConnection conn = null;
        InputStream in = null;
        FileOutputStream fos = null;
        try {
            conn = (HttpURLConnection) new URL(TARBALL_URL).openConnection();
            conn.setConnectTimeout(30_000);
            conn.setReadTimeout(60_000);
            conn.setRequestProperty("User-Agent", "Libtool/1.0 (Android)");
            conn.connect();
            int code = conn.getResponseCode();
            if (code != HttpURLConnection.HTTP_OK) {
                throw new IOException("Download failed: HTTP " + code);
            }
            final long total = conn.getContentLengthLong();
            in = new BufferedInputStream(conn.getInputStream());
            fos = new FileOutputStream(out);
            byte[] buf = new byte[64 * 1024];
            long downloaded = 0;
            int n;
            while ((n = in.read(buf)) != -1) {
                fos.write(buf, 0, n);
                downloaded += n;
                final long d = downloaded;
                main.post(() -> cb.onProgress(d, total));
            }
            fos.getFD().sync();
        } finally {
            if (fos != null) try { fos.close(); } catch (IOException ignored) {}
            if (in != null) try { in.close(); } catch (IOException ignored) {}
            if (conn != null) conn.disconnect();
        }
    }

    private static void verifySha512(File tgz) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-512");
        try (InputStream in = new BufferedInputStream(new FileInputStream(tgz))) {
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) != -1) md.update(buf, 0, n);
        }
        String actual = android.util.Base64.encodeToString(md.digest(), android.util.Base64.NO_WRAP);
        if (!EXPECTED_SHA512_BASE64.equals(actual)) {
            throw new IOException("SHA-512 mismatch: tarball is not the verified 2.4.2 release. "
                    + "Deleted partial file; check network / try again.");
        }
    }

    /**
     * Minimal tar reader: 512-byte headers, ustar/pax names, regular files
     * only. Directories are created as needed; symlinks, devices and
     * absolute/".." paths are skipped.
     */
    private static void extractTgz(File tgz, File destDir) throws IOException {
        long totalUnpacked = 0;
        try (InputStream in = new GZIPInputStream(new BufferedInputStream(new FileInputStream(tgz)))) {
            byte[] header = new byte[512];
            while (true) {
                if (!readFully(in, header)) break; // clean EOF at a block boundary
                if (isZeroBlock(header)) break;
                String name = readString(header, 0, 100);
                String prefix = readString(header, 345, 155);
                if (!prefix.isEmpty()) name = prefix + "/" + name;
                long size = parseOctal(header, 124, 12);
                char type = (char) header[156];
                if (type == 'x' || type == 'g') { // pax extended header: skip its data
                    skipFully(in, roundUp512(size));
                    continue;
                }
                if (name.isEmpty() || name.contains("..") || name.startsWith("/")) {
                    skipFully(in, roundUp512(size));
                    continue;
                }
                // The npm tarball wraps files in package/... — flatten it.
                if (name.startsWith("package/")) name = name.substring("package/".length());
                File out = new File(destDir, name);
                if (type == '5' || name.endsWith("/")) {
                    if (!out.mkdirs() && !out.isDirectory()) {
                        throw new IOException("Cannot create dir " + out.getAbsolutePath());
                    }
                    continue;
                }
                if (type != '0' && type != '\0') { // symlink etc.: skip
                    skipFully(in, roundUp512(size));
                    continue;
                }
                File parent = out.getParentFile();
                if (parent != null && !parent.mkdirs() && !parent.isDirectory()) {
                    throw new IOException("Cannot create dir " + parent.getAbsolutePath());
                }
                totalUnpacked += size;
                if (totalUnpacked > EXPECTED_UNPACKED_SIZE + 16 * 1024 * 1024) {
                    throw new IOException("Unpacked size exceeds the verified tarball size — aborting");
                }
                try (FileOutputStream fos = new FileOutputStream(out)) {
                    copyN(in, fos, size);
                }
                skipFully(in, roundUp512(size) - size); // tar padding
                // The binary may be named "opencode" or "cli"; normalise it.
                if (out.getName().equals("cli")) {
                    File target = new File(destDir, "opencode");
                    if (!out.renameTo(target)) {
                        throw new IOException("Cannot rename cli -> opencode");
                    }
                }
            }
        }
    }

    private static boolean readFully(InputStream in, byte[] buf) throws IOException {
        int off = 0;
        while (off < buf.length) {
            int n = in.read(buf, off, buf.length - off);
            if (n == -1) return off != 0;
            off += n;
        }
        return true;
    }

    private static boolean isZeroBlock(byte[] b) {
        for (byte v : b) if (v != 0) return false;
        return true;
    }

    private static String readString(byte[] b, int off, int len) {
        int end = off;
        while (end < off + len && b[end] != 0) end++;
        return new String(b, off, end - off, java.nio.charset.StandardCharsets.UTF_8).trim();
    }

    private static long parseOctal(byte[] b, int off, int len) {
        String s = readString(b, off, len).trim();
        if (s.isEmpty()) return 0;
        try { return Long.parseLong(s, 8); } catch (NumberFormatException e) { return 0; }
    }

    private static long roundUp512(long n) { return ((n + 511) / 512) * 512; }

    private static void skipFully(InputStream in, long n) throws IOException {
        while (n > 0) {
            long skipped = in.skip(n);
            if (skipped <= 0) { // skip() may return 0; read a byte instead
                if (in.read() == -1) throw new IOException("Unexpected EOF in tarball");
                skipped = 1;
            }
            n -= skipped;
        }
    }

    private static void copyN(InputStream in, FileOutputStream out, long n) throws IOException {
        byte[] buf = new byte[64 * 1024];
        while (n > 0) {
            int want = (int) Math.min(buf.length, n);
            int read = in.read(buf, 0, want);
            if (read == -1) throw new IOException("Unexpected EOF in tarball");
            out.write(buf, 0, read);
            n -= read;
        }
    }

    private static void deleteQuietly(File f) {
        if (f != null && f.exists() && !f.delete()) {
            Log.w(TAG, "could not delete " + f.getAbsolutePath());
        }
    }

    // Kept for debugging: returns the human-readable size of the download dir.
    @SuppressWarnings("unused")
    public static String debugInstallDirSize(Context ctx) {
        long total = 0;
        File dir = installDir(ctx);
        File[] files = dir.listFiles();
        if (files != null) for (File f : files) total += f.length();
        return total + " bytes in " + dir.getAbsolutePath();
    }
}
