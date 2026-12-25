#pragma once
// A bad connection for trying games out: passes UDP packets on late, out of order, or not at all.
#include <haniya/base/Result.hpp>
#include <atomic>
#include <cstdint>
#include <functional>

namespace haniya::net {
struct BadLine {
    std::uint16_t port = 0;    // Where players join; 0 lets the system choose. Only this computer can.
    std::uint16_t target = 0;  // The port of the host on this computer.
    double delay = 0.05;       // Seconds, for one way.
    double jitter = 0.01;      // Up to this much earlier or later, so that packets overtake each other.
    double loss = 0.02;        // The share of packets that vanish, each way.
    double seconds = 0;        // Ends after these; 0 never.
};
struct Relayed { std::uint64_t passed{}, lost{}; };
// `ready` gets the port. Returns after `seconds` or when `stop` becomes true.
base::Result<Relayed> relay(const BadLine&, const std::function<void(std::uint16_t)>& ready, const std::atomic<bool>& stop);
}
