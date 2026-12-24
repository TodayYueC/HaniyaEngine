#pragma once
// How the picture of a frame is made, apart from what is in the scene: the sky and other surroundings,
// and the passes a project adds. Pure data, shared by scripts and the renderer.
#include <haniya/render/Components.hpp>
#include <haniya/render/Resources.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace haniya::render {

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
    PixelFormat format = PixelFormat::RGBA16F;
    TextureUsage usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
};

struct PassTexture {
    std::string target;            // named RT, "sceneColor", or "sceneDepth" (empty => use handle)
    TextureHandle texture; // persistent texture from Resources
    std::optional<Filter> filter;
    std::optional<Wrap> wrap, wrapV;
};

struct PassStorageTexture {
    std::string target;            // named RT (empty => use handle)
    TextureHandle texture; // persistent Storage texture from Resources
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    StorageAccess access = StorageAccess::ReadWrite;
};

// Where one of a shader's outputs goes: a named target, "sceneColor", or one level and layer of a texture.
struct PassOutput {
    std::string target;
    TextureHandle texture;
    std::uint32_t mip = 0, layer = 0;
    std::optional<Color> clearColor;  // Whole numbers for a target of integers. Unset: draws over what is there.
    BlendMode blend = BlendMode::Opaque;
    std::optional<BlendState> blendState;
    std::uint8_t channels = allChannels;
};

struct PassBuffer {
    BufferHandle buffer;
    BufferAccess access = BufferAccess::Read;
};

struct PassDraw {
    std::uint32_t vertices = 3;
    std::uint32_t instances = 1;
    std::uint32_t firstVertex = 0;
    std::uint32_t firstInstance = 0;
    BufferHandle indirectBuffer;  // if set, uses drawIndirect instead of draw
    std::uint64_t indirectOffset = 0;
    std::uint32_t indirectCount = 1;
    std::uint32_t indirectStride = 16;
};

struct PassCamera {
    base::Affine world;
    Lens lens;
};

// What a shader declares, by name.
struct ShaderInputs {
    std::map<std::string, UniformValue> uniforms;
    std::map<std::string, PassTexture> textures;
    std::map<std::string, PassStorageTexture> storageTextures;
    std::map<std::string, PassBuffer> buffers;
};

// Which part of a scene is drawn.
enum class SceneQueue : std::uint8_t { All, Opaque, Transparent, None };

struct RenderPassDesc : ShaderInputs {
    std::string name;
    PassKind kind = PassKind::Graphics;
    PassSlot slot = PassSlot::BeforePost;
    std::string shader;
    std::string native;  // Instead of a shader: what a native extension records, by its name.
    std::vector<std::string> after;
    std::vector<std::string> before;
    std::array<std::uint32_t, 3> dispatch{1, 1, 1};
    // Graphics output: empty outputTarget and null outputTexture => current "sceneColor".
    std::string outputTarget;
    TextureHandle outputTexture;
    std::uint32_t outputMip = 0, outputLayer = 0;
    // For a shader that declares outputs, by their names, instead of the above.
    std::map<std::string, PassOutput> outputs;
    std::string depthTarget;  // A D32F target or "sceneDepth". Empty: none, or one of its own with renderScene.
    std::optional<bool> clearDepth;  // Unset: with renderScene only.
    std::optional<Color> clearColor;
    // Draws the scene (for 3D monitors / reflections), or with a shader that has the output hook whatever that says about it.
    bool renderScene = false;
    std::optional<SceneQueue> queue;  // Unset: all, or with a shader the opaque part.
    std::optional<std::uint32_t> viewIndex;
    std::optional<PassCamera> camera;
    bool renderSky = true;
    // Graphics pipeline state & draw.
    PassDraw draw;
    BlendMode blend = BlendMode::Opaque;
    CullMode cull = CullMode::None;
    PixelState pixels;
    bool depthTest = false;
    bool depthWrite = false;
    bool multisample = false;       // Draws with as many samples as the scene has, for edges as smooth as its.
    bool attachSceneDepth = false;  // The same as depthTarget "sceneDepth".
    std::string_view depthName() const noexcept { return attachSceneDepth ? "sceneDepth" : std::string_view(depthTarget); }
};

struct RenderPipelineDesc {
    std::vector<RenderTargetDesc> targets;
    std::vector<RenderPassDesc> passes;
    SceneQueue scene = SceneQueue::All;  // What the engine itself draws of the scene, besides the background.
    bool empty() const noexcept { return targets.empty() && passes.empty() && scene == SceneQueue::All; }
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
    ShaderInputs inputs;
    bool enabled = true;
    float density = 0.004f;
    float start = 25.0f;
    float end = 250.0f;
    float height = 0.0f;
    float heightFalloff = 0.1f;
    Vec3 color{0.62f, 0.74f, 0.88f};
    float sunScatter = 0.35f;
    Vec3 sunColor{1.0f, 0.92f, 0.78f};
};

struct SkySettings {
    std::string shader;  // A shader with the sky hook, whatever the mode. Options::skyShader has precedence.
    ShaderInputs inputs;  // Textures only by handle, for the sky is drawn before and outside of the passes too.
    TextureHandle texture;  // A cube that is the sky, such as a baked one, instead of what mode computes. exposure scales it.
    SkyMode mode = SkyMode::RayleighMie;
    Vec3 zenith{0.10f, 0.28f, 0.68f};
    Vec3 horizon{0.58f, 0.75f, 0.92f};
    Vec3 ground{0.16f, 0.14f, 0.12f};
    std::optional<Vec3> sunDirection;  // toward sun; unset => first directional light
    std::optional<Vec3> sunColor;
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
    // Cubes that hold what else is computed from the sky when the game starts and whenever the sky changes: the light from all
    // sides, and in the levels of the other what surfaces of growing roughness reflect. Both or none.
    TextureHandle irradiance, reflections;
};

// Optional 1D (N x 1, N >= 2) or 3D horizontal strip (N^2 x N, N >= 2, e.g. 1024x32) linear LUT.
struct LutSettings {
    TextureHandle texture;
    float intensity = 1.0f;
    bool encoded = false;  // Colours go in and come out as they are shown, which keeps dark ones apart. Baked tables and those of image editors are so.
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

}  // namespace haniya::render
