# Libtool 1.0-dev — Diagnosis UI & Rancangan Ulang Menu

Status: **diagnosis + rancangan, BELUM rebuild**. Dokumen ini dibuat 30 Nov 2026
setelah user menginstall APK `menu_debug` (CI run #5, commit `34488d85`) dan
melaporkan: (1) menu tampil tapi **tidak bisa dipencet sama sekali**,
(2) UI **dinilai jelek banget** dibanding referensi **GameTool 3.5**
(jendela lebar, tab atas, split layout Tools, tema gelap-ungu).
Mockup preview: `redesign-preview.html` (di folder ini).
**Mockup v2 (30 Nov 11:20 WIB):** perubahan user — Settings dirapikan,
AI Agent file picker + Thinking, Lua run-script + generate dari patch,
Generator auto-flow tanpa checkbox, ESP rainbow, Options Tools (§9).
Struktur LGLTeam dibaca ulang dari repo asli (§8).

---

## 1. DIAGNOSIS — kenapa tidak bisa dipencet

Bukan satu bug, tapi **tiga lapisan yang semuanya putus di mode demo/APK**.
Diperbaiki ketiganya, baru sentuhan jalan. (Mode inject di game TIDAK kena:
di sana input memang lewat jalur lain yang sudah bekerja.)

### Lapisan A — jendela overlay menolak sentuhan (penyebab utama)
`app/src/main/java/imgui/il2cpp/tool/MainActivity.java`, `startMenu()`:
window `LayoutParams` memakai
`FLAG_NOT_TOUCHABLE | FLAG_NOT_FOCUSABLE`.
WindowManager tidak pernah mengirim `MotionEvent` ke view — sentuhan jatuh
ke Activity kosong di bawahnya dan hilang. Flag ini benar untuk mode inject
(game yang menerima sentuhan; input di-hook di level libinput), tapi di APK
sendiri tidak ada game: tidak ada yang menerima sentuhan itu.

### Lapisan B — tidak ada jembatan sentuh Java → native
`GlViewWrapper.java` dan `SurfaceViewWrapper.java` **tidak meng-override
`onTouchEvent()`**. `NativeMethods.java` hanya punya
`onDrawFrame / onSurfaceChanged / onSurfaceCreate / setActivityContext /
setOpencodeInstallStatus` — tidak ada method sentuh. Jadi kalaupun flag di
lapisan A dicabut, tetap tidak ada kode yang meneruskan `MotionEvent` ke ImGui.

### Lapisan C — hook input native tidak pernah dipasang di mode JNI
`app/src/main/jni/Menu/ImGui.cpp`: satu-satunya pemanggil
`ImGui_ImplAndroid_HandleInputEvent` adalah `myInput`, hook Dobby ke
`InputConsumer::initializeMotionEvent` di `libinput.so`. Hook itu dipasang di
dalam `if (!isJni)` **dan** `#ifdef LIB_INPUT`. Di APK, `JNI_OnLoad`
(`Main.cpp`) set `useJava = true` → `initModMenu(..., isJni=true)` → blok
dilewati. Tambahan: `LIB_INPUT` hanya di-define untuk target `Tool_fix_input`
(Release saja, `CMakeLists.txt:205-206`); APK debug (`menu_debug`) membangun
target `Tool` tanpa `LIB_INPUT` — hook itu bahkan tidak terkompilasi.
`ImGui_ImplAndroid_NewFrame()` sendiri hanya update ukuran/waktu, tidak
membaca sentuhan.

**Bonus:** `FLAG_NOT_FOCUSABLE` juga memblokir keyboard — kolom `InputText`
(editor Lua, Base URL AI) tidak akan pernah bisa menerima keyboard walau
sentuh diperbaiki.

### Perbaikan yang dibutuhkan (saat rebuild)
1. `MainActivity.startMenu()`: cabut `FLAG_NOT_TOUCHABLE | FLAG_NOT_FOCUSABLE`
   untuk jendela APK sendiri (jendela ini memang activity biasa; flag itu
   hanya relevan untuk overlay inject). Pertahankan `FLAG_LAYOUT_NO_LIMITS`.
2. Tambah `onTouchEvent()` di `GlViewWrapper` (dan `SurfaceViewWrapper`)
   → `NativeMethods.onTouchEvent(action, x, y)` (baru) → JNI di `Main.cpp`
   → `io.AddMousePosEvent(x, y)` + `io.AddMouseButtonEvent(0, down)`.
   Direkomendasikan `AddMouse*` langsung — lebih sederhana daripada
   membangun `AInputEvent` untuk `ImGui_ImplAndroid_HandleInputEvent`.
3. Jalur inject (hook libinput + `Tool_fix_input`) dibiarkan apa adanya.
4. Verifikasi setelah rebuild: tap tab, tap checkbox Fullscreen, tap class
   di Tools → semua merespons; ketik di editor Lua → keyboard muncul.

---

## 2. DIAGNOSIS — kenapa tampil sempit & terpotong

- `Menu/ImGui.cpp:136`:
  `ImGui::SetNextWindowSize(ImVec2(width/2, height/2), ImGuiCond_Once)` —
  jendela = **50% lebar layar**. HP user portrait (±720×1600) → jendela ±360 px.
- Font `AddFontFromMemoryTTF(..., 40.0f)` + `ScaleAllSizes(2)` +
  `Theme::ApplyTouchSizing` — teks & padding sangat besar relatif terhadap
  jendela 360 px.
- Tab bar berisi 7 tab (`Tools, Dumper, ESP, Generator, Lua, AI Agent,
  Settings` — `Main.cpp:245-603`, + `Tracer` kondisional) dalam 360 px →
  ImGui mengecilkan tab sampai tinggal huruf pertama: **T D E G L A S**
  (persis di screenshot user).
- Judul jendela (`Main.cpp:161`):
  `IL2CPP Tool v0.9 By mIsmanXP @ Platinmods.com | Discord : @cat.ll` —
  terlalu panjang, terpotong jadi "IL2CPP Tool v0.9 B…".
- Banner demo (`Main.cpp`, `draw_thread()`):
  `DEMO MODE — data contoh, bukan game (patch/call dinonaktifkan)` terpotong
  jadi "DEMO MODE ? data co".
- `fullScreen` default `false` (`Main.cpp:56`) — checkbox "Fullscreen"
  tidak aktif; user harus menemukannya dulu (dan tidak bisa dipencet pula).
- Manifest tanpa `screenOrientation` → portrait mengikuti sensor; referensi
  GameTool lebar karena gamenya landscape.
- Bonus: `app_name` masih `imgui_sample` (`res/values/strings.xml`) —
  terlihat di bar atas screenshot user.

### Perbaikan yang dibutuhkan (saat rebuild)
- Ukuran jendela **responsif**: portrait → 92% lebar layar, tinggi ±82%;
  landscape → 88% × 90%. Jangan lagi `width/2`. Alternatif: default
  `fullScreen = true` di mode demo.
- Skala font dari **lebar layar/DPI**, bukan angka tetap 40 + `ScaleAllSizes(2)`.
- Tab bar: label lengkap + ikon; bila sempit pakai
  `ImGuiTabBarFlags_FittingPolicyScroll` supaya tab bisa di-scroll horizontal,
  bukan menciut jadi huruf.
- Judul pendek: `Libtool 1.0`; banner DEMO jadi pita sendiri di bawah title bar.
- `app_name` → `Libtool`.

---

## 3. DESIGN BRIEF — rancangan ulang (meniru GameTool 3.5)

Referensi dipelajari elemen demi elemen dari screenshot GameTool 3.5.
Mockup interaktif: `redesign-preview.html` (toggle Landscape/Portrait,
tab bisa diklik, class bisa dipilih).

### Yang ditiru dari referensi (alasan: ini yang user minta secara eksplisit)
| Elemen referensi | Di Libtool baru |
|---|---|
| Jendela LEBAR (±85% layar), sudut membulat, border tipis, bayangan; background game/APK terlihat di sekeliling | Sama; di portrait 92% lebar, di landscape 88% |
| Title bar: logo + nama + versi kiri | Logo `LT` + `Libtool 1.0` kiri; kanan atas kosong — link Telegram DIHAPUS (user 11:36 WIB: jangan tampilkan link Telegram di mana pun di menu Libtool) |
| Tab bar atas, label LENGKAP + ikon: Main / Script / Patched / Tools / AI / Settings | `Tools / Dumper / ESP / Generator / Lua / AI Agent / Settings` (+ `Tracer` bila ada). Tidak ditambah tab `Main` kosong — 7 tab Libtool sudah punya isi. Tab aktif: underline + latar ungu |
| Panel collapsible header ungu "Recorded Script" + Record/Copy/Clear + teks status | Panel **"Active Patches"** (padanan yang jujur: Libtool tidak merekam script; yang ada adalah daftar patch aktif dari Patcher) + tombol Patch/Copy/Clear + status "— No active patch yet." |
| Baris tab patch: `[+] [PlayerAim…] [AutoAimAs…]` | Baris tab method yang sedang dibuka: `[+] [Demo.StoreManager] [PurchaseById…]` |
| Selector assembly: dropdown `Assembly-CSharp.dll` + `Image` + checkbox `All` | Sama persis (data dari `Il2cpp::GetImages()`; di demo: `Assembly-CSharp.dll`) |
| Baris search: kolom cari + `Filter` + `Options` | Sama; placeholder "Cari class atau method…" |
| Checkbox `Split Layout` + `Translate` + dropdown bahasa | `Split Layout` dipertahankan (fitur sudah ada di Tools); `Translate` + dropdown bahasa **DIHAPUS** (keputusan 30 Nov 17:10 WIB — tidak ada infrastruktur i18n; semua string UI hardcode campuran Inggris/Indonesia) |
| Split Tools: kiri daftar class (nama panjang penuh, baris terpilih ungu), kanan detail (header nama class ungu, `Object: 30`, seksi Fields, daftar method + signature, method penting highlight kuning) | Sama, rasio 38/62 (landscape) dan 42/58 (portrait). Detail: header nama class, info Object/Method count, seksi Fields & Methods, tombol `Call / Patch / Opcode` per method |
| Tema gelap + ungu, teks putih/abu, highlight kuning | Palet **Royal Violet** (baru, lihat §4) |
| Link Telegram kecil di tengah bawah | DIHAPUS — tidak ada link Telegram di menu (user 11:36 WIB) |

### Yang disesuaikan untuk Libtool (bukan jiplakan mentah)
- **Banner DEMO MODE** jadi pita emas di bawah title bar (bukan teks panjang
  di dalam konten): `DEMO MODE — data contoh, bukan dari game · Patch/Call
  dinonaktifkan` + tombol `?`. Di mode inject (game sungguhan) banner hilang.
- **Tombol aksi di demo nonaktif tapi terlihat**: `Call / Patch / Opcode`
  tampil dengan label `Demo` — user melihat semua fitur ada, jelas kenapa
  tidak jalan (aturan DemoMode: jangan pura-pura berhasil).
- **ESP tetap overlay di luar jendela** (kotak + skeleton seperti di
  screenshot user — itu sudah bekerja) — tidak dimasukkan ke dalam jendela.
- **Tab dipertahankan 7 + Tracer kondisional**; tidak ada tab `Script` /
  `Patched` ala referensi karena Libtool tidak punya fitur itu — padanannya
  adalah panel `Active Patches` di tab Tools.
- **Tidak ada elemen game lain** (XP Tokens, PLAY, dsb.) — itu UI gamenya,
  bukan menu.

### 4. Tema — keputusan: default baru "Royal Violet" (PREMIUM, bukan flat)
**Perbaikan arah user 30 Nov 10:38 WIB: "tampilannya sudah bagus, cuman
warnanya aja jau di buat lebih bagus jangan basic banget."** Jadi layout
ala GameTool 3.5 dipertahankan 100%, yang dibangun ulang adalah **sistem
warna** — dari flat gelap + satu aksen menjadi **premium berlapis**.
Tema lama `GraphiteGold` (emerald + emas) **dipertahankan sebagai preset**
di Settings, tapi **default diganti ke Royal Violet** — karena user secara
eksplisit minta tampilan seperti referensi (ungu), dan ekspektasi user
mengalahkan konsistensi tema lama. Preset lama tetap bisa dipilih kembali.

#### Prinsip sistem warna premium (berlaku di SEMUA tab)
1. **Kedalaman berlapis, bukan satu bidang flat.** Lima elevasi permukaan,
   masing-masing tint berbeda + highlight atas 1px + bayangan lembut:
   latar aplikasi → jendela → panel → kartu terangkat → input.
   Mata harus bisa membedakan lapisan tanpa garis tebal.
2. **Gradasi halus, bukan warna datar.** Header bar, tab aktif, tombol
   utama, dan baris terpilih semuanya gradasi (atas lebih terang 6–10%),
   tidak pernah satu warna solid. Gradasi selalu vertikal dan lembut —
   bukan gradasi mencolok dua warna kontras.
3. **Emas sebagai "perhiasan", bukan warna utama.** Emas dipakai hemat dan
   hanya di tempat kecil yang penting: garis tipis di bawah title bar,
   indikator kiri baris terpilih, highlight method penting, banner DEMO.
   Ungu yang dalam adalah warna utama; emas yang membuatnya terasa mewah.
4. **Hierarki teks 4 tingkat** — primer / sekunder / redup / samar — supaya
   mata langsung tahu mana judul, isi, dan keterangan.
5. **State yang terlihat mewah.** Hover = wash ungu transparan + border
   sedikit lebih terang; selected = gradasi ungu + bar emas kiri;
   focus (input) = border ungu + ring lembut; disabled = redup + pola,
   bukan sekadar abu-abu.
6. **Satu sistem di semua tab.** Tools, Dumper, ESP, Generator, Lua,
   AI Agent, Settings memakai permukaan, header, tombol, input, dan aksen
   yang sama persis. Yang beda hanya isi — bukan bahasa warnanya. Warna
   fungsional dipertahankan: hijau kotak ESP + cyan skeleton (sudah dikenal
   user dari screenshot), merah hanya untuk aksi destruktif.

Palet Royal Violet (premium):
- latar aplikasi `#0e0a18` (dengan glow radial ungu samar di belakang jendela)
- jendela: gradasi `#1d1629 → #171222`; panel: gradasi `#221b31 → #1e1829`;
  kartu terangkat: `#282036`; input: `#171226`
- border: hairline `rgba(155,127,240,0.20)`; highlight atas `rgba(255,255,255,0.06)`
- header bar: gradasi `#2a2050 → #1e1736`; header seksi ungu `#6d4fc2 → #5b3fb8`
- aksen ungu: `#9b7ff0`, ungu dalam `#7b5cd6`, lavender `#b9a5f5`
- teks primer `#f2eefb`, sekunder `#b7aec9`, redup `#8a8098`, samar `#5d5470`
- emas: `#ffd479` (teks highlight), `#f5c542 → #e8a93c` (gradasi banner DEMO),
  garis emas `rgba(255,212,121,0.35)`
- link hijau (Telegram): `#3ddc84`; bahaya: `#ff5c5c`
- bayangan: jendela `0 24px 80px rgba(0,0,0,0.60)`; kartu `0 2px 12px rgba(0,0,0,0.35)`

Tipografi: Roboto (sudah dibundel) dipertahankan; ukuran dihitung dari lebar
layar (bukan angka tetap). Judul ±22–24, body ±16–18 (skala HP). Signature
method memakai font yang sama; monospace dipertimbangkan belakangan
(butuh font tambahan di APK).

### 5. Layout responsif (prinsip)
- **Landscape** (seperti referensi): jendela 88% × 90%, split Tools 38/62.
- **Portrait** (HP user): jendela 92% × 82%, split Tools 42/58, tab bar
  horizontal-scroll (bukan menciut), search row membungkus ke 2 baris.
- Semua teks penting harus muat tanpa terpotong pada lebar jendela —
  dicek lewat mockup pada kedua orientasi.

### 6. Checklist rebuild (setelah user setuju)
- [ ] Perbaikan sentuh §1 (flag window, `onTouchEvent` + JNI bridge,
      verifikasi tap + keyboard di HP)
- [ ] Ukuran jendela responsif + font dari lebar layar (§2)
- [ ] Tab bar label lengkap + `FittingPolicyScroll`
- [ ] Palet Royal Violet sebagai default; GraphiteGold tetap sebagai preset
- [ ] Judul `Libtool 1.0`; `app_name` → `Libtool`; banner DEMO sebagai pita
- [ ] Panel `Active Patches` di tab Tools; baris tab method; selector
      assembly; search + Filter + Options; Split Layout toggle
- [ ] Split Tools 38/62 (landscape) / 42/58 (portrait) dengan data demo
      `Demo.GameManager / Demo.Player / Demo.StoreManager`
- [ ] Aset custom §7 (ikon digambar ulang sebagai primitif draw-list ImGui,
      ornamen & tekstur khusus tema; tanpa emoji/stok)
- [ ] Build CI → install di HP → screenshot verifikasi (portrait +
      landscape) → tunjukkan ke user
- [ ] Perubahan mockup v2 (§9): Settings rapih, AI file picker + Thinking,
      Lua run-script + generate, Generator auto-flow + Copy/Export,
      ESP rainbow, Options Tools
- [ ] Perbaikan ModMenuGenerator (§8): emit `GetFeatureList` + `Changes`
      (bukan `changeToggle`), tanpa `JNI_OnLoad` sendiri, tanpa vektor
      `FeatureList`, nama file template yang benar
- [ ] Sistem tema §10: 7 preset MenuTheme + Custom ter-port (12 preset di
      combo Theme); background animasi 7 style + border animasi jalan;
      kontrol Settings tambahan (§10.4) diintegrasikan; verifikasi visual
      tiap preset + style di HP (portrait + landscape)

### 7. Aset custom — digambar sendiri supaya premium
**Arahan user 30 Nov 10:39 WIB: "kalau bisa assest buat sendiri yang
premium hasilnya."** Berlaku juga sebagai skill `premium-result-standard`
(yang dibuat 30 Nov 10:39 WIB): semua aset dibuat sendiri, satu gaya
konsisten — bukan stok generik, template, atau emoji.

**Ikon tab & tombol — digambar sendiri (satu gaya):**
- Gaya: stroke 1.8, ujung membulat, viewBox 24×24, `currentColor`;
  aksen emas (`#ffd479`) hanya sebagai titik/fill kecil pada 1–2 ikon.
- Set ikon (dibuat untuk tema ini, dipakai di mockup sebagai SVG):
  Tools (kunci inggris), Dumper (database bertumpuk), ESP (mata + bracket
  target), Generator (tongkat + bintang), Lua (bulan sabit + bintang),
  AI Agent (chip + node), Settings (gear 8 gigi), Tracer (gelombang pulse),
  plus ikon kecil Search / Play / Plus / Close dengan gaya yang sama.
- **Bukan emoji, bukan icon font, bukan ikon stok.** Di menu native,
  ikon-ikon ini digambar ulang dengan primitif draw-list ImGui
  (`AddLine / AddCircle / AddRect` — stroke setara 1.8px, rounded),
  memakai warna tema yang sama (ungu + titik emas), supaya tampilannya
  identik dengan mockup.

**Logo & ornamen khusus tema:**
- Logo `LT`: ubin berlian gradasi ungu (`#8b6cf0 → #5b3fb8 → #3d2a86`)
  + highlight atas + bayangan — dibuat khusus untuk menu ini.
- Ornamen pembatas: garis gradasi ungu transparan + (di titik penting)
  berlian emas kecil di tengah — dipakai antar-seksi di Settings/AI.
- Tekstur latar: glow radial ungu + garis hairline diagonal samar
  (dibuat dengan gradasi CSS di mockup; di native: draw-list dengan alpha
  rendah) — bukan gambar stok, bukan foto.

**Konsistensi satu gaya di semua tab:** semua tab memakai set ikon, ornamen,
dan tekstur yang sama — Tools, Dumper, ESP, Generator, Lua, AI Agent,
Settings tidak punya bahasa visual sendiri-sendiri. Warna fungsional
dipertahankan (hijau kotak ESP, cyan skeleton) karena itu penanda fungsi,
bukan dekorasi.

**Yang TIDAK dipakai:** emoji sebagai ikon, icon pack generik (Material/
Feather/dll. apa adanya), gambar stok, template UI siap pakai. Kalau satu
elemen butuh gambar, elemen itu digambar/dibuat khusus mengikuti gaya di atas.

---

## 8. STRUKTUR LGLTeam YANG BENAR — dibaca ulang dari repo asli (30 Nov 11:20 WIB)

User: *"lihat lagi struktur mod menu yang saya kasih seperti apa, jangan
salah baca lagi."* Repo `https://github.com/LGLTeam/Android-Mod-Menu`
di-clone ke `/tmp/lglteam-modmenu` dan dibaca file per file
(`Main.cpp`, `Menu/Menu.cpp|Jni.cpp|Setup.cpp`, `Includes/Macros.h`,
`KittyMemory/MemoryPatch.hpp`, Java `com/android/support/`).
Semua yang di bawah ini **terverifikasi dari file tersebut** — bukan dari
ingatan.

### 8.1 Fakta struktur (yang benar)

**Menu-nya Java (floating window), BUKAN ImGui.**
`Main.cpp` tidak menggambar menu sama sekali. Alurnya:

1. `Main.cpp::GetFeatureList(JNIEnv *env, jobject context)` — mengembalikan
   `jobjectArray` berisi string-string fitur. Didaftarkan sebagai native
   `Menu.GetFeatureList()` (lihat `Menu/Setup.cpp::RegisterMenu`).
2. Java `com/android/support/Menu.java:115` (`native String[] GetFeatureList()`)
   memanggilnya; `Preferences.java` membangun UI (Toggle, SeekBar, Spinner,
   dsb.) dari string-string itu dan menampilkan floating menu Android biasa.
3. Setiap interaksi user memanggil balik native
   `Preferences.Changes(...)` — satu fungsi callback untuk SEMUA jenis fitur.

**Daftar fitur = string DSL, bukan vektor C++ / bukan struct.**
Format tiap string: `Tipe_Nama...` (dipisah `_`). Dari `Main.cpp`
(contoh asli, dibungkus `OBFUSCATE()`):

| String | Arti |
|---|---|
| `Toggle_No death` | Toggle on/off |
| `Button_Start Invcibility (30 sec duration)` | Tombol sekali tekan |
| `SeekBar_Score multiplier_1_100` | Slider, nama_min_max |
| `Category_Examples` | Judul seksi — **tidak dihitung** sebagai fitur |
| `100_Toggle_True_The toggle 2` | Nomor fitur manual `100` + `_True` = ON by default |
| `Spinner_The spinner_Items 1,Items 2,Items 3` | Dropdown, item dipisah koma |
| `InputValue_Input number` / `InputValue_1000_Input number 2` | Input angka (angka kedua = nilai maks) |
| `InputLValue_...` | Input angka long; `InputText_...` input teks |
| `RadioButton_Radio buttons_OFF,Mod 1,Mod 2,Mod 3` | Pilihan radio, dipisah koma |
| `ButtonLink_The button with link_https://...` | Tombol link — **tidak dihitung** |
| `ButtonOnOff_The On/Off button`, `CheckBox_The Check Box` | On/off (bisa `_True`) |
| `Collapse_Collapse 1` lalu `CollapseAdd_Toggle_The toggle` | Grup lipat; `Collapse_Nama_True` = terbuka default |
| `RichTextView_<b>Bold</b> ...` / `RichWebView_<html>...` | Teks/HTML — **tidak dihitung** |

Nomor fitur dihitung otomatis dari 0, hanya untuk tipe yang dihitung
(`Category`, `ButtonLink`, `RichTextView`, `RichWebView` tidak dihitung dan
tidak boleh diberi nomor). Nomor boleh manual dan tidak berurutan
(`1, 3, 200, 10...`). Komentar template: *"Do not change or translate the
first text unless you know what you are doing."*

**Callback = satu fungsi `Changes`, bukan `changeToggle`.**
```cpp
void Changes(JNIEnv *env, jclass clazz, jobject obj,
             jint featNum, jstring featName, jint value,
             jlong Lvalue, jboolean boolean, jstring text) {
    switch (featNum) { case 0: ... }
}
```
Didaftarkan di `Menu/Setup.cpp::RegisterPreferences` pada class
`com/android/support/Preferences`, signature JNI
`(Landroid/content/Context;ILjava/lang/String;IJZLjava/lang/String;)V`.
Java `Preferences.java:25` mendeklarasikan
`public static native void Changes(Context, int featNum, String featName,
int value, long Lvalue, boolean isOn, String inputText)` dan memanggilnya
dari semua handler UI (toggle, seekbar, input, spinner, radio).

**Macro patch ada di `Includes/Macros.h`** (dipakai di dalam `switch` `Changes`):
- `PATCH_SWITCH(lib, "0x1079728", "C0 03 5F D6", boolean)` — offset (string)
  + hex, on/off. `PATCH(lib, off, hex)` + `RESTORE(lib, off)` untuk sekali jalan.
- `rPATCH_SWITCH / rPATCH / rRESTORE` — patch relatif: offset method +
  offset relatif di dalam method (contoh: `"0x1079728", "0x204", hex`).
- `dPATCH_SWITCH(true, lib, off, "mov w%d, #%d", 0, 222)` — asm dinamis
  dengan format printf (Keystone merakit asm jadi byte).
- Hex **boleh berupa mnemonik asm** (`"ret"`, `"mov x0, #0xffffff; ret"`) —
  Keystone merakitnya; tidak wajib hex mentah.
- `HOOK(lib, off, ptr, orig)` / `HOOK_NO_ORIG` (Dobby) dan
  `INST(lib, off, "Nama", boolean)` (DobbyInstrument — deteksi eksekusi).
- Offset selalu **string** (`"0x1079728"`) atau simbol (`"_example__sym"`),
  diselesaikan `getAbsoluteAddress(lib, relative)` (lihat `Includes/Utils.hpp`).

**`hack_thread` + constructor** (`Main.cpp`): `while (!isLibraryLoaded(targetLibName)) sleep(1);`
dengan `#define targetLibName OBFUSCATE("libil2cpp.so")`; lalu `HOOK(...)`
dan macro `install_hook_name(...)` dari `dobby.h`; `__attribute__((constructor))
lib_main()` menjalankan `std::thread(hack_thread).detach()`.

**Judul/ikon bukan global C++**: judul & subtitle diset di `Menu.cpp::Init()`
(`setText` dengan HTML marquee); ikon dari `Menu.cpp::Icon()` yang
mengembalikan string base64 PNG; `IconWebViewData()` mengembalikan `nullptr`
atau URL/base64 GIF. Ada daftar fitur kedua, `Menu.cpp::SettingsList()`,
untuk layar Settings — dengan nomor fitur **negatif khusus** (`-1` simpan
preferensi, `-3` auto-size vertikal, `-6` tombol tutup settings).

**`JNI_OnLoad` hanya ada SATU, di `Menu/Setup.cpp`** — ia meregistrasi semua
native (`RegisterMenu`, `RegisterPreferences`, `RegisterMain`).

**File-file template (nama persis):**
`app/src/main/jni/Main.cpp`, `Menu/Menu.hpp`, `Menu/Menu.cpp`,
`Menu/Jni.hpp`, `Menu/Jni.cpp`, `Menu/Setup.cpp`,
`Includes/Macros.h`, `Includes/obfuscate.h`, `Includes/Logger.h`,
`Includes/Utils.hpp`, `KittyMemory/` (header `.hpp`, mis.
`MemoryPatch.hpp`), `Dobby` (`#include "dobby.h"` di root jni),
`xDL/`, Java `app/src/main/java/com/android/support/`:
`Main.java`, `Menu.java`, `Preferences.java`, `Launcher.java`,
`MainActivity.java`, `DialogHelper.java`, `CrashHandler.java`.

### 8.2 Yang selama ini SALAH dibaca oleh ModMenuGenerator

Dibandingkan dengan `Tool/ModMenuGenerator.cpp` (Agent B, 29 Nov 2026):

| # | Yang ditulis generator | Yang benar di template | Dampak |
|---|---|---|---|
| 1 | `void changeToggle(int featNum, bool boolean)` + `void changeSeekBar(int, int)` sebagai callback JNI | Callback satu-satunya adalah `Changes(JNIEnv*, jclass, jobject, jint, jstring, jint, jlong, jboolean, jstring)` di `Preferences` | **Fatal.** Java memanggil `Preferences.Changes(...)` — fungsi itu tidak ada di file hasil generate → `UnsatisfiedLinkError` saat user men-toggle, atau link error karena `Setup.cpp` mereferensikan simbol `Changes` yang tak terdefinisi. `changeToggle`/`changeSeekBar` tidak pernah dipanggil siapa pun. |
| 2 | `std::vector<std::string> FeatureList = { "Toggle_..." }` (global C++) | Tidak ada global seperti itu. Fitur dari `GetFeatureList(JNIEnv*, jobject)` → `jobjectArray` (didaftar di `Setup.cpp`, dipanggil `Menu.java:115`) | **Fatal.** File hasil generate tidak mendefinisikan `GetFeatureList` → link error dengan `Setup.cpp`. Menu Java mendapat daftar kosong / crash. |
| 3 | File hasil generate mendefinisikan `JNI_OnLoad` sendiri | `JNI_OnLoad` hanya ada di `Menu/Setup.cpp` | **Fatal.** Dua definisi `JNI_OnLoad` → duplicate symbol saat link. File hasil generate **tidak boleh** mendefinisikan `JNI_OnLoad`. |
| 4 | Komentar header: simpan `Menu/Menu.h`, `KittyMemory/MemoryPatch.h`, `Dobby/include/dobby.h` | Nama sebenarnya: `Menu/Menu.hpp`, `KittyMemory/MemoryPatch.hpp`, `#include "dobby.h"`; Java juga ada `Launcher.java`, `DialogHelper.java` | Menyesatkan — pengguna yang mengikuti komentar akan mencari file yang tidak ada. |
| 5 | Global `std::string Title / Heading / Icon / IconSize / Toast` | Template tidak membaca global itu. Judul via `Menu.cpp::Init()` (setText HTML), ikon via `Menu.cpp::Icon()` (base64) | Dead code yang menyesatkan — user mengira mengubah variabel itu mengubah menu. |
| 6 | (Benar) `MemoryPatch::createWithHex("libil2cpp.so", offset, hex)` dengan offset relatif | `MemoryPatch.hpp:60` — overload `(const char*, uintptr_t address, hex)` menyelesaikan `getAbsoluteAddress(fileName, address)` | **Bagian ini sudah benar** — offset relatif memang diselesaikan terhadap base lib. Pertahankan. |
| 7 | Hanya meng-emit `Toggle_...` | Gramatika lengkap: SeekBar, Spinner, InputValue/InputLValue/InputText, RadioButton, Collapse/CollapseAdd, Category, ButtonLink, ButtonOnOff, CheckBox, RichTextView/RichWebView | Bukan bug — tapi generator belum memanfaatkan gramatika template (mis. SeekBar untuk nilai angka, Collapse untuk pengelompokan). |
| 8 | `hack_thread` memakai loop `dlopen(RTLD_NOLOAD)` + `sleep(2)` | Template memakai `isLibraryLoaded(targetLibName)` | Setara fungsinya — bukan bug, boleh diselaraskan. |

### 8.3 Perbaikan yang harus masuk ke generator (saat rebuild)

1. Emit `GetFeatureList(JNIEnv*, jobject)` yang mengembalikan `jobjectArray`
   string fitur (gramatika §8.1) — ganti `std::vector<std::string> FeatureList`.
2. Emit `Changes(JNIEnv*, jclass, jobject, jint, jstring, jint, jlong,
   jboolean, jstring)` dengan `switch (featNum)` memakai macro template
   (`PATCH_SWITCH` / `PATCH` / `RESTORE`, `rPATCH_*`, `dPATCH_SWITCH`,
   `HOOK`, `INST`) — hapus `changeToggle` / `changeSeekBar`.
3. **Hapus `JNI_OnLoad`** dari file hasil generate (milik `Setup.cpp`).
4. Perbaiki komentar header: nama file `Menu.hpp` / `MemoryPatch.hpp` /
   `"dobby.h"`, daftar Java lengkap.
5. Ganti global `Title/Heading/Icon` dengan catatan yang benar: judul di
   `Menu.cpp::Init()`, ikon base64 lewat `Menu.cpp::Icon()` (emit stub
   `Icon()` bila perlu — tapi `Icon()` sudah ada di `Menu.cpp` template,
   jadi cukup dokumentasikan, jangan emit duplikat).
6. Pertahankan `createWithHex` + tabel patch (sudah benar, §8.2 #6).
7. (Nanti, bukan v2) dukung `SeekBar` untuk patch bernilai angka dan
   `Collapse` untuk pengelompokan fitur per class.

---

## 9. PERUBAHAN USER 30 Nov 11:20 WIB (mockup v2)

Diterapkan ke mockup `redesign-preview.html`. Semua poin di bawah adalah
perintah user langsung (bukan interpretasi bebas); yang ditandai ⚠️ adalah
yang masih mengandung ketidakpastian dan perlu konfirmasi user saat rebuild
atau saat user mengomentari hasil.

### 9.1 Settings dirapikan
- **Render Mode JANGAN jadi pilihan terlihat** — masuk ke dalam collapse
  (bagian lipat) yang **tertutup secara default**. Isinya tetap tiga mode
  (EGL Hook / GLSurfaceView / SurfaceView) + catatan default.
- **Split Layout DIHAPUS dari Settings** — sudah ada di tab Tools (toggle
  di atas split, §3). Tidak ada duplikat.
- **Fullscreen DIHAPUS dari Settings** — sudah ada di Tools (checkbox di
  atas daftar class, dari desain awal). Tidak ada duplikat.
- Settings v2 hanya berisi yang esensial: Theme (swatch), UI Scale,
  collapse Render Mode (tertutup), baris versi/build.
- Alasan: Settings harus rapih; opsi yang sudah ada di tempat lain tidak
  diduplikasi.

### 9.2 AI Agent — file picker AGENTS.md + Thinking
- **File picker untuk `agents.md`**: satu pilihan untuk memilih file
  `agents.md` dari storage HP (tombol "Pilih file agents.md" + menampilkan
  path yang dipilih, mis. `/storage/emulated/0/Download/AGENTS.md`).
- **TIDAK ada layer/layar terpisah** untuk task & `agents.md` — tidak ada
  layar editor AGENTS.md terpisah, tidak ada tombol "Edit AGENTS.md".
  Satu tab AI saja: model, Thinking, Base URL, API key, pemilih file,
  kolom task + tombol Run.
- **Opsi "Thinking" dengan pilihan: Off / Low / Medium / High.**
  ⚠️ **Ketidakpastian nama:** user bilang *"yang ada pilihannya"* dan lupa
  namanya. Yang dimaksud hampir pasti pengaturan effort/thinking model
  (seperti `thinking` / reasoning effort di opencode / API OpenAI-compatible)
  — di mockup dinamai "Thinking" dengan 4 pilihan itu. Kalau nama resminya
  ternyata lain (mis. "Reasoning" / "Effort"), ganti labelnya saja saat
  rebuild; fungsinya sama.

### 9.3 Lua — jalankan script jadi + generate dari patch
- **(a) Jalankan script yang sudah jadi**: pemilih file script `.lua` dari
  storage + tombol Run. Kalau script itu mendefinisikan menunya sendiri,
  menu tersebut **ditampilkan DI DALAM tool ini** saat dijalankan — mockup
  menampilkan panel "Menu dari script" berisi toggle-toggel dari script
  (God Mode, Unlimited Gems, 2× Time Scale) persis setelah Run ditekan.
  ✅ **Bentuk API FINAL (diputuskan saat rebuild 30 Nov 2026, diterapkan
  di `LuaRunner`)**: script mendefinisikan tabel global `menu`
  (BUKAN `tool.menu()`, bukan tabel return). Setelah Run berhasil,
  `LuaRunner` membaca global `menu` dan menampilkannya; handler
  disimpan sebagai referensi di registry Lua sehingga closure tetap
  hidup; interaksi UI memanggil kembali handler itu
  (`ScriptMenuToggle` / `ScriptMenuPress` / `ScriptMenuSlider`).
  ```lua
  menu = {
    { type = "toggle", label = "God Mode", value = false,
      onToggle = function(on)
        if on then tool.patchReturnTrue("Player", "TakeDamage")
        else tool.restorePatch("Player", "TakeDamage") end
      end },
    { type = "button", label = "Add 999 Gems",
      onPress = function() tool.call("StoreManager", "AddGems", {999}) end },
    { type = "slider", label = "Time Scale", min = 0.5, max = 3.0, value = 1.0,
      onChange = function(v) tool.log("time scale: " .. v) end },
  }
  ```
  Detail: `type` = `toggle` | `button` | `slider` (selain itu diabaikan);
  `label` teks tampil (`name` diterima sebagai alias); toggle pakai
  `value` (bool) + `onToggle = function(on)`; button pakai
  `onPress = function()`; slider pakai `min` / `max` / `value` (number)
  + `onChange = function(v)`; `action = function(...)` diterima sebagai
  alias generik (dipakai sesuai type bila handler spesifik tidak ada).
  `RunFile(path)` memproses tabel `menu` sama seperti `RunString`.
  Menjalankan ulang script (atau script yang gagal) mengganti /
  menghapus menu lama.
- **(b) Lua bisa generate script untuk game sesuai patch di tab Tools**:
  panel "Generate Script dari Patch Tools" — daftar patch dari Tools
  (otomatis, tanpa input ulang) + **pilihan target output: Tool ini /
  Game Guardian** + tombol "Generate Lua Script" → output script `.lua`
  dengan tombol Copy / Export ke penyimpanan.
  - Target **Tool ini**: script mendefinisikan tabel `menu` (bentuk §9.3a)
    — satu toggle per patch, on = `tool.patchReturnTrue` /
    `patchReturnFalse` / `patchReturnInt` / `patchReturnFloat` /
    `patchReturnNull` / `patchSkip` (binding baru di `LuaRunner`,
    sesuai jenis patch), off = `tool.restorePatch`.
  - Target **Game Guardian** (tambahan 30 Nov 11:33 WIB): script `.lua`
    API `gg.*` — patch diterjemahkan ke **tulis byte mentah** di alamat
    `base(lib) + offset` lewat `gg.setValues` (base dari
    `gg.getRangesList`), menu lewat `gg.choice` dalam loop
    `gg.isVisible`, feedback `gg.toast`. **Batasan jujur:** GG tidak
    bisa memanggil method IL2CPP by name (tidak ada padanan
    `tool.call` / `tool.patchReturnTrue` di API `gg.*`); ReturnTrue /
    ReturnInt / Nop semuanya diterjemahkan dengan cara yang sama
    (byte patch — bedanya hanya isi byte-nya); `gg.searchNumber`
    tidak diperlukan karena alamatnya sudah diketahui (offset).
    Header script hasil generate menulis batasan ini + contoh pola
    search/edit generik (`gg.searchNumber` / `gg.getResults` /
    `gg.editAll` / `gg.clearResults`) sebagai referensi.
  - **Data patch lengkap ikut terbawa** (tambahan 30 Nov 11:33 WIB):
    `ModMenuGenerator::Feature` kini menyimpan `libName`,
    `offsetHex`, `addressHex` (absolut, dokumentasi saja),
    `offsetRelative` (false bila `dladdr` gagal), `hexBytes` /
    `originalHexBytes`, `patchKind` / `resolvedKind`, `patchValue`.
    Semua field itu muncul di output: header komentar + tabel
    `kFeatures` + macro `PATCH_SWITCH(OBFUSCATE("<lib>"), "<offset>",
    "<hex>", boolean)` di `main.cpp`, dan komentar per fitur +
    pemanggilan `tool.patch*` di script Lua (kedua target).

### 9.4 Generator — alur otomatis, tanpa checkbox
- **Patch dari tab Tools OTOMATIS masuk** ke Lua generator dan Mod Menu
  generator — tanpa input ulang manual. Mockup menampilkan panel
  "Patch dari Tools (otomatis)" berisi daftar patch yang masuk
  (mis. `Demo.Player::TakeDamage → Nop`, `Demo.StoreManager::GetGemBalance
  → 999999`, `Demo.StoreManager::IsPremiumUnlocked → true`) + tombol
  "Generate main.cpp" dan "Generate Lua Script".
- **Output JANGAN pakai checkbox pilihan fitur** — tidak ada daftar centang.
  Hasilnya langsung tampil sebagai preview code + tombol **Copy** dan
  **Export ke penyimpanan**. (Sebelumnya mockup v1 memakai checkbox
  fitur — sudah dihapus.)
- Perbaikan generator yang benar ada di §8.3 — alur otomatis ini hanya
  mengubah dari mana daftar fitur berasal (dari patch Tools yang sudah
  terkumpul), bukan cara `main.cpp` ditulis.

### 9.5 Struktur mod menu LGLTeam — dibaca ulang
Lihat §8 (dibaca dari clone repo asli, bukan dari ingatan).

### 9.6 ESP — dukungan warna rainbow
- Opsi warna ESP bertambah **Rainbow**: warna box/skeleton berputar
  mengikuti spektrum (animasi hue). Mockup: swatch "Rainbow" (gradasi
  pelangi) di deret warna + slider **Kecepatan Rainbow** (0.5×–3×) yang
  muncul saat Rainbow aktif + preview ESP memakai stroke gradasi pelangi.
- Implementasi saat rebuild: hue dihitung dari waktu (`hue = (t * speed)
  % 360`) di `Esp::Draw()`; kecepatan dari slider; mode warna disimpan di
  `esp_config.json` (`colorMode: "rainbow"`, `rainbowSpeed`).

### 9.7 Tools — fungsi "Options"
User bertanya: *"fungsi option apa?"* — ditetapkan untuk mockup v2:
**Options = pengaturan tampilan daftar class** (bukan pengaturan patch):
- Urutkan A-Z (daftar class diurut alfabetis),
- Hanya favorit (hanya class yang ditandai ★),
- Sembunyikan class sistem (mis. `UnityEngine.*`).
Di mockup, tombol Options membuka panel kecil berisi ketiga pengaturan itu
dan langsung diterapkan ke daftar class.
⚠️ **Ketidakpastian:** definisi ini ditetapkan sepihak karena user hanya
bertanya fungsinya. Kalau user ternyata tidak mau fitur ini, panel Options
dihapus saja saat rebuild — tidak ada ketergantungan lain.

---

## 10. SISTEM TEMA — port MenuTheme / NetView → native (30 Nov 11:36 WIB)

Referensi: `~/workspace/user/files/MenuTheme_0_mwea.java`
(`com.android.support.MenuTheme`) dan
`~/workspace/user/files/NetView_1_e4bm.java`
(`com.android.support.NetView`, Drawable background animasi).
**Keputusan: port ke native (ImGui/C++), BUKAN overlay Java.**
Kedua file `.java` TIDAK disalin ke
`app/src/main/java/com/android/support/` — menu Libtool digambar ImGui
di dalam satu surface, jadi background animasi + tema harus hidup di sisi
native supaya warnanya selalu sinkron dengan menu. Menyalin NetView.java
sebagai background Activity terpisah akan membuat dua sistem warna yang
bisa berlawanan (tema ImGui ungu vs background Java cyan) dan menambah
satu layer Activity yang harus dirawat. Pemetaan lengkap ada di bawah.

**Perintah user 11:36 WIB: "diperbagus lagi jadi PREMIUM, bukan dipakai
apa adanya."** Jadi referensi TIDAK dipakai mentah. Yang ditingkatkan
(dibanding file referensi asli) — dan kenapa:
1. **Transisi warna & animasi LEBIH HALUS.** NetView mengganti warna
   seketika saat preset berubah; di sini aksen + background di-ease
   menuju target (~0,3 dtk, exponential smoothing di `AnimatedBg::Draw`)
   sehingga ganti tema terasa cross-fade, bukan lompatan. Background
   fade-in ~0,6 dtk (smoothstep) setiap ganti style/density. Border
   Pulse/Comet/Gradient semuanya kurva sinus halus, bukan dua state.
   Lightning fade per-detik (frame-rate independent), bukan per-frame.
2. **Preset LEBIH KAYA & BERLAPIS, bukan flat.** Referensi hanya simpan
   SATU aksen + SATU bg per preset (satu warna datar). Setiap preset
   port di sini diturunkan jadi 5 elevasi (bg → window → panel → raised
   → input) + header yang di-tint 22% ke arah aksen + hierarki teks
   4 tingkat + emas `#FFD479` hemat sebagai aksen sekunder — bahasa
   visual yang sama dengan Royal Violet (§4), bukan tujuh gaya beda.
3. **Default LANGSUNG TERLIHAT MEWAH.** Default tetap Royal Violet
   (preset 0) + background Plexus mode Accent, border Static — kesan
   pertama: ungu dalam + plexus glow, bukan layar hitam polos.
4. **Konsistensi gaya.** Semua style bg memakai gradasi bg yang sama,
   aurora glow yang sama, dan aturan warna yang sama (Rainbow / Accent
   / Custom) + skala speed/density/glow yang sama dengan NetView, jadi
   ganti style tidak pernah mengganti bahasa visual.
5. **Kode dirapikan.** Tidak ada yang tidak terpakai dari NetView yang
   dibawa: tanpa Handler loop, tanpa SweepGradient, tanpa shadow layer,
   tanpa clip path, tanpa field mati; satu pool partikel dipakai bersama
   Plexus/Bubbles; style berbasis waktu (Hex/Synth/Lightning/Matrix)
   tidak butuh state partikel.

### 10.1 Pemetaan preset MenuTheme → preset native

File: `Menu/Theme.h` / `Menu/Theme.cpp`. Indeks lama 0–3 TIDAK BERUBAH
(Royal Violet 0, Graphite Gold 1, Midnight Emerald 2, Ember Slate 3);
preset port ditambahkan 4–10, Custom 11. Combo Theme di Settings sudah
generik atas `Preset::Count` — tidak butuh perubahan untuk menampilkan
preset baru (kontrol tambahan di §10.4).

| MenuTheme preset | Aksen (persis) | Teks (persis) | BG base (persis) | Native | BG style / warna / border (persis) |
|---|---|---|---|---|---|
| 1 Cyber Plexus | `#00E5FF` | putih `#FFFFFF` | 0 Midnight Blue `#0A0F18` | `CyberPlexus` (4) | Plexus / Accent / Static, 5/50/5 |
| 2 Hacker Matrix | `#00E676` | hijau `#00E676` | 3 Pitch Black `#000000` | `HackerMatrix` (5) | Matrix / Custom (=aksen) / None, 7/80/8 |
| 3 Neon Bubbles | `#F50057` | putih | 0 Midnight Blue | `NeonBubbles` (6) | Bubbles / Rainbow / Static, 4/30/4 |
| 4 Clean Minimalist | `#FFFFFF` | putih | 3 Pitch Black | `CleanMinimalist` (7) | Clean / Accent / Static, 5/50/5 |
| 5 Hexagon Sci-Fi | `#FFEA00` | putih | 3 Pitch Black | `HexagonSciFi` (8) | Hex / Accent / Static, 5/50/5 |
| 6 Retro Synthwave | `#D500F9` | putih | 1 Deep Purple `#100A1A` | `RetroSynthwave` (9) | Synth / Rainbow / Gradient, 5/50/5 |
| 7 Zeus Lightning | `#00E5FF` | putih | 0 Midnight Blue | `ZeusLightning` (10) | Lightning / Custom (=aksen) / Pulse, 6/50/10 |

Yang TIDAK di-port (jujur): `titleStyle` (0/1/2), `shape`,
`buttonStyle`, `bubbleMode`, `titleColorMode`/`titleColor`,
`accentColorMode`, `menuWidth`, `controlsPos`, `menuAlpha` — tidak ada
slotnya di ImGui (tidak ada gaya judul / bentuk tombol / posisi kontrol
di style ImGui; warna judul = warna teks tema). `bgAlpha` di-port sebagai
`AnimatedBg::g_config.bgAlpha` (default 100). `speed`/`density`/`glow`
di-port dengan skala yang sama (speed/5, density×1.2, glow/4).
`bgBase` 2 Crimson Dark `#150005` tidak dipakai ketujuh preset, tapi
tersedia lewat preset Custom.

**Preset Custom (11):** aksen bebas dari 10 warna `COLOR_VALUES`
(Cyan, Blue, Purple, Pink, Red, Orange, Yellow, Green, White, Black)
+ BG base bebas dari 4 `BG_NAMES` — disimpan di `Theme::SetCustomAccent`
/ `SetCustomBgBase`, dipakai saat preset Custom dipilih. Palet Custom
juga berlapis (elevasi diturunkan dari bg base yang dipilih, bukan
satu warna datar). Catatan jujur: aksen **Black** `#000000` ada di daftar
referensi dan dipertahankan, tapi di menu gelap highlight berbasis
aksen jadi nyaris tak terlihat — itu konsekuensi setia pada referensi,
bukan bug.

**`Theme::Apply` menerapkan SEMUA field preset** (teks 4 tingkat,
window/panel/raised/frame, header, tab, tombol, scrollbar, border,
`DockingEmptyBg`) + default background animasi preset itu lewat
`AnimatedBg::ApplyPresetFx` — kecuali Custom, yang sengaja membiarkan
pengaturan background seperti yang user atur. Jadi preset baru
benar-benar mengubah warna menu, bukan cuma tersimpan.

### 10.2 Background animasi — `Menu/AnimatedBg.h` / `.cpp`

Digambar tiap frame di background draw list dari
`Menu/ImGui.cpp::internalDrawMenu` (sebelum `menuAddress()`), menutupi
seluruh layar di belakang jendela. Warna aksen dibaca dari style tema
yang sedang aktif (`ImGuiCol_PlotLines`), background dari
`ImGuiCol_DockingEmptyBg` — background selalu mengikuti tema.

| Style NetView | Status di ImGui | Catatan |
|---|---|---|
| Plexus | ✅ diimplementasikan | Titik + garis penghubung bergerak, denyut, garis tengah putih; partikel menjauhi pointer saat disentuh (posisi mouse ImGui, yang diisi touch bridge §1 lapis B) |
| Bubbles | ✅ diimplementasikan | Gelembung naik + goyang sinus, highlight arc putih |
| Hex | ✅ diimplementasikan | Grid hexagon berdenyut (scan sinus); jumlah sel dibatasi ~600 supaya layar HP tinggi tetap murah digambar |
| Clean | ✅ diimplementasikan | Glow radial (aurora) saja, tanpa partikel |
| Matrix | ✅ diimplementasikan, dengan batasan | Hujan karakter nyata, TAPI hanya subset ASCII dari `MATRIX_CHARS` (`01XZ#$%*+23456789`) — font bawaan Roboto tidak punya glif katakana, jadi karakter katakana akan jadi kotak tofu bila dipaksakan. Perlu font monospace ber-glif CJK untuk hujan katakana penuh (belum dibundel) |
| Synth | ✅ diimplementasikan, versi sederhana | Grid perspektif + matahari + siluet gunung + pita glow horizon; tanpa gradasi shader (diganti strip multi-warna + lingkaran konsentris) |
| Lightning | ✅ diimplementasikan, versi sederhana | Maks 4 petir acak (utama + cabang), fade halus, kilat putih sesekali |

**Batasan jujur (yang TIDAK bisa di ImGui, dan penggantinya):**
- `Paint.setShadowLayer` (glow Android) → diganti menggambar bentuk
  yang sama berulang kali dengan alpha menurun (aurora: 10 cincin
  konsentris, alpha `(1-r/R)²`).
- `SweepGradient` (rainbow berputar) → hue dihitung per-partikel /
  per-segmen dari sudut + waktu (`SpinColor`, sama rumusnya dengan
  NetView `getSpinColor`).
- `LinearGradient` shader → `AddRectFilledMultiColor` (gradasi vertikal
  4 sudut; atas = bg 10% ke hitam, bawah = 85% ke hitam, sama seperti
  `rebuildBgColors`).
- `NetView.setTouch()` → posisi mouse ImGui saat pointer ditekan;
  kalau tidak ada pointer, partikel hanya melayang (tidak ada repulsi
  palsu).
- Partikel NetView diinisialisasi di ruang 1000×1000 terlepas dari ukuran
  layar (bug kecil referensi) → di sini diinisialisasi dalam piksel
  layar sebenarnya; radius repulsi & jarak Plexus diskalakan ke layar.

### 10.3 Border style

`AnimatedBg::BorderColor(time, accent, alpha)` ditulis ke
`style.Colors[ImGuiCol_Border]` tiap frame di `internalDrawMenu`
(ImGui tidak punya slot border animasi). Static = aksen tema, RGB =
hue berputar mulus, Pulse = alpha bernapas (sinus), None = transparan.
**Comet & Gradient hanya pendekatan:** border jendela ImGui adalah
satu warna solid — tidak bisa membawa sweep gradient / kepala komet
yang berjalan di sekeliling bingkai seperti NetView. Comet didekati
dengan denyut alpha cepat, Gradient dengan drift hue lambat. Kalau
user mau Comet/Gradient yang benar, butuh menggambar bingkai sendiri
di foreground draw list (4 sisi + segmen gradasi) — belum dibuat,
dicatat sebagai pekerjaan lanjutan, bukan diklaim sudah ada.

### 10.4 Kontrol Settings (snippet untuk parent — Main.cpp)

Combo Theme yang sudah ada menampilkan 12 preset tanpa perubahan
(generik atas `Preset::Count`). Kontrol tambahan yang perlu ditambah
di Settings (di bawah combo Theme, dalam collapse "Background & Warna"
supaya Settings tetap rapih, §9.1) — lihat snippet persis di laporan
handoff agent tema 30 Nov 11:36 WIB: combo warna aksen + BG base
(hanya saat preset Custom), combo style bg / mode warna / border,
slider speed (1–10) / density (0–100) / glow (0–10), toggle animasi,
dan load/save config (`customAccent`, `customBgBase`, `bgStyle`,
`bgColorMode`, `bgBorderStyle`, `bgSpeed`, `bgDensity`, `bgGlow`,
`bgEnabled`). Sampai snippet itu diintegrasikan, preset baru sudah
bisa dipilih dari combo Theme dan background mengikuti preset secara
otomatis; penyesuaian manual (aksen custom, speed, dsb.) belum ada
UI-nya.

### 10.5 Verifikasi

- Host syntax check (g++ 13.3, `-std=c++20 -Wall -fsyntax-only`):
  `Menu/Theme.cpp` ✅, `Menu/AnimatedBg.cpp` ✅, `Menu/ImGui.cpp` ✅.
  Header Android (`jni.h`, `android/log.h`, `EGL/egl.h`,
  `GLES3/gl3.h`, `dobby.h`) diganti stub minimal di `/tmp/host-stubs`
  hanya untuk cek ini — **bukan** build Android sungguhan. Build CI +
  verifikasi visual di HP (tiap preset + tiap style bg, portrait +
  landscape) **tetap perlu** sebelum diklaim selesai.
- File referensi `.java` TIDAK disalin ke proyek (keputusan §10 atas).
- **Tidak ada link Telegram yang ditambahkan** di mana pun (user
  11:36 WIB menghapusnya dari menu/mockup/brief; ketentuan ini hanya
  untuk menu Libtool, bukan proyek dialog IkanPauus).
- Kode tema murni UI (tidak menyentuh IL2CPP / memori / thread game),
  jadi tidak menambah risiko terhadap target stabilitas 30 Nov 11:39
  WIB (support semua game Unity tanpa crash); `AnimatedBg::Draw`
  punya guard null draw list, ukuran nol, dan clamp dt.

## 11. PERBAIKAN AUDIT KESENJANGAN (30 Nov 11:53 WIB)

Audit dilakukan saat rebuild berjalan, jadi sebagian temuan membaca
snapshot lama — tiap item diverifikasi ulang ke kode terbaru sebelum
diklaim diperbaiki.

### 11.1 P0 — sudah diperbaiki

- **B1 (picker AGENTS.md mati total): SUDAH DIPERBAIKI SEBELUM AUDIT.**
  Audit membaca snapshot 11:47–11:52 WIB; saat diverifikasi ulang,
  `pickAgentsMd` + `onActivityResult` sudah ada di MainActivity dan
  bridge `WithMainActivity("pickAgentsMd", …)` sudah tersambung.
  Cacat yang sama pada `AiAgentConfig.pickLocalBinary` (request
  `0xA101`, tanpa handler) masih ada saat itu — lalu DIBATALKAN
  seluruhnya oleh keputusan §12 (AI lokal tidak perlu, lihat §12.1).
- **B2 (installer opencode terputus dari native): DIPERBAIKI.**
  Native kini membaca path binary lewat bridge JNI
  `AiAgent::GetOpencodePathFromJava()` (via `WithAiAgentConfig` →
  `AiAgentConfig.getOpencodePathFromNative`) dan
  `EffectiveOpencodePath(cfg)` dipakai di 3 situs: `DiscoverModels`,
  `RunHeadless`, `IsOpencodeInstalled`. Urutan: `cfg.opencodePath` →
  Java prefs → default `<dataPath>/opencode/opencode`.
- **B3 (WriteOpencodeJson tidak pernah dipanggil): DIPERBAIKI — lalu
  DIPULIHKAN PENUH oleh §12.** Sempat dibatalkan oleh kesalahpahaman
  11:58 WIB; keputusan benar 12:02 WIB (§12) mengharuskan
  `WriteOpencodeJson` dipanggil dari `SaveConfig` supaya provider
  custom tertulis ke `opencode.json`.
- **A4 (retry/reset Esp::GetResolved): DIPERBAIKI.** `Esp` kini punya
  `Resolved` + `retryCount`/`lastTryTime`; `GetResolved()` retry bila
  camera/w2s hilang (maks 5×, ≥5 detik antar percobaan);
  `ResetResolved()` baru; tombol "Coba lagi (retry resolve)" di
  `DrawSettings()`. **Koreksi saat verifikasi akhir 30 Nov 12:20 WIB:**
  definisi `ResetResolved()` sempat tertulis di dalam anonymous
  namespace di `Tool/Esp.cpp` sementara deklarasinya ada di `Esp.h`
  — dua fungsi berbeda, pemanggilan di `DrawSettings()` jadi ambigu
  dan gagal compile (juga di NDK, bukan artefak host). Sudah
  diperbaiki koordinator: definisi dipindah ke level namespace `Esp`
  (di luar anonymous namespace), `Resolved`/`GetResolved()` tetap
  internal; `Tool/Esp.cpp` kini lolos syntax check host.

### 11.2 P1 — sudah diperbaiki

- **B8 (`g_Methods.front()/back()` tanpa guard): DIPERBAIKI.**
  `on_init` (§4.1 audit Unity) kini mengecek `Il2cpp::Init()` false →
  demo mode + `MissingApiCount()`, `EnsureAttached()` gagal → demo
  mode, guard `Assembly-CSharp` null, dan guard `g_Methods` kosong
  sebelum dipakai.
- **B4 (ProGuard tidak terpasang): DIPERBAIKI.** `app/build.gradle`
  blok release kini punya `proguardFiles
  getDefaultProguardFile('proguard-android-optimize.txt'),
  'proguard-rules.pro'`; `proguard-rules.pro` ditulis ulang (keep
  semua class Java yang dipanggil native + `native <methods>` +
  SourceFile/LineNumberTable). `@Keep` ditambahkan ke
  `ClipboardHelper` (kedua method) dan `AgentsMdPicker` (class).
- **A1 (HTTP client native untuk chat Custom/Local): DIPERBAIKI —
  lalu DIBATALKAN oleh §12.** Bridge `HttpGet`/`HttpPostJson` via
  `AiAgentConfig` (HttpURLConnection, connect 15 dtk, read 30 dtk GET
  / 120 dtk POST) sempat dibuat untuk chat custom; setelah keputusan
  12:02 WIB, `HttpPostJson` + chat custom dihapus, `HttpGet` TETAP
  karena dipakai "Fetch from endpoint" di dialog Add Custom Provider.
- **A2+B10 (flag Thinking tidak diteruskan): DIPERBAIKI.**
  Thinking diteruskan ke `opencode run` via `--variant` (Off = tanpa
  flag, Low→low, Medium→medium, High→high). Terverifikasi terhadap
  dokumentasi resmi OpenCode CLI
  (https://dev.opencode.ai/v1/docs/cli/ — flag `--variant`:
  "Model variant (provider-specific reasoning effort)",
  `--thinking`: "Show thinking blocks", `--dir`: "Directory to run
  in", `--model`/`-m`, `--auto"). Nilai variant umum:
  minimal/low/medium/high/max (provider-specific).
- **A3 (SAF picker script .lua): DIPERBAIKI.** `LuaScriptPicker.java`
  baru (SAF text/*, request `0xA103`, copy ke
  `getFilesDir()/lua-scripts/<nama>.lua`, JNI `setLuaScriptPath` →
  `TakePickedLuaPath()` tiap frame di tab Lua); MainActivity
  meneruskan `onActivityResult` ke picker ini.

### 11.3 Butuh uji HP (dicatat jujur, bukan diklaim jalan)

- **B9:** flag `--dir` opencode 2.4.2 terdokumentasi resmi (lihat
  §11.2 A2), BELUM terverifikasi terhadap biner 2.4.2 di HP
  (`opencode run --help` di HP).
- **B7:** Chams hanya bisa manual dan BELUM teruji di game nyata.

### 11.4 P2 — sisa (bila sempat, kalau tidak tetap di sini)

- A5 toggle off split layout; A6 UI bgAlpha (slider bgAlpha SUDAH
  ditambahkan di Main.cpp + load di draw_thread — selesai);
  A7 border Comet/Gradient sungguhan (lihat §10.3 — baru pendekatan);
  A8 skeleton tulang asli via `Animator.GetBoneTransform`;
  B5 Capstone kondisional; B6 preset auto-detect tambahan (ammo,
  cooldown, timer, XP, stamina, dsb.); B12 Demo Lua hanya `tool.log`
  (by design — biarkan); B13 komentar TODO usang (bersihkan);
  Bagian D dead code (16 fungsi C++ 0 call-site,
  `HookerData::Hooker`/`Tracer` tanpa implementasi, `Menu/Icons.cpp`
  utuh tak terpakai — `DrawTabIcon` 0 caller, 15 method Java mati,
  header tanpa include sendiri). Dead code ini TIDAK dibersihkan
  dalam rebuild ini supaya tidak merusak sesuatu yang belum tentu
  mati di semua jalur (mis. dipanggil via refleksi/JNI).

## 12. ADD CUSTOM PROVIDER — KEPUTUSAN BENAR (30 Nov 12:02 WIB)

### 12.1 Koreksi dari kesalahpahaman 11:58 WIB

Pesan user 11:58 WIB (dengan screenshot OpenCode "Add a custom
provider") sempat ditafsirkan sebagai: "JANGAN buat Add custom
provider; chat custom/local sederhana saja (Base URL + API key +
Model langsung di collapse)". Tafsir itu SALAH. Koreksi user
12:02 WIB, dalam kata-katanya sendiri: **"ai local tidak perlu dan
kau buat add custom provider seperti di gambar"**. Maka yang berlaku:

1. **AI LOCAL TIDAK PERLU** — fitur chat custom/local langsung
   (tiga kolom Base URL + API key + Model di collapse, dieksekusi
   langsung) DIBATALKAN dan dihapus: combo "Mode", collapse
   "Custom / Bebas", baris binary lokal (picker `0xA101`),
   `ProviderKind`, cabang custom di `DiscoverModels`/`RunHeadless`,
   `HttpPostJson`, `BuildChatJsonBody`, `BuildCurlChatCommand`,
   bridge API key tunggal (`Save`/`Has`/`GetApiKeyToJava`).
2. **ADD CUSTOM PROVIDER DIBUAT**, seperti screenshot OpenCode yang
   dikirim user 30 Nov 11:57 WIB.

Keputusan 11:58 WIB yang dibatalkan ini JANGAN dipakai lagi sebagai
rujukan; MEMORY.md sudah diperbarui ke keputusan 12:02 WIB.

### 12.2 Alur yang dibuat (seperti screenshot OpenCode)

- Tab AI Agent punya seksi **"Your providers"**: daftar provider
  yang sudah ditambah. Tiap baris: nama, tipe (OpenAI-compatible /
  Anthropic), jumlah model, key ter-mask, URL, tombol Hapus.
  Contoh di screenshot: provider "HideAi", OpenAI-compatible,
  jumlah model, key ter-mask, URL.
- Tombol **"Add a custom provider"** → dialog berisi:
  - **Name** (teks, wajib, unik);
  - pilihan tipe **OpenAI-compatible / Anthropic**;
  - **Base URL**;
  - **API key** (optional for local servers);
  - **Models** — tombol **"Fetch from endpoint"** (GET
    `{baseUrl}/models`, parse daftar model) + input model id manual
    dengan tombol **+** (contoh: `llama3.1`) + daftar model dengan
    tombol × hapus per model;
  - tombol **Cancel / Save** (validasi: nama unik + baseUrl tidak
    kosong).
- **Model dari provider yang ditambah muncul di model picker AI
  Agent** sebagai `<provider>/<model>` (mis. `HideAi/llama3.1`).

### 12.3 Pemetaan ke opencode.json (B3 dipulihkan)

Konfigurasi provider ditulis ke `opencode.json` supaya opencode
bisa memakainya; `WriteOpencodeJson` HARUS dipanggil dari
`SaveConfig` (perbaikan B3). Pemetaan per tipe — BENTUK NATIF 2.x
(koreksi AUDIT-OPENCODE P0-3, 30 Nov 16:40 WIB; diverifikasi dari
dok resmi dev.opencode.ai/docs/providers + skema
opencode.ai/config.json — Config.ProviderEncoded hanya mengenal
canonical/name/env/package/compatibility/settings/headers/body/
models; bentuk `npm`/`options` di bawah adalah bentuk 1.x dan
SUDAH TIDAK dipakai lagi):

- Tipe **Anthropic**: `"package": "@opencode/ai/providers/anthropic"`.
- Tipe **OpenAI-compatible**: `"package": "@opencode/ai/providers/openai-compatible"`.
- Tiap provider: `"name": "<nama>"`, `"env": ["LIBTOOL_AI_API_KEY"]`,
  `"settings": { "baseURL": "<baseUrl>" }`, `"models": { "<id>": {} }`.
- `baseURL` di `settings`: untuk OpenAI-compatible HARUS berakhir
  `/v1` (contoh dok resmi: `https://llm.acme.example/v1`); untuk
  Anthropic TANPA `/v1` (package menambahkan `/v1/messages`
  sendiri). JANGAN tambahkan `/chat/completions` ke baseURL.
- Top-level `"model": "<provider>/<model>"` untuk model terpilih.
- **API key TIDAK ditulis ke opencode.json** — hanya deklarasi
  `"env": ["LIBTOOL_AI_API_KEY"]`. Key asli disimpan di SharedPreferences
  Java per-provider dan diteruskan ke `opencode run` sebagai env
  `LIBTOOL_AI_API_KEY` (prefix pada pemanggilan, jangan tulis ke
  file/log). Keterbatasan jujur: key sempat terlihat di process
  list saat proses berjalan.
- `DiscoverModels` membaca provider custom dari `cfg.providers` +
  tetap membaca `opencode.json` (`ParseOpencodeJsonModels`).

### 12.4 Status implementasi (selesai 30 Nov 12:20 WIB)

File yang diubah (5):

- `Tool/AiAgent.h` — baru: `enum ProviderType
  { OpenAiCompatible, Anthropic }`, `struct CustomProvider { name,
  type, baseUrl, models }`, `Config.providers`, `ProviderTypeLabel()`,
  `FindProvider()`, `FetchModelsFromEndpoint(baseUrl, apiKey)`,
  bridge per-provider `Save/Get/Has/DeleteProviderApiKeyInJava(name,
  …)`. Dihapus: `ProviderKind`, `Config.kind/baseUrl/localBinaryPath`,
  overload `DiscoverModels(cfg, apiKey)` / `RunHeadless(..., apiKey)`,
  `Save/Has/GetApiKeyToJava`, `HttpPostJson`,
  `BuildCurlChatCommand`, `Set/LocalBinaryPath`,
  `PickLocalBinaryViaJava`. `BuildCurlModelsCommand(baseUrl, apiKey)`.
- `Tool/AiAgent.cpp` — `LoadConfig`/`SaveConfig`: `providers`
  disimpan di `ai_agent.json`; field legacy `kind` (termasuk 2 =
  LocalServer), top-level `baseUrl`/`localBinaryPath` diabaikan saat
  load. `SaveConfig` memanggil `WriteOpencodeJson` (B3 dipulihkan).
  `WriteOpencodeJson`: bentuk `providers` jamak NATIF 2.x, `package`
  `@opencode/ai/providers/anthropic` /
  `@opencode/ai/providers/openai-compatible`,
  `env: ["LIBTOOL_AI_API_KEY"]`, `settings.baseURL` = ProviderBaseUrl(p)
  (/v1 hanya untuk OpenAI-compatible), tanpa `/chat/completions`,
  `models: {id:{}}`; tanpa provider → opencode.json minimal yang valid;
  gagal buka file → return false, file lama dibiarkan.
  `DiscoverModels(cfg)`: `opencode models` + `opencode.json` + tiap
  `cfg.providers` (GET `{baseUrl}/v1/models`, key dibaca in-memory per
  provider), model tampil sebagai `<provider>/<model>`.
  `FetchModelsFromEndpoint`: `HttpGet` via bridge dulu, fallback curl
  via popen + `ParseOpenAiModelsJson`;
  error lewat `LastDiscoverError()`. `RunHeadless` opencode-only:
  bila model = `<provider>/<model>`, key provider itu dibaca
  in-memory dan diteruskan sebagai `LIBTOOL_AI_API_KEY='<key>'`
  (shell-quoted) di depan `opencode run`; Thinking tetap `--variant`.
  `BuildChatJsonBody` + cabang custom dihapus.
- `Main.cpp` — bridge baru per-provider (`set/get/has/
  clearProviderApiKeyFromNative` via `WithAiAgentConfig`, pola sama
  seperti `GetOpencodePathFromJava`); `HttpPostJson` dan
  `PickLocalBinaryViaJava` dihapus; JNI `setLocalBinaryPath` dihapus.
  UI tab AI Agent: combo "Mode" + collapse "Custom / Bebas"
  (termasuk baris binary lokal) dihapus; diganti seksi "Your
  providers" (nama, tipe, jumlah model, key ter-mask `••••1234` /
  `not set`, URL, tombol Delete konfirmasi 2-klik — hapus provider +
  hapus key-nya + bersihkan `cfg.model` bila memakai provider itu)
  dan tombol "Add a custom provider" → `BeginPopupModal` (Name, Type
  combo, Base URL, API key password + "optional for local servers",
  Models: "Fetch from endpoint" + input id manual dengan "+" +
  daftar model dengan "×"; validasi Save: nama kosong/duplikat,
  baseUrl kosong; saat Save: provider disimpan, key via bridge,
  `SaveConfig` otomatis tulis opencode.json, buffer key
  di-`memset`). Model picker (combo + ketik manual) dipindah ke tab
  utama; "Discover Models" kini tanpa key; "Run agent" memanggil
  `RunHeadless` 3-arg.
- `AiAgentConfig.java` — baru: key per-provider di SharedPreferences
  (`provider_key_<name>`) + statics `@Keep` `set/get/has/
  clearProviderApiKeyFromNative`. Dihapus: API key tunggal,
  `httpPostJsonFromNative`, seluruh fitur binary lokal
  (`PICK_LOCAL_AI_BINARY` 0xA101, `pickLocalBinary`,
  `setLocalBinaryPath`, `onActivityResult`, `importLocalBinary`,
  pref `KEY_LOCAL_BINARY`), plus pref mirror mati
  (`setBaseUrl/getBaseUrl`, `setModel/getModel`,
  `setProviderKind/getProviderKind`). `httpGetFromNative` +
  `getOpencodePathFromNative` + AGENTS.md tetap. Komentar usang di
  `AgentsMdPicker.java:101` yang merujuk `importLocalBinary()`
  dibersihkan koordinator saat integrasi.
- `MainActivity.java` — dihapus: forward `pickLocalBinary` + baris
  dispatch `AiAgentConfig.onActivityResult(...)`.

Demo (`Tool/DemoMode.cpp/.h`, lihat laporan agent demo): tab AI demo
punya Thinking + picker AGENTS.md + seksi Providers demo (contoh
"HideAi", model `HideAi/llama3.1` / `HideAi/qwen2.5-coder`) +
dialog "Add a custom provider" demo berlabel "Demo — tidak
disimpan"; ESP rainbow demo (`colorMode`/`rainbowSpeed`,
`DemoRainbowColor` cermin `Esp::RainbowColor`); Tools Options demo
(sort A–Z, hanya favorit, sembunyikan class sistem — `hideSystem`
sengaja tidak memfilter apa pun karena semua class demo
ber-namespace `Demo.*`).

Verifikasi akhir koordinator (host syntax check, g++ 13.3 /
gcc / javac JDK 17, stub di `/tmp/lt-stub-new` + `/tmp/lt-keep`):
`Tool/AiAgent.cpp`, `Tool/DemoMode.cpp`, `Tool/Esp.cpp`,
`Tool/ClassesTab.cpp`, `Menu/Theme.cpp`, `Menu/AnimatedBg.cpp`,
`Menu/Icons.cpp`, `Menu/ImGui.cpp`, `Tool/Tool.cpp`,
`Tool/Unity.cpp`, `Tool/Patcher.cpp`, `Tool/Disassembler.cpp`,
`Tool/Frida.cpp`, `Tool/LuaRunner.cpp`, `Tool/ModMenuGenerator.cpp`,
`Il2cpp/Il2cpp.cpp`, `Il2cpp/il2cpp-class.cpp` ✅; `Il2cpp/xdl/*.c`
(gcc, `-D_GNU_SOURCE`, `-include api-level.h` — bionic
menyediakan `__ANDROID_API_*` + `O_CLOEXEC` + `dl_phdr_info`
lewat sys/cdefs.h, glibc host tidak) ✅; `Main.cpp` hanya 2 error
artefak host-JNI yang sudah ada (AttachCurrentThread `JNIEnv**`
vs `void**` baris 95 + 189 — benar di NDK); Java (8 file) ✅
(hanya note deprecation pre-existing di MainActivity). Full Gradle
build TIDAK bisa di VM (tanpa NDK) — CI GitHub Actions yang
membuktikan.

Belum terverifikasi (jujur): `--dir`/`--variant` vs biner opencode
2.4.2 di HP; fetch model + Run provider custom terhadap endpoint
live (OpenAI-compatible maupun api.anthropic.com) belum diuji —
header Anthropic + normalisasi /v1 sudah diperbaiki di kode
(lihat §12.5), tapi bukti ujung-ke-ujung tetap butuh HP; key
provider sempat terlihat di process list selama `opencode run`
jalan (keterbatasan array `env` natif 2.x yang diketahui — key
tidak pernah ditulis ke file/log); perilaku runtime dialog (popup,
fetch, delete) belum diuji di HP.

### 12.5 Koreksi audit opencode (AUDIT-OPENCODE, 30 Nov 16:34 WIB)

- **P0-2 — "Fetch from endpoint" tidak menambah /v1: DIPERBAIKI.**
  `FetchModelsFromEndpoint()` kini memakai `NormalizeModelsBaseUrl()`
  (tambah `/v1` bila belum ada, untuk SEMUA host) sebelum GET
  `/models` — di jalur bridge Java maupun fallback curl. KOREKSI
  30 Nov 16:40 WIB terhadap saran awal audit ("pakai ProviderBaseUrl,
  kecuali api.anthropic.com"): ProviderBaseUrl mengembalikan
  api.anthropic.com TANPA /v1 karena SDK Anthropic menambahkan
  /v1/messages sendiri — tapi URL FETCH harus lengkap
  (`api.anthropic.com/v1/models` adalah endpoint asli Anthropic);
  tanpa /v1 fetch Anthropic tetap 404. `ProviderBaseUrl()` sendiri
  kini sadar tipe: /v1 hanya untuk OpenAI-compatible, tidak untuk
  Anthropic (host custom Anthropic sebelumnya salah dapat /v1).
- **P1-4 — Fetch Anthropic pakai header salah: DIPERBAIKI.**
  `FetchModelsFromEndpoint(baseUrl, key, anthropic)` →
  `HttpGet(url, key, anthropic)` → `AiAgentConfig.httpGetFromNative(ctx,
  url, key, anthropic)`: bila `anthropic=true`, Java mengirim
  `x-api-key` + `anthropic-version: 2023-06-01`, bukan Bearer; fallback
  curl juga memakai header yang sama. Dialog "Add a custom provider"
  meneruskan `dlgType == 1`; `DiscoverModels` meneruskan
  `p.type == ProviderType::Anthropic`. Catatan di atas soal "fetch bisa
  gagal" sudah tidak berlaku untuk headernya — yang tersisa: belum
  terverifikasi terhadap endpoint Anthropic live.
- **P0-3 — Verifikasi `{env:LIBTOOL_AI_API_KEY}` vs 2.4.2: DIVERIFIKASI
  DARI DOKUMEN RESMI, LALU BENTUKNYA DIRANCANG ULANG.**
  (a) Mekanisme `{env:...}` sendiri DIDUKUNG opencode (dok resmi +
  banyak integrasi independen: Browserless, AskSage, Krallo) — tapi
  itu bukan pertanyaan yang tepat. (b) Temuan yang lebih besar:
  `WriteOpencodeJson` lama menulis HIBRIDA — kunci jamak 2.x
  `providers` + field 1.x (`npm`, `options.apiKey: "{env:...}"`).
  Skema resmi opencode.ai/config.json (`Config.ProviderEncoded`,
  `additionalProperties: false`) HANYA mengenal
  canonical/name/env/package/compatibility/settings/headers/body/
  models — `npm`/`options` TIDAK ADA di skema 2.x, dan compat layer
  V2 hanya menjamin bentuk 1.x UTUH (kunci tunggal `provider`),
  bukan hibrida. Provider custom berisiko DIABAIKAN DIAM-DIAM oleh
  2.4.2 (inilah "risiko terbesar" yang dimaksud audit).
  (c) RANCANG ULANG (30 Nov 16:40 WIB): `WriteOpencodeJson` kini
  menulis bentuk NATIF 2.x — `env: ["LIBTOOL_AI_API_KEY"]`,
  `package: "@opencode/ai/providers/openai-compatible"` /
  `"@opencode/ai/providers/anthropic"`,
  `settings.baseURL: ProviderBaseUrl(p)` — tanpa `npm`/`options`/
  `apiKey` sama sekali. `RunHeadless` tidak berubah (sudah memasang
  `LIBTOOL_AI_API_KEY` di environment saat run — persis yang
  dibutuhkan array `env`). Sisa yang belum terverifikasi: Run +
  `opencode models` terhadap binary 2.4.2 live di HP (provider harus
  muncul di daftar model).
- **P1-7 — KEPUTUSAN inject mode: SALIN MANUAL TETAP (opsi a).**
  Tanpa salin manual, Run agent di game tidak menemukan binary — dan
  itu DIBIARKAN begitu, sudah didokumentasikan di UI. Alasan: proses
  game tidak punya Activity (tidak ada Java bridge) dan tidak bisa
  melihat folder aplikasi APK (UID berbeda, tanpa root); otomatisasi
  lintas proses hanya mungkin dengan (i) membundel opencode ±270 MB ke
  APK (APK membengkak, unduhan user membengkak) atau (ii) root/adb
  (di luar jangkauan alat ini). Teks "salin manual" di UI BENAR dan
  tetap diperlukan — bukan bug yang tertinggal.

## §13 — Ronde perbaikan uji HP pertama (30 Nov 14:09–14:28 WIB, 5 screenshot)

### Bug 1 — Crash tema Hexagon / Clean Minimalist / beberapa warna (P0)
Audit statis 12 preset + 7 style TIDAK menemukan satu pemicu crash
deterministik pada matematika Hexagon/Clean itu sendiri. Yang ditemukan dan
dikeraskan: `Lighten`/`Darken`/`Mix` cast float→uint32 tanpa clamp (UB)
→ `Clamp01`/`ClampChan` (`Menu/Theme.cpp:64-113`); cast int→`Preset`
tanpa validasi → fallback Royal Violet (`:348-375`); `kPresetNames[]`
tanpa guard di combo → clamp 0–11 (`Main.cpp:~1218`); `ConfigGet<T>`
melempar bila tipe JSON salah → try/catch + default (`Main.cpp:1608-1635`);
`DrawHex` loop tanpa guard → rect finite, `r` clamp [16,90], grid cap
256×256 (`Menu/AnimatedBg.cpp:354-420`); `DrawMatrix` font null +
vektor kolom → guard null + cap 512 (`:~440-480`); `Draw` rect/dt/time
non-finite → normalisasi tiap frame, `bgAlpha` clamp [30,100]
(`:725-795`); `SpeedMul`/`GlowMul`/`NumDots` dari config tanpa clamp
(`:~124-145`, `Main.cpp:~1537-1555`); `SpinColor`/`BorderColor` hue NaN
→ clamp [0,1) (`:~150`, `:825`). **Uji HP tetap penentu.**

### Bug 2 — Warna custom/background tidak berubah (P0)
Tiga jalur putus: (1) `ApplyPresetFx` selalu menimpa `g_config.customColor`
→ kini hanya bila preset memakai `COLOR_CUSTOM` (`Menu/AnimatedBg.cpp:685-715`);
(2) warna custom background tidak pernah dipersist ("Session-only") → key
baru `bgCustomColor` int 0xRRGGBB (`Main.cpp:1295-1315`, `:1558-1569`);
(3) kontrol aksen/bg dasar hanya muncul bila preset == Custom + teks
penjelasan terpotong → kontrol selalu terlihat; memilih warna otomatis
pindah ke preset Custom (`switchToCustom`, persist `themePreset`) sehingga
langsung diterapkan live; teks diganti `TextWrapped` (`Main.cpp:1317-1380`).
Konsekuensi disengaja: memilih warna dari tema apa pun mengganti tema
menjadi Custom (seluruh palet ikut berubah, bukan hanya aksennya).

### Bug 3 — Border jendela terlalu tipis (P1)
Akar: `WindowBorderSize = 1.0f` + `borderAlpha` Royal Violet 0.20, dan
`ScaleAllSizes()` tidak men-scaling border. Perbaikan: `WindowBorderSize`
1.0 → 3.0f, Child/Popup 1.0 → 2.0f (`Menu/Theme.cpp:530-532`); Royal
Violet `borderAlpha` 0.20 → 0.60 (`:218`); `BorderColor` floor alpha
efektif 0.35 kecuali `None` (`Menu/AnimatedBg.cpp:825-895`); rect border
eksplisit 3px di `draw_thread` setelah `Begin` (`Main.cpp:495-508`).
Hacker Matrix tetap tanpa border (`BORDER_NONE`, by design).

### Bug 4 — Installer opencode gagal di HP (P0)
Tarball asli `cli-linux-arm64-2.4.2.tgz` (123 MB, SHA-512 cocok) hanya
punya 2 entry: `package/package.json` dan `package/bin/opencode`
(269.667.320 byte, ELF aarch64). `extractTgz()` lama men-strip `package/`
lalu menulis apa adanya → binary mendarat di `<dest>/bin/opencode`,
sementara `installAsync()` memeriksa `<dest>/opencode`. Perbaikan
(`OpencodeInstaller.java:198-267`): `extractTgz()` mengembalikan `File`,
tiap regular file dinilai `binaryScore()` dari basename di kedalaman mana
pun (`opencode` persis > `opencode-*` > `cli`, executable menang),
kandidat ditulis langsung ke `<dest>/opencode`; bila tidak ada kandidat,
error menyebut entry yang ditemukan (maks. 8 nama + total). Terverifikasi
host terhadap tarball asli (byte-identik, SHA-256 sama dengan `tar` sistem,
`canExecute()` true; tarball tanpa binary → error diagnostik; layout
alternatif `opencode-linux-arm64` → dinormalisasi). Lokasi B2 tidak
diubah: binary tetap `getExternalFilesDir()/opencode/opencode`.

### Bug 5 — Split layout tidak ada di tab Tools (P1)
Gate lama `lebar konten >= 700px` (`Tool/ClassesTab.cpp:1970`); jendela
portrait ~662px → konten ~640px → split tidak pernah aktif. Perbaikan:
threshold 480px (`:1992`); rasio adaptif `< 700px → 42/58`, `>= 700px →
38/62` (`:1691`); toggle `Split layout (list | detail)` di panel Options
(`:1659`) + checkbox `Split` di baris atas tab (`:1839`), persist di
`class_tabs.json` (sudah ada). Fallback vertikal tidak disentuh.

### Bug 6 — Warna tool/ESP aman + RGB (P1)
`Vec4FromJson` clamp [0,1] + non-finite → fallback (`Tool/Esp.cpp:47-70`);
`RainbowColor` guard `isfinite` untuk `rainbowSpeed` + float geometri
(`:144-155`). Rainbow ESP terverifikasi sampai ke gambar: `RainbowColor`
→ satu `rainbowCol` per frame → FOV circle, snap line, box, skeleton
(`:538-543`). Chams dapat mode rainbow (visible hue berjalan, in-wall
hue +180°) + UI + persist `chamsRainbow`/`chamsRainbowSpeed`
(`Tool/Chams.h:60-62`, `Tool/Chams.cpp:325-340`, `:115-119`,
`Tool/Esp.cpp:805-826`, `:157-164`, `:205-206`). Aksen tema dapat
pemilih RGB bebas `ColorEdit3 "Warna aksen RGB"` (preset Custom,
`Main.cpp:1354`). Catatan: `visibleColor`/`hiddenColor` di `Esp::Config`
di-load + di-save tapi tidak pernah dipakai di `Draw()` dan tidak ada
UI-nya — field mati, butuh keputusan desain sebelum difungsikan.

### Bug 7 — Keyboard tidak muncul saat mengetuk InputText (P1, 14:28 WIB)
Tiga lapis hilang: (1) override `onTouchEvent` di kedua wrapper tidak
memanggil super → fokus-saat-sentuh bawaan View tidak pernah jalan →
tambah `requestFocusFromTouch()` di ACTION_DOWN; (2) tidak ada
`InputConnection` → tambah `ImGuiInputConnection.java` (baru,
`BaseInputConnection` yang meneruskan commitText/setComposingText/
deleteSurroundingText/sendKeyEvent/performEditorAction ke native) +
`onCreateInputConnection` + `onCheckIsTextEditor()` di kedua wrapper;
(3) `io.WantTextInput` tidak pernah dibaca → `SyncKeyboardWithImGui()`
di `Main.cpp` (poll tiap frame di `onDrawFrame` setelah
`internalDrawMenu`, hanya pada transisi) memanggil
`MainActivity.showKeyboard`/`hideKeyboard` (baru, `@Keep`,
InputMethodManager) via `WithMainActivity`. Native: JNI
`onTextInput` (→ `AddInputCharactersUTF8`) + `onKeyEvent(keyCode,
action, unicodeChar)` (→ `AddKeyEvent` + `AddInputCharacter`,
pemetaan mengikuti `ImGui_ImplAndroid_KeyCodeToImGuiKey`, BACK tidak
pernah dikonsumsi). `FLAG_NOT_TOUCHABLE`/`FLAG_NOT_FOCUSABLE` memang
sudah dicabut di `startMenu()` ronde lalu — bukan penyebabnya.
`SOFT_INPUT_ADJUST_NOTHING` dipertahankan (resize akan merusak viewport
GL); keyboard dapat menutupi field di bawah — user bisa menggeser
jendela. Mode inject tidak tercakup (tidak ada Activity/IME di sana).

### Batasan yang diketahui (jujur)
Di mode demo (APK tanpa game), `ConfigSet`/`ConfigGet` di-guard karena
`Util::FileWriter` memanggil `Il2cpp::getDataPath()` di konstruktor
(crash tanpa game) — akibatnya tema/bg di demo TIDAK tersimpan
antar-restart (kembali ke Royal Violet + Plexus). Persistensi demo-mode
butuh jalur simpan Java-side — perlu keputusan, bukan perbaikan cepat.

### Verifikasi ronde ini
Host: `Theme.cpp`, `AnimatedBg.cpp`, `ImGui.cpp`, `Esp.cpp`,
`Chams.cpp`, `ClassesTab.cpp` g++ ✅; `Main.cpp` hanya 2 error artefak
host-JNI yang sudah dikenal (`AttachCurrentThread`, baris 95 + 237
setelah penambahan baris); `javac` 9 file Java ✅ (hanya note
deprecation pre-existing). Belum terverifikasi tanpa HP: crash tema di
HP, perubahan warna live di HP, border di HP, installer opencode di HP,
split portrait di HP, keyboard muncul + ketikan masuk di semua tab HP,
Chams rainbow di game, stabilitas Unity di game sungguhan.

## §14 — AUDIT & PERBAIKAN PALET WARNA (fix round 2, 30 Nov 15:04–15:30 WIB)

Pemicu: user 30 Nov 15:02 WIB — "warna tema banyak yang nabrak, bikin sakit
mata" (uji HP pertama, 5 screenshot 14:09–14:21 WIB). Workstream 2 dari fix
round 2. Hanya nilai warna yang diubah (tidak ada logika); `Main.cpp` tidak
disentuh — usulan untuk `Main.cpp` ada di §14.7, untuk `Esp.h` di §14.8.

### 14.1 Yang terlihat di 5 screenshot HP (nilai piksel terukur, bukan tebakan)

Warna flat diukur sebagai modus piksel (warna paling sering muncul) per area,
bukan rata-rata — JPEG + teks tidak menggeser angka ini lebih dari ±2:

- Bubble mode Rainbow (screenshot 14:09 WIB): hijau murni ~(32,192,32),
  magenta/ungu murni ~(160,16,192), cyan — spektrum penuh S≈100% V≈100%
  secara bersamaan di atas background gelap. Inilah "nabrak" yang paling
  menusuk mata: tiga hue jenuh penuh dalam satu layar.
- Aurora glow (screenshot 14:09 WIB, bawah layar): cakram halo magenta
  raksasa — `DrawAurora` warna Rainbow di pusat layar, alpha 25 × GlowMul.
- Border RGB (screenshot 14:16 WIB): tepi kanan jendela berkedip cyan
  terang; garis plexus kuning-zaitun di bawah jendela.
- Banner DEMO MODE: teks emas di atas pita cokelat-zaitun — terbaca, tapi
  pita memakai hue cokelat yang tidak ada di keluarga tema manapun.
- Window body terukur `#22262F` (34,38,47), title bar / collapsing header /
  tab aktif terukur `#803E4A` (128,62,74) — dusty rose / mauve-merah.
  Keduanya TIDAK cocok dengan nilai manapun di `Theme.cpp` head `a0e987d7`
  (Royal Violet: windowBg `#1D1629`, header `#2A2050`). Pencarian
  brute-force atas semua kombinasi (warna aksen × permukaan × alpha, dan
  `Mix(bg, accent, t)` untuk semua preset) tidak menemukan asal `#803E4A`
  — kombinasi terdekat adalah merah danger `#FF5C5C` pada alpha ~0,43 di
  atas panel (selisih 9). WindowBg `#22262F` sendiri persis sama dengan
  `Lighten(#0A0F18, 0.10)` = windowBg turunan preset berbasis Midnight Blue
  (Cyber Plexus / Neon Bubbles / Zeus Lightning), bukan Royal Violet.
  Kemungkinan: APK di HP adalah build round 1 (`3fecaf70`) yang
  `Theme.cpp`-nya tidak tersimpan di repo (tidak ada git) — nilainya tidak
  bisa dipulihkan dari VM. WindowBg `#22262F` sendiri nyaris persis
  `Lighten(#0A0F18, 0.10)` = `#22272F` (selisih 1 di kanal hijau, dalam
  noise JPEG) — yaitu windowBg turunan preset berbasis Midnight Blue
  (Cyber Plexus / Neon Bubbles / Zeus Lightning), bukan Royal Violet.

### 14.2 Aturan palet (berlaku untuk semua preset & style sejak ronde ini)

1. **Satu keluarga hue per preset.** Aksen, background animasi, dan border
   memakai SATU hue (atau analog dekat) — spektrum penuh hanya boleh
   muncul dalam versi yang dijinakkan (§14.5). Dua hue jenuh yang
   bertabrakan (mis. pink panas + hijau neon) tidak boleh tampil bersamaan.
2. **Kontras teks terukur, bukan kira-kira.** Dihitung programatik (WCAG:
   luminansi relatif, rasio `(L1+0.05)/(L2+0.05)`) untuk tiap preset,
   sebelum dan sesudah — tabel di §14.3. Target: teks isi ≥ 4,5:1, teks
   sekunder/redup ≥ 4,5:1, teks samar (hint/disabled) ≥ 3,0:1, aksen/emas/
   danger sebagai warna teks ≥ 3,0:1, teks di atas tombol/header
   hover/active ≥ 3,0:1. Border (komponen UI, 3px) ≥ 3,0:1 vs permukaan
   sebelahnya — kecuali dua pengecualian yang didokumentasikan di §14.3.
3. **Hierarki teks 4 tingkat harus tetap terbaca sebagai urutan.**
   `luminansi(faint) < luminansi(dim) < luminansi(secondary) < luminansi(text)`
   — menaikkan faint tidak boleh menyamai dim; tiap tingkat tetap
   terbedakan mata.
4. **Elevasi permukaan harus terbedakan.** `bg < windowBg < panel < raised`,
   dan `frame` (input) PALING GELAP (recessed), bukan sama dengan `raised`.
   Preset yang tadinya `windowBg == bg` dan `frame == raised` diperbaiki
   (§14.4) — jendela dan field input harus bisa dibedakan tanpa garis.
5. **Border harus kelihatan, bukan sekadar ada.** Border 3px + alpha saja
   tidak cukup kalau warna bordernya sendiri nyaris sama dengan background
   (tiga preset lama: 1,48–1,52:1 — praktis tak terlihat). Warna border
   dipilih supaya rasionya ≥ 3,0:1.
6. **Partikel & glow adalah latar, bukan bintang.** Saturasi spektrum
   dijinakkan (S 0,85→0,62, V 1,0→0,88), alpha isi bubble/garis/aurora
   diturunkan — animasi harus terasa di belakang menu, bukan berteriak
   di depan mata. Flash putih fullscreen dijinakkan.
7. **Warna fungsional tidak boleh hilang.** Merah = danger / behind-wall,
   hijau = visible / OK — hue-nya dipertahankan, hanya saturasinya
   dilembutkan. Aksen hitam (#000000) DILARANG sebagai pilihan aksen:
   aksen yang tak terlihat = tema tanpa aksen (diganti Slate, §14.6).
8. **Emas hemat.** `#FFD479` hanya highlight kecil (teks, ikon, banner
   DEMO) — tidak pernah fill tombol / permukaan besar. Emas + aksen lain
   yang sama-sama terang (mis. kuning `#FFEA00` di Hexagon) diterima hanya
   karena keduanya satu keluarga hue (kuning-emas).

### 14.3 Tabel kontras WCAG (teks/permukaan) — sebelum → sesudah

Dihitung dari nilai RGB persis di `Theme.cpp` (termasuk derivasi
`Lighten`/`Mix` yang sama seperti kode; warna border = komposit
`accent @ borderAlpha` di atas `windowBg`; teks-di-tombol = komposit wash
di atas `raised`). Target: isi ≥ 4,5:1, samar/UI ≥ 3,0:1, border ≥ 3,0:1.

| Preset | teks/win | sek/win | redup/win | samar/win | teks/panel | teks/header | aksen/win | border/win | teks/tombol-hover | teks/tombol-aktif |
|---|---|---|---|---|---|---|---|---|---|---|
| Royal Violet | 15,34 → 15,34 | 8,27 → 8,27 | 4,69 → 4,69 | **2,47 → 3,96** | 14,50 | 12,95 | 5,58 | 2,84 → **3,10** | 7,78 → 8,51 | 6,81 → 7,69 |
| Graphite Gold | 16,02 → 15,37 | 6,15 → 5,90 | 4,16 → **4,79** | **2,28 → 3,84** | 14,64 | 13,10 | 11,72 → 11,24 | **1,48 → 3,33** | 5,40 → 6,17 | 4,00 → 4,84 |
| Midnight Emerald | 16,48 → 15,91 | 6,15 → 5,93 | 3,93 → **4,74** | **2,28 → 4,02** | 14,88 | 13,51 | 12,06 → 11,64 | **1,52 → 3,41** | 5,41 → 6,10 | 3,95 → 4,78 |
| Ember Slate | 16,05 → 15,34 | 5,90 → 5,64 | 3,52 → **5,02** | **2,14 → 3,51** | 14,73 | 13,53 | 13,30 → 12,72 | **1,49 → 3,43** | 4,99 → 5,72 | 3,60 → 4,40 |
| Cyber Plexus | 15,01 | 8,85 | 4,74 | **2,34 → 3,95** | 12,32 | 11,69 | 9,76 | 2,41 → **3,95** | 4,45 → 4,86 | 4,38 → 4,96 |
| Hacker Matrix | 10,53 | 6,44 | 3,23 → **5,05** | **1,75 → 3,24** | 8,83 | 8,56 | 10,53 | 1,00 * | 3,10 → 3,41 | 3,00 → 3,39 |
| Neon Bubbles | 15,01 | 8,34 | 4,10 → **4,92** | **1,86 → 3,29** | 12,32 | 16,50 | 3,59 | **1,32 → 2,42** † | 8,12 → 8,30 | 8,93 → 9,28 |
| Clean Minimalist | 17,58 | 10,62 | 5,09 | **2,36 → 4,10** | 14,74 | 11,73 | 17,58 | 3,25 → **6,09** | 3,74 → 4,23 | 3,07 → 3,64 |
| Hexagon Sci-Fi | 17,58 | 11,47 | 5,60 | **2,53 → 4,18** | 14,74 | 12,79 | 14,25 | 2,82 → **5,10** | 4,24 → 4,79 | 4,05 → 4,68 |
| Retro Synthwave | 15,47 | 8,66 | 4,11 → **4,92** | **1,84 → 3,33** | 12,61 | 15,93 | 3,83 | **1,76 → 2,63** † | 7,87 → 8,11 | 8,57 → 8,87 |
| Zeus Lightning | 15,01 | 8,85 | 4,74 | **2,34 → 3,95** | 12,32 | 11,69 | 9,76 | 3,49 → **4,90** | 4,45 → 4,86 | 4,38 → 4,96 |
| Custom (Cyan + Midnight Blue) | 13,15 | 7,08 | 4,02 → **4,95** | **2,12 → 3,39** | 10,79 | 10,24 | 9,76 | 2,41 → **3,95** | 3,90 → 4,26 | 3,81 → 4,25 |

\* Hacker Matrix: border 1,00:1 disengaja — `BORDER_NONE` dari referensi
(tanpa border, bukan border tak terlihat). Bukan kegagalan.

† Dua pengecualian border yang TIDAK mencapai 3,0:1 dan alasannya:
Neon Bubbles 2,42:1 dan Retro Synthwave 2,63:1. Pink `#F50057` dan ungu
`#D500F9` adalah warna gelap menurut luminansi (kanal G≈0), jadi mencapai
3,0:1 butuh border hampir opak (alpha ≥ 0,9) — bingkai neon penuh yang
justru akan menusuk mata dan melanggar aturan 6. Pada 3px + rect border
ganda yang digambar `Main.cpp` (satu rect lagi warna sama di atas border
jendela), keduanya sudah jelas terlihat. Diterima sadar, dicatat di sini.

Temuan audit sebelum perbaikan: **teks samar (faint) GAGAL di semua 12
preset** (1,75–2,53:1 — hint/disabled nyaris tak terbaca); border GAGAL di
Graphite Gold / Midnight Emerald / Ember Slate (1,48–1,52:1) dan di empat
preset port (1,32–2,82:1); teks di atas tombol aktif nyaris gagal di Hacker
Matrix (3,00:1) dan Clean Minimalist (3,07:1). Sesudah perbaikan: semua
pasangan teks ≥ target; semua border ≥ 3,0:1 kecuali dua pengecualian † di
atas; hierarki faint < dim < secondary < text terjaga di semua preset
(diverifikasi programatik).

### 14.4 Perubahan per preset / style (lama → baru, file:baris)

`Menu/Theme.cpp` — hanya nilai warna (dan 2 mode warna di tabel preset):

- Pilihan aksen Custom, baris 24–28: `"Black" #000000` → `"Slate"
  #78909C` (aturan 7 — aksen hitam tak terlihat di tema gelap).
- Royal Violet, baris 222/226: faint `#5D5470` → `#7E7391`;
  `borderAlpha` 0,60 → 0,65.
- Graphite Gold, baris 236/240/249/250/252: windowBg `#0D1117` →
  `#11161D` (dulu = bg, tanpa split elevasi); frame `#1F2733` →
  `#12161D` (dulu = raised); dim `#6E7781` → `#7B848F`; faint `#484F58`
  → `#6B7480`; border `#2A3340` → `#5A6B80`.
- Midnight Emerald, baris 261/264/272/273/275: windowBg `#070D16` →
  `#0A121D`; frame `#16283A` → `#0C1826`; dim `#5F7285` → `#6E8296`;
  faint `#3D4E60` → `#63768A`; border `#1E3448` → `#546B84`.
- Ember Slate, baris 283/286/294/295/297: windowBg `#141210` →
  `#1A1712`; frame `#2B2620` → `#191512`; dim `#77695C` → `#94866F`;
  faint `#54493E` → `#7A6C5C`; border `#3A322A` → `#7A6A58`.
- Cyber Plexus, baris 316–317: faint `#4E6172` → `#71859A`;
  `borderAlpha` 0,35 → 0,55.
- Hacker Matrix, baris 325: dim `#007A40` → `#009E58`; faint `#004D28`
  → `#007A44`. Border tetap `None` (0,0).
- Neon Bubbles, baris 337–338: dim `#9A7E8C` → `#A88C9A`; faint
  `#5F4A55` → `#8A6E7D`; `borderAlpha` 0,35 → 0,75; **colorMode
  `Rainbow` → `Accent`** (§14.6).
- Clean Minimalist, baris 344–345: faint `#555555` → `#7A7A7A`;
  `borderAlpha` 0,35 → 0,55.
- Hexagon Sci-Fi, baris 351–352: faint `#5F5A3E` → `#837C58`;
  `borderAlpha` 0,35 → 0,55.
- Retro Synthwave, baris 363–364: dim `#9678AC` → `#A486B8`; faint
  `#5A4666` → `#866A96`; `borderAlpha` 0,50 → 0,75; **colorMode
  `Rainbow` → `Accent`** (§14.6).
- Zeus Lightning, baris 371–372: faint `#4E6172` → `#71859A`;
  `borderAlpha` 0,50 → 0,65.
- Custom (cabang `PaletteFor`, baris 409–410): dim `#8A8098` →
  `#9A90A8`; faint `#5D5470` → `#7E7391`; `borderAlpha` 0,35 → 0,55.
- Wash hover/active di `Apply()`, baris 516–517/522–523/552 (angka alpha
  adalah bagian dari warna): ButtonHovered 0,35 → 0,30; ButtonActive
  0,60 → 0,50; HeaderHovered 0,25 → 0,20; HeaderActive 0,45 → 0,35;
  TextSelectedBg 0,35 → 0,30. Alasan: aksen terang (putih/kuning) mengangkat
  tombol terlalu jauh ke arah aksen sehingga teks di atasnya jatuh ke
  ~3,0:1 (Clean Minimalist, Hacker Matrix).

`Menu/AnimatedBg.cpp` — hanya nilai warna/alpha (§14.5), baris 156/222/
309/345/349/355/357/420/655/852/871.

`Tool/Esp.cpp` baris 237 dan `Tool/Chams.cpp` baris 33–34/123–124
(§14.5). `Esp.h` TIDAK diedit (di luar wewenang file workstream ini) —
usulan di §14.8.

### 14.5 Desaturasi Rainbow & partikel (sumber utama "sakit mata")

Satu prinsip: spektrum boleh berputar, tapi tidak pernah neon penuh.

- `SpinColor` (`AnimatedBg.cpp:156`): S 0,85 V 1,0 → **S 0,62 V 0,88**.
  Ini yang dipakai mode Rainbow untuk bubble, garis plexus, aurora, grid
  hex, dan rain Matrix — satu perubahan menjinakkan semuanya.
- `BorderColor` RGB & Gradient (`AnimatedBg.cpp:852,871`): S 0,85 V 1,0 →
  **S 0,62 V 0,88**. Border RGB tidak lagi berkedip cyan neon penuh.
- Aurora (`AnimatedBg.cpp:222`): alpha dasar 25,0 → **18,0** per ring —
  cakram halo magenta di screenshot menyusut jadi glow lembut.
- Bubble (`AnimatedBg.cpp:345/349/355/357`): isi 60 + size/4,6×110 (maks
  ~170) → **50 + size/4,6×80** (maks ~130); outline +90 → **+55** (dulu
  maks 255 = cincin opak penuh); specular putih 160 → **120**.
- Plexus (`AnimatedBg.cpp:309`): alpha garis maks 190 → **150**.
- Hex (`AnimatedBg.cpp:420`): alpha outline 30 + scan×160 (maks 190) →
  **25 + scan×120** (maks 145).
- Lightning flash (`AnimatedBg.cpp:655`): `(maxAlpha-150)/3` → **/4** —
  kilat putih fullscreen puncak ~35 alpha → ~26.
- ESP rainbow (`Esp.cpp:237`): S 1,0 V 1,0 → **S 0,72 V 0,92**.
- Chams rainbow (`Chams.cpp:123–124`): S 1,0 V 1,0 → **S 0,72 V 0,92**;
  warna tetap in-wall (1,0, 0,22, 0,25) → merah lembut (dulu merah murni
  1,0,0); visible (0,25, 1,0, 0,45) → hijau lembut (dulu hijau murni
  0,1,0). Makna merah = di balik tembok / hijau = terlihat dipertahankan.
- Yang SENGAJA tidak diubah: warna tetap ESP (`Esp.h`, lihat §14.8),
  grid/sun Synthwave (matahari emas memang identitas preset), kepala rain
  Matrix putih, warna HP bar hijau/kuning/merah (mengodekan HP, bukan
  identitas).

### 14.6 Penyimpangan dari referensi MenuTheme (sadar, bisa dikembalikan)

1. Neon Bubbles & Retro Synthwave: `colorMode` referensi `COLOR_RAINBOW`
   → `COLOR_ACCENT`. Referensi Java memang rainbow untuk keduanya, tapi
   rainbow + aksen jenuh = kombinasi yang dikeluhkan user di HP. Bubble /
   grid / sun kini mengikuti SATU hue aksen preset (pink `#F50057` /
   ungu `#D500F9`). Mode Rainbow tetap bisa dipilih manual di Settings —
   tapi kini spektrumnya sudah dijinakkan (§14.5).
2. Pilihan aksen "Black" `#000000` → "Slate" `#78909C` (aturan 7).
3. `glow` Zeus Lightning tetap 10 (nilai referensi) — dicek: `GlowMul`
   di-clamp 1,5 di `DrawAurora`/`DrawSynth`, jadi glow 10 identik dengan
   glow 7; mengubahnya tidak mengubah apa-apa secara visual.
4. Clean Minimalist tetap putih-di-atas-hitam (kontras ekstrem adalah
   identitas presetnya). Kalau masih terasa menyilaukan di HP, itu sifat
   presetnya — bukan cacat — dan user tinggal pilih preset lain.

### 14.7 Usulan perubahan warna di `Main.cpp` (TIDAK diedit — milik workstream persistensi)

- Banner DEMO MODE (baris 564–565): bg `(0.35, 0.26, 0.05)` = `#59420D`,
  teks `(1.0, 0.84, 0.47)` = `#FFD678` — kontras **6,85:1, LULUS**, tidak
  perlu diubah. (Hue cokelat-zaitunnya tidak sekeluarga dengan tema, tapi
  banner memang penanda khusus — biarkan.)
- Teks kosong Tracer (baris 670): `IM_COL32(255, 0, 0, 255)` merah murni
  "No traced method has been called yet" — kontras 4,38:1 di Royal Violet
  (4,73:1 di Graphite Gold). Lulus 3,0:1 tapi merah murni menusuk;
  usulan: `#FF6B61` (atau danger tema `#FF5C5C`) supaya selaras dengan
  danger palette.
- Ikon tab emas (baris 462): `#FFD479` — 12,46:1, lulus, tidak diubah.
- Tidak ada nilai default warna tema lain di `Main.cpp` yang perlu berubah
  (tema di-load dari `Theme::Apply`; `customAccent` di-load dari config).

### 14.8 Usulan default warna ESP di `Esp.h` (TIDAK diedit — di luar daftar file workstream ini)

Default `Config` saat ini (murni, S=100%): box/line `(0, 1, 0.3)` =
`#00FF4D`, skeleton `(0, 0.86, 1)` cyan, visible `(0, 1, 0)` hijau murni,
hidden `(1, 0, 0)` merah murni. Usulan (prioritas rendah — overlay tipis
di atas game, bukan fullscreen; dan mode demo memakai warna
`DemoMode.cpp`, bukan ini): box/line `(0.10, 0.95, 0.35)`, skeleton
`(0.10, 0.80, 1.0)`, visible `(0.10, 0.95, 0.30)`, hidden
`(1.0, 0.25, 0.25)`. Hue dan makna dipertahankan, saturasi dilembutkan.
Catatan: komentar `Esp.h` yang menyebut rainbow "full saturation/value"
sudah tidak akurat setelah `Esp.cpp:237` diubah — perbarui komentar itu
saat `Esp.h` disentuh.

### 14.9 Yang tetap butuh mata manusia di HP (jujur — tidak bisa dibuktikan dari VM)

1. Apakah mauve `#803E4A` di title bar / collapsing header / tab aktif
   hilang di build baru (§14.1)? Kalau masih muncul, itu BUKAN nilai
   palet — cari di pipeline render / build.
2. Apakah bubble/plexus/aurora yang sudah dijinakkan terasa nyaman di
   layar HP sungguhan (kecerahan layar HP jauh lebih tinggi dari
   screenshot)? Cek Royal Violet + Bubbles/Rainbow/RGB — kombinasi yang
   dipakai user saat screenshot.
3. Apakah border baru (terutama pink Neon Bubbles 2,42:1 dan ungu
   Retro Synthwave 2,63:1) terlihat jelas di layar, dan apakah border
   Graphite Gold / Midnight Emerald / Ember Slate yang baru tidak terlalu
   mencolok?
4. Apakah teks samar yang baru (3,24–4,18:1) cukup terbaca untuk hint dan
   teks disabled — tanpa membuat hierarki terasa "semua sama terang"?
5. Apakah wash hover/active yang ditipiskan masih memberi feedback sentuh
   yang terasa (tombol/header saat ditekan)?
6. Chams rainbow + warna lembut baru HANYA bisa dinilai di dalam game
   sungguhan (bukan demo) — begitu juga ESP rainbow.
7. Clean Minimalist (putih-di-hitam) dan Hexagon (kuning-di-hitam):
   apakah masih menyilaukan di kecerahan penuh HP?
8. Seluruh penilaian di atas memakai screenshot JPEG — kompresi + profil
   warna HP bisa menggeser hue; yang menentukan adalah mata user di HP.

### 14.10 Verifikasi ronde ini

Host (VM, tanpa emulator/KVM/NDK): `Theme.cpp`, `AnimatedBg.cpp`,
`Esp.cpp`, `Chams.cpp` — `g++ -fsyntax-only -std=c++20` ✅ (dengan stub
`jni.h` dari JDK 17 + stub `android/log.h` di `/tmp/stubs` + stub GLES3
dari `tests-host/stubs` + `json/single_include`; tanpa stub, gagal di
header NDK yang memang tidak ada di VM — artefak host, bukan error kode).
Rasio kontras di §14.3 dihitung DUA kali: dari nilai rencana, lalu dari
nilai yang di-parse kembali dari `Theme.cpp` yang sudah diedit — keduanya
identik (0 mismatch), "ALL CHECKS PASS". `Main.cpp` tidak diedit dan tidak
dicek (bukan wewenang). Belum terverifikasi tanpa HP: semua poin §14.9,
plus apakah tema tersimpan antar-restart (milik workstream persistensi).

### 14.11 Addendum fix round 3 (30 Nov ~18:30 WIB) — kontras slider, frame, border RGB

Pemicu: screenshot HP user di mode inject (Alto's Adventure) — slider
ungu muda hampir tak terbaca, field "Model (ketik)" nyaris tanpa tepi,
border RGB jendela kuning-hijau (hue ~78, #B7E055) di sekeliling jendela
ungu (aksen hue ~255): Δhue ~177°, nyaris komplementer sempurna,
kontras 5,49:1 — jadi elemen paling mencolok di layar, melanggar
§14.1 (hue jenuh tidak boleh jadi frame). Di screenshot lain border
sudah ungu-magenta: hue border RGB berubah tiap detik, tidak pernah
selaras dengan tema.

Perubahan (Theme.cpp / AnimatedBg.cpp / Layout.h/.cpp / Main.cpp):

- **A1 — Slider grab digelapkan** (`Theme.cpp:524-525`): `SliderGrab =
  Darken(accent, 0.50)`, `SliderGrabActive = Darken(accent, 0.60)`.
  Kontras teks-vs-grab: 1,00–4,18:1 (gagal ≥3,0 di 10 dari 12 preset;
  Royal Violet 2,75, Graphite Gold 1,37, Hacker Matrix 1,00) →
  **3,58–11,27:1 di semua preset** (terendah Hacker Matrix 3,58;
  Royal Violet 7,90). Trade-off yang dicatat jujur: grab-vs-frame
  turun ke ~1,53:1 Neon Bubbles, ~1,60 Retro Synthwave — handle tetap
  terbaca sebagai blok di dalam frame yang kini ber-border (A2).
- **A2 — FrameBorderSize 0.0 → 2.0** (`Theme.cpp:603`): frame-vs-
  windowBg tadinya hanya 1,00–1,15:1 di SEMUA 12 preset (praktis tanpa
  tepi; "Model (ketik)" hampir tak terlihat di screenshot). Border 2px
  warna aksen di semua frame; border-vs-windowBg sudah ≥3,0:1 per
  §14.3 (kecuali pengecualian Neon/Synthwave yang didokumentasikan).
  Hacker Matrix tetap tanpa border (borderAlpha 0,0, by design).
- **A3 — ScrollbarGrab alpha 0.55 → 0.70** (`Theme.cpp:505`): konten
  terpotong di bawah ("Render…" setengah terlihat) hampir tanpa
  indikasi scroll.
- **A6 — Border RGB/Gradient dikunci hue ke keluarga aksen**
  (`AnimatedBg.cpp`): RGB hue = hue aksen + 40°·sin(t·0,5), S=0,50,
  V=1,0; Gradient ±25°, sin(t·0,25). Terukur (11 preset non-None,
  siklus penuh): border-vs-windowBg **≥3,03:1** (Royal Violet 3,03;
  Cyber Plexus 3,03; Clean 3,08; Hexagon 3,60; Zeus 3,76; Synthwave
  4,01; sisanya 4,85–11,53) — memenuhi target border §14.3, lebih baik
  dari RGB lama (terendah 1,81:1). Δhue maks 177° → ≤40° (RGB) /
  ≤25° (Gradient). S=0,50/V=1,0 dipilih dari 4 varian yang dihitung
  ("S/V accent" dan "S=0,62/V=0,88" keduanya jatuh di bawah 3,0 di
  beberapa preset).
- **A5 — `SliderRow` varian kolom tetap** (`Layout.h/.cpp`):
  `SliderRowInt/Float(..., labelWidth, valueWidth)` — bila >0, baris
  jadi [label | slider | nilai]: label di kolom kiri tetap, slider
  mengisi sisa, nilai rata-kanan di kolom tetap; perilaku lama tidak
  berubah bila 0,0. Bukti screenshot: 4 slider Settings lebarnya
  berbeda dan label mulai di x berbeda ("Kecepatan…" ~x800,
  "Kepadatan…" ~x965, "Glow…" ~x890, "Opasitas…" ~x915 pada skala 2x)
  karena lebar slider = sisa − lebar label.
- **A7 — Main.cpp (13 item):** lebar preview combo disamakan (dari
  label terpanjang "Style background"/"Warna background") untuk UI
  Scale, Theme, Style background, Warna background, Border jendela,
  Render Mode; 4 slider Settings pakai `bgLabelW` + `bgValueW` yang
  sama; label-di-atas-field untuk "Model", "Model (ketik)", "Thinking",
  "Warna aksen (Custom tersimpan)", "Warna aksen RGB (Custom)",
  "Background dasar (Custom tersimpan)"; base URL provider pindah ke
  baris `TextWrapped` sendiri (dimmed); padding bawah di akhir tab
  Settings + AI Agent.

Verifikasi host: `test_layout_align` **8.305 checks, 0 failures**
(geometri + matematika warna). Kontrol negatif membuktikan tesnya
tidak hampa: vs `AnimatedBg.cpp` ASLI → **1.981 failures** (hue-lock);
vs `Theme.cpp` ASLI → **49 dari 56 checks gagal**. Yang TIDAK bisa
dibuktikan host (butuh HP): outline frame 2px, grab gelap, slider/
combo sejajar, border hue-lock selama ~15 detik, animasi Lightning di
dalam jendela (P0-1), kontras teks vs background bergerak.

Catatan penting: yang dipakai user BUKAN default preset (Royal Violet
→ Plexus/Accent/Static) melainkan settingnya sendiri (Lightning/
Rainbow/RGB, speed 5, density 50, glow 5, opacity 100%). Rainbow
adalah pilihan eksplisit user — TIDAK diubah. Yang dikunci hanya
border (A6), karena border adalah frame jendela dan tabrakannya paling
jelas. Setelah P0-1, Lightning+Rainbow AKAN terlihat di dalam jendela
di mode inject (sebelumnya tidak tergambar sama sekali di inject, jadi
nilai 5/50/5/100% itu tidak menghasilkan apa-apa yang terlihat);
bila user masih bilang "kacau" setelah build ini, tuas berikutnya
adalah pilihan mode warna (Accent = satu keluarga hue), bukan kode —
dan itu keputusan user, bukan perubahan diam-diam.

## §15 — WORKSTREAM 5: ARTIFEX -> GENERATOR (fix round 2, 30 Nov 15:12–15:45 WIB)

Referensi: screenshot ARTIFEX // IL2CPP (`~/workspace/user/files/1000785071_1_r7ai.jpg`):
sidebar Tools / Favorites (badge 0) / ESP (8) / Tracer (0) / Strings / Dumper /
Backups (0) / Inspector / Speed / Settings; footer "Unity 2022.3.62f3"; sub-tab
Object Scanner, Bone Finder, Camera, Visual, ESP LOG; banner "ESP ACTIVATED [ON]";
checkbox Box/Line/Name/HP/Pos/Skeleton; seksi "BOX & GEOMETRY" (Box Style, Box Width
Ratio 0.80, Head Height 1.00, Box Y Offset -8) dan "TRACER LINE"; catatan "Prefer
Animator source. Crash logs -> Download/Artifex_ESP_Crash"; box otomatis foot->head.

Yang ditiru: BUKAN tampilannya mentah-mentah (Libtool tidak punya sidebar — layout
tetap milik Workstream 4), melainkan ALUR KERJANYA: analisis (pseudocode/hex/strings)
terhubung LANGSUNG ke generator, tanpa salin manual. Semua fitur di bawah ini
dibangun terhadap struktur yang SUDAH ada (`ModMenuGenerator::CollectedFeature` +
`AddFeature`, `PatchPresets`, `Disassembler::Insn`) — tidak ada struktur fitur
paralel yang baru.

### 15.1 File baru (milik Workstream 5) + edit yang diizinkan

| File | Isi |
|---|---|
| `Tool/AnalysisBridge.h/.cpp` | Inti jembatan: `AnalyzeMethod()` (nama, offset relatif via dladdr, byte asli, disassembly, saran), `SuggestFromPseudocode()` (pola instruksi -> saran patch), `AddToGenerator()` (masuk ke `ModMenuGenerator::Features()`), `SearchStringInMethods()`, `DrawAnalysisPanel()` (panel di tab Opcode), `DrawArtifexPanel()` (sub-tab Strings/Inspector/Backups/Object Scanner/Tracer/Speed) |
| `Tool/Inspector.h/.cpp` | Nilai live field/object (`InspectObject`, `SetFieldValueText`), `FindGetter()`, panel Inspector + panel Strings |
| `Tool/Backups.h/.cpp` | Simpan/kembalikan patch (`SaveBackup`, `SaveBackupForMethod`, `RestoreBackup` via `MemoryPatch::createWithHex`, persistensi JSON `artifex_backups.json`) |
| `Tool/ObjectScanner.h/.cpp` | Scan object per nama class (`ScanClass` via `GC::FindObjects`), tombol Inspect / Jadikan target ESP / Favorit |
| `Tool/Tracer.h/.cpp` | Daftar hit dari `hookerMap` yang SUDAH ada (`GetHits`), + Speed (`UnityEngine.Time.timeScale`) |
| `Tool/ModMenuGenerator.h/.cpp` | DITAMBAH SAJA: `HasFeature()` + `AddFeatureFromAnalysis()` (pembungkus di atas `AddFeature()`, melaporkan "Ditambahkan"/"Diperbarui" ke status). Logika generate TIDAK diubah |
| `CMakeLists.txt` | 5 file `.cpp` baru didaftarkan di `LOCAL_SRC_FILES` |

TIDAK disentuh: `Menu/Theme.cpp`, `Menu/AnimatedBg.cpp`, `Tool/Esp.cpp`,
`Tool/Chams.cpp`, file Java apa pun, region config `Main.cpp`,
`Tool/ClassesTab.cpp`, `Tool/Disassembler.cpp`, `Tool/LuaRunner.cpp`,
`Main.cpp` (integrasinya spesifikasi di §15.6 — koordinator yang menerapkan).

### 15.2 Alur analisis -> generator (contoh konkret)

Contoh: user membuka `StoreManager::AddCoins` di tab Opcode.

1. `AnalyzeMethod(method)` mengisi: class `StoreManager`, method `AddCoins`,
   return `System.Void`/`System.Int32` (apa adanya dari game), offset relatif
   mis. `0x1079728` (dladdr terhadap base `libil2cpp.so`; bila dladdr gagal,
   offset = alamat absolut + flag `offsetRelative == false` + peringatan di UI),
   byte asli mis. `20 00 80 52 C0 03 5F D6`, dan saran:
   - dari nama (auto-detect `PatchPresets::Detect`): `currency-add`
     "Add Currency (Coins/Gems)" = `999999`, skor 88;
   - dari pseudocode (pola `mov w0, #N; ret` bila ada): `return_int` = N,
     skor 75, berlabel "dari pseudocode".
2. Panel menampilkan **"Saran patch (periksa dulu)"** + alasan tiap saran.
3. User tekan **"Add to Mod Menu"** pada saran `currency-add` ->
   `ModMenuGenerator::AddFeatureFromAnalysis(method, "currency-add", "")` ->
   `AddFeature()` merakit patch bytes (tanpa apply ke game), membaca byte asli,
   menghitung offset — fitur masuk `Features()` dengan
   `displayName = "StoreManager::AddCoins"`, `offsetHex = "0x1079728"`,
   `hexBytes` patch, `originalHexBytes`, `resolvedKind = "return_int"`,
   `patchValue = "999999"`. Backup byte asli otomatis tersimpan
   (`Backups::SaveBackupForMethod`).
4. User tekan **"Generate Lua"** -> langkah 3 + `GenerateLuaScript("ArtifexAnalysis",
   Tool)` -> script toggle `menu` (bentuk §9.3a) tampil di panel + tombol Copy.
5. Di tab **Generator** (sudah ada, §9.4) fitur itu muncul di "Patch dari Tools
   (otomatis)" -> "Generate main.cpp" / "Generate Lua Script" seperti biasa.
   Tidak ada input ulang, tidak ada salin manual dari pseudocode.

Contoh kedua: `Player::TakeDamage` (void) -> saran `god-nodamage` (Nop, skor 85)
atau pola pseudocode `ret` pertama -> "Lewati method (ret saja)" -> fitur
`TakeDamage -> nop`.

### 15.3 Per fitur — cara kerja singkat

- **AnalysisBridge / SuggestFromPseudocode.** Pola yang dikenali (arm64):
  `ret` pertama -> lewati method; `mov/movz/movk w0, #N` + ret -> return_int N
  (bool: 1 -> return_true, 0 -> return_false); `mov w0, wzr` -> 0;
  `mov x0, xzr` + return string -> return_string_empty; `fmov s0, #F` + ret ->
  return_float F. Bila ada branch/call sebelum ret, skor diturunkan (55) dan
  alasan menyebutkannya. Fallback `.word` / "(unreadable address)" -> TIDAK
  bersaran. Kompatibel dengan Workstream 4: `Pseudocode::Build` memakai
  `Disassembler::Insn` yang sama, dan `AnalyzeMethod` hanya butuh `MethodInfo*`
  (ia disassemble sendiri) — jadi integrasi Opcode tidak bergantung pada
  struktur internal pseudocode WS4.
- **Strings.** Panel input string + nama class -> `FindClass` -> semua method
  class itu -> `SearchStringInMethods`: cocok bila nama method / nama class /
  nama field mengandung query, atau byte mentah awal method mengandung query
  sebagai UTF-8. Tiap hasil berlabel jenis kecocokan + tombol "Add to Mod Menu"
  (saran teratas method itu). JUJUR: ini KANDIDAT, bukan bukti — string literal
  IL2CPP sering hanya ada di metadata, bukan di kode method.
- **Inspector.** `InspectObject` membaca field lewat `FieldInfo::getValue<T>`
  (Int16/32/64, UInt, Single/Double, Boolean, String, Object) — tanpa asumsi
  offset mentah. "Edit" menulis balik lewat `setValue<T>` (parse gagal = tidak
  ditulis). "Saran patch dari nilai ini": cari getter `get_<Field>` ->
  `AnalyzeMethod` -> saran pertama dengan nilai DITIMPA nilai live yang
  terlihat -> `AddToGenerator`. Nilai live hanya ada di game yang jalan.
- **Dumper -> generator.** Tidak ada kode baru yang dibutuhkan: dump `.cs`
  (`Tool::Dumper`, sudah ada) memberi daftar class/method; user memilih method
  itu di tab Tools -> jembatan §15.2 yang mengisi generator. (Parser dump ->
  pre-fill generator dicatat sebagai rencana, §15.7.)
- **Backups.** Satu backup = satu fitur generator (displayName, lib, offset,
  originalHex, patchHex, kind, value). `RestoreBackup` menulis byte asli
  kembali via `MemoryPatch::createWithHex(lib, offset, originalHex).Modify()`,
  lalu MEMBACA ULANG byte saat ini dan menampilkannya untuk dibandingkan.
  Menolak restore bila offset tak bisa diparse (kemungkinan alamat absolut dari
  dladdr yang gagal). Persistensi JSON `artifex_backups.json` — catatan:
  `Util::FileWriter` MENAMBAH `getDataPath()` sendiri ke nama file, jadi modul
  ini hanya memberi nama file polos. `Count()` untuk badge "Backups (N)".
- **Object Scanner.** `ScanClass(namaClass)` -> `FindClass` -> `GC::FindObjects`
  (maks 200). Per baris: "Inspect" (set target Inspector), "Jadikan target ESP"
  (`Esp::GetConfig().targetClass` + `SaveConfig()`), "Favorit" (pakai
  `ClassesTab::ToggleFavorite`/`IsFavorite` dari `Tool::GetFirstTab()` — sumber
  yang SAMA dengan tab Tools, jadi badge Favorites menghitung satu sumber).
  Object yang belum di-load / sudah di-GC tidak muncul — itu keterbatasan
  `FindObjects`, bukan bug panel.
- **Tracer.** TIDAK memasang hook baru: membaca `hookerMap` (Main.cpp/Tool.cpp)
  yang sudah diisi "Trace all" / HookerView, diurutkan hit terbanyak dulu. Tiap
  baris "Add to Mod Menu" (saran teratas method itu). Method yang terpanggil di
  game = kandidat patch yang nyata dieksekusi.
- **Speed.** `UnityEngine.Time.timeScale` via `invoke_static_method`
  (`get_timeScale`/`set_timeScale`), slider 0.1x–3.0x + preset 0.5x/1.0x/2.0x,
  clamp 0.05–5.0. Bila class Time tidak ada, panel menampilkan itu.
- **Yang dari screenshot ARTIFEX yang TIDAK dibuat di sini:** Bone Finder
  (tulang asli butuh `Animator.GetBoneTransform` — ESP di sini masih estimasi
  dari kotak, lihat `Esp.h`), Camera info (sudah tercakup sebagian oleh
  resolve kamera ESP), ESP LOG (log crash ESP — belum ada; crash log ESP
  dicatat di §15.7), Visual (sub-tab ESP — milik tab ESP, bukan modul ini).
  Semuanya dicatat di §15.7, BUKAN diklaim sudah ada.

### 15.4 Label kejujuran (aturan UI modul ini)

- Setiap saran berlabel **"Saran patch (periksa dulu)"** di panel, dan
  `FormatAnalysisSummary` menulis "heuristik, bukan kepastian".
- Auto-detect hanya membaca nama + return type; saran pseudocode hanya membaca
  pola instruksi awal. Analisis statis TIDAK bisa menjamin patch benar di semua
  game (efek samping, overload, pemanggil tak terduga). User selalu bisa
  mengedit field di tab Generator sebelum generate.
- String search berlabel "kandidat"; byte mentah berlabel "belum tentu string
  literal yang dipakai method itu".

### 15.5 Verifikasi host (VM, tanpa emulator/KVM/NDK)

`g++ -fsyntax-only -std=c++20 -Wall` (stub `jni.h` + `android/log.h` dari
`tests-host/stubs` + `/tmp/stubs`, `json/single_include`, `asmjit/src`):
`AnalysisBridge.cpp`, `Inspector.cpp`, `Backups.cpp`, `ObjectScanner.cpp`,
`Tracer.cpp` — ✅ semua lolos. `ModMenuGenerator.cpp` — 2 error yang SUDAH
DIKENAL dari sebelum workstream ini (artefak host-JNI `AttachCurrentThread`,
baris 300 + 1155, sama seperti catatan §13/§14.10); tidak ada error dari
`HasFeature`/`AddFeatureFromAnalysis` yang baru. Dua bug nyata ditemukan +
diperbaiki saat cek: (1) `Inspector.cpp` belum include `Il2cpp/Il2cpp.h`
(`FindClass`/`GetFieldValueObject` tak ketemu); (2) `ObjectScanner.cpp`
memanggil fungsi khayal `s_label_class` (typo saat tulis — diganti assignment
langsung); (3) `Backups.cpp` sempat memberi path lengkap ke `FileWriter`
yang sudah menambah `getDataPath()` sendiri (double-prefix — diperbaiki, lihat
komentar di kode) + include json yang benar `nlohmann/json.hpp`.

Harness `tests-host/build.sh` (milik Workstream 1, SUDAH ADA saat selesai):
dijalankan 2×, hasil: `bash -n` OK, tapi EXIT 1 — gagal BUKAN di file workstream
ini: (a) `KittyMemory.cpp` tidak ter-compile di host (`memset`/`strstr`/
`uintptr_t` tak dideklarasi — kurang include `<cstring>`/`<cstdint>`, file
pre-existing yang tidak disentuh workstream ini) sehingga target
`patcher`/`modmenu`/`lua_restore` tidak terbentuk; (b) `test_rainbow` FAIL
(NaN di `Esp::RainbowColor` + vertex non-finite di `Esp::Draw` extreme —
wilayah WS1/ESP, bukan modul ini). `build.sh` TIDAK mereferensikan satu pun
file Workstream 5 (grep = 0) — tidak ada test harness untuk modul ini; tes
host untuk `SuggestFromPseudocode`/`SearchStringInMethods` dicatat di §15.7.
Jalankan pertama sempat menampilkan error sintaks `build.sh` baris 116–117
yang HILANG saat dijalankan ulang (file sedang diedit WS1 saat itu) — bukan
teman dari workstream ini.

### 15.6 SPESIFIKASI PATCH INTEGRASI TERTUNDA (koordinator yang menerapkan)

File-file ini dimiliki workstream lain dan sedang diedit paralel — TIDAK
diedit oleh Workstream 5. Anchor di bawah DIVERIFIKASI masih ada saat
penulisan §15 ini (grep, 30 Nov 15:45 WIB); bila anchor sudah berubah saat
koordinator menerapkan, JANGAN dipaksakan — sesuaikan dengan struktur baru
WS4 dan catat perubahannya di sini.

**Spec A — tombol analisis di tab Opcode (`Tool/ClassesTab.cpp`, milik WS4).**
Include baru (di atas file, berdampingan dengan baris yang sudah ada):
```cpp
#include "Tool/AnalysisBridge.h"
```
Anchor (baris ~1485, masih ada):
```cpp
            if (ImGui::BeginTabItem("Opcode"))
            {
                if (method->methodPointer)
                {
                    auto insns = Disassembler::Disassemble(method->methodPointer);
                    std::string text = Disassembler::Format(insns);
                    ImGui::Text("Capstone: %s",
                                Disassembler::Available()
                                    ? "OK (via Frida)"
                                    : "not available - hex dump only");
                    ImGui::TextUnformatted(text.c_str());
                    if (ImGui::Button("Copy"))
                        ImGui::SetClipboardText(text.c_str());
                }
```
Sisipkan SETELAH pane pseudocode WS4 + tombol Copy-nya, masih di dalam
`BeginTabItem("Opcode")` (ganti blok di atas hanya bila WS4 belum menggantinya
dengan pane pseudocode — bila sudah, sisipkan setelah pane pseudocode):
```cpp
                // Jembatan analisis -> generator (Workstream 5, REDESIGN §15.2):
                // method yang sedang dibuka -> saran patch -> Add to Mod Menu.
                {
                    static AnalysisBridge::AnalyzedMethod analyzed;
                    static MethodInfo *lastMethod = nullptr;
                    if (lastMethod != method)
                    {
                        analyzed = AnalysisBridge::AnalyzeMethod(method);
                        lastMethod = method;
                    }
                    ImGui::Separator();
                    AnalysisBridge::DrawAnalysisPanel(analyzed);
                }
```
Catatan: `method` adalah parameter `MethodViewer(klass, method, ...)` yang
sudah ada di scope itu. `AnalyzeMethod` mendisassemble sendiri — tidak butuh
`insns` WS4.

**Spec B — tab "Analisis" baru (`Main.cpp`, milik WS3/WS4).**
Include baru (di dekat baris 25, `#include "Tool/ModMenuGenerator.h"`):
```cpp
#include "Tool/AnalysisBridge.h"
```
Anchor (baris ~796, masih ada):
```cpp
        bool espOpen = ImGui::BeginTabItem(TabLabelWithIconRoom("ESP").c_str());
        DrawTabBarIcon(Icons::Tab::Esp);
        if (espOpen)
        {
            if (Demo::IsDemoMode())
                Demo::DrawEspSettings();
            else
                Esp::DrawSettings();
            ImGui::EndTabItem();
        }
```
Sisipkan SETELAH blok itu (sebelum tab Generator):
```cpp
        bool artifexOpen = ImGui::BeginTabItem(TabLabelWithIconRoom("Analisis").c_str());
        DrawTabBarIcon(Icons::Tab::Tools); // ganti ikon bila WS4 menambah ikon Analisis
        if (artifexOpen)
        {
            if (Demo::IsDemoMode())
                ImGui::Text("Mode demo — Strings / Inspector / Backups / Object Scanner / "
                            "Tracer / Speed butuh game sungguhan.");
            else
                AnalysisBridge::DrawArtifexPanel();
            ImGui::EndTabItem();
        }
```
Bila WS4 membangun sidebar ARTIFEX (bukan tab atas), panggil
`AnalysisBridge::DrawArtifexPanel()` dari item sidebar "Analisis" sebagai
gantinya, dan badge dihitung dari: Favorites =
`Tool::GetFirstTab().favorites.size()`; Tracer = `Tracer::GetHits().size()`;
Backups = `Backups::Count()`; ESP = jumlah entity frame terakhir (cache di
sisi ESP — JANGAN panggil `Esp::Collect()` tiap frame hanya untuk badge).

**Spec C — Dumper -> generator.** Tidak ada patch kode: alurnya manual lewat
§15.2 (dump `.cs` -> pilih method di Tools -> jembatan). Bila koordinator mau,
`Tool::Dumper()` bisa menambah tombol "Buka method pertama di Tools" — belum dispesifikasi karena `Dumper()` tidak mengekspos daftar method hasil dump.

### 15.7 Rencana berikut (belum dibuat — jangan diklaim ada)

1. Terapkan Spec A + B (§15.6) dan uji tap di HP (tombol "Add to Mod Menu"
   dari Opcode benar-benar mengisi tab Generator).
2. Test host untuk Workstream 5 di `tests-host` (tambah target di `build.sh`):
   `SuggestFromPseudocode` dengan `Insn` buatan (`mov w0, #N; ret`, `ret` saja,
   `fmov`, `movk` berantai, branch sebelum ret), `SearchStringInMethods`
   dengan method stub, `Backups` round-trip JSON. (Butuh stub `MethodInfo` —
   belum ada di `tests-host/stubs`.)
3. Bone Finder (tulang asli via `Animator.GetBoneTransform(HumanBodyBones.*)`)
   untuk menggantikan skeleton estimasi ESP — prasyarat: resolve Animator di
   `Esp::GetResolved` (lihat §11.4 A8).
4. ESP LOG: panel log hit/error resolve ESP + tulis crash log ke
   `Download/Artifex_ESP_Crash` seperti catatan di screenshot referensi.
5. Camera info: panel info kamera aktif (posisi, FOV, near/far) dari resolve
   ESP yang sudah ada.
6. Parser dump `.cs` -> pre-fill generator (Spec C lanjutan): pilih method
   dari file dump tanpa membuka tab Tools dulu.
7. Strings dari metadata: resolver string IL2CPP sungguhan (bukan hanya nama
   + byte mentah) — butuh baca `global-metadata.dat` / string literal pool;
   sampai itu ada, label "kandidat" di §15.3 tetap berlaku.
8. Perbaiki harness `build.sh` yang gagal di §15.5 (include `<cstring>`/
   `<cstdint>` di `KittyMemory.cpp` + investigasi `test_rainbow` NaN) — milik
   WS1, bukan Workstream 5.

### 15.8 Yang tetap butuh HP / game sungguhan (jujur)

- Semua nilai live (Inspector), object hasil scan (Object Scanner), hit
  tracer, timeScale, string resolve nyata, restore patch di memori game —
  belum satu pun diuji di game; di VM hanya syntax check + logika murni.
- Patch yang dihasilkan dari saran (termasuk contoh `AddCoins -> 999999`)
  BELUM diuji di game nyata mana pun — saran tetap saran sampai diuji lewat
  Call + dimainkan.
- `dladdr` untuk offset relatif, `MemoryPatch::createWithHex` untuk restore,
  dan `GC::FindObjects` untuk scanner — semuanya bergantung pada
  libil2cpp.so yang termuat di proses game; di mode demo semuanya tidak jalan
  (panel menampilkan pesan itu, bukan data palsu).
- Build NDK/CI untuk 5 file `.cpp` baru belum dijalankan (VM tidak punya NDK)
  — `CMakeLists.txt` sudah mendaftarkan mereka, tapi link Android tetap harus
  dicek CI.

## §16 — WORKSTREAM 4: OPCODE JADI PSEUDOCODE ALA IDA + UI RAPIH ALA ARTIFEX (fix round 2, 30 Nov 15:08–15:45 WIB)

User 30 Nov 15:07 WIB (2 screenshot referensi): "Opcode itu salah, pseudocode dll seperti yang ada di gambar, dan dibuat lebih rapih lagi seperti di gambar satu lagi."
Referensi: `~/workspace/user/files/1000785072_0_n9qc.png` (IDA Pro: tab IDA View / Pseudocode / Hex View / Strings; pane Pseudocode gaya C) dan `~/workspace/user/files/1000785071_1_r7ai.jpg` (menu ARTIFEX // IL2CPP: sidebar kiri + seksi berjudul + slider nilai-di-tengah).

CATATAN PENOMORAN: tugas awal menyebut "§14", tapi §14 sudah dipakai workstream palet (audit warna, baris 1117) dan §15 oleh workstream 5 — bagian ini jadi §16 supaya tidak menimpa keduanya.

### 16.1 Capstone jadi sumber utama — dan apa yang terjadi bila tidak tersedia (jujur)

- Capstone SUDAH ter-link lewat `libfrida-gum.a` saat `USE_FRIDA` aktif (default `ON` di `CMakeLists.txt`, `frida-gum.h` me-rename simbol `cs_*` -> `_frida_cs_*`). `Disassembler::Disassemble()` / `DisassembleBytes()` memakai Capstone sebagai jalur UTAMA, kini dengan `CS_OPT_DETAIL` supaya target branch (B/BL/CBZ/CBNZ/B.cond/TBZ/TBNZ) terisi dari operand detail, bukan dari parse string.
- `Disassembler::Available()` tidak berubah (true bila `cs_open` berhasil).
- Bila `USE_FRIDA` TIDAK aktif (atau `cs_open` gagal, atau `cs_disasm` mengembalikan 0): JANGAN lagi diam-diam jatuh ke `.word` per 4 byte. Dipakai **dekoder ARM64 minimal** (`DecodeA64()` di `Tool/Disassembler.cpp`) yang menangani instruksi umum: MOVZ/MOVK/MOVN, ADD/SUB/ADDS/SUBS immediate (+ alias CMP), ADD/SUB register, ADR/ADRP, LDR/STR/LDRB/STRB/LDRH/STRH/LDRSW immediate (unsigned offset), LDR literal, LDP/STP (signed offset, pre/post-index), B/BL/B.cond/CBZ/CBNZ/TBZ/TBNZ, BR/BLR/RET, ORR/AND/EOR register (tanpa shift; alias MOV), SVC, NOP. Operand ditulis gaya Capstone supaya `Pseudocode` hanya perlu satu parser.
- `.word` TETAP ada — tapi hanya untuk SATU instruksi yang memang tidak dikenali dekoder, bukan untuk seluruh method.
- BATASAN dekoder (jujur): TIDAK ada SIMD/FP (FMOV/FADD/...), TIDAK ada multiply/divide, shift register, bitfield (UBFM/SBFM), conditional select (CSEL/CSET), load/store eksklusif atau atomik, dan TIDAK ada dekode Thumb/arm32 — dekoder ini A64 saja. Di build arm32 tanpa Frida, method Thumb akan tampil sebagai `.word` (ditulis jujur di UI sebagai "instruksi tidak terdekode", bukan disamarkan).
- Capstone path TIDAK bisa diuji di host VM (libfrida-gum.a adalah arm64; hanya syntax check `-DUSE_FRIDA` yang lolos, tanpa warning baru). Dekoder minimal diuji host (lihat §16.5).

### 16.2 Pseudocode — lifter satu-pass, BUKAN decompiler IDA

File baru `Tool/Pseudocode.h/.cpp`. `Pseudocode::Build(insns, Options)`:

- Lacak nilai simbolik register x0..x30: alamat (ADRP/ADR/LDR literal), string ter-resolve, immediate, variabel sementara `v8, v9, ...`, argumen masuk `a1..a4` (atau nama parameter bila diberikan).
- Lipat ADRP+ADD menjadi alamat string -> argumen tampil sebagai `aUserGoldBarsAmount` (seperti screenshot IDA).
- LDR/STR -> dereferensi `*(_QWORD *)(...)`, `*(_DWORD *)(a1 + 0x10)`, `*(_QWORD *)a1` (tanpa kurung bila tanpa offset — persis gaya IDA).
- Slot stack `[sp, #off]` -> `var_XX` (mis. `var_1C = amount;`).
- BL -> `vN = sub_XXXXXXX(args)`; nama dari `Options.symbols` bila diketahui, kalau tidak `sub_<hex>`; argumen = register x0..x3 yang sudah ditulis sejak masuk fungsi (heuristik — lihat batasan). Assignment dibuang (post-process) bila hasil call tidak pernah dipakai lagi -> `sub_1120(v9, v8);`.
- CBZ/CBNZ/B.cond -> `if (v8 != 0) goto loc_1010;` + label `loc_1010:`; CMP sebelumnya dipakai untuk kondisi B.cond (`if (v8 == 0) goto ...`).
- RET -> `return v9;` (atau `return;` untuk `System.Void`).
- Instruksi yang tidak dikenali lifter dirender sebagai baris komentar `// <mnemonic> <operands>` supaya tidak hilang diam-diam.
- Pewarnaan syntax di `Pseudocode::Draw()`: keyword = aksen tema, string = emas sekunder tema, nama fungsi = merah ala IDA, angka = ungu muda, alamat/komentar = abu-abu. Warna merah/ungu adalah warna syntax ala IDA, BUKAN warna palet UI — semua chrome UI (panel, tombol, sidebar) tetap ikut tema aktif.

BATASAN (jangan klaim lebih di UI/dokumen): ini lifter satu-pass di atas disassembly — TIDAK ada analisis data-flow penuh, TIDAK ada rekonstruksi loop/struct/tipe, TIDAK ada estimasi aritas call (heuristik argumen BL di atas bisa salah bila callee menerima argumen masuk yang tidak tersentuh), dan nama fungsi/string HANYA yang diberikan pemanggil lewat `Options`. Di game nyata saat ini: nama method yang dipilih + nama parameter (dari `MethodViewer`) saja — target BL tampil sebagai `sub_XXXXXXX`, string yang dirujuk ADRP dari luar byte method TIDAK ter-resolve. Resolver string IL2CPP sungguhan (baca `global-metadata.dat` / string literal pool) adalah pekerjaan lanjutan (lihat §15.7 butir 7 — sama).

### 16.3 Tab Opcode 4-pane (Disassembly / Pseudocode / Hex View / Strings)

- `Tool/ClassesTab.cpp` (HANYA region tab Opcode di `MethodViewer`): tab Opcode lama (satu teks + "Capstone: not available - hex dump only") diganti tab bar 4-pane mengikuti pola tab IDA. Pane Hex View memakai `Disassembler::FormatHexView()` (16 byte/baris + ASCII); pane Strings memakai `Disassembler::FindStrings()` (run ASCII >= 4 karakter di byte method) + catatan jujur bila kosong. Setiap pane punya tombol Copy sendiri.
- `Tool/DemoMode.cpp` (HANYA region tab Opcode demo): pane yang sama, memakai byte demo dari `Pseudocode::DemoForMethod()`.
- API baru di `Tool/Disassembler.h`: `DisassembleBytes()` (murni, tanpa baca memori proses — dipakai demo + host test), `ReadBytes()` (byte mentah ter-probe, untuk Hex View/Strings), `FormatHexView()`, `FindStrings()`; `Insn` bertambah field `isBranch`/`branchTarget`.

### 16.4 Data demo — byte ARM64 ASLI, konsisten dengan method demo

`Pseudocode::DemoForMethod()` (di `Tool/Pseudocode.cpp`): byte asli untuk 3 method demo, base `0x1000`:

- `AddCoins(amount)` — `sub sp,sp,#0x20; str w0,[sp,#0x1c]; adrp x0,#0x1000; add x0,x0,#0x40; bl sub_1110; mov x1,x0; ldr w0,[sp,#0x1c]; bl sub_1120; add sp,sp,#0x20; ret`, string table `{0x2040: "UserGoldBarsAmount"}`. Pseudocode yang dihasilkan (terverifikasi host test):
  ```
  var_1C = amount;
  v8 = sub_1110(aUserGoldBarsAmount);
  v9 = var_1C;
  sub_1120(v9, v8);
  return;
  ```
- `GetHealth()` — `ldr x8,[x0]; ldr x0,[x8,#0x20]; ret` ->
  ```
  v8 = *(_QWORD *)a1;
  v9 = *(_QWORD *)(v8 + 0x20);
  return v9;
  ```
- `IsPremium()` — `ldr w8,[x0,#0x10]; cbnz w8,loc_1010; mov w0,#0; ret; loc_1010: mov w0,#1; ret` ->
  ```
  v8 = *(_DWORD *)(a1 + 0x10);
  if (v8 != 0) goto loc_1010;
  v9 = 0x0;
  return v9;
  loc_1010:
  v10 = 0x1;
  return v10;
  ```
- Method demo lain (GetName/TakeDamage/PurchaseById/GetPrice) memakai byte generik (`mov w0,#1; ret`) — dilabeli contoh demo di UI.

### 16.5 Layout ARTIFEX — struktur saja, warna ikut tema

File baru `Menu/Layout.h/.cpp`: `SidebarItem()` (ikon draw-list + label + badge jumlah + bar aksen bila selected), `SectionHeader()` (bar aksen vertikal + judul kapital + garis), `SliderRowInt()`/`SliderRowFloat()` (slider penuh lebar, nilai di tengah, label di kanan), `StatusBanner()` (banner satu baris penuh, mis. `ESP ACTIVATED [ON]`), `Footer()` (garis + teks kiri/kanan).

`Main.cpp` (HANYA region tab bar/layout): tab atas `mainTabber` diganti layout ARTIFEX — header (`LIBTOOL 1.0-dev` + toggle Fullscreen di kanan), sidebar kiri 200px (Tools, Tracer [badge = jumlah method ter-hook, hanya bila tidak kosong], Dumper, ESP, Generator, Lua, AI Agent, Settings), konten kanan, footer (`Unity: <versi>` / `Unity: tidak terdeteksi (demo)` + `Libtool 1.0-dev`). Isi tiap tab TIDAK berubah, hanya pembungkus `BeginTabItem` diganti `if (g_activeTab == ...)`. `changeToToolsTab` dihapus (diganti `g_activeTab = kTabTools` saat item Tracer di-hold). `TabLabelWithIconRoom`/`DrawTabBarIcon` kini tidak dipakai — dibiarkan (kompatibilitas), bukan dihapus.

Diterapkan ke semua tab (di `Main.cpp`, tanpa menyentuh file milik workstream lain): `SectionHeader` di tiap tab (Tools/Tracer/Dumper/ESP/Generator/Lua/AI Agent/Settings) + `SectionHeader("Patch dari Tools (otomatis)")`, `SectionHeader("Your providers")`, `SectionHeader("Display"/"Theme"/"Info")` di Settings; `SliderRowInt` untuk 4 slider Settings (Kecepatan/Kepadatan/Glow/Opasitas background); `StatusBanner` di tab ESP mode normal (`Esp::GetConfig().enabled`). Isi panel ESP/Demo/Generator/Lua/AI yang hidup di `Esp.cpp`/`DemoMode.cpp`/`AiAgent.cpp` TIDAK diubah — kerapihan di dalam panel-panel itu milik workstream pemilik file.

CATATAN PINDAH CHECKBOX FULLSCREEN: handler checkbox Fullscreen dipindah VERBATIM dari tab Tools ke header (termasuk semua `ConfigSet` windowW/windowH/windowX/windowY/fullScreen + `resetWindow`). Logika persistensi tidak diubah satu baris pun — hanya lokasi UI-nya. Workstream persistensi harap konfirmasi.

### 16.6 File yang dibuat / diubah

- DIBUAT: `Tool/Pseudocode.h/.cpp`, `Menu/Layout.h/.cpp`.
- DIUBAH: `Tool/Disassembler.h/.cpp` (Capstone detail + dekoder ARM64 minimal + `DisassembleBytes`/`ReadBytes`/`FormatHexView`/`FindStrings` + `Insn::isBranch/branchTarget`), `Tool/ClassesTab.cpp` (HANYA region tab Opcode + include Pseudocode.h), `Tool/DemoMode.cpp` (HANYA region tab Opcode demo + include), `Main.cpp` (HANYA region tab bar/layout + include Layout.h), `CMakeLists.txt` (daftarkan `Tool/Pseudocode.cpp` + `Menu/Layout.cpp`).
- TIDAK DISENTUH: `Menu/Theme.cpp`, `Menu/AnimatedBg.cpp`, `Tool/Esp.cpp`, `Tool/Chams.cpp`, file Java apa pun, region config di `Main.cpp` (selain pemindahan verbatim checkbox Fullscreen di atas).
- KONKURENSI: workstream 5 berjalan paralel di tree yang sama saat workstream ini bekerja (file baru `Tool/AnalysisBridge.*`, `Tool/Backups.*`, `Tool/Inspector.*`, `Tool/ObjectScanner.*`, `Tool/Tracer.*` muncul 15:12–15:20 WIB; `CMakeLists.txt` kini memuat file kedua workstream). TIDAK ada tabrakan nama file/fungsi yang ditemukan (dicek 15:25 WIB: `AnalysisBridge.h` tidak include `Pseudocode.h`, tidak ada referensi `Pseudocode::`/`Layout::` di file WS5; semua file WS4 utuh — marker `LiftRegArith`/`g_activeTab`/`opcodeViews` terverifikasi). Bila WS5 juga menulis `Tool/Pseudocode.*` (klaim di MEMORY.md 15:23 WIB), yang ada di tree saat ini adalah versi WS4 ini — parent harap pastikan tidak ada versi lain yang tertimpa.

### 16.7 Verifikasi host (VM, tanpa emulator/NDK)

- Host test `/tmp/w4_test/test_main.cpp` (bukan bagian repo — scratch di /tmp): dekoder minimal + lifter + hex view + FindStrings. **ALL TESTS PASSED** (45+ checks): 3 method demo tanpa `.word` dan pseudocode persis seperti §16.4; cakupan dekoder 17 instruksi (movz+lsl, movk, stp pre-index, ldp post-index, b.eq, tbz, svc, ldr literal, strb, ldrh, add/and register, cmp, bl, ret, nop, `0xFFFFFFFF` -> `.word` satu-satunya); `FindStrings` menemukan `Hello @ 0x5003`. Test menemukan 5 bug nyata yang sudah diperbaiki: mask bit-31 dekoder (5 pola), pola pre-index LDP/STP (bit 11, bukan 10), byte demo ADRP (Rd=1 -> 0), CBNZ demo (target 0x100C -> 0x1010), format deref `*(_QWORD *)a1`.
- Syntax check host (`g++ -fsyntax-only -std=c++20`, stub android/log.h + JDK 17): `Disassembler.cpp` (dengan dan tanpa `-DUSE_FRIDA`, tanpa warning baru), `Pseudocode.cpp`, `ClassesTab.cpp` (hanya warning lama: sign-compare/`%p`), `DemoMode.cpp`, `Layout.cpp` — semua LOLOS. `Main.cpp`: 3 error artefak host-JNI yang sudah dikenal — `AttachCurrentThread(&env, ...)` `JNIEnv**` -> `void**` di baris 103/245/286 (WithMainActivity/WithAiAgentConfig/WithLibtoolPrefs; kode yang TIDAK disentuh WS4; tugas menyebut 2, yang terhitung 3 dengan pola yang sama). TIDAK ADA error di region yang diubah WS4.
- Harness workstream 1 `~/workspace/libtool-1.0-dev/tests-host/` SUDAH ADA saat WS4 selesai (build.sh ASan+UBSan) dan DIJALANKAN 30 Nov ~15:30 WIB: **build base GAGAL sebelum test apa pun jalan** — `KittyMemory/KittyMemory.cpp` tidak compile (missing `#include <cstring>` / `<cstdint>`: `strstr`/`uintptr_t` tidak dideklarasi). Ini kegagalan PRE-EXISTING milik WS1, sudah didokumentasikan di §15.7 butir 8 (bukan file WS4, bukan file WS4 yang disentuh) — tidak ada test harness yang berjalan atas kode WS4. Host test WS4 sendiri (`/tmp/w4_test/`, lihat atas) LOLOS penuh.
- Build NDK/CI BELUM dijalankan (VM tidak punya NDK) — `CMakeLists.txt` sudah mendaftarkan file baru, tapi link Android tetap harus dicek CI.

### 16.8 Yang tetap butuh HP / game sungguhan (jujur)

- Disassembly method NYATA (Capstone di device, byte method IL2CPP asli — termasuk instruksi di luar cakupan dekoder minimal seperti SIMD/FP/multiply/CSEL).
- String resolve NYATA (ADRP ke string literal game; saat ini hanya nama method + parameter yang diketahui; pane Strings hanya memindai byte method itu sendiri).
- Nama fungsi BL NYATA (saat ini `sub_XXXXXXX` kecuali yang diberikan pemanggil).
- Tampilan sidebar/header/footer/seksi di layar HP (lebar sidebar 200px, footer, banner ESP) — di VM hanya syntax check + logika murni; belum ada screenshot.
- Perilaku tab Tracer di sidebar (badge jumlah hook, fallback ke Tools bila hook habis) di game nyata.

### 16.9 Perbaikan 3 cacat Capstone + 2 wart dari uji game nyata — WS6 (fix round 2, 30 Nov 2026, ~15:41–16:00 WIB)

Game uji: Sushi Drop Merge, Unity 2022.3.60f1 IL2CPP (`~/workspace/game-test/EVIDENCE.md`).
Tiga cacat ditemukan di jalur Capstone (jalur yang dipakai di device, `USE_FRIDA` ON) +
satu gap decoder minimal + dua wart `AnalysisBridge`. Semuanya diperbaiki dan diuji ulang
dengan byte ARM64 nyata yang sama. Detail per item (file:baris mengacu ke tree sesudah perbaikan):

1. **ADRP dilipat salah** (`Tool/Pseudocode.cpp` handler ADRP, `Tool/Disassembler.h`
   `Insn::fromCapstone`). Akar: operand ADRP Capstone SUDAH alamat halaman absolut
   (`adrp x0, #0x15EB000`), tapi lifter menambah page base lagi
   (`(in.address & ~0xFFF) + imm` -> `0x1F726E8`, salah tepat sebesar page base;
   `0xEA5800` vs `0x51E800`; `0x1F09000` vs `0x15E4000`), sehingga resolusi string via
   alamat itu ikut gagal. Decoder minimal menulis offset halaman RELATIF (`#0xC64000`)
   dan HANYA itu yang butuh page base. Nilai operand saja TIDAK bisa membedakan keduanya
   (keduanya page-aligned, rentang sama) — maka ditambah flag `Insn::fromCapstone`
   (di-set `true` hanya di `DisassembleCapstone`, default `false` di decoder minimal):
   lifter memakai `imm` langsung bila dari Capstone, `(addr & ~0xFFF) + imm` bila dari
   decoder minimal. ADR tidak berubah (kedua sumber sudah absolut). Bukti uji ulang
   (kedua jalur): `v9 = sub_98983C(0x15EB6E8, a1, 0x51E800);`,
   `v8 = *(_QWORD *)(0x15E4000 + 0x570);` (dan +0x578…+0x5A0).
2. **`mov x0, sp` menimpa parameter** (`Tool/Pseudocode.cpp` handler `mov`). Akar:
   Capstone merender `add x0, sp, #0` sebagai alias `mov x0, sp`; handler mov menyalin
   nilai Unknown SP ke atas register parameter sehingga call jadi `sub_91B650(?)`.
   Perbaiki: mov dari SP (`rs == 31`) dilewati — sama seperti ADD/SUB dengan `Rn == SP`
   yang sudah dilewati — supaya nilai parameter tetap utuh. Bukti uji ulang (jalur
   Capstone): `sub_91B650(a1, a1, a3, a4);` dan
   `sub_1453630(v11, a1, 0x51E800);` (sebelumnya `sub_1453630(v11, ?, 0xEA5800);`).
3. **Target branch TBZ/TBNZ salah** (`Tool/Disassembler.cpp`, loop detail Capstone).
   Akar: loop mengambil IMM PERTAMA dan `break` — pada TBZ/TBNZ itu indeks bit (0),
   bukan target — sehingga pseudocode `goto ?` dan label `loc_` hilang. Perbaiki: ambil
   IMM TERAKHIR (hapus `break`; tiap IMM menimpa `branchTarget`). B/BL/CBZ/CBNZ/B.cond
   hanya punya satu immediate, jadi perilaku mereka tidak berubah. Bukti uji ulang
   (jalur Capstone): `if (((v10 >> 0) & 1) == 0) goto loc_9874D8;` + baris label
   `loc_9874D8:` muncul.
4. **ASR belum di dekoder minimal** (`Tool/Disassembler.cpp`, `DecodeA64`). `asr x8, x8, #3`
   (`0x9343FD08`) dulu jadi `.word`. Ditambah sebagai alias SBFM: mask
   `(w & 0x7F800000) == 0x13000000`, `opc == 00`, `N == sf`, `imms == 63/31`,
   `shift = immr`; operand ditulis gaya Capstone (`asr x8, x8, #3`, desimal).
   SBFM umum (sbfx, …) BUKAN alias dan tetap `.word` (jujur, lihat komentar cakupan di
   `DecodeA64` + `Disassembler.h`). Bukti uji ulang (jalur minimal):
   `0x0000009A9140: 08 FD 43 93  asr x8, x8, #3`, `(.word fallback: 0 dari 12)`
   (sebelumnya 1 dari 12), pseudocode `// asr x8, x8, #3` — sama persis dengan jalur Capstone.
5. **Wart saran kosong** (`Tool/AnalysisBridge.cpp`, 3 tempat). Akar:
   `SuggestFromPseudocode` mengembalikan `SuggestedPatch` default (semua kosong, skor 0)
   bila tidak ada pola nilai-kembali yang dikenali. `SuggestedFeatureName` kini memberi
   fallback bermakna (`presetId` bila ada, kalau tidak `"Tanpa saran"`);
   `FormatAnalysisSummary` melewati entri kosong dan — bila tidak ada saran sama sekali —
   mencetak `(tidak ada saran — pola nilai-kembali tidak dikenali)`; `DrawAnalysisPanel`
   melewati entri kosong yang sama (tanpa ini panel menampilkan baris kosong + tombol
   "Add to Mod Menu" yang tidak bisa jalan). Bukti uji ulang (`test_analysis_ws6`,
   Kasus 5, data nyata `il2cpp_domain_get`): sebelum
   `SuggestedFeatureName =  (Il2Cpp::il2cpp_domain_get)` dan bullet
   `-  [] =  (skor 0, dari nama/tipe):`; sesudah
   `SuggestedFeatureName = Tanpa saran (Il2Cpp::il2cpp_domain_get)` dan baris
   `(tidak ada saran — pola nilai-kembali tidak dikenali)`. Kasus 1–4 tidak berubah
   (getter `return_int` skor 75, `return_false` skor 75 tetap LOLOS).

Verifikasi host (VM, tanpa emulator/NDK): syntax check
`g++ -fsyntax-only -std=c++20` LOLOS untuk `Disassembler.cpp` (dengan dan tanpa
`-DUSE_FRIDA -D__aarch64__`), `Pseudocode.cpp`, `AnalysisBridge.cpp`, `Disassembler.h`.
Harness dibangun ulang dari sumber yang diperbaiki di `~/workspace/game-test/ws6/`
(`build_ws6.sh`; biner `test_minimal_ws6`, `test_capstone_a64_ws6`, `test_analysis_ws6`,
ASan+UBSan, tanpa laporan sanitizer; biner diberi nama `*_ws6` supaya tidak menimpa
artefak workstream 1 di `../harness/`). Diff output lama vs baru: jalur minimal hanya
berubah di 3 baris ASR; jalur Capstone hanya berubah di baris-baris 3 cacat di atas
— tidak ada regresi lain. Catatan build host (pre-existing, bukan WS6): link
`libimgui.a` tests-host butuh flag sanitizer yang sama seperti `build.sh`;
`ModMenuGenerator.cpp:300/1155` butuh `-fpermissive` di host
(`JNIEnv**` -> `void**`, pola yang sama dengan catatan §16.7 tentang `Main.cpp`);
`Il2cpp.cpp` tidak bisa dikompilasi di host (`gumpp.hpp` tidak ada) — dipakai
`tests-host/build/il2cpp_stubs.o` sebagai gantinya. `Main.cpp` TIDAK disentuh.
Tidak ada item tertunda karena anchor tidak cocok — semua anchor cocok, semua edit masuk.

Yang tetap butuh HP / game sungguhan (jujur): perilaku Capstone di device ARM64
sungguhan (host hanya mensimulasikan lewat `-D__aarch64__` + Capstone x86_64);
resolusi string NYATA via alamat ADRP yang kini benar (string game tidak dipindai
di host test ini); tampilan pseudocode hasil perbaikan di layar HP; `DrawAnalysisPanel`
yang dilewati entri kosong (hanya logika, belum dilihat di UI).

## §17 — WORKSTREAM 7: DUA BUG P0 DARI UJI INJECT GAME NYATA (fix round 2, 30 Nov 2026, ~16:31–17:05 WIB)

Uji user 30 Nov 16:30 WIB, game Noodle (Playpass), 3 screenshot
(`~/workspace/user/files/100078507{5,6,7}_*.jpg`): menu BISA dipencet di dalam game,
class game asli ter-load (`Assembly-CSharp.dll`, 500 of 1719), split layout tampil.
Dua bug P0 di bawah; bug split (pane detail split ≠ no-split) BUKAN wewenang workstream
ini (workstream terpisah, 16:31 WIB).

### 17.1 Bug 1 — Background animasi Plexus menutupi game di mode inject (PERBAIKAN MASUK)

Akar masalah: `Menu/ImGui.cpp` `internalDrawMenu()` menggambar `AnimatedBg::Draw()` ke
`ImGui::GetBackgroundDrawList()` full `io.DisplaySize` TANPA pandang mode — satu-satunya
jalur gambar background (dipakai `swapbuffers_hook` inject maupun `onDrawFrame` demo).
`AnimatedBg::Draw()` (`Menu/AnimatedBg.cpp:813-817`) mengisi rect itu dengan gradien
opaque (`AddRectFilledMultiColor`, alpha = `bgAlpha` default 100 → 255) + aurora/plexus.
Di mode inject frame game ada DI BAWAH (`needClear == false`, `glClear` dilewat di
`internalDrawMenu`), tapi rect opaque ini menutupinya seluruhnya — screenshot
`1000785075_2_52qc.jpg`: seluruh layar Plexus ungu, game tidak kelihatan, hanya jendela
menu kecil di bawah layar. `Main.cpp` `draw_thread` TIDAK menggambar background (hanya
UI Settings bg di `Main.cpp:1456+`); `Menu/AnimatedBg.cpp` sendiri tidak tahu mode.

Perbaikan (`Menu/ImGui.cpp`, `internalDrawMenu`, + `#include "Tool/DemoMode.h"`):
full-screen draw kini HANYA bila `Demo::IsDemoMode() && needClear` — (a) APK standalone
tanpa game, (b) menu di surface sendiri (overlay GLSurfaceView / SurfaceView), bukan
hook EGL ke game. Konjungsi (b) menutup celah fallback demo DI DALAM game: `on_init()`
(`Main.cpp:2099/2137/2152`) masuk demo bila `libil2cpp.so` tidak ketemu / `Il2cpp::Init()`
gagal — di proses game non-IL2CPP (mis. Mono) itu tetap game nyata yang harus terlihat.
Di mode inject TIDAK ADA draw full-screen: luar jendela transparan, game terlihat;
jendela menu tetap punya `WindowBg` tema sendiri. Update warna border per frame
(`AnimatedBg::BorderColor`) tetap jalan di kedua mode (bukan background).
Follow-up (belum): animasi background DI DALAM jendela menu — rect jendela baru
diketahui setelah `menuAddress()` jalan, jadi perlu digambar dari `Main.cpp`
`draw_thread` ke draw list jendela setelah `Begin`, bukan dari sini.

### 17.2 Bug 2 — "Capstone: not available - hex dump only" di HP (AKAR: .so USANG, BUKAN CMake)

Akar masalah — DIBUKTIKAN dari screenshot, bukan dugaan:
1. Teks `"Capstone: not available - hex dump only"` TIDAK ADA di source saat ini.
   Satu-satunya kemunculan: `notes-b.txt:85` dan `REDESIGN.md:1584` (mengutip tab
   Opcode LAMA) + `REDESIGN.md:1730` (menyebut tab lama itu DIGANTI WS4). Source saat
   ini (`Tool/ClassesTab.cpp:1512-1513`) menulis `"tidak tersedia — dekoder ARM64 minimal"`.
2. Disassembly screenshot 10/10 `.word` — termasuk `stp`/`mov`/`ldr` yang dekoder
   minimal WS4 (`DecodeA64`, `Tool/Disassembler.cpp`) SUDAH bisa dekode. Jadi `.so` di
   HP dibuat SEBELUM WS4 (Opcode 4-pane + dekoder minimal, fix round 2) — build usang
   yang di-inject ulang, bukan build dari head sekarang.
3. `CMakeLists.txt` TIDAK cacat: `set(USE_FRIDA ON)` (baris 36) tanpa syarat;
   `add_my_library` memanggil `add_definitions(-DUSE_FRIDA)` SEBELUM `add_library`
   dan me-link `${CMAKE_SOURCE_DIR}/Frida/${CMAKE_ANDROID_ARCH_ABI}/libfrida-gum.a`
   untuk KEDUA target (`Tool` debug, `Tool_fix_input` release) dan KEDUA ABI
   (`Frida/arm64-v8a` + `Frida/armeabi-v7a` berisi `.a` di repo; CI
   `.github/workflows/android.yml` mengunduh keduanya dari Frida 16.2.1).
   Verifikasi host (CMake 3.28, pola fungsi disalin verbatim): baris kompilasi
   KEDUA target mengandung `-DUSE_FRIDA` (`-DTool_EXPORTS -DUSE_FRIDA`,
   `-DTool_fix_input_EXPORTS -DUSE_FRIDA`); `app/build.gradle` tidak meng-override
   apa pun (tidak ada argumen CMake, `abiFilters` debug `arm64-v8a` saja, release
   `arm64-v8a` + `armeabi-v7a` — keduanya tercakup Frida). `Available()`
   (`Tool/Disassembler.cpp:598-612`) mengembalikan `false` HANYA bila `USE_FRIDA`
   tidak terdefinisi ATAU `cs_open` gagal di runtime.
   Jadi TIDAK ADA target/define yang salah di head sekarang — JANGAN ubah workflow CI
   untuk ini (tidak ada perubahan `.github/workflows/android.yml` yang diperlukan).

Perbaikan yang masuk (hardening, BUKAN akar masalah — lihat komentar di kodenya):
`CMakeLists.txt` `add_my_library`, cabang `USE_FRIDA`: `target_compile_definitions(
${LIB_NAME} PRIVATE USE_FRIDA)` tepat setelah `add_library` — define kini menempel
PER TARGET (terlihat di `COMPILE_DEFINITIONS` target, diverifikasi pola yang sama:
`Tool` dan `Tool_fix_input` kini `USE_FRIDA` di properti target), bukan hanya
directory-scope via `add_definitions()` yang rapuh terhadap urutan/penyusunan ulang.
Duplikat `-DUSE_FRIDA` (directory + target) tidak berbahaya (nilai sama). Cabang
`else()` (tanpa Frida) TIDAK disentuh.
Perbaikan yang WAJIB dilakukan di luar kode (oleh koordinator/user): rebuild dari head
sekarang via CI + inject ulang `libTool.so` yang SEGAR ke game — JANGAN pakai lagi
`.so` lama yang sudah di-push ke HP. Screenshot HP berikutnya HARUS menunjukkan
`"Capstone: OK (via Frida)"` + mnemonik asli (`stp`/`mov`/`ldr`, bukan `.word`).

### 17.3 Verifikasi host (VM, tanpa emulator/KVM/NDK)

- `Menu/ImGui.cpp`: `g++ -fsyntax-only -std=c++20 -fpermissive` (stub EGL minimal di
  `/tmp/egl_stub`, BUKAN di repo) — LOLOS kecuali 4 error artefak host yang sudah
  dikenal dan TIDAK disentuh: `glViewport`/`glClearColor`/`glClear`/
  `GL_COLOR_BUFFER_BIT` tidak dideklarasikan (stub `GLES3/gl3.h` minimal, baris
  221-223 blok `glClear` lama). TIDAK ADA error di `DemoMode.h`, `Demo::IsDemoMode`,
  `needClear`, atau blok `AnimatedBg::Draw` yang diedit. Tanpa stub EGL, errornya
  hanya `EGL/egl.h: No such file` (artefak yang sama seperti `Main.cpp`).
- `CMakeLists.txt`: pola fungsi hasil edit diuji verbatim (proyek minimal CMake
  3.28): kedua target kompilasi dengan `-DUSE_FRIDA`, `COMPILE_DEFINITIONS` target
  kini `USE_FRIDA` (sebelum hardening: `NOTFOUND` di properti target meski flag
  kompilasi sudah benar — itulah kerapuhan yang diperbaiki).
- `tests-host/build.sh animatedbg disassembler`: LOLOS semua — `test_animatedbg`
  5/5 (`preset-matrix`, `extreme-config`, `extreme-rects`, `border-color`, `soak`),
  `test_disassembler` 23 checks, 0 failures (ASan+UBSan, tanpa laporan sanitizer).
  File yang diedit workstream ini: `Menu/ImGui.cpp` (include + gate bg),
  `CMakeLists.txt` (satu baris `target_compile_definitions` + komentar).
  TIDAK disentuh: `Menu/Theme.cpp`, `Tool/Esp.cpp`, `Tool/Chams.cpp`, file Java,
  `.github/workflows/android.yml`, `Tool/Disassembler.cpp/.h` (tidak perlu diubah).

Yang tetap butuh HP (jujur): (1) Capstone `OK (via Frida)` + mnemonik asli di tab
Opcode HP setelah inject `.so` segar — bukti final HANYA dari screenshot HP
berikutnya / log CI; (2) game terlihat di luar jendela menu di mode inject (tidak
ada lagi layar Plexus full-screen) — hanya bisa dilihat di screenshot HP; (3)
mode demo APK tetap full-screen animated background seperti sekarang; (4) animasi
background DI DALAM jendela menu inject (follow-up §17.1) — dikerjakan di fix
round 3 sebagai P0-1, lihat §18.

## §18 — FIX ROUND 3: UI/UX + FUNGSI DOUBLE (30 Nov 18:16–19:15 WIB)

Uji user 30 Nov 18:14 WIB, build CI-hijau head 581f12e6 di HP (Alto's Adventure,
Noodle, Unity 6000.3.21f1, `com.noodlecake.altosadventurf01`), 2 screenshot
(`~/workspace/user/files/1000785080_0_twvu.jpg` AI Agent, `1000785079_1_zxyz.jpg`
Settings): "masih berantakan, tema tidak ada di background dalam libtool, masih
ada crash" + 18:17 WIB "Kepampang doang gak ada fungsinya... warnanya kacau".
**Penyempitan scope (user 18:40 WIB): kerjakan DULU tampilan UI/UX + fungsi
yang double; P0-4 (pesan error Discover Models di inject) + P1-5 (audit crash)
DITUNDA ke ronde berikutnya** — pekerjaan keduanya diawetkan sebagai patch
bundle di `~/workspace/libtool-1.0-dev/hidden_files/fixround3-deferred/`
(lihat REMAINING.md "RONDE BERIKUTNYA"). Yang terbukti bekerja dari
screenshot dan jangan dirusak: WS7 (game terlihat di luar jendela), menu bisa
ditekan, footer "Unity: 6000.3.21f1", sidebar ARTIFEX, Royal Violet.

### 18.1 P0-1 — Animasi tema di dalam jendela mode inject

Follow-up §17.1 yang tertunda. `Main.cpp` draw_thread kini menggambar
`AnimatedBg::Draw` ke draw list jendela, terpotong persis ke rect konten
jendela (title bar tidak tertutup, strip datar 8px di tepi bawah untuk
rounding); gate = negasi persis gate full-screen demo (tidak ada double-draw).
Teks Settings yang bilang kontrol background "hanya terlihat di mode demo"
diperbarui. Bukti host: tes standalone 1.317 checks 0 failures (2x stabil,
termasuk portrait 1080x2400 Lightning+Rainbow); kontrol negatif membuktikan
gate mutual-exclusion load-bearing. Verifikasi HP tetap perlu: Lightning+
Rainbow beranimasi di dalam jendela + game tetap terlihat di luar.

### 18.2 P0-2/P0-3 — "?" dan label terpotong

Em-dash "—" (U+2014) tidak ada glyph-nya di font → tampil "?". 190 glyph
dibersihkan di 14 file (—→-, •→*, …→..., °→deg, ★/☆→*/o); 69 konversi ke
TextWrapped (semua label/path panjang di tab AI Agent + Settings + sapuan
tab lain). Sisa 19 literal non-ASCII: semua log/komentar/prompt, bukan
string UI. Bukti: grep + syntax check 14/14 file rc=0.

### 18.3 Layout + warna — lihat §14.11

A1 grab slider digelapkan, A2 FrameBorderSize 0,0→2,0, A3 alpha ScrollbarGrab
0,55→0,70, A6 border RGB/Gradient dikunci hue ke keluarga aksen, A5 SliderRow
varian kolom tetap, A7 13 item kerapian Main.cpp. Tabel kontras + bukti host
(`test_layout_align` 8.305 checks, 0 failures) di §14.11. Rainbow adalah
pilihan eksplisit user — TIDAK diubah; bila setelah build ini masih "kacau",
tuas berikutnya adalah mode warna Accent (keputusan user).

### 18.4 Dedup (audit read-only, 30 Nov ~18:43–19:00 WIB)

- **D1** E12 sisa: sub-tab Analisis "Tracer" → "Tracer Hits"; komentar
  Tracer.cpp "Tracer" → "Hooked Methods". Kedua panel hit dipertahankan
  (aksi berbeda).
- **D2/D7** "Trace"/"Restore" → "Trace method"/"Untrace method",
  "Restore class" → "Untrace class", "Restore all (filter)" → "Untrace
  all (filter)", "Quick Restore" → "Quick Untrace". "Restore" untuk PATCH
  tetap (arti berbeda).
- **D3** "Add to Mod Menu" 5 situs inject, satu sink `AddFeature`: D3a
  Strings — bila >1 saran, jangan tambah `front()` diam-diam; D3b jalur
  Patcher kini menyimpan backup; D3c "Generate Lua" → "Add & Generate Lua".
- **D4** Panel generate di tab Lua DIHAPUS (inject + demo) — Generator jadi
  satu-satunya rumah; wrapper `LuaRunner::GenerateScriptFromPatches`
  dihapus, pemanggil pakai `ModMenuGenerator::GenerateLuaScript` langsung.
- **D5** Sub-tab "Speed" di Analisis dihapus (sidebar Speed menang, E20).
- **D6** Tombol palsu "Inspect class" dihapus → teks petunjuk; "Find
  Objects" → "Scan objects class ini".
- **D8** "Filter Options" + "Options" digabung jadi satu popup "Options".
- **D9** Tombol "Save ESP config" dihapus — autosave E2 mencakup semua
  perubahan; teks demo E19 yang menyuruh tekan tombol itu diperbaiki.
- **D10** "1.0-dev" di header dihapus (tetap di title bar + footer +
  Settings). **D11** Sub-tab "Tracer" ditambahkan di demo (paritas inject).
- **B1** Inspector "Saran patch dari nilai ini" bila >1 saran: guard seperti
  D3a (keputusan koordinator; picker dengan threading nilai live = ronde
  berikutnya). **B2** Terjawab tanpa aksi: `AddFeature` sudah mengganti
  method yang sama, bukan mendobel.
- **Ditunda (C1–C4):** 5 tab demo-vs-inject penuh (~2.100 baris), dua
  renderer ESP, tab AI paralel (P0-4), dua store restore (bukan duplikasi
  fungsional) — lihat REMAINING.md.

### 18.5 Verifikasi ronde ini

Harness penuh HIJAU 30 Nov ~19:10 WIB: 12 biner, 11.991 checks, 0 failures
(animatedbg 3.474, chams 16, classes_patterns 12, disassembler 23, keyboard
5, layout_align 8.305, lua_restore 10, modmenu 12, opencode_json 91, patcher
17, rainbow 14, util 12). Yang tetap butuh HP: semua hasil visual §18.1–
§18.3 + perilaku dedup di layar (satu popup "Options", label Trace/Untrace,
"Tracer Hits", Generator satu-satunya tempat generate Lua) + pertanyaan
terbuka ke user: tombol/aksi apa yang terakhir ditekan saat crash, dan
maksud pertanyaan "dua fungsi ke link apa" (18:17 WIB).
