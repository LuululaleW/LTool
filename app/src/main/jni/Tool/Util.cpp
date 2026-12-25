#include "Util.h"
#include "Il2cpp/Il2cpp.h"
#include <cctype>
#include <cstring>
#include <sstream>
#include <string_view>
#include "imgui//imgui_internal.h"

namespace Util
{
    namespace
    {
    std::string_view TrimAscii(std::string_view sv)
    {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
            sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
            sv.remove_suffix(1);
        return sv;
    }

    std::string ShortenTypeName(std::string_view sv)
    {
        sv = TrimAscii(sv);
        if (sv.empty())
            return "<unknown>";

        size_t lt = sv.find('<');
        if (lt == std::string_view::npos)
        {
            size_t dot = sv.rfind('.');
            return dot == std::string_view::npos ? std::string(sv) : std::string(sv.substr(dot + 1));
        }

        int depth = 0;
        size_t gt = std::string_view::npos;
        for (size_t i = lt; i < sv.size(); ++i)
        {
            if (sv[i] == '<')
                ++depth;
            else if (sv[i] == '>')
            {
                --depth;
                if (depth == 0)
                {
                    gt = i;
                    break;
                }
            }
        }
        if (gt == std::string_view::npos)
        {
            size_t dot = sv.rfind('.', lt);
            return dot == std::string_view::npos ? std::string(sv) : std::string(sv.substr(dot + 1));
        }

        std::string out = ShortenTypeName(sv.substr(0, lt));
        out += '<';
        std::string_view args = sv.substr(lt + 1, gt - lt - 1);
        int argAngle = 0, argBracket = 0;
        size_t start = 0;
        bool firstArg = true;
        for (size_t i = 0; i <= args.size(); ++i)
        {
            bool atEnd = (i == args.size());
            char ch = atEnd ? ',' : args[i];
            if (!atEnd)
            {
                if (ch == '<') ++argAngle;
                else if (ch == '>' && argAngle > 0) --argAngle;
                else if (ch == '[' || ch == '(') ++argBracket;
                else if ((ch == ']' || ch == ')') && argBracket > 0) --argBracket;
            }
            if (atEnd || (ch == ',' && argAngle == 0 && argBracket == 0))
            {
                if (!firstArg)
                    out += ", ";
                out += ShortenTypeName(args.substr(start, i - start));
                firstArg = false;
                start = i + 1;
            }
        }
        out += '>';
        out.append(sv.substr(gt + 1));
        return out;
    }
    } // namespace

    // https://stackoverflow.com/a/2328191
    void prependStringToBuffer(char *buffer, const char *string)
    {
        size_t string_length = strlen(string);
        size_t buffer_length = strlen(buffer);
        memmove(buffer + string_length, buffer, buffer_length + 1);
        memcpy(buffer, string, string_length);
    }

    std::string extractClassNameFromTypename(const char *typeName)
    {
        if (!typeName || !*typeName)
            return "<unknown>";
        return ShortenTypeName(typeName);
    }

    std::string extractTypeName(Il2CppType *type)
    {
        if (!type)
            return "<unknown>";
        return extractClassNameFromTypename(type->getName());
    }

    FileWriter::FileWriter(const std::string &fileName)
    {
        static auto path = Il2cpp::getDataPath();
        this->fileName = path + "/" + fileName;
        this->open();
    }

    void FileWriter::init(const std::string &fileName)
    {
        static auto path = Il2cpp::getDataPath();
        this->fileName = path + "/" + fileName;
    }

    void FileWriter::open()
    {
        fileStream.open(this->fileName);
    }

    void FileWriter::write(const char *data)
    {
        fileStream << data;
        fileStream << std::endl;
    }

    bool FileWriter::exists()
    {
        return fileStream.is_open();
    }

    FileWriter::~FileWriter()
    {
        fileStream.close();
    }
    FileReader::FileReader(const std::string &fileName)
    {
        static auto path = Il2cpp::getDataPath();
        this->fileName = path + "/" + fileName;
        fileStream.open(this->fileName);
    }

    std::string FileReader::read()
    {
        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        return buffer.str();
    }

    bool FileReader::exists()
    {
        return fileStream.is_open();
    }

    FileReader::~FileReader()
    {
        fileStream.close();
    }

} // namespace Util

namespace ImGui
{
    void ScrollWhenDraggingOnVoid_Internal(const ImVec2 &delta, ImGuiMouseButton mouse_button)
    {
        ImGuiContext &g = *ImGui::GetCurrentContext();
        ImGuiWindow *window = g.CurrentWindow;
        if (!window->DC.NavWindowHasScrollY)
        {
            return;
        }
        bool hovered = false;
        bool held = false;
        ImGuiID id = window->GetID("##scrolldraggingoverlay");
        ImGui::KeepAliveID(id);
        ImGuiButtonFlags button_flags = (mouse_button == 0)   ? ImGuiButtonFlags_MouseButtonLeft
                                        : (mouse_button == 1) ? ImGuiButtonFlags_MouseButtonRight
                                                              : ImGuiButtonFlags_MouseButtonMiddle;
        if (g.HoveredId == 0) // If nothing hovered so far in the frame (not same as IsAnyItemHovered()!)
            ImGui::ButtonBehavior(window->Rect(), id, &hovered, &held, button_flags);
        if (held && delta.x != 0.0f)
            ImGui::SetScrollX(window, window->Scroll.x + delta.x);
        if (held && delta.y != 0.0f)
            ImGui::SetScrollY(window, window->Scroll.y + delta.y);
    }
    void ScrollWhenDraggingOnVoid()
    {
        ImVec2 mouse_delta = ImGui::GetIO().MouseDelta;
        ScrollWhenDraggingOnVoid_Internal(ImVec2(0.0f, -mouse_delta.y), ImGuiMouseButton_Left);
    }

    bool IsItemHeld(float holdTime)
    {
        ImGuiContext &g = *GImGui;
        if (ImGui::IsItemActive())
        {
            if (g.HoveredIdTimer >= holdTime)
            {
                return true;
            }
        }
        return false;
    }

    void FpsGraph_Internal(const char *label, const std::vector<float> &fpsBuffer, const ImVec2 &graphSize)
    {
        static float dt = 0.f;
        static float currentFps = 0.f;
        dt += ImGui::GetIO().DeltaTime;
        if (dt >= .5f)
        {
            currentFps = 1.f / ImGui::GetIO().DeltaTime;
            dt = 0.f;
        }
        ImGui::Text("FPS %.1f", currentFps);
        PlotLines(label, fpsBuffer.data(), static_cast<int>(fpsBuffer.size()), 0, NULL, 0.0f, FLT_MAX, graphSize);
    }

    class FpsTracker
    {
      public:
        FpsTracker() : bufferSize(100), currentFrame(0)
        {
            fpsBuffer.resize(bufferSize, 0.0f);
        }

        void update(float deltaTime)
        {
            fpsBuffer[currentFrame] = 1.0f / deltaTime;
            currentFrame = (currentFrame + 1) % bufferSize;
        }

        const std::vector<float> &getFpsBuffer() const
        {
            return fpsBuffer;
        }

      private:
        int bufferSize;
        int currentFrame;
        std::vector<float> fpsBuffer;
    };

    FpsTracker fpsTracker;
    void FpsGraph()
    {
        fpsTracker.update(ImGui::GetIO().DeltaTime);
        ImGui::FpsGraph_Internal("FPS", fpsTracker.getFpsBuffer());
    }
} // namespace ImGui
