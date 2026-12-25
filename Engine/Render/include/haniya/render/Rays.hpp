#pragma once
// Rays against the triangles that stand in a world: the same answer on every computer, without a graphics card.
#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/world/World.hpp>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace haniya::render {

// Boxes in a tree, found by a ray without looking at each of them.
class BoxTree {
public:
    BoxTree() = default;
    explicit BoxTree(std::vector<Bounds> boxes, std::uint32_t leaf);
    // Another box for one of them. The tree stays right, and as good as before while things move little.
    void set(std::uint32_t box, const Bounds& bounds);
    // Calls visit(box) for boxes the ray meets before `far`, which visit may bring closer. The direction may have any length.
    template<class Visit> void along(Vec3 origin, Vec3 direction, double& far, Visit&& visit) const;
    bool empty() const noexcept { return nodes_.empty(); }

private:
    struct Node {
        Bounds bounds;
        std::uint32_t first = 0, count = 0;  // Boxes of a leaf in order_; otherwise count is 0 and the children are first and first + 1.
        std::uint32_t parent = 0;
    };
    void fit(Node& leaf) const;
    std::vector<Bounds> boxes_;
    std::vector<std::uint32_t> order_, home_;  // home_: the leaf of each box.
    std::vector<Node> nodes_;
};

struct TriangleHit {
    double distance{};               // In lengths of the direction.
    std::array<double, 3> weights{};  // Of the triangle's corners.
    std::uint32_t triangle{};         // In the order of the indices.
};
// The triangle if the ray meets it at a distance from 0 to `far`. Without backFaces only from its front.
std::optional<TriangleHit> meets(const MeshData& mesh, std::uint32_t triangle, Vec3 origin, Vec3 direction, double far, bool backFaces);

// Meshes and entities of one world. It keeps what it learned, so many rays cost little more than one.
class RayScene {
public:
    struct Query {
        Vec3 origin, direction;  // Of any length but 0.
        float far = std::numeric_limits<float>::infinity();
        std::uint32_t layers = ~0u;
        bool backFaces = false, pickable = false;  // pickable: only what players can pick.
        std::span<const world::EntityHandle> except;  // With everything below them.
    };
    struct Hit {
        world::EntityHandle entity;
        MeshHandle mesh;
        float distance{};
        Vec3 point, normal;  // The triangle's own normal, whichever side was hit.
        Vec2 uv;
        std::array<float, 3> weights{};
        std::uint32_t triangle{}, slot{};  // slot: of the material.
    };
    // Anything may have changed since the last ray.
    void look() noexcept { looked_ = false, moved_.clear(); }
    // Only this one moved, with everything below it. Games may move things for hours and never cast a ray, so there are never
    // more notes than things to look at.
    void moved(world::EntityHandle entity) {
        if (!looked_) return;
        if (moved_.size() > items_.size()) return look();
        moved_.push_back(entity);
    }
    std::size_t noted() const noexcept { return moved_.size(); }
    // The nearest hit of each entity, nearest first; only the first of them unless `all`. What is on the canvas has no place in space.
    std::vector<Hit> cast(world::World& world, const Resources& resources, const Query& query, bool all);

private:
    struct Shape {
        std::weak_ptr<const MeshData> data;
        std::vector<Vec3> bent;         // Vertices in a pose; of one item alone then.
        std::unique_ptr<BoxTree> tree;  // From the first ray that comes near.
    };
    struct Item {
        world::EntityHandle entity;
        MeshHandle mesh;
        std::uint64_t version{};
        std::uint32_t layers{};
        bool pickable{};
        base::Affine world;
        std::shared_ptr<Shape> shape;
        std::shared_ptr<const PoseData> pose;
    };
    std::shared_ptr<Shape> shapeOf(const std::shared_ptr<const MeshData>&);
    bool stand(world::World&, const Resources&, Item&);  // Where it is and in which pose; whether that is new.
    static Bounds box(const Resources&, const Item&);

    void update(world::World&, const Resources&);
    void place(world::World&, const Resources&, std::uint32_t item);
    std::vector<Item> items_;
    std::vector<std::uint32_t> itemOf_;  // By the slot of the entity.
    BoxTree tree_;
    std::map<const MeshData*, std::shared_ptr<Shape>> shapes_;
    std::vector<world::EntityHandle> moved_;
    std::uint64_t store_{};
    bool looked_ = false;
};

namespace detail {
// Where the ray enters the box, or a negative number.
double enters(const Bounds& box, const double (&origin)[3], const double (&inverse)[3], double far) noexcept;
}

template<class Visit> void BoxTree::along(Vec3 origin, Vec3 direction, double& far, Visit&& visit) const {
    if (nodes_.empty()) return;
    const double o[3]{origin.x, origin.y, origin.z}, inverse[3]{1.0 / direction.x, 1.0 / direction.y, 1.0 / direction.z};
    struct Next { std::uint32_t node; double at; };
    std::vector<Next> open;
    if (const double at = detail::enters(nodes_[0].bounds, o, inverse, far); at >= 0) open.push_back({0, at});
    while (!open.empty()) {
        const auto next = open.back();
        open.pop_back();
        if (next.at > far) continue;
        const auto& node = nodes_[next.node];
        if (node.count) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i)
                if (detail::enters(boxes_[order_[i]], o, inverse, far) >= 0) visit(order_[i]);
            continue;
        }
        Next a{node.first, detail::enters(nodes_[node.first].bounds, o, inverse, far)}, b{node.first + 1, detail::enters(nodes_[node.first + 1].bounds, o, inverse, far)};
        if (a.at < b.at) std::swap(a, b);  // The closer one comes last and so is looked at first.
        if (a.at >= 0) open.push_back(a);
        if (b.at >= 0) open.push_back(b);
    }
}

}  // namespace haniya::render
