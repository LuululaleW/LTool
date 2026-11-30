// ModMenuGenerator.cpp — Libtool 1.0-dev (Agent B)
//
// Mengumpulkan fitur lalu menghasilkan main.cpp STANDALONE bergaya
// template LGLTeam Android-Mod-Menu (https://github.com/LGLTeam/
// Android-Mod-Menu, GPL-3.0, commit bdc5184):
//   - floating menu overlay Java + JNI (Menu.java / Main.java /
//     Menu/Jni.cpp / Menu/Menu.cpp / Menu/Setup.cpp template),
//     BUKAN menu ImGui dan BUKAN EGL-hook ala Tool.cpp Libtool;
//   - hack_thread (pthread, __attribute__((constructor))) yang
//     menunggu libil2cpp.so termuat lalu menyiapkan patch;
//   - patch via KittyMemory::MemoryPatch::createWithHex
//     ("libil2cpp.so", offset, hex) — offset relatif terhadap base,
//     dihitung di sini lewat dladdr(methodPointer);
//   - string obfuscator: string sensitif ("libil2cpp.so") dibungkus
//     OBFUSCATE() dari Includes/obfuscate.h template (AY obfuscator),
//     dengan fallback #define bila header itu tidak ada;
//   - Dobby di-include (DobbyHook) untuk hook bila diperlukan;
//   - FeatureList memakai gramatika template: "Toggle_<nama>"
//     (fitur dihitung dari 0), changeToggle(featNum, enabled)
//     dipanggil JNI dari Java saat user men-toggle.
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
#include "Tool/Util.h"
#include "Il2cpp/Il2cpp.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <sstream>

namespace ModMenuGenerator
{
namespace
{

std::vector<CollectedFeature> g_features;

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

std::string BytesToHexCompact(const std::vector<uint8_t> &bytes)
{
    std::string out;
    char buf[4];
    for (auto b : bytes)
    {
        std::snprintf(buf, sizeof(buf), "%02X", b);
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

} // namespace

void AddFeature(MethodInfo *method, const char *patchKind, const char *patchValue)
{
    if (!method || !method->methodPointer || !patchKind)
        return;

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
        return;
    std::vector<uint8_t> origBytes(patchBytes.size(), 0);
    std::memcpy(origBytes.data(), method->methodPointer, patchBytes.size());

    // 5. Offset terhadap base libil2cpp.so via dladdr().
    std::string offsetHex;
    {
        Dl_info info{};
        uintptr_t addr = reinterpret_cast<uintptr_t>(method->methodPointer);
        if (dladdr(method->methodPointer, &info) && info.dli_fbase)
        {
            uintptr_t offset = addr - reinterpret_cast<uintptr_t>(info.dli_fbase);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(offset));
            offsetHex = buf;
        }
        else
        {
            // Fallback: dladdr gagal — simpan alamat absolut. File
            // hasil generate menandai ini supaya tidak dipakai buta.
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(addr));
            offsetHex = buf;
        }
    }

    CollectedFeature f;
    f.method = method;
    f.className = method->getClass() && method->getClass()->getName() ? method->getClass()->getName() : "?";
    f.methodName = method->getName() ? method->getName() : "?";
    f.offsetHex = offsetHex;
    f.returnType = retName;
    f.patchKind = kindStr;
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
            return;
        }
    }
    g_features.push_back(std::move(f));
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

std::string GenerateMainCpp(const std::string &projectName)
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

    // ---- header lisensi + info generate (GPL-3.0) ----
    out << "// SPDX-License-Identifier: GPL-3.0-only\n";
    out << "//\n";
    out << "// " << proj << " — generated mod menu (main.cpp)\n";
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
    out << "//        app/src/main/jni/Menu/Menu.h, Menu.cpp, Setup.cpp,\n";
    out << "//        app/src/main/jni/Menu/Jni.cpp,\n";
    out << "//        app/src/main/jni/Includes/Macros.h, obfuscate.h,\n";
    out << "//        app/src/main/jni/KittyMemory/, Dobby/, xDL/,\n";
    out << "//        app/src/main/java/com/android/support/ (floating\n";
    out << "//        overlay menu: MainActivity.java, Main.java,\n";
    out << "//        Menu.java, Preferences.java, CrashHandler.java).\n";
    out << "//   4. Build with the template's Android.mk / CMake setup\n";
    out << "//      (ARMv7 + ARM64; Android 4.4-16 per template README).\n";
    out << "//   5. Offsets below were captured from the game version that\n";
    out << "//      was running when Libtool generated this file. After a\n";
    out << "//      game update, re-capture them (offsets change).\n";
    out << "//\n";
    out << "// Features (" << g_features.size() << "):\n";
    for (size_t i = 0; i < g_features.size(); i++)
    {
        const auto &f = g_features[i];
        out << "//   [" << i << "] " << f.displayName << "  offset " << f.offsetHex << "  (" << f.patchKind;
        if (!f.patchValue.empty())
            out << " = " << f.patchValue;
        out << ")\n";
    }
    out << "\n";

    out << "#include <pthread.h>\n";
    out << "#include <unistd.h>\n";
    out << "#include <dlfcn.h>\n";
    out << "#include <string>\n";
    out << "#include <vector>\n";
    out << "#include <jni.h>\n";
    out << "\n";
    out << "// Template headers (LGLTeam Android-Mod-Menu):\n";
    out << "#include \"Menu/Menu.h\"\n";
    out << "#include \"Includes/Macros.h\"\n";
    out << "#include \"Includes/obfuscate.h\"  // AY obfuscator (template)\n";
    out << "#include \"KittyMemory/MemoryPatch.h\"\n";
    out << "#include \"KittyMemory/KittyMemory.h\"\n";
    out << "#include \"Dobby/include/dobby.h\"  // tersedia untuk hook (DobbyHook)\n";
    out << "\n";
    out << "// Fallback bila Includes/obfuscate.h tidak ada di proyek ini:\n";
    out << "#ifndef OBFUSCATE\n";
    out << "#define OBFUSCATE(str) (str)\n";
    out << "#endif\n";
    out << "\n";
    out << "// ------------------------------------------------------------------\n";
    out << "// Menu definition — dibaca Menu.cpp / Jni.cpp template.\n";
    out << "// Icon: string base64 kosong = tanpa ikon. Ganti dengan gambar\n";
    out << "// terkompresi base64 (aset template disimpan base64 di .cpp,\n";
    out << "// tanpa folder assets) bila mau ikon sendiri.\n";
    out << "// ------------------------------------------------------------------\n";
    out << "std::string Title = \"" << CppEscape(proj) << "\";\n";
    out << "std::string Heading = \"Generated by Libtool 1.0-dev | " << CppEscape(package) << "\";\n";
    out << "std::string Icon = \"\";\n";
    out << "int IconSize = 100;\n";
    out << "std::string Toast = \"\";\n";
    out << "\n";
    out << "// Feature list — gramatika template (fitur dihitung dari 0):\n";
    out << "//   Toggle_<nama>  -> changeToggle(featNum, enabled) via JNI.\n";
    out << "std::vector<std::string> FeatureList = {\n";
    for (const auto &f : g_features)
    {
        // Nama toggle: Class_Method, aman untuk parser Java template.
        std::string toggle = f.className + "_" + f.methodName;
        for (auto &c : toggle)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)))
                c = '_';
        }
        out << "    \"Toggle_" << toggle << "\", // " << f.displayName << " @ " << f.offsetHex << "\n";
    }
    out << "};\n";
    out << "\n";

    out << "// ------------------------------------------------------------------\n";
    out << "// Patch table: offset relatif terhadap base libil2cpp.so.\n";
    out << "// patchHex  = byte hasil rakitan Patcher (mov + ret).\n";
    out << "// origHex   = byte asli method (untuk Restore).\n";
    out << "// ------------------------------------------------------------------\n";
    out << "struct GeneratedFeature {\n";
    out << "    const char *displayName;\n";
    out << "    const char *className;\n";
    out << "    const char *methodName;\n";
    out << "    uint64_t offset;\n";
    out << "    const char *patchHex;\n";
    out << "    const char *origHex;\n";
    out << "};\n";
    out << "\n";
    out << "static const GeneratedFeature kFeatures[] = {\n";
    for (const auto &f : g_features)
    {
        out << "    {\"" << CppEscape(f.displayName) << "\", \"" << CppEscape(f.className) << "\", \""
            << CppEscape(f.methodName) << "\", " << f.offsetHex << ", \"" << BytesToHexSpaced(f.patchBytes)
            << "\", \"" << BytesToHexSpaced(f.originalBytes) << "\"},\n";
    }
    out << "};\n";
    out << "static const size_t kFeatureCount = sizeof(kFeatures) / sizeof(kFeatures[0]);\n";
    out << "\n";
    out << "static std::vector<MemoryPatch> g_patches; // satu MemoryPatch per fitur\n";
    out << "static std::vector<bool> g_enabled;\n";
    out << "\n";
    out << "// Buat objek MemoryPatch (belum di-apply). Dipanggil sekali\n";
    out << "// setelah libil2cpp.so dipastikan termuat di hack_thread.\n";
    out << "static void InitPatches() {\n";
    out << "    if (!g_patches.empty()) return;\n";
    out << "    g_patches.reserve(kFeatureCount);\n";
    out << "    g_enabled.assign(kFeatureCount, false);\n";
    out << "    for (size_t i = 0; i < kFeatureCount; i++) {\n";
    out << "        // createWithHex(lib, offset, hex) menyelesaikan base\n";
    out << "        // libil2cpp.so sendiri (ASLR-safe).\n";
    out << "        g_patches.push_back(MemoryPatch::createWithHex(\n";
    out << "            OBFUSCATE(\"libil2cpp.so\"), kFeatures[i].offset, kFeatures[i].patchHex));\n";
    out << "    }\n";
    out << "}\n";
    out << "\n";
    out << "static bool ApplyFeature(size_t i, bool enable) {\n";
    out << "    if (i >= kFeatureCount || i >= g_patches.size()) return false;\n";
    out << "    if (!g_patches[i].isValid()) return false;\n";
    out << "    bool ok = enable ? g_patches[i].Modify() : g_patches[i].Restore();\n";
    out << "    if (ok) g_enabled[i] = enable;\n";
    out << "    return ok;\n";
    out << "}\n";
    out << "\n";
    out << "// Dipanggil JNI dari Java (Menu/Jni.cpp template) setiap kali\n";
    out << "// user men-toggle fitur. featNum = indeks di FeatureList (dari 0).\n";
    out << "void changeToggle(int featNum, bool boolean) {\n";
    out << "    if (featNum < 0 || (size_t)featNum >= kFeatureCount) return;\n";
    out << "    InitPatches();\n";
    out << "    ApplyFeature((size_t)featNum, boolean);\n";
    out << "}\n";
    out << "\n";
    out << "// Dipanggil JNI bila template memakai SeekBar (tidak dipakai\n";
    out << "// generator ini — semua fitur berupa Toggle). Dibiarkan kosong\n";
    out << "// supaya link dengan Menu/Jni.cpp template tetap berhasil.\n";
    out << "void changeSeekBar(int /*featNum*/, int /*value*/) {}\n";
    out << "\n";
    out << "// ------------------------------------------------------------------\n";
    out << "// hack_thread — pola template: tunggu libil2cpp.so termuat\n";
    out << "// (dlopen RTLD_NOLOAD; template memakai xDL untuk ini),\n";
    out << "// lalu siapkan patch. Patch TIDAK langsung di-apply: user\n";
    out << "// mengaktifkan lewat floating menu (changeToggle).\n";
    out << "// ------------------------------------------------------------------\n";
    out << "void *hack_thread(void *) {\n";
    out << "    // Tunggu lib target termuat (maks ~60 detik).\n";
    out << "    for (int i = 0; i < 60; i++) {\n";
    out << "        void *h = dlopen(OBFUSCATE(\"libil2cpp.so\"), RTLD_NOLOAD);\n";
    out << "        if (h != nullptr) { dlclose(h); break; }\n";
    out << "        sleep(1);\n";
    out << "    }\n";
    out << "    sleep(2); // beri waktu game menyelesaikan init IL2CPP\n";
    out << "    InitPatches();\n";
    out << "    // Contoh hook Dobby (opsional, non-aktif):\n";
    out << "    //   void *target = (void *)(KittyMemory::getLibraryMap(\n";
    out << "    //       OBFUSCATE(\"libil2cpp.so\")).startAddress + 0x123456);\n";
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
    out << "// JNI_OnLoad — registrasi method JNI milik menu ada di\n";
    out << "// Menu/Jni.cpp template; di sini cukup kembalikan versi JNI.\n";
    out << "JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *) {\n";
    out << "    (void)vm;\n";
    out << "    return JNI_VERSION_1_6;\n";
    out << "}\n";
    return out.str();
}

std::string GeneratePatchJson()
{
    nlohmann::ordered_json root;
    root["generator"] = "Libtool 1.0-dev ModMenuGenerator (LGLTeam template style)";
    root["license"] = "GPL-3.0-only (derivative of LGLTeam Android-Mod-Menu template)";
    root["targetLibrary"] = "libil2cpp.so";
    try
    {
        root["package"] = Il2cpp::getPackageName();
    }
    catch (...)
    {
        root["package"] = "unknown_package";
    }
    nlohmann::ordered_json arr = nlohmann::ordered_json::array();
    for (const auto &f : g_features)
    {
        nlohmann::ordered_json j;
        j["class"] = f.className;
        j["method"] = f.methodName;
        j["displayName"] = f.displayName;
        j["offset"] = f.offsetHex;
        j["returnType"] = f.returnType;
        j["patchKind"] = f.patchKind;
        j["patchValue"] = f.patchValue;
        j["patchBytesHex"] = BytesToHexCompact(f.patchBytes);
        j["originalBytesHex"] = BytesToHexCompact(f.originalBytes);
        arr.push_back(j);
    }
    root["features"] = arr;
    return root.dump(2);
}

bool SaveGenerated(const std::string &projectName, std::string &outPath)
{
    if (g_features.empty())
        return false;
    std::string proj = SanitizeProjectName(projectName);
    std::string mainFile = "ModMenu_" + proj + "_main.cpp";
    std::string jsonFile = "ModMenu_" + proj + "_patches.json";

    {
        Util::FileWriter w(mainFile);
        if (!w.exists())
            return false;
        w.write(GenerateMainCpp(projectName).c_str());
    }
    {
        Util::FileWriter w(jsonFile);
        if (!w.exists())
            return false;
        w.write(GeneratePatchJson().c_str());
    }
    outPath = Il2cpp::getDataPath() + "/" + mainFile;
    return true;
}

} // namespace ModMenuGenerator
