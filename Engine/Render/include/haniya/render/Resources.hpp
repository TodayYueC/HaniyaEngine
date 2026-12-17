#pragma once
// Backend-independent render resources. Generated and imported content use the same descriptions
// and the same validation. Resources are created in transactions: nothing becomes visible, and
// nothing is left behind, unless the transaction commits.
#include <haniya/world/World.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace haniya::render {
using world::Error;
using world::ErrorCode;
using world::Status;
using world::Vec3;
template<class T> using Result = world::Result<T>;

struct Vec2 {
    float x{}, y{};
    bool operator==(const Vec2&) const = default;
};
struct Vec4 {
    float x{}, y{}, z{}, w{};
    bool operator==(const Vec4&) const = default;
};
// Linear color with straight alpha.
struct Color {
    float r = 1, g = 1, b = 1, a = 1;
    bool operator==(const Color&) const = default;
};

// Express the default background in exact display codes. Half-way values
// such as 0.1 * 255 can round differently on UNORM attachments.
inline constexpr Color defaultClear{13.f / 255, 18.f / 255, 25.f / 255, 1};

// Generational handle; a released or rolled-back resource never resolves again.
template<class Tag>
struct Handle {
    std::uint32_t slot{}, generation{};
    explicit operator bool() const noexcept { return generation != 0; }
    bool operator==(const Handle&) const = default;
};
using MeshHandle = Handle<struct MeshTag>;
using TextureHandle = Handle<struct TextureTag>;
using MaterialHandle = Handle<struct MaterialTag>;

// A contiguous index range drawn with one material slot of the instance.
struct Submesh {
    std::uint32_t first = 0, count = 0, slot = 0;
    bool operator==(const Submesh&) const = default;
};

// Indexed triangles. Optional attributes are empty or have one entry per position.
// Counter-clockwise triangles face outwards; +Y is up, -Z is forward.
struct MeshData {
    bool operator==(const MeshData&) const = default;
    std::vector<Vec3> positions, normals;
    std::vector<Vec2> uvs;
    std::vector<Color> colors;
    std::vector<Vec4> tangents;  // Optional MikkTSpace tangents: unit xyz, w in {-1, +1}.
    std::vector<std::uint32_t> indices;
    std::vector<Submesh> submeshes;  // Empty means one submesh over all indices using slot 0.
};

struct Bounds {
    Vec3 low, high;
    bool operator==(const Bounds&) const = default;
};

enum class PixelFormat { RGBA8, R8 };
enum class Filter { Linear, Nearest };
enum class Wrap { Repeat, Clamp };
struct TextureData {
    bool operator==(const TextureData&) const = default;
    std::uint32_t width{}, height{};
    PixelFormat format = PixelFormat::RGBA8;
    bool srgb = true;  // Color textures are sRGB; data textures such as normals are linear.
    Filter filter = Filter::Linear;
    Wrap wrap = Wrap::Repeat;
    std::vector<std::uint8_t> pixels;  // Rows from the top, tightly packed.
    // Optional hint only. The full snapshot remains authoritative for other devices and replay.
    struct AtlasAppend {
        bool operator==(const AtlasAppend&) const = default;
        TextureHandle previous;
        std::uint32_t x0{}, y0{}, x1{}, y1{};  // half-open, top-left origin
    } append{};
    // Optional CPU-prepared RGBA8 levels 1..N, tightly packed in descending order.
    // Level zero remains independently usable for picking and compatibility backends.
    std::vector<std::uint8_t> mipPixels;
    std::size_t bytes() const { return pixels.size() + mipPixels.size(); }
};
std::size_t mipBytes(std::uint32_t width, std::uint32_t height);

enum class AlphaMode { Opaque, Mask, Blend };
// Metallic-roughness PBR parameters. Instances hold only differences (tint, slot overrides).
struct MaterialData {
    bool operator==(const MaterialData&) const = default;
    Color baseColor;
    TextureHandle baseTexture;
    float metallic = 0, roughness = 1;
    Vec3 emissive{};
    TextureHandle normalTexture;
    AlphaMode alpha = AlphaMode::Opaque;
    float cutoff = .5f;
    bool doubleSided = false;
    // Colour is base colour (times texture and vertex colour) plus emissive, without lighting.
    bool unlit = false;
    // The base texture's first channel is a signed distance field (0.5 on the outline, as text
    // glyphs are stored): it gives coverage, smoothed over one pixel, that multiplies alpha, and
    // the texture adds no colour. Needs a base texture.
    bool distanceField = false;
    // Custom shader program by name; empty uses the standard lit shader. params reach the shader
    // as the vec4 uniform materialParams.
    std::string shader;
    std::array<float, 4> params{};
};

// What an importer produces; generators may use it too.
struct ModelData {
    MeshData mesh;
    std::vector<MaterialData> materials;  // One per submesh slot.
    std::vector<std::string> dependencies;
};

constexpr std::size_t maxSlots = 8;

std::size_t channels(PixelFormat format) noexcept;
std::size_t bytes(const MeshData& mesh) noexcept;
// Paths name the offending element, for example mesh.indices[7] or mesh.normals.
Status validate(const MeshData& mesh);
Status validate(const TextureData& texture);
Status validate(const MaterialData& material);  // Values only; handles are checked by Resources.
Bounds bounds(const MeshData& mesh);
// Area-weighted smooth normals. Vertices that touch only degenerate triangles get +Y.
Status computeNormals(MeshData& mesh);

struct Limits {
    std::size_t bytes = std::size_t(1) << 30;
    std::uint32_t vertices = 1u << 24;  // Per mesh.
    std::uint32_t resources = 1u << 20;  // Per kind.
};

struct Stats {
    std::size_t meshes{}, textures{}, materials{}, bytes{}, pending{};
};

class Resources {
public:
    explicit Resources(Limits limits = {});
    ~Resources();
    Resources(const Resources&) = delete;
    Resources& operator=(const Resources&) = delete;

    // Collects creations. Handles from a transaction may be used inside it (a material may use a
    // texture created just before) and resolve elsewhere only after commit. Destroying an
    // uncommitted transaction rolls it back.
    class Transaction {
    public:
        Transaction(Transaction&&) noexcept;
        Transaction& operator=(Transaction&&) noexcept;
        ~Transaction();
        Result<MeshHandle> mesh(MeshData data, std::string name = {});
        Result<TextureHandle> texture(TextureData data, std::string name = {});
        Result<MaterialHandle> material(MaterialData data, std::string name = {});
        // Swaps the data of a live mesh at commit and bumps its version. Frames that still hold
        // the old data keep it until they are dropped.
        Status replace(MeshHandle handle, MeshData data);
        Status commit();
        void rollback() noexcept;
        std::size_t size() const noexcept;

    private:
        friend class Resources;
        explicit Transaction(Resources& owner);
        Resources* owner_{};
        std::uint64_t id_{};
        std::vector<std::pair<int, std::uint32_t>> created_;  // Kind and slot.
    };
    Transaction begin();

    const MeshData* mesh(MeshHandle handle) const;
    // Shared, immutable data for snapshots; empty for stale or uncommitted handles.
    std::shared_ptr<const MeshData> share(MeshHandle handle) const;
    // Local bounds in submesh order (one for a full mesh), until replacement or release.
    std::span<const Bounds> rangeBounds(MeshHandle handle) const;
    std::shared_ptr<const TextureData> share(TextureHandle handle) const;
    const TextureData* texture(TextureHandle handle) const;
    const MaterialData* material(MaterialHandle handle) const;
    std::string name(MeshHandle handle) const;
    std::string name(MaterialHandle handle) const;
    // Changes whenever the data behind a live handle changes, for device caches.
    std::uint64_t version(MeshHandle handle) const;
    Status check(MeshHandle handle) const;
    Status check(TextureHandle handle) const;
    Status check(MaterialHandle handle) const;

    // Live or staged in an open transaction; for checking references made before a commit.
    bool known(MeshHandle handle) const;
    bool known(TextureHandle handle) const;
    bool known(MaterialHandle handle) const;
    const MeshData* staged(MeshHandle handle) const;
    const TextureData* staged(TextureHandle handle) const;

    Status release(MeshHandle handle);
    Status release(MaterialHandle handle);
    Status release(TextureHandle handle);  // Refused while a live material uses it.
    Stats stats() const;
    // Process-local cache stamp. Unique across stores, changes only on publication or release.
    std::uint64_t revision() const noexcept;
    std::uint64_t id() const noexcept;
    const Limits& limits() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
