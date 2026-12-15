#include <haniya/systems/Physics.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace haniya::systems {
namespace {
using Point = std::array<double,3>;
constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

float get(Vec3 v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
void put(Vec3& v, int i, float value) { (i == 0 ? v.x : i == 1 ? v.y : v.z) = value; }
double ddot(Vec3 a, Vec3 b) { return double(a.x)*b.x + double(a.y)*b.y + double(a.z)*b.z; }

// Snap outwards when storing a double-precision contact plane in a float transform.
float outside(double plane, int sign) {
    float result = static_cast<float>(plane);
    if ((result - plane) * sign < 0) result = std::nextafter(result, sign * std::numeric_limits<float>::infinity());
    return result;
}

struct Box {
    std::array<Vec3,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};
    Vec3 half{};
    bool oriented{};
};
struct Bounds { Point lo, hi; };

std::optional<Box> boxOf(const Affine& world, const Collider& collider) {
    Box box;
    std::array<float,3> length{};
    for (int i = 0; i < 3; ++i) {
        length[i] = base::length(world.axis[i]);
        if (!(length[i] > 1e-12f) || !std::isfinite(length[i])) return {};
    }
    const auto& h = collider.half;
    if (!(h.x >= 0 && h.y >= 0 && h.z >= 0) || !base::finite(h)) return {};
    if (collider.round) {
        const float r = h.x * length[0];
        box.half = {r, r, r};
        return box;
    }
    for (int i = 0; i < 3; ++i) box.axes[i] = world.axis[i] * (1 / length[i]);
    box.half = {h.x * length[0], h.y * length[1], h.z * length[2]};
    const std::array<Vec3,3> identity{{{1,0,0},{0,1,0},{0,0,1}}};
    for (int i = 0; i < 3; ++i) box.oriented |= base::length(box.axes[i] - identity[i]) > 1e-6f;
    if (!box.oriented) box.axes = identity;
    return box;
}

Bounds boundsOf(const Box& box, Vec3 center) {
    Bounds result{};
    for (int a = 0; a < 3; ++a) {
        double radius = get(box.half, a);
        if (box.oriented) {
            radius = 0;
            for (int b = 0; b < 3; ++b) radius += std::abs(double(get(box.axes[b], a))) * get(box.half, b);
        }
        result.lo[a] = get(center, a) - radius;
        result.hi[a] = get(center, a) + radius;
    }
    return result;
}

struct Leaf { Bounds bounds; std::size_t index; Box box; Vec3 center; };
struct Sweep { double enter, exit; Vec3 normal; };

// Continuous separating-axis test for translation with fixed orientations: intersect the overlap
// intervals along both sets of face normals and, in 3D, the nine edge-cross-edge axes.
Sweep intersect(const Box& box, Vec3 start, Vec3 delta, const Leaf& obstacle, int dims) {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    Sweep hit{-infinity, infinity, {}};
    const Sweep miss{infinity, -infinity, {}};
    const auto& other = obstacle.box;
    auto test = [&](Vec3 axis) {
        const double length = std::sqrt(ddot(axis, axis));
        if (length < 1e-7) return true;
        double radius = 0;
        for (int i = 0; i < dims; ++i) {
            radius += std::abs(ddot(axis, box.axes[i])) * get(box.half, i);
            radius += std::abs(ddot(axis, other.axes[i])) * get(other.half, i);
        }
        const double p = ddot(start, axis) - ddot(obstacle.center, axis);
        const double speed = ddot(delta, axis);
        if (speed == 0) return std::abs(p) < radius;
        const double t0 = (-radius - p) / speed, t1 = (radius - p) / speed;
        if (std::min(t0, t1) > hit.enter) {
            hit.enter = std::min(t0, t1);
            const double sign = speed > 0 ? -1 : 1;
            hit.normal = {float(axis.x * sign / length), float(axis.y * sign / length), float(axis.z * sign / length)};
        }
        hit.exit = std::min(hit.exit, std::max(t0, t1));
        return hit.enter < hit.exit;
    };
    for (int i = 0; i < dims; ++i)
        if (!test(box.axes[i]) || !test(other.axes[i])) return miss;
    if (dims == 3)
        for (auto a : box.axes)
            for (auto b : other.axes)
                if (!test(cross(a, b))) return miss;
    return hit;
}

struct Tree {
    struct Node {
        Bounds bounds;
        std::size_t first, last;
        std::size_t left = 0, right = 0;
    };
    std::vector<Leaf> leaves;
    std::vector<Node> nodes;

    std::size_t build(std::size_t first, std::size_t last, int dims) {
        auto box = leaves[first].bounds;
        for (auto i = first + 1; i < last; ++i)
            for (int a = 0; a < dims; ++a) {
                box.lo[a] = std::min(box.lo[a], leaves[i].bounds.lo[a]);
                box.hi[a] = std::max(box.hi[a], leaves[i].bounds.hi[a]);
            }
        const auto index = nodes.size();
        nodes.push_back({box, first, last});
        if (last - first <= 4) return index;
        int axis = 0;
        for (int a = 1; a < dims; ++a)
            if (box.hi[a] - box.lo[a] > box.hi[axis] - box.lo[axis]) axis = a;
        const auto mid = std::midpoint(first, last);
        std::nth_element(leaves.begin() + std::ptrdiff_t(first), leaves.begin() + std::ptrdiff_t(mid),
                         leaves.begin() + std::ptrdiff_t(last), [axis](const Leaf& a, const Leaf& b) {
                             const auto ka = a.bounds.lo[axis] + a.bounds.hi[axis];
                             const auto kb = b.bounds.lo[axis] + b.bounds.hi[axis];
                             return ka == kb ? a.index < b.index : ka < kb;
                         });
        const auto left = build(first, mid, dims);
        const auto right = build(mid, last, dims);
        nodes[index].left = left;
        nodes[index].right = right;
        return index;
    }

    // Iterative traversal so large trees never recurse deeply.
    template<class Visitor> void query(const Bounds& area, int dims, Visitor& visit) const {
        if (nodes.empty()) return;
        std::vector<std::size_t> stack{0};
        while (!stack.empty()) {
            const auto& node = nodes[stack.back()];
            stack.pop_back();
            bool outside = false;
            for (int a = 0; a < dims; ++a)
                outside |= node.bounds.lo[a] > area.hi[a] || node.bounds.hi[a] < area.lo[a];
            if (outside) continue;
            if (node.left) {
                stack.push_back(node.right);
                stack.push_back(node.left);
            } else {
                for (auto i = node.first; i < node.last; ++i) visit(leaves[i]);
            }
        }
    }
};

struct Static {
    EntityHandle handle;
    Affine world;
    Collider collider;
    bool operator==(const Static& o) const {
        return handle == o.handle && world == o.world && collider.kind == o.collider.kind &&
               collider.half == o.collider.half && collider.flat == o.collider.flat && collider.round == o.collider.round;
    }
};

bool bySlot(EntityHandle a, EntityHandle b) { return a.slot < b.slot; }
}

struct Physics::Impl {
    std::vector<Static> statics, scratch;
    Tree flat, spatial;

    template<class Each, class WorldOf>
    Status sync(Each&& each, WorldOf&& worldOf, Stats& stats) {
        scratch.clear();
        if (auto error = each([&](EntityHandle h, const Collider& c) {
                if (c.kind == Collider::Kind::Static) scratch.push_back({h, {}, c});
            }))
            return error;
        std::sort(scratch.begin(), scratch.end(), [](const Static& a, const Static& b) { return bySlot(a.handle, b.handle); });
        for (auto& s : scratch) {
            auto world = worldOf(s.handle);
            if (auto* error = std::get_if<Error>(&world)) return *error;
            s.world = std::get<Affine>(world);
        }
        if (scratch == statics) return {};
        flat = {};
        spatial = {};
        for (std::size_t i = 0; i < scratch.size(); ++i) {
            const auto box = boxOf(scratch[i].world, scratch[i].collider);
            if (!box)
                return Error{ErrorCode::InvalidValue, "core.Collider",
                             "static collider at slot " + std::to_string(scratch[i].handle.slot) +
                                 " has a degenerate or non-finite shape"};
            (scratch[i].collider.flat ? flat : spatial)
                .leaves.push_back({boundsOf(*box, scratch[i].world.origin), i, *box, scratch[i].world.origin});
        }
        if (!flat.leaves.empty()) flat.build(0, flat.leaves.size(), 2);
        if (!spatial.leaves.empty()) spatial.build(0, spatial.leaves.size(), 3);
        statics.swap(scratch);
        ++stats.rebuilds;
        stats.statics = statics.size();
        return {};
    }

    std::vector<std::size_t> overlaps(const Box& shape, Vec3 center, bool isFlat) const {
        const auto box = boundsOf(shape, center);
        const int dims = isFlat ? 2 : 3;
        std::vector<std::size_t> result;
        auto test = [&](const Leaf& leaf) {
            for (int a = 0; a < dims; ++a)
                if (box.hi[a] <= leaf.bounds.lo[a] || box.lo[a] >= leaf.bounds.hi[a]) return;
            if (shape.oriented || leaf.box.oriented) {
                const auto overlap = intersect(shape, center, {}, leaf, dims);
                if (overlap.enter >= overlap.exit) return;
            }
            result.push_back(leaf.index);
        };
        (isFlat ? flat : spatial).query(box, dims, test);
        std::sort(result.begin(), result.end());
        return result;
    }

    void move(const Box& shape, bool isFlat, Vec3& position, Vec3 delta, EntityHandle mover,
              std::vector<Contact>& contacts) const {
        const int dims = isFlat ? 2 : 3;
        const auto& tree = isFlat ? flat : spatial;
        if (dims == 2) {
            position.z += delta.z;
            delta.z = 0;
        }
        // Bound repeated contacts in acute corners, discarding any unverified remainder.
        for (int iteration = 0; iteration < 6; ++iteration) {
            auto area = boundsOf(shape, position);
            for (int a = 0; a < dims; ++a) {
                area.lo[a] += std::min(0.f, get(delta, a));
                area.hi[a] += std::max(0.f, get(delta, a));
            }
            double time = 1, plane = 0;
            int axis = -1;
            Vec3 normal{};
            std::size_t obstacle = none;
            auto sweep = [&](const Leaf& leaf) {
                if (shape.oriented || leaf.box.oriented) {
                    const auto hit = intersect(shape, position, delta, leaf, dims);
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
                    const double lo = leaf.bounds.lo[a] - get(shape.half, a);
                    const double hi = leaf.bounds.hi[a] + get(shape.half, a);
                    const double p = get(position, a), v = get(delta, a);
                    if (!v) {
                        if (p <= lo || p >= hi) return;
                        continue;
                    }
                    const double near = v > 0 ? lo : hi;
                    const double far = v > 0 ? hi : lo;
                    const double t = (near - p) / v;
                    if (t > enter) {
                        enter = t;
                        face = a;
                        surface = near;
                    }
                    exit = std::min(exit, (far - p) / v);
                }
                if (enter < 0 || enter >= exit || enter > time) return;
                if (enter == time && obstacle < leaf.index) return;
                time = enter;
                axis = face;
                plane = surface;
                obstacle = leaf.index;
            };
            tree.query(area, dims, sweep);
            for (int a = 0; a < dims; ++a) put(position, a, static_cast<float>(get(position, a) + get(delta, a) * time));
            if (obstacle == none) return;
            if (axis >= 0) {
                const int sign = get(delta, axis) > 0 ? -1 : 1;
                put(position, axis, outside(plane, sign));
                normal = {};
                put(normal, axis, static_cast<float>(sign));
                put(delta, axis, 0);
            } else {
                const double inward = ddot(delta, normal) / ddot(normal, normal);
                // One ulp at the impact point may be smaller than the rounding error at the end of a
                // long slide. Budget for both float conversions.
                double error = 0;
                for (int a = 0; a < dims; ++a) {
                    put(delta, a, float(get(delta, a) - inward * get(normal, a)));
                    error += std::abs(get(normal, a)) *
                             (std::abs(double(get(position, a))) + std::abs(get(delta, a)) * (1 - time));
                }
                const double skin = 4 * std::numeric_limits<float>::epsilon() * error;
                for (int a = 0; a < dims; ++a) put(position, a, float(get(position, a) + skin * get(normal, a)));
            }
            contacts.push_back({mover, statics[obstacle].handle, normal, position});
            delta = delta * static_cast<float>(1 - time);
            if (delta == Vec3{}) return;
        }
    }
};

Physics::Physics() : impl_(std::make_unique<Impl>()) {}
Physics::~Physics() = default;

Result<std::unique_ptr<Physics>> Physics::install(Simulation& simulation) {
    auto& world = simulation.world();
    if (auto error = world.registerComponent<Collider>("core.Collider")) return *error;
    if (auto error = world.registerComponent<Motion>("core.Motion")) return *error;
    if (auto error = simulation.registerStream<Contact>("core.Contact")) return *error;
    std::unique_ptr<Physics> physics(new Physics());
    auto* raw = physics.get();
    System system{"core.physics", Phase::Physics, {"core.Collider"}, {"core.Motion", "core.Transform", "core.Contact"},
                  {}, {}, [raw](StepContext& context) { return raw->step(context); }};
    if (auto error = simulation.addSystem(std::move(system))) return *error;
    return physics;
}

Status Physics::step(StepContext& ctx) {
    if (auto error = impl_->sync([&](auto&& fn) { return ctx.each<const Collider>(fn); },
                                 [&](EntityHandle h) { return ctx.worldTransform(h); }, stats_))
        return error;
    std::vector<std::pair<EntityHandle, Motion>> movers;
    if (auto error = ctx.each<Motion>([&](EntityHandle h, Motion& m) {
            if (m.velocity != Vec3{} || m.displacement != Vec3{}) movers.emplace_back(h, m);
            m.displacement = {};
        }))
        return error;
    std::sort(movers.begin(), movers.end(), [](const auto& a, const auto& b) { return bySlot(a.first, b.first); });
    std::vector<Contact> contacts;
    for (const auto& [handle, motion] : movers) {
        auto path = [&](const char* what) {
            return Error{ErrorCode::InvalidValue, "slot " + std::to_string(handle.slot), what};
        };
        if (!base::finite(motion.velocity) || !base::finite(motion.displacement))
            return path("motion velocity and displacement must be finite");
        const auto* local = ctx.read<Transform>(handle);
        if (!local) return path("core.Motion needs core.Transform");
        const auto step = motion.velocity * ctx.dt();
        auto next = *local;
        const auto* collider = ctx.read<Collider>(handle);
        if (!collider) {
            // Same rounding order as v1: integrate velocity, then add the displacement.
            next.position = next.position + step;
            next.position = next.position + motion.displacement;
        } else {
            if (collider->kind == Collider::Kind::Static) return path("static colliders cannot have motion");
            if (ctx.parent(handle)) return path("kinematic colliders must be roots");
            const auto box = boxOf(local->matrix(), *collider);
            if (!box) return path("kinematic collider has a degenerate or non-finite shape");
            impl_->move(*box, collider->flat, next.position, motion.displacement + step, handle, contacts);
        }
        if (auto error = ctx.setTransform(handle, next)) return error;
    }
    for (auto& contact : contacts)
        if (auto error = ctx.emit(contact)) return error;
    return {};
}

std::vector<EntityHandle> Physics::overlaps(World& world, EntityHandle handle) {
    std::vector<EntityHandle> result;
    const auto* collider = std::as_const(world).find<Collider>(handle);
    if (!collider) return result;
    const auto status = impl_->sync([&](auto&& fn) { return world.each<const Collider>(fn); },
                                    [&](EntityHandle h) { return world.worldTransform(h); }, stats_);
    const auto pose = world.worldTransform(handle);
    if (status || std::holds_alternative<Error>(pose)) return result;
    const auto box = boxOf(std::get<Affine>(pose), *collider);
    if (!box) return result;
    for (auto index : impl_->overlaps(*box, std::get<Affine>(pose).origin, collider->flat))
        if (impl_->statics[index].handle != handle) result.push_back(impl_->statics[index].handle);
    return result;
}
}
