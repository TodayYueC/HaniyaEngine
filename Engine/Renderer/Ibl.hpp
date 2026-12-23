#pragma once
// Dirty-key cached IBL cubemap / irradiance / GGX prefilter / BRDF LUT state for Renderer::Impl.
#include "PassGraph.hpp"
#include "RendererInternal.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>

namespace haniya::renderer::detail {

// What the cubemaps are rebuilt for. Fields the chosen sky does not read stay zero. A custom sky that reads
// env.time, or a texture or buffer that a shader fills, is not followed: raise ibl.version whenever its
// reflections should catch up.
struct IblKey {
    bool customSky = false;
    std::string skyShaderName;
    std::uint64_t skyShaderGen = 0;
    std::vector<std::uint64_t> skyInputs;
    SkyMode mode = SkyMode::RayleighMie;
    std::uint32_t zenith[3]{};
    std::uint32_t horizon[3]{};
    std::uint32_t ground[3]{};
    std::uint32_t sunDir[3]{};
    std::uint32_t sunColor[3]{};
    std::uint32_t sunIntensity = 0;
    std::uint32_t skyExposure = 0;
    std::uint32_t ambient[3]{};
    bool sunIsLight = false;
    std::uint32_t envSize = 0;
    std::uint32_t irradianceSize = 0;
    std::uint32_t prefilterSize = 0;
    std::uint32_t version = 0;
    bool operator==(const IblKey&) const = default;
};

struct PackedPass;

struct IblState {
    gpu::Device* device = nullptr;
    gpu::TextureHandle envCube, irradianceCube, prefilterCube, brdfLut;
    gpu::SamplerHandle iblSampler;
    std::uint32_t iblSamplerSlot = 0;
    std::uint32_t envSize = 0, irrSize = 0, prefSize = 0, prefMips = 0;
    gpu::PipelineHandle envSkyPipe, envMipPipe, irrPipe, prefPipe, brdfPipe;
    std::map<std::pair<std::string, std::uint64_t>, gpu::PipelineHandle> customSkyPipes;
    bool brdfReady = false;
    bool hasKey = false;
    IblKey key;
    std::shared_ptr<const std::atomic<gpu::SubmissionState>> pendingBuild;

    explicit IblState(gpu::Device& d) : device(&d) {}
    ~IblState();

    // Validates IBL settings, populates header.env IBL fields, and adds an "ibl" compute pass if dirty.
    // The sun's disc is left out of the built-in sky when its direction and colour both come from a
    // directional light, which gives the highlight itself.
    // Returns the imported textures that the scene pass should declare as Sampled reads.
    Result<std::vector<GraphTexture>> prepare(
        PassGraph& graph, gpu::CommandList& list, Materials::Impl& materials,
        const Atmosphere& atm, const render::Frame& frame, const SkyParamsGpu& skyParams, gpu::BufferHandle skyParamsBuf,
        const std::string& activeSky, const std::vector<std::uint64_t>& skySeen, const PackedPass& skyReads, const render::Vec3& ambient, std::uint32_t frameBufSlot,
        EnvGpu& envOut, Stats& stats);
};

}  // namespace haniya::renderer::detail
