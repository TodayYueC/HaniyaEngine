// SVG as pixels, at the size the file asks for or with its longer side as `size` says.
#include "../Import/ImageParts.hpp"
#include "Module.hpp"
#include <algorithm>
#include <cmath>
#include <lunasvg.h>
#include <plutovg.h>

namespace haniya::formats {
namespace {
struct Pictures {
    const Source& source;
    const Settings& settings;
    std::vector<Loss>& losses;
    std::optional<Error> failed;
};
thread_local Pictures* pictures = nullptr;

// What <image> elements name, apart from pictures inside the file.
std::vector<std::string> pictureFiles(std::string_view text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; (at = text.find("<image", at)) != text.npos;) {
        const auto tag = text.substr(at, text.find('>', at) - at);
        at += 6;
        const auto href = tag.find("href");
        const auto open = href == tag.npos ? href : tag.find_first_of("\"'", href);
        const auto close = open == tag.npos ? open : tag.find(tag[open], open + 1);
        if (close == tag.npos) continue;
        const auto uri = tag.substr(open + 1, close - open - 1);
        if (!uri.starts_with("data:") && !uri.starts_with('#') && !uri.empty()) out.emplace_back(uri);
    }
    return out;
}
assets::Scan scan(std::string_view text) {
    assets::Scan out;
    for (auto& uri : pictureFiles(text)) out.references.push_back({"image", std::move(uri), assets::Kind::Image});
    return out;
}

plutovg_surface_t* picture(const std::string& href) {
    auto& p = *pictures;
    try {
        const auto path = take(assets::resolve(p.source.path, href));
        auto settings = p.settings;
        settings.usage = Usage::Color;
        settings.frames = Frames::First;
        const auto image = readEmbedded(p.source, path, take(p.source.file(path)), "image", settings, p.losses);
        const auto& t = image.texture;
        if (t.format != render::PixelFormat::RGBA8) fail(ErrorCode::Unsupported, "image/" + href, "a drawing takes pictures with 8 bits for each channel");
        auto* surface = plutovg_surface_create(int(t.width), int(t.height));
        plutovg_convert_rgba_to_argb(plutovg_surface_get_data(surface), t.pixels.data(), int(t.width), int(t.height), int(t.width) * 4);
        return surface;
    } catch (const Error& error) {
        p.failed = error;  // No exception passes through a library that does not expect one.
        return nullptr;
    }
}

Value read(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    Pictures inside{source, settings, losses, {}};
    pictures = &inside;
    const auto document = lunasvg::Document::loadFromData(source.bytes.data(), source.bytes.size());
    pictures = nullptr;
    if (inside.failed) throw *inside.failed;
    require(document != nullptr, "", "this is not well-formed SVG");
    double width = document->width(), height = document->height();
    require(width > 0 && height > 0 && std::isfinite(width) && std::isfinite(height), "svg", "the drawing has no size: give it width and height or a viewBox");
    if (settings.size) {
        const double scale = settings.size / std::max(width, height);
        width *= scale;
        height *= scale;
    }
    ImageAsset image;
    sized(image, settings, std::max(1.0, std::ceil(width - 1e-3)), std::max(1.0, std::ceil(height - 1e-3)), 4);
    auto& t = image.texture;
    require(t.width <= 32767 && t.height <= 32767, "svg", "drawings are rasterized up to 32767 pixels on each side", ErrorCode::OutOfRange);
    auto bitmap = document->renderToBitmap(int(t.width), int(t.height), 0);
    require(!bitmap.isNull(), "svg", "not enough memory for the picture", ErrorCode::Exhausted);
    bitmap.convertToRGBA();
    std::vector<std::uint8_t> pixels(std::size_t(t.width) * t.height * 4);
    for (std::size_t y = 0; y < t.height; ++y)
        std::copy_n(bitmap.data() + y * std::size_t(bitmap.stride()), std::size_t(t.width) * 4, &pixels[y * t.width * 4]);
    image.sourceFormat = "svg";
    image.sourceChannels = 4;
    image.bitDepth = 8;
    store8(image, std::move(pixels));
    if (source.bytes.find("<text") != std::string_view::npos)
        losses.push_back({"text", "text is left out, for the fonts of one computer are not those of another; turn it into paths"});
    return image;
}
constexpr Reader all[]{{"svg", read, scan}};
}
const std::span<const Reader> readers = all;
}

// Takes the place of reading any file of the computer; see cmake/Formats.cmake.
plutovg_surface_t* haniyaSvgPicture(const std::string& href) { return haniya::formats::picture(href); }
