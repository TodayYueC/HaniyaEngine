#pragma once
// Changes to the scene of a project, as people make them in a window and AI makes them by command: the
// same operation writes the same file. Code and models are never written; what differs from them is kept
// beside them, so it stays when they are made anew.
#include <haniya/runtime/Session.hpp>
#include <memory>

namespace haniya::operations {
using base::Error;
using base::ErrorCode;
using runtime::Status;
template<class T> using Result = base::Result<T>;

// An object by id or name, or the map of a module by its key; with a member, that part of what it shows.
struct Target {
    std::string object, member{};
};
struct Change {
    Target target;
    std::string field;     // As in runtime::MemberEdit.
    schema::Value value;
};

class SceneEditor {
public:
    // The project as it is on disk. A project without scenes gets its first one with the first change.
    // Edits the scene the game starts with, or another one by its name; the session has to start with the same.
    static Result<std::unique_ptr<SceneEditor>> open(const std::filesystem::path& project, const std::string& scene = {});
    ~SceneEditor();

    // For the session the editor works on: files that are not saved yet are read from the editor.
    runtime::HostCallbacks withFiles(runtime::HostCallbacks) const;

    // Brings a session that was opened anew to where the editor is, with what is not saved yet.
    [[nodiscard]] Status attach(runtime::Session&);

    // Every operation changes the session at once and can be undone; after an error nothing changed.
    [[nodiscard]] Status set(runtime::Session&, std::vector<Change>);
    [[nodiscard]] Status erase(runtime::Session&, const std::vector<Target>&);
    // An object of its own that shows the same. Without a place it stands where the original is. Returns its id.
    [[nodiscard]] Result<std::string> copy(runtime::Session&, const Target&, std::string name = {}, std::optional<world::Transform> place = {});
    // Writes it to a .glb of the project, which the scene shows from then on; the code has no say in it any
    // more. Returns the file and what the file cannot tell other programs.
    struct Detached {
        std::string object, file;
        std::vector<content::Loss> losses;
    };
    [[nodiscard]] Result<Detached> detach(runtime::Session&, const Target&, std::string file = {});
    // Takes changes back: all of the target and of what is below it, or one field. Attaches what was detached.
    [[nodiscard]] Status revert(runtime::Session&, const Target&, const std::string& field = {});
    // Settles a difference to what the code says now: the change by hand is meant. Pinned, it never asks again.
    [[nodiscard]] Status keep(runtime::Session&, const Target&, const std::string& field, bool pin = false);
    // A new object that shows content of a module (by key), another scene (by name), a file of the project (by path) or nothing yet.
    struct Added {
        std::string shows, name;
        world::Transform place{};
        std::string parent{};      // An object of the scene file.
        std::string components{};  // More components of the file, as JSON: {"engine.Light": {"kind": "point"}}
    };
    [[nodiscard]] Result<std::string> add(runtime::Session&, const Added&);
    // An empty scene file, Scenes/<name>.json, for ctx.scenes.open, for objects to show, and to be edited itself.
    [[nodiscard]] Status addScene(runtime::Session&, const std::string& name);
    [[nodiscard]] Status rename(runtime::Session&, const Target&, const std::string& name);

    bool canUndo() const noexcept;
    bool canRedo() const noexcept;
    [[nodiscard]] Status undo(runtime::Session&);
    [[nodiscard]] Status redo(runtime::Session&);

    bool dirty() const noexcept;
    // All files or none. Fails without writing when somebody else changed the scene or the project since
    // they were read; `rebase` or `reload` go on from there.
    [[nodiscard]] Status save();
    // Whether the files on disk are still those the editor started from or wrote.
    bool changedOutside() const;
    // Starts over from the files on disk and shows them. Changes that are not saved are gone.
    [[nodiscard]] Status reload(runtime::Session&);
    // Starts over from the files on disk and makes the changes that are not saved once more. When one of them
    // is not possible any more, everything stays as it was and the error names it.
    [[nodiscard]] Status rebase(runtime::Session&);

    // One operation as JSON, and its answer as JSON; see Docs/Contracts/Editing.md.
    [[nodiscard]] Result<std::string> run(runtime::Session&, std::string_view request);

    struct State;

private:
    SceneEditor();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Something of a scene as a .glb anywhere, without changing the scene. Returns what the file cannot tell other programs.
[[nodiscard]] Result<std::vector<content::Loss>> exportGlb(runtime::Session&, const Target&, const std::filesystem::path& file);
}
