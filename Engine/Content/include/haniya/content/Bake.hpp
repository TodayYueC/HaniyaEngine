#pragma once
// Images that shaders draw once, while a game is built or its project is loaded: textures, what a surface hook
// says of a material, skies with the light they give, and colour tables. What comes out is an ordinary image.
#include <haniya/content/Graph.hpp>
#include <haniya/render/Shading.hpp>

namespace haniya::content {
enum class BakeKind : std::uint8_t {
    Texture,      // A full-screen pass, as it is.
    Surface,      // One map of a surface hook, texel by texel.
    Sky,          // Every direction of a sky hook, a panorama or the engine's own sky, as a cube.
    Irradiance,   // The light that a sky, the first input, gives a surface from all sides.
    Reflections,  // The same sky, in every level a little rougher.
    Grade,        // What a full-screen pass makes of every colour, as a table.
};
// Channels are as in glTF.
enum class SurfaceMap : std::uint8_t { BaseColor, Normal, OcclusionRoughnessMetallic, Emissive, Clearcoat, ClearcoatNormal, Sheen, Anisotropy, Iridescence };
// Which more fields the hook has: those of the maps that are wanted beyond the first four.
enum SurfaceFields : std::uint8_t { coatFields = 1, sheenFields = 2, anisotropyFields = 4, iridescenceFields = 8 };

struct BakeJob {
    BakeKind kind = BakeKind::Texture;
    render::ShaderSource shader;  // With a name but no code it is a file: the first of Node::declaredFiles.
    std::map<std::string, render::UniformValue> uniforms;
    std::vector<std::string> textures;  // The shader's names of the images, which are the first inputs.
    render::TextureData picture;        // What is wanted, without pixels.
    Usage usage = Usage::Color;
    // Of a surface: what it is before its hook, and the model whose texture coordinates are the picture, as the last input.
    SurfaceMap map = SurfaceMap::BaseColor;
    std::uint8_t fields = 0;  // SurfaceFields
    render::MaterialData material;
    bool onMesh = false, secondUv = false, sharedUv = false;
    std::optional<std::uint32_t> slot;  // Only what wears this material.
    // Of a sky that depends on them.
    std::optional<base::Vec3> sunDirection, sunColor, ambient;
    bool operator==(const BakeJob&) const = default;
};

// Who draws them. `inputs` are those of the node; it reads files through the request and reports there what a picture cannot hold.
struct Painter {
    std::string version;  // Another one draws everything again.
    std::function<Result<ImageAsset>(const BakeJob&, const Request&)> paint;
    std::string folder = "Shaders";  // Of the project's shaders.
};
// "bake.image", which takes a job as encoded bytes. Without a painter evaluating it fails.
[[nodiscard]] Status addBakeContent(Registry&, Painter painter = {});

Result<ImageAsset> blankImage(const BakeJob&);  // As large as the picture, for programs that show none.

std::vector<std::uint8_t> encode(const BakeJob&);
[[nodiscard]] Result<BakeJob> decodeBakeJob(std::span<const std::uint8_t> bytes, const std::string& path);
// The files that a .slang file includes, or that lie beside it, by their paths from the project; `folder` is that of the shaders.
std::vector<std::string> shaderFiles(std::string_view path, std::string_view text, std::string_view folder);
}
