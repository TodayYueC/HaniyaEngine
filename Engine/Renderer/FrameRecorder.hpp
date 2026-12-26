#pragma once
// Records one frame: Renderer::Impl owns what outlives it, this owns what does not. The stages live
// in ViewPlan.cpp (what each view draws), FrameUpload.cpp (frame data, culling, light clusters),
// SceneDraw.cpp (draw calls) and FrameRecorder.cpp (order of the stages and passes).
#include "CustomPasses.hpp"
#include "LampShadows.hpp"
#include "RendererInternal.hpp"
#include "Smoothing.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <span>

namespace haniya::renderer::detail {

bool castsShadows(const render::Light& light);  // Dark lamps do not.
bool allUnlit(const render::Frame& frame);  // Such frames can do with simpler pipelines.

struct FrameRecorder {
    using Work = Renderer::Impl::Work;
    enum class Which { All, ThreeD, Canvas, Shadow, Lamps, Offscreen, Motion };
    // The open pass that draw calls go into.
    struct PassShape {
        gpu::Format format;
        bool encode = false;  // shaders gamma-encode
        std::uint32_t samples = 1;
        std::optional<gpu::Format> depth{};
        render::SceneQueue queue = render::SceneQueue::All;
        Background background = Background::Draw;
        bool sky = true, keepDepth = false;
        const SceneOutput* output = nullptr;
        std::uint32_t inputs = 0;
    };

    Renderer::Impl& impl;
    const render::Frame& frame;
    gpu::CommandList& list;
    const gpu::TextureHandle target;
    const Options& options;
    const bool ids;
    gpu::Device* const device = impl.device;
    Materials::Impl* const materials = impl.materials;

    FrameRecorder(Renderer::Impl& i, const render::Frame& f, gpu::CommandList& l, gpu::TextureHandle t, const Options& o, bool idPass)
        : impl(i), frame(f), list(l), target(t), options(o), ids(idPass) {}
    Result<Stats> run();

private:
    // Target and shaders.
    gpu::TextureDesc desc;
    std::uint32_t width = 0, height = 0;  // of the 3D image; the canvas and ids keep the target's size
    std::uint32_t samples = 1;
    bool temporal = false, repeated = false;
    std::array<float, 2> jitterPixels{};
    Renderer::Impl::Depth* depth = nullptr;
    std::string activeSky, activeFog;
    std::vector<std::string> effects;
    bool useM2C = false, hasDefaultSky = false, unlit = false;
    bool unorm = false;  // shaders gamma-encode for the target
    Stats stats;
    std::vector<const GpuDevice::Impl::Object*> meshes;  // by DrawItem::meshIndex
    PackedMaterials packed;
    std::span<const std::uint32_t> itemSlots;

    // Views to draw: the first workCount plans, some kept from the last frame.
    std::deque<Work>& works = impl.plans[ids ? 1 : 0];
    std::size_t workCount = 0;
    std::vector<render::ViewItem> offscreenViews;
    const Work* mainView = nullptr;
    std::vector<ShadowGpu> shadows;
    std::map<std::uint32_t, std::uint32_t> shadowsOf;  // By light of the frame: 1 + the first of its maps.
    std::uint32_t cascadeWidth = 0, cascadeHeight = 0;  // Of the texture with the cascades; 0 without any.
    gpu::TextureHandle lampAtlas{};

    // Frame data on the GPU.
    Header header{};
    SkyParamsGpu skyParams{};
    gpu::BufferHandle skyParamsBuf{};
    gpu::TextureHandle skyCube{};  // Of a sky that is a texture.
    std::vector<std::uint32_t> lightOrder;  // directional lights first
    Constants constants{};
    PassGraph graph;  // M2-C passes; IBL adds its own while the frame data is uploaded
    std::vector<GraphTexture> iblReads;
    PackedPass skyReads;
    gpu::BufferHandle fogInputs{};
    std::uint32_t canvasFrame = 0;  // like constants.frame, with the target's size

    // The previous frame, for temporal accumulation.
    std::vector<TemporalView> temporalViews;
    std::uint32_t motionSlot = noTexture;
    bool motionAnything = false;
    std::uint64_t poseBytes = 0;
    std::vector<std::shared_ptr<const render::PoseData>> pastPoses;  // by Frame::poses, where it was another one
    std::vector<std::uint32_t> pastMeshes;  // by mesh of the frame: a buffer of positions, or noTexture

    using Clock = std::chrono::steady_clock;
    Clock::time_point phaseStart;
    // Ends one CPU interval of Stats and starts the next at the same instant.
    void finishPhase(double& ms);

    Status prepareTarget();
    void resolveShaders();
    Status resolveMeshes();
    void placePoses();     // Bend.cpp
    Status uploadPoses();  // also what is left of the previous frame's

    // Earlier draws into this list may still read a dropped plan, so the list frees its buffers.
    void retire(Work& w);
    Work& acquire(bool canvas, bool shadow, std::uint32_t layers, bool allowReuse, bool offscreen = false,
                  std::size_t offscreenIdx = 0);
    void emitView(Work& w, const render::ViewItem& view, bool canvas, bool jitter);
    void emitCasters(Work& w, std::span<const std::uint32_t> items, std::uint32_t view);
    // Ends the batch that began at the record `first`, and adds the coarser levels of its mesh.
    void closeBatch(Work& w, std::uint32_t source, std::uint32_t first, Kind kind, bool glyphs, bool leveled);
    Status planViews();
    Status planCascades();
    Status planLamps();  // LampShadows.cpp
    Status drawLamps(std::size_t count, const std::function<std::pair<std::uint32_t, LampShadows::Lamp*>(std::size_t)>& at);
    std::uint64_t lookOf(std::uint32_t item) const;
    Status drawLampMaps(gpu::CommandList& l);
    bool lampsToDraw() const { return workCount && !works[workCount - 1].faces.empty(); }

    Status beginTemporal();
    Status uploadPast();
    Status uploadMotion();
    Status uploadPastMeshes();
    bool movesOnItsOwn(const Work& w, std::size_t batch) const;

    std::uint32_t slotOf(gpu::BufferHandle b) const { return std::get<std::uint32_t>(device->bindless(b)); }
    // A device buffer that belongs to the list, which destroys it once it has run.
    Result<gpu::BufferHandle> transient(std::span<const std::byte> data, std::uint64_t size, std::uint32_t usage, const char* label);
    void fillHeader();
    // What the sky and fog shaders declare; the fog may name targets, which have no texture yet.
    Result<std::vector<std::uint64_t>> uploadSceneInputs();
    Status uploadFrame();
    Status uploadPlan(Work& w);
    Status cull();
    Status cluster();

    // The clear colour is what the target shows in the end; a pass that writes linear colour gets it decoded.
    std::array<float, 4> clearOf(bool linear) const;
    Status drawSky(gpu::CommandList& l, const Work& w, const PassShape& pass);
    std::uint32_t drawnTogether(const Work& w, std::size_t b, std::size_t end, const std::string& shader, Kind kind, bool motion) const;
    // Records the chosen views into the open pass.
    Status drawWorks(gpu::CommandList& l, Which which, const PassShape& pass, std::array<float, 4> clear,
                     std::uint32_t shadowMap, std::size_t offscreenIdx = SIZE_MAX);

    void recordReads();  // Reads.cpp

    bool hasCanvas() const;
    Result<std::vector<std::string>> recordPipeline();
    Result<std::vector<std::string>> recordBasic();
};

}  // namespace haniya::renderer::detail
