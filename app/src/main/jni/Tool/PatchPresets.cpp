// PatchPresets.cpp — Libtool 1.0-dev (Agent B)
//
// Heuristik auto-detect patch. Aturan:
//  - pencocokan substring case-insensitive pada nama method (dan,
//    bila perlu, nama class);
//  - skor ditambah bila return type dan jumlah/jenis parameter juga
//    cocok (mis. PurchaseById harus 1 param String);
//  - nama persis (mis. "PurchaseById") selalu menang atas substring
//    umum (mis. "Purchase").
//
// CATATAN ReturnStringEmpty: patch ini me-return nullptr sebagai
// string. Kebanyakan game Unity menerima null string, tapi sebagian
// method bisa crash bila langsung memanggil .Length dsb. tanpa cek
// null — pakai dengan hati-hati dan uji dulu lewat "Call".

#include "PatchPresets.h"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace PatchPresets
{
namespace
{

// ---- tabel preset (id stabil; JANGAN ubah id yang sudah dipakai
// ---- ModMenuGenerator/patches.json yang tersimpan) ----
const Preset kPresets[] = {
    {"purchase-by-id", "Purchase by ID",
     "Beli item tanpa bayar: return true. 1 param String = id produk. "
     "Panggil langsung dari tab Caller untuk uji.",
     PatchKind::ReturnTrue, 0, 0.0},
    {"unlock-all", "Unlock All",
     "Buka semua konten terkunci: return true.",
     PatchKind::ReturnTrue, 0, 0.0},
    {"unlock-check", "Unlock Check (IsLocked / IsPremium)",
     "Anggap konten sudah terbuka / premium: return true.",
     PatchKind::ReturnTrue, 0, 0.0},
    {"currency-add", "Add Currency (Coins/Gems)",
     "Tambah mata uang: return 999999.",
     PatchKind::ReturnInt, 999999, 0.0},
    {"currency-get", "Get Currency (Coins/Gems)",
     "Saldo mata uang selalu terbaca 999999.",
     PatchKind::ReturnInt, 999999, 0.0},
    {"god-health", "God Mode / Max Health",
     "Health selalu terbaca maksimal: return 999999.",
     PatchKind::ReturnInt, 999999, 0.0},
    {"god-nodamage", "No Damage (TakeDamage)",
     "Abaikan semua damage: method dilewati (ret langsung).",
     PatchKind::Nop, 0, 0.0},
    {"ads-hide", "Hide Ads (ShowAd)",
     "Jangan tampilkan iklan: method dilewati (ret langsung).",
     PatchKind::Nop, 0, 0.0},
    {"ads-block", "Block Ads Check (IsAdLoaded)",
     "Game mengira iklan tidak tersedia: return false.",
     PatchKind::ReturnFalse, 0, 0.0},
    {"speed-2x", "Speed 2x (timeScale)",
     "Percepat game 2x: return 2.0. Ubah nilai bila perlu.",
     PatchKind::ReturnFloat, 0, 2.0},
    {"bool-true", "Return True (generic)",
     "Tebakan generik: method bool Is/Has/Can kemungkinan besar "
     "adalah cek kondisi - return true.",
     PatchKind::ReturnTrue, 0, 0.0},
    {"int-max", "Return 999999 (generic)",
     "Tebakan generik: getter angka kemungkinan besar adalah jumlah/"
     "level - return 999999.",
     PatchKind::ReturnInt, 999999, 0.0},
    {"string-empty", "Return Empty String (generic)",
     "Tebakan generik: getter string - return null. Hati-hati, bisa "
     "crash bila method pemanggil tidak cek null.",
     PatchKind::ReturnStringEmpty, 0, 0.0},
    {"ret-only", "Skip Method (generic)",
     "Tebakan generik: method void dilewati begitu saja (ret).",
     PatchKind::RetOnly, 0, 0.0},
};

std::string ToLower(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool Contains(const std::string &hay, const char *needle)
{
    return hay.find(needle) != std::string::npos;
}

bool StartsWith(const std::string &s, const char *prefix)
{
    return s.rfind(prefix, 0) == 0;
}

void AddMatch(std::vector<PresetMatch> &out, const char *presetId, int score, std::string reason)
{
    if (score <= 0)
        return;
    if (score > 100)
        score = 100;
    const Preset *p = FindById(presetId);
    if (!p)
        return;
    // Jangan ada dua match dengan preset yang sama; simpan skor tertinggi.
    for (auto &m : out)
    {
        if (m.preset == p)
        {
            if (score > m.score)
            {
                m.score = score;
                m.reason = std::move(reason);
            }
            return;
        }
    }
    out.push_back(PresetMatch{p, score, std::move(reason)});
}

} // namespace

const Preset *FindById(const char *id)
{
    if (!id)
        return nullptr;
    for (const auto &p : kPresets)
    {
        if (std::strcmp(p.id, id) == 0)
            return &p;
    }
    return nullptr;
}

std::vector<PresetMatch> Detect(MethodInfo *method)
{
    std::vector<PresetMatch> out;
    if (!method || !method->methodPointer)
        return out;

    const char *rawName = method->getName();
    std::string name = ToLower(rawName ? rawName : "");
    std::string klass;
    if (auto *k = method->getClass())
    {
        const char *kn = k->getName();
        klass = ToLower(kn ? kn : "");
    }

    Il2CppType *retType = method->getReturnType();
    std::string retName = (retType && retType->getName()) ? retType->getName() : "";
    bool retBool = retName == "System.Boolean";
    bool retVoid = retName == "System.Void";
    bool retInt = retName == "System.Int16" || retName == "System.Int32" || retName == "System.Int64" ||
                  retName == "System.UInt16" || retName == "System.UInt32" || retName == "System.UInt64" ||
                  (retType && retType->isEnum());
    bool retFloat = retName == "System.Single" || retName == "System.Double";
    bool retString = retName == "System.String";

    auto params = method->getParamsInfo();
    size_t paramCount = params.size();
    bool oneStringParam = paramCount == 1 && params[0].second && params[0].second->getName() &&
                          std::string(params[0].second->getName()) == "System.String";

    // ---- 1. Purchase by ID ----
    // Nama persis PurchaseById = skor maksimal; varian Buy/Purchase
    // dengan 1 param String juga kuat; tanpa param string turun skor.
    if (name == "purchasebyid" || Contains(name, "purchasebyid"))
    {
        AddMatch(out, "purchase-by-id", 100,
                 "Nama persis PurchaseById - beli item dengan id produk.");
    }
    else if (Contains(name, "purchaseproduct") || Contains(name, "buyproduct") || Contains(name, "buyitem") ||
             Contains(name, "purchaseitem"))
    {
        AddMatch(out, "purchase-by-id", oneStringParam ? 90 : 72,
                 oneStringParam ? "Beli produk (1 param String = id produk)."
                                : "Beli produk - param bukan 1 String, periksa dulu.");
    }
    else if (Contains(name, "purchase") || Contains(name, "buy"))
    {
        AddMatch(out, "purchase-by-id", (oneStringParam && retBool) ? 80 : 60,
                 "Nama mengandung Purchase/Buy - kemungkinan pembelian.");
    }

    // ---- 2. Unlock / premium ----
    if (Contains(name, "unlockall") || StartsWith(name, "unlock"))
    {
        AddMatch(out, "unlock-all", Contains(name, "unlockall") ? 92 : 85,
                 "Nama Unlock* - buka konten terkunci.");
    }
    if (Contains(name, "islocked") || Contains(name, "ispremium") || Contains(name, "haspremium") ||
        Contains(name, "getispremium") || Contains(name, "isunlocked"))
    {
        AddMatch(out, "unlock-check", retBool ? 85 : 65,
                 "Cek premium/kunci - anggap sudah terbuka.");
    }

    // ---- 3. Currency ----
    if (Contains(name, "addcoins") || Contains(name, "addgems") || Contains(name, "addcurrency") ||
        Contains(name, "addgold") || Contains(name, "addmoney"))
    {
        AddMatch(out, "currency-add", 88, "Tambah mata uang (Coins/Gems/Gold).");
    }
    else if (Contains(name, "getcoins") || Contains(name, "getgems") || Contains(name, "getcurrency") ||
             Contains(name, "getgold") || Contains(name, "getmoney") || Contains(name, "getbalance"))
    {
        AddMatch(out, "currency-get", retInt ? 78 : 60,
                 "Getter mata uang - saldo terbaca maksimal.");
    }

    // ---- 4. God mode / health ----
    if (Contains(name, "gethealth") || Contains(name, "getmaxhealth"))
    {
        // Return type float (Single) -> pakai preset float via intValue
        // tidak cocok; di sini tetap ReturnInt bila int, dan skor
        // penuh hanya bila tipe angka.
        AddMatch(out, "god-health", (retInt || retFloat) ? 82 : 55,
                 "Getter health - selalu terbaca maksimal.");
    }
    if (Contains(name, "takedamage") || Contains(name, "applydamage") || Contains(name, "damage"))
    {
        AddMatch(out, "god-nodamage", retVoid ? 85 : 60,
                 "Method damage - dilewati agar tidak kena damage.");
    }
    if (Contains(name, "godmode") || Contains(name, "isgodmode") || Contains(name, "isinvincible") ||
        Contains(name, "invincible"))
    {
        AddMatch(out, "bool-true", retBool ? 85 : 55,
                 "God mode / invincible - aktifkan.");
    }

    // ---- 5. Ads ----
    if (Contains(name, "showad") || Contains(name, "showinterstitial") || Contains(name, "showrewarded") ||
        Contains(name, "showrewardedad"))
    {
        AddMatch(out, "ads-hide", retVoid ? 88 : 65, "Tampilkan iklan - dilewati.");
    }
    if (Contains(name, "isadloaded") || Contains(name, "isadready") || Contains(name, "shouldshowad") ||
        Contains(name, "canShowAd") || Contains(name, "canshowad"))
    {
        AddMatch(out, "ads-block", retBool ? 85 : 60,
                 "Cek ketersediaan iklan - jawab tidak tersedia.");
    }

    // ---- 6. Speed (timeScale) ----
    if (name == "get_timescale" || Contains(name, "get_timescale"))
    {
        AddMatch(out, "speed-2x", retFloat ? 92 : 65,
                 "Getter timeScale - percepat game 2x.");
    }
    else if (Contains(name, "timescale"))
    {
        AddMatch(out, "speed-2x", 70, "Berkaitan dengan timeScale.");
    }

    // ---- 7. Tebakan generik (skor rendah, paling bawah) ----
    if (retBool && (StartsWith(name, "is") || StartsWith(name, "has") || StartsWith(name, "can") ||
                    StartsWith(name, "get")))
    {
        AddMatch(out, "bool-true", 40, "Getter bool Is/Has/Can - tebakan generik.");
    }
    if (retInt && StartsWith(name, "get"))
    {
        AddMatch(out, "int-max", 30, "Getter angka - tebakan generik.");
    }
    if (retString && StartsWith(name, "get"))
    {
        AddMatch(out, "string-empty", 30, "Getter string - tebakan generik.");
    }
    if (retVoid)
    {
        AddMatch(out, "ret-only", 25, "Method void - tebakan generik, dilewati.");
    }

    std::sort(out.begin(), out.end(),
              [](const PresetMatch &a, const PresetMatch &b) { return a.score > b.score; });
    return out;
}

} // namespace PatchPresets
