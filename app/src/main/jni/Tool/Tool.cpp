#include "Tool.h"
#include "Il2cpp/Il2cpp.h"
#include "Tool/Frida.h"
#include "Tool/Keyboard.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include <span>
#include <sys/mman.h>
#include <unistd.h>

// AUDIT (Unity crash-hardening, 30 Nov 2026): several places read raw bytes
// from a MethodInfo::methodPointer (hook install, hex dump). A bogus or
// unmapped pointer (stripped build, method without code) segfaults on the
// read. msync() probes the mapping without touching the bytes.
static bool IsMemoryReadable(const void *addr, size_t length)
{
    if (!addr || length == 0)
        return false;
    const uintptr_t pageSize = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (pageSize == 0)
        return false;
    const uintptr_t start = (uintptr_t)addr & ~(pageSize - 1);
    const uintptr_t end = ((uintptr_t)addr + length + pageSize - 1) & ~(pageSize - 1);
    return msync((void *)start, end - start, MS_ASYNC) == 0;
}

// __attribute__((visibility("default"))) float placeholder()
// {
//     return 99.99f;
// }

extern ImVec2 initialScreenSize;
extern std::unordered_map<void *, HookerData> hookerMap;
extern std::mutex hookerMtx;

// AUDIT: hookerHandler is defined in ClassesTab.cpp (#ifndef USE_FRIDA)
// but never declared anywhere — the no-Frida build of Tool.cpp failed to
// compile on this reference. Declared here so the Dobby path builds.
#ifndef USE_FRIDA
void hookerHandler(void *address, DobbyRegisterContext *ctx);
#endif

std::vector<Il2CppImage *> g_Images;

CircularBuffer<HookerTrace> HookerData::visited{50};
std::unordered_map<Il2CppClass *, std::set<Il2CppObject *>> HookerData::collectSet{};

namespace Tool
{
    struct CallData
    {
        MethodInfo *method;
        Il2CppObject *thiz;
        Il2CppArray<Il2CppObject *> *params;
    };

    struct ParamValue
    {
        std::string value;
        Il2CppObject *object;
    };

    std::vector<Il2CppClass *> tracer;

    std::vector<ClassesTab> classesTabs;

    void ConfigLoad()
    {
        LOGD(__FUNCTION__);
        try
        {
            Util::FileReader configFile("class_tabs.json");
            nlohmann::ordered_json j = nlohmann::ordered_json::parse(configFile.read());
            classesTabs = j.template get<std::vector<ClassesTab>>();
        }
        catch (nlohmann::json::exception &e)
        {
            LOGE("Failed to load class_tabs.json: %s", e.what());
            ConfigSave();
        }
    }
    void ConfigSave()
    {
        LOGD(__FUNCTION__);
        Util::FileWriter configFile("class_tabs.json");
        nlohmann::ordered_json j = classesTabs;
        configFile.write(j.dump(2, ' ').c_str());
    }
    void ConfigInit()
    {
        LOGD(__FUNCTION__);
        // check if class_tabs.json exists
        Util::FileReader config("class_tabs.json");
        if (config.exists())
        {
            ConfigLoad();
        }
        else
        {
            ConfigSave();
        }
    }

    void CalculateSomething()
    {
        constexpr auto *placeholder = "BRUH";
        int max = 10;

        for (int i = 0; i < 100; i++)
        {
            auto labelSize = ImGui::CalcTextSize(placeholder);
            ImVec2 labellPos{20, 150 + (labelSize.y * i)};
            if (labellPos.y >= ImGui::GetIO().DisplaySize.y)
            {
                max = i - 5;
                break;
            }
        }
        LOGINT(max);
        HookerData::visited = CircularBuffer<HookerTrace>(max);
    }

    void InitScreenSize()
    {
        auto Display = Il2cpp::FindClass("UnityEngine.Display");
        if (!Display)
        {
            LOGE("Failed to find class 'Display'");
            return;
        }
        auto mainDisplay = Display->invoke_static_method<Il2CppObject *>("get_main");
        if (!mainDisplay)
        {
            LOGE("Failed to get main display");
            return;
        }
        // public System.Int32 get_systemWidth(); // 0x2c2c768
        // public System.Int32 get_systemHeight(); // 0x2c2c860
        auto systemWidth = mainDisplay->invoke_method<int32_t>("get_systemWidth");
        auto systemHeight = mainDisplay->invoke_method<int32_t>("get_systemHeight");

        // auto renderingWidth = mainDisplay->invoke_method<int32_t>("get_renderingWidth");
        // auto renderingHeight = mainDisplay->invoke_method<int32_t>("get_renderingHeight");
        // if (renderingWidth && renderingHeight)
        // {
        //     float scaleX = static_cast<float>(renderingWidth) / systemWidth;
        //     float scaleY = static_cast<float>(renderingHeight) / systemHeight;
        //     float scale = std::min(static_cast<float>(renderingWidth) / systemWidth,
        //                            static_cast<float>(renderingHeight) / systemHeight);
        //     ImGui::GetStyle().ScaleAllSizes(scale);

        //     LOGD("Rendring size: %d x %d", renderingWidth, renderingHeight);
        //     LOGD("Scale: %f %f", scaleX, scaleY);
        // }

        if (systemWidth && systemHeight)
        {
            initialScreenSize.x = systemWidth;
            initialScreenSize.y = systemHeight;
            LOGI("Screen size: %d x %d", systemWidth, systemHeight);
        }
    }

    ClassesTab &GetFirstTab()
    {
        // AUDIT: classesTabs[0] on an empty vector is UB. callers (Tracer
        // tab) assume a tab always exists.
        if (classesTabs.empty())
            return OpenNewTab();
        return classesTabs[0];
    }

    ClassesTab &OpenNewTab()
    {
        ClassesTab clone;
        for (auto &c : classesTabs)
        {
            if (c.currentlyOpened)
            {
                clone.selectedImage = c.selectedImage;
                break;
            }
        }
        return classesTabs.emplace_back(clone);
    }
    ClassesTab &OpenNewTabFromClass(Il2CppClass *klass)
    {
        auto &tab = OpenNewTab();
        if (!klass)
            return tab;
        tab.filter = klass->getFullName();
        tab.selectedImage = klass->getImage();
        tab.FilterClasses(tab.filter);
        return tab;
    }

    void Init(Il2CppImage *image, std::vector<Il2CppImage *> images)
    {
        (void)image;
        ConfigInit();
        InitScreenSize();
        // AUDIT: GetImages() can contain null entries (assembly without an
        // image); strcmp on a null getName() crashed the sort comparator.
        g_Images.clear();
        for (auto *img : images)
        {
            if (img)
                g_Images.push_back(img);
        }
        auto safeName = [](Il2CppImage *img) -> const char *
        {
            const char *n = img ? img->getName() : nullptr;
            return n ? n : "";
        };
        std::sort(g_Images.begin(), g_Images.end(),
                  [&safeName](Il2CppImage *img1, Il2CppImage *img2)
                  { return std::strcmp(safeName(img1), safeName(img2)) < 0; });
        classesTabs.reserve(32);
        if (classesTabs.empty())
            OpenNewTab();

        for (ClassesTab &tab : classesTabs)
        {
            tab.FilterClasses(tab.filter);
        }
#ifdef USE_FRIDA
        Frida::Init();
#endif
    }

    // SWEEP fix round 2 (F1, T1): "Active Patches" panel (REDESIGN §3).
    // The only patch store is ClassesTab::oMap (method -> original bytes
    // + patch text); no UI ever iterated it, so a user with 3 patched
    // methods had to open each method to know what was live. One row per
    // live patch (class::method -> patch text) with per-row Restore +
    // Copy, plus header Copy all + Clear all (restore every patch).
    // There is deliberately NO per-row "Patch" button: oMap stores the
    // ORIGINAL bytes only, so a patch cannot be re-applied from here —
    // patches apply immediately when created in PatcherView; this list
    // shows what is live. "Copy" copies identity + patch text + the
    // saved original bytes as hex.
    void DrawActivePatchesPanel()
    {
        // Snapshot keys first: Restore/Clear mutate oMap while iterating.
        std::vector<MethodInfo *> patched;
        for (auto &[method, orig] : ClassesTab::oMap)
        {
            if (method && !orig.bytes.empty())
                patched.push_back(method);
        }
        char headerLabel[64]{0};
        std::snprintf(headerLabel, sizeof(headerLabel), "Active Patches (%zu)", patched.size());
        if (!ImGui::CollapsingHeader(headerLabel))
            return;
        if (patched.empty())
        {
            ImGui::TextDisabled("- No active patch yet.");
            return;
        }
        static std::string patchNote;
        auto restorePatch = [](MethodInfo *method) -> bool
        {
            if (!method || !method->methodPointer)
                return false;
            auto it = ClassesTab::oMap.find(method);
            if (it == ClassesTab::oMap.end() || it->second.bytes.empty())
                return false;
            // Mirror the Restore in PatcherView: original bytes back.
            // (The page was made RWX by Patcher::patch(); no re-protect
            // needed, same as the existing Restore buttons.)
            memcpy(method->methodPointer, it->second.bytes.data(), it->second.bytes.size());
            it->second.bytes.clear();
            it->second.text.clear();
            return true;
        };
        auto patchSummary = [](MethodInfo *method) -> std::string
        {
            auto it = ClassesTab::oMap.find(method);
            if (it == ClassesTab::oMap.end())
                return std::string();
            auto *klass = method->getClass();
            const std::string className = klass ? klass->getFullName() : "(?)";
            const char *methodName = method->getName() ? method->getName() : "?";
            std::string out = className + "::" + methodName + " -> " + it->second.text + " (orig: ";
            for (auto b : it->second.bytes)
            {
                char hb[4]{0};
                std::snprintf(hb, sizeof(hb), "%02X ", b);
                out += hb;
            }
            out += ")";
            return out;
        };
        for (auto *method : patched)
        {
            auto it = ClassesTab::oMap.find(method);
            if (it == ClassesTab::oMap.end() || it->second.bytes.empty())
                continue;
            auto *klass = method->getClass();
            const std::string className = klass ? klass->getFullName() : "(?)";
            const char *methodName = method->getName() ? method->getName() : "?";
            ImGui::PushID(method);
            ImGui::Text("%s::%s -> %s", className.c_str(), methodName, it->second.text.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Restore"))
            {
                if (restorePatch(method))
                    patchNote = "Patch di-restore: " + className + "::" + methodName;
                else
                    patchNote = "Restore GAGAL: " + className + "::" + methodName;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy"))
            {
                ImGui::SetClipboardText(patchSummary(method).c_str());
                patchNote = "Patch disalin (clipboard HP belum terverifikasi - tempel untuk memeriksa).";
            }
            ImGui::PopID();
        }
        if (ImGui::SmallButton("Copy all"))
        {
            std::string all;
            for (auto *method : patched)
            {
                if (!all.empty())
                    all += "\n";
                all += patchSummary(method);
            }
            ImGui::SetClipboardText(all.c_str());
            patchNote = "Semua patch disalin (clipboard HP belum terverifikasi - tempel untuk memeriksa).";
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear all"))
        {
            size_t restored = 0;
            for (auto *method : patched)
            {
                if (restorePatch(method))
                    restored++;
            }
            char buf[96]{0};
            std::snprintf(buf, sizeof(buf), "Clear all: %zu patch di-restore.", restored);
            patchNote = buf;
        }
        if (!patchNote.empty())
        {
            ImGui::TextDisabled("%s", patchNote.c_str());
        }
    }

    void Draw()
    {
        [[maybe_unused]] static auto _ = []
        {
            CalculateSomething();
            return true;
        }();
        DrawActivePatchesPanel();
        if (ImGui::BeginTabBar("tabber", ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyScroll |
                                             ImGuiTabBarFlags_TabListPopupButton))
        {
            if (ImGui::TabItemButton("+", ImGuiTabItemFlags_NoTooltip | ImGuiTabItemFlags_Leading))
            {
                auto &tab = OpenNewTab();
                tab.FilterClasses(tab.filter);
            }
            // ClassesTab();
            int i = 0;
            auto it = std::begin(classesTabs);
            while (it != std::end(classesTabs))
            {
                if (!it->opened)
                {
                    LOGD("Closing %d", i);
                    it = classesTabs.erase(it);
                    if (classesTabs.empty())
                    {
                        auto &tab = OpenNewTab();
                        tab.FilterClasses(tab.filter);
                        break;
                    }
                    ConfigSave();
                }
                else
                {
                    ImGui::PushID(i);
                    it->Draw(i, true);
                    it->DrawTabMap();
                    ImGui::PopID();
                    ++it;
                    i++;
                }
            }
            ImGui::EndTabBar();
        }
    }

    // Count class entries in a dump.cs file: dump_type() ends every class
    // entry with "\n}\n", so counting that marker counts classes. Read in
    // chunks with a 2-char overlap so a marker split across two chunks is
    // still counted exactly once.
    static size_t CountDumpClasses(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return 0;
        static constexpr char kMarker[] = "\n}\n";
        static constexpr size_t kMarkerLen = sizeof(kMarker) - 1;
        std::string tail;
        size_t count = 0;
        char buf[65536];
        while (in)
        {
            in.read(buf, sizeof(buf));
            const std::streamsize n = in.gcount();
            if (n <= 0)
                break;
            std::string chunk = tail + std::string(buf, (size_t)n);
            size_t pos = 0;
            while ((pos = chunk.find(kMarker, pos)) != std::string::npos)
            {
                count++;
                pos += kMarkerLen;
            }
            tail = chunk.size() >= kMarkerLen - 1 ? chunk.substr(chunk.size() - (kMarkerLen - 1)) : chunk;
        }
        return count;
    }

    static std::string FormatBytes(uintmax_t bytes)
    {
        char buf[32]{0};
        if (bytes < 1024)
            std::snprintf(buf, sizeof(buf), "%zu B", (size_t)bytes);
        else if (bytes < 1024 * 1024)
            std::snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1024.0);
        else
            std::snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
        return buf;
    }

    void Dumper()
    {
        // T3/T13/T15/T27: the old Dumper reported "Done" merely because
        // the worker future finished — il2cpp_dump() returns void and
        // bails out silently (not ready / missing exports / no domain)
        // without writing anything, and a second DUMP press was dead
        // (the static future was initialised once, `dumped` never reset)
        // with the broken message "are in progress or finished!". The
        // state machine below verifies the file on disk, allows re-dump,
        // and keeps worker-thread progress behind a mutex (T27: the old
        // `currentDump` string was written from the worker thread and
        // read on the UI thread with no synchronisation).
        struct DumpState
        {
            enum class Phase
            {
                Idle,
                Running,
                Done,
                Failed
            };
            Phase phase = Phase::Idle;
            std::string path;
            std::string error;
            std::string copyNote;
            std::string progressName;
            int progressIndex = 0;
            int progressTotal = 0;
            std::mutex mtx;
            std::future<void> fut;
            uintmax_t fileBytes = 0;
            size_t classCount = 0;
            int imageCount = 0;
        };
        static DumpState st;

        // Completion check (UI thread only).
        if (st.phase == DumpState::Phase::Running && st.fut.valid() &&
            st.fut.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            try
            {
                st.fut.get();
            }
            catch (...)
            {
                // Worker threw — fall through to the file check, which is
                // the arbiter of success either way.
            }
            {
                std::lock_guard lock(st.mtx);
                st.imageCount = st.progressTotal;
            }
            // T3: "Done" only if the file is really on disk and non-empty.
            std::error_code ec;
            const auto size = std::filesystem::file_size(st.path, ec);
            if (!ec && size > 0)
            {
                st.fileBytes = size;
                st.classCount = CountDumpClasses(st.path);
                st.phase = DumpState::Phase::Done;
            }
            else
            {
                st.phase = DumpState::Phase::Failed;
                st.error = "file dump tidak tertulis - il2cpp belum siap atau export dump hilang "
                           "(lihat logcat).";
            }
        }

        // Progress / status lines (progress fields read under lock).
        if (st.phase == DumpState::Phase::Running)
        {
            std::lock_guard lock(st.mtx);
            if (st.progressTotal > 0)
            {
                ImGui::Text("Dumping %s (%d/%d)", st.progressName.c_str(), st.progressIndex + 1,
                            st.progressTotal);
            }
            else
            {
                ImGui::Text("Dumping... (il2cpp belum memberi progres)");
            }
        }
        else if (st.phase == DumpState::Phase::Done)
        {
            ImGui::Text("Dump selesai.");
            ImGui::TextWrapped("File: %s", st.path.c_str());
            if (st.imageCount > 0)
            {
                ImGui::Text("Ukuran: %s | %zu class | %d image", FormatBytes(st.fileBytes).c_str(),
                            st.classCount, st.imageCount);
            }
            else
            {
                // Progress callback never fired (old Unity path) — the
                // class count still comes from the file itself.
                ImGui::Text("Ukuran: %s | %zu class", FormatBytes(st.fileBytes).c_str(), st.classCount);
            }
            // T14: the old "Copy path" opened the on-screen keyboard
            // (Keyboard::Open) instead of copying anything.
            if (ImGui::Button("Copy path"))
            {
                ImGui::SetClipboardText(st.path.c_str());
                st.copyNote = "Path disalin (clipboard HP belum terverifikasi - tempel untuk memeriksa).";
            }
            if (!st.copyNote.empty())
            {
                ImGui::TextDisabled("%s", st.copyNote.c_str());
            }
        }
        else if (st.phase == DumpState::Phase::Failed)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.3f, 0.3f, 1));
            ImGui::TextWrapped("Dump GAGAL: %s", st.error.c_str());
            ImGui::PopStyleColor();
        }

        if (st.phase == DumpState::Phase::Running)
        {
            ImGui::BeginDisabled();
            ImGui::Button("DUMP");
            ImGui::EndDisabled();
            ImGui::TextDisabled("Dump sedang berjalan - tunggu selesai.");
        }
        else if (ImGui::Button(st.phase == DumpState::Phase::Idle ? "DUMP" : "Dump lagi"))
        {
            // T13: re-dump resets the state machine instead of dying on
            // the one-shot static future.
            st.copyNote.clear();
            if (!Il2cpp::IsReady())
            {
                st.phase = DumpState::Phase::Failed;
                st.error = "il2cpp belum siap - buka dump saat game sudah jalan.";
            }
            else
            {
                const std::string dataPath = Il2cpp::getDataPath();
                const std::string pkg = Il2cpp::getPackageName();
                const std::string ver = Il2cpp::getGameVersion();
                if (dataPath.empty() || pkg.empty())
                {
                    st.phase = DumpState::Phase::Failed;
                    st.error = "data path / package kosong - tidak bisa menentukan lokasi file.";
                }
                else
                {
                    // No 256-char cap any more (T15: the old snprintf
                    // silently truncated long paths); std::string holds
                    // the full path.
                    st.path = dataPath + "/" + pkg + "_" + ver + ".cs";
                    // Drop any stale output first, so a failed dump
                    // cannot masquerade as the previous file (T3).
                    std::error_code ec;
                    std::filesystem::remove(st.path, ec);
                    {
                        std::lock_guard lock(st.mtx);
                        st.progressName.clear();
                        st.progressIndex = 0;
                        st.progressTotal = 0;
                    }
                    st.error.clear();
                    st.fileBytes = 0;
                    st.classCount = 0;
                    st.imageCount = 0;
                    st.phase = DumpState::Phase::Running;
                    const std::string outPath = st.path;
                    st.fut = std::async(std::launch::async, [outPath]
                                        {
                                            // `st` is function-static: it
                                            // needs no capture (capturing a
                                            // static only warns).
                                            il2cpp_dump(outPath.c_str(),
                                                        [](const char *name, int i, int size)
                                                        {
                                                            std::lock_guard lock(st.mtx);
                                                            st.progressName = name ? name : "";
                                                            st.progressIndex = i;
                                                            st.progressTotal = size;
                                                        });
                                        });
                }
            }
        }
    }

    struct Vec3
    {
        float x, y, z;
    };

    void GameObjects()
    {
        static std::vector<Il2CppObject *> GameObjects = []()
        {
            auto GO = Il2cpp::FindClass("UnityEngine.GameObject");
            return Il2cpp::GC::FindObjects(GO);
        }();
        static std::vector<Il2CppObject *> Transforms = []()
        {
            auto t = Il2cpp::FindClass("UnityEngine.Transform");
            return Il2cpp::GC::FindObjects(t);
        }();
        static Il2CppObject *cam = []()
        {
            auto Camera = Il2cpp::FindClass("UnityEngine.Camera");
            if (!Camera)
                return (Il2CppObject *)nullptr;
            auto cam = Camera->invoke_static_method<Il2CppObject *>("get_current");
            LOGPTR(cam);
            return cam;
        }();
        static MethodInfo *WorldToScreenPoint = []()
        {
            // public UnityEngine.Vector3 WorldToScreenPoint(UnityEngine.Vector3 position); // 0x28c04bc
            // AUDIT: cam may be null (no Camera class / get_current missing)
            // and getMethods("WorldToScreenPoint") may return fewer than 2
            // overloads — the old [1] index was unchecked (UB -> crash).
            if (!cam || !cam->klass)
                return (MethodInfo *)nullptr;
            auto methods = cam->klass->getMethods("WorldToScreenPoint");
            if (methods.size() < 2)
            {
                LOGE("GameObjects: WorldToScreenPoint overload not found (%zu methods)", methods.size());
                return (MethodInfo *)nullptr;
            }
            auto M = methods[1];
            LOGPTR(M);
            if (M)
                LOGPTR(M->methodPointer);
            return M;
        }();

        static MethodInfo *IsNativeObjectAlive = []()
        {
            // private static System.Boolean IsNativeObjectAlive(UnityEngine.Object o); // 0x28c8058
            auto UnityObject = Il2cpp::FindClass("UnityEngine.Object");
            if (!UnityObject)
                return (MethodInfo *)nullptr;
            return UnityObject->getMethod("IsNativeObjectAlive");
        }();

        // AUDIT: without a camera / WTS / IsAlive the loop below dereferenced
        // null MethodInfos on every frame. Show the count and stop here.
        if (!cam || !WorldToScreenPoint || !WorldToScreenPoint->methodPointer || !IsNativeObjectAlive ||
            !IsNativeObjectAlive->methodPointer)
        {
            ImGui::TextWrapped("GameObjects %zu (ESP unavailable: Camera/WorldToScreenPoint not found in this game)",
                        GameObjects.size());
            return;
        }
        ImGui::Text("GameObjects %zu", GameObjects.size());
        // if (ImGui::Button("CC"))
        // {
        // std::vector<Vec3> vecs;
        // for (auto go : GameObjects)
        // {
        //     auto transform = go->invoke_method<Il2CppObject *>("get_transform");
        //     auto position = transform->invoke_method<ValueType<Vec3>>("get_position");
        //     // auto screen = WorldToScreenPoint->invoke_static<Vec3>(cam, position);
        //     auto arrParam = new Il2CppObject *[1];
        //     arrParam[0] = position.box(Il2cpp::FindClass("UnityEngine.Vector3"));
        //     auto screenObj = Il2cpp::RuntimeInvokeConvertArgs(WorldToScreenPoint, cam, arrParam, 1);
        //     delete[] arrParam;
        //     auto screen = Il2cpp::GetUnboxedValue<Vec3>(screenObj);
        //     vecs.push_back(screen);
        //     // LOGD("%.2f %.2f %.2f | %.2f %.2f %.2f", position.value.x, position.value.y, position.value.z,
        //     // screen.x,
        //     //      screen.y, screen.z);
        // }
        // LOGD("%d", vecs.size());
        auto drawList = ImGui::GetForegroundDrawList();
        static auto center = ImVec2(ImGui::GetIO().DisplaySize.x / 2, ImGui::GetIO().DisplaySize.y / 2);
        for (auto go : GameObjects)
        {
            if (!go)
                continue;
            // AUDIT: the old code took IsNativeObjectAlive->methodPointer into
            // a raw function pointer BEFORE the null check above existed, and
            // called transform->invoke_method on a possibly-null transform
            // (destroyed GameObject) — both crashed. invoke_method is now
            // null-safe, but a null transform still means "skip this object".
            if (IsNativeObjectAlive->invoke_static<bool>(go) == false)
            {
                continue;
            }
            auto transform = go->invoke_method<Il2CppObject *>("get_transform");
            if (!transform)
                continue;
            auto position = transform->invoke_method<Vec3>("get_position");
            // LOGD("%.2f %.2f %.2f", position.x, position.y, position.z);
            auto screen = WorldToScreenPoint->invoke_static<Vec3>(cam, position);
            // static Vec3 (*WTS)(void *, Vec3) = (decltype(WTS))WorldToScreenPoint->methodPointer;
            // auto screen = WTS(cam, position);
            ImVec2 pos = ImVec2(screen.x, screen.y);
            drawList->AddLine(center, pos, IM_COL32(255, 50, 50, 255));

            // LOGD("%.2f %.2f %.2f | %.2f %.2f %.2f", position.x, position.y, position.z, screen.x, screen.y,
            //      screen.z);
        }
        // }
    }

    //-1 = Auto
    // 0 = Off
    // 1 = On
    bool ToggleHooker(MethodInfo *method, int state)
    {
        // AUDIT: method / methodPointer were dereferenced unchecked (oMap
        // lookup, printHex read, DobbyInstrument). A method without code
        // (abstract / uninflated generic) crashed the hook toggle.
        if (!method || !method->methodPointer)
        {
            LOGE("ToggleHooker: null method or methodPointer");
            return false;
        }
        bool patched = ClassesTab::oMap[method].bytes.empty() == false;
        if (patched)
        {
            LOGE("Can't hook while patched!");
            return false;
        }

        static auto printHex = [](void *ptr, int row = 1)
        {
            if (row < 1)
            {
                row = 1;
            }
            if (!IsMemoryReadable(ptr, (size_t)row * 16))
            {
                LOGE("printHex: address %p not readable, skipping", ptr);
                return;
            }
            for (int i = 0; i < row; i++)
            {
                char buffer[512]{0};
                std::span<uint8_t> bytes((uint8_t *)ptr + i * 16, 16);
                for (int j = 0; j < bytes.size(); j++)
                {
                    sprintf(buffer + j * 3, "%02X ", bytes[j]);
                }
                LOGD("%s", buffer);
            }
        };
        auto it = hookerMap.find(method->methodPointer);
        bool hooked = it != hookerMap.end();
#ifndef USE_FRIDA
        // AUDIT: this branch used to assign the undefined EnableHookerFrida /
        // DisableHookerFrida and its lambdas returned void where ToggleHooker
        // expects bool — a build without USE_FRIDA never compiled. Fixed to
        // use the Dobby lambdas and report success/failure.
        auto EnableHookerDobby = [&method]() -> bool
        {
            LOGD("%s", method->getName());
            printHex(method->methodPointer);
            if (!IsMemoryReadable(method->methodPointer, 8))
            {
                LOGE("EnableHooker: method code at %p not readable, refusing to hook", method->methodPointer);
                return false;
            }
            std::span<uint8_t> originalBytes((uint8_t *)method->methodPointer, (uint8_t *)method->methodPointer + 8);
    #ifdef __aarch64__
            constexpr std::array<uint8_t, 4> ret = {0xC0, 0x03, 0x5F, 0xD6};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), ret.begin(), ret.end());
    #else
            constexpr std::array<uint8_t, 4> bxLr = {0x1E, 0xFF, 0x2F, 0xE1};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), bxLr.begin(), bxLr.end());
    #endif
            auto shortFunction = it != originalBytes.end();
            if (shortFunction)
            {
                dobby_enable_near_branch_trampoline();
            }
            // 1E FF 2F E1 = bx lr
            bool ok = false;
            if (DobbyInstrument((void *)method->methodPointer, hookerHandler) == 0)
            {
                printHex(method->methodPointer);
                std::lock_guard guard(hookerMtx);
                hookerMap[method->methodPointer].hitCount = 0;
                hookerMap[method->methodPointer].method = method;
                ok = true;
            }
            else
            {
                LOGE("Failed to instrument %s", method->getName());
            }

            if (shortFunction)
            {
                dobby_disable_near_branch_trampoline();
            }
            return ok;
        };

        auto DisableHookerDobby = [&method]() -> bool
        {
            if (DobbyDestroy(method->methodPointer) == 0)
            {
                std::lock_guard guard(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return true;
            }
            else
            {
                LOGE("Failed to restore %s", method->getName());
                return false;
            }
        };
        auto EnableHooker = EnableHookerDobby;
        auto DisableHooker = DisableHookerDobby;
#else
        auto EnableHookerFrida = [&method]()
        {
            bool result = true;
            LOGD("%s", method->getName());
            printHex(method->methodPointer);
            if (!IsMemoryReadable(method->methodPointer, 8))
            {
                LOGE("EnableHooker: method code at %p not readable, refusing to hook", method->methodPointer);
                return false;
            }
            std::span<uint8_t> originalBytes((uint8_t *)method->methodPointer, (uint8_t *)method->methodPointer + 8);
    #ifdef __aarch64__
            constexpr std::array<uint8_t, 4> ret = {0xC0, 0x03, 0x5F, 0xD6};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), ret.begin(), ret.end());
    #else
            constexpr std::array<uint8_t, 4> bxLr = {0x1E, 0xFF, 0x2F, 0xE1};
            auto it = std::search(originalBytes.begin(), originalBytes.end(), bxLr.begin(), bxLr.end());
    #endif
            auto shortFunction = it != originalBytes.end();
            if (shortFunction)
            {
                LOGD("Short function");
            }
            std::lock_guard guard(hookerMtx);
            hookerMap[method->methodPointer].hitCount = 0;
            hookerMap[method->methodPointer].method = method;
            if (!Frida::Trace(method, &hookerMap[method->methodPointer]))
            {
                hookerMap.erase(method->methodPointer);
                LOGE("Failed to instrument %s", method->getName());
                result = false;
            }
            printHex(method->methodPointer);
            return result;
        };

        auto DisableHookerFrida = [&method]
        {
            if (Frida::Untrace(method))
            {
                std::lock_guard guard(hookerMtx);
                hookerMap.erase(method->methodPointer);
                return true;
            }
            LOGE("Failed to restore %s", method->getName());
            return false;
        };
        auto EnableHooker = EnableHookerFrida;
        auto DisableHooker = DisableHookerFrida;
#endif

        if (state == -1)
        {
            if (!hooked)
            {
                return EnableHooker();
            }
            else
            {
                return DisableHooker();
            }
        }
        else if (state == 0)
        {
            if (hooked)
            {
                return DisableHooker();
            }
        }
        else if (state == 1)
        {
            if (!hooked)
            {
                return EnableHooker();
            }
        }
        return false;
    }
} // namespace Tool
