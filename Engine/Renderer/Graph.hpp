#pragma once
// A small render graph for one recorded frame. Passes declare the textures they read (sampled) and
// write (render targets); textures are imported (the caller's target, persistent depth) or
// transient. At execution the graph:
// - drops passes whose writes nothing needed reads, walking back from the imported textures;
// - gives transients pooled device textures, reusing one for several transients whose lifetimes
//   do not overlap, and keeping them across frames;
// - declares every sampled read to the list before the pass, so layouts and hazards are resolved
//   by the RHI;
// - runs the passes in declaration order.
#include <haniya/gpu/Gpu.hpp>

#include <functional>
#include <string>
#include <vector>

namespace haniya::renderer::detail {
using Status = std::optional<base::Error>;

struct GraphTexture {
    std::uint32_t id = UINT32_MAX;
    explicit operator bool() const noexcept { return id != UINT32_MAX; }
    bool operator==(const GraphTexture&) const = default;
};

// Device textures for transients, kept between frames. A texture unused for `keepFrames` frames is
// destroyed; lists recorded with it must have been submitted by then.
class TexturePool {
public:
    explicit TexturePool(gpu::Device& device) : device_(&device) {}
    ~TexturePool();
    TexturePool(const TexturePool&) = delete;
    TexturePool& operator=(const TexturePool&) = delete;
    base::Result<gpu::TextureHandle> acquire(const gpu::TextureDesc& desc);
    void release(gpu::TextureHandle texture);  // free for later passes and frames
    void endFrame();                           // ages free textures and destroys stale ones
    std::size_t size() const noexcept { return entries_.size(); }

    static constexpr std::uint32_t keepFrames = 8;

private:
    struct Entry {
        gpu::TextureDesc desc;
        gpu::TextureHandle texture;
        bool busy = false;
        std::uint32_t idle = 0;
    };
    gpu::Device* device_;
    std::vector<Entry> entries_;
};

class Graph {
public:
    using Run = std::function<Status(gpu::CommandList&)>;
    GraphTexture import(gpu::TextureHandle texture);
    GraphTexture create(const gpu::TextureDesc& desc);
    void pass(std::string name, std::vector<GraphTexture> reads, std::vector<GraphTexture> writes, Run run);
    // The device texture behind a graph texture; valid inside a running pass.
    gpu::TextureHandle operator[](GraphTexture t) const { return textures_[t.id].handle; }
    // Records the needed passes into the list. Returns the names of the passes that ran.
    base::Result<std::vector<std::string>> execute(gpu::CommandList& list, TexturePool& pool);

private:
    struct Texture {
        bool imported = false;
        gpu::TextureDesc desc;
        gpu::TextureHandle handle;
    };
    struct Pass {
        std::string name;
        std::vector<GraphTexture> reads, writes;
        Run run;
    };
    std::vector<Texture> textures_;
    std::vector<Pass> passes_;
};
}
