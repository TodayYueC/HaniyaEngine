#pragma once
// Meshes that bend on the GPU. A mesh brings weights and shapes in a buffer of its own, a frame the poses of everything in one
// buffer, and the vertex stage puts them together wherever it reads a vertex (ShaderBend.hpp).
#include "DeviceObjects.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace haniya::renderer::detail {
// One mesh in one pose. All positions are bytes: `joints` and `morphs` of the buffer with this, `past` of the record of the
// previous frame, 0 for none.
struct BendGpu {
    std::uint32_t mesh, perVertex, joints, morphs;
    std::uint32_t morphCount, stride, past, pad;  // stride: floats for each vertex of a shape.
};
// Followed by three rows for each bind of the skin, then by one of these for each shape.
struct MorphGpu {
    std::uint32_t at, first, count;  // In the buffer of the mesh, and which vertices.
    float amount;
};
static_assert(sizeof(BendGpu) == 32 && sizeof(MorphGpu) == 16);

inline std::uint64_t bendBytes(const render::MeshData& mesh) {
    return sizeof(BendGpu) + mesh.skin.binds.size() * 48 + mesh.morphs.size() * sizeof(MorphGpu);
}
// Writes the record for a pose at `at`, with everything that follows it.
void writeBend(std::span<std::byte> data, std::uint64_t at, std::uint32_t past, const render::MeshData&, const GpuDevice::Impl::Object&, const render::PoseData&);
// Makes the buffer with weights and shapes for a mesh that has its other ones.
Status makeBend(gpu::Device&, GpuDevice::Impl::Fresh&, const render::MeshData&, bool aside);
}  // namespace haniya::renderer::detail
