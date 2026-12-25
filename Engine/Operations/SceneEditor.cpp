// The documents of a scene, what was done to them, and how they get to the disk.
#include "Editor.hpp"
#include <haniya/authoring/Journal.hpp>
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <algorithm>
#include <fstream>
#include <chrono>
#include <set>
#include <thread>
#include <utility>

namespace haniya::operations {
namespace fs = std::filesystem;
namespace {
std::string readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) fail(ErrorCode::MissingInput, base::pathText(file), "cannot be read");
    return {std::istreambuf_iterator<char>(in), {}};
}
Json parse(const std::string& text, const std::string& name) {
    try {
        return Json::parse(text);
    } catch (const Json::exception& e) {
        fail(ErrorCode::Corrupt, name, std::string("invalid JSON: ") + e.what());
    }
}
fs::path pathOf(const fs::path& root, const std::string& name) { return root / fs::path(std::u8string(name.begin(), name.end())); }

void writeNew(const fs::path& file, const void* data, std::size_t size) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    auto temp = file;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        out.write(static_cast<const char*>(data), std::streamsize(size));
        out.close();
        if (!out) {
            fs::remove(temp, ec);
            fail(ErrorCode::InvalidValue, base::pathText(file), "cannot be written");
        }
    }
    fs::rename(temp, file, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        fail(ErrorCode::InvalidValue, base::pathText(file), "cannot be written; another program may hold it open");
    }
}

// Another program may be writing just now; that takes moments.
std::unique_ptr<authoring::DocumentLock> lockOf(const fs::path& root) {
    for (int tries = 0;; ++tries) {
        try {
            auto lock = std::make_unique<authoring::DocumentLock>(root);
            lock->recover();  // Of a save that was cut off.
            return lock;
        } catch (const std::exception& e) {
            if (tries == 40) fail(ErrorCode::Conflict, base::pathText(root), std::string("cannot be changed now, another program may be writing to it: ") + e.what());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

runtime::Scene sceneOf(const SceneEditor::State& state) { return take(runtime::parseScene(pretty(state.scene), state.scenePath)); }
std::vector<runtime::SceneEntry> scenesOf(const SceneEditor::State& state, bool without) {
    std::vector<runtime::SceneEntry> out;
    for (const auto& s : state.project.at("scenes")) {
        const auto path = s.at("path").get<std::string>();
        if (without && path == state.scenePath) continue;
        out.push_back({*base::SceneId::decode(s.at("id").get<std::string>()), path, s.value("name", base::pathText(base::pathOf(path).stem()))});
    }
    return out;
}
std::vector<runtime::AssetEntry> assetsOf(const SceneEditor::State& state) {
    std::vector<runtime::AssetEntry> out;
    if (state.project.contains("assets"))
        for (const auto& a : state.project.at("assets")) out.push_back({*base::AssetId::decode(a.at("id").get<std::string>()), a.value("path", ""), a.value("content", ""), a.value("member", "")});
    return out;
}
}  // namespace

SceneEditor::SceneEditor() : impl_(std::make_unique<Impl>()) {}
SceneEditor::~SceneEditor() = default;

SceneEditor::Impl::Loaded SceneEditor::Impl::load() const {
    Loaded out;
    out.disk["project.haniya"] = readText(root / "project.haniya");
    out.state.project = parse(out.disk["project.haniya"], "project.haniya");
    auto& project = out.state.project;
    if (!project.contains("scenes") || project["scenes"].empty()) {
        // The first scene; it is on the disk only once something is saved.
        const auto id = base::sha256("haniya first scene of " + project.at("id").get<std::string>()).substr(0, 32);
        out.state.scenePath = "Scenes/" + id + ".json";
        project["scenes"] = Json::array({{{"id", id}, {"path", out.state.scenePath}}});
        project["startScene"] = id;
        out.state.scene = {{"version", 2}, {"sceneId", id}, {"revision", 0}, {"objects", Json::array()}};
        out.fresh = true;
        return out;
    }
    const auto start = scene.empty() ? project.value("startScene", project["scenes"][0].at("id").get<std::string>()) : scene;
    for (const auto& s : project["scenes"]) if (s.at("id") == start) out.state.scenePath = s.at("path").get<std::string>();
    if (out.state.scenePath.empty()) fail(ErrorCode::MissingInput, "project.haniya", "the scene that was edited is not in it any more");
    out.disk[out.state.scenePath] = readText(pathOf(root, out.state.scenePath));
    out.state.scene = parse(out.disk[out.state.scenePath], out.state.scenePath);
    return out;
}

Result<std::unique_ptr<SceneEditor>> SceneEditor::open(const fs::path& project, const std::string& scene) try {
    auto manifest = take(runtime::loadProject(project));
    if (!scene.empty()) take(runtime::startWith(manifest, scene));
    if (manifest.built) fail(ErrorCode::Unsupported, base::pathText(project), "is a release; change the project and build it again");
    if (manifest.manifestPath.filename() != "project.haniya") fail(ErrorCode::Unsupported, base::pathText(manifest.manifestPath), "only a project.haniya can be changed");
    auto out = std::unique_ptr<SceneEditor>(new SceneEditor);
    auto& impl = *out->impl_;
    impl.root = fs::canonical(manifest.root);
    impl.assetsDir = manifest.assetsDir;
    if (!scene.empty()) impl.scene = manifest.startScene->text();
    impl.manifest = std::move(manifest);
    const auto lock = lockOf(impl.root);
    auto loaded = impl.load();
    impl.now = std::make_shared<const State>(std::move(loaded.state));
    impl.saved = impl.now;
    impl.files->from(impl.now);
    impl.disk = std::move(loaded.disk);
    impl.fresh = loaded.fresh;
    return out;
} catch (const Error& error) {
    return error;
} catch (const std::exception& error) {
    return Error{ErrorCode::Corrupt, base::pathText(project), error.what()};
}

runtime::HostCallbacks SceneEditor::withFiles(runtime::HostCallbacks callbacks) const {
    auto next = callbacks.readFile ? callbacks.readFile : content::FileReader([manifest = *impl_->manifest](std::string_view path) { return runtime::readProjectFile(manifest, path, {}); });
    callbacks.readFile = [files = impl_->files, next = std::move(next)](std::string_view path) -> Result<Bytes> {
        const auto state = files->state();
        const auto it = state->files.find(std::string(path));
        return it == state->files.end() ? next(path) : Result<Bytes>{*it->second};
    };
    return callbacks;
}

Status SceneEditor::attach(runtime::Session& session) {
    return guarded([&] {
        if (dirty()) impl_->present(session, impl_->now);
    });
}

void SceneEditor::Impl::show(runtime::Session& session, std::shared_ptr<const State> next) {
    present(session, next);
    now = std::move(next);
}
void SceneEditor::Impl::refresh(runtime::Session& session, const State& state) {
    partly = true;
    present(session, std::make_shared<const State>(state));
}

void SceneEditor::Impl::present(runtime::Session& session, const std::shared_ptr<const State>& next) {
    files->from(next);
    // A scene that holds nothing yet is no scene for the session, as it is none for the game.
    const bool empty = fresh && next->scene.at("objects").empty();
    const auto error = session.changeScene(empty ? std::nullopt : std::optional{sceneOf(*next)}, scenesOf(*next, empty), assetsOf(*next));
    if (!error) return;
    files->from(now);
    throw *error;
}

void SceneEditor::Impl::apply(runtime::Session& session, Operation operation) {
    auto next = std::make_shared<State>(*now);
    auto before = now;
    try {
        operation(session, *next);
        const bool same = next->scene == now->scene && next->project == now->project;
        if (same && !std::exchange(partly, false)) return;
        show(session, std::move(next));
        partly = false;
        if (same) return;
    } catch (...) {
        if (std::exchange(partly, false)) show(session, now);
        throw;
    }
    undo.push_back({std::move(before), std::move(operation)});
    redo.clear();
}

bool SceneEditor::canUndo() const noexcept { return !impl_->undo.empty(); }
bool SceneEditor::canRedo() const noexcept { return !impl_->redo.empty(); }
bool SceneEditor::dirty() const noexcept { return impl_->now != impl_->saved && (impl_->now->scene != impl_->saved->scene || impl_->now->project != impl_->saved->project); }

Status SceneEditor::undo(runtime::Session& session) {
    return guarded([&] {
        if (impl_->undo.empty()) return;
        auto after = impl_->now;
        impl_->show(session, impl_->undo.back().state);
        impl_->redo.push_back({std::move(after), std::move(impl_->undo.back().operation)});
        impl_->undo.pop_back();
    });
}
Status SceneEditor::redo(runtime::Session& session) {
    return guarded([&] {
        if (impl_->redo.empty()) return;
        auto before = impl_->now;
        impl_->show(session, impl_->redo.back().state);
        impl_->undo.push_back({std::move(before), std::move(impl_->redo.back().operation)});
        impl_->redo.pop_back();
    });
}

bool SceneEditor::changedOutside() const {
    std::error_code ec;
    for (const auto& [name, text] : impl_->disk) {
        std::ifstream in(pathOf(impl_->root, name), std::ios::binary);
        if (!in || std::string(std::istreambuf_iterator<char>(in), {}) != text) return true;
    }
    return false;
}

Status SceneEditor::save() {
    return guarded([&] {
        if (!dirty()) return;
        auto& impl = *impl_;
        const auto lock = lockOf(impl.root);
        if (changedOutside()) fail(ErrorCode::Conflict, impl.now->scenePath, "the scene or project.haniya was changed by somebody else since it was opened");
        auto next = std::make_shared<State>(*impl.now);
        // Models first: until the scene names them nobody looks at them.
        std::vector<fs::path> made;
        for (const auto& [name, bytes] : next->files) {
            const auto file = pathOf(impl.root, name);
            if (impl.written.contains(name) && fs::exists(file)) continue;
            if (fs::exists(file)) fail(ErrorCode::Conflict, name, "a file with this name is there now");
            writeNew(file, bytes->data(), bytes->size());
            made.push_back(file);
        }
        auto expected = impl.disk;
        const auto scene = pathOf(impl.root, next->scenePath);
        if (!expected.contains(next->scenePath)) {
            const auto text = pretty({{"version", 2}, {"sceneId", next->scene.at("sceneId")}, {"revision", 0}, {"objects", Json::array()}});
            if (fs::exists(scene)) fail(ErrorCode::Conflict, next->scenePath, "a file with this name is there already");
            writeNew(scene, text.data(), text.size());
            expected[next->scenePath] = text;
        }
        next->scene["revision"] = Json::parse(expected.at(next->scenePath)).at("revision").get<std::uint64_t>() + 1;
        authoring::Documents replacement{{"project.haniya", next->project == impl.saved->project && !impl.fresh ? expected.at("project.haniya") : pretty(next->project)}, {next->scenePath, pretty(next->scene)}};
        try {
            lock->publish(expected, replacement);
        } catch (const std::exception& e) {
            std::error_code ec;
            if (!lock->pending()) {
                for (const auto& file : made) fs::remove(file, ec);
                if (!impl.disk.contains(next->scenePath)) fs::remove(scene, ec);
            }
            fail(ErrorCode::Conflict, next->scenePath, std::string("was not saved: ") + e.what());
        }
        for (const auto& [name, bytes] : next->files) impl.written.insert(name);
        for (auto it = impl.written.begin(); it != impl.written.end();) {
            if (next->files.contains(*it)) {
                ++it;
                continue;
            }
            std::error_code ec;
            fs::remove(pathOf(impl.root, *it), ec);  // Detached and undone.
            it = impl.written.erase(it);
        }
        impl.disk = std::move(replacement);
        impl.fresh = false;
        impl.now = impl.saved = std::move(next);
        impl.files->from(impl.now);
        impl.savedAt = impl.undo.size();
    });
}

Status SceneEditor::reload(runtime::Session& session) {
    return guarded([&] {
        auto& impl = *impl_;
        auto loaded = (lockOf(impl.root), impl.load());
        const auto fresh = std::exchange(impl.fresh, loaded.fresh);
        try {
            impl.show(session, std::make_shared<const State>(std::move(loaded.state)));
        } catch (...) {
            impl.fresh = fresh;
            throw;
        }
        impl.saved = impl.now;
        impl.disk = std::move(loaded.disk);
        impl.undo.clear(), impl.redo.clear();
        impl.savedAt = 0;
    });
}

Status SceneEditor::rebase(runtime::Session& session) {
    return guarded([&] {
        auto& impl = *impl_;
        if (impl.undo.size() < impl.savedAt) fail(ErrorCode::Conflict, impl.now->scenePath, "saved changes were undone here and the files changed since; load them anew");
        Impl before = impl;
        std::vector<Operation> again;
        for (std::size_t i = impl.savedAt; i < impl.undo.size(); ++i) again.push_back(impl.undo[i].operation);
        try {
            take(reload(session));
            for (auto& operation : again) impl.apply(session, std::move(operation));
        } catch (...) {
            const auto old = before.now;
            impl = std::move(before);
            impl.show(session, old);
            throw;
        }
    });
}
}
