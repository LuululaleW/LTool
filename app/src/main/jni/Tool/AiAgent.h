// AiAgent — drive an AI coding agent (opencode) from Libtool, with
// user-added custom providers (koreksi user 30 Nov 12:02 WIB).
//
// Model: opencode ONLY as the execution engine. Custom providers are
// NOT a separate chat path — they are entries in opencode.json so
// `opencode run --model <provider>/<model>` can use them. The user
// adds a provider (Name + Type + Base URL + API key + Models) in the
// AI tab; Libtool writes it into opencode.json and passes its key to
// opencode as the LIBTOOL_AI_API_KEY env var at run time.
//
// There is NO local-AI / direct-chat mode any more (the 11:58 WIB
// "Custom (URL langsung)" direct HTTP chat + local-binary picker were
// removed by the 12:02 WIB correction). No ProviderKind, no Base URL
// + key + Model singletons in the config, no /chat/completions POST
// from native code.
//
// SECURITY: API keys are NEVER stored in any JSON/config file and
// never logged. Each provider's key lives only in app-private
// SharedPreferences on the Java side (AiAgentConfig, key
// "provider_key_<name>") and is passed in-memory to opencode via the
// environment for a single run. Config files hold provider names /
// types / base URLs / model ids only.
//
// HONEST LIMITS (see .cpp):
//   * FetchModelsFromEndpoint() GETs {baseUrl}/models for BOTH types.
//     Base URL dinormalisasi (tambah /v1 bila belum ada, kecuali
//     api.anthropic.com) — AUDIT-OPENCODE P0-2. Untuk tipe Anthropic
//     fetch mengirim header x-api-key + anthropic-version, bukan
//     Bearer (P1-4) — TAPI belum terverifikasi terhadap endpoint
//     Anthropic live di VM ini; ketik model id manual selalu bisa,
//     dan opencode sendiri bicara ke Anthropic secara native.
//   * The provider key is passed to opencode as an env var, so it is
//     briefly visible in the process list (ps) while opencode runs.
//     That is how opencode's native 2.x "env" array works (the
//     provider block declares "env": ["LIBTOOL_AI_API_KEY"] and
//     opencode reads it from the process environment); there is no
//     safer channel on-device. (AUDIT-OPENCODE P0-3: bentuk 1.x
//     "options.apiKey": "{env:...}" SUDAH TIDAK dipakai lagi.)
//   * `opencode models` output format is parsed defensively (tokens
//     shaped like provider/model); opencode 2.0.26 is known to return an
//     empty list on the first call after service start — retry once.
//   * Exact `opencode run` flags for 2.4.2 were NOT verified against a
//     live 2.4.2 binary in this VM (no arm64 opencode here); the flags
//     used are the documented ones (--model, --dir, --variant).
//     Re-check with `opencode run --help` on the phone after install.
#pragma once

#include <string>
#include <vector>

namespace AiAgent
{
    // Type of a user-added custom provider (screenshot "Add a custom
    // provider" di OpenCode, user 30 Nov 12:02 WIB).
    enum class ProviderType
    {
        OpenAiCompatible = 0,
        Anthropic = 1
    };

    // Display label for a ProviderType ("OpenAI-compatible" / "Anthropic").
    const char *ProviderTypeLabel(ProviderType type);

    // One user-added custom provider. The API key is NOT here — it
    // lives in Java SharedPreferences per provider (see AiAgentConfig).
    struct CustomProvider
    {
        std::string name;                 // unique, e.g. "HideAi"
        ProviderType type = ProviderType::OpenAiCompatible;
        std::string baseUrl;              // e.g. https://api.hideai.example
        std::vector<std::string> models;  // model ids, e.g. "llama3.1"
    };

    struct ModelInfo
    {
        std::string id;       // e.g. "anthropic/claude-sonnet-5-5" or "HideAi/llama3.1"
        std::string provider; // provider part before '/', or the kind name
        std::string label;    // display label (defaults to id)
    };

    struct Config
    {
        std::vector<CustomProvider> providers; // added via "Add a custom provider"
        std::string model;           // selected model id, e.g. "HideAi/llama3.1"
                                     // (set by DiscoverModels / picker, not typed only)
        std::string opencodePath;    // full path to the `opencode` binary (set by installer)
        // Thinking / reasoning effort (REDESIGN §9.2): "Off" | "Low" |
        // "Medium" | "High", default "Medium". Persisted in ai_agent.json
        // and forwarded to `opencode run` via --variant (Off = no flag).
        std::string thinking = "Medium";
        // AGENTS.md picked from phone storage via SAF (AgentsMdPicker.java).
        // Real (app-private) path the file was copied to; empty = not
        // picked yet, use the default <dataPath>/AGENTS.md.
        std::string agentsMdPath;
        // Display path of the picked file, e.g.
        // "/storage/emulated/0/Download/AGENTS.md" (for the UI only;
        // native code never opens this — SAF content URIs are not
        // filesystem paths, see AgentsMdPicker.java).
        std::string agentsMdDisplayPath;
    };

    // "Off" | "Low" | "Medium" | "High" (anything else is invalid).
    bool IsValidThinking(const std::string &thinking);

    // Find a provider by exact name in cfg.providers, or nullptr.
    const CustomProvider *FindProvider(const Config &cfg, const std::string &name);

    // Config persistence: <persistentDataPath>/ai_agent.json (NO apiKey inside).
    // Legacy fields are ignored on load: "kind" (incl. old value 2 =
    // LocalServer) and the old top-level "baseUrl" / "localBinaryPath".
    Config LoadConfig();
    void SaveConfig(const Config &cfg);
    std::string ConfigPath();

    // Model discovery WITHOUT typing ids by hand.
    //   * `opencode models` + opencode.json providers->models keys
    //     (built-in providers + the custom providers written there).
    //   * Each cfg.providers entry: GET {baseUrl}/models via the Java
    //     HTTP bridge (curl fallback when injected), ids surfaced as
    //     "<provider>/<model>". The provider's key is read in-memory
    //     from Java for that request only; it is never saved.
    // Typing a model id by hand is also supported in the UI — discovery
    // is a convenience, not a gate.
    std::vector<ModelInfo> DiscoverModels(const Config &cfg);
    std::string LastDiscoverError();

    // Fetch model ids from one endpoint (used by the "Add a custom
    // provider" dialog, "Fetch from endpoint"). Tries the Java HTTP
    // bridge first (GET {baseUrl}/models), falls back to curl via
    // popen() when injected. Returns an empty list on failure — check
    // LastDiscoverError(). baseUrl dinormalisasi dulu: /v1 ditambah
    // bila belum ada (kecuali api.anthropic.com) — AUDIT-OPENCODE
    // P0-2. anthropic=true mengirim header x-api-key +
    // anthropic-version, bukan Bearer (P1-4); response format
    // {"data":[{"id":...}]} sama untuk keduanya. The apiKey is
    // passed in-memory only. Belum terverifikasi terhadap endpoint
    // Anthropic live — ketik model id manual selalu bisa.
    std::vector<std::string> FetchModelsFromEndpoint(const std::string &baseUrl,
                                                     const std::string &apiKey,
                                                     bool anthropic = false);

    // Prompt for Libtool work: project context + task + standing rules.
    std::string BuildPrompt(const std::string &task);

    // Headless run — opencode ONLY: real popen() run in getDataPath()
    // (AGENTS.md is auto-loaded from the working directory).
    // `opencode run --model <model> --variant <thinking> --dir <dataPath>`.
    // When the selected model belongs to a custom provider
    // ("<provider>/<model>"), that provider's key is read in-memory
    // from Java and passed as env LIBTOOL_AI_API_KEY='<key>' on the
    // opencode command line (shell-quoted; never written to a file or
    // log). KNOWN LIMIT: the key is briefly visible in the process
    // list while opencode runs — that is how opencode's native 2.x
    // "env" array works; there is no safer on-device channel.
    std::string RunHeadless(const Config &cfg, const std::string &prompt, const std::string &model);

    // Helpers for the UI layer.
    bool IsOpencodeInstalled(const Config &cfg);
    std::string DefaultOpencodePath(); // guess: <dataPath>/opencode/opencode
    // Ready-to-run curl for GET {baseUrl}/models (shown when no HTTP
    // client succeeded, e.g. injected mode without curl). apiKey is
    // inserted by the caller in-memory only, never stored.
    // anthropic=true memakai header x-api-key (P1-4).
    std::string BuildCurlModelsCommand(const std::string &baseUrl, const std::string &apiKey,
                                       bool anthropic = false);

    // opencode.json for the project dir: ALL cfg.providers written in
    // the NATIVE 2.x "providers" form (dok resmi + skema
    // opencode.ai/config.json; AUDIT-OPENCODE P0-3). Each provider:
    // { "name", "env": ["LIBTOOL_AI_API_KEY"], "package":
    // "@opencode/ai/providers/anthropic" (Anthropic) atau
    // "@opencode/ai/providers/openai-compatible" (OpenAI-compatible),
    // "settings": { "baseURL": ProviderBaseUrl(p) — /v1 ditambah
    // hanya untuk OpenAI-compatible, tidak untuk Anthropic },
    // "models": { "<id>": {} } }. NO real key is ever written — only
    // the "env" declaration; RunHeadless passes the key in the
    // process environment. With no providers, a minimal valid
    // opencode.json ($schema + model when set) is written instead.
    // Called from SaveConfig (perbaikan B3, dipulihkan 30 Nov 12:xx
    // WIB). Returns false when the file could not be opened for
    // writing — the previous file is left untouched in that case.
    bool WriteOpencodeJson(const Config &cfg);
    std::string OpencodeJsonPath();

    // AGENTS.md in the working directory (opencode auto-loads it).
    // Effective path: the SAF-picked file (SetAgentsMdPath) when one is
    // set, otherwise the default <dataPath>/AGENTS.md.
    std::string AgentsMdPath();
    // Path shown in the UI for the picked file (the original storage
    // path, e.g. /storage/emulated/0/Download/AGENTS.md); falls back
    // to AgentsMdPath() when nothing was picked.
    std::string AgentsMdDisplayPath();

    // Per-provider API-key bridge to Java SharedPreferences
    // ("libtool_ai" prefs, key "provider_key_<name>").
    // IMPLEMENTED IN Main.cpp (same pattern as
    // Demo::InstallOpencodeViaJava): native code has no JNIEnv here,
    // the bridge calls AiAgentConfig.setProviderApiKeyFromNative /
    // getProviderApiKeyFromNative / hasProviderApiKeyFromNative /
    // clearProviderApiKeyFromNative via the registered Activity
    // (WithMainActivity pattern). No-ops returning ""/false when the
    // lib runs injected into a game (no Activity registered).
    // SECURITY: the key is NEVER written to ai_agent.json, NEVER
    // logged, and GetProviderApiKeyFromJava() returns it only
    // in-memory for a single Discover/Run request. UI password fields
    // are NEVER pre-filled with the real key.
    void SaveProviderApiKeyToJava(const std::string &providerName, const std::string &apiKey);
    bool HasProviderApiKeyInJava(const std::string &providerName);
    std::string GetProviderApiKeyFromJava(const std::string &providerName);
    // Removes the stored key (called when the provider is deleted).
    void DeleteProviderApiKeyInJava(const std::string &providerName);

    // Opencode binary path from Java SharedPreferences (AiAgentConfig),
    // IMPLEMENTED IN Main.cpp (WithAiAgentConfig pattern). "" when
    // injected (no Activity) or nothing installed yet. Read live by
    // EffectiveOpencodePath() so a successful install is visible to
    // native code immediately (gap-audit B2, 30 Nov 11:53 WIB).
    std::string GetOpencodePathFromJava();

    // Native HTTP client via the Java bridge (gap-audit A1, 30 Nov
    // 11:53 WIB): real GET through HttpURLConnection, IMPLEMENTED IN
    // Main.cpp. Returns the response body on HTTP 2xx; a string
    // starting "HTTP_<code>: " on other statuses; "" when the bridge
    // is unavailable (injected mode) or the request threw — callers
    // fall back to the curl command in that case. anthropic=true
    // mengirim x-api-key + anthropic-version, bukan Bearer (P1-4).
    std::string HttpGet(const std::string &url, const std::string &apiKey, bool anthropic = false);

    std::string DefaultAgentsMd();
    // Kept for compatibility (writes <dataPath>/AGENTS.md). The AI tab
    // no longer has an AGENTS.md text editor (REDESIGN §9.2): the file
    // is picked from storage instead, so nothing in the UI calls this
    // anymore. Kept because opencode reads AGENTS.md from the working
    // directory, and a future "copy picked file here" step would use it.
    bool SaveAgentsMd(const std::string &content);
    // Reads the SAF-picked file when one is set (SetAgentsMdPath),
    // otherwise the default file, otherwise DefaultAgentsMd().
    std::string LoadAgentsMd();
    // Called from JNI (AgentsMdPicker.setAgentsMdPath): remembers the
    // picked file (real app-private path + original display path) and
    // persists both into ai_agent.json. Empty realPath clears the pick.
    // Also kept in-memory, so LoadAgentsMd() works even if the file
    // write fails (e.g. getDataPath unavailable in demo mode).
    void SetAgentsMdPath(const std::string &realPath, const std::string &displayPath);
    // Display path of the picked file from MEMORY ONLY — no file I/O,
    // safe to call from DemoMode. "" when nothing was picked yet.
    std::string PickedAgentsMdDisplayPath();
    // Launch the SAF picker via the MainActivity bridge (implemented
    // in Main.cpp, WithMainActivity pattern). false when injected
    // (no Activity registered). The result comes back through
    // AgentsMdPicker.setAgentsMdPath (JNI) -> SetAgentsMdPath().
    bool PickAgentsMdViaJava();
} // namespace AiAgent
