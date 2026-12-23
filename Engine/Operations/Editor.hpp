#pragma once
#include "Document.hpp"
#include <set>

namespace haniya::operations {
struct SceneEditor::Impl {
    // Changes the document, asking the session that shows the state before it.
    using Operation = std::function<void(runtime::Session&, State&)>;
    struct Step {
        std::shared_ptr<const State> state;  // Before it, or after it for redo.
        Operation operation;
    };
    struct Loaded {
        State state;
        std::map<std::string, std::string> disk;
        bool fresh = false;
    };

    std::filesystem::path root;
    std::string assetsDir;
    std::shared_ptr<const State> now, saved;
    std::shared_ptr<const State> shown;          // While the session is changing over to it.
    std::map<std::string, std::string> disk;     // The files as they were read or written last.
    bool partly = false;                         // The session shows an operation that is not done.
    bool fresh = false;                          // The scene has no file yet.
    std::vector<Step> undo, redo;
    std::size_t savedAt = 0;                     // How many steps the files on disk have.
    std::set<std::string> written;               // Models this editor put on the disk.

    Loaded load() const;
    void show(runtime::Session&, std::shared_ptr<const State>);
    void present(runtime::Session&, const std::shared_ptr<const State>&);
    void apply(runtime::Session&, Operation);
    void refresh(runtime::Session&, const State&);  // Inside an operation: shows what it did so far.
};
using Operation = std::function<void(runtime::Session&, SceneEditor::State&)>;

template<class F> Status guarded(F&& f) {
    try {
        f();
        return {};
    } catch (const Error& error) {
        return error;
    } catch (const std::exception& error) {
        return Error{ErrorCode::Corrupt, {}, error.what()};
    }
}
}
