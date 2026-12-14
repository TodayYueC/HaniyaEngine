#pragma once

#include "Engine/Scene.hpp"
#include "Graphics/RenderAssets.hpp"

namespace haniya::studio {

// Call with a live graphics context outside BeginDrawing. Publishes a new
// directory only; returns its request.json document.
nlohmann::json exportFeedback(const Scene& scene, const Scene& world, const RenderAssets& assets,
                             const std::filesystem::path& sceneFile,
                             const std::filesystem::path& destination,
                             const nlohmann::json& request);

} // namespace haniya::studio
