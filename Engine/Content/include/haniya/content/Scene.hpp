#pragma once
// Scenes and materials as content: what modules declare with defineScene and defineMaterial, and what
// a released game loads instead of running them. Both name the content they show by its key.
#include <haniya/content/Object.hpp>
#include <haniya/render/Resources.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::content {
class Registry;

// A material that shares its images with whatever else shows them.
struct SurfaceTexture {
    std::string name;     // A role of the standard material, such as "baseColor", or a texture of its shader.
    bool ofShader = false;
    std::string image;    // The key of image content.
    bool operator==(const SurfaceTexture&) const = default;
};
struct SurfaceAsset {
    render::MaterialData data;  // Texture handles stay empty; data.textures holds how a shader's textures are read.
    std::vector<SurfaceTexture> textures;
    bool operator==(const SurfaceAsset&) const = default;
};

struct PlacedObject : ObjectData {
    std::string key;           // Its own name behind those of the groups it is in: "village/house0".
    std::int32_t parent = -1;  // Parents come first.
    world::Transform local{};
    std::int32_t model = -1;   // All of a model, or of another scene, as children.
    std::int32_t mesh = -1;    // The first mesh of a model on the object itself. These and materials are indices into SceneAsset::assets.
    std::vector<std::uint32_t> materials{};  // By slot; for a model one that everything in it wears.
    std::string location{};    // The TypeScript that placed it; empty in a release.

    bool operator==(const PlacedObject&) const noexcept;
};
struct SceneAsset {
    std::vector<std::string> assets;  // Keys of the content it shows.
    std::vector<PlacedObject> objects;
    bool automatic = true;            // In the world from the first step on, unless a scene file shows it.
    bool operator==(const SceneAsset&) const = default;
};
// Whether nothing but the place in the source is different.
bool same(const PlacedObject&, const PlacedObject&) noexcept;

std::optional<base::Error> validate(const SurfaceAsset&);
std::optional<base::Error> validate(const SceneAsset&);
std::uint64_t digest(const SurfaceAsset&);
std::uint64_t digest(const SceneAsset&);

// "scene.material", "scene.map" and "scene.file". Each takes its value as encoded bytes and the content it names as inputs.
[[nodiscard]] std::optional<base::Error> addSceneContent(Registry&);
}
