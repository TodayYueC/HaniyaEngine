#pragma once
#include <haniya/base/Id.hpp>
#include <haniya/base/Result.hpp>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::world {
using base::Tick;

// One action change, stamped with the tick that samples it. The applied log is the replay input.
struct ActionInput {
    Tick tick;
    std::string action;
    float value{};
    bool operator==(const ActionInput&) const = default;
};

// Named game actions sampled once per fixed step. Device mapping lives in the platform layer.
class Actions {
public:
    // Inputs for an already sampled tick fail with range.invalid. Same-tick inputs keep arrival order.
    [[nodiscard]] std::optional<base::Error> queue(Tick tick, std::string action, float value);
    // Applies every queued input stamped with this tick. Called by Simulation at the start of a step.
    void sample(Tick tick);

    float value(std::string_view action) const noexcept;
    bool down(std::string_view action) const noexcept { return value(action) != 0; }
    // Changed from zero to nonzero (pressed) or back (released) during the current tick.
    bool pressed(std::string_view action) const noexcept;
    bool released(std::string_view action) const noexcept;
    std::span<const ActionInput> applied() const noexcept { return applied_; }
    std::optional<Tick> sampled() const noexcept { return sampled_; }

private:
    struct State {
        float value{};
        float before{};
        std::optional<Tick> changed;
    };
    const State* find(std::string_view action) const noexcept;
    std::map<std::string, State, std::less<>> states_;
    std::vector<ActionInput> queued_;
    std::vector<ActionInput> applied_;
    std::optional<Tick> sampled_;
};
}
