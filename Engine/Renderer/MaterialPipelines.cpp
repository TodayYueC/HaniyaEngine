// Pipeline caching, dual-layer shader selection, sky/effect pipelines, and 128-byte MaterialGpu packing.
#include "RendererInternal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace haniya::renderer {
namespace detail {
gpu::Cull mapCull(render::CullMode c) noexcept {
    switch (c) {
    case render::CullMode::Back: return gpu::Cull::Back;
    case render::CullMode::Front: return gpu::Cull::Front;
    case render::CullMode::None: return gpu::Cull::None;
    }
    return gpu::Cull::Back;
}

gpu::Blend mapBlend(render::BlendMode b) noexcept {
    switch (b) {
    case render::BlendMode::Opaque:
    case render::BlendMode::Mask: return gpu::Blend::Opaque;
    case render::BlendMode::AlphaBlend: return gpu::Blend::Alpha;
    case render::BlendMode::Additive: return gpu::Blend::Additive;
    case render::BlendMode::Multiply: return gpu::Blend::Multiply;
    case render::BlendMode::Premultiplied: return gpu::Blend::Premultiplied;
    }
    return gpu::Blend::Opaque;
}

gpu::ColorState mapColorState(render::BlendMode mode, const std::optional<render::BlendState>& state, std::uint8_t channels) noexcept {
    const auto part = [](const render::BlendPart& p) { return gpu::BlendPart{gpu::BlendFactor(p.src), gpu::BlendFactor(p.dst), gpu::BlendOp(p.op)}; };
    auto out = state ? gpu::ColorState{part(state->color), part(state->alpha)} : gpu::colorState(mapBlend(mode));
    out.channels = channels;
    return out;
}
// The enums of render/DrawState.hpp count like those of Gpu.hpp.
static_assert(int(render::BlendFactor::OneMinusDstAlpha) == int(gpu::BlendFactor::OneMinusDstAlpha) && int(render::BlendOp::Max) == int(gpu::BlendOp::Max) &&
              int(render::CompareOp::Always) == int(gpu::CompareOp::Always) && int(render::StencilOp::DecrementWrap) == int(gpu::StencilOp::DecrementWrap));
gpu::CompareOp mapCompare(render::CompareOp op) noexcept { return gpu::CompareOp(op); }
std::optional<gpu::StencilState> mapStencil(const std::optional<render::StencilState>& s) noexcept {
    if (!s) return {};
    return gpu::StencilState{mapCompare(s->compare), s->reference, s->readMask, s->writeMask, gpu::StencilOp(s->fail), gpu::StencilOp(s->depthFail), gpu::StencilOp(s->pass)};
}

void writeUniform(std::byte* dst, const render::UniformValue& v) noexcept {
    using U = render::UniformType;
    if (v.type == U::Mat3) {
        // Pack 3 rows (row-major, matching Slang float3x3/float4x4 constructors) into 3 std430 vec4s (48 bytes).
        for (int r = 0; r < 3; ++r)
            std::memcpy(dst + r * 16, &v.words[r * 3], 12);
        return;
    }
    std::memcpy(dst, v.words.data(), render::uniformSize(v.type));
}
}  // namespace detail

namespace {
// The specialization constant _haniyaFeatures and its value for everything.
constexpr std::uint32_t materialFeaturesId = 4000, materialFeatures = 3;

std::uint64_t handleKey(std::uint32_t slot, std::uint32_t gen) noexcept {
    return (std::uint64_t(gen) << 32) | slot;
}

// Looks for OpDecorate or OpMemberDecorate with BuiltIn PointSize.
bool writesPointSize(const std::vector<std::uint32_t>& words) {
    constexpr std::uint32_t header = 5, decorate = 71, memberDecorate = 72, builtIn = 11, pointSize = 1;
    for (std::size_t i = header; i < words.size(); i += std::max(1u, words[i] >> 16)) {
        const auto op = words[i] & 0xffffu;
        const std::size_t at = i + (op == decorate ? 2 : 3);
        if ((op == decorate || op == memberDecorate) && at + 1 < words.size() && words[at] == builtIn && words[at + 1] == pointSize)
            return true;
    }
    return false;
}

// The part of a material that needs an extension, without its textures.
detail::MaterialExtensionGpu extensionOf(const render::MaterialData& m) {
    detail::MaterialExtensionGpu e{};
    const float normal = (m.ior - 1) / (m.ior + 1), facing = m.ior == 1.5f ? .04f : normal * normal;
    e.f0[0] = facing * m.specularColor.x;
    e.f0[1] = facing * m.specularColor.y;
    e.f0[2] = facing * m.specularColor.z;
    e.f90 = m.specular;
    e.clearcoat = m.clearcoat;
    e.clearcoatRoughness = m.clearcoatRoughness;
    e.clearcoatNormalScale = m.clearcoatNormalScale;
    e.sheen[0] = m.sheenColor.x, e.sheen[1] = m.sheenColor.y, e.sheen[2] = m.sheenColor.z;
    e.sheenRoughness = m.sheenRoughness;
    e.anisotropy = m.anisotropy;
    e.anisotropyAlong = std::cos(m.anisotropyRotation), e.anisotropyUp = std::sin(m.anisotropyRotation);
    e.iridescence = m.iridescence;
    e.iridescenceIor = m.iridescenceIor;
    e.iridescenceThinnest = m.iridescenceThickness.x, e.iridescenceThickest = m.iridescenceThickness.y;
    for (std::size_t i = 0; i < render::materialTextureCount; ++i) {
        const auto it = m.uv.find(render::MaterialTexture(i));
        const auto uv = it == m.uv.end() ? render::TextureUv{} : it->second;
        const float c = std::cos(uv.rotation), s = std::sin(uv.rotation);
        const float rows[] = {c * uv.scale.x, s * uv.scale.y, -s * uv.scale.x, c * uv.scale.y};
        auto& slot = e.slots[i];
        std::copy(std::begin(rows), std::end(rows), slot.rows);
        slot.offset[0] = uv.offset.x;
        slot.offset[1] = uv.offset.y;
        slot.set = uv.set;
        slot.texture = detail::noTexture;
    }
    return e;
}
}  // namespace

const std::string& Renderer::Impl::shaderOf(const std::string& shader, detail::Kind kind) const {
    static const std::string standard;
    if (shader.empty()) return standard;
    const auto it = materials->entries.find(shader);
    if (it == materials->entries.end()) return standard;
    const auto& entry = it->second;
    if (entry.mode == ShaderMode::Hooks && (hasHook(entry.hooks, ShaderHook::Sky) || hasHook(entry.hooks, ShaderHook::Output)))
        return standard;
    const bool idsOrShadow = kind == detail::Kind::Ids || kind == detail::Kind::IdsCanvas || kind == detail::Kind::Shadow;
    if (kind == detail::Kind::Motion)
        return entry.mode == ShaderMode::Hooks && (hasHook(entry.hooks, ShaderHook::Vertex) || hasHook(entry.hooks, ShaderHook::Surface))
                   || entry.mode == ShaderMode::Raw ? shader : standard;
    if (idsOrShadow) {
        if (entry.mode == ShaderMode::Hooks && hasHook(entry.hooks, ShaderHook::Vertex))
            return shader;
        return standard;
    }
    return shader;
}

bool Renderer::Impl::takesLevels(const render::Frame& frame, const render::DrawItem& item) const {
    if (item.data->levels.empty()) return false;
    const auto& shader = frame.materials[item.materialIndex].second.shader;
    const auto it = shader.empty() ? materials->entries.end() : materials->entries.find(shader);
    return it == materials->entries.end() || it->second.levels || (it->second.mode != ShaderMode::Raw && !hasHook(it->second.hooks, ShaderHook::Vertex));
}

bool Renderer::Impl::batchable(const render::Frame& frame, const render::DrawItem& a, const render::DrawItem& b, bool ids) const {
    const auto& ma = frame.materials[a.materialIndex].second;
    const auto& mb = frame.materials[b.materialIndex].second;
    const auto kind = ids ? detail::Kind::Ids : detail::Kind::Opaque;
    return a.geometry == b.geometry && a.first == b.first && a.count == b.count &&
           (a.world.determinant() < 0) == (b.world.determinant() < 0) &&
           a.hasScissor == b.hasScissor && (!a.hasScissor || a.scissor == b.scissor) &&
           render::samePipeline(ma, mb) && shaderOf(frame, a, kind) == shaderOf(frame, b, kind);
}

Result<gpu::PipelineHandle> Renderer::Impl::pipeline(const std::string& name, detail::Kind kind,
                                                     const render::MaterialData& mat, gpu::Format format,
                                                     bool unlit, render::Topology topology,
                                                     const std::string& activeFog, std::uint32_t samples, std::optional<gpu::Format> depthFormat,
                                                     const detail::SceneOutput* output, bool leaveOut) {
    const auto& baseEntry = materials->entries.at(name);
    const bool ids = kind == detail::Kind::Ids || kind == detail::Kind::IdsCanvas;
    const bool canvas = kind == detail::Kind::Canvas || kind == detail::Kind::IdsCanvas;
    const bool shadow = kind == detail::Kind::Shadow;
    const bool motion = kind == detail::Kind::Motion;
    const bool useFog = !ids && !shadow && !motion && !canvas && !activeFog.empty() &&
                        (name.empty() || baseEntry.mode == ShaderMode::Hooks) &&
                        !(baseEntry.mode == ShaderMode::Hooks && hasHook(baseEntry.hooks, ShaderHook::Fog));
    const Materials::Impl::Entry* entry = &baseEntry;
    const std::string fogKeyName = useFog ? activeFog : std::string();
    if (useFog || output) {
        HANIYA_TRY(variant, materials->variant({name, fogKeyName, output ? output->shader : std::string()}));
        entry = variant;
    }

    const gpu::Cull cull = shadow ? (mat.cull ? detail::mapCull(*mat.cull) : gpu::Cull::None) : detail::mapCull(mat.effectiveCull());
    const bool blends = kind == detail::Kind::Blended || kind == detail::Kind::Canvas, shown = kind == detail::Kind::Opaque || blends;
    const auto blend = !shown ? gpu::ColorState{} : detail::mapColorState(!blends ? render::BlendMode::Opaque : mat.isBlended() ? mat.effectiveBlend() : render::BlendMode::AlphaBlend,
                                                                          mat.pixels.blend, mat.pixels.channels);
    const bool depthTest = !canvas && (ids || shadow ? true : mat.depthTest);
    // A canvas is drawn without depth, in the order of its items; ids and shadows show the shape of things.
    const auto compare = !depthTest ? gpu::CompareOp::Always : shown ? detail::mapCompare(mat.pixels.depthCompare) : gpu::CompareOp::LessEqual;
    const auto stencil = shown && !canvas && depthFormat && gpu::hasStencil(*depthFormat) ? detail::mapStencil(mat.pixels.stencil) : std::nullopt;
    const bool depthWrite = !canvas && !motion && (shadow || ids ? true : mat.effectiveDepthWrite());
    // The motion pass meets its own surface in the depth image, which may hold another sample of the pixel.
    const float biasSlope = (shadow ? 1.5f : motion ? -1.0f : 0.0f) + mat.polygonOffset.factor;
    const float biasConst = (shadow ? 1.0f : motion ? -8.0f : 0.0f) + mat.polygonOffset.units;

    const bool isRaw = entry->mode == ShaderMode::Raw && !ids && !shadow;
    const bool coverage = samples > 1 && kind == detail::Kind::Opaque && mat.effectiveAlphaMode() == 1 && !isRaw;

    // Ids, shadows and motion look at little of a material and do with one pipeline for all.
    const std::uint32_t features = !shown ? materialFeatures : entry->features | (mat.extended() ? 1u : 0u) | (mat.layered() ? 2u : 0u);

    const detail::PipelineKey key{
        name, entry->generation, static_cast<int>(kind), blend, static_cast<int>(cull),
        depthTest, depthWrite, std::bit_cast<std::uint32_t>(biasSlope), std::bit_cast<std::uint32_t>(biasConst),
        static_cast<int>(format), unlit && !useFog, topology, fogKeyName, output ? *output : detail::SceneOutput{}, samples, depthFormat, compare, stencil, coverage, features,
    };
    const auto use = [&](const detail::PipelineKey& which, MaterialPipe& made) -> Result<gpu::PipelineHandle> {
        if (made.drawn) return pipes.handle(made.pipe);
        HANIYA_TRY(handle, pipes.handle(made.pipe, !leaveOut || detail::PipelineStore::done(made.pipe) || drawnBefore(which)));
        made.drawn = bool(handle);
        return handle;
    };
    if (auto it = pipelines.find(key); it != pipelines.end())
        return use(it->first, it->second);
    for (auto it = pipelines.begin(); it != pipelines.end();) {
        const auto& k = it->first;
        if (k.name == name && k.fogName == fogKeyName && k.output.shader == key.output.shader && k.generation != entry->generation) {
            pipes.store->forget(it->second.pipe);
            it = pipelines.erase(it);
        } else {
            ++it;
        }
    }

    const char* vsName = motion ? "motionVertexMain" : isRaw ? "vsMain" : ((shadow || (unlit && !useFog)) ? "shadowVertexMain" : ids ? "idVertexMain" : "vertexMain");
    const char* fsName = motion ? "motionMain" : isRaw ? "fsMain" : (shadow ? "shadowMain" : ids ? "idMain" : (unlit && !useFog) ? "unlitMain" : output ? "outputMain" : "fragmentMain");
    const auto* vertex = entry->shader.find(vsName);
    const auto* fragment = entry->shader.find(fsName);
    if (isRaw && !motion && topology == render::Topology::Points && !writesPointSize(vertex->spirv))
        return Error{ErrorCode::InvalidValue, "shader." + name, "vsMain must write SV_PointSize to draw a mesh made of points"};
    gpu::GraphicsPipelineDesc d;
    d.vertex = {vertex->spirv, vertex->name};
    d.fragment = {fragment->spirv, fragment->name, {{materialFeaturesId, features}}};
    d.topology = topology == render::Topology::Lines ? gpu::Topology::Lines
               : topology == render::Topology::Points ? gpu::Topology::Points : gpu::Topology::Triangles;
    if (output)
        d.colors = output->formats, d.colorStates = output->states;
    else if (!shadow)
        d.colors = {format}, d.colorStates = {blend};
    d.depth = depthFormat;
    d.samples = samples;
    d.alphaToCoverage = coverage;
    d.cull = cull;
    d.depthBias = biasConst;
    d.depthBiasSlope = biasSlope;
    d.depthWrite = depthWrite;
    d.depthCompare = compare;
    d.stencil = stencil;
    d.pushConstantBytes = sizeof(detail::Constants);
    d.label = "material " + (name.empty() ? std::string("standard") : name);
    const auto made = pipelines.emplace(key, MaterialPipe{pipes.store->want(std::move(d))}).first;
    return use(made->first, made->second);
}

bool Renderer::Impl::drawnBefore(const detail::PipelineKey& key) const {
    return std::ranges::any_of(pipelines, [&](const auto& each) {
        const auto& k = each.first;
        return each.second.drawn && k.name == key.name && k.kind == key.kind && k.features == key.features && k.topology == key.topology && k.blend == key.blend &&
               k.cull == key.cull && k.depthTest == key.depthTest && k.depthWrite == key.depthWrite && k.depthCompare == key.depthCompare && k.stencil == key.stencil;
    });
}

Result<gpu::PipelineHandle> Renderer::Impl::skyPipeline(const std::string& name, gpu::Format format, gpu::Format depth, std::uint32_t samples) {
    const auto& entry = materials->entries.at(name);
    const auto key = std::make_tuple(name, entry.generation, static_cast<int>(format), depth, samples);
    if (auto it = skyPipelines.find(key); it != skyPipelines.end())
        return pipes.handle(it->second);
    for (auto it = skyPipelines.begin(); it != skyPipelines.end();) {
        if (std::get<0>(it->first) == name && std::get<1>(it->first) != entry.generation) {
            pipes.store->forget(it->second);
            it = skyPipelines.erase(it);
        } else {
            ++it;
        }
    }
    const auto* vertex = entry.shader.find("skyVertex");
    const auto* fragment = entry.shader.find("skyFragment");
    gpu::GraphicsPipelineDesc d;
    d.vertex = {vertex->spirv, vertex->name};
    d.fragment = {fragment->spirv, fragment->name};
    d.colors = {format};
    d.depth = depth;
    d.samples = samples;
    d.cull = gpu::Cull::None;
    d.blend = gpu::Blend::Opaque;
    d.depthWrite = false;
    d.depthCompare = gpu::CompareOp::Always;
    d.pushConstantBytes = sizeof(detail::SkyConstants);
    d.label = "sky " + name;
    return pipes.handle(skyPipelines.emplace(key, pipes.store->want(std::move(d))).first->second);
}

Result<gpu::PipelineHandle> Renderer::Impl::effectPipeline(const std::string& name, gpu::Format format) {
    const auto& entry = materials->effects.at(name);
    const auto key = std::make_tuple(name, entry.generation, static_cast<int>(format));
    if (auto it = effectPipelines.find(key); it != effectPipelines.end())
        return pipes.handle(it->second);
    for (auto it = effectPipelines.begin(); it != effectPipelines.end();) {
        if (std::get<0>(it->first) == name && std::get<1>(it->first) != entry.generation) {
            pipes.store->forget(it->second);
            it = effectPipelines.erase(it);
        } else {
            ++it;
        }
    }
    gpu::GraphicsPipelineDesc d;
    d.vertex = {entry.shader.entries[0].spirv, entry.shader.entries[0].name};
    d.fragment = {entry.shader.entries[1].spirv, entry.shader.entries[1].name};
    d.colors = {format};
    d.cull = gpu::Cull::None;
    d.pushConstantBytes = sizeof(detail::EffectConstants);
    d.label = "effect " + name;
    return pipes.handle(effectPipelines.emplace(key, pipes.store->want(std::move(d))).first->second);
}

Result<detail::PackedMaterials> Renderer::Impl::packMaterials(const render::Frame& frame, std::uint32_t) {
    detail::PackedMaterials out;
    out.count = std::max<std::size_t>(frame.materials.size(), 1);
    out.materials.resize(out.count + detail::materialsPerExtension * std::size_t(std::count_if(frame.materials.begin(), frame.materials.end(),
                                                                  [](const auto& m) { return m.second.extended(); })));
    std::size_t nextExtension = out.count;
    std::unordered_map<std::uint64_t, std::uint64_t> texVersion;
    for (std::size_t i = 0; i < frame.textures.size(); ++i)
        texVersion[handleKey(frame.textures[i].first.slot, frame.textures[i].first.generation)] =
            i < frame.textureVersions.size() ? frame.textureVersions[i] : 1u;
    std::unordered_map<std::uint64_t, std::uint64_t> bufVersion;
    for (const auto& b : frame.buffers)
        bufVersion[handleKey(b.handle.slot, b.handle.generation)] = b.version;

    auto resolveTex = [&](render::TextureHandle h, render::TextureKind kind, std::optional<render::Filter> filterOpt,
                          std::optional<render::Wrap> wrapOpt, std::optional<render::Wrap> wrapVOpt, std::string_view bindPath,
                          std::uint32_t& slot, std::uint32_t& samplerIndex) -> Status {
        slot = detail::noTexture;
        samplerIndex = 0;
        if (!h) return {};
        const auto it = texVersion.find(handleKey(h.slot, h.generation));
        const std::uint64_t ver = it != texVersion.end() ? it->second : 1u;
        const auto* t = objects->find(cache->object(h, ver));
        if (!t || !t->texture || t->textureSlot == detail::noTexture) return {};
        if (!render::fits(kind, t->format, t->dimension))
            return Error{ErrorCode::InvalidValue, std::string(bindPath), detail::kindMismatch(kind, t->format, t->dimension)};
        slot = t->textureSlot;
        if (filterOpt || wrapOpt || wrapVOpt) {
            auto s = objects->samplerFor(filterOpt.value_or(t->filter), wrapOpt.value_or(t->wrap),
                                         wrapVOpt ? *wrapVOpt : wrapOpt ? *wrapOpt : t->wrapV);
            if (auto* err = std::get_if<Error>(&s)) return *err;
            samplerIndex = std::get<std::uint32_t>(s);
        } else {
            samplerIndex = t->samplerSlot;
        }
        out.textures.push_back(t);
        return {};
    };

    constexpr auto flat = render::TextureKind::Flat;
    for (std::size_t i = 0; i < frame.materials.size(); ++i) {
        const auto& m = frame.materials[i].second;
        auto& g = out.materials[i];
        g.baseColor[0] = m.baseColor.r; g.baseColor[1] = m.baseColor.g;
        g.baseColor[2] = m.baseColor.b; g.baseColor[3] = m.baseColor.a;
        g.emissive[0] = m.emissive.x; g.emissive[1] = m.emissive.y;
        g.emissive[2] = m.emissive.z; g.emissive[3] = m.metallic;
        std::copy(m.params.begin(), m.params.end(), g.params);
        g.roughness = m.roughness;
        g.cutoff = m.cutoff;
        g.alphaMode = m.effectiveAlphaMode();
        g.flags = (m.unlit ? 1u : 0u) | (m.distanceField ? 2u : 0u);
        g.normalScale = m.normalScale;
        g.occlusionStrength = m.occlusionStrength;
        g.extraBuffer = detail::noTexture;
        g.extraOffset = 0;

        const std::string matPath = "material." + (i < frame.materialNames.size() && !frame.materialNames[i].empty()
                                                       ? frame.materialNames[i] : std::to_string(i));
        if (auto e = resolveTex(m.baseTexture, flat, {}, {}, {}, matPath + ".baseTexture", g.texture, g.sampler)) return *e;
        if (m.unlit && m.shader.empty()) g.normalTexture = detail::noTexture;
        else if (auto e = resolveTex(m.normalTexture, flat, {}, {}, {}, matPath + ".normalTexture", g.normalTexture, g.normalSampler)) return *e;
        if (auto e = resolveTex(m.metallicRoughnessTexture, flat, {}, {}, {}, matPath + ".metallicRoughnessTexture", g.mrTexture, g.mrSampler)) return *e;
        if (auto e = resolveTex(m.occlusionTexture, flat, {}, {}, {}, matPath + ".occlusionTexture", g.occTexture, g.occSampler)) return *e;
        if (auto e = resolveTex(m.emissiveTexture, flat, {}, {}, {}, matPath + ".emissiveTexture", g.emissiveTexture, g.emissiveSampler)) return *e;

        if (m.extended()) {
            auto e = extensionOf(m);
            static constexpr const char* names[] = {".specularTexture", ".specularColorTexture", ".clearcoatTexture",
                                                    ".clearcoatRoughnessTexture", ".clearcoatNormalTexture", ".sheenColorTexture", ".sheenRoughnessTexture",
                                                    ".anisotropyTexture", ".iridescenceTexture", ".iridescenceThicknessTexture"};
            for (std::size_t k = 0; k < std::size(names); ++k) {
                const auto which = std::size_t(render::MaterialTexture::Specular) + k;
                if (auto error = resolveTex(m.texture(render::MaterialTexture(which)), flat, {}, {}, {}, matPath + names[k],
                                            e.slots[which].texture, e.slots[which].sampler))
                    return *error;
            }
            std::memcpy(&out.materials[nextExtension], &e, sizeof e);
            const auto at = nextExtension * sizeof(detail::MaterialGpu);
            if (at > UINT32_MAX) return Error{ErrorCode::OutOfRange, matPath, "more materials than a 4 GiB buffer holds"};
            g.extension = std::uint32_t(at);
            nextExtension += detail::materialsPerExtension;
        }

        const auto entryIt = m.shader.empty() ? materials->entries.end() : materials->entries.find(m.shader);
        if (entryIt != materials->entries.end() && entryIt->second.extraBytes > 0) {
            const auto& entry = entryIt->second;
            const std::size_t baseOff = out.extraBytes.size();
            out.extraBytes.resize(baseOff + entry.extraBytes, std::byte{0});
            for (const auto& u : entry.uniforms) {
                const auto uIt = m.uniforms.find(u.name);
                if (uIt == m.uniforms.end())
                    return Error{ErrorCode::MissingInput, matPath + ".uniforms." + u.name,
                                 "missing required uniform '" + u.name + "' for shader '" + m.shader + "'"};
                if (uIt->second.type != u.type)
                    return Error{ErrorCode::InvalidValue, matPath + ".uniforms." + u.name,
                                 "uniform '" + u.name + "' type does not match shader '" + m.shader + "'"};
                detail::writeUniform(out.extraBytes.data() + baseOff + u.offset, uIt->second);
            }
            for (std::size_t k = 0; k < entry.textures.size(); ++k) {
                const auto& [tName, tKind] = entry.textures[k];
                const auto tIt = m.textures.find(tName);
                if (tIt == m.textures.end() || !tIt->second.texture)
                    return Error{ErrorCode::MissingInput, matPath + ".textures." + tName,
                                 "missing required texture '" + tName + "' for shader '" + m.shader + "'"};
                std::uint32_t ts[2]{detail::noTexture, 0};
                if (auto e = resolveTex(tIt->second.texture, tKind, tIt->second.filter, tIt->second.wrap, tIt->second.wrapV,
                                        matPath + ".textures." + tName, ts[0], ts[1]))
                    return *e;
                if (ts[0] == detail::noTexture)
                    return Error{ErrorCode::InvalidValue, matPath + ".textures." + tName,
                                 "texture '" + tName + "' is not Sampled or not uploaded"};
                std::memcpy(out.extraBytes.data() + baseOff + entry.texturesOffset + k * 8, ts, 8);
            }
            for (std::size_t k = 0; k < entry.buffers.size(); ++k) {
                const auto& bName = entry.buffers[k];
                const auto bIt = m.buffers.find(bName);
                if (bIt == m.buffers.end() || !bIt->second)
                    return Error{ErrorCode::MissingInput, matPath + ".buffers." + bName,
                                 "missing required buffer '" + bName + "' for shader '" + m.shader + "'"};
                const auto h = bIt->second;
                const auto bvIt = bufVersion.find(handleKey(h.slot, h.generation));
                const std::uint64_t ver = bvIt != bufVersion.end() ? bvIt->second : 1u;
                const auto* bObj = objects->find(cache->object(h, ver));
                if (!bObj || !bObj->buffer || bObj->bufferSlot == detail::noTexture)
                    return Error{ErrorCode::InvalidValue, matPath + ".buffers." + bName,
                                 "buffer '" + bName + "' must have BufferUsage::Storage and be uploaded"};
                out.buffers.push_back(bObj);
                std::memcpy(out.extraBytes.data() + baseOff + entry.buffersOffset + k * 4, &bObj->bufferSlot, 4);
            }
            g.extraOffset = static_cast<std::uint32_t>(baseOff);
        }
    }
    return out;
}
}
