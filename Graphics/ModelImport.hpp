#pragma once
// Bridges the legacy CPU importers to the shared render description, so imported models and
// generated meshes use the same validation and resources. The full rewrite is phase 4 (C02).
#include <haniya/render/Resources.hpp>
#include <filesystem>
#include <string_view>

namespace haniya {
// Imports a .glb, .gltf or .obj below root in its source units, centered on its bounds.
// Vertex colors become linear mesh colors with one white material. Never throws.
render::Result<render::ModelData> importModel(const std::filesystem::path& root, std::string_view relative);
}
