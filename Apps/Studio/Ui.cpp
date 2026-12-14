#include "Ui.hpp"
#include <cmath>

namespace haniya::studio::ui {
void style() {
    auto& s = ImGui::GetStyle();
    s.WindowPadding = {8,7};
    s.FramePadding = {5,3};
    s.CellPadding = {4,2};
    s.ItemSpacing = {6,4};
    s.ItemInnerSpacing = {4,3};
    s.IndentSpacing = 15;
    s.ScrollbarSize = 11;
    s.GrabMinSize = 9;
    s.WindowBorderSize = s.PopupBorderSize = s.ChildBorderSize = 1;
    s.FrameBorderSize = s.TabBorderSize = 0;
    s.WindowRounding = s.ChildRounding = s.TabRounding = 0;
    s.FrameRounding = s.GrabRounding = s.PopupRounding = 2;
    s.ScrollbarRounding = 2;
    s.DockingSeparatorSize = 3;
    s.WindowMinSize = {144,84};
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.TabCloseButtonMinWidthSelected = s.TabCloseButtonMinWidthUnselected = 0;
    s.DisabledAlpha = .42f;
    auto set = [&](ImGuiCol slot, ImU32 value) { s.Colors[slot] = ImGui::ColorConvertU32ToFloat4(value); };
    set(ImGuiCol_Text,text);
    set(ImGuiCol_TextDisabled,muted);
    set(ImGuiCol_WindowBg,base);
    set(ImGuiCol_ChildBg,0);
    set(ImGuiCol_PopupBg,raised);
    set(ImGuiCol_Border,border);
    set(ImGuiCol_BorderShadow,0);
    set(ImGuiCol_FrameBg,field);
    set(ImGuiCol_FrameBgHovered,IM_COL32(48,56,66,255));
    set(ImGuiCol_FrameBgActive,IM_COL32(45,62,83,255));
    set(ImGuiCol_MenuBarBg,IM_COL32(34,36,40,255));
    set(ImGuiCol_TitleBg,field);
    set(ImGuiCol_TitleBgActive,raised);
    set(ImGuiCol_TitleBgCollapsed,field);
    set(ImGuiCol_Button,IM_COL32(56,60,68,255));
    set(ImGuiCol_ButtonHovered,hovered);
    set(ImGuiCol_ButtonActive,selected);
    set(ImGuiCol_Header,IM_COL32(51,55,61,255));
    set(ImGuiCol_HeaderHovered,hovered);
    set(ImGuiCol_HeaderActive,selected);
    set(ImGuiCol_Separator,border);
    set(ImGuiCol_SeparatorHovered,accent);
    set(ImGuiCol_SeparatorActive,blue);
    set(ImGuiCol_CheckMark,accent);
    set(ImGuiCol_SliderGrab,accent);
    set(ImGuiCol_Tab,field);
    set(ImGuiCol_TabDimmed,field);
    set(ImGuiCol_TabHovered,hovered);
    set(ImGuiCol_TabSelected,base);
    set(ImGuiCol_TabDimmedSelected,base);
    set(ImGuiCol_TabSelectedOverline,accent);
    set(ImGuiCol_TabDimmedSelectedOverline,IM_COL32(94,102,115,255));
    set(ImGuiCol_TableHeaderBg,raised);
    set(ImGuiCol_TableBorderStrong,border);
    set(ImGuiCol_TableBorderLight,raised);
    set(ImGuiCol_ScrollbarBg,0);
    set(ImGuiCol_ScrollbarGrab,IM_COL32(76,80,90,255));
    set(ImGuiCol_ScrollbarGrabHovered,muted);
    set(ImGuiCol_ScrollbarGrabActive,muted);
    set(ImGuiCol_DockingEmptyBg,field);
    set(ImGuiCol_DockingPreview,IM_COL32(84,144,226,116));
    set(ImGuiCol_DragDropTarget,accent);
    set(ImGuiCol_ResizeGrip,0);
}

void chevron(ImVec2 center, bool open, ImU32 color) {
    auto* d = ImGui::GetWindowDrawList();
    const auto [x,y] = center;
    if (open) {
        d->PathLineTo({x-3.5f,y-1.5f}); d->PathLineTo({x,y+2}); d->PathLineTo({x+3.5f,y-1.5f});
    } else {
        d->PathLineTo({x-1.5f,y-3.5f}); d->PathLineTo({x+2,y}); d->PathLineTo({x-1.5f,y+3.5f});
    }
    d->PathStroke(color,0,1.5f);
}

bool fold(const char* name) {
    const auto id = ImGui::GetID(name);
    auto* storage = ImGui::GetStateStorage();
    bool open = storage->GetBool(id,true);
    const auto pos = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable(name,false,ImGuiSelectableFlags_NoAutoClosePopups,{0,24})) {
        open = !open;
        storage->SetBool(id,open);
    }
    auto* d = ImGui::GetWindowDrawList();
    const auto end = ImGui::GetItemRectMax();
    d->AddRectFilled({pos.x-2,pos.y},{end.x,pos.y+24},ImGui::IsItemHovered() ? hovered : raised);
    chevron({pos.x+10,pos.y+12},open);
    d->AddText({pos.x+23,pos.y+3},text,name);
    return open;
}

bool combo(const char* id, const char* current) {
    const auto p = ImGui::GetCursorScreenPos();
    const auto w = ImGui::CalcItemWidth();
    auto* parent = ImGui::GetWindowDrawList();
    const bool expanded = ImGui::BeginCombo(id,current,ImGuiComboFlags_NoArrowButton);
    const float x = p.x+w-12, y = p.y+11;
    parent->PathLineTo({x-3.5f,y-1.5f}); parent->PathLineTo({x,y+2}); parent->PathLineTo({x+3.5f,y-1.5f});
    parent->PathStroke(expanded ? accent : muted,0,1.4f);
    return expanded;
}

void icon(Icon id, ImVec2 center, ImU32 color) {
    auto* draw = ImGui::GetWindowDrawList();
    const auto p = [&](int x, int y) -> ImVec2 { return {std::floor(center.x)+x,std::floor(center.y)+y}; };
    auto line = [&](int x,int y,int u,int v) { draw->AddLine(p(x,y),p(u,v),color,1.35f); };
    auto box = [&](int x,int y,int u,int v) { draw->AddRect(p(x,y),p(u,v),color,1,0,1.4f); };
    switch (id) {
    case Icon::Save:
        box(-7,-7,7,7); box(-4,1,4,7); line(-3,-4,2,-4); break;
    case Icon::Undo: case Icon::Redo: {
        int d = id == Icon::Undo ? 1 : -1;
        draw->PathLineTo(p(-3*d,-7)); draw->PathLineTo(p(-7*d,-3)); draw->PathLineTo(p(-3*d,1));
        draw->PathStroke(color,0,1.5f);
        draw->PathLineTo(p(-7*d,-3)); draw->PathLineTo(p(2*d,-3));
        draw->PathBezierCubicCurveTo(p(8*d,-3),p(8*d,6),p(2*d,6));
        draw->PathLineTo(p(-1*d,6)); draw->PathStroke(color,0,1.5f); break;
    }
    case Icon::Add: line(-6,0,6,0); line(0,-6,0,6); break;
    case Icon::Move:
        line(-3,3,-3,-5); line(-3,3,5,3);
        draw->AddCircleFilled(p(-3,-6),2.1f,color);
        draw->AddCircleFilled(p(6,3),2.1f,color);
        draw->AddCircleFilled(p(-3,3),2.4f,color);
        break;
    case Icon::Rotate:
        draw->AddCircle(p(0,0),6.4f,color,32,1.4f);
        draw->AddCircleFilled(p(5,-4),2.6f,color);
        draw->AddCircleFilled(p(0,0),1.5f,color); break;
    case Icon::Refresh:
        draw->PathArcTo(p(0,0),6.5f,.15f,5.55f,28); draw->PathStroke(color,0,1.4f);
        line(5,-4,5,-8); line(5,-4,1,-4); break;
    case Icon::Resize:
        box(-6,-6,6,6);
        draw->AddRectFilled(p(-8,3),p(-3,8),color,1);
        draw->AddRectFilled(p(3,-8),p(8,-3),color,1); break;
    case Icon::Play: draw->AddTriangleFilled(p(-4,-7),p(7,0),p(-4,7),color); break;
    case Icon::Stop: draw->AddRectFilled(p(-6,-6),p(6,6),color); break;
    case Icon::Pause:
        for (int x : {-5,2}) draw->AddRectFilled(p(x,-6),p(x+3,6),color);
        break;
    case Icon::Step: draw->AddTriangleFilled(p(-6,-6),p(3,0),p(-6,6),color); line(5,-6,5,6); break;
    case Icon::Focus: case Icon::Expand:
        for (int x : {-1,1}) for (int y : {-1,1}) {
            line(x*7,y*7,x*7,y*3); line(x*7,y*7,x*3,y*7);
        }
        if (id == Icon::Focus) draw->AddCircleFilled(center,2.5f,color);
        break;
    case Icon::Box:
        for (int x : {-6,6}) {
            line(0,-7,x,-4); line(x,-4,0,-1); line(x,-4,x,4); line(x,4,0,7);
        }
        line(0,-1,0,7); break;
    case Icon::Sphere: draw->AddEllipse(center,{3,6},color,0,16,1.2f); [[fallthrough]];
    case Icon::Disc: draw->AddCircle(center,6,color,20,1.4f); break;
    case Icon::Rect: box(-6,-5,6,5); break;
    case Icon::Camera: box(-7,-4,2,5); line(2,-1,7,-4); line(7,-4,7,5); line(7,5,2,2); break;
    case Icon::Grid: box(-7,-7,7,7); line(-7,0,7,0); line(0,-7,0,7); break;
    case Icon::Layout: box(-8,-6,8,6); line(-3,-6,-3,6); line(-3,1,8,1); break;
    case Icon::Search: draw->AddCircle(p(-2,-2),5,color,16,1.5f); line(2,2,7,7); break;
    case Icon::Clear: line(-5,-5,5,5); line(5,-5,-5,5); break;
    }
}

void hint(const char* message) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",message);
}

bool tool(Icon id, const char* tip, bool active, bool enabled, ImU32 tint) {
    ImGui::BeginDisabled(!enabled);
    const auto pos = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(tip,{28,26});
    if (active || ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::GetWindowDrawList()->AddRectFilled(pos,{pos.x+28,pos.y+26},
            active || ImGui::IsItemActive() ? selected : hovered,2);
    icon(id,{pos.x+14,pos.y+13},!enabled ? IM_COL32(102,108,118,255) : active ? accent : tint);
    ImGui::EndDisabled();
    hint(tip);
    return pressed;
}

void divider() {
    auto p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine({p.x+4,p.y+4},{p.x+4,p.y+22},border);
    ImGui::Dummy({9,26});
}
}
