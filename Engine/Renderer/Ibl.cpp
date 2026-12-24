#include "CustomPasses.hpp"
#include "Ibl.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <span>

namespace haniya::renderer::detail {
namespace {

struct IblPush {
    std::uint32_t dst[6]{};
    std::uint32_t src = 0, sampler = 0, size = 0;
    float roughness = 0.0f;
    std::uint32_t envSize = 0, sunIsLight = 0;
};
struct SkyCubePush {
    float eye[4]{0, 0, 0, 0};
    std::uint32_t dst[6]{};
    std::uint32_t size = 0, frame = 0;
};
static_assert(sizeof(IblPush) == 48 && sizeof(SkyCubePush) == 48);

std::uint32_t canonBits(float f) noexcept {
    if (f == 0.0f) f = 0.0f;
    return std::bit_cast<std::uint32_t>(f);
}

bool isPow2InRange(std::uint32_t v, std::uint32_t lo, std::uint32_t hi) noexcept {
    return v >= lo && v <= hi && std::has_single_bit(v);
}

}  // namespace

IblState::~IblState() {
    if (!device) return;
    for (auto t : {envCube, irradianceCube, prefilterCube, brdfLut})
        if (t) device->destroy(t);
    if (iblSampler) device->destroy(iblSampler);
}

Status IblState::pipe(Materials::Impl& materials, Pipe& dst, const char* entry) {
    if (dst) return {};
    const auto* e = materials.ibl.find(entry);
    if (!e) return Error{ErrorCode::MissingInput, std::string("shader.ibl.") + entry, "missing IBL shader entry"};
    dst = pipes->store->want(gpu::ComputePipelineDesc{{e->spirv, e->name}, sizeof(IblPush), std::string("ibl ") + entry});
    return {};
}

Result<GraphTexture> IblState::brdf(PassGraph& graph, gpu::CommandList& list, Materials::Impl& materials, EnvGpu& envOut, Stats& stats) {
    if (pendingBrdf) {
        const auto state = pendingBrdf->load(std::memory_order_acquire);
        if (state == gpu::SubmissionState::Submitted) pendingBrdf.reset();
        else if (state == gpu::SubmissionState::Abandoned || pendingBrdf != list.submissionState()) brdfReady = false, pendingBrdf.reset();
    }
    if (!brdfLut) {
        HANIYA_TRY(t, device->createTexture({128, 128, gpu::Format::RGBA16Float, gpu::Sampled | gpu::StorageImage, "ibl brdf lut"}));
        brdfLut = t;
        brdfReady = false;
    }
    HANIYA_TRY(slot, device->bindless(brdfLut));
    envOut.iblSlots[2] = slot;
    envOut.iblSlots[3] = iblSamplerSlot;
    const auto table = graph.importTexture(brdfLut, "ibl.brdfLut");
    if (brdfReady) return table;
    if (auto e = pipe(materials, brdfPipe, "brdfLutMain")) return *e;
    HANIYA_TRY(storage, device->storageBindless(brdfLut, 0, 0));
    brdfReady = true;
    pendingBrdf = list.submissionState();
    PassNode node;
    node.name = "ibl.brdf";
    node.isGraphics = false;
    node.hasSideEffects = true;
    node.textures = {{table, GraphAccess::StorageWrite}};
    node.run = [this, storage, &stats](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipeline, pipes->handle(brdfPipe));
        l.setPipeline(pipeline);
        IblPush pc{};
        pc.dst[0] = storage;
        pc.size = 128;
        l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        l.dispatch(16, 16, 1);
        ++stats.dispatches;
        return {};
    };
    graph.addPass(std::move(node));
    return table;
}

Result<std::vector<GraphTexture>> IblState::prepare(
    PassGraph& graph, gpu::CommandList& list, Materials::Impl& materials,
    const Atmosphere& atm, const render::Frame& frame, const SkyParamsGpu& skyParams, gpu::BufferHandle skyParamsBuf,
    const std::string& activeSky, gpu::TextureHandle skyCube, const BakedLight& baked, const std::vector<std::uint64_t>& skySeen, const PackedPass& skyReads, const render::Vec3& ambient, std::uint32_t frameBufSlot,
    EnvGpu& envOut, Stats& stats) {
    if (!atm.ibl.enabled || atm.ibl.intensity == 0.0f)
        return std::vector<GraphTexture>{};
    if (!isPow2InRange(atm.ibl.envSize, 16, 1024))
        return Error{ErrorCode::OutOfRange, "atmosphere.ibl.envSize", "envSize must be a power of 2 in 16..1024"};
    if (!isPow2InRange(atm.ibl.irradianceSize, 8, 256))
        return Error{ErrorCode::OutOfRange, "atmosphere.ibl.irradianceSize", "irradianceSize must be a power of 2 in 8..256"};
    if (!isPow2InRange(atm.ibl.prefilterSize, 16, 1024))
        return Error{ErrorCode::OutOfRange, "atmosphere.ibl.prefilterSize", "prefilterSize must be a power of 2 in 16..1024"};

    const bool useCustomSky = !activeSky.empty();
    if (!useCustomSky && !skyCube && !baked.irradiance.texture && atm.sky.mode == SkyMode::None)
        return std::vector<GraphTexture>{};

    if (!iblSampler) {
        HANIYA_TRY(s, device->createSampler({gpu::Filter::Linear, gpu::Filter::Linear, gpu::AddressMode::Clamp, 1.0f, "ibl sampler"}));
        iblSampler = s;
        HANIYA_TRY(slot, device->bindless(iblSampler));
        iblSamplerSlot = slot;
    }
    list.use(iblSampler);
    HANIYA_TRY(gBrdf, brdf(graph, list, materials, envOut, stats));
    if (baked.irradiance.texture) {
        envOut.iblSlots[0] = baked.irradiance.slot;
        envOut.iblSlots[1] = baked.reflections.slot;
        envOut.iblFog0[0] = atm.ibl.intensity * atm.sky.exposure;
        envOut.iblFog0[1] = float(std::min(5u, std::uint32_t(std::bit_width(baked.reflections.size))) - 1);
        return std::vector{graph.importTexture(baked.irradiance.texture, "ibl.irradiance"), graph.importTexture(baked.reflections.texture, "ibl.reflections"), gBrdf};
    }
    for (const auto& [handle, entry] : {std::pair{&envSkyPipe, "envSkyMain"}, {&envMipPipe, "envMipMain"}, {&irrPipe, "irradianceMain"}, {&prefPipe, "prefilterMain"}})
        if (auto e = pipe(materials, *handle, entry)) return *e;

    Pipe customSkyPipe;
    std::uint64_t skyGen = 0;
    if (useCustomSky) {
        skyGen = materials.entries.at(activeSky).generation;
        const auto pkey = std::pair{activeSky, skyGen};
        if (auto it = customSkyPipes.find(pkey); it != customSkyPipes.end()) {
            customSkyPipe = it->second;
        } else {
            for (auto pit = customSkyPipes.begin(); pit != customSkyPipes.end();) {
                if (pit->first.first == activeSky && pit->first.second != skyGen) {
                    pipes->store->forget(pit->second);
                    pit = customSkyPipes.erase(pit);
                } else {
                    ++pit;
                }
            }
            HANIYA_TRY(compiled, materials.skyCube(activeSky));
            const auto* entry = compiled->find("envCustomSkyMain");
            if (!entry) return Error{ErrorCode::MissingInput, "shader." + activeSky, "missing envCustomSkyMain"};
            customSkyPipe = pipes->store->want(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(SkyCubePush), "ibl sky " + activeSky});
            customSkyPipes.emplace(pkey, customSkyPipe);
        }
    }

    if (pendingBuild) {
        const auto state = pendingBuild->load(std::memory_order_acquire);
        if (state == gpu::SubmissionState::Submitted) {
            pendingBuild.reset();
        } else if (state == gpu::SubmissionState::Abandoned || pendingBuild != list.submissionState()) {
            hasKey = false;
            pendingBuild.reset();
        }
    }

    IblKey nextKey;
    nextKey.customSky = useCustomSky;
    nextKey.skyShaderName = useCustomSky ? activeSky : std::string{};
    nextKey.skyShaderGen = skyGen;
    nextKey.skyInputs = skySeen;
    const auto put = [](std::uint32_t (&dst)[3], const float* src) {
        for (int i = 0; i < 3; ++i) dst[i] = canonBits(src[i]);
    };
    const auto sun = std::find_if(frame.lights.begin(), frame.lights.end(),
                                  [](const auto& l) { return l.light.kind == render::LightKind::Directional; });
    if (useCustomSky) {
        // sky() sees the frame's own light and ambient through EnvContext, never Atmosphere::sky.
        nextKey.sunIsLight = sun != frame.lights.end();
        if (nextKey.sunIsLight) {
            const auto colour = sun->light.color * sun->light.intensity;
            put(nextKey.sunDir, &sun->direction.x);
            put(nextKey.sunColor, &colour.x);
        }
        put(nextKey.ambient, &ambient.x);
    } else {
        // Only a sun taken whole from the light is already in the picture as that light's highlight.
        nextKey.sunIsLight = sun != frame.lights.end() && !atm.sky.sunDirection && !atm.sky.sunColor;
        nextKey.cube = std::uint64_t{skyCube.generation} << 32 | skyCube.index;
        nextKey.mode = atm.sky.mode;
        put(nextKey.zenith, skyParams.zenith);
        put(nextKey.horizon, skyParams.horizon);
        put(nextKey.ground, skyParams.ground);
        put(nextKey.sunDir, skyParams.sunDir);
        put(nextKey.sunColor, skyParams.sunColor);
        nextKey.sunIntensity = nextKey.sunIsLight ? 0u : canonBits(skyParams.zenith[3]);
        nextKey.skyExposure = canonBits(skyParams.horizon[3]);
    }
    nextKey.envSize = atm.ibl.envSize;
    nextKey.irradianceSize = atm.ibl.irradianceSize;
    nextKey.prefilterSize = atm.ibl.prefilterSize;
    nextKey.version = atm.ibl.version;

    const auto envMips = static_cast<std::uint32_t>(std::bit_width(atm.ibl.envSize));
    const std::uint32_t wantMips = std::min(5u, static_cast<std::uint32_t>(std::bit_width(atm.ibl.prefilterSize)));
    auto recreateCube = [&](gpu::TextureHandle& h, std::uint32_t& curSize, std::uint32_t wantSize, std::uint32_t mips, const char* label) -> Status {
        if (h && curSize == wantSize) return {};
        if (h) device->destroy(h);
        h = {};
        gpu::TextureDesc d{wantSize, wantSize, gpu::Format::RGBA16Float, gpu::Sampled | gpu::StorageImage, label, mips, gpu::TextureDimension::Cube, 6};
        HANIYA_TRY(created, device->createTexture(d));
        h = created;
        curSize = wantSize;
        hasKey = false;
        return {};
    };
    if (auto e = recreateCube(envCube, envSize, atm.ibl.envSize, envMips, "ibl env")) return *e;
    if (auto e = recreateCube(irradianceCube, irrSize, atm.ibl.irradianceSize, 1, "ibl irradiance")) return *e;
    if (auto e = recreateCube(prefilterCube, prefSize, atm.ibl.prefilterSize, wantMips, "ibl prefilter")) return *e;
    prefMips = wantMips;

    HANIYA_TRY(irrSlot, device->bindless(irradianceCube));
    HANIYA_TRY(prefSlot, device->bindless(prefilterCube));
    HANIYA_TRY(envSlot, device->bindless(envCube));
    envOut.iblSlots[0] = irrSlot;
    envOut.iblSlots[1] = prefSlot;
    envOut.iblFog0[0] = atm.ibl.intensity;
    envOut.iblFog0[1] = prefMips > 1 ? static_cast<float>(prefMips - 1) : 0.0f;

    const GraphTexture gIrr = graph.importTexture(irradianceCube, "ibl.irradiance");
    const GraphTexture gPref = graph.importTexture(prefilterCube, "ibl.prefilter");
    const std::vector<GraphTexture> sceneReads{gIrr, gPref, gBrdf};

    const bool needRebuild = !hasKey || key != nextKey;
    if (!needRebuild)
        return sceneReads;

    // Pre-allocate all storage bindless slots before recording.
    std::array<std::uint32_t, 6> irrStorage{};
    std::vector<std::array<std::uint32_t, 6>> envStorage(envMips), prefStorage(prefMips);
    for (std::uint32_t f = 0; f < 6; ++f) {
        HANIYA_TRY(is, device->storageBindless(irradianceCube, 0, f));
        irrStorage[f] = is;
        for (std::uint32_t m = 0; m < envMips; ++m) {
            HANIYA_TRY(es, device->storageBindless(envCube, m, f));
            envStorage[m][f] = es;
        }
        for (std::uint32_t m = 0; m < prefMips; ++m) {
            HANIYA_TRY(ps, device->storageBindless(prefilterCube, m, f));
            prefStorage[m][f] = ps;
        }
    }
    std::uint32_t skyParamsSlot = 0;
    if (!useCustomSky) {
        HANIYA_TRY(sp, device->bindless(skyParamsBuf));
        skyParamsSlot = sp;
    }

    stats.iblRebuilds = 1;
    key = nextKey;
    hasKey = true;
    pendingBuild = list.submissionState();

    PassNode node;
    node.name = "ibl";
    node.isGraphics = false;
    node.hasSideEffects = true;
    node.textures = {{gIrr, GraphAccess::StorageWrite}, {gPref, GraphAccess::StorageWrite}};
    node.textures.insert(node.textures.end(), skyReads.texAccesses.begin(), skyReads.texAccesses.end());
    node.buffers = skyReads.bufAccesses;
    if (skyCube) node.textures.push_back({graph.importTexture(skyCube, "atmosphere.sky"), GraphAccess::Sampled});
    node.run = [this, useCustomSky, customSkyPipe, envSlot, skyParamsSlot, frameBufSlot,
                sunIsLight = nextKey.sunIsLight, envStorage = std::move(envStorage), irrStorage,
                prefStorage = std::move(prefStorage), &stats](gpu::CommandList& l) -> Status {
        HANIYA_TRY(sky, pipes->handle(useCustomSky ? customSkyPipe : envSkyPipe));
        HANIYA_TRY(smaller, pipes->handle(envMipPipe));
        HANIYA_TRY(irradiance, pipes->handle(irrPipe));
        HANIYA_TRY(reflections, pipes->handle(prefPipe));
        l.useStorage(envCube);
        l.setPipeline(sky);
        if (useCustomSky) {
            SkyCubePush pc{};
            for (int f = 0; f < 6; ++f) pc.dst[f] = envStorage[0][f];
            pc.size = envSize;
            pc.frame = frameBufSlot;
            l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        } else {
            IblPush pc{};
            for (int f = 0; f < 6; ++f) pc.dst[f] = envStorage[0][f];
            pc.src = skyParamsSlot;
            pc.size = envSize;
            pc.sunIsLight = sunIsLight;
            l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        }
        l.dispatch((envSize + 7) / 8, (envSize + 7) / 8, 6);
        ++stats.dispatches;
        l.setPipeline(smaller);
        for (std::size_t m = 1; m < envStorage.size(); ++m) {
            l.barrier();
            for (int f = 0; f < 6; ++f) {
                IblPush pc{};
                pc.dst[0] = envStorage[m][f];
                pc.src = envStorage[m - 1][f];
                pc.size = envSize >> m;
                l.pushConstants(std::as_bytes(std::span(&pc, 1)));
                l.dispatch((pc.size + 7) / 8, (pc.size + 7) / 8, 1);
                ++stats.dispatches;
            }
        }
        l.use(envCube);  // GENERAL -> SHADER_READ_ONLY_OPTIMAL

        l.setPipeline(irradiance);
        {
            IblPush pc{};
            for (int f = 0; f < 6; ++f) pc.dst[f] = irrStorage[f];
            pc.src = envSlot;
            pc.sampler = iblSamplerSlot;
            pc.size = irrSize;
            pc.envSize = envSize;
            l.pushConstants(std::as_bytes(std::span(&pc, 1)));
            l.dispatch((irrSize + 7) / 8, (irrSize + 7) / 8, 6);
            ++stats.dispatches;
        }
        l.setPipeline(reflections);
        for (std::uint32_t m = 0; m < prefMips; ++m) {
            const std::uint32_t mSize = std::max(1u, prefSize >> m);
            IblPush pc{};
            for (int f = 0; f < 6; ++f) pc.dst[f] = prefStorage[m][f];
            pc.src = envSlot;
            pc.sampler = iblSamplerSlot;
            pc.size = mSize;
            pc.envSize = envSize;
            pc.roughness = prefMips > 1 ? static_cast<float>(m) / static_cast<float>(prefMips - 1) : 0.0f;
            l.pushConstants(std::as_bytes(std::span(&pc, 1)));
            l.dispatch((mSize + 7) / 8, (mSize + 7) / 8, 6);
            ++stats.dispatches;
        }
        return {};
    };
    graph.addPass(std::move(node));
    return sceneReads;
}

}  // namespace haniya::renderer::detail
