#pragma once
#include "Scene.hpp"

namespace haniya {
struct Follow {
    std::size_t child;
    std::size_t parent;
    Vec3 local;
};

// Validate without reordering the entity array (also the 2D paint order).
void validateHierarchy(const Scene& scene);
// Consumes a local-space scene. Returned transforms have no parent references.
Scene worldSpace(Scene scene, std::vector<Follow>* followers = nullptr);
}
