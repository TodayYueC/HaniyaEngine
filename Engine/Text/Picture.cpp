// Glyphs with colours of their own: painted from their curves (COLR), or pictures that the font holds (sbix, CBDT).
#include "Library.hpp"

#include <hb-ot.h>
#include <hb-raster.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>

namespace haniya::text {
namespace {
// What is seen through at an edge has the colour of its surroundings, so that no filter mixes in black.
void bleed(std::vector<std::uint8_t>& pixels, std::uint32_t w, std::uint32_t h) {
    std::uint64_t sum[3]{}, all = 0;
    for (std::size_t i = 0; i < pixels.size(); i += 4)
        for (std::size_t c = 0; c < 3; ++c) sum[c] += std::uint64_t(pixels[i + c]) * pixels[i + 3], all += c ? 0 : pixels[i + 3];
    if (!all) return;
    std::vector<std::uint8_t> known(std::size_t{w} * h);
    for (std::size_t i = 0; i < known.size(); ++i) known[i] = pixels[i * 4 + 3] != 0;
    for (int pass = 0; pass < 3; ++pass) {
        const auto before = known;
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) {
                const auto at = std::size_t{y} * w + x;
                if (before[at]) continue;
                unsigned mix[3]{}, n = 0;
                for (auto b = y ? y - 1 : 0; b <= std::min(y + 1, h - 1); ++b)
                    for (auto a = x ? x - 1 : 0; a <= std::min(x + 1, w - 1); ++a)
                        if (const auto from = std::size_t{b} * w + a; before[from]) {
                            for (std::size_t c = 0; c < 3; ++c) mix[c] += pixels[from * 4 + c];
                            ++n;
                        }
                if (!n) continue;
                for (std::size_t c = 0; c < 3; ++c) pixels[at * 4 + c] = std::uint8_t(mix[c] / n);
                known[at] = 1;
            }
    }
    for (std::size_t i = 0; i < known.size(); ++i)
        if (!known[i]) for (std::size_t c = 0; c < 3; ++c) pixels[i * 4 + c] = std::uint8_t(sum[c] / all);
}

// Each pixel is the mean of what it covers: small pictures of pixels keep their corners when they get larger.
std::vector<std::uint8_t> resized(const std::uint8_t* from, std::uint32_t w, std::uint32_t h, std::uint32_t toW, std::uint32_t toH) {
    const auto weights = [](std::uint32_t n, std::uint32_t to) {
        std::vector<std::vector<std::pair<std::uint32_t, float>>> out(to);
        const float scale = float(n) / float(to);
        for (std::uint32_t i = 0; i < to; ++i) {
            const float a = float(i) * scale, b = a + scale;
            for (auto k = std::uint32_t(a); k < n && float(k) < b; ++k)
                if (const float v = std::min(b, float(k + 1)) - std::max(a, float(k)); v > 0) out[i].push_back({k, v / scale});
        }
        return out;
    };
    const auto across = weights(w, toW), down = weights(h, toH);
    std::vector<float> rows(std::size_t{toW} * h * 4);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < toW; ++x)
            for (const auto& [k, v] : across[x]) {
                const auto* p = from + (std::size_t{y} * w + k) * 4;
                const float alpha = float(p[3]) / 255 * v;
                auto* q = &rows[(std::size_t{y} * toW + x) * 4];
                for (std::size_t c = 0; c < 3; ++c) q[c] += float(p[c]) * alpha;
                q[3] += alpha;
            }
    std::vector<std::uint8_t> out(std::size_t{toW} * toH * 4);
    for (std::uint32_t y = 0; y < toH; ++y)
        for (std::uint32_t x = 0; x < toW; ++x) {
            float sum[4]{};
            for (const auto& [k, v] : down[y]) for (std::size_t c = 0; c < 4; ++c) sum[c] += rows[(std::size_t{k} * toW + x) * 4 + c] * v;
            auto* q = &out[(std::size_t{y} * toW + x) * 4];
            for (std::size_t c = 0; c < 3; ++c) q[c] = std::uint8_t(std::clamp(sum[3] > 0 ? sum[c] / sum[3] + .5f : 0.f, 0.f, 255.f));
            q[3] = std::uint8_t(std::clamp(sum[3] * 255 + .5f, 0.f, 255.f));
        }
    return out;
}

std::optional<Picture> painted(hb_font_t* font, std::uint32_t glyph, float scale) {
    hb_raster_paint_t* paint = hb_raster_paint_create_or_fail();
    hb_raster_paint_set_transform(paint, scale, 0, 0, scale, 0, 0);
    std::optional<Picture> out;
    if (hb_raster_paint_glyph_or_fail(paint, font, glyph)) {
        out.emplace();
        if (hb_raster_image_t* image = hb_raster_paint_render(paint)) {
            hb_raster_extents_t e{};
            hb_raster_image_get_extents(image, &e);
            const auto* from = hb_raster_image_get_buffer(image);
            out->width = e.width, out->height = e.height, out->left = float(e.x_origin), out->top = float(e.y_origin) + float(e.height);
            out->pixels.resize(std::size_t{e.width} * e.height * 4);
            for (std::uint32_t y = 0; y < e.height; ++y)
                for (std::uint32_t x = 0; x < e.width; ++x) {
                    const auto* p = from + std::size_t{e.height - 1 - y} * e.stride + std::size_t{x} * 4;  // Blue first, with alpha in it.
                    auto* q = &out->pixels[(std::size_t{y} * e.width + x) * 4];
                    for (std::size_t c = 0; c < 3; ++c) q[c] = p[3] ? std::uint8_t(std::min((unsigned(p[2 - c]) * 255 + p[3] / 2) / p[3], 255u)) : std::uint8_t(0);
                    q[3] = p[3];
                }
            hb_raster_image_destroy(image);
        }
    }
    hb_raster_paint_destroy(paint);
    return out;
}

std::optional<Picture> stored(hb_font_t* font, std::uint32_t glyph, float scale) {
    hb_blob_t* blob = hb_ot_color_glyph_reference_png(font, glyph);
    unsigned size = 0;
    const char* data = hb_blob_get_data(blob, &size);
    std::optional<Picture> out;
    int w = 0, h = 0, n = 0;
    hb_glyph_extents_t e{};
    if (size && hb_font_get_glyph_extents(font, glyph, &e) && e.width && e.height) {
        if (auto* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data), int(size), &w, &h, &n, 4)) {
            const float x0 = std::floor(float(e.x_bearing) * scale), y1 = std::ceil(float(e.y_bearing) * scale);
            const auto toW = std::uint32_t(std::max(1.f, std::round(float(e.width) * scale))), toH = std::uint32_t(std::max(1.f, std::round(float(-e.height) * scale)));
            out = Picture{toW, toH, x0, y1, resized(pixels, std::uint32_t(w), std::uint32_t(h), toW, toH)};
            stbi_image_free(pixels);
        }
    }
    hb_blob_destroy(blob);
    return out;
}
}

std::optional<Picture> Font::picture(std::uint32_t glyph, float pixelsPerEm) const {
    std::optional<Picture> out;
    const float scale = pixelsPerEm * unit();
    if (layers && (hb_ot_color_glyph_has_paint(hbFace, glyph) || hb_ot_color_glyph_get_layers(hbFace, glyph, 0, nullptr, nullptr))) out = painted(hbFont, glyph, scale);
    if (!out && bitmaps) out = stored(hbFont, glyph, scale);
    if (!out) return out;
    bleed(out->pixels, out->width, out->height);
    out->left /= pixelsPerEm, out->top /= pixelsPerEm;
    return out;
}
}
