#pragma once
// v1 example module: the default player, trigger zones, win and loss, the fixed HUD and trigger
// sounds, written as ordinary game systems on the new world. The engine core knows none of them.
#include "Engine/Scene.hpp"
#include <haniya/systems/Audio.hpp>
#include <haniya/systems/Physics.hpp>
#include <haniya/systems/Presentation.hpp>
#include <memory>

namespace haniya::v1 {
enum class State { Playing, Won, Lost };

struct Event {
    std::uint64_t tick;  // 1-based, the tick count after the step, as in v1.
    std::size_t entity;  // Index in the v1 scene.
    Trigger trigger;
};

// Text and colors of the fixed v1 HUD. Rendering stays in the host.
struct Hud {
    bool active{};
    State state{};
    std::string label, collected, time, hint;
};

class Game {
public:
    // Throws std::invalid_argument for scenes the v1 simulation rejects.
    explicit Game(const Scene& initial);
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // One fixed tick. Axes must be finite and within [-1, 1].
    void step(float right, float forward);
    std::uint64_t ticks() const noexcept;
    bool active() const noexcept;
    State state() const noexcept;
    std::size_t collected() const noexcept;
    std::size_t required() const noexcept;
    const std::vector<Event>& events() const noexcept;
    Hud hud() const;
    // Trigger sounds of the last tick after deduplication. cue is collect, finish or hazard.
    const std::vector<systems::AudioCue>& sounds() const noexcept;
    // The v1 scene with current positions, colors, poses and camera.
    const Scene& scene();
    // Same fields as `haniya_v1 simulate`: scene, ticks, game, contacts, poses and metrics.
    nlohmann::json snapshot();
    world::World& world() noexcept;
    world::Simulation& simulation() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
