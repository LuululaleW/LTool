// Pseudocode.cpp — Libtool 1.0-dev (Workstream 4, 30 Nov 2026)
//
// Lifter pseudo-C satu-pass di atas Disassembler::Insn. Lihat
// Pseudocode.h untuk batasan yang jujur: ini BUKAN decompiler IDA —
// tidak ada analisis data-flow penuh, tidak ada rekonstruksi loop /
// struct / tipe. Yang dilakukan:
//   * lacak nilai simbolik register x0..x30 (alamat, string, immediate,
//     variabel sementara, argumen masuk a1..a4 / nama parameter),
//   * lipat ADRP+ADD menjadi alamat string (aUserGoldBarsAmount),
//   * terjemahkan LDR/STR menjadi dereferensi *(_QWORD *)(...),
//   * BL menjadi vN = sub_XXXXXXX(args) (assignment dibuang bila hasil
//     tidak pernah dipakai lagi — post-process),
//   * CBZ/CBNZ/B.cond menjadi if (...) goto loc_XXXX; + label,
//   * RET menjadi return <x0> (atau return; untuk void),
//   * slot stack [sp, #off] menjadi var_XX.
// Instruksi yang tidak dikenali lifter dirender sebagai baris komentar
// "// <mnemonic> <operands>" supaya pseudocode tetap jujur.

#include "Tool/Pseudocode.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

namespace Pseudocode
{
namespace
{

// ------------------------------------------------------------------
// Nilai simbolik satu register.
// ------------------------------------------------------------------
struct Val
{
    enum class Kind
    {
        Unknown,
        Addr, // alamat absolut (hasil ADRP/ADR/LDR literal)
        Str,  // alamat yang ter-resolve ke string (nama tanpa 'a' depan)
        Imm,  // immediate
        Var,  // variabel sementara vN (id = nomor v)
        Arg,  // argumen masuk a1..a4 (index 0..3)
    };
    Kind kind = Kind::Unknown;
    uint64_t num = 0;     // Addr: alamat; Imm: nilai; Var: nomor v
    std::string text;     // Str: nama string; Arg: nama tampil (a1 / param)
    int argIndex = -1;    // Arg: 0..3
};

std::string HexU(uint64_t v)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%llX", (unsigned long long)v);
    return buf;
}

// ------------------------------------------------------------------
// Parser operand gaya Capstone ("x0, #0x40", "x8, [x0, #0x20]").
// ------------------------------------------------------------------
int ParseReg(const std::string &s)
{
    if (s.empty())
        return -1;
    if (s == "sp" || s == "wsp")
        return 31;
    if (s == "xzr" || s == "wzr")
        return 32; // penanda zero register (bukan register nyata)
    if ((s[0] == 'x' || s[0] == 'w') && s.size() >= 2 && s.size() <= 3)
    {
        bool digits = true;
        for (size_t i = 1; i < s.size(); i++)
            if (!std::isdigit((unsigned char)s[i]))
                digits = false;
        if (!digits)
            return -1;
        const int n = std::stoi(s.substr(1));
        return n >= 0 && n <= 30 ? n : -1;
    }
    return -1;
}

// Parse "#0x40" / "#123" / "0x40" -> nilai. false bila bukan immediate.
bool ParseImm(const std::string &s, uint64_t &out)
{
    std::string t = s;
    if (!t.empty() && t[0] == '#')
        t = t.substr(1);
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
    {
        try
        {
            out = std::stoull(t.substr(2), nullptr, 16);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
    if (!t.empty() && std::isdigit((unsigned char)t[0]))
    {
        try
        {
            out = std::stoull(t, nullptr, 10);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
    return false;
}

// Pisah operand top-level dengan koma — koma di dalam "[...]" tidak
// memisah. "x8, [x0, #0x20]" -> ["x8", "[x0, #0x20]"].
std::vector<std::string> SplitOperands(const std::string &ops)
{
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    for (char c : ops)
    {
        if (c == '[')
            depth++;
        if (c == ']')
            depth--;
        if (c == ',' && depth == 0)
        {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        }
        else
        {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(cur);
    for (auto &s : out)
    {
        const size_t a = s.find_first_not_of(" ");
        const size_t b = s.find_last_not_of(" ");
        s = a == std::string::npos ? "" : s.substr(a, b - a + 1);
    }
    return out;
}

// Parse "[x8, #0x20]" / "[x8]" / "[sp, #-0x10]!" -> (baseReg, offset,
// hasOffset). offset boleh negatif (pre-index negatif).
bool ParseMem(const std::string &s, int &baseReg, int64_t &offset, bool &hasOffset)
{
    const size_t l = s.find('[');
    const size_t r = s.find(']');
    if (l == std::string::npos || r == std::string::npos || r <= l)
        return false;
    const std::string inner = s.substr(l + 1, r - l - 1);
    const auto parts = SplitOperands(inner);
    if (parts.empty())
        return false;
    baseReg = ParseReg(parts[0]);
    if (baseReg < 0)
        return false;
    hasOffset = false;
    offset = 0;
    if (parts.size() >= 2)
    {
        std::string imm = parts[1];
        bool neg = false;
        if (!imm.empty() && imm[0] == '#')
            imm = imm.substr(1);
        if (!imm.empty() && imm[0] == '-')
        {
            neg = true;
            imm = imm.substr(1);
        }
        uint64_t v = 0;
        if (!ParseImm(imm, v))
            return false;
        offset = neg ? -(int64_t)v : (int64_t)v;
        hasOffset = true;
    }
    return true;
}

std::string Trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" ");
    if (a == std::string::npos)
        return "";
    const size_t b = s.find_last_not_of(" ");
    return s.substr(a, b - a + 1);
}

// ------------------------------------------------------------------
// Lifter.
// ------------------------------------------------------------------
struct Lifter
{
    const Options &opt;
    Val regs[33]{}; // 0..30 = x0..x30, 31 = sp, 32 = xzr (selalu Unknown)
    std::map<int64_t, Val> slots; // offset [sp, #off] -> nilai tersimpan
    int nextVar = 8;              // penomoran v8, v9, ... ala IDA
    std::vector<Line> lines;
    // Untuk post-process: index baris call + nomor v hasil call.
    struct CallSite
    {
        size_t lineIndex;
        int varId;
    };
    std::vector<CallSite> calls;
    // Perbandingan terakhir (untuk B.cond).
    bool haveCmp = false;
    std::string cmpLeft, cmpRight;

    explicit Lifter(const Options &o) : opt(o)
    {
        for (int i = 0; i < 4; i++)
        {
            regs[i].kind = Val::Kind::Arg;
            regs[i].argIndex = i;
            regs[i].text = i < (int)opt.paramNames.size() && !opt.paramNames[i].empty()
                               ? opt.paramNames[i]
                               : "a" + std::to_string(i + 1);
        }
        regs[32].kind = Val::Kind::Unknown; // xzr
    }

    int FreshVar() { return nextVar++; }

    // Render nilai sebagai ekspresi (untuk sisi kanan / argumen).
    std::string RenderVal(const Val &v)
    {
        switch (v.kind)
        {
        case Val::Kind::Arg:
            return v.text;
        case Val::Kind::Str:
            return "a" + v.text;
        case Val::Kind::Addr:
            return HexU(v.num);
        case Val::Kind::Imm:
            return HexU(v.num);
        case Val::Kind::Var:
            return "v" + std::to_string(v.num);
        default:
            return "?";
        }
    }

    // Render nilai sebagai segmen berwarna (untuk Draw()).
    void AppendVal(std::vector<Segment> &segs, const Val &v)
    {
        switch (v.kind)
        {
        case Val::Kind::Str:
            segs.push_back({"a" + v.text, Role::Symbol});
            break;
        case Val::Kind::Addr:
        case Val::Kind::Imm:
            segs.push_back({HexU(v.num), Role::Number});
            break;
        case Val::Kind::Var:
            segs.push_back({"v" + std::to_string(v.num), Role::Normal});
            break;
        default:
            segs.push_back({RenderVal(v), Role::Normal});
            break;
        }
    }

    bool IsMeaningful(const Val &v) const { return v.kind != Val::Kind::Unknown; }

    void AddLine(uint64_t addr, std::vector<Segment> segs)
    {
        Line line;
        line.address = addr;
        line.segments = segs;
        for (const auto &s : segs)
            line.plain += s.text;
        lines.push_back(std::move(line));
    }

    void AddComment(uint64_t addr, const std::string &text)
    {
        AddLine(addr, {{"// " + text, Role::Comment}});
    }

    // Baris "vN = <expr>;" — mengembalikan nomor v.
    int Assign(uint64_t addr, const std::vector<Segment> &exprSegs)
    {
        const int v = FreshVar();
        std::vector<Segment> segs;
        segs.push_back({"v" + std::to_string(v) + " = ", Role::Normal});
        segs.insert(segs.end(), exprSegs.begin(), exprSegs.end());
        segs.push_back({";", Role::Normal});
        AddLine(addr, segs);
        return v;
    }

    // Label loc_XXXX: (baris tanpa alamat, sebelum instruksi target).
    void AddLabel(uint64_t target)
    {
        AddLine(0, {{"loc_" + HexU(target).substr(2) + ":", Role::Address}});
    }

    // Render nilai; bila Unknown, pakai nama register aslinya (mis.
    // "x5") supaya baris tetap terbaca, bukan "?".
    void AppendValFb(std::vector<Segment> &segs, const Val &v, const std::string &fallback)
    {
        if (v.kind == Val::Kind::Unknown && !fallback.empty())
            segs.push_back({fallback, Role::Normal});
        else
            AppendVal(segs, v);
    }

    void DerefSegs(std::vector<Segment> &segs, const Val &base, const std::string &baseFallback,
                   int64_t off, bool hasOff, const char *width)
    {
        // Ala IDA: tanpa offset -> "*(_QWORD *)a1"; dengan offset ->
        // "*(_QWORD *)(v8 + 0x20)".
        const bool withOff = hasOff && off != 0;
        segs.push_back({"*(_", Role::Normal});
        segs.push_back({width, Role::Keyword});
        segs.push_back({withOff ? " *)(" : " *)", Role::Normal});
        AppendValFb(segs, base, baseFallback);
        if (withOff)
        {
            segs.push_back({off < 0 ? " - " : " + ", Role::Normal});
            segs.push_back({HexU(off < 0 ? (uint64_t)-off : (uint64_t)off), Role::Number});
            segs.push_back({")", Role::Normal});
        }
    }

    const char *WidthFor(const std::string &mnemonic, const std::string &rt)
    {
        if (mnemonic == "ldrb" || mnemonic == "strb")
            return "BYTE";
        if (mnemonic == "ldrh" || mnemonic == "strh")
            return "WORD";
        if (!rt.empty() && rt[0] == 'w')
            return "DWORD";
        return "QWORD";
    }

    // Bentuk register: "vN = <rn> <op> <rm>;" (ADD/SUB/AND/ORR/EOR).
    void LiftRegArith(const Disassembler::Insn &in, const std::vector<std::string> &ops, int rd, int rn)
    {
        const std::string &m = in.mnemonic;
        const int rm = ParseReg(ops[2]);
        if (rd < 0 || rd > 30 || rn < 0 || rn > 32 || rm < 0 || rm > 32)
        {
            AddComment(in.address, m + " " + in.operands);
            return;
        }
        const char *opSym = m == "add" ? " + " : m == "sub" ? " - " : m == "and" ? " & "
                            : m == "orr"                                     ? " | "
                                                                              : " ^ ";
        std::vector<Segment> segs;
        AppendValFb(segs, regs[rn], ops[1]);
        segs.push_back({opSym, Role::Normal});
        AppendValFb(segs, regs[rm], ops[2]);
        const int v = Assign(in.address, segs);
        regs[rd].kind = Val::Kind::Var;
        regs[rd].num = (uint64_t)v;
    }

    void Lift(const Disassembler::Insn &in, const std::set<uint64_t> &labelTargets)
    {
        if (labelTargets.count(in.address))
            AddLabel(in.address);

        const std::string &m = in.mnemonic;
        const std::vector<std::string> ops = SplitOperands(in.operands);

        // --- ADRP / ADR: lipat ke nilai simbolik, tanpa baris ---
        if (m == "adrp" && ops.size() == 2)
        {
            const int rd = ParseReg(ops[0]);
            uint64_t imm = 0;
            if (rd >= 0 && rd <= 30 && ParseImm(ops[1], imm))
            {
                regs[rd].kind = Val::Kind::Addr;
                // WS6 (cacat uji game nyata 30 Nov 2026): operand ADRP
                // Capstone SUDAH absolut (0x15EB000) — menambah page base
                // lagi menghitungnya dua kali (0x1F726E8, salah sebesar
                // page base; resolusi string via alamat itu ikut gagal).
                // Decoder minimal menulis offset RELATIF (0xC64000) dan
                // HANYA itu yang butuh page base. Sumber dibedakan lewat
                // Insn::fromCapstone (lihat Disassembler.h) — nilai
                // operand saja tidak bisa membedakan keduanya.
                regs[rd].num = in.fromCapstone ? imm : (in.address & ~0xFFFULL) + imm;
            }
            return;
        }
        if (m == "adr" && ops.size() == 2)
        {
            const int rd = ParseReg(ops[0]);
            uint64_t imm = 0;
            if (rd >= 0 && rd <= 30 && ParseImm(ops[1], imm))
            {
                auto it = opt.strings.find(imm);
                if (it != opt.strings.end())
                {
                    regs[rd].kind = Val::Kind::Str;
                    regs[rd].text = it->second;
                    regs[rd].num = imm;
                }
                else
                {
                    regs[rd].kind = Val::Kind::Addr;
                    regs[rd].num = imm;
                }
            }
            return;
        }
        // --- MOVZ / MOVN / MOVK ---
        if ((m == "movz" || m == "movn" || m == "movk") && ops.size() >= 2)
        {
            const int rd = ParseReg(ops[0]);
            uint64_t imm = 0;
            if (rd < 0 || rd > 30 || !ParseImm(ops[1], imm))
                return;
            uint64_t shift = 0;
            if (ops.size() >= 3)
            {
                const size_t p = ops[2].find("#");
                uint64_t sh = 0;
                if (p != std::string::npos && ParseImm(ops[2].substr(p), sh))
                    shift = sh;
            }
            uint64_t value = imm << shift;
            if (m == "movn")
                value = ~value;
            else if (m == "movk" && regs[rd].kind == Val::Kind::Imm)
                value = (regs[rd].num & ~(0xFFFFULL << shift)) | value;
            if (m == "movk" && regs[rd].kind != Val::Kind::Imm)
            {
                // MOVK tanpa MOVZ sebelumnya: nilai dasar tidak diketahui.
                regs[rd].kind = Val::Kind::Unknown;
                AddComment(in.address, m + " " + in.operands);
                return;
            }
            const int v = Assign(in.address, {{HexU(value), Role::Number}});
            regs[rd].kind = Val::Kind::Var;
            regs[rd].num = (uint64_t)v;
            return;
        }
        // --- MOV register (alias ORR) ---
        if (m == "mov" && ops.size() == 2)
        {
            const int rd = ParseReg(ops[0]);
            const int rs = ParseReg(ops[1]);
            if (rd >= 0 && rd <= 30 && rs >= 0 && rs <= 32)
            {
                // WS6 (cacat uji game nyata 30 Nov 2026): Capstone
                // merender `add x0, sp, #0` sebagai alias `mov x0, sp`.
                // SP tidak punya nilai simbolik (regs[31] = Unknown);
                // menyalinnya ke atas register parameter menghancurkan
                // argumen masuk a1..a4 sehingga call berikut jadi
                // `sub_91B650(?)`. Lewati mov dari SP — sama seperti
                // ADD/SUB dengan Rn==SP yang sudah dilewati di bawah —
                // supaya nilai parameter tetap utuh.
                if (rs == 31)
                    return;
                regs[rd] = regs[rs]; // alias, tanpa baris (dilipat)
            }
            return;
        }
        // --- ADD / SUB immediate (3 operand, ke-3 #imm) ---
        if ((m == "add" || m == "sub" || m == "adds" || m == "subs") && ops.size() == 3)
        {
            const int rd = ParseReg(ops[0]);
            const int rn = ParseReg(ops[1]);
            uint64_t imm = 0;
            if (rd < 0 || rd > 31 || rn < 0 || rn > 31)
            {
                AddComment(in.address, m + " " + in.operands);
                return;
            }
            if (!ParseImm(ops[2], imm))
            {
                // Bukan immediate -> bentuk register; cabang register
                // di bawah yang menangani (jangan komentar di sini).
                return LiftRegArith(in, ops, rd, rn);
            }
            if (rn == 31 || rd == 31)
            {
                // Aritmetika SP (prologue/epilogue): dilipat, tanpa baris.
                return;
            }
            const Val &base = regs[rn];
            if (m == "add" && base.kind == Val::Kind::Addr)
            {
                const uint64_t target = base.num + imm;
                auto it = opt.strings.find(target);
                if (it != opt.strings.end())
                {
                    regs[rd].kind = Val::Kind::Str;
                    regs[rd].text = it->second;
                    regs[rd].num = target;
                }
                else
                {
                    regs[rd].kind = Val::Kind::Addr;
                    regs[rd].num = target;
                }
                return; // dilipat ke pemakaian berikutnya
            }
            if (base.kind == Val::Kind::Imm)
            {
                const uint64_t value = m == "add" ? base.num + imm : base.num - imm;
                const int v = Assign(in.address, {{HexU(value), Role::Number}});
                regs[rd].kind = Val::Kind::Var;
                regs[rd].num = (uint64_t)v;
                return;
            }
            if (base.kind == Val::Kind::Var || base.kind == Val::Kind::Arg)
            {
                std::vector<Segment> segs;
                AppendVal(segs, base);
                segs.push_back({m == "add" ? " + " : " - ", Role::Normal});
                segs.push_back({HexU(imm), Role::Number});
                const int v = Assign(in.address, segs);
                regs[rd].kind = Val::Kind::Var;
                regs[rd].num = (uint64_t)v;
                return;
            }
            AddComment(in.address, m + " " + in.operands);
            return;
        }
        // --- ADD / SUB register / CMP ---
        if (m == "cmp" && ops.size() == 2)
        {
            uint64_t imm = 0;
            const int rn = ParseReg(ops[0]);
            if (rn >= 0 && rn <= 30 && ParseImm(ops[1], imm))
            {
                haveCmp = true;
                cmpLeft = RenderVal(regs[rn]);
                cmpRight = HexU(imm);
            }
            else if (rn >= 0 && rn <= 30)
            {
                const int rm = ParseReg(ops[1]);
                if (rm >= 0 && rm <= 30)
                {
                    haveCmp = true;
                    cmpLeft = RenderVal(regs[rn]);
                    cmpRight = RenderVal(regs[rm]);
                }
            }
            return; // CMP sendiri tanpa baris; dipakai B.cond berikut
        }
        if ((m == "add" || m == "sub" || m == "and" || m == "orr" || m == "eor") && ops.size() == 3)
        {
            const int rd = ParseReg(ops[0]);
            const int rn = ParseReg(ops[1]);
            LiftRegArith(in, ops, rd, rn);
            return;
        }
        // --- LDR / STR immediate ---
        if ((m == "ldr" || m == "ldrb" || m == "ldrh" || m == "ldrsw" || m == "str" || m == "strb" ||
             m == "strh") &&
            ops.size() == 2)
        {
            // LDR literal: operand ke-2 "#0xTARGET".
            if (m == "ldr" && ops[1].size() > 1 && ops[1][0] == '#')
            {
                const int rt = ParseReg(ops[0]);
                uint64_t target = 0;
                if (rt >= 0 && rt <= 30 && ParseImm(ops[1], target))
                {
                    auto it = opt.strings.find(target);
                    if (it != opt.strings.end())
                    {
                        const int v = Assign(in.address, {{"\"" + it->second + "\"", Role::String}});
                        regs[rt].kind = Val::Kind::Var;
                        regs[rt].num = (uint64_t)v;
                    }
                    else
                    {
                        const int v = Assign(in.address, {{HexU(target), Role::Number}});
                        regs[rt].kind = Val::Kind::Addr;
                        regs[rt].num = target;
                        (void)v;
                    }
                }
                return;
            }
            const int rt = ParseReg(ops[0]);
            int baseReg = -1;
            int64_t off = 0;
            bool hasOff = false;
            if (rt < 0 || rt > 30 || !ParseMem(ops[1], baseReg, off, hasOff))
            {
                AddComment(in.address, m + " " + in.operands);
                return;
            }
            const bool isLoad = m[0] == 'l';
            const char *width = WidthFor(m, ops[0]);
            if (baseReg == 31)
            {
                // Slot stack -> var_XX (offset literal instruksi).
                char varName[24];
                std::snprintf(varName, sizeof(varName), "var_%llX",
                              (unsigned long long)(off < 0 ? (uint64_t)-off : (uint64_t)off));
                if (isLoad)
                {
                    const int v = Assign(in.address, {{varName, Role::Normal}});
                    regs[rt].kind = Val::Kind::Var;
                    regs[rt].num = (uint64_t)v;
                }
                else
                {
                    slots[off] = regs[rt];
                    std::vector<Segment> segs;
                    segs.push_back({varName, Role::Normal});
                    segs.push_back({" = ", Role::Normal});
                    AppendVal(segs, regs[rt]);
                    segs.push_back({";", Role::Normal});
                    AddLine(in.address, segs);
                }
                return;
            }
            const Val &base = regs[baseReg];
            // Nama register dasar diambil dari operand "[xN, ...]".
            std::string baseRegName;
            {
                const size_t lb = ops[1].find('[');
                const size_t cm = ops[1].find(',');
                const size_t rb = ops[1].find(']');
                const size_t end = cm != std::string::npos ? cm : rb;
                if (lb != std::string::npos && end != std::string::npos && end > lb)
                    baseRegName = Trim(ops[1].substr(lb + 1, end - lb - 1));
            }
            if (isLoad)
            {
                std::vector<Segment> segs;
                DerefSegs(segs, base, baseRegName, off, hasOff, width);
                const int v = Assign(in.address, segs);
                regs[rt].kind = Val::Kind::Var;
                regs[rt].num = (uint64_t)v;
            }
            else
            {
                std::vector<Segment> segs;
                DerefSegs(segs, base, baseRegName, off, hasOff, width);
                segs.push_back({" = ", Role::Normal});
                AppendValFb(segs, regs[rt], ops[0]);
                segs.push_back({";", Role::Normal});
                AddLine(in.address, segs);
            }
            return;
        }
        // --- LDP / STP: frame setup, dilipat ---
        if (m == "ldp" || m == "stp")
            return;
        // --- BL ---
        if (m == "bl")
        {
            uint64_t target = in.isBranch ? in.branchTarget : 0;
            if (target == 0)
            {
                uint64_t parsed = 0;
                if (!ops.empty() && ParseImm(ops[0], parsed))
                    target = parsed;
            }
            std::string name;
            auto it = opt.symbols.find(target);
            if (it != opt.symbols.end())
                name = it->second;
            else
                name = "sub_" + HexU(target).substr(2);
            // Argumen: x0..x3 sampai register terakhir yang SUDAH
            // DITULIS sejak masuk fungsi (kind != Arg). Argumen masuk
            // yang belum tersentuh di luar itu dianggap bukan argumen
            // call ini (mis. AddCoins: call pertama hanya aUser...,
            // call kedua hanya (amount, string)). Bila belum ada yang
            // ditulis sama sekali, pakai semua argumen bermakna.
            // Argumen Unknown di tengah ditulis "?" supaya urutan
            // tidak bergeser.
            int lastMeaningful = -1;
            for (int i = 0; i < 4; i++)
                if (regs[i].kind != Val::Kind::Arg)
                    lastMeaningful = i;
            if (lastMeaningful < 0)
                for (int i = 0; i < 4; i++)
                    if (IsMeaningful(regs[i]))
                        lastMeaningful = i;
            std::vector<Segment> callSegs;
            callSegs.push_back({name, Role::Function});
            callSegs.push_back({"(", Role::Normal});
            for (int i = 0; i <= lastMeaningful; i++)
            {
                if (i)
                    callSegs.push_back({", ", Role::Normal});
                AppendVal(callSegs, regs[i]);
            }
            callSegs.push_back({")", Role::Normal});
            const int v = FreshVar();
            std::vector<Segment> segs;
            segs.push_back({"v" + std::to_string(v) + " = ", Role::Normal});
            segs.insert(segs.end(), callSegs.begin(), callSegs.end());
            segs.push_back({";", Role::Normal});
            calls.push_back({lines.size(), v});
            AddLine(in.address, segs);
            regs[0].kind = Val::Kind::Var;
            regs[0].num = (uint64_t)v;
            regs[0].text.clear();
            return;
        }
        // --- B / B.cond / CBZ / CBNZ / TBZ / TBNZ ---
        if (m == "b" || m.rfind("b.", 0) == 0)
        {
            const uint64_t target = in.isBranch ? in.branchTarget : 0;
            std::string label = target ? "loc_" + HexU(target).substr(2) : "?";
            if (m == "b")
            {
                AddLine(in.address,
                        {{"goto ", Role::Keyword}, {label, Role::Address}, {";", Role::Normal}});
            }
            else
            {
                const std::string cond = m.substr(2); // eq, ne, ...
                std::string condText;
                if (haveCmp && (cond == "eq" || cond == "ne" || cond == "gt" || cond == "lt" ||
                                cond == "ge" || cond == "le"))
                {
                    const char *op = cond == "eq"   ? " == "
                                     : cond == "ne" ? " != "
                                     : cond == "gt" ? " > "
                                     : cond == "lt" ? " < "
                                     : cond == "ge" ? " >= "
                                                    : " <= ";
                    condText = cmpLeft + op + cmpRight;
                }
                else
                {
                    condText = "cond_" + cond;
                }
                AddLine(in.address,
                        {{"if (", Role::Keyword},
                         {condText, Role::Normal},
                         {") goto ", Role::Keyword},
                         {label, Role::Address},
                         {";", Role::Normal}});
            }
            return;
        }
        if ((m == "cbz" || m == "cbnz" || m == "tbz" || m == "tbnz") && ops.size() >= 2)
        {
            const int rt = ParseReg(ops[0]);
            const uint64_t target = in.isBranch ? in.branchTarget : 0;
            std::string label = target ? "loc_" + HexU(target).substr(2) : "?";
            std::string cond;
            if (rt >= 0 && rt <= 30)
            {
                const std::string val = RenderVal(regs[rt]);
                if (m == "cbz")
                    cond = val + " == 0";
                else if (m == "cbnz")
                    cond = val + " != 0";
                else
                {
                    uint64_t bit = 0;
                    ParseImm(ops[1], bit);
                    cond = "((" + val + " >> " + std::to_string(bit) + ") & 1) " +
                           (m == "tbz" ? "== 0" : "!= 0");
                }
            }
            else
            {
                cond = "?";
            }
            AddLine(in.address,
                    {{"if (", Role::Keyword},
                     {cond, Role::Normal},
                     {") goto ", Role::Keyword},
                     {label, Role::Address},
                     {";", Role::Normal}});
            return;
        }
        // --- RET ---
        if (m == "ret")
        {
            if (opt.returnType == "System.Void")
            {
                AddLine(in.address, {{"return;", Role::Keyword}});
            }
            else if (IsMeaningful(regs[0]))
            {
                std::vector<Segment> segs;
                segs.push_back({"return ", Role::Keyword});
                AppendVal(segs, regs[0]);
                segs.push_back({";", Role::Normal});
                AddLine(in.address, segs);
            }
            else
            {
                AddLine(in.address, {{"return;", Role::Keyword}});
            }
            return;
        }
        if (m == "nop" || m == "svc")
            return; // svc: tanpa baris (panggilan sistem, bukan logika)
        if (m == ".word")
        {
            AddComment(in.address, ".word " + Trim(in.operands) + " — instruksi tidak terdekode");
            return;
        }
        if (m == "(unreadable address)")
        {
            AddComment(in.address, "alamat tidak terbaca — pseudocode tidak tersedia");
            return;
        }
        // Instruksi lain yang dikenali Capstone tapi tidak dilifter:
        // tampilkan apa adanya sebagai komentar supaya tidak hilang.
        AddComment(in.address, m + (in.operands.empty() ? "" : " " + in.operands));
    }

    // Post-process: call yang hasilnya tidak pernah dipakai lagi ditulis
    // tanpa assignment ("sub_X(...);" bukan "vN = sub_X(...);").
    void DropUnusedCalls()
    {
        for (const auto &call : calls)
        {
            const std::string needle = "v" + std::to_string(call.varId);
            bool used = false;
            for (size_t i = call.lineIndex + 1; i < lines.size() && !used; i++)
            {
                // Cari token "vN" (bukan prefix vN0, vN1, ...).
                const std::string &plain = lines[i].plain;
                size_t pos = 0;
                while ((pos = plain.find(needle, pos)) != std::string::npos)
                {
                    const size_t after = pos + needle.size();
                    if (after >= plain.size() || !std::isdigit((unsigned char)plain[after]))
                    {
                        used = true;
                        break;
                    }
                    pos = after;
                }
            }
            if (!used && call.lineIndex < lines.size())
            {
                Line &line = lines[call.lineIndex];
                // Hapus segmen "vN = " di awal.
                if (!line.segments.empty() && line.segments[0].text.rfind("v", 0) == 0 &&
                    line.segments[0].text.find(" = ") != std::string::npos)
                {
                    line.segments.erase(line.segments.begin());
                    line.plain.clear();
                    for (const auto &s : line.segments)
                        line.plain += s.text;
                }
            }
        }
    }
};

} // namespace

std::vector<Line> Build(const std::vector<Disassembler::Insn> &insns, const Options &opt)
{
    // Kumpulkan target branch -> label loc_XXXX.
    std::set<uint64_t> labelTargets;
    for (const auto &in : insns)
        if (in.isBranch && in.branchTarget != 0)
            labelTargets.insert(in.branchTarget);

    Lifter lifter(opt);
    for (const auto &in : insns)
        lifter.Lift(in, labelTargets);
    lifter.DropUnusedCalls();
    return lifter.lines;
}

std::string ToPlainText(const std::vector<Line> &lines)
{
    std::string out;
    for (const auto &l : lines)
    {
        out += l.plain;
        out += '\n';
    }
    return out;
}

void Draw(const std::vector<Line> &lines)
{
    ImGuiStyle &style = ImGui::GetStyle();
    const ImVec4 accent = style.Colors[ImGuiCol_ButtonHovered];
    const ImVec4 gold(1.0f, 0.84f, 0.47f, 1.0f); // aksen sekunder tema
    const ImVec4 funcRed(1.0f, 0.45f, 0.45f, 1.0f); // merah nama fungsi ala IDA
    const ImVec4 numViolet(0.78f, 0.62f, 1.0f, 1.0f);
    for (const auto &line : lines)
    {
        bool first = true;
        for (const auto &seg : line.segments)
        {
            if (!first)
                ImGui::SameLine(0.0f, 0.0f);
            first = false;
            ImVec4 col = style.Colors[ImGuiCol_Text];
            switch (seg.role)
            {
            case Role::Keyword:
                col = accent;
                break;
            case Role::Function:
                col = funcRed;
                break;
            case Role::String:
                col = gold;
                break;
            case Role::Symbol:
                col = accent;
                break;
            case Role::Number:
                col = numViolet;
                break;
            case Role::Address:
            case Role::Comment:
                col = style.Colors[ImGuiCol_TextDisabled];
                break;
            default:
                break;
            }
            ImGui::TextColored(col, "%s", seg.text.c_str());
        }
        if (line.segments.empty())
            ImGui::TextUnformatted("");
    }
}

// ------------------------------------------------------------------
// Data demo.
// ------------------------------------------------------------------
namespace
{

// Byte ARM64 ASLI (little-endian), base 0x1000. Diverifikasi oleh host
// test (dekoder minimal): setiap word di bawah harus terdekode ke
// mnemonic/operand yang ditulis di komentar.
//
// AddCoins(amount):
//   sub sp, sp, #0x20
//   str w0, [sp, #0x1c]        ; amount -> var_1C
//   adrp x0, #0x1000           ; halaman 0x2000
//   add x0, x0, #0x40          ; -> 0x2040 = "UserGoldBarsAmount"
//   bl sub_1110                ; muat string
//   mov x1, x0                 ; argumen ke-2
//   ldr w0, [sp, #0x1c]        ; amount
//   bl sub_1120                ; tambah koin
//   add sp, sp, #0x20
//   ret
const uint8_t kAddCoinsBytes[] = {
    0xFF, 0x83, 0x00, 0xD1, // sub sp, sp, #0x20
    0xE0, 0x1F, 0x00, 0xB9, // str w0, [sp, #0x1c]
    0x00, 0x00, 0x00, 0xB0, // adrp x0, #0x1000
    0x00, 0x00, 0x01, 0x91, // add x0, x0, #0x40
    0x40, 0x00, 0x00, 0x94, // bl 0x1110
    0xE1, 0x03, 0x00, 0xAA, // mov x1, x0
    0xE0, 0x1F, 0x40, 0xB9, // ldr w0, [sp, #0x1c]
    0x41, 0x00, 0x00, 0x94, // bl 0x1120
    0xFF, 0x83, 0x00, 0x91, // add sp, sp, #0x20
    0xC0, 0x03, 0x5F, 0xD6, // ret
};

// GetHealth():
//   ldr x8, [x0]               ; this
//   ldr x0, [x8, #0x20]        ; field health
//   ret
const uint8_t kGetHealthBytes[] = {
    0x08, 0x00, 0x40, 0xF9, // ldr x8, [x0]
    0x00, 0x11, 0x40, 0xF9, // ldr x0, [x8, #0x20]
    0xC0, 0x03, 0x5F, 0xD6, // ret
};

// IsPremium():
//   ldr w8, [x0, #0x10]        ; field premium flag
//   cbnz w8, loc_1010
//   mov w0, #0
//   ret
// loc_1010:
//   mov w0, #1
//   ret
const uint8_t kIsPremiumBytes[] = {
    0x08, 0x10, 0x40, 0xB9, // ldr w8, [x0, #0x10]
    0x68, 0x00, 0x00, 0x35, // cbnz w8, 0x1010
    0x00, 0x00, 0x80, 0x52, // mov w0, #0
    0xC0, 0x03, 0x5F, 0xD6, // ret
    0x20, 0x00, 0x80, 0x52, // mov w0, #1
    0xC0, 0x03, 0x5F, 0xD6, // ret
};

const DemoMethodData kDemoMethods[] = {
    {"AddCoins",
     std::vector<uint8_t>(kAddCoinsBytes, kAddCoinsBytes + sizeof(kAddCoinsBytes)),
     0x1000,
     {{0x2040, "UserGoldBarsAmount"}},
     {},
     {"amount"},
     "System.Void"},
    {"GetHealth",
     std::vector<uint8_t>(kGetHealthBytes, kGetHealthBytes + sizeof(kGetHealthBytes)),
     0x1000,
     {},
     {},
     {},
     "System.Int32"},
    {"IsPremium",
     std::vector<uint8_t>(kIsPremiumBytes, kIsPremiumBytes + sizeof(kIsPremiumBytes)),
     0x1000,
     {},
     {},
     {},
     "System.Boolean"},
};

} // namespace

const DemoMethodData *DemoForMethod(const char *name)
{
    if (!name)
        return nullptr;
    for (const auto &d : kDemoMethods)
        if (d.name == name)
            return &d;
    return nullptr;
}

} // namespace Pseudocode
