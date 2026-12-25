#pragma once
// Assets with onDemand: made or read on other threads while the game runs, and taken into it between two steps.
#include "Tasks.hpp"
#include <haniya/content/Evaluate.hpp>

namespace haniya::script {
class Demand {
public:
    explicit Demand(Host::Impl& impl);
    ~Demand();  // Stops what runs.
    Demand(const Demand&) = delete;
    Demand& operator=(const Demand&) = delete;

    // Of the active modules, which stay as they are for as long as this lives.
    void load(std::uint64_t id, const std::string& asset);
    void cancel(std::uint64_t id);
    bool knows(std::uint64_t id) const;
    std::vector<std::string> loading() const;  // The assets asked for and not there yet.

    struct Made {
        content::Product product;
        ReadyAsset ready;
    };
    struct Outcome {
        std::string asset;
        Status failed;
        std::vector<std::pair<std::string, std::shared_ptr<const Made>>> parts;  // By key, needs first, without those that had no name.
        std::optional<content::Node> generated;                                   // Of a generator: the node it returned, with named inputs only.
        std::string log;
    };
    std::vector<std::uint64_t> finished(bool wait);   // Since the last call.
    std::optional<Outcome> result(std::uint64_t id);  // Waits for it. Nothing for one that is not known or was cancelled.

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Takes the outcome into the game. What cannot be taken in leaves the game as it was.
Status adopt(Instance& inst, Demand::Outcome& outcome);
// Lets go of assets that nothing asks for any more, and of what they alone were made of.
void letGo(Instance& inst, const std::vector<std::string>& assets);
}  // namespace haniya::script
