#pragma once
#include "Scene.hpp"

namespace haniya {
struct Follow {
    std::size_t child;
    std::size_t parent;
    Vec3 local;
};

struct CameraBinding {
    std::size_t anchor;
    Vec3 position;
    Vec3 target;
    void update(Scene& world) const;
};

// Validate without reordering the entity array (also the 2D paint order).
void validateHierarchy(const Scene& scene);
// Consumes a local-space scene. Returned transforms have no parent references.
Scene worldSpace(Scene scene, std::vector<Follow>* followers = nullptr,
                 std::optional<CameraBinding>* camera = nullptr);
}
