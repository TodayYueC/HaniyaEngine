#pragma once
#include <haniya/gpu/Gpu.hpp>
#include <haniya/render/Shading.hpp>
#include <string>

namespace haniya::renderer::detail {
gpu::Format mapPixelFormat(render::PixelFormat format) noexcept;
std::string kindMismatch(render::TextureKind kind, render::PixelFormat format, render::TextureDimension dimension);
}
