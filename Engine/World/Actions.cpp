#include <haniya/world/Actions.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::world {
std::optional<base::Error> Actions::queue(Tick tick, std::string action, float value) {
    if (action.empty()) return base::Error{base::ErrorCode::InvalidValue, "action", "action name is empty"};
    if (!std::isfinite(value))
        return base::Error{base::ErrorCode::InvalidValue, "action." + action, "action value must be finite"};
    if (sampled_ && tick.value <= sampled_->value)
        return base::Error{base::ErrorCode::OutOfRange, "action." + action,
                           "input for tick " + std::to_string(tick.value) + " arrived after tick " +
                               std::to_string(sampled_->value) + " was sampled"};
    // Stable insertion keeps arrival order inside one tick.
    auto at = std::upper_bound(queued_.begin(), queued_.end(), tick.value,
                               [](std::uint64_t t, const ActionInput& input) { return t < input.tick.value; });
    queued_.insert(at, ActionInput{tick, std::move(action), value});
    return {};
}

void Actions::sample(Tick tick) {
    sampled_ = tick;
    for (auto& [name, state] : states_) state.before = state.value;
    std::size_t used = 0;
    for (; used < queued_.size() && queued_[used].tick.value <= tick.value; ++used) {
        auto& input = queued_[used];
        auto& state = states_[input.action];
        if (state.changed != tick) state.before = state.value;
        state.value = input.value;
        state.changed = tick;
        input.tick = tick;  // Record the tick that actually consumed it.
        applied_.push_back(std::move(input));
    }
    queued_.erase(queued_.begin(), queued_.begin() + std::ptrdiff_t(used));
}

const Actions::State* Actions::find(std::string_view action) const noexcept {
    const auto it = states_.find(action);
    return it == states_.end() ? nullptr : &it->second;
}

float Actions::value(std::string_view action) const noexcept {
    const auto* state = find(action);
    return state ? state->value : 0.f;
}

bool Actions::pressed(std::string_view action) const noexcept {
    const auto* state = find(action);
    return state && state->changed == sampled_ && state->before == 0 && state->value != 0;
}

bool Actions::released(std::string_view action) const noexcept {
    const auto* state = find(action);
    return state && state->changed == sampled_ && state->before != 0 && state->value == 0;
}
}
