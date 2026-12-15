// Candidate v1 runner: the same read-only commands as haniya_v1, but simulate runs the v1 example
// module on the new world, scheduler and systems instead of the legacy Simulation.
#include "Compatibility/V1/Game.hpp"
#include "Engine/Document.hpp"
#include "Engine/Hierarchy.hpp"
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
    const auto initial = load(argv[2]);
    const auto tape = InputTape::load(initial, argv[3]);
    v1::Game game(initial);
    for (const auto& input : tape.inputs()) game.step(input.right, input.forward);
    return game.snapshot();
}

int main(int argc, char** argv) try {
    auto result = snapshot(argc, argv);
    std::cout << Json{{"ok", true}, {"result", std::move(result)}}.dump() << '\n';
} catch (const std::exception& error) {
    std::cout << Json{{"ok", false}, {"error", error.what()}}.dump() << '\n';
    return 1;
}
