#pragma once
// Private GPU structures and Renderer::Impl shared by the renderer's sources.
#include "DeviceObjects.hpp"
#include "Graph.hpp"
#include "Materials.hpp"
#include "PipelineStore.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace haniya::renderer {
namespace detail {
enum class Kind { Opaque, Blended, Canvas, Ids, IdsCanvas, Shadow, Motion };

struct Glyph {
    float rect[4], uv[4];
};
struct Instance {
    float rows[3][4];
    float normals[3][4];
    float tint[4];
    float params[4];
    std::uint32_t layers, vertices, vertexBase, pose;  // The middle two are the mesh's bufferSlot and vertexBase; 1 + a 16th of the place of its BendGpu, or 0.
    float low[4], high[4];  // world bounds, for culling
};
struct MaterialGpu {
    float baseColor[4];
    float emissive[4];  // w = metallic
    float params[4];
    float roughness, cutoff;
    std::uint32_t alphaMode, texture, sampler, normalTexture, flags, normalSampler;
    float normalScale, occlusionStrength;
    std::uint32_t mrTexture, mrSampler;
    std::uint32_t occTexture, occSampler;
    std::uint32_t emissiveTexture, emissiveSampler;
    std::uint32_t extraBuffer, extraOffset;
    std::uint32_t extension, pad1;
};
// A material that MaterialGpu cannot describe points to one of these in the same buffer. They
// follow the materials, each as long as `materialsPerExtension` of them.
struct TextureSlotGpu {
    float rows[4];
    float offset[2];
    std::uint32_t set, texture, sampler, pad[3];
};
struct MaterialExtensionGpu {
    float f0[3], f90;
    float clearcoat, clearcoatRoughness, clearcoatNormalScale, pad;
    float sheen[3], sheenRoughness;
    float anisotropy, anisotropyAlong, anisotropyUp, pad1;  // Strength, and the turned direction.
    float iridescence, iridescenceIor, iridescenceThinnest, iridescenceThickest;
    float pad2[24];  // To a whole number of materials.
    TextureSlotGpu slots[render::materialTextureCount];
};
inline constexpr std::size_t materialsPerExtension = 7;
// One shadow map: a cascade of a directional light, a spot light, or a side of a point light.
struct ShadowGpu {
    float rows[4][4];
    float info[4];   // Of a cascade: texel size in world units, depth from 0 to 1, normal bias in texels, depth bias. Of a lamp: texel size at a distance of 1, near plane, normal bias, far plane.
    float place[4];  // x and y of its corner in the texture and its size, in texels; how far the light spreads per unit, or the radius of the lamp.
};
struct EnvGpu {
    std::uint32_t iblSlots[4]{noTexture, noTexture, noTexture, 0};  // irradiance, prefilter, brdfLut, sampler
    float iblFog0[4]{0, 0, 0, 0};     // iblIntensity, prefilterMaxMip, fogEnabled, fogDensity
    float fog1[4]{25, 250, 0, 0.1f};  // fogStart, fogEnd, fogHeight, fogHeightFalloff
    float fogColor[4]{0, 0, 0, 0};    // rgb, sunScatter
    float fogSunDir[4]{0, 1, 0, 0.1f};    // xyz toward sun, w = nearPlane
    float fogSunColor[4]{1, 1, 1, 1000};  // rgb, w = farPlane
    float orthographic = 0;
    std::uint32_t fogInputs = 0, skyInputs = 0;  // Buffers with what the shaders of the scene declare,
    std::uint32_t poses = 0;                     // and one with the poses of the frame.
};
struct Header {
    float ambient[4];  // xyz = ambient, w = time
    std::uint32_t lightCount, lampShadows, cascades, softness;  // cascades: of each directional light, above 8 bits a sampler; softness: how many samples soft shadows take, above 16 bits how they turn
    std::uint32_t directionalCount, pad[3];  // pad[0]=tick, pad[1]=width, pad[2]=height
    EnvGpu env;
    // lightCount LightGpu follow, then the ShadowGpu that they name.
};
struct SkyParamsGpu {
    float zenith[4];   // rgb, w = sunIntensity
    float horizon[4];  // rgb, w = exposure
    float ground[4];   // rgb, w = mode (0 Gradient, 1 RayleighMie)
    float sunDir[4];   // xyz toward sun
    float sunColor[4]; // rgb
};
struct PassConstants {
    std::uint32_t extraBuffer, extraOffset, sceneColor, sceneDepth;
    std::uint32_t sampler, width, height, frame;
    float texelX, texelY, time, pad0;
    std::uint32_t encode, view, pad2, pad3;
};
// For passes that include haniya/scene.slang; the names of Constants, and the way back from clip space.
struct PassViewGpu {
    float rows[4][4], back[4][4];
    float eye[4], rect[4];
    std::uint32_t frame, hasShadowMap, shadowMap, views, viewRecord, clusters, pad[2];
};
constexpr std::uint32_t clusterX = 16, clusterY = 9, clusterZ = 24, clusterLights = 32;
constexpr std::uint32_t clustersPerView = clusterX * clusterY * clusterZ;
struct ViewGpu {
    float rows[3][4];
    float lens[4];
    float depth[4];
    float viewport[4];
    std::uint32_t base, pad[3];
};
struct ClusterConstants {
    std::uint32_t frame, views, clusters, view, lightCount, directionalCount, pad0, pad1;
};
struct LightGpu {
    float vector[4], color[4], spot[4];
    float inner;
    std::uint32_t layers;
    float natural;
    std::uint32_t shadows;  // 1 + the first of its ShadowGpu; 0 for none
};
struct Constants {
    float view[4][4];
    float eye[4];
    std::uint32_t frame, instances, visible, vertices, vertexBase, materials, hasShadowMap, encode;
    std::uint32_t shadowMap;
    std::uint32_t views, viewRecord;
    std::uint32_t clusters;
};
struct EffectConstants {
    std::uint32_t image, sampler, encode, pad;
    float texel[2], pad2[2];
};
struct SkyConstants {
    float right[4], up[4], forward[4], eye[4], lens[4];
    std::uint32_t frame, encode, pad0, pad1;
};
struct BatchGpu {
    std::uint32_t first, end, indexCount, firstIndex;
};
struct CullConstants {
    std::uint32_t cull, view, records, instances, scratch, visible, args, batches, count, batchCount, leveled, clusters;
};
constexpr std::uint32_t cullGroup = 256;
constexpr std::size_t cullViewFloats = 28;  // six planes, then Work::detail
static_assert(sizeof(Instance) == 176 && sizeof(MaterialGpu) == 128 && sizeof(MaterialExtensionGpu) == materialsPerExtension * sizeof(MaterialGpu));
static_assert(offsetof(Header, env) == 48 && sizeof(ShadowGpu) == 96 && sizeof(EnvGpu) == 112 && offsetof(Header, env.fogInputs) == 148 && offsetof(Header, env.poses) == 156);
static_assert(sizeof(ViewGpu) == 112 && sizeof(Header) == 160 && sizeof(LightGpu) == 64 && sizeof(Constants) == 128);
static_assert(sizeof(SkyConstants) == 96 && sizeof(SkyParamsGpu) == 80 && sizeof(PassConstants) == 64 && sizeof(PassViewGpu) == 192);

void writeUniform(std::byte* dst, const render::UniformValue& v) noexcept;
gpu::Cull mapCull(render::CullMode c) noexcept;
gpu::Blend mapBlend(render::BlendMode b) noexcept;
gpu::ColorState mapColorState(render::BlendMode mode, const std::optional<render::BlendState>& state, std::uint8_t channels) noexcept;
gpu::CompareOp mapCompare(render::CompareOp op) noexcept;
std::optional<gpu::StencilState> mapStencil(const std::optional<render::StencilState>& state) noexcept;

struct IblState;
struct AtmosphereState;
struct CustomPassState;
struct SmoothingState;
struct LampShadows;

struct Rect {
    std::int32_t x = 0, y = 0;
    std::uint32_t width = 0, height = 0;
};

template<class T> std::span<const std::byte> bytesOf(const std::vector<T>& v) {
    return std::as_bytes(std::span(v));
}

// What a pass with an output hook keeps of the materials it draws. Empty where the scene is drawn as it looks.
struct SceneOutput {
    std::string shader;
    std::vector<gpu::Format> formats;
    std::vector<gpu::ColorState> states;
    auto operator<=>(const SceneOutput&) const = default;
};

struct PipelineKey {
    std::string name;
    std::uint64_t generation{};
    int kind{};
    gpu::ColorState blend;
    int cull{};
    bool depthTest = true;
    bool depthWrite = true;
    std::uint32_t biasFactorBits{};
    std::uint32_t biasUnitsBits{};
    int format{};
    bool unlit{};
    render::Topology topology{};
    std::string fogName;
    SceneOutput output;
    std::uint32_t samples = 1;
    std::optional<gpu::Format> depth;
    gpu::CompareOp depthCompare{};
    std::optional<gpu::StencilState> stencil;
    bool coverage = false;  // alpha decides which samples a masked pixel covers
    std::uint32_t features = 0;  // of _haniyaFeatures
    auto operator<=>(const PipelineKey&) const = default;
};

struct PackedMaterials {
    std::vector<MaterialGpu> materials;  // count of them, then extensions
    std::size_t count = 0;
    std::vector<std::byte> extraBytes;
    std::vector<const GpuDevice::Impl::Object*> textures;
    std::vector<const GpuDevice::Impl::Object*> buffers;
};
}  // namespace detail

struct Renderer::Impl {
    gpu::Device* device{};
    GpuDevice::Impl* objects{};
    render::DeviceCache* cache{};
    Materials::Impl* materials{};
    detail::Pipelines pipes;
    struct MaterialPipe {
        detail::Pipe pipe;
        bool drawn = false;
    };
    std::map<detail::PipelineKey, MaterialPipe> pipelines;
    // A pass that draws the scene, for materials that come later.
    struct Shape {
        detail::Kind kind{};  // Of what is solid: Opaque, Shadow or Motion.
        gpu::Format format{};
        std::uint32_t samples = 1;
        std::optional<gpu::Format> depth;
        std::optional<detail::SceneOutput> output;
        render::SceneQueue queue = render::SceneQueue::All;
        bool unlit = false;
        std::string fog;
        bool operator==(const Shape&) const = default;
    };
    std::vector<Shape> shapes;  // Of the look that is drawn, or while rehearsing of the one that is rehearsed.
    std::map<std::string, std::vector<Shape>> looks;  // Whose pipelines are all there, with their passes.
    std::string coming;                               // The look that was rehearsed last, while pipelines are missing.
    std::vector<Shape> rehearsed;
    std::vector<detail::Pipe> awaited;
    // The scene's depth; pick ids need a second one while the 3D image has another size.
    struct Depth {
        gpu::TextureHandle texture;
        std::uint32_t width = 0, height = 0;
        gpu::Format format = gpu::Format::D32Float;  // With stencil only while something uses it.
    };
    std::array<Depth, 2> depths;
    std::array<detail::Pipe, 3> cullers{};
    detail::Pipe clusterer{};
    std::map<std::tuple<std::string, std::uint64_t, int>, detail::Pipe> effectPipelines;
    std::map<std::tuple<std::string, std::uint64_t, int, gpu::Format, std::uint32_t>, detail::Pipe> skyPipelines;
    gpu::SamplerHandle sampler, nearest;
    std::uint32_t samplerSlot = 0, nearestSlot = 0;
    std::unique_ptr<detail::TexturePool> poolStorage;
    detail::TexturePool& pool = *poolStorage;
    std::unique_ptr<detail::IblState> ibl;
    std::unique_ptr<detail::AtmosphereState> atm;
    std::unique_ptr<detail::CustomPassState> customPasses;
    std::unique_ptr<detail::SmoothingState> smoothing;
    std::unique_ptr<detail::LampShadows> lampShadows;

    gpu::BufferHandle scene;
    std::uint32_t sceneSlot = 0, sceneCapacity = 0;
    std::vector<detail::Instance> onGpu, next;
    using SlotKey = std::tuple<std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
    std::vector<SlotKey> layout;
    std::vector<std::uint32_t> orderedSlots, changedSlots;
    std::vector<std::uint32_t> poseAt;  // by Frame::poses, as Instance::pose
    std::vector<std::uint32_t> newSlots;  // given to an item by the last updateScene
    std::uint64_t residentSnapshot{};
    std::shared_ptr<const std::atomic<gpu::SubmissionState>> pendingScene;
    std::uint64_t slotLayout{};
    std::vector<std::uint64_t> slotTurns;  // By slot: the updateScene that changed it last.
    std::uint64_t turn{};
    // Where the vertices and indices of the frame's meshes are, and how often that has changed.
    struct Place {
        gpu::BufferHandle indices;
        std::uint64_t offset = 0;
        std::uint32_t slot = 0, base = 0;
        std::size_t levels = 0;  // An edit of the mesh in place drops them.
        bool operator==(const Place& o) const noexcept {
            return indices.index == o.indices.index && indices.generation == o.indices.generation && offset == o.offset && slot == o.slot && base == o.base && levels == o.levels;
        }
    };
    std::vector<Place> places;
    std::uint64_t placed{}, residentPlaced{};
    std::vector<std::uint32_t> freeSlots;
    std::uint32_t slotCount = 0;

    struct Buffers {
        gpu::Device* device{};
        gpu::BufferHandle records, batches, scratch, visible, args, glyphs, clusters;
        std::array<gpu::BufferHandle*, 7> all() { return {&records, &batches, &scratch, &visible, &args, &glyphs, &clusters}; }
        ~Buffers() {
            for (auto* b : all())
                if (*b) device->destroy(*b);
        }
    };
    struct Work {
        bool canvas = false, shadow = false, offscreen = false;
        std::size_t offscreenIndex = 0;
        const render::ViewItem* view = nullptr;
        float aspect = 1;
        detail::Rect rect;
        float rows[4][4]{};
        std::array<float, 2> jitter{};  // already in rows; clip space
        render::Vec3 eye{};
        std::vector<std::uint32_t> records;
        std::vector<std::uint32_t> clusters;  // Two words by record: the buffer and the byte of a ClusterGpu, or noTexture; empty if there are none.
        std::vector<detail::BatchGpu> batches;
        std::vector<std::uint32_t> draws;  // By batch: how many from this one on are drawn at once; 0 for the ones behind it.
        std::array<float, 4> detail{};     // Where from and with which errors levels of detail are chosen; see Shaders.hpp.
        std::vector<std::uint32_t> itemOf;
        std::vector<detail::Kind> kinds;
        std::vector<detail::Glyph> glyphs;
        std::uint32_t visible{}, viewIndex{}, motionIndex{}, layers{};
        std::uint64_t layout{}, slots{}, shaders{}, placed{};  // what the batches were built from
        bool leveled{};  // Built with levels of detail where meshes have them,
        bool levels{};   // and some have.
        // Several views of their own in one plan, each with some of the batches; their records name the view of the culling pass.
        struct Face {
            detail::Rect rect;
            float rows[4][4]{};
            render::Vec3 eye{};
            std::array<float, 4> detail{};
            std::uint32_t begin{}, end{};
        };
        std::vector<Face> faces;
        std::unique_ptr<Buffers> buffers;
    };
    // A deque: planning keeps references to earlier views while it appends shadow cascades.
    std::array<std::deque<Work>, 2> plans;

    Impl(gpu::Device& d, std::shared_ptr<detail::PipelineStore> store);
    ~Impl();

    Result<std::uint32_t> linearSampler();
    const std::string& shaderOf(const std::string& shader, detail::Kind kind) const;
    const std::string& shaderOf(const render::Frame& frame, const render::DrawItem& item, detail::Kind kind) const {
        return shaderOf(frame.materials[item.materialIndex].second.shader, kind);
    }
    bool batchable(const render::Frame& frame, const render::DrawItem& a, const render::DrawItem& b, bool ids) const;
    // Whether coarser levels of its mesh look the same: not when a shader moves the vertices or does everything itself.
    bool takesLevels(const render::Frame& frame, const render::DrawItem& item) const;
    // Null when the pipeline is not there yet: in a rehearsal, and for what was never drawn if that is to be left out.
    Result<gpu::PipelineHandle> pipeline(const std::string& name, detail::Kind kind, const render::MaterialData& mat,
                                         gpu::Format format, bool unlit, render::Topology topology,
                                         const std::string& activeFog, std::uint32_t samples, std::optional<gpu::Format> depthFormat,
                                         const detail::SceneOutput* output = nullptr, bool leaveOut = false);
    bool drawnBefore(const detail::PipelineKey& key) const;  // The same look of a material, in whatever pass.
    // Asks for what these materials need in the known passes.
    void expect(std::span<const render::MaterialData* const> wanted);
    Result<gpu::PipelineHandle> skyPipeline(const std::string& name, gpu::Format format, gpu::Format depth, std::uint32_t samples);
    Result<gpu::PipelineHandle> effectPipeline(const std::string& name, gpu::Format format);
    Result<gpu::PipelineHandle> clusterPipeline();
    Result<std::array<gpu::PipelineHandle, 3>> cullPipelines();
    Result<detail::PackedMaterials> packMaterials(const render::Frame& frame, std::uint32_t extraBufferSlot);
    void reconcileSlots(const render::Frame& frame);
    Result<std::span<const std::uint32_t>> updateScene(const render::Frame& frame, gpu::CommandList& list, Stats& stats);
};
}
