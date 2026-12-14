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
    DrawText("Click select    Arrows X/Y    PgUp/Dn Z    Ctrl Z/Y undo/redo    Ctrl S save    Space play",
             202, 14, 14, RAYWHITE);
    DrawRectangle(0, height-34, width, 34, panel);
    DrawText(status.c_str(), 14, height-24, 14, mint);
    for (const auto& e : scene.entities) {
        if (e.id != selection) continue;
        DrawText(TextFormat("%s  /  %s     X %.2f    Y %.2f    Z %.2f", e.id.c_str(), e.kind.c_str(),
                            e.position[0], e.position[1], e.position[2]), 450, height-24, 14, RAYWHITE);
    }
}
}

void edit(const std::filesystem::path& file) {
    Scene current = load(file);
    auto diskRevision = current.revision;
    Window window("Haniya Studio");
    const auto camera = defaultCamera();
    History undo, redo;
    std::optional<Simulation> play;
    std::string selected, status = "Ready";
    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_SPACE)) {
            if (play) play.reset();
            else {
                try { play.emplace(current); }
                catch (const std::invalid_argument& error) { status = error.what(); }
            }
        }
        if (play) {
            play->advance(GetFrameTime(), keyboard());
        } else try {
            const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
            if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON))
                selected = pick(current, camera, width, height, GetMousePosition());
            if (ctrl && IsKeyPressed(KEY_S)) {
                Scene next = current;
                next.revision = diskRevision + 1;
                save(file, next, diskRevision);
                current = std::move(next);
                diskRevision = current.revision;
                status = "Saved revision " + std::to_string(diskRevision);
            } else if (ctrl && IsKeyPressed(KEY_Z) && !undo.empty()) {
                restore(current, undo, redo);
                status = "Undo / unsaved";
            } else if (ctrl && IsKeyPressed(KEY_Y) && !redo.empty()) {
                restore(current, redo, undo);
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
                        const nlohmann::json move = {{"op","set"}, {"id",selected},
                                                    {"changes", {{"position",pos}}}};
                        auto next = haniya::apply(current, {{"revision", current.revision},
                            {"ops", nlohmann::json::array({move})}});
                        undo.push_back(std::move(current));
                        if (undo.size() > 64) undo.pop_front();
                        redo.clear();
                        current = std::move(next);
                        status = "Unsaved";
                        break;
                    }
                }
            }
        } catch (const std::exception& error) {
            status = error.what();
        }
        BeginDrawing();
        if (play) {
            drawScene(play->world(), camera, width, height);
            DrawText("PLAY    WASD move    Space stop", 14, 14, 16, RAYWHITE);
        } else {
            drawScene(current, camera, width, height, selected);
            overlay(current, selected, status);
        }
        EndDrawing();
    }
}
}
