#pragma once
#include "json/json.hpp"
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Core
{
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
enum class Provider
{
    OpenAI,
    Anthropic,
    Gemini,
    Responses
};
struct Config
{
    Provider provider = Provider::OpenAI;
    std::string endpoint = "https://api.openai.com/v1";
    std::string model;
    std::string key;
    std::string accountId;
    std::string credentialEndpoint;
    std::string promptOverride;
    std::string contextSummary;
    std::string reportEndpoint;
    std::string oauthClientId;
    std::string oauthScope;
    std::string oauthDeviceUrl = "https://github.com/login/device/code";
    std::string oauthTokenUrl = "https://github.com/login/oauth/access_token";
    int accountMode = 0;
    int profile = 0;
    int retries = 2;
    bool summarize = true;
    bool replacePrompt = false;
    bool tools = true;
    bool readOnly = true;
    bool manualActions = false; // Local UI and authenticated PC actions; never provider tool arguments.
    bool legacyTokens = false;
    bool mcpEnabled = false;
    int mcpPort = 8765;
    std::string mcpToken = "12345678";
    bool remoteMcpEnabled = false;
    std::string remoteMcpRoomId;
    std::string remoteMcpPassword;
    std::string remoteMcpNickname = "LibTool-MCP";
    int remoteMcpHours = 6;
    bool expertTools = true;
    int thinkingLevel = 0; // 0=off, 1=low, 2=medium, 3=high
    double temperature = -1.0;
    bool graphCustom = false;
    Provider graphProvider = Provider::OpenAI;
    std::string graphEndpoint = "https://api.openai.com/v1";
    std::string graphModel;
    std::string graphKey;
    int graphThinking = 1;
    std::vector<std::pair<std::string, std::string>> customHeaders;
    int rounds = 8;
    int timeout = 120;
    int outputTokens = 4096;
};
struct Request
{
    std::string url;
    Json body;
    std::string method = "POST";
    std::string payload;
    bool acceptErrors = false;
    std::vector<std::pair<std::string, std::string>> headers;
};
struct HttpInfo
{
    int status = 0;
    int retryAfter = 0;
};
struct Reply
{
    std::string text;
    std::string thinking;
    Json calls = Json::array();
    Json native = Json::array();
    Json usage = Json::object();
    bool complete = false;
};
struct State
{
    std::mutex mutex;
    Config config;
    Json history = Json::array();
    Json sessions = Json::array();
    Json menu = Json::object();
    Json report = Json::object();
    Json login = Json::object();
    Json modelChoices = Json::array();
    std::string modelScope, modelStatus;
    uint64_t settingsRevision = 0;
    uint64_t menuRevision = 0;
    std::vector<std::string> log;
    std::string live;
    std::string status = "Enter provider, model and API key, then Send.";
    std::string storage;
    Json usage = Json::object();
    struct Stats
    {
        uint64_t inputTokens = 0;
        uint64_t outputTokens = 0;
        uint64_t reasoningTokens = 0;
        uint64_t cachedTokens = 0;
        uint64_t compacts = 0;
    } stats;
    std::string crashBanner;
    std::atomic<bool> busy{false}, cancel{false};
    std::atomic<bool> ready{false};
    std::atomic<bool> mutationsAllowed{false};
    std::thread worker;
};
State &Shared();
Json Parse(const std::string &text);
void Start(const std::string &prompt);
void RunControl(Json control, Json value);
void Save();
void Load();
bool ValidHistory(const Json &history);
void Log(const std::string &text);
std::string PrivateDirectory();
bool CopyAndroidClipboard(const std::string &text);
Request MakeRequest(const Config &, const Json &history, const Json &tools);
Request ResponsesRequest(const Config &, const Json &, const Json &);
std::string Prompt(const Config &);
bool Http(const Request &, const Config &, std::atomic<bool> &cancel,
          const std::function<void(const char *, size_t)> &chunk, std::string &error,
          HttpInfo *info = nullptr);
Reply Complete(const Config &, const Json &, bool tools, std::atomic<bool> &, bool streamingUi = true);
void StartLogin();
void PrepareAccount(Config &, std::atomic<bool> &, bool forceRefresh = false);
void DisconnectAccount();
void DrawAccountSettings(Config &, bool);
void DrawAdvancedSettings(Config &, bool);
void DrawMessage(const std::string &);
void DrawReportWindow();
Json ValidateReport(const Json &);
void PublishReport(const Json &);
void RecordDiagnostic(const std::string &, const std::string &, bool);
void UploadDiagnostics();
class Decoder
{
  public:
    explicit Decoder(Provider provider) : provider(provider) {}
    void Feed(const char *, size_t);
    Reply Finish();
    std::string Text() const
    {
        return reply.text;
    }

  private:
    Provider provider;
    Reply reply;
    std::string line, event, raw;
    bool sawEvent = false;
    Json calls = Json::object();
    Json blocks = Json::object();
    void Event(const Json &);
    void ResponseEvent(const Json &);
    void Dispatch();
};
Json ToolSchemas(bool readOnly, bool expert = true);
Json Execute(const std::string &, const Json &, const Config &, std::atomic<bool> &);
bool Mutating(const std::string &);
void InitializeRuntime();
Json OnMain(const std::function<Json()> &work, std::atomic<bool> &cancel);
Json Lua(const std::string &, bool probe, const Config &, std::atomic<bool> &);
std::string SystemPrompt();
void CompactNow();
void RenameSession(size_t index, const std::string &title);
} // namespace Core

namespace Core { bool OpenDeviceLoginBrowser(); }

namespace Core { bool AccountVault(const char *operation, std::string &payload); void RestoreAccount(); }

namespace Core { void SaveApiCredentials(const Config &config); }

namespace Core { std::string ModelScope(const Config &); void FetchModels(); void DrawModelPicker(Config &, bool); }

namespace Core::MCP
{
struct Status
{
    bool running = false;
    int port = 8765;
    uint64_t requests = 0;
    uint64_t toolCalls = 0;
    std::string endpoint;
    std::vector<std::string> endpoints;
    std::string token;
    std::string lastError;
    std::string lastMethod;
};
void Start(int port, const std::string &token);
void Stop();
void SyncConfig(const Config &config);
Status GetStatus();
std::string GenerateToken();
Json HandleRpc(const Json &request);
} // namespace Core::MCP

namespace Core::RemoteMcp
{
struct Status
{
    bool running = false;
    bool connected = false;
    std::string roomId;
    std::string password;
    std::string fingerprint;
    std::string expiresAt;
    std::string inviteUrl;
    std::string lastError;
    std::string lastActivity;
    uint64_t requests = 0;
    uint64_t toolCalls = 0;
};
bool CreateRoom(int durationHours, const std::string &customPassword, const std::string &nickname,
                std::string &outRoomId, std::string &outPassword, std::string &outError);
void Start(const std::string &roomId, const std::string &password, const std::string &nickname);
void Stop();
void SyncConfig(const Config &config);
Status GetStatus();
std::string GeneratePassword();
} // namespace Core::RemoteMcp
