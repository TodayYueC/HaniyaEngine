#pragma once
#include <haniya/content/Content.hpp>
#include <span>

namespace haniya::content {
using Contour = std::vector<render::Vec2>;
inline constexpr std::size_t maxContourPoints = 2048;
// Outer ring followed by optional holes. A positive depth extrudes along +Z.
[[nodiscard]] Result<render::MeshData> polygon(std::span<const Contour>, float depth = 0);

struct Cubic {
    base::Vec3 a,b,c,d;
    base::Vec3 point(float t) const;
    base::Vec3 tangent(float t) const;
};

// XY texture coordinates run across the ribbon and along its sampled arc length.
// Curves lie in an XZ plane. The top face points towards +Y.
[[nodiscard]] Result<render::MeshData> ribbon(const Cubic&, float width, unsigned segments);
[[nodiscard]] Result<ModelAsset> combine(const ModelAsset&, const ModelAsset&);
// Smooth across exact position seams without merging UV or colour attributes.
[[nodiscard]] Status smoothNormals(render::MeshData&);
}
