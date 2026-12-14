#include "Studio/Panels.hpp"
#include "Studio/Platform.hpp"
#include "Audio/Playback.hpp"
#include "Engine/Document.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Replay.hpp"
#include "Observation.hpp"
#include "Offscreen.hpp"
#include <algorithm>
#include <cmath>

namespace haniya {
namespace {
using namespace studio;

void cameraInput(Session& s, Op op, int orbit, float wheel) {
    auto rig = s.scene().camera;
    if (op == Op::ResetCamera) rig = {};
    else if (op == Op::Focus || op == Op::SelectFocus) {
        if (!s.selection() || s.selection()->flat()) throw std::invalid_argument("Select a 3D object first");
        for (int a = 0; a < 3; ++a) rig.position[a] -= rig.target[a];
        rig.target = {};
        rig.follow = s.selected();
    } else {
        if (op == Op::Projection) rig.orthographic = !rig.orthographic;
        const float zoom = std::pow(.88f,wheel);
        if (rig.orthographic) rig.span = std::clamp(rig.span*zoom,.01f,1000.f);
        const float scale = rig.orthographic ? 1.f : zoom;
        const float angle = orbit*.15f;
        const float x = rig.position[0]-rig.target[0], z = rig.position[2]-rig.target[2];
        rig.position[0] = rig.target[0] + scale*(x*std::cos(angle) + z*std::sin(angle));
        rig.position[1] = rig.target[1] + scale*(rig.position[1]-rig.target[1]);
        rig.position[2] = rig.target[2] + scale*(z*std::cos(angle) - x*std::sin(angle));
    }
    s.camera(rig);
}

class Workspace {
    const std::filesystem::path file_;
    std::filesystem::path next_;
    Session session_;
    std::unique_ptr<RenderAssets> assets_;
    std::optional<Scene> baseline_;
    std::unique_ptr<RenderAssets> originalAssets_;
    std::unique_ptr<Target> before_;
    std::filesystem::path demoFile_;
    InputTape tape_;
    std::optional<Vector2> pressed_;
    Target target_;
    Panels panels_;
    Gizmo gizmo_;
    std::optional<Simulation> game_;
    std::optional<Playback> audio_;
    bool paused_ = false, closing_ = false, exit_ = false;

    void loadAssets(const Scene& scene) {
        assets_ = std::make_unique<RenderAssets>(scene,file_,RenderAssets::Usage::Editor);
    }
    void stop() {
        audio_.reset();
        game_.reset();
        panels_.demo = false;
        paused_ = false;
    }
    void demo(std::size_t tick, bool pause) {
        if (!panels_.demo || !game_ || game_->ticks() > tick) {
            stop();
            auto scene = session_.scene();
            loadScript(scene,file_);
            tape_ = InputTape::load(scene,demoFile_);
            panels_.demoLength = tape_.size();
            game_.emplace(std::move(scene));
            panels_.demo = true;
        }
        tape_.rewind();
        tape_.play(*game_,tick-game_->ticks());
        paused_ = pause;
    }
    void prepareOriginal() {
        if (!baseline_ || before_) return;
        RenderAssets source(*baseline_,file_,RenderAssets::Usage::Game);
        auto frame = std::make_unique<Target>();
        SetTextureFilter(frame->texture.texture,TEXTURE_FILTER_BILINEAR);
        {
            Pass pass(frame->texture);
            drawScene(*baseline_,source,viewCamera(baseline_->camera),width,height);
        }
        panels_.beforeImage = frame->texture.texture;
        before_ = std::move(frame);
    }
    void play() {
        stop();
        auto scene = session_.scene();
        loadScript(scene,file_);
        game_.emplace(std::move(scene));
        audio_.emplace(session_.scene(),file_);
        panels_.log("Preview started");
    }
    void requestClose() {
        gizmo_.cancel();
        stop();
        if (session_.dirty()) closing_ = true;
        else exit_ = true;
    }
    void dispatch(const Action& a) {
        auto& s = session_;
        if (a.op == Op::None) return;
        if (a.op == Op::Quit) { next_.clear(); requestClose(); return; }
        if (a.op == Op::Open) {
            next_ = resolveAsset(std::filesystem::canonical(std::filesystem::absolute(file_).parent_path()),a.value);
            requestClose();
            return;
        }
        if (a.op == Op::Cancel) { next_.clear(); closing_ = false; return; }
        if (a.op == Op::Discard) { exit_ = true; return; }
        if (a.op == Op::QuitSaved) { s.save(); exit_ = true; return; }
        if (closing_ || gizmo_.active()) return;
        if (a.op == Op::Mode) {
            panels_.layout.professional = !panels_.layout.professional;
            panels_.layout.maximized = false;
            if (panels_.demo) stop();
            if (!panels_.layout.professional && !panels_.reviewing()) s.select("");
            if (panels_.layout.professional && panels_.reviewing()) panels_.layout.focus(Layout::Properties);
            return;
        }
        if (a.op == Op::Demo) { demo(0,false); return; }
        if (a.op == Op::Seek) { demo(a.changes.at("tick").get<std::size_t>(),true); return; }
        if (a.op == Op::Takeover && panels_.demo && game_) {
            panels_.demo = false;
            paused_ = false;
            audio_.emplace(s.scene(),file_);
            return;
        }
        if (a.op == Op::CopyNote) {
            const auto filename = file_.filename().u8string();
            nlohmann::json note = {{"scene",std::string(filename.begin(),filename.end())},
                {"revision",s.scene().revision},{"request",a.value},{"unsaved",s.dirty()},
                {"camera",cameraJson(s.view().camera)}};
            if (const auto* e = s.selection()) {
                const auto i = std::size_t(e-s.scene().entities.data());
                note["object"] = serialize(s.scene()).at("entities").at(i);
                note["worldPosition"] = s.view().entities[i].position;
            }
            ImGui::SetClipboardText(note.dump(2).c_str());
            panels_.notify(ui::words("意见和场景信息已复制","Note and scene context copied"));
            return;
        }
        if (a.op == Op::Play) {
            if (game_) { stop(); panels_.log("Preview stopped"); }
            else play();
            return;
        }
        if (game_) {
            if (a.op == Op::Restart) play();
            if (a.op == Op::Pause) paused_ = !paused_;
            if (a.op == Op::Step && paused_) game_->step();
            return;
        }
        if (!a.value.empty() && a.op != Op::Create) s.select(a.value);
        switch (a.op) {
        case Op::Keep:
            panels_.proposal.clear(); baseline_.reset(); originalAssets_.reset();
            panels_.log("Proposal kept as one edit. Save to write it."); break;
        case Op::Reject:
            s.undo();
            panels_.proposal.clear();
            baseline_.reset(); originalAssets_.reset();
            panels_.log("Proposal reverted");
            break;
        case Op::Save: s.save(); panels_.log("Scene saved"); panels_.notify(ui::words("已保存","Saved")); break;
        case Op::Refresh: loadAssets(s.scene()); panels_.refresh(); panels_.log("Assets reloaded"); break;
        case Op::Undo: s.undo(); panels_.log("Undo"); break;
        case Op::Redo: s.redo(); panels_.log("Redo"); break;
        case Op::Clone: s.duplicate(); panels_.log("Duplicated " + s.selected()); break;
        case Op::Delete: {
            auto id = s.selected();
            if (!id.empty()) { s.remove(); panels_.log("Deleted " + id); }
            break;
        }
        case Op::Create: s.add(a.value); panels_.log("Created " + s.selected()); break;
        case Op::Parent: if (auto* e = s.selection(); e && !e->parent.empty()) s.select(e->parent); break;
        case Op::Detach: if (auto* e = s.selection(); e && !e->parent.empty()) s.reparent(""); break;
        case Op::Reparent: s.reparent(a.changes.at("parent").get<std::string>()); break;
        case Op::Select: s.select(a.value); break;
        case Op::Change: s.change(a.changes); panels_.log("Edited " + s.selected() + " / " + a.changes.begin().key()); break;
        case Op::Move: gizmo_.tool = Tool::Move; panels_.handles = true; break;
        case Op::Resize: gizmo_.tool = Tool::Resize; panels_.handles = true; break;
        case Op::Rotate: gizmo_.tool = Tool::Rotate; panels_.handles = true; break;
        case Op::ResetCamera: case Op::Focus: case Op::SelectFocus: case Op::Projection:
            cameraInput(s,a.op,0,0); break;
        default: break;
        }
    }
    void input(Vector2 pixel, bool focus) {
        const auto& io = ImGui::GetIO();
        auto& s = session_;
        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape,false);
        if (gizmo_.active()) {
            if (escape || !focus || ImGui::IsMouseClicked(1)) { gizmo_.cancel(); return; }
            gizmo_.update(s,pixel,io.KeyCtrl || panels_.snap);
            if (!ImGui::IsMouseDown(0)) { gizmo_.finish(s); panels_.log("Transformed "+s.selected()); }
            return;
        }
        if (!ImGui::IsMouseDown(0)) pressed_.reset();
        if (panels_.blocked || !focus) return;
        if (escape) {
            if (game_) { stop(); panels_.log("Preview stopped"); }
            else if (panels_.layout.maximized) panels_.layout.maximized = false;
            else s.select("");
            return;
        }
        if (game_) return;
        if (!panels_.layout.professional) {
            if (panels_.reviewing()) return;
            if (panels_.view.hovered && ImGui::IsMouseClicked(0)) {
                auto id = pick(s.view(),*assets_,viewCamera(s.view().camera),width,height,pixel);
                s.select(std::move(id));
                if (s.selection()) pressed_ = pixel;
            }
            if (pressed_ && ImGui::IsMouseDragging(0,3) && gizmo_.begin(s,*pressed_,true)) {
                pressed_.reset();
                gizmo_.update(s,pixel,false);
            }
            return;
        }
        if (panels_.reviewing()) {
            if (panels_.view.hovered && ImGui::IsMouseClicked(0))
                s.select(pick(s.view(),*assets_,viewCamera(s.view().camera),width,height,pixel));
            return;
        }
        if (panels_.view.hovered && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))) {
            const bool left = ImGui::IsMouseClicked(0);
            if (left && !io.KeyShift && panels_.handles && gizmo_.begin(s,pixel)) return;
            auto id = pick(s.view(),*assets_,viewCamera(s.view().camera),width,height,pixel);
            if (left && io.KeyShift && s.selection() && !id.empty()) s.reparent(id);
            else s.select(std::move(id));
        }
        auto key = [](ImGuiKey k) { return int(ImGui::IsKeyPressed(k)); };
        const auto orbit = key(ImGuiKey_E)-key(ImGuiKey_Q);
        const auto wheel = panels_.view.hovered ? io.MouseWheel : 0;
        if (!panels_.flat && (orbit || wheel)) cameraInput(s,Op::None,orbit,wheel);
        const auto* e = s.selection();
        if (!e || !panels_.view.hovered) return;
        const int x = key(ImGuiKey_RightArrow)-key(ImGuiKey_LeftArrow);
        const int y = key(ImGuiKey_UpArrow)-key(ImGuiKey_DownArrow);
        const int z = key(ImGuiKey_PageUp)-key(ImGuiKey_PageDown);
        if (!x && !y && !z) return;
        auto pos = e->position;
        pos[0] += x*(e->flat()?4.f:.1f);
        pos[1] += y*(e->flat()?-4.f:.1f);
        pos[2] += z*.1f;
        s.change({{"position",pos}});
    }
public:
    Workspace(const std::filesystem::path& file, const char* selection, std::string_view tool, const char* proposal)
        : file_(file), session_(file), panels_(file) {
        session_.select(selection ? selection : "");
        demoFile_ = file;
        demoFile_.replace_extension(".replay.json");
        if (!proposal && std::filesystem::is_regular_file(demoFile_)) {
            try { panels_.demoLength = InputTape::load(session_.scene(),demoFile_).size(); }
            catch (const std::exception& e) { panels_.log(e.what(),true); }
        }
        if (proposal) {
            baseline_ = session_.view();
            auto report = session_.rehearse(readDocument(proposal));
            if (session_.dirty()) {
                panels_.proposal = std::move(report);
                // Start the wipe on the proposed selection, not in empty space.
                if (const auto* e = session_.selection()) {
                    const auto& world = session_.view();
                    const auto pos = world.entities[std::size_t(e-session_.scene().entities.data())].position;
                    const float x = e->flat() ? pos[0] : GetWorldToScreenEx({pos[0],pos[1],pos[2]},
                        viewCamera(world.camera),width,height).x;
                    if (std::isfinite(x)) panels_.compareAt(std::clamp(x/width,.18f,.82f));
                }
            }
            else baseline_.reset();
        }
        loadAssets(session_.scene());
        session_.prepareAssets = [this](const Scene& scene) { loadAssets(scene); };
        SetTextureFilter(target_.texture.texture,TEXTURE_FILTER_BILINEAR);
        if (tool == "rotate") gizmo_.tool = Tool::Rotate;
        else if (tool == "size") gizmo_.tool = Tool::Resize;
        else if (tool != "move") throw std::invalid_argument("expected move, size or rotate");
        panels_.log(std::to_string(session_.rows().size())+" objects loaded");
        panels_.status = "Ready";
    }
    Layout& layout() { return panels_.layout; }
    void showDemo(std::size_t tick) {
        if (!panels_.demoLength || tick > panels_.demoLength)
            throw std::invalid_argument("missing companion replay or tick past end");
        demo(tick,true);
    }
    const auto& file() const { return file_; }
    const auto& requestedFile() const { return next_; }
    void resume(const std::string& error) {
        next_.clear();
        closing_ = exit_ = false;
        panels_.log(error,true);
        if (panels_.layout.professional) panels_.layout.focus(Layout::Console);
        else panels_.notify(error,true);
    }
    bool frame(bool hidden) {
        if (!hidden && WindowShouldClose()) { next_.clear(); requestClose(); }
        if (!panels_.layout.professional && panels_.reviewing()) prepareOriginal();
        const auto action = panels_.draw(session_,target_.texture.texture,gizmo_,bool(game_),paused_,
                                         game_ ? game_->ticks() : 0,closing_);
        const auto pixel = panels_.view.pixel(ImGui::GetMousePos());
        if (!hidden) try {
            if (panels_.original && baseline_ && !originalAssets_)
                originalAssets_ = std::make_unique<RenderAssets>(*baseline_,file_,RenderAssets::Usage::Editor);
            if (action.op == Op::None) input(pixel,IsWindowFocused());
            else dispatch(action);
            if (game_) {
                if (panels_.demo) {
                    if (!paused_) tape_.advance(*game_,GetFrameTime());
                    if (game_->ticks() == tape_.size()) paused_ = true;
                } else {
                    if (!paused_ && !closing_) game_->advance(GetFrameTime(),panels_.blocked ? Input{} : keyboard());
                    if (audio_) audio_->update(*game_);
                }
            }
        } catch (const std::exception& error) {
            gizmo_.cancel(); stop();
            resume(error.what());
        }
        if (panels_.view.size.x > 0) {
            Pass pass(target_.texture);
            if (game_ && panels_.demo)
                drawScene(game_->world(),*assets_,viewCamera(game_->world().camera),width,height);
            else if (game_) drawGame(*game_,*assets_);
            else if (panels_.original && baseline_ && originalAssets_)
                drawScene(*baseline_,*originalAssets_,viewCamera(baseline_->camera),width,height);
            else {
                const auto& scene = panels_.preview ? *panels_.preview : gizmo_.view(session_);
                drawScene(scene,*assets_,viewCamera(scene.camera),width,height,
                          !panels_.layout.professional || panels_.reviewing() ?
                              std::string_view{} : std::string_view(session_.selected()));
            }
        }
        return !exit_;
    }
};
}

std::filesystem::path edit(const std::filesystem::path& file, const char* screenshot, const char* selection,
          std::string_view tool, const char* proposal, std::string_view mode, int demoTick) {
    using namespace studio;
    const bool hidden = screenshot != nullptr;
    Window window("HaniyaEngine",hidden,canvasW,canvasH,true);
    if (!hidden) {
        SetExitKey(KEY_NULL);
        SetWindowMinSize(960,600);
        const int monitor = GetCurrentMonitor();
        const int w = std::min(canvasW,GetMonitorWidth(monitor)-48);
        const int h = std::min(canvasH,GetMonitorHeight(monitor)-100);
        if (w < canvasW || h < canvasH) { SetWindowSize(w,h); SetWindowPosition(24,40); }
    }
    Platform platform;
    auto workspace = std::make_unique<Workspace>(file,selection,tool,proposal);
    if (hidden) {
        if (demoTick >= 0) workspace->showDemo(std::size_t(demoTick));
        workspace->layout().professional = mode == "pro" || (mode.empty() && selection != nullptr);
        Target canvas(canvasW,canvasH);
        // Allow dock nodes, scroll targets and lazy asset previews to settle.
        for (int i=0; i<5; ++i) {
            platform.begin(true);
            workspace->frame(true);
            Pass pass(canvas.texture);
            ClearBackground(BLACK);
            platform.render();
        }
        saveTarget(canvas,screenshot);
        return file;
    }
    workspace->layout().load(Layout::preferences());
    if (!mode.empty()) workspace->layout().professional = mode == "pro";
    if (proposal && workspace->layout().professional) workspace->layout().focus(Layout::Properties);
    bool open = true;
    while (open) {
        platform.begin();
        open = workspace->frame(false);
        BeginDrawing();
        ClearBackground(BLACK);
        platform.render();
        EndDrawing();
        if (!open && !workspace->requestedFile().empty()) {
            try {
                auto next = std::make_unique<Workspace>(workspace->requestedFile(),nullptr,"move",nullptr);
                next->layout() = workspace->layout();
                workspace = std::move(next);
            } catch (const std::exception& error) {
                workspace->resume(error.what());
            }
            open = true;
        }
    }
    workspace->layout().store(Layout::preferences());
    return workspace->file();
}
}
