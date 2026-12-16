#include "Gizmo.hpp"
#include "Apps/ViewportSize.hpp"
#include "Engine/Rotation.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace haniya::studio {
namespace {
constexpr int centerHandle = 3;
constexpr float arm = 60;
constexpr float radius = 64;
constexpr ImU32 colors[] = {IM_COL32(232,113,117,255),IM_COL32(114,194,135,255),IM_COL32(106,166,239,255)};
constexpr base::Vec3 basis[] = {{1,0,0},{0,1,0},{0,0,1}};
constexpr float radians = std::numbers::pi_v<float>/180;
constexpr float degrees = 180/std::numbers::pi_v<float>;

ImVec2 difference(ImVec2 a, ImVec2 b) { return {a.x-b.x,a.y-b.y}; }
ImVec2 scaled(ImVec2 v, float s) { return {v.x*s,v.y*s}; }
float dot(ImVec2 a, ImVec2 b) { return a.x*b.x+a.y*b.y; }
float length(ImVec2 v) { return std::sqrt(dot(v,v)); }
ImVec2 rotated(ImVec2 v, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {v.x*c-v.y*s,v.x*s+v.y*c};
}

base::Vec3 xyz(const Vec3& v) { return {v[0],v[1],v[2]}; }
base::Vec3 unit(base::Vec3 v) {
    const float n = base::length(v);
    return n > 0 ? v*(1/n) : base::Vec3{};
}

struct Axis {
    ImVec2 direction{};
    float pixelsPerUnit = 0;
    float depthRate = 0;
};
struct Handles {
    ImVec2 center{};
    base::Vec3 right{1,0,0}, up{0,-1,0}, forward{};
    float scale = 1;
    std::array<Axis,3> axes{};
    bool visible = false;
};

Handles project(const Scene& world, std::size_t index) {
    const auto& e = world.entities[index];
    const auto& p = e.position;
    Handles h;
    if (e.flat()) {
        h.center = {p[0],p[1]};
        h.axes[0] = {{1,0},1,0};
        h.axes[1] = {{0,1},1,0};
    } else {
        const auto& camera = world.camera;
        const auto eye = xyz(camera.position);
        h.forward = unit(xyz(camera.target)-eye);
        const auto up = std::abs(h.forward.y) > .99999f ? base::Vec3{0,0,-1} : base::Vec3{0,1,0};
        h.right = unit(base::cross(h.forward,up));
        h.up = base::cross(h.right,h.forward);
        const auto relative = xyz(p)-eye;
        const float depth = base::dot(relative,h.forward);
        if (depth <= .01f) return h;
        const bool ortho = camera.orthographic;
        h.scale = height / (ortho ? camera.span : 2*depth*std::tan(camera.fov*radians*.5f));
        const ImVec2 offset{base::dot(relative,h.right)*h.scale,-base::dot(relative,h.up)*h.scale};
        h.center = {width*.5f+offset.x,height*.5f+offset.y};
        for (int a = 0; a < 3; ++a) {
            const float rate = ortho ? 0 : base::dot(basis[a],h.forward)/depth;
            const ImVec2 derivative{base::dot(basis[a],h.right)*h.scale - offset.x*rate,
                                   -base::dot(basis[a],h.up)*h.scale - offset.y*rate};
            const float slope = length(derivative);
            if (slope < h.scale*.05f) continue; // axis nearly parallel to the viewing ray
            h.axes[a] = {scaled(derivative,1/slope),slope,rate};
        }
    }
    h.visible = h.center.x >= 0 && h.center.x < width && h.center.y >= 0 && h.center.y < height;
    return h;
}

std::optional<base::Vec3> groundHit(const Scene& world, const Handles& h, ImVec2 pixel, float y) {
    const auto& camera = world.camera;
    auto origin = xyz(camera.position);
    auto direction = h.forward;
    const auto offset = h.right*(pixel.x-width*.5f) + h.up*(height*.5f-pixel.y);
    if (camera.orthographic)
        origin = origin + offset*(1/h.scale);
    else
        direction = unit(direction + offset*(2*std::tan(camera.fov*radians*.5f)/height));
    if (std::abs(direction.y) < .08f) return {};
    const float t = (y-origin.y)/direction.y;
    if (t <= 0) return {};
    auto point = origin + direction*t;
    point.y = y;
    return point;
}

int hit(const Handles& h, ImVec2 pixel, Tool tool, int rotationAxis, float scale) {
    if (!h.visible) return -1;
    const auto delta = scaled(difference(pixel,h.center),scale);
    if (tool == Tool::Rotate)
        return std::abs(length(delta)-radius) <= 8 ? rotationAxis : -1;
    if (length(delta) <= 10) return centerHandle;
    int best = -1;
    float distance = 9;
    for (int a = 0; a < 3; ++a) {
        const auto& axis = h.axes[a];
        if (!axis.pixelsPerUnit) continue;
        const float along = std::clamp(dot(delta,axis.direction),15.f,arm);
        const float d = length(difference(delta,scaled(axis.direction,along)));
        if (d < distance) { distance = d; best = a; }
    }
    return best;
}

const Vec3& property(const Entity& e, Tool tool) {
    return tool == Tool::Move ? e.position : tool == Tool::Rotate ? e.rotation : e.size;
}
}

const Scene& Gizmo::view(const Session& s) const {
    return drag_ ? drag_->preview : s.editorView();
}

bool Gizmo::begin(const Session& s, ImVec2 pixel, bool direct) {
    const auto* e = s.selection();
    if (!e || active() || pixel.x < 0 || pixel.y < 0 || pixel.x >= width || pixel.y >= height) return false;
    const auto index = std::size_t(e-s.scene().entities.data());
    const auto& world = s.editorView();
    const auto h = project(world,index);
    if (direct && e->size[0]*h.scale >= width*.8f &&
        (e->flat() ? e->size[1] >= height*.8f :
         e->size[2]*h.scale >= height*.8f && e->size[1] <= .15f*std::min(e->size[0],e->size[2])))
        return false;
    const int axis = direct ? centerHandle : hit(h,pixel,tool,e->flat() ? 2 : rotationAxis,displayScale);
    const auto mode = direct ? Tool::Move : tool;
    if (!h.visible || axis < 0 || (mode == Tool::Rotate && axis > 2)) return false;
    Drag drag{world,index,{},axis,pixel,property(*e,mode),mode};
    drag.ground = direct && !e->flat();
    if (drag.ground) drag.grab = groundHit(world,h,pixel,world.entities[index].position[1]);
    if (!e->parent.empty()) {
        for (const auto& parent : s.view().entities)
            if (parent.id == e->parent) { drag.parentRotation = parent.rotation; break; }
    }
    // Session rows are in parent-first order, so a subtree is one contiguous range.
    std::size_t depth = 0;
    for (auto row : s.rows()) {
        if (row.index == index) depth = row.depth;
        else if (drag.subtree.empty()) continue;
        else if (row.depth <= depth) break;
        drag.subtree.push_back(row.index);
    }
    drag_ = std::move(drag);
    return true;
}

void Gizmo::update(const Session& s, ImVec2 pixel, bool snap) {
    if (!drag_) return;
    auto& d = *drag_;
    const auto& original = s.scene().entities[d.index];
    const auto h = project(s.editorView(),d.index);
    if (d.tool == Tool::Rotate) {
        const auto from = difference(d.start,h.center);
        const auto to = difference(pixel,h.center);
        if (length(to) < 4) return; // Direction is undefined at the pivot.
        d.angle = std::atan2(from.x*to.y-from.y*to.x,dot(from,to))*degrees;
        if (snap) d.angle = std::round(d.angle/15)*15;
        d.value = original.rotation;
        const auto& world = s.view().entities;
        if (d.angle == 0) {
            for (auto i : d.subtree) {
                d.preview.entities[i].position = world[i].position;
                d.preview.entities[i].rotation = world[i].rotation;
            }
            return;
        }
        const auto& pivot = world[d.index].position;
        Vec3 angles{};
        angles[d.axis] = d.angle;
        const auto turn = rotation(angles);
        for (auto i : d.subtree) {
            auto& out = d.preview.entities[i];
            auto offset = world[i].position;
            for (int a = 0; a < 3; ++a) offset[a] -= pivot[a];
            offset = turn.apply(offset);
            for (int a = 0; a < 3; ++a) out.position[a] = pivot[a]+offset[a];
            if (original.flat()) out.rotation[2] = world[i].rotation[2]+d.angle;
            else out.rotation = (turn*rotation(world[i].rotation)).degrees();
        }
        if (original.flat()) d.value[2] += d.angle;
        else d.value = (rotation(d.parentRotation).inverted()*turn*rotation(world[d.index].rotation)).degrees();
        return;
    }
    const auto offset = difference(pixel,d.start);
    const float increment = original.flat() ? 8.f : .25f;
    auto quantize = [&](float value) { return snap ? std::round(value/increment)*increment : value; };
    Vec3 delta{};
    if (d.ground) {
        base::Vec3 v;
        if (d.grab) {
            const auto point = groundHit(d.preview,h,pixel,d.grab->y);
            if (!point) return; // Hold the last valid preview across the horizon.
            v = *point - *d.grab;
        } else {
            // Choose this mapping once at mouse-down so crossing the horizon
            // cannot switch between two incompatible grab offsets.
            const base::Vec3 forward{h.right.z,0,-h.right.x};
            v = h.right*(offset.x/h.scale) - forward*(offset.y/h.scale);
        }
        delta = {quantize(v.x),0,quantize(v.z)};
    } else if (d.axis == centerHandle) {
        const auto v = h.right*(offset.x/h.scale) - h.up*(offset.y/h.scale);
        delta = {quantize(v.x),quantize(v.y),quantize(v.z)};
    } else {
        const auto& axis = h.axes[d.axis];
        const float pixels = dot(offset,axis.direction);
        // Invert perspective projection: pixels = delta * slope / (1 + delta * depthRate).
        const float denominator = std::max(axis.pixelsPerUnit*.05f,axis.pixelsPerUnit-pixels*axis.depthRate);
        delta[d.axis] = d.tool == Tool::Move ? quantize(pixels/denominator) : quantize(2*pixels/denominator);
    }
    if (d.tool == Tool::Move) {
        d.value = original.position;
        const auto local = rotation(d.parentRotation).inverse(delta);
        for (int a = 0; a < 3; ++a) d.value[a] += local[a];
        for (auto i : d.subtree) {
            const auto& start = s.view().entities[i].position;
            for (int a = 0; a < 3; ++a) d.preview.entities[i].position[a] = start[a]+delta[a];
        }
    } else {
        const float minimum = original.flat() ? 1.f : .01f;
        d.value = original.size;
        if ((d.axis != centerHandle && delta[d.axis] == 0) ||
            (d.axis == centerHandle && offset.x == offset.y)) {
            d.preview.entities[d.index].size = d.value;
            return;
        }
        if (d.axis == centerHandle) {
            const auto factor = std::exp2(std::clamp((offset.x-offset.y)/100.f,-10.f,10.f));
            for (int a = 0; a < (original.flat() ? 2 : 3); ++a)
                d.value[a] = std::max(minimum,original.size[a]+quantize(original.size[a]*(factor-1)));
        } else if (original.kind == "sphere" || original.kind == "disc") {
            for (int a = 0; a < (original.flat() ? 2 : 3); ++a)
                d.value[a] = std::max(minimum,original.size[0]+delta[d.axis]);
        } else d.value[d.axis] = std::max(minimum,original.size[d.axis]+delta[d.axis]);
        d.preview.entities[d.index].size = d.value;
    }
}

void Gizmo::finish(Session& s) {
    if (!drag_) return;
    const auto value = drag_->value;
    const auto mode = drag_->tool;
    const auto& original = s.scene().entities[drag_->index];
    const bool changed = value != property(original,mode);
    cancel();
    const char* key = mode == Tool::Move ? "position" : mode == Tool::Rotate ? "rotation" : "size";
    if (changed) s.change({{key,value}});
}

std::string Gizmo::description() const {
    if (!drag_) return {};
    char line[160];
    const auto& v = drag_->value;
    if (drag_->tool == Tool::Rotate) {
        std::snprintf(line,sizeof(line),"Rotate world %c   %+.1f deg    /    Local XYZ   %.2f   %.2f   %.2f    /    Ctrl  Snap 15 deg    /    Esc  Cancel",
                      "XYZ"[drag_->axis],drag_->angle,v[0],v[1],v[2]);
        return line;
    }
    std::snprintf(line,sizeof(line),"%s    %.3f   %.3f   %.3f      /      Ctrl  Snap      /      Esc  Cancel",
                  drag_->tool == Tool::Move ? "Position" : "Size",v[0],v[1],v[2]);
    return line;
}

void Gizmo::draw(const Session& s, ImVec2 origin, ImVec2 pixel) const {
    const auto* e = s.selection();
    if (!e) return;
    const auto h = project(view(s),std::size_t(e-s.scene().entities.data()));
    if (!h.visible) return;
    const int axis = e->flat() ? 2 : rotationAxis;
    const int highlight = drag_ ? drag_->axis : hit(h,pixel,tool,axis,displayScale);
    const ImVec2 center{origin.x+h.center.x*displayScale,origin.y+h.center.y*displayScale};
    auto* draw = ImGui::GetWindowDrawList();
    constexpr ImU32 edge = IM_COL32(14,18,25,170);
    auto point = [&](ImVec2 dir,float distance) {
        return ImVec2{center.x+distance*dir.x,center.y+distance*dir.y};
    };
    auto tag = [&](ImVec2 at,int a) {
        const auto* letter = a==0?"X":a==1?"Y":"Z";
        draw->AddText({at.x-4,at.y-7},edge,letter);
        draw->AddText({at.x-4,at.y-8},IM_COL32_WHITE,letter);
    };
    if (tool == Tool::Rotate) {
        if (axis < 0 || axis > 2) return;
        const auto color = colors[axis];
        draw->AddCircle(center,radius,edge,112,3.5f);
        draw->AddCircle(center,radius,color,112,highlight==axis ? 2.5f : 1.6f);
        for (int i=0;i<12;++i) {
            const auto dir = rotated({1,0},i*30*radians);
            draw->AddLine(point(dir,radius-1),point(dir,radius-(i%3 ? 4 : 8)),color,1.3f);
        }
        if (drag_) {
            const auto start = difference(drag_->start,h.center);
            const float n = length(start);
            const auto dir = n > 0 ? scaled(start,1/n) : ImVec2{};
            const auto end = point(rotated(dir,drag_->angle*radians),radius);
            draw->AddLine(center,point(dir,radius),IM_COL32(255,255,255,150),1);
            draw->AddLine(center,end,color,1.5f);
            draw->AddCircleFilled(end,4,IM_COL32_WHITE);
        }
        tag({center.x+radius+12,center.y},axis);
        return;
    }
    for (int a = 0; a < 3; ++a) {
        if (!h.axes[a].pixelsPerUnit) continue;
        const auto dir = h.axes[a].direction;
        const auto end = point(dir,arm);
        const auto color = a == highlight ? IM_COL32_WHITE : colors[a];
        const float r = a == highlight ? 5.f : 3.8f;
        draw->AddLine(point(dir,6),end,edge,3.25f);
        draw->AddLine(point(dir,6),end,color,1.65f);
        if (tool == Tool::Move) {
            draw->AddCircleFilled(end,r+1,edge,20);
            draw->AddCircleFilled(end,r,color,20);
        } else {
            draw->AddRectFilled({end.x-r-1,end.y-r-1},{end.x+r+1,end.y+r+1},edge,1);
            draw->AddRectFilled({end.x-r,end.y-r},{end.x+r,end.y+r},color,1);
        }
        if (highlight == a) tag(point(dir,arm+14),a);
    }
    draw->AddCircleFilled(center,6,edge,24);
    draw->AddCircle(center,4.5f,IM_COL32_WHITE,24,1.6f);
    if (highlight == centerHandle) draw->AddCircleFilled(center,3,IM_COL32_WHITE,20);
}
}
