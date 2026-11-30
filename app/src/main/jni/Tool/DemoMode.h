#pragma once

// DemoMode.h — Libtool 1.0-dev (mode DEMO / PREVIEW)
//
// Standalone APK tanpa game: on_init() tidak menemukan libil2cpp.so,
// jadi menu tetap tampil dengan data CONTOH. Modul ini 100% mandiri:
// TIDAK memanggil Il2cpp::* sama sekali (semua il2cpp_* adalah
// function pointer null sampai Il2cpp::Init() jalan — memanggilnya
// tanpa game = crash), TIDAK memakai Util::FileWriter/FileReader
// (butuh getDataPath), TIDAK memakai Tool::*, Esp::*, AiAgent::*
// (kecuali DefaultAgentsMd() yang berupa string literal murni, dan
// PickAgentsMdViaJava() + PickedAgentsMdDisplayPath() — lihat
// PENGECUALIAN di bawah),
// TIDAK memakai ModMenuGenerator::* (Generate/Save butuh
// getPackageName/getDataPath), dan TIDAK memakai Keyboard::Open
// (butuh TouchScreenKeyboard dari game).
//
// Semua yang ditampilkan di sini diberi label "demo"/"contoh" dan
// tombol Call/Patch TIDAK PERNAH menyentuh memori game — mereka
// DINONAKTIFKAN tapi tetap terlihat, berlabel "(demo)". Jangan
// pura-pura berhasil: itu aturan modul ini.
//
// PENGECUALIAN BRIDGE JAVA (fix round 2): DemoMode memakai
// ModMenuGenerator::CopyToClipboard / ExportText — keduanya hanya
// memanggil ClipboardHelper Java lewat bridge yang didaftarkan
// Main.cpp, aman di proses APK sendiri, dan mengembalikan false
// (bukan crash) bila bridge tidak ada (mode inject).
//
// Jalur normal (di dalam game) tidak disentuh modul ini sama sekali:
// Main.cpp hanya bercabang `if (Demo::IsDemoMode())` ke fungsi-fungsi
// di bawah, dan on_init() masuk demo HANYA bila libil2cpp.so tidak
// ketemu setelah tunggu maksimal ~5 detik (atau langsung bila useJava,
// karena di APK sendiri lib game tidak akan pernah ada).
//
// PENGECUALIAN: InstallOpencodeViaJava()/GetOpencodeInstallStatus()
// (diimplementasi di Main.cpp) memanggil Java via JNI bridge — BUKAN
// Il2cpp — jadi aman di proses APK sendiri; bila lib jalan di proses
// lain tanpa Activity terdaftar (mode inject), InstallOpencodeViaJava()
// mengembalikan false dan tidak terjadi apa-apa.
// PENGECUALIAN yang sama berlaku untuk AiAgent::PickAgentsMdViaJava()
// (SAF picker AGENTS.md, diimplementasi di Main.cpp) dan
// AiAgent::PickedAgentsMdDisplayPath() (memory-only, tanpa file I/O —
// aman dipanggil dari DemoMode; lihat AiAgent.h).

#include <string>

namespace Demo
{

bool IsDemoMode();
void SetDemoMode(bool v);

// Tab Tools: 3 class contoh (Demo.GameManager / Demo.Player /
// Demo.StoreManager) dengan Caller / Patcher / Opcode simulasi.
void DrawTools();

// Tab ESP: panel toggle contoh (state disimpan di modul ini).
void DrawEspSettings();

// Persistensi demo (fix round 2, follow-up workstream 3): pengaturan ESP
// demo + UI Tools demo (split layout, urutan, favorit, class terpilih)
// tersimpan di SharedPreferences lewat LibtoolPrefs (bridge di Main.cpp —
// pengecualian yang sama seperti InstallOpencodeViaJava). Load dipanggil
// dari on_init (cabang demo); Save dipanggil saat nilai berubah di panel.
void SaveEspSettings();
void LoadEspSettings();
void SaveDemoUiSettings();
void LoadDemoUiSettings();

// Overlay tiap frame (ganti Esp::Collect()+Esp::Draw() di demo):
// 2 entity contoh (box + skeleton estimasi + health bar + nama +
// jarak) yang melayang pelan. Dipanggil sesudah ImGui::NewFrame().
void DrawEspOverlay();

// Tab Generator: daftar fitur contoh + tombol Generate yang
// membangun teks main.cpp contoh (gaya template LGLTeam, GPL-3.0)
// dan menampilkannya + tombol Copy. TIDAK menulis file.
void DrawGeneratorTab();

// Tab Lua: lua_State SENDIRI (hanya binding tool.log — tool.* yang
// lain butuh game dan tidak didaftarkan). Script hanya di memori.
void DrawLuaTab();

// Tab AI Agent: UI contoh (provider/model/AGENTS.md di memori).
// Discover Models mengisi model contoh; Run agent tidak dijalankan.
// Tombol Install opencode ASLI (bukan simulasi): mengunduh binary lewat
// MainActivity/OpencodeInstaller bila bridge Java tersedia (APK sendiri);
// di proses lain tombol menampilkan pesan tidak tersedia.
void DrawAiTab();

// Jembatan ke Java (diimplementasi di Main.cpp, BUKAN di modul ini):
// minta MainActivity mengunduh opencode. false bila tidak ada Activity
// terdaftar (mode inject). Status terakhir installer — "" (belum ada),
// "Mengunduh…", "installed: <path>", atau "FAILED: <alasan>".
bool InstallOpencodeViaJava();
std::string GetOpencodeInstallStatus();

// Jembatan simpan/load JSON demo (diimplementasi di Main.cpp, lewat
// LibtoolPrefs/SharedPreferences): dokumen ESP demo + UI Tools demo.
// Save* false bila tidak ada Activity; Load* mengembalikan "" bila
// belum pernah disimpan (pemanggil memakai default).
bool SaveEspJsonViaJava(const std::string &json);
std::string LoadEspJsonViaJava();
bool SaveDemoUiJsonViaJava(const std::string &json);
std::string LoadDemoUiJsonViaJava();

} // namespace Demo
