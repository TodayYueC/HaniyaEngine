#pragma once
#include "Engine/Scene.hpp"
#include <deque>

namespace haniya::studio {
struct Row { std::size_t index, depth; };

class Session {
public:
    explicit Session(std::filesystem::path file);
    const Scene& scene() const { return current_.scene; }
    const Scene& view() const { return view_; }
    const std::vector<Row>& rows() const { return rows_; }
    const std::string& selected() const { return current_.selected; }
    const Entity* selection() const;
    bool dirty() const { return current_.serial != saved_; }
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void select(std::string id);
    void change(const nlohmann::json& changes);
    void camera(const CameraRig& rig);
    void add(std::string kind);
    void duplicate();
    void remove();
    void reparent(const std::string& parent);
    void undo();
    void redo();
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
    std::string uniqueId(const std::string& base) const;
    std::filesystem::path file_;
    Snapshot current_;
    Scene view_;
    std::vector<Row> rows_;
    History undo_, redo_;
    std::uint64_t diskRevision_, serial_ = 0, saved_ = 0;
};
}
