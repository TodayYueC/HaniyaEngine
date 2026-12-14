#include "Engine/Simulation.hpp"
#include <cmath>
#include <stdexcept>

using namespace haniya;
void check(bool ok) {
    if (!ok) throw std::runtime_error("simulation invariant failed");
}

int main() {
    Scene original{0, {{"player","box",{}, {1,1,1}, {}, "#FFFFFF"},
                       {"moving","rect",{}, {1,1,1}, {0,60,0}, "#FFFFFF"}}};
    Simulation live(original), replay(original);
    for (int i = 0; i < 120; ++i) live.advance(tickSeconds / 2, {1,1});
    for (int i = 0; i < 60; ++i) replay.step({1,1});
    check(live.ticks() == 60 && serialize(live.world()) == serialize(replay.world()));
    const auto& p = live.world().entities[0].position;
    check(std::abs(std::hypot(p[0], p[2]) - 4) < 0.0001 && p[2] < 0);
    check(live.world().entities[1].position[1] == 60);
    check(original.entities[1].position[1] == 0);
    live.advance(10);
    check(live.ticks() == 68);
    original.entities[0].kind = "disc";
    Simulation flat(original);
    flat.step({0,1});
    check(flat.world().entities[0].position == Vec3{0,-4,0});
}
