// Narrow v1 reference runner. No editor, device, authoring writes or importer.
#include "Engine/Document.hpp"
#include "Engine/Replay.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace haniya;
using Json = nlohmann::json;

static Json snapshot(int argc, char** argv) {
    if (argc < 3) throw std::invalid_argument("expected operation and scene");
    const std::string_view op = argv[1];
    if (op == "inspect" && argc == 3) return serialize(parseScene(readDocument(argv[2])));
    if (op == "world" && argc == 3) return serialize(worldSpace(load(argv[2])));
    if (op != "simulate" || argc != 4) throw std::invalid_argument("unsupported v1 operation");

    auto initial = load(argv[2]);
    const auto tape = InputTape::load(initial,argv[3]);
    Simulation sim(std::move(initial));
    tape.play(sim);
    const auto& goals = sim.objectives();
    const auto& entities = sim.world().entities;
    Json events = Json::array(), contacts = Json::array();
    for (const auto& e : goals.events()) {
        const char* type = e.trigger == Trigger::Collect ? "collect" :
                           e.trigger == Trigger::Finish ? "finish" : "hazard";
        events.push_back({{"tick",e.tick},{"type",type},{"id",entities.at(e.entity).id}});
    }
    for (const auto& c : sim.contacts())
        contacts.push_back({{"mover",entities.at(c.mover).id},
                            {"obstacle",entities.at(c.obstacle).id},{"normal",c.normal}});
    const char* state = goals.outcome()==Outcome::Won ? "won" :
                        goals.outcome()==Outcome::Lost ? "lost" : "playing";
    Json game = {{"active",goals.active()},{"state",state},{"required",goals.required()},
                 {"collected",goals.collected()},{"events",events}};
    return {{"scene",serialize(sim.world())},{"ticks",sim.ticks()},{"game",game},
            {"contacts",contacts},{"poses",spritePoses(sim.world())},{"metrics",sim.metrics()}};
}

int main(int argc, char** argv) try {
    auto result = snapshot(argc,argv);
    std::cout << Json{{"ok",true},{"result",std::move(result)}}.dump() << '\n';
} catch (const std::exception& error) {
    std::cout << Json{{"ok",false},{"error",error.what()}}.dump() << '\n';
    return 1;
}
