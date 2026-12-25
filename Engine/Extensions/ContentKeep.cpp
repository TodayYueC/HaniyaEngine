// What an operator hands on of its inputs as it is, and fonts made of glyphs.
#include "Staging.hpp"
#include <haniya/import/OutlineFont.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::extensions {
namespace {
void require(bool ok, const std::string& where, const char* what, ErrorCode code = ErrorCode::InvalidValue) {
    if (!ok) throw Error{code, where, what};
}
}

const content::ModelAsset& ContentSink::model(std::uint32_t input) const {
    const auto where = "input " + std::to_string(input + 1);
    require(input < inputs_.size(), where, "there is no such input", ErrorCode::OutOfRange);
    const auto* model = std::get_if<content::ModelAsset>(inputs_[input]);
    require(model, where, "is no model");
    return *model;
}

std::uint32_t ContentSink::keepImage(std::uint32_t input, std::uint32_t index) {
    const auto where = "input " + std::to_string(input + 1);
    require(input < inputs_.size(), where, "there is no such input", ErrorCode::OutOfRange);
    const auto* single = std::get_if<content::ImageAsset>(inputs_[input]);
    const std::span<const content::ImageAsset> images = single ? std::span(single, 1) : std::span<const content::ImageAsset>(model(input).images);
    require(index < images.size(), where, "has no such image", ErrorCode::OutOfRange);
    const auto [at, added] = kept_[input].images.try_emplace(index);
    if (added) {
        afford(double(images[index].texture.bytes()));
        at->second = keep(images[index]);
    }
    return at->second;
}

std::uint32_t ContentSink::keepMaterial(std::uint32_t input, std::uint32_t index) {
    const auto& from = model(input);
    require(index < from.materials.size(), "input " + std::to_string(input + 1), "has no such material", ErrorCode::OutOfRange);
    if (const auto at = kept_[input].materials.find(index); at != kept_[input].materials.end()) return at->second;
    auto out = from.materials[index];
    for (auto& slot : out.textures) slot.image = keepImage(input, slot.image);
    const auto made = std::uint32_t(model_.materials.size());
    out.key = key("material", out.name.c_str(), made);
    model_.materials.push_back(std::move(out));
    return kept_[input].materials[index] = made;
}

std::uint32_t ContentSink::keepMesh(std::uint32_t input, std::uint32_t index) {
    const auto& from = model(input);
    require(index < from.meshes.size(), "input " + std::to_string(input + 1), "has no such mesh", ErrorCode::OutOfRange);
    if (const auto at = kept_[input].meshes.find(index); at != kept_[input].meshes.end()) return at->second;
    afford(double(render::bytes(from.meshes[index].data)));
    auto out = from.meshes[index];
    for (auto& material : out.materials) material = keepMaterial(input, material);
    if (out.data.bends()) {
        if (const auto& rig = kept_[input].rig) content::follow(out.data, model_.rig, *rig);
        else {
            if (losses_) losses_->push_back({out.key, "the joints and shapes that bend it, since the rig was not kept first"});
            out.data.skin = {}, out.data.morphs.clear();
        }
    }
    const auto made = std::uint32_t(model_.meshes.size());
    out.key = key("mesh", out.name.c_str(), made);
    model_.meshes.push_back(std::move(out));
    return kept_[input].meshes[index] = made;
}

const content::RigPlace& ContentSink::keepRig(std::uint32_t input, const base::Affine& place) {
    const auto& from = model(input);
    auto& rig = kept_[input].rig;
    require(!rig, "input " + std::to_string(input + 1), "the rig was kept before");
    return rig.emplace(content::joinRig(model_, from, place));
}

std::uint32_t ContentSink::keepModel(std::uint32_t input, const HaniyaNodeDesc& place) {
    const auto& from = model(input);
    const auto root = node(place);
    const auto first = std::int32_t(model_.nodes.size());
    auto& kept = kept_[input];
    if (!from.rig.empty() || !from.clips.empty()) {
        // Every place has a skeleton of its own, which meshes that bend belong to.
        kept.rig.reset();
        std::erase_if(kept.meshes, [&](const auto& mesh) { return from.meshes[mesh.first].data.bends(); });
        base::Affine at;
        for (auto n = std::int32_t(root); n >= 0; n = model_.nodes[std::size_t(n)].parent) at = model_.nodes[std::size_t(n)].local * at;
        keepRig(input, at);
    }
    for (const auto& each : from.nodes) {
        auto out = each;
        out.key = key("node", out.name.c_str(), model_.nodes.size());
        out.parent = each.parent < 0 ? std::int32_t(root) : first + each.parent;
        if (out.joint >= 0) out.joint += std::int32_t(kept.rig->joints);
        for (auto& mesh : out.meshes) mesh = keepMesh(input, mesh);
        model_.nodes.push_back(std::move(out));
    }
    return root;
}

void ContentSink::font(const HaniyaFontDesc& d) {
    require(!font_, "font", "only one font can be handed over");
    require(d.units_per_em > 0 && std::isfinite(d.units_per_em), "font", "units_per_em must be positive");
    // Fonts hold whole numbers, so that small or uneven units become many small ones.
    const float unit = d.units_per_em >= 1000 && d.units_per_em <= 16384 && d.units_per_em == std::floor(d.units_per_em) ? 1.f : 2048 / d.units_per_em;
    const auto whole = [&](float v, const std::string& where) {
        require(std::abs(v * unit) <= INT16_MAX, where, "is larger than a font can say", ErrorCode::OutOfRange);
        return int(std::lround(v * unit));
    };
    importers::OutlineFont font;
    font.family = d.family ? d.family : name_;
    font.unitsPerEm = int(std::lround(d.units_per_em * unit));
    font.ascender = whole(d.ascender, "ascender"), font.descender = whole(d.descender, "descender");
    font.glyphs.emplace_back().advance = font.unitsPerEm / 2;
    for (std::uint32_t g = 0; g < d.glyph_count; ++g) {
        const auto& from = d.glyphs[g];
        const auto where = "glyphs/" + std::to_string(g);
        importers::OutlineGlyph glyph;
        glyph.advance = whole(from.advance, where);
        const auto* point = from.points;
        const auto* control = from.controls;
        for (std::uint32_t c = 0; c < from.contour_count; ++c) {
            auto& contour = glyph.contours.emplace_back();
            for (std::uint32_t i = 0; i < from.contours[c]; ++i, point += 2)
                contour.push_back({whole(point[0], where), whole(point[1], where), control && *control++});
        }
        if (from.picture) {
            const std::vector<float> values(from.picture, from.picture + std::size_t(from.picture_width) * from.picture_height);
            for (const auto& corners : importers::outline(values, from.picture_width, from.picture_height)) {
                auto& contour = glyph.contours.emplace_back();
                for (const auto& [x, y] : corners)
                    contour.push_back({whole(from.picture_x + x * from.picture_scale, where), whole(from.picture_y - y * from.picture_scale, where)});
            }
        }
        for (auto& contour : glyph.contours) contour.erase(std::unique(contour.begin(), contour.end()), contour.end());
        std::erase_if(glyph.contours, [](const auto& contour) { return contour.size() < 2; });
        if (from.character == HANIYA_NO_CHARACTER) {
            font.glyphs[0] = std::move(glyph);
            continue;
        }
        require(from.character <= 0x10FFFF, where, "is no character");
        require(font.characters.emplace(from.character, std::uint32_t(font.glyphs.size())).second, where, "is the second glyph of its character");
        font.glyphs.push_back(std::move(glyph));
    }
    for (std::uint32_t i = 0; i < d.kerning_count; ++i) {
        const auto& pair = d.kernings[i];
        const auto a = font.characters.find(pair.first), b = font.characters.find(pair.second);
        const auto where = "kernings/" + std::to_string(i);
        require(a != font.characters.end() && b != font.characters.end(), where, "names a character without a glyph");
        font.kerning[{a->second, b->second}] = whole(pair.amount, where);
    }
    const auto file = importers::write(font);
    afford(double(file.size()));
    font_ = std::get<content::FontAsset>(decoded(assets::Kind::Font, "font", file.data(), file.size(), {}));
    font_->sourceFormat = name_;
}
}
