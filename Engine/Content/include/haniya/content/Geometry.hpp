#pragma once
#include <haniya/content/Content.hpp>

namespace haniya::content {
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
