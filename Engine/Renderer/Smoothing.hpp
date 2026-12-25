#pragma once
// Antialiasing and scaling of the 3D image: the pipelines of SmoothingShaders.hpp, and what temporal
// accumulation keeps from one frame to the next.
#include "PassGraph.hpp"
#include "RendererInternal.hpp"

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace haniya::renderer::detail {

struct SmoothingPush {
    float past[4][4]{};
    std::uint32_t image = noTexture, depth = noTexture, motion = noTexture, pastImage = noTexture, pastState = noTexture, sampler = 0;
    std::uint32_t flags = 0;
    float near = 0;
    float rect[4]{};
    float jitter[2]{};
    float far = 1, frames = 1;
};
static_assert(sizeof(SmoothingPush) == 128);

struct MotionViewGpu {
    float now[4][4], past[4][4];
    float eye[4];
    float time;
    std::uint32_t tick, instances, extra;
    float near, far;
    std::uint32_t orthographic, pad;
};
static_assert(sizeof(MotionViewGpu) == 176);

// Transform rows and instance parameters of one slot; all-zero rows say it was not drawn.
struct PastInstance {
    float rows[3][4]{};
    float params[4]{};
};

struct SmoothingState {
    static constexpr std::uint32_t frames = 16;  // jitter positions, and the longest average

    gpu::Device* device;
    Pipelines* pipes;
    std::map<std::tuple<std::string, std::vector<gpu::Format>, std::optional<gpu::Format>, std::uint32_t>, Pipe> pipelines;

    // History images, written and read in turn.
    std::array<gpu::TextureHandle, 2> colour{}, state{};
    std::uint32_t width = 0, height = 0, turn = 0, draws = 0;

    struct View {
        world::EntityHandle camera;
        Rect rect;
        float rows[4][4];  // without jitter
        render::Vec3 eye;
    };
    std::vector<View> views;  // of the previous draw; empty without history
    float time = 0;
    std::uint32_t tick = 0;
    // Previous uniforms of materials with a vertex hook: shader generation and packed bytes.
    std::map<std::uint64_t, std::pair<std::uint64_t, std::vector<std::byte>>> uniforms;

    struct Mesh {
        std::uint64_t key = 0, version = 0;
        std::shared_ptr<const render::MeshData> data;
    };
    std::vector<Mesh> meshes;  // of the previous draw
    struct Posed {
        world::EntityHandle entity;  // with the mesh
        render::MeshHandle mesh;
        std::shared_ptr<const render::PoseData> data;
    };
    std::vector<Posed> poses;  // likewise

    gpu::BufferHandle past;
    std::uint32_t pastSlot = 0, capacity = 0;
    std::vector<PastInstance> drawn, stored;  // by slot: as last drawn, as held by `past`
    std::vector<std::uint32_t> recent;        // slots that moved in the previous draw
    std::vector<std::uint32_t> changed, fresh;  // since that draw: rewritten, given to another item
    std::uint64_t snapshot = 0;               // the frame of that draw
    std::unordered_set<std::uint64_t> withMotion;  // pipelines of the scene whose motion pipeline is ready as well
    std::vector<bool> moving;                 // slots whose previous transform differs from the current one

    SmoothingState(gpu::Device& d, Pipelines& p) : device(&d), pipes(&p) {}
    ~SmoothingState();
    Result<gpu::PipelineHandle> pipeline(const Materials::Impl& materials, const char* fragment, std::vector<gpu::Format> colours,
                                         std::optional<gpu::Format> depth = {}, std::uint32_t samples = 1);
    Status resize(std::uint32_t w, std::uint32_t h);
    void forget();  // every history starts over
    static std::array<float, 2> jitter(std::uint32_t draw);  // pixels, -0.5..0.5
};

struct TemporalView {
    Rect rect;
    SmoothingPush push;  // reprojection, flags, lens, rect and jitter; the images follow in the pass
};

// Fills the open pass, or its viewport, with one of the full-screen fragment shaders.
Status drawFull(gpu::CommandList& list, gpu::PipelineHandle pipeline, const SmoothingPush& push, Stats& stats);

}  // namespace haniya::renderer::detail
