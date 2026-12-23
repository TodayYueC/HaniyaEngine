#pragma once
// M2-C public declarative RenderPass / ComputePass and default Atmosphere descriptions.
// Pure data types; no Vulkan, Slang, SDL, or third-party headers appear here.
#include <haniya/render/Components.hpp>
#include <haniya/render/Resources.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::renderer {

enum class PassSlot : std::uint8_t {
    Offscreen,
    BeforeShadow,
    BeforeOpaque,
    AfterOpaque,
    AfterTransparent,
    BeforePost,
    AfterPost,
};

enum class BufferAccess : std::uint8_t { Read, Write, ReadWrite };
enum class StorageAccess : std::uint8_t { Read, Write, ReadWrite };
enum class PassKind : std::uint8_t { Graphics, Compute };

// Named transient render target: specify either fixed width/height OR scale > 0 (relative to main target).
struct RenderTargetDesc {
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float scale = 0.0f;
    render::PixelFormat format = render::PixelFormat::RGBA16F;
    render::TextureUsage usage = render::TextureUsage::RenderTarget | render::TextureUsage::Sampled;
};

struct PassTexture {
    std::string target;            // named RT, "sceneColor", or "sceneDepth" (empty => use handle)
    render::TextureHandle texture; // persistent texture from render::Resources
    std::optional<render::Filter> filter;
    std::optional<render::Wrap> wrap, wrapV;
};

struct PassStorageTexture {
    std::string target;            // named RT (empty => use handle)
    render::TextureHandle texture; // persistent Storage texture from render::Resources
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    StorageAccess access = StorageAccess::ReadWrite;
};

struct PassBuffer {
    render::BufferHandle buffer;
    BufferAccess access = BufferAccess::Read;
};

struct PassDraw {
    std::uint32_t vertices = 3;
    std::uint32_t instances = 1;
    std::uint32_t firstVertex = 0;
    std::uint32_t firstInstance = 0;
    render::BufferHandle indirectBuffer;  // if set, uses drawIndirect instead of draw
    std::uint64_t indirectOffset = 0;
    std::uint32_t indirectCount = 1;
    std::uint32_t indirectStride = 16;
};

struct PassCamera {
    base::Affine world;
    render::Lens lens;
};

struct RenderPassDesc {
    std::string name;
    PassKind kind = PassKind::Graphics;
    PassSlot slot = PassSlot::BeforePost;
    std::string shader;
    std::vector<std::string> after;
    std::vector<std::string> before;
    std::array<std::uint32_t, 3> dispatch{1, 1, 1};
    // Graphics output: empty outputTarget and null outputTexture => current "sceneColor".
    std::string outputTarget;
    render::TextureHandle outputTexture;
    std::optional<render::Color> clearColor;
    // Offscreen scene rendering (for 3D monitors / reflections).
    bool renderScene = false;
    std::optional<std::uint32_t> viewIndex;
    std::optional<PassCamera> camera;
    bool renderSky = true;
    // Graphics pipeline state & draw.
    PassDraw draw;
    render::BlendMode blend = render::BlendMode::Opaque;
    render::CullMode cull = render::CullMode::None;
    bool depthTest = false;
    bool depthWrite = false;
    bool attachSceneDepth = false;
    // Named shader bindings.
    std::map<std::string, render::UniformValue> uniforms;
    std::map<std::string, PassTexture> textures;
    std::map<std::string, PassStorageTexture> storageTextures;
    std::map<std::string, PassBuffer> buffers;
};

struct RenderPipelineDesc {
    std::vector<RenderTargetDesc> targets;
    std::vector<RenderPassDesc> passes;
    bool empty() const noexcept { return targets.empty() && passes.empty(); }
};

enum class ToneMap : std::uint8_t { AgX, ACESFilmic, Neutral, None };
enum class SkyMode : std::uint8_t { Gradient, RayleighMie, None };

struct BloomSettings {
    bool enabled = true;
    float threshold = 1.0f;
    float softKnee = 0.5f;
    float intensity = 0.15f;
    std::uint32_t iterations = 5;
};

struct FogSettings {
    std::string shader;  // A shader with the fog hook replaces the formula. Options::fogShader has precedence.
    bool enabled = true;
    float density = 0.004f;
    float start = 25.0f;
    float end = 250.0f;
    float height = 0.0f;
    float heightFalloff = 0.1f;
    render::Vec3 color{0.62f, 0.74f, 0.88f};
    float sunScatter = 0.35f;
    render::Vec3 sunColor{1.0f, 0.92f, 0.78f};
};

struct SkySettings {
    std::string shader;  // A shader with the sky hook, whatever the mode. Options::skyShader has precedence.
    SkyMode mode = SkyMode::RayleighMie;
    render::Vec3 zenith{0.10f, 0.28f, 0.68f};
    render::Vec3 horizon{0.58f, 0.75f, 0.92f};
    render::Vec3 ground{0.16f, 0.14f, 0.12f};
    std::optional<render::Vec3> sunDirection;  // toward sun; unset => first directional light
    std::optional<render::Vec3> sunColor;
    float sunIntensity = 4.0f;
    float exposure = 1.0f;
};

struct IblSettings {
    bool enabled = true;
    float intensity = 1.0f;
    std::uint32_t envSize = 128;
    std::uint32_t irradianceSize = 32;
    std::uint32_t prefilterSize = 128;
    std::uint32_t version = 0;  // increment to force IBL recomputation
};

// Optional 1D (N x 1, N >= 2) or 3D horizontal strip (N^2 x N, N >= 2, e.g. 1024x32) linear LUT.
struct LutSettings {
    render::TextureHandle texture;
    float intensity = 1.0f;
};

struct Atmosphere {
    bool hdr = true;
    ToneMap toneMap = ToneMap::AgX;
    float exposure = 1.0f;
    BloomSettings bloom;
    FogSettings fog;
    SkySettings sky;
    IblSettings ibl;
    LutSettings lut;
};

}  // namespace haniya::renderer
