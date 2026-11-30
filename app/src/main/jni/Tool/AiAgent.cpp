// AiAgent — see AiAgent.h. Honest limits are documented there; the
// implementation below never pretends an HTTP call happened when it did not.
#include "AiAgent.h"

#include "Il2cpp/Il2cpp.h"
#include "Includes/Logger.h"
#include "Tool/Util.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <unistd.h>

namespace AiAgent
{
    namespace
    {
        std::string g_lastDiscoverError;

        std::string Trim(const std::string &s)
        {
            size_t a = s.find_first_not_of(" \t\r\n\"'`");
            if (a == std::string::npos)
                return std::string();
            size_t b = s.find_last_not_of(" \t\r\n\"'`,");
            return s.substr(a, b - a + 1);
        }

        // Base URL tanpa trailing slash.
        std::string StripTrailingSlash(std::string url)
        {
            while (!url.empty() && url.back() == '/')
                url.pop_back();
            return url;
        }

        // (AUDIT-OPENCODE P0-2, 30 Nov 16:34 WIB — DIKOREKSI 30 Nov
        // 16:40 WIB): base URL untuk GET /models — pastikan ada suffix
        // /v1, untuk SEMUA host. KOREKSI terhadap saran awal audit
        // ("pakai ProviderBaseUrl, kecuali api.anthropic.com"):
        // ProviderBaseUrl mengembalikan api.anthropic.com TANPA /v1
        // karena SDK Anthropic menambahkan /v1/messages sendiri —
        // tapi URL FETCH harus lengkap: GET {base}/v1/models.
        // api.anthropic.com/v1/models adalah endpoint asli Anthropic;
        // tanpa /v1 fetch-nya 404. Jadi di sini /v1 SELALU ditambah
        // bila belum ada (termasuk api.anthropic.com).
        std::string NormalizeModelsBaseUrl(const std::string &baseUrl)
        {
            std::string url = StripTrailingSlash(baseUrl);
            if (url.size() < 3 || url.compare(url.size() - 3, 3, "/v1") != 0)
                url += "/v1";
            return url;
        }

        bool FileExists(const std::string &path) { return access(path.c_str(), F_OK) == 0; }
        bool FileExecutable(const std::string &path) { return access(path.c_str(), X_OK) == 0; }

        // Minimal shell quoting for one argument ('...', escaping ' as '"'"').
        std::string ShellQuote(const std::string &s)
        {
            std::string out = "'";
            for (char c : s)
            {
                if (c == '\'')
                    out += "'\"'\"'";
                else
                    out += c;
            }
            out += "'";
            return out;
        }

        // Run a command, capture stdout, return exit code (-1 on popen fail).
        int RunCapture(const std::string &cmd, std::string &out)
        {
            out.clear();
            FILE *pipe = popen(cmd.c_str(), "r");
            if (!pipe)
                return -1;
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0)
                out.append(buf, n);
            return pclose(pipe);
        }

        void AddModel(std::vector<ModelInfo> &list, const std::string &id, const std::string &provider)
        {
            if (id.empty())
                return;
            for (auto &m : list)
                if (m.id == id)
                    return;
            ModelInfo mi;
            mi.id = id;
            mi.provider = provider.empty() ? id.substr(0, id.find('/')) : provider;
            mi.label = id;
            list.push_back(mi);
        }

        // Parse `opencode models` stdout defensively: keep tokens shaped
        // like provider/model (the exact table layout varies by version).
        void ParseOpencodeModelsOutput(const std::string &out, std::vector<ModelInfo> &list)
        {
            std::string cur;
            for (size_t i = 0; i <= out.size(); i++)
            {
                char c = i < out.size() ? out[i] : ' ';
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '|' || c == ',')
                {
                    if (!cur.empty())
                    {
                        auto t = Trim(cur);
                        auto slash = t.find('/');
                        if (slash != std::string::npos && slash > 0 && slash + 1 < t.size() &&
                            t.find("http") != 0 && t.find("://") == std::string::npos)
                            AddModel(list, t, t.substr(0, slash));
                        cur.clear();
                    }
                }
                else
                {
                    cur += c;
                }
            }
        }

        // Models declared in an opencode.json (project or global shape):
        // { "providers": { "<name>": { "models": { "<id>": {...} } } } }
        // (2.x plural form) plus the 1.x singular "provider" form.
        void ParseOpencodeJsonModels(const std::string &jsonText, std::vector<ModelInfo> &list)
        {
            try
            {
                auto j = nlohmann::json::parse(jsonText);
                for (const char *key : {"providers", "provider"})
                {
                    if (!j.contains(key) || !j[key].is_object())
                        continue;
                    for (auto &[provName, prov] : j[key].items())
                    {
                        if (!prov.is_object() || !prov.contains("models") || !prov["models"].is_object())
                            continue;
                        for (auto &[modelId, _] : prov["models"].items())
                            AddModel(list, provName + "/" + modelId, provName);
                    }
                }
                if (j.contains("model") && j["model"].is_string())
                    AddModel(list, j["model"].get<std::string>(), "");
            }
            catch (const std::exception &e)
            {
                LOGE("AiAgent: opencode.json parse error: %s", e.what());
            }
        }

        // Parse OpenAI-compatible GET /models: { "data": [ { "id": ... } ] }
        void ParseOpenAiModelsJson(const std::string &jsonText, std::vector<ModelInfo> &list,
                                   const std::string &providerLabel)
        {
            try
            {
                auto j = nlohmann::json::parse(jsonText);
                if (!j.contains("data") || !j["data"].is_array())
                {
                    g_lastDiscoverError = "GET /models did not return {\"data\": [...]}";
                    return;
                }
                for (auto &m : j["data"])
                {
                    if (m.contains("id") && m["id"].is_string())
                        AddModel(list, m["id"].get<std::string>(), providerLabel);
                }
            }
            catch (const std::exception &e)
            {
                g_lastDiscoverError = std::string("GET /models JSON parse error: ") + e.what();
            }
        }

        // baseURL untuk opencode.json — ATURAN PER TIPE (koreksi
        // 30 Nov 16:40 WIB; aturan lama menambah /v1 untuk semua host
        // kecuali api.anthropic.com, padahal itu salah untuk provider
        // tipe Anthropic dengan host custom):
        //  * OpenAI-compatible: baseURL HARUS berakhir /v1 (contoh
        //    dok resmi: "https://llm.acme.example/v1"; package
        //    openai-compatible menambahkan /chat/completions sendiri).
        //  * Anthropic: baseURL TANPA /v1 (package anthropic
        //    menambahkan /v1/messages sendiri; api.anthropic.com
        //    maupun proxy custom sama saja).
        // JANGAN tambah /chat/completions.
        std::string ProviderBaseUrl(const CustomProvider &p)
        {
            std::string url = StripTrailingSlash(p.baseUrl);
            if (p.type == ProviderType::Anthropic)
                return url;
            if (url.size() < 3 || url.compare(url.size() - 3, 3, "/v1") != 0)
                url += "/v1";
            return url;
        }
    } // namespace

    const char *ProviderTypeLabel(ProviderType type)
    {
        return type == ProviderType::Anthropic ? "Anthropic" : "OpenAI-compatible";
    }

    const CustomProvider *FindProvider(const Config &cfg, const std::string &name)
    {
        for (auto &p : cfg.providers)
            if (p.name == name)
                return &p;
        return nullptr;
    }

    std::string ConfigPath() { return Il2cpp::getDataPath() + "/ai_agent.json"; }
    std::string OpencodeJsonPath() { return Il2cpp::getDataPath() + "/opencode.json"; }
    std::string AgentsMdPath() { return Il2cpp::getDataPath() + "/AGENTS.md"; }
    std::string DefaultOpencodePath() { return Il2cpp::getDataPath() + "/opencode/opencode"; }

    // Effective binary path (gap-audit B2, 30 Nov 11:53 WIB):
    // cfg.opencodePath wins, else the path the Java installer saved
    // to SharedPreferences (read live via the JNI bridge — a
    // successful install is visible immediately without restarting),
    // else the <dataPath> default.
    static std::string EffectiveOpencodePath(const Config &cfg)
    {
        if (!cfg.opencodePath.empty())
            return cfg.opencodePath;
        std::string javaPath = GetOpencodePathFromJava();
        if (!javaPath.empty())
            return javaPath;
        return DefaultOpencodePath();
    }

    bool IsValidThinking(const std::string &thinking)
    {
        return thinking == "Off" || thinking == "Low" || thinking == "Medium" || thinking == "High";
    }

    // In-memory pick (SetAgentsMdPath): effective immediately, even
    // if persisting to ai_agent.json fails. Empty = not picked.
    std::string g_pickedAgentsMdPath;
    std::string g_pickedAgentsMdDisplayPath;

    std::string PickedAgentsMdDisplayPath() { return g_pickedAgentsMdDisplayPath; }

    std::string AgentsMdDisplayPath()
    {
        if (!g_pickedAgentsMdDisplayPath.empty())
            return g_pickedAgentsMdDisplayPath;
        Config cfg = LoadConfig();
        if (!cfg.agentsMdDisplayPath.empty())
            return cfg.agentsMdDisplayPath;
        return AgentsMdPath();
    }

    void SetAgentsMdPath(const std::string &realPath, const std::string &displayPath)
    {
        g_pickedAgentsMdPath = realPath;
        g_pickedAgentsMdDisplayPath = displayPath.empty() ? realPath : displayPath;
        Config cfg = LoadConfig();
        cfg.agentsMdPath = realPath;
        cfg.agentsMdDisplayPath = g_pickedAgentsMdDisplayPath;
        SaveConfig(cfg);
        LOGD("AiAgent: AGENTS.md picked: %s", g_pickedAgentsMdDisplayPath.c_str());
    }

    Config LoadConfig()
    {
        Config cfg;
        Util::FileReader r("ai_agent.json");
        if (!r.exists())
            return cfg;
        try
        {
            auto j = nlohmann::json::parse(r.read());
            // Field legacy "kind" (0/1/2) dan top-level "baseUrl" /
            // "localBinaryPath" dari mode chat custom 11:58 WIB
            // DIABAIKAN — tidak ada lagi mode itu (koreksi 12:02 WIB).
            if (j.contains("providers") && j["providers"].is_array())
            {
                for (auto &pj : j["providers"])
                {
                    if (!pj.is_object())
                        continue;
                    CustomProvider p;
                    if (pj.contains("name") && pj["name"].is_string())
                        p.name = pj["name"].get<std::string>();
                    if (p.name.empty())
                        continue;
                    if (pj.contains("type"))
                    {
                        if (pj["type"].is_number_integer())
                            p.type = pj["type"].get<int>() == 1 ? ProviderType::Anthropic
                                                                : ProviderType::OpenAiCompatible;
                        else if (pj["type"].is_string())
                        {
                            std::string t = pj["type"].get<std::string>();
                            if (t == "anthropic" || t == "Anthropic")
                                p.type = ProviderType::Anthropic;
                        }
                    }
                    if (pj.contains("baseUrl") && pj["baseUrl"].is_string())
                        p.baseUrl = pj["baseUrl"].get<std::string>();
                    if (pj.contains("models") && pj["models"].is_array())
                    {
                        for (auto &m : pj["models"])
                        {
                            if (!m.is_string())
                                continue;
                            std::string id = m.get<std::string>();
                            if (!id.empty() &&
                                std::find(p.models.begin(), p.models.end(), id) == p.models.end())
                                p.models.push_back(id);
                        }
                    }
                    if (!FindProvider(cfg, p.name))
                        cfg.providers.push_back(p);
                }
            }
            if (j.contains("model") && j["model"].is_string())
                cfg.model = j["model"].get<std::string>();
            if (j.contains("opencodePath") && j["opencodePath"].is_string())
                cfg.opencodePath = j["opencodePath"].get<std::string>();
            if (j.contains("thinking") && j["thinking"].is_string() &&
                IsValidThinking(j["thinking"].get<std::string>()))
                cfg.thinking = j["thinking"].get<std::string>();
            if (j.contains("agentsMdPath") && j["agentsMdPath"].is_string())
                cfg.agentsMdPath = j["agentsMdPath"].get<std::string>();
            if (j.contains("agentsMdDisplayPath") && j["agentsMdDisplayPath"].is_string())
                cfg.agentsMdDisplayPath = j["agentsMdDisplayPath"].get<std::string>();
        }
        catch (const std::exception &e)
        {
            LOGE("AiAgent: ai_agent.json parse error: %s", e.what());
        }
        // Never, ever read an apiKey from this file: it is not stored here.
        return cfg;
    }

    void SaveConfig(const Config &cfg)
    {
        nlohmann::ordered_json j;
        nlohmann::ordered_json provArr = nlohmann::ordered_json::array();
        for (auto &p : cfg.providers)
        {
            nlohmann::ordered_json pj;
            pj["name"] = p.name;
            pj["type"] = static_cast<int>(p.type);
            pj["baseUrl"] = p.baseUrl;
            pj["models"] = p.models;
            provArr.push_back(pj);
        }
        j["providers"] = provArr;
        j["model"] = cfg.model;
        j["opencodePath"] = cfg.opencodePath;
        j["thinking"] = cfg.thinking;
        j["agentsMdPath"] = cfg.agentsMdPath;
        j["agentsMdDisplayPath"] = cfg.agentsMdDisplayPath;
        // NOTE: no "apiKey" key — see AiAgent.h security note.
        Util::FileWriter w("ai_agent.json");
        if (w.exists())
            w.write(j.dump(2).c_str());
        // Perbaikan B3 (dipulihkan 30 Nov 12:xx WIB): setiap simpan
        // config, tulis ulang opencode.json dari cfg.providers supaya
        // opencode bisa memakai provider custom yang baru ditambah.
        WriteOpencodeJson(cfg);
    }

    std::vector<ModelInfo> DiscoverModels(const Config &cfg)
    {
        g_lastDiscoverError.clear();
        std::vector<ModelInfo> list;
        std::string firstError;

        // (a) `opencode models` — needs the binary installed.
        std::string bin = EffectiveOpencodePath(cfg);
        if (FileExecutable(bin))
        {
            std::string out;
            int rc = RunCapture(ShellQuote(bin) + " models 2>/dev/null", out);
            if (rc == 0)
                ParseOpencodeModelsOutput(out, list);
            else
                firstError = "opencode models exited non-zero; is the binary runnable on this device?";
            // Known 2.x quirk: first `opencode models` after service
            // start can return empty — retry once before giving up.
            if (list.empty())
            {
                out.clear();
                rc = RunCapture(ShellQuote(bin) + " models 2>/dev/null", out);
                if (rc == 0)
                    ParseOpencodeModelsOutput(out, list);
            }
        }
        else
        {
            firstError = "opencode binary not found/executable at: " + bin +
                         " — use Install/Download in the AI Agent tab first.";
        }
        // (b) opencode.json in the working dir (custom providers
        // declared there also surface here, no typing needed).
        Util::FileReader r("opencode.json");
        if (r.exists())
            ParseOpencodeJsonModels(r.read(), list);
        // (c) Each custom provider: GET {baseUrl}/models, surfaced as
        // "<provider>/<model>". Key read in-memory from Java per
        // provider, for this request only.
        for (auto &p : cfg.providers)
        {
            if (p.baseUrl.empty())
                continue;
            std::string key = GetProviderApiKeyFromJava(p.name);
            std::vector<std::string> ids =
                FetchModelsFromEndpoint(p.baseUrl, key, p.type == ProviderType::Anthropic);
            for (auto &id : ids)
                AddModel(list, p.name + "/" + id, p.name);
            if (ids.empty() && !g_lastDiscoverError.empty() && firstError.empty())
                firstError = p.name + ": " + g_lastDiscoverError;
        }
        if (list.empty() && !firstError.empty())
            g_lastDiscoverError = firstError;
        else if (!list.empty())
            g_lastDiscoverError.clear();
        return list;
    }

    std::string LastDiscoverError() { return g_lastDiscoverError; }

    std::vector<std::string> FetchModelsFromEndpoint(const std::string &baseUrl,
                                                     const std::string &apiKey, bool anthropic)
    {
        // (SWEEP-A1, 30 Nov 16:49 WIB): perintah curl versi TAMPIL —
        // key diganti "***" (atau tanpa header bila tidak ada key).
        // Perintah ASLI ber-key (BuildCurlModelsCommand) hanya dipakai
        // untuk dieksekusi via RunCapture, TIDAK PERNAH masuk string
        // error / layar / logcat. g_lastDiscoverError ditampilkan di UI
        // (Main.cpp) dan di-LOGE, jadi apa pun yang masuk ke sini harus
        // bebas key.
        auto redactedCmd = [&]() {
            std::string url = StripTrailingSlash(baseUrl);
            std::string cmd = "curl -s " + ShellQuote(NormalizeModelsBaseUrl(url) + "/models");
            if (!apiKey.empty())
            {
                if (anthropic)
                {
                    cmd += " -H " + ShellQuote("x-api-key: ***");
                    cmd += " -H " + ShellQuote("anthropic-version: 2023-06-01");
                }
                else
                    cmd += " -H " + ShellQuote("Authorization: Bearer ***");
            }
            return cmd;
        };
        g_lastDiscoverError.clear();
        std::vector<std::string> ids;
        // Empty guard SEBELUM normalisasi: NormalizeModelsBaseUrl("")
        // menghasilkan "/v1", jadi cek kosong harus di sini.
        if (StripTrailingSlash(baseUrl).empty())
        {
            g_lastDiscoverError = "baseUrl is empty — set the server URL first.";
            return ids;
        }
        // (AUDIT-OPENCODE P0-2): normalisasi dulu — tanpa /v1, server
        // OpenAI-compatible menjawab 404 di GET /models.
        std::string url = NormalizeModelsBaseUrl(baseUrl);
        // (1) Real HTTP via the Java bridge (gap-audit A1). "" = bridge
        // unavailable (injected mode) or request threw -> fall through
        // to the curl fallback below. "HTTP_<code>: ..." = the server
        // answered with an error — surface it, don't retry via curl.
        {
            // (AUDIT-OPENCODE P1-4): provider tipe Anthropic memakai
            // header x-api-key, bukan Bearer (lihat HttpGet).
            std::string out = HttpGet(url + "/models", apiKey, anthropic);
            if (!out.empty() && out.rfind("HTTP_", 0) != 0)
            {
                std::vector<ModelInfo> tmp;
                ParseOpenAiModelsJson(out, tmp, "");
                for (auto &m : tmp)
                    ids.push_back(m.id);
                return ids;
            }
            if (!out.empty())
            {
                g_lastDiscoverError = "GET /models failed: " + out;
                return ids;
            }
        }
        // (2) Fallback: curl via popen (works when the phone has curl
        // and the lib runs injected, without Activity).
        std::string cmd = BuildCurlModelsCommand(url, apiKey, anthropic);
        std::string out;
        int rc = RunCapture(cmd + " 2>/dev/null", out);
        if (rc != 0 || out.empty())
        {
            // (SWEEP-A1): JANGAN pakai `cmd` (ber-key mentah) di sini —
            // string ini tampil di layar + logcat. Pakai versi redacted.
            g_lastDiscoverError =
                "No HTTP client succeeded for GET /models (curl missing or server unreachable). "
                "Run this on the device/PC instead (ganti *** dengan API key provider itu):\n" +
                redactedCmd();
            return ids;
        }
        std::vector<ModelInfo> tmp;
        ParseOpenAiModelsJson(out, tmp, "");
        for (auto &m : tmp)
            ids.push_back(m.id);
        return ids;
    }

    // (SWEEP-A1): perintah ini MENGANDUNG API key mentah — hanya untuk
    // dieksekusi via RunCapture di FetchModelsFromEndpoint. JANGAN
    // pernah memasukkannya ke g_lastDiscoverError / UI / LOGE.
    std::string BuildCurlModelsCommand(const std::string &baseUrl, const std::string &apiKey,
                                       bool anthropic)
    {
        std::string url = StripTrailingSlash(baseUrl);
        std::string cmd = "curl -s " + ShellQuote(url + "/models");
        if (!apiKey.empty())
        {
            // (AUDIT-OPENCODE P1-4): Anthropic memakai x-api-key +
            // anthropic-version, bukan Bearer.
            if (anthropic)
            {
                cmd += " -H " + ShellQuote("x-api-key: " + apiKey);
                cmd += " -H " + ShellQuote("anthropic-version: 2023-06-01");
            }
            else
                cmd += " -H " + ShellQuote("Authorization: Bearer " + apiKey);
        }
        return cmd;
    }

    std::string BuildPrompt(const std::string &task)
    {
        std::string p;
        p += "You are working inside Libtool 1.0-dev (ImGui + IL2CPP modding tool for Android, C++20, "
             "Unity il2cpp). Working directory holds AGENTS.md — follow it.\n";
        p += "Rules: never break a hook that already works; patches only through the Patcher class "
             "(movBool/movInt32/ret); keep UI text in English; prefer the smallest change that "
             "satisfies the task; verify with a real build/run when possible and say plainly what "
             "you could NOT verify.\n";
        p += "Task:\n" + task + "\n";
        return p;
    }

    std::string RunHeadless(const Config &cfg, const std::string &prompt, const std::string &model)
    {
        std::string bin = EffectiveOpencodePath(cfg);
        if (!FileExecutable(bin))
            return "ERROR: opencode binary not installed at " + bin +
                   " — use Install/Download in the AI Agent tab first.";
        std::string useModel = model.empty() ? cfg.model : model;
        if (useModel.empty())
            return "ERROR: no model selected — run Discover Models first.";
        // Model dari provider custom ("<provider>/<model>"): key provider
        // itu diteruskan sebagai env LIBTOOL_AI_API_KEY (in-memory, tidak
        // pernah ditulis ke file/log). BATASAN YANG DIKETAHUI: key sempat
        // terlihat di process list selama opencode jalan — itu cara kerja
        // array "env" natif 2.x di opencode.json; tidak ada jalur yang
        // lebih aman di perangkat ini.
        std::string providerKey;
        auto slash = useModel.find('/');
        if (slash != std::string::npos)
        {
            const CustomProvider *prov = FindProvider(cfg, useModel.substr(0, slash));
            if (prov)
                providerKey = GetProviderApiKeyFromJava(prov->name);
        }
        // Run in the working directory so AGENTS.md + opencode.json
        // are picked up automatically. Flags per the official
        // OpenCode CLI docs (dev.opencode.ai/v1/docs/cli/, `opencode
        // run`): --model, --dir, --variant (provider-specific
        // reasoning effort), --thinking (show thinking blocks).
        // --variant verified against the docs 30 Nov 2026 (gap-audit
        // A2); NOT yet verified against the 2.4.2 binary on a phone
        // (`opencode run --help`) — variants are provider-specific,
        // an unknown variant fails visibly in the run output.
        // --dir is documented there too; same live-binary caveat.
        std::string dataPath = Il2cpp::getDataPath();
        std::string cmd = "cd " + ShellQuote(dataPath) + " && ";
        if (!providerKey.empty())
            cmd += "LIBTOOL_AI_API_KEY=" + ShellQuote(providerKey) + " ";
        cmd += ShellQuote(bin) + " run";
        cmd += " --model " + ShellQuote(useModel);
        // Thinking -> --variant (Off = omit the flag entirely).
        if (cfg.thinking == "Low")
            cmd += " --variant low";
        else if (cfg.thinking == "Medium")
            cmd += " --variant medium";
        else if (cfg.thinking == "High")
            cmd += " --variant high";
        cmd += " --dir " + ShellQuote(dataPath);
        cmd += " " + ShellQuote(BuildPrompt(prompt)) + " 2>&1";
        // NOTE: cmd contains the provider key when one was used — never log it.
        std::string out;
        int rc = RunCapture(cmd, out);
        if (rc != 0)
            return "ERROR: opencode run exited with code " + std::to_string(rc) + ":\n" + out;
        return out;
    }

    bool IsOpencodeInstalled(const Config &cfg)
    {
        std::string bin = EffectiveOpencodePath(cfg);
        return FileExecutable(bin);
    }

    bool WriteOpencodeJson(const Config &cfg)
    {
        nlohmann::ordered_json j;
        j["$schema"] = "https://opencode.ai/config.json";
        if (!cfg.model.empty())
            j["model"] = cfg.model;
        // (AUDIT-OPENCODE P0-3, 30 Nov 16:34 WIB — DIVERIFIKASI dari
        // dok resmi dev.opencode.ai/docs/providers + skema
        // opencode.ai/config.json): bentuk NATIF 2.x. Skema
        // Config.ProviderEncoded HANYA mengenal canonical / name /
        // env / package / compatibility / settings / headers / body /
        // models (additionalProperties: false) — bentuk lama (npm +
        // options.apiKey "{env:...}") adalah bentuk 1.x; di bawah
        // kunci jamak "providers" bentuk itu TIDAK terdokumentasi dan
        // bisa diabaikan diam-diam oleh 2.4.2 (compat layer V2 hanya
        // menjamin bentuk 1.x utuh, bukan hibrida). Kredensial kini
        // dideklarasikan lewat "env": opencode membaca
        // LIBTOOL_AI_API_KEY dari environment yang RunHeadless pasang
        // saat run. "{env:...}" tidak lagi dipakai di sini (mekanisme
        // itu sendiri tetap didukung opencode — hanya bukan cara natif
        // 2.x untuk provider). Package natif 2.x (dok resmi):
        // "@opencode/ai/providers/openai-compatible" dan
        // "@opencode/ai/providers/anthropic".
        nlohmann::ordered_json providers = nlohmann::ordered_json::object();
        for (auto &p : cfg.providers)
        {
            if (p.name.empty())
                continue;
            nlohmann::ordered_json prov;
            prov["name"] = p.name;
            prov["env"] = nlohmann::ordered_json::array({"LIBTOOL_AI_API_KEY"});
            prov["package"] = p.type == ProviderType::Anthropic ? "@opencode/ai/providers/anthropic"
                                                                 : "@opencode/ai/providers/openai-compatible";
            prov["settings"]["baseURL"] = ProviderBaseUrl(p);
            nlohmann::ordered_json models = nlohmann::ordered_json::object();
            for (auto &m : p.models)
                if (!m.empty())
                    models[m] = nlohmann::ordered_json::object();
            prov["models"] = models;
            providers[p.name] = prov;
        }
        j["providers"] = providers;
        Util::FileWriter w("opencode.json");
        if (!w.exists())
            return false; // file lama dibiarkan apa adanya bila gagal dibuka
        w.write(j.dump(2).c_str());
        return true;
    }

    std::string DefaultAgentsMd()
    {
        return R"MD(# AGENTS.md — Libtool 1.0-dev

Project instructions for any AI coding agent working in this folder
(opencode loads this file automatically from the working directory).

## Project
- Libtool 1.0-dev: ImGui + IL2CPP modding tool for Android (Unity games).
- Language: C++20 (native lib `libTool.so`), Java (Android UI layer).
- Build: Gradle + CMake (NDK 25). Do NOT add Gradle dependencies
  without asking. Do NOT bundle large binaries into the APK.

## Rules
- NEVER break a hook that already works. If a hook is fragile, say so
  instead of "fixing" it silently.
- Patches ONLY through the `Patcher` class (movBool / movInt32 / ret
  + patch()). Never hand-write raw bytes into game memory.
- UI text in English. Keep changes minimal and focused on the task.
- Prefer generated-image / real-asset polish over stacked code-drawn
  shapes for user-visible UI.
- After editing, verify with a real build/run when possible and state
  plainly what you could NOT verify. Never claim a build passed
  without running it.

## Layout
- `app/src/main/jni/Main.cpp` — menu + tabs (Tools/Tracer/Dumper/Settings).
- `app/src/main/jni/Tool/` — ClassesTab (call/patch), Patcher, LuaRunner, AiAgent.
- `app/src/main/jni/Il2cpp/` — IL2CPP runtime wrappers (FindClass/FindMethod/
  RuntimeInvokeConvertArgs, GC::FindObjects).
- `app/src/main/jni/lua/` — vendored Lua 5.4.7 (library only, no lua.c/luac.c).
- `app/src/main/java/imgui/il2cpp/tool/` — MainActivity, OpencodeInstaller, AiAgentConfig.

## Lua (in-app scripting)
- Global table `tool`: log / findClass / getMethods / call / patchReturnTrue /
  restorePatch. Instance methods use the first live object found; if none
  exists, `tool.call` returns nil and logs "no live instance".
)MD";
    }

    bool SaveAgentsMd(const std::string &content)
    {
        Util::FileWriter w("AGENTS.md");
        if (!w.exists())
            return false;
        w.write(content.c_str());
        return true;
    }

    std::string LoadAgentsMd()
    {
        // SAF-picked file first (real app-private path — a content://
        // URI is NOT a filesystem path, so AgentsMdPicker copies the
        // document into getFilesDir() and hands native that real path).
        // In-memory pick first, then the persisted path from config.
        // std::ifstream on the absolute path: Util::FileReader resolves
        // names against getDataPath(), which is wrong for this path.
        std::string picked = g_pickedAgentsMdPath;
        if (picked.empty())
            picked = LoadConfig().agentsMdPath;
        if (!picked.empty())
        {
            std::ifstream in(picked, std::ios::in | std::ios::binary);
            if (in)
            {
                std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (!content.empty())
                    return content;
                LOGE("AiAgent: picked AGENTS.md is empty (%s), falling back", picked.c_str());
            }
            else
            {
                LOGE("AiAgent: picked AGENTS.md unreadable (%s), falling back", picked.c_str());
            }
        }
        Util::FileReader r("AGENTS.md");
        if (!r.exists())
            return DefaultAgentsMd();
        std::string content = r.read();
        return content.empty() ? DefaultAgentsMd() : content;
    }
} // namespace AiAgent
