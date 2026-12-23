#pragma once
// M2-C upgraded render graph: tracks both texture and buffer accesses, detects cycles and
// same-pass read/write conflicts, preserves passes with external side effects, inserts barriers
// and layout transitions, and aliases non-overlapping transient render targets via TexturePool.
#include "Graph.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace haniya::renderer::detail {

struct GraphBuffer {
    std::uint32_t id = UINT32_MAX;
    explicit operator bool() const noexcept { return id != UINT32_MAX; }
    bool operator==(const GraphBuffer&) const = default;
};

enum class GraphAccess : std::uint8_t {
    Sampled,
    CopyRead,  // The pass copies out of it.
    ColorWrite,
    DepthWrite,
    DepthRead,
    StorageRead,
    StorageWrite,
    StorageReadWrite,
    BufferRead,
    BufferWrite,
    BufferReadWrite,
};

struct PassNode {
    std::string name;
    bool isGraphics = true;
    bool hasSideEffects = false;
    std::vector<std::pair<GraphTexture, GraphAccess>> textures;
    std::vector<std::pair<GraphBuffer, GraphAccess>> buffers;
    std::vector<std::string> after;
    std::vector<std::string> before;
    Graph::Run run;
};

// Resolves a named offscreen target's extent from either fixed width/height or main-viewport scale.
base::Result<std::pair<std::uint32_t, std::uint32_t>> resolveTargetExtent(
    std::uint32_t mainWidth, std::uint32_t mainHeight, std::uint32_t width, std::uint32_t height,
    float scale, std::string_view path);

class PassGraph {
public:
    GraphTexture importTexture(gpu::TextureHandle texture, std::string name = {});
    GraphBuffer importBuffer(gpu::BufferHandle buffer, std::string name = {});
    GraphTexture createTexture(std::string name, const gpu::TextureDesc& desc);
    std::size_t addPass(PassNode pass);

    gpu::TextureHandle texture(GraphTexture t) const { return textures_[t.id].handle; }
    gpu::BufferHandle buffer(GraphBuffer b) const { return buffers_[b.id].handle; }
    // Before execute: another use the pooled texture has to allow.
    void allow(GraphTexture t, std::uint32_t usage) { textures_[t.id].desc.usage |= usage; }
    const gpu::TextureDesc& textureDesc(GraphTexture t) const { return textures_[t.id].desc; }

    // While passes are added: whether it holds anything by now.
    bool written(GraphTexture t) const;
    // True while a pass runs if no earlier one wrote this transient: it holds a pooled texture's old texels.
    bool undefined(GraphTexture t) const { return !textures_[t.id].imported && !textures_[t.id].written; }

    // Validates conflicts/cycles and returns live pass indices in topological execution order.
    base::Result<std::vector<std::size_t>> compile() const;

    // Compiles, acquires/aliases pooled transients, inserts layout transitions/barriers, and records.
    base::Result<std::vector<std::string>> execute(gpu::CommandList& list, TexturePool& pool);

private:
    struct TextureEntry {
        bool imported = false;
        std::string name;
        gpu::TextureDesc desc;
        gpu::TextureHandle handle;
        bool written = false;
    };
    struct BufferEntry {
        std::string name;
        gpu::BufferHandle handle;
    };
    std::vector<TextureEntry> textures_;
    std::vector<BufferEntry> buffers_;
    std::vector<PassNode> passes_;
    std::unordered_map<std::uint64_t, std::uint32_t> importedTextures_, importedBuffers_;  // by handle
};

}  // namespace haniya::renderer::detail
