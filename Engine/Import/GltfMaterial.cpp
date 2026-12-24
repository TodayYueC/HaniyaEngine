#include "GltfMaterial.hpp"
#include "ImageParts.hpp"
#include <algorithm>
#include <set>

namespace haniya::importers {
namespace {
void sample(render::TextureData& t, const cgltf_sampler& s, const std::string& where, std::vector<Loss>& losses) {
    const auto wrap = [](cgltf_wrap_mode mode) {
        return mode == cgltf_wrap_mode_clamp_to_edge ? render::Wrap::Clamp : mode == cgltf_wrap_mode_mirrored_repeat ? render::Wrap::Mirror : render::Wrap::Repeat;
    };
    t.wrap = wrap(s.wrap_s);
    if (s.wrap_t != s.wrap_s) t.wrapV = wrap(s.wrap_t);
    const bool blocky = s.min_filter == cgltf_filter_type_nearest || s.min_filter == cgltf_filter_type_nearest_mipmap_nearest || s.min_filter == cgltf_filter_type_nearest_mipmap_linear;
    if (s.mag_filter == cgltf_filter_type_nearest) t.filter = blocky ? render::Filter::Nearest : render::Filter::Crisp;
    else if (!s.mag_filter && blocky) t.filter = render::Filter::Nearest;
    else if (s.mag_filter && blocky) losses.push_back({where, "is smooth close up and blocky far away; it is smooth at every distance here"});
}
}

const cgltf_image& GltfMaterials::picture(const cgltf_texture& texture, const std::string& where) const {
    // Pictures that only some programs read come first: they are smaller, and the other one is there for the rest.
    if (texture.basisu_image) return *texture.basisu_image;
    if (texture.webp_image) return *texture.webp_image;
    for (const auto& e : std::span(texture.extensions, texture.extensions_count)) {
        if (std::string_view(e.name) != "MSFT_texture_dds") continue;
        const auto json = Json::parse(e.data, nullptr, false);
        const auto it = json.find("source");
        require(json.is_object() && it != json.end() && it->is_number_unsigned() && it->get<std::size_t>() < data->images_count, where, "names an image that does not exist");
        return data->images[it->get<std::size_t>()];
    }
    require(texture.image != nullptr, where, "the texture has no image in a supported format", ErrorCode::Unsupported);
    return *texture.image;
}

ImageAsset GltfMaterials::load(const cgltf_texture& texture, Usage usage, const std::string& where) {
    const auto& from = picture(texture, where);
    const auto field = "images/" + std::to_string(&from - data->images);
    const auto file = data.image(from);
    auto one = settings_;
    one.usage = usage;
    auto decoded = readEmbedded(source_, file.path, file.bytes, field, one, losses_);
    auto own = ownExtras(from.extras.data);
    if (own && !ours_) own->erase("pixels");
    if (own) applyImage(*own, field, decoded, [&](std::size_t view) { return data.view(view, field); });
    else if (texture.sampler) sample(decoded.texture, *texture.sampler, where, losses_);
    else decoded.texture.wrap = render::Wrap::Repeat;
    spend_(field, double(decoded.texture.bytes()));
    return decoded;
}

// Whether to go on without a picture that is not in the project.
bool GltfMaterials::gone(const cgltf_texture& texture, const std::string& where) {
    if (!settings_.skipMissing) return false;
    try {
        (void)data.image(picture(texture, where));
        return false;
    } catch (const Error& error) {
        if (error.code != ErrorCode::MissingInput) throw;
        losses_.push_back({where, "the picture is missing and left out: " + error.message});
        return true;
    }
}

std::uint32_t GltfMaterials::image(const cgltf_texture& texture, Usage usage, const std::string& where) {
    const auto [it, added] = images_.emplace(std::pair{&texture, usage}, std::uint32_t(model_.images.size()));
    if (added) model_.images.push_back(load(texture, usage, where));
    return it->second;
}

void GltfMaterials::texture(MaterialAsset& mat, const cgltf_texture_view& view, std::string role, Usage usage, std::string channels) {
    if (view.texture && !gone(*view.texture, mat.key + "/" + role)) bind(mat, view, image(*view.texture, usage, mat.key + "/" + role), std::move(role), std::move(channels));
}

void GltfMaterials::bind(MaterialAsset& mat, const cgltf_texture_view& view, std::uint32_t image, std::string role, std::string channels) {
    render::TextureUv uv;
    uv.set = std::uint32_t(view.texcoord);
    if (view.has_transform) {
        const auto& t = view.transform;
        uv.offset = {t.offset[0], t.offset[1]};
        uv.scale = {t.scale[0], t.scale[1]};
        uv.rotation = t.rotation;
        if (t.has_texcoord) uv.set = std::uint32_t(t.texcoord);
    }
    if (uv != render::TextureUv{}) mat.data.uv[*materialTexture(role)] = uv;
    mat.textures.push_back({std::move(role), image, model_.images[image].usage, std::move(channels)});
}

// A file may have any number of sets of texture coordinates; one material reads two of them.
void GltfMaterials::chooseSets(MaterialAsset& mat) {
    std::array<int, 2> chosen{0, 1};
    const auto setOf = [&](const TextureSlot& slot) {
        const auto it = mat.data.uv.find(*materialTexture(slot.role));
        return it == mat.data.uv.end() ? 0 : int(it->second.set);
    };
    std::set<int> used;
    for (const auto& slot : mat.textures) used.insert(setOf(slot));
    if (!used.empty() && *used.rbegin() > 1) {
        chosen = {*used.begin(), used.size() > 1 ? *std::next(used.begin()) : -1};
        for (std::size_t i = mat.textures.size(); i-- > 0;) {
            const int set = setOf(mat.textures[i]);
            const auto role = *materialTexture(mat.textures[i].role);
            if (set != chosen[0] && set != chosen[1]) {
                losses_.push_back({mat.key + "/" + mat.textures[i].role, "TEXCOORD_" + std::to_string(set) + " is a third set of texture coordinates in one material, which reads two; the texture is left out"});
                mat.data.uv.erase(role);
                mat.textures.erase(mat.textures.begin() + std::ptrdiff_t(i));
            } else if (auto& uv = mat.data.uv[role]; uv.set = set == chosen[1] ? 1 : 0, uv == render::TextureUv{}) mat.data.uv.erase(role);
        }
    }
    sets_.push_back(chosen);
}

// KHR_materials_pbrSpecularGlossiness, which older files have: colour of the reflection instead of metalness.
void GltfMaterials::glossy(const cgltf_pbr_specular_glossiness& g, MaterialAsset& mat) {
    auto& out = mat.data;
    out.baseColor = {g.diffuse_factor[0], g.diffuse_factor[1], g.diffuse_factor[2], g.diffuse_factor[3]};
    out.metallic = 0;
    out.ior = 1000;  // Reflects everything, so that the colour below is what is left.
    out.specularColor = {g.specular_factor[0], g.specular_factor[1], g.specular_factor[2]};
    out.roughness = 1 - g.glossiness_factor;
    texture(mat, g.diffuse_texture, "baseColor", Usage::Color, "rgba");
    const auto& view = g.specular_glossiness_texture;
    if (!view.texture || gone(*view.texture, mat.key + "/specularGlossiness")) return;
    texture(mat, view, "specularColor", Usage::Color, "rgb");
    // Roughness is 1 - gloss * factor: the inverted picture where the factor is 1, and otherwise worked out here.
    auto gloss = load(*view.texture, Usage::Data, mat.key + "/specularGlossiness");
    auto rough = combine({Channel{}, Channel{&gloss, 3, true}, Channel{}, Channel{}}, Usage::Data, settings_);
    if (g.glossiness_factor != 1 && render::bytesPerTexel(rough.texture.format) == 4)
        for (std::size_t i = 1; i < rough.texture.pixels.size(); i += 4)
            rough.texture.pixels[i] = std::uint8_t(255.5f - float(255 - rough.texture.pixels[i]) * g.glossiness_factor);
    out.roughness = 1;
    spend_(mat.key, double(rough.texture.bytes()));
    model_.images.push_back(std::move(rough));
    bind(mat, view, std::uint32_t(model_.images.size() - 1), "metallicRoughness", "g:roughness b:metallic");
}

void GltfMaterials::one(const cgltf_material& m, MaterialAsset& mat) {
    auto& out = mat.data;
    const auto& p = m.pbr_metallic_roughness;
    out.doubleSided = m.double_sided;
    out.unlit = m.unlit;
    const float strength = m.has_emissive_strength ? m.emissive_strength.emissive_strength : 1;
    out.emissive = {m.emissive_factor[0] * strength, m.emissive_factor[1] * strength, m.emissive_factor[2] * strength};
    out.cutoff = m.alpha_cutoff;
    if (m.alpha_mode == cgltf_alpha_mode_mask) out.alpha = render::AlphaMode::Mask;
    if (m.alpha_mode == cgltf_alpha_mode_blend) out.alpha = render::AlphaMode::Blend;
    if (m.has_pbr_specular_glossiness) glossy(m.pbr_specular_glossiness, mat);
    else {
        out.metallic = 1;
        if (m.has_pbr_metallic_roughness) {
            const auto& c = p.base_color_factor;
            out.baseColor = {c[0], c[1], c[2], c[3]};
            out.metallic = p.metallic_factor;
            out.roughness = p.roughness_factor;
        }
        texture(mat, p.base_color_texture, "baseColor", Usage::Color, "rgba");
        texture(mat, p.metallic_roughness_texture, "metallicRoughness", Usage::Data, "g:roughness b:metallic");
        if (m.has_ior) out.ior = m.ior.ior == 0 ? 1000 : m.ior.ior;  // 0 stands for a perfect mirror.
        if (m.has_specular) {
            const auto& s = m.specular;
            out.specular = s.specular_factor;
            out.specularColor = {s.specular_color_factor[0], s.specular_color_factor[1], s.specular_color_factor[2]};
            texture(mat, s.specular_texture, "specular", Usage::Data, "a");
            texture(mat, s.specular_color_texture, "specularColor", Usage::Color, "rgb");
        }
    }
    texture(mat, m.normal_texture, "normal", Usage::Normal, "rgb");
    if (m.normal_texture.texture) out.normalScale = m.normal_texture.scale;
    texture(mat, m.occlusion_texture, "occlusion", Usage::Data, "r");
    if (m.occlusion_texture.texture) out.occlusionStrength = m.occlusion_texture.scale;
    texture(mat, m.emissive_texture, "emissive", Usage::Color, "rgb");
    if (m.has_clearcoat) {
        const auto& c = m.clearcoat;
        out.clearcoat = c.clearcoat_factor;
        out.clearcoatRoughness = c.clearcoat_roughness_factor;
        texture(mat, c.clearcoat_texture, "clearcoat", Usage::Data, "r");
        texture(mat, c.clearcoat_roughness_texture, "clearcoatRoughness", Usage::Data, "g");
        texture(mat, c.clearcoat_normal_texture, "clearcoatNormal", Usage::Normal, "rgb");
        if (c.clearcoat_normal_texture.texture) out.clearcoatNormalScale = c.clearcoat_normal_texture.scale;
    }
    if (m.has_sheen) {
        const auto& s = m.sheen;
        out.sheenColor = {s.sheen_color_factor[0], s.sheen_color_factor[1], s.sheen_color_factor[2]};
        out.sheenRoughness = s.sheen_roughness_factor;
        texture(mat, s.sheen_color_texture, "sheenColor", Usage::Color, "rgb");
        texture(mat, s.sheen_roughness_texture, "sheenRoughness", Usage::Data, "a");
    }
    if (m.has_anisotropy) {
        out.anisotropy = m.anisotropy.anisotropy_strength;
        out.anisotropyRotation = m.anisotropy.anisotropy_rotation;
        texture(mat, m.anisotropy.anisotropy_texture, "anisotropy", Usage::Data, "rg:direction b:strength");
    }
    if (m.has_iridescence) {
        const auto& f = m.iridescence;
        out.iridescence = f.iridescence_factor;
        out.iridescenceIor = f.iridescence_ior;
        out.iridescenceThickness = {f.iridescence_thickness_min, f.iridescence_thickness_max};
        texture(mat, f.iridescence_texture, "iridescence", Usage::Data, "r");
        texture(mat, f.iridescence_thickness_texture, "iridescenceThickness", Usage::Data, "g");
    }
}

void GltfMaterials::read() {
    for (std::size_t i = 0; i < data->materials_count; ++i) {
        const auto& m = data->materials[i];
        MaterialAsset mat;
        mat.key = data.key("material", i);
        if (m.name) mat.name = m.name;
        one(m, mat);
        chooseSets(mat);
        auto own = ownExtras(m.extras.data);
        if (own && !ours_ && own->erase("textures")) losses_.push_back({mat.key, "another program saved the file, so the textures of its shader " + own->value("shader", "") + " are not known any more"});
        if (own) applyMaterial(*own, mat.key, mat, [&](std::size_t texture) {
            if (texture >= data->textures_count) fail(ErrorCode::OutOfRange, mat.key, "texture " + std::to_string(texture) + " does not exist");
            const auto at = image(data->textures[texture], Usage::Data, mat.key);
            return std::pair{at, model_.images[at].usage};
        });
        model_.materials.push_back(std::move(mat));
    }
}
}
