#include "Apps/Studio/Panels.hpp"
#include "Apps/Studio/Platform.hpp"
#include "Apps/Offscreen.hpp"
#include <imgui_internal.h>
#include <chrono>
#include <iostream>

using namespace haniya;
using namespace haniya::studio;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct TestUI {
    Platform platform;
    Session session;
    Panels panels;
    Gizmo gizmo;
    Target view;
    bool playing = false, closing = false;
    explicit TestUI(const fs::path& file) : session(file), panels(file) {
        panels.layout.professional = true;
    }
    Action frame() {
        platform.begin(true);
        auto result = panels.draw(session,view.texture.texture,gizmo,playing,false,0,closing);
        BeginDrawing();
        platform.render();
        EndDrawing();
        return result;
    }
    void settle() { for (int i=0;i<4;++i) frame(); }
    Action click(float x,float y,int button = 0) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(x,y);
        frame();
        io.AddMouseButtonEvent(button,true);
        auto down = frame();
        io.AddMouseButtonEvent(button,false);
        auto up = frame();
        return up.op == Op::None ? down : up;
    }
    Action key(ImGuiKey k, bool ctrl=false) {
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl,ctrl);
        io.AddKeyEvent(k,true);
        auto action = frame();
        io.AddKeyEvent(k,false);
        io.AddKeyEvent(ImGuiMod_Ctrl,false);
        frame();
        return action;
    }
};

int main(int argc, char** argv) try {
    CHECK(argc==2);
    Window window("HaniyaEngine",true,canvasW,canvasH);
    const auto file = fs::temp_directory_path() / ("haniya-layout-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".json");
    float restoredWidth = 0;
    {
        TestUI ui(argv[1]);
        CHECK(!Layout{}.professional);
        ui.panels.layout.professional=false;
        ui.session.select("");
        ui.panels.demoLength=300;
        ui.settle();
        const auto area = ui.panels.view;
        CHECK(area.size.x > canvasW*.95f && area.size.y > canvasH*.85f);
        CHECK(!ImGui::FindWindowByName("Inspector"));
        CHECK(ui.click(canvasW/2,29).op==Op::Play);
        CHECK(ui.click(canvasW-90,29).op==Op::Mode);
        CHECK(ui.key(ImGuiKey_F9).op==Op::Mode);
        CHECK(ui.click(68,canvasH-31).op==Op::Demo);
        const auto seek = ui.click(600,canvasH-31);
        CHECK(seek.op==Op::Seek && seek.changes.at("tick")>0 && seek.changes.at("tick")<300);
        ui.panels.demo=true;
        ui.playing=true;
        CHECK(ui.click(canvasW/2,29).op==Op::Takeover);
        ui.playing=ui.panels.demo=false;
        ui.session.select("tower");
        const float left = canvasW/2-276;
        CHECK(ui.click(left+61,canvasH-31).changes.contains("size"));
        CHECK(ui.click(left+109,canvasH-31).changes.contains("rotation"));
        CHECK(ui.click(left+300,canvasH-31).op==Op::Clone);
        CHECK(ui.click(left+394,canvasH-31).op==Op::Delete);
        CHECK(ui.click(canvasW-62,canvasH-31).op==Op::Select);
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(410,260);
        ui.frame();
        io.AddMouseButtonEvent(0,true);
        ui.frame();
        CHECK(ui.panels.view.hovered && !ui.panels.blocked);
        io.AddMouseButtonEvent(0,false);
        ui.frame();
        ui.session.select("");
        ui.click(canvasW-90,canvasH-31);
        CHECK(ui.panels.annotation.active());
        ui.settle();
        auto pointer = [&](float x, float y) {
            io.AddMousePosEvent(area.origin.x+x*area.size.x/width,area.origin.y+y*area.size.y/height);
            ui.frame();
        };
        pointer(395,90);
        io.AddMouseButtonEvent(0,true);
        ui.frame();
        pointer(480,90);
        pointer(480,130);
        pointer(395,130);
        io.AddMouseButtonEvent(0,false);
        ui.settle();
        CHECK(ui.panels.blocked);
        io.AddInputCharactersUTF8("Blue roof only");
        ui.settle();
        auto note = ui.click(canvasW/2+448,canvasH-30);
        CHECK(note.op==Op::SubmitNote && note.value=="Blue roof only");
        CHECK(note.changes.at("polygon").size()==4);
        CHECK(std::abs(note.changes["polygon"][0][0].get<int>()-395)<=1);
        ui.panels.annotation.sent();
        CHECK(!ui.panels.annotation.active());
    }
    {
        TestUI ui(argv[1]);
        ui.settle();
        const auto v = ui.panels.view;
        CHECK(v.size.x > 500 && v.size.y > 280);
        auto center = v.pixel({v.origin.x+v.size.x*.5f,v.origin.y+v.size.y*.5f});
        CHECK(center.x == 480 && center.y == 270);
        for (const auto* name : Layout::names) {
            const auto* pane = ImGui::FindWindowByName(name);
            CHECK(pane && pane->DockId && pane->Size.x > 100 && pane->Size.y > 100);
        }
        const float y = ImGui::FindWindowByName("##Toolbar")->Pos.y+16;
        CHECK(ui.click(18,y).op==Op::None);
        ui.session.add("rect");
        CHECK(ui.click(18,y).op==Op::Save);
        CHECK(ui.click(48,y).op==Op::Undo);
        CHECK(ui.click(194,y).op==Op::Rotate);
        CHECK(ui.click(222,y).op==Op::Resize);
        CHECK(ui.click(canvasW/2-30,y).op==Op::Play);
        ui.playing=true;
        CHECK(ui.click(18,y).op==Op::None);
        CHECK(ui.click(canvasW/2,y).op==Op::Pause);
        ui.playing=false;
        CHECK(ui.key(ImGuiKey_D,true).op==Op::Clone);
        CHECK(ui.key(ImGuiKey_Z,true).op==Op::Undo);
        CHECK(ui.key(ImGuiKey_T).op==Op::Resize);
        // A drag previews continuously but emits one property operation on release.
        const auto inspectorPos = ImGui::FindWindowByName("Inspector")->Pos;
        auto& io = ImGui::GetIO();
        const auto x = inspectorPos.x+130, field = inspectorPos.y+151;
        io.AddMousePosEvent(x,field);
        ui.frame();
        io.AddMouseButtonEvent(0,true);
        ui.frame();
        CHECK(ImGui::IsAnyItemActive());
        io.AddMousePosEvent(x+9,field);
        ui.frame();
        io.AddMousePosEvent(x+22,field);
        CHECK(ui.frame().op == Op::None);
        if (!ui.panels.preview) std::cerr << "Drag at " << x << "," << field << " active="
            << ImGui::GetActiveID() << " movement=" << io.MouseDelta.x << "\n";
        CHECK(ui.panels.preview);
        CHECK(ui.panels.preview->entities.back().position[0] != ui.session.selection()->position[0]);
        io.AddMouseButtonEvent(0,false);
        const auto change = ui.frame();
        CHECK(change.op == Op::Change && change.changes.contains("position"));
        CHECK(!ui.panels.preview);
        ui.settle();
        ui.key(ImGuiKey_Space,true);
        ui.settle();
        CHECK(ui.panels.layout.maximized && ui.panels.view.size.x > v.size.x);
        ui.key(ImGuiKey_Space,true);
        ui.settle();
        CHECK(!ui.panels.layout.maximized);
        auto pos = ImGui::FindWindowByName("Hierarchy")->Pos;
        ui.click(pos.x+45,pos.y+42);
        ui.settle();
        CHECK(ui.panels.blocked);
        CHECK(ui.key(ImGuiKey_Delete).op==Op::None);
        CHECK(ui.key(ImGuiKey_R).op==Op::None);
        ui.key(ImGuiKey_Escape);
        ui.click(pos.x+60,pos.y+96,1);
        CHECK(ui.panels.blocked);
        ui.key(ImGuiKey_Escape);
        ui.settle();
        // Drag a real docking splitter, then reconstruct the workspace in a new context.
        const auto* tree = ImGui::FindWindowByName("Hierarchy");
        const float original = tree->Size.x;
        const float splitter = tree->Pos.x + original + 1;
        io.AddMousePosEvent(splitter,tree->Pos.y+238);
        ui.settle();
        io.AddMouseButtonEvent(0,true);
        ui.frame();
        io.AddMousePosEvent(splitter+52,tree->Pos.y+238);
        ui.settle();
        io.AddMouseButtonEvent(0,false);
        ui.settle();
        restoredWidth = tree->Size.x;
        CHECK(restoredWidth > original+30);
        ui.panels.layout.visible[Layout::Console]=false;
        ui.settle();
        ui.panels.layout.store(file);
        CHECK(fs::file_size(file)>100);
    }
    {
        TestUI ui(argv[1]);
        CHECK(ui.panels.layout.load(file));
        CHECK(ui.panels.layout.professional);
        ui.settle();
        CHECK(!ui.panels.layout.visible[Layout::Console]);
        CHECK(std::abs(ImGui::FindWindowByName("Hierarchy")->Size.x-restoredWidth)<3);
        ui.panels.layout.reset=true;
        ui.settle();
        CHECK(ui.panels.layout.visible[Layout::Console]);
        ui.closing=true;
        ui.settle();
        CHECK(ui.panels.blocked);
        CHECK(ui.key(ImGuiKey_Escape).op == Op::Cancel);
    }
    {
        TestUI ui(fs::path(argv[1]).parent_path()/"Orchard.json");
        ui.settle();
        const auto area = ui.panels.view;
        auto& io = ImGui::GetIO();
        const ImVec2 at{area.origin.x + 204,area.origin.y + 113};
        io.AddMousePosEvent(at.x,at.y);
        ui.frame();
        io.AddMouseWheelEvent(0,1);
        ui.frame();
        CHECK(ui.panels.view.size.x > area.size.x);
        CHECK(std::abs(ui.panels.view.pixel(at).x-area.pixel(at).x) < .01f);
        CHECK(std::abs(ui.panels.view.pixel(at).y-area.pixel(at).y) < .01f);
        ui.key(ImGuiKey_Home);
        ui.settle();
        CHECK(ui.panels.view.size.x == area.size.x && !ui.session.dirty());
    }
    fs::remove(file);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
