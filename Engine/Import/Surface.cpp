#include "Surface.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::importers {
Surface::Surface(const Source& source, const Settings& settings, std::vector<Loss>& losses, ModelAsset& model)
    : source_(source), settings_(settings), losses_(losses), model_(model) {
    for (const auto& image : model.images) used_ += double(image.texture.bytes());
}

void Surface::lost(const Map& map, std::string what) { losses_.push_back({map.where, map.file + ": " + std::move(what)}); }

Surface::Found Surface::find(const Map& map) const {
    if (!map.embedded.empty()) return {{}, map.embedded};
    std::string looked;
    for (const auto& place : map.places) {
        auto file = source_.file(place);
        if (const auto* bytes = std::get_if<std::string_view>(&file)) return {place, *bytes};
        if (const auto& error = std::get<Error>(file); error.code != ErrorCode::MissingInput) fail(error.code, map.where, map.file + ": " + error.message);
        looked += (looked.empty() ? "" : ", ") + place;
    }
    fail(ErrorCode::MissingInput, map.where, map.file + ": " + (looked.empty() ? "is not a path inside the project" : "not found as " + looked) +
                                                 "; { missing: \"skip\" } leaves such pictures out");
}

bool Surface::has(const Map& map) {
    if (!settings_.skipMissing) return true;
    try {
        (void)find(map);
        return true;
    } catch (const Error& e) {
        if (e.code != ErrorCode::MissingInput) throw;
        if (missing_.insert(map.file).second) lost(map, "the picture is missing and left out");
        return false;
    }
}

ImageAsset Surface::read(const Map& map, Usage usage) {
    const auto [path, bytes] = find(map);
    auto one = settings_;
    one.usage = usage;
    one.limit.bytes -= std::min(one.limit.bytes, std::size_t(used_));
    try {
        auto image = readEmbedded(source_, path, bytes, {}, one, losses_);
        require(image.texture.dimension == render::TextureDimension::Tex2D, {}, "a material needs a flat picture", ErrorCode::Unsupported);
        image.texture.wrap = map.wrap;
        if (map.wrapV != map.wrap) image.texture.wrapV = map.wrapV;
        used_ += double(image.texture.bytes());
        return image;
    } catch (const Error& e) {
        fail(e.code, map.where, map.file + ": " + e.message);
    }
}

std::uint32_t Surface::keep(ImageAsset image) {
    model_.images.push_back(std::move(image));
    return std::uint32_t(model_.images.size() - 1);
}

std::optional<std::uint32_t> Surface::once(const Map& map, const std::string& as, const std::function<std::optional<ImageAsset>()>& make) {
    std::string key = map.file + "|" + (map.places.empty() ? "" : map.places[0]) + "|" + std::to_string(int(map.wrap)) + std::to_string(int(map.wrapV)) + "|" + as;
    if (const auto it = images_.find(key); it != images_.end()) return it->second;
    std::optional<std::uint32_t> at;
    if (auto image = make()) at = keep(std::move(*image));
    return images_.emplace(std::move(key), at).first->second;
}

void Surface::slot(MaterialAsset& out, const char* role, std::uint32_t image, const char* channels, const render::TextureUv& uv) {
    if (uv != render::TextureUv{}) out.data.uv[*materialTexture(role)] = uv;
    out.textures.push_back({role, image, model_.images[image].usage, channels});
}

void Surface::sameUv(const Map& a, const Map& b) {
    if (a.uv != b.uv) lost(b, "lies on the surface another way than " + a.file + ", with which it shares a texture; the way of that one is used");
}

void Surface::bind(MaterialAsset& out, const char* role, const Map& map, Usage usage, const char* channels) {
    if (const auto image = once(map, std::string(usageName(usage)), [&] { return read(map, usage); })) slot(out, role, *image, channels, map.uv);
}

void Surface::base(MaterialAsset& out, const Map* color, const Map* mask, Mask how) {
    if (!mask) {
        if (color) bind(out, "baseColor", *color, Usage::Color, "rgba");
        return;
    }
    const bool same = color && color->file == mask->file;
    const auto& first = color ? *color : *mask;
    const auto image = once(first, "with " + mask->file + (how == Mask::Opacity ? "" : " inverted"), [&]() -> std::optional<ImageAsset> {
        auto picture = color ? std::optional(read(*color, Usage::Color)) : std::nullopt;
        if (same) return picture;
        const auto alpha = read(*mask, Usage::Data);
        // A mask is a gray picture or lives in the alpha channel, where white is opaque.
        const Channel a{&alpha, alpha.alpha ? 3 : 0, !alpha.alpha && how == Mask::Transparency};
        const Channel rgb{picture ? &*picture : nullptr};
        return combine({rgb, {rgb.image, 1}, {rgb.image, 2}, a}, Usage::Color, settings_);
    });
    if (color && !same) sameUv(*color, *mask);
    slot(out, "baseColor", *image, "rgba", first.uv);
    const auto& t = model_.images[*image].texture;
    if (!model_.images[*image].alpha || out.data.alpha != render::AlphaMode::Opaque) return;
    // Holes with hard edges are cut out; anything half transparent has to blend.
    bool partial = render::traits(t.format).compressed() || t.format != render::PixelFormat::RGBA8;
    for (std::size_t i = 3; i < t.pixels.size() && !partial; i += 4) partial = t.pixels[i] != 0 && t.pixels[i] != 255;
    out.data.alpha = partial ? render::AlphaMode::Blend : render::AlphaMode::Mask;
}

void Surface::roughness(MaterialAsset& out, const Map* rough, const Map* metal, bool gloss) {
    if (!rough && !metal) return;
    const auto& first = rough ? *rough : *metal;
    const bool same = rough && metal && rough->file == metal->file;
    const auto image = once(first, (rough ? gloss ? "gloss" : "rough" : "") + (metal ? " metal " + metal->file : ""), [&]() -> std::optional<ImageAsset> {
        const auto r = rough ? std::optional(read(*rough, Usage::Data)) : std::nullopt;
        if (same && !gloss) return r;
        const auto m = same ? r : metal ? std::optional(read(*metal, Usage::Data)) : std::nullopt;
        return combine({{}, {r ? &*r : nullptr, 1, gloss}, {m ? &*m : nullptr, 2}, {}}, Usage::Data, settings_);
    });
    if (rough && metal && !same) sameUv(*rough, *metal);
    slot(out, "metallicRoughness", *image, "g:roughness b:metallic", first.uv);
}

void Surface::normal(MaterialAsset& out, const Map& map, float strength) {
    bind(out, "normal", map, Usage::Normal, "rgb");
    out.data.normalScale = strength;
}

void Surface::bump(MaterialAsset& out, const Map& map, float strength) {
    // Many exporters write a normal map here; those are coloured, and heights are gray.
    const auto image = once(map, "relief " + std::to_string(strength), [&]() -> std::optional<ImageAsset> {
        auto heights = read(map, Usage::Data);
        if (!isGray(heights)) return {};
        heightsToNormals(heights, strength);
        return heights;
    });
    if (image) slot(out, "normal", *image, "rgb", map.uv);
    else normal(out, map, strength);
}
}
