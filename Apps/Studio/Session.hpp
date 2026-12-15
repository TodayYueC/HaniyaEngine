#pragma once
#include "Engine/Scene.hpp"
#include <deque>
#include <functional>

namespace haniya::studio {
struct Row { std::size_t index, depth; };

class Session {
public:
    explicit Session(std::filesystem::path file);
    const std::filesystem::path& file() const { return file_; }
    const Scene& scene() const { return current_.scene; }
    const Scene& view() const { return view_; }
    const Scene& editorView() const;
    void resetEditorView() { fixedView_.reset(); }
    const std::vector<Row>& rows() const { return rows_; }
    const std::string& selected() const { return current_.selected; }
    const Entity* selection() const;
    bool dirty() const { return current_.serial != saved_; }
    std::uint64_t serial() const { return current_.serial; }
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // Prepare new resource bindings before committing or restoring a snapshot.
    // A failed load leaves the active scene and both history stacks untouched.
    std::function<void(const Scene&)> prepareAssets;
    void select(std::string id);
    void change(const nlohmann::json& changes);
    void camera(const CameraRig& rig);
    void add(std::string kind);
    void duplicate();
    void remove();
    void reparent(const std::string& parent);
    void undo();
    void redo();
    // Run an external edit proposal in a private history, then expose the
    // resulting changes as one undoable edit. Never writes the scene file.
    nlohmann::json rehearse(const nlohmann::json& request, const Scene* base = nullptr);
    // Stage a disk revision without writing it. Undo restores the local snapshot.
    nlohmann::json receiveDisk(Scene incoming);
    nlohmann::json compareSnapshot(Scene original);
    bool isDiskSnapshot(const Scene& scene) const;
    Scene previousView() const;
    void save();
private:
    struct Snapshot {
        Scene scene;
        std::string selected;
        std::uint64_t serial = 0;
    };
    using History = std::deque<Snapshot>;
    void commit(const nlohmann::json& op, std::string selection);
    void restore(History& from, History& to);
    void rebuild();
    void prepare(const Scene& next) const;
    std::string uniqueId(const std::string& base) const;
    std::filesystem::path file_;
    std::shared_ptr<const std::string> diskContent_;
    Snapshot current_;
    Scene view_;
    CameraRig lastRig_;
    mutable std::optional<Scene> fixedView_;
    std::optional<std::size_t> selectedIndex_;
    std::vector<Row> rows_;
    History undo_, redo_;
    std::uint64_t diskRevision_, serial_ = 0, saved_ = 0;
};
}
