#pragma once
// Files of textures as a GPU takes them: DDS, KTX and KTX2 differ in their headers, not in what follows.
#include "../Import/ImageParts.hpp"
#include "Module.hpp"

namespace haniya::formats {
// Texels in a file. Formats are numbered as VkFormat, which names every format any of these files can have.
struct Stored {
    std::uint32_t format = 0;
    std::uint32_t masks[4]{};      // Without a format: where each channel lies in a texel of `bytes`.
    std::uint32_t blockWidth = 1, blockHeight = 1, bytes = 0;  // Of a texel or of a block.
    bool gray = false;             // The first mask is all three colours.
    bool redInAlpha = false;       // As old normal maps in BC3 have it.
};
// Fills in what `format` implies. Fails for formats that no texture for display has.
Stored stored(std::uint32_t format);

struct Shape {
    std::uint32_t width = 1, height = 1, depth = 1, layers = 1, faces = 1, levels = 1;
    bool array = false;            // Even with one layer.
    bool upsideDown = false;
};

std::uint64_t storedBytes(const Stored&, std::uint32_t width, std::uint32_t height);

// `at` gives one picture: all slices of a volume, or one face of one layer.
using Picture = std::function<std::string_view(std::uint32_t level, std::uint32_t layer, std::uint32_t face, std::uint64_t bytes)>;
ImageAsset assemble(const Stored&, const Shape&, const Picture& at, const Settings&, std::vector<Loss>&);

// Every level of a texture turned into another format, 4 x 4 texels at a time where one side is compressed.
render::TextureData uncompressed(const render::TextureData&);
Value readDds(const Source&, const Settings&, std::vector<Loss>&);
Value readKtx(const Source&, const Settings&, std::vector<Loss>&);
Value readKtx2(const Source&, const Settings&, std::vector<Loss>&);
// `path` names the format wanted and `bytes` holds the encoded image.
Value compress(const Source&, const Settings&, std::vector<Loss>&);
Value uncompress(const Source&, const Settings&, std::vector<Loss>&);

// Runs `each` for 0 to count - 1 on all processors.
void parallel(std::size_t count, const std::function<void(std::size_t)>& each);
}
