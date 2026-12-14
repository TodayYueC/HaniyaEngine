#pragma once
#include "Collision.hpp"
#include <span>

namespace haniya {
enum class Outcome { Playing, Won, Lost };
struct GameEvent {
    std::uint64_t tick;
    std::size_t entity;
    Trigger trigger;
};

class Objectives {
public:
    explicit Objectives(const Scene& world);
    bool active() const noexcept { return !zones_.empty(); }
    Outcome outcome() const noexcept { return outcome_; }
    std::size_t collected() const noexcept { return collected_; }
    std::size_t required() const noexcept { return required_; }
    std::span<const GameEvent> events() const noexcept { return events_; }
    void update(Scene& world, std::size_t player, Vec3 start, std::span<const Contact> contacts,
                std::uint64_t tick);

private:
    struct Zone { std::size_t entity; bool taken = false; };
    struct Hit { double time; std::size_t zone; };
    std::vector<Zone> zones_;
    std::vector<Hit> hits_;
    std::vector<GameEvent> events_;
    Outcome outcome_ = Outcome::Playing;
    std::size_t collected_ = 0, required_ = 0;
};
}
