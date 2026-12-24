#pragma once
// Functions of defineTask on other threads, and those that make content with onDemand. Each thread has a script heap of its own with the modules a task needs; what goes
// in and out are parcels.
#include "Internal.hpp"

namespace haniya::script {
class Tasks {
public:
    // Of the modules that `impl` runs now, which stay as they are for as long as this lives.
    explicit Tasks(const Host::Impl& impl);
    ~Tasks();  // Stops what runs.
    Tasks(const Tasks&) = delete;
    Tasks& operator=(const Tasks&) = delete;

    void run(std::uint64_t id, std::string module, std::string name, Parcel input);
    void cancel(std::uint64_t id);

    struct Outcome {
        bool ok = false;
        Parcel value;
        std::string message, log;
        std::vector<content::Node> nodes{};  // Of generate(): what the asset is made of, needs first and itself last.
    };
    std::vector<std::uint64_t> finished(bool wait);  // Since the last call.
    std::optional<Outcome> result(std::uint64_t id);  // Waits for it. Nothing for a task it does not know or that was cancelled.
    // Calls the generators that the asset waits for, defined by `module`, and waits. Any thread; nothing when it was cancelled.
    std::optional<Outcome> generate(std::uint64_t id, std::string module, std::string asset);

private:
    void start(std::uint64_t id, std::string module, std::string name, Parcel input, bool generates);
    struct State;
    std::unique_ptr<State> state_;
};
}  // namespace haniya::script
