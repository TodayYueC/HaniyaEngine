#pragma once
// Scenes and materials as content: what modules declare with defineScene and defineMaterial, and what
// a released game loads instead of running them. Both name the content they show by its key.
#include <haniya/render/Components.hpp>
#include <haniya/render/Resources.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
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

// Another object of the same scene, for fields that hold an entity. An empty key is no entity.
struct SceneMember {
    std::string key;
    bool operator==(const SceneMember&) const = default;
};
using SceneValue = std::variant<bool, double, std::string, std::vector<double>, SceneMember>;
// A component that modules declare with defineComponent; fields left out have their defaults.
struct SceneComponent {
    std::string name;
    std::map<std::string, SceneValue> fields;
    bool operator==(const SceneComponent&) const = default;
};

struct PlacedObject {
    std::string key;           // Its own name behind those of the groups it is in: "village/house0".
    std::int32_t parent = -1;  // Parents come first.
    world::Transform local{};
    std::int32_t model = -1;   // All of a model as children, or the first mesh of one on the object itself.
    std::int32_t mesh = -1;    // These and materials are indices into SceneAsset::assets.
    std::vector<std::uint32_t> materials{};  // By slot; for a model one that everything in it wears.
    render::Color tint{};
    std::array<float, 4> params{};
    std::uint32_t layers = 1;
    bool castShadows = true, pickable = true, visible = true;
    std::optional<render::Light> light{};
    std::optional<render::Lens> lens{};
    std::optional<render::Canvas> canvas{};
    std::vector<SceneComponent> components{};
    std::string location{};    // The TypeScript that placed it; empty in a release.

    bool operator==(const PlacedObject&) const noexcept;
};
struct SceneAsset {
    std::vector<std::string> assets;  // Keys of the content it shows.
    std::vector<PlacedObject> objects;
    bool automatic = true;            // In the world from the first step on, unless a scene file shows it.
    bool operator==(const SceneAsset&) const = default;
};
bool same(const std::optional<render::Light>&, const std::optional<render::Light>&) noexcept;
bool same(const std::optional<render::Lens>&, const std::optional<render::Lens>&) noexcept;
bool same(const std::optional<render::Canvas>&, const std::optional<render::Canvas>&) noexcept;
// Whether nothing but the place in the source is different.
bool same(const PlacedObject&, const PlacedObject&) noexcept;

std::optional<base::Error> validate(const SurfaceAsset&);
std::optional<base::Error> validate(const SceneAsset&);
std::uint64_t digest(const SurfaceAsset&);
std::uint64_t digest(const SceneAsset&);

// "scene.material" and "scene.map". Each takes its value as encoded bytes and the content it names as inputs.
[[nodiscard]] std::optional<base::Error> addSceneContent(Registry&);
}
