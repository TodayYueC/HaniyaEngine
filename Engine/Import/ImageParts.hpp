#pragma once
// What image readers have in common.
#include "Readers.hpp"
#include <haniya/render/Half.hpp>

namespace haniya::importers {
float toLinear(float srgb);

// The kinds of files that Image.cpp chooses between. They fill the whole image.
void readPicture(ImageAsset&, std::string_view bytes, std::string_view format, const Settings&, std::vector<Loss>&);  // "png", "bmp", "tga", "gif" or "jpeg".
void readHdr(ImageAsset&, std::string_view bytes, const Settings&);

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

// One texel of a format that is not compressed, as it is stored. Missing channels are 0, and alpha is 1.
void texel(const render::TextureData&, const std::uint8_t* at, float (&out)[4]);

// One channel of a picture put together from others. Without an image it is 1 everywhere.
struct Channel {
    const ImageAsset* image = nullptr;
    int channel = 0;
    bool invert = false;
};
// Red, green, blue and alpha from pictures of any size and format, as large as the largest. 8 bits when all have them.
ImageAsset combine(const Channel (&from)[4], Usage, const Settings&);
// Whether red, green and blue are the same everywhere.
bool isGray(const ImageAsset&);
// A picture of heights becomes the normal map of its relief: white stands `strength` / 200 of the width above black.
void heightsToNormals(ImageAsset&, float strength);

// Turns a picture the way Exif orientation 2 to 8 asks.
void turn(render::TextureData&, int orientation);
}
