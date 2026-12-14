#pragma once
#include "Engine/Simulation.hpp"

namespace haniya {
class RenderAssets;
struct Target;
void saveTarget(const Target& target, const char* path);
struct DrawStats;
nlohmann::json drawStats(const DrawStats& stats);
nlohmann::json profile(const Simulation& sim, const std::filesystem::path& path, int frames);
// Requires an active graphics context. Pixel coordinates start at the top left.
void capture(const Simulation& sim, const RenderAssets& assets, const char* path);
nlohmann::json observe(const Simulation& sim, const RenderAssets& assets, const char* maskPath);
std::string pixelId(const Simulation& sim, const RenderAssets& assets, int x, int y);
std::vector<std::size_t> visiblePixels(const Simulation& sim, const RenderAssets& assets);
}
