// What textures are on the device, and whether they suit what a shader declares.
#include "TextureFormats.hpp"

#include <haniya/render/Names.hpp>

namespace haniya::renderer::detail {
gpu::Format mapPixelFormat(render::PixelFormat format, bool srgb) noexcept {
    using F = render::PixelFormat;
    using G = gpu::Format;
    switch (format) {
    case F::RGBA8: return srgb ? G::RGBA8Srgb : G::RGBA8Unorm;
    case F::R8: return G::R8Unorm;
    case F::RG8: return G::RG8Unorm;
    case F::RGBA16F: return G::RGBA16Float;
    case F::RGBA32F: return G::RGBA32Float;
    case F::R16F: return G::R16Float;
    case F::R32F: return G::R32Float;
    case F::D32F: return G::D32Float;
    case F::RG16F: return G::RG16Float;
    case F::RG32F: return G::RG32Float;
    case F::RG11B10F: return G::RG11B10Float;
    case F::RGB10A2: return G::RGB10A2Unorm;
    case F::R16: return G::R16Unorm;
    case F::RG16: return G::RG16Unorm;
    case F::RGBA16: return G::RGBA16Unorm;
    case F::R8UI: return G::R8Uint;
    case F::RG8UI: return G::RG8Uint;
    case F::RGBA8UI: return G::RGBA8Uint;
    case F::R16UI: return G::R16Uint;
    case F::RG16UI: return G::RG16Uint;
    case F::RGBA16UI: return G::RGBA16Uint;
    case F::R32UI: return G::R32Uint;
    case F::RG32UI: return G::RG32Uint;
    case F::RGBA32UI: return G::RGBA32Uint;
    case F::R8I: return G::R8Sint;
    case F::RG8I: return G::RG8Sint;
    case F::RGBA8I: return G::RGBA8Sint;
    case F::R16I: return G::R16Sint;
    case F::RG16I: return G::RG16Sint;
    case F::RGBA16I: return G::RGBA16Sint;
    case F::R32I: return G::R32Sint;
    case F::RG32I: return G::RG32Sint;
    case F::RGBA32I: return G::RGBA32Sint;
    case F::BC1: return srgb ? G::BC1Srgb : G::BC1Unorm;
    case F::BC2: return srgb ? G::BC2Srgb : G::BC2Unorm;
    case F::BC3: return srgb ? G::BC3Srgb : G::BC3Unorm;
    case F::BC4: return G::BC4Unorm;
    case F::BC4S: return G::BC4Snorm;
    case F::BC5: return G::BC5Unorm;
    case F::BC5S: return G::BC5Snorm;
    case F::BC6H: return G::BC6HUfloat;
    case F::BC6HS: return G::BC6HSfloat;
    case F::BC7: return srgb ? G::BC7Srgb : G::BC7Unorm;
    }
    return G::RGBA8Unorm;
}

render::PixelFormat pixelFormatOf(gpu::Format format) noexcept {
    if (gpu::isDepth(format)) return render::PixelFormat::D32F;
    for (int i = 0; i <= int(render::PixelFormat::BC7); ++i)
        for (const bool srgb : {false, true})
            if (mapPixelFormat(render::PixelFormat(i), srgb) == format) return render::PixelFormat(i);
    return render::PixelFormat::RGBA8;  // Its BGRA kin.
}

std::string kindMismatch(render::TextureKind kind, render::PixelFormat format, render::TextureDimension dimension) {
    std::string out = "the shader declares '" + std::string(render::nameOf(kind)) + "', this is " + render::describe(format, dimension);
    for (const auto& [name, other] : render::names<render::TextureKind>())
        if (render::fits(other, format, dimension)) out += "; declare it as '" + std::string(name) + "'";
    return out;
}
}
