#include "Window.hpp"
#include <algorithm>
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
    const auto camera = defaultCamera();
    History undo, redo;
    std::optional<Simulation> play;
    std::string selected, status = "Ready";
    auto change = [&](const nlohmann::json& changes) {
        const nlohmann::json op = {{"op","set"}, {"id",selected}, {"changes",changes}};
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
    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_SPACE)) {
            if (play) play.reset();
            else {
                try { play.emplace(current); }
                catch (const std::invalid_argument& error) { status = error.what(); }
            }
        }
        if (play) {
            if (IsKeyPressed(KEY_R)) play.emplace(current);
            play->advance(GetFrameTime(), keyboard());
        } else try {
            const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
            const bool click = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
            const bool attach = click && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
            if (!selected.empty() && (attach || IsKeyPressed(KEY_U))) {
                auto parent = attach ? pick(view, camera, width, height, GetMousePosition()) : std::string{};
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
                selected = pick(view, camera, width, height, GetMousePosition());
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
            drawGame(*play, camera);
            if (!play->objectives().active())
                DrawText("PLAY    WASD move    Space stop", 14, 14, 16, RAYWHITE);
        } else {
            drawScene(view, camera, width, height, selected);
            overlay(current, selected, status);
        }
        EndDrawing();
    }
}
}
