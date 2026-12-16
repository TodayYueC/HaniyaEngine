#pragma once
#include <haniya/renderer/Renderer.hpp>

namespace haniya::renderer {
// Validates the embedded built-ins before the first draw. No shader compiler or files required.
Result<std::unique_ptr<Materials>> bakedMaterials();
}
