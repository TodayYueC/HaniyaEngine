#include "Engine/Simulation.hpp"
#include <iostream>
#include <stdexcept>

using namespace haniya;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main() try {
    Scene scene{0,{
        {"player","box",{}, {1,1,1},{0,0,600},"#FFFFFF",Body::Kinematic},
        {"early","box",{0,0,1},{1,1,.01f},{},"#FFBB00",Body::None,{},Trigger::Finish},
        {"exit","sphere",{0,0,8},{1,1,1},{},"#FFBB00",Body::None,{},Trigger::Finish},
        {"gem","sphere",{0,0,4},{1,1,1},{},"#55FF55",Body::None,{},Trigger::Collect},
        {"danger","box",{0,0,9},{1,1,.01f},{},"#FF5555",Body::None,{},Trigger::Hazard}
    }};
    Simulation game(parseScene(serialize(scene)));
    game.step();
    const auto& state = game.objectives();
    CHECK(state.outcome() == Outcome::Won);
    CHECK(state.collected() == 1 && state.required() == 1);
    CHECK(state.events().size() == 2 && state.events()[0].entity == 3);
    CHECK(state.events()[1].entity == 2 && state.events()[1].tick == 1);
    game.step();
    CHECK(state.events().size() == 2 && state.outcome() == Outcome::Won);
    CHECK(scene.entities[3].color == "#55FF55");
    scene.entities[4].position[2] = 2;
    Simulation lost(scene);
    lost.step();
    CHECK(lost.objectives().outcome() == Outcome::Lost);
    CHECK(lost.objectives().collected() == 0);

    // An obstacle bends the trajectory at (4,4); the chord to (4,10) misses this pickup.
    Scene slide{0,{
        {"player","rect",{}, {2,2,1},{600,600,0},"#FFFFFF",Body::Kinematic},
        {"wall","rect",{6,0,0},{2,50,1},{},"#333333",Body::Static},
        {"pickup","disc",{4,5,0},{.1f,.1f,1},{},"#FFFFFF",Body::None,{},Trigger::Collect},
        {"danger","rect",{2,5,0},{.1f,.1f,1},{},"#FF5555",Body::None,{},Trigger::Hazard}
    }};
    Simulation path(slide);
    path.step();
    CHECK(path.objectives().collected() == 1);
    CHECK(path.objectives().outcome() == Outcome::Playing);
    slide.entities[0].velocity = {};
    slide.entities[2].position = {};
    Simulation idle(slide);
    for (int i = 0; i < 60; ++i) idle.step();
    CHECK(idle.objectives().events().size() == 1);
    slide.entities[2].velocity[0] = 1;
    try { Simulation invalid(slide); }
    catch (const std::invalid_argument&) { return 0; }
    throw std::runtime_error("moving trigger accepted");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
