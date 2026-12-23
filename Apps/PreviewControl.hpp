#pragma once
// Requests that other programs write to the preview's standard input, one JSON object in each line.
#include <haniya/platform/Window.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <vector>

namespace haniya {
class ControlLines {
public:
    void start();
    std::vector<std::string> take();  // Those that came since the last call.

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;  // The reader may wait for a line longer than the preview lives.
};

// {"op": "input", "events": [{"move": [x, y]}, {"press": "left"}, {"release": "left"}, {"keyDown": "KeyS"},
// {"keyUp": "KeyS"}, {"wheel": 1}, {"focus": false}]} as the window would report them.
class ControlInput {
public:
    std::vector<platform::Event> events(const nlohmann::json& request);

private:
    float x_ = 0, y_ = 0;
};
}  // namespace haniya
