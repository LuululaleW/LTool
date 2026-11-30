#include "Tool.h"
#include "Il2cpp/Il2cpp.h"
#include "Tool/Frida.h"
#include "Tool/Keyboard.h"
#include "Tool/Util.h"
#include "imgui/imgui.h"
#include <future>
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

    void Draw()
    {
        [[maybe_unused]] static auto _ = []
        {
            CalculateSomething();
            return true;
        }();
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

    void Dumper()
    {
        static std::string currentDump = "";
        if (!currentDump.empty())
        {
            ImGui::Text("Dumping %s", currentDump.c_str());
        }

        static bool dumping = false;
        if (ImGui::Button("DUMP"))
        {
            if (dumping)
            {
                currentDump = "are in progress or finished!";
            }
            dumping = true;
        }
        if (dumping)
        {

            static char outFile[256];
            // AUDIT: sprintf could overflow outFile when the data path /
            // package / version strings are long. snprintf truncates safely.
            snprintf(outFile, sizeof(outFile), "%s/%s_%s.cs", Il2cpp::getDataPath().c_str(),
                     Il2cpp::getPackageName().c_str(), Il2cpp::getGameVersion().c_str());
            static bool dumped = false;
            static std::future<void> dump =
                std::async(std::launch::async,
                           [] { il2cpp_dump(outFile, [](const char *name, int i, int size) { currentDump = name; }); });
            if (!dumped && dump.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                currentDump = "Done";
                dumped = true;
            }
            if (dumped)
            {
                if (ImGui::Button("Copy path"))
                {
                    Keyboard::Open(outFile, nullptr);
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
            ImGui::Text("GameObjects %zu (ESP unavailable: Camera/WorldToScreenPoint not found in this game)",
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
