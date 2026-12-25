#pragma once
// Meshes that bend: which joints of a pose move each vertex, and other shapes the mesh can take.
#include <haniya/base/Math.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace haniya::render {
struct MeshSkin {
    // `inverse` takes a vertex of the mesh to where it is as the joint sees it, at rest.
    struct Bind {
        std::uint32_t joint = 0;  // Of PoseData::joints.
        base::Affine inverse;
        bool operator==(const Bind&) const = default;
    };
    std::vector<Bind> binds;
    std::uint32_t perVertex = 0;        // How many joints a vertex may have; every vertex has room for as many.
    std::vector<std::uint16_t> joints;  // Of `binds`, for vertex after vertex.
    std::vector<float> weights;         // Beside them; those of a vertex add up to 1.
    bool empty() const noexcept { return binds.empty(); }
    bool operator==(const MeshSkin&) const = default;
};

// How far vertices move when the shape is there in full. Only those from `first` on that move at all are listed.
struct MeshMorph {
    std::string name;
    std::uint32_t channel = 0;  // Of PoseData::morphs.
    std::uint32_t first = 0;
    std::vector<base::Vec3> positions, normals, tangents;  // The last two are as long or empty.
    bool operator==(const MeshMorph&) const = default;
};
}  // namespace haniya::render
