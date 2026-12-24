#pragma once
// Passes that code outside of the renderer records itself, for native extensions.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/render/Frame.hpp>
#include <haniya/render/Pipeline.hpp>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace haniya::renderer {
struct NativeMesh {
    render::MeshHandle mesh;
    std::uint64_t version = 0;
    gpu::BufferHandle buffer, indexBuffer;  // Small meshes share the latter; others have both in one.
    std::uint64_t indexOffset = 0;
    std::uint64_t positionOffset = 0;
    std::uint32_t positionStride = 0, vertices = 0, indices = 0;
    render::AttributeFormat positionFormat = render::AttributeFormat::F32;
    std::uint8_t positionComponents = 3;
    bool wideIndices = false;
    render::Topology topology = render::Topology::Triangles;
};

enum class NativeUse : std::uint8_t { Sampled, Storage, Color, Depth };
struct NativeImage {
    gpu::TextureHandle texture;
    NativeUse use = NativeUse::Sampled;
    std::uint32_t mip = 0, layer = 0;  // Of a storage image or a colour that is drawn into.
};

struct NativePass {
    const render::RenderPassDesc& pass;
    gpu::CommandList& list;
    const render::Frame& frame;
    float time = 0;
    std::uint32_t width = 0, height = 0;  // Of the outputs, or of the picture.
    bool rendering = false;               // Has begun to draw into the outputs.
    std::optional<std::array<float, 16>> viewProjection;  // Row by row; none without a camera.
    render::Vec3 eye{};
    std::map<std::string, NativeImage> images;  // "color" for the output of a pass without outputs, "depth" for the depth.
    std::map<std::string, gpu::BufferHandle> buffers;
    std::function<render::Result<std::vector<NativeMesh>>()> meshes;  // Parallel to Frame::meshes.
};
// Records RenderPassDesc::native. It leaves the images in the layouts of their use.
using NativeRecorder = std::function<render::Status(const NativePass&)>;
}  // namespace haniya::renderer
