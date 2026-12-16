#pragma once

#include "Engine/Scene.hpp"

#include <span>

namespace haniya::studio {

// Tightly packed 960x540 buffers, top row first. IDs are indices into view.entities
// plus one (zero is background). Source holds the corresponding local entities.
// Publishes a new directory only and returns its request.json document.
nlohmann::json exportFeedbackData(const Scene& source, const Scene& view,
                                 const std::filesystem::path& sceneFile,
                                 const std::filesystem::path& destination,
                                 const nlohmann::json& request,
                                 std::span<const std::uint8_t> rgba,
                                 std::span<const std::uint32_t> ids);

} // namespace haniya::studio
