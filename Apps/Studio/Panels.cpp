#include "Panels.hpp"
#include <algorithm>
#include <cstdlib>

namespace haniya::studio {
namespace {
constexpr Color background{16,19,26,255}, panel{25,29,38,255}, raised{40,46,59,255};
constexpr Color line{51,59,73,255}, ink{225,231,244,255}, muted{152,164,188,255};
constexpr Color accent{93,225,190,255}, selected{30,70,70,255}, hover{57,66,84,255};
constexpr Color axes[] = {{252,128,134,255},accent,{124,173,255,255}};
constexpr const char* palette[] = {"#E9696B","#F8AD58","#FDE37F","#5EDBC2",
                                   "#60ACFF","#A788EF","#FFFFFF","#303A51"};
bool inside(Vector2 point, Rectangle r) {
    return point.x>=r.x && point.x<r.x+r.width && point.y>=r.y && point.y<r.y+r.height;
}
}

Panels::Panels() {
    font_ = GetFontDefault();
    for (const char* name : {"C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"}) {
        if (!FileExists(name)) continue;
        const auto loaded = LoadFontEx(name, 32, nullptr, 0);
        if (IsFontValid(loaded)) { font_ = loaded; break; }
    }
    SetTextureFilter(font_.texture,TEXTURE_FILTER_BILINEAR);
}
Panels::~Panels() {
    if (font_.texture.id != GetFontDefault().texture.id) UnloadFont(font_);
}

void Panels::text(int x, int y, const char* label, Color color, int size) const {
    DrawTextEx(font_,label,{float(x),float(y)},float(size),.5f,color);
}

void Panels::button(int x, int y, int w, const char* label, Action action, bool enabled, bool primary) {
    Rectangle r{float(x),float(y),float(w),28};
    const bool over = enabled && inside(pointer_,r);
    DrawRectangleRounded(r,.24f,5,primary ? (over ? WHITE : accent) : over ? hover : raised);
    const auto size = MeasureTextEx(font_,label,16,.5f);
    text(x+(w-int(size.x))/2,y+5,label,primary ? background : enabled ? ink : muted);
    if (over && clicked_) result_ = std::move(action);
}

void Panels::hierarchy(const Session& s, bool interactive) {
    DrawRectangle(0,56,206,678,panel);
    text(16,72,"HIERARCHY",muted,15);
    const auto& rows = s.rows();
    const auto& items = s.scene().entities;
    text(162,72,TextFormat("%i",int(rows.size())),muted,15);
    constexpr int count = 21;
    const int limit = std::max(0,int(rows.size())-count);
    if (previous_ != s.selected()) {
        for (int i = 0; i < int(rows.size()); ++i) {
            if (items[rows[i].index].id != s.selected()) continue;
            if (i < scroll_ || i >= scroll_+count) scroll_ = i-count/2;
            break;
        }
        previous_ = s.selected();
    }
    if (interactive && pointer_.x >= 0 && pointer_.x < 206) scroll_ -= int(GetMouseWheelMove()*3);
    scroll_ = std::clamp(scroll_,0,limit);
    BeginScissorMode(6,98,192,630);
    for (int i = scroll_; i < std::min(int(rows.size()),scroll_+count); ++i) {
        const auto& row = rows[i];
        const auto& e = items[row.index];
        const int x = 18 + int(std::min<std::size_t>(row.depth,6))*13;
        const int y = 98 + (i-scroll_)*30;
        const bool active = e.id == s.selected();
        const bool over = inside(pointer_,{6,float(y),192,30});
        if (active || over) DrawRectangleRounded({6,float(y),192,29},.22f,4,active ? selected : raised);
        if (over && clicked_) result_ = {Op::Select,e.id};
        if (row.depth) DrawLine(x-10,y+15,x-4,y+15,muted);
        const Color shape = e.flat() ? Color{157,162,255,255} : accent;
        if (e.kind=="sphere" || e.kind=="disc") DrawCircleLines(x+6,y+15,5,shape);
        else DrawRectangleLines(x,y+9,12,12,shape);
        text(x+22,y+5,e.id.c_str(),active ? accent : ink,17);
    }
    EndScissorMode();
    if (limit) {
        const int thumb = std::max(16,630*count/int(rows.size()));
        DrawRectangle(201,98+scroll_*(630-thumb)/limit,3,thumb,muted);
    }
}

void Panels::inspector(const Session& s) {
    DrawRectangle(1190,56,250,678,panel);
    const int x = 1206;
    text(x,72,"INSPECTOR",muted,15);
    const auto* e = s.selection();
    if (!e) {
        text(x,112,"Select an object",ink,18);
        return;
    }
    BeginScissorMode(x,99,218,61);
    text(x,100,e->id.c_str(),ink,22);
    text(x,130,TextFormat("%s    /    %s",e->flat() ? "2D" : "3D",e->kind.c_str()),accent);
    EndScissorMode();
    auto vector = [&](int y, const char* label, const char* key, Vec3 v) {
        text(x,y,label,muted,15);
        for (int i = 0; i < 3; ++i) {
            const int top = y+24+i*32;
            text(x+4,top+5,i==0 ? "X" : i==1 ? "Y" : "Z",axes[i]);
            text(x+30,top+5,TextFormat("%.2f",v[i]),ink);
            button(x+151,top,30,"-",{Op::Adjust,key,i,-1});
            button(x+187,top,30,"+",{Op::Adjust,key,i,1});
        }
    };
    vector(160,"LOCAL POSITION","position",e->position);
    vector(289,"SIZE","size",e->size);
    vector(418,"VELOCITY","velocity",e->velocity);
    text(x,547,"TINT",muted,15);
    text(x+135,547,e->color.c_str(),ink);
    for (int i = 0; i < 8; ++i) {
        const auto hex = palette[i];
        Rectangle swatch{float(x+28*i),572,21,21};
        DrawRectangleRounded(swatch,.3f,4,GetColor(unsigned(std::strtoul(hex+1,nullptr,16))*256u+255u));
        if (e->color == hex || inside(pointer_,swatch)) DrawRectangleLines(x+28*i-2,570,25,25,ink);
        if (clicked_ && inside(pointer_,swatch)) result_ = {Op::Color,hex};
    }
    text(x,611,"Body",muted);
    button(x+63,606,154,e->body==Body::Static ? "Static" : e->body==Body::Kinematic ?
           "Kinematic" : "None",{Op::Body},e->trigger == Trigger::None);
    button(x,646,103,"Parent",{Op::Parent},!e->parent.empty());
    button(x+113,646,104,"Detach",{Op::Detach},!e->parent.empty());
    button(x,686,103,"Duplicate",{Op::Clone});
    button(x+113,686,104,"Delete",{Op::Delete});
}

Action Panels::draw(const Session& s, Texture2D image, Vector2 pointer, const std::string& file,
                    const std::string& status, bool playing, bool closing, bool click, Tool tool) {
    result_ = {};
    pointer_ = pointer;
    clicked_ = click && !closing && !playing;
    ClearBackground(background);
    DrawRectangle(0,0,canvasW,55,panel);
    DrawRectangle(18,16,6,24,accent);
    DrawRectangle(32,16,6,24,accent);
    DrawRectangle(24,25,8,6,accent);
    text(49,15,"Haniya Studio",ink,22);
    button(218,13,68,"Save",{Op::Save},s.dirty());
    button(294,13,68,"Undo",{Op::Undo},s.canUndo());
    button(370,13,68,"Redo",{Op::Redo},s.canRedo());
    clicked_ = click && !closing;
    button(647,13,102,playing ? "Stop" : "Play",{Op::Play},true,true);
    clicked_ = click && !closing && !playing;
    text(1206,18,TextFormat("Revision %llu  /  %s",
         static_cast<unsigned long long>(s.scene().revision),s.dirty() ? "Modified" : "Saved"),s.dirty() ? GOLD : muted);
    hierarchy(s,!playing && !closing);
    text(218,69,playing ? "GAME" : "SCENE",accent,15);
    BeginScissorMode(282,58,274,39);
    text(284,68,file.c_str(),ink,17);
    EndScissorMode();
    if (!playing) {
        button(570,63,91,"Move  G",{Op::Move},true,tool == Tool::Move);
        button(667,63,91,"Size  T",{Op::Resize},true,tool == Tool::Resize);
        button(764,63,91,"Rotate  R",{Op::Rotate},true,tool == Tool::Rotate);
    }
    else text(782,69,"960 x 540",muted,15);
    button(906,63,116,s.scene().camera.orthographic ? "Orthographic" : "Perspective",{Op::Projection});
    button(1030,63,148,"Focus selection",{Op::Focus},s.selection() && !s.selection()->flat());
    DrawTextureRec(image,{0,0,float(width),-float(height)},{viewport.x,viewport.y},WHITE);
    DrawRectangle(218,652,960,72,panel);
    text(234,678,"CREATE",muted,15);
    int bx = 315;
    for (auto kind : {"box","sphere","rect","disc"}) {
        button(bx,674,80,kind,{Op::Create,kind});
        bx += 89;
    }
    text(704,679,playing ? "WASD  Move      R  Restart      Space  Stop" :
         tool == Tool::Rotate ? "Drag ring    /    3D: X Y Z    /    2D: Z    /    Ctrl: 15 deg" :
         "Q / E  Orbit      Wheel  Zoom      Home  Reset      Space  Play",muted,15);
    inspector(s);
    DrawLine(0,734,canvasW,734,line);
    text(16,742,status.c_str(),ink,15);
    if (closing) {
        DrawRectangle(0,0,canvasW,canvasH,{0,0,0,180});
        DrawRectangleRounded({482,302,476,164},.08f,6,panel);
        text(508,325,"Save changes before closing?",ink,22);
        text(508,359,"Discarding removes all unsaved edits.",muted);
        clicked_ = click;
        button(508,408,126,"Cancel",{Op::Cancel});
        button(650,408,126,"Discard",{Op::Discard});
        button(792,408,140,"Save and close",{Op::Save},true,true);
    }
    return result_;
}
}
