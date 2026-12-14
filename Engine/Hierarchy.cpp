#include "Hierarchy.hpp"
#include "Rotation.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace haniya {
namespace {
struct Node {
    Vec3 position{};
    Vec3 velocity{};
    Rotation orientation{};
    bool moves = false;
    enum { New, Visiting, Done } state = New;
};

std::vector<Node> resolve(const Scene& scene, std::vector<Follow>* followers) {
    const auto& entities = scene.entities;
    const Entity* player = nullptr;
    bool hasParents = false;
    bool hasTriggers = false;
    for (const auto& e : entities) {
        if (e.flat() && (e.rotation[0] != 0 || e.rotation[1] != 0))
            throw std::invalid_argument(e.id + ": 2D objects only rotate around Z");
        if (e.id == "player") player = &e;
        hasParents |= !e.parent.empty();
        hasTriggers |= e.trigger != Trigger::None;
    }
    if (hasTriggers) {
        for (const auto& e : entities) {
            if (e.trigger == Trigger::None) continue;
            if (!player || player == &e || player->flat() != e.flat())
                throw std::invalid_argument(e.id + ": trigger needs a separate player in the same dimension");
            if (e.body != Body::None || e.velocity != Vec3{})
                throw std::invalid_argument(e.id + ": trigger must be stationary and non-blocking");
        }
    }
    if (!hasParents) return {};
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
            node.velocity = e.velocity;
            node.orientation = rotation(e.rotation);
            node.moves = e.id == "player" || e.velocity != Vec3{} ||
                         (!scene.script.empty() && e.body == Body::Kinematic);
            if (!e.parent.empty()) {
                const auto p = ids.at(e.parent);
                if (e.flat() != entities[p].flat())
                    throw std::invalid_argument(e.id + ": parent dimension mismatch");
                const auto& basis = nodes[p].orientation;
                node.position = basis.apply(e.position);
                node.velocity = basis.apply(e.velocity);
                node.orientation = basis * node.orientation;
                if (nodes[p].moves) {
                    if (e.body != Body::None || e.id == "player" || e.trigger != Trigger::None)
                        throw std::invalid_argument(e.id + ": body, player or trigger cannot inherit motion");
                    node.moves = true;
                    if (followers) followers->push_back({child, p, node.position});
                }
                for (int a = 0; a < 3; ++a) {
                    node.position[a] += nodes[p].position[a];
                    if (!std::isfinite(node.position[a]) || !std::isfinite(node.velocity[a]))
                        throw std::invalid_argument(e.id + ": world transform overflow");
                }
            }
            node.state = Node::Done;
        }
    }
    return nodes;
}

void validateCamera(const CameraRig& rig) {
    if (!(rig.fov >= 1 && rig.fov <= 175 && rig.span >= .001f && rig.span <= 1000000))
        throw std::invalid_argument("invalid camera fov or span");
    double distance2 = 0;
    for (int i = 0; i < 3; ++i) {
        const double d = double(rig.position[i]) - rig.target[i];
        distance2 += d*d;
    }
    if (!(distance2 >= 1e-8 && distance2 <= 1e30))
        throw std::invalid_argument("camera position and target must define a finite, nonzero view");
}

std::optional<CameraBinding> bindCamera(const Scene& scene, const std::vector<Node>& nodes) {
    const auto& rig = scene.camera;
    validateCamera(rig);
    if (rig.follow.empty()) return std::nullopt;
    for (std::size_t i = 0; i < scene.entities.size(); ++i) {
        const auto& e = scene.entities[i];
        if (e.id != rig.follow) continue;
        if (e.flat()) throw std::invalid_argument("camera.follow must reference a 3D entity");
        const auto& anchor = nodes.empty() ? e.position : nodes[i].position;
        auto resolved = rig;
        for (int a = 0; a < 3; ++a) {
            resolved.position[a] += anchor[a];
            resolved.target[a] += anchor[a];
        }
        validateCamera(resolved);
        return CameraBinding{i,rig.position,rig.target};
    }
    throw std::invalid_argument("unknown camera.follow entity: " + rig.follow);
}
}

void validateHierarchy(const Scene& scene) { bindCamera(scene, resolve(scene, nullptr)); }

void CameraBinding::update(Scene& world) const {
    const auto& point = world.entities[anchor].position;
    for (int a = 0; a < 3; ++a) {
        world.camera.position[a] = point[a] + position[a];
        world.camera.target[a] = point[a] + target[a];
    }
}

Scene worldSpace(Scene scene, std::vector<Follow>* followers, std::optional<CameraBinding>* camera) {
    std::vector<Follow> ordered;
    const auto nodes = resolve(scene, followers ? &ordered : nullptr);
    const auto binding = bindCamera(scene, nodes);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        scene.entities[i].position = nodes[i].position;
        scene.entities[i].velocity = nodes[i].velocity;
        if (!scene.entities[i].parent.empty())
            scene.entities[i].rotation = nodes[i].orientation.degrees();
        scene.entities[i].parent.clear();
    }
    if (followers) *followers = std::move(ordered);
    if (binding) {
        binding->update(scene);
        scene.camera.follow.clear();
    }
    if (camera) *camera = binding;
    return scene;
}
}
