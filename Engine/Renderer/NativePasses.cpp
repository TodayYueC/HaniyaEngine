// Graph nodes of passes that native extensions record.
#include "PipelineGraph.hpp"

namespace haniya::renderer::detail {
namespace {
Result<std::vector<NativeMesh>> meshesOf(Renderer::Impl& impl, gpu::CommandList& list, const render::Frame& frame) {
    std::vector<NativeMesh> out;
    for (std::size_t i = 0; i < frame.meshes.size(); ++i) {
        const auto& source = frame.meshSources[i];
        const auto* object = impl.objects->find(impl.cache->object(frame.meshes[i].first, source.version));
        if (!object || !object->buffer) return Error{ErrorCode::StaleHandle, "native.meshes", "mesh '" + frame.meshes[i].second + "' is not uploaded"};
        list.use(object->buffer);
        list.use(object->indices.buffer);
        NativeMesh mesh{frame.meshes[i].first, source.version, object->buffer, object->indices.buffer, object->indices.offset, object->vertexBase & ~15u};
        mesh.vertices = render::vertexCount(*source.data);
        mesh.indices = static_cast<std::uint32_t>(source.data->indices.size());
        mesh.wideIndices = object->wideIndices;
        mesh.topology = object->topology;
        mesh.positionStride = source.data->colors.empty() ? 20 : sizeof(Vertex);  // See GpuDevice::upload.
        if (object->customLayout)
            for (const auto& a : source.data->layout.attributes)
                if (a.name == "position" || a.name == "aPosition") {
                    mesh.positionOffset = object->streamOffsets[a.stream] + a.offset;
                    mesh.positionStride = source.data->layout.streams[a.stream].stride;
                    mesh.positionFormat = a.format;
                    mesh.positionComponents = a.components;
                }
        out.push_back(mesh);
    }
    return out;
}
}  // namespace

// What the pass uses, declared like the inputs of a shader that takes whatever it is given.
Materials::Impl::Entry nativeInputs(const RenderPassDesc& p) {
    Materials::Impl::Entry entry;
    entry.anything = true;
    for (const auto& [name, _] : p.textures) entry.textures.push_back({name, {}});
    for (const auto& [name, _] : p.storageTextures) entry.storageTextures.push_back({name, {}});
    for (const auto& [name, _] : p.buffers) entry.buffers.push_back(name);
    return entry;
}

Status PipelineGraphBuilder::nativeNode(const RenderPassDesc& p, PassNode& node) {
    const std::string path = "pipeline.pass." + p.name;
    if (!opt.native) return Error{ErrorCode::Unsupported, path + ".native", "nothing here records '" + p.native + "'"};
    const bool draws = p.kind == PassKind::Graphics;
    if (!draws && (!p.outputs.empty() || p.outputTexture || !p.outputTarget.empty() || !p.depthName().empty()))
        return Error{ErrorCode::InvalidValue, path, "only a pass of kind graphics has outputs; write into storageTextures instead"};
    node.hasSideEffects = true;  // It may work on things that the engine does not know.
    const GraphTexture inColor = currentColor;
    HANIYA_TRY(inputs, packInputs(impl, graph, ctx.frame, opt, p, path, nativeInputs(p), namedTargets, inColor, depthImage));
    node.textures = std::move(inputs.texAccesses);
    node.buffers = std::move(inputs.bufAccesses);

    std::vector<Output> outs;
    GraphTexture depth;
    PassSamples ms;
    std::optional<Output> scene;  // The new picture, and the old one goes into it first.
    if (draws) {
        HANIYA_TRY(all, outputsOf(p));
        outs = std::move(all);
        HANIYA_TRY(named, depthOf(p, outs[0]));
        depth = named;
        if (readsSceneColor(p))
            for (auto& out : outs)
                if (out.texture == inColor) {
                    if (p.multisample) return Error{ErrorCode::InvalidValue, path + ".multisample", "the pass reads the picture that it draws into; draw into a target instead"};
                    currentColor = out.texture = graph.createTexture(p.name + ".color", {width, height, currentColorFmt, gpu::RenderTarget | gpu::Sampled, "pass pingpong"});
                    if (!out.clear) scene = out;
                }
        HANIYA_TRY(smooth, samplesOf(p, outs, depth));
        ms = std::move(smooth);
        drawInto(outs, ms, depth, p, node);
    }
    node.run = [this, &p, outs, depth, ms, scene, inColor, draws](gpu::CommandList& l) -> Status {
        NativePass pass{p, l, ctx.frame, opt.time, draws ? outs[0].width : width, draws ? outs[0].height : height, draws};
        const auto textureOf = [&](const std::string& target, render::TextureHandle handle) -> Result<gpu::TextureHandle> {
            if (target == "sceneColor") return graph.texture(inColor);
            if (target == "sceneDepth") return graph.texture(depthImage);
            if (!target.empty()) return graph.texture(namedTargets.at(target));
            HANIYA_TRY(object, resolveResourceTex(impl, ctx.frame, opt, handle, "pipeline.pass." + p.name));
            return object->texture;
        };
        for (const auto& [name, ref] : p.textures) {
            HANIYA_TRY(texture, textureOf(ref.target, ref.texture));
            l.use(texture);
            pass.images[name] = {texture, NativeUse::Sampled};
        }
        for (const auto& [name, ref] : p.storageTextures) {
            HANIYA_TRY(texture, textureOf(ref.target, ref.texture));
            l.useStorage(texture);
            pass.images[name] = {texture, NativeUse::Storage, ref.mip, ref.layer};
        }
        if (impl.pipes.rehearsing) return {};  // The extension makes its own.
        for (const auto& [name, ref] : p.buffers) {
            HANIYA_TRY(object, resolveResourceBuf(impl, ctx.frame, opt, ref.buffer, "pipeline.pass." + p.name));
            l.use(object->buffer);
            pass.buffers[name] = object->buffer;
        }
        for (std::size_t i = 0; i < outs.size(); ++i)
            pass.images[p.outputs.empty() ? "color" : std::next(p.outputs.begin(), i)->first] =
                {graph.texture(ms.colours.empty() ? outs[i].texture : ms.colours[i]), NativeUse::Color, ms.colours.empty() ? outs[i].mip : 0, ms.colours.empty() ? outs[i].layer : 0};
        if (depth) pass.images["depth"] = {graph.texture(ms.depth ? ms.depth : depth), NativeUse::Depth};
        if (ctx.mainView || p.camera || p.viewIndex) {
            HANIYA_TRY(view, viewOf(p, pass.width, pass.height, {}));
            auto& rows = pass.viewProjection.emplace();
            std::memcpy(rows.data(), view.rows, sizeof rows);
            pass.eye = {view.eye[0], view.eye[1], view.eye[2]};
        }
        pass.meshes = [&] { return meshesOf(impl, l, ctx.frame); };
        l.barrier();
        if (draws)
            if (auto e = beginOutputs(l, p, outs, ms, depth, scene, inColor)) return e;
        if (auto e = opt.native(pass)) return Error{e->code, "pipeline.pass." + p.name + (e->path.empty() ? "" : "." + e->path), e->message};
        if (draws) l.endPass();
        l.barrier();
        return {};
    };
    return {};
}
}  // namespace haniya::renderer::detail
