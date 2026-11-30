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
    } // namespace

    std::string ConfigPath() { return Il2cpp::getDataPath() + "/ai_agent.json"; }
    std::string OpencodeJsonPath() { return Il2cpp::getDataPath() + "/opencode.json"; }
    std::string AgentsMdPath() { return Il2cpp::getDataPath() + "/AGENTS.md"; }
    std::string DefaultOpencodePath() { return Il2cpp::getDataPath() + "/opencode/opencode"; }

    Config LoadConfig()
    {
        Config cfg;
        Util::FileReader r("ai_agent.json");
        if (!r.exists())
            return cfg;
        try
        {
            auto j = nlohmann::json::parse(r.read());
            if (j.contains("kind") && j["kind"].is_number_integer())
                cfg.kind = static_cast<ProviderKind>(j["kind"].get<int>());
            if (j.contains("baseUrl") && j["baseUrl"].is_string())
                cfg.baseUrl = j["baseUrl"].get<std::string>();
            if (j.contains("model") && j["model"].is_string())
                cfg.model = j["model"].get<std::string>();
            if (j.contains("opencodePath") && j["opencodePath"].is_string())
                cfg.opencodePath = j["opencodePath"].get<std::string>();
            if (j.contains("localBinaryPath") && j["localBinaryPath"].is_string())
                cfg.localBinaryPath = j["localBinaryPath"].get<std::string>();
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
        j["kind"] = static_cast<int>(cfg.kind);
        j["baseUrl"] = cfg.baseUrl;
        j["model"] = cfg.model;
        j["opencodePath"] = cfg.opencodePath;
        j["localBinaryPath"] = cfg.localBinaryPath;
        // NOTE: no "apiKey" key — see AiAgent.h security note.
        Util::FileWriter w("ai_agent.json");
        if (w.exists())
            w.write(j.dump(2).c_str());
    }

    std::vector<ModelInfo> DiscoverModels(const Config &cfg) { return DiscoverModels(cfg, std::string()); }

    std::vector<ModelInfo> DiscoverModels(const Config &cfg, const std::string &apiKey)
    {
        g_lastDiscoverError.clear();
        std::vector<ModelInfo> list;

        if (cfg.kind == ProviderKind::Opencode)
        {
            // (a) `opencode models` — needs the binary installed.
            std::string bin = cfg.opencodePath.empty() ? DefaultOpencodePath() : cfg.opencodePath;
            if (FileExecutable(bin))
            {
                std::string out;
                int rc = RunCapture(ShellQuote(bin) + " models 2>/dev/null", out);
                if (rc == 0)
                    ParseOpencodeModelsOutput(out, list);
                else
                    g_lastDiscoverError = "opencode models exited non-zero; is the binary runnable on this device?";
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
                g_lastDiscoverError = "opencode binary not found/executable at: " + bin +
                                      " — use Install/Download in the AI Agent tab first.";
            }
            // (b) opencode.json in the working dir (custom providers
            // declared there also surface here, no typing needed).
            Util::FileReader r("opencode.json");
            if (r.exists())
                ParseOpencodeJsonModels(r.read(), list);
            return list;
        }

        // CustomOpenAI / LocalServer: GET {baseUrl}/models.
        if (cfg.baseUrl.empty())
        {
            g_lastDiscoverError = "baseUrl is empty — set the server URL first.";
            return list;
        }
        std::string cmd = BuildCurlModelsCommand(cfg, apiKey);
        std::string out;
        int rc = RunCapture(cmd + " 2>/dev/null", out);
        if (rc != 0 || out.empty())
        {
            g_lastDiscoverError =
                "No HTTP client succeeded for GET /models (curl missing or server unreachable). "
                "Run this on the device/PC instead:\n" +
                cmd;
            return list;
        }
        ParseOpenAiModelsJson(out, list,
                              cfg.kind == ProviderKind::LocalServer ? "local" : "custom");
        return list;
    }

    std::string LastDiscoverError() { return g_lastDiscoverError; }

    std::string BuildCurlModelsCommand(const Config &cfg, const std::string &apiKey)
    {
        std::string url = cfg.baseUrl;
        while (!url.empty() && url.back() == '/')
            url.pop_back();
        std::string cmd = "curl -s " + ShellQuote(url + "/models");
        if (!apiKey.empty())
            cmd += " -H " + ShellQuote("Authorization: Bearer " + apiKey);
        return cmd;
    }

    std::string BuildCurlChatCommand(const Config &cfg, const std::string &prompt, const std::string &model,
                                     const std::string &apiKey)
    {
        std::string url = cfg.baseUrl;
        while (!url.empty() && url.back() == '/')
            url.pop_back();
        nlohmann::ordered_json body;
        body["model"] = model;
        body["messages"] = nlohmann::json::array({{{"role", "user"}, {"content", prompt}}});
        body["stream"] = false;
        std::string cmd = "curl -s -X POST " + ShellQuote(url + "/chat/completions") +
                          " -H 'Content-Type: application/json'";
        if (!apiKey.empty())
            cmd += " -H " + ShellQuote("Authorization: Bearer " + apiKey);
        cmd += " -d " + ShellQuote(body.dump());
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
        return RunHeadless(cfg, prompt, model, std::string());
    }

    std::string RunHeadless(const Config &cfg, const std::string &prompt, const std::string &model,
                            const std::string &apiKey)
    {
        if (cfg.kind == ProviderKind::Opencode)
        {
            std::string bin = cfg.opencodePath.empty() ? DefaultOpencodePath() : cfg.opencodePath;
            if (!FileExecutable(bin))
                return "ERROR: opencode binary not installed at " + bin +
                       " — use Install/Download in the AI Agent tab first.";
            std::string useModel = model.empty() ? cfg.model : model;
            // Run in the working directory so AGENTS.md + opencode.json
            // are picked up automatically. Flags per opencode docs:
            // `opencode run --model <provider/model> "<prompt>"`.
            // NOTE: --model/--dir flag set for 2.4.2 is NOT verified
            // against a live 2.4.2 binary (see notes-c.txt); if the run
            // fails, check `opencode run --help` on the phone.
            std::string dataPath = Il2cpp::getDataPath();
            std::string cmd = "cd " + ShellQuote(dataPath) + " && " + ShellQuote(bin) + " run";
            if (!useModel.empty())
                cmd += " --model " + ShellQuote(useModel);
            cmd += " --dir " + ShellQuote(dataPath);
            cmd += " " + ShellQuote(BuildPrompt(prompt)) + " 2>&1";
            std::string out;
            int rc = RunCapture(cmd, out);
            if (rc != 0)
                return "ERROR: opencode run exited with code " + std::to_string(rc) + ":\n" + out;
            return out;
        }

        // CustomOpenAI / LocalServer: NO in-process HTTP client exists in
        // this native lib, so do NOT fake a chat call. Return the exact
        // curl command the user (or a future JNI bridge) can execute.
        // If a local AI binary was picked from storage and it IS a server
        // (llama.cpp/Ollama-style), point baseUrl at it and use this path.
        if (cfg.baseUrl.empty())
            return "ERROR: baseUrl is empty — set the server URL first (LocalServer: e.g. "
                   "http://127.0.0.1:11434/v1 for Ollama, or the URL of your local binary's server).";
        std::string useModel = model.empty() ? cfg.model : model;
        if (useModel.empty())
            return "ERROR: no model selected — run Discover Models first.";
        return "NOT_RUN_IN_NATIVE_CODE — no HTTP client is linked into libTool.so.\n"
               "Run this command (API key is inserted by the Java layer, never stored here):\n" +
               BuildCurlChatCommand(cfg, BuildPrompt(prompt), useModel, apiKey);
    }

    bool IsOpencodeInstalled(const Config &cfg)
    {
        std::string bin = cfg.opencodePath.empty() ? DefaultOpencodePath() : cfg.opencodePath;
        return FileExecutable(bin);
    }

    bool WriteOpencodeJson(const Config &cfg)
    {
        nlohmann::ordered_json j;
        j["$schema"] = "https://opencode.ai/config.json";
        if (!cfg.model.empty())
            j["model"] = cfg.model;
        if (cfg.kind != ProviderKind::Opencode)
        {
            // 2.x plural form. package = the openai-compatible provider.
            // apiKey is referenced as an env var, NOT written literally.
            std::string provName = cfg.kind == ProviderKind::LocalServer ? "local" : "custom";
            nlohmann::ordered_json prov;
            prov["package"] = "@opencode/ai/providers/openai-compatible";
            prov["options"]["baseURL"] = cfg.baseUrl;
            prov["options"]["apiKey"] = "{env:LIBTOOL_AI_API_KEY}";
            if (!cfg.model.empty())
            {
                std::string modelId = cfg.model;
                auto slash = modelId.find('/');
                if (slash != std::string::npos)
                    modelId = modelId.substr(slash + 1);
                prov["models"][modelId] = nlohmann::ordered_json::object();
            }
            j["providers"][provName] = prov;
        }
        Util::FileWriter w("opencode.json");
        if (!w.exists())
            return false;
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
        Util::FileReader r("AGENTS.md");
        if (!r.exists())
            return DefaultAgentsMd();
        std::string content = r.read();
        return content.empty() ? DefaultAgentsMd() : content;
    }
} // namespace AiAgent
