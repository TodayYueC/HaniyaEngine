#include "raylib.h"
#include "Panels.hpp"
#include "Apps/Window.hpp"
#include "Engine/Rotation.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace haniya::studio {
namespace {
namespace ig = ImGui;
using ui::words;
constexpr ImU32 paper = IM_COL32(25,26,30,255);
constexpr ImU32 ink = IM_COL32(239,239,235,255);
constexpr ImU32 quiet = IM_COL32(176,180,191,255);
constexpr ImU32 wash = IM_COL32(47,49,56,255);
constexpr ImU32 rule = IM_COL32(78,81,88,255);
constexpr ImU32 gold = IM_COL32(255,191,136,255);
constexpr float top = 58, foot = 62;
enum class Mark { None, Scenes, Start, Pause, Stop, Add, Layout, Note, Back, Turn, Copy, Bin, Smaller, Bigger };

void mark(Mark id, ImVec2 c, ImU32 color) {
    auto* d = ig::GetWindowDrawList();
    auto p = [c](float x,float y) { return ImVec2{c.x+x,c.y+y}; };
    auto line = [&](float x,float y,float u,float v) { d->AddLine(p(x,y),p(u,v),color,1.5f); };
    switch (id) {
    case Mark::Scenes:
        d->AddRect(p(-5,-7),p(8,4),color,2,0,1.5f);
        d->PathLineTo(p(-8,-4)); d->PathLineTo(p(-8,7)); d->PathLineTo(p(5,7));
        d->PathStroke(color,0,1.5f); break;
    case Mark::Copy:
        d->AddRect(p(-7,-7),p(3,3),color,2,0,1.4f);
        d->AddRectFilled(p(-3,-3),p(7,7),paper,2);
        d->AddRect(p(-3,-3),p(7,7),color,2,0,1.4f); break;
    case Mark::Start: d->AddTriangleFilled(p(-4,-6),p(6,0),p(-4,6),color); break;
    case Mark::Stop: d->AddRectFilled(p(-5,-5),p(5,5),color,1.5f); break;
    case Mark::Pause:
        d->AddRectFilled(p(-5,-6),p(-2,6),color,1);
        d->AddRectFilled(p(2,-6),p(5,6),color,1); break;
    case Mark::Layout:
        d->AddRect(p(-8,-6),p(8,6),color,2,0,1.5f);
        line(2,-6,2,6); line(-8,2,2,2); break;
    case Mark::Note:
        d->PathLineTo(p(-7,-6)); d->PathLineTo(p(7,-6)); d->PathLineTo(p(7,4));
        d->PathLineTo(p(0,4)); d->PathLineTo(p(-5,8)); d->PathLineTo(p(-5,4));
        d->PathLineTo(p(-7,4)); d->PathStroke(color,ImDrawFlags_Closed,1.45f);
        line(-3,-1,3,-1); break;
    case Mark::Back:
        d->PathLineTo(p(-4,-7)); d->PathLineTo(p(3,0)); d->PathLineTo(p(-4,7));
        d->PathStroke(color,0,1.5f); break;
    case Mark::Add: case Mark::Bigger: line(0,-6,0,6); [[fallthrough]];
    case Mark::Smaller: line(-6,0,6,0); break;
    case Mark::Turn:
        d->PathArcTo(c,6.5f,-1.52f,3.5f,24); d->PathStroke(color,0,1.5f);
        d->AddCircleFilled(p(0,-6),2.2f,color); break;
    case Mark::Bin:
        line(-7,-5,7,-5); line(-2,-7,2,-7);
        d->PathLineTo(p(-5,-3)); d->PathLineTo(p(-4,7)); d->PathLineTo(p(4,7)); d->PathLineTo(p(5,-3));
        d->PathStroke(color,0,1.5f); break;
    default: break;
    }
}

// Keep the visual glyph small while giving it a generous, invisible hit target.
bool button(const char* id, float x, float y, float w, Mark glyph, const char* label,
            bool primary = false, const char* tip = nullptr) {
    auto* d = ig::GetWindowDrawList();
    ig::SetCursorScreenPos({x,y-17});
    const bool pressed = ig::InvisibleButton(id,{w,34});
    const bool over = ig::IsItemHovered();
    if (over) ig::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (primary || over || ig::IsItemActive())
        d->AddRectFilled({x,y-16},{x+w,y+16},primary ? (over ? gold : ink) : wash,primary ? 16.f : 6.f);
    const auto fg = primary ? paper : ink;
    const auto size = ig::CalcTextSize(label);
    const float gap = glyph == Mark::None ? 0.f : size.x ? 24.f : 16.f;
    const float left = std::floor(x+(w-size.x-gap)*.5f);
    if (glyph != Mark::None) mark(glyph,{left+8,y},fg);
    d->AddText({left+gap,std::floor(y-size.y*.5f)},fg,label);
    if (tip) ui::hint(tip);
    return pressed;
}

void label(float x,float y,ImU32 color,const char* value) {
    ig::GetWindowDrawList()->AddText({x,std::floor(y-ig::GetFontSize()*.5f)},color,value);
}

std::string timecode(std::size_t tick) {
    char value[32];
    std::snprintf(value,sizeof value,"%zu:%02zu",tick/3600,(tick/60)%60);
    return value;
}

// Frame the object without tinting it or showing a 3D collision cage.
void frameObject(const Scene& scene, std::size_t index, const ViewArea& view) {
    const auto& e = scene.entities[index];
    const auto camera = viewCamera(scene.camera);
    const bool round = e.kind=="sphere" || e.kind=="disc";
    const auto basis = rotation(round ? Vec3{} : e.rotation);
    ImVec2 lo{FLT_MAX,FLT_MAX}, hi{-FLT_MAX,-FLT_MAX};
    for (int i=0;i<(e.flat()?4:8);++i) {
        Vec3 corner{};
        for (int a=0;a<3;++a) corner[a]=((i>>a)&1 ? .5f : -.5f)*e.size[round ? 0 : a];
        auto pos = basis.apply(corner);
        for (int a=0;a<3;++a) pos[a]+=e.position[a];
        auto point = e.flat() ? Vector2{pos[0],pos[1]} :
            GetWorldToScreenEx({pos[0],pos[1],pos[2]},camera,width,height);
        const float x = view.origin.x+point.x*view.size.x/width;
        const float y = view.origin.y+point.y*view.size.y/height;
        lo.x = std::min(lo.x,x); hi.x = std::max(hi.x,x);
        lo.y = std::min(lo.y,y); hi.y = std::max(hi.y,y);
    }
    auto* draw = ig::GetWindowDrawList();
    draw->PushClipRect(view.origin,{view.origin.x+view.size.x,view.origin.y+view.size.y},true);
    for (float dx : {-1.f,1.f}) for (float dy : {-1.f,1.f}) {
        float x = dx<0 ? hi.x+5 : lo.x-5, y = dy<0 ? hi.y+5 : lo.y-5;
        for (bool shadow : {true,false}) {
            draw->PathLineTo({x+dx*11,y});
            draw->PathLineTo({x+dx*3,y});
            draw->PathBezierQuadraticCurveTo({x,y},{x,y+dy*3},5);
            draw->PathLineTo({x,y+dy*11});
            draw->PathStroke(shadow ? IM_COL32(20,22,24,100) : IM_COL32_WHITE,0,shadow ? 4.f : 2.f);
        }
    }
    draw->PopClipRect();
}
}

void Panels::notify(std::string message,bool error) {
    notice_ = std::move(message);
    noticeError_ = error;
    expiry_ = ig::GetTime() + (error ? 6 : 2.5);
}

void Panels::stage(const Session& s, Texture2D image, const Gizmo& gizmo, std::uint64_t tick, bool closing) {
    const auto& io = ig::GetIO();
    const auto [w,h] = io.DisplaySize;
    if (w < 1 || h < 1) { blocked = true; return; }
    ig::SetNextWindowPos({0,0});
    ig::SetNextWindowSize(io.DisplaySize);
    ig::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ig::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ig::PushStyleColor(ImGuiCol_WindowBg,paper);
    ig::Begin("##Stage",nullptr,ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ig::PopStyleColor();
    ig::PopStyleVar(2);
    auto* d = ig::GetWindowDrawList();
    view = ViewArea::fit({18,top},{w-36,h-top-foot});
    const auto p = view.origin;
    const ImVec2 end{p.x+view.size.x,p.y+view.size.y};
    auto toast = [&] {
        if (ig::GetTime() >= expiry_) return;
        const float length = std::min(w-100,ig::CalcTextSize(notice_.c_str()).x);
        d->AddRectFilled({(w-length)/2-14,top+12},{(w+length)/2+14,top+48},paper,5);
        d->PushClipRect({(w-length)/2,top+12},{(w+length)/2,top+48},true);
        label((w-length)/2,top+30,noticeError_?ui::red:ink,notice_.c_str());
        d->PopClipRect();
    };
    if (annotation.active()) {
        label(24,29,ink,words("圈出要改的地方，再说说你的想法","Outline the part you want to change"));
        label(w-160,29,quiet,words("Esc 取消","Esc to cancel"));
        d->AddImageRounded(ImTextureID(image.id),p,end,{0,1},{1,0},IM_COL32_WHITE,7);
        issue(annotation.draw(view,s));
        toast();
        blocked = true;
        ig::End();
        return;
    }
    const bool reviewMode = reviewing() && !playing_;
    const float bottom = h-foot*.5f;
    const bool edit = !playing_ && !reviewing();
    const auto* selectedItem = edit ? s.selection() : nullptr;
    std::string title = name_;
    if (title.ends_with(".json")) title.resize(title.size()-5);
    const float titleWidth = std::min(230.f,ig::CalcTextSize(title.c_str()).x+60);
    ig::SetCursorScreenPos({16,12});
    if (ig::InvisibleButton("##scenes",{titleWidth,34}) && edit) ig::OpenPopup("##files");
    if (ig::IsItemHovered() && edit) {
        ig::SetMouseCursor(ImGuiMouseCursor_Hand);
        d->AddRectFilled({16,13},{16+titleWidth,45},wash,6);
        ui::hint(words("切换场景","Switch scene"));
    }
    mark(Mark::Scenes,{34,29},ink);
    d->PushClipRect({52,3},{titleWidth-5,54},true);
    label(52,29,ink,title.c_str());
    d->PopClipRect();
    if (edit) ui::chevron({titleWidth+1,29},true,quiet);
    if (ig::BeginPopup("##files")) {
        if (ig::MenuItem(words("项目管理","Projects"))) issue({Op::Projects});
        ig::Separator();
        issue(browser_.openMenu());
        ig::EndPopup();
    }
    if (edit && button("##tasks",w*.5f+75,29,131,Mark::Note,annotation.busy ?
        words("处理中","Working") : tasks.empty()?words("任务","Tasks"):words("我的任务","My tasks")))
        ig::OpenPopup("##tasklist");
    if (ig::BeginPopup("##tasklist")) { taskMenu(); ig::EndPopup(); }
    if (edit && (s.canUndo() || s.canRedo())) {
        float x = titleWidth+30;
        for (bool undo : {true,false}) {
            ig::SetCursorScreenPos({x,16});
            if (ui::tool(undo?ui::Icon::Undo:ui::Icon::Redo,undo?words("撤销","Undo"):words("重做","Redo"),
                         false,undo?s.canUndo():s.canRedo(),ink))
                issue({undo?Op::Undo:Op::Redo});
            x += 32;
        }
    }
    if (demo) {
        if (button("##take",w/2-66,29,132,Mark::Start,words("接着玩","Take over"),true)) issue({Op::Takeover});
    } else if (button("##try",w/2-51,29,102,playing_?Mark::Stop:Mark::Start,
                      playing_?words("结束","Stop"):words("试玩","Play"),true)) issue({Op::Play});
    if (edit && s.dirty()) {
        d->AddCircleFilled({w-228,29},3,gold);
        if (button("##save",w-220,29,70,Mark::None,words("保存","Save"))) issue({Op::Save});
    }
    if (button("##mode",w-148,29,132,Mark::Layout,words("专业模式","Pro layout"),false,"F9")) issue({Op::Mode});

    const float x = std::clamp(p.x,24.f,60.f);
    const float right = w-x;
    bool draggingCanvas = false;
    if (view.size.x>0 && view.size.y>0) {
        ig::SetCursorScreenPos(p);
        if (edit) {
            ig::InvisibleButton("##canvas",view.size);
            draggingCanvas = ig::IsItemActive();
        } else ig::Dummy(view.size);
        view.hovered = ig::IsItemHovered();
        d->AddImageRounded(ImTextureID(image.id),p,end,{0,1},{1,0},IM_COL32_WHITE,7);
        if (selectedItem) frameObject(gizmo.view(s),std::size_t(selectedItem-s.scene().entities.data()),view);
        if (reviewMode && beforeImage.id) {
            float line = p.x+view.size.x*split_;
            ig::SetCursorScreenPos({line-14,p.y});
            ig::InvisibleButton("##compare",{28,view.size.y});
            if (ig::IsItemHovered() || ig::IsItemActive()) ig::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (ig::IsItemActive()) split_ = std::clamp((io.MousePos.x-p.x)/view.size.x,.04f,.96f);
            line = p.x+view.size.x*split_;
            d->PushClipRect(p,{line,end.y},true);
            d->AddImageRounded(ImTextureID(beforeImage.id),p,end,{0,1},{1,0},IM_COL32_WHITE,7);
            d->PopClipRect();
            const float mid = (p.y+end.y)/2;
            d->AddLine({line,p.y},{line,end.y},ink,1.5f);
            d->AddRectFilled({line-6,mid-21},{line+6,mid+21},ink,6);
            d->AddLine({line,mid-9},{line,mid+9},paper,1.5f);
        } else if (edit && view.hovered) ig::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (reviewMode) {
        const char* caption = assetsOnly() ?
            words("外部已更新资源。左侧为缓存，仅供对比","Asset files changed. Cached version on left.") : external() ?
            words("左侧为本地版本，右侧为外部已保存的版本","Local on left. External version already on disk on right.") :
            words("左边是原图，右边是待确认的提案","Original on left. Unsaved proposal on right.");
        label(x,bottom,quiet,caption);
        if (!assetsOnly() && button("##reject",right-275,bottom,145,Mark::None,external()?words("用本地版继续","Use local copy"):words("还原","Revert"))) issue({Op::Reject});
        if (button("##keep",right-124,bottom,124,Mark::None,external()?words("采用磁盘版","Use disk"):words("保留修改","Keep edits"),true)) issue({Op::Keep});
    } else if (selectedItem) {
        const auto& e = *selectedItem;
        const float unit = e.flat()?4.f:.1f;
        const bool wide = w>=1100;
        const float left = w/2-(wide?276:202);
        label(x,bottom,quiet,words("拖动物件调整位置","Drag to move"));
        for (int i : {-1,1}) {
            if (button(i<0?"##minus":"##plus",left+(i+1)*21,bottom,38,i<0?Mark::Smaller:Mark::Bigger,"",false,
                       i<0?words("缩小","Smaller"):words("放大","Larger"))) {
                auto size=e.size;
                const float factor = 1.f+unit/std::max(unit,*std::max_element(size.begin(),size.end()));
                for (int a=0;a<(e.flat()?2:3);++a) size[a] *= i<0 ? 1/factor : factor;
                issue({Op::Change,e.id,{{"size",size}}});
            }
        }
        if (button("##turn",left+89,bottom,wide?86.f:42.f,Mark::Turn,wide?words("旋转","Turn"):"",false,
                   words("旋转 15 度","Rotate 15 degrees"))) {
            auto value=e.rotation;
            value[e.flat()?2:1] += io.KeyShift ? -15 : 15;
            issue({Op::Change,e.id,{{"rotation",value}}});
        }
        const auto paint = left+(wide?188:142);
        ig::SetCursorScreenPos({paint,bottom-16});
        if (ig::InvisibleButton("##paint",{wide?80.f:36.f,32})) ig::OpenPopup("##swatches");
        if (ig::IsItemHovered()) {
            d->AddRectFilled({paint,bottom-16},{paint+(wide?80:36),bottom+16},wash,6);
            ig::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (wide) label(paint+34,bottom,ink,words("颜色","Color"));
        const auto hex = std::strtoul(e.color.c_str()+1,nullptr,16);
        d->AddCircleFilled({paint+18,bottom},10,rule,24);
        d->AddCircleFilled({paint+18,bottom},9,IM_COL32(hex>>16,(hex>>8)&255,hex&255,255),24);
        ui::hint(words("换颜色","Change color"));
        if (ig::BeginPopup("##swatches")) {
            int i = 0;
            for (auto color : {"#FFFFFF","#F6CE83","#ED8464","#BD6282","#7E76C5","#659BDC",
                               "#172336","#6B7D87","#ABE4E2","#46B69D","#85B273","#D5DB94"}) {
                if (i%6) ig::SameLine();
                const auto c = std::strtoul(color+1,nullptr,16);
                if (ig::ColorButton(color,{float(c>>16)/255,float((c>>8)&255)/255,float(c&255)/255,1},
                                    ImGuiColorEditFlags_NoTooltip,{25,25})) {
                    issue({Op::Change,e.id,{{"color",color}}});
                    ig::CloseCurrentPopup();
                }
                ++i;
            }
            ig::EndPopup();
        }
        if (button("##copy",left+(wide?278:191),bottom,wide?80.f:40.f,Mark::Copy,wide?words("复制","Copy"):"",false,words("复制","Duplicate"))) issue({Op::Clone});
        if (button("##delete",left+(wide?362:237),bottom,wide?80.f:40.f,Mark::Bin,wide?words("删除","Delete"):"",false,words("删除","Delete"))) issue({Op::Delete});
        if (button("##feedback",left+(wide?451:293),bottom,135,Mark::Note,words("圈选写意见","Annotate"))) annotation.begin();
        if (button("##done",right-80,bottom,80,Mark::None,words("完成","Done"),true)) issue({Op::Select});
    } else if (playing_ && !demo) {
        label(x,bottom,quiet,words("用 W A S D 移动，按 R 重新开始","W A S D to move    R to restart"));
        if (!reviewing() && button("##feedback",right-246,bottom,135,Mark::Note,words("圈选写意见","Annotate")))
            annotation.begin();
        if (button("##pause",right-105,bottom,105,paused_?Mark::Start:Mark::Pause,
                   paused_?words("继续","Resume"):words("暂停","Pause"))) issue({Op::Pause});
    } else {
        if (demoLength) {
            if (button("##demo",x-10,bottom,110,demo&&!paused_?Mark::Pause:Mark::Start,
                       !demo?words("看演示","Demo"):tick==demoLength?words("再看一次","Replay"):
                       paused_?words("继续","Resume"):words("暂停","Pause")))
                issue({demo && tick < demoLength ? Op::Pause : Op::Demo});
            const auto t = demo ? tick : 0;
            const float from = x+114, to = right-350;
            ig::SetCursorScreenPos({from,bottom-13});
            ig::InvisibleButton("##scrub",{to-from,26});
            if (ig::IsItemHovered()) ig::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ig::IsItemActive()) {
                const float f = std::clamp((io.MousePos.x-from)/(to-from),0.f,1.f);
                issue({Op::Seek,{},{{"tick",std::size_t(std::round(f*demoLength))}}});
            }
            const float cursor = from+(to-from)*float(t)/float(demoLength);
            d->AddLine({from,bottom},{to,bottom},rule,2);
            d->AddLine({from,bottom},{cursor,bottom},ink,2);
            d->AddCircleFilled({cursor,bottom},4,ink,20);
            label(to+17,bottom,quiet,(timecode(t)+" / "+timecode(demoLength)).c_str());
        } else label(x,bottom,quiet,words("点选画面中的物件，直接拖动或修改","Select an object to move or edit it"));
        if (demo) {
            if (button("##feedback",right-246,bottom,135,Mark::Note,words("圈选写意见","Annotate")))
                annotation.begin();
            if (button("##enddemo",right-111,bottom,111,Mark::Stop,words("结束演示","End demo"))) issue({Op::Play});
        } else {
            if (button("##add",right-232,bottom,94,Mark::Add,words("添加","Add"))) ig::OpenPopup("##create");
            if (ig::BeginPopup("##create")) {
                if (ig::MenuItem(words("方块","Box"))) issue({Op::Create,"box"});
                if (ig::MenuItem(words("球体","Sphere"))) issue({Op::Create,"sphere"});
                if (ig::MenuItem(words("矩形","Rectangle"))) issue({Op::Create,"rect"});
                if (ig::MenuItem(words("圆形","Disc"))) issue({Op::Create,"disc"});
                ig::EndPopup();
            }
            if (button("##feedback",right-138,bottom,138,Mark::Note,words("圈选写意见","Annotate"))) annotation.begin();
        }
    }
    toast();
    ig::End();
    blocked = closing || ig::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) || io.WantTextInput ||
              (ig::IsAnyItemActive() && !draggingCanvas);
    if (blocked) return;
    if (ig::IsKeyPressed(ImGuiKey_F9,false)) issue({Op::Mode});
    if (ig::IsKeyPressed(ImGuiKey_Space,false)) issue({demo?Op::Pause:Op::Play});
    if (playing_ && ig::IsKeyPressed(ImGuiKey_R,false)) issue({demo?Op::Demo:Op::Restart});
    if (!edit) return;
    if (io.KeyCtrl && ig::IsKeyPressed(ImGuiKey_S,false)) issue({Op::Save});
    if (io.KeyCtrl && ig::IsKeyPressed(ImGuiKey_Z,false)) issue({io.KeyShift?Op::Redo:Op::Undo});
    if (io.KeyCtrl && ig::IsKeyPressed(ImGuiKey_Y,false)) issue({Op::Redo});
    if (selectedItem && io.KeyCtrl && ig::IsKeyPressed(ImGuiKey_D,false)) issue({Op::Clone});
    if (selectedItem && ig::IsKeyPressed(ImGuiKey_Delete,false)) issue({Op::Delete});
}
}
