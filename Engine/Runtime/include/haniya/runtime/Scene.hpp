#pragma once
// Scene files at run time: the same documents that authoring tools write. Objects become entities as
// ctx.spawnModel makes them, with core.Origin naming the scene, the object and the generated member.
#include <haniya/assets/Importer.hpp>
#include <haniya/content/Graph.hpp>
#include <haniya/render/Components.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/world/World.hpp>
#include <array>
#include <set>

namespace haniya::runtime {
using base::AssetId;
using base::ObjectId;

struct SceneObject {
    ObjectId id;
    std::string name{};
    std::optional<ObjectId> parent{};
    bool flat = false;       // 2D: pixels, x to the right and y down, clockwise angles.
    world::Transform local{}; // In world axes, y up.
    std::optional<AssetId> asset{};
    bool visible = true;
    std::optional<render::Lens> camera{};
    std::optional<render::Light> light{};
};

// What a person changed on a member of an object's model: "translation", "rotation", "scale", "tint"
// or "visible" (1 or 0). It is used whatever the model has now; `base` is what it had at the time.
struct MemberEdit {
    std::string field;
    std::array<float, 4> base{}, edited{};
    bool pinned = false;     // It is to stay even when the model changes there.
};
using MemberKey = std::pair<ObjectId, std::string>;  // "window/3"

struct Scene {
    SceneId id;
    std::string path;
    std::string digest;
    std::vector<SceneObject> objects{}; // Parents first, otherwise in the order of the file.
    std::map<MemberKey, std::vector<MemberEdit>> edits{};
    std::set<MemberKey> extracted{};    // Objects of their own by now.
};
[[nodiscard]] Result<Scene> parseScene(std::string_view text, const std::string& path);

// The scene the project starts with; none when it has no scenes.
[[nodiscard]] Result<std::optional<Scene>> startScene(const ProjectManifest&);
// The content that shows an asset of the project's table, and the member of it when it is a part only.
struct ShownAsset {
    std::string content, member;
};
[[nodiscard]] Result<ShownAsset> shownAsset(const ProjectManifest&, AssetId);
// Content for the files that objects of the scene show. Those of modules are declared by the modules.
[[nodiscard]] Result<std::vector<content::Node>> sceneContent(const ProjectManifest&, const Scene&, const assets::Importers&);
// "scene.sprite": an image as a model with one upright rectangle, a unit for each pixel. 3D objects show
// 100 pixels per meter.
[[nodiscard]] content::Status addSceneOperators(content::Registry&);
}
