#include <haniya/render/Rays.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

namespace haniya::render {
namespace {
constexpr std::uint32_t none = UINT32_MAX;
using D = std::array<double, 3>;
D wide(Vec3 v) { return {v.x, v.y, v.z}; }
D minus(D a, D b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(D a, D b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
D cross(D a, D b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

Vec3 least(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 most(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
Bounds both(const Bounds& a, const Bounds& b) { return {least(a.low, b.low), most(a.high, b.high)}; }
float part(Vec3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

// Rounding must not let a ray slip past a surface at the edge of its box.
Bounds wider(Bounds b) {
    const auto up = [](float v) { return v + std::abs(v) * 1e-6f + 1e-30f; };
    const auto down = [](float v) { return v - std::abs(v) * 1e-6f - 1e-30f; };
    return {{down(b.low.x), down(b.low.y), down(b.low.z)}, {up(b.high.x), up(b.high.y), up(b.high.z)}};
}

// The corners round differently in the tree and in the triangle, relative to how far from the origin they are.
Bounds placed(const Bounds& local, const base::Affine& m) {
    Bounds out;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{i & 1 ? local.high.x : local.low.x, i & 2 ? local.high.y : local.low.y, i & 4 ? local.high.z : local.low.z};
        const auto p = m.point(corner);
        out = i ? both(out, {p, p}) : Bounds{p, p};
    }
    const float far = std::max({std::abs(m.origin.x), std::abs(m.origin.y), std::abs(m.origin.z), std::abs(out.low.x), std::abs(out.low.y),
                                std::abs(out.low.z), std::abs(out.high.x), std::abs(out.high.y), std::abs(out.high.z)}) * 1e-6f;
    return {{out.low.x - far, out.low.y - far, out.low.z - far}, {out.high.x + far, out.high.y + far, out.high.z + far}};
}

std::array<Vec3, 3> corners(const MeshData& mesh, const std::vector<Vec3>& bent, std::uint32_t triangle) {
    const auto* index = &mesh.indices[std::size_t(triangle) * 3];
    if (!bent.empty()) return {bent[index[0]], bent[index[1]], bent[index[2]]};
    if (mesh.layout.empty()) return {mesh.positions[index[0]], mesh.positions[index[1]], mesh.positions[index[2]]};
    return {vertexPosition(mesh, index[0]), vertexPosition(mesh, index[1]), vertexPosition(mesh, index[2])};
}
}  // namespace

double detail::enters(const Bounds& box, const double (&o)[3], const double (&inverse)[3], double far) noexcept {
    const float low[3]{box.low.x, box.low.y, box.low.z}, high[3]{box.high.x, box.high.y, box.high.z};
    double near = 0;
    for (int a = 0; a < 3; ++a) {
        if (!std::isfinite(inverse[a])) {
            if (o[a] < low[a] || o[a] > high[a]) return -1;
            continue;
        }
        double in = (low[a] - o[a]) * inverse[a], out = (high[a] - o[a]) * inverse[a];
        if (in > out) std::swap(in, out);
        near = std::max(near, in);
        far = std::min(far, out);
        if (near > far) return -1;
    }
    return near;
}

BoxTree::BoxTree(std::vector<Bounds> boxes, std::uint32_t leaf) : boxes_(std::move(boxes)), order_(boxes_.size()), home_(boxes_.size()) {
    if (boxes_.empty()) return;
    for (auto& b : boxes_) b = wider(b);
    std::iota(order_.begin(), order_.end(), 0u);
    const auto middle = [&](std::uint32_t box, int axis) { return part(boxes_[box].low, axis) + part(boxes_[box].high, axis); };
    nodes_.push_back({{}, 0, std::uint32_t(boxes_.size()), none});
    for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
        const auto [ignored, first, count, parent] = nodes_[n];
        const auto begin = order_.begin() + first, end = begin + count;
        Bounds all = boxes_[*begin];
        Vec3 low{middle(*begin, 0), middle(*begin, 1), middle(*begin, 2)}, high = low;
        for (auto i = begin; i != end; ++i) {
            all = both(all, boxes_[*i]);
            const Vec3 m{middle(*i, 0), middle(*i, 1), middle(*i, 2)};
            low = least(low, m), high = most(high, m);
        }
        nodes_[n].bounds = all;
        const Vec3 size = high - low;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        if (count <= leaf || !(part(size, axis) > 0)) {
            for (auto i = begin; i != end; ++i) home_[*i] = n;
            continue;
        }
        // In the middle of the space, or of the boxes where nearly all lie on one side of it.
        const float cut = part(low, axis) + part(size, axis) / 2;
        auto half = std::partition(begin, end, [&](std::uint32_t box) { return middle(box, axis) < cut; });
        if (half - begin < std::ptrdiff_t(count / 16) || end - half < std::ptrdiff_t(count / 16) || half == begin || half == end) {
            half = begin + count / 2;
            std::nth_element(begin, half, end, [&](std::uint32_t a, std::uint32_t b) { return std::pair{middle(a, axis), a} < std::pair{middle(b, axis), b}; });
        }
        const auto left = std::uint32_t(half - begin), child = std::uint32_t(nodes_.size());
        nodes_[n].first = child;
        nodes_[n].count = 0;
        nodes_.push_back({{}, first, left, n});
        nodes_.push_back({{}, first + left, count - left, n});
    }
}

void BoxTree::fit(Node& node) const {
    if (!node.count) {
        node.bounds = both(nodes_[node.first].bounds, nodes_[node.first + 1].bounds);
        return;
    }
    node.bounds = boxes_[order_[node.first]];
    for (std::uint32_t i = 1; i < node.count; ++i) node.bounds = both(node.bounds, boxes_[order_[node.first + i]]);
}

void BoxTree::set(std::uint32_t box, const Bounds& bounds) {
    boxes_[box] = wider(bounds);
    for (auto n = home_[box]; n != none; n = nodes_[n].parent) {
        const auto before = nodes_[n].bounds;
        fit(nodes_[n]);
        if (nodes_[n].bounds == before) break;
    }
}

namespace {
std::optional<TriangleHit> meets(const std::array<Vec3, 3>& corner, std::uint32_t triangle, Vec3 origin, Vec3 direction, double far, bool backFaces) {
    const D a = wide(corner[0]), ab = minus(wide(corner[1]), a), ac = minus(wide(corner[2]), a), d = wide(direction);
    const D p = cross(d, ac);
    const double facing = dot(ab, p);  // Positive when the front of the triangle faces the ray.
    if (facing == 0 || (facing < 0 && !backFaces)) return {};
    const D s = minus(wide(origin), a);
    const double u = dot(s, p) / facing;
    if (!(u >= 0 && u <= 1)) return {};
    const D q = cross(s, ab);
    const double v = dot(d, q) / facing;
    if (!(v >= 0 && u + v <= 1)) return {};
    const double t = dot(ac, q) / facing;
    if (!(t >= 0 && t <= far)) return {};
    return TriangleHit{t, {1 - u - v, u, v}, triangle};
}
}  // namespace
std::optional<TriangleHit> meets(const MeshData& mesh, std::uint32_t triangle, Vec3 origin, Vec3 direction, double far, bool backFaces) {
    return meets(corners(mesh, {}, triangle), triangle, origin, direction, far, backFaces);
}

std::shared_ptr<RayScene::Shape> RayScene::shapeOf(const std::shared_ptr<const MeshData>& data) {
    auto& shape = shapes_[data.get()];
    if (!shape || shape->data.lock() != data) shape = std::make_shared<Shape>(Shape{data, {}, {}});
    return shape;
}

bool RayScene::stand(world::World& world, const Resources& resources, Item& item) {
    const auto& mesh = *resources.mesh(item.mesh);
    auto posed = poseOf(world, item.entity, mesh);
    if (posed && fits(*posed.data, mesh)) posed = {};  // The picture leaves it out and says why.
    const bool skin = posed && !posed.data->joints.empty() && !mesh.skin.empty();
    const auto at = std::get<base::Affine>(world.worldTransform(skin ? posed.entity : item.entity));
    if (item.shape && at == item.world && posed.data == item.pose) return false;
    if (!item.shape || posed.data != item.pose) item.shape = posed ? std::make_shared<Shape>() : shapeOf(resources.share(item.mesh));
    item.world = at, item.pose = posed.data;
    return true;
}

Bounds RayScene::box(const Resources& resources, const Item& item) {
    const auto& measures = *resources.measures(item.mesh);
    std::optional<Bounds> all;
    for (std::size_t part = 0; part < measures.parts.size(); ++part) {
        const auto b = item.pose ? bentBounds(*resources.mesh(item.mesh), measures, part, *item.pose) : measures.parts[part];
        all = all ? both(*all, b) : b;
    }
    return placed(*all, item.world);
}

void RayScene::place(world::World& world, const Resources& resources, std::uint32_t i) {
    if (stand(world, resources, items_[i])) tree_.set(i, box(resources, items_[i]));
}

void RayScene::update(world::World& world, const Resources& resources) {
    if (looked_ && store_ == resources.id()) {
        for (const auto entity : moved_) {
            std::vector<world::EntityHandle> open{entity};
            while (!open.empty()) {
                const auto e = open.back();
                open.pop_back();
                if (e.slot < itemOf_.size() && itemOf_[e.slot] != none) place(world, resources, itemOf_[e.slot]);
                for (const auto child : world.children(e)) open.push_back(child);
            }
        }
        moved_.clear();
        return;
    }
    moved_.clear();
    // The usual case: the same things, some of which moved.
    std::size_t n = 0;
    bool same = store_ == resources.id();
    std::vector<Item> now;
    now.reserve(items_.size());
    (void)world.each<const MeshInstance>([&](world::EntityHandle e, const MeshInstance& m) {
        if (!resources.mesh(m.mesh) || world.find<Canvas>(e)) return;
        const auto version = resources.version(m.mesh);
        same = same && n < items_.size() && items_[n].entity == e && items_[n].mesh == m.mesh && items_[n].version == version;
        if (same) items_[n].layers = m.layers, items_[n].pickable = m.pickable;
        now.push_back({e, m.mesh, version, m.layers, m.pickable, {}, {}});
        ++n;
    });
    looked_ = true;
    store_ = resources.id();
    if (same && n == items_.size()) {
        for (std::uint32_t i = 0; i < n; ++i) place(world, resources, i);
        return;
    }
    items_ = std::move(now);
    itemOf_.clear();
    std::vector<Bounds> boxes(items_.size());
    for (std::uint32_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        (void)stand(world, resources, item);
        boxes[i] = box(resources, item);
        if (itemOf_.size() <= item.entity.slot) itemOf_.resize(std::size_t(item.entity.slot) + 1, none);
        itemOf_[item.entity.slot] = i;
    }
    std::erase_if(shapes_, [](const auto& each) { return each.second.use_count() == 1; });  // Nothing shows them any more.
    tree_ = BoxTree(std::move(boxes), 2);
}

std::vector<RayScene::Hit> RayScene::cast(world::World& world, const Resources& resources, const Query& query, bool all) {
    update(world, resources);
    const float length = base::length(query.direction);
    const Vec3 direction = query.direction * (1 / length);
    struct Found {
        std::uint32_t item;
        TriangleHit hit;
    };
    std::vector<Found> found;
    double far = query.far;
    // Equal distances are told apart by the entity, so the answer does not depend on the shape of the tree.
    const auto before = [&](const Found& a, const Found& b) { return std::pair{a.hit.distance, items_[a.item].entity.slot} < std::pair{b.hit.distance, items_[b.item].entity.slot}; };
    const auto hidden = [&](world::EntityHandle e) {
        for (std::optional<world::EntityHandle> at = e; at && !query.except.empty(); at = world.parent(*at))
            if (std::ranges::find(query.except, *at) != query.except.end()) return true;
        return false;
    };
    tree_.along(query.origin, direction, far, [&](std::uint32_t i) {
        const auto& item = items_[i];
        if (!(item.layers & query.layers) || (query.pickable && !item.pickable) || hidden(item.entity)) return;
        const auto& mesh = *resources.mesh(item.mesh);
        const auto inverse = item.world.inverse();
        if (mesh.topology != Topology::Triangles || !inverse) return;
        // The direction keeps the length the transform gives it, so distances stay those of the world.
        const auto o = inverse->point(query.origin), d = inverse->direction(direction);
        const auto triangles = std::uint32_t(mesh.indices.size() / 3);
        if (!item.shape->tree) {
            if (item.pose) item.shape->bent = bent(mesh, *item.pose);
            std::vector<Bounds> boxes(triangles);
            for (std::uint32_t t = 0; t < triangles; ++t) {
                const auto c = corners(mesh, item.shape->bent, t);
                boxes[t] = {least(least(c[0], c[1]), c[2]), most(most(c[0], c[1]), c[2])};
            }
            item.shape->tree = std::make_unique<BoxTree>(std::move(boxes), 4);
        }
        std::optional<TriangleHit> best;
        double limit = far;
        item.shape->tree->along(o, d, limit, [&](std::uint32_t t) {
            const auto hit = meets(corners(mesh, item.shape->bent, t), t, o, d, limit, query.backFaces);
            if (!hit || (best && std::pair{hit->distance, t} >= std::pair{best->distance, best->triangle})) return;
            best = hit;
            limit = hit->distance;
        });
        if (!best) return;
        const Found next{i, *best};
        if (all) {
            found.push_back(next);
        } else if (found.empty() || before(next, found.front())) {
            found.assign(1, next);
            far = best->distance;
        }
    });
    std::ranges::sort(found, before);
    std::vector<Hit> hits;
    for (const auto& [i, hit] : found) {
        const auto& item = items_[i];
        const auto& mesh = *resources.mesh(item.mesh);
        const auto c = corners(mesh, item.shape->bent, hit.triangle);
        Hit out{item.entity, item.mesh, float(hit.distance), {}, {}, {}, {}, hit.triangle, 0};
        for (int k = 0; k < 3; ++k) out.weights[k] = float(hit.weights[k]);
        out.point = query.origin + direction * out.distance;
        const auto a = item.world.point(c[0]);  // A mirror turns the triangle around, but not which side is drawn.
        auto n = cross(minus(wide(item.world.point(c[1])), wide(a)), minus(wide(item.world.point(c[2])), wide(a)));
        const double size = std::sqrt(dot(n, n)) * (item.world.determinant() < 0 ? -1 : 1);
        out.normal = {float(n[0] / size), float(n[1] / size), float(n[2] / size)};
        if (mesh.layout.empty() && !mesh.uvs.empty())
            for (int k = 0; k < 3; ++k) {
                const auto uv = mesh.uvs[mesh.indices[std::size_t(hit.triangle) * 3 + k]];
                out.uv.x += uv.x * out.weights[k];
                out.uv.y += uv.y * out.weights[k];
            }
        for (const auto& s : mesh.submeshes)
            if (hit.triangle * 3 >= s.first && hit.triangle * 3 < s.first + s.count) out.slot = s.slot;
        hits.push_back(out);
    }
    return hits;
}

}  // namespace haniya::render
