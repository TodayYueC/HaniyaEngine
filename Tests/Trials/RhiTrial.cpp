// G01 RHI trial driver: compiles one Slang program, runs the workload on haniya_gpu and NVRHI on
// every adapter, checks that both produce the same pixels and prints a comparison.
#include "RhiTrial.hpp"

#include <haniya/gpu/Gpu.hpp>
#include <haniya/gpu/Shaders.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
constexpr const char* source = R"(struct Constants { float2 scale; float depth; float pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
struct VertexOut { float4 position : SV_Position; float4 color : COLOR; };
VertexOut vertexMain([[vk::location(0)]] float2 corner : CORNER, [[vk::location(1)]] float2 offset : OFFSET,
                     [[vk::location(2)]] float4 color : COLOR) {
    VertexOut o;
    o.position = float4(corner * pc.scale + offset, pc.depth, 1.0);
    o.color = color;
    return o;
}
float4 fragmentMain(VertexOut i) : SV_Target { return i.color; }
)";

// Non-blank, non-comment lines between the workload markers.
int workloadLines(const std::string& path) {
    std::ifstream in(path);
    std::string line;
    bool inside = false;
    int count = 0;
    while (std::getline(in, line)) {
        auto first = line.find_first_not_of(" \t\r");
        std::string text = first == std::string::npos ? "" : line.substr(first);
        if (text.starts_with("// BEGIN WORKLOAD")) { inside = true; continue; }
        if (text.starts_with("// END WORKLOAD")) break;
        if (inside && !text.empty() && !text.starts_with("//"))
            ++count;
    }
    return count;
}

std::size_t differing(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    if (a.size() != b.size())
        return std::max(a.size(), b.size());
    std::size_t n = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        n += (a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]) > 1;
    return n;
}
}

std::vector<trial::InstanceData> trial::makeInstances(std::uint32_t count) {
    std::vector<InstanceData> out(count);
    std::uint32_t side = 1;
    while (side * side < count)
        ++side;
    for (std::uint32_t i = 0; i < count; ++i) {
        float x = (i % side + 0.5f) / side * 2 - 1, y = (i / side + 0.5f) / side * 2 - 1;
        out[i] = {{x, y}, {float(i % 7) / 6, float(i % 5) / 4, float(i % 3) / 2, 1}};
    }
    return out;
}

double trial::median(std::vector<double> samples) {
    std::sort(samples.begin(), samples.end());
    return samples.empty() ? 0 : samples[samples.size() / 2];
}

int main() try {
    auto compiler = std::get<std::unique_ptr<haniya::gpu::ShaderCompiler>>(haniya::gpu::ShaderCompiler::create());
    auto compiled = compiler->compile(source, "trial.slang", {{"vertexMain", haniya::gpu::Stage::Vertex}, {"fragmentMain", haniya::gpu::Stage::Fragment}});
    auto& shader = std::get<haniya::gpu::CompiledShader>(compiled);
    auto instance = std::get<std::unique_ptr<haniya::gpu::Instance>>(haniya::gpu::Instance::create({}));
    std::printf("workload lines: haniya_gpu %d, nvrhi %d\n", workloadLines(HANIYA_TRIAL_DIR "/RhiOwn.cpp"), workloadLines(HANIYA_TRIAL_DIR "/RhiNvrhi.cpp"));
    std::printf("%-28s %-11s %9s %9s %9s %9s %9s %9s %8s\n", "adapter", "backend", "4096 rec", "4096 done", "4096 gpu", "inst rec",
                "inst done", "inst gpu", "diff px");
    int failures = 0;
    for (auto& a : instance->adapters()) {
        if (!a.usable())
            continue;
        trial::Workload w;
        w.vertex = shader.entries[0].spirv;
        w.fragment = shader.entries[1].spirv;
        w.vertexEntry = shader.entries[0].name;
        w.fragmentEntry = shader.entries[1].name;
        w.adapter = a.index;
        // GPU clocks ramp with load, so the first back end to run would be measured cold. Warm up
        // with both, then alternate the order over several rounds and keep the median of each column.
        (void)trial::runOwn(w);
        (void)trial::runNvrhi(w);
        constexpr int rounds = 6;
        std::vector<trial::Result> owns, nvs;
        std::size_t diff = 0;
        for (int round = 0; round < rounds; ++round) {
            if (round % 2 == 0) {
                owns.push_back(trial::runOwn(w));
                nvs.push_back(trial::runNvrhi(w));
            } else {
                nvs.push_back(trial::runNvrhi(w));
                owns.push_back(trial::runOwn(w));
            }
            diff += differing(owns.back().manyPixels, nvs.back().manyPixels) + differing(owns.back().instancedPixels, nvs.back().instancedPixels);
        }
        failures += diff != 0;
        for (auto* results : {&owns, &nvs}) {
            auto column = [&](auto pick) {
                std::vector<double> v;
                for (auto& r : *results)
                    v.push_back(pick(r));
                return trial::median(v);
            };
            auto& r = results->front();
            std::printf("%-28.28s %-11s %9.3f %9.3f %9.3f %9.3f %9.3f %9.3f %8zu\n", r.adapter.c_str(), r.backend.c_str(),
                        column([](auto& x) { return x.manyDraws.recordMs; }), column([](auto& x) { return x.manyDraws.submitMs; }),
                        column([](auto& x) { return x.manyDraws.gpuMs; }), column([](auto& x) { return x.instanced.recordMs; }),
                        column([](auto& x) { return x.instanced.submitMs; }), column([](auto& x) { return x.instanced.gpuMs; }), diff);
        }
    }
    return failures ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
