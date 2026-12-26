// Making pipelines before a frame needs them. A rehearsal records the frame with a renderer of its own whose images
// are small, asks for every pipeline that comes up on the way and throws the commands away.
#include "FrameRecorder.hpp"

#include <algorithm>
#include <sstream>

namespace haniya::renderer {
using namespace detail;

namespace {
// Whatever decides which pipelines a frame takes, as text. Numbers that shaders read are not in it; a frame whose look
// is known to be ready may still wait for something this leaves out, and is drawn right.
class Look {
public:
    template<class T> Look& operator<<(const T& value) {
        if constexpr (std::is_same_v<T, std::string>) text_ << value.size() << ':' << value;
        else if constexpr (std::is_enum_v<T>) text_ << int(value);
        else text_ << value;
        text_ << ' ';
        return *this;
    }
    Look& operator<<(const render::PixelState& p) {
        *this << p.depthCompare << p.channels << p.blend.has_value() << p.stencil.has_value();
        if (p.blend) *this << *p.blend;
        if (const auto& s = p.stencil) *this << s->compare << int(s->reference) << int(s->readMask) << int(s->writeMask) << s->fail << s->depthFail << s->pass;
        return *this;
    }
    Look& operator<<(const render::BlendState& b) {
        for (const auto& part : {b.color, b.alpha}) *this << part.src << part.dst << part.op;
        return *this;
    }
    template<class H> Look& handle(const H& h) { return *this << h.slot << h.generation; }
    std::string text() const { return text_.str(); }

private:
    std::ostringstream text_;
};

std::string lookOf(const render::Frame& frame, gpu::Format format, const Options& o, const Materials::Impl& materials) {
    Look look;
    const auto shader = [&](const std::string& name) {
        const auto it = materials.entries.find(name);
        look << name << (it == materials.entries.end() ? 0 : it->second.generation);
    };
    look << format << o.threeD << o.canvas << o.antialias.samples << o.antialias.temporal << o.antialias.post << (o.renderScale == 1);
    look << (o.shadows && std::ranges::any_of(frame.lights, [](const auto& l) { return l.light.castShadows; }));
    look << allUnlit(frame) << o.effects.size();
    for (const auto& name : o.effects) {
        const auto it = materials.effects.find(name);
        look << name << (it == materials.effects.end() ? 0 : it->second.generation);
    }
    shader(o.skyShader), shader(o.fogShader);
    look << o.atmosphere.has_value();
    if (const auto& a = o.atmosphere) {
        shader(a->sky.shader), shader(a->fog.enabled ? a->fog.shader : std::string());
        look << a->hdr << (a->bloom.enabled && a->bloom.intensity > 0 && a->bloom.iterations > 0) << (a->sky.mode == SkyMode::None) << bool(a->sky.texture)
             << (a->ibl.enabled && a->ibl.intensity != 0) << bool(a->ibl.irradiance);
    }
    look << o.pipeline.scene << o.pipeline.targets.size();
    for (const auto& t : o.pipeline.targets) look << t.name << t.format;
    for (const auto& p : o.pipeline.passes) {
        look << p.name << p.kind << p.slot << p.native << p.outputTarget << p.depthTarget << p.clearDepth.value_or(p.renderScene) << p.renderScene
             << (p.queue ? int(*p.queue) : -1) << p.renderSky << p.blend << p.cull << p.pixels << p.depthTest << p.depthWrite << p.multisample << p.attachSceneDepth;
        shader(p.shader);
        look.handle(p.outputTexture) << p.outputs.size();
        for (const auto& [name, out] : p.outputs) {
            look << name << out.target << out.blend << int(out.channels) << out.blendState.has_value();
            look.handle(out.texture);
            if (out.blendState) look << *out.blendState;
        }
    }
    return look.text();
}

// What passes leave behind for later frames: which ones do, in their order.
std::string lasting(const RenderPipelineDesc& pipeline) {
    Look out;
    for (const auto& p : pipeline.passes) {
        const bool writes = !p.native.empty() || p.outputTexture || std::ranges::any_of(p.outputs, [](const auto& o) { return bool(o.second.texture); }) ||
                            std::ranges::any_of(p.storageTextures, [](const auto& t) { return t.second.texture && t.second.access != StorageAccess::Read; }) ||
                            std::ranges::any_of(p.buffers, [](const auto& b) { return b.second.access != BufferAccess::Read; });
        if (!writes) continue;
        out << p.name << p.shader << p.native;
        for (const auto n : p.dispatch) out << n;
        out.handle(p.outputTexture);
        for (const auto& [name, t] : p.storageTextures) out.handle(t.texture);
        for (const auto& [name, b] : p.buffers) out.handle(b.buffer);
    }
    return out.text();
}

bool present(const Options& o) {
    const auto& r = *o.resources;
    const auto is = [&](auto handle) { return !handle || r.check(handle) == std::nullopt; };
    const auto all = [&](const render::ShaderInputs& in) {
        return std::ranges::all_of(in.textures, [&](const auto& t) { return is(t.second.texture); }) &&
               std::ranges::all_of(in.storageTextures, [&](const auto& t) { return is(t.second.texture); }) &&
               std::ranges::all_of(in.buffers, [&](const auto& b) { return is(b.second.buffer); });
    };
    if (const auto& a = o.atmosphere)
        if (!is(a->sky.texture) || !is(a->ibl.irradiance) || !is(a->ibl.reflections) || !is(a->lut.texture) || !all(a->sky.inputs) || !all(a->fog.inputs)) return false;
    return std::ranges::all_of(o.pipeline.passes, [&](const auto& p) {
        return is(p.outputTexture) && is(p.draw.indirectBuffer) && all(p) && std::ranges::all_of(p.outputs, [&](const auto& out) { return is(out.second.texture); });
    });
}
}  // namespace

void Renderer::Impl::expect(std::span<const render::MaterialData* const> wanted) {
    const bool before = std::exchange(pipes.rehearsing, true);
    for (const auto& shape : shapes)
        for (const auto* material : wanted) {
            const bool solid = !material->isBlended();
            // A pass whose output has a shader compiled together with that of the material, or fog, takes only what a build has seen.
            const auto want = [&](Kind kind) {
                const auto* name = &shaderOf(material->shader, kind);
                const auto entry = materials->entries.find(*name);
                static const std::string standard;
                if (shape.output && !name->empty() && entry->second.mode != ShaderMode::Hooks) name = &standard;
                if ((!shape.fog.empty() || shape.output) && !materials->knows({*name, shape.fog, shape.output ? shape.output->shader : std::string()})) return;
                (void)pipeline(*name, kind, *material, shape.format, shape.unlit, render::Topology::Triangles, shape.fog, shape.samples, shape.depth,
                               shape.output ? &*shape.output : nullptr);
            };
            using Queue = render::SceneQueue;
            if (shape.kind == Kind::Shadow) {
                if (solid) want(Kind::Shadow);
            } else if (shape.kind == Kind::Motion) {
                want(Kind::Motion);
            } else {
                if (solid && (shape.queue == Queue::All || shape.queue == Queue::Opaque)) want(Kind::Opaque);
                if (shape.queue == Queue::All || shape.queue == Queue::Transparent) want(Kind::Blended);  // What is solid too, while it fades.
            }
        }
    pipes.rehearsing = before;
}

bool Renderer::ready(const render::Frame& frame, gpu::Format format, const Options& options) {
    auto& impl = *impl_;
    auto look = lookOf(frame, format, options, *impl.materials);
    if (const auto known = impl.looks.find(look); known != impl.looks.end()) {
        impl.shapes = known->second;
        return true;
    }
    if (look != impl.coming) {
        impl.coming = std::move(look);
        Impl stage(*impl.device, impl.pipes.store);
        stage.objects = impl.objects;
        stage.cache = impl.cache;
        stage.materials = impl.materials;
        stage.pipes.rehearsing = true;
        auto how = options;
        how.reads.clear();
        how.measureCpu = how.traceBatches = false;
        how.clusterOverflow = how.depthReadback = {};
        how.shadowSize = std::min(how.shadowSize, 64u);
        how.shadowAtlas = std::min(how.shadowAtlas, 256u);
        how.lampShadowSize = std::min(how.lampShadowSize, 32u);
        auto target = impl.device->createTexture({256, 256, format, gpu::RenderTarget | gpu::CopySource, "rehearsal"});
        if (std::holds_alternative<Error>(target)) return true;
        {
            // What is wrong with the frame is reported when it is drawn.
            auto list = impl.device->commands();
            (void)FrameRecorder(stage, frame, list, std::get<0>(target), how, false).run();
            (void)stage.cullPipelines(), (void)stage.clusterPipeline();  // There may be nothing to see yet.
        }
        impl.device->destroy(std::get<0>(target));
        impl.awaited = std::move(stage.pipes.missing);
        // Whatever else the game has comes after what this frame shows.
        if (options.resources) {
            const auto all = options.resources->materials();
            stage.expect(all);
        }
        impl.rehearsed = std::move(stage.shapes);
    }
    std::erase_if(impl.awaited, PipelineStore::done);
    if (!impl.awaited.empty()) return false;
    impl.shapes = impl.rehearsed;
    impl.looks.emplace(std::exchange(impl.coming, {}), std::move(impl.rehearsed));
    return true;
}

void Renderer::finish() {
    for (const auto& pipe : impl_->awaited) (void)impl_->pipes.store->finish(pipe);
}

bool Renderer::standsIn(const Options& shown, const Options& wanted) {
    return present(shown) && wanted.reads.empty() && lasting(shown.pipeline) == lasting(wanted.pipeline);
}

std::function<bool()> Renderer::expect(std::span<const render::MaterialData* const> coming) {
    auto& impl = *impl_;
    impl.pipes.missing.clear();
    impl.expect(coming);
    return [pipes = std::exchange(impl.pipes.missing, {})] { return std::ranges::all_of(pipes, PipelineStore::done); };
}

}  // namespace haniya::renderer
