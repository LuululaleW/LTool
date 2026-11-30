#pragma once

// Inspector.h — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// INSPECTOR: periksa nilai LIVE sebuah field/object, lalu tawarkan
// patch/call dari nilai itu.
//
// - InspectObject(obj, klass): baca semua field (int/float/bool/string/
//   object) lewat FieldInfo::getValue<T> — tanpa asumsi offset mentah.
// - SetFieldValueText(): tulis nilai baru dari teks (dengan parse +
//   validasi; gagal parse = tidak ditulis, bukan crash).
// - FindGetter(klass, fieldName): cari method "get_<Field>" —
//   jembatan ke generator: patch getter itu agar selalu mengembalikan
//   nilai yang terlihat di Inspector.
// - DrawStringsPanel(): pencarian string -> method pemakai (kandidat)
//   -> tombol "Add to Mod Menu" per hasil (lewat AnalysisBridge).
//
// JUJUR: nilai live hanya ada di game yang sedang jalan; di mode demo
// panel menampilkan pesan itu, bukan nilai palsu. Nilai field bisa
// berubah tiap frame (mis. HP saat bertarung) — patch yang dibuat dari
// satu snapshot tetap harus diuji lewat Call dulu.

#include "Il2cpp/il2cpp-class.h"
#include <string>
#include <vector>

namespace Inspector
{

struct FieldRow
{
    std::string name;      // mis. "goldBars"
    std::string typeName;  // mis. "System.Int32"
    uintptr_t offset = 0;  // offset field (info saja)
    std::string valueText; // nilai saat ini sebagai teks
    bool isString = false;
    bool isObject = false;
    bool readable = false; // false bila tipe tak didukung / baca gagal
};

// Target yang sedang di-inspect (di-set dari Object Scanner / Strings).
void SetTarget(Il2CppObject *obj, Il2CppClass *klass);
Il2CppObject *GetTargetObject();
Il2CppClass *GetTargetClass();

// Baca semua field object ini. Mengembalikan vector kosong bila
// obj/klass null atau class tak punya field yang terbaca.
std::vector<FieldRow> InspectObject(Il2CppObject *obj, Il2CppClass *klass);

// Tulis satu field dari teks. False bila parse gagal / tipe tak
// didukung / field tidak ketemu. Tidak menulis apa-apa bila false.
bool SetFieldValueText(Il2CppObject *obj, Il2CppClass *klass, const std::string &fieldName,
                       const std::string &text);

// Cari getter "get_<FieldName>" di class (mis. field "goldBars" ->
// "get_goldBars" / "get_GoldBars"). nullptr bila tidak ada.
MethodInfo *FindGetter(Il2CppClass *klass, const std::string &fieldName);

// Panel ImGui: tabel field + edit nilai + "Saran patch dari nilai ini".
void DrawInspectorPanel();

// Panel ImGui Strings: input string + input nama class -> daftar
// method kandidat -> "Add to Mod Menu" per hasil.
void DrawStringsPanel();

} // namespace Inspector
