// Renderer's lifetime, the pipelines it creates on demand, and its public entry points.
#include "FrameRecorder.hpp"
#include "CustomPasses.hpp"

namespace haniya::renderer {
using render::Frame;
using namespace detail;

Renderer::Impl::Impl(gpu::Device& d) : device(&d), poolStorage(std::make_unique<TexturePool>(d)) {}

Renderer::Impl::~Impl() {
    for (auto& [key, p] : pipelines)
        device->destroy(p);
    for (auto p : cullers)
        if (p)
            device->destroy(p);
    if (clusterer)
        device->destroy(clusterer);
    for (auto& [key, p] : effectPipelines)
        device->destroy(p);
    for (auto& [key, p] : skyPipelines)
        device->destroy(p);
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
        HANIYA_TRY(p, device->createPipeline(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(ClusterConstants), "cluster lights"}));
        clusterer = p;
    }
    return clusterer;
}

Result<std::array<gpu::PipelineHandle, 3>> Renderer::Impl::cullPipelines() {
    static constexpr const char* names[3] = {"flagMain", "scanMain", "scatterMain"};
    for (int i = 0; i < 3; ++i)
        if (!cullers[i]) {
            const auto* entry = materials->cull.find(names[i]);
            gpu::ComputePipelineDesc d{{entry->spirv, entry->name}, sizeof(CullConstants), std::string("culling ") + names[i]};
            HANIYA_TRY(p, device->createPipeline(d));
            cullers[i] = p;
        }
    return cullers;
}

Renderer::Renderer(gpu::Device& device, GpuDevice& objects, render::DeviceCache& cache, Materials& materials)
    : impl_(std::make_unique<Impl>(device)) {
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
