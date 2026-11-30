// LuaRunner — run Lua scripts inside Libtool against the live IL2CPP runtime.
//
// Lua 5.4.7, vendored in ../lua/src (see lua/README-LUA.txt).
// One lua_State, owned by this module. Call ONLY from the ImGui draw
// thread (lua_State is not thread-safe).
//
// Example script (paste into the Lua tab, press Run):
//   ---------------------------------------------------------------
//   tool.log("hello from Lua, game: " .. tool.findClass("UnityEngine.Application"))
//
//   -- list methods of a class
//   for i, m in ipairs(tool.getMethods("UnityEngine.Application")) do
//       tool.log(i .. ": " .. m)
//   end
//
//   -- call PurchaseById (static, one string arg) and print the result
//   local r = tool.call("StoreManager", "PurchaseById", {"com.game.gems100"})
//   tool.log("PurchaseById -> " .. tostring(r))
//
//   -- force a bool method to always return true (real patch, see .cpp)
//   tool.patchReturnTrue("StoreManager", "IsPremiumUnlocked")
//   ---------------------------------------------------------------
//
// Binding surface (global table `tool`):
//   tool.log(msg)                              -> nil
//   tool.findClass(name)                       -> string full name | nil
//   tool.getMethods(className)                 -> table of method names
//   tool.call(class, method, argsTable?)       -> string (ToString) | nil
//   tool.patchReturnTrue(class, method)        -> bool
//   tool.patchReturnFalse(class, method)       -> bool
//   tool.patchReturnInt(class, method, value)  -> bool
//   tool.patchReturnFloat(class, method, value)-> bool
//   tool.patchReturnNull(class, method)        -> bool (return null ptr)
//   tool.patchSkip(class, method)              -> bool (ret only — skip body)
//   tool.restorePatch(class, method)           -> bool (undo any patch above)
//
// MENU DARI SCRIPT (final API, REDESIGN.md §9.3 — diputuskan saat
// rebuild 30 Nov 2026): script BOLEH mendefinisikan tabel global
// `menu`. Setelah RunString/RunFile berhasil, tabel itu dibaca dan
// item-itemnya ditampilkan DI DALAM tool (tab Lua, panel
// "Menu dari script"). Bentuk final:
//
//   menu = {
//     { type = "toggle", label = "God Mode", value = false,
//       onToggle = function(on)
//         if on then tool.patchReturnTrue("Player", "TakeDamage")
//         else tool.restorePatch("Player", "TakeDamage") end
//       end },
//     { type = "button", label = "Add 999 Gems",
//       onPress = function() tool.call("StoreManager", "AddGems", {999}) end },
//     { type = "slider", label = "Time Scale", min = 0.5, max = 3.0, value = 1.0,
//       onChange = function(v) tool.log("time scale: " .. v) end },
//   }
//
//   * type: "toggle" | "button" | "slider" (selain itu diabaikan).
//   * label: teks tampil; `name` diterima sebagai alias label.
//   * toggle: `value` (bool, default false) + `onToggle = function(on)`.
//   * button: `onPress = function()`.
//   * slider: `min` / `max` / `value` (number) + `onChange = function(v)`.
//   * `action = function(...)` diterima sebagai alias generik: dipakai
//     sebagai onToggle / onPress / onChange sesuai type, bila handler
//     spesifik tidak ada.
//   * Fungsi-fungsi handler disimpan sebagai referensi di registry Lua,
//     jadi closure/upvalue script tetap hidup selama menu aktif.
//     Menjalankan ulang script (atau script yang gagal) mengganti /
//     menghapus menu lama.
//   * Interaksi dari UI memanggil ScriptMenuToggle / ScriptMenuPress /
//     ScriptMenuSlider di bawah; fungsi itu yang memanggil kembali
//     handler Lua-nya.
//
// Generate script dari patch Tools (REDESIGN.md §9.3b / §9.4):
// GenerateScriptFromPatches() memakai SATU sumber yang sama dengan
// generator main.cpp — ModMenuGenerator::Features() — dan menghasilkan
// script .lua yang mendefinisikan tabel `menu` seperti di atas
// (satu toggle per patch, on = patch, off = tool.restorePatch).
// Target output ada dua (ModMenuGenerator::LuaTarget):
//   * Tool — script untuk tool ini (tool.*), seperti di atas.
//   * GameGuardian — script Game Guardian (API gg.*): patch ditulis
//     sebagai byte mentah ke alamat (base lib + offset) lewat
//     gg.setValues, menu lewat gg.choice, feedback gg.toast.
//     GG tidak bisa memanggil method IL2CPP by name seperti tool.call
//     — padanannya adalah tulis byte patch ke memori (lihat header
//     script hasil generate untuk batasan jujurnya).
//
// Limits (honest, by design):
//   * tool.call supports string / number / boolean / enum-name args only,
//     matching the types ClassesTab::CallerView already boxes. Object
//     args are NOT supported from Lua.
//   * Instance methods run against the FIRST live object found by
//     Il2cpp::GC::FindObjects. If no live instance exists, tool.call
//     returns nil + logs "no live instance" — it does NOT invent one.
//   * patchReturnTrue (dan semua tool.patch* lain) does NOT restore
//     automatically; use tool.restorePatch or restart the game. It
//     also refuses a method that is already patched by this module
//     (original bytes are kept for restore).
#pragma once

#include "ModMenuGenerator.h"
#include <string>
#include <vector>

namespace LuaRunner
{
    bool Init();
    void Shutdown();
    bool IsReady();

    // Run code. On failure returns false; see LastError() / GetOutputLog().
    // On success the global `menu` table (if any) is parsed — see
    // HasScriptMenu() / GetScriptMenu(). On failure any previous
    // script menu is cleared.
    bool RunString(const std::string &code);
    bool RunFile(const std::string &path);

    std::string LastError();
    std::string GetOutputLog();
    void ClearOutput();
    void Log(const std::string &msg);

    // Script editor persistence: <persistentDataPath>/lua_script.lua
    std::string GetScript();
    void SetScript(const std::string &script);
    bool SaveScript();
    bool LoadScript();
    std::string ScriptPath();

    // ---- Menu dari script (tabel global `menu`, lihat header di atas) ----
    struct ScriptMenuItem
    {
        std::string type;  // "toggle" | "button" | "slider"
        std::string label;
        bool value = false;         // toggle: state saat ini
        double minValue = 0.0;      // slider
        double maxValue = 1.0;      // slider
        double sliderValue = 0.0;   // slider: nilai saat ini
        // Registry refs ke handler Lua (>= 0) atau < 0 bila tidak ada.
        int onToggleRef = -1; // function(on:boolean)
        int onPressRef = -1;  // function()
        int onChangeRef = -1; // function(value:number)
    };

    // True bila script terakhir yang berhasil dijalankan mendefinisikan
    // tabel `menu` berisi >= 1 item yang valid.
    bool HasScriptMenu();
    const std::vector<ScriptMenuItem> &GetScriptMenu();

    // Dipanggil UI saat user berinteraksi dengan item menu script.
    // Meng-update state item lalu memanggil handler Lua-nya (bila ada);
    // error handler dicatat ke output log, tidak crash.
    // Draw thread only (sama seperti RunString/RunFile).
    void ScriptMenuToggle(size_t index, bool on);
    void ScriptMenuPress(size_t index);
    void ScriptMenuSlider(size_t index, double value);

    // ---- Generate script dari patch Tools (§9.3b / §9.4) ----
    // Script .lua dari ModMenuGenerator::Features() (sumber yang sama
    // dengan GenerateMainCpp). "" bila tidak ada fitur terkumpul.
    // target: LuaTarget::Tool (script untuk tool ini, memakai tool.*)
    // atau LuaTarget::GameGuardian (script .lua Game Guardian, API gg.*).
    std::string GenerateScriptFromPatches(const std::string &projectName,
                                          ModMenuGenerator::LuaTarget target = ModMenuGenerator::LuaTarget::Tool);
    // Export script itu ke external files (atau getDataPath() bila
    // tanpa Java bridge). outPath diisi path lengkap file. False bila
    // tidak ada fitur / tulis gagal. Nama file: ModMenu_<proj>.lua
    // (Tool) atau ModMenu_<proj>_gg.lua (Game Guardian).
    bool SaveGeneratedScript(const std::string &projectName, std::string &outPath,
                             ModMenuGenerator::LuaTarget target = ModMenuGenerator::LuaTarget::Tool);
} // namespace LuaRunner
