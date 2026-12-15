#pragma once
#include <haniya/world/Simulation.hpp>
#include <memory>

namespace haniya::systems {
using namespace haniya::world;

struct Clip {
    unsigned first = 0, count = 1, ticks = 1;
    bool operator==(const Clip&) const = default;
};

struct SpriteSheet {
    unsigned columns = 1, rows = 1;
    Clip idle;
    std::optional<Clip> move;
    bool faceMotion = false;
};

// Clip definitions plus the transient pose. Pose fields are written only by core.sprite.
struct Sprite {
    std::shared_ptr<const SpriteSheet> sheet;
    unsigned frame = 0;
    bool moving = false;
    bool flipped = false;
    std::uint64_t age = 0;
    Vec3 previous{};
    bool primed = false;
};

// follow is a handle, never a name. offset and target are relative to the followed origin, or
// world positions without a follow target. look is the resolved world target for rendering.
struct Camera {
    EntityHandle follow{};
    Vec3 offset{9, 10, 13};
    Vec3 target{};
    Vec3 look{};
    float fov = 42;
    float span = 14;
    bool orthographic = false;
};

struct CameraTargetLost {
    EntityHandle camera;
    EntityHandle target;
};

Status validate(const SpriteSheet& sheet);
Status validate(const Camera& camera);

// Registers core.Sprite, core.Camera and the stream core.CameraTargetLost, then adds
// core.sprite.prime (begin), core.sprite and core.camera (postgame).
Status installPresentation(Simulation& simulation);
}
