#include "Collision.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace haniya {
namespace {
double dot(Vec3 a, Vec3 b) {
    return double(a[0])*b[0] + double(a[1])*b[1] + double(a[2])*b[2];
}

// Snap outwards when storing a double-precision contact plane in a float transform.
float outside(double plane, int sign) {
    float result = static_cast<float>(plane);
    if ((result - plane) * sign < 0)
        result = std::nextafter(result, sign * std::numeric_limits<float>::infinity());
    return result;
}
}

CollisionWorld::Box::Box(const Entity& e) {
    const bool round = e.kind == "disc" || e.kind == "sphere";
    oriented = !round && e.rotation != Vec3{};
    if (oriented) basis = rotation(e.rotation);
    for (int a = 0; a < 3; ++a) half[a] = .5f*e.size[round ? 0 : a];
}

CollisionWorld::Bounds CollisionWorld::Box::bounds(Vec3 center) const {
    Bounds result{};
    for (int a = 0; a < 3; ++a) {
        double radius = half[a];
        if (oriented) {
            radius = 0;
            for (int b = 0; b < 3; ++b) radius += std::abs(double(basis.axes[b][a]))*half[b];
        }
        result.lo[a] = center[a] - radius;
        result.hi[a] = center[a] + radius;
    }
    return result;
}

// Continuous separating-axis test for translation with fixed orientations.
// Intersect the time intervals of overlap along both sets of face normals
// and, in 3D, the nine possible edge-cross-edge axes.
CollisionWorld::Sweep CollisionWorld::intersect(const Box& box, Vec3 start, Vec3 delta,
                                                 const Leaf& obstacle, int dims) {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    Sweep hit{-infinity,infinity,{}};
    const Sweep miss{infinity,-infinity,{}};
    const auto& other = obstacle.box;
    auto test = [&](Vec3 axis) {
        const double length = std::sqrt(dot(axis,axis));
        if (length < 1e-7) return true;
        double radius = 0;
        for (int i = 0; i < dims; ++i) {
            radius += std::abs(dot(axis,box.basis.axes[i]))*box.half[i];
            radius += std::abs(dot(axis,other.basis.axes[i]))*other.half[i];
        }
        const double p = dot(start,axis) - dot(obstacle.center,axis);
        const double speed = dot(delta,axis);
        if (speed == 0) return std::abs(p) < radius;
        const double t0 = (-radius-p)/speed, t1 = (radius-p)/speed;
        if (std::min(t0,t1) > hit.enter) {
            hit.enter = std::min(t0,t1);
            for (int i = 0; i < 3; ++i) hit.normal[i] = float(axis[i]*(speed > 0 ? -1 : 1)/length);
        }
        hit.exit = std::min(hit.exit,std::max(t0,t1));
        return hit.enter < hit.exit;
    };
    for (int i = 0; i < dims; ++i)
        if (!test(box.basis.axes[i]) || !test(other.basis.axes[i])) return miss;
    if (dims == 3) {
        for (auto a : box.basis.axes) for (auto b : other.basis.axes)
            if (!test({a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]})) return miss;
    }
    return hit;
}

CollisionWorld::CollisionWorld(const Scene& scene) {
    for (std::size_t i = 0; i < scene.entities.size(); ++i) {
        const auto& e = scene.entities[i];
        if (e.body != Body::Static) continue;
        Box box(e);
        (e.flat() ? flat_ : spatial_).leaves.push_back({box.bounds(e.position), i, box,e.position});
    }
    if (!flat_.leaves.empty()) flat_.build(0, flat_.leaves.size(), 2);
    if (!spatial_.leaves.empty()) spatial_.build(0, spatial_.leaves.size(), 3);
}

std::size_t CollisionWorld::Tree::build(std::size_t first, std::size_t last, int dimensions) {
    auto box = leaves[first].bounds;
    for (auto i = first + 1; i < last; ++i) {
        for (int a = 0; a < dimensions; ++a) {
            box.lo[a] = std::min(box.lo[a], leaves[i].bounds.lo[a]);
            box.hi[a] = std::max(box.hi[a], leaves[i].bounds.hi[a]);
        }
    }
    const auto index = nodes.size();
    nodes.push_back({box, first, last});
    if (last - first <= 4) return index;
    int axis = 0;
    for (int a = 1; a < dimensions; ++a)
        if (box.hi[a] - box.lo[a] > box.hi[axis] - box.lo[axis]) axis = a;
    const auto mid = std::midpoint(first, last);
    std::nth_element(leaves.begin()+first, leaves.begin()+mid, leaves.begin()+last,
        [axis](const Leaf& a, const Leaf& b) {
            return a.bounds.lo[axis] + a.bounds.hi[axis] < b.bounds.lo[axis] + b.bounds.hi[axis];
        });
    nodes[index].left = build(first, mid, dimensions);
    nodes[index].right = build(mid, last, dimensions);
    return index;
}

template<class Visitor>
void CollisionWorld::Tree::query(std::size_t index, const Bounds& area, int dimensions,
                                 Visitor& visit) const {
    if (nodes.empty()) return;
    const auto& node = nodes[index];
    for (int a = 0; a < dimensions; ++a)
        if (node.bounds.lo[a] > area.hi[a] || node.bounds.hi[a] < area.lo[a]) return;
    if (node.left) {
        query(node.left, area, dimensions, visit);
        query(node.right, area, dimensions, visit);
    } else {
        for (auto i = node.first; i < node.last; ++i) visit(leaves[i]);
    }
}

std::vector<std::size_t> CollisionWorld::overlaps(const Entity& e) const {
    const Box shape(e);
    const auto box = shape.bounds(e.position);
    const int dims = e.flat() ? 2 : 3;
    std::vector<std::size_t> result;
    auto test = [&](const Leaf& leaf) {
        for (int a = 0; a < dims; ++a)
            if (box.hi[a] <= leaf.bounds.lo[a] || box.lo[a] >= leaf.bounds.hi[a]) return;
        if (shape.oriented || leaf.box.oriented) {
            const auto overlap = intersect(shape,e.position,{},leaf,dims);
            if (overlap.enter >= overlap.exit) return;
        }
        result.push_back(leaf.index);
    };
    (e.flat() ? flat_ : spatial_).query(0, box, dims, test);
    std::sort(result.begin(), result.end());
    return result;
}

void CollisionWorld::move(Entity& e, std::size_t index, Vec3 delta,
                          std::vector<Contact>& contacts) const {
    const int dims = e.flat() ? 2 : 3;
    const auto& tree = e.flat() ? flat_ : spatial_;
    if (dims == 2) e.position[2] += delta[2];
    const Box shape(e);
    // Bound repeated contacts in acute corners, discarding any unverified remainder.
    for (int iteration = 0; iteration < 6; ++iteration) {
        auto area = shape.bounds(e.position);
        for (int a = 0; a < dims; ++a) {
            area.lo[a] += std::min(0.f, delta[a]);
            area.hi[a] += std::max(0.f, delta[a]);
        }
        double time = 1, plane = 0;
        int axis = -1;
        Vec3 normal{};
        std::size_t obstacle = std::numeric_limits<std::size_t>::max();
        auto sweep = [&](const Leaf& leaf) {
            if (shape.oriented || leaf.box.oriented) {
                const auto hit = intersect(shape,e.position,delta,leaf,dims);
                if (hit.enter < 0 || hit.enter > time || (hit.enter == time && obstacle < leaf.index)) return;
                time = hit.enter;
                axis = -1;
                normal = hit.normal;
                obstacle = leaf.index;
                return;
            }
            // Sweep the center through the obstacle expanded by the mover's radii.
            double enter = -std::numeric_limits<double>::infinity();
            double exit = std::numeric_limits<double>::infinity();
            int face = -1;
            double surface = 0;
            for (int a = 0; a < dims; ++a) {
                const double lo = leaf.bounds.lo[a] - shape.half[a];
                const double hi = leaf.bounds.hi[a] + shape.half[a];
                const double p = e.position[a], v = delta[a];
                if (!v) {
                    if (p <= lo || p >= hi) return;
                    continue;
                }
                const double near = v > 0 ? lo : hi;
                const double far = v > 0 ? hi : lo;
                const double t = (near - p) / v;
                if (t > enter) { enter = t; face = a; surface = near; }
                exit = std::min(exit, (far - p) / v);
            }
            if (enter < 0 || enter >= exit || enter > time) return;
            if (enter == time && obstacle < leaf.index) return;
            time = enter;
            axis = face;
            plane = surface;
            obstacle = leaf.index;
        };
        tree.query(0, area, dims, sweep);
        for (int a = 0; a < dims; ++a)
            e.position[a] = static_cast<float>(e.position[a] + delta[a] * time);
        if (obstacle == std::numeric_limits<std::size_t>::max()) return;
        if (axis >= 0) {
            const int sign = delta[axis] > 0 ? -1 : 1;
            e.position[axis] = outside(plane, sign);
            normal = {};
            normal[axis] = static_cast<float>(sign);
            delta[axis] = 0;
        } else {
            const double inward = dot(delta,normal)/dot(normal,normal);
            // A single ulp at the impact point may be smaller than the rounding
            // error at the end of a long slide. Budget for both float conversions.
            double error = 0;
            for (int a = 0; a < dims; ++a) {
                delta[a] = float(delta[a] - inward*normal[a]);
                error += std::abs(normal[a]) * (std::abs(double(e.position[a])) +
                                               std::abs(delta[a])*(1-time));
            }
            const double skin = 4*std::numeric_limits<float>::epsilon()*error;
            for (int a = 0; a < dims; ++a)
                e.position[a] = float(e.position[a] + skin*normal[a]);
        }
        contacts.push_back({index, obstacle, normal, e.position});
        for (float& value : delta) value *= static_cast<float>(1 - time);
        if (delta == Vec3{}) return;
    }
}
}
