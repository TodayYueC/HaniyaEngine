#pragma once
#include "Engine/Simulation.hpp"

namespace haniya {
// Requires an active graphics context. Pixel coordinates start at the top left.
void capture(const Simulation& sim, const char* path);
nlohmann::json observe(const Simulation& sim, const char* maskPath);
std::string pixelId(const Simulation& sim, int x, int y);
}
