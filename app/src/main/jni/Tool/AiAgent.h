// AiAgent — drive an AI coding agent (opencode by default) from Libtool.
//
// Providers:
//   Opencode     — the `opencode` CLI binary, installed on-demand on the
//                  phone by OpencodeInstaller.java (NOT bundled in the APK:
//                  the arm64 tarball is ~257 MiB unpacked). Run headless:
//                  `opencode run --model <provider/model> <prompt>`.
//   CustomOpenAI — any OpenAI-compatible /chat/completions endpoint
//                  (OpenAI, OpenRouter, LiteLLM, ...). Base URL + model
//                  are typed once, models are discovered from
//                  GET {baseUrl}/models — never typed by hand.
//   LocalServer  — a local OpenAI-compatible server on the phone/LAN
//                  (Ollama, llama.cpp server, LM Studio, ...), or a local
//                  AI binary picked from storage (see AiAgentConfig.java).
//
// SECURITY: the API key is NEVER stored in any JSON/config file and
// never logged. It lives only in app-private SharedPreferences on the
// Java side (AiAgentConfig) and is passed in-memory to the overloads
// that take an apiKey parameter. Config files hold kind/baseUrl/model/
// paths only.
//
// HONEST LIMITS (see .cpp + notes-c.txt):
//   * This native lib has NO HTTP client. For CustomOpenAI/LocalServer,
//     DiscoverModels() tries the `curl` binary via popen() if the phone
//     has one; otherwise it returns an empty list + a ready-to-run curl
//     command (BuildCurlModelsCommand / BuildCurlChatCommand). RunHeadless()
//     for those kinds returns that curl command as its result string —
//     it does NOT pretend an in-process HTTP call succeeded.
//   * `opencode models` output format is parsed defensively (tokens
//     shaped like provider/model); opencode 2.0.26 is known to return an
//     empty list on the first call after service start — retry once.
//   * Exact `opencode run` flags for 2.4.2 were NOT verified against a
//     live 2.4.2 binary in this VM (no arm64 opencode here); the flags
//     used are the documented ones (--model, --dir). Re-check with
//     `opencode run --help` on the phone after install.
#pragma once

#include <string>
#include <vector>

namespace AiAgent
{
    enum class ProviderKind
    {
        Opencode = 0,
        CustomOpenAI = 1,
        LocalServer = 2
    };

    struct ModelInfo
    {
        std::string id;       // e.g. "anthropic/claude-sonnet-5-5" or "llama3.1:8b"
        std::string provider; // provider part before '/', or the kind name
        std::string label;    // display label (defaults to id)
    };

    struct Config
    {
        ProviderKind kind = ProviderKind::Opencode;
        std::string baseUrl;         // CustomOpenAI / LocalServer, e.g. http://127.0.0.1:11434/v1
        std::string model;           // selected model id (set by DiscoverModels, not typed)
        std::string opencodePath;    // full path to the `opencode` binary (set by installer)
        std::string localBinaryPath; // local AI binary picked from storage (optional)
    };

    // Config persistence: <persistentDataPath>/ai_agent.json (NO apiKey inside).
    Config LoadConfig();
    void SaveConfig(const Config &cfg);
    std::string ConfigPath();

    // Model discovery WITHOUT typing ids by hand.
    // Opencode: `<bin> models` + opencode.json providers->models keys.
    // Custom/Local: GET {baseUrl}/models (via curl if present on device).
    // The apiKey overload passes the key in-memory only; it is never saved.
    std::vector<ModelInfo> DiscoverModels(const Config &cfg);
    std::vector<ModelInfo> DiscoverModels(const Config &cfg, const std::string &apiKey);
    std::string LastDiscoverError();

    // Prompt for Libtool work: project context + task + standing rules.
    std::string BuildPrompt(const std::string &task);

    // Headless run. Opencode: real popen() run in getDataPath() (AGENTS.md
    // is auto-loaded from the working directory). Custom/Local: returns a
    // ready-to-run curl command string (see header note) — NOT a fake result.
    std::string RunHeadless(const Config &cfg, const std::string &prompt, const std::string &model);
    std::string RunHeadless(const Config &cfg, const std::string &prompt, const std::string &model,
                            const std::string &apiKey);

    // Helpers for the UI layer.
    bool IsOpencodeInstalled(const Config &cfg);
    std::string DefaultOpencodePath(); // guess: <dataPath>/opencode/opencode
    std::string BuildCurlModelsCommand(const Config &cfg, const std::string &apiKey);
    std::string BuildCurlChatCommand(const Config &cfg, const std::string &prompt, const std::string &model,
                                     const std::string &apiKey);

    // opencode.json for the project dir (custom/local provider entry, so
    // opencode itself can use the same provider). Written WITHOUT apiKey:
    // the key is referenced as {env:LIBTOOL_AI_API_KEY} — set it in the
    // environment before launching opencode, or use /connect in the TUI.
    bool WriteOpencodeJson(const Config &cfg);
    std::string OpencodeJsonPath();

    // AGENTS.md in the working directory (opencode auto-loads it).
    std::string AgentsMdPath();
    std::string DefaultAgentsMd();
    bool SaveAgentsMd(const std::string &content);
    std::string LoadAgentsMd();
} // namespace AiAgent
