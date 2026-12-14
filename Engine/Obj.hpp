#pragma once

#include "Glb.hpp"

namespace haniya {

// Single-file polygon meshes only. UVs and normals are validated but discarded.
// Returns white flat-shaded triangles in loadGlb coordinates; throws runtime_error.
Geometry loadObj(const std::filesystem::path& file);

} // namespace haniya
