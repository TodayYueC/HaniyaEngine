#include "Atmosphere.hpp"
#include "ViewMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::renderer::detail {
namespace {

struct AtmPush {
    float v0[4]{};
    float v1[4]{};
    float v2[4]{};
    std::uint32_t u[8]{};
};
static_assert(sizeof(AtmPush) == 80);

render::Vec3 normOr(render::Vec3 v, render::Vec3 fallback) noexcept {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return len > 1e-6f ? render::Vec3{v.x / len, v.y / len, v.z / len} : fallback;
}

bool finiteVec3(const render::Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

}  // namespace

AtmosphereState::~AtmosphereState() {
    if (!device) return;
    for (auto* table : {&skyPipes, &bloomDownPipes, &bloomUpPipes, &tonemapPipes})
        for (auto& [k, p] : *table)
            device->destroy(p);
}

Status AtmosphereState::validate(const Atmosphere& a) {
    if (!std::isfinite(a.exposure) || a.exposure < 0.0f)
        return Error{ErrorCode::InvalidValue, "atmosphere.exposure", "exposure must be finite and >= 0"};
    if (!std::isfinite(a.bloom.threshold) || a.bloom.threshold < 0.0f ||
        !std::isfinite(a.bloom.softKnee) || a.bloom.softKnee < 0.0f ||
        !std::isfinite(a.bloom.intensity) || a.bloom.intensity < 0.0f)
        return Error{ErrorCode::InvalidValue, "atmosphere.bloom", "bloom parameters must be finite and >= 0"};
    if (!std::isfinite(a.fog.density) || a.fog.density < 0.0f ||
        !std::isfinite(a.fog.start) || !std::isfinite(a.fog.end) ||
        !std::isfinite(a.fog.height) || !std::isfinite(a.fog.heightFalloff) || a.fog.heightFalloff < 0.0f ||
        !std::isfinite(a.fog.sunScatter) || a.fog.sunScatter < 0.0f || !finiteVec3(a.fog.color) || !finiteVec3(a.fog.sunColor))
        return Error{ErrorCode::InvalidValue, "atmosphere.fog", "fog parameters must be finite; density, heightFalloff and sunScatter must be >= 0"};
    if (!finiteVec3(a.sky.zenith) || !finiteVec3(a.sky.horizon) || !finiteVec3(a.sky.ground) ||
        !std::isfinite(a.sky.sunIntensity) || a.sky.sunIntensity < 0.0f ||
        !std::isfinite(a.sky.exposure) || a.sky.exposure < 0.0f)
        return Error{ErrorCode::InvalidValue, "atmosphere.sky", "sky parameters must be finite"};
    if (a.sky.sunDirection && !finiteVec3(*a.sky.sunDirection))
        return Error{ErrorCode::InvalidValue, "atmosphere.sky.sunDirection", "sun direction must be finite"};
    if (a.sky.sunColor && !finiteVec3(*a.sky.sunColor))
        return Error{ErrorCode::InvalidValue, "atmosphere.sky.sunColor", "sun color must be finite"};
    if (!std::isfinite(a.ibl.intensity) || a.ibl.intensity < 0.0f)
        return Error{ErrorCode::InvalidValue, "atmosphere.ibl.intensity", "IBL intensity must be finite and >= 0"};
    if (!std::isfinite(a.lut.intensity) || a.lut.intensity < 0.0f || a.lut.intensity > 1.0f)
        return Error{ErrorCode::OutOfRange, "atmosphere.lut.intensity", "LUT intensity must be in [0, 1]"};
    if (a.ibl.enabled && bool(a.ibl.irradiance) != bool(a.ibl.reflections))
        return Error{ErrorCode::MissingInput, a.ibl.irradiance ? "atmosphere.ibl.reflections" : "atmosphere.ibl.irradiance", "irradiance and reflections come together, as defineSky makes them"};
    return {};
}

SkyParamsGpu AtmosphereState::resolveSkyParams(const Atmosphere& atm, const render::Frame& frame) {
    render::Vec3 sunDir = normOr({0.4f, 0.65f, 0.64f}, {0, 1, 0});
    render::Vec3 sunColor{1.0f, 0.94f, 0.82f};
    for (const auto& l : frame.lights) {
        if (l.light.kind == render::LightKind::Directional) {
            sunDir = normOr({-l.direction.x, -l.direction.y, -l.direction.z}, sunDir);
            sunColor = {l.light.color.x * l.light.intensity, l.light.color.y * l.light.intensity,
                        l.light.color.z * l.light.intensity};
            break;
        }
    }
    if (atm.sky.sunDirection) sunDir = normOr(*atm.sky.sunDirection, sunDir);
    if (atm.sky.sunColor) sunColor = *atm.sky.sunColor;

    SkyParamsGpu p{};
    p.zenith[0] = atm.sky.zenith.x; p.zenith[1] = atm.sky.zenith.y; p.zenith[2] = atm.sky.zenith.z;
    p.zenith[3] = atm.sky.sunIntensity;
    p.horizon[0] = atm.sky.horizon.x; p.horizon[1] = atm.sky.horizon.y; p.horizon[2] = atm.sky.horizon.z;
    p.horizon[3] = atm.sky.exposure;
    p.ground[0] = atm.sky.ground.x; p.ground[1] = atm.sky.ground.y; p.ground[2] = atm.sky.ground.z;
    p.ground[3] = atm.sky.mode == SkyMode::Gradient ? 0.0f : 1.0f;
    p.sunDir[0] = sunDir.x; p.sunDir[1] = sunDir.y; p.sunDir[2] = sunDir.z;
    p.sunColor[0] = sunColor.x; p.sunColor[1] = sunColor.y; p.sunColor[2] = sunColor.z;
    return p;
}

namespace {
Result<const GpuDevice::Impl::Object*> uploaded(GpuDevice::Impl& objects, render::DeviceCache& cache, const render::Frame& frame, const Options& options,
                                                render::TextureHandle h, const char* path) {
    if (options.resources) {
        if (auto e = cache.ensureTexture(*options.resources, h, frame.key.frame))
            return *e;
    }
    std::uint64_t objId = 0;
    for (std::size_t i = 0; i < frame.textures.size(); ++i)
        if (frame.textures[i].first == h) {
            objId = cache.object(h, i < frame.textureVersions.size() ? frame.textureVersions[i] : 1u);
            break;
        }
    if (!objId) objId = cache.object(h);
    const auto* obj = objects.find(objId);
    if (!obj || !obj->texture || obj->textureSlot == noTexture)
        return Error{ErrorCode::InvalidValue, path, "the texture is not uploaded or lacks Sampled usage"};
    return obj;
}
}  // namespace

Result<ResolvedCube> AtmosphereState::resolveCube(gpu::Device& dev, GpuDevice::Impl& objects, render::DeviceCache& cache, const render::Frame& frame,
                                                  const Options& options, render::TextureHandle texture, const char* path) {
    HANIYA_TRY(obj, uploaded(objects, cache, frame, options, texture, path));
    HANIYA_TRY(desc, dev.describe(obj->texture));
    if (desc.dimension != gpu::TextureDimension::Cube) return Error{ErrorCode::InvalidValue, path, "expected a cube texture"};
    return ResolvedCube{obj->texture, obj->textureSlot, obj->samplerSlot, desc.width};
}

Result<ResolvedLut> AtmosphereState::resolveLut(gpu::Device& dev, GpuDevice::Impl& objects, render::DeviceCache& cache,
                                                const render::Frame& frame, const Options& options) {
    ResolvedLut out;
    if (!options.atmosphere || !options.atmosphere->lut.texture)
        return out;
    const auto h = options.atmosphere->lut.texture;
    HANIYA_TRY(obj, uploaded(objects, cache, frame, options, h, "atmosphere.lut"));
    HANIYA_TRY(desc, dev.describe(obj->texture));
    if (desc.dimension != gpu::TextureDimension::Tex2D || desc.format == gpu::Format::D32Float)
        return Error{ErrorCode::InvalidValue, "atmosphere.lut", "LUT texture must be a 2D colour texture"};
    if (desc.format == gpu::Format::RGBA8Srgb || desc.format == gpu::Format::BGRA8Srgb)
        return Error{ErrorCode::InvalidValue, "atmosphere.lut", "LUT texture must be linear (srgb = false)"};
    if (desc.height == 1 && desc.width >= 2) {
        out.size = 0;
        out.width = desc.width;
    } else if (desc.height >= 2 && desc.width == desc.height * desc.height) {
        out.size = desc.height;
        out.width = desc.width;
    } else {
        return Error{ErrorCode::InvalidValue, "atmosphere.lut",
                     "LUT dimensions must be Nx1 (1D, N>=2) or N^2xN (3D strip, N>=2), got " +
                         std::to_string(desc.width) + "x" + std::to_string(desc.height)};
    }
    out.texture = obj->texture;
    out.slot = obj->textureSlot;
    return out;
}

Result<gpu::PipelineHandle> AtmosphereState::getPipe(Pipes& table, Materials::Impl& materials,
                                                     const char* fragName, gpu::Format format, std::optional<gpu::Format> depth, std::uint32_t samples) {
    const auto key = std::tuple{format, depth, samples};
    if (auto it = table.find(key); it != table.end())
        return it->second;
    const auto* vs = materials.atmosphere.find("fsVert");
    const auto* fs = materials.atmosphere.find(fragName);
    if (!vs || !fs)
        return Error{ErrorCode::MissingInput, std::string("shader.atmosphere.") + fragName, "missing atmosphere shader"};
    gpu::GraphicsPipelineDesc d;
    d.vertex = {vs->spirv, vs->name};
    d.fragment = {fs->spirv, fs->name};
    d.colors = {format};
    if (depth) {
        d.depth = depth;
        d.depthWrite = false;
        d.depthCompare = gpu::CompareOp::Always;
    }
    d.samples = samples;
    d.cull = gpu::Cull::None;
    d.blend = gpu::Blend::Opaque;
    d.pushConstantBytes = sizeof(AtmPush);
    d.label = std::string("atmosphere ") + fragName;
    HANIYA_TRY(p, device->createPipeline(d));
    table.emplace(key, p);
    return p;
}

Status AtmosphereState::drawDefaultSky(gpu::CommandList& list, Materials::Impl& materials, gpu::Format format, gpu::Format depth, std::uint32_t samples,
                                       const render::ViewItem& view, float aspect, std::array<float, 2> jitter, std::uint32_t skyParamsSlot,
                                       bool encode, Stats& stats) {
    HANIYA_TRY(pipe, getPipe(skyPipes, materials, "defaultSkyFrag", format, depth, samples));
    list.setPipeline(pipe);
    const auto rays = skyRays(view, aspect, jitter);
    AtmPush pc{};
    pc.v0[0] = rays.right.x; pc.v0[1] = rays.right.y; pc.v0[2] = rays.right.z; pc.v0[3] = rays.x;
    pc.v1[0] = rays.up.x; pc.v1[1] = rays.up.y; pc.v1[2] = rays.up.z; pc.v1[3] = rays.y;
    pc.v2[0] = rays.forward.x; pc.v2[1] = rays.forward.y; pc.v2[2] = rays.forward.z;
    pc.u[0] = skyParamsSlot;
    pc.u[1] = encode ? 1u : 0u;
    list.pushConstants(std::as_bytes(std::span(&pc, 1)));
    list.draw(3);
    ++stats.drawCalls;
    ++stats.inputTriangles;
    return {};
}

Result<std::string> AtmosphereState::addPostPasses(PassGraph& graph, Materials::Impl& materials,
                                                   std::uint32_t width, std::uint32_t height,
                                                   GraphTexture srcColor, GraphTexture dstImage, gpu::Format dstFormat,
                                                   Curve curve, std::uint32_t linearSamplerSlot,
                                                   const Atmosphere& atm, const ResolvedLut& lut,
                                                   const std::vector<std::string>& afterPasses, Stats& stats) {
    GraphTexture bloomResult{};
    std::string lastPass;
    std::vector<std::string> chainAfter = afterPasses;
    const bool runBloom = atm.bloom.enabled && atm.bloom.intensity > 0.0f && atm.bloom.iterations > 0 &&
                          width >= 2 && height >= 2;
    if (runBloom) {
        const std::uint32_t maxIter = std::min(atm.bloom.iterations, 8u);
        std::vector<GraphTexture> downs;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes;
        std::uint32_t bw = width, bh = height;
        for (std::uint32_t i = 0; i < maxIter; ++i) {
            bw = std::max(1u, bw / 2);
            bh = std::max(1u, bh / 2);
            downs.push_back(graph.createTexture("bloom.down" + std::to_string(i),
                {bw, bh, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "bloom down"}));
            sizes.push_back({bw, bh});
            if (bw == 1 && bh == 1) break;
        }
        GraphTexture prev = srcColor;
        std::uint32_t prevW = width, prevH = height;
        for (std::size_t i = 0; i < downs.size(); ++i) {
            const auto [cw, ch] = sizes[i];
            const std::string pname = "bloom.down." + std::to_string(i);
            PassNode node;
            node.name = pname;
            node.textures = {{prev, GraphAccess::Sampled}, {downs[i], GraphAccess::ColorWrite}};
            node.after = chainAfter;
            node.run = [this, &graph, &materials, prev, dst = downs[i], prevW, prevH, cw, ch, i,
                        linearSamplerSlot, thr = atm.bloom.threshold, knee = atm.bloom.softKnee, &stats](gpu::CommandList& l) -> Status {
                HANIYA_TRY(pipe, getPipe(bloomDownPipes, materials, "bloomDownFrag", gpu::Format::RGBA16Float, {}));
                HANIYA_TRY(srcSlot, device->bindless(graph.texture(prev)));
                l.beginPass({{{graph.texture(dst), std::nullopt}}, std::nullopt});
                l.setPipeline(pipe);
                AtmPush pc{};
                pc.v0[0] = 1.0f / static_cast<float>(prevW); pc.v0[1] = 1.0f / static_cast<float>(prevH);
                pc.v0[2] = thr; pc.v0[3] = knee;
                pc.v1[0] = 1.0f / static_cast<float>(cw); pc.v1[1] = 1.0f / static_cast<float>(ch);
                pc.u[0] = srcSlot; pc.u[2] = linearSamplerSlot; pc.u[3] = (i == 0 ? 1u : 0u);
                l.pushConstants(std::as_bytes(std::span(&pc, 1)));
                l.draw(3);
                l.endPass();
                ++stats.drawCalls;
                ++stats.inputTriangles;
                return {};
            };
            graph.addPass(std::move(node));
            chainAfter = {pname};
            prev = downs[i];
            prevW = cw;
            prevH = ch;
        }
        bloomResult = downs.back();
        for (std::size_t i = downs.size() - 1; i-- > 0;) {
            const auto [cw, ch] = sizes[i];
            const auto [sw, sh] = sizes[i + 1];
            const GraphTexture upTex = graph.createTexture("bloom.up" + std::to_string(i),
                {cw, ch, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "bloom up"});
            const std::string pname = "bloom.up." + std::to_string(i);
            PassNode node;
            node.name = pname;
            node.textures = {{bloomResult, GraphAccess::Sampled}, {downs[i], GraphAccess::Sampled}, {upTex, GraphAccess::ColorWrite}};
            node.after = chainAfter;
            node.run = [this, &graph, &materials, src = bloomResult, add = downs[i], upTex, sw, sh, cw, ch,
                        linearSamplerSlot, &stats](gpu::CommandList& l) -> Status {
                HANIYA_TRY(pipe, getPipe(bloomUpPipes, materials, "bloomUpFrag", gpu::Format::RGBA16Float, {}));
                HANIYA_TRY(srcSlot, device->bindless(graph.texture(src)));
                HANIYA_TRY(addSlot, device->bindless(graph.texture(add)));
                l.beginPass({{{graph.texture(upTex), std::nullopt}}, std::nullopt});
                l.setPipeline(pipe);
                AtmPush pc{};
                pc.v0[0] = 1.0f / static_cast<float>(sw); pc.v0[1] = 1.0f / static_cast<float>(sh);
                pc.v1[0] = 1.0f / static_cast<float>(cw); pc.v1[1] = 1.0f / static_cast<float>(ch);
                pc.u[0] = srcSlot; pc.u[1] = addSlot; pc.u[2] = linearSamplerSlot;
                l.pushConstants(std::as_bytes(std::span(&pc, 1)));
                l.draw(3);
                l.endPass();
                ++stats.drawCalls;
                ++stats.inputTriangles;
                return {};
            };
            graph.addPass(std::move(node));
            chainAfter = {pname};
            bloomResult = upTex;
        }
    }

    PassNode tm;
    tm.name = "tonemap";
    tm.textures = {{srcColor, GraphAccess::Sampled}, {dstImage, GraphAccess::ColorWrite}};
    if (bloomResult) tm.textures.push_back({bloomResult, GraphAccess::Sampled});
    if (lut.texture) tm.textures.push_back({graph.importTexture(lut.texture, "atmosphere.lut"), GraphAccess::Sampled});
    tm.after = chainAfter;
    tm.run = [this, &graph, &materials, srcColor, bloomResult, dstImage, dstFormat, curve, width, height,
              linearSamplerSlot, atm, lut, &stats](gpu::CommandList& l) -> Status {
        HANIYA_TRY(pipe, getPipe(tonemapPipes, materials, "tonemapFrag", dstFormat, {}));
        HANIYA_TRY(srcSlot, device->bindless(graph.texture(srcColor)));
        std::uint32_t bloomSlot = noTexture;
        if (bloomResult) {
            HANIYA_TRY(bs, device->bindless(graph.texture(bloomResult)));
            bloomSlot = bs;
        }
        l.beginPass({{{graph.texture(dstImage), std::nullopt}}, std::nullopt});
        l.setPipeline(pipe);
        AtmPush pc{};
        pc.v0[0] = atm.exposure;
        pc.v0[1] = bloomResult ? atm.bloom.intensity : 0.0f;
        pc.v0[2] = lut.slot != noTexture ? atm.lut.intensity : 0.0f;
        pc.v1[0] = 1.0f / static_cast<float>(width);
        pc.v1[1] = 1.0f / static_cast<float>(height);
        pc.u[0] = srcSlot;
        pc.u[1] = bloomSlot;
        pc.u[2] = lut.slot;
        pc.u[3] = linearSamplerSlot;
        pc.u[4] = static_cast<std::uint32_t>(atm.toneMap);
        pc.u[5] = static_cast<std::uint32_t>(curve);
        pc.u[6] = lut.size | (atm.lut.encoded ? 1u << 31 : 0u);
        pc.u[7] = lut.width;
        l.pushConstants(std::as_bytes(std::span(&pc, 1)));
        l.draw(3);
        l.endPass();
        ++stats.drawCalls;
        ++stats.inputTriangles;
        return {};
    };
    graph.addPass(std::move(tm));
    return std::string("tonemap");
}

Status AtmosphereState::drawCopy(gpu::CommandList& list, Materials::Impl& materials, gpu::TextureHandle source,
                                 gpu::Format format, Curve curve, Stats& stats) {
    HANIYA_TRY(pipe, getPipe(tonemapPipes, materials, "tonemapFrag", format, {}));
    HANIYA_TRY(slot, device->bindless(source));
    list.setPipeline(pipe);
    AtmPush pc{};
    pc.v0[0] = 1.0f;
    pc.u[0] = slot;
    pc.u[1] = noTexture;
    pc.u[2] = noTexture;
    pc.u[4] = static_cast<std::uint32_t>(ToneMap::None);
    pc.u[5] = static_cast<std::uint32_t>(curve);
    list.pushConstants(std::as_bytes(std::span(&pc, 1)));
    list.draw(3);
    ++stats.drawCalls;
    ++stats.inputTriangles;
    return {};
}

Status AtmosphereState::addBlitPass(PassGraph& graph, Materials::Impl& materials,
                                    GraphTexture srcColor, GraphTexture dstImage, gpu::Format dstFormat,
                                    Curve curve, const std::vector<std::string>& afterPasses, Stats& stats) {
    PassNode bl;
    bl.name = "present";
    bl.textures = {{srcColor, GraphAccess::Sampled}, {dstImage, GraphAccess::ColorWrite}};
    bl.after = afterPasses;
    bl.run = [this, &graph, &materials, srcColor, dstImage, dstFormat, curve, &stats](gpu::CommandList& l) -> Status {
        l.beginPass({{{graph.texture(dstImage), std::nullopt}}, std::nullopt});
        if (auto e = drawCopy(l, materials, graph.texture(srcColor), dstFormat, curve, stats)) return e;
        l.endPass();
        return {};
    };
    graph.addPass(std::move(bl));
    return {};
}

}  // namespace haniya::renderer::detail
