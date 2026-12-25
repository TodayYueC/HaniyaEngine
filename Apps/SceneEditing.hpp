#pragma once
// Editing in the preview: what is under the mouse, the handles on it, and the requests that they become.
// People and commands use the same requests, so they leave the same files.
#include "FlyCamera.hpp"
#include "Gizmo.hpp"
#include "TextPanel.hpp"
#include "V2Play.hpp"
#include <haniya/operations/SceneEditor.hpp>
#include <nlohmann/json.hpp>

namespace haniya {
class SceneEditing {
public:
    using Json = nlohmann::json;
    SceneEditing(V2Play& play, std::filesystem::path project, std::string scene) : play_(play), project_(std::move(project)), scene_(std::move(scene)) {}

    std::function<void(Json)> tell;                 // What was changed, as the request that does it.
    std::function<void(const std::string&)> wrong;  // Why something was not done; empty when all is well again.

    // For the session that is about to be opened, and once it is open. What was not saved is kept.
    runtime::HostCallbacks prepare(runtime::HostCallbacks);
    render::Status attach();
    // Whether somebody else changed the scene; then `follow` takes it over, below the changes made here.
    bool changedOutside() const { return editor_ && editor_->changedOutside(); }
    bool others(const std::vector<std::filesystem::path>& changed) const;  // Whether files of other scenes are among them.
    render::Status follow();
    bool ready() const { return editor_ != nullptr; }
    bool unsaved() const { return editor_ && editor_->dirty(); }

    bool on() const { return on_; }
    void enter(const render::Frame& frame);
    void leave();
    void finishDrag();  // What was dragged so far counts.
    bool take(const platform::Event& event);  // True for events that belong to editing.
    void update(float seconds);
    void aim(render::Frame& frame) const;

    // One request as `haniya edit` takes it, or {"op": "save"}. Throws base::Error.
    Json run(const Json& request);
    Json state() const;  // Selection, handles and mouse, for programs that work in the window.

    std::vector<script::DebugLine> lines() const;
    std::vector<TextPanels::Line> facts() const;

private:
    struct Selected {
        std::string object, member;
        std::string source;
        world::Transform placed;     // Where the scene has it; the game may have moved it since.
        render::Bounds box;          // In its own space.
        bool boxed = false, moves = true, flat = false;
    };
    struct Moving {
        Drag drag;
        world::Transform start;      // Of the entity.
        base::Affine parent;
        world::Transform now;
        float x = 0, y = 0;          // Where it began.
        bool changed = false;
    };
    struct Press {
        float x, y;
        bool again;                  // On what was selected already.
        std::vector<std::string> deeper;
        std::string object;
        std::optional<base::Vec3> place;
    };

    EditView view() const;
    base::Affine placeOf(world::EntityHandle) const;  // In the world.
    Gizmo gizmo() const;
    std::optional<world::EntityHandle> entity() const;
    void select(const std::string& object, const std::string& member);
    void clear();
    void refresh();                  // After anything changed the scene.
    void press(float x, float y);
    void touch(float x, float y);    // Selects what is there.
    void release(float x, float y);
    void drag(float x, float y);
    void cancelDrag();
    bool key(const platform::KeyEvent&);
    void ask(const Json& request);   // As run, with the error on the screen.
    void look(bool on);
    void focus();
    Json commit(const Moving&) const;

    V2Play& play_;
    std::filesystem::path project_;
    std::string scene_;
    std::unique_ptr<operations::SceneEditor> editor_;
    std::string closed_;             // Why there is no editor.
    bool on_ = false, looking_ = false, ctrl_ = false, shift_ = false;
    FlyCamera fly_;
    render::Lens lens_;
    base::Vec3 pan_;
    bool panning_ = false;
    float mouseX_ = 0, mouseY_ = 0;
    Tool tool_ = Tool::Move;
    std::optional<Selected> selected_;
    std::optional<Moving> moving_;
    std::optional<Press> press_;
};
}  // namespace haniya
