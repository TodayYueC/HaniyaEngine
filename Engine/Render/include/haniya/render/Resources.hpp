#pragma once
// Backend-independent render resources. Generated and imported content use the same descriptions
// and the same validation. Resources are created in transactions: nothing becomes visible, and
// nothing is left behind, unless the transaction commits.
#include <haniya/render/DrawState.hpp>
#include <haniya/render/Skin.hpp>
#include <haniya/world/World.hpp>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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
using BufferHandle = Handle<struct BufferTag>;

struct ByteRange {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    bool operator==(const ByteRange&) const = default;
};

// A contiguous index range drawn with one material slot of the instance.
struct Submesh {
    std::uint32_t first = 0, count = 0, slot = 0;
    bool operator==(const Submesh&) const = default;
};

enum class AttributeFormat : std::uint8_t { F32, F16, U8Norm, U16, U32 };

struct VertexAttribute {
    std::string name;  // e.g. "position", "normal", "uv", "color", "aColor2", "aPhase", "aCustom0"
    AttributeFormat format = AttributeFormat::F32;
    std::uint8_t components = 3;  // 1..4
    std::uint32_t offset = 0;     // byte offset within the stream stride
    std::uint32_t stream = 0;     // index into MeshData::vertexStreams
    bool operator==(const VertexAttribute&) const = default;
};

struct VertexStream {
    std::uint32_t stride = 0;  // bytes per vertex
    bool operator==(const VertexStream&) const = default;
};

struct VertexLayout {
    std::vector<VertexStream> streams;
    std::vector<VertexAttribute> attributes;
    bool empty() const noexcept { return streams.empty() && attributes.empty(); }
    bool operator==(const VertexLayout&) const = default;
};

struct VertexPatch {
    std::uint32_t stream = 0;
    ByteRange range;
    bool operator==(const VertexPatch&) const = default;
};

struct MeshDelta {
    std::uint64_t fromVersion = 0;
    std::uint64_t toVersion = 0;
    std::vector<VertexPatch> vertices;
    std::vector<ByteRange> indices;
    bool operator==(const MeshDelta&) const = default;
};

struct BufferDelta {
    std::uint64_t fromVersion = 0;
    std::uint64_t toVersion = 0;
    std::vector<ByteRange> ranges;
    bool operator==(const BufferDelta&) const = default;
};

// Some pixels of the largest level of one layer (or slice), from the upper left corner.
struct TextureRegion {
    std::uint32_t x{}, y{}, width{}, height{}, layer{};
    bool operator==(const TextureRegion&) const = default;
};
struct TextureDelta {
    std::uint64_t fromVersion = 0;
    std::uint64_t toVersion = 0;
    std::vector<TextureRegion> regions;
    bool operator==(const TextureDelta&) const = default;
};

// Triangles are the default. Lines take two indices each, points one; both are drawn one pixel wide
// unless the material sets pointSize or lineWidth.
enum class Topology : std::uint8_t { Triangles, Lines, Points };
constexpr std::uint32_t indicesPer(Topology t) noexcept {
    return t == Topology::Triangles ? 3u : t == Topology::Lines ? 2u : 1u;
}

// A region of a large submesh, which is culled by itself and has levels of its own.
struct MeshCluster {
    std::uint32_t part{};
    Vec3 low{}, high{};
    bool operator==(const MeshCluster&) const = default;
};

// A coarser stand-in for one submesh, or for one of its clusters, over the same vertices, drawn where nobody can tell the difference.
struct MeshLevel {
    static constexpr std::uint32_t whole = 0xffffffff;
    std::uint32_t part{};           // Ordinal of the submesh.
    std::uint32_t cluster = whole;  // Of MeshData::clusters; the first level of a cluster is all of it.
    std::uint32_t first{}, count{}; // Of MeshData::levelIndices.
    float error{};                  // How far its surface may be from the full one, in units of the mesh.
    bool operator==(const MeshLevel&) const = default;
};

// Indexed primitives. When layout is empty, positions/normals/uvs/colors/tangents form the compact
// fast path. When layout is non-empty, vertexStreams carry the raw vertex bytes described by layout.
// Counter-clockwise triangles face outwards; +Y is up, -Z is forward.
struct MeshData {
    bool operator==(const MeshData&) const = default;
    std::vector<Vec3> positions, normals;
    std::vector<Vec2> uvs, uvs1;  // uvs1 is the second set, chosen per texture by TextureUv::set.
    std::vector<Color> colors;
    std::vector<Vec4> tangents;  // Optional MikkTSpace tangents: unit xyz, w in {-1, +1}.
    std::vector<std::uint32_t> indices;
    std::vector<Submesh> submeshes;  // Empty means one submesh over all indices using slot 0.
    std::vector<MeshCluster> clusters;  // By part. The levels of the whole part begin where drawing all clusters would be a waste.
    std::vector<MeshLevel> levels;   // By part, then those of the whole part and of cluster after cluster, each from fine to coarse.
    std::vector<std::uint32_t> levelIndices;
    bool levelsChosen = false;       // Static content gets levels by itself unless somebody decided about them.
    VertexLayout layout;
    std::vector<std::vector<std::uint8_t>> vertexStreams;
    Topology topology = Topology::Triangles;
    std::uint32_t vertexCount = 0;  // Optional when !layout.empty(); inferred from stream 0 if 0.
    MeshSkin skin;                   // Both follow the pose of an entity; without one the mesh is as it is.
    std::vector<MeshMorph> morphs;
    bool bends() const noexcept { return !skin.empty() || !morphs.empty(); }
};

struct Bounds {
    Vec3 low, high;
    bool operator==(const Bounds&) const = default;
};
// What is measured of a mesh once.
struct MeshMeasures {
    std::vector<Bounds> parts;  // In submesh order, one for a full mesh.
    // Of a skin: for each part the binds that move it, with bounds of the vertices that each of them moves.
    std::vector<std::vector<std::pair<std::uint32_t, Bounds>>> binds;
    std::vector<Vec3> morphs;   // The farthest that each shape moves a vertex along x, y and z.
};

// Values are stored in files: new ones go at the end.
enum class PixelFormat : std::uint8_t {
    RGBA8, R8, RG8, RGBA16F, RGBA32F, R16F, R32F, D32F,
    RG16F, RG32F, RG11B10F, RGB10A2, R16, RG16, RGBA16,
    R8UI, RG8UI, RGBA8UI, R16UI, RG16UI, RGBA16UI, R32UI, RG32UI, RGBA32UI,
    R8I, RG8I, RGBA8I, R16I, RG16I, RGBA16I, R32I, RG32I, RGBA32I,
    // Compressed in blocks of 4 x 4 texels, for sampling alone. An S has values from -1 to 1.
    BC1, BC2, BC3, BC4, BC4S, BC5, BC5S, BC6H, BC6HS, BC7,
};
enum class PixelValues : std::uint8_t { Unorm, Float, Uint, Int, Depth };
struct PixelTraits {
    std::uint8_t channels = 0, bytes = 0;  // Of one texel, or of one block; no bytes for an unknown format.
    PixelValues values = PixelValues::Unorm;
    bool packed = false;  // Channels share a 32-bit word instead of having bytes of their own.
    std::uint8_t block = 1;  // Texels along an edge of what `bytes` hold.
    bool compressed() const noexcept { return block > 1; }
    bool integer() const noexcept { return values == PixelValues::Uint || values == PixelValues::Int; }
};
PixelTraits traits(PixelFormat format) noexcept;
enum class Filter { Linear, Nearest, Crisp };  // Crisp: blocks close up as Nearest, smooth far away as Linear.
enum class Wrap { Repeat, Clamp, Mirror };
enum class TextureDimension : std::uint8_t { Tex2D, Cube, Tex2DArray, Tex3D };

enum class TextureUsage : std::uint32_t {
    None = 0,
    Sampled = 1u << 0,
    RenderTarget = 1u << 1,
    Storage = 1u << 2,
    TransferSrc = 1u << 3,
    TransferDst = 1u << 4,
};
constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) noexcept {
    return static_cast<TextureUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr TextureUsage operator&(TextureUsage a, TextureUsage b) noexcept {
    return static_cast<TextureUsage>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
constexpr TextureUsage& operator|=(TextureUsage& a, TextureUsage b) noexcept { return a = a | b; }
constexpr bool hasUsage(TextureUsage flags, TextureUsage bit) noexcept {
    return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(bit)) != 0;
}
std::size_t bytesPerTexel(PixelFormat format) noexcept;  // Not for compressed formats.
std::uint64_t imageBytes(PixelFormat format, std::uint32_t width, std::uint32_t height) noexcept;

struct TextureData {
    bool operator==(const TextureData&) const = default;
    std::uint32_t width{}, height{};
    PixelFormat format = PixelFormat::RGBA8;
    bool srgb = true;  // Color textures are sRGB; data/float/depth textures are linear.
    Filter filter = Filter::Linear;
    Wrap wrap = Wrap::Repeat;
    std::optional<Wrap> wrapV;  // Vertical addressing when it differs from wrap.
    std::optional<bool> mipmaps;  // Smaller versions for distant surfaces. Unset: for 2D linear RGBA8 only.
    std::vector<std::uint8_t> pixels;  // Rows from the top, tightly packed; may be empty for RT/Storage/D32F.
    // Optional levels 1..N in the same format, tightly packed from large to small: of a 2D texture or a volume,
    // or of layer after layer. There may be fewer than down to one texel. Level zero remains independently usable for picking and compatibility backends.
    std::vector<std::uint8_t> mipPixels;
    TextureDimension dimension = TextureDimension::Tex2D;
    std::uint32_t layers = 1;  // 1 for Tex2D, 6 for Cube, any number the device supports for Tex2DArray, the depth of Tex3D.
    TextureUsage usage = TextureUsage::Sampled;
    std::size_t bytes() const noexcept {
        const std::size_t base = pixels.empty()
            ? static_cast<std::size_t>(imageBytes(format, width, height) * layers)
            : pixels.size();
        return base + mipPixels.size();
    }
};
std::size_t mipBytes(std::uint32_t width, std::uint32_t height);  // Of an RGBA8 image.
std::size_t levelBytes(const TextureData&) noexcept;               // Of all the levels 1..N that this texture would have.
std::uint32_t preparedLevels(const TextureData&) noexcept;         // How many of them mipPixels holds; 0 as well when it holds something else.
// Whether uploading makes mipmaps: for linear filtering, where asked for or for images that are only sampled.
bool makesMipmaps(const TextureData&) noexcept;
inline bool writtenByGpu(const TextureData& t) noexcept { return hasUsage(t.usage, TextureUsage::Storage) || hasUsage(t.usage, TextureUsage::RenderTarget); }
// Whether it has smaller levels at all. Without pixels, passes of the game fill them.
bool hasLevels(const TextureData&) noexcept;

inline bool expandsR8(const TextureData& t) noexcept {
    return t.format == PixelFormat::R8 &&
           t.dimension == TextureDimension::Tex2D && !t.pixels.empty() &&
           !hasUsage(t.usage, TextureUsage::Storage) &&
           !hasUsage(t.usage, TextureUsage::RenderTarget);
}
inline bool supportsSrgb(const TextureData& t) noexcept {
    if (t.format == PixelFormat::RGBA8)
        return !hasUsage(t.usage, TextureUsage::Storage);
    if (t.format == PixelFormat::BC1 || t.format == PixelFormat::BC2 || t.format == PixelFormat::BC3 || t.format == PixelFormat::BC7) return true;
    return expandsR8(t);
}

enum class BufferUsage : std::uint32_t {
    None = 0,
    Uniform = 1u << 0,
    Storage = 1u << 1,
    Indirect = 1u << 2,
    Vertex = 1u << 3,
    Index = 1u << 4,
    TransferSrc = 1u << 5,
    TransferDst = 1u << 6,
};
constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr BufferUsage operator&(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
constexpr BufferUsage& operator|=(BufferUsage& a, BufferUsage b) noexcept { return a = a | b; }
constexpr bool hasUsage(BufferUsage flags, BufferUsage bit) noexcept {
    return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(bit)) != 0;
}

struct BufferData {
    bool operator==(const BufferData&) const = default;
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::Storage;
    std::vector<std::uint8_t> data;  // Empty (GPU-allocated) or size == BufferData::size.
    std::size_t bytes() const noexcept { return data.empty() ? static_cast<std::size_t>(size) : data.size(); }
};

enum class AlphaMode { Opaque, Mask, Blend };
enum class BlendMode : std::uint8_t { Opaque, Mask, AlphaBlend, Additive, Multiply, Premultiplied };
enum class CullMode : std::uint8_t { Back, Front, None };

struct PolygonOffset {
    float factor = 0.0f;
    float units = 0.0f;
    bool operator==(const PolygonOffset&) const = default;
};

enum class UniformType : std::uint8_t {
    Float, Vec2, Vec3, Vec4,
    Int, IVec2, IVec4,
    Uint, UVec2, UVec4,
    Bool, Mat3, Mat4,
};

struct UniformValue {
    UniformType type = UniformType::Float;
    std::array<std::uint32_t, 16> words{};
    bool operator==(const UniformValue&) const = default;

    static constexpr UniformValue fromFloat(float v) noexcept {
        return {UniformType::Float, {std::bit_cast<std::uint32_t>(v)}};
    }
    static constexpr UniformValue fromVec2(float x, float y) noexcept {
        return {UniformType::Vec2, {std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y)}};
    }
    static constexpr UniformValue fromVec3(float x, float y, float z) noexcept {
        return {UniformType::Vec3, {std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y),
                                    std::bit_cast<std::uint32_t>(z)}};
    }
    static constexpr UniformValue fromVec4(float x, float y, float z, float w) noexcept {
        return {UniformType::Vec4, {std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y),
                                    std::bit_cast<std::uint32_t>(z), std::bit_cast<std::uint32_t>(w)}};
    }
    static constexpr UniformValue fromInt(std::int32_t v) noexcept {
        return {UniformType::Int, {static_cast<std::uint32_t>(v)}};
    }
    static constexpr UniformValue fromIVec2(std::int32_t x, std::int32_t y) noexcept {
        return {UniformType::IVec2, {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)}};
    }
    static constexpr UniformValue fromIVec4(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t w) noexcept {
        return {UniformType::IVec4, {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                     static_cast<std::uint32_t>(z), static_cast<std::uint32_t>(w)}};
    }
    static constexpr UniformValue fromUint(std::uint32_t v) noexcept {
        return {UniformType::Uint, {v}};
    }
    static constexpr UniformValue fromUVec2(std::uint32_t x, std::uint32_t y) noexcept {
        return {UniformType::UVec2, {x, y}};
    }
    static constexpr UniformValue fromUVec4(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w) noexcept {
        return {UniformType::UVec4, {x, y, z, w}};
    }
    static constexpr UniformValue fromBool(bool v) noexcept {
        return {UniformType::Bool, {v ? 1u : 0u}};
    }
    static constexpr UniformValue fromMat3(const std::array<float, 9>& m) noexcept {
        UniformValue u{UniformType::Mat3, {}};
        for (std::size_t i = 0; i < 9; ++i) u.words[i] = std::bit_cast<std::uint32_t>(m[i]);
        return u;
    }
    static constexpr UniformValue fromMat4(const std::array<float, 16>& m) noexcept {
        UniformValue u{UniformType::Mat4, {}};
        for (std::size_t i = 0; i < 16; ++i) u.words[i] = std::bit_cast<std::uint32_t>(m[i]);
        return u;
    }
};

struct TextureBinding {
    TextureHandle texture;
    std::optional<Filter> filter;
    std::optional<Wrap> wrap, wrapV;  // wrapV follows wrap when only that is given.
    bool operator==(const TextureBinding&) const = default;
};

// The textures the standard material reads. The order is shared with the shaders.
enum class MaterialTexture : std::uint8_t {
    Base, Normal, MetallicRoughness, Occlusion, Emissive,
    Specular, SpecularColor, Clearcoat, ClearcoatRoughness, ClearcoatNormal,
    SheenColor, SheenRoughness, Anisotropy, Iridescence, IridescenceThickness,
};
inline constexpr std::size_t materialTextureCount = 15;
constexpr bool linearTexture(MaterialTexture t) noexcept {
    return t != MaterialTexture::Base && t != MaterialTexture::Emissive && t != MaterialTexture::SpecularColor && t != MaterialTexture::SheenColor;
}

// Where a texture reads: uv = offset + rotation(scale * uv of the set), as KHR_texture_transform.
struct TextureUv {
    std::uint32_t set = 0;  // 0 or 1
    Vec2 offset{}, scale{1, 1};
    float rotation = 0;  // Radians, counter-clockwise around the image's origin.
    bool operator==(const TextureUv&) const = default;
};

// Metallic-roughness PBR parameters and open dual-layer shading bindings.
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

    // M2-B open PBR slots, pipeline state, conservative vertex displacement bounds, and named bindings.
    float normalScale = 1.0f;
    TextureHandle metallicRoughnessTexture;
    TextureHandle occlusionTexture;
    float occlusionStrength = 1.0f;
    TextureHandle emissiveTexture;
    // Dielectric reflection. The defaults are the usual 4 % of an index of refraction of 1.5.
    float ior = 1.5f;
    float specular = 1;           // Strength; its texture uses alpha.
    Vec3 specularColor{1, 1, 1};  // Tint at normal incidence.
    TextureHandle specularTexture, specularColorTexture;
    // A clear lacquer over the surface. Textures: red is strength, green is roughness.
    float clearcoat = 0, clearcoatRoughness = 0, clearcoatNormalScale = 1;
    TextureHandle clearcoatTexture, clearcoatRoughnessTexture, clearcoatNormalTexture;
    // The soft shine of cloth, strongest where the surface turns away; black for none. The roughness texture uses alpha.
    Vec3 sheenColor{};
    float sheenRoughness = .5f;
    TextureHandle sheenColorTexture, sheenRoughnessTexture;
    // Highlights stretched along a direction, as on brushed metal and hair, 0 to 1. The direction is that of growing u, turned
    // counter-clockwise by the rotation in radians; the texture has a direction in red and green, 0.5 for none, and the strength in blue.
    float anisotropy = 0, anisotropyRotation = 0;
    TextureHandle anisotropyTexture;
    // The colours of a thin film such as a soap bubble or oil, 0 to 1. The thickness is in nanometres: the second one without a
    // texture, else between both by its green. The strength is in red of its own.
    float iridescence = 0, iridescenceIor = 1.3f;
    Vec2 iridescenceThickness{100, 400};
    TextureHandle iridescenceTexture, iridescenceThicknessTexture;
    std::map<MaterialTexture, TextureUv> uv;  // Only textures that do not read the first set as it is.
    float pointSize = 1, lineWidth = 1;       // Pixels, for meshes made of points and of lines.

    std::optional<BlendMode> blend;
    bool depthTest = true;
    std::optional<bool> depthWrite;
    std::optional<CullMode> cull;
    PolygonOffset polygonOffset{};
    PixelState pixels;
    Vec3 displacementBounds{};  // Conservative local-space AABB half-expansion; must be finite and >= 0.
    std::map<std::string, UniformValue, std::less<>> uniforms;
    std::map<std::string, TextureBinding, std::less<>> textures;
    std::map<std::string, BufferHandle, std::less<>> buffers;

    const TextureHandle& texture(MaterialTexture t) const noexcept {
        const TextureHandle* const all[] = {&baseTexture, &normalTexture, &metallicRoughnessTexture, &occlusionTexture,
            &emissiveTexture, &specularTexture, &specularColorTexture, &clearcoatTexture, &clearcoatRoughnessTexture,
            &clearcoatNormalTexture, &sheenColorTexture, &sheenRoughnessTexture, &anisotropyTexture, &iridescenceTexture,
            &iridescenceThicknessTexture};
        return *all[std::size_t(t)];
    }
    TextureHandle& texture(MaterialTexture t) noexcept {
        return const_cast<TextureHandle&>(std::as_const(*this).texture(t));
    }
    bool layered() const noexcept { return sheenColor != Vec3{} || anisotropy != 0 || iridescence != 0; }
    // True when the plain 128-byte record cannot describe the material.
    bool extended() const noexcept {
        return !uv.empty() || ior != 1.5f || specular != 1 || specularColor != Vec3{1, 1, 1} || specularTexture ||
               specularColorTexture || clearcoat != 0 || layered();
    }

    constexpr BlendMode effectiveBlend() const noexcept {
        if (blend) return *blend;
        return alpha == AlphaMode::Mask ? BlendMode::Mask
             : alpha == AlphaMode::Blend ? BlendMode::AlphaBlend
                                         : BlendMode::Opaque;
    }
    constexpr CullMode effectiveCull() const noexcept {
        if (cull) return *cull;
        return doubleSided ? CullMode::None : CullMode::Back;
    }
    constexpr bool isBlended() const noexcept {
        if (pixels.blend) return true;
        const auto b = effectiveBlend();
        return b == BlendMode::AlphaBlend || b == BlendMode::Additive ||
               b == BlendMode::Multiply || b == BlendMode::Premultiplied;
    }
    constexpr bool effectiveDepthWrite() const noexcept {
        return depthWrite ? *depthWrite : !isBlended();
    }
    constexpr std::uint32_t effectiveAlphaMode() const noexcept {
        const auto b = effectiveBlend();
        return b == BlendMode::Mask ? 1u : (isBlended() ? 2u : 0u);
    }
};

// Whether both are drawn with the same state of the device: all but their shader, textures and values.
bool samePipeline(const MaterialData&, const MaterialData&) noexcept;

// What an importer produces; generators may use it too.
struct ModelData {
    MeshData mesh;
    std::vector<MaterialData> materials;  // One per submesh slot.
    std::vector<std::string> dependencies;
};

std::size_t componentBytes(AttributeFormat format) noexcept;
std::size_t attributeBytes(const VertexAttribute& attr) noexcept;
std::uint32_t vertexCount(const MeshData& mesh) noexcept;
const VertexAttribute* findAttribute(const VertexLayout& layout, std::string_view name) noexcept;
const VertexAttribute* positionAttribute(const VertexLayout& layout) noexcept;
Vec3 vertexPosition(const MeshData& mesh, std::uint32_t index) noexcept;
// What a shader reads of a custom layout: missing components are 0, 0, 0 and 1.
std::array<float, 4> attributeValue(const MeshData& mesh, const VertexAttribute& attribute, std::uint32_t vertex) noexcept;

std::size_t channels(PixelFormat format) noexcept;
bool isFloatOrDepth(PixelFormat format) noexcept;
std::size_t uniformSize(UniformType type) noexcept;
std::size_t uniformAlign(UniformType type) noexcept;
std::size_t bytes(const MeshData& mesh) noexcept;
std::size_t bytes(const MaterialData& material) noexcept;

// Paths name the offending element, for example mesh.indices[7] or mesh.normals.
Status validate(const MeshData& mesh);
Status validate(const TextureData& texture);
Status validate(const MaterialData& material);  // Values only; handles are checked by Resources.
Status validate(const BufferData& buffer);
Bounds bounds(const MeshData& mesh);
// Data found valid and measured, which any thread can do beforehand; taking it into Resources is quick then. It is shared, not copied.
struct CheckedMesh {
    std::shared_ptr<const MeshData> data;
    std::shared_ptr<const MeshMeasures> measures;
    std::uint64_t sample{};
};
struct CheckedTexture {
    std::shared_ptr<const TextureData> data;
    std::uint64_t sample{};
};
Result<CheckedMesh> checked(std::shared_ptr<const MeshData> mesh);
Result<CheckedTexture> checked(std::shared_ptr<const TextureData> texture);
// Area-weighted smooth normals. Vertices that touch only degenerate triangles get +Y.
Status computeNormals(MeshData& mesh);

// Memory is the only budget; the counts below exist for tests and stay at their 32-bit maximum.
// Texture dimensions come from the graphics device, see gpu::Adapter. Until one reports its own,
// the values every desktop Vulkan 1.3 driver supports apply.
struct Limits {
    std::size_t bytes = std::size_t(1) << 30;
    std::uint32_t vertices = 0xffffffffu;   // Per mesh; indices are 32-bit.
    std::uint32_t resources = 0xffffffffu;  // Per kind.
    std::uint32_t textureSize = 16384;      // Pixels per side of a 2D texture or array layer.
    std::uint32_t cubeSize = 16384;
    std::uint32_t textureLayers = 2048;
    std::uint32_t volumeSize = 2048;        // Texels per side of a 3D texture.
    // Meshes and textures made with the same content keep one copy of it, on the device as well. Each still counts in full.
    bool shareEqual = true;
};

struct Stats {
    std::size_t meshes{}, textures{}, materials{}, bytes{}, pending{}, buffers{};
    std::size_t releasing{};  // Released but still in use by an entity, a material or a pass.
};

class Resources {
public:
    explicit Resources(Limits limits = {});
    ~Resources();
    Resources(const Resources&) = delete;
    Resources& operator=(const Resources&) = delete;

    // Collects creations and updates. Handles from a transaction may be used inside it (a material
    // may use a texture created just before) and resolve elsewhere only after commit. Destroying
    // an uncommitted transaction rolls it back.
    class Transaction {
    public:
        Transaction(Transaction&&) noexcept;
        Transaction& operator=(Transaction&&) noexcept;
        ~Transaction();
        Result<MeshHandle> mesh(MeshData data, std::string name = {});
        Result<TextureHandle> texture(TextureData data, std::string name = {});
        Result<MeshHandle> mesh(CheckedMesh data, std::string name = {});
        Result<TextureHandle> texture(CheckedTexture data, std::string name = {});
        Result<MaterialHandle> material(MaterialData data, std::string name = {});
        Result<BufferHandle> buffer(BufferData data, std::string name = {});
        // Swaps the data of a resource at commit and bumps its version; the last call of a transaction counts.
        // Frames that still hold the old data keep it until they are dropped.
        Status replace(MeshHandle handle, MeshData data);
        Status replace(TextureHandle handle, TextureData data);
        Status replace(MeshHandle handle, CheckedMesh data);
        Status replace(TextureHandle handle, CheckedTexture data);
        Status replace(MaterialHandle handle, MaterialData data);
        // Partial dynamic updates: patch a byte range in place on commit and record dirty ranges
        // so backends upload only touched bytes.
        Status updateVertices(MeshHandle handle, std::uint64_t byteOffset, std::span<const std::byte> bytes,
                              std::uint32_t stream = 0);
        Status updateIndices(MeshHandle handle, std::uint64_t byteOffset, std::span<const std::byte> bytes);
        Status updateBuffer(BufferHandle handle, std::uint64_t byteOffset, std::span<const std::byte> bytes);
        // The pixels are rows from the top, in the format of the texture. Smaller levels are made anew.
        Status updateTexture(TextureHandle handle, TextureRegion region, std::span<const std::byte> pixels);
        // Gives up a resource once the transaction commits. New uses are refused from then on, but
        // whatever still draws with it keeps working: the memory is freed by the first sweep()
        // that finds no use left. Device copies outlive that until in-flight frames finish.
        Status release(MeshHandle handle);
        Status release(TextureHandle handle);
        Status release(MaterialHandle handle);
        Status release(BufferHandle handle);
        // For every shader input of this name that a material or pass does not set itself; nothing takes it away.
        void share(std::string name, std::optional<UniformValue> value);
        Status commit();
        void rollback() noexcept;
        std::size_t size() const noexcept;

    private:
        friend class Resources;
        explicit Transaction(Resources& owner);
        Resources* owner_{};
        std::uint64_t id_{};
        std::vector<std::pair<int, std::uint32_t>> created_;  // Kind and slot.
        std::map<std::string, std::optional<UniformValue>> shared_;
    };
    Transaction begin();

    const std::map<std::string, UniformValue>& sharedUniforms() const;
    const MeshData* mesh(MeshHandle handle) const;
    // Shared, immutable data for snapshots; empty for stale or uncommitted handles.
    std::shared_ptr<const MeshData> share(MeshHandle handle) const;
    // Local bounds in submesh order (one for a full mesh), until replacement or release.
    std::span<const Bounds> rangeBounds(MeshHandle handle) const;
    const MeshMeasures* measures(MeshHandle handle) const;
    std::vector<MeshDelta> meshDeltas(MeshHandle handle) const;
    std::shared_ptr<const TextureData> share(TextureHandle handle) const;
    const TextureData* texture(TextureHandle handle) const;
    const MaterialData* material(MaterialHandle handle) const;
    // All live ones.
    std::vector<const MaterialData*> materials() const;
    std::vector<std::shared_ptr<const MeshData>> meshes() const;
    std::vector<std::shared_ptr<const TextureData>> textures() const;
    const BufferData* buffer(BufferHandle handle) const;
    std::shared_ptr<const BufferData> share(BufferHandle handle) const;
    std::vector<BufferDelta> bufferDeltas(BufferHandle handle) const;
    std::vector<TextureDelta> textureDeltas(TextureHandle handle) const;
    std::string name(MeshHandle handle) const;
    std::string name(TextureHandle handle) const;
    std::string name(MaterialHandle handle) const;
    std::string name(BufferHandle handle) const;
    // Changes whenever the data behind a live handle changes, for device caches.
    std::uint64_t version(MeshHandle handle) const;
    std::uint64_t version(TextureHandle handle) const;
    std::uint64_t version(MaterialHandle handle) const;
    std::uint64_t version(BufferHandle handle) const;
    Status check(MeshHandle handle) const;
    Status check(TextureHandle handle) const;
    Status check(MaterialHandle handle) const;
    Status check(BufferHandle handle) const;

    // Live or staged in an open transaction; for checking references made before a commit.
    bool known(MeshHandle handle) const;
    bool known(TextureHandle handle) const;
    bool known(MaterialHandle handle) const;
    bool known(BufferHandle handle) const;
    // Known and not given up: what a new reference may point at.
    bool usable(MeshHandle handle) const;
    bool usable(TextureHandle handle) const;
    bool usable(MaterialHandle handle) const;
    bool usable(BufferHandle handle) const;
    const MeshData* staged(MeshHandle handle) const;
    std::shared_ptr<const TextureData> staged(TextureHandle handle) const;
    const MaterialData* staged(MaterialHandle handle) const;  // As it will be after an open replacement.

    // Whether transactional releases are waiting for a sweep.
    bool releasing() const noexcept;
    class Marker {
    public:
        void use(MeshHandle handle);
        void use(TextureHandle handle);
        void use(MaterialHandle handle);
        void use(BufferHandle handle);

    private:
        friend class Resources;
        explicit Marker(Resources& owner) : owner_(owner) {}
        Resources& owner_;
    };
    // Frees every released resource that visitUses does not report. Uses by materials are found here.
    std::size_t sweep(const std::function<void(Marker&)>& visitUses);

    // Immediate release for engine-side owners.
    Status release(MeshHandle handle);
    Status release(MaterialHandle handle);
    Status release(TextureHandle handle);  // Refused while a live or staged material uses it.
    Status release(BufferHandle handle);   // Refused while a live or staged material uses it.
    Stats stats() const;
    // Process-local cache stamp. Unique across stores, changes only on publication or release.
    std::uint64_t revision() const noexcept;
    std::uint64_t id() const noexcept;
    const Limits& limits() const noexcept;
    // Applies to later creations; what already exists stays.
    void setLimits(const Limits& limits) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
