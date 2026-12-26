#pragma once
// Shadow maps of point and spot lights, which stay from one frame to the next: a map is drawn again when its lamp or
// something in its light has changed.
#include "RendererInternal.hpp"

#include <map>

namespace haniya::renderer::detail {
struct ShadowGpu;

struct LampShadows {
    static constexpr std::uint32_t cell = 32;  // Pixels; the smallest map.
    struct Lamp {
        std::uint32_t size = 0;                              // Of one map in pixels, a power of two.
        std::array<std::array<std::uint32_t, 2>, 6> at{};    // In cells; a spot light has one map.
        std::array<std::uint64_t, 6> drawn{};                // What each map shows, 0 for nothing yet.
        std::uint32_t maps = 0;
        std::uint64_t used = 0;                              // The frame that asked for it last.
    };
    explicit LampShadows(gpu::Device& d) : device(&d) {}
    ~LampShadows();

    gpu::Device* device;
    gpu::TextureHandle atlas;
    std::uint32_t size = 0, slot = 0;
    bool blank = true;  // Never cleared.
    using Key = std::pair<std::uint64_t, std::uint64_t>;  // The entity.
    std::map<Key, Lamp> lamps;
    std::vector<bool> taken;  // By cell.
    std::uint64_t frame = 0;
    std::shared_ptr<const std::atomic<gpu::SubmissionState>> pending;  // Of the list that drew last.

    void forget();  // What the maps show.
    void release(Lamp& lamp);
    bool place(Lamp& lamp, std::uint32_t pixels, std::uint32_t maps);  // False when there is no room.

private:
    void mark(const Lamp& lamp, bool on);
};
}  // namespace haniya::renderer::detail
