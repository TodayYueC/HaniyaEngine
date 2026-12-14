#pragma once
#include "Formats.hpp"
#include "Glb.hpp"
#include "Obj.hpp"

namespace haniya {
inline Geometry loadGeometry(const std::filesystem::path& path) {
    const auto ext = modelFormat(path.extension().string());
    if (ext == ".glb") return loadGlb(path);
    if (ext == ".gltf") return loadGltf(path);
    if (ext == ".obj") return loadObj(path);
    throw std::invalid_argument("unsupported mesh: "+path.string());
}
}
