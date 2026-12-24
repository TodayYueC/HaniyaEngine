#include "RenderTrial.hpp"
#include <haniya/renderer/Renderer.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/render/Mipmaps.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <iostream>
#include <cstring>
#include <vector>

namespace trial {
namespace rr = haniya::renderer;
namespace g = haniya::gpu;

struct Vulkan final : Backend {
    std::unique_ptr<g::Instance> instance = take(g::Instance::create({}));
    std::unique_ptr<g::Device> device;
#ifdef HANIYA_TOUR_REPLAY
    std::unique_ptr<rr::Materials> shaders = take(rr::bakedMaterials());
    r::Status windowShader(const std::string&) override {
        if (!shaders->has("window")) throw std::runtime_error("missing baked window material");
        return {};
    }
#else
    std::unique_ptr<g::ShaderCompiler> compiler = take(g::ShaderCompiler::create());
    std::unique_ptr<rr::Materials> shaders = take(rr::Materials::create(*compiler));
    r::Status windowShader(const std::string& code) override {
        return shaders->compile(rr::ShaderSource{"window", code, {}});
    }
#endif
    rr::GpuDevice objects;
    r::DeviceCache resources{objects};
    rr::Renderer renderer;
    g::TextureHandle target;
    g::BufferHandle counter;
    g::Ticket uploads{};
    Lighting lighting;
    bool stages, reference;
    std::vector<g::StageTime> intervals;
    Vulkan(int id, bool profile, bool supersample, Lighting mode)
        : device(take(instance->createDevice(g::DeviceOptions{.adapter = unsigned(id), .timing = true, .stageTiming = profile}))), objects(*device),
          renderer(*device, objects, resources, *shaders), lighting(mode), stages(profile), reference(supersample) {
        const auto scale = reference ? 2u : 1u;
        target = take(
            device->createTexture({width * scale, height * scale, g::Format::RGBA8Unorm, g::RenderTarget | g::CopySource, "G04"}));
        counter = take(device->createBuffer({4, g::TransferDestination, g::Memory::Readback, "overflow count"}));
        std::cout << device->adapter().name << std::endl;
        std::cout << "driver=" << device->adapter().driver << " vendor=" << device->adapter().vendor
                  << " device=" << device->adapter().device << std::endl;
    }
    ~Vulkan() override {
        (void)device->destroy(counter);
        (void)device->destroy(target);
    }
    r::DeviceCache &cache() override { return resources; }
    Filter mipFilter() const override { return haniya::render::prepareMipmaps; }
    void sealUploads() override { uploads = take(device->flush()); }
    bool uploadsReady() override { return device->done(uploads); }
    void waitUploads() override { check(device->wait(uploads)); }
    std::uint64_t bytes() override { return device->stats().uploadedBytes; }
    void draw(const r::Frame &frame, Sample &s) override {
        const auto a = Clock::now();
        auto list = device->commands();
        rr::Options options;
        options.measureCpu = true;
        options.clusteredLights = !reference && lighting != Lighting::AllLights && lighting != Lighting::Matched;
        options.shadows = lighting != Lighting::NoShadows && lighting != Lighting::Unlit && lighting != Lighting::Matched;
        if (frame.lights.size() > 31) options.clusterOverflow = counter;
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
        if (options.clusterOverflow) {
            auto count = take(device->read(counter));
            std::memcpy(&s.overflow, count.data(), sizeof s.overflow);
        }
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
    std::vector<std::uint32_t> captureIds(const r::Frame& frame) override {
        auto ids = take(device->createTexture({width,height,g::Format::R32Uint,g::RenderTarget | g::CopySource,"evidence ids"}));
        auto list = device->commands();
        take(renderer.drawIds(frame,list,ids));
        check(device->wait(take(device->submit(std::move(list)))));
        auto data = take(device->read(ids));
        check(device->destroy(ids));
        std::vector<std::uint32_t> pixels(width*height);
        std::memcpy(pixels.data(),data.data(),data.size());
        return pixels;
    }
};

std::unique_ptr<Backend> createVulkan(int adapter, bool stages, bool reference, Lighting lighting) {
    return std::make_unique<Vulkan>(adapter, stages, reference, lighting);
}
} // namespace trial
