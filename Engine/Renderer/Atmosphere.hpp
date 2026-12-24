#pragma once
// Default procedural sky, bloom pyramid, tone mapping (AgX/ACESFilmic/Neutral/None), and 1D/3D LUT grading.
#include "PassGraph.hpp"
#include "RendererInternal.hpp"

#include <cstdint>
#include <map>
#include <utility>

namespace haniya::renderer::detail {

struct ResolvedLut {
    gpu::TextureHandle texture;
    std::uint32_t slot = noTexture;
    std::uint32_t size = 0;   // 0 = 1D, >= 2 = 3D strip N
    std::uint32_t width = 0;
};

struct ResolvedCube {
    gpu::TextureHandle texture;
    std::uint32_t slot = noTexture, sampler = noTexture, size = 0;
};

// What a full-screen copy does to the colour it writes. Same numbers as in AtmosphereShaders.hpp.
enum class Curve : std::uint32_t { None, Gamma22, ToSrgb, FromSrgb };

struct AtmosphereState {
    gpu::Device* device = nullptr;
    Pipelines* pipes = nullptr;
    using Pipes = std::map<std::tuple<gpu::Format, std::optional<gpu::Format>, std::uint32_t>, Pipe>;  // by formats and samples
    Pipes skyPipes;
    Pipes bloomDownPipes;
    Pipes bloomUpPipes;
    Pipes tonemapPipes;

    AtmosphereState(gpu::Device& d, Pipelines& p) : device(&d), pipes(&p) {}

    static Status validate(const Atmosphere& atm);
    static SkyParamsGpu resolveSkyParams(const Atmosphere& atm, const render::Frame& frame);
    static Result<ResolvedLut> resolveLut(gpu::Device& dev, GpuDevice::Impl& objects, render::DeviceCache& cache,
                                          const render::Frame& frame, const Options& options);
    static Result<ResolvedCube> resolveCube(gpu::Device& dev, GpuDevice::Impl& objects, render::DeviceCache& cache, const render::Frame& frame,
                                            const Options& options, render::TextureHandle texture, const char* path);

    Result<gpu::PipelineHandle> getPipe(Pipes& table, Materials::Impl& materials,
                                        const char* fragName, gpu::Format format, std::optional<gpu::Format> depth, std::uint32_t samples = 1);
    Status drawDefaultSky(gpu::CommandList& list, Materials::Impl& materials, gpu::Format format, gpu::Format depth, std::uint32_t samples,
                          const render::ViewItem& view, float aspect, std::array<float, 2> jitter, std::uint32_t skyParamsSlot,
                          bool encode, Stats& stats);
    // Adds bloom pyramid (when enabled & intensity > 0) and tonemap pass writing `dstImage`.
    Result<std::string> addPostPasses(PassGraph& graph, Materials::Impl& materials,
                                      std::uint32_t width, std::uint32_t height,
                                      GraphTexture srcColor, GraphTexture dstImage, gpu::Format dstFormat,
                                      Curve curve, std::uint32_t linearSamplerSlot,
                                      const Atmosphere& atm, const ResolvedLut& lut,
                                      const std::vector<std::string>& afterPasses, Stats& stats);
    // Fills the open pass with the texels of a same-sized image.
    Status drawCopy(gpu::CommandList& list, Materials::Impl& materials, gpu::TextureHandle source,
                    gpu::Format format, Curve curve, Stats& stats);
    // Simple blit pass (ToneMap::None, exposure 1, no bloom/lut) when an AfterPost pass needs to copy to finalImage.
    Status addBlitPass(PassGraph& graph, Materials::Impl& materials,
                       GraphTexture srcColor, GraphTexture dstImage, gpu::Format dstFormat,
                       Curve curve, const std::vector<std::string>& afterPasses, Stats& stats);
};

}  // namespace haniya::renderer::detail
