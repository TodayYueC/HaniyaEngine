#include "RenderTrial.hpp"
#include <haniya/renderer/Renderer.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <iostream>
#include <vector>

namespace trial {
namespace rr = haniya::renderer;
namespace g = haniya::gpu;

struct Vulkan final : Backend {
    std::unique_ptr<g::Instance> instance = take(g::Instance::create({}));
    std::unique_ptr<g::Device> device;
    std::unique_ptr<g::ShaderCompiler> compiler = take(g::ShaderCompiler::create());
    std::unique_ptr<rr::Materials> shaders = take(rr::Materials::create(*compiler));
    rr::GpuDevice objects;
    r::DeviceCache resources{objects};
    rr::Renderer renderer;
    g::TextureHandle target;
    bool stages, reference;
    std::vector<g::StageTime> intervals;
    Vulkan(int id, bool profile, bool supersample)
        : device(take(instance->createDevice(g::DeviceOptions{unsigned(id), 32ull << 20, {}, true, profile}))), objects(*device),
          renderer(*device, objects, resources, *shaders), stages(profile), reference(supersample) {
        const auto scale = reference ? 2u : 1u;
        target = take(
            device->createTexture({width * scale, height * scale, g::Format::RGBA8Unorm, g::RenderTarget | g::CopySource, "G04"}));
        std::cout << device->adapter().name << std::endl;
        std::cout << "driver=" << device->adapter().driver << " vendor=" << device->adapter().vendor
                  << " device=" << device->adapter().device << std::endl;
    }
    ~Vulkan() override { (void)device->destroy(target); }
    r::DeviceCache &cache() override { return resources; }
    std::uint64_t bytes() override { return device->stats().uploadedBytes; }
    void draw(const r::Frame &frame, Sample &s) override {
        const auto a = Clock::now();
        auto list = device->commands();
        rr::Options options;
        options.measureCpu = true;
        options.clusteredLights = !reference;
        auto stats = take(renderer.draw(frame, list, target, options));
        if (!stats.fallbacks.empty())
            throw std::runtime_error("Vulkan shader fallback");
        const auto b = Clock::now();
        s.ringUsed = device->stats().ringUsed;
        const auto submitStart = Clock::now();
        auto ticket = take(device->submit(std::move(list)));
        const auto c = Clock::now();
        check(device->wait(ticket));
        const auto d = Clock::now();
        s.record = ms(b - a);
        s.submit = ms(c - submitStart);
        s.wait = ms(d - c);
        s.gpu = take(device->gpuTime(ticket));
        if (stages)
            intervals = take(device->stageTimes(ticket));
        s.draws = stats.drawCalls;
        s.dispatches = stats.dispatches;
        s.triangles = stats.inputTriangles;
        s.detailed = true;
        s.resident = stats.residentMs;
        s.views = stats.viewsMs;
        s.commands = stats.commandsMs;
        s.rebuiltInstances = stats.rebuiltInstances;
        for (auto heap : device->memory())
            if (heap.deviceLocal)
                s.allocated += heap.allocated;
    }
    void writeStages(std::ostream &out, int frame) override {
        for (const auto &interval : intervals)
            out << frame << ',' << interval.name << ',' << interval.milliseconds << '\n';
    }
    void capture(std::ostream &out) override {
        auto pixels = take(device->read(target));
        out.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
    }
};

std::unique_ptr<Backend> createVulkan(int adapter, bool stages, bool reference) {
    return std::make_unique<Vulkan>(adapter, stages, reference);
}
} // namespace trial
