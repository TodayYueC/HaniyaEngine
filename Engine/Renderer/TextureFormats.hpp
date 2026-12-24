#pragma once
#include <haniya/gpu/Gpu.hpp>
#include <haniya/render/Shading.hpp>
#include <string>

namespace haniya::renderer::detail {
gpu::Format mapPixelFormat(render::PixelFormat format, bool srgb = false) noexcept;
// How its texels lie in memory; of a depth format the depth.
render::PixelFormat pixelFormatOf(gpu::Format format) noexcept;
std::string kindMismatch(render::TextureKind kind, render::PixelFormat format, render::TextureDimension dimension);
}
