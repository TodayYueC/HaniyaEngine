#pragma once

#include "Scene.hpp"
#include "Rotation.hpp"
#include <cstddef>

namespace haniya {
struct Contact {
    std::size_t mover;
    std::size_t obstacle;
    Vec3 normal;
    Vec3 position;
};

// Immutable bounds; indices refer to the snapshot used at construction.
class CollisionWorld {
public:
    explicit CollisionWorld(const Scene& scene);
    std::vector<std::size_t> overlaps(const Entity& entity) const;
    void move(Entity& entity, std::size_t index, Vec3 delta, std::vector<Contact>& contacts) const;

private:
    using Point = std::array<double, 3>;
    struct Bounds { Point lo, hi; };
    struct Node {
        Bounds bounds;
        std::size_t first, last;
        std::size_t left = 0, right = 0;
    };
    struct Box {
        Rotation basis;
        Vec3 half;
        bool oriented;
        explicit Box(const Entity& entity);
        Bounds bounds(Vec3 center) const;
    };
    struct Leaf { Bounds bounds; std::size_t index; Box box; Vec3 center; };
    struct Sweep { double enter, exit; Vec3 normal; };
    static Sweep intersect(const Box& box, Vec3 start, Vec3 delta, const Leaf& obstacle, int dims);
    struct Tree {
        std::vector<Leaf> leaves;
        std::vector<Node> nodes;
        std::size_t build(std::size_t first, std::size_t last, int dimensions);
        template<class Visitor>
        void query(std::size_t node, const Bounds& area, int dimensions, Visitor& visitor) const;
    };
    Tree flat_, spatial_;
};
}
