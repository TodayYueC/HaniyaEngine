#pragma once
#include <haniya/content/Content.hpp>
#include <array>
#include <limits>
#include <span>
#include <string>
#include <string_view>

namespace haniya::content {
using Contour = std::vector<render::Vec2>;

// Memory a generator may use, and the project setting that changes it.
struct ByteLimit {
    std::size_t bytes = std::numeric_limits<std::size_t>::max();
    std::string_view setting = "limits.resourceMemoryMiB";
    [[nodiscard]] Status check(std::string path, double needed) const;
};

struct ContourSet {
    bool operator==(const ContourSet&) const = default;
    std::vector<Contour> rings;
    bool closed = true;
};

Status validate(const ContourSet&);
std::uint64_t digest(const ContourSet&);

// Outer ring followed by optional holes. A positive depth extrudes along +Z. Memory and 32-bit
// indices are the only limits on the number of points.
[[nodiscard]] Result<render::MeshData> polygon(std::span<const Contour>, float depth = 0);

// Splits one flat, possibly concave outline into triangles that keep its winding: three indices into
// `ring` each. Empty when the outline has no area.
std::vector<std::uint32_t> triangulate(std::span<const base::Vec3> ring);

struct Cubic {
    base::Vec3 a,b,c,d;
    base::Vec3 point(float t) const;
    base::Vec3 tangent(float t) const;
};

// XY texture coordinates run across the ribbon and along its sampled arc length.
// Curves lie in an XZ plane. The top face points towards +Y.
[[nodiscard]] Result<render::MeshData> ribbon(const Cubic&, float width, unsigned segments, const ByteLimit& = {});
[[nodiscard]] Result<ModelAsset> combine(const ModelAsset&, const ModelAsset&);
// Smooth across exact position seams without merging UV or colour attributes.
[[nodiscard]] Status smoothNormals(render::MeshData&);

// Basic solids centred on the origin, with normals and uvs whose origin is the top left.
[[nodiscard]] Result<render::MeshData> plane(double width, double depth, std::uint32_t segmentsX, std::uint32_t segmentsZ, const ByteLimit& = {});  // Faces +Y.
[[nodiscard]] Result<render::MeshData> sphere(double radius, std::uint32_t segments, std::uint32_t rings, const ByteLimit& = {});
[[nodiscard]] Result<render::MeshData> cylinder(double radiusTop, double radiusBottom, double height, std::uint32_t segments, bool caps, const ByteLimit& = {});  // A radius of 0 makes a cone.
[[nodiscard]] Result<render::MeshData> capsule(double radius, double height, std::uint32_t segments, std::uint32_t rings, const ByteLimit& = {});  // height excludes the round ends.
[[nodiscard]] Result<render::MeshData> torus(double radius, double tube, std::uint32_t segments, std::uint32_t tubeSegments, const ByteLimit& = {});  // Around the Y axis.

// Tangents along +u with the handedness in w, from uvs; computes normals first when missing.
[[nodiscard]] Status computeTangents(render::MeshData&);
// One mesh from many. An attribute only some parts have is filled in: computed normals and
// tangents, uv (0, 0), white. Slots keep their numbers unless each part is to get its own.
[[nodiscard]] Result<render::MeshData> merge(std::span<const render::MeshData>, bool separateSlots);

struct RayHit {
    float distance{};
    base::Vec3 point, normal;        // The triangle's own normal, whichever side was hit.
    render::Vec2 uv;
    std::array<float, 3> weights{};  // Barycentric weights of the triangle's corners.
    std::uint32_t triangle{};
};
// Nearest triangle along the ray; tests every triangle. The direction need not have unit length.
[[nodiscard]] Result<std::optional<RayHit>> raycast(const render::MeshData&, base::Vec3 origin, base::Vec3 direction,
                                                    float maxDistance = std::numeric_limits<float>::infinity(), bool backFaces = false);
}
