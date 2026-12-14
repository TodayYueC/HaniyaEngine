#include "Window.hpp"
#include "Audio/Playback.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace haniya {
namespace {
using History = std::deque<Scene>;

void restore(Scene& current, History& from, History& to) {
    if (from.empty()) return;
    to.push_back(std::move(current));
    current = std::move(from.back());
    from.pop_back();
}

void overlay(const Scene& scene, const std::string& selection, const std::string& status) {
    const Color panel{14, 21, 37, 235};
    const Color mint{113, 237, 202, 255};
    DrawRectangle(0, 0, width, 40, panel);
    DrawText("HANIYA   /   SCENE", 14, 12, 16, mint);
    DrawText("Shift-click parent   U detach   P up   Arrows/Pg move   Ctrl Z/Y undo/redo   Ctrl S save   Space play",
             193, 14, 13, RAYWHITE);
    DrawRectangle(0, height-34, width, 34, panel);
    DrawText(status.c_str(), 14, height-24, 14, mint);
    for (const auto& e : scene.entities) {
        if (e.id != selection) continue;
        DrawText(TextFormat("%s / %s    Local %.2f  %.2f  %.2f",
                            e.parent.empty() ? "Root" : e.parent.c_str(), e.id.c_str(),
                            e.position[0], e.position[1], e.position[2]), 420, height-24, 14, RAYWHITE);
    }
}
}

void edit(const std::filesystem::path& file) {
    Scene current = load(file);
    Scene view = worldSpace(current);
    auto diskRevision = current.revision;
    Window window("Haniya Studio");
    RenderAssets assets(current, file, RenderAssets::Usage::Editor);
    History undo, redo;
    std::optional<Simulation> play;
    std::optional<Playback> audio;
    std::string selected, status = "Ready";
    auto transact = [&](const nlohmann::json& op) {
        auto next = haniya::apply(current, {{"revision",current.revision},
                                           {"ops",nlohmann::json::array({op})}});
        auto nextView = worldSpace(next);
        undo.push_back(std::move(current));
        if (undo.size() > 64) undo.pop_front();
        redo.clear();
        current = std::move(next);
        view = std::move(nextView);
        status = "Unsaved";
    };
    auto change = [&](const nlohmann::json& changes) {
        transact({{"op","set"}, {"id",selected}, {"changes",changes}});
    };
    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_SPACE)) {
            if (play) {
                audio.reset();
                play.reset();
            }
            else {
                try {
                    loadScript(current,file);
                    play.emplace(current);
                    audio.emplace(current,file);
                } catch (const std::exception& error) {
                    play.reset();
                    status = error.what();
                }
            }
        }
        if (play) {
            try {
                if (IsKeyPressed(KEY_R)) {
                    audio->reset();
                    play.emplace(current);
                }
                play->advance(GetFrameTime(), keyboard());
                audio->update(*play);
            } catch (const std::exception& error) {
                audio.reset();
                play.reset();
                status = error.what();
            }
        } else try {
            const auto camera = viewCamera(view.camera);
            const float wheel = GetMouseWheelMove();
            auto pressed = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
            const int orbit = pressed(KEY_E) - pressed(KEY_Q);
            const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
            const bool click = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
            const bool attach = click && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
            if (orbit || wheel || IsKeyPressed(KEY_O) || IsKeyPressed(KEY_HOME) || IsKeyPressed(KEY_F)) {
                auto rig = current.camera;
                if (IsKeyPressed(KEY_HOME)) {
                    rig = {};
                } else if (IsKeyPressed(KEY_F)) {
                    if (selected.empty()) throw std::invalid_argument("Select a 3D object first");
                    for (int a = 0; a < 3; ++a) rig.position[a] -= rig.target[a];
                    rig.target = {};
                    rig.follow = selected;
                } else {
                    if (IsKeyPressed(KEY_O)) rig.orthographic = !rig.orthographic;
                    const float zoom = std::pow(.88f, wheel);
                    if (rig.orthographic) rig.span = std::clamp(rig.span * zoom, .01f, 1000.f);
                    const float scale = rig.orthographic ? 1.f : zoom;
                    const float angle = orbit * .15f;
                    const float x = rig.position[0] - rig.target[0];
                    const float z = rig.position[2] - rig.target[2];
                    rig.position[0] = rig.target[0] + scale*(x*std::cos(angle) + z*std::sin(angle));
                    rig.position[1] = rig.target[1] + scale*(rig.position[1] - rig.target[1]);
                    rig.position[2] = rig.target[2] + scale*(z*std::cos(angle) - x*std::sin(angle));
                }
                transact({{"op","camera"}, {"changes",cameraJson(rig)}});
                status = rig.orthographic ? "Orthographic / unsaved" : "Perspective / unsaved";
            } else if (!selected.empty() && (attach || IsKeyPressed(KEY_U))) {
                auto parent = attach ? pick(view, assets, camera, width, height, GetMousePosition()) : std::string{};
                if (attach && parent.empty()) throw std::invalid_argument("Pick a parent or press U to detach");
                Vec3 local{}, origin{};
                for (const auto& e : view.entities) {
                    if (e.id == selected) local = e.position;
                    if (e.id == parent) origin = e.position;
                }
                for (int a = 0; a < 3; ++a) local[a] -= origin[a];
                change({{"parent", parent.empty() ? nlohmann::json(nullptr) : nlohmann::json(parent)},
                        {"position",local}});
            } else if (click) {
                selected = pick(view, assets, camera, width, height, GetMousePosition());
            } else if (IsKeyPressed(KEY_P)) {
                for (const auto& e : current.entities)
                    if (e.id == selected && !e.parent.empty()) { selected = e.parent; break; }
            } else if (ctrl && IsKeyPressed(KEY_S)) {
                Scene next = current;
                next.revision = diskRevision + 1;
                save(file, next, diskRevision);
                current = std::move(next);
                diskRevision = current.revision;
                status = "Saved revision " + std::to_string(diskRevision);
            } else if (ctrl && IsKeyPressed(KEY_Z) && !undo.empty()) {
                restore(current, undo, redo);
                view = worldSpace(current);
                status = "Undo / unsaved";
            } else if (ctrl && IsKeyPressed(KEY_Y) && !redo.empty()) {
                restore(current, redo, undo);
                view = worldSpace(current);
                status = "Redo / unsaved";
            } else if (!selected.empty()) {
                auto key = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
                int x = key(KEY_RIGHT) - key(KEY_LEFT);
                int y = key(KEY_UP) - key(KEY_DOWN);
                int z = key(KEY_PAGE_UP) - key(KEY_PAGE_DOWN);
                if (x || y || z) {
                    for (const auto& e : current.entities) {
                        if (e.id != selected) continue;
                        auto pos = e.position;
                        const bool flat = e.kind == "rect" || e.kind == "disc";
                        pos[0] += x * (flat ? 4.f : .1f);
                        pos[1] += y * (flat ? -4.f : .1f);
                        pos[2] += z * .1f;
                        change({{"position",pos}});
                        break;
                    }
                }
            }
        } catch (const std::exception& error) {
            status = error.what();
        }
        BeginDrawing();
        if (play) {
            drawGame(*play, assets);
            if (!play->objectives().active())
                DrawText("PLAY    WASD move    Space stop", 14, 14, 16, RAYWHITE);
        } else {
            drawScene(view, assets, viewCamera(view.camera), width, height, selected);
            overlay(current, selected, status);
        }
        EndDrawing();
    }
}
}
