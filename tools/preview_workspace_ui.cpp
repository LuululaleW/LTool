// Offline layout fixture. No Android, IL2CPP, game data or provider calls.
#include "Tool/WorkspaceUI.h"
#include "Includes/Roboto-Regular.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
void Raster(const char *path, int width, int height) {
    unsigned char *atlas=nullptr; int aw=0,ah=0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&atlas,&aw,&ah);
    std::vector<unsigned char> pixels(static_cast<size_t>(width)*height*3,7);
    auto *data=ImGui::GetDrawData();
    for(int n=0;n<data->CmdListsCount;++n) {
        const auto *list=data->CmdLists[n];
        for(const auto &cmd:list->CmdBuffer) {
            if(cmd.UserCallback) continue;
            for(unsigned int k=0;k<cmd.ElemCount;k+=3) {
                const auto &a=list->VtxBuffer[list->IdxBuffer[cmd.IdxOffset+k]+cmd.VtxOffset];
                const auto &b=list->VtxBuffer[list->IdxBuffer[cmd.IdxOffset+k+1]+cmd.VtxOffset];
                const auto &c=list->VtxBuffer[list->IdxBuffer[cmd.IdxOffset+k+2]+cmd.VtxOffset];
                float det=(b.pos.y-c.pos.y)*(a.pos.x-c.pos.x)+(c.pos.x-b.pos.x)*(a.pos.y-c.pos.y);
                if(std::abs(det)<.0001f) continue;
                int x0=std::max({0,int(std::floor(std::min({a.pos.x,b.pos.x,c.pos.x}))),int(std::ceil(cmd.ClipRect.x))});
                int x1=std::min({width,int(std::ceil(std::max({a.pos.x,b.pos.x,c.pos.x}))),int(cmd.ClipRect.z)});
                int y0=std::max({0,int(std::floor(std::min({a.pos.y,b.pos.y,c.pos.y}))),int(std::ceil(cmd.ClipRect.y))});
                int y1=std::min({height,int(std::ceil(std::max({a.pos.y,b.pos.y,c.pos.y}))),int(cmd.ClipRect.w)});
                for(int y=y0;y<y1;++y) for(int x=x0;x<x1;++x) {
                    float wa=((b.pos.y-c.pos.y)*(x+.5f-c.pos.x)+(c.pos.x-b.pos.x)*(y+.5f-c.pos.y))/det;
                    float wb=((c.pos.y-a.pos.y)*(x+.5f-c.pos.x)+(a.pos.x-c.pos.x)*(y+.5f-c.pos.y))/det;
                    float wc=1-wa-wb;
                    if(wa<0 || wb<0 || wc<0) continue;
                    int u=std::clamp(int((wa*a.uv.x+wb*b.uv.x+wc*c.uv.x)*aw),0,aw-1);
                    int v=std::clamp(int((wa*a.uv.y+wb*b.uv.y+wc*c.uv.y)*ah),0,ah-1);
                    float alpha=((wa*(a.col>>24)+wb*(b.col>>24)+wc*(c.col>>24))/255.f)*atlas[(v*aw+u)*4+3]/255.f;
                    for(int channel=0;channel<3;++channel) {
                        float color=wa*((a.col>>(8*channel))&255)+wb*((b.col>>(8*channel))&255)+wc*((c.col>>(8*channel))&255);
                        auto &out=pixels[(static_cast<size_t>(y)*width+x)*3+channel];
                        out=static_cast<unsigned char>(color*alpha+out*(1-alpha));
                    }
                }
            }
        }
    }
    auto *file=std::fopen(path,"wb"); assert(file);
    std::fprintf(file,"P6\n%d %d\n255\n",width,height);
    assert(std::fwrite(pixels.data(),1,pixels.size(),file)==pixels.size()); std::fclose(file);
}
void Inspector() {
    WorkspaceUI::Heading("INSPECTOR","ExampleClass / offline layout fixture");
    ImGui::Button("Inspect objects"); WorkspaceUI::NextControl(ImGui::GetFontSize()*8); ImGui::Button("Trace all");
    ImGui::Separator(); ImGui::CollapsingHeader("Static fields");
    if(ImGui::CollapsingHeader("String GetDescription()",ImGuiTreeNodeFlags_DefaultOpen)) {
        if(ImGui::BeginTabBar("Method",ImGuiTabBarFlags_FittingPolicyScroll)) {
            for(auto *name:{"Caller","Patcher","Tracer","Hooker","C++ Code","Hex Viewer","Assembly"})
                if(ImGui::BeginTabItem(name)) { ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        ImGui::TextUnformatted("ExampleClass this"); ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##Object","Choose an instance")) { ImGui::Selectable("Fixture object"); ImGui::EndCombo(); }
        ImGui::Button("Call"); WorkspaceUI::NextControl(ImGui::GetFontSize()*15); ImGui::Button("Call in main thread");
        ImGui::TextWrapped("A long result wraps within the inspector card instead of covering the next pane.");
    }
}
void Fixture(bool chat) {
    auto display=ImGui::GetIO().DisplaySize;
    ImVec2 pos={12,12},size={display.x-24,display.y-24}; WorkspaceUI::FitWindow(display,pos,size);
    assert(pos.x>=0 && pos.y>=0 && pos.x+size.x<=display.x && pos.y+size.y<=display.y);
    ImGui::SetNextWindowPos(pos); ImGui::SetNextWindowSize(size);
    ImGui::Begin("LibTool AI 0.3.8 / offline preview",nullptr,ImGuiWindowFlags_NoResize);
    ImGui::TextColored({.42f,.72f,1,1},"LIBTOOL AI / 0.3.8");
    WorkspaceUI::NextControl(ImGui::GetFontSize()*12); ImGui::TextDisabled("Unity workspace");
    WorkspaceUI::NextControl(ImGui::GetFontSize()*7); ImGui::SmallButton("Fixed");
    if(ImGui::BeginTabBar("Nav",ImGuiTabBarFlags_FittingPolicyScroll)) {
        const char *names[]={"Tools","Scripting","Explorer","Patches","Trace","Strings","Dumper","AI","Settings"};
        for(int i=0;i<9;++i) {
            if(WorkspaceUI::BeginNavTab(names[i],static_cast<WorkspaceUI::Icon>(i),i==(chat?7:0)?ImGuiTabItemFlags_SetSelected:0)) {
                if(chat) {
                    if(ImGui::BeginTabBar("AI")) { if(ImGui::BeginTabItem("Chat")) {
                        WorkspaceUI::BeginCard("Chat"); ImGui::Button("New chat"); WorkspaceUI::NextControl(ImGui::GetFontSize()*15); ImGui::Button("Saved chats");
                        ImGui::BeginChild("Conversation",{0,-ImGui::GetFrameHeightWithSpacing()*4},ImGuiChildFlags_Border);
                        WorkspaceUI::BeginBubble("User","user",true); ImGui::TextWrapped("List loaded assembly images and explain the next action."); WorkspaceUI::EndBubble();
                        WorkspaceUI::BeginBubble("Assistant","assistant",false); ImGui::TextWrapped("This is an offline visual fixture. Native production code uses the real provider history and runtime actions."); WorkspaceUI::EndBubble();
                        ImGui::EndChild(); static char prompt[256]=""; ImGui::InputTextMultiline("##Prompt",prompt,sizeof(prompt),{-1,ImGui::GetFrameHeight()*2}); ImGui::Button("Send"); ImGui::SameLine(); ImGui::Button("Stop");
                        WorkspaceUI::EndCard(); ImGui::EndTabItem(); }
                        if(ImGui::BeginTabItem("Connection & tools")) ImGui::EndTabItem();
                        ImGui::EndTabBar(); }
                } else {
                    bool split=WorkspaceUI::UseSplit(ImGui::GetContentRegionAvail().x);
                    bool table=split && ImGui::BeginTable("Browser",2,ImGuiTableFlags_Resizable|ImGuiTableFlags_BordersInnerV);
                    if(table) { ImGui::TableSetupColumn("Classes",ImGuiTableColumnFlags_WidthStretch,.4f); ImGui::TableSetupColumn("Inspector",ImGuiTableColumnFlags_WidthStretch,.6f); ImGui::TableNextRow(); ImGui::TableNextColumn(); }
                    WorkspaceUI::BeginCard("Classes"); WorkspaceUI::Heading("CLASSES");
                    ImGui::SetNextItemWidth(-1); if(ImGui::BeginCombo("##Image","Assembly-CSharp.dll")) ImGui::EndCombo();
                    static bool all=false; ImGui::Checkbox("All images",&all); static char search[256]=""; ImGui::SetNextItemWidth(-1); ImGui::InputTextWithHint("##Filter","Filter classes / methods / fields",search,sizeof(search));
                    ImGui::TextUnformatted("Matches: 8 of 1711"); ImGui::Checkbox("Show all classes",&all);
                    ImGui::Button("Filter Options"); WorkspaceUI::NextControl(ImGui::GetFontSize()*8); ImGui::Button("Trace all");
                    ImGui::Checkbox("Split layout",&split);
                    if(!table) ImGui::Button("Open inspector",{-1,0});
                    ImGui::Separator(); ImGui::BeginChild("List");
                    for(auto *name:{"<Module>","ExampleClass","GameManager","CharacterData","Inventory","SceneController","Settings","UIController"}) ImGui::Selectable(name);
                    ImGui::EndChild(); WorkspaceUI::EndCard();
                    if(table) { ImGui::TableNextColumn(); WorkspaceUI::BeginCard("Inspector"); Inspector(); WorkspaceUI::EndCard(); ImGui::EndTable(); }
                }
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
}
int main(int argc,char **argv) {
    if(argc!=6) return 2;
    int width=std::atoi(argv[1]),height=std::atoi(argv[2]); float font=std::atof(argv[3]);
    ImGui::CreateContext(); auto &io=ImGui::GetIO(); io.IniFilename=nullptr; io.LogFilename=nullptr;
    io.DisplaySize={float(width),float(height)}; io.DeltaTime=1.f/60;
    ImFontConfig config; config.FontDataOwnedByAtlas=false;
    io.Fonts->AddFontFromMemoryTTF(Roboto_Regular,sizeof(Roboto_Regular),font,&config,io.Fonts->GetGlyphRangesVietnamese());
    unsigned char *pixels; int w,h; io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h); io.Fonts->SetTexID((ImTextureID)1);
    WorkspaceUI::ApplyTheme();
    for(int i=0;i<4;++i) { ImGui::NewFrame(); Fixture(std::atoi(argv[4])!=0); ImGui::Render(); }
    Raster(argv[5],width,height); ImGui::DestroyContext();
    std::printf("PASS native ImGui layout %dx%d font %.0f\n",width,height,font);
}
