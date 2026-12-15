// The v1 example module: HUD text, trigger sounds and v1 load errors on top of the new world.
#include "Compatibility/V1/Game.hpp"
#include "Engine/Replay.hpp"
#include <haniya/world/Replay.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace haniya;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class F> std::string failure(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}

void switchback(const std::filesystem::path& samples) {
    const auto scene = load(samples/"Switchback.json");
    const auto tape = InputTape::load(scene, samples/"Switchback.loss.json");
    v1::Game game(scene);
    auto hud = game.hud();
    CHECK(hud.active && hud.label == "IN PLAY" && hud.collected == "COLLECTED   0 / 3" && hud.time == "0000.00 s");
    std::vector<std::pair<std::uint64_t, std::string>> heard;
    for (const auto& input : tape.inputs()) {
        game.step(input.right, input.forward);
        for (const auto& cue : game.sounds()) {
            heard.emplace_back(cue.tick.value + 1, cue.cue);
            if (cue.cue == "hazard") CHECK(cue.gain == .7f && cue.pan == .2f);
            if (cue.cue == "collect") CHECK(cue.gain == .6f && cue.pan == -.2f);
        }
    }
    CHECK(game.state() == v1::State::Lost && !game.events().empty());
    const auto& last = game.events().back();
    CHECK(last.trigger == Trigger::Hazard && !heard.empty() && heard.back() == std::pair{last.tick, std::string("hazard")});
    CHECK(heard.size() == game.events().size());
    hud = game.hud();
    CHECK(hud.label == "TRY AGAIN" && hud.hint == "R   PLAY AGAIN");
    char time[32];
    std::snprintf(time, sizeof time, "%07.2f s", double(last.tick) / 60);
    CHECK(hud.time == time);
    // No input after the loss changes the outcome or replays the sound.
    for (int i = 0; i < 30; ++i) game.step(1, 0);
    CHECK(game.state() == v1::State::Lost && game.sounds().empty() && game.events().back().tick == last.tick);
}

// R09: every v1 scene object maps to its runtime entity, and digests tell two runs apart only
// once their inputs differ.
void bridge(const std::filesystem::path& samples) {
    const auto scene = load(samples/"Switchback.json");
    v1::Game a(scene), b(scene);
    for (const auto& e : scene.entities) {
        const auto found = world::instancesOf(a.world(), e.id);
        CHECK(found.size() == 1 && world::originOf(a.world(), found[0])->object == e.id);
    }
    for (int i = 0; i < 10; ++i) {
        a.step(0, 0);
        b.step(0, 0);
    }
    CHECK(world::digest(a.simulation()).total == world::digest(b.simulation()).total);
    a.step(1, 0);
    b.step(-1, 0);
    const auto parts = world::compare(world::digest(a.simulation()), world::digest(b.simulation()));
    CHECK(!parts.empty() && std::any_of(parts.begin(), parts.end(), [](const auto& p) { return p.name == "core.Transform"; }));
}

void noPlayer() {
    // Without an object named player the module neither moves anything nor tracks goals.
    auto scene = parseScene(nlohmann::json::parse(R"({"version":1,"revision":0,"entities":[
        {"id":"truck","kind":"rect","position":[0,0,0],"size":[20,10,1],"color":"#808080","body":"kinematic"},
        {"id":"depot","kind":"rect","position":[100,0,0],"size":[20,20,1],"color":"#808080","body":"static"}]})"));
    v1::Game game(scene);
    for (int i = 0; i < 60; ++i) game.step(1, 1);
    CHECK(!game.active() && !game.hud().active && game.events().empty() && game.sounds().empty());
    CHECK(game.scene().entities[0].position == (Vec3{0, 0, 0}));
}

void loadErrors() {
    auto inside = parseScene(nlohmann::json::parse(R"({"version":1,"revision":0,"entities":[
        {"id":"wall","kind":"box","position":[0,0,0],"size":[4,4,4],"color":"#808080","body":"static"},
        {"id":"player","kind":"box","position":[1,0,0],"size":[1,1,1],"color":"#808080","body":"kinematic"}]})"));
    CHECK(failure([&] { v1::Game game(inside); }) == "player starts inside wall");
    // The scene reader already rejects static players and moving statics before the module runs.
    CHECK(failure([] { (void)parseScene(nlohmann::json::parse(R"({"version":1,"revision":0,"entities":[
        {"id":"player","kind":"box","position":[0,0,0],"size":[1,1,1],"color":"#808080","body":"static"}]})")); }) != "");
}
}

int main(int argc, char** argv) {
    try {
        const std::filesystem::path samples = argc > 1 ? argv[1] : "Samples";
        switchback(samples);
        bridge(samples);
        noPlayer();
        loadErrors();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
