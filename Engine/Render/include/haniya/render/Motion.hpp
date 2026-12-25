#pragma once
// Where drawn entities were at the last two steps, for pictures between them. A display that runs
// faster than the simulation shows the world slightly in the past and moves everything evenly.
// Presentation only: nothing here is read by the simulation, its replays or its digests.
#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <span>
#include <vector>

namespace haniya::render {

class Motion {
public:
    // After every step. Entities in `jumped`, and everything below them, appear in their new place at once.
    void record(world::World& world, std::span<const EntityHandle> jumped = {});

    // The world transform at `alpha` of the way from the previous step to this one, 0..1.
    // Null for an entity that did not move, or was not there before.
    const world::Affine* at(EntityHandle entity, float alpha);
    void lens(EntityHandle camera, float alpha, Lens& lens) const;
    // The pose at `alpha` between the last two steps, `now` if it did not change evenly. Asked again for the same it is the same one.
    std::shared_ptr<const PoseData> pose(EntityHandle entity, const std::shared_ptr<const PoseData>& now, float alpha);

    // Whether an entity jumped since the last clearJumps, and whether one of them is a camera.
    bool jumped(EntityHandle entity) const;
    bool cameraJumped() const noexcept { return cameraJumped_; }
    bool anyJumped() const noexcept { return !jumps_.empty(); }
    void clearJumps();

private:
    struct Place {
        std::uint32_t generation = 0;
        std::uint64_t step = 0;  // of the last record that saw it
        std::uint64_t moved = 0; // of the last record in which it moved evenly
        world::Affine now, past;
        bool jumped = false;
    };
    struct Camera {
        EntityHandle entity;
        std::uint64_t step = 0;
        Lens now, past;
    };
    struct Bent {
        std::uint32_t generation = 0;
        std::uint64_t step = 0, changed = 0;  // As `step` and `moved` above.
        std::shared_ptr<const PoseData> now, past, between;
        float alpha = -1;  // Of `between`.
    };
    Place* find(EntityHandle entity);
    void visit(world::World& world, EntityHandle entity, bool anyJump);
    std::uint64_t& jumpOf(std::uint32_t slot);
    bool jumpsNow(const world::World& world, EntityHandle entity);

    std::vector<Place> places_;  // by entity slot
    std::vector<Bent> bent_;     // likewise
    std::vector<Camera> cameras_;
    std::vector<std::uint32_t> jumps_;
    std::vector<std::uint64_t> jumpOf_;  // by entity slot: twice the step it was last asked for, and one more if it jumps then
    std::vector<std::uint32_t> asked_;
    std::uint64_t step_ = 0;
    bool cameraJumped_ = false;
    world::Affine blended_;
};

// Rotates, scales and moves evenly from `a` to `b`; what is sheared or mirrored on the way blends its axes.
world::Affine blend(const world::Affine& a, const world::Affine& b, float alpha);

}  // namespace haniya::render
