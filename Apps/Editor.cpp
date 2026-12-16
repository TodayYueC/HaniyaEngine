#include "raylib.h"
#include "Studio/Panels.hpp"
#include "Studio/Platform.hpp"
#include "Studio/Feedback.hpp"
#include "Studio/Inbox.hpp"
#include "Studio/Dispatch.hpp"
#include "Studio/ProjectHub.hpp"
#include "Studio/QuickEdit.hpp"
#include "Projects.hpp"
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
    s.resetEditorView();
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
    Inbox inbox_;
    Dispatch codex_;
    std::filesystem::path agent_;
    bool projects_ = false;
    double pollAt_ = 0;
    bool receiving_ = false;
    std::unique_ptr<RenderAssets> assets_;
    std::optional<Scene> baseline_;
    std::unique_ptr<RenderAssets> originalAssets_;
    std::unique_ptr<Target> before_;
    std::filesystem::path demoFile_;
    InputTape tape_;
    std::optional<ImVec2> pressed_;
    Target target_;
    Panels panels_;
    Gizmo gizmo_;
    std::optional<Simulation> game_;
    std::optional<Playback> audio_;
    bool paused_ = false, closing_ = false, exit_ = false;

    void detectAgent() {
        agent_ = Dispatch::detect();
        const auto name = agent_.generic_u8string();
        panels_.codexPath.assign(name.begin(),name.end());
        panels_.annotation.connected = !agent_.empty();
        panels_.annotation.allowCodex = false;
    }
    void send(const std::filesystem::path& task) {
        if (agent_.empty() || codex_.busy()) throw std::runtime_error("Codex unavailable or busy");
        if (task.parent_path()!=inbox_.newTask().parent_path() || std::filesystem::is_symlink(task))
            throw std::runtime_error("Invalid task location");
        codex_.start(agent_,task);
        panels_.annotation.busy = true;
        const auto path = (task/"request.json").generic_u8string();
        panels_.runningTask.assign(path.begin(),path.end());
        panels_.dispatchError.clear();
        panels_.notify(ui::words("已提交给 Codex，处理完成后会显示对比","Codex is working. Review will appear here."));
    }
    void receive() {
        const auto outcome = codex_.poll();
        if (outcome.empty()) return;
        panels_.annotation.busy=false;
        panels_.runningTask.clear();
        panels_.tasks=inbox_.list();
        if (outcome!="ready") {
            panels_.dispatchError=outcome;
            panels_.notify(ui::words("处理失败，任务已保留。请在任务中重试","Request retained. Retry from Tasks."),true);
            panels_.log(outcome,true);
        } else panels_.notify(ui::words("已收到提案，请查看对比","Proposal ready for review"));
    }

    void loadAssets(const Scene& scene) {
        auto next = std::make_unique<RenderAssets>(scene,file_,RenderAssets::Usage::Editor);
        inbox_.trackAssets(scene);
        if (receiving_) originalAssets_ = std::move(assets_);
        assets_ = std::move(next);
    }
    void focusDiff() {
        const auto& world = session_.editorView();
        const Entity* focus = nullptr;
        if (session_.selection()) {
            focus = &world.entities[std::size_t(session_.selection()-session_.scene().entities.data())];
        } else {
            for (const auto& change : panels_.proposal.at("changes")) {
                if (!change.at("id").is_string()) continue;
                const auto it = std::find_if(world.entities.begin(),world.entities.end(),
                    [&](const auto& e){return change.at("id")==e.id;});
                if (it!=world.entities.end()) { focus = &*it; break; }
            }
        }
        panels_.compareAt(.5f);
        if (!focus) return;
        const auto pos = focus->position;
        const float x = focus->flat() ? pos[0] : GetWorldToScreenEx({pos[0],pos[1],pos[2]},
            viewCamera(world.camera),width,height).x;
        if (std::isfinite(x)) panels_.compareAt(std::clamp(x/width,.08f,.92f));
    }
    void poll() {
        if (game_ || closing_ || gizmo_.active() || panels_.reviewing() || panels_.annotation.active() ||
            panels_.blocked || ImGui::IsAnyItemActive() || ImGui::IsMouseDown(0) ||
            ImGui::GetTime() < pollAt_) return;
        pollAt_ = ImGui::GetTime()+.55;
        receiving_ = true;
        try {
            auto report = inbox_.poll(session_);
            receiving_ = false;
            if (report.empty()) return;
            panels_.proposal = std::move(report);
            panels_.tasks = inbox_.list();
            baseline_ = panels_.assetsOnly() ? session_.view() : session_.previousView();
            focusDiff();
            panels_.refresh();
            if (panels_.layout.professional) panels_.layout.focus(Layout::Properties);
            panels_.log(panels_.external() ? "External change on disk" : "Agent proposal ready for review");
        } catch (const std::exception& error) {
            receiving_ = false;
            resume(error.what());
        }
    }
    void feedback(const Action& a) {
        const auto destination = inbox_.newTask();
        const auto& s = session_;
        const auto& world = game_ ? game_->world() : s.editorView();
        nlohmann::json context = {{"mode",panels_.demo ? "demo" : game_ ? "play" : "edit"},
                                  {"tick",game_ ? game_->ticks() : 0},{"poses",spritePoses(world)}};
        if (game_) context["metrics"] = game_->metrics();
        if (panels_.demo) {
            auto name = demoFile_.filename().u8string();
            context["replay"] = std::string(name.begin(),name.end());
        }
        const auto report = exportFeedback(s.scene(),world,*assets_,file_,destination,
            {{"text",a.value},{"selected",s.selected()},{"polygon",a.changes.at("polygon")},
             {"unsaved",s.dirty()},{"context",context}});
        panels_.annotation.sent();
        auto proposal = quickEdit(report);
        if (!proposal.is_null()) {
            createDocument(destination/"proposal.json",proposal);
            panels_.notify(ui::words("本机已生成提案，即将显示对比","Local preview ready"));
        } else if (panels_.annotation.allowCodex && !agent_.empty()) send(destination);
        else panels_.notify(ui::words("已加入待办，尚未发送。可在任务中接入 Codex","Queued locally. Connect Codex under Tasks."));
        panels_.tasks=inbox_.list();
        panels_.log("Request saved: "+destination.filename().string());
        stop();
        pollAt_ = 0;
    }
    void decide(bool keep) {
        const bool external = panels_.external();
        if (!keep && !panels_.assetsOnly()) session_.undo();
        panels_.proposal.clear();
        baseline_.reset();
        originalAssets_.reset();
        const char* message = external ?
            (keep ? ui::words("已采用磁盘版","Using disk version") :
                    ui::words("已回到本地版本，保存后才写入磁盘","Using local version. Save to write it.")) :
            (keep ? ui::words("已保留提案，请保存","Kept in editor. Save to write it.") :
                    ui::words("已还原，未修改磁盘","Reverted. Disk unchanged."));
        panels_.log(message);
        panels_.notify(message);
        inbox_.decide(keep);
        panels_.tasks=inbox_.list();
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
        if (!originalAssets_) originalAssets_ = std::make_unique<RenderAssets>(*baseline_,file_,RenderAssets::Usage::Game);
        auto frame = std::make_unique<Target>();
        SetTextureFilter(frame->texture.texture,TEXTURE_FILTER_BILINEAR);
        {
            Pass pass(frame->texture);
            drawScene(*baseline_,*originalAssets_,viewCamera(baseline_->camera),width,height);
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
        panels_.annotation.cancel();
        stop();
        if (panels_.external() && panels_.proposal.value("hadLocal",false)) decide(false);
        if (session_.dirty()) closing_ = true;
        else exit_ = true;
    }
    void dispatch(const Action& a) {
        auto& s = session_;
        if (a.op == Op::None) return;
        if (a.op == Op::Quit) { projects_=false; next_.clear(); requestClose(); return; }
        if (a.op == Op::Projects) { projects_=true; next_.clear(); requestClose(); return; }
        if (a.op == Op::Open) {
            next_ = resolveAsset(std::filesystem::canonical(std::filesystem::absolute(file_).parent_path()),a.value);
            requestClose();
            return;
        }
        if (a.op == Op::Cancel) { projects_=false; next_.clear(); closing_ = false; return; }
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
        if (a.op == Op::SubmitNote) { feedback(a); return; }
        if (a.op == Op::Discover) { detectAgent(); return; }
        if (a.op == Op::Retry) { send(assetPath(a.value).parent_path()); return; }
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
        case Op::Keep: decide(true); break;
        case Op::Reject: decide(false); break;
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
        const ImVec2 pointer{pixel.x,pixel.y};
        const auto& io = ImGui::GetIO();
        auto& s = session_;
        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape,false);
        if (gizmo_.active()) {
            if (escape || !focus || ImGui::IsMouseClicked(1)) { gizmo_.cancel(); return; }
            gizmo_.update(s,pointer,io.KeyCtrl || panels_.snap);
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
                auto id = pick(s.editorView(),*assets_,viewCamera(s.editorView().camera),width,height,pixel);
                s.select(std::move(id));
                if (s.selection()) pressed_ = pointer;
            }
            if (pressed_ && ImGui::IsMouseDragging(0,3) && gizmo_.begin(s,*pressed_,true)) {
                pressed_.reset();
                gizmo_.update(s,pointer,false);
            }
            return;
        }
        if (panels_.reviewing()) {
            if (panels_.view.hovered && ImGui::IsMouseClicked(0))
                s.select(pick(s.editorView(),*assets_,viewCamera(s.editorView().camera),width,height,pixel));
            return;
        }
        if (panels_.view.hovered && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))) {
            const bool left = ImGui::IsMouseClicked(0);
            if (left && !io.KeyShift && panels_.handles && gizmo_.begin(s,pointer)) return;
            auto id = pick(s.editorView(),*assets_,viewCamera(s.editorView().camera),width,height,pixel);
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
    Workspace(const std::filesystem::path& file, const char* selection, std::string_view tool,
              const char* proposal, bool compare = false)
        : file_(file), session_(file), inbox_(file), panels_(file) {
        detectAgent();
        panels_.tasks=inbox_.list();
        session_.select(selection ? selection : "");
        demoFile_ = file;
        demoFile_.replace_extension(".replay.json");
        if (!proposal && std::filesystem::is_regular_file(demoFile_)) {
            try { panels_.demoLength = InputTape::load(session_.scene(),demoFile_).size(); }
            catch (const std::exception& e) { panels_.log(e.what(),true); }
        }
        if (proposal) {
            const auto document = readDocument(proposal);
            auto report = compare ? session_.compareSnapshot(parseScene(document)) : session_.rehearse(document);
            if (!report.empty() && !report.at("changes").empty()) {
                baseline_ = session_.previousView();
                panels_.proposal = std::move(report);
                focusDiff();
            }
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
    void showNote(const char* path) { panels_.annotation.draft(readDocument(path)); }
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
    bool projects() const { return projects_; }
    bool frame(bool hidden) {
        receive();
        if (!panels_.reviewing() && before_) {
            before_.reset();
            panels_.beforeImage = {};
        }
        if (!hidden) poll();
        if (!hidden && WindowShouldClose()) { next_.clear(); requestClose(); }
        if (!panels_.layout.professional && panels_.reviewing()) prepareOriginal();
        const auto action = panels_.draw(session_,target_.texture.texture,gizmo_,bool(game_),paused_,
                                         game_ ? game_->ticks() : 0,closing_);
        const auto pixel = panels_.view.pixel(ImGui::GetMousePos());
        if (game_ && panels_.annotation.active()) paused_ = true;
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
            if (game_ && (panels_.demo || panels_.annotation.active()))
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
    std::unique_ptr<Workspace> workspace;
    std::unique_ptr<ProjectHub> hub;
    const auto examples = assetPath(GetApplicationDirectory())/"Examples";
    auto last=file;
    if (file.empty()) hub=std::make_unique<ProjectHub>(examples);
    else workspace = std::make_unique<Workspace>(file,selection,tool,mode=="note" ? nullptr : proposal,mode=="before");
    if (mode=="note") workspace->showNote(proposal);
    if (hidden) {
        if (demoTick >= 0) workspace->showDemo(std::size_t(demoTick));
        if (workspace) workspace->layout().professional = mode == "pro" || (mode.empty() && selection != nullptr);
        Target canvas(canvasW,canvasH);
        // Allow dock nodes, scroll targets and lazy asset previews to settle.
        for (int i=0; i<5; ++i) {
            platform.begin(true);
            if (hub) hub->draw(); else workspace->frame(true);
            Pass pass(canvas.texture);
            ClearBackground(BLACK);
            platform.render();
        }
        saveTarget(canvas,screenshot);
        return file;
    }
    if (workspace) workspace->layout().load(Layout::preferences());
    if (!mode.empty()) workspace->layout().professional = mode == "pro";
    if (proposal && workspace->layout().professional) workspace->layout().focus(Layout::Properties);
    bool open = true;
    while (open) {
        platform.begin();
        std::filesystem::path chosen;
        if (hub) { open=!WindowShouldClose(); chosen=hub->draw(); }
        else open = workspace->frame(false);
        BeginDrawing();
        ClearBackground(BLACK);
        platform.render();
        EndDrawing();
        if (hub) {
            if (!chosen.empty()) {
                try {
                    workspace=std::make_unique<Workspace>(chosen,nullptr,"move",nullptr);
                    workspace->layout().load(Layout::preferences());
                    hub.reset();
                } catch (const std::exception& e) { hub->error(e.what()); }
            }
            continue;
        }
        if (!open && workspace->projects()) {
            last=workspace->file();
            workspace->layout().store(Layout::preferences());
            workspace.reset();
            hub=std::make_unique<ProjectHub>(examples);
            open=true;
            continue;
        }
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
    if (!workspace) return last;
    workspace->layout().store(Layout::preferences());
    return workspace->file();
}
}
