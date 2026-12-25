#pragma once
// Scene files at run time: the same documents that authoring tools write. Objects become entities as
// ctx.spawnModel makes them, with core.Origin naming the scene, the object and the generated member.
#include <haniya/assets/Importer.hpp>
#include <haniya/content/Graph.hpp>
#include <haniya/render/Components.hpp>
#include <haniya/runtime/Project.hpp>
#include <haniya/schema/Registry.hpp>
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

// What a person changed on a member of an object's model or map. It is used whatever the code or the
// file says now; `base` is what that said at the time. Fields are "translation", "rotation", "scale",
// "tint", "visible", "deleted", "material" (the key of its content, for all slots), "material/2" (for
// one), "component:Health" (whether it has it) and "component:Health/points" (one of its fields).
struct MemberEdit {
    std::string field;
    schema::Value base, edited;
    bool pinned = false;     // It is to stay even when the code changes there.
};
using MemberKey = std::pair<ObjectId, std::string>;  // "window/3"

struct Scene {
    SceneId id;
    std::string path;
    std::string digest;
    std::vector<SceneObject> objects{}; // Parents first, otherwise in the order of the file.
    std::map<MemberKey, std::vector<MemberEdit>> edits{};
    // Members that are objects of their own now, with everything below them, and those objects.
    std::map<MemberKey, ObjectId> extracted{};
};
// How a change by hand stands to what the code says now.
struct EditState {
    ObjectId object;
    std::string name, member, field;
    schema::Value base, edited;
    std::optional<schema::Value> code;  // None when nothing has the field any more.
    enum class State { Applied, CodeChanged, Gone } state = State::Applied;
    std::string location;               // Of the object in the code, when it is known.
    std::string why;                    // For Gone.
};

// A field of a member: what the code or the file says, and what holds with the changes by hand.
struct FieldState {
    std::optional<schema::Value> code, now;  // None when the member has no such field.
    std::string location;
};
std::string valueText(const schema::Value&);                // As JSON, numbers as short as a file has them.
bool sameValue(const schema::Value&, const schema::Value&);  // Numbers may differ by what a file loses.
struct PlacedMember {
    std::string name, location;  // The name is empty for the object itself.
    world::Transform local;
    bool moves = true;           // False for what only hangs on its node.
    bool mesh = false, light = false, lens = false, visible = true;
    std::vector<std::string> components{};
    std::string owner{};         // The member to change for it: the node, for a mesh that only hangs on it.
    std::int32_t parent = -1;    // Among the members of its object.
};
struct PlacedThing {
    ObjectId id;
    std::string name, content, only;  // `only` is the member of the content it shows, for copies.
    bool automatic = false;           // A map of modules that the scene file does not mention.
    std::vector<PlacedMember> members{};
};

// Something of a scene as a model of its own: how code, files and changes by hand have it before the
// first step. `place` is where it stands in the object it was taken from.
struct Taken {
    content::ModelAsset model;
    world::Transform place;
    std::vector<content::Loss> losses;
};

// The object that stands for a map of modules when no object of the scene file shows it.
[[nodiscard]] ObjectId mapObject(std::string_view contentKey);
[[nodiscard]] Result<Scene> parseScene(std::string_view text, const std::string& path);

// The scene the project starts with; none when it has no scenes.
[[nodiscard]] Result<std::optional<Scene>> startScene(const ProjectManifest&);
// The content that shows an asset of the project's table, and the member of it when it is a part only.
struct ShownAsset {
    std::string content, member;
};
[[nodiscard]] Result<ShownAsset> shownAsset(const ProjectManifest&, AssetId);
[[nodiscard]] std::vector<std::string> shownBy(const ProjectManifest&, const Scene&);  // The content its objects show, by key.
// Content for the files that objects of the scene show. Those of modules are declared by the modules.
[[nodiscard]] Result<std::vector<content::Node>> sceneContent(const ProjectManifest&, const Scene&, const assets::Importers&);
// "scene.sprite": an image as a model with one upright rectangle, a unit for each pixel. 3D objects show
// 100 pixels per meter.
[[nodiscard]] content::Status addSceneOperators(content::Registry&);
}
