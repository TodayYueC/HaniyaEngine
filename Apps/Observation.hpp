#pragma once
#include "Engine/Simulation.hpp"

namespace haniya {
class RenderAssets;
// Requires an active graphics context. Pixel coordinates start at the top left.
void capture(const Simulation& sim, const RenderAssets& assets, const char* path);
nlohmann::json observe(const Simulation& sim, const RenderAssets& assets, const char* maskPath);
std::string pixelId(const Simulation& sim, const RenderAssets& assets, int x, int y);
}
