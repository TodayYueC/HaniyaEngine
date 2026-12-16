// The trial workload on haniya_gpu.
#include "RhiTrial.hpp"

#include <haniya/gpu/Gpu.hpp>

#include <chrono>
#include <stdexcept>

using namespace haniya::gpu;

namespace {
template<class T> T value(haniya::base::Result<T> r) {
    if (auto* e = std::get_if<haniya::base::Error>(&r))
        throw std::runtime_error("haniya_gpu: " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void ok(std::optional<haniya::base::Error> e) {
    if (e)
        throw std::runtime_error("haniya_gpu: " + e->path + ": " + e->message);
}
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
}

trial::Result trial::runOwn(const Workload& w) {
    auto instance = value(Instance::create({}));
    DeviceOptions options;
    options.adapter = w.adapter;
    options.timing = true;
    auto device = value(instance->createDevice(options));
    Result result{"haniya_gpu", device->adapter().name, {}, {}, {}, {}};
    auto data = makeInstances(std::max(w.draws, w.instances));
    // BEGIN WORKLOAD
    std::vector<float> corners{-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    auto vertices = value(device->createBuffer({corners.size() * 4, Vertex, Memory::Device, "corners"}, std::as_bytes(std::span(corners))));
    auto instances = value(device->createBuffer({data.size() * sizeof(InstanceData), Vertex, Memory::Device, "instances"},
                                                std::as_bytes(std::span(data))));
    auto target = value(device->createTexture({w.size, w.size, Format::RGBA8Unorm, RenderTarget | CopySource, "target"}));
    GraphicsPipelineDesc desc;
    desc.vertex = {w.vertex, w.vertexEntry};
    desc.fragment = {w.fragment, w.fragmentEntry};
    desc.bindings = {{0, 8, false}, {1, sizeof(InstanceData), true}};
    desc.attributes = {{0, 0, VertexFormat::Float2, 0}, {1, 1, VertexFormat::Float2, 0}, {2, 1, VertexFormat::Float4, 8}};
    desc.colors = {Format::RGBA8Unorm};
    desc.pushConstantBytes = sizeof(Constants);
    auto pipeline = value(device->createPipeline(desc));

    auto frame = [&](bool many, Timing& timing, std::vector<std::uint8_t>& pixels) {
        std::vector<double> record, submit, gpu;
        for (std::uint32_t f = 0; f < w.frames; ++f) {
            auto t0 = Clock::now();
            auto list = device->commands();
            list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
            list.setPipeline(pipeline);
            list.setVertexBuffer(0, vertices);
            list.setVertexBuffer(1, instances);
            if (many) {
                for (std::uint32_t i = 0; i < w.draws; ++i) {
                    Constants c{{0.01f, 0.01f}, 0.5f, float(i)};
                    list.pushConstants(std::as_bytes(std::span(&c, 1)));
                    list.draw(6, 1, 0, i);
                }
            } else {
                Constants c{{0.004f, 0.004f}, 0.5f, 0};
                list.pushConstants(std::as_bytes(std::span(&c, 1)));
                list.draw(6, w.instances);
            }
            list.endPass();
            auto t1 = Clock::now();
            auto done = value(device->submit(std::move(list)));
            ok(device->wait(done));
            auto t2 = Clock::now();
            record.push_back(ms(t0, t1));
            submit.push_back(ms(t1, t2));
            gpu.push_back(value(device->gpuTime(done)));
        }
        timing = {median(record), median(submit), median(gpu)};
        pixels = value(device->read(target));
    };
    // END WORKLOAD
    frame(true, result.manyDraws, result.manyPixels);
    frame(false, result.instanced, result.instancedPixels);
    return result;
}
