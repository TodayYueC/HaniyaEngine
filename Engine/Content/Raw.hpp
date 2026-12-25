#pragma once
#include <haniya/content/Graph.hpp>

namespace haniya::content {
// Operators that take finished data: mesh, image, sound and profile.
void addRawOperators(Registry&);
// Skeletons and clips, and the skin and shapes that gen.mesh was given.
void addRigOperator(Registry&);
Status addBendsTo(ModelAsset&, const Request&);
}
