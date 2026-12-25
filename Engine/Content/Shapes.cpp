// Basic solids, mesh merging, tangents and ray tests. Every solid is centred on the origin.
#include <haniya/content/Geometry.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace haniya::content {
namespace {
using base::Vec3;
using render::MeshData;
constexpr double pi = std::numbers::pi;

Error invalid(std::string field, std::string text) { return {ErrorCode::InvalidValue, std::move(field), std::move(text)}; }

Status positive(const char* field, double value) {
    if (std::isfinite(value) && float(value) > 0 && std::isfinite(float(value))) return {};
    return invalid(field, "expected a positive finite size");
}
Status atLeast(const char* field, std::uint32_t value, std::uint32_t least) {
    if (value >= least) return {};
    return invalid(field, "expected at least " + std::to_string(least));
}

// A grid of vertices must be countable with 32 bits and fit in memory.
Status room(double columns, double rows, const ByteLimit& limit) {
    const double vertices = columns * rows;
    if (vertices > double(UINT32_MAX) / 6)
        return Error{ErrorCode::OutOfRange, "segments", "the mesh exceeds 32-bit indexing"};
    return limit.check("segments", vertices * (2 * sizeof(Vec3) + sizeof(render::Vec2) + 6 * sizeof(std::uint32_t)));
}

// A point of a silhouette around the Y axis, from top to bottom with the solid on its right.
struct Edge {
    double radius, y, normalRadius, normalY, v;
};

// Sine and cosine of a step around the axis, exact at the seam so that it closes.
std::pair<double, double> around(std::uint32_t step, std::uint32_t count) {
    if (step == count) step = 0;
    const double angle = 2 * pi * step / count;
    return {std::sin(angle), std::cos(angle)};
}

// Texture u runs to the right as seen from outside, with the seam at the back (-Z).
void revolve(MeshData& mesh, std::span<const Edge> profile, std::uint32_t segments) {
    const auto first = std::uint32_t(mesh.positions.size()), columns = segments + 1;
    for (const auto& e : profile)
        for (std::uint32_t j = 0; j <= segments; ++j) {
            const auto [s, c] = around(j, segments);
            mesh.positions.push_back({float(-e.radius * s), float(e.y), float(-e.radius * c)});
            mesh.normals.push_back({float(-e.normalRadius * s), float(e.normalY), float(-e.normalRadius * c)});
            mesh.uvs.push_back({float(double(j) / segments), float(e.v)});
        }
    for (std::uint32_t i = 0; i + 1 < profile.size(); ++i)
        for (std::uint32_t j = 0; j < segments; ++j) {
            const auto top = first + i * columns + j, bottom = top + columns;
            if (profile[i + 1].radius > 0) mesh.indices.insert(mesh.indices.end(), {bottom, bottom + 1, top + 1});
            if (profile[i].radius > 0) mesh.indices.insert(mesh.indices.end(), {bottom, top + 1, top});
        }
}

void disc(MeshData& mesh, double radius, double y, bool up, std::uint32_t segments) {
    const auto centre = std::uint32_t(mesh.positions.size());
    const Vec3 normal{0, up ? 1.f : -1.f, 0};
    mesh.positions.push_back({0, float(y), 0});
    mesh.normals.push_back(normal);
    mesh.uvs.push_back({.5f, .5f});
    for (std::uint32_t j = 0; j < segments; ++j) {
        const auto [s, c] = around(j, segments);
        mesh.positions.push_back({float(-radius * s), float(y), float(-radius * c)});
        mesh.normals.push_back(normal);
        mesh.uvs.push_back({float(.5 - s / 2), float(up ? .5 - c / 2 : .5 + c / 2)});
        const auto a = centre + 1 + j, b = centre + 1 + (j + 1) % segments;
        mesh.indices.insert(mesh.indices.end(), {centre, up ? a : b, up ? b : a});
    }
}

// Part of a circle from the angle `from` to `to`, measured from the top towards the outside.
void arc(std::vector<Edge>& out, double centreRadius, double centreY, double radius, double from, double to,
         std::uint32_t steps, double vFrom, double vTo) {
    for (std::uint32_t i = 0; i <= steps; ++i) {
        const double t = double(i) / steps, angle = from + (to - from) * t;
        double s = std::sin(angle), c = std::cos(angle);
        if (std::abs(s) < 1e-15) s = 0;  // sin(pi) is not zero in floating point; poles must be.
        if (std::abs(c) < 1e-15) c = 0;
        out.push_back({centreRadius + radius * s, centreY + radius * c, s, c, vFrom + (vTo - vFrom) * t});
    }
}

Result<MeshData> checked(MeshData mesh) {
    if (auto error = render::validate(mesh)) return *error;
    return mesh;
}
}

Result<MeshData> plane(double width, double depth, std::uint32_t segmentsX, std::uint32_t segmentsZ, const ByteLimit& limit) {
    for (auto& error : {positive("width", width), positive("depth", depth), atLeast("segmentsX", segmentsX, 1), atLeast("segmentsZ", segmentsZ, 1),
                        room(segmentsX + 1., segmentsZ + 1., limit)})
        if (error) return *error;
    MeshData mesh;
    for (std::uint32_t z = 0; z <= segmentsZ; ++z)
        for (std::uint32_t x = 0; x <= segmentsX; ++x) {
            const double u = double(x) / segmentsX, v = double(z) / segmentsZ;
            mesh.positions.push_back({float((u - .5) * width), 0, float((v - .5) * depth)});
            mesh.uvs.push_back({float(u), float(v)});
        }
    mesh.normals.assign(mesh.positions.size(), {0, 1, 0});
    const auto columns = segmentsX + 1;
    for (std::uint32_t z = 0; z < segmentsZ; ++z)
        for (std::uint32_t x = 0; x < segmentsX; ++x) {
            const auto a = z * columns + x, b = a + columns;
            mesh.indices.insert(mesh.indices.end(), {b, b + 1, a + 1, b, a + 1, a});
        }
    return checked(std::move(mesh));
}

Result<MeshData> sphere(double radius, std::uint32_t segments, std::uint32_t rings, const ByteLimit& limit) {
    for (auto& error : {positive("radius", radius), atLeast("segments", segments, 3), atLeast("rings", rings, 2), room(segments + 1., rings + 1., limit)})
        if (error) return *error;
    std::vector<Edge> profile;
    arc(profile, 0, 0, radius, 0, pi, rings, 0, 1);
    MeshData mesh;
    revolve(mesh, profile, segments);
    return checked(std::move(mesh));
}

Result<MeshData> cylinder(double radiusTop, double radiusBottom, double height, std::uint32_t segments, bool caps, const ByteLimit& limit) {
    for (auto& error : {positive("height", height), positive("radius", std::max(radiusTop, radiusBottom)), atLeast("segments", segments, 3), room(segments + 1., 4, limit)})
        if (error) return *error;
    if (!(radiusTop >= 0) || !(radiusBottom >= 0)) return invalid("radius", "expected radii that are not negative");
    const double slope = std::hypot(height, radiusBottom - radiusTop);
    const double nr = height / slope, ny = (radiusBottom - radiusTop) / slope;
    const std::array<Edge, 2> profile{Edge{radiusTop, height / 2, nr, ny, 0}, Edge{radiusBottom, -height / 2, nr, ny, 1}};
    MeshData mesh;
    revolve(mesh, profile, segments);
    if (caps && radiusTop > 0) disc(mesh, radiusTop, height / 2, true, segments);
    if (caps && radiusBottom > 0) disc(mesh, radiusBottom, -height / 2, false, segments);
    return checked(std::move(mesh));
}

Result<MeshData> capsule(double radius, double height, std::uint32_t segments, std::uint32_t rings, const ByteLimit& limit) {
    for (auto& error : {positive("radius", radius), atLeast("segments", segments, 3), atLeast("rings", rings, 1), room(segments + 1., 2. * rings + 2, limit)})
        if (error) return *error;
    if (!(height >= 0) || !std::isfinite(height)) return invalid("height", "expected a finite length between the round ends that is not negative");
    const double quarter = radius * pi / 2, total = 2 * quarter + height;
    std::vector<Edge> profile;
    arc(profile, 0, height / 2, radius, 0, pi / 2, rings, 0, quarter / total);
    if (height == 0) profile.pop_back();
    arc(profile, 0, -height / 2, radius, pi / 2, pi, rings, (quarter + height) / total, 1);
    MeshData mesh;
    revolve(mesh, profile, segments);
    return checked(std::move(mesh));
}

Result<MeshData> torus(double radius, double tube, std::uint32_t segments, std::uint32_t tubeSegments, const ByteLimit& limit) {
    for (auto& error : {positive("tube", tube), atLeast("segments", segments, 3), atLeast("tubeSegments", tubeSegments, 3), room(segments + 1., tubeSegments + 1., limit)})
        if (error) return *error;
    if (!(radius >= tube) || !std::isfinite(radius)) return invalid("radius", "expected a radius of at least the tube radius");
    std::vector<Edge> profile;
    arc(profile, radius, 0, tube, 0, 2 * pi, tubeSegments, 0, 1);
    profile.back() = {profile[0].radius, profile[0].y, profile[0].normalRadius, profile[0].normalY, 1};
    MeshData mesh;
    revolve(mesh, profile, segments);
    return checked(std::move(mesh));
}

Status computeTangents(MeshData& mesh) {
    if (!mesh.layout.empty()) return invalid("mesh.layout", "tangents need plain positions, normals and uvs");
    if (auto error = render::validate(mesh)) return error;
    if (mesh.topology != render::Topology::Triangles) return invalid("mesh.topology", "only triangles have tangents");
    if (mesh.uvs.empty()) return invalid("mesh.uvs", "tangents follow the texture coordinates, so uvs are needed");
    if (mesh.normals.empty())
        if (auto error = render::computeNormals(mesh)) return error;
    std::vector<Vec3> along(mesh.positions.size()), across(mesh.positions.size());
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const Vec3 p = mesh.positions[b] - mesh.positions[a], q = mesh.positions[c] - mesh.positions[a];
        const float pu = mesh.uvs[b].x - mesh.uvs[a].x, pv = mesh.uvs[b].y - mesh.uvs[a].y;
        const float qu = mesh.uvs[c].x - mesh.uvs[a].x, qv = mesh.uvs[c].y - mesh.uvs[a].y;
        const float area = pu * qv - qu * pv;
        if (area == 0) continue;
        const float sign = area > 0 ? 1.f : -1.f;
        // Weighted by the area in uv space; v grows downwards, so "across" points up the image.
        const Vec3 u = (p * qv - q * pv) * sign, v = (p * qu - q * pu) * sign;
        for (auto index : {a, b, c}) {
            along[index] = along[index] + u;
            across[index] = across[index] + v;
        }
    }
    mesh.tangents.resize(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.tangents.size(); ++i) {
        const Vec3 n = mesh.normals[i];
        Vec3 t = along[i] - n * base::dot(n, along[i]);
        float length = base::length(t);
        if (!(length > 0) || !std::isfinite(length)) {  // No usable uvs here: any direction in the surface.
            t = base::cross(std::abs(n.x) < .9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, n);
            length = base::length(t);
        }
        t = length > 0 ? t * (1 / length) : Vec3{1, 0, 0};
        mesh.tangents[i] = {t.x, t.y, t.z, base::dot(base::cross(n, t), across[i]) < 0 ? -1.f : 1.f};
    }
    return {};
}

Result<MeshData> merge(std::span<const MeshData> parts, bool separateSlots) {
    if (parts.empty()) return invalid("meshes", "expected at least one mesh");
    bool uvs = false, uvs1 = false, colors = false, tangents = false, ranges = separateSlots;
    std::uint64_t vertices = 0, indices = 0;
    for (const auto& part : parts) {
        if (!part.layout.empty()) return invalid("meshes", "meshes with a custom layout cannot be merged");
        if (auto error = render::validate(part)) return *error;
        if (part.topology != parts[0].topology) return invalid("meshes", "triangles, lines and points cannot share one mesh");
        uvs |= !part.uvs.empty();
        uvs1 |= !part.uvs1.empty();
        colors |= !part.colors.empty();
        tangents |= !part.tangents.empty();
        ranges |= !part.submeshes.empty();
        vertices += part.positions.size();
        indices += part.indices.size();
    }
    if (std::max(vertices, indices) > UINT32_MAX)
        return Error{ErrorCode::OutOfRange, "meshes", "the merged mesh exceeds 32-bit indexing"};
    MeshData out;
    out.topology = parts[0].topology;
    out.positions.reserve(vertices);
    out.normals.reserve(vertices);
    out.indices.reserve(indices);
    std::uint32_t slot = 0;
    for (const auto& source : parts) {
        const MeshData* part = &source;
        MeshData filled;
        if (source.normals.empty() || (tangents && source.tangents.empty())) {
            filled = source;
            if (auto error = filled.normals.empty() ? render::computeNormals(filled) : Status{}) return *error;
            if (tangents && filled.tangents.empty()) {
                const bool bare = filled.uvs.empty();
                if (bare) filled.uvs.assign(filled.positions.size(), {});
                if (auto error = computeTangents(filled)) return *error;
                if (bare) filled.uvs.clear();
            }
            part = &filled;
        }
        const auto vertex = std::uint32_t(out.positions.size()), first = std::uint32_t(out.indices.size());
        const auto count = out.positions.size() + part->positions.size();
        if (auto error = joinBends(out, vertex, *part)) return *error;
        out.positions.insert(out.positions.end(), part->positions.begin(), part->positions.end());
        out.normals.insert(out.normals.end(), part->normals.begin(), part->normals.end());
        out.uvs.insert(out.uvs.end(), part->uvs.begin(), part->uvs.end());
        out.uvs1.insert(out.uvs1.end(), part->uvs1.begin(), part->uvs1.end());
        out.colors.insert(out.colors.end(), part->colors.begin(), part->colors.end());
        out.tangents.insert(out.tangents.end(), part->tangents.begin(), part->tangents.end());
        if (uvs) out.uvs.resize(count);
        if (uvs1) out.uvs1.resize(count);
        if (colors) out.colors.resize(count);  // White.
        for (auto index : part->indices) out.indices.push_back(vertex + index);
        if (!ranges) continue;
        std::uint32_t used = 1;
        if (part->submeshes.empty()) out.submeshes.push_back({first, std::uint32_t(part->indices.size()), slot});
        for (const auto& range : part->submeshes) {
            out.submeshes.push_back({first + range.first, range.count, slot + range.slot});
            used = std::max(used, range.slot + 1);
        }
        if (separateSlots) slot += used;
    }
    return checked(std::move(out));
}

Result<std::optional<RayHit>> raycast(const MeshData& mesh, Vec3 origin, Vec3 direction, float maxDistance, bool backFaces) {
    const double length = std::sqrt(double(direction.x) * direction.x + double(direction.y) * direction.y + double(direction.z) * direction.z);
    if (!(length > 0) || !std::isfinite(length) || !base::finite(origin)) return invalid("ray", "expected a finite origin and a direction that is not zero");
    if (mesh.topology != render::Topology::Triangles) return invalid("mesh.topology", "rays only hit triangles");
    if (!(maxDistance > 0)) return invalid("maxDistance", "expected a positive distance");
    using D = std::array<double, 3>;
    const D o{origin.x, origin.y, origin.z}, d{direction.x / length, direction.y / length, direction.z / length};
    const auto minus = [](D a, D b) { return D{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto dot = [](D a, D b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto cross = [](D a, D b) { return D{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    const bool plain = mesh.layout.empty();
    const auto corner = [&](std::uint32_t i) {
        const Vec3 p = plain ? mesh.positions[i] : render::vertexPosition(mesh, i);
        return D{p.x, p.y, p.z};
    };
    double nearest = maxDistance;
    std::optional<RayHit> hit;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const D a = corner(mesh.indices[i]), ab = minus(corner(mesh.indices[i + 1]), a), ac = minus(corner(mesh.indices[i + 2]), a);
        const D p = cross(d, ac);
        const double facing = dot(ab, p);  // Positive when the front of the triangle faces the ray.
        if (facing == 0 || (facing < 0 && !backFaces)) continue;
        const D s = minus(o, a);
        const double u = dot(s, p) / facing;
        if (!(u >= 0 && u <= 1)) continue;
        const D q = cross(s, ab);
        const double v = dot(d, q) / facing;
        if (!(v >= 0 && u + v <= 1)) continue;
        const double t = dot(ac, q) / facing;
        if (!(t >= 0 && t <= nearest)) continue;
        if (hit && t == nearest) continue;
        nearest = t;
        hit = RayHit{float(t), {}, {}, {}, {float(1 - u - v), float(u), float(v)}, std::uint32_t(i / 3)};
    }
    if (!hit) return hit;
    const auto* index = &mesh.indices[std::size_t(hit->triangle) * 3];
    hit->point = {float(o[0] + d[0] * nearest), float(o[1] + d[1] * nearest), float(o[2] + d[2] * nearest)};
    const D face = cross(minus(corner(index[1]), corner(index[0])), minus(corner(index[2]), corner(index[0])));
    const double size = std::sqrt(dot(face, face));
    hit->normal = {float(face[0] / size), float(face[1] / size), float(face[2] / size)};
    if (plain && !mesh.uvs.empty())
        for (int k = 0; k < 3; ++k) {
            hit->uv.x += mesh.uvs[index[k]].x * hit->weights[k];
            hit->uv.y += mesh.uvs[index[k]].y * hit->weights[k];
        }
    return hit;
}
}
