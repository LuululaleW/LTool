#include <jni.h>     // for JNI_ERR, JNIEnv, jclass, JNINativeM...
#include <pthread.h> // for pthread_create
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <unistd.h>              // for sleep
#include "Il2cpp/Il2cpp.h"       // for EnsureAttached, Init
#include "Il2cpp/il2cpp-class.h" // for Il2CppImage, Il2CppObject
#include "Includes/Logger.h"     // for LOGD, LOGI
#include "Includes/Utils.h"      // for isGameLibLoaded, isLibraryLoaded
#include "Includes/obfuscate.h"  // for make_obfuscator, OBFUSCATE
#include "Menu/ImGui.h"
#include "Menu/Theme.h"
#include "Tool/AiAgent.h"
#include "Tool/DemoMode.h"
#include "Tool/Esp.h"
#include "Tool/Keyboard.h"
#include "Tool/LuaRunner.h"
#include "Tool/ModMenuGenerator.h"
#include "Tool/Tool.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "sstream"
#include "jni.h"
#include "Tool/Unity.h"

void logcatJson(nlohmann::ordered_json &json)
{
    auto str = json.dump(4, '#');
    std::istringstream iss(str);
    std::string line;
    while (std::getline(iss, line))
    {
        usleep(100);
        LOGD("%s", line.c_str());
    }
}

template <typename T>
void ConfigSet(const char *key, T value);

// Target lib here
#define targetLibName OBFUSCATE("libil2cpp.so")

Il2CppImage *g_Image = nullptr;
std::vector<MethodInfo *> g_Methods;
extern std::unordered_map<void *, HookerData> hookerMap;
extern int maxLine;

extern ImVec2 initialScreenSize;

// config
bool collapsed = false;
bool fullScreen = false;
bool resetWindow = false;
int selectedScale = 3;
int selectedTheme = 0; // Theme::Preset index, persisted as "themePreset"
bool doChangeTheme = false;
bool showRestartHint = false;
extern bool useJava; // defined below; set by JNI_OnLoad before on_init runs
RenderMode g_renderMode = RenderMode::EGL_HOOK;

// ---- JNI bridge to MainActivity (render mode + overlay restart) ----
// MainActivity registers its Activity via
// NativeMethods.setActivityContext(this) (see NativeMethods.java).
// g_javaVm is stored in JNI_OnLoad; g_activityRef is a global ref.
// Every helper below is a no-op when the lib runs injected into a game
// (no Java activity ever registers), so the old behaviour is preserved.
// NOT runtime-verified (no device in this VM) — see DESIGN.md.
static JavaVM *g_javaVm = nullptr;
static jobject g_activityRef = nullptr;

// Call a static MainActivity method. `invoke` receives (env, class, methodID)
// and performs the actual CallStatic*Method. Attaches the calling (native)
// thread to the JVM when needed and detaches it afterwards.
template <typename F>
static void WithMainActivity(const char *method, const char *sig, F &&invoke)
{
    if (!g_javaVm || !g_activityRef)
        return;
    JNIEnv *env = nullptr;
    bool attached = false;
    if (g_javaVm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
    {
        if (g_javaVm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    }
    jclass cls = env->FindClass("imgui/il2cpp/tool/MainActivity");
    if (cls)
    {
        jmethodID mid = env->GetStaticMethodID(cls, method, sig);
        if (mid)
        {
            invoke(env, cls, mid);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
        env->DeleteLocalRef((jobject)cls); // cast: di jni.h NDK asli jclass == jobject; cast ini no-op di sana dan memperbaiki check dengan stub host
    }
    if (attached)
        g_javaVm->DetachCurrentThread();
}

// Mirror the render mode chosen in Settings into the Java prefs, so the
// overlay restarts with the same mode MainActivity reads on startMenu().
static void PushRenderModeToJava(int mode)
{
    WithMainActivity("setRenderMode", "(Landroid/content/Context;I)V",
                     [mode](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef, (jint)mode);
                     });
}

static void RestartOverlayViaJava()
{
    WithMainActivity("restartOverlay", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
}

// Status terakhir OpencodeInstaller, ditulis Java via JNI
// (NativeMethods.setOpencodeInstallStatus) dan dibaca tab AI Agent.
// (Deklarasi di Tool/DemoMode.h — dipakai tab AI asli dan tab demo.)
static std::string g_opencodeInstallStatus;
static std::mutex g_opencodeInstallStatusMtx;

std::string Demo::GetOpencodeInstallStatus()
{
    std::lock_guard<std::mutex> lock(g_opencodeInstallStatusMtx);
    return g_opencodeInstallStatus;
}

// Minta MainActivity mengunduh opencode lewat OpencodeInstaller.
// false bila tidak ada Activity Java terdaftar (mode inject ke game:
// lib jalan di proses game, bukan di proses APK — tidak ada bridge).
// Kemajuan/hasil dilaporkan balik via setOpencodeInstallStatus (JNI).
bool Demo::InstallOpencodeViaJava()
{
    if (!g_javaVm || !g_activityRef)
        return false;
    WithMainActivity("installOpencode", "(Landroid/content/Context;)V",
                     [](JNIEnv *env, jclass cls, jmethodID mid) {
                         env->CallStaticVoidMethod(cls, mid, g_activityRef);
                     });
    return true;
}

bool doChangeScale = false;

constexpr std::array<const char *, 7> possibleScale = {
    "Smallest", "Smaller", "Small", "Default", "Large", "Larger", "Largest",
};
constexpr std::array<float, 7> scaleFactors = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};

ImGuiStyle initialStyle;

const char *title = OBFUSCATE("IL2CPP Tool v0.9 By mIsmanXP @ Platinmods.com | Discord : @cat.ll");
void draw_thread()
{
    static ImVec2 lastSize = ImVec2(0, 0);
    static ImVec2 lastPos = ImVec2(0, 0);

    if (resetWindow)
    {
        resetWindow = false;
        if (fullScreen)
        {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            auto screenSize = ImGui::GetIO().DisplaySize;
            ImGui::SetNextWindowSize(screenSize);
        }
        else
        {
            ImGui::SetNextWindowPos(lastPos);
            ImGui::SetNextWindowSize(lastSize);
        }
    }
    if (fullScreen)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, ImGui::GetFrameHeight()));
    }
    int i = 0;
    auto drawList = ImGui::GetBackgroundDrawList();

    for (auto &v : HookerData::visited)
    {
        if (v.name.empty())
            continue;
        char label[256]{0};
        sprintf(label, "%s", v.name.c_str());
        if (v.hitCount > 0)
        {
            sprintf(label, "%s (%dx)", label, v.hitCount);
        }
        auto labelSize = ImGui::CalcTextSize(label);
        ImVec2 labellPos{20, 150 + (labelSize.y * i)};

        auto dt = ImGui::GetIO().DeltaTime;
        constexpr ImVec4 GREEN = {0.f, 1.f, 0.f, 1.f};
        ImColor color = ImColor(1.f, 1.f, 1.f, 1.f);
        if (v.time > 0.f)
        {
            v.time -= dt;
            auto t = v.time;
            color = ImColor(ImLerp(color.Value.x, GREEN.x, t), ImLerp(color.Value.y, GREEN.y, t),
                            ImLerp(color.Value.z, GREEN.z, t), 1.f);
        }
        v.goneTime -= dt;
        if (v.goneTime > 0.f && v.goneTime <= 1.f)
        {
            auto t = v.goneTime;
            color.Value.w = ImLerp(0.f, color.Value.w, t);
        }
        if (v.goneTime <= 0.f)
        {
            v.name = "";
        }

        drawList->AddRectFilled(labellPos, {labellPos.x + labelSize.x, labellPos.y + labelSize.y},
                                IM_COL32(0, 0, 0, 100));
        drawList->AddText(labellPos, color, label);
        i++;
    }
    collapsed = !ImGui::Begin(title, nullptr, (fullScreen ? ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove : 0));
    if (fullScreen)
    {
        ImGui::PopStyleVar();
    }

#ifdef __DEBUG__
    static bool showDemoWindow = false;
#endif
    Keyboard::Update();
    if (Demo::IsDemoMode())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.0f, 1.0f));
        ImGui::Text("DEMO MODE — data contoh, bukan game (patch/call dinonaktifkan)");
        ImGui::PopStyleColor();
    }
    static bool changeToToolsTab = false;
    if (ImGui::BeginTabBar("mainTabber"))
    {
        if (ImGui::BeginTabItem("Tools", nullptr, changeToToolsTab ? ImGuiTabItemFlags_SetSelected : 0))
        {
            changeToToolsTab = false;
            if (ImGui::Checkbox("Fullscreen", &fullScreen))
            {
                if (fullScreen)
                {
                    lastSize = ImGui::GetWindowSize();
                    lastPos = ImGui::GetWindowPos();
                }
                resetWindow = true;
            }
            if (Demo::IsDemoMode())
                Demo::DrawTools();
            else
                Tool::Draw();
            ImGui::EndTabItem();
        }

        if (!hookerMap.empty())
        {
            if (ImGui::BeginTabItem("Tracer"))
            {
                ImGui::Text("Traced method count : %zu", hookerMap.size());
                std::vector<HookerData *> sortedHooker;
                for (auto &[name, data] : hookerMap)
                {
                    if (data.hitCount > 0)
                        sortedHooker.push_back(&data);
                }
                if (!sortedHooker.empty())
                {
                    if (ImGui::Button("Quick Restore"))
                    {
                        ImGui::OpenPopup("QuickRestorePopup");
                    }
                    std::sort(sortedHooker.begin(), sortedHooker.end(),
                              [](const HookerData *a, const HookerData *b) { return a->hitCount > b->hitCount; });
                    ImGui::BeginChild("TracerList", ImVec2(0, 0), ImGuiChildFlags_None,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    auto &tab = Tool::GetFirstTab();
                    for (auto v : sortedHooker)
                    {
                        char label[256]{0};
                        sprintf(label, "%s::%s (%dx)###%p", v->method->getClass()->getName(), v->method->getName(),
                                v->hitCount, v->method);
                        // if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0)))
                        // {
                        //     toBeErased = v;
                        // }

                        ImGui::PushID(v->method);
                        bool opened =
                            tab.MethodViewer(v->method->getClass(), v->method, tab.getCachedParams(v->method));
                        if (!opened && !changeToToolsTab && ImGui::IsItemHeld())
                        {
                            LOGD("IsItemHeld %s", v->method->getName());
                            changeToToolsTab = true;
                            Tool::OpenNewTabFromClass(v->method->getClass()).setOpenedTab = true;
                            ;
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    static auto &io = ImGui::GetIO();
                    ImGui::SetNextWindowSizeConstraints(ImVec2(io.DisplaySize.x / 1.2f, 0),
                                                        ImVec2(io.DisplaySize.x / 1.2f, io.DisplaySize.y / 2));
                    if (ImGui::BeginPopup("QuickRestorePopup",
                                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_MenuBar))
                    {
                        HookerData *toBeErased = nullptr;
                        for (auto v : sortedHooker)
                        {
                            char label[256]{0};
                            sprintf(label, "%s::%s (%dx)###%p", v->method->getClass()->getName(), v->method->getName(),
                                    v->hitCount, v->method);
                            if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0)))
                            {
                                toBeErased = v;
                            }
                        }
                        if (toBeErased)
                        {
                            Tool::ToggleHooker(toBeErased->method, 0);
                        }
                        ImGui::EndPopup();
                    }
                }
                else
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 0, 0, 255));
                    ImGui::Text("No traced method has been called yet");
                    ImGui::PopStyleColor();
                }
                ImGui::EndTabItem();
            }
        }
        if (ImGui::BeginTabItem("Dumper"))
        {
            if (Demo::IsDemoMode())
                ImGui::Text("Demo mode — dump butuh game sungguhan.");
            else
                Tool::Dumper();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("ESP"))
        {
            if (Demo::IsDemoMode())
                Demo::DrawEspSettings();
            else
                Esp::DrawSettings();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Generator"))
        {
            if (Demo::IsDemoMode())
            {
                Demo::DrawGeneratorTab();
            }
            else
            {
            // else: mode normal (game) — isi asli di bawah, indentasi lama dipertahankan.
            static char projectName[64] = "MyModMenu";
            static std::string outPath;
            ImGui::InputText("Project name", projectName, sizeof(projectName));
            ImGui::Text("Features: %zu", ModMenuGenerator::Features().size());
            for (auto &f : ModMenuGenerator::Features())
            {
                ImGui::BulletText("%s @ %s (%s)", f.displayName.c_str(),
                                  f.offsetHex.c_str(), f.patchKind.c_str());
            }
            ImGui::TextWrapped("Features are collected from the Patcher tab "
                               "(\"Add to Mod Menu\"). The generated main.cpp "
                               "follows the LGLTeam Android-Mod-Menu template "
                               "(GPL-3.0) and must be placed into a copy of "
                               "that template to build.");
            if (ImGui::Button("Generate main.cpp + patches.json"))
            {
                if (ModMenuGenerator::SaveGenerated(projectName, outPath))
                    LOGD("ModMenuGenerator: wrote %s", outPath.c_str());
            }
            if (!outPath.empty())
                ImGui::TextWrapped("Saved: %s", outPath.c_str());
            if (ImGui::Button("Clear features"))
                ModMenuGenerator::Clear();
            } // else (mode normal)
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Lua"))
        {
            if (Demo::IsDemoMode())
            {
                Demo::DrawLuaTab();
            }
            else
            {
            // else: mode normal (game) — isi asli di bawah, indentasi lama dipertahankan.
            static bool luaInit = false;
            if (!luaInit) { luaInit = true; LuaRunner::Init(); LuaRunner::LoadScript(); }
            static char scriptBuf[8192]{0};
            static bool bufLoaded = false;
            if (!bufLoaded)
            {
                bufLoaded = true;
                std::string s = LuaRunner::GetScript();
                strncpy(scriptBuf, s.c_str(), sizeof(scriptBuf) - 1);
            }
            ImGui::Text("Lua 5.4.7 — tool.log / findClass / getMethods / call / patchReturnTrue");
            if (ImGui::InputTextMultiline("##luaScript", scriptBuf, sizeof(scriptBuf),
                                          ImVec2(-1, ImGui::GetContentRegionAvail().y * 0.55f)))
            {
                LuaRunner::SetScript(scriptBuf);
            }
            if (ImGui::Button("Run", ImVec2(120, 0)))
            {
                LuaRunner::SetScript(scriptBuf);
                LuaRunner::SaveScript();
                LuaRunner::RunString(scriptBuf);
            }
            ImGui::SameLine();
            if (ImGui::Button("Save", ImVec2(120, 0)))
            {
                LuaRunner::SetScript(scriptBuf);
                LuaRunner::SaveScript();
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear output", ImVec2(140, 0))) LuaRunner::ClearOutput();
            ImGui::Separator();
            ImGui::TextUnformatted(LuaRunner::GetOutputLog().c_str());
            } // else (mode normal)
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("AI Agent"))
        {
            if (Demo::IsDemoMode())
            {
                Demo::DrawAiTab();
            }
            else
            {
            // else: mode normal (game) — isi asli di bawah, indentasi lama dipertahankan.
            static AiAgent::Config cfg = AiAgent::LoadConfig();
            static char baseUrlBuf[256]{0};
            static bool urlLoaded = false;
            if (!urlLoaded)
            {
                urlLoaded = true;
                strncpy(baseUrlBuf, cfg.baseUrl.c_str(), sizeof(baseUrlBuf) - 1);
            }
            static std::vector<AiAgent::ModelInfo> models;
            static int selectedModel = -1;
            static std::string aiResult;
            static std::mutex aiMtx;
            static std::atomic<bool> aiRunning{false};
            static std::atomic<bool> aiHasResult{false};
            static std::string aiDiscoverError;
            static bool installUnavailable = false;

            // Status opencode: binary dicari di <dataPath>/opencode/opencode
            // (AiAgent::DefaultOpencodePath()) bila cfg.opencodePath kosong.
            bool installed = AiAgent::IsOpencodeInstalled(cfg);
            ImGui::Text("opencode: %s", installed ? "installed" : "NOT installed");
            ImGui::SameLine();
            if (ImGui::Button(installed ? "Re-install" : "Install / Download"))
            {
                // Unduh lewat MainActivity.installOpencode() (OpencodeInstaller,
                // JNI bridge WithMainActivity). Bridge HANYA ada bila lib jalan
                // di proses APK sendiri (useJava) — di mode inject ke game tidak
                // ada Activity Java yang terdaftar, jadi tombol ini menampilkan
                // petunjuk manual (lihat status di bawah). Binary hasil unduhan
                // mendarat di folder aplikasi (getExternalFilesDir), BUKAN di
                // folder data game — untuk mode inject, salin manual ke
                // <dataPath>/opencode/opencode (lihat DESIGN.md).
                if (!Demo::InstallOpencodeViaJava())
                    installUnavailable = true;
            }
            {
                std::string instStatus = Demo::GetOpencodeInstallStatus();
                if (!instStatus.empty())
                    ImGui::TextWrapped("Installer: %s", instStatus.c_str());
                if (installUnavailable)
                    ImGui::TextWrapped("Install dari menu ini hanya bisa saat aplikasi Libtool "
                                       "berjalan sendiri (standalone). Di mode inject, unduh dulu "
                                       "dari tab AI Agent di aplikasi Libtool, lalu salin binary "
                                       "opencode ke folder data game (lihat DESIGN.md).");
            }
            const char *providers[] = {"opencode (default)", "Custom OpenAI-compatible", "Local server"};
            int kind = (int)cfg.kind;
            if (ImGui::Combo("Provider", &kind, providers, 3))
            {
                cfg.kind = (AiAgent::ProviderKind)kind;
                AiAgent::SaveConfig(cfg);
            }
            if (cfg.kind != AiAgent::ProviderKind::Opencode)
            {
                if (ImGui::InputText("Base URL", baseUrlBuf, sizeof(baseUrlBuf)))
                {
                    cfg.baseUrl = baseUrlBuf;
                    AiAgent::SaveConfig(cfg);
                }
                ImGui::TextDisabled("API key is set in the Android settings (AiAgentConfig), never here.");
            }
            if (ImGui::Button("Discover Models"))
            {
                // TODO: ambil apiKey in-memory dari AiAgentConfig via JNI
                // dan panggil overload DiscoverModels(cfg, apiKey). Tanpa
                // JNI bridge, panggil DiscoverModels(cfg) — custom/local
                // tanpa key hanya jalan bila server tidak butuh auth.
                models = AiAgent::DiscoverModels(cfg);
                if (!models.empty()) selectedModel = 0;
                aiDiscoverError = AiAgent::LastDiscoverError();
                if (!aiDiscoverError.empty()) LOGE("DiscoverModels: %s", aiDiscoverError.c_str());
            }
            if (!models.empty())
            {
                std::vector<const char *> labels;
                for (auto &m : models) labels.push_back(m.id.c_str());
                if (ImGui::Combo("Model", &selectedModel, labels.data(), (int)labels.size()))
                {
                    cfg.model = models[selectedModel].id;
                    AiAgent::SaveConfig(cfg);
                }
            }
            else
            {
                ImGui::TextDisabled("No models yet — press Discover Models.");
            }
            if (!aiDiscoverError.empty())
                ImGui::TextWrapped("Discover error: %s", aiDiscoverError.c_str());
            ImGui::Separator();
            ImGui::Text("AGENTS.md (opencode reads this automatically)");
            static char agentsBuf[8192]{0};
            static bool agentsLoaded = false;
            if (!agentsLoaded)
            {
                agentsLoaded = true;
                std::string a = AiAgent::LoadAgentsMd();
                strncpy(agentsBuf, a.c_str(), sizeof(agentsBuf) - 1);
            }
            ImGui::InputTextMultiline("##agentsMd", agentsBuf, sizeof(agentsBuf), ImVec2(-1, 200));
            if (ImGui::Button("Save AGENTS.md")) AiAgent::SaveAgentsMd(agentsBuf);
            ImGui::SameLine();
            if (ImGui::Button("Reset to default"))
            {
                std::string d = AiAgent::DefaultAgentsMd();
                strncpy(agentsBuf, d.c_str(), sizeof(agentsBuf) - 1);
                AiAgent::SaveAgentsMd(d);
            }
            ImGui::Separator();
            ImGui::Text("Ask agent (headless run):");
            static char taskBuf[1024]{0};
            ImGui::InputTextMultiline("##aiTask", taskBuf, sizeof(taskBuf), ImVec2(-1, 100));
            // RunHeadless opencode bisa jalan LAMA (agent loop): dijalankan
            // dari background thread, JANGAN dari draw thread — kalau
            // tidak, menu freeze. Hasilnya disimpan lalu tampil di frame
            // berikut.
            if (ImGui::Button("Run agent") && !aiRunning.load())
            {
                aiRunning.store(true);
                aiHasResult.store(false);
                std::string prompt = AiAgent::BuildPrompt(taskBuf);
                AiAgent::Config runCfg = cfg;
                std::string runModel = cfg.model;
                // Pre-warm getDataPath() di draw thread: RunHeadless() di worker
                // thread ikut memanggilnya, dan invoke il2cpp dari thread yang
                // belum ter-attach ke domain berisiko crash. Static di dalam
                // getDataPath() sudah terisi di sini, jadi worker hanya membaca
                // cache. (Lihat CODE-REVIEW.md.)
                (void)Il2cpp::getDataPath();
                // opencode membaca AGENTS.md dari disk (cwd = dataPath), sedangkan
                // LoadAgentsMd() hanya fallback in-memory bila file belum ada —
                // simpan dulu isi editor supaya agent sungguh mengikuti file itu.
                AiAgent::SaveAgentsMd(agentsBuf);
                std::thread([prompt, runCfg, runModel]() {
                    std::string out = AiAgent::RunHeadless(runCfg, prompt, runModel);
                    {
                        std::lock_guard<std::mutex> lock(aiMtx);
                        aiResult = out;
                    }
                    aiHasResult.store(true);
                    aiRunning.store(false);
                }).detach();
            }
            if (aiRunning.load())
                ImGui::TextDisabled("Agent is running in the background...");
            if (aiHasResult.load())
            {
                ImGui::Separator();
                std::lock_guard<std::mutex> lock(aiMtx);
                ImGui::TextWrapped("%s", aiResult.c_str());
            }
            } // else (mode normal)
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Settings"))
        {
            ImGui::Separator();
            ImGui::Text("Display");
            // ImGui::SliderFloat("Scale##Global", &font->Scale, .1f, 2.0f, "%.2f");
            auto preview = possibleScale[selectedScale];
            if (ImGui::BeginCombo("Scale##Global", preview))
            {
                for (int i = 0; i < possibleScale.size(); i++)
                {
                    // bool selected = strcmp(possibleScale[i], preview) == 0;
                    bool selected = i == selectedScale;
                    if (ImGui::Selectable(possibleScale[i], selected))
                    {
                        selectedScale = i;
                        // Demo: jangan tulis tool_conf.json (butuh getDataPath).
                        if (!Demo::IsDemoMode())
                            ConfigSet("selectedScale", selectedScale);
                        doChangeScale = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::Separator();
            ImGui::Text("Theme");
            if (ImGui::BeginCombo("Theme##Global", Theme::kPresetNames[selectedTheme]))
            {
                for (int i = 0; i < (int)Theme::Preset::Count; i++)
                {
                    bool selected = i == selectedTheme;
                    if (ImGui::Selectable(Theme::kPresetNames[i], selected))
                    {
                        selectedTheme = i;
                        // Demo: jangan tulis tool_conf.json (butuh getDataPath).
                        if (!Demo::IsDemoMode())
                            ConfigSet("themePreset", selectedTheme);
                        doChangeTheme = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            // Demo: Tool::GetFirstTab() butuh classesTabs dari Tool::Init
            // (tidak jalan tanpa game) — checkbox dimatikan di demo.
            if (Demo::IsDemoMode())
                ImGui::BeginDisabled();
            bool split = Demo::IsDemoMode() ? false : Tool::GetFirstTab().splitLayout;
            if (ImGui::Checkbox("Split layout (class list | detail)", &split))
            {
                Tool::GetFirstTab().splitLayout = split;
                Tool::ConfigSave();
            }
            if (Demo::IsDemoMode())
                ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::Text("Render Mode");
            static const char *renderModeNames[] = {"EGL Hook", "Overlay GLSurfaceView", "SurfaceView EGL"};
            int renderModeSel = (int)g_renderMode;
            if (ImGui::Combo("Render Mode##Global", &renderModeSel, renderModeNames, 3))
            {
                g_renderMode = (RenderMode)renderModeSel;
                // Demo: jangan tulis tool_conf.json (butuh getDataPath).
                // PushRenderModeToJava aman (hanya JNI, tanpa IL2CPP).
                if (!Demo::IsDemoMode())
                    ConfigSet("renderMode", renderModeSel);
                PushRenderModeToJava(renderModeSel);
                showRestartHint = true;
            }
            ImGui::TextWrapped("EGL Hook: injected into a game, draws inside the game. "
                               "Overlay GLSurfaceView: own app window, most compatible. "
                               "SurfaceView EGL: own app window with its own EGL thread and "
                               "explicit pause/resume. A restart is needed to apply a new mode.");
            if (ImGui::Button("Restart overlay", ImVec2(-1, 0)))
            {
                // Via JNI bridge bila Java app aktif; bila tidak (injected
                // ke game), fallback ke instruksi restart manual di bawah.
                RestartOverlayViaJava();
                showRestartHint = true;
            }
            if (showRestartHint)
            {
                ImGui::TextWrapped("To apply the new render mode: close the app and open it "
                                   "again, the overlay restarts on launch.");
            }
            ImGui::Checkbox("Enable if keyboard input is not being received", &Keyboard::check);
#ifdef __DEBUG__
            if (ImGui::Checkbox("Show Demo Window", &showDemoWindow))
            {
            }
#endif
            ImGui::Separator();
            ImGui::Text("Info");
            if (Demo::IsDemoMode())
            {
                ImGui::Text("Package: (demo — no game)");
                ImGui::Text("Version: (demo)");
                ImGui::Text("Unity: (demo)");
            }
            else
            {
                static auto packageName = Il2cpp::getPackageName();
                static auto unityVersion = Il2cpp::getUnityVersion();
                static auto gameVersion = Il2cpp::getGameVersion();
                ImGui::Text("Package: %s", packageName.c_str());
                ImGui::Text("Version: %s", gameVersion.c_str());
                ImGui::Text("Unity: %s", unityVersion.c_str());
            }
#ifdef __aarch64__
            ImGui::Text("Arch: %s", "arm64-v8a");
#else
            ImGui::Text("Arch: %s", "armeabi-v7a");
#endif
            ImGui::Separator();

            // FIXME: DRY
            // Demo: tombol link memanggil Il2cpp::FindClass — disembunyikan di demo.
            if (!Demo::IsDemoMode())
            {
            if (ImGui::Button("Updates and stuff : https://t.me/En_Xperience", ImVec2(-1, 0)))
            {
                auto Application = Il2cpp::FindClass("UnityEngine.Application");
                auto OpenURL = Application->getMethod("OpenURL", 1);
                if (OpenURL)
                {
                    OpenURL->invoke_static<void>(Il2cpp::NewString(OBFUSCATE("https://t.me/En_Xperience")));
                }
                else
                {
                    Keyboard::Open(OBFUSCATE("https://t.me/En_Xperience"), nullptr);
                }
            }
            if (ImGui::Button("Youtube : https://www.youtube.com/@mIsmanXP", ImVec2(-1, 0)))
            {
                auto Application = Il2cpp::FindClass("UnityEngine.Application");
                auto OpenURL = Application->getMethod("OpenURL", 1);
                if (OpenURL)
                {
                    OpenURL->invoke_static<void>(Il2cpp::NewString(OBFUSCATE("https://www.youtube.com/@mIsmanXP")));
                }
                else
                {
                    Keyboard::Open(OBFUSCATE("https://www.youtube.com/@mIsmanXP"), nullptr);
                }
            }
            if (ImGui::Button("Platinmods thread", ImVec2(-1, 0)))
            {
                auto Application = Il2cpp::FindClass("UnityEngine.Application");
                auto OpenURL = Application->getMethod("OpenURL", 1);
                if (OpenURL)
                {
                    OpenURL->invoke_static<void>(
                        Il2cpp::NewString(OBFUSCATE("https://platinmods.com/threads/imgui-il2cpp-tool.211155/")));
                }
                else
                {
                    Keyboard::Open(OBFUSCATE("https://platinmods.com/threads/imgui-il2cpp-tool.211155/"), nullptr);
                }
            }
            } // if (!Demo::IsDemoMode()) — tombol link
            ImGui::Separator();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    // ESP overlay, tiap frame (notes-d): Collect + Draw memakai
    // ImGui background draw list — hanya valid di dalam frame aktif,
    // sesudah ImGui::NewFrame() (dipanggil internalDrawMenu) dan
    // sebelum ImGui::End() penutup window utama. Collect() aman:
    // mengembalikan vector kosong bila ESP mati / kamera belum ada.
    // Demo: gambar entity contoh (tanpa Il2cpp).
    if (Demo::IsDemoMode())
    {
        Demo::DrawEspOverlay();
    }
    else
    {
        static std::vector<Esp::Entity> espEntities;
        espEntities = Esp::Collect();
        Esp::Draw(espEntities);
    }
    static bool doCalculate = false;
    if (doCalculate)
    {
        doCalculate = false;
        Tool::CalculateSomething();
    }

    if (doChangeTheme)
    {
        doChangeTheme = false;
        Theme::Apply(ImGui::GetStyle(), (Theme::Preset)selectedTheme);
        initialStyle = ImGui::GetStyle();
        doChangeScale = true;
    }

    if (doChangeScale)
    {
        doChangeScale = false;
        static auto font = ImGui::GetFont();

        font->Scale = scaleFactors[selectedScale];
        auto style = initialStyle;
        style.ScaleAllSizes(font->Scale);
        ImGui::GetStyle() = style;
        doCalculate = true;
        if (fullScreen)
            resetWindow = true;
    }

#ifdef __DEBUG__
    if (showDemoWindow)
    {
        ImGui::ShowDemoWindow();
    }
#endif
    ImGui::End();
}

static nlohmann::ordered_json gConf;

template <typename T>
void ConfigSet(const char *key, T value)
{
    LOGD(__FUNCTION__);
    gConf[key] = value;
    LOGD("ConfigWrite %s = %s", key, gConf[key].dump().c_str());
    Util::FileWriter fileWriter("tool_conf.json");
    fileWriter.write(gConf.dump(2).c_str());
}

template <typename T>
T ConfigGet(const char *key, T defaultValue)
{
    LOGD(__FUNCTION__);
    if (gConf.contains(key))
    {
        LOGD("ConfigGet %s = %s", key, gConf[key].dump().c_str());
        return gConf[key].get<T>();
    }
    else
    {
        ConfigSet(key, defaultValue);
    }
    return defaultValue;
}

void ConfigInit()
{
    Util::FileReader fileReader("tool_conf.json");
    if (fileReader.exists())
    {
        auto data = fileReader.read();
        try
        {
            gConf = nlohmann::json::parse(data);
            logcatJson(gConf);
        }
        catch (nlohmann::json::exception &e)
        {
            LOGE("ConfigInit error : %s", e.what());
            Util::FileWriter fileWriter("tool_conf.json");
            fileWriter.write("{}");
        }
    }
    else
    {
        Util::FileWriter fileWriter("tool_conf.json");
        fileWriter.write("{}");
    }
}

void on_init()
{
    LOGD(__FUNCTION__);
    // DEMO MODE: bila libil2cpp.so tidak ada, menu tetap tampil dengan
    // data contoh (APK standalone tanpa game bisa dibuka dan dilihat).
    // Di APK sendiri (useJava) lib game tidak akan pernah ada, jadi
    // langsung demo tanpa menunggu. Bila di-inject ke proses lain,
    // tunggu lib game maksimal ~5 detik (bukan selamanya seperti dulu).
    bool libFound = false;
    if (useJava)
    {
        libFound = isLibraryLoaded(targetLibName);
    }
    else
    {
        for (int i = 0; i < 5 && !libFound; i++)
        {
            libFound = isLibraryLoaded(targetLibName);
            if (!libFound)
                sleep(1);
        }
    }
    if (!libFound)
    {
        LOGI("libil2cpp.so not found — entering DEMO MODE (sample data, no game)");
        Demo::SetDemoMode(true);
        initialStyle = ImGui::GetStyle();
        // JANGAN panggil apa pun di bawah ini: Il2cpp::Init,
        // EnsureAttached, Keyboard::Init, ConfigInit, Unity::HookInput,
        // Tool::Init, dan pembangunan g_Methods semuanya memanggil
        // Il2cpp::* (function pointer null tanpa game -> crash) atau
        // getDataPath (butuh UnityEngine.Application).
        // Tema + skala default tetap diterapkan lewat flag di bawah.
        doChangeTheme = true;
        doChangeScale = true;
        LOGD("DEMO MODE ready");
        return;
    }

    // (lib sudah dipastikan ada oleh tunggu terbatas di atas.)
    LOGI("%s has been loaded", (const char *)targetLibName);

    Il2cpp::Init();
    Il2cpp::EnsureAttached();

    Keyboard::Init();

    initialStyle = ImGui::GetStyle();
    ConfigInit();
    selectedScale = ConfigGet<int>("selectedScale", selectedScale);
    if (selectedScale < 0 || selectedScale >= scaleFactors.size())
    {
        selectedScale = 3;
        ConfigSet("selectedScale", selectedScale);
    }
    selectedTheme = ConfigGet<int>("themePreset", selectedTheme);
    if (selectedTheme < 0 || selectedTheme >= (int)Theme::Preset::Count)
    {
        selectedTheme = 0;
        ConfigSet("themePreset", selectedTheme);
    }
    doChangeTheme = true;
    // Default render mode keeps the old behaviour per launch path:
    // EGL hook when injected into a game, overlay when running in the Java app.
    int savedRenderMode = ConfigGet<int>(
        "renderMode", useJava ? (int)RenderMode::OVERLAY_GLSURFACEVIEW : (int)RenderMode::EGL_HOOK);
    if (savedRenderMode < 0 || savedRenderMode > (int)RenderMode::SURFACEVIEW_EGL)
    {
        savedRenderMode = useJava ? (int)RenderMode::OVERLAY_GLSURFACEVIEW : (int)RenderMode::EGL_HOOK;
    }
    g_renderMode = (RenderMode)savedRenderMode;
    doChangeScale = true;

    LOGD("HOOKING...");

#ifndef LIB_INPUT
    Unity::HookInput();
#endif

    g_Image = Il2cpp::GetAssembly("Assembly-CSharp")->getImage();
    auto images = Il2cpp::GetImages();
    Tool::Init(g_Image, images);

    for (auto image : images)
    {
        for (auto klass : image->getClasses())
        {
            for (auto m : klass->getMethods())
            {
                if (!m->methodPointer)
                    continue;
                g_Methods.emplace_back(m);
            }
        }
    }
    LOGD("%zu methods", g_Methods.size());
    LOGD("SORTING");
    std::sort(g_Methods.begin(), g_Methods.end(),
              [](const auto &a, const auto &b) { return a->methodPointer < b->methodPointer; });
    LOGPTR(g_Methods.front()->methodPointer);
    LOGPTR(g_Methods.back()->methodPointer);
    LOGD("SORTED");
    LOGD("HOOKED!");
}

// we will run our hacks in a new thread so our while loop doesn't block process main thread
bool useJava = false;
void *hack_thread(void *)
{
    logger::Clear();

    LOGI("pthread created");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    LOGINT(useJava);
    if (!useJava)
        initModMenu((void *)draw_thread, (void *)on_init);
    return nullptr;
}

extern int glWidth;
extern int glHeight;
extern "C"
{
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onDrawFrame(JNIEnv *env, jclass clazz)
    {
        internalDrawMenu(glWidth, glHeight);
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceChanged(JNIEnv *env, jclass clazz, jint width,
                                                                                 jint height)
    {
        LOGD(__FUNCTION__);
        static bool once = true;
        if (once)
        {
            // once = false;
            glWidth = width;
            glHeight = height;
            LOGD("glWidth = %d, glHeight = %d", glWidth, glHeight);
        }
        setupMenu();
    }

    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_onSurfaceCreate(JNIEnv *env, jclass clazz)
    {
        LOGD(__FUNCTION__);
        initModMenu((void *)draw_thread, (void *)on_init, useJava);
    }

    // Called by MainActivity.onCreate (via NativeMethods.setActivityContext):
    // keeps a global ref to the Activity so the native Settings tab can
    // mirror the render mode into Java prefs / restart the overlay.
    // Safe when never called (injected into a game): g_activityRef stays null
    // and every WithMainActivity() call becomes a no-op.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_setActivityContext(JNIEnv *env, jclass clazz,
                                                                                   jobject activity)
    {
        if (g_activityRef)
        {
            env->DeleteGlobalRef(g_activityRef);
            g_activityRef = nullptr;
        }
        if (activity)
            g_activityRef = env->NewGlobalRef(activity);
    }

    // Called by MainActivity.installOpencode (OpencodeInstaller callbacks):
    // reports download progress / result back to native code so the AI
    // Agent tab can show it. Called on the Android main thread.
    JNIEXPORT void JNICALL Java_imgui_il2cpp_tool_NativeMethods_setOpencodeInstallStatus(JNIEnv *env, jclass clazz,
                                                                                        jstring status)
    {
        if (!env || !status)
            return;
        const char *s = env->GetStringUTFChars(status, nullptr);
        if (!s)
            return;
        {
            std::lock_guard<std::mutex> lock(g_opencodeInstallStatusMtx);
            g_opencodeInstallStatus = s;
        }
        env->ReleaseStringUTFChars(status, s);
    }
}
__attribute__((constructor)) void lib_main()
{
    // Create a new thread so it does not block the main thread, means the game would not freeze
    pthread_t ptid;
    pthread_create(&ptid, nullptr, hack_thread, nullptr);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, [[maybe_unused]] void *reserved)
{
    g_javaVm = vm; // for the MainActivity bridge (WithMainActivity)
    JNIEnv *env;
    vm->GetEnv((void **)&env, JNI_VERSION_1_6);
    if (env->FindClass("imgui/il2cpp/tool/NativeMethods") == nullptr)
    {
        LOGE("Could not find class imgui/il2cpp/tool/NativeMethods");
        env->ExceptionClear();
    }
    else
    {
        useJava = true;
    }

    return JNI_VERSION_1_6;
}
