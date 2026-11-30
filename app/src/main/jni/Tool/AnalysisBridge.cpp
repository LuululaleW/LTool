// AnalysisBridge.cpp — Libtool 1.0-dev (Workstream 5, fix round 2)
//
// Implementasi jembatan analisis -> generator. Lihat header untuk
// kontrak + peringatan jujur (saran = heuristik, bukan kepastian).

#include "Tool/AnalysisBridge.h"

#include "Tool/Backups.h"
#include "Tool/Inspector.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/ObjectScanner.h"
#include "Tool/PatchPresets.h"
#include "Tool/Tracer.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

namespace AnalysisBridge
{
namespace
{

std::string ToLowerStr(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ContainsCi(const std::string &hay, const std::string &needle)
{
    if (needle.empty())
        return false;
    return ToLowerStr(hay).find(ToLowerStr(needle)) != std::string::npos;
}

// Ambil angka setelah '#' pertama di operands, mis. "w0, #0x20" -> 32,
// "w0, #32" -> 32, "w0, wzr" -> tidak ada (false). Basis 0 = 0x/0/desimal.
bool ParseImmAfterHash(const std::string &operands, long long &out)
{
    size_t hash = operands.find('#');
    if (hash == std::string::npos)
        return false;
    const char *p = operands.c_str() + hash + 1;
    char *end = nullptr;
    long long v = std::strtoll(p, &end, 0);
    if (end == p)
        return false;
    out = v;
    return true;
}

// Ambil float setelah '#' pertama, mis. "s0, #2.00000000" -> 2.0.
bool ParseFloatAfterHash(const std::string &operands, double &out)
{
    size_t hash = operands.find('#');
    if (hash == std::string::npos)
        return false;
    const char *p = operands.c_str() + hash + 1;
    char *end = nullptr;
    double v = std::strtod(p, &end);
    if (end == p)
        return false;
    out = v;
    return true;
}

// "w0, wzr" / "x0, xzr" / "w0, w0" tanpa '#' = register nol / salin.
bool OperandsMentionZeroReg(const std::string &operands)
{
    std::string low = ToLowerStr(operands);
    return low.find("wzr") != std::string::npos || low.find("xzr") != std::string::npos;
}

std::string HexOfAddress(uintptr_t addr)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(addr));
    return buf;
}

} // namespace

SuggestedPatch SuggestFromPseudocode(const std::vector<Disassembler::Insn> &insns,
                                     const std::string &returnType)
{
    SuggestedPatch out;
    if (insns.empty())
        return out;
    // "(unreadable address)" / ".word" fallback: bukan pola yang bisa
    // dibaca — jangan bersaran dari hex dump.
    if (insns[0].mnemonic == "(unreadable address)" || insns[0].mnemonic == ".word")
        return out;

    bool retBool = returnType == "System.Boolean";
    bool retInt = returnType == "System.Int16" || returnType == "System.Int32" ||
                  returnType == "System.Int64" || returnType == "System.UInt16" ||
                  returnType == "System.UInt32" || returnType == "System.UInt64";
    bool retFloat = returnType == "System.Single" || returnType == "System.Double";
    bool retString = returnType == "System.String";
    bool retVoid = returnType == "System.Void" || returnType.empty();

    // Cari "ret" pertama; hanya instruksi SEBELUM ret yang menentukan
    // nilai kembali bila method langsung return (pola getter/setter
    // sederhana). Bila ada branch/call sebelum ret, pola tidak murni —
    // tetap laporkan, tapi skor diturunkan dan alasan menyebutkannya.
    size_t retIdx = insns.size();
    bool hasBranchOrCall = false;
    for (size_t i = 0; i < insns.size(); i++)
    {
        std::string m = ToLowerStr(insns[i].mnemonic);
        if (m == "ret")
        {
            retIdx = i;
            break;
        }
        if (m == "b" || m == "bl" || m == "blr" || m == "cbz" || m == "cbnz" || m == "b.eq" ||
            m == "b.ne" || m == "b.lt" || m == "b.gt" || m == "b.le" || m == "b.ge" ||
            m.rfind("b.", 0) == 0)
            hasBranchOrCall = true;
    }
    if (retIdx == insns.size())
        return out; // tidak ada ret di potongan yang dilihat
    if (retIdx == 0)
    {
        // Langsung ret: method dilewati begitu saja.
        out.presetId = retVoid ? "ret-only" : "nop";
        out.kindName = "Lewati method (ret saja)";
        out.patchValue = "";
        out.reason = "Pseudocode: instruksi pertama sudah ret — method tidak berbuat apa-apa "
                     "sebelum kembali.";
        out.score = hasBranchOrCall ? 50 : 70;
        out.fromPseudocode = true;
        return out;
    }

    // Lacak nilai w0/x0 (int/bool/pointer) dan s0 (float) sampai ret.
    bool w0Known = false;
    long long w0Value = 0;
    bool s0Known = false;
    double s0Value = 0.0;
    for (size_t i = 0; i < retIdx; i++)
    {
        std::string m = ToLowerStr(insns[i].mnemonic);
        std::string op = insns[i].operands;
        std::string lowOp = ToLowerStr(op);
        bool targetsW0 = lowOp.rfind("w0,", 0) == 0 || lowOp.rfind("x0,", 0) == 0;
        bool targetsS0 = lowOp.rfind("s0,", 0) == 0 || lowOp.rfind("d0,", 0) == 0;
        long long imm = 0;
        if ((m == "mov" || m == "movz") && targetsW0)
        {
            if (ParseImmAfterHash(op, imm))
            {
                w0Value = imm;
                w0Known = true;
            }
            else if (OperandsMentionZeroReg(op))
            {
                w0Value = 0;
                w0Known = true;
            }
            else
            {
                w0Known = false; // mov dari register lain — nilai tak diketahui
            }
        }
        else if (m == "movk" && targetsW0 && w0Known)
        {
            // movk menimpa 16 bit: "w0, #0x1234, lsl #16" -> geser.
            if (ParseImmAfterHash(op, imm))
            {
                size_t lsl = lowOp.find("lsl #");
                int shift = 0;
                if (lsl != std::string::npos)
                    shift = std::atoi(lowOp.c_str() + lsl + 5);
                if (shift >= 0 && shift < 64)
                    w0Value = (w0Value & ~(0xFFFFLL << shift)) | ((imm & 0xFFFFLL) << shift);
            }
        }
        else if (m == "fmov" && targetsS0)
        {
            double f = 0.0;
            if (ParseFloatAfterHash(op, f))
            {
                s0Value = f;
                s0Known = true;
            }
        }
    }

    int baseScore = hasBranchOrCall ? 55 : 75;
    if (s0Known && retFloat)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", s0Value);
        out.presetId = "return_float";
        out.kindName = "Return Float (dari pseudocode)";
        out.patchValue = buf;
        out.reason = "Pseudocode: method mengembalikan konstanta float ini sebelum ret.";
        out.score = baseScore;
        out.fromPseudocode = true;
        return out;
    }
    if (w0Known && (retInt || retBool))
    {
        if (retBool)
        {
            out.presetId = w0Value != 0 ? "return_true" : "return_false";
            out.kindName = w0Value != 0 ? "Return True (dari pseudocode)" : "Return False (dari pseudocode)";
            out.patchValue = w0Value != 0 ? "true" : "false";
        }
        else
        {
            out.presetId = "return_int";
            out.kindName = "Return Int (dari pseudocode)";
            out.patchValue = std::to_string(w0Value);
        }
        out.reason = "Pseudocode: method mengembalikan konstanta ini sebelum ret.";
        out.score = baseScore;
        out.fromPseudocode = true;
        return out;
    }
    if (w0Known && w0Value == 0 && retString)
    {
        out.presetId = "return_string_empty";
        out.kindName = "Return Empty String (dari pseudocode)";
        out.patchValue = "";
        out.reason = "Pseudocode: method mengembalikan null (x0 = xzr) sebelum ret.";
        out.score = baseScore;
        out.fromPseudocode = true;
        return out;
    }
    return out; // tidak ada pola nilai-kembali yang dikenali
}

AnalyzedMethod AnalyzeMethod(MethodInfo *method)
{
    AnalyzedMethod out;
    out.method = method;
    if (!method)
    {
        out.note = "Method null — tidak ada yang bisa dianalisis.";
        return out;
    }
    out.methodName = method->getName() ? method->getName() : "?";
    if (auto *k = method->getClass())
    {
        out.className = k->getName() ? k->getName() : "?";
        std::string full = k->getFullName();
        if (!full.empty())
            out.className = full;
    }
    else
    {
        out.className = "?";
    }
    if (auto *rt = method->getReturnType())
        out.returnType = rt->getName() ? rt->getName() : "";

    // Ringkasan parameter: "(System.Int32 amount, System.String id)".
    {
        std::string ps = "(";
        auto params = method->getParamsInfo();
        for (size_t i = 0; i < params.size(); i++)
        {
            if (i)
                ps += ", ";
            const char *tn = (params[i].second && params[i].second->getName()) ? params[i].second->getName()
                                                                                : "?";
            ps += tn;
            if (params[i].first)
            {
                ps += " ";
                ps += params[i].first;
            }
        }
        ps += ")";
        out.paramSummary = ps;
    }

    // Offset relatif terhadap base lib + alamat absolut (dokumentasi).
    if (method->methodPointer)
    {
        uintptr_t addr = reinterpret_cast<uintptr_t>(method->methodPointer);
        out.addressHex = HexOfAddress(addr);
        Dl_info info{};
        if (dladdr(method->methodPointer, &info) && info.dli_fbase)
        {
            out.offsetHex = HexOfAddress(addr - reinterpret_cast<uintptr_t>(info.dli_fbase));
            out.offsetRelative = true;
            if (info.dli_fname)
                out.libName = info.dli_fname;
        }
        else
        {
            out.offsetHex = out.addressHex;
            out.offsetRelative = false;
        }
        out.insns = Disassembler::Disassemble(method->methodPointer);
        if (!Disassembler::Available())
            out.note = "Capstone tidak tersedia — disassembly berupa hex dump; saran dari "
                       "pseudocode tidak aktif.";
        // Byte asli: gabung byte instruksi awal (maks 4 instruksi).
        std::string bytes;
        for (size_t i = 0; i < out.insns.size() && i < 4; i++)
        {
            if (!bytes.empty())
                bytes += " ";
            bytes += out.insns[i].bytesHex;
        }
        out.originalHexBytes = bytes;
    }
    else
    {
        out.note = "Method tidak punya methodPointer — tidak ada byte/disassembly untuk dianalisis.";
    }

    // Saran 1: auto-detect dari nama + return type (maks 3 teratas).
    if (method->methodPointer)
    {
        for (auto &m : PatchPresets::Detect(method))
        {
            if (out.suggestions.size() >= 3)
                break;
            SuggestedPatch s;
            s.presetId = m.preset->id;
            s.kindName = m.preset->title;
            if (m.preset->kind == PatchPresets::PatchKind::ReturnInt)
                s.patchValue = std::to_string(m.preset->intValue);
            else if (m.preset->kind == PatchPresets::PatchKind::ReturnFloat)
            {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%g", m.preset->floatValue);
                s.patchValue = buf;
            }
            else if (m.preset->kind == PatchPresets::PatchKind::ReturnTrue)
                s.patchValue = "true";
            else if (m.preset->kind == PatchPresets::PatchKind::ReturnFalse)
                s.patchValue = "false";
            s.reason = m.reason;
            s.score = m.score;
            s.fromPseudocode = false;
            out.suggestions.push_back(std::move(s));
        }
        // Saran 2: dari pola instruksi (pseudocode) — didahulukan bila
        // belum ada saran dengan preset yang sama.
        SuggestedPatch pseudo = SuggestFromPseudocode(out.insns, out.returnType);
        if (!pseudo.presetId.empty())
        {
            bool dupe = false;
            for (auto &s : out.suggestions)
            {
                if (s.presetId == pseudo.presetId && s.patchValue == pseudo.patchValue)
                    dupe = true;
            }
            if (!dupe)
                out.suggestions.insert(out.suggestions.begin(), std::move(pseudo));
        }
        std::sort(out.suggestions.begin(), out.suggestions.end(),
                  [](const SuggestedPatch &a, const SuggestedPatch &b) { return a.score > b.score; });
    }
    return out;
}

std::string SuggestedFeatureName(const AnalyzedMethod &analyzed, const SuggestedPatch &suggestion)
{
    std::string name = suggestion.kindName;
    // "Add Currency (Coins/Gems)" -> "Add Currency" (buang penjelasan kurung).
    size_t paren = name.find(" (");
    if (paren != std::string::npos)
        name = name.substr(0, paren);
    // WS6 (wart uji game nyata 30 Nov 2026): saran kosong (pola
    // nilai-kembali tidak dikenali) tidak punya kindName — tanpa fallback
    // hasilnya `" (Il2Cpp::il2cpp_domain_get)"`. Pakai presetId bila ada,
    // kalau tidak "Tanpa saran" supaya nama tidak pernah kosong.
    if (name.empty())
        name = !suggestion.presetId.empty() ? suggestion.presetId : "Tanpa saran";
    return name + " (" + analyzed.className + "::" + analyzed.methodName + ")";
}

bool AddToGenerator(const AnalyzedMethod &analyzed, const SuggestedPatch &suggestion,
                    std::string &status)
{
    if (!analyzed.method || suggestion.presetId.empty())
    {
        status = "Tidak ada saran yang dipilih — pilih satu saran dulu.";
        return false;
    }
    return ModMenuGenerator::AddFeatureFromAnalysis(analyzed.method, suggestion.presetId.c_str(),
                                                    suggestion.patchValue.c_str(), status);
}

bool IsInGenerator(MethodInfo *method)
{
    return ModMenuGenerator::HasFeature(method);
}

std::string FormatAnalysisSummary(const AnalyzedMethod &a)
{
    std::string out;
    out += a.className + "::" + a.methodName + " " + a.paramSummary + "\n";
    out += "Return: " + (a.returnType.empty() ? "?" : a.returnType) + "\n";
    out += "Lib: " + a.libName + "  Offset: " + a.offsetHex +
           (a.offsetRelative ? " (relatif, ASLR-aman)" : " (ABSOLUT — dladdr gagal, periksa dulu!)") + "\n";
    out += "Alamat saat ini: " + a.addressHex + "\n";
    out += "Byte asli: " + (a.originalHexBytes.empty() ? "-" : a.originalHexBytes) + "\n";
    if (!a.note.empty())
        out += "Catatan: " + a.note + "\n";
    out += "Saran patch (periksa dulu — heuristik, bukan kepastian):\n";
    bool anySuggestion = false;
    for (auto &s : a.suggestions)
    {
        // WS6 (wart uji game nyata 30 Nov 2026): lewati entri kosong
        // (presetId + kindName kosong, skor 0) — SuggestFromPseudocode
        // mengembalikan itu bila tidak ada pola yang dikenali; kalau
        // dicetak jadi bullet kosong "- [] = (skor 0, dari nama/tipe):".
        if (s.presetId.empty() && s.kindName.empty())
            continue;
        anySuggestion = true;
        out += "  - " + s.kindName + " [" + s.presetId + "] = " + s.patchValue + " (skor " +
               std::to_string(s.score) + (s.fromPseudocode ? ", dari pseudocode" : ", dari nama/tipe") +
               "): " + s.reason + "\n";
    }
    if (!anySuggestion)
        out += "  (tidak ada saran — pola nilai-kembali tidak dikenali)\n";
    return out;
}

std::vector<StringHit> SearchStringInMethods(const std::vector<MethodInfo *> &candidates,
                                             const std::string &query, int maxResults)
{
    std::vector<StringHit> out;
    if (query.empty() || maxResults <= 0)
        return out;
    for (auto *m : candidates)
    {
        if (!m || static_cast<int>(out.size()) >= maxResults)
            break;
        std::string mName = m->getName() ? m->getName() : "";
        std::string cName;
        Il2CppClass *klass = m->getClass();
        if (klass)
            cName = klass->getFullName();
        if (ContainsCi(mName, query))
        {
            out.push_back(StringHit{m, cName, mName, "nama method", "Nama method mengandung \"" + query + "\""});
            continue;
        }
        if (ContainsCi(cName, query))
        {
            out.push_back(StringHit{m, cName, mName, "nama class", "Nama class mengandung \"" + query + "\""});
            continue;
        }
        // Nama field class yang mengandung query.
        if (klass)
        {
            bool hit = false;
            for (auto *f : klass->getFields())
            {
                if (!f)
                    continue;
                const char *fn = f->getName();
                if (fn && ContainsCi(fn, query))
                {
                    out.push_back(StringHit{m, cName, mName, "nama field",
                                            std::string("Field \"") + fn + "\" mengandung \"" + query + "\""});
                    hit = true;
                    break;
                }
            }
            if (hit)
                continue;
        }
        // Byte mentah awal method mengandung query sebagai UTF-8.
        // Hanya bila methodPointer bisa dibaca (Disassemble() memberi
        // sinyal lewat entri "(unreadable address)").
        if (m->methodPointer)
        {
            auto insns = Disassembler::Disassemble(m->methodPointer, 256, 64);
            bool readable = !insns.empty() && insns[0].mnemonic != "(unreadable address)";
            if (readable)
            {
                const uint8_t *p = static_cast<const uint8_t *>(m->methodPointer);
                const uint8_t *found = std::search(p, p + 256, query.begin(), query.end());
                if (found != p + 256)
                {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "Byte mentah \"%s\" ditemukan di offset +%lld dari awal method",
                                  query.c_str(), static_cast<long long>(found - p));
                    out.push_back(StringHit{m, cName, mName, "byte mentah", buf});
                }
            }
        }
    }
    return out;
}

// ---- Panel ImGui ----

void DrawAnalysisPanel(AnalyzedMethod &analyzed)
{
    ImGui::TextWrapped("Saran patch (periksa dulu) — hasil analisis ini HEURISTIK, bukan kepastian. "
                       "Periksa pseudocode + nilai kembali sebelum generate.");
    if (!analyzed.note.empty())
        ImGui::TextWrapped("Catatan: %s", analyzed.note.c_str());
    ImGui::Text("Method: %s::%s %s", analyzed.className.c_str(), analyzed.methodName.c_str(),
                analyzed.paramSummary.c_str());
    ImGui::Text("Return: %s   Offset: %s%s", analyzed.returnType.c_str(), analyzed.offsetHex.c_str(),
                analyzed.offsetRelative ? "" : "  (ABSOLUT — periksa dulu!)");
    if (!analyzed.originalHexBytes.empty())
        ImGui::Text("Byte asli: %s", analyzed.originalHexBytes.c_str());

    static std::string luaPreview;
    static std::string statusText;
    static std::string copyStatus;
    static size_t luaPreviewFeatureCount = 0;
    // (SWEEP-G8): preview basi dibersihkan begitu daftar fitur
    // berubah — dulu preview lama tetap tampil walau fitur sudah
    // bertambah/berubah lewat "Add to Mod Menu" lain.
    if (!luaPreview.empty() && ModMenuGenerator::Features().size() != luaPreviewFeatureCount)
        luaPreview.clear();
    // WS6: entri kosong (presetId + kindName kosong) dilewati — sama
    // seperti FormatAnalysisSummary; tanpa ini panel menampilkan baris
    // kosong dengan tombol "Add to Mod Menu" yang tidak bisa jalan.
    bool hasVisibleSuggestion = false;
    for (auto &s : analyzed.suggestions)
        if (!s.presetId.empty() || !s.kindName.empty())
            hasVisibleSuggestion = true;
    if (!hasVisibleSuggestion)
    {
        ImGui::TextDisabled("Tidak ada saran patch untuk method ini.");
    }
    for (size_t i = 0; i < analyzed.suggestions.size(); i++)
    {
        auto &s = analyzed.suggestions[i];
        if (s.presetId.empty() && s.kindName.empty())
            continue;
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ImGui::Text("%s  (skor %d%s)", s.kindName.c_str(), s.score,
                    s.fromPseudocode ? ", dari pseudocode" : ", dari nama/tipe");
        ImGui::TextDisabled("%s", s.reason.c_str());
        if (!s.patchValue.empty())
            ImGui::Text("Nilai: %s", s.patchValue.c_str());
        if (IsInGenerator(analyzed.method))
            ImGui::TextDisabled("Sudah ada di daftar generator.");
        if (ImGui::Button("Add to Mod Menu"))
        {
            if (AddToGenerator(analyzed, s, statusText))
                Backups::SaveBackupForMethod(analyzed.method);
        }
        ImGui::SameLine();
        if (ImGui::Button("Generate Lua"))
        {
            if (AddToGenerator(analyzed, s, statusText))
            {
                luaPreview = ModMenuGenerator::GenerateLuaScript("ArtifexAnalysis",
                                                                 ModMenuGenerator::LuaTarget::Tool);
                luaPreviewFeatureCount = ModMenuGenerator::Features().size();
                Backups::SaveBackupForMethod(analyzed.method);
            }
        }
        ImGui::PopID();
    }
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
    if (!luaPreview.empty())
    {
        ImGui::Separator();
        // (SWEEP-G8): script ini memakai SEMUA fitur di generator,
        // bukan hanya saran yang baru ditambahkan.
        ImGui::Text("Script Lua (semua fitur di generator):");
        ImGui::InputTextMultiline("##abLuaPreview", luaPreview.data(), luaPreview.size() + 1,
                                  ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.4f),
                                  ImGuiInputTextFlags_ReadOnly);
        // (SWEEP-G10 + keputusan clipboard G4): satu jalur clipboard
        // untuk semua tab — ImGui::SetClipboardText. Umpan baliknya
        // JUJUR: backend Android menandai clipboard belum
        // diimplementasi, jadi keberhasilan di HP belum terbukti —
        // jangan klaim "Disalin." sebelum verifikasi HP.
        if (ImGui::Button("Copy script"))
        {
            ImGui::SetClipboardText(luaPreview.c_str());
            copyStatus = "Copy diminta via clipboard sistem — belum terverifikasi di HP "
                         "(backend Android menandai clipboard belum diimplementasi).";
        }
        ImGui::SameLine();
        // (SWEEP-G7): tombol ini TIDAK bernavigasi — panel ini dirender
        // di dalam tab Tools, tidak ada mekanisme pindah tab dari sini.
        // Jadi teks petunjuk saja, tanpa janji navigasi.
        ImGui::TextDisabled("Fitur sudah masuk daftar — buka tab Generator (sidebar) untuk Generate main.cpp / Lua.");
    }
    if (ImGui::Button("Copy ringkasan analisis"))
    {
        ImGui::SetClipboardText(FormatAnalysisSummary(analyzed).c_str());
        copyStatus = "Copy diminta via clipboard sistem — belum terverifikasi di HP "
                     "(backend Android menandai clipboard belum diimplementasi).";
    }
    if (!copyStatus.empty())
        ImGui::TextWrapped("%s", copyStatus.c_str());
}

void DrawArtifexPanel()
{
    ImGui::TextDisabled("ARTIFEX — analisis & alat bantu generator. Semua saran di sini heuristik; "
                        "periksa dulu sebelum generate.");
    if (ImGui::BeginTabBar("##artifexSubTabs"))
    {
        if (ImGui::BeginTabItem("Strings"))
        {
            Inspector::DrawStringsPanel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Inspector"))
        {
            Inspector::DrawInspectorPanel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Backups"))
        {
            Backups::DrawBackupsPanel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Object Scanner"))
        {
            ObjectScanner::DrawObjectScannerPanel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Tracer"))
        {
            Tracer::DrawTracerPanel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Speed"))
        {
            Tracer::DrawSpeedPanel();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

} // namespace AnalysisBridge
