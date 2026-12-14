#include "Studio/Panels.hpp"
#include "Audio/Playback.hpp"
#include "Observation.hpp"
#include "Offscreen.hpp"
#include <algorithm>
#include <cmath>

namespace haniya {
namespace {
using namespace studio;

void adjust(Session& s, const Action& action) {
    const auto* e = s.selection();
    if (!e) return;
    const auto& key = action.value;
    auto v = key == "position" ? e->position : key == "size" ? e->size : e->velocity;
    v[action.axis] += action.sign * (e->flat() ? 1.f : .1f);
    s.change({{key,v}});
}

void cameraInput(Session& s, Op op, int orbit, float wheel) {
    auto rig = s.scene().camera;
    if (IsKeyPressed(KEY_HOME)) {
        rig = {};
    } else if (IsKeyPressed(KEY_F) || op == Op::Focus) {
        if (!s.selection() || s.selection()->flat()) throw std::invalid_argument("Select a 3D object first");
        for (int a = 0; a < 3; ++a) rig.position[a] -= rig.target[a];
        rig.target = {};
        rig.follow = s.selected();
    } else {
        if (IsKeyPressed(KEY_O) || op == Op::Projection) rig.orthographic = !rig.orthographic;
        const float zoom = std::pow(.88f,wheel);
        if (rig.orthographic) rig.span = std::clamp(rig.span * zoom,.01f,1000.f);
        const float scale = rig.orthographic ? 1.f : zoom;
        const float angle = orbit * .15f;
        const float x = rig.position[0] - rig.target[0];
        const float z = rig.position[2] - rig.target[2];
        rig.position[0] = rig.target[0] + scale*(x*std::cos(angle) + z*std::sin(angle));
        rig.position[1] = rig.target[1] + scale*(rig.position[1] - rig.target[1]);
        rig.position[2] = rig.target[2] + scale*(z*std::cos(angle) - x*std::sin(angle));
    }
    s.camera(rig);
}

void controls(Session& s, const RenderAssets& assets, Action action, Vector2 pointer) {
    const auto* e = s.selection();
    const bool over = CheckCollisionPointRec(pointer,viewport);
    const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    auto key = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
    const int orbit = key(KEY_E) - key(KEY_Q);
    const float wheel = over ? GetMouseWheelMove() : 0;
    if (orbit || wheel || IsKeyPressed(KEY_O) || IsKeyPressed(KEY_HOME) || IsKeyPressed(KEY_F) ||
        action.op == Op::Projection || action.op == Op::Focus) {
        cameraInput(s,action.op,orbit,wheel);
        return;
    }
    if (ctrl && IsKeyPressed(KEY_Z)) action.op = Op::Undo;
    else if (ctrl && IsKeyPressed(KEY_Y)) action.op = Op::Redo;
    else if (ctrl && IsKeyPressed(KEY_D)) action.op = Op::Clone;
    else if (IsKeyPressed(KEY_DELETE)) action.op = Op::Delete;
    else if (IsKeyPressed(KEY_P)) action.op = Op::Parent;
    else if (IsKeyPressed(KEY_U)) action.op = Op::Detach;
    else if (over && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        const auto pixel = Vector2{pointer.x-viewport.x,pointer.y-viewport.y};
        action = {Op::Select,pick(s.view(),assets,viewCamera(s.view().camera),width,height,pixel)};
    }
    switch (action.op) {
    case Op::Undo: s.undo(); break;
    case Op::Redo: s.redo(); break;
    case Op::Clone: s.duplicate(); break;
    case Op::Delete: s.remove(); break;
    case Op::Create: s.add(action.value); break;
    case Op::Parent: if (e && !e->parent.empty()) s.select(e->parent); break;
    case Op::Detach: if (e && !e->parent.empty()) s.reparent(""); break;
    case Op::Select:
        if (e && shift && !action.value.empty()) s.reparent(action.value);
        else s.select(action.value);
        break;
    case Op::Adjust: adjust(s,action); break;
    case Op::Color: s.change({{"color",action.value}}); break;
    case Op::Body:
        if (e) {
            const auto mode = e->body == Body::Kinematic ? "none" :
                e->body == Body::Static || e->id == "player" || e->velocity != Vec3{} ? "kinematic" : "static";
            s.change({{"body",mode}});
        }
        break;
    default:
        if (e) {
            const int x = key(KEY_RIGHT)-key(KEY_LEFT), y = key(KEY_UP)-key(KEY_DOWN);
            const int z = key(KEY_PAGE_UP)-key(KEY_PAGE_DOWN);
            if (!x && !y && !z) return;
            auto pos = e->position;
            pos[0] += x * (e->flat() ? 4.f : .1f);
            pos[1] += y * (e->flat() ? -4.f : .1f);
            pos[2] += z * .1f;
            s.change({{"position",pos}});
        }
    }
}
}

void edit(const std::filesystem::path& file, const char* screenshot, const char* selection,
          std::string_view tool) {
    using namespace studio;
    Session session(file);
    if (selection) session.select(selection);
    Window window("Haniya Studio",screenshot != nullptr,canvasW,canvasH,true);
    if (!screenshot) {
        SetExitKey(KEY_NULL);
        SetWindowMinSize(900,480);
        const auto monitor = GetCurrentMonitor();
        const float fit = std::min({1.f,(GetMonitorWidth(monitor)-40.f)/canvasW,
                                    (GetMonitorHeight(monitor)-100.f)/canvasH});
        if (fit < 1.f) {
            SetWindowSize(int(canvasW*fit),int(canvasH*fit));
            SetWindowPosition(20,40);
        }
    }
    RenderAssets assets(session.scene(),file,RenderAssets::Usage::Editor);
    Target target, canvas(canvasW,canvasH);
    SetTextureFilter(canvas.texture.texture,TEXTURE_FILTER_BILINEAR);
    Panels panels;
    Gizmo gizmo;
    if (tool == "rotate") gizmo.tool = Tool::Rotate;
    else if (tool == "size") gizmo.tool = Tool::Resize;
    else if (tool != "move") throw std::invalid_argument("expected move, size or rotate");
    std::optional<Simulation> play;
    std::optional<Playback> audio;
    bool closing = false;
    const auto name = file.filename().string();
    const std::string ready = "Drag axes or center    /    Ctrl to snap    /    Shift-click to parent    /    Ctrl+D to duplicate";
    std::string status = ready;
    for (;;) {
        bool handled = gizmo.active();
        if (gizmo.active() && (IsKeyPressed(KEY_ESCAPE) || !IsWindowFocused())) {
            gizmo.cancel();
            status = "Drag cancelled";
        } else if (!screenshot && (WindowShouldClose() || IsKeyPressed(KEY_ESCAPE))) {
            gizmo.cancel();
            if (closing) closing = false;
            else if (!session.dirty()) break;
            else { closing = true; audio.reset(); play.reset(); }
        }
        const CanvasFit fit(GetScreenWidth(),GetScreenHeight());
        const auto mouse = screenshot ? Vector2{-1,-1} : fit.local(GetMousePosition());
        const Vector2 pixel{mouse.x-viewport.x,mouse.y-viewport.y};
        if (!screenshot && !play && !closing && !handled && IsMouseButtonPressed(MOUSE_LEFT_BUTTON) &&
            !IsKeyDown(KEY_LEFT_SHIFT) && !IsKeyDown(KEY_RIGHT_SHIFT))
            handled = gizmo.begin(session,pixel);
        if (gizmo.active()) {
            gizmo.update(session,pixel,IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL));
            status = gizmo.description();
        }
        {
            Pass pass(target.texture);
            if (play) drawGame(*play,assets);
            else {
                const auto& scene = gizmo.view(session);
                drawScene(scene,assets,viewCamera(scene.camera),width,height,session.selected());
                gizmo.draw(session,pixel);
            }
        }
        Action action;
        {
            Pass pass(canvas.texture);
            const auto* selected = session.selection();
            const bool rotate = gizmo.tool == Tool::Rotate && selected && status == ready;
            const auto message = rotate ? TextFormat("Rotate world %c    /    Local XYZ   %.2f   %.2f   %.2f deg    /    Drag clockwise for positive angles",
                "XYZ"[selected->flat() ? 2 : gizmo.rotationAxis],selected->rotation[0],
                selected->rotation[1],selected->rotation[2]) : status.c_str();
            action = panels.draw(session,target.texture.texture,mouse,name,message,play.has_value(),closing,
                                 !screenshot && !handled && IsMouseButtonPressed(MOUSE_LEFT_BUTTON),gizmo.tool);
        }
        if (screenshot) { saveTarget(canvas,screenshot); break; }
        try {
            if (closing && action.op == Op::Discard) break;
            if (handled) {
                if (gizmo.active() && !IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
                    gizmo.finish(session);
                    status = ready;
                }
            } else if (closing && action.op == Op::Cancel) closing = false;
            else if (!play && (action.op == Op::Save || ((IsKeyDown(KEY_LEFT_CONTROL) ||
                IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_S)))) {
                session.save();
                if (closing) break;
                status = "Saved";
            } else if (!closing && (action.op == Op::Play || IsKeyPressed(KEY_SPACE))) {
                if (play) { audio.reset(); play.reset(); status = ready; }
                else {
                    auto scene = session.scene();
                    loadScript(scene,file);
                    play.emplace(std::move(scene));
                    audio.emplace(session.scene(),file);
                    status = "Preview    /    WASD move    /    R restart    /    Space stop";
                }
            } else if (play) {
                if (IsKeyPressed(KEY_R)) {
                    auto scene = session.scene();
                    loadScript(scene,file);
                    audio->reset();
                    play.emplace(std::move(scene));
                }
                play->advance(GetFrameTime(),keyboard());
                audio->update(*play);
            } else if (!closing) {
                if (action.op != Op::None || IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) status = ready;
                const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
                if (action.op == Op::Move || IsKeyPressed(KEY_G)) { gizmo.tool = Tool::Move; status = ready; }
                else if (action.op == Op::Resize || IsKeyPressed(KEY_T)) { gizmo.tool = Tool::Resize; status = ready; }
                else if (action.op == Op::Rotate || IsKeyPressed(KEY_R)) { gizmo.tool = Tool::Rotate; status = ready; }
                else if (!ctrl && gizmo.tool == Tool::Rotate && session.selection() && !session.selection()->flat() &&
                         (IsKeyPressed(KEY_X) || IsKeyPressed(KEY_Y) || IsKeyPressed(KEY_Z))) {
                    gizmo.rotationAxis = IsKeyPressed(KEY_X) ? 0 : IsKeyPressed(KEY_Y) ? 1 : 2;
                    status = ready;
                }
                else controls(session,assets,std::move(action),mouse);
            }
        } catch (const std::exception& error) {
            gizmo.cancel();
            audio.reset();
            play.reset();
            closing = false;
            status = error.what();
        }
        BeginDrawing();
        ClearBackground(BLACK);
        DrawTexturePro(canvas.texture.texture,{0,0,float(canvasW),-float(canvasH)},fit.dest,{},0,WHITE);
        EndDrawing();
    }
}
}
