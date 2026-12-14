#pragma once
#include <nlohmann/json.hpp>

namespace haniya::studio {
// Only match a small, explicit grammar. An empty result belongs in the external queue.
nlohmann::json quickEdit(const nlohmann::json& report);
}
