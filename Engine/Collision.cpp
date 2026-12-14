#include "Collision.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace haniya {
namespace {
double radius(const Entity& e, int axis) {
    return 0.5 * e.size[(e.kind == "disc" || e.kind == "sphere") ? 0 : axis];
}

// Snap outwards when storing a double-precision contact plane in a float transform.
float outside(double plane, int sign) {
    float result = static_cast<float>(plane);
    if ((result - plane) * sign < 0)
        result = std::nextafter(result, sign * std::numeric_limits<float>::infinity());
    return result;
}
}

CollisionWorld::Bounds CollisionWorld::bounds(const Entity& e) {
    Bounds result{};
    for (int a = 0; a < 3; ++a) {
        result.lo[a] = e.position[a] - radius(e, a);
        result.hi[a] = e.position[a] + radius(e, a);
    }
    return result;
}

CollisionWorld::CollisionWorld(const Scene& scene) {
    for (std::size_t i = 0; i < scene.entities.size(); ++i) {
        const auto& e = scene.entities[i];
        if (e.body != Body::Static) continue;
        (e.flat() ? flat_ : spatial_).leaves.push_back({bounds(e), i});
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
    const auto box = bounds(e);
    const int dims = e.flat() ? 2 : 3;
    std::vector<std::size_t> result;
    auto test = [&](const Leaf& leaf) {
        for (int a = 0; a < dims; ++a)
            if (box.hi[a] <= leaf.bounds.lo[a] || box.lo[a] >= leaf.bounds.hi[a]) return;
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
    // Each hit removes one axis. Sweep the remainder again to slide along walls.
    for (int iteration = 0; iteration < dims; ++iteration) {
        auto area = bounds(e);
        for (int a = 0; a < dims; ++a) {
            area.lo[a] += std::min(0.f, delta[a]);
            area.hi[a] += std::max(0.f, delta[a]);
        }
        double time = 1, plane = 0;
        int axis = -1;
        std::size_t obstacle = std::numeric_limits<std::size_t>::max();
        auto sweep = [&](const Leaf& leaf) {
            // Sweep the center through the obstacle expanded by the mover's radii.
            double enter = -std::numeric_limits<double>::infinity();
            double exit = std::numeric_limits<double>::infinity();
            int face = -1;
            double surface = 0;
            for (int a = 0; a < dims; ++a) {
                const double lo = leaf.bounds.lo[a] - radius(e, a);
                const double hi = leaf.bounds.hi[a] + radius(e, a);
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
        if (axis < 0) return;
        const int sign = delta[axis] > 0 ? -1 : 1;
        e.position[axis] = outside(plane, sign);
        Vec3 normal{};
        normal[axis] = static_cast<float>(sign);
        contacts.push_back({index, obstacle, normal, e.position});
        delta[axis] = 0;
        for (float& value : delta) value *= static_cast<float>(1 - time);
        if (delta == Vec3{}) return;
    }
}
}
