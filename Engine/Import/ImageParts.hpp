#pragma once
// What image readers have in common.
#include "Readers.hpp"
#include <haniya/render/Half.hpp>

namespace haniya::importers {
float toLinear(float srgb);

// The size of a picture, checked against what may be used: `bytes` for each of its texels.
void sized(ImageAsset&, const Settings&, double width, double height, double bytes);

// RGBA8 as it was stored; `usage` says whether colours are sRGB.
void store8(ImageAsset&, std::vector<std::uint8_t> pixels);
// Linear RGBA. Half floats where they hold every value, and full ones where they do not or `exact` asks for them.
void storeFloat(ImageAsset&, std::vector<float> pixels, bool exact);
// 16-bit RGBA: colours become linear half floats, other values keep all their bits.
void store16(ImageAsset&, const std::uint16_t* pixels);

// The frames of an animated picture, each of `image`'s size in RGBA8, with how long each shows. Says what is lost.
void storeFrames(ImageAsset& image, const std::uint8_t* pixels, std::span<const float> seconds, const Settings&, std::vector<Loss>&);

// Turns a picture the way Exif orientation 2 to 8 asks.
void turn(render::TextureData&, int orientation);
}
