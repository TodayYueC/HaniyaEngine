// Renderer's lifetime, the pipelines of culling and lights, and its public entry points.
#include "LampShadows.hpp"
#include "FrameRecorder.hpp"
#include "CustomPasses.hpp"

namespace haniya::renderer {
using render::Frame;
using namespace detail;

Renderer::Impl::Impl(gpu::Device& d, std::shared_ptr<PipelineStore> store) : device(&d), pipes{std::move(store)}, poolStorage(std::make_unique<TexturePool>(d)) {}

Renderer::Impl::~Impl() {
    if (nearest)
        device->destroy(nearest);
    if (sampler)
        device->destroy(sampler);
    for (auto& d : depths)
        if (d.texture)
            device->destroy(d.texture);
    if (scene)
        device->destroy(scene);
}

Result<std::uint32_t> Renderer::Impl::linearSampler() {
    if (!sampler) {
        HANIYA_TRY(created, device->createSampler({gpu::Filter::Linear, gpu::Filter::Linear, gpu::AddressMode::Clamp, 1.0f, "effect sampler"}));
        sampler = created;
        samplerSlot = std::get<std::uint32_t>(device->bindless(sampler));
    }
    return samplerSlot;
}

Result<gpu::PipelineHandle> Renderer::Impl::clusterPipeline() {
    if (!clusterer) {
        const auto* entry = materials->clusters.find("clusterMain");
        clusterer = pipes.store->want(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(ClusterConstants), "cluster lights"});
    }
    return pipes.handle(clusterer);
}

Result<std::array<gpu::PipelineHandle, 3>> Renderer::Impl::cullPipelines() {
    static constexpr const char* names[3] = {"flagMain", "scanMain", "scatterMain"};
    std::array<gpu::PipelineHandle, 3> out;
    for (int i = 0; i < 3; ++i) {
        if (!cullers[i]) {
            const auto* entry = materials->cull.find(names[i]);
            cullers[i] = pipes.store->want(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(CullConstants), std::string("culling ") + names[i]});
        }
        HANIYA_TRY(p, pipes.handle(cullers[i]));
        out[i] = p;
    }
    return out;
}

Renderer::Renderer(gpu::Device& device, GpuDevice& objects, render::DeviceCache& cache, Materials& materials)
    : impl_(std::make_unique<Impl>(device, std::make_shared<PipelineStore>(device))) {
    impl_->objects = objects.impl_.get();
    impl_->cache = &cache;
    impl_->materials = materials.impl_.get();
}

Renderer::~Renderer() = default;

Result<Stats> Renderer::draw(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return detail::FrameRecorder(*impl_, frame, list, target, options, false).run();
}

Result<Stats> Renderer::drawIds(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return detail::FrameRecorder(*impl_, frame, list, target, options, true).run();
}
}  // namespace haniya::renderer
