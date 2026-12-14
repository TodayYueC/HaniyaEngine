#pragma once
#include "Simulation.hpp"
#include <cmath>
#include <stdexcept>

namespace haniya {
inline void replay(Simulation& sim, const nlohmann::json& sequence) {
    if (!sequence.is_array()) throw std::invalid_argument("expected replay array");
    struct Action { int ticks; Input input; };
    std::vector<Action> actions;
    auto total = sim.ticks();
    for (const auto& action : sequence) {
        if (!action.is_object() || action.size() != 3 || !action.at("ticks").is_number_integer()
            || !action.at("right").is_number() || !action.at("forward").is_number())
            throw std::invalid_argument("expected ticks, right, forward");
        const double x = action.at("right").get<double>(), y = action.at("forward").get<double>();
        if (total >= 36000 || action.at("ticks") < 1 || action.at("ticks") > 36000 - total
            || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1 || std::abs(y) > 1)
            throw std::invalid_argument("invalid replay duration or axis");
        const int ticks = action.at("ticks").get<int>();
        actions.push_back({ticks, {static_cast<float>(x), static_cast<float>(y)}});
        total += ticks;
    }
    // Reject malformed sequences before modifying simulation state.
    for (const auto& action : actions)
        for (int i = 0; i < action.ticks; ++i) sim.step(action.input);
}
}
