#include <haniya/runtime/Session.hpp>
#include <algorithm>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace haniya::runtime {
namespace {
constexpr std::uint64_t MiB = 1ull << 20, GiB = 1ull << 30;

std::uint64_t systemMemory() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
#else
    const auto pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    return pages > 0 && size > 0 ? std::uint64_t(pages) * std::uint64_t(size) : 0;
#endif
}
}  // namespace

script::Budget scriptBudget(const ProjectLimits& limits) {
    script::Budget out;
    if (limits.scriptMemoryMiB) out.memory = std::size_t(*limits.scriptMemoryMiB * MiB);
    if (limits.scriptStackKiB) out.maxStack = std::size_t(*limits.scriptStackKiB * 1024);
    if (limits.scriptLoadMegaOps) out.loadInterrupts = std::uint32_t(*limits.scriptLoadMegaOps * script::Budget::checksPerMegaOp);
    if (limits.scriptStepMegaOps) out.interrupts = std::uint32_t(*limits.scriptStepMegaOps * script::Budget::checksPerMegaOp);
    if (limits.taskThreads) out.taskThreads = std::uint32_t(*limits.taskThreads);
    return out;
}

// Resources live in system memory and on the device. Half of one and three quarters of the other
// leaves room for everything else on the machine.
render::Limits resourceLimits(const ProjectLimits& limits, const DeviceLimits& device) {
    render::Limits out;
    out.textureSize = device.textureSize;
    out.cubeSize = device.cubeSize;
    out.textureLayers = device.textureLayers;
    out.volumeSize = device.volumeSize;
    if (limits.resourceMemoryMiB) {
        out.bytes = std::size_t(*limits.resourceMemoryMiB * MiB);
    } else {
        std::uint64_t bytes = systemMemory() / 2;
        if (device.memory) bytes = std::min(bytes, device.memory / 4 * 3);
        out.bytes = std::size_t(std::max(bytes, GiB));
    }
    return out;
}
}  // namespace haniya::runtime
