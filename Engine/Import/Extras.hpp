#pragma once
// What glTF has no place for, under "extras.haniya" of nodes, meshes, materials and images: written with
// a .glb and read back from it, so content that leaves the engine comes back whole.
#include "Readers.hpp"
#include <nlohmann/json.hpp>

namespace haniya::importers {
using Json = nlohmann::json;
inline constexpr const char* generator = "HaniyaEngine";

Json objectExtras(const ObjectData&, const std::function<std::size_t(const std::string& node)>& index);
ObjectData objectFrom(const Json&, const std::string& where, const std::function<std::string(std::size_t node)>& key);

// Textures of the material's shader name an image by its index.
Json materialExtras(const MaterialAsset&);
void applyMaterial(const Json&, const std::string& where, MaterialAsset&, const std::function<std::pair<std::uint32_t, Usage>(std::size_t image)>& image);

// `view` is where the pixels are when a PNG cannot hold them.
Json imageExtras(const ImageAsset&, std::optional<std::size_t> view, std::optional<std::size_t> mips);
void applyImage(const Json&, const std::string& where, ImageAsset&, const std::function<std::vector<std::uint8_t>(std::size_t view)>& bytes);

struct MeshExtras {
    std::vector<std::uint32_t> slots;  // Of each primitive; the primitives are submeshes of one mesh.
    std::vector<std::size_t> views;    // Vertex streams of a mesh with a layout of its own.
    render::VertexLayout layout;
    std::uint32_t vertexCount = 0;
};
Json meshExtras(const MeshExtras&);
MeshExtras meshFrom(const Json&, const std::string& where);

// "extras.haniya" of an element, if the engine wrote it.
std::optional<Json> ownExtras(const char* extras);
}
