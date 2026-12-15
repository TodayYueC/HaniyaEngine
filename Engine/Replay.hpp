#pragma once
#include "Simulation.hpp"

namespace haniya {
// One input per executed tick, not per window frame. Serialized as equal-input runs.
class InputTape {
public:
    static constexpr std::size_t limit = 36000;
    static InputTape parse(const Scene& initial, const nlohmann::json& document);
    static InputTape load(const Scene& initial, const std::filesystem::path& file);
    nlohmann::json encode(const Scene& initial) const;
    void save(const Scene& initial, const std::filesystem::path& file) const;
    std::size_t size() const noexcept { return inputs_.size(); }
    std::span<const Input> inputs() const noexcept { return inputs_; }
    void record(Simulation& game, double elapsed, Input input, std::size_t stop = limit);
    void play(Simulation& game, std::size_t steps = limit) const;
    void advance(Simulation& game, double elapsed);
    void rewind() { clock_ = {}; }
    void reset() { inputs_.clear(); rewind(); }

private:
    std::vector<Input> inputs_;
    FixedClock clock_;
};
}
