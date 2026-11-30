# Libtool 1.0-dev — DESIGN.md

Dokumen arsitektur dan keputusan integrasi. Bahasa Indonesia.
Basis: Libtool 0.9.8 (salinan bersih) + modul baru dari 4 agent, diintegrasikan
30 November 2026. **Belum ada push ke GitHub** (nama repo belum diputuskan user).
Lihat juga `CODE-REVIEW.md` (analisis menyeluruh + temuan per file).

---

## 1. Ringkasan arsitektur

Libtool adalah mod menu ImGui + IL2CPP untuk game Unity Android (ARM64/ARM32).
Satu native library `libTool.so` digambar di atas game, plus satu APK pendamping
(`imgui.il2cpp.tool.MainActivity`) yang bisa menampilkan menu yang sama sebagai
overlay di aplikasinya sendiri.

```
Proses game (inject)                    Proses APK sendiri (useJava)
─────────────────────                   ─────────────────────────────
libil2cpp.so ADA                        libil2cpp.so TIDAK ADA
  → on_init(): Init IL2CPP,               → on_init(): langsung DEMO MODE
    hook input, Tool::Init,                 (menu tampil, data contoh)
    kumpulkan g_Methods
  → tab Tools/Dumper/ESP/dll             → tab demo (Demo::*)
    memakai data game sungguhan         → JNI bridge ke MainActivity
  → JNI bridge MATI (tidak ada             AKTIF (render mode, restart
    Activity Java di proses ini)            overlay, install opencode)
```

### Alur hidup

1. `JNI_OnLoad`: simpan `JavaVM*`. Bila class `NativeMethods` ditemukan,
   `useJava = true` (lib dimuat APK sendiri).
2. `lib_main` (constructor): buat thread `hack_thread` → `initModMenu(draw_thread, on_init[, useJava])`.
3. `on_init()`:
   - `useJava`: cek `libil2cpp.so` sekali, langsung.
   - inject: tunggu `libil2cpp.so` **maksimal ~5 detik** (dulu: selamanya).
   - Tidak ketemu → `Demo::SetDemoMode(true)`, return lebih awal. **Tidak ada**
     panggilan `Il2cpp::*` / `Tool::Init` / `Keyboard::Init` / `ConfigInit` /
     `Unity::HookInput` di jalur ini (semua butuh game — lihat §5).
   - Ketemu → jalur normal 0.9.8 seperti semula (Init, hook, kumpulkan
     `g_Methods`, baca `tool_conf.json`).
4. `draw_thread()`: gambar window ImGui + tab bar + overlay ESP tiap frame.
   Cabang demo di tiap tab (`if (Demo::IsDemoMode()) … else …`).

### Peta file

| Area | File |
|---|---|
| Entry + tab bar + Settings | `app/src/main/jni/Main.cpp` |
| Tema | `Menu/Theme.h/.cpp` (baru, Agent A) |
| Render EGL/SurfaceView | `Menu/ImGui.h/.cpp`, `MainActivity.java`, `GlViewWrapper.java`, `SurfaceViewWrapper.java` (baru, Agent A) |
| Split layout + favorit | `Tool/ClassesTab.h/.cpp` (edit, Agent A) |
| Patch presets + auto-detect | `Tool/PatchPresets.h/.cpp` (baru, Agent B) |
| Disassembler (Capstone via Frida) | `Tool/Disassembler.h/.cpp` (baru, Agent B) |
| Generator main.cpp | `Tool/ModMenuGenerator.h/.cpp` (baru, Agent B) |
| Patcher (+ `assemble()`) | `Tool/Patcher.h/.cpp` (edit, Agent B) |
| Lua 5.4.7 (vendored) | `app/src/main/jni/lua/src/*.c` (32 file), `Tool/LuaRunner.h/.cpp` (baru, Agent C) |
| AI agent (opencode) | `Tool/AiAgent.h/.cpp` (baru, Agent C), `OpencodeInstaller.java`, `AiAgentConfig.java` (baru, Agent C), `app/src/main/assets/AGENTS.md` |
| ESP + Chams | `Tool/Esp.h/.cpp`, `Tool/Chams.h/.cpp`, `Tool/esp_template.txt` (baru, Agent D) |
| Mode demo/preview | `Tool/DemoMode.h/.cpp` (baru, koordinator) |
| Build | `app/src/main/jni/CMakeLists.txt`, `app/build.gradle`, `.github/workflows/android.yml` |

---

## 2. Fitur baru per modul

### 2.1 Tema + split layout + mode render (Agent A)

- `Menu/Theme.h/.cpp`: 3 preset tema (`Preset::Count == 3`, nama di
  `Theme::kPresetNames`), `Theme::Apply(style, preset)` +
  `ApplyTouchSizing()`. Dipilih di tab Settings, disimpan di `tool_conf.json`
  (`themePreset`), diterapkan tiap frame bila `doChangeTheme`.
- `Tool/ClassesTab`: split layout (daftar class | detail) + favorit, toggle
  checkbox "Split layout" di Settings. **Di demo checkbox di-disable**
  (`Tool::GetFirstTab()` butuh `Tool::Init` yang tidak jalan tanpa game).
- Render mode (Settings → combo): 0 = EGL Hook, 1 = Overlay GLSurfaceView
  (default di APK), 2 = SurfaceView EGL (`SurfaceViewWrapper`, thread EGL
  sendiri). Disimpan di `tool_conf.json` (`renderMode`) **dan** di-mirror ke
  Java `SharedPreferences` (`libtool_prefs` / `libtool_render_mode`) supaya
  `MainActivity.startMenu()` membacanya saat overlay restart.
- **Jembatan JNI native→Java** (`Main.cpp`): `g_javaVm` disimpan di
  `JNI_OnLoad`; `MainActivity` mendaftarkan dirinya lewat
  `NativeMethods.setActivityContext(this)` (dipanggil di `onCreate`, di dalam
  `try/catch`); `WithMainActivity(method, sig, invoke)` attach/detach thread
  bila perlu. `PushRenderModeToJava()` → `MainActivity.setRenderMode(ctx, mode)`,
  `RestartOverlayViaJava()` → `MainActivity.restartOverlay(ctx)`.
  **Bridge ini hanya hidup bila lib jalan di proses APK sendiri**
  (`useJava`); di mode inject ke game tidak ada Activity Java yang terdaftar
  dan semua pemanggilan menjadi no-op — perilaku lama dipertahankan.
  Metode Java yang hanya dipanggil dari native diberi `@Keep` supaya R8
  (release, `minifyEnabled true`) tidak menghapus/mengubah namanya.

### 2.2 Generator mod menu + patch auto-detect + opcode (Agent B)

- `Tool/PatchPresets.h/.cpp`: preset patch berdasarkan nama method
  (`Detect()` memberi skor + alasan): ReturnTrue/False, ReturnInt,
  ReturnFloat, ReturnStringEmpty, Nop/RetOnly.
- `Tool/ClassesTab.cpp` — tab **Opcode** (ke-4 di MethodViewer, setelah
  Caller/Patcher/Tracer): `Disassembler::Disassemble(methodPointer)` +
  `Format()`; bila Capstone tidak tersedia, tampilkan hex dump. Tombol Copy.
- `Tool/ClassesTab.cpp` — panel **Auto-Detect** di `PatcherView()`: tombol
  preset hasil `Detect()` + tombol **Add to Mod Menu** per preset.
  **Adaptasi keamanan (penyimpangan dari snippet notes-b, disengaja):**
  preset hanya di-apply bila kind cocok dengan keluarga return type
  (bool/int/float/string/void); int↔float dikonversi (`movInt32`/`movFloat`);
  Nop/RetOnly hanya untuk method void; bila tidak cocok tombol Apply diam
  (tidak menulis patch yang salah tipe). Perilaku notes-b dipertahankan:
  tombol Apply tidak berbuat apa-apa bila method sudah di-patch
  (`o.bytes` tidak kosong).
- `Tool/ModMenuGenerator.h/.cpp`: kumpulkan fitur dari "Add to Mod Menu",
  hitung offset relatif terhadap base `libil2cpp.so` lewat `dladdr()`
  (fallback: alamat absolut bila `dladdr` gagal). Tab **Generator**:
  nama proyek + daftar fitur + "Generate main.cpp + patches.json" +
  "Clear features". `SaveGenerated()` menulis
  `ModMenu_<Proyek>_main.cpp` + `ModMenu_<Proyek>_patches.json` ke
  `getDataPath()` (folder data game) dan menampilkan path hasil.
  Hasil generate mengikuti template repo LGLTeam Android-Mod-Menu
  (lihat §7 lisensi).
- `Tool/Patcher.h/.cpp`: tambah `assemble()` (rakit byte patch **tanpa**
  menulis ke target; dipakai generator — patch bytes dari `assemble()`
  tanpa apply) dan perbaikan `movInt64`/`movUInt64` 64-bit (arm64: 4 chunk
  `movz`/`movk`; arm32: pasangan r0/r1).
- `Tool/Disassembler.h/.cpp`: Capstone lewat `frida-gum.h`, hanya di bawah
  `#ifdef USE_FRIDA` (build tanpa Frida tetap jalan — diperiksa lolos
  syntax check dengan dan tanpa `USE_FRIDA`).

### 2.3 Lua + AI agent (Agent C)

- Lua 5.4.7 di-vendor ke `app/src/main/jni/lua/src/` (32 file `.c`;
  `lua.c`/`luac.c` dibuang; SHA-256 tarball `9fbf5e28…`).
  `CMakeLists.txt` menambah `add_compile_definitions(LUA_USE_POSIX)`.
- `Tool/LuaRunner.h/.cpp`: `lua_State` sendiri, binding `tool.*`
  (`tool.log`, `tool.call`, `tool.patchReturnTrue`, `tool.restorePatch`, …).
  Tab **Lua**: editor script + Run + output log; script disimpan
  (`SaveScript`/`LoadScript`) di `getDataPath()`.
- `Tool/AiAgent.h/.cpp`: config `ai_agent.json` di `getDataPath()`
  (kind/baseUrl/model/opencodePath/localBinaryPath — **tanpa apiKey**,
  lihat keamanan di bawah). Tab **AI Agent**: status opencode, tombol
  Install/Download, combo Provider (opencode / Custom OpenAI-compatible /
  Local server), Base URL, Discover Models → combo Model, editor AGENTS.md
  (baca/tulis `getDataPath()/AGENTS.md`, default dari
  `AiAgent::DefaultAgentsMd()`), "Run agent" headless di background thread
  (`std::thread` + `std::atomic` + `std::mutex`, hasil tampil frame berikut —
  menu tidak freeze).
- `OpencodeInstaller.java`: download on-demand tarball opencode 2.4.2
  (`cli-linux-arm64-2.4.2.tgz`, ~270 MB unpacked), verifikasi SHA-512,
  extract tar sendiri (parser 512-byte, tanpa dependensi baru).
  **Tarball TIDAK di-bundle ke APK** (terlalu besar).
- `AiAgentConfig.java`: penyimpanan setting Java — API key **hanya** di
  SharedPreferences app-private (`libtool_ai` / `libtool_ai_api_key`),
  tidak pernah ditulis ke file config JSON, tidak pernah di-log, dan hanya
  diteruskan in-memory ke overload `DiscoverModels(cfg, apiKey)` /
  `RunHeadless(…, apiKey)`.
- `app/src/main/assets/AGENTS.md`: file AGENTS.md bawaan (dibaca opencode
  otomatis saat run di working directory = `getDataPath()`).
- **Jembatan installer (ditambahkan koordinator, 30 Nov):** tombol
  Install/Download kini benar-benar jalan — lihat §4. Sebelumnya tombol itu
  hanya berisi komentar TODO (temuan CODE-REVIEW).

### 2.4 ESP + Chams (Agent D)

- `Tool/Esp.h/.cpp`: `Esp::Config` (box, skeleton estimasi, health bar,
  snap lines, nama, jarak, FOV, warna, `targetClass`, nama method HP),
  `Esp::Collect()` (kamera `get_current` → fallback `get_main`,
  `WorldToScreenPoint` overload 1-param, baca HP generik per return type),
  `Esp::Draw(entities)`, `Esp::DrawSettings()` (tab ESP + panel Chams).
  Jarak memakai **jarak dunia** (meter), bukan screen-space.
  Skeleton adalah **estimasi dari kotak** (`DrawEstimatedSkeleton`) —
  dinamai jujur begitu karena game Unity pada umumnya tidak mengekspos
  tulang lewat API generik.
- `Tool/Chams.h/.cpp`: shader chams install/uninstall + mode + warna
  in-wall/visible; dipakai dari `Esp::DrawSettings()`.
  (Referensi `Chams.h` di ESP PROJECT adalah dead code dan tidak dipakai.)
- Overlay ESP digambar tiap frame di `draw_thread()` **setelah `EndTabBar()`**
  dan **sebelum `ImGui::End()`** penutup window utama; `Collect()` aman
  mengembalikan vector kosong bila ESP mati / kamera belum ada.
- Tab **ESP** berada setelah Dumper (urutan tab: Tools, Tracer*, Dumper, ESP,
  Generator, Lua, AI Agent, Settings — *Tracer hanya muncul bila
  `hookerMap` tidak kosong).

### 2.5 Mode demo / preview (tambahan user 29 Nov 23:53 WIB)

Tujuan: user bisa install APK saja dan **melihat menu dulu tanpa patch ke
game**. Sebelumnya tidak bisa: `on_init()` menunggu `libil2cpp.so` selamanya.

- `Tool/DemoMode.h/.cpp` (baru, 100% mandiri): **TIDAK** memanggil
  `Il2cpp::*`, **TIDAK** memakai `Util::FileWriter/FileReader`,
  **TIDAK** memakai `Tool::*` / `Esp::*` / `ModMenuGenerator::*`,
  **TIDAK** memakai `Keyboard::Open`. Satu-satunya pengecualian:
  `AiAgent::DefaultAgentsMd()` (string literal murni) dan jembatan JNI
  installer (`InstallOpencodeViaJava`, diimplementasi di `Main.cpp` —
  bukan Il2cpp, aman di proses APK; no-op bila tidak ada Activity).
- `on_init()`: `useJava` → cek sekali, langsung demo bila tidak ada lib.
  Inject → tunggu maks ~5 detik, lalu demo bila tidak ketemu.
  Demo return lebih awal, melewati `Il2cpp::Init`, `EnsureAttached`,
  `Keyboard::Init`, `ConfigInit`, `Unity::HookInput`, `Tool::Init`,
  pembangunan `g_Methods`. Tema + skala default tetap diterapkan
  (flag `doChangeTheme`/`doChangeScale`, in-memory saja).
- `draw_thread()` di demo: banner kuning
  `"DEMO MODE — data contoh, bukan game (patch/call dinonaktifkan)"` di atas
  tab bar; tab Tools → `Demo::DrawTools()` (3 class contoh:
  `Demo.GameManager`, `Demo.Player`, `Demo.StoreManager` — method
  `GetHealth`, `PurchaseById`, `AddCoins`, `TakeDamage`, `IsPremium`,
  `GetName`, `GetPrice` — dengan tab Caller/Patcher/Opcode simulasi;
  opcode menampilkan byte contoh ARM64 `mov w0,#1; ret`); Dumper →
  pesan "butuh game sungguhan"; ESP → `Demo::DrawEspSettings()` +
  `Demo::DrawEspOverlay()` (2 entity contoh melayang: box + skeleton
  estimasi + health bar + nama + jarak + snap lines + FOV); Generator →
  `Demo::DrawGeneratorTab()` (fitur contoh + generate teks main.cpp contoh
  gaya LGLTeam + Copy, **tanpa tulis file**); Lua → `Demo::DrawLuaTab()`
  (`lua_State` sendiri, hanya binding `tool.log`, script di memori);
  AI Agent → `Demo::DrawAiTab()` (model contoh, AGENTS.md dari
  `DefaultAgentsMd()` di memori, Run agent tidak dijalankan — **tombol
  Install opencode di tab demo ASLI**, lihat §4).
- **Patch/Call di demo TIDAK PERNAH menyentuh memori game**: tombol
  Call/Patch hanya menampilkan pesan "Demo mode: tidak ada game".
  Jangan pura-pura berhasil — itu aturan modul ini.
- Guard di Settings (demo): `ConfigSet` scale/theme/renderMode dilewati
  (perubahan hanya di memori); checkbox split layout di-disable;
  `PushRenderModeToJava`/`RestartOverlayViaJava` tetap jalan (hanya JNI,
  aman); Info tampilkan "(demo — no game)" tanpa panggil
  `Il2cpp::getPackageName/getUnityVersion/getGameVersion`; 3 tombol link
  disembunyikan (memanggil `Il2cpp::FindClass`).
- `Keyboard::Update()` tetap jalan di demo — aman (`openedKeyboard` null →
  no-op).

---

## 3. Keputusan integrasi + konflik yang diselesaikan

1. **Urutan tab**: ESP / Generator / Lua / AI Agent diletakkan setelah
   Dumper, sebelum Settings (sesuai notes-d untuk posisi overlay ESP).
   Tab lama (Tools/Tracer/Dumper/Settings) tidak diubah perilakunya.
2. **Jembatan renderMode**: notes-a hanya menyediakan `MainActivity.setRenderMode()`
   sebagai target tanpa JNI. Koordinator menambahkan `WithMainActivity` +
   `PushRenderModeToJava` + `RestartOverlayViaJava` + simpan `g_javaVm` di
   `JNI_OnLoad` + `NativeMethods.setActivityContext`. Komentar lama di
   `MainActivity.setRenderMode` ("Call this from a JNI bridge once one
   exists") sudah diperbarui — bridge kini ada.
3. **Auto-Detect**: lihat §2.2 — filter kecocokan return type ditambahkan
   (penyimpangan dari snippet notes-b yang didokumentasikan di kode).
4. **AI tab "Run agent"**: snippet notes-c meninggalkan komentar TODO;
   koordinator mengimplementasikan eksekusi nyata di background
   `std::thread` (atomic + mutex), bukan sekadar komentar.
5. **AI tab "Install"**: semula TODO kosong; kini dihubungkan ke
   `MainActivity.installOpencode()` via bridge (lihat §4). Di mode inject
   tombol menampilkan petunjuk manual, bukan diam.
6. **Discover Models**: error semula hanya `LOGE` (tidak terlihat user);
   kini ditampilkan sebagai teks di tab (`aiDiscoverError`).
7. **LoadConfig ganda**: `static AiAgent::Config cfg = AiAgent::LoadConfig();`
   diikuti pemuatan ulang kondisional yang sama — pemuatan kedua dihapus.
8. **Pola else-wrap demo**: cabang demo memakai `if demo … else { …isi asli… }`
   dengan indentasi lama dipertahankan di blok else (diff lebih kecil,
   risiko salah pindah kurung lebih rendah). Keseimbangan kurung diperiksa
   dengan script (strip komentar/string) — semua file seimbang.
9. **`Main.cpp:101` `DeleteLocalRef(cls)`**: error syntax check host
   (`jclass` tidak bisa dikonversi ke `jobject`) adalah **artefak stub**
   (stub mendefinisikan keduanya sebagai pointer struct berbeda; di `jni.h`
   NDK asli `jclass` adalah alias `jobject`). Diperbaiki dengan cast
   `(jobject)cls` — no-op di NDK asli, memperbaiki check host.
10. **Stub syntax check**: dilengkapi `GLchar`, `glGetFloatv`,
    `GL_BLEND_COLOR` (ada di NDK asli), `jstring` + `GetStringUTFChars` /
    `ReleaseStringUTFChars`. `Menu/ImGui.cpp` butuh `-I Dobby/include`;
    `Tool/Disassembler.cpp` butuh `-I Frida/<ABI>` (sesuai CMakeLists).
11. **`app/build.gradle` tidak diubah**: assets + file Java baru tidak butuh
    perubahan Gradle. Dependensi `androidx.annotation:annotation:1.7.1`
    sudah ada (untuk `@Keep`).
12. **Komentar `setRenderMode` & path installer**: path Java
    (`getExternalFilesDir()/opencode`) vs native
    (`<dataPath>/opencode/opencode`) **tidak** disamakan paksa — keduanya
    didokumentasikan sebagai lokasi berbeda (lihat §4); native tidak
    meng-hardcode path Java.

---

## 4. Instalasi opencode — cara kerja + batasan

Alur yang kini berfungsi (diuji syntax, **belum** diuji di HP):

```
Tab AI Agent (demo ATAU asli) → [Install / Download]
  → Demo::InstallOpencodeViaJava()           (Main.cpp)
  → WithMainActivity("installOpencode", "(Landroid/content/Context;)V")
  → MainActivity.installOpencode(ctx)        (Java, @Keep)
  → OpencodeInstaller.installAsync(ctx, cb)  (background thread)
      download tarball → verifikasi SHA-512 → extract → chmod +x
  → callback (main thread) → NativeMethods.setOpencodeInstallStatus(...)
  → Main.cpp simpan status (mutex) → tab menampilkan:
      "Mengunduh opencode: N MB / M MB" / "installed: <path>" / "FAILED: …"
  → path juga dicatat di SharedPreferences libtool_ai (AiAgentConfig),
    untuk jembatan JNI berikutnya (native belum membacanya — lihat
    CODE-REVIEW.md).
```

Batasan (jujur, jangan dilewati):

- Bridge JNI **hanya ada di proses APK sendiri** (`useJava`). Di mode
  inject ke game, `InstallOpencodeViaJava()` mengembalikan `false` dan
  tombol menampilkan petunjuk manual.
- Binary hasil unduhan mendarat di **folder aplikasi**
  (`getExternalFilesDir()/opencode/opencode`), **bukan** folder data game.
  Status "opencode: installed" di tab asli memeriksa
  `EffectiveOpencodePath()` — yang membaca path hasil instalasi dari Java
  (SharedPreferences, bridge B2) — jadi setelah unduh dari APK, tab asli
  langsung menulis "installed" tanpa perlu salin manual. Salin manual ke
  folder data game HANYA diperlukan untuk **menjalankan** agent di mode
  inject (proses game tidak bisa melihat folder aplikasi APK; lihat UI).
- Download butuh izin `INTERNET` — sudah ditambahkan ke
  `AndroidManifest.xml` (temuan CODE-REVIEW: sebelumnya tidak ada!).
- Tarball ~270 MB unpacked; unduhan memakai kuota/Wi‑Fi pengguna.
- API key provider custom diisi lewat dialog "Add a custom provider" di
  tab AI Agent (disimpan di SharedPreferences, bukan di file).

---

## 5. Yang TIDAK BOLEH jalan di demo (alasan crash)

Semua `il2cpp_*` adalah function pointer null sampai `Il2cpp::Init()`
(`il2cpp_api_init`) jalan. Memanggil `Il2cpp::*` tanpa game = crash.
`Util::FileWriter/FileReader` memanggil `Il2cpp::getDataPath()` di
constructor (static local) — membangun salah satunya di demo = crash juga.
Maka di demo TIDAK BOLEH jalan: `Il2cpp::Init/FindClass/GetImages/
getDataPath/getPackageName/getUnityVersion/getGameVersion/…`,
`Keyboard::Init`, `Tool::Init/Draw/Dumper/ConfigSave`, `Esp::*`
(`GetConfig`→`LoadConfig`→`getDataPath`), `AiAgent::LoadConfig/
SaveConfig/RunHeadless` (pakai `getDataPath`), `LuaRunner::Init`
(`LoadScript`→`getDataPath`), `ModMenuGenerator::GenerateMainCpp/
SaveGenerated` (pakai `getPackageName`/`getDataPath`), `ConfigInit/
ConfigGet/ConfigSet` (FileWriter/FileReader→`getDataPath`).
Yang aman di demo: `Keyboard::Update()` (`openedKeyboard` null → no-op),
`AiAgent::DefaultAgentsMd()` (string literal murni), `Tool::CalculateSomething()`
(hanya matematika ImGui), `Theme::Apply`, dan semua `Demo::*`.

Jalur normal (di dalam game) **tidak berubah** oleh demo: `on_init()` hanya
menambah batas tunggu ~5 detik + early return; `draw_thread()` hanya
menambah cabang `if (Demo::IsDemoMode())` per tab; tidak ada logika game
yang diubah.

---

## 6. Cara build

### Android Studio (disarankan untuk pertama kali)

1. Buka folder `Libtool/` di Android Studio.
2. `local.properties` di mesin ini menunjuk path Windows
   (`sdk.dir=C:\Users\Nomo\…`) — **jangan commit file itu**
   (sudah ada di `.gitignore`); Android Studio akan meminta lokasi SDK
   dan menuliskannya ulang.
3. Jalankan `assembleDebug` (atau tombol Run). APK debug: installable
   langsung (sudah di-sign debug).
4. `assembleRelease` menghasilkan APK **unsigned** (tidak ada
   `signingConfig` di `app/build.gradle`) — perlu di-sign manual sebelum
   install.

### GitHub Actions (`.github/workflows/android.yml`)

- `ubuntu-latest`, JDK 17 (Temurin), Android SDK + NDK `25.2.9519653`
  + CMake `3.22.1` (sesuai `app/build.gradle` + AGP 8.0.0 / Gradle 8.3).
- Workflow **menimpa/membuat** `local.properties` dari `$ANDROID_HOME`
  sebelum build.
- `./gradlew assembleDebug assembleRelease`; APK di-upload sebagai artifact
  (`menu_debug.apk` installable, `menu_release.apk` unsigned).
- Lihat `README-GITHUB.txt` untuk perintah push + cara ambil APK.

### Tanpa NDK (keadaan VM ini)

VM ini **tidak punya NDK** (SDK hanya berisi `android.jar`, `build-tools`,
`cmdline-tools`; JDK 17 ada). Build Gradle penuh **tidak** dijalankan di
sini. Yang dijalankan: syntax check host (lihat §8).

---

## 7. Lisensi — hasil generate turunan template LGLTeam

- Repo referensi: `https://github.com/LGLTeam/Android-Mod-Menu` (public,
  **GPL-3.0**, commit `bdc5184`, 342 stars; `main.cpp` yang benar ada di
  `app/src/main/jni/Main.cpp`). Pola template: floating Java menu → JNI →
  `hack_thread` → KittyMemory/Dobby/xDL.
- Hasil generate `ModMenuGenerator` mengikuti template itu, jadi **hasil
  generate yang didistribusikan harus tetap GPL-3.0** (lisensi menular ke
  karya turunan). Teks ini juga ditulis di tab Generator.
- Libtool 0.9.8 sendiri: lihat `LICENSE` di root proyek.

---

## 8. Verifikasi yang sudah dijalankan (host, bukan build penuh)

Syntax check host — `g++ 13.3 -std=c++20 -fsyntax-only -fpermissive -w
-DUSE_FRIDA -DLUA_USE_POSIX -D__aarch64__`, stub minimal di `/tmp/lt-stub2`
(buatan sendiri, **tidak** ada di repo), include path lengkap
(`json/include`, `Dobby/include`, `Frida/<ABI>`, `Frida/gumpp`, …):

| File | Hasil |
|---|---|
| `Main.cpp` | LOLOS (setelah cast `(jobject)cls`, lihat §3.9) |
| `Menu/ImGui.cpp` | LOLOS (dengan `-I Dobby/include`) |
| `Menu/Theme.cpp`, `Tool/PatchPresets.cpp`, `Tool/Disassembler.cpp` (dengan & tanpa `USE_FRIDA`), `Tool/ModMenuGenerator.cpp`, `Tool/LuaRunner.cpp`, `Tool/AiAgent.cpp`, `Tool/Esp.cpp`, `Tool/Chams.cpp`, `Tool/DemoMode.cpp`, `Tool/Patcher.cpp` (arm64 & arm32), `Tool/ClassesTab.cpp`, `Tool/Tool.cpp`, `Tool/Unity.cpp` | LOLOS |
| 32 file `.c` Lua (`gcc -std=c11 -fsyntax-only -DLUA_USE_POSIX`) | LOLOS semua |
| Java (`javac -encoding UTF-8` + `android.jar` + stub `androidx.annotation.Keep`) | LOLOS semua 6 file (peringatan deprecation di `MainActivity` saja — pre-existing) |
| `Tool/Keyboard.cpp`, `Tool/Util.cpp` | GAGAL di check host — **pre-existing**: header mereka tidak include `<string>`/`<vector>` sendiri; di build NDK lolos via include transitif. Bukan dari edit integrasi. Lihat CODE-REVIEW.md. |

Konsistensi: CMakeLists memuat 9 file baru + 32 file `.c` Lua (cocok
32/32 dengan isi disk) + `LUA_USE_POSIX`; kurung semua file baru/edit
seimbang (script strip komentar/string); tidak ada simbol ganda
(`Esp` vs `Tool::GameObjects` terpisah); semua `#include` yang dipakai
ada di disk.

## 9. Yang BELUM terverifikasi (butuh HP / game nyata / NDK)

- Build Gradle penuh (`assembleDebug`) — butuh NDK; belum dijalankan.
- Menu tampil di HP (standalone demo + inject ke game Unity nyata).
- Render mode SurfaceView EGL di HP; restart overlay setelah ganti mode.
- Download opencode di HP (jaringan, SHA-512, extract, chmod +x).
- `opencode run --model … --dir …` (flag `--dir` untuk 2.4.2 belum
  terverifikasi terhadap binary live) dan `opencode models`.
- `curl` di HP untuk Discover Models custom/local (asumsi notes-c).
- ESP/Chams di game nyata (kamera, `WorldToScreenPoint`, baca HP).
- Patch auto-detect + opcode di method game nyata (arm64 & arm32).
- Lua `tool.call` / `tool.patchReturnTrue` di game nyata.
- Generator: hasil `main.cpp` di-build di dalam copy template LGLTeam.
- Semua TODO/PERINGATAN di `CODE-REVIEW.md`.

## 10. File yang diubah / dibuat koordinator (integrasi)

Diubah: `app/src/main/jni/Main.cpp`, `app/src/main/jni/Tool/ClassesTab.cpp`,
`app/src/main/jni/CMakeLists.txt`, `app/src/main/AndroidManifest.xml`
(izin INTERNET), `app/src/main/java/imgui/il2cpp/tool/MainActivity.java`
(`@Keep` + `installOpencode`), `app/src/main/java/imgui/il2cpp/tool/NativeMethods.java`
(`setOpencodeInstallStatus`).
Dibuat: `app/src/main/jni/Tool/DemoMode.h/.cpp`,
`.github/workflows/android.yml`, `DESIGN.md` (file ini),
`CODE-REVIEW.md`, `README-GITHUB.txt`.
Tidak diubah: file modul agent (kecuali yang disebut di atas) dan
`local.properties` (tetap menunjuk path Windows di disk kerja — jangan push).

## Addendum 30 Nov 2026 — file biner & cara push (di luar integrasi awal)
- Push ke GitHub dilakukan lewat snapshot connector (hanya file teks UTF-8,
  maks. 16 MB per batch, tanpa mode file/symlink). Total teks proyek 23,2 MB
  / 827 file → 2 batch.
- File biner TIDAK ada di repo dan diganti saat CI build:
  * `libfrida-gum.a` (arm64-v8a 73 MB + armeabi-v7a 44 MB) → workflow
    mengunduh frida-gum-devkit **16.2.1** (arm64 + arm) dan menyalin hanya
    `.a`-nya. Header `frida-gum.h` vendor ADA di repo.
  * Bukti kecocokan (dicek 30 Nov 00:33 WIB): header vendor paling dekat
    dengan devkit 16.1.4 (beda 152 baris; 16.2.1 beda 1240, 16.3.0 beda
    1321) tapi berisi API yang baru ada di 16.2 (GumDependencyDetails);
    set simbol terdefinisi: vendor 22.013 vs 16.2.1 22.348 — hanya 1 simbol
    vendor ("decode", helper internal Capstone) yang tidak ada di 16.2.1,
    dan kode Libtool tidak memanggilnya (grep `decode(` kosong di luar
    vendor). Semua simbol yang dipakai kode (`cs_*`, `gum_*` via gumpp)
    ada di 16.2.1. Jadi 16.2.1 adalah pengganti yang aman.
  * Ikon launcher `.webp` → dibuat workflow lewat `tools/make_icons.py`
    (Python stdlib, PNG 48/72/96/144/192, desain graphite + emerald "L").
  * `gradle-wrapper.jar` → workflow memakai `gradle/actions/setup-gradle`
    (Gradle 8.3); `./gradlew` tidak dipakai di CI.
- `local.properties` (path Windows) tetap tidak ikut push.
