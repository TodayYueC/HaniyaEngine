#pragma once

#include "Scene.hpp"

namespace haniya {

struct MeshVertex {
    Vec3 position;
    Vec3 normal;
    Vec3 color;
};

struct Geometry {
    std::vector<MeshVertex> vertices; // Three consecutive vertices per triangle.
    Vec3 sourceSize; // Transformed scene bounds before per-axis normalization.
};

// CPU only. Flat axes map to zero. Throws std::runtime_error on import errors.
Geometry loadGlb(const std::filesystem::path& file);

} // namespace haniya
