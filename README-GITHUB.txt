LIBTOOL 1.0-dev — INSTRUKSI PUSH KE GITHUB + AMBIL APK
========================================================
Diperbarui 30 Nov 2026 00:35 WIB. Repo: LuululaleW/LTool (public, main).
Push dilakukan Muse lewat snapshot connector dalam 2 batch (file teks,
maks. 16 MB per batch) — BUKAN lewat git CLI.

1. REPO (sudah ada)
-------------------
- https://github.com/LuululaleW/LTool — public, branch main, dibuat user
  29 Nov 2026 17:00 UTC (sebelumnya kosong).

2. CARA PUSH (yang dipakai Muse)
---------------------------------
- Snapshot 1: file inti proyek (Main.cpp, Tool/*, Menu/*, java, gradle,
  .github/workflows, DESIGN.md, CODE-REVIEW.md, README ini).
- Snapshot 2: file teks besar sisanya (Frida headers, imgui, asmjit,
  json, Dobby) sampai total ~23 MB teks ter-push semua.
- File biner TIDAK ikut push (connector hanya menerima UTF-8):
  libfrida-gum.a x2, ikon .webp x12, gradle-wrapper.jar, demo.png.
  Semuanya diganti CI saat build (lihat §5).

Alternatif manual (kalau mau push dari PC sendiri, termasuk file biner):
  cd Libtool && git init && git add -A && git commit -m "Libtool 1.0-dev"
  git branch -M main
  git remote add origin https://github.com/LuululaleW/LTool.git
  git push -u origin main
  PERIKSA dulu: local.properties TIDAK BOLEH muncul (ada di .gitignore).

3. AMBIL APK DARI GITHUB ACTIONS
---------------------------------
- Buka repo di GitHub → tab "Actions" → klik run "Android APK" terbaru
  (berjalan otomatis tiap push ke main/master).
- Tunggu sampai hijau (build debug + release).
- Scroll ke bawah ke "Artifacts":
  - menu_debug            -> APK INSTALLABLE LANGSUNG (debug-signed).
                           Install di HP, buka aplikasinya: menu tampil
                           dalam DEMO MODE (data contoh, tanpa game).
  - menu_release_unsigned -> APK RELEASE TANPA SIGNATURE.
                           TIDAK bisa install langsung; sign manual dulu
                           (jarsigner/apksigner + keystore sendiri).

4. UJI DI HP (standalone, tanpa game)
--------------------------------------
- Install menu_debug.apk, buka aplikasi Libtool.
- Menu harus langsung tampil (DEMO MODE — banner kuning di atas tab).
- Coba: tab Tools (class contoh), ESP (box contoh), Generator (generate
  contoh + Copy), Lua (jalankan script contoh), AI Agent → tombol
  "Install opencode" (download ~270 MB, butuh internet + Wi-Fi).
- Kalau menu tidak tampil / crash: ambil logcat
    adb logcat -s "libTool" "OpencodeInstaller" "Tool" "*:E"
  dan laporkan beserta langkah yang dilakukan.

5. CATATAN PENTING
------------------
- local.properties di mesin ini menunjuk path Windows
  (sdk.dir=C:\Users\Nomo\...) — file itu TIDAK ikut push (.gitignore).
  Workflow Actions membuat ulang local.properties dari $ANDROID_HOME.
- FILE BINER DIGANTI CI (bukan di repo):
  * libfrida-gum.a diunduh workflow dari Frida gum devkit 16.2.1
    (arm64 + arm). Header frida-gum.h ADA di repo. Terverifikasi:
    .a 16.2.1 menyediakan semua simbol yang dipakai kode — hanya 1
    simbol internal "decode" yang tidak ada, dan kode tidak memanggilnya.
    (Header vendor paling dekat dengan 16.1.4: beda 152 baris; 16.2.1
    adalah rilis terdekat yang lebih baru.)
  * Ikon launcher dibuat workflow lewat tools/make_icons.py (Python
    stdlib saja, tanpa dependensi) menjadi PNG di res/mipmap-*.
  * Gradle 8.3 dipasang workflow lewat gradle/actions/setup-gradle;
    ./gradlew tidak dipakai di CI (gradle-wrapper.jar tidak ada di repo).
- APK debug hanya berisi ABI arm64-v8a (lihat app/build.gradle).
  APK release berisi arm64-v8a + armeabi-v7a.
- Tarball opencode TIDAK di-bundle ke APK (270 MB); diunduh on-demand
  dari HP lewat tombol Install di tab AI Agent.
- Hasil generate mod menu mengikuti template LGLTeam Android-Mod-Menu
  (GPL-3.0) — bila didistribusikan, tetap GPL-3.0. Lihat DESIGN.md §7.
- Yang BELUM terverifikasi (butuh HP/game nyata/NDK): lihat DESIGN.md §9
  dan CODE-REVIEW.md.
