// Materials of FBX: Lambert and Phong, and the physically based ones of Blender, Maya and 3ds Max, which ufbx knows by name.
#include "Fbx.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace haniya::formats::fbx {
std::string fileOf(const ufbx_texture& texture) {
    for (const auto* name : {&texture.relative_filename, &texture.filename, &texture.absolute_filename})
        if (name->length) return std::string(text(*name));
    return {};
}

Looks::Looks(const Source& source, const Settings& settings, std::vector<Loss>& losses, ModelAsset& model)
    : worn(model, losses), source_(source), losses_(losses), maps_(source, settings, losses, model) {}

std::optional<Map> Looks::map(const ufbx_material& m, const ufbx_material_map& from, const char* what) {
    const auto* texture = from.texture;
    if (!texture || !from.texture_enabled) return {};
    const auto where = "materials/" + std::string(text(m.name)) + "/" + what;
    if (texture->file_textures.count > 1) losses_.push_back({where, std::to_string(texture->file_textures.count) + " layered pictures; the lowest is used"});
    if (texture->type != UFBX_TEXTURE_FILE) texture = texture->file_textures.count ? texture->file_textures.data[0] : nullptr;
    if (!texture) {
        losses_.push_back({where, "a texture that the other program computes is left out; bake it to a picture there"});
        return {};
    }
    Map out;
    out.file = fileOf(*texture);
    out.where = where;
    out.places = placesOf(source_.path, out.file);
    if (const auto more = placesOf(source_.path, text(texture->absolute_filename)); out.places.empty()) out.places = more;
    const auto& content = texture->content.size || !texture->video ? texture->content : texture->video->content;
    out.embedded = {static_cast<const char*>(content.data), content.size};
    out.wrap = texture->wrap_u == UFBX_WRAP_CLAMP ? render::Wrap::Clamp : render::Wrap::Repeat;
    out.wrapV = texture->wrap_v == UFBX_WRAP_CLAMP ? render::Wrap::Clamp : render::Wrap::Repeat;
    if (texture->has_uv_transform) {
        const auto& t = texture->uv_to_texture;
        bool straight = true;
        out.uv = uvFrom(t.m00, t.m10, t.m01, t.m11, t.m03, t.m13, straight);
        if (!straight) losses_.push_back({where, "the shear of the texture is left out"});
    }
    if (!maps_.has(out)) return {};
    return out;
}

const Materials::Draft* Looks::of(const ufbx_material* material) {
    auto& draft = drafts_[material];
    if (!draft) {
        draft = std::make_unique<Materials::Draft>();
        draft->index = material ? material->typed_id : SIZE_MAX;
        if (material) {
            draft->asset.name = text(material->name);
            surface(*material, *draft);
        }
    }
    return draft.get();
}

void Looks::surface(const ufbx_material& m, Materials::Draft& draft) {
    auto& out = draft.asset;
    auto& d = out.data;
    const auto& p = m.pbr;
    const auto type = m.shader_type;
    const bool classic = type == UFBX_SHADER_FBX_LAMBERT || type == UFBX_SHADER_FBX_PHONG || type == UFBX_SHADER_UNKNOWN;
    // A picture that is connected to a property replaces its value, except where the material says that they multiply.
    const bool multiply = type == UFBX_SHADER_GLTF_MATERIAL;
    const auto number = [&](const ufbx_material_map& map, bool textured, double fallback) {
        return textured && !multiply ? 1.f : std::clamp(float(map.has_value ? map.value_real : fallback), 0.f, 1.f);
    };
    const auto lost = [&](const char* what) { losses_.push_back({"materials/" + std::string(text(m.name)), what}); };
    const auto reads = [&](const char* role, const ufbx_material_map& from) {
        if (from.texture) draft.sets[role] = text(from.texture->uv_set);
    };
    const auto color = [&](const ufbx_material_map& map, bool textured, base::Vec3 fallback) {
        if (textured && !multiply) return base::Vec3{1, 1, 1};
        if (!map.has_value) return fallback;
        const auto v = vec(map.value_vec3);
        return base::Vec3{std::max(0.f, v.x), std::max(0.f, v.y), std::max(0.f, v.z)};
    };

    const auto base = map(m, p.base_color, "base color");
    auto albedo = color(p.base_color, base.has_value(), {1, 1, 1});
    if (p.base_factor.has_value) albedo = albedo * std::max(0.f, float(p.base_factor.value_real));
    if (map(m, p.base_factor, "base weight")) lost("the picture of the base weight is not used");
    float opacity = 1;
    auto mask = map(m, p.opacity, "opacity");
    auto means = Mask::Opacity;
    const auto* masked = &p.opacity;
    if (classic) {
        // Transparency is a colour times a factor, and either may have the picture.
        const auto t = vec(p.transmission_color.value_vec3);
        const bool set = p.transmission_color.has_value || p.transmission_factor.has_value;
        const float factor = p.transmission_factor.has_value ? float(p.transmission_factor.value_real) : 1;
        masked = p.transmission_color.texture ? &p.transmission_color : &p.transmission_factor;
        mask = map(m, *masked, "transparency");
        means = Mask::Transparency;
        if (set && !mask) opacity = 1 - std::clamp(factor * (p.transmission_color.has_value ? (t.x + t.y + t.z) / 3 : 1), 0.f, 1.f);
    } else if (!mask && p.opacity.has_value) {
        const auto o = vec(p.opacity.value_vec3);
        opacity = std::clamp(p.opacity.value_components == 1 ? o.x : (o.x + o.y + o.z) / 3, 0.f, 1.f);
    }
    d.baseColor = {albedo.x, albedo.y, albedo.z, opacity};
    if (opacity < 1) d.alpha = render::AlphaMode::Blend;
    maps_.base(out, base ? &*base : nullptr, mask ? &*mask : nullptr, means);
    reads("baseColor", base ? p.base_color : *masked);

    const bool gloss = m.features.roughness_as_glossiness.enabled;
    const auto rough = map(m, gloss ? p.glossiness : p.roughness, "roughness"), metal = map(m, p.metalness, "metalness");
    d.roughness = number(p.roughness, rough.has_value(), 1);
    d.metallic = number(p.metalness, metal.has_value(), 0);
    maps_.roughness(out, rough ? &*rough : nullptr, metal ? &*metal : nullptr, gloss);
    reads("metallicRoughness", rough ? gloss ? p.glossiness : p.roughness : p.metalness);

    if (type == UFBX_SHADER_FBX_PHONG || (!classic && type != UFBX_SHADER_BLENDER_PHONG)) {
        const auto tint = color(p.specular_color, false, {1, 1, 1});
        const float most = std::max({tint.x, tint.y, tint.z});
        const float level = p.specular_factor.has_value ? std::max(0.f, float(p.specular_factor.value_real)) : 1;
        // Phong materials say one half for ordinary surfaces.
        d.specular = std::clamp(level * (classic ? most * 2 : 1), 0.f, 1.f);
        if (classic && most > 0) d.specularColor = tint * (1 / most);
        else if (!classic) d.specularColor = tint;
        if (const auto picture = map(m, p.specular_color, "specular color")) {
            maps_.bind(out, "specularColor", *picture, Usage::Color, "rgb");
            reads("specularColor", p.specular_color);
        }
        if (map(m, p.specular_factor, "specular weight")) lost("the picture of the specular weight is not used");
    }
    if (p.specular_ior.has_value && p.specular_ior.value_real >= 1) d.ior = float(p.specular_ior.value_real);

    const auto glow = map(m, p.emission_color, "emission");
    const float nits = type == UFBX_SHADER_OPENPBR_MATERIAL ? .001f : 1;  // This one speaks of candelas for each square meter.
    d.emissive = color(p.emission_color, glow.has_value(), {}) * (p.emission_factor.has_value || !glow ? std::max(0.f, float(p.emission_factor.value_real)) * nits : 1);
    if (glow) maps_.bind(out, "emissive", *glow, Usage::Color, "rgb"), reads("emissive", p.emission_color);
    if (const auto ao = map(m, p.ambient_occlusion, "ambient occlusion")) maps_.bind(out, "occlusion", *ao, Usage::Data, "r"), reads("occlusion", p.ambient_occlusion);

    const auto relief = [&](const ufbx_material_map& from, bool heights) {
        const auto picture = map(m, from, heights ? "bump" : "normal map");
        if (!picture) return false;
        const float strength = m.fbx.bump_factor.has_value ? float(m.fbx.bump_factor.value_real) : 1;
        heights ? maps_.bump(out, *picture, strength) : maps_.normal(out, *picture, strength);
        reads("normal", from);
        return true;
    };
    if (!relief(p.normal_map, false) && !relief(m.fbx.normal_map, false)) relief(m.fbx.bump, true);

    if (!classic) {
        const auto coat = map(m, p.coat_factor, "coat"), coatRough = map(m, p.coat_roughness, "coat roughness");
        d.clearcoat = number(p.coat_factor, coat.has_value(), 0);
        d.clearcoatRoughness = number(p.coat_roughness, coatRough.has_value(), 0);
        if (d.clearcoat > 0) {
            if (coat) maps_.bind(out, "clearcoat", *coat, Usage::Data, "r"), reads("clearcoat", p.coat_factor);
            if (coatRough) maps_.bind(out, "clearcoatRoughness", *coatRough, Usage::Data, "g"), reads("clearcoatRoughness", p.coat_roughness);
            if (const auto normal = map(m, p.coat_normal, "coat normal")) maps_.bind(out, "clearcoatNormal", *normal, Usage::Normal, "rgb"), reads("clearcoatNormal", p.coat_normal);
        }
        const auto level = [&](const ufbx_material_map& map, double fallback) { return std::clamp(float(map.has_value ? map.value_real : fallback), 0.f, 1.f); };
        const auto cloth = map(m, p.sheen_color, "sheen color");
        d.sheenColor = color(p.sheen_color, cloth.has_value(), {1, 1, 1}) * level(p.sheen_factor, type == UFBX_SHADER_GLTF_MATERIAL && m.features.sheen.enabled ? 1 : 0);
        d.sheenRoughness = level(p.sheen_roughness, .5);
        if (d.sheenColor != base::Vec3{} && cloth) maps_.bind(out, "sheenColor", *cloth, Usage::Color, "rgb"), reads("sheenColor", p.sheen_color);
        const bool max = type == UFBX_SHADER_3DS_MAX_PHYSICAL_MATERIAL;  // Where 1 stands for round highlights.
        d.anisotropy = max ? 1 - level(p.specular_anisotropy, 1) : level(p.specular_anisotropy, 0);
        d.anisotropyRotation = p.specular_rotation.has_value ? float(p.specular_rotation.value_real) * 2 * std::numbers::pi_v<float> : 0;
        d.iridescence = level(p.thin_film_factor, 0);
        if (p.thin_film_ior.has_value && p.thin_film_ior.value_real >= 1) d.iridescenceIor = float(p.thin_film_ior.value_real);
        if (p.thin_film_thickness.has_value) {
            const float nanometres = std::max(0.f, float(p.thin_film_thickness.value_real)) * (type == UFBX_SHADER_OPENPBR_MATERIAL ? 1000.f : 1.f);
            d.iridescenceThickness = {nanometres, nanometres};
            // Older materials have no strength, only a thickness that is 0 without a film.
            if (!p.thin_film_factor.has_value && nanometres > 0) d.iridescence = 1;
        }
        for (const auto* from : {&p.sheen_factor, &p.sheen_roughness, &p.specular_anisotropy, &p.specular_rotation, &p.thin_film_factor, &p.thin_film_thickness})
            if (map(m, *from, "sheen, anisotropy or thin film")) lost("the pictures of the strength of its sheen, anisotropy and thin film are not used");
        if (p.transmission_factor.has_value && p.transmission_factor.value_real > 0) lost("light that passes through it is left out (planned for M4-H)");
        if (p.subsurface_factor.has_value && p.subsurface_factor.value_real > 0) lost("scattering below the surface is left out (planned for M4-H)");
    }
    if (m.fbx.displacement.texture || p.displacement_map.texture) lost("displacement is left out");
    d.doubleSided = m.features.double_sided.enabled;
    d.unlit = m.features.unlit.enabled;
}
}
