#pragma once
// Open controllers by slot. Private to haniya_platform.
#include <haniya/platform/Window.hpp>
#include <optional>
#include <vector>

union SDL_Event;

namespace haniya::platform::gamepads {
// Follows hotplug and turns controller events into slots. Every window sees the same controllers.
std::optional<Event> translate(const SDL_Event& e);
// What a window created now would have missed.
std::vector<Event> connected();
void close();
}
