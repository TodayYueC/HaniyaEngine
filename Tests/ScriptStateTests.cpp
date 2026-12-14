#include "Engine/Simulation.hpp"
#include <iostream>
#include <stdexcept>

using namespace haniya;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main() try {
    Scene initial{0, {
        {"player","box",{},{1,1,1},{},"#FFFFFF",Body::Kinematic},
        {"orb","sphere",{0,2,0},{1,1,1},{},"#FFFFFF",Body::Kinematic},
        {"halo","box",{0,1,0},{1,1,1},{},"#FFFFFF",Body::None,"orb"}
    }};
    initial.script = "test.lua";
    initial.scriptSource = std::make_shared<const std::string>(R"(
        local n = 0
        return function(tick, dt, right, forward, collected)
            n = n + 1
            metric("counter", n)
            velocity("orb", 60, 0, 0)
            tint("orb", 1, 32, 255)
            return -right, forward
        end
    )");
    Simulation live(initial), other(initial);
    live.step({1,0});
    CHECK(live.world().entities[0].position[0] < 0);
    CHECK(live.world().entities[1].color == "#0120FF");
    CHECK(live.world().entities[2].position == (Vec3{1,3,0}));
    CHECK(other.metrics().empty() && initial.entities[1].color == "#FFFFFF");
    live.step();
    CHECK(live.metrics().at("counter") == 2);
    live = Simulation(initial);
    live.step();
    CHECK(live.metrics().at("counter") == 1);
    initial.scriptSource = std::make_shared<const std::string>(R"(
        return function()
            velocity("orb", 60, 0, 0)
            tint("player", 10, 20, 30)
            tint("missing", 0, 0, 0)
        end
    )");
    Simulation invalid(initial);
    bool rejected = false;
    try { invalid.step(); }
    catch (const std::runtime_error&) { rejected = true; }
    CHECK(rejected && invalid.ticks() == 0);
    CHECK(invalid.world().entities[0].color == "#FFFFFF");
    CHECK(invalid.world().entities[1].velocity == Vec3{});
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
