// The scenes of a session: finding things in them, and showing what tools change about them.
#include "OpenScenes.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <utility>

namespace haniya::runtime {
std::optional<world::EntityHandle> Session::sceneEntity(std::string_view object, std::string_view member) const {
    return scenes_ ? scenes_->find(object, member) : std::nullopt;
}

Result<Taken> Session::take(std::string_view object, std::string_view member) { return scenes_->first().take(object, member); }
Result<FieldState> Session::field(std::string_view object, std::string_view member, const std::string& name) { return scenes_->first().field(object, member, name); }
Result<PlacedThing> Session::thing(std::string_view object) const { return scenes_->first().thing(object); }
Result<world::Transform> Session::placeOf(std::string_view object, std::string_view member) { return scenes_->first().placeOf(object, member); }
Result<std::vector<PlacedThing>> Session::placed() { return scenes_->first().placed(); }

// Everything as sceneFiles_, scene_ and the manifest have it now.
Status Session::showScenes() {
    auto nodes = sceneContent(sceneFiles_, manifest_.assets, *importers_);
    auto bindings = sceneBindings(nodes);
    if (host_->setSceneContent(std::move(nodes), startScene(manifest_), std::move(bindings))) return reload();
    return scenes_->follow();
}

Status Session::changeScene(std::optional<Scene> scene, std::vector<SceneEntry> scenes, std::vector<AssetEntry> assets) {
    auto files = sceneFiles_;
    const auto start = manifest_.startScene;
    std::swap(manifest_.scenes, scenes);
    std::swap(manifest_.assets, assets);
    std::swap(scene_, scene);
    std::swap(sceneFiles_, files);
    const auto show = [&]() -> Status {
        if (scene_) manifest_.startScene = scene_->id;
        else manifest_.startScene.reset();
        std::erase_if(sceneFiles_, [&](const auto& f) { return std::none_of(manifest_.scenes.begin(), manifest_.scenes.end(), [&](const auto& s) { return s.name == f.first; }); });
        for (const auto& entry : manifest_.scenes) {
            if (scene_ && entry.id == scene_->id) sceneFiles_.insert_or_assign(entry.name, *scene_);
            else if (!sceneFiles_.contains(entry.name)) {
                std::error_code ec;  // A new one may be with the editor still.
                const auto elsewhere = !std::filesystem::exists(manifest_.root / base::pathOf(entry.path), ec);
                auto read = readScene(manifest_, entry, elsewhere ? callbacks_.readFile : content::FileReader{});
                if (auto* err = std::get_if<Error>(&read)) return *err;
                sceneFiles_.emplace(entry.name, std::get<Scene>(std::move(read)));
            }
        }
        for (auto& [name, file] : sceneFiles_) if (auto err = resolve(file, manifest_.assets)) return err;
        if (scene_) if (auto err = resolve(*scene_, manifest_.assets)) return err;
        return showScenes();
    };
    auto error = show();
    if (!error) return {};
    std::swap(manifest_.scenes, scenes);
    std::swap(manifest_.assets, assets);
    std::swap(scene_, scene);
    std::swap(sceneFiles_, files);
    manifest_.startScene = start;
    if (auto again = showScenes()) return again;
    return error;
}

Status Session::refreshScenes() {
    auto files = sceneFiles_;
    for (const auto& entry : manifest_.scenes) {
        if (scene_ && entry.id == scene_->id) continue;
        std::error_code ec;
        if (!std::filesystem::exists(manifest_.root / base::pathOf(entry.path), ec) && files.contains(entry.name)) continue;  // Not saved yet, or being replaced.
        auto read = readScene(manifest_, entry);
        if (auto* err = std::get_if<Error>(&read)) return *err;
        files.insert_or_assign(entry.name, std::get<Scene>(std::move(read)));
    }
    std::swap(sceneFiles_, files);
    auto error = showScenes();
    if (!error) return {};
    std::swap(sceneFiles_, files);
    if (auto again = showScenes()) return again;
    return error;
}

Result<std::vector<EditState>> Session::examineScene(const std::string& name) {
    if (auto err = host_->loadNow(name)) return *err;
    auto edits = scenes_->examine(name);
    host_->unload(name);
    return edits;
}
const std::vector<EditState>& Session::edits() const noexcept { return scenes_->first().edits(); }
}
