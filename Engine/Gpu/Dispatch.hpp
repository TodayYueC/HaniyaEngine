#pragma once
#include <haniya/gpu/Gpu.hpp>

namespace haniya::gpu::detail {
std::optional<Error> validateDispatch(std::array<std::uint32_t, 3> limits, std::uint32_t x, std::uint32_t y, std::uint32_t z);
}
