#pragma once
// The order and numbers that things had when they were saved, so that a restored world goes on exactly as the saved one.
#include "Physics.hpp"

namespace physics {
struct Plan {
    std::uint64_t tick = 0;  // Of the step that asked for it: the world is as it was saved from the next one on.
    Vec3 gravity;
    std::vector<std::uint8_t> sequences;
    std::vector<std::uint32_t> freeIds;
    std::uint32_t nextCharacter = 1;
    std::vector<Push> pushes;
    struct Kept {
        JPH::BodyID id;
        std::uint32_t order;
        Vec3 position;
        Quat rotation;
        std::vector<Entity> colliders;
    };
    std::unordered_map<Entity, Kept> things;
    std::unordered_map<Entity, Hinged> joints;
    std::unordered_map<Entity, std::uint32_t> characters;  // Their ids,
    std::unordered_map<Entity, std::pair<float, float>> sizes;  // and height and radius, when one is still crouching.
    std::unordered_map<Entity, std::vector<Driven::Rest>> wheels;
    std::unordered_map<Entity, Sheet> sheets;
    struct Fit {
        Pose pose;
        std::vector<JPH::Mat44> matrices;
    };
    std::unordered_map<Entity, Fit> fits;  // What the shapes of colliders were made of, to the last bit.
    std::vector<Entity> jointOrder, characterOrder;
    std::vector<Contacts::Touch> touching;
    std::vector<Entity> carried, awake;
    std::string state, known;
    std::vector<Entity> entities;
    bool whole = true;  // Every entity is there again.

    JPH::BodyID idOf(Entity e) const {
        const auto found = things.find(e);
        return found == things.end() ? JPH::BodyID() : found->second.id;
    }
    // Known ones first, as they were.
    template<class Known> static void sorted(std::vector<Entity>& list, Known&& rank) {
        std::stable_sort(list.begin(), list.end(), [&](Entity a, Entity b) { return rank(a) < rank(b); });
    }
    void order(std::vector<Entity>& todo) const {
        sorted(todo, [&](Entity e) { const auto found = things.find(e); return found == things.end() ? ~0u : found->second.order; });
    }
    void arrange(Thing& t) const {
        const auto found = things.find(t.entity);
        if (found == things.end()) return;
        const auto& was = found->second.colliders;
        sorted(t.colliders, [&](Entity e) { return std::find(was.begin(), was.end(), e) - was.begin(); });
    }
};
}
