// Pages of glyphs, and what is in them.
#include "Distance.hpp"
#include "Library.hpp"

#include <algorithm>

namespace haniya::text {
Page::Page(bool c, std::uint32_t s) : coloured(c), size(s), pixels(std::size_t{s} * s * (c ? 4 : 1), 0) { shelfX = shelfY = margin(); }

bool Page::room(std::uint32_t w, std::uint32_t h) {
    if (shelfX + w + margin() > size && shelfX > margin()) shelfX = margin(), shelfY += shelfHeight + margin(), shelfHeight = 0;
    return shelfX + w + margin() <= size && shelfY + h + margin() <= size;
}

void Page::grow() {
    std::vector<std::uint8_t> wider(pixels.size() * 4, 0);
    const auto row = std::size_t{size} * depth();
    for (std::size_t y = 0; y < size; ++y) std::copy_n(pixels.begin() + std::ptrdiff_t(y * row), row, wider.begin() + std::ptrdiff_t(y * row * 2));
    pixels = std::move(wider);
    size *= 2;
    x0 = y0 = 0, x1 = y1 = size;  // A device needs a new, larger texture.
}

void Page::put(const std::vector<std::uint8_t>& from, std::uint32_t w, std::uint32_t h) {
    const std::size_t n = depth();
    for (std::uint32_t y = 0; y < h; ++y)
        std::copy_n(from.begin() + std::ptrdiff_t(std::size_t{y} * w * n), w * n, pixels.begin() + std::ptrdiff_t((std::size_t{shelfY + y} * size + shelfX) * n));
    if (x1 <= x0) x0 = shelfX, y0 = shelfY, x1 = shelfX + w, y1 = shelfY + h;
    else x0 = std::min(x0, shelfX), y0 = std::min(y0, shelfY), x1 = std::max(x1, shelfX + w), y1 = std::max(y1, shelfY + h);
    ++version;
    shelfX += w + margin();
    shelfHeight = std::max(shelfHeight, h);
}

Status Library::Impl::store(Glyph& glyph, bool coloured, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& pixels) {
    auto last = pages.size();
    while (last && pages[last - 1].coloured != coloured) --last;
    if (!last) pages.emplace_back(coloured, first), last = pages.size();
    while (!pages[last - 1].room(w, h)) {
        auto& page = pages[last - 1];
        // New pictures send their whole page to the device, for its smaller versions: those pages stay small where they can.
        const bool empty = page.shelfHeight == 0 && page.shelfY == page.margin();
        if (page.size * 2 <= largest && (!coloured || empty)) page.grow(), ++growth;
        else if (w + 2 * page.margin() > page.size || h + 2 * page.margin() > page.size)
            return Error{ErrorCode::Exhausted, "text.atlas",
                         "a glyph of " + std::to_string(w) + " x " + std::to_string(h) + " pixels does not fit a page of " + std::to_string(page.size) + " x " +
                             std::to_string(page.size) + "; draw it with CanvasTexture, which has no pages"};
        else pages.emplace_back(coloured, coloured ? first : page.size), last = pages.size();  // Others keep their places.
    }
    auto& page = pages[last - 1];
    glyph.page = std::uint32_t(last - 1), glyph.x = std::uint16_t(page.shelfX), glyph.y = std::uint16_t(page.shelfY), glyph.w = std::uint16_t(w), glyph.h = std::uint16_t(h);
    page.put(pixels, w, h);
    return {};
}

Result<const Library::Impl::Glyph*> Library::Impl::glyph(FontId id, std::uint32_t index) {
    if (const auto it = glyphs.find({id, index}); it != glyphs.end()) return &it->second;
    const auto& font = *fonts[id];
    Glyph g;
    if (const auto picture = font.picture(index, float(picturesPerEm))) {
        g.left = picture->left, g.top = picture->top, g.width = float(picture->width) / picturesPerEm, g.height = float(picture->height) / picturesPerEm;
        if (picture->width)
            if (auto error = store(g, true, picture->width, picture->height, picture->pixels)) return *error;
    } else if (FT_IS_SCALABLE(font.face) && FT_Load_Glyph(font.face, index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0 &&
               font.face->glyph->format == FT_GLYPH_FORMAT_OUTLINE && font.face->glyph->outline.n_points > 0) {
        const auto field = distanceField(font.face->glyph->outline, spread);
        g.left = float(field.left) / pixelsPerEm, g.top = float(field.top) / pixelsPerEm, g.width = float(field.width) / pixelsPerEm, g.height = float(field.height) / pixelsPerEm;
        if (field.width && field.height)
            if (auto error = store(g, false, field.width, field.height, field.pixels)) return *error;
    }
    return &glyphs.emplace(std::pair{id, index}, g).first->second;
}
}
