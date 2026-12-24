#pragma once
#include "Extras.hpp"
#include "GltfData.hpp"
#include <array>

namespace haniya::importers {
using Spend = std::function<void(const std::string& where, double bytes)>;

// One primitive as a mesh of plain lists, with two of its sets of texture coordinates. False when it has neither normals nor triangles, so nothing can light it.
bool readPrimitive(const GltfData&, const cgltf_primitive&, const std::string& key, std::array<int, 2> uvs, const Spend&, std::vector<Loss>&, render::MeshData&);
// Primitives the engine wrote for the submeshes of one mesh, with nothing about them changed.
void readParts(const GltfData&, std::span<const cgltf_primitive>, const MeshExtras&, const std::string& key, const Spend&, std::vector<Loss>&, render::MeshData&);
}
