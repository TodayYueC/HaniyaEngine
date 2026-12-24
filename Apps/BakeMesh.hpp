#pragma once
// Where every texel of a texture lies on the model that wears it.
#include <haniya/content/Content.hpp>
#include <optional>
#include <vector>

namespace haniya {
struct MeshTexels {
    // RGBA32F: position and whether there is a surface; normal; tangent along u, and the sign that turns
    // cross(normal, tangent) towards the top of the picture; both texture coordinates.
    render::TextureData places, normals, tangents, coordinates;
    std::size_t covered = 0, shared = 0;  // Texels with a surface, and with more than one.
};
content::Result<MeshTexels> texelsOf(const content::ModelAsset& model, std::uint32_t width, std::uint32_t height, bool secondUv, std::optional<std::uint32_t> slot);
// Gives every texel without a surface the pixel of one nearby, so that filtering finds no seams.
void spread(const MeshTexels& texels, std::vector<std::uint8_t>& pixels, std::size_t bytesPerTexel);
}
