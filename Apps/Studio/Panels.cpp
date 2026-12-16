#include "Panels.hpp"
#include "Apps/Window.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace haniya::studio {
namespace {
using ui::Icon;
constexpr auto fixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
    ImGuiWindowFlags_NoBringToFrontOnFocus;

void bar(const char* name, float y, float barHeight, ImU32 color) {
    ImGui::SetNextWindowPos({0,y});
    ImGui::SetNextWindowSize({ImGui::GetIO().DisplaySize.x,barHeight});
    ImGui::PushStyleColor(ImGuiCol_WindowBg,color);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{8, std::floor((barHeight-(barHeight>30 ? 26 : ImGui::GetFontSize()))*.5f)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1,1});
    ImGui::Begin(name,nullptr,fixed);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
}
void same(float space=2) { ImGui::SameLine(0,space); }
bool popupOpen() { return ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup); }
}

ViewArea ViewArea::fit(ImVec2 start, ImVec2 available) {
    const float scale = std::max(0.f,std::min(available.x/width,available.y/height));
    const ImVec2 size{std::floor(width*scale),std::floor(height*scale)};
    return {{std::floor(start.x+(available.x-size.x)/2),std::floor(start.y+(available.y-size.y)/2)},size};
}
Vector2 ViewArea::pixel(ImVec2 mouse) const {
    if (size.x <= 0 || size.y <= 0) return {-1,-1};
    return {(mouse.x-origin.x)*width/size.x,(mouse.y-origin.y)*height/size.y};
}

Panels::Panels(const std::filesystem::path& file) : browser_(file) {
    const auto bytes = file.filename().u8string();
    name_.assign(bytes.begin(),bytes.end());
    log("Opened " + name_);
}
void Panels::issue(Action a) {
    if (reviewing() && !playing_) {
        switch (a.op) {
        case Op::Select: case Op::Play: case Op::Keep: case Op::Reject: case Op::Quit: case Op::Mode:
        case Op::Cancel: case Op::Discard: case Op::QuitSaved: break;
        default: return;
        }
    }
    if (a.op != Op::None && action_.op == Op::None) action_ = std::move(a);
}

void Panels::review() {
    if (!ui::fold("Proposed changes")) return;
    const auto& changes = proposal.at("changes");
    const float h = std::min(162.f,float(changes.size())*46);
    if (ImGui::BeginChild("##diff",{0,h})) {
        for (const auto& item : changes) {
            const auto id = item.at("id").is_null() ? "Scene" : item.at("id").get<std::string>();
            ImGui::TextUnformatted((id+"  /  "+item.at("field").get<std::string>()).c_str());
            if (!item.contains("from")) continue;
            auto format = [&](const nlohmann::json& v) -> std::string {
                if (v.is_null()) return item.at("field") == "rotation" ? "[0, 0, 0]" : "None";
                if (v.is_object()) return v.value("kind",std::string("Object"));
                return v.is_string() ? v.get<std::string>() : v.dump();
            };
            auto chip = [](const std::string& value) {
                if (value.size() != 7 || value.front() != '#') return;
                const auto p = ImGui::GetCursorScreenPos();
                const auto rgb = std::strtoul(value.c_str()+1,nullptr,16);
                ImGui::GetWindowDrawList()->AddRectFilled({p.x,p.y+3},{p.x+11,p.y+14},
                    IM_COL32((rgb>>16)&255,(rgb>>8)&255,rgb&255,255),1);
                ImGui::Dummy({11,16});
                ImGui::SameLine(0,4);
            };
            const auto from = format(item.at("from")), to = format(item.at("to"));
            chip(from);
            ImGui::TextDisabled("%s  to",from.c_str());
            ImGui::SameLine();
            chip(to);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::accent),"%s",to.c_str());
            if (ImGui::IsWindowHovered() && ImGui::GetMousePos().y >= ImGui::GetItemRectMin().y &&
                ImGui::GetMousePos().y <= ImGui::GetItemRectMax().y) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(410);
                ImGui::Text("Before: %s\nAfter:  %s",item.at("from").dump().c_str(),item.at("to").dump().c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }
    }
    ImGui::EndChild();
    ImGui::Separator();
}
void Panels::log(std::string message, bool error) {
    status = message;
    if (messages_.size() == 256) messages_.pop_front();
    messages_.push_back({std::move(message),error});
    scrollLog_ = true;
}
void Panels::taskMenu() {
    using ui::words;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+360);
    ImGui::TextUnformatted(words("修改任务","Edit requests"));
    ImGui::TextDisabled("%s",words("明确的改色与缩放要求优先在本机生成预览。",
                                   "Simple color and size changes run locally."));
    if (codexPath.empty()) {
        ImGui::TextUnformatted(words("未找到 Codex CLI。其他要求保留在待办中。",
                                     "Codex CLI not detected. Other requests stay in the queue."));
        ImGui::TextDisabled("%s",words("安装并登录 Codex CLI 后重新检测。","Install and sign in to Codex CLI, then check again."));
        if (ImGui::Button(words("重新检测","Detect again"))) issue({Op::Discover});
    } else {
        ImGui::TextDisabled("%s",codexPath.c_str());
        ImGui::Checkbox(words("复杂意见自动交给 Codex","Send complex edits to Codex"),&annotation.allowCodex);
        ImGui::TextWrapped("%s",words("仅本次会话。发送任务说明、场景快照和图片；结果需你确认。",
            "This session only. Shares request, scene and images. You review the result."));
    }
    if (!dispatchError.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::red),"%s",dispatchError.c_str());
    ImGui::Separator();
    if (tasks.empty()) ImGui::TextDisabled("%s",words("还没有任务","No tasks yet"));
    if (!tasks.empty() && ImGui::BeginChild("##requests",{372,236})) {
        for (const auto& entry : tasks) {
            const auto path=entry.at("request").get<std::string>();
            const auto state=entry.at("status").get<std::string>();
            const bool running = runningTask == path;
            const auto label = running ? words("处理中","Running") :
                state=="replied" ? words("已回复","Replied") :
                state=="kept-in-editor" ? words("已保留","Kept") :
                state=="rejected" ? words("已还原","Rejected") :
                state=="waiting" ? words("待处理","Queued") : words("文件异常","Invalid");
            ImGui::PushID(path.c_str());
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::accent),"%s",label);
            if (state=="waiting" && !running && !annotation.busy && !codexPath.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton(words("发送给 Codex","Send to Codex"))) issue({Op::Retry,path});
                ui::hint(words("将本条意见、截图与场景快照发送给 Codex","Send this note, images and scene to Codex"));
            }
            if (entry.contains("text") && entry["text"].is_string())
                ImGui::TextWrapped("%s",entry["text"].get_ref<const std::string&>().c_str());
            ImGui::Separator();
            ImGui::PopID();
        }
    }
    if (!tasks.empty()) ImGui::EndChild();
    ImGui::PopTextWrapPos();
}

void Panels::console() {
    ImGui::SetNextItemWidth(std::max(30.f,ImGui::GetContentRegionAvail().x-35));
    ImGui::InputTextWithHint("##logfilter","Filter messages",filter_,sizeof filter_,ImGuiInputTextFlags_EscapeClearsAll);
    same(4);
    if (ui::tool(Icon::Clear,"Clear console")) messages_.clear();
    ImGui::Separator();
    if (ImGui::BeginChild("##log")) {
        for (const auto& m : messages_) {
            if (*filter_ && m.text.find(filter_) == std::string::npos) continue;
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(m.error ? ui::red : ui::muted),
                               "%s",m.error ? "Error" : "Info");
            ImGui::SameLine(48);
            ImGui::TextWrapped("%s",m.text.c_str());
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                ImGui::SetClipboardText(m.text.c_str());
        }
        if (scrollLog_) { ImGui::SetScrollHereY(1); scrollLog_ = false; }
    }
    ImGui::EndChild();
}
void Panels::createMenu() {
    if (ImGui::MenuItem("Box")) issue({Op::Create,"box"});
    if (ImGui::MenuItem("Sphere")) issue({Op::Create,"sphere"});
    ImGui::Separator();
    if (ImGui::MenuItem("Rectangle")) issue({Op::Create,"rect"});
    if (ImGui::MenuItem("Disc")) issue({Op::Create,"disc"});
}

void Panels::toolbar(const Session& s, Gizmo& gizmo) {
    if (reviewing() && !playing_) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::accent),"%s   /   %zu changes",
                           external()?"Disk change":"Review",proposal.at("changes").size());
        same(18);
        ImGui::Button("Hold for original");
        original = ImGui::IsItemActive();
        same(8);
        if (ImGui::Button(external()?"Use disk":"Keep edits")) issue({Op::Keep});
        ui::hint(external()?"Use the version already on disk":"Keep as a single undoable edit without saving");
        same(6);
        if (!assetsOnly() && ImGui::Button(external()?"Use local":"Reject")) issue({Op::Reject});
        same(15);
        if (ui::tool(Icon::Play,"Test proposal",false,true,ui::green)) issue({Op::Play});
        same(6);
        ImGui::TextDisabled("%s",original ? "Original scene" : external() ? "Already on disk" : "Preview only    /    Scene file unchanged");
        return;
    }
    const bool edit = !playing_ && !gizmo.active();
    if (ui::tool(Icon::Save,"Save scene  Ctrl+S",false,edit && s.dirty())) issue({Op::Save});
    same(); if (ui::tool(Icon::Undo,"Undo  Ctrl+Z",false,edit && s.canUndo())) issue({Op::Undo});
    same(); if (ui::tool(Icon::Redo,"Redo  Ctrl+Y",false,edit && s.canRedo())) issue({Op::Redo});
    same(); ui::divider();
    same(); if (ui::tool(Icon::Add,"Create object",false,edit)) ImGui::OpenPopup("Add");
    if (ImGui::BeginPopup("Add")) { createMenu(); ImGui::EndPopup(); }
    same(); ui::divider();
    same(); if (ui::tool(Icon::Move,"Move  G",gizmo.tool == Tool::Move,edit)) issue({Op::Move});
    same(); if (ui::tool(Icon::Rotate,"Rotate  R",gizmo.tool == Tool::Rotate,edit)) issue({Op::Rotate});
    same(); if (ui::tool(Icon::Resize,"Resize  T",gizmo.tool == Tool::Resize,edit)) issue({Op::Resize});
    same(); ui::divider();
    same(); if (ui::tool(Icon::Grid,"Snap while dragging  Ctrl",snap,edit)) snap = !snap;
    if (gizmo.tool == Tool::Rotate && s.selection() && !s.selection()->flat()) {
        for (int i=0;i<3;++i) {
            same();
            ImGui::PushStyleColor(ImGuiCol_Button,gizmo.rotationAxis==i ? ui::selected : ui::raised);
            if (ImGui::Button(i==0?"X":i==1?"Y":"Z",{24,25}) && edit) gizmo.rotationAxis=i;
            ImGui::PopStyleColor();
        }
    }
    const auto w = ImGui::GetWindowWidth();
    ImGui::SameLine(std::max(411.f,w/2-45));
    if (ui::tool(playing_?Icon::Stop:Icon::Play,playing_?"Stop  Space":"Play  Space",playing_,!gizmo.active(),
                 playing_?ui::red:ui::green)) issue({Op::Play});
    same(); if (ui::tool(Icon::Pause,"Pause  F6",paused_,playing_)) issue({Op::Pause});
    same(); if (ui::tool(Icon::Step,"Step one tick  F7",false,paused_)) issue({Op::Step});
    ImGui::SameLine(w-260);
    if (ImGui::Button(ui::words("简洁模式","Simple"),{92,25})) issue({Op::Mode});
    ui::hint("F9");
    same(9);
    if (ui::tool(Icon::Refresh,"Reload scene assets  F5",false,edit)) issue({Op::Refresh});
    same(); ui::divider();
    same(); if (ui::tool(Icon::Layout,"Workspace layout")) ImGui::OpenPopup("Layout");
    same(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Layout");
    if (ImGui::IsItemClicked()) ImGui::OpenPopup("Layout");
    if (ImGui::BeginPopup("Layout")) { layout.menu(); ImGui::EndPopup(); }
    same(6); if (ui::tool(Icon::Expand,"Maximize viewport  Ctrl+Space",layout.maximized))
        layout.maximized = !layout.maximized;
}

void Panels::viewport(const Session& s, Texture2D image, float top, Gizmo& gizmo) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(21,23,26,255));
    if (layout.maximized) {
        ImGui::SetNextWindowPos({0,top});
        const auto display=ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowSize({display.x,display.y-top-ui::statusHeight});
    }
    const auto flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin(layout.maximized ? "##Focus" : Layout::names[Layout::SceneView],nullptr,
                     flags | (layout.maximized ? fixed : 0))) {
        ImGui::SetCursorPosX(6);
        ImGui::BeginDisabled(playing_);
        const auto* e = s.selection();
        if (flat) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("  2D   /   %.0f%%",zoom_*100);
            same(8);
            if (ImGui::Button("Fit")) { zoom_ = 1; pan_ = {}; }
            ui::hint("Fit to view  Home");
        } else {
            if (ui::tool(Icon::Camera,"Switch projection  O")) issue({Op::Projection});
            same();
            if (ImGui::Button(s.scene().camera.orthographic ? "Orthographic" : "Perspective"))
                issue({Op::Projection});
        }
        same(4); if (ui::tool(Icon::Focus,"Focus selected  F",false,e && !e->flat())) issue({Op::Focus});
        same(4); ImGui::Checkbox("Gizmos",&handles);
        ImGui::EndDisabled();
        if (ImGui::GetWindowWidth()>395) {
            ImGui::SameLine(ImGui::GetWindowWidth()-104);
            ImGui::TextDisabled("960 x 540");
        }
        const auto start = ImGui::GetCursorScreenPos();
        const auto available = ImGui::GetContentRegionAvail();
        view = ViewArea::fit(start,available);
        if (view.size.x > 0 && view.size.y > 0) {
            ImGui::Dummy(available);
            view.hovered = ImGui::IsItemHovered();
            const auto& io = ImGui::GetIO();
            if (flat && !playing_) {
                const ImVec2 center{start.x+available.x*.5f,start.y+available.y*.5f};
                if (view.hovered && !ImGui::IsAnyItemActive()) {
                    if (io.MouseWheel != 0) {
                        const auto next = std::clamp(zoom_*std::pow(1.16f,io.MouseWheel),.5f,8.f);
                        const float ratio = next/zoom_;
                        pan_.x = pan_.x*ratio + (io.MousePos.x-center.x)*(1-ratio);
                        pan_.y = pan_.y*ratio + (io.MousePos.y-center.y)*(1-ratio);
                        zoom_ = next;
                    }
                    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                        pan_.x += io.MouseDelta.x; pan_.y += io.MouseDelta.y;
                        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                    }
                }
                view.size.x *= zoom_;
                view.size.y *= zoom_;
                pan_.x = std::clamp(pan_.x,-view.size.x*.5f,view.size.x*.5f);
                pan_.y = std::clamp(pan_.y,-view.size.y*.5f,view.size.y*.5f);
                view.origin = {center.x+pan_.x-view.size.x*.5f,center.y+pan_.y-view.size.y*.5f};
            }
            auto* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(start,{start.x+available.x,start.y+available.y},true);
            draw->AddImage(ImTextureID(image.id),view.origin,
                {view.origin.x+view.size.x,view.origin.y+view.size.y},{0,1},{1,0});
            gizmo.displayScale = view.size.x / width;
            if (!playing_ && handles && !reviewing()) {
                const auto pointer = view.hovered ? view.pixel(io.MousePos) : Vector2{-10000,-10000};
                gizmo.draw(s,view.origin,{pointer.x,pointer.y});
            }
            draw->PopClipRect();
            if (!playing_ && ImGui::BeginPopupContextItem("##sceneOptions")) {
                objectMenu(s.selection());
                ImGui::EndPopup();
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void Panels::shortcuts(const Session& s, Gizmo& gizmo) {
    if (blocked || gizmo.active()) return;
    const auto& io = ImGui::GetIO();
    auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k,false); };
    if (key(ImGuiKey_F9)) issue({Op::Mode});
    if (io.KeyCtrl) {
        if (key(ImGuiKey_Space)) layout.maximized = !layout.maximized;
        if (key(ImGuiKey_1)) layout.focus(Layout::Assets);
        if (key(ImGuiKey_2)) layout.focus(Layout::Console);
        if (!playing_) {
            if (key(ImGuiKey_S)) issue({Op::Save});
            if (key(ImGuiKey_Z)) issue({io.KeyShift ? Op::Redo : Op::Undo});
            if (key(ImGuiKey_Y)) issue({Op::Redo});
            if (key(ImGuiKey_D)) issue({Op::Clone});
        }
        return;
    }
    if (key(ImGuiKey_Space)) issue({Op::Play});
    if (playing_) {
        if (key(ImGuiKey_R)) issue({Op::Restart});
        if (key(ImGuiKey_F6)) issue({Op::Pause});
        if (paused_ && key(ImGuiKey_F7)) issue({Op::Step});
        return;
    }
    if (key(ImGuiKey_Delete)) issue({Op::Delete});
    if (key(ImGuiKey_P)) issue({Op::Parent});
    if (key(ImGuiKey_U)) issue({Op::Detach});
    if (key(ImGuiKey_G)) issue({Op::Move});
    if (key(ImGuiKey_R)) issue({Op::Rotate});
    if (key(ImGuiKey_T)) issue({Op::Resize});
    if (key(ImGuiKey_F)) issue({Op::Focus});
    if (key(ImGuiKey_O) && !flat) issue({Op::Projection});
    if (key(ImGuiKey_Home)) {
        if (flat) { zoom_ = 1; pan_ = {}; }
        else issue({Op::ResetCamera});
    }
    if (key(ImGuiKey_F5)) issue({Op::Refresh});
    if (gizmo.tool == Tool::Rotate && s.selection() && !s.selection()->flat()) {
        if (key(ImGuiKey_X)) gizmo.rotationAxis=0;
        if (key(ImGuiKey_Y)) gizmo.rotationAxis=1;
        if (key(ImGuiKey_Z)) gizmo.rotationAxis=2;
    }
}

Action Panels::draw(const Session& s, Texture2D image, Gizmo& gizmo, bool play, bool paused,
                    std::uint64_t tick, bool closing) {
    playing_=play; paused_=paused; view={}; action_={}; preview=nullptr; original=false;
    if (refresh_) { browser_.refresh(); refresh_ = false; }
    if (!layout.professional) {
        stage(s,image,gizmo,tick,closing);
        if (closing) confirm();
        return action_;
    }
    flat = std::all_of(s.scene().entities.begin(),s.scene().entities.end(),
                       [](const Entity& item){ return item.flat(); });
    const auto& io = ImGui::GetIO();
    float top = ImGui::GetFrameHeight();
    const bool editing = !play && !gizmo.active() && !reviewing();
    if (ImGui::BeginMainMenuBar()) {
        top = ImGui::GetWindowHeight();
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem(ui::words("项目管理","Projects"),nullptr,false,editing)) issue({Op::Projects});
            if (ImGui::BeginMenu("Open scene",editing)) { issue(browser_.openMenu()); ImGui::EndMenu(); }
            if (ImGui::MenuItem("Save","Ctrl+S",false,editing && s.dirty())) issue({Op::Save});
            if (ImGui::MenuItem("Reload assets","F5",false,editing)) issue({Op::Refresh});
            ImGui::Separator();
            if (ImGui::MenuItem("Close","Alt+F4")) issue({Op::Quit});
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit",editing)) {
            if (ImGui::MenuItem("Undo","Ctrl+Z",false,s.canUndo())) issue({Op::Undo});
            if (ImGui::MenuItem("Redo","Ctrl+Y",false,s.canRedo())) issue({Op::Redo});
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate","Ctrl+D",false,s.selection())) issue({Op::Clone});
            if (ImGui::MenuItem("Delete","Del",false,s.selection())) issue({Op::Delete});
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Create",editing)) { createMenu(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("View")) {
            ImGui::MenuItem("Gizmos",nullptr,&handles);
            ImGui::MenuItem("Snap",nullptr,&snap);
            if (ImGui::MenuItem(flat?"Fit to view":"Reset camera","Home",false,editing)) {
                if (flat) { zoom_=1; pan_={}; } else issue({Op::ResetCamera});
            }
            if (ImGui::MenuItem("Switch projection","O",false,editing && !flat)) issue({Op::Projection});
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Run")) {
            if (ImGui::MenuItem(play?"Stop":"Play","Space")) issue({Op::Play});
            if (ImGui::MenuItem("Pause","F6",paused,play)) issue({Op::Pause});
            if (ImGui::MenuItem("Single step","F7",false,paused)) issue({Op::Step});
            if (ImGui::MenuItem("Restart","R",false,play)) issue({Op::Restart});
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem(ui::words("简洁模式","Simple layout"),"F9")) issue({Op::Mode});
            layout.menu();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(ui::words("任务","Tasks"),editing)) { taskMenu(); ImGui::EndMenu(); }
        if (ImGui::MenuItem(ui::words("圈选写意见","Annotate"),nullptr,false,editing)) {
            layout.professional=false;
            annotation.begin();
        }
        ImGui::SameLine(io.DisplaySize.x-std::min(io.DisplaySize.x*.4f,ImGui::CalcTextSize(name_.c_str()).x+36));
        ImGui::TextDisabled("%s%s",name_.c_str(),s.dirty()?" *":"");
        ImGui::EndMainMenuBar();
    }
    bar("##Toolbar",top,ui::toolbarHeight,ui::raised);
    toolbar(s,gizmo);
    ImGui::End();
    top += ui::toolbarHeight;
    layout.host(top);
    viewport(s,image,top,gizmo);
    auto pane = [&](Layout::Slot slot, auto content) {
        if (!layout.visible[slot] || layout.maximized) return;
        if (ImGui::Begin(Layout::names[slot],&layout.visible[slot])) content();
        ImGui::End();
    };
    pane(Layout::Tree,[&]{ hierarchy(s); });
    pane(Layout::Properties,[&]{
        if (reviewing()) review();
        issue(inspector_.draw(s,play || reviewing()));
        preview = inspector_.preview();
    });
    pane(Layout::Assets,[&]{ issue(browser_.draw(s,play || reviewing())); });
    pane(Layout::Console,[&]{ console(); });
    bar("##Status",io.DisplaySize.y-ui::statusHeight,ui::statusHeight,ui::field);
    ImGui::PushClipRect({0,io.DisplaySize.y-ui::statusHeight},{io.DisplaySize.x-310,io.DisplaySize.y},true);
    if (gizmo.active()) ImGui::TextUnformatted(gizmo.description().c_str());
    else ImGui::TextDisabled("%s",status.c_str());
    ImGui::PopClipRect();
    ImGui::SameLine(io.DisplaySize.x-297);
    if (play) ImGui::Text("%s    Tick %llu",paused?"Paused":"Playing",static_cast<unsigned long long>(tick));
    else ImGui::TextDisabled("%zu objects    /    Revision %llu    /    %s",s.rows().size(),
        static_cast<unsigned long long>(s.scene().revision),s.dirty()?"Modified":"Saved");
    ImGui::End();
    if (closing) confirm();
    blocked = closing || popupOpen() || io.WantTextInput || ImGui::IsAnyItemActive() || ImGui::GetDragDropPayload();
    shortcuts(s,gizmo);
    return action_;
}

void Panels::confirm() {
        const auto& io = ImGui::GetIO();
        const auto* title = ui::words("还没保存的改动","Unsaved changes");
        ImGui::OpenPopup(title);
        ImGui::SetNextWindowPos({io.DisplaySize.x*.5f,io.DisplaySize.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
        if (ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text(ui::words("离开前要保存 %s 的修改吗？","Save changes to %s before leaving?"),name_.c_str());
            ImGui::Spacing();
            if (ImGui::Button(ui::words("取消","Cancel"),{95,0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) issue({Op::Cancel});
            ImGui::SameLine(); if (ImGui::Button(ui::words("不保存","Discard"),{95,0})) issue({Op::Discard});
            ImGui::SameLine(); if (ImGui::Button(ui::words("保存","Save changes"),{125,0})) issue({Op::QuitSaved});
            if (action_.op != Op::None) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
}
}
