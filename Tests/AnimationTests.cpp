#include "Engine/Simulation.hpp"
#include <iostream>

using namespace haniya;
using Json = nlohmann::json;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main() try {
    const auto doc = Json::parse(R"({
        "version":1, "revision":0, "entities":[
          {"id":"player","kind":"rect","position":[0,0,0],"size":[2,2,1],"texture":"hero.png",
           "color":"#FFFFFF","body":"kinematic","animation":{"columns":4,"rows":2,
            "idle":{"first":1,"count":2,"ticks":3},"move":{"first":4,"count":4,"ticks":2},"faceMotion":true}},
          {"id":"wall","kind":"rect","position":[-11,0,0],"size":[2,20,1],"color":"#FFFFFF","body":"static"}
        ]})");
    const auto initial = parseScene(doc);
    CHECK(serialize(initial) == serialize(parseScene(serialize(initial))));
    Simulation sim(initial);
    const auto& pose = sim.world().entities.front().pose;
    CHECK(pose.frame == 1 && !pose.moving && !pose.flipped);
    for (int i = 0; i < 3; ++i) sim.step();
    CHECK(pose.frame == 2);
    for (int i = 0; i < 3; ++i) sim.step();
    CHECK(pose.frame == 1);
    sim.step({-1,0});
    CHECK(pose.frame == 4 && pose.moving && pose.flipped);
    sim.step({-1,0});
    sim.step({-1,0});
    CHECK(pose.frame == 5 && !sim.contacts().empty());
    sim.step({-1,0});
    CHECK(!pose.moving && pose.frame == 1 && pose.flipped);
    sim.step({0,1});
    CHECK(pose.moving && pose.flipped && pose.frame == 4);
    sim.step({1,0});
    CHECK(!pose.flipped && pose.frame == 4);
    CHECK(initial.entities.front().pose.frame == 1);
    auto noAtlas = haniya::apply(initial,Json::parse(R"({"revision":0,"ops":[
        {"op":"set","id":"player","changes":{"animation":null,"texture":null}}]})"));
    CHECK(!noAtlas.entities.front().animation && noAtlas.entities.front().pose.frame == 0);
    for (const auto* bad : {R"({"first":1,"count":0,"ticks":1})",
                            R"({"first":7,"count":2,"ticks":1})",
                            R"({"first":0,"count":1,"ticks":0})"}) {
        auto invalid = doc;
        invalid["entities"][0]["animation"]["idle"] = Json::parse(bad);
        bool rejected = false;
        try { parseScene(invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        CHECK(rejected);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
