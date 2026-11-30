# CODE-REVIEW.md — Libtool 1.0-dev (analisis menyeluruh sebelum push)

Ditulis 30 Nov 2026, atas instruksi user 30 Nov 00:01 WIB:
**analisis dulu semua code sebelum push — TIDAK ADA push ke GitHub yang dilakukan.**
Dokumen ini hasil tinjauan langsung terhadap source (bukan ringkasan notes):
setiap temuan di bawah dicek ke file yang disebut (baris diperiksa saat review;
nomor baris bisa bergeser setelah edit perbaikan).

Cakupan: semua file yang diubah/dibuat pada integrasi ini — `Main.cpp`,
`Tool/ClassesTab.cpp/.h`, `CMakeLists.txt`, `Menu/Theme.*`, `Tool/*` baru
(`PatchPresets`, `Disassembler`, `ModMenuGenerator`, `LuaRunner`, `AiAgent`,
`Esp`, `Chams`, `DemoMode`), Lua 5.4.7 vendored, Java baru
(`SurfaceViewWrapper`, `OpencodeInstaller`, `AiAgentConfig`,
`NativeMethods`/`MainActivity` yang diubah), `AndroidManifest.xml`,
workflow, `DESIGN.md`.

Metode: baca source + syntax check host (`g++ -std=c++20 -fsyntax-only`,
stub JNI/EGL/GLES buatan sendiri di `/tmp/lt-stub2`; `gcc` untuk 32 file C
Lua; `javac -encoding UTF-8` + `android.jar` + stub `androidx.annotation.Keep`),
pemeriksaan keseimbangan kurung (script strip komentar/string),
pelacakan pemanggil tiap API publik baru, dan penelusuran jalur demo vs normal.

Tingkat temuan: **BLOKER** (harus diperbaiki sebelum push / sebelum klaim
fitur selesai) · **PERINGATAN** (risiko nyata / fitur tidak berfungsi
ujung-ke-ujung, perlu tindak lanjut) · **CATATAN** (kualitas/kebersihan,
tidak menghalangi).

## Ringkasan

| Tingkat | Jumlah | Sudah diperbaiki di review ini |
|---|---|---|
| BLOKER | 3 | 3 (B1, B2, B3-jalur APK) |
| PERINGATAN | 10 | 2 sebagian (P3 pre-warm, P7 AGENTS.md) |
| CATATAN | 13 | 3 (C2, C3, C11) |

**Keputusan: boleh push ke GitHub setelah nama repo diputuskan** — tidak ada
BLOKER tersisa yang menghalangi push source. Yang tersisa adalah PERINGATAN
yang butuh HP/game nyata untuk memverifikasi atau butuh tindak lanjut
fitur (terutama P2 API key dan P1 path binary opencode). Build Gradle penuh
belum pernah jalan di mana pun (tidak ada NDK di VM ini) — push pertama
harus dianggap **belum teruji sampai Actions hijau**.

---

## 1. BLOKER (sudah diperbaiki)

### B1 — AndroidManifest.xml tidak punya izin INTERNET → download opencode pasti gagal
`OpencodeInstaller` memakai `HttpURLConnection`; `AiAgent::DiscoverModels`
(custom/local) memakai `curl` via `popen`. Tanpa
`<uses-permission android:name="android.permission.INTERNET" />`, jaringan
ditolak sistem (SecurityException / curl gagal). Manifest awal tidak punya
izin itu sama sekali.
**Perbaikan:** izin `INTERNET` ditambahkan (normal permission, granted
otomatis saat install). Diverifikasi: XML valid.

### B2 — Metode Java yang dipanggil dari native bisa di-strip R8 di build release
`MainActivity.setRenderMode()` dan `restartOverlay()` hanya dipanggil dari
kode native (via `GetStaticMethodID` berdasarkan nama). Release build
memakai `minifyEnabled true` — R8 boleh menghapus/mengubah nama method yang
tidak direferensikan dari kode Java. Akibatnya bridge render mode +
restart overlay mati diam-diam di release (native `GetStaticMethodID`
mengembalikan null; `WithMainActivity` no-op tanpa pesan). `startMain`
sudah punya `@Keep` (preseden yang benar), dua method ini tidak.
**Perbaikan:** `@Keep` ditambahkan ke `setRenderMode`, `restartOverlay`,
dan `installOpencode` (baru). Native method di `NativeMethods` aman karena
aturan ProGuard standar mempertahankan method `native`.

### B3 — Tombol Install/Download tab AI Agent mati total (hanya TODO)
Tombol "Install / Download" di tab AI Agent asli hanya berisi komentar
TODO — ditekan tidak terjadi apa-apa. Lebih dalam: **tidak ada satu pun
pemanggil** `OpencodeInstaller.installAsync()` dan **tidak ada satu pun
pemanggil** `AiAgentConfig` (selain komentar) di seluruh codebase. Artinya
seluruh fitur AI agent tidak bisa diaktivasi dari menu — opencode hanya
bisa dipasang manual via adb (jalur yang tidak terdokumentasi).
**Perbaikan (jalur APK):** dihubungkan ujung-ke-ujung —
`Demo::InstallOpencodeViaJava()` (Main.cpp) → `WithMainActivity` →
`MainActivity.installOpencode()` (@Keep) → `OpencodeInstaller.installAsync`
→ callback → `NativeMethods.setOpencodeInstallStatus(String)` (JNI baru) →
status tampil di tab ("Mengunduh opencode: N MB / M MB", "installed:
\<path\>", "FAILED: …"). Progres di-throttle per 1 MB (callback mentah
datang per buffer baca). Tombol yang sama ditambahkan ke tab AI Agent
**demo** (di sanalah bridge benar-benar hidup) dan ke tab AI asli.
**Sisa (bukan lagi BLOKER untuk push, lihat P1):** di mode inject tombol
menampilkan petunjuk manual, karena bridge tidak ada di proses game.

---

## 2. PERINGATAN

### P1 — Binary opencode hasil unduhan mendarat di folder APK, bukan folder data game
`OpencodeInstaller` memakai `getExternalFilesDir()/opencode` (folder APK
`imgui.il2cpp.tool`), sedangkan native `AiAgent::DefaultOpencodePath()`
adalah `<dataPath game>/opencode/opencode`. Paketnya berbeda (APK vs game),
jadi lokasinya **tidak sama** — asumsi di komentar TODO lama ("keduanya
harus disamakan dulu") tidak bisa dipenuhi dengan menyamakan string path.
Akibat: setelah unduh dari APK, tab AI asli tetap menulis
"opencode: NOT installed" sampai binary disalin manual ke folder data game
(butuh root/adb). Keputusan review: **tidak** disamakan paksa; UI
menuliskan lokasi sebenarnya + petunjuk salin manual (DESIGN.md §4).
Tindak lanjut: jembatan JNI `setOpencodePath` (native membaca path dari
Java) atau native downloader — keduanya butuh desain + uji HP.

### P2 — API key tidak bisa diisi dari mana pun di aplikasi
`AiAgentConfig` (penyimpanan key di SharedPreferences app-private) adalah
helper tanpa UI: tidak ada Activity/dialog pengaturan yang memanggil
`setApiKey()`, dan tidak ada jembatan JNI `getApiKey()` — TODO di Main.cpp
masih terbuka. Overload `DiscoverModels(cfg, apiKey)` /
`RunHeadless(…, apiKey)` ada tapi **tidak pernah dipanggil**.
Akibat: provider custom/local yang butuh auth tidak bisa dipakai;
Discover Models tanpa key hanya jalan bila server tidak butuh auth.
Tindak lanjut: bangun UI pengaturan (Activity/dialog) + JNI getApiKey
in-memory. Di luar cakupan integrasi ini.

### P3 — `RunHeadless` dipanggil dari worker thread dan memanggil `Il2cpp::getDataPath()`
`AiAgent::RunHeadless` (dijalankan dari `std::thread` detached) memanggil
`Il2cpp::getDataPath()`, yang invoke method managed
(`Application.get_persistentDataPath`). Invoke il2cpp dari thread yang
belum ter-attach ke domain berisiko crash. Praktiknya aman karena
`getDataPath()` memakai static local (magic static, thread-safe) dan tab AI
selalu memanggil `LoadConfig` (→ `FileReader` → `getDataPath`) di draw
thread **sebelum** tombol Run bisa ditekan — tapi itu kebetulan urutan,
bukan jaminan.
**Perbaikan (hardening):** Main.cpp kini memanggil `(void)Il2cpp::getDataPath();`
di draw thread tepat sebelum spawn worker, dengan komentar penjelas.
Sisa risiko: tidak ada jalur lain yang pertama kali memanggil
`getDataPath` dari worker (diperiksa — hanya `RunHeadless`).

### P4 — `AiAgent::WriteOpencodeJson` tidak pernah dipanggil (fungsi mati)
Satu-satunya kemunculan di `AiAgent.cpp` adalah definisinya sendiri.
`RunHeadless` (kind Opencode) mengandalkan cwd + flag `--model`/`--dir`,
dan untuk kind Custom/Local ia tidak menjalankan opencode sama sekali
(mengembalikan perintah curl) — jadi tidak ada dampak runtime saat ini.
Tapi niat desainnya (sinkronisasi config menu → `opencode.json`) tidak
terpenuhi; bila suatu saat `opencode run` perlu provider custom, file itu
tidak akan ada. Tindak lanjut: panggil sebelum `opencode run` bila
`cfg.kind != Opencode`, atau hapus fungsinya.

### P5 — `g_Methods.front()/back()` tanpa cek empty di `on_init()` (pre-existing 0.9.8)
`LOGPTR(g_Methods.front()->methodPointer)` / `.back()` setelah sort —
bila game tidak punya satu pun method dengan `methodPointer` di image yang
dipindai, ini UB/crash. Bukan dari integrasi (kode asli 0.9.8), tapi
jalur ini disentuh integrasi (tunggu lib dibatasi 5 detik).
Tindak lanjut: guard `if (!g_Methods.empty())`.

### P6 — Flag `--dir` untuk opencode 2.4.2 belum terverifikasi
`RunHeadless` menjalankan `opencode run --model … --dir <dataPath>`.
Komentar kode + notes-c sudah mengakui `--dir` belum diverifikasi terhadap
binary 2.4.2 live. Bila flag ditolak, Run agent gagal dengan pesan error
dari `RunCapture` (ditampilkan di UI — bagus) — tapi perlu uji HP.

### P7 — `curl` di HP belum terverifikasi (asumsi notes-c)
`DiscoverModels` (custom/local) dan chat custom memanggil `curl` via
`popen`. Bila `curl` tidak ada di HP, Discover Models gagal (error kini
ditampilkan di UI setelah perbaikan review — sebelumnya hanya LOGE).
Tindak lanjut: uji di HP; bila tidak ada, ganti dengan `HttpURLConnection`
via JNI atau client HTTP native.

### P8 — `Esp::GetResolved()` tidak pernah retry bila resolve pertama gagal
`static Resolved r; r.tried = true` di panggilan pertama — bila class
`UnityEngine.Camera` / `WorldToScreenPoint` belum ketemu saat itu (assembly
dimuat malas), ESP diam selamanya sampai aplikasi restart, tanpa pesan.
Tindak lanjut: retry berkala / tombol refresh di `DrawSettings`.

### P9 — `useJava` ⇒ demo selalu (konsekuensi arsitektur, by design)
APK standalone tidak pernah berisi `libil2cpp.so`, jadi `on_init()` di
mode `useJava` **selalu** masuk demo. Akibatnya tab AI/Lua/Generator
"asli" hanya pernah tampil di mode inject — tepat di mode itulah bridge
Java mati (P1, B3). Ini konsisten dengan permintaan user (demo mode), tapi
artinya alur "install opencode dari menu lalu pakai di game" tidak bisa
selesai di dalam satu proses — didokumentasikan di DESIGN.md §4.

### P10 — APK release dari CI unsigned (tidak ada `signingConfig`)
`assembleRelease` tanpa signing menghasilkan APK yang tidak bisa di-install
langsung. Didokumentasikan di workflow (`menu_release_unsigned`) +
README-GITHUB.txt. Bukan bug build — tapi jangan janjikan "APK release
siap install" ke user.

### P11 — `LoadAgentsMd()` fallback in-memory, file tidak ditulis (diperbaiki sebagian)
Bila `AGENTS.md` belum ada di `getDataPath()`, `LoadAgentsMd()` mengembalikan
default **tanpa menulisnya ke disk** — padahal `opencode run` membaca
AGENTS.md dari disk (cwd = dataPath). Run agent pertama akan jalan tanpa
AGENTS.md kecuali user sempat menekan "Save AGENTS.md".
**Perbaikan:** Main.cpp kini memanggil `AiAgent::SaveAgentsMd(agentsBuf)`
di draw thread sebelum spawn worker Run agent, supaya isi editor yang
terlihat di layar itulah yang dibaca opencode.

---

## 3. CATATAN

- **C1 — `Tool/Keyboard.h` / `Tool/Util.h` tidak include `<string>`/`<vector>` sendiri (pre-existing).**
  Gagal di syntax check host (`'string' in namespace 'std' does not name a type`,
  `'vector' … does not name a template type`). Di build NDK lolos via include
  transitif. Bukan dari edit integrasi; **tidak diubah** (di luar cakupan,
  perbaikan satu baris yang aman bila diinginkan).
- **C2 — `LoadConfig` ganda di tab AI (diperbaiki).** `static AiAgent::Config cfg =
  AiAgent::LoadConfig();` diikuti pemuatan ulang kondisional yang sama —
  pemuatan kedua dihapus.
- **C3 — Komentar stale di `MainActivity.setRenderMode` (diperbaiki).**
  "Call this from a JNI bridge once one exists" — bridge kini ada
  (`WithMainActivity`); komentar diperbarui.
- **C4 — API publik `LuaRunner` yang tidak terpakai:** `RunFile`, `Shutdown`,
  `LastError`, `ScriptPath` hanya muncul sebagai definisi (1 kemunculan).
  Bukan bug — API library-style; dicatat supaya tidak dikira fitur hilang.
- **C5 — `MainActivity` pakai API deprecated** `getDefaultDisplay()` (baris
  ~180). Warning saja pada compileSdk 30; ganti `getDisplay()` bila
  menaikkan target SDK.
- **C6 — FIXME/TODO pre-existing:** `Main.cpp` "FIXME: DRY" (link), 
...[truncated 10906 chars]