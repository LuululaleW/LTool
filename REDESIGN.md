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
| Checkbox `Split Layout` + `Translate` + dropdown bahasa | `Split Layout` dipertahankan (fitur sudah ada di Tools); `Translate` + dropdown bahasa ikut — berguna untuk pengguna |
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
`SaveConfig` (perbaikan B3). Pemetaan per tipe (verifikasi web
30 Nov 2026 — sumber: ccsub.net + docs.asksage.ai; bentuk
`providers` jamak = opencode 2.x):

- Tipe **Anthropic**: `"npm": "@ai-sdk/anthropic"`.
- Tipe **OpenAI-compatible**: `"npm": "@ai-sdk/openai-compatible"`.
- Tiap provider: `"name": "<nama>"`, `"options": { "baseURL":
  "<baseUrl>/v1", "apiKey": "{env:LIBTOOL_AI_API_KEY}" }`,
  `"models": { "<id>": {} }`.
- `baseURL` HARUS menyertakan `/v1` (kecuali host resmi
  `api.anthropic.com`); JANGAN tambahkan `/chat/completions` ke
  baseURL.
- Top-level `"model": "<provider>/<model>"` untuk model terpilih.
- **API key TIDAK ditulis ke opencode.json** — hanya placeholder
  `{env:LIBTOOL_AI_API_KEY}`. Key asli disimpan di SharedPreferences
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
  `WriteOpencodeJson`: bentuk `providers` jamak, `npm`
  `@ai-sdk/anthropic` / `@ai-sdk/openai-compatible`,
  `options.baseURL` = baseUrl + `/v1` (kecuali host
  `api.anthropic.com`), tanpa `/chat/completions`, `apiKey` =
  `{env:LIBTOOL_AI_API_KEY}`, `models: {id:{}}`; tanpa provider →
  opencode.json minimal yang valid; gagal buka file → return false,
  file lama dibiarkan. `DiscoverModels(cfg)`: `opencode models` +
  `opencode.json` + tiap `cfg.providers` (GET `{baseUrl}/models`,
  key dibaca in-memory per provider), model tampil sebagai
  `<provider>/<model>`. `FetchModelsFromEndpoint`: `HttpGet` via
  bridge dulu, fallback curl via popen + `ParseOpenAiModelsJson`;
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
2.4.2 di HP; Fetch models tipe Anthropic memakai `{baseUrl}/models`
juga, tapi API models Anthropic asli memakai header `x-api-key`
bukan Bearer — fetch bisa gagal terhadap `api.anthropic.com`
(ketik id manual selalu bisa; opencode sendiri bicara ke Anthropic
secara native); key provider sempat terlihat di process list
selama `opencode run` jalan (keterbatasan `{env:...}` yang
diketahui — key tidak pernah ditulis ke file/log); perilaku runtime
dialog (popup, fetch, delete) belum diuji di HP.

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
