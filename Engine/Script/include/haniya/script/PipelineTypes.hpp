#pragma once
// Backend-free DTOs for declarative RenderPass / ComputePass and Atmosphere configuration.
// Zero JS runtime, JSON, SDL, Slang, or Vulkan types appear here.
#include <haniya/render/Components.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/world/World.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::script {

enum class ToneMapKind : std::uint8_t { AgX, ACESFilmic, Neutral, None };
enum class SkyModeKind : std::uint8_t { Gradient, RayleighMie, None };

struct BloomDesc {
    bool enabled = true;
    float threshold = 1.0f;
    float softKnee = 0.5f;
    float intensity = 0.15f;
    std::uint32_t iterations = 5;
};

struct FogDesc {
    std::string shader;  // A compiled shader with the "fog" hook instead of the built-in formula.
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

struct SkyDesc {
    std::string shader;  // A compiled shader with the "sky" hook; it also lights the scene through ibl.
    SkyModeKind mode = SkyModeKind::RayleighMie;
    render::Vec3 zenith{0.10f, 0.28f, 0.68f};
    render::Vec3 horizon{0.58f, 0.75f, 0.92f};
    render::Vec3 ground{0.16f, 0.14f, 0.12f};
    std::optional<render::Vec3> sunDirection;
    std::optional<render::Vec3> sunColor;
    float sunIntensity = 4.0f;
    float exposure = 1.0f;
};

struct IblDesc {
    bool enabled = true;
    float intensity = 1.0f;
    std::uint32_t envSize = 128;
    std::uint32_t irradianceSize = 32;
    std::uint32_t prefilterSize = 128;
    std::uint32_t version = 0;
};

struct LutDesc {
    render::TextureHandle texture;
    float intensity = 1.0f;
};

struct AtmosphereDesc {
    bool hdr = true;
    ToneMapKind toneMap = ToneMapKind::AgX;
    float exposure = 1.0f;
    BloomDesc bloom;
    FogDesc fog;
    SkyDesc sky;
    IblDesc ibl;
    LutDesc lut;
};

enum class PassSlotKind : std::uint8_t {
    Offscreen,
    BeforeShadow,
    BeforeOpaque,
    AfterOpaque,
    AfterTransparent,
    BeforePost,
    AfterPost,
};

enum class BufferAccessKind : std::uint8_t { Read, Write, ReadWrite };
enum class StorageAccessKind : std::uint8_t { Read, Write, ReadWrite };
enum class PassKind : std::uint8_t { Graphics, Compute };

struct RenderTargetDesc {
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float scale = 0.0f;
    render::PixelFormat format = render::PixelFormat::RGBA16F;
    render::TextureUsage usage = render::TextureUsage::RenderTarget | render::TextureUsage::Sampled;
};

struct PassTextureDesc {
    std::string target;
    render::TextureHandle texture;
    std::optional<render::Filter> filter;
    std::optional<render::Wrap> wrap, wrapV;  // wrapV follows wrap when only that is given.
};

struct PassStorageTextureDesc {
    std::string target;
    render::TextureHandle texture;
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    StorageAccessKind access = StorageAccessKind::ReadWrite;
};

struct PassBufferDesc {
    render::BufferHandle buffer;
    BufferAccessKind access = BufferAccessKind::Read;
};

struct PassDrawDesc {
    std::uint32_t vertices = 3;
    std::uint32_t instances = 1;
    std::uint32_t firstVertex = 0;
    std::uint32_t firstInstance = 0;
    render::BufferHandle indirectBuffer;
    std::uint64_t indirectOffset = 0;
    std::uint32_t indirectCount = 1;
    std::uint32_t indirectStride = 16;
};

struct PassCameraDesc {
    world::Transform world;
    render::Lens lens;
};

struct RenderPassDesc {
    std::string name;
    PassKind kind = PassKind::Graphics;
    PassSlotKind slot = PassSlotKind::BeforePost;
    std::string shader;
    std::vector<std::string> after;
    std::vector<std::string> before;
    std::array<std::uint32_t, 3> dispatch{1, 1, 1};
    std::string outputTarget;
    render::TextureHandle outputTexture;
    std::optional<render::Color> clearColor;
    bool renderScene = false;
    std::optional<std::uint32_t> viewIndex;
    std::optional<PassCameraDesc> camera;
    bool renderSky = true;
    PassDrawDesc draw;
    render::BlendMode blend = render::BlendMode::Opaque;
    render::CullMode cull = render::CullMode::None;
    bool depthTest = false;
    bool depthWrite = false;
    bool attachSceneDepth = false;
    std::map<std::string, render::UniformValue> uniforms;
    std::map<std::string, PassTextureDesc> textures;
    std::map<std::string, PassStorageTextureDesc> storageTextures;
    std::map<std::string, PassBufferDesc> buffers;
};

struct RenderPipelineDesc {
    std::vector<RenderTargetDesc> targets;
    std::vector<RenderPassDesc> passes;
    bool empty() const noexcept { return targets.empty() && passes.empty(); }
};

// How the 3D image is drawn, apart from what is in it.
struct RenderSettings {
    std::uint32_t msaa = 1;
    bool taa = false, fxaa = false;
    float renderScale = 1;
    render::Vec3 ambient{.25f, .25f, .28f};
    struct Shadows {
        bool enabled = true;
        float distance = 60;
        std::uint32_t cascades = 3, resolution = 1024;
        float bias = 1e-4f, normalBias = 1.5f;
    } shadows;
    bool interpolate = true;
};

}  // namespace haniya::script
