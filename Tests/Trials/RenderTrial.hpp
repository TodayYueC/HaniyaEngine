#pragma once

#include <haniya/render/Device.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <utility>
#include <variant>

namespace trial {
namespace r = haniya::render;
using Clock = std::chrono::steady_clock;
constexpr unsigned width = 960, height = 540;

inline void check(r::Status s) {
    if (s)
        throw std::runtime_error(s->path + ": " + s->message);
}
template <class T> T take(r::Result<T> v) {
    if (auto *e = std::get_if<r::Error>(&v))
        check(*e);
    return std::get<T>(std::move(v));
}
inline double ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

std::size_t allocationCount() noexcept;

struct Sample {
    double record{}, submit{}, wait{}, gpu{};
    std::size_t draws{}, dispatches{}, triangles{};
    bool detailed{};
    double resident{}, views{}, commands{};
    std::size_t rebuiltInstances{};
    std::uint64_t allocated{}, ringUsed{};
    std::uint32_t overflow{};
};

struct Backend {
    virtual ~Backend() = default;
    virtual r::DeviceCache &cache() = 0;
    using Filter = r::Status (*)(r::TextureData&);
    virtual Filter mipFilter() const { return nullptr; }
    virtual std::uint64_t bytes() = 0;
    virtual void draw(const r::Frame &frame, Sample &sample) = 0;
    // One staged batch at a time. Legacy uploads complete in the owning GL context.
    virtual void sealUploads() {}
    virtual bool uploadsReady() { return true; }
    virtual void waitUploads() {}
    virtual void capture(std::ostream &out) = 0;
    virtual std::vector<std::uint32_t> captureIds(const r::Frame& frame) = 0;
    virtual void writeStages(std::ostream &out, int frame) = 0;
    virtual r::Status windowShader(const std::string&) {
        throw std::runtime_error("tour edits require Vulkan");
    }
};

enum class Lighting { Normal, AllLights, NoShadows, Unlit, Matched };
std::unique_ptr<Backend> createVulkan(int adapter, bool stages, bool reference, Lighting lighting);
std::unique_ptr<Backend> createOpenGL(bool matched);
} // namespace trial
