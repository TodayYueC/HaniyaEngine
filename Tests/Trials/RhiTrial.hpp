#pragma once
// G01 RHI trial (D-003): the same workload on haniya_gpu and on NVRHI. Each back end gets the same
// SPIR-V and draws the same 1024x1024 frame; the trial compares pixels, CPU recording time and the
// lines of workload code between the BEGIN WORKLOAD and END WORKLOAD markers.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace trial {
struct Workload {
    std::span<const std::uint32_t> vertex, fragment;
    std::string vertexEntry, fragmentEntry;
    std::uint32_t adapter = 0;  // physical device index
    std::uint32_t size = 1024;
    std::uint32_t draws = 4096;        // separate draws with push constants
    std::uint32_t instances = 65536;   // one instanced draw
    std::uint32_t frames = 30;
};

struct Timing {
    double recordMs = 0;  // median CPU time to record the command list
    double submitMs = 0;  // median CPU time from submit until the GPU finished
    double gpuMs = 0;     // median GPU time between timestamps around the frame's commands
};

struct Result {
    std::string backend, adapter;
    Timing manyDraws, instanced;
    std::vector<std::uint8_t> manyPixels, instancedPixels;  // RGBA8, rows top to bottom
};

// Per-instance data, shared by both back ends.
struct InstanceData { float offset[2]; float color[4]; };
struct Constants { float scale[2]; float depth; float pad; };
std::vector<InstanceData> makeInstances(std::uint32_t count);
double median(std::vector<double> samples);

Result runOwn(const Workload& w);
Result runNvrhi(const Workload& w);
}
