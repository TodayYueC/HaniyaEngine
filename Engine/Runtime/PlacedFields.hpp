#pragma once
#include "Placement.hpp"

namespace haniya::runtime {
// What the part has, none when it has no such field. Materials are Placement's, which knows their content.
std::optional<schema::Value> fieldOf(const Part&, const std::string& field, const script::Host&);
// For fields that fieldOf finds, with a value of the same kind. Throws std::invalid_argument for one that is not possible.
void setField(Part&, const std::string& field, const schema::Value&, const script::Host&);
bool sameValue(const schema::Value&, const schema::Value&);  // Numbers may differ by what a file loses.
bool sameMesh(const std::optional<render::MeshInstance>&, const std::optional<render::MeshInstance>&);
}
