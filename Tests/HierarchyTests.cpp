#include "Engine/Simulation.hpp"
#include <iostream>
#include <stdexcept>

using namespace haniya;
using Json = nlohmann::json;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

template<class F>
void rejects(F f, std::string_view message) {
    try { f(); }
    catch (const std::invalid_argument& e) {
        CHECK(std::string_view(e.what()).find(message) != std::string_view::npos);
        return;
    }
    throw std::runtime_error("invalid hierarchy accepted");
}

int main() try {
    Scene scene{0, {
        {"light","disc",{1,2,0},{1,1,1},{},"#FF0000",Body::None,"arm"},
        {"arm","rect",{3,0,0},{1,1,1},{0,60,0},"#FF0000",Body::None,"player"},
        {"player","rect",{10,10,0},{2,2,1},{},"#FFFFFF",Body::Kinematic},
        {"wall","rect",{15,0,0},{2,80,1},{},"#AAAAAA",Body::Static,"base"},
        {"base","rect",{1,0,0},{1,1,1},{},"#000000"}
    }};
    const auto source = serialize(scene);
    CHECK(serialize(parseScene(source)) == source);
    Simulation sim(scene);
    CHECK(sim.world().entities[0].position == (Vec3{14,12,0}));
    CHECK(sim.world().entities[0].parent.empty());
    sim.step({1,0});
    sim.step({1,0});
    CHECK(sim.contacts().size() == 1);
    CHECK(sim.world().entities[2].position[0] == 14);
    CHECK(sim.world().entities[0].position == (Vec3{18,14,0}));
    CHECK(serialize(scene) == source);

    auto patch = [&](const char* ops) {
        return haniya::apply(scene, Json{{"revision",0},{"ops",Json::parse(ops)}});
    };
    rejects([&]{ patch(R"([{"op":"remove","id":"arm"}])"); }, "missing parent");
    rejects([&]{ patch(R"([{"op":"set","id":"player","changes":{"parent":"light"}}])"); }, "cycle");
    rejects([&]{ patch(R"([{"op":"set","id":"arm","changes":{"kind":"sphere"}}])"); }, "dimension");
    rejects([&]{ patch(R"([{"op":"set","id":"wall","changes":{"parent":"arm"}}])"); }, "inherit");
    CHECK(serialize(scene) == source);
    auto detached = patch(R"([{"op":"remove","id":"arm"},{"op":"set","id":"light","changes":{"parent":null,"position":[14,12,0]}}])");
    CHECK(detached.revision == 1 && detached.entities[0].parent.empty());
    CHECK(worldSpace(detached).entities[0].position == (Vec3{14,12,0}));

    Scene deep;
    for (int i = 20000; i > 0; --i)
        deep.entities.push_back({std::to_string(i),"box",{1,0,0},{1,1,1},{},"#FFFFFF",
                                 Body::None,i == 1 ? "" : std::to_string(i-1)});
    CHECK(worldSpace(deep).entities.front().position[0] == 20000);
    deep.entities.back().parent = "20000";
    rejects([&]{ validateHierarchy(deep); }, "cycle");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
