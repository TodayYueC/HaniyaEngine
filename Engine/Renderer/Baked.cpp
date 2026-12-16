#include <haniya/renderer/Baked.hpp>
#include "Materials.hpp"

#include <iterator>

namespace haniya::renderer {
std::unique_ptr<Materials::Impl> detail::bakedShaders() {
    auto impl = std::make_unique<Materials::Impl>();
    auto& standard = impl->entries[""];
    standard.generation = ++impl->generation;
#include "BakedShaders.inc"
    return impl;
}

Result<std::unique_ptr<Materials>> bakedMaterials() {
    return Materials::Impl::load(detail::bakedShaders());
}
}
