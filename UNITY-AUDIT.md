# UNITY-AUDIT.md — Audit keamanan/crash Libtool 1.0-dev (Unity/IL2CPP)

**Tanggal:** 30 Nov 2026 · **Auditor:** subagent keamanan/crash · **Cakupan:** semua kode
yang menyentuh Unity/IL2CPP (`Il2cpp/*`, `Tool/Unity.cpp`, `Tool/Tool.cpp`,
`Tool/Patcher.cpp`, `Tool/Disassembler.cpp`, `Tool/Frida.cpp`; `Main.cpp`,
`Tool/ClassesTab.cpp`, `Tool/DemoMode.cpp` hanya dibaca + diberi snippet).

**Prinsip perbaikan:** hanya tambah pengaman + fallback (null check, early
return + log, validasi alamat, timeout). Tidak ada perubahan perilaku fitur
yang sudah bekerja. Semua temuan di bawah adalah crash nyata atau nyaris
nyata pada game Unity yang berbeda versi/build — bukan teori.

**Status keseluruhan: TIDAK ADA klaim "aman di semua game".** Semua perbaikan
hanya terverifikasi lewat syntax check host (lihat §5). Yang butuh game
sungguhan dicatat di §6 sebagai **belum terverifikasi di game**.

---

## 1. Ringkasan temuan kritis (yang paling berbahaya, sebelum perbaikan)

| # | Lokasi | Risiko | Parah |
|---|--------|--------|-------|
| 1 | `Il2cpp.cpp` — semua wrapper `Il2cpp::*` | Function pointer hasil `xdl_sym` dipanggil tanpa null check. Export il2cpp berbeda per versi Unity (2019–2023) dan build yang di-strip: satu export hilang → lompat lewat null → SIGSEGV di thread game. | CRASH |
| 2 | `Il2cpp.cpp:il2cpp_api_init` (lama) | `while (!il2cpp_is_vm_thread(nullptr))` tanpa timeout dan tanpa null check → hang selamanya bila VM tidak pernah siap; crash bila export-nya hilang. | HANG/CRASH |
| 3 | `Il2cpp.cpp:Il2cpp::Init` (lama) | `xdl_open` null (game Mono, tanpa `libil2cpp.so`) tetap diteruskan ke `init_il2cpp_api`, lalu semua wrapper berasumsi init sukses. | CRASH |
| 4 | `Il2cpp.cpp:UnityVersion::compare` | `std::stoi("")` saat regex tidak match (mis. versi `"unknown_unity_version"`) → `std::invalid_argument` tak tertangkap → `std::terminate` → crash. Dipicu dari `GC::FindObjects`. | CRASH |
| 5 | `Il2cpp.cpp:GetSubClasses` | Menyimpan `subClasses.data()` dari vector lokal ke cache — vector mati saat return, pointer di cache menggantung (use-after-free saat dipakai berikutnya). | UAF/CRASH |
| 6 | `Il2cpp.cpp:forEachClass` | Menyalin vector (`auto classes = *...`), push ke salinan, lalu dibuang — `GetClasses()` selalu mengembalikan vector kosong. | BUG FUNGSIONAL |
| 7 | `Il2cpp.cpp:getUnityVersion/getDataPath/getPackageName/getGameVersion` | `static auto Application = FindClass(...)` lalu `Application->getMethod(...)` tanpa null check; null ter-cache selamanya bila panggilan pertama terjadi sebelum il2cpp siap → crash + tidak pernah pulih. | CRASH |
| 8 | `Il2cpp.cpp:EnsureAttached` (lama) | `il2cpp_thread_attach` + `il2cpp_is_vm_thread` tanpa null check; loop tunggu tanpa batas; `thread` null baru dicek setelah loop. | HANG/CRASH |
| 9 | `Il2cpp.cpp:GC::FindObjects` | Export liveness (`il2cpp_unity_liveness_*`, `il2cpp_stop/start_gc_world`) dipanggil tanpa null check; `state` null tidak dicek; `klass->getFullName()` sebelum null check. | CRASH |
| 10 | `Il2cpp.cpp:il2cpp_dump` | `il2cpp_domain_get_assemblies` null, `image` null, `image_name` null, `reflectionTypes` null, `items` null, `imageName.rfind('.') == npos` (substr npos → OK tapi dicegah) — semua tidak dicek. | CRASH |
| 11 | `il2cpp-class.h` — semua template `invoke`/`invoke_static`/`invoke_method` | `MethodInfo*` null (method tidak ada di game ini) → `method->methodPointer` null → lompat lewat null di thread game. Ini jalur paling sering terpanggil di seluruh UI. | CRASH |
| 12 | `il2cpp-class.h:MethodInfo::replace` | `DobbyHook` gagal (return tidak dicek) tapi `orig` tak terinisialisasi tetap dipakai + dimasukkan ke map; `methodPointer` null tidak dicek. | CRASH |
| 13 | `il2cpp-class.cpp:Il2CppClass::findMethod` | `found.back()` pada vector kosong saat tidak ada yang cocok → UB/crash. | CRASH |
| 14 | `il2cpp-class.cpp:MethodInfo/Il2CppClass::inflate` | `Il2CppArray<T>::data[32]` fixed-size; `types.size() > 32` menimpa heap; `corlib`/`systemType`/`array`/`result` null tidak dicek; `static auto corlib` men-cache null selamanya. | HEAP CORRUPT/CRASH |
| 15 | `il2cpp-class.cpp:Il2CppObject::dump(paths)` | `std::stoi(path)` pada path non-numerik → exception tak tertangkap → `std::terminate` → crash. Index array/list tanpa bounds check. | CRASH |
| 16 | `il2cpp-class.cpp:DumpObject` | `type` null / `type->getName()` null / `ToString()` null / elemen array `klass` null — semua deref tanpa cek. | CRASH |
| 17 | `Il2cpp.h:GetUnboxedValue<T>` | Membungkus `GetUnboxedValue(obj)` yang mengembalikan null lalu deref (`*static_cast<T*>(nullptr)`) saat object null. | CRASH |
| 18 | `Tool/Unity.cpp:HookInput` | `GetImage("UnityEngine.InputLegacyModule")` null (modul pindah ke CoreModule di Unity baru) → `REPLACE_NAME_ORIG` deref `MethodInfo` null di dalam macro → crash saat `on_init`. `o_get_touchCount`/`oInput_GetMouseButton` null tetap dipanggil tiap frame. | CRASH |
| 19 | `Tool/Tool.cpp:ToggleHooker` + `printHex` | Membaca 8 byte dari `methodPointer` tanpa cek alamat readable (method tanpa kode / pointer bogus) → SIGSEGV; `method` null tidak dicek. | CRASH |
| 20 | `Tool/Tool.cpp:GameObjects` | `cam->klass->getMethods("WorldToScreenPoint")[1]` — `cam` null dan index `[1]` tanpa bounds check; `IsNativeObjectAlive->methodPointer` diambil mentah ke function pointer sebelum null check. | CRASH |
| 21 | `Tool/Tool.cpp:Init` | `std::strcmp(img->getName(), ...)` dengan `img` null / `getName()` null di comparator sort. `GetFirstTab()` `classesTabs[0]` pada vector kosong. | CRASH/UB |
| 22 | `Tool/Tool.cpp` cabang `#ifndef USE_FRIDA` | Meng-assign `EnableHookerFrida`/`DisableHookerFrida` yang tidak ada di cabang itu + lambda void dipakai sebagai bool → build tanpa Frida tidak pernah compile. `hookerHandler` tanpa deklarasi. | BUILD BREAK |
| 23 | `Tool/Patcher.cpp:patch()` | Membaca byte original SEBELUM `ProtectAddr`, mengabaikan hasil `ProtectAddr`, lalu `memcpy` ke target yang mungkin masih read-only / null → SIGSEGV. Constructor tidak cek `method` null / gagal `code.init`. | CRASH |
| 24 | `Tool/Disassembler.cpp:Disassemble` | Capstone membaca byte dari sembarang `address` tanpa cek readable → SIGSEGV dari draw thread. arm32 selalu pakai `CS_MODE_ARM` padahal kode Unity arm32 umumnya Thumb → hasil salah. | CRASH |
| 25 | `Tool/Frida.cpp:binarySearchClosest` | `g_Methods` kosong → `right = -1` → `g_Methods[-1]` (UB). Perbandingan pointer di-truncate ke `int` (salah di 64-bit). | CRASH |
| 26 | `Tool/Frida.cpp` | Include hardcode `"Frida/arm64-v8a/frida-gum.h"` → build armeabi-v7a memakai header ABI yang salah. `interceptor` null (Init gagal) tetap dipakai; `hookerData`/`method`/`backtracer` null di `on_enter`/`Backtracer`. | BUILD/CRASH |
| 27 | `Il2cpp/xdl/xdl.c:xdl_sym_is_match` | `if (...) false;` — statement kosong, bukan `return false`. Simbol non-export lolos ke cek offset dan bisa dilaporkan sebagai match. | BUG |
| 28 | `Il2cpp/xdl/xdl.c:xdl_dsym` | `st_name >= strtab_sz` membuat `strtab_sz - st_name` underflow → `strncmp` membaca jauh melewati `.strtab`. | OOB READ |
| 29 | `Il2cpp/xdl/xdl.c:xdl_symtab_load*` | `shdr->sh_name` tanpa bounds check terhadap `.shstrtab`; `sh_entsize == 0` → pembagian nol di `sh_size / sh_entsize`. | OOB/DIV0 |
| 30 | `Il2cpp/xdl/xdl.c:xdl_sym` | `st_name` tanpa bounds check terhadap `.dynstr` (DT_STRSZ tidak dibaca). | OOB READ |
| 31 | `Il2cpp/xdl/xdl_lzma.c` | `src` null / `src_size` 0 diteruskan ke decoder; output kosong → `*dst` null tapi return 0, lalu caller deref. | CRASH |
| 32 | `Il2cpp/xdl/xdl_util.c` | `starts_with`/`ends_with`/`trim_ending` tanpa null check. | CRASH |

---

## 2. Perbaikan yang dilakukan (per file yang diedit)

### `Il2cpp/Il2cpp.cpp` (+ `Il2cpp/Il2cpp.h`)
- **Readiness tracking baru:** `init_il2cpp_api()` mencatat setiap export yang
  hilang (`g_il2cppMissingApis`, log per export) dan menghitung
  `g_il2cppApiReady` (hanya true bila semua export kritis ada).
  API baru: `Il2cpp::IsReady()`, `Il2cpp::MissingApiCount()`.
  Macro `IL2CPP_API_CHECK(api, retval)` dipakai di semua wrapper.
- **`Il2cpp::Init()` kini `bool`:** false = lib tidak ada (game Mono), export
  kritis hilang, atau VM thread timeout. Pemanggil lama yang mengabaikan
  return value tetap compile.
- **`il2cpp_api_init()` kini `bool`, wait dibatasi 30 detik** (dulu `while`
  tanpa batas), null-handle ditolak langsung.
- **`EnsureAttached()`:** semua pointer dicek, wait dibatasi 10 detik,
  `thread` null dicek sebelum loop.
- **`UnityVersion::compare()`:** tidak lagi throw — regex tidak match atau
  `stoi` gagal → return 0.
- **`GetSubClasses`:** vector disimpan di cache (`subClassesStorage`), tuple
  menunjuk ke data vector yang hidup — dangling pointer hilang. Signature
  tidak berubah.
- **`forEachClass`:** memakai reference (`auto &classes`), bukan salinan —
  `GetClasses()` kini benar-benar mengembalikan class.
- **Getter `UnityEngine.Application`:** lookup class retry sampai berhasil
  (tidak men-cache null), method dicari tiap panggilan, semua deref dicek.
  Helper baru `GetApplicationClass()` / `InvokeApplicationString()` /
  `ApplicationStringOr()`.
- **`GC::FindObjects`:** cek `klass` null, cek semua export liveness per
  cabang versi, cek `state` null (dan `il2cpp_start_gc_world()` dipanggil
  lagi sebelum return bila allocate gagal), callback liveness cek `arr`/`size`
  null. `KeepAlive`: cek `SystemGC` + method.
- **`il2cpp_dump`:** gate di awal (`IsReady`, export dump-path), cek
  `domain`/`assemblies`/`image`/`image_name`/`reflectionTypes`/`items` null,
  `rfind('.') == npos` ditangani.
- **`Dump(JNIEnv*)`:** cek `path` null sebelum `GetStringUTFChars`.
- **Semua wrapper** (`GetDomain`, `GetAssembly`, `GetImage`, `GetClass`,
  `GetClassMethod/Field`, `Get/SetField*`, `GetClassFields/Methods`,
  `GetMethod*`, `GetField*`, `GetType*`, `GetChars`, `NewString`,
  `GetArrayLength`, `ArrayNew`, `GetBoxed/UnboxedValue`, `RuntimeInvoke*`,
  `GetAssemblies`, `GetImages`, `GetMethodGenericCount`, `FindMethod`):
  null check argumen + function pointer.
- **Trace (USE_FRIDA):** cek `data`/`data->m`/`image` null, `getClass()` null
  di log.

### `Il2cpp/il2cpp-class.h` (+ `Il2cpp/Il2cpp.h`)
- Helper `_il2cpp_default_return<T>()` (aman untuk `T = void`).
- Semua template `invoke` / `invoke_static` / `invoke_method` /
  `invoke_static_method` / `getField` / `setField`: return default / no-op
  bila `this` / `klass` / `method` / `methodPointer` null.
- `MethodInfo::replace`: cek `methodPointer` null, cek return `DobbyHook`,
  `orig` di-init `nullptr`.
- `ValueType<T>::box`: cek `klass`/`image` null.
- `Il2cpp.h:GetUnboxedValue<T>`: return `T{}` bila pointer unbox null.

### `Il2cpp/il2cpp-class.cpp`
- `DumpObject`: cek `type`/`typeName` null, `ToString()` null, elemen
  array/list `klass`/`currentType` null; `Handler` cek `type` null.
- `dump(visited,…)`: cek `this`/`klass`/`thisType` null; cek `field`/
  `fieldType`/`fieldName` null.
- `dump(paths)`: `std::stoi` dibungkus try/catch, bounds check index
  array/list, cek `objKlass`/`type`/`field` null.
- `getFullName`: cek `GetClassType`/`getName`/`getNamespace` null.
- `getMethod(name, vector)`: cek `m`/`methodName`/`arg`/`typeName` null,
  cek jumlah param sebelum `GetMethodParam(m, i)`, cek `getImage()` null.
- `findMethod`: return `nullptr` bila tidak ada yang cocok (dulu
  `found.back()` pada vector kosong), cek `name`/`methodName` null.
- `inflate` (method & class): tolak `types.size() > 32` (overflow
  `data[32]`), cek `corlib`/`systemType`/`array`/`typeObj`/`result` null,
  `corlib`/`systemType` di-cache dengan retry (dulu `static auto` men-cache
  null selamanya).
- `Il2CppString::to_string`: return `""` bila `chars` null.
- `Il2CppType::isValueType/isEnum/isPrimitive/isList`: cek `getClass()`/
  `getName()` null.
- `getAbsAddress`: return 0 bila `methodPointer` null (dulu underflow).
- `_getFieldOffset`: return 0 bila field null.
- `getMethod/getField/getSize/getImage/getNamespace/New/length/getClass`:
  cek `this` null.

### `Tool/Unity.cpp`
- `HookInput`: cek `Il2cpp::IsReady()` dulu; fallback assembly
  `UnityEngine.InputLegacyModule` → `UnityEngine.CoreModule`; hanya hook
  method yang ada DAN `methodPointer`-nya non-null (resolve dulu, baru
  `REPLACE_NAME_METHOD_ORIG`); `Input` hanya di-set bila class ketemu.
- `get_touchCount` / `Input_GetMouseButton`: return aman (0 / false) bila
  original pointer null; `Input` null → lewati baca touch.

### `Tool/Tool.cpp`
- Helper baru `IsMemoryReadable()` (probe `msync`, tanpa menyentuh byte).
- `ToggleHooker`: cek `method`/`methodPointer` null; `printHex` +
  kedua lambda enable cek readable sebelum baca 8 byte.
- Cabang `#ifndef USE_FRIDA` diperbaiki: assign lambda Dobby yang benar
  (dulu `EnableHookerFrida` yang tidak ada), lambda mengembalikan `bool`,
  plus forward declaration `hookerHandler` (dulu tanpa deklarasi → build
  tanpa Frida gagal compile).
- `GameObjects`: cek `Camera` null, `cam` null, `getMethods(...).size() < 2`
  sebelum `[1]`, guard awal bila `cam`/`WorldToScreenPoint`/
  `IsNativeObjectAlive` tidak ada; hapus baris function-pointer mentah
  `IsAlive` yang deref sebelum cek; lewati `go`/`transform` null.
- `Init`: filter image null, comparator sort pakai nama aman (null → `""`).
- `GetFirstTab`: buka tab baru bila `classesTabs` kosong.
- `OpenNewTabFromClass`: cek `klass` null.
- `Dumper`: `sprintf` → `snprintf`.

### `Tool/Patcher.cpp` + `Tool/Patcher.h`
- Constructor: `method`/`methodPointer` null → patcher invalid; cek error
  `code.init()` (dulu diabaikan).
- Baru: `IsValid()` / `Target()`.
- `patch()`: tolak bila invalid / byte kosong; urutan diperbaiki — protect
  dulu, cek hasil `ProtectAddr`, baru baca byte original + `memcpy`.
  `assemble()` menolak bila invalid.

### `Tool/Disassembler.cpp`
- Helper `ReadableLength()` (msync per halaman): panjang di-clamp ke prefix
  yang readable; alamat tak terbaca → satu entri `"(unreadable address)"`.
- arm32: coba `CS_MODE_THUMB` dulu, fallback `CS_MODE_ARM` bila 0 instruksi
  (dulu hanya ARM).

### `Tool/Frida.cpp`
- Include `"Frida/arm64-v8a/frida-gum.h"` → `"frida-gum.h"` (ikut include
  path per-ABI dari CMake; build armeabi-v7a tidak lagi memakai header
  arm64).
- `binarySearchClosest`: cek `g_Methods` kosong, `right < 0` → `nullptr`,
  perbandingan pakai `intptr_t` (dulu truncate ke `int`).
- `Backtracer`/`on_enter`: cek `hookerData`/`method`/`backtracer` null;
  `getClass()` null di log; `gum_symbol_name_from_address` null di log.
- `Trace`/`Untrace`/`isTraced`: cek `method`/`data`/`interceptor` null;
  kunci `traceListeners` diseragamkan ke `method->methodPointer`
  (dulu lookup pakai `data->method`, insert pakai `method`).
- `Init`: log bila `Interceptor_obtain()` null.

### `Il2cpp/xdl/*`
- `xdl.c:xdl_sym_is_match`: `false;` → `return false;`.
- `xdl.c:xdl_dsym`: lewati entri `st_name >= strtab_sz` (underflow `strncmp`).
- `xdl.c:xdl_symtab_load*`: bounds check `shdr->sh_name` terhadap
  `.shstrtab`, tolak `sh_entsize == 0` (div-by-zero). Deklarasi `shstrtab_sz`
  di-hoist ke atas fungsi (agar `goto end` tidak melompati inisialisasi).
- `xdl.c:xdl_sym`: baca `DT_STRSZ` → field baru `dynstr_sz`; kedua
  `find_symbol_use_*_hash` cek `st_name` sebelum `strcmp`; `xdl_addr`
  hanya expose `dli_sname` bila offset valid.
- `xdl_lzma.c`: tolak `src` null / `src_size` 0 / `dst` null; caller
  (`xdl_symtab_load_from_debugdata`) cek `debugdata` null setelah
  decompress.
- `xdl_util.c`: null check di `starts_with`/`ends_with`/`trim_ending`.

---

## 3. File yang diubah

```
Libtool/app/src/main/jni/Il2cpp/Il2cpp.cpp
Libtool/app/src/main/jni/Il2cpp/Il2cpp.h
Libtool/app/src/main/jni/Il2cpp/il2cpp-class.cpp
Libtool/app/src/main/jni/Il2cpp/il2cpp-class.h
Libtool/app/src/main/jni/Il2cpp/xdl/xdl.c
Libtool/app/src/main/jni/Il2cpp/xdl/xdl_lzma.c
Libtool/app/src/main/jni/Il2cpp/xdl/xdl_util.c
Libtool/app/src/main/jni/Tool/Unity.cpp
Libtool/app/src/main/jni/Tool/Tool.cpp
Libtool/app/src/main/jni/Tool/Patcher.cpp
Libtool/app/src/main/jni/Tool/Patcher.h
Libtool/app/src/main/jni/Tool/Disassembler.cpp
Libtool/app/src/main/jni/Tool/Frida.cpp
```
Tidak disentuh: `Main.cpp`, `Tool/DemoMode.cpp`, `Tool/ClassesTab.cpp`,
`REDESIGN.md`, `CODE-REVIEW.md`, `.github/workflows/`.
Header yang ikut diedit hanyalah header milik modul yang diaudit
(`Il2cpp.h`, `il2cpp-class.h`, `Patcher.h`) — diperlukan karena template
dan deklarasi API baru tinggal di sana.

---

## 4. Snippet perbaikan untuk file yang TIDAK boleh diedit

### 4.1 `Main.cpp` — `on_init()` (~baris 1300–1361)

**Risiko 1 — `Il2cpp::Init()` kini mengembalikan bool, tapi `on_init` tidak
memeriksanya.** Bila game Mono / export hilang / VM timeout, eksekusi
berlanjut ke `Unity::HookInput()`, `GetAssembly("Assembly-CSharp")`, dan
pembangunan `g_Methods` — semuanya kini aman-null (return null/empty) tapi
menu akan tampil kosong tanpa penjelasan. Perbaikan yang disarankan:

```cpp
    // (lib sudah dipastikan ada oleh tunggu terbatas di atas.)
    LOGI("%s has been loaded", (const char *)targetLibName);

    if (!Il2cpp::Init())
    {
        // Il2cpp::Init() false = Mono / export kritis hilang / VM timeout.
        // JANGAN lanjut: semua Il2cpp::* di bawah akan gagal.
        LOGE("Il2cpp::Init failed (%d exports missing) — entering DEMO MODE",
             Il2cpp::MissingApiCount());
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        doChangeTheme = true;
        doChangeScale = true;
        return;
    }
    if (!Il2cpp::EnsureAttached())
    {
        LOGE("EnsureAttached failed — entering DEMO MODE");
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        doChangeTheme = true;
        doChangeScale = true;
        return;
    }
```

**Risiko 2 — baris 1340:** `g_Image = Il2cpp::GetAssembly("Assembly-CSharp")->getImage();`
bila game tidak punya assembly `Assembly-CSharp` (game yang semua kodenya
di assembly lain / nama berbeda), `GetAssembly` mengembalikan null lalu
`->getImage()` dipanggil pada null. `getImage()` sendiri kini cek `this`
null dan return null, tapi `g_Image` null lalu diteruskan ke
`Tool::Init(g_Image, images)` dan `REPLACE_*` di `Unity::HookInput` (sudah
diamankan di sisi Unity.cpp). Snippet:

```cpp
    auto csharp = Il2cpp::GetAssembly("Assembly-CSharp");
    g_Image = csharp ? csharp->getImage() : nullptr;
    if (!g_Image)
        LOGW("Assembly-CSharp not found — classes tab will start empty");
```

**Risiko 3 — baris 1360–1361:** `LOGPTR(g_Methods.front()->methodPointer);`
bila `g_Methods` kosong (tidak ada satu pun method dengan `methodPointer`,
mis. game yang semua method-nya abstract/generic tak ter-inflate),
`front()`/`back()` pada vector kosong = UB. Snippet:

```cpp
    if (!g_Methods.empty())
    {
        LOGPTR(g_Methods.front()->methodPointer);
        LOGPTR(g_Methods.back()->methodPointer);
    }
    else
    {
        LOGW("No methods with code found — tracer/disassembler will be empty");
    }
```

**Risiko 4 — loop tunggu lib (baris 1273–1278):** sudah dibatasi 5 detik,
OK. Catatan: `isLibraryLoaded()` membaca `/proc/self/maps` tiap detik —
bila game load `libil2cpp.so` lebih lambat dari 5 detik (device lambat /
game besar), Libtool masuk demo mode padahal game IL2CPP. Bukan crash,
tapi false-negative. Pertimbangkan menaikkan ke ~10 detik bila laporan
"demo mode padahal game Unity" muncul.

### 4.2 `Tool/DemoMode.cpp` — TIDAK ADA temuan

Dibaca penuh (927 baris): tidak ada pemanggilan `Il2cpp::*`, tidak ada
akses memori game, tidak ada hook/patch. Demo mode sudah terisolasi dari
IL2CPP. Tidak ada snippet yang diperlukan.

### 4.3 `Tool/ClassesTab.cpp` — temuan (hanya laporan + snippet)

Semua titik di bawah **belum diperbaiki** (file milik agent lain). Beberapa
sudah tidak lagi crash berkat guard di `Il2cpp.*` (ditandai "tertutup"),
sisanya masih butuh snippet.

**(a) Baris ~736 dan ~1167 dan ~2205 — rantai enum tanpa null check (MASIH
RISIKO, tidak crash tapi tulis nilai sampah):**
```cpp
// lama (baris 736):
arrayParams[k] = type->getClass()
                     ->getField(param.value.c_str())
                     ->getStaticValue<ValueType<int>>()
                     .box(type->getClass());
// `param.value` diketik user; nama enum salah -> getField() null ->
// getStaticValue mengembalikan int tak terinisialisasi -> box() menulis
// nilai sampah sebagai argumen method game.
```
Snippet yang disarankan (berlaku juga untuk baris 1167 & 2205):
```cpp
auto enumClass = type->getClass();
auto enumField = enumClass ? enumClass->getField(param.value.c_str()) : nullptr;
if (!enumField)
{
    LOGE("Enum field not found: %s", param.value.c_str());
    hasParams = false;
    break;
}
arrayParams[k] = enumField->getStaticValue<ValueType<int>>().box(type->getClass());
```

**(b) Baris ~774–788 — `resultType` null sebelum `strcmp` (MASIH RISIKO):**
```cpp
// lama:
auto resultType = Il2cpp::GetClassType(result->klass);   // null bila result->klass null
if (resultType->isPrimitive()) { ... }                    // aman sekarang (guard di Il2cpp)
else if (strcmp(resultType->getName(), "System.String") == 0) // getName() -> null -> strcmp(null) CRASH
```
Snippet:
```cpp
auto resultType = result->klass ? Il2cpp::GetClassType(result->klass) : nullptr;
if (!resultType)
{
    callResults.at(method).push_back({"(null-result-type)", nullptr});
}
else if (resultType->isPrimitive()) { ... }
```

**(c) Baris ~1030 & ~1059 — restore patch tanpa cek (MASIH RISIKO):**
```cpp
// lama:
memcpy(method->methodPointer, o.bytes.data(), o.bytes.size());
// methodPointer null (method tanpa kode) -> memcpy(null) crash;
// o.bytes kosong -> data() boleh null.
```
Snippet (di kedua tempat):
```cpp
if (method && method->methodPointer && !o.bytes.empty())
{
    memcpy(method->methodPointer, o.bytes.data(), o.bytes.size());
    o.bytes.clear();
    o.text.clear();
}
else
{
    LOGE("Restore skipped: no valid patch bytes for %s",
         method ? (method->getName() ? method->getName() : "(null)") : "(null-method)");
}
```
Catatan: `o.bytes = p.patch()` (baris ~984, ~1023, ~1084, ~1151, ~1176)
kini mengembalikan vector kosong bila patch gagal — UI sudah
memperlakukan "bytes kosong" sebagai "belum di-patch", jadi tidak ada
perubahan perilaku di sisi sukses.

**(d) Baris ~2006, ~2053 — `currentObj->klass` tanpa cek (TERTUTUP SEBAGIAN):**
```cpp
bool isValueType = Il2cpp::GetClassType(currentObj->klass)->isValueType();
```
`currentObj` null masih crash (`currentObj->klass`); `klass` null sudah
aman via guard di `Il2cpp.*`. Snippet:
```cpp
bool isValueType = currentObj && currentObj->klass &&
                   Il2cpp::GetClassType(currentObj->klass)->isValueType();
```

**(e) Baris ~2020 & ~2033 — `beforeObject`/`rootObj` null sebelum `getField` (MASIH RISIKO):**
```cpp
// lama (ensureIfValueType):
auto f = beforeObject->klass->getField(val.c_str());
Il2cpp::SetFieldValue(beforeObject, f, unboxed);  // SetFieldValue kini aman bila f null,
// TAPI beforeObject->klass crash bila beforeObject null (dump() mengembalikan null).
```
Snippet:
```cpp
if (!beforeObject || !beforeObject->klass)
    return;
auto f = beforeObject->klass->getField(val.c_str());
if (!f)
    return;
Il2cpp::SetFieldValue(beforeObject, f, unboxed);
```
(Analog untuk baris 2033 dengan `rootObj`.)

**(f) Baris ~2188–2191 — `f` null diteruskan (TERTUTUP):** `SetFieldValue`
kini no-op bila `f` null. Opsional: log saja bila field tidak ketemu.

**(g) Baris ~875, ~1311, ~1328, ~1368, ~1387, ~1400, ~1507, ~1847 — `method`
diasumsikan non-null di `MethodViewer`/tracer:** `method->methodPointer`
dan `method->getName()` dipanggil tanpa cek `method` null di beberapa
tempat. Risiko rendah (method datang dari seleksi UI yang sudah
terfilter), tapi satu guard di awal `MethodViewer` menutup semuanya:
```cpp
if (!method)
    return false; // atau early-return sesuai signature
```

---

## 5. Verifikasi (jujur)

**Tidak ada NDK Android di VM ini** (`~/workspace/android-sdk` hanya berisi
cmdline-tools/build-tools; tidak ada `ndk/`), jadi **tidak ada build Gradle/
CMake sungguhan yang dijalankan**. Verifikasi yang dilakukan:

| File | Check | Hasil |
|---|---|---|
| `Il2cpp/xdl/*.c` (5 file) | `gcc -fsyntax-only -std=c11 -D_GNU_SOURCE` + stub `android/api-level.h` | ✅ 0 error |
| `Il2cpp/Il2cpp.cpp` | `g++ -fsyntax-only -std=c++20 -fpermissive` (±`USE_FRIDA`) + stub `jni.h`/`android/log.h` + include path repo | ✅ 0 error |
| `Il2cpp/il2cpp-class.cpp` | sama | ✅ 0 error (1 bug ketik sendiri tertangkap & diperbaiki: `corlib` salah ketik sebagai `Il2CppClass*`, seharusnya `Il2CppImage*`) |
| `Il2cpp/Il2cpp.h`, `il2cpp-class.h` | ter-cover lewat .cpp di atas | ✅ |
| `Tool/Unity.cpp` | sama | ✅ 0 error |
| `Tool/Tool.cpp` | sama, dua mode (`USE_FRIDA` dan tanpa) | ✅ 0 error (cabang Dobby yang rusak diperbaiki + forward declaration `hookerHandler`) |
| `Tool/Patcher.cpp` (+`.h`) | sama | ✅ 0 error |
| `Tool/Disassembler.cpp` | sama, dua mode | ✅ 0 error |
| `Tool/Frida.cpp` | sama, include path `arm64-v8a` DAN `armeabi-v7a` | ✅ 0 error |

Catatan kejujuran:
- Stub header hanya untuk `jni.h`, `android/log.h`, `android/api-level.h`
  (minimal, di `/tmp/audit-stubs/` — bukan bagian repo). Semua header lain
  (imgui, asmjit, Dobby, frida-gum, nlohmann/json, KittyMemory) adalah yang
  asli dari repo.
- Host check memakai `__aarch64__` **tidak** terdefinisi (host x86_64),
  jadi cabang `#ifdef __aarch64__` tidak ikut ter-parse secara penuh;
  cabang `#else` (arm32) yang terperiksa. Build NDK arm64 tetap wajib
  dijalankan sebelum merge.
- `g++` (mode C++) pada `xdl.c` masih mengeluh soal `goto end` yang
  melompati inisialisasi variabel pre-existing (`shstrtab`, `ehdr`) — ini
  legal di C (dan NDK meng-compile `.c` sebagai C), jadi bukan blocker;
  `gcc` mode C lolos bersih.
- `-fpermissive` dipakai karena codebase memakai pola lama (mis. konversi
  `void*` di C); tanpa itu pun error yang muncul hanya dari pola lama,
  bukan dari edit audit.

---

## 6. Belum terverifikasi di game (JANGAN klaim aman sebelum ini diuji)

1. **Semua game Unity sungguhan.** Tidak ada satu pun game yang dijalankan
   di VM ini. Daftar di atas adalah audit statis + syntax check.
2. **Game Mono (tanpa `libil2cpp.so`).** Jalur `Il2cpp::Init() == false` →
   demo mode hanya benar bila `Main.cpp` menerapkan snippet §4.1. Tanpa
   snippet itu, menu tetap lanjut dengan il2cpp kosong (aman-null, tapi
   kosong).
3. **Unity 2019 / 2020 / 2021 / 2022 / 2023.** Daftar export kritis di
   `g_il2cppApiReady` disusun dari API yang stabil di semua versi itu,
   tapi belum ada game dari tiap versi yang dicoba. Khususnya:
   `il2cpp_image_get_class` (ada sejak 2018.3) dan API liveness 2021.2+
   vs pre-2021.2.
4. **Unity 6 / versi di luar 2019–2023.** Belum dipetakan; deteksi versi
   masih lewat `UnityEngine.Application.get_unityVersion` (string), bukan
   deteksi kapabilitas per API. Bila ada API baru yang hilang, `IsReady()`
   akan false dan Libtool masuk demo mode — aman, tapi tidak fungsional.
5. **32-bit (armeabi-v7a).** Include Frida diperbaiki, disassembler Thumb
   ditambah, tapi **tidak ada build arm32 yang dijalankan** (tanpa NDK).
   Ukuran pointer/offset di `Patcher` (r0+r1 untuk 64-bit) dan `UnityEngine_Touch`
   (offset field hardcode dari komentar header) belum teruji di device 32-bit.
6. **Layout `UnityEngine_Touch` (`Tool/Unity.h`).** Offset field
   (`m_Position` 0x14 dst.) adalah layout Unity versi tertentu; Unity
   lain bisa beda → posisi/phase touch salah baca (bukan crash, tapi input
   ngaco). Perlu validasi offset via `FieldInfo` (baca `getOffset()` dari
   field `m_Position`/`m_Phase`) bila ingin benar-benar aman lintas versi.
7. **Layout `Il2CppClass`/`MethodInfo`/`Il2CppObject`.** Struct di
   `il2cpp-class.h`/`il2cpp-tabledefs.h` mengasumsikan layout internal
   il2cpp yang stabil lintas versi — ini asumsi yang selama ini dipakai
   proyek; audit tidak mengubahnya. Bila Unity mengubah layout internal,
   `method->methodPointer` / `klass` bisa salah baca. Tidak ada cara murah
   untuk memvalidasi ini tanpa game.
8. **Thread.** `EnsureAttached` kini bounded, tapi pemanggilan il2cpp dari
   draw thread vs thread game lain tetap bergantung pada siapa memanggil
   `on_init` (diduga thread render game via `initModMenu`). Bila ada jalur
   yang memanggil `Il2cpp::*` dari thread yang belum attach (mis. worker
   AI Agent — sudah di-pre-warm `getDataPath()` di draw thread), masih bisa
   bermasalah. Perlu pengujian di game.
9. **Hook Dobby saat `methodPointer` menunjuk ke trampoline/PLT** atau
   method yang sangat pendek: sudah ada deteksi "short function" +
   `IsMemoryReadable`, tapi `DobbyInstrument` gagal tetap mungkin pada
   beberapa game (proteksi integrity). Kegagalan kini hanya log, bukan crash.
10. **GC liveness `FindObjects` di game besar.** `il2cpp_stop_gc_world()`
    menghentikan GC selama kalkulasi; bila kalkulasi lama / state besar,
    game bisa freeze sesaat. Bukan crash, tapi perlu diukur di game besar.
11. **`msync`-based readability check.** `msync` pada alamat yang valid
    tapi belum pernah di-touch bisa mengembalikan `ENOMEM` di beberapa
    kernel → false negative (menolak hook/patch yang sebenarnya aman).
    Ini fail-closed (aman), tapi bisa membuat fitur terlihat "tidak jalan"
    di beberapa game. Perlu observasi di device.
12. **Race `imagesCache`/`assembliesCache`/`subClassesCache`.** Cache
    diisi tanpa lock; bila dua thread memanggil `GetImages()` bersamaan
    (draw thread + worker), ada race. Sebelumnya juga begitu; audit tidak
    mengubahnya. Perlu mutex bila ada panggilan paralel yang terbukti.
