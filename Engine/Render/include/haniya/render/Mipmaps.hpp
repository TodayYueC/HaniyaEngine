#pragma once
#include <haniya/render/Resources.hpp>

namespace haniya::render {
// The next smaller level of a picture or volume. Colour is averaged in linear light.
void smaller(bool srgb, PixelFormat format, const std::uint8_t* src, std::uint8_t* dst, unsigned width, unsigned height, unsigned depth);
// Fills mipPixels of a texture whose levels the upload would otherwise make. Others stay as they are.
Status prepareMipmaps(TextureData&);
}
