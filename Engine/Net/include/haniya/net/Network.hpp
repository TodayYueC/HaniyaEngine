#pragma once
// What scripts ask of other computers through ctx.net, carried out by a thread of its own that begins with the first request.
#include <haniya/script/Outside.hpp>
#include <chrono>
#include <memory>
#include <vector>

namespace haniya::net {
class Network {
public:
    Network();
    ~Network();  // Says goodbye to everyone who is connected.
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;

    void ask(script::NetRequest request);
    void cancel(std::uint64_t id);
    std::vector<script::Arrival> take();  // Since the last call, in the order they came.
    void finish();       // Waits until every fetch has ended.
    bool linked() const; // Whether something is open that messages can come from at any time.

private:
    struct State;
    std::unique_ptr<State> state_;
};
}  // namespace haniya::net
