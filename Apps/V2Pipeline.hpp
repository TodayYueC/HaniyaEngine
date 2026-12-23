#pragma once
// Converts backend-free script M2-C DTOs into renderer::Atmosphere and renderer::RenderPipelineDesc.
// Contains ZERO JSON and ZERO Slang dependencies so player.exe stays lightweight.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/renderer/Pipeline.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/script/PipelineTypes.hpp>

#include <cmath>
#include <stdexcept>

namespace haniya::v2pipeline {

inline runtime::DeviceLimits deviceLimits(const gpu::Adapter& adapter) {
    return {adapter.maxTextureSize, adapter.maxCubeSize, adapter.maxTextureLayers, adapter.localMemory, adapter.sampleCounts};
}

// By index or part of the name; nothing for the usual choice.
inline std::optional<std::uint32_t> adapterNamed(const gpu::Instance& instance, const std::string& wanted) {
    if (wanted.empty()) return {};
    std::string known;
    for (const auto& a : instance.adapters()) {
        if (wanted == std::to_string(a.index) || a.name.find(wanted) != std::string::npos) return a.index;
        known += (known.empty() ? "" : ", ") + std::to_string(a.index) + " " + a.name;
    }
    throw std::invalid_argument("--gpu " + wanted + ": no such adapter; there are " + known);
}

// The casts below rely on both layers numbering these enums alike.
template<class S, class R>
constexpr bool sameValue(S s, R r) noexcept { return static_cast<int>(s) == static_cast<int>(r); }
static_assert(sameValue(script::ToneMapKind::AgX, renderer::ToneMap::AgX) &&
              sameValue(script::ToneMapKind::ACESFilmic, renderer::ToneMap::ACESFilmic) &&
              sameValue(script::ToneMapKind::Neutral, renderer::ToneMap::Neutral) &&
              sameValue(script::ToneMapKind::None, renderer::ToneMap::None));
static_assert(sameValue(script::SkyModeKind::Gradient, renderer::SkyMode::Gradient) &&
              sameValue(script::SkyModeKind::RayleighMie, renderer::SkyMode::RayleighMie) &&
              sameValue(script::SkyModeKind::None, renderer::SkyMode::None));
static_assert(sameValue(script::PassKind::Graphics, renderer::PassKind::Graphics) &&
              sameValue(script::PassKind::Compute, renderer::PassKind::Compute));
static_assert(sameValue(script::PassSlotKind::Offscreen, renderer::PassSlot::Offscreen) &&
              sameValue(script::PassSlotKind::BeforeShadow, renderer::PassSlot::BeforeShadow) &&
              sameValue(script::PassSlotKind::BeforeOpaque, renderer::PassSlot::BeforeOpaque) &&
              sameValue(script::PassSlotKind::AfterOpaque, renderer::PassSlot::AfterOpaque) &&
              sameValue(script::PassSlotKind::AfterTransparent, renderer::PassSlot::AfterTransparent) &&
              sameValue(script::PassSlotKind::BeforePost, renderer::PassSlot::BeforePost) &&
              sameValue(script::PassSlotKind::AfterPost, renderer::PassSlot::AfterPost));
static_assert(sameValue(script::BufferAccessKind::Read, renderer::BufferAccess::Read) &&
              sameValue(script::BufferAccessKind::Write, renderer::BufferAccess::Write) &&
              sameValue(script::BufferAccessKind::ReadWrite, renderer::BufferAccess::ReadWrite));
static_assert(sameValue(script::StorageAccessKind::Read, renderer::StorageAccess::Read) &&
              sameValue(script::StorageAccessKind::Write, renderer::StorageAccess::Write) &&
              sameValue(script::StorageAccessKind::ReadWrite, renderer::StorageAccess::ReadWrite));

inline base::Affine transformToAffine(const world::Transform& t) noexcept {
    const auto q = t.rotation;
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    base::Affine a;
    a.axis[0] = render::Vec3{1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy)} * t.scale.x;
    a.axis[1] = render::Vec3{2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)} * t.scale.y;
    a.axis[2] = render::Vec3{2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy)} * t.scale.z;
    a.origin = t.position;
    return a;
}

inline renderer::Atmosphere toRendererAtmosphere(const script::AtmosphereDesc& s) {
    renderer::Atmosphere a;
    a.hdr = s.hdr;
    a.toneMap = static_cast<renderer::ToneMap>(s.toneMap);
    a.exposure = s.exposure;
    a.bloom.enabled = s.bloom.enabled;
    a.bloom.threshold = s.bloom.threshold;
    a.bloom.softKnee = s.bloom.softKnee;
    a.bloom.intensity = s.bloom.intensity;
    a.bloom.iterations = s.bloom.iterations;
    a.fog.enabled = s.fog.enabled;
    a.fog.shader = s.fog.shader;
    a.fog.density = s.fog.density;
    a.fog.start = s.fog.start;
    a.fog.end = s.fog.end;
    a.fog.height = s.fog.height;
    a.fog.heightFalloff = s.fog.heightFalloff;
    a.fog.color = s.fog.color;
    a.fog.sunScatter = s.fog.sunScatter;
    a.fog.sunColor = s.fog.sunColor;
    a.sky.shader = s.sky.shader;
    a.sky.mode = static_cast<renderer::SkyMode>(s.sky.mode);
    a.sky.zenith = s.sky.zenith;
    a.sky.horizon = s.sky.horizon;
    a.sky.ground = s.sky.ground;
    a.sky.sunDirection = s.sky.sunDirection;
    a.sky.sunColor = s.sky.sunColor;
    a.sky.sunIntensity = s.sky.sunIntensity;
    a.sky.exposure = s.sky.exposure;
    a.ibl.enabled = s.ibl.enabled;
    a.ibl.intensity = s.ibl.intensity;
    a.ibl.envSize = s.ibl.envSize;
    a.ibl.irradianceSize = s.ibl.irradianceSize;
    a.ibl.prefilterSize = s.ibl.prefilterSize;
    a.ibl.version = s.ibl.version;
    a.lut.texture = s.lut.texture;
    a.lut.intensity = s.lut.intensity;
    return a;
}

inline renderer::RenderPassDesc toRendererPass(const script::RenderPassDesc& sp) {
    renderer::RenderPassDesc rp;
    rp.name = sp.name;
    rp.kind = static_cast<renderer::PassKind>(sp.kind);
    rp.slot = static_cast<renderer::PassSlot>(sp.slot);
    rp.shader = sp.shader;
    rp.after = sp.after;
    rp.before = sp.before;
    rp.dispatch = sp.dispatch;
    rp.outputTarget = sp.outputTarget;
    rp.outputTexture = sp.outputTexture;
    rp.clearColor = sp.clearColor;
    rp.renderScene = sp.renderScene;
    rp.viewIndex = sp.viewIndex;
    if (sp.camera) rp.camera = renderer::PassCamera{transformToAffine(sp.camera->world), sp.camera->lens};
    rp.renderSky = sp.renderSky;
    rp.draw = {sp.draw.vertices, sp.draw.instances, sp.draw.firstVertex, sp.draw.firstInstance,
               sp.draw.indirectBuffer, sp.draw.indirectOffset, sp.draw.indirectCount, sp.draw.indirectStride};
    rp.blend = sp.blend;
    rp.cull = sp.cull;
    rp.depthTest = sp.depthTest;
    rp.depthWrite = sp.depthWrite;
    rp.attachSceneDepth = sp.attachSceneDepth;
    rp.uniforms = sp.uniforms;
    for (const auto& [k, v] : sp.textures)
        rp.textures.emplace(k, renderer::PassTexture{v.target, v.texture, v.filter, v.wrap, v.wrapV});
    for (const auto& [k, v] : sp.storageTextures)
        rp.storageTextures.emplace(k, renderer::PassStorageTexture{v.target, v.texture, v.mip, v.layer,
                                                                   static_cast<renderer::StorageAccess>(v.access)});
    for (const auto& [k, v] : sp.buffers)
        rp.buffers.emplace(k, renderer::PassBuffer{v.buffer, static_cast<renderer::BufferAccess>(v.access)});
    return rp;
}

inline renderer::RenderPipelineDesc toRendererPipeline(const script::RenderPipelineDesc& s) {
    renderer::RenderPipelineDesc p;
    p.targets.reserve(s.targets.size());
    for (const auto& t : s.targets) {
        p.targets.push_back({t.name, t.width, t.height, t.scale, t.format, t.usage});
    }
    p.passes.reserve(s.passes.size());
    for (const auto& sp : s.passes) p.passes.push_back(toRendererPass(sp));
    return p;
}

inline std::vector<std::uint32_t> sampleCounts(const gpu::Adapter& adapter) {
    std::vector<std::uint32_t> out;
    for (std::uint32_t n = 1; n && n <= adapter.sampleCounts; n <<= 1)
        if (adapter.sampleCounts & n) out.push_back(n);
    return out;
}

inline void apply(const script::RenderSettings& s, renderer::Options& options) {
    options.antialias.samples = s.msaa;
    options.antialias.temporal = s.taa;
    options.antialias.post = s.fxaa;
    options.renderScale = s.renderScale;
    options.ambient = s.ambient;
    options.shadows = s.shadows.enabled;
    options.shadowDistance = s.shadows.distance;
    options.shadowCascades = s.shadows.cascades;
    options.shadowSize = s.shadows.resolution;
    options.shadowBias = s.shadows.bias;
    options.shadowNormalBias = s.shadows.normalBias;
}

}  // namespace haniya::v2pipeline
