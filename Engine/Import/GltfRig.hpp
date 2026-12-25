#pragma once
#include "GltfMesh.hpp"

namespace haniya::importers {
// Joints, weights and other shapes of a primitive. The joints are those of whatever skin its node has; readRig binds them.
void readBends(const GltfData&, const cgltf_primitive&, const std::string& key, const Spend&, render::MeshData&);

// What the builder knows once all nodes are there.
struct GltfPlaces {
    const std::vector<std::int32_t>& nodes;                   // By node of the file: that of the model, or -1.
    const std::vector<std::vector<std::uint32_t>>& meshes;    // By mesh of the file: its parts.
};
// The skeleton, the skins of all meshes and the animations.
void readRig(const GltfData&, const GltfPlaces&, const Spend&, std::vector<Loss>&, ModelAsset&);
}
