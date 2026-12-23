// Pipeline caching, resource resolution, and binding packing for declarative GraphicsPass / ComputePass.
#include "CustomPasses.hpp"

#include <algorithm>
#include <cstring>

namespace haniya::renderer::detail {

CustomPassState::~CustomPassState() {
    if (!device) return;
    for (auto& [k, p] : computePipes) device->destroy(p);
    for (auto& [k, p] : graphicsPipes) device->destroy(p);
}

Result<gpu::PipelineHandle> CustomPassState::computePipeline(const Materials::Impl& materials, const std::string& name) {
    const auto it = materials.entries.find(name);
    if (it == materials.entries.end() || it->second.mode != ShaderMode::Compute)
        return Error{ErrorCode::MissingInput, "pipeline.shader." + name, "compute shader '" + name + "' is not compiled"};
    const auto key = std::pair{name, it->second.generation};
    if (auto found = computePipes.find(key); found != computePipes.end())
        return found->second;
    for (auto pit = computePipes.begin(); pit != computePipes.end();) {
        if (pit->first.first == name && pit->first.second != it->second.generation) {
            device->destroy(pit->second);
            pit = computePipes.erase(pit);
        } else {
            ++pit;
        }
    }
    const auto* entry = it->second.shader.find("csMain");
    if (!entry)
        return Error{ErrorCode::MissingInput, "pipeline.shader." + name, "missing csMain entry point"};
    HANIYA_TRY(p, device->createPipeline(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(PassConstants), "compute " + name}));
    computePipes.emplace(key, p);
    return p;
}

Result<CustomPassState::Shader> CustomPassState::graphicsShader(const Materials::Impl& materials, const std::string& name) {
    if (auto it = materials.entries.find(name); it != materials.entries.end() && (it->second.mode == ShaderMode::Raw || it->second.mode == ShaderMode::Pass))
        return Shader{&it->second, it->second.mode == ShaderMode::Raw, false};
    if (auto it = materials.effects.find(name); it != materials.effects.end()) return Shader{&it->second, false, true};
    return Error{ErrorCode::MissingInput, "pipeline.shader." + name, "graphics pass shader '" + name + "' is not compiled (expected Raw, Pass, or Effect)"};
}

Result<gpu::PipelineHandle> CustomPassState::graphicsPipeline(const Materials::Impl& materials, const RenderPassDesc& pass,
                                                              std::vector<gpu::Format> formats, std::vector<gpu::ColorState> states,
                                                              std::optional<gpu::Format> depth, std::uint32_t samples) {
    HANIYA_TRY(shader, graphicsShader(materials, pass.shader));
    const auto stencil = depth && gpu::hasStencil(*depth) ? mapStencil(pass.pixels.stencil) : std::nullopt;
    const auto compare = depth && pass.depthTest ? mapCompare(pass.pixels.depthCompare) : gpu::CompareOp::Always;
    const GfxKey key{pass.shader, shader.effect, shader.entry->generation, formats, depth, states, pass.cull, pass.depthTest, pass.depthWrite, compare, stencil, samples};
    if (auto found = graphicsPipes.find(key); found != graphicsPipes.end())
        return found->second;
    std::erase_if(graphicsPipes, [&](const auto& old) {
        const bool stale = old.first.name == key.name && old.first.effect == key.effect && old.first.generation != key.generation;
        if (stale) device->destroy(old.second);
        return stale;
    });
    const auto* vs = shader.entry->shader.find(shader.raw ? "vsMain" : shader.effect ? "effectVertex" : "passVert");
    const auto* fs = shader.entry->shader.find(shader.raw ? "fsMain" : shader.effect ? "effectFragment" : "passFrag");
    if (!vs || !fs)
        return Error{ErrorCode::MissingInput, "pipeline.shader." + pass.shader, "missing vertex or fragment entry"};
    gpu::GraphicsPipelineDesc d;
    d.vertex = {vs->spirv, vs->name};
    d.fragment = {fs->spirv, fs->name};
    d.colors = std::move(formats);
    d.colorStates = std::move(states);
    d.depth = depth;
    d.cull = mapCull(pass.cull);
    d.depthWrite = depth && pass.depthWrite;
    d.depthCompare = compare;
    d.stencil = stencil;
    d.samples = samples;
    d.pushConstantBytes = shader.raw ? sizeof(Constants) : shader.effect ? sizeof(EffectConstants) : sizeof(PassConstants);
    d.label = "pass " + pass.name;
    HANIYA_TRY(p, device->createPipeline(d));
    graphicsPipes.emplace(key, p);
    return p;
}

std::uint32_t mapTargetUsage(render::TextureUsage u, render::PixelFormat f) noexcept {
    using U = render::TextureUsage;
    std::uint32_t out = 0;
    if (render::hasUsage(u, U::Sampled)) out |= gpu::Sampled;
    if (render::hasUsage(u, U::RenderTarget))
        out |= (f == render::PixelFormat::D32F ? gpu::DepthTarget : gpu::RenderTarget);
    if (render::hasUsage(u, U::Storage)) out |= gpu::StorageImage;
    if (render::hasUsage(u, U::TransferSrc)) out |= gpu::CopySource;
    if (render::hasUsage(u, U::TransferDst)) out |= gpu::CopyDestination;
    return out;
}

Result<const GpuDevice::Impl::Object*> resolveResourceTex(Renderer::Impl& impl, const render::Frame& frame,
                                                          const Options& options, render::TextureHandle h,
                                                          std::string_view path) {
    if (!h) return Error{ErrorCode::InvalidValue, std::string(path), "null texture handle"};
    if (options.resources) {
        if (auto e = impl.cache->ensureTexture(*options.resources, h, frame.key.frame))
            return *e;
    }
    std::uint64_t id = 0;
    for (std::size_t i = 0; i < frame.textures.size(); ++i)
        if (frame.textures[i].first == h) {
            id = impl.cache->object(h, i < frame.textureVersions.size() ? frame.textureVersions[i] : 1u);
            break;
        }
    if (!id) id = impl.cache->object(h);
    const auto* obj = impl.objects->find(id);
    if (!obj || !obj->texture)
        return Error{ErrorCode::StaleHandle, std::string(path), "texture handle is not uploaded"};
    return obj;
}

Result<const GpuDevice::Impl::Object*> resolveResourceBuf(Renderer::Impl& impl, const render::Frame& frame,
                                                          const Options& options, render::BufferHandle h,
                                                          std::string_view path) {
    if (!h) return Error{ErrorCode::InvalidValue, std::string(path), "null buffer handle"};
    if (options.resources) {
        if (auto e = impl.cache->ensureBuffer(*options.resources, h, frame.key.frame))
            return *e;
    }
    std::uint64_t id = 0;
    for (const auto& b : frame.buffers)
        if (b.handle == h) { id = impl.cache->object(h, b.version); break; }
    if (!id) id = impl.cache->object(h);
    const auto* obj = impl.objects->find(id);
    if (!obj || !obj->buffer)
        return Error{ErrorCode::StaleHandle, std::string(path), "buffer handle is not uploaded"};
    return obj;
}

Result<std::pair<std::uint32_t, std::uint32_t>> offscreenPassExtent(
    Renderer::Impl& impl, const render::Frame& frame, const Options& options,
    const RenderPassDesc& pass, std::uint32_t mainW, std::uint32_t mainH) {
    const std::string path = "pipeline.pass." + pass.name;
    if (pass.outputTexture) {
        HANIYA_TRY(obj, resolveResourceTex(impl, frame, options, pass.outputTexture, path + ".outputTexture"));
        HANIYA_TRY(td, impl.device->describe(obj->texture));
        return std::pair{std::max(1u, td.width >> pass.outputMip), std::max(1u, td.height >> pass.outputMip)};
    }
    if (!pass.outputTarget.empty() && pass.outputTarget != "sceneColor") {
        for (const auto& t : options.pipeline.targets)
            if (t.name == pass.outputTarget)
                return resolveTargetExtent(mainW, mainH, t.width, t.height, t.scale, "pipeline.target." + t.name);
        return Error{ErrorCode::MissingInput, path + ".outputTarget", "unknown render target '" + pass.outputTarget + "'"};
    }
    return std::pair{mainW, mainH};
}

Result<PackedPass> packPassBindings(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame,
    const Options& options, const RenderPassDesc& pass, const Materials::Impl::Entry* entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor,
    GraphTexture depthImage, bool isEffect) {
    PackedPass out;
    const std::string ppath = "pipeline.pass." + pass.name;
    if (entry && !isEffect) {
        HANIYA_TRY(inputs, packInputs(impl, graph, frame, options, pass, ppath, *entry, namedTargets, curSceneColor, depthImage));
        out = std::move(inputs);
    }
    if (pass.kind == PassKind::Graphics && pass.draw.indirectBuffer) {
        HANIYA_TRY(bObj, resolveResourceBuf(impl, frame, options, pass.draw.indirectBuffer, ppath + ".indirectBuffer"));
        out.indirectBuf = bObj->buffer;
        out.bufAccesses.push_back({graph.importBuffer(bObj->buffer, ppath + ".indirect"), GraphAccess::BufferRead});
    }
    return out;
}

Result<PackedPass> packInputs(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, const Options& options,
    const render::ShaderInputs& pass, const std::string& ppath, const Materials::Impl::Entry& declared,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor, GraphTexture depthImage) {
    PackedPass out;
    const auto* entry = &declared;
    // Validates every binding and registers its graph access; uploadRuntimeBindings writes the values
    // inside the pass, once transient targets have textures.
    for (const auto& u : entry->uniforms) {
        const auto it = pass.uniforms.find(u.name);
        if (it == pass.uniforms.end())
            return Error{ErrorCode::MissingInput, ppath + ".uniforms." + u.name, "missing required uniform '" + u.name + "'"};
        if (it->second.type != u.type)
            return Error{ErrorCode::InvalidValue, ppath + ".uniforms." + u.name, "uniform type mismatch for '" + u.name + "'"};
    }
    const auto suits = [&](render::TextureKind kind, render::PixelFormat format, render::TextureDimension dimension, const std::string& path) -> Status {
        if (entry->anything || render::fits(kind, format, dimension)) return {};
        return Error{ErrorCode::InvalidValue, path, kindMismatch(kind, format, dimension)};
    };
    const auto suitsTarget = [&](render::TextureKind kind, const std::string& target, const std::string& path) -> Status {
        auto format = target == "sceneDepth" ? render::PixelFormat::D32F : render::PixelFormat::RGBA16F;
        for (const auto& t : options.pipeline.targets)
            if (t.name == target) format = t.format;
        return suits(kind, format, render::TextureDimension::Tex2D, path);
    };
    for (const auto& [tName, tKind] : entry->textures) {
        const auto it = pass.textures.find(tName);
        if (it == pass.textures.end())
            return Error{ErrorCode::MissingInput, ppath + ".textures." + tName, "missing required texture '" + tName + "'"};
        const auto& ref = it->second;
        if (!ref.target.empty() && ref.texture)
            return Error{ErrorCode::InvalidValue, ppath + ".textures." + tName, "specify either target or texture handle, not both"};
        if (!ref.target.empty())
            if (auto e = suitsTarget(tKind, ref.target, ppath + ".textures." + tName)) return *e;
        if (!curSceneColor && (ref.target == "sceneColor" || ref.target == "sceneDepth"))
            return Error{ErrorCode::InvalidValue, ppath + ".textures." + tName, "the scene is still being drawn; read " + ref.target + " in a later pass"};
        if (ref.target == "sceneColor") {
            out.texAccesses.push_back({curSceneColor, GraphAccess::Sampled});
        } else if (ref.target == "sceneDepth") {
            out.texAccesses.push_back({depthImage, GraphAccess::DepthRead});
        } else if (!ref.target.empty()) {
            const auto tit = namedTargets.find(ref.target);
            if (tit == namedTargets.end())
                return Error{ErrorCode::MissingInput, ppath + ".textures." + tName, "unknown target '" + ref.target + "'"};
            out.texAccesses.push_back({tit->second, GraphAccess::Sampled});
        } else {
            HANIYA_TRY(obj, resolveResourceTex(impl, frame, options, ref.texture, ppath + ".textures." + tName));
            if (obj->textureSlot == noTexture)
                return Error{ErrorCode::InvalidValue, ppath + ".textures." + tName, "texture lacks Sampled usage"};
            if (auto e = suits(tKind, obj->format, obj->dimension, ppath + ".textures." + tName)) return *e;
            out.texAccesses.push_back({graph.importTexture(obj->texture, tName), GraphAccess::Sampled});
        }
    }
    for (const auto& bName : entry->buffers) {
        const auto it = pass.buffers.find(bName);
        if (it == pass.buffers.end())
            return Error{ErrorCode::MissingInput, ppath + ".buffers." + bName, "missing required buffer '" + bName + "'"};
        HANIYA_TRY(obj, resolveResourceBuf(impl, frame, options, it->second.buffer, ppath + ".buffers." + bName));
        if (obj->bufferSlot == noTexture)
            return Error{ErrorCode::InvalidValue, ppath + ".buffers." + bName, "buffer lacks Storage usage"};
        const GraphAccess acc = it->second.access == BufferAccess::Write     ? GraphAccess::BufferWrite
                              : it->second.access == BufferAccess::ReadWrite ? GraphAccess::BufferReadWrite
                                                                             : GraphAccess::BufferRead;
        out.bufAccesses.push_back({graph.importBuffer(obj->buffer, bName), acc});
    }
    struct Stored {
        GraphTexture texture;
        GraphAccess access;
        std::uint32_t mip, layer;
    };
    std::vector<Stored> stored;
    for (const auto& [stName, stKind] : entry->storageTextures) {
        const auto it = pass.storageTextures.find(stName);
        if (it == pass.storageTextures.end())
            return Error{ErrorCode::MissingInput, ppath + ".storageTextures." + stName, "missing required storageTexture '" + stName + "'"};
        const auto& ref = it->second;
        if (!ref.target.empty() && ref.texture)
            return Error{ErrorCode::InvalidValue, ppath + ".storageTextures." + stName, "specify either target or texture handle, not both"};
        const GraphAccess acc = ref.access == StorageAccess::Read  ? GraphAccess::StorageRead
                              : ref.access == StorageAccess::Write ? GraphAccess::StorageWrite
                                                                   : GraphAccess::StorageReadWrite;
        if (!ref.target.empty()) {
            const auto tit = namedTargets.find(ref.target);
            if (tit == namedTargets.end())
                return Error{ErrorCode::MissingInput, ppath + ".storageTextures." + stName, "unknown target '" + ref.target + "'"};
            if (!(graph.textureDesc(tit->second).usage & gpu::StorageImage))
                return Error{ErrorCode::InvalidValue, ppath + ".storageTextures." + stName, "target lacks StorageImage usage"};
            if (auto e = suitsTarget(stKind, ref.target, ppath + ".storageTextures." + stName)) return *e;
            stored.push_back({tit->second, acc, ref.mip, ref.layer});
        } else {
            HANIYA_TRY(obj, resolveResourceTex(impl, frame, options, ref.texture, ppath + ".storageTextures." + stName));
            HANIYA_TRY(td, impl.device->describe(obj->texture));
            if (!(td.usage & gpu::StorageImage))
                return Error{ErrorCode::InvalidValue, ppath + ".storageTextures." + stName, "texture lacks StorageImage usage"};
            // One layer or face is an ordinary 2D image.
            const auto seen = obj->dimension == render::TextureDimension::Tex3D ? obj->dimension : render::TextureDimension::Tex2D;
            if (auto e = suits(stKind, obj->format, seen, ppath + ".storageTextures." + stName)) return *e;
            stored.push_back({graph.importTexture(obj->texture, stName), acc, ref.mip, ref.layer});
        }
    }
    // One dispatch may fill several levels or layers of a texture, which the graph sees as a whole.
    for (std::size_t i = 0; i < stored.size(); ++i) {
        const auto same = [&](const Stored& s) { return s.texture == stored[i].texture; };
        if (std::find_if(stored.begin(), stored.begin() + i, same) != stored.begin() + i) continue;
        const auto apart = [&](const Stored& s) { return std::ranges::count_if(stored, [&](const Stored& o) { return same(o) && o.mip == s.mip && o.layer == s.layer; }) == 1; };
        const bool several = std::ranges::count_if(stored, same) > 1;
        if (several && std::ranges::all_of(stored, [&](const Stored& s) { return !same(s) || apart(s); })) out.texAccesses.push_back({stored[i].texture, GraphAccess::StorageReadWrite});
        else for (const auto& s : stored) if (same(s)) out.texAccesses.push_back({s.texture, s.access});
    }
    // What the shader reads through source() and sceneDepth().
    if (entry->readsColor) out.texAccesses.push_back({curSceneColor, GraphAccess::Sampled});
    if (entry->readsDepth) out.texAccesses.push_back({depthImage, GraphAccess::DepthRead});
    // Also register any extra undeclared pass.textures / pass.buffers (e.g. ShaderMode::Pass reading sceneColor/sceneDepth via built-ins).
    for (const auto& [k, ref] : pass.textures) {
        if (std::ranges::any_of(entry->textures, [&](const auto& t) { return t.name == k; })) continue;
        if (ref.target == "sceneColor") out.texAccesses.push_back({curSceneColor, GraphAccess::Sampled});
        else if (ref.target == "sceneDepth") out.texAccesses.push_back({depthImage, GraphAccess::DepthRead});
    }
    return out;
}

Result<std::vector<std::byte>> inputBytes(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, const Options& options,
    const render::ShaderInputs& pass, const std::string& ppath, const Materials::Impl::Entry& entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor, GraphTexture depthImage) {
    std::vector<std::byte> extra(std::max<std::uint32_t>(entry.extraBytes, 4), std::byte{0});
    for (const auto& u : entry.uniforms)
        writeUniform(extra.data() + u.offset, pass.uniforms.at(u.name));
    for (std::size_t i = 0; i < entry.textures.size(); ++i) {
        const auto& ref = pass.textures.at(entry.textures[i].name);
        gpu::TextureHandle th{};
        render::Filter defFilter = render::Filter::Linear;
        render::Wrap defWrap = render::Wrap::Clamp, defWrapV = render::Wrap::Clamp;
        if (ref.target == "sceneColor") {
            th = graph.texture(curSceneColor);
        } else if (ref.target == "sceneDepth") {
            th = graph.texture(depthImage);
            defFilter = render::Filter::Nearest;
        } else if (!ref.target.empty()) {
            th = graph.texture(namedTargets.at(ref.target));
            if (gpu::isDepth(graph.textureDesc(namedTargets.at(ref.target)).format))
                defFilter = render::Filter::Nearest;
        } else {
            HANIYA_TRY(obj, resolveResourceTex(impl, frame, options, ref.texture, ppath));
            th = obj->texture;
            defFilter = obj->filter;
            defWrap = obj->wrap;
            defWrapV = obj->wrapV;
            HANIYA_TRY(td, impl.device->describe(th));
            if (gpu::isDepth(td.format)) defFilter = render::Filter::Nearest;
        }
        HANIYA_TRY(tSlot, impl.device->bindless(th));
        HANIYA_TRY(sSlot, impl.objects->samplerFor(ref.filter.value_or(defFilter), ref.wrap.value_or(defWrap),
                                                    ref.wrapV ? *ref.wrapV : ref.wrap.value_or(defWrapV)));
        const std::uint32_t pair[2]{tSlot, sSlot};
        std::memcpy(extra.data() + entry.texturesOffset + i * 8, pair, 8);
    }
    for (std::size_t i = 0; i < entry.buffers.size(); ++i) {
        const auto& ref = pass.buffers.at(entry.buffers[i]);
        HANIYA_TRY(obj, resolveResourceBuf(impl, frame, options, ref.buffer, ppath));
        std::memcpy(extra.data() + entry.buffersOffset + i * 4, &obj->bufferSlot, 4);
    }
    for (std::size_t i = 0; i < entry.storageTextures.size(); ++i) {
        const auto& ref = pass.storageTextures.at(entry.storageTextures[i].name);
        gpu::TextureHandle th{};
        if (!ref.target.empty()) th = graph.texture(namedTargets.at(ref.target));
        else {
            HANIYA_TRY(obj, resolveResourceTex(impl, frame, options, ref.texture, ppath));
            th = obj->texture;
        }
        HANIYA_TRY(sSlot, impl.device->storageBindless(th, ref.mip, ref.layer));
        std::memcpy(extra.data() + entry.storageOffset + i * 4, &sSlot, 4);
    }
    return extra;
}

Result<std::pair<std::uint32_t, std::uint32_t>> uploadRuntimeBindings(
    Renderer::Impl& impl, PassGraph& graph, const render::Frame& frame, gpu::CommandList& list,
    const Options& options, const RenderPassDesc& pass, const Materials::Impl::Entry& entry,
    const std::map<std::string, GraphTexture>& namedTargets, GraphTexture curSceneColor,
    GraphTexture depthImage, bool isRaw) {
    if (entry.extraBytes == 0 && !isRaw)
        return std::pair{noTexture, noTexture};
    HANIYA_TRY(extra, inputBytes(impl, graph, frame, options, pass, "pipeline.pass." + pass.name, entry, namedTargets, curSceneColor, depthImage));
    HANIYA_TRY(extraBuf, impl.device->createBuffer({extra.size(), gpu::Storage, gpu::Memory::Device, "pass bindings"}, extra));
    list.use(extraBuf);
    list.release(extraBuf);
    HANIYA_TRY(extraSlot, impl.device->bindless(extraBuf));
    std::uint32_t rawMatSlot = noTexture;
    if (isRaw) {
        MaterialGpu dummy{};
        dummy.extraBuffer = extraSlot;
        dummy.extraOffset = 0;
        HANIYA_TRY(mBuf, impl.device->createBuffer({sizeof(MaterialGpu), gpu::Storage, gpu::Memory::Device, "pass raw mat"},
                                                   std::as_bytes(std::span(&dummy, 1))));
        list.use(mBuf);
        list.release(mBuf);
        HANIYA_TRY(ms, impl.device->bindless(mBuf));
        rawMatSlot = ms;
    }
    return std::pair{extraSlot, rawMatSlot};
}

Result<std::map<std::string, GraphTexture>> registerPipelineTargets(
    PassGraph& graph, const RenderPipelineDesc& pipeline, std::uint32_t width, std::uint32_t height, gpu::Format depth) {
    std::map<std::string, GraphTexture> namedTargets;
    for (const auto& td : pipeline.targets) {
        const std::string tpath = "pipeline.target." + td.name;
        if (td.name.empty() || td.name == "sceneColor" || td.name == "sceneDepth")
            return Error{ErrorCode::InvalidValue, tpath, "target name must be non-empty and not reserved ('sceneColor'/'sceneDepth')"};
        if (namedTargets.contains(td.name))
            return Error{ErrorCode::Conflict, tpath, "duplicate render target name '" + td.name + "'"};
        if (td.format == render::PixelFormat::D32F && render::hasUsage(td.usage, render::TextureUsage::Storage))
            return Error{ErrorCode::InvalidValue, tpath, "depth target cannot have Storage usage"};
        const std::uint32_t usage = mapTargetUsage(td.usage, td.format);
        if (usage == 0)
            return Error{ErrorCode::InvalidValue, tpath, "target has no usage flags"};
        HANIYA_TRY(ext, resolveTargetExtent(width, height, td.width, td.height, td.scale, tpath));
        gpu::TextureDesc gd{ext.first, ext.second, td.format == render::PixelFormat::D32F ? depth : mapPixelFormat(td.format), usage, "rt " + td.name};
        namedTargets.emplace(td.name, graph.createTexture(td.name, gd));
    }
    return namedTargets;
}

}  // namespace haniya::renderer::detail
