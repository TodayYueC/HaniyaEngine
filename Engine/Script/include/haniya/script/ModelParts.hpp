#pragma once
// How a content model becomes entities, for ctx.spawnModel and for objects of scene files alike.
#include <haniya/content/Content.hpp>
#include <haniya/world/World.hpp>

namespace haniya::script {
struct ModelPart {
    std::string name;       // Member below the model: the key of a node, of its mesh or "<node>/shear".
    world::Transform local;
    int parent = -1;        // Another part, or -1 for the root.
    int node{};             // Index into the model's nodes.
    int mesh = -1;          // Index into the model's meshes, or -1.
    bool isNode = false;    // The part that moves the node; the others only hang on it.
    int joint = -1;         // Of the model's rig, which moves the part.
};
// One entity to be of a scene or of what an object of it shows, after everything in it was looked up.
struct ScenePart {
    std::string member;     // Empty for what stands for the whole.
    std::string owner;      // The member whose edits count: the node, for a mesh hanging on it.
    std::int32_t parent = -1;
    bool moves = true;      // Edits move it; false for what only hangs on its owner.
    bool hidden = false;    // By itself.
    world::Transform local{};
    std::optional<render::MeshInstance> mesh{};
    std::vector<std::string> materials{};  // What it was told to wear instead of the mesh's own: one for all, or by slot.
    std::optional<render::Light> light{};
    std::optional<render::Lens> lens{};
    std::optional<render::Canvas> canvas{};
    std::optional<render::Bone> bone{};
    std::int32_t skeleton = -1;  // The part that the pose of its model belongs to, for parts of a model with a rig.
    std::vector<content::SceneComponent> components{};
    std::string location{};
};

// Parents come first.
std::vector<ModelPart> modelParts(const content::ModelAsset& model);
}
