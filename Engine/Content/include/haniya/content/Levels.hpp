#pragma once
// Coarser stand-ins for meshes that are far away.
#include <haniya/content/Content.hpp>

namespace haniya::content {
struct LevelSettings {
    std::uint32_t count = 16;           // At most this many; none for 0.
    float ratio = .5f;                  // Triangles of each level, of those of the one before.
    std::uint32_t leastTriangles = 32;  // No level has fewer.
    // A part with more than twice as many falls into clusters of at most this many, each culled and refined by itself; 0 for none.
    std::uint32_t clusterTriangles = 16384;
};
// Fills the levels of every part made of triangles. Outlines and the borders between parts stay as they are, so that
// neighbours still meet; vertices are only left out, never moved. Replaces what was there.
Status addLevels(render::MeshData&, const LevelSettings& = {});
// Whether addLevels is worth its time and nobody decided about this mesh yet.
bool wantsLevels(const render::MeshData&);
// The model with levels for the meshes that want them, or nothing when none does.
std::optional<ModelAsset> withLevels(const ModelAsset&);
}
