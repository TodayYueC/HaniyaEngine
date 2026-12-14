#include "Engine/Replay.hpp"
#include <iostream>
#include <stdexcept>

using namespace haniya;
using Json = nlohmann::json;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

template<class F>
void rejects(F function) {
    try { function(); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("expected invalid recording");
}

int main() try {
    Scene initial{3, {{"player","rect",{}, {2,2,1},{}, "#FFFFFF",Body::Kinematic},
                      {"gate","rect",{18,0,0},{2,40,1},{},"#339966",Body::Static},
                      {"end","rect",{16,-8,0},{2,2,1},{},"#EEEEEE",Body::None,{},Trigger::Finish}}};
    Simulation live(initial), reference(initial);
    InputTape recorder;
    auto frame = [&](double elapsed, Input input) {
        recorder.record(live,elapsed,input);
        reference.advance(elapsed,input);
        CHECK(reference.ticks() == recorder.size());
        CHECK(serialize(live.world()) == serialize(reference.world()));
    };
    frame(tickSeconds/2, {-1,0}); // no tick: not present in the recording
    frame(tickSeconds/2, {1,0});
    frame(2*tickSeconds, {1,0});
    frame(2, {1,0}); // eight-step catch-up bound
    frame(2*tickSeconds, {0,1});
    CHECK(recorder.size() == 13 && live.objectives().outcome() == Outcome::Won);
    auto doc = recorder.encode(initial);
    CHECK(doc["actions"].size() == 2 && doc["actions"][0]["ticks"] == 11);
    auto playback = InputTape::parse(initial,doc);
    Simulation slow(initial);
    for (int i = 0; i < 30; ++i) playback.advance(slow,tickSeconds/2);
    CHECK(slow.ticks() == 13 && slow.objectives().outcome() == Outcome::Won);
    CHECK(serialize(slow.world()) == serialize(live.world()));
    CHECK(slow.objectives().events()[0].tick == 13);
    playback.rewind();
    Simulation offline(initial);
    playback.play(offline,12);
    CHECK(offline.objectives().outcome() == Outcome::Playing);
    playback.play(offline);
    CHECK(serialize(offline.world()) == serialize(live.world()));
    auto changed = initial;
    changed.entities[0].color = "#888888";
    rejects([&] { InputTape::parse(changed,doc); });
    changed = initial;
    ++changed.revision;
    rejects([&] { InputTape::parse(changed,doc); });
    doc["tickHz"] = 30;
    rejects([&] { InputTape::parse(initial,doc); });
    auto tooLong = doc["actions"];
    tooLong[0]["ticks"] = InputTape::limit;
    rejects([&] { InputTape::parse(initial,tooLong); });
    recorder.reset();
    Simulation restarted(initial);
    recorder.record(restarted,tickSeconds,{-1,0});
    CHECK(recorder.size() == 1 && restarted.world().entities[0].position[0] == -4);
    rejects([&] { recorder.record(restarted,tickSeconds,{1.1f,0}); });
    CHECK(recorder.size() == 1);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
