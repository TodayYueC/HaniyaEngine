#include <haniya/content/Geometry.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <mapbox/earcut.hpp>

namespace haniya::content {
namespace {
using Point = std::array<double,2>;
using Ring = std::vector<Point>;

double turn(Point a, Point b, Point c) {
    return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0]);
}

bool touches(Point a, Point b, Point c, Point d) {
    for (unsigned axis : {0u,1u})
        if (std::max(a[axis],b[axis]) < std::min(c[axis],d[axis]) ||
            std::max(c[axis],d[axis]) < std::min(a[axis],b[axis])) return false;
    return turn(a,b,c)*turn(a,b,d) <= 0 && turn(c,d,a)*turn(c,d,b) <= 0;
}

// Edges have already been checked for contact. An odd number of crossings
// of the horizontal ray to the right puts the test point inside this ring.
bool contains(const Ring& ring, Point p) {
    bool inside = false;
    auto a = ring.back();
    for (auto b : ring) {
        if ((a[1] > p[1]) != (b[1] > p[1]) && (turn(a,b,p) > 0) == (b[1] > a[1])) inside = !inside;
        a = b;
    }
    return inside;
}

Error invalid(std::size_t ring, const char* message) {
    return {ErrorCode::InvalidValue, "rings[" + std::to_string(ring+1) + "]", message};
}

// Earcut assumes simple non-touching rings. Reject ambiguous geometry before
// triangulating and orient every contour so the solid lies on its left.
Result<std::vector<Ring>> prepare(std::span<const Contour> input) {
    if (input.empty()) return invalid(0,"expected outer contour");
    std::size_t total = 0;
    std::vector<Ring> rings;
    for (std::size_t k = 0; k < input.size(); ++k) {
        const auto n = input[k].size();
        if (n < 3) return invalid(k,"expected at least three points");
        if (n > maxContourPoints-total) return Error{ErrorCode::OutOfRange,"rings","too many contour points"};
        total += n;
        Ring ring;
        for (auto p : input[k]) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x) > 1e6f || std::abs(p.y) > 1e6f)
                return invalid(k,"coordinates must be finite and within +/-1000000");
            ring.push_back({p.x,p.y});
        }
        double area = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const auto a = ring[i], b = ring[(i+1)%n];
            if (turn(a,b,ring[(i+2)%n]) == 0) return invalid(k,"repeated point or collinear edges");
            area += turn(ring.front(),a,b);
            for (auto j = i+2; j < n; ++j) {
                if (!i && j == n-1) continue;
                if (touches(a,b,ring[j],ring[(j+1)%n])) return invalid(k,"self-intersection");
            }
            for (const auto& other : rings)
                for (std::size_t j = 0; j < other.size(); ++j)
                    if (touches(a,b,other[j],other[(j+1)%other.size()])) return invalid(k,"contours touch or intersect");
        }
        if (!area) return invalid(k,"zero area");
        if (k && !contains(rings.front(),ring.front())) return invalid(k,"hole outside outer contour");
        for (std::size_t j = 1; j < k; ++j)
            if (contains(rings[j],ring.front()) || contains(ring,rings[j].front())) return invalid(k,"nested holes");
        if ((area > 0) != (k == 0)) std::reverse(ring.begin(),ring.end());
        rings.push_back(std::move(ring));
    }
    return rings;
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

Result<render::MeshData> polygon(std::span<const Contour> input, float depth) {
    if (!std::isfinite(depth) || depth < 0 || depth > 1e6f)
        return Error{ErrorCode::InvalidValue,"depth","expected depth in [0,1000000]"};
    auto prepared = prepare(input);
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
    if (triangles.size() != 3*(n + 2*(rings.size()-1) - 2))
        return invalid(0,"incomplete triangulation");
    for (std::size_t i = 0; i < triangles.size(); i += 3) {
        const auto a = triangles[i], b = triangles[i+1], c = triangles[i+2];
        const auto& p = mesh.positions;
        if (!(base::cross(p[b]-p[a], p[c]-p[a]).z > 0)) return invalid(0,"degenerate triangle");
    }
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
