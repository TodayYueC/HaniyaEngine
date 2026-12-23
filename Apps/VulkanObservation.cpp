#include "VulkanObservation.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace haniya {
namespace {
template<class T> T require(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result))
        throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
}

struct VulkanObservation::Impl {
    static constexpr int settledFrames = 16;  // one round of the jitter pattern
    gpu::Device& device;
    render::Resources& resources;
    renderer::GpuDevice objects;
    render::DeviceCache cache;
    renderer::Renderer renderer;
    std::uint32_t width, height;
    std::string skyShader, fogShader;
    float time = 0.0f;
    std::optional<renderer::Atmosphere> atmosphere;
    renderer::RenderPipelineDesc pipeline;
    std::function<void(renderer::Options&)> change;
    bool live = false;
    Overlay overlay;
    Companion companion;
    gpu::TextureHandle color, ids;
    struct Slot {
        std::array<gpu::BufferHandle, 3> buffers{};
        gpu::Ticket ticket;
        renderer::Stats stats;
        std::shared_ptr<const render::Frame> source;
    };
    std::array<Slot, 3> slots;

    Impl(gpu::Device& d, renderer::Materials& shaders, render::Resources& r, std::uint32_t w, std::uint32_t h)
        : device(d), resources(r), objects(d), cache(objects), renderer(d, objects, cache, shaders), width(w), height(h) {}
    ~Impl() {
        for (auto& slot : slots) {
            if (slot.source) {
                (void)device.wait(slot.ticket);
                cache.complete(slot.source->key.frame, resources);
            }
            for (auto b : slot.buffers) if (b) device.destroy(b);
        }
        if (color) device.destroy(color);
        if (ids) device.destroy(ids);
    }

    renderer::Options baseOptions() const {
        renderer::Options options;
        if (change) change(options);
        options.skyShader = skyShader;
        options.fogShader = fogShader;
        options.time = time;
        options.atmosphere = atmosphere;
        options.pipeline = pipeline;
        options.resources = &resources;
        return options;
    }

    render::Status record(Slot& slot, const std::shared_ptr<const render::Frame>& source, bool frustumCulling) {
        const auto& frame = *source;
        for (auto& buffer : slot.buffers) {
            if (buffer) continue;
            auto result = device.createBuffer({std::uint64_t(width) * height * 4, gpu::TransferDestination,
                                               gpu::Memory::Readback, "observation"});
            if (auto* error = std::get_if<base::Error>(&result)) return *error;
            buffer = std::get<gpu::BufferHandle>(result);
        }
        auto list = device.commands();
        auto options = baseOptions();
        options.frustumCulling = frustumCulling;
        options.traceBatches = true;
        options.depthReadback = slot.buffers[2];
        options.antialias.restart = !live;
        if (options.antialias.temporal && !live) {
            auto settling = options;
            settling.depthReadback = {};
            settling.traceBatches = false;
            for (int i = 1; i < settledFrames; ++i) {
                if (auto drawn = renderer.draw(frame, list, color, settling); auto* error = std::get_if<base::Error>(&drawn)) return *error;
                settling.antialias.restart = options.antialias.restart = false;
            }
        }
        if (companion.before) companion.before(options);
        auto draw = renderer.draw(frame, list, color, options);
        if (auto* error = std::get_if<base::Error>(&draw)) return *error;
        slot.stats = std::get<renderer::Stats>(std::move(draw));
        if (companion.after)
            if (auto error = companion.after(renderer, list, source, options, slot.stats)) return error;
        options.reads.clear();
        if (overlay)
            if (auto error = overlay(list, color, frame)) return error;
        list.copyTextureToBuffer(color, slot.buffers[0]);
        options.depthReadback = {};
        options.traceBatches = false;
        options.skyShader.clear();
        options.fogShader.clear();
        options.atmosphere.reset();
        options.pipeline = {};
        auto pick = renderer.drawIds(frame, list, ids, options);
        if (auto* error = std::get_if<base::Error>(&pick)) return *error;
        list.copyTextureToBuffer(ids, slot.buffers[1]);
        auto submit = device.submit(std::move(list));
        if (auto* error = std::get_if<base::Error>(&submit)) return *error;
        slot.ticket = std::get<gpu::Ticket>(submit);
        if (companion.submitted) companion.submitted(slot.ticket);
        return {};
    }
};

VulkanObservation::VulkanObservation(gpu::Device& device, renderer::Materials& shaders, render::Resources& resources,
                                     std::uint32_t width, std::uint32_t height)
    : impl_(std::make_unique<Impl>(device, shaders, resources, width, height)) {
    impl_->color = require(device.createTexture({width, height, gpu::Format::RGBA8Unorm,
                                                gpu::RenderTarget | gpu::CopySource, "observation color"}));
    impl_->ids = require(device.createTexture({width, height, gpu::Format::R32Uint,
                                              gpu::RenderTarget | gpu::CopySource, "observation IDs"}));
}
VulkanObservation::~VulkanObservation() = default;

void VulkanObservation::setEnvironment(std::string skyShader, std::string fogShader, float time) {
    impl_->skyShader = std::move(skyShader);
    impl_->fogShader = std::move(fogShader);
    impl_->time = time;
}

void VulkanObservation::setAtmosphere(std::optional<renderer::Atmosphere> atmosphere) {
    impl_->atmosphere = std::move(atmosphere);
}

void VulkanObservation::setRenderPipeline(renderer::RenderPipelineDesc pipeline) {
    impl_->pipeline = std::move(pipeline);
}

void VulkanObservation::setOptions(std::function<void(renderer::Options&)> change) { impl_->change = std::move(change); }
void VulkanObservation::setLive(bool live) { impl_->live = live; }
void VulkanObservation::setCompanion(Companion companion) { impl_->companion = std::move(companion); }
void VulkanObservation::setOverlay(Overlay overlay) { impl_->overlay = std::move(overlay); }

render::Result<MeasuredFrame> VulkanObservation::measure(const render::Frame& frame) {
    using Clock = std::chrono::steady_clock;
    auto& d = *impl_;
    MeasuredFrame out;
    const auto start = Clock::now();
    if (auto error = d.cache.prepare(frame)) return *error;
    auto list = d.device.commands();
    auto options = d.baseOptions();
    options.measureCpu = true;
    auto draw = d.renderer.draw(frame, list, d.color, options);
    gpu::Ticket ticket;
    render::Status error;
    if (auto* e = std::get_if<base::Error>(&draw)) {
        error = *e;
    } else {
        out.stats = std::get<renderer::Stats>(std::move(draw));
        auto submit = d.device.submit(std::move(list));
        if (auto* failed = std::get_if<base::Error>(&submit)) error = *failed;
        else ticket = std::get<gpu::Ticket>(submit);
    }
    out.recordMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    if (!error) error = d.device.wait(ticket);
    d.cache.complete(frame.key.frame, d.resources);
    if (error) return *error;
    auto total = d.device.gpuTime(ticket);
    if (auto* e = std::get_if<base::Error>(&total)) return *e;
    out.gpuMs = std::get<double>(total);
    auto stages = d.device.stageTimes(ticket);
    if (auto* e = std::get_if<base::Error>(&stages)) return *e;
    out.passes = std::get<std::vector<gpu::StageTime>>(std::move(stages));
    return out;
}

render::Status VulkanObservation::enqueue(std::shared_ptr<const render::Frame> frame, bool frustumCulling) {
    auto& d = *impl_;
    if (!frame || frame->store != d.resources.id())
        return base::Error{base::ErrorCode::ForeignHandle, "observation", "missing or foreign frame"};
    for (auto& slot : d.slots) {
        if (slot.source) continue;
        if (auto error = d.cache.prepare(*frame)) return error;
        if (auto error = d.record(slot, frame, frustumCulling)) {
            d.cache.complete(frame->key.frame, d.resources);
            return error;
        }
        slot.source = std::move(frame);
        return {};
    }
    return base::Error{base::ErrorCode::Exhausted, "observation", "read a pending frame before submitting another"};
}

render::Result<ObservedFrame> VulkanObservation::read(render::FrameKey key) {
    auto& d = *impl_;
    for (auto& slot : d.slots) {
        if (!slot.source || slot.source->key != key) continue;
        if (auto error = d.device.wait(slot.ticket)) return *error;
        ObservedFrame result;
        result.width = d.width;
        result.height = d.height;
        auto copy = [&](std::size_t index, auto& values) -> render::Status {
            auto read = d.device.read(slot.buffers[index]);
            if (auto* error = std::get_if<base::Error>(&read)) return *error;
            const auto& bytes = std::get<std::vector<std::byte>>(read);
            values.resize(bytes.size() / sizeof(values[0]));
            std::memcpy(values.data(), bytes.data(), bytes.size());
            return {};
        };
        if (auto error = copy(0, result.rgba)) return *error;
        if (auto error = copy(1, result.ids)) return *error;
        if (auto error = copy(2, result.depth)) return *error;
        result.frame = std::move(slot.source);
        result.stats = std::move(slot.stats);
        d.cache.complete(key.frame, d.resources);
        return result;
    }
    return base::Error{base::ErrorCode::Expired, "observation", "frame key is stale or unknown"};
}
}
