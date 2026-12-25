#pragma once
// Normalized, device-free content (C02). Importers and generators write the same types through
// the same Output, so both pass the same validation before anything reaches a device.
#include <haniya/base/Math.hpp>
#include <haniya/content/Object.hpp>
#include <haniya/content/Rig.hpp>
#include <haniya/render/Resources.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::content {
using base::Error;
using base::ErrorCode;
using render::Status;
template<class T> using Result = base::Result<T>;

// How a texture's values are meant: color is sRGB-encoded; data and normal are linear and are
// never color-converted.
enum class Usage { Color, Data, Normal };
std::string_view usageName(Usage) noexcept;

struct ImageAsset {
    bool operator==(const ImageAsset&) const = default;
    render::TextureData texture;   // Rows from the top.
    Usage usage = Usage::Color;
    std::string sourceFormat;      // "rgba8", "rgb16", "palette8", "gray1", ...
    std::uint32_t sourceChannels{};
    std::uint32_t bitDepth{};
    bool alpha{};                  // Some pixel is not fully opaque.
    std::vector<float> frameSeconds;  // How long each frame of an animated image shows; empty for one picture.
    std::uint32_t frameColumns = 0;   // Frames beside each other in a sheet; 0 when they are layers.
};

// One texture a material uses, with the channels it reads. Roles: baseColor, normal,
// metallicRoughness (G roughness, B metallic), occlusion (R), emissive, specular (A),
// specularColor, clearcoat (R), clearcoatRoughness (G), clearcoatNormal, sheenColor, sheenRoughness (A), anisotropy
// (RG direction, B strength), iridescence (R), iridescenceThickness (G). Where it reads is in
// MaterialData::uv.
struct TextureSlot {
    bool operator==(const TextureSlot&) const = default;
    std::string role;
    std::uint32_t image{};
    Usage usage = Usage::Color;
    std::string channels;          // "rgba", "rgb", "g:roughness b:metallic", "r"
    bool ofShader = false;         // The role is a texture of the material's own shader; how it is read is in MaterialData::textures.
};

std::optional<render::MaterialTexture> materialTexture(std::string_view role) noexcept;

struct MaterialAsset {
    bool operator==(const MaterialAsset&) const = default;
    std::string key, name;
    render::MaterialData data;     // Handles stay empty; textures are named by slot.
    std::vector<TextureSlot> textures;
};

// One drawable part. A glTF mesh maps to a part per primitive. The first retains
// the C01 mesh key, later parts append "/primitive/<index>".
struct MeshAsset {
    bool operator==(const MeshAsset&) const = default;
    std::string key, name;
    render::MeshData data;
    std::vector<std::uint32_t> materials;  // Material index per submesh slot.
};

// Nodes keep their source hierarchy: parents come before children and siblings keep their
// source order. `local` is relative to the parent; roots are relative to the model.
struct NodeAsset {
    bool operator==(const NodeAsset&) const = default;
    std::string key, name;
    std::int32_t parent = -1;
    base::Affine local;
    std::vector<std::uint32_t> meshes;   // Parts of the node's source mesh, in order.
    bool mirrored{};               // Negative determinant of the accumulated transform.
    std::optional<ObjectData> object{};  // Of a node that was an object of a scene; its look goes for all of its meshes.
    std::int32_t joint = -1;       // The joint of the rig that this node is.
};

// What normalization did, so a reader can tell source units from engine units.
struct ModelFacts {
    bool operator==(const ModelFacts&) const = default;
    std::string units = "meter";   // Source unit before `scale`.
    float scale = 1;               // Applied to root transforms.
    std::string up = "+Y", front = "+Z";  // Source axes; the engine is +Y up, -Z forward.
    std::string axisConversion = "none";
    std::string origin = "source"; // "source", "center" or "bottom"
    base::Vec3 offset{};           // Added to root translations to place the origin.
    render::Bounds bounds{};       // Of all meshes in model space, after scale and offset.
};

struct ModelAsset {
    bool operator==(const ModelAsset&) const = default;
    std::vector<NodeAsset> nodes;
    std::vector<MeshAsset> meshes;
    std::vector<MaterialAsset> materials;
    std::vector<ImageAsset> images;
    ModelFacts facts;
    Rig rig;
    std::vector<Clip> clips;
};

struct SoundAsset {
    bool operator==(const SoundAsset&) const = default;
    std::uint32_t sampleRate{}, channels{};
    std::uint64_t frames{};
    double seconds{};
    std::string sourceFormat;      // "pcm16", "pcm24", "float32", ...
    std::optional<std::pair<std::uint64_t, std::uint64_t>> loop;  // First and last frame.
    std::vector<float> samples;    // Interleaved; full scale is 1.
};

// One face of a TrueType or OpenType file, kept as it was read.
struct FontAsset {
    bool operator==(const FontAsset&) const = default;
    std::vector<std::uint8_t> bytes;
    std::uint32_t face{}, faces = 1;  // Which font of a collection, and how many it has.
    std::string sourceFormat;         // "ttf", "otf", "ttc" or "otc"
    std::string family;
};

// Bytes that mean something to whoever made them: a collision shape, a navigation mesh, a table of a game.
struct DataAsset {
    bool operator==(const DataAsset&) const = default;
    std::vector<std::uint8_t> bytes;
    std::string type;  // For messages when something else is given, such as "physics-jolt collision".
};

// A degradation that was allowed: what was dropped or reduced, and where.
struct Loss {
    std::string where;
    std::string what;
    bool operator==(const Loss&) const = default;
};

Status validate(const ImageAsset&);
Status validate(const ModelAsset&);
Status validate(const SoundAsset&);
Status validate(const FontAsset&);
inline Status validate(const DataAsset&) { return {}; }  // Any bytes will do.

// Stable diagnostic fingerprints of normalized fields, independent of source
// paths and live resources. These are not collision-resistant package keys.
std::uint64_t digest(const ImageAsset&);
std::uint64_t digest(const ModelAsset&);
std::uint64_t digest(const DataAsset&);
std::uint64_t digest(const SoundAsset&);
std::uint64_t digest(const FontAsset&);

// The one way importers and generators hand content on. Each call carries a key unique in the
// source (the subresource key, or the generator's own name).
class Output {
public:
    virtual ~Output() = default;
    virtual Status image(std::string key, ImageAsset) = 0;
    virtual Status model(std::string key, ModelAsset) = 0;
    virtual Status sound(std::string key, SoundAsset) = 0;
    virtual Status font(std::string key, FontAsset) = 0;
    virtual void loss(Loss) = 0;
    virtual void dependency(std::string path) = 0;
};

// Validates every asset before keeping it. Duplicate keys are schedule.conflict.
class Collector final : public Output {
public:
    Status image(std::string key, ImageAsset) override;
    Status model(std::string key, ModelAsset) override;
    Status sound(std::string key, SoundAsset) override;
    Status font(std::string key, FontAsset) override;
    void loss(Loss) override;
    void dependency(std::string path) override;

    std::map<std::string, ImageAsset> images;
    std::map<std::string, ModelAsset> models;
    std::map<std::string, SoundAsset> sounds;
    std::map<std::string, FontAsset> fonts;
    std::vector<Loss> losses;
    std::vector<std::string> dependencies;  // Sorted, unique, root-relative.

private:
    Status claim(const std::string& key);
};

// Derive world bounds, mirrored flags and the origin from an unscaled hierarchy.
Status normalize(ModelAsset&, float scale = 1, std::string_view origin = "source");

// Places a model in render resources: images, materials, meshes, in that order, in the caller's
// transaction.
struct Uploaded {
    std::vector<render::TextureHandle> textures;
    std::vector<render::MaterialHandle> materials;
    std::vector<render::MeshHandle> meshes;
};
// The material with its images bound to the uploaded textures.
render::MaterialData bound(const MaterialAsset&, std::span<const render::TextureHandle> textures);
Result<Uploaded> upload(const ModelAsset&, render::Resources::Transaction&, const std::string& name = {});

}
