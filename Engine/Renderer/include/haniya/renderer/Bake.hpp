#pragma once
// Turns shaders that draw a part of the scene into full-screen passes that draw all of it once, for images
// that a build keeps. What such an image cannot depend on, such as the time or the camera, does not exist in
// them, so using it is a compile error at its line. Requires haniya_material_compiler.
#include <haniya/renderer/Renderer.hpp>

namespace haniya::renderer {
// What the passes take besides the inputs of the shader itself, by these names.
namespace bake {
inline constexpr const char* map = "haniyaMap";                // uint: which map of a surface, in the order of SurfaceMaps.
inline constexpr const char* turned = "haniyaTurned";          // bool: a surface without a mesh lies elsewhere and the other way round.
inline constexpr const char* start = "haniyaStart";            // mat4: baseColor; metallic, roughness, occlusion strength, normal scale; emissive; params.
inline constexpr const char* more = "haniyaMore";              // mat4: clear coat, its roughness; sheen, its roughness; anisotropy, cos and sin of its rotation; iridescence, from and to of its thickness.
inline constexpr const char* places = "haniyaPlaces";          // Of a mesh, by texel: position and whether there is any,
inline constexpr const char* normals = "haniyaNormals";        // normal,
inline constexpr const char* tangents = "haniyaTangents";      // tangent and the sign of the other one,
inline constexpr const char* coordinates = "haniyaCoordinates";  // and both texture coordinates.
inline constexpr const char* sunDirection = "haniyaSunDirection";
inline constexpr const char* sunColor = "haniyaSunColor";
inline constexpr const char* ambient = "haniyaAmbient";
inline constexpr const char* roughness = "haniyaRoughness";    // float, of reflections.
inline constexpr const char* sky = "haniyaSky";                // The cube that light comes from.
inline constexpr const char* somewhere = "haniyaSomewhere";    // vec2: the uv that a grade is asked for.
inline constexpr const char* panorama = "panorama";
}  // namespace bake

// Images that the material has before the hook, as textures of these names.
struct SurfaceStart {
    bool baseColor = false, normal = false, metallicRoughness = false, occlusion = false, emissive = false;
    bool mesh = false, coat = false, sheen = false, anisotropy = false, iridescence = false;
};
inline constexpr const char* startTextures[] = {"haniyaBaseColor", "haniyaNormal", "haniyaMetallicRoughness", "haniyaOcclusion", "haniyaEmissive"};

Result<ShaderSource> bakedTexture(ShaderSource pass);
Result<ShaderSource> bakedSurface(ShaderSource hooks, const SurfaceStart& start);
// An image of the width of a face with the six below each other. Without a shader it is the engine's sky, with the
// uniforms zenith, horizon, ground, sunDirection and sunColor (vec4, as its parameters are laid out), or a panorama.
Result<ShaderSource> bakedSky(const ShaderSource* hooks, bool panorama, bool sun, bool ambient);
ShaderSource bakedIrradiance();
ShaderSource bakedReflections();
// size * size by size. Alpha is negative where the pass looked at another place of the picture.
Result<ShaderSource> bakedGrade(ShaderSource pass);
}
