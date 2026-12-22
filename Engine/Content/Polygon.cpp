#include "Contour.hpp"
#include <algorithm>
#include <cmath>
#include <mapbox/earcut.hpp>

namespace haniya::content {
namespace {
double turn(Point a, Point b, Point c) {
    return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0]);
}

double area(const Ring& ring) {
    double sum = 0;
    for (std::size_t i = 2; i < ring.size(); ++i) sum += turn(ring[0],ring[i-1],ring[i]);
    return sum;
}

void walls(render::MeshData& mesh, const Ring& ring, float depth) {
    for (std::size_t i = 0; i < ring.size(); ++i) {
        auto a = ring[i], b = ring[(i+1)%ring.size()];
        const auto start = std::uint32_t(mesh.positions.size());
        const double dx = b[0]-a[0], dy = b[1]-a[1], len = std::hypot(dx,dy);
        const base::Vec3 normal{float(dy/len),float(-dx/len),0};
        mesh.positions.insert(mesh.positions.end(), {{float(a[0]),float(a[1]),0},{float(b[0]),float(b[1]),0},
            {float(b[0]),float(b[1]),depth},{float(a[0]),float(a[1]),depth}});
        mesh.uvs.insert(mesh.uvs.end(), {{0,1},{1,1},{1,0},{0,0}});
        mesh.normals.insert(mesh.normals.end(),4,normal);
        for (unsigned offset : {0u,1u,2u,0u,2u,3u}) mesh.indices.push_back(start+offset);
    }
}
}

std::vector<std::uint32_t> triangulate(std::span<const base::Vec3> points) {
    if (points.size() < 3) return {};
    const auto axis = [&](std::size_t i, unsigned k) {
        const auto& p = points[i];
        return double(k == 0 ? p.x : k == 1 ? p.y : p.z);
    };
    // Seen along the axis that shows the most of it.
    std::vector<Ring> best(1);
    double most = 0;
    for (unsigned k = 0; k < 3; ++k) {
        Ring seen;
        for (std::size_t i = 0; i < points.size(); ++i) seen.push_back({axis(i, (k + 1) % 3), axis(i, (k + 2) % 3)});
        if (const double size = area(seen); std::abs(size) > std::abs(most)) {
            most = size;
            best[0] = std::move(seen);
        }
    }
    if (most == 0 || !std::isfinite(most)) return {};
    if (points.size() == 3) return {0, 1, 2};
    if (most < 0)  // Earcut always answers counter-clockwise; mirrored, that is the outline's own order.
        for (auto& p : best[0]) p[0] = -p[0];
    return mapbox::earcut<std::uint32_t>(best);
}

Result<render::MeshData> polygon(std::span<const Contour> input, float depth) {
    if (!std::isfinite(depth) || depth < 0)
        return Error{ErrorCode::InvalidValue,"depth","expected a finite depth that is not negative"};
    auto prepared = prepareContours(input);
    if (auto* error = std::get_if<Error>(&prepared)) return *error;
    const auto& rings = std::get<std::vector<Ring>>(prepared);
    const auto triangles = mapbox::earcut<std::uint32_t>(rings);
    render::MeshData mesh;
    Point low = rings[0][0], high = low;
    for (auto p : rings.front())
        for (unsigned i : {0u,1u}) {
            low[i] = std::min(low[i],p[i]);
            high[i] = std::max(high[i],p[i]);
        }
    for (const auto& ring : rings)
        for (auto p : ring) {
            mesh.positions.push_back({float(p[0]),float(p[1]),depth});
            mesh.normals.push_back({0,0,1});
            mesh.uvs.push_back({float((p[0]-low[0])/(high[0]-low[0])),float((high[1]-p[1])/(high[1]-low[1]))});
        }
    const auto n = std::uint32_t(mesh.positions.size());
    // Earcut may leave out a corner that ends up on a straight edge; the covered area stays the same.
    std::vector<Point> corners;
    corners.reserve(n);
    double expected = 0, covered = 0;
    for (const auto& ring : rings) {
        expected += area(ring);
        corners.insert(corners.end(),ring.begin(),ring.end());
    }
    for (std::size_t i = 0; i < triangles.size(); i += 3)
        covered += std::abs(turn(corners[triangles[i]],corners[triangles[i+1]],corners[triangles[i+2]]));
    if (!(std::abs(covered-expected) <= 1e-6*expected))
        return Error{ErrorCode::InvalidValue,"rings[1]","incomplete triangulation"};
    mesh.indices = triangles;
    if (depth > 0) {
        mesh.positions.reserve(n*6);
        mesh.uvs.reserve(n*6);
        for (std::uint32_t i = 0; i < n; ++i) {
            const auto p = mesh.positions[i];
            mesh.positions.push_back({p.x,p.y,0});
            mesh.uvs.push_back(mesh.uvs[i]);
            mesh.normals.push_back({0,0,-1});
        }
        for (std::size_t i = 0; i < triangles.size(); i+=3)
            mesh.indices.insert(mesh.indices.end(), {n+triangles[i],n+triangles[i+2],n+triangles[i+1]});
        for (const auto& ring : rings) walls(mesh,ring,depth);
    }
    if (auto error = render::validate(mesh)) return *error;
    return mesh;
}
}
