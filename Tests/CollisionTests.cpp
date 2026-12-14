#include "Engine/Simulation.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace haniya;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main() try {
    Entity mover{"player", "rect", {}, {2,2,1}, {12000,120,0}, "#FFFFFF", Body::Kinematic};
    Entity wall{"thin", "rect", {5,0,100}, {.1f,100,1}, {}, "#FFFFFF", Body::Static};
    Scene scene{0, {mover, wall}};
    for (int i = 1; i <= 100; ++i) {
        auto other = wall;
        other.position[0] += i;
        other.id = std::to_string(i);
        scene.entities.push_back(other);
    }
    Simulation sim(parseScene(serialize(scene)));
    sim.step();
    CHECK(sim.contacts().size() == 1 && sim.contacts()[0].obstacle == 1);
    CHECK(sim.contacts()[0].normal[0] == -1);
    CHECK(std::abs(sim.world().entities[0].position[0] - 3.95f) < 1e-5f);
    CHECK(std::abs(sim.world().entities[0].position[1] - 2) < 1e-5f);
    for (int i = 0; i < 10; ++i) sim.step();
    CHECK(sim.contacts().size() == 1);
    CHECK(CollisionWorld(scene).overlaps(sim.world().entities[0]).empty());

    // 3D ignores all 2D obstacles. An X/Z corner must constrain both axes.
    mover.kind = "sphere";
    mover.size = {2,90,90};
    mover.velocity = {600,0,-600};
    scene.entities[0] = mover;
    scene.entities.push_back({"east","box",{8,0,0},{2,4,30},{}, "#123456",Body::Static});
    scene.entities.push_back({"north","box",{0,0,-6},{30,4,2},{}, "#123456",Body::Static});
    Simulation corner(scene);
    corner.step();
    CHECK(corner.contacts().size() == 2);
    CHECK(corner.contacts()[0].normal[2] == 1);
    CHECK(corner.world().entities[0].position == (Vec3{6,0,-4}));
    mover = corner.world().entities[0];
    mover.velocity = {};
    scene.entities[0] = mover;
    Simulation away(scene);
    away.step({-1,-1});
    CHECK(away.contacts().empty() && away.world().entities[0].position[0] < 6);
    scene.entities[0].position[0] = 7;
    CHECK(CollisionWorld(scene).overlaps(scene.entities[0]).size() == 1);
    bool rejected = false;
    try { Simulation invalid(scene); }
    catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
