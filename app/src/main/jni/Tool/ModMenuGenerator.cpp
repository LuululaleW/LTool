// ModMenuGenerator.cpp — Libtool 1.0-dev
//
// Mengumpulkan fitur lalu menghasilkan main.cpp STANDALONE bergaya
// template LGLTeam Android-Mod-Menu (https://github.com/LGLTeam/
// Android-Mod-Menu, GPL-3.0, commit bdc5184):
//   - floating menu overlay Java + JNI (Menu.java / Main.java /
//     Menu/Jni.cpp / Menu/Menu.cpp / Menu/Setup.cpp template),
//     BUKAN menu ImGui dan BUKAN EGL-hook ala Tool.cpp Libtool;
//   - hack_thread (pthread, __attribute__((constructor))) yang
//     menunggu libil2cpp.so termuat lalu menyiapkan patch;
//   - patch via macro template Includes/Macros.h (PATCH_SWITCH,
//     dibangun di atas KittyMemory::MemoryPatch::createWithHex
//     ("libil2cpp.so", offset, hex) — offset relatif terhadap base,
//     dihitung di sini lewat dladdr(methodPointer);
//   - string obfuscator: string sensitif ("libil2cpp.so") dibungkus
//     OBFUSCATE() dari Includes/obfuscate.h template (AY obfuscator),
//     dengan fallback #define bila header itu tidak ada;
//   - Dobby di-include (DobbyHook) untuk hook bila diperlukan.
//
// File hasil generate mengikuti struktur template yang BENAR
// (REDESIGN.md §8 — dibaca ulang dari repo asli, bukan ingatan):
//   - GetFeatureList(JNIEnv*, jobject) -> jobjectArray string fitur
//     (gramatika "Tipe_Nama..."; nomor fitur otomatis dari 0, hanya
//     untuk tipe yang dihitung);
//   - SATU callback Changes(JNIEnv*, jclass, jobject, jint featNum,
//     jstring featName, jint value, jlong Lvalue, jboolean boolean,
//     jstring text) dengan switch(featNum) memakai macro template;
//   - TIDAK ADA changeToggle/changeSeekBar (tidak pernah dipanggil
//     template), TIDAK ADA vector FeatureList global, TIDAK ADA
//     JNI_OnLoad (milik Menu/Setup.cpp), TIDAK ADA global
//     Title/Heading/Icon/IconSize/Toast (judul di Menu.cpp::Init(),
//     ikon base64 di Menu.cpp::Icon()).
//
// main.cpp hasil generate BUKAN proyek lengkap: ia wajib diletakkan
// ke dalam salinan template LGLTeam (butuh Menu/, Includes/,
// KittyMemory, Dobby, xDL, Java overlay, Android.mk/CMake dari
// template itu). Header comment file hasil generate mencantumkan
// daftar file template yang dibutuhkan.
//
// LISENSI: template patokan berlisensi GPL-3.0, maka file hasil
// generate membawa header GPL-3.0 dan bila didistribusikan harus
// tetap GPL-3.0.

#include "ModMenuGenerator.h"
#include "PatchPresets.h"
#include "Patcher.h"
#include "Tool/Disassembler.h"
#include "Tool/Util.h"
#include "Il2cpp/Il2cpp.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fstream>
#include <jni.h>
#include <sstream>
#include <utility>

namespace ModMenuGenerator
{
namespace
{

std::vector<CollectedFeature> g_features;

// Java bridge untuk Copy/Export (didaftarkan Main.cpp via
// SetJavaBridge; lihat ModMenuGenerator.h). Null di mode inject.
JavaVM *g_javaVm = nullptr;
jobject g_activityRef = nullptr;

// Nama proyek -> nama file yang aman: huruf/digit/_ saja.
std::string SanitizeProjectName(const std::string &name)
{
    std::string out;
    for (char c : name)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
            out += c;
    }
    if (out.empty())
        out = "ModMenu";
    return out;
}

std::string BytesToHexSpaced(const std::vector<uint8_t> &bytes)
{
    std::string out;
    char buf[4];
    for (size_t i = 0; i < bytes.size(); i++)
    {
        std::snprintf(buf, sizeof(buf), "%02X", bytes[i]);
        if (i)
            out += ' ';
        out += buf;
    }
    return out;
}

std::string ToLowerStr(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ParseInt64(const std::string &s, int64_t &out)
{
    if (s.empty())
        return false;
    char *end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 0);
    if (end == s.c_str() || *end != '\0')
        return false;
    out = static_cast<int64_t>(v);
    return true;
}

bool ParseDouble(const std::string &s, double &out)
{
    if (s.empty())
        return false;
    char *end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0')
        return false;
    out = v;
    return true;
}

std::string TodayString()
{
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tmv);
    return buf;
}

bool Is64BitIntRet(const std::string &retName)
{
    return retName == "System.Int64" || retName == "System.UInt64";
}

bool IsFloatRet(const std::string &retName)
{
    return retName == "System.Single" || retName == "System.Double";
}

bool IsUnsignedRet(const std::string &retName)
{
    return retName.rfind("System.UInt", 0) == 0;
}

// Rakit byte patch TANPA menulis ke game (Patcher::assemble()).
bool BuildPatchBytes(MethodInfo *method, PatchPresets::PatchKind kind, int64_t intValue, double floatValue,
                     const std::string &retName, std::vector<uint8_t> &outBytes)
{
    Patcher p{method};
    switch (kind)
    {
    case PatchPresets::PatchKind::ReturnTrue:
        p.movBool(true);
        break;
    case PatchPresets::PatchKind::ReturnFalse:
        p.movBool(false);
        break;
    case PatchPresets::PatchKind::ReturnInt:
        if (Is64BitIntRet(retName))
        {
            if (IsUnsignedRet(retName))
                p.movUInt64(static_cast<uint64_t>(intValue));
            else
                p.movInt64(intValue);
        }
        else
        {
            if (IsUnsignedRet(retName))
                p.movUInt32(static_cast<uint32_t>(intValue));
            else
                p.movInt32(static_cast<int32_t>(intValue));
        }
        break;
    case PatchPresets::PatchKind::ReturnFloat:
        p.movFloat(static_cast<float>(floatValue));
        break;
    case PatchPresets::PatchKind::ReturnStringEmpty:
        // null string. Lihat catatan di PatchPresets.cpp.
        p.movPtr(nullptr);
        break;
    case PatchPresets::PatchKind::Nop:
    case PatchPresets::PatchKind::RetOnly:
        break;
    }
    p.ret();
    outBytes = p.assemble();
    return !outBytes.empty();
}

// Escape string C++ sederhana untuk disisipkan di antara "...".
std::string CppEscape(const std::string &s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out;
}

// Escape string Lua sederhana untuk disisipkan di antara "...".
std::string LuaEscape(const std::string &s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        else if (c == '\n')
            out += "\\n";
        else
            out += c;
    }
    return out;
}

// Nama kind yang sudah di-resolve -> string stabil (dipakai
// GenerateLuaScript; disimpan juga di Feature::resolvedKind).
const char *ResolvedKindName(PatchPresets::PatchKind kind)
{
    switch (kind)
    {
    case PatchPresets::PatchKind::ReturnTrue:
        return "return_true";
    case PatchPresets::PatchKind::ReturnFalse:
        return "return_false";
    case PatchPresets::PatchKind::ReturnInt:
        return "return_int";
    case PatchPresets::PatchKind::ReturnFloat:
        return "return_float";
    case PatchPresets::PatchKind::ReturnStringEmpty:
        return "return_string_empty";
    case PatchPresets::PatchKind::Nop:
        return "nop";
    case PatchPresets::PatchKind::RetOnly:
        return "ret_only";
    }
    return "ret_only";
}

// Panggilan tool.* Lua yang meng-apply patch fitur ini
// (lihat binding di LuaRunner.cpp).
std::string LuaPatchCall(const CollectedFeature &f)
{
    std::string cls = "\"" + LuaEscape(f.className) + "\"";
    std::string m = "\"" + LuaEscape(f.methodName) + "\"";
    if (f.resolvedKind == "return_true")
        return "tool.patchReturnTrue(" + cls + ", " + m + ")";
    if (f.resolvedKind == "return_false")
        return "tool.patchReturnFalse(" + cls + ", " + m + ")";
    if (f.resolvedKind == "return_int")
        return "tool.patchReturnInt(" + cls + ", " + m + ", " + f.patchValue + ")";
    if (f.resolvedKind == "return_float")
        return "tool.patchReturnFloat(" + cls + ", " + m + ", " + f.patchValue + ")";
    if (f.resolvedKind == "return_string_empty")
        return "tool.patchReturnNull(" + cls + ", " + m + ")";
    return "tool.patchSkip(" + cls + ", " + m + ")";
}

// Folder external files aplikasi via ClipboardHelper Java
// (getExternalFilesDir(null)). "" bila bridge tidak tersedia.
std::string ExternalFilesDir()
{
    if (!g_javaVm || !g_activityRef)
        return std::string();
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return std::string();
        attached = true;
    }
    std::string dir;
    jclass cls = env->FindClass("imgui/il2cpp/tool/ClipboardHelper");
    if (cls)
    {
        jmethodID mid =
            env->GetStaticMethodID(cls, "getExternalFilesDirPath", "(Landroid/content/Context;)Ljava/lang/String;");
        if (mid)
        {
            jstring jpath = (jstring)env->CallStaticObjectMethod(cls, mid, g_activityRef);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            else if (jpath)
            {
                const char *c = env->GetStringUTFChars(jpath, nullptr);
                if (c)
                {
                    dir = c;
                    env->ReleaseStringUTFChars(jpath, c);
                }
                env->DeleteLocalRef(jpath);
            }
        }
        env->DeleteLocalRef(cls);
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
    return dir;
}

// Patch bytes -> literal tabel Lua angka hex ("0xC0, 0x03, ...").
std::string GgByteTable(const std::vector<uint8_t> &bytes)
{
    std::string out;
    char buf[8];
    for (size_t i = 0; i < bytes.size(); i++)
    {
        std::snprintf(buf, sizeof(buf), "0x%02X", bytes[i]);
        if (i)
            out += ", ";
        out += buf;
    }
    return out;
}

// Script Game Guardian (API gg.*) dari daftar patch yang sama.
// Terjemahan yang dipakai — JUJUR, tanpa mengarang API:
//   * GG TIDAK bisa memanggil method IL2CPP by name (tidak ada
//     padanan tool.call / tool.patchReturnTrue di API gg.*).
//   * Yang bisa GG lakukan adalah MENULIS BYTE ke alamat memori.
//     Setiap patch diterjemahkan ke tulis byte mentah:
//     alamat = base(lib) + offset (base dari gg.getRangesList),
//     byte = hasil rakitan Patcher Libtool (mov + ret), persis byte
//     yang dipakai macro PATCH_SWITCH di main.cpp LGLTeam.
//   * ReturnTrue / ReturnFalse / ReturnInt / ReturnFloat / Nop
//     semuanya diterjemahkan dengan cara yang sama (byte patch) —
//     bedanya hanya isi byte-nya. gg.searchNumber TIDAK diperlukan
//     di sini karena alamatnya sudah diketahui (offset).
//   * Menu: gg.choice dalam loop gg.isVisible; feedback gg.toast.
//   * Hanya API gg.* resmi yang dipakai: getRangesList, setValues,
//     toast, alert, choice, isVisible, setVisible, sleep (+ contoh
//     searchNumber/getResults/editAll/clearResults di komentar).
std::string GenerateLuaScriptGG(const std::string &projectName)
{
    std::ostringstream out;
    std::string proj = SanitizeProjectName(projectName);
    std::string package;
    try
    {
        package = Il2cpp::getPackageName();
    }
    catch (...)
    {
        package = "unknown_package";
    }
    std::string libName = g_features.empty() ? "libil2cpp.so" : g_features[0].libName;

    out << "-- " << proj << " - Game Guardian script\n";
    out << "-- Generated by Libtool 1.0-dev (ModMenuGenerator) on " << TodayString() << "\n";
    out << "-- Target game package: " << package << "\n";
    out << "-- Target library: " << libName << "\n";
    out << "--\n";
    out << "-- CARA PAKAI (Game Guardian):\n";
    out << "--   1. Jalankan game, buka Game Guardian, pilih proses game.\n";
    out << "--   2. Jalankan script ini (ikon play di GG). Menu muncul saat\n";
    out << "--      ikon GG ditekan; pilih fitur untuk ON/OFF, pilih EXIT\n";
    out << "--      untuk keluar.\n";
    out << "--   3. Menyalakan fitur menulis byte patch ke memori game;\n";
    out << "--      mematikannya menulis kembali byte aslinya.\n";
    out << "--\n";
    out << "-- BATASAN (jujur - baca sebelum memakai):\n";
    out << "--   * Game Guardian TIDAK bisa memanggil method IL2CPP by name\n";
    out << "--     (tidak ada padanan tool.call / tool.patchReturnTrue di\n";
    out << "--     API gg.*). Patch di sini adalah TULIS BYTE MENTAH ke\n";
    out << "--     alamat = base(lib) + offset, byte = hasil rakitan Patcher\n";
    out << "--     Libtool (mov + ret) - byte yang sama dengan macro\n";
    out << "--     PATCH_SWITCH di main.cpp LGLTeam.\n";
    out << "--   * ReturnTrue / ReturnFalse / ReturnInt / ReturnFloat / Nop\n";
    out << "--     semuanya diterjemahkan dengan cara yang sama (byte\n";
    out << "--     patch); bedanya hanya isi byte-nya. Tidak ada yang\n";
    out << "--     dicari nilainya dengan gg.searchNumber karena alamatnya\n";
    out << "--     sudah diketahui (offset), jadi search tidak diperlukan.\n";
    out << "--   * Offset dicatat dari versi game yang sedang jalan saat\n";
    out << "--     generate. Setelah game update, offset BERUBAH - generate\n";
    out << "--     ulang dari game versi baru.\n";
    out << "--   * Menulis memori proses game butuh root / virtual space,\n";
    out << "--     sesuai cara Game Guardian dipakai di HP itu.\n";
    out << "--\n";
    out << "-- API gg.* yang dipakai (semuanya API resmi Game Guardian):\n";
    out << "--   gg.getRangesList, gg.setValues, gg.toast, gg.alert,\n";
    out << "--   gg.choice, gg.isVisible, gg.setVisible, gg.sleep.\n";
    out << "--\n";
    out << "-- Contoh pola search/edit generik (TIDAK dipakai script ini -\n";
    out << "-- hanya referensi bila suatu NILAI harus dicari dulu, bukan\n";
    out << "-- di-patch alamatnya):\n";
    out << "--   gg.searchNumber(\"999999\", gg.TYPE_DWORD)\n";
    out << "--   local r = gg.getResults(100)\n";
    out << "--   gg.editAll(\"888888\", gg.TYPE_DWORD)\n";
    out << "--   gg.clearResults()\n";
    out << "--   gg.toast(\"done\")\n";
    out << "--\n";
    out << "-- Features (" << g_features.size() << "):\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "--   [" << i << "] " << f.displayName << "  lib " << f.libName << "  offset " << f.offsetHex
            << "  (" << f.resolvedKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
        out << "--         address " << f.addressHex << " (saat generate; ASLR - jangan dipakai langsung)"
            << "  bytes: " << f.hexBytes << "  orig: " << f.originalHexBytes << "\n";
        if (!f.offsetRelative)
            out << "--         WARNING: offset di atas ABSOLUT (dladdr gagal saat generate).\n";
    }
    out << "\n";
    out << "local LIB_NAME = \"" << LuaEscape(libName) << "\"\n";
    out << "\n";
    out << "local function getLibBase(libName)\n";
    out << "  local ranges = gg.getRangesList(libName)\n";
    out << "  if ranges ~= nil and #ranges > 0 then\n";
    out << "    return ranges[1].start\n";
    out << "  end\n";
    out << "  return 0\n";
    out << "end\n";
    out << "\n";
    out << "local libBase = getLibBase(LIB_NAME)\n";
    out << "if libBase == 0 then\n";
    out << "  gg.alert(\"Library \" .. LIB_NAME .. \" tidak ditemukan.\\nPastikan game sudah jalan dan prosesnya dipilih di Game Guardian.\")\n";
    out << "  os.exit()\n";
    out << "end\n";
    out << "\n";
    out << "-- Tulis daftar byte ke alamat. Mengembalikan true bila berhasil.\n";
    out << "local function writeBytes(address, bytes)\n";
    out << "  local vals = {}\n";
    out << "  for i, b in ipairs(bytes) do\n";
    out << "    vals[i] = { address = address + i - 1, flags = gg.TYPE_BYTE, value = b }\n";
    out << "  end\n";
    out << "  return gg.setValues(vals)\n";
    out << "end\n";
    out << "\n";
    out << "gg.toast(\"" << LuaEscape(proj) << " dimuat: " << g_features.size() << " fitur - tekan ikon GG untuk menu\")\n";
    out << "\n";

    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        std::string tag = "feat" + std::to_string(i);
        out << "-- [" << i << "] " << f.displayName << " @ " << f.offsetHex << " (" << f.resolvedKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
        out << "local " << tag << "_patch = {" << GgByteTable(f.patchBytes) << "}\n";
        out << "local " << tag << "_orig = {" << GgByteTable(f.originalBytes) << "}\n";
        out << "local function " << tag << "_toggle(on)\n";
        if (f.offsetRelative)
            out << "  local addr = libBase + " << f.offsetHex << "\n";
        else
            out << "  -- WARNING: offset absolut (dladdr gagal saat generate); dipakai apa adanya.\n"
                << "  local addr = " << f.offsetHex << "\n";
        out << "  if on then\n";
        out << "    if not writeBytes(addr, " << tag << "_patch) then\n";
        out << "      gg.toast(\"" << LuaEscape(f.displayName) << ": gagal tulis patch\")\n";
        out << "      return false\n";
        out << "    end\n";
        out << "    gg.toast(\"" << LuaEscape(f.displayName) << ": ON\")\n";
        out << "  else\n";
        out << "    if not writeBytes(addr, " << tag << "_orig) then\n";
        out << "      gg.toast(\"" << LuaEscape(f.displayName) << ": gagal restore\")\n";
        out << "      return false\n";
        out << "    end\n";
        out << "    gg.toast(\"" << LuaEscape(f.displayName) << ": OFF\")\n";
        out << "  end\n";
        out << "  return true\n";
        out << "end\n";
        out << "\n";
    }

    out << "local items = {\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "  { label = \"" << LuaEscape(f.displayName) << "\", toggle = feat" << i << "_toggle },\n";
    }
    out << "}\n";
    out << "local states = {}\n";
    out << "for i = 1, #items do states[i] = false end\n";
    out << "\n";
    out << "while true do\n";
    out << "  if gg.isVisible(true) then\n";
    out << "    gg.setVisible(false)\n";
    out << "    local options = {}\n";
    out << "    for i, it in ipairs(items) do\n";
    out << "      if states[i] then options[i] = \"[ON]  \" .. it.label\n";
    out << "      else options[i] = \"[OFF] \" .. it.label end\n";
    out << "    end\n";
    out << "    options[#options + 1] = \"EXIT\"\n";
    out << "    local c = gg.choice(options, nil, \"" << LuaEscape(proj) << " - Game Guardian\")\n";
    out << "    if c == nil or c == #options then\n";
    out << "      gg.toast(\"" << LuaEscape(proj) << ": keluar\")\n";
    out << "      break\n";
    out << "    end\n";
    out << "    local want = not states[c]\n";
    out << "    if items[c].toggle(want) then\n";
    out << "      states[c] = want\n";
    out << "    end\n";
    out << "  end\n";
    out << "  gg.sleep(200)\n";
    out << "end\n";
    return out.str();
}

} // namespace

bool AddFeature(MethodInfo *method, const char *patchKind, const char *patchValue, std::string *reason)
{
    // (SWEEP-G11): tiap penolakan mengisi alasan supaya pemanggil bisa
    // menampilkannya — dulu AddFeature void dan return diam-diam.
    auto refuse = [reason](const char *msg) {
        if (reason)
            *reason = msg;
        return false;
    };
    if (!method)
        return refuse("Gagal: method null - tidak ada yang ditambahkan.");
    if (!method->methodPointer)
        return refuse("Gagal: method tidak punya methodPointer - tidak ada alamat untuk di-patch.");
    if (!patchKind)
        return refuse("Gagal: tidak ada jenis patch yang dipilih.");

    std::string kindStr = patchKind ? patchKind : "";
    std::string valueStr = patchValue ? patchValue : "";

    // 1. Resolusi kind: id preset dulu, lalu nama kind.
    PatchPresets::PatchKind kind = PatchPresets::PatchKind::RetOnly;
    int64_t intValue = 0;
    double floatValue = 0.0;
    bool resolved = false;
    if (const PatchPresets::Preset *preset = PatchPresets::FindById(kindStr.c_str()))
    {
        kind = preset->kind;
        intValue = preset->intValue;
        floatValue = preset->floatValue;
        resolved = true;
    }
    if (!resolved)
    {
        std::string low = ToLowerStr(kindStr);
        if (low == "return_true" || low == "returntrue")
            kind = PatchPresets::PatchKind::ReturnTrue;
        else if (low == "return_false" || low == "returnfalse")
            kind = PatchPresets::PatchKind::ReturnFalse;
        else if (low == "return_int" || low == "returnint")
            kind = PatchPresets::PatchKind::ReturnInt;
        else if (low == "return_float" || low == "returnfloat")
            kind = PatchPresets::PatchKind::ReturnFloat;
        else if (low == "return_string_empty" || low == "returnstringempty" || low == "return_string")
            kind = PatchPresets::PatchKind::ReturnStringEmpty;
        else if (low == "nop")
            kind = PatchPresets::PatchKind::Nop;
        else // "ret_only" atau tidak dikenal -> ret saja
            kind = PatchPresets::PatchKind::RetOnly;
    }

    // 2. Nilai eksplisit mengalahkan default preset.
    int64_t parsedInt = 0;
    double parsedFloat = 0.0;
    if (ParseInt64(valueStr, parsedInt))
        intValue = parsedInt;
    if (ParseDouble(valueStr, parsedFloat))
        floatValue = parsedFloat;

    // 3. Sesuaikan kind dengan return type sebenarnya: preset
    //    ReturnInt pada getter float (mis. GetHealth float) harus
    //    jadi ReturnFloat, dan sebaliknya.
    std::string retName;
    if (auto *rt = method->getReturnType())
        retName = rt->getName() ? rt->getName() : "";
    if (kind == PatchPresets::PatchKind::ReturnInt && IsFloatRet(retName))
    {
        kind = PatchPresets::PatchKind::ReturnFloat;
        floatValue = static_cast<double>(intValue);
    }
    else if (kind == PatchPresets::PatchKind::ReturnFloat && !IsFloatRet(retName) && retName != "System.Void")
    {
        kind = PatchPresets::PatchKind::ReturnInt;
        intValue = static_cast<int64_t>(floatValue);
    }

    // 4. Rakit patch bytes (TANPA apply) + baca original bytes.
    std::vector<uint8_t> patchBytes;
    if (!BuildPatchBytes(method, kind, intValue, floatValue, retName, patchBytes))
        return refuse("Gagal: tidak bisa merakit patch bytes untuk return type method ini.");
    std::vector<uint8_t> origBytes(patchBytes.size(), 0);
    // HARNESS (30 Nov, fix round 2): the old code memcpy'd straight from
    // methodPointer. A stale pointer (method from an unloaded game /
    // PROT_NONE page) segfaulted the UI thread (proven by
    // tests-host/test_modmenu). Refuse when the code is not readable.
    if (!Disassembler::IsReadable(method->methodPointer, patchBytes.size()))
    {
        LOGE("AddFeature refused: methodPointer %p unreadable (%zu bytes)", method->methodPointer,
             patchBytes.size());
        return refuse("Gagal: kode method tidak bisa dibaca (method mungkin dari game yang sudah tidak jalan).");
    }
    std::memcpy(origBytes.data(), method->methodPointer, patchBytes.size());

    // 5. Offset terhadap base libil2cpp.so via dladdr() + alamat absolut.
    // offsetHex relatif (dipakai PATCH_SWITCH / GG: base + offset);
    // addressHex absolut hanya dokumentasi (ASLR menggesernya tiap jalan).
    std::string offsetHex;
    std::string addressHex;
    bool offsetRelative = true;
    {
        Dl_info info{};
        uintptr_t addr = reinterpret_cast<uintptr_t>(method->methodPointer);
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(addr));
            addressHex = buf;
        }
        if (dladdr(method->methodPointer, &info) && info.dli_fbase)
        {
            uintptr_t offset = addr - reinterpret_cast<uintptr_t>(info.dli_fbase);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(offset));
            offsetHex = buf;
        }
        else
        {
            // Fallback: dladdr gagal — offsetHex = alamat absolut.
            // Generator menandai ini (offsetRelative == false) supaya
            // tidak dipakai buta sebagai offset relatif.
            offsetHex = addressHex;
            offsetRelative = false;
        }
    }

    CollectedFeature f;
    f.method = method;
    f.className = method->getClass() && method->getClass()->getName() ? method->getClass()->getName() : "?";
    f.methodName = method->getName() ? method->getName() : "?";
    f.libName = "libil2cpp.so";
    f.offsetHex = offsetHex;
    f.addressHex = addressHex;
    f.offsetRelative = offsetRelative;
    f.hexBytes = BytesToHexSpaced(patchBytes);
    f.originalHexBytes = BytesToHexSpaced(origBytes);
    f.returnType = retName;
    f.patchKind = kindStr;
    f.resolvedKind = ResolvedKindName(kind);
    if (kind == PatchPresets::PatchKind::ReturnInt)
        f.patchValue = std::to_string(intValue);
    else if (kind == PatchPresets::PatchKind::ReturnFloat)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", floatValue);
        f.patchValue = buf;
    }
    else if (kind == PatchPresets::PatchKind::ReturnTrue)
        f.patchValue = "true";
    else if (kind == PatchPresets::PatchKind::ReturnFalse)
        f.patchValue = "false";
    else
        f.patchValue = "";
    f.displayName = f.className + "::" + f.methodName;
    f.patchBytes = patchBytes;
    f.originalBytes = origBytes;

    // Ganti bila method sudah ada (satu method = satu fitur).
    for (auto &old : g_features)
    {
        if (old.method == method)
        {
            old = f;
            if (reason)
                *reason = "Diperbarui (method sudah ada di daftar - diganti).";
            return true;
        }
    }
    g_features.push_back(std::move(f));
    if (reason)
        *reason = "Ditambahkan.";
    return true;
}

void RemoveFeature(MethodInfo *method)
{
    g_features.erase(std::remove_if(g_features.begin(), g_features.end(),
                                    [method](const CollectedFeature &f) { return f.method == method; }),
                     g_features.end());
}

void Clear()
{
    g_features.clear();
}

const std::vector<CollectedFeature> &Features()
{
    return g_features;
}

// ---- Jembatan analisis -> generator (Workstream 5, fix round 2) ----
bool HasFeature(MethodInfo *method)
{
    if (!method)
        return false;
    for (auto &f : g_features)
    {
        if (f.method == method)
            return true;
    }
    return false;
}

bool AddFeatureFromAnalysis(MethodInfo *method, const char *patchKind, const char *patchValue,
                            std::string &status)
{
    if (!method || !method->methodPointer)
    {
        status = "Gagal: method tidak punya methodPointer - tidak ada alamat untuk di-patch.";
        return false;
    }
    if (!patchKind || patchKind[0] == '\0')
    {
        status = "Gagal: tidak ada saran patch yang dipilih.";
        return false;
    }
    bool existed = HasFeature(method);
    std::string addReason;
    if (!AddFeature(method, patchKind, patchValue, &addReason))
    {
        status = addReason.empty() ? "Gagal: generator menolak fitur ini (periksa preset / return type method)."
                                   : addReason;
        return false;
    }
    if (!HasFeature(method))
    {
        status = "Gagal: generator menolak fitur ini (periksa preset / return type method).";
        return false;
    }
    // Cari fitur yang baru masuk untuk menyebut namanya di status.
    std::string name;
    for (auto &f : g_features)
    {
        if (f.method == method)
        {
            name = f.displayName + " -> " + f.resolvedKind +
                   (f.patchValue.empty() ? "" : " = " + f.patchValue) + " @ " + f.offsetHex;
            break;
        }
    }
    status = (existed ? "Diperbarui di Mod Menu: " : "Ditambahkan ke Mod Menu: ") + name +
             ". Buka tab Generator untuk Generate main.cpp / Lua.";
    return true;
}

std::string GenerateMainCpp(const std::string &projectName)
{
    // (SWEEP-G2, 30 Nov 16:49 WIB): tanpa fitur, kembalikan "" seperti
    // GenerateLuaScript — dulu main.cpp "kosong" (hanya Category_)
    // tetap dihasilkan dan UI mengklaim "main.cpp siap."
    if (g_features.empty())
        return std::string();
    std::ostringstream out;
    std::string proj = SanitizeProjectName(projectName);
    std::string package;
    try
    {
        package = Il2cpp::getPackageName();
    }
    catch (...)
    {
        package = "unknown_package";
    }

    // ---- header lisensi + info generate (GPL-3.0) ----
    out << "// SPDX-License-Identifier: GPL-3.0-only\n";
    out << "//\n";
    out << "// " << proj << " - generated mod menu (main.cpp)\n";
    out << "// Generated by Libtool 1.0-dev (ModMenuGenerator) on " << TodayString() << "\n";
    out << "// Target game package: " << package << "\n";
    out << "// Target library: libil2cpp.so (offsets below are relative to its base)\n";
    out << "//\n";
    out << "// Based on the LGLTeam Android-Mod-Menu template\n";
    out << "// (https://github.com/LGLTeam/Android-Mod-Menu, commit bdc5184),\n";
    out << "// licensed under the GNU General Public License v3.0.\n";
    out << "//\n";
    out << "// This file is a MODIFICATION / DERIVATIVE of that GPL-3.0\n";
    out << "// template: if you distribute it (or a build containing it),\n";
    out << "// you MUST keep it under GPL-3.0, keep this notice, and make\n";
    out << "// the corresponding source available (GPL-3.0 sections 4-6).\n";
    out << "// Copyright notices of the original template authors apply;\n";
    out << "// see the template's LICENSE file and Credits in its README.\n";
    out << "//\n";
    out << "// HOW TO USE (template LGLTeam):\n";
    out << "//   1. Clone the template repo above.\n";
    out << "//   2. Replace app/src/main/jni/Main.cpp with THIS file.\n";
    out << "//   3. Keep the rest of the template as-is:\n";
    out << "//        app/src/main/jni/Menu/Menu.hpp, Menu.cpp,\n";
    out << "//        app/src/main/jni/Menu/Jni.hpp, Jni.cpp, Setup.cpp,\n";
    out << "//        app/src/main/jni/Includes/Macros.h, obfuscate.h,\n";
    out << "//        app/src/main/jni/Includes/Logger.h, Utils.hpp,\n";
    out << "//        app/src/main/jni/KittyMemory/ (MemoryPatch.hpp, ...),\n";
    out << "//        app/src/main/jni/Dobby/ (include via #include \"dobby.h\"),\n";
    out << "//        app/src/main/jni/xDL/,\n";
    out << "//        app/src/main/java/com/android/support/:\n";
    out << "//          Main.java, Menu.java, Preferences.java, Launcher.java,\n";
    out << "//          MainActivity.java, DialogHelper.java, CrashHandler.java.\n";
    out << "//   4. Build with the template's Android.mk / CMake setup\n";
    out << "//      (ARMv7 + ARM64; Android 4.4-16 per template README).\n";
    out << "//   5. Offsets below were captured from the game version that\n";
    out << "//      was running when Libtool generated this file. After a\n";
    out << "//      game update, re-capture them (offsets change).\n";
    out << "//\n";
    out << "// Menu title / icon are NOT globals in this file - the template\n";
    out << "// does not read any Title/Heading/Icon variable. Set the title\n";
    out << "// in Menu.cpp::Init() (setText, HTML marquee) and the icon in\n";
    out << "// Menu.cpp::Icon() (base64 PNG string). Do NOT define another\n";
    out << "// Icon() here: Menu.cpp already provides it.\n";
    out << "//\n";
    out << "// There is exactly ONE JNI_OnLoad in a template project, in\n";
    out << "// Menu/Setup.cpp (it registers all natives). This file must\n";
    out << "// NOT define JNI_OnLoad - a second definition is a duplicate\n";
    out << "// symbol at link time.\n";
    out << "//\n";
    out << "// Features (" << g_features.size() << "):\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "//   [" << i << "] " << f.displayName << "  lib " << f.libName << "  offset " << f.offsetHex
            << "  (" << f.resolvedKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
        out << "//         address " << f.addressHex << " (saat generate; ASLR - jangan dipakai langsung)"
            << "  bytes: " << f.hexBytes << "  orig: " << f.originalHexBytes << "\n";
        if (!f.offsetRelative)
            out << "//         WARNING: offset di atas ABSOLUT (dladdr gagal saat generate) -\n"
                << "//         JANGAN dipakai sebagai offset relatif; generate ulang.\n";
    }
    out << "\n";

    out << "#include <pthread.h>\n";
    out << "#include <unistd.h>\n";
    out << "#include <dlfcn.h>\n";
    out << "#include <string>\n";
    out << "#include <jni.h>\n";
    out << "\n";
    out << "// Template headers (LGLTeam Android-Mod-Menu):\n";
    out << "#include \"Menu/Menu.hpp\"\n";
    out << "#include \"Menu/Jni.hpp\"\n";
    out << "#include \"Includes/Macros.h\"\n";
    out << "#include \"Includes/obfuscate.h\"  // AY obfuscator (template)\n";
    out << "#include \"Includes/Utils.hpp\"    // isLibraryLoaded()\n";
    out << "#include \"KittyMemory/MemoryPatch.hpp\"\n";
    out << "#include \"KittyMemory/KittyMemory.h\"\n";
    out << "#include \"dobby.h\"  // DobbyHook, di root jni template\n";
    out << "\n";
    out << "// Fallback bila Includes/obfuscate.h tidak ada di proyek ini:\n";
    out << "#ifndef OBFUSCATE\n";
    out << "#define OBFUSCATE(str) (str)\n";
    out << "#endif\n";
    out << "\n";
    out << "#define targetLibName OBFUSCATE(\"libil2cpp.so\")\n";
    out << "\n";

    out << "// ------------------------------------------------------------------\n";
    out << "// Patch table: offset relatif terhadap base libil2cpp.so.\n";
    out << "// patchHex  = byte hasil rakitan Patcher (mov + ret).\n";
    out << "// origHex   = byte asli method (untuk Restore).\n";
    out << "// Tabel ini sumber metadata patch; apply/restore-nya lewat\n";
    out << "// macro PATCH_SWITCH di Changes() di bawah (macro itu sendiri\n";
    out << "// memakai MemoryPatch::createWithHex di balik layar).\n";
    out << "// ------------------------------------------------------------------\n";
    out << "struct GeneratedFeature {\n";
    out << "    const char *displayName;\n";
    out << "    const char *className;\n";
    out << "    const char *methodName;\n";
    out << "    const char *libName;\n";
    out << "    uint64_t offset;\n";
    out << "    const char *patchHex;\n";
    out << "    const char *origHex;\n";
    out << "};\n";
    out << "\n";
    out << "static const GeneratedFeature kFeatures[] = {\n";
    for (const auto &f : g_features)
    {
        out << "    {\"" << CppEscape(f.displayName) << "\", \"" << CppEscape(f.className) << "\", \""
            << CppEscape(f.methodName) << "\", \"" << CppEscape(f.libName) << "\", " << f.offsetHex << ", \""
            << f.hexBytes << "\", \"" << f.originalHexBytes << "\"},\n";
    }
    out << "};\n";
    out << "static const size_t kFeatureCount = sizeof(kFeatures) / sizeof(kFeatures[0]);\n";
    out << "\n";

    out << "// ------------------------------------------------------------------\n";
    out << "// Feature list - gramatika template (string DSL \"Tipe_Nama...\").\n";
    out << "// Do not change or translate the first text unless you know what\n";
    out << "// you are doing (komentar template).\n";
    out << "//\n";
    out << "// Nomor fitur dihitung OTOMATIS dari 0, hanya untuk tipe yang\n";
    out << "// dihitung. Category_, ButtonLink_, RichTextView_ dan\n";
    out << "// RichWebView_ TIDAK dihitung dan TIDAK BOLEH diberi nomor.\n";
    out << "// Di bawah ini elemen [0] adalah Category_ (judul seksi, tidak\n";
    out << "// dihitung), jadi Toggle pertama bernomor fitur 0 walaupun ia\n";
    out << "// elemen array ke-1. Preferences.java menghitung dengan aturan\n";
    out << "// yang sama, jadi featNum di Changes() selalu 0..N-1.\n";
    out << "//\n";
    out << "// Didaftarkan sebagai native Menu.GetFeatureList() oleh\n";
    out << "// Menu/Setup.cpp::RegisterMenu; dipanggil Menu.java:115.\n";
    out << "// ------------------------------------------------------------------\n";
    out << "jobjectArray GetFeatureList(JNIEnv *env, jobject context) {\n";
    out << "    (void)context;\n";
    out << "    const char *features[] = {\n";
    out << "        \"Category_" << CppEscape(proj) << "\",\n";
    for (const auto &f : g_features)
    {
        // Nama toggle: Class_Method, aman untuk parser Java template.
        std::string toggle = f.className + "_" + f.methodName;
        for (auto &c : toggle)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)))
                c = '_';
        }
        out << "        \"Toggle_" << toggle << "\", // " << f.displayName << " @ " << f.offsetHex << "\n";
    }
    out << "    };\n";
    out << "    const int count = sizeof(features) / sizeof(features[0]);\n";
    out << "    jclass stringClass = env->FindClass(\"java/lang/String\");\n";
    out << "    jobjectArray ret = env->NewObjectArray(count, stringClass, env->NewStringUTF(\"\"));\n";
    out << "    for (int i = 0; i < count; i++) {\n";
    out << "        env->SetObjectArrayElement(ret, i, env->NewStringUTF(features[i]));\n";
    out << "    }\n";
    out << "    return ret;\n";
    out << "}\n";
    out << "\n";

    out << "// ------------------------------------------------------------------\n";
    out << "// Changes - SATU-SATUNYA callback fitur (template).\n";
    out << "// Didaftarkan Menu/Setup.cpp::RegisterPreferences pada class\n";
    out << "// com/android/support/Preferences, signature JNI\n";
    out << "//   (Landroid/content/Context;ILjava/lang/String;IJZLjava/lang/String;)V\n";
    out << "// Java Preferences.java:25 mendeklarasikannya dan memanggilnya\n";
    out << "// dari semua handler UI (toggle, seekbar, input, spinner, radio).\n";
    out << "//   featNum  = nomor fitur (0..N-1, lihat GetFeatureList)\n";
    out << "//   boolean  = on/off untuk Toggle_/CheckBox_/ButtonOnOff_\n";
    out << "//   value    = nilai SeekBar_ / Spinner_ / RadioButton_\n";
    out << "//   text     = isi InputValue_/InputText_/InputLValue_\n";
    out << "//   Lvalue   = nilai long InputLValue_\n";
    out << "// Macro PATCH_SWITCH (Includes/Macros.h) memanggil\n";
    out << "// MemoryPatch::createWithHex(lib, offset, hex) di balik layar\n";
    out << "// (offset string diselesaikan terhadap base libil2cpp.so,\n";
    out << "// ASLR-safe) - Modify() saat on, Restore() saat off.\n";
    out << "// ------------------------------------------------------------------\n";
    out << "void Changes(JNIEnv *env, jclass clazz, jobject obj,\n";
    out << "             jint featNum, jstring featName, jint value,\n";
    out << "             jlong Lvalue, jboolean boolean, jstring text) {\n";
    out << "    (void)env; (void)clazz; (void)obj; (void)featName;\n";
    out << "    (void)value; (void)Lvalue; (void)text;\n";
    out << "    switch (featNum) {\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "    case " << i << ": // " << f.displayName << " @ " << f.offsetHex << " (" << f.resolvedKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
        if (!f.offsetRelative)
            out << "        // WARNING: offset di atas absolut (dladdr gagal saat generate) -\n"
                << "        // PATCH_SWITCH menyelesaikannya terhadap base lib; generate ulang.\n";
        out << "        PATCH_SWITCH(OBFUSCATE(\"" << CppEscape(f.libName) << "\"), \"" << f.offsetHex << "\", \""
            << f.hexBytes << "\", boolean);\n";
        out << "        break;\n";
    }
    out << "    default:\n";
    out << "        break;\n";
    out << "    }\n";
    out << "}\n";
    out << "\n";

    out << "// ------------------------------------------------------------------\n";
    out << "// hack_thread - pola template: tunggu libil2cpp.so termuat\n";
    out << "// (isLibraryLoaded dari Includes/Utils.hpp), lalu diam.\n";
    out << "// Patch TIDAK langsung di-apply: user mengaktifkan lewat\n";
    out << "// floating menu (Changes). Hook Dobby opsional di bawah.\n";
    out << "// ------------------------------------------------------------------\n";
    out << "void *hack_thread(void *) {\n";
    out << "    while (!isLibraryLoaded(targetLibName)) {\n";
    out << "        sleep(1);\n";
    out << "    }\n";
    out << "    sleep(2); // beri waktu game menyelesaikan init IL2CPP\n";
    out << "    // Contoh hook Dobby (opsional, non-aktif):\n";
    out << "    //   void *target = (void *)(KittyMemory::getLibraryMap(\n";
    out << "    //       targetLibName).startAddress + 0x123456);\n";
    out << "    //   DobbyHook(target, (void *)my_hook, (void **)&orig_fn);\n";
    out << "    return nullptr;\n";
    out << "}\n";
    out << "\n";
    out << "__attribute__((constructor))\n";
    out << "void lib_main() {\n";
    out << "    pthread_t ptid;\n";
    out << "    pthread_create(&ptid, nullptr, hack_thread, nullptr);\n";
    out << "}\n";
    out << "\n";
    out << "// NOTE: tidak ada JNI_OnLoad di file ini - satu-satunya\n";
    out << "// JNI_OnLoad proyek template ada di Menu/Setup.cpp.\n";
    return out.str();
}

// Script untuk tool ini (binding tool.* + tabel global `menu`).
std::string GenerateLuaScriptTool(const std::string &projectName)
{
    std::ostringstream out;
    std::string proj = SanitizeProjectName(projectName);
    std::string package;
    try
    {
        package = Il2cpp::getPackageName();
    }
    catch (...)
    {
        package = "unknown_package";
    }

    out << "-- " << proj << " - generated Lua script\n";
    out << "-- Generated by Libtool 1.0-dev (ModMenuGenerator) on " << TodayString() << "\n";
    out << "-- Target game package: " << package << "\n";
    out << "-- From the Tools tab patches (automatic - no manual re-entry).\n";
    out << "--\n";
    out << "-- HOW TO USE:\n";
    out << "--   1. Paste this script into the Lua tab and press Run, or\n";
    out << "--      save it as a .lua file and run it from the file picker.\n";
    out << "--   2. Running it builds the `menu` table below; the toggles\n";
    out << "--      appear inside Libtool (Lua tab, \"Menu dari script\").\n";
    out << "--   3. Toggling ON applies the patch, toggling OFF restores it\n";
    out << "--      (tool.restorePatch). Patches only work while the game\n";
    out << "--      is running; offsets change after a game update.\n";
    out << "--\n";
    out << "-- Features (" << g_features.size() << "):\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "--   [" << i << "] " << f.displayName << "  lib " << f.libName << "  offset " << f.offsetHex
            << "  (" << f.resolvedKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
        out << "--         address " << f.addressHex << " (saat generate; ASLR - jangan dipakai langsung)"
            << "  bytes: " << f.hexBytes << "  orig: " << f.originalHexBytes << "\n";
    }
    out << "\n";
    out << "menu = {\n";
    for (const auto &f : g_features)
    {
        out << "    { type = \"toggle\", label = \"" << LuaEscape(f.displayName) << "\", value = false,\n";
        out << "      -- lib " << f.libName << " offset " << f.offsetHex << " bytes " << f.hexBytes << "\n";
        out << "      onToggle = function(on)\n";
        out << "        if on then " << LuaPatchCall(f) << "\n";
        out << "        else tool.restorePatch(\"" << LuaEscape(f.className) << "\", \"" << LuaEscape(f.methodName)
            << "\") end\n";
        out << "      end },\n";
    }
    out << "}\n";
    out << "\n";
    out << "tool.log(\"menu '" << proj << "' dimuat: " << g_features.size() << " toggle\")\n";
    return out.str();
}

std::string GenerateLuaScript(const std::string &projectName, LuaTarget target)
{
    if (g_features.empty())
        return std::string();
    if (target == LuaTarget::GameGuardian)
        return GenerateLuaScriptGG(projectName);
    return GenerateLuaScriptTool(projectName);
}

// (SWEEP-G26, 30 Nov 16:49 WIB): GeneratePatchJson() ikut DIHAPUS —
// satu-satunya pemakai adalah SaveGenerated() yang sudah dihapus di
// atas; grep 30 Nov 2026: 0 pemanggil tersisa di seluruh tree.

// (SWEEP-G26): SaveGenerated() DIHAPUS — tidak ada pemanggil di
// seluruh tree; jalur tulis yang dipakai UI adalah
// ExportGenerated()/ExportText() di bawah.

// ---- Copy / Export (REDESIGN.md §9.4) ----

void SetJavaBridge(JavaVM *vm, jobject activity)
{
    if (!vm || !activity)
        return;
    // Dipanggil dari pemanggilan JNI (sudah attached), jadi GetEnv
    // berhasil tanpa AttachCurrentThread.
    JNIEnv *env = nullptr;
    if (vm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK || !env)
        return;
    if (g_activityRef)
    {
        env->DeleteGlobalRef(g_activityRef);
        g_activityRef = nullptr;
    }
    g_activityRef = env->NewGlobalRef(activity);
    g_javaVm = vm;
}

bool CopyToClipboard(const std::string &text)
{
    if (!g_javaVm || !g_activityRef)
        return false;
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return false;
        attached = true;
    }
    bool ok = false;
    jclass cls = env->FindClass("imgui/il2cpp/tool/ClipboardHelper");
    if (cls)
    {
        jmethodID mid =
            env->GetStaticMethodID(cls, "copyToClipboard", "(Landroid/content/Context;Ljava/lang/String;)Z");
        if (mid)
        {
            jstring jtext = env->NewStringUTF(text.c_str());
            ok = env->CallStaticBooleanMethod(cls, mid, g_activityRef, jtext) == JNI_TRUE;
            if (env->ExceptionCheck())
            {
                env->ExceptionClear();
                ok = false;
            }
            env->DeleteLocalRef(jtext);
        }
        env->DeleteLocalRef(cls);
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
    return ok;
}

bool ExportText(const std::string &fileName, const std::string &content, std::string &outPath)
{
    // Folder yang bisa dijangkau user (external files) bila bridge
    // tersedia; fallback ke getDataPath() (mode inject / tanpa bridge).
    std::string dir = ExternalFilesDir();
    if (dir.empty())
        dir = Il2cpp::getDataPath();
    std::string full = dir + "/" + fileName;
    std::ofstream f(full, std::ios::binary | std::ios::trunc);
    if (!f.is_open())
        return false;
    f << content;
    f.close();
    if (!f)
        return false;
    outPath = full;
    return true;
}

bool ExportGenerated(const std::string &projectName, std::string &outCppPath, std::string &outLuaPath,
                     LuaTarget luaTarget)
{
    if (g_features.empty())
        return false;
    std::string proj = SanitizeProjectName(projectName);
    if (!ExportText("ModMenu_" + proj + "_main.cpp", GenerateMainCpp(projectName), outCppPath))
        return false;
    // (SWEEP-G3): teruskan target yang dipilih user (Tool / Game
    // Guardian) — dulu selalu target Tool.
    if (!ExportText("ModMenu_" + proj + (luaTarget == LuaTarget::GameGuardian ? "_gg.lua" : ".lua"),
                    GenerateLuaScript(projectName, luaTarget), outLuaPath))
        return false;
    return true;
}

bool ExportLuaScript(const std::string &projectName, std::string &outPath, LuaTarget target)
{
    if (g_features.empty())
        return false;
    std::string proj = SanitizeProjectName(projectName);
    std::string fileName = "ModMenu_" + proj + (target == LuaTarget::GameGuardian ? "_gg.lua" : ".lua");
    return ExportText(fileName, GenerateLuaScript(projectName, target), outPath);
}

} // namespace ModMenuGenerator
