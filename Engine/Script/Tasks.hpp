#pragma once
// Functions of defineTask on other threads. Each thread has a script heap of its own with the modules a task needs; what goes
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
    };
    std::vector<std::uint64_t> finished(bool wait);  // Since the last call.
    std::optional<Outcome> result(std::uint64_t id);  // Waits for it. Nothing for a task it does not know or that was cancelled.

private:
    struct State;
    std::unique_ptr<State> state_;
};
}  // namespace haniya::script
