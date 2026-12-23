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
};
// Parents come first.
std::vector<ModelPart> modelParts(const content::ModelAsset& model);
}
