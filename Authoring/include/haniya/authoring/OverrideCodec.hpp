#pragma once
#include <haniya/authoring/Overrides.hpp>

namespace haniya::authoring {
// Serializes author intent only. The owning scene supplies extracted nodes.
std::string encodeOverrides(const Overrides& data);
Overrides decodeOverrides(std::string_view bytes);
}
