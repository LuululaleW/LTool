// Inspector.cpp — Libtool 1.0-dev (Workstream 5, fix round 2)

#include "Tool/Inspector.h"

#include "Il2cpp/Il2cpp.h"
#include "Tool/AnalysisBridge.h"
#include "Tool/Backups.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/PatchPresets.h"
#include "imgui/imgui.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Inspector
{
namespace
{

Il2CppObject *g_targetObj = nullptr;
Il2CppClass *g_targetClass = nullptr;

std::string ToLowerStr(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ParseInt64Text(const std::string &text, int64_t &out)
{
    if (text.empty())
        return false;
    char *end = nullptr;
    long long v = std::strtoll(text.c_str(), &end, 0);
    if (end == text.c_str() || *end != '\0')
        return false;
    out = static_cast<int64_t>(v);
    return true;
}

bool ParseDoubleText(const std::string &text, double &out)
{
    if (text.empty())
        return false;
    char *end = nullptr;
    double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0')
        return false;
    out = v;
    return true;
}

} // namespace

void SetTarget(Il2CppObject *obj, Il2CppClass *klass)
{
    g_targetObj = obj;
    g_targetClass = klass;
}

Il2CppObject *GetTargetObject() { return g_targetObj; }
Il2CppClass *GetTargetClass() { return g_targetClass; }

std::vector<FieldRow> InspectObject(Il2CppObject *obj, Il2CppClass *klass)
{
    std::vector<FieldRow> out;
    if (!obj || !klass)
        return out;
    for (auto *field : klass->getFields(true))
    {
        if (!field)
            continue;
        FieldRow row;
        row.name = field->getName() ? field->getName() : "?";
        Il2CppType *type = field->getType();
        row.typeName = (type && type->getName()) ? type->getName() : "?";
        row.offset = field->getOffset();
        row.readable = true;
        char buf[128];
        try
        {
            if (row.typeName == "System.Int32" || row.typeName == "System.Int16")
            {
                int32_t v = field->getValue<int32_t>(obj);
                std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(v));
                row.valueText = buf;
            }
            else if (row.typeName == "System.Int64" || row.typeName == "System.UInt64")
            {
                int64_t v = field->getValue<int64_t>(obj);
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
                row.valueText = buf;
            }
            else if (row.typeName == "System.UInt32" || row.typeName == "System.UInt16")
            {
                uint32_t v = field->getValue<uint32_t>(obj);
                std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(v));
                row.valueText = buf;
            }
            else if (row.typeName == "System.Single")
            {
                float v = field->getValue<float>(obj);
                std::snprintf(buf, sizeof(buf), "%g", static_cast<double>(v));
                row.valueText = buf;
            }
            else if (row.typeName == "System.Double")
            {
                double v = field->getValue<double>(obj);
                std::snprintf(buf, sizeof(buf), "%g", v);
                row.valueText = buf;
            }
            else if (row.typeName == "System.Boolean")
            {
                bool v = field->getValue<bool>(obj);
                row.valueText = v ? "true" : "false";
            }
            else if (row.typeName == "System.String")
            {
                row.isString = true;
                auto *s = field->getValue<Il2CppString *>(obj);
                // NOTE: Il2CppString::to_char() tidak ada definisinya (hanya deklarasi
                // di il2cpp-class.h) — pakai to_string() yang sudah terdefinisi dan
                // dipakai di seluruh codebase (Il2cpp.cpp, ClassesTab.cpp, LuaRunner.cpp).
                row.valueText = s ? s->to_string() : "(null)";
            }
            else if (type && type->isObject())
            {
                row.isObject = true;
                auto *o = Il2cpp::GetFieldValueObject(obj, field);
                if (o && o->klass)
                    row.valueText = std::string("<object: ") + (o->klass->getFullName()) + ">";
                else
                    row.valueText = "(null)";
            }
            else
            {
                row.readable = false;
                row.valueText = "(tipe tidak didukung: " + row.typeName + ")";
            }
        }
        catch (...)
        {
            row.readable = false;
            row.valueText = "(gagal baca - field mungkin tidak valid di game ini)";
        }
        out.push_back(std::move(row));
    }
    return out;
}

bool SetFieldValueText(Il2CppObject *obj, Il2CppClass *klass, const std::string &fieldName,
                       const std::string &text)
{
    if (!obj || !klass)
        return false;
    FieldInfo *field = klass->getField(fieldName.c_str());
    if (!field)
        return false;
    Il2CppType *type = field->getType();
    std::string tn = (type && type->getName()) ? type->getName() : "";
    try
    {
        if (tn == "System.Int32" || tn == "System.Int16")
        {
            int64_t v = 0;
            if (!ParseInt64Text(text, v))
                return false;
            field->setValue<int32_t>(obj, static_cast<int32_t>(v));
            return true;
        }
        if (tn == "System.Int64" || tn == "System.UInt64")
        {
            int64_t v = 0;
            if (!ParseInt64Text(text, v))
                return false;
            field->setValue<int64_t>(obj, v);
            return true;
        }
        if (tn == "System.UInt32" || tn == "System.UInt16")
        {
            int64_t v = 0;
            if (!ParseInt64Text(text, v) || v < 0)
                return false;
            field->setValue<uint32_t>(obj, static_cast<uint32_t>(v));
            return true;
        }
        if (tn == "System.Single")
        {
            double v = 0;
            if (!ParseDoubleText(text, v))
                return false;
            field->setValue<float>(obj, static_cast<float>(v));
            return true;
        }
        if (tn == "System.Double")
        {
            double v = 0;
            if (!ParseDoubleText(text, v))
                return false;
            field->setValue<double>(obj, v);
            return true;
        }
        if (tn == "System.Boolean")
        {
            std::string low = ToLowerStr(text);
            if (low == "true" || low == "1")
            {
                field->setValue<bool>(obj, true);
                return true;
            }
            if (low == "false" || low == "0")
            {
                field->setValue<bool>(obj, false);
                return true;
            }
            return false;
        }
    }
    catch (...)
    {
        return false;
    }
    return false; // string/object tidak bisa ditulis dari teks di sini
}

MethodInfo *FindGetter(Il2CppClass *klass, const std::string &fieldName)
{
    if (!klass || fieldName.empty())
        return nullptr;
    // Coba "get_<nama persis>" lalu "get_<HurufBesar pertama>".
    std::string cap = fieldName;
    if (!cap.empty())
        cap[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(cap[0])));
    for (const char *cand : {("get_" + fieldName).c_str(), ("get_" + cap).c_str()})
    {
        if (auto *m = klass->getMethod(cand, 0))
            return m;
    }
    // Fallback: cari method apa pun yang namanya mengandung nama field
    // dan berawalan "get_".
    for (auto *m : klass->getMethods())
    {
        if (!m || !m->getName())
            continue;
        std::string n = ToLowerStr(m->getName());
        if (n.rfind("get_", 0) == 0 && n.find(ToLowerStr(fieldName)) != std::string::npos)
            return m;
    }
    return nullptr;
}

void DrawInspectorPanel()
{
    if (!g_targetObj || !g_targetClass)
    {
        ImGui::TextWrapped("Belum ada object yang dipilih. Pilih object dari Object Scanner "
                           "(tombol \"Inspect\") - nilai live hanya ada di game yang sedang jalan, "
                           "bukan di mode demo.");
        return;
    }
    ImGui::TextWrapped("Object: %s", g_targetClass->getFullName().c_str());
    ImGui::TextWrapped("Nilai dibaca saat panel dibuka; field bisa berubah tiap frame. "
                        "Ubah nilai dulu lewat Call untuk uji, baru jadikan patch.");
    auto rows = InspectObject(g_targetObj, g_targetClass);
    if (rows.empty())
    {
        ImGui::TextDisabled("Tidak ada field yang terbaca di class ini.");
        return;
    }
    static std::string statusText;
    static char editBuf[256] = "";
    static std::string editField;
    for (auto &row : rows)
    {
        ImGui::PushID(row.name.c_str());
        ImGui::Text("%s (%s, +0x%llX): %s", row.name.c_str(), row.typeName.c_str(),
                    static_cast<unsigned long long>(row.offset), row.valueText.c_str());
        if (row.readable && !row.isString && !row.isObject)
        {
            ImGui::SameLine();
            if (ImGui::Button("Edit"))
            {
                editField = row.name;
                std::snprintf(editBuf, sizeof(editBuf), "%s", row.valueText.c_str());
                ImGui::OpenPopup("EditFieldPopup");
            }
            ImGui::SameLine();
            if (ImGui::Button("Saran patch dari nilai ini"))
            {
                // Patch getter field ini agar selalu mengembalikan nilai
                // yang sedang terlihat — lewat AnalysisBridge yang sama
                // dengan panel Opcode (bukan jalur paralel).
                MethodInfo *getter = FindGetter(g_targetClass, row.name);
                if (!getter)
                {
                    statusText = "Tidak ada getter get_" + row.name +
                                 " di class ini - tidak bisa dibuatkan patch otomatis.";
                }
                else
                {
                    auto analyzed = AnalysisBridge::AnalyzeMethod(getter);
                    if (analyzed.suggestions.size() > 1)
                    {
                        // (B1, fix round 3 — keputusan koordinator): jangan
                        // pilih saran pertama diam-diam bila ada >1 saran,
                        // karena nilai live tidak boleh dipetakan ke saran
                        // yang salah. User memilih di Analisis / Opcode.
                        // Picker dengan threading nilai live (opsi i audit)
                        // = ronde berikutnya, bukan ronde ini.
                        statusText = "Getter ini punya " +
                                     std::to_string(analyzed.suggestions.size()) +
                                     " saran patch - buka di tab Tools > Opcode / panel Analisis untuk memilih.";
                    }
                    else if (!analyzed.suggestions.empty())
                    {
                        // Pakai saran pertama, tapi TIMPA nilainya dengan
                        // nilai live yang terlihat di Inspector.
                        auto s = analyzed.suggestions.front();
                        if (row.typeName == "System.Single" || row.typeName == "System.Double")
                            s.patchValue = row.valueText;
                        else if (row.typeName == "System.Int32" || row.typeName == "System.Int64" ||
                                 row.typeName == "System.UInt32" || row.typeName == "System.UInt64" ||
                                 row.typeName == "System.Int16" || row.typeName == "System.UInt16")
                            s.patchValue = row.valueText;
                        else if (row.typeName == "System.Boolean")
                            s.patchValue = row.valueText;
                        else
                            s.patchValue = "";
                        s.reason = "Nilai live dari Inspector (" + row.valueText +
                                   ") - saran, periksa dulu sebelum generate.";
                        if (AnalysisBridge::AddToGenerator(analyzed, s, statusText))
                            Backups::SaveBackupForMethod(getter);
                    }
                    else
                    {
                        statusText = "Getter ketemu, tapi tidak ada saran patch untuknya.";
                    }
                }
            }
        }
        ImGui::PopID();
    }
    if (ImGui::BeginPopup("EditFieldPopup"))
    {
        ImGui::Text("Ubah %s:", editField.c_str());
        ImGui::InputText("Nilai baru", editBuf, sizeof(editBuf));
        if (ImGui::Button("Terapkan"))
        {
            statusText = SetFieldValueText(g_targetObj, g_targetClass, editField, editBuf)
                             ? ("Field " + editField + " diubah menjadi " + editBuf + ".")
                             : ("Gagal mengubah " + editField + " - periksa format nilainya.");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Batal"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
}

void DrawStringsPanel()
{
    static char queryBuf[128] = "";
    static char classBuf[128] = "";
    static std::vector<AnalysisBridge::StringHit> hits;
    static std::string statusText;
    ImGui::TextWrapped("Cari string -> method kandidat yang memakainya -> langsung ke generator. "
                       "Hasil adalah KANDIDAT (nama metadata / byte mentah), bukan bukti method "
                       "itu memakai string tersebut - string literal IL2CPP sering hanya ada di "
                       "metadata, bukan di kode.");
    ImGui::InputText("String yang dicari", queryBuf, sizeof(queryBuf));
    ImGui::InputText("Nama class (mis. StoreManager)", classBuf, sizeof(classBuf));
    if (ImGui::Button("Cari"))
    {
        hits.clear();
        statusText.clear();
        if (queryBuf[0] == '\0')
        {
            statusText = "Isi dulu string yang dicari.";
        }
        else if (classBuf[0] == '\0')
        {
            statusText = "Isi dulu nama class - pencarian dibatasi ke method satu class.";
        }
        else
        {
            Il2CppClass *klass = Il2cpp::FindClass(classBuf);
            if (!klass)
            {
                statusText = std::string("Class tidak ketemu: ") + classBuf;
            }
            else
            {
                auto methods = klass->getMethods(nullptr, true);
                hits = AnalysisBridge::SearchStringInMethods(methods, queryBuf);
                statusText = hits.empty() ? "Tidak ada kandidat di class ini."
                                          : (std::to_string(hits.size()) + " kandidat ditemukan.");
            }
        }
    }
    if (!statusText.empty())
        ImGui::TextWrapped("%s", statusText.c_str());
    for (size_t i = 0; i < hits.size(); i++)
    {
        auto &h = hits[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ImGui::Text("%s::%s", h.className.c_str(), h.methodName.c_str());
        ImGui::TextDisabled("[%s] %s", h.matchKind.c_str(), h.detail.c_str());
        if (ImGui::Button("Add to Mod Menu"))
        {
            auto analyzed = AnalysisBridge::AnalyzeMethod(h.method);
            if (analyzed.suggestions.size() > 1)
            {
                // (D3a, fix round 3): jangan pilih saran pertama
                // diam-diam bila ada >1 saran — sama seperti panel
                // Tracer (E23). User memilih di Analisis / Opcode.
                statusText = "Method ini punya " + std::to_string(analyzed.suggestions.size()) +
                             " saran patch - buka di tab Tools > Opcode / panel Analisis untuk memilih.";
            }
            else if (!analyzed.suggestions.empty())
            {
                std::string st;
                if (AnalysisBridge::AddToGenerator(analyzed, analyzed.suggestions.front(), st))
                {
                    Backups::SaveBackupForMethod(h.method);
                    statusText = st;
                }
                else
                {
                    statusText = st;
                }
            }
            else
            {
                statusText = "Method ini tidak punya saran patch - buka di tab Opcode untuk analisis manual.";
            }
        }
        ImGui::SameLine();
        // (D6a, fix round 3): tombol "Inspect class" dulu palsu — hanya
        // mengisi statusText tanpa navigasi. Diganti teks petunjuk jujur.
        ImGui::TextDisabled("Buka Object Scanner, cari class ini, lalu tekan Inspect pada salah satu object.");
        ImGui::PopID();
    }
}

} // namespace Inspector
