#include "Hierarchy.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace haniya {
namespace {
struct Node {
    Vec3 position{};
    bool moves = false;
    enum { New, Visiting, Done } state = New;
};

std::vector<Node> resolve(const Scene& scene, std::vector<Follow>* followers) {
    const auto& entities = scene.entities;
    if (std::none_of(entities.begin(), entities.end(), [](const Entity& e) { return !e.parent.empty(); }))
        return {};
    std::unordered_map<std::string_view, std::size_t> ids;
    ids.reserve(entities.size());
    for (std::size_t i = 0; i < entities.size(); ++i)
        if (!ids.emplace(entities[i].id, i).second)
            throw std::invalid_argument("duplicate id: " + entities[i].id);

    std::vector<Node> nodes(entities.size());
    std::vector<std::size_t> chain;
    // Iterative parent-first walk keeps even deeply nested authored scenes off the call stack.
    for (std::size_t i = 0; i < entities.size(); ++i) {
        auto index = i;
        while (nodes[index].state != Node::Done) {
            const auto& e = entities[index];
            if (nodes[index].state == Node::Visiting)
                throw std::invalid_argument("parent cycle at " + e.id);
            nodes[index].state = Node::Visiting;
            chain.push_back(index);
            if (e.parent.empty()) break;
            auto it = ids.find(e.parent);
            if (it == ids.end()) throw std::invalid_argument(e.id + ": missing parent " + e.parent);
            index = it->second;
        }
        while (!chain.empty()) {
            const auto child = chain.back();
            chain.pop_back();
            const auto& e = entities[child];
            auto& node = nodes[child];
            node.position = e.position;
            node.moves = e.id == "player" || e.velocity != Vec3{};
            if (!e.parent.empty()) {
                const auto p = ids.at(e.parent);
                if (e.flat() != entities[p].flat())
                    throw std::invalid_argument(e.id + ": parent dimension mismatch");
                if (nodes[p].moves) {
                    if (e.body != Body::None || e.id == "player")
                        throw std::invalid_argument(e.id + ": body or player cannot inherit motion");
                    node.moves = true;
                    if (followers) followers->push_back({child, p, e.position});
                }
                for (int a = 0; a < 3; ++a) {
                    node.position[a] += nodes[p].position[a];
                    if (!std::isfinite(node.position[a]))
                        throw std::invalid_argument(e.id + ": world position overflow");
                }
            }
            node.state = Node::Done;
        }
    }
    return nodes;
}
}

void validateHierarchy(const Scene& scene) { resolve(scene, nullptr); }

Scene worldSpace(Scene scene, std::vector<Follow>* followers) {
    std::vector<Follow> ordered;
    const auto nodes = resolve(scene, followers ? &ordered : nullptr);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        scene.entities[i].position = nodes[i].position;
        scene.entities[i].parent.clear();
    }
    if (followers) *followers = std::move(ordered);
    return scene;
}
}
