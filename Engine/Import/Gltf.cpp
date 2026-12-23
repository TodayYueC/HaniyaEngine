// glTF 2.0 and GLB to normalized models: hierarchy, every PBR texture slot, all primitive modes,
// instancing and the common material extensions. Skins and animations are imported at rest (M4-C).
#include "Extras.hpp"
#include "GltfMesh.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace haniya::importers {
namespace {
constexpr std::string_view understood[] = {
    "KHR_materials_unlit", "KHR_materials_emissive_strength", "KHR_materials_ior", "KHR_materials_specular", "KHR_materials_clearcoat",
    "KHR_texture_transform", "KHR_mesh_quantization", "EXT_mesh_gpu_instancing"};

struct Builder {
    GltfData& data;
    const Source& source;
    const Settings& settings;
    std::vector<Loss>& losses;
    ModelAsset model{};
    std::map<std::pair<const cgltf_texture*, Usage>, std::uint32_t> images{};
    std::vector<std::vector<std::uint32_t>> parts{};
    bool ours = false;  // Written by writeGlb and by nobody since, so what the engine says about its parts holds.
    double used = 0;    // Bytes decoded so far.
    std::optional<std::uint32_t> fallback{};

    void spend(const std::string& where, double bytes) {
        afford(settings, where, used + bytes);
        used += bytes;
    }

    void extensions() {
        ours = data->asset.generator && data->asset.generator == std::string_view(generator);
        const auto known = [](const char* name) { return std::find(std::begin(understood), std::end(understood), std::string_view(name)) != std::end(understood); };
        for (auto name : std::span(data->extensions_required, data->extensions_required_count))
            if (!known(name)) fail(ErrorCode::Unsupported, "extensionsRequired", std::string(name) + " is required by the file but not supported");
        // The engine's own lights and cameras come from what it wrote beside them.
        const auto own = [&](auto has) { return std::size_t(std::count_if(data->nodes, data->nodes + data->nodes_count, [&](const cgltf_node& n) { return has(n) && ownExtras(n.extras.data); })); };
        const bool lights = data->lights_count > own([](const cgltf_node& n) { return n.light != nullptr; });
        const auto cameras = data->cameras_count - std::min(data->cameras_count, own([](const cgltf_node& n) { return n.camera != nullptr; }));
        for (auto name : std::span(data->extensions_used, data->extensions_used_count))
            if (!known(name) && (lights || std::string_view(name) != "KHR_lights_punctual")) losses.push_back({"extensionsUsed", "optional extension not used: " + std::string(name)});
        if (data->animations_count)
            losses.push_back({"animations", std::to_string(data->animations_count) + " animation(s) left out; the model is imported at rest (planned for M4-C)"});
        if (cameras) losses.push_back({"cameras", std::to_string(cameras) + " camera(s) left out (planned for M3-G)"});
        if (data->skins_count) losses.push_back({"skins", "skinning left out; meshes keep their rest pose (planned for M4-C)"});
    }

    std::uint32_t image(const cgltf_texture& texture, Usage usage, const std::string& where) {
        const auto [it, added] = images.emplace(std::pair{&texture, usage}, std::uint32_t(model.images.size()));
        if (!added) return it->second;
        require(texture.image != nullptr, where, "the texture has no image in a supported format", ErrorCode::Unsupported);
        const auto field = "images/" + std::to_string(texture.image - data->images);
        const auto file = data.image(*texture.image);
        auto one = settings;
        one.usage = usage;
        one.limit.bytes -= std::min(one.limit.bytes, std::size_t(used));
        auto decoded = readEmbedded(source, file.path, file.bytes, field, one, losses);
        auto& t = decoded.texture;
        auto own = ownExtras(texture.image->extras.data);
        if (own && !ours) own->erase("pixels");
        if (own) applyImage(*own, field, decoded, [&](std::size_t view) { return data.view(view, field); });
        spend(field, double(t.bytes()));
        if (own) {
        } else if (const auto* s = texture.sampler) {
            const auto wrap = [](cgltf_wrap_mode mode) {
                return mode == cgltf_wrap_mode_clamp_to_edge ? render::Wrap::Clamp : mode == cgltf_wrap_mode_mirrored_repeat ? render::Wrap::Mirror : render::Wrap::Repeat;
            };
            t.wrap = wrap(s->wrap_s);
            if (s->wrap_t != s->wrap_s) t.wrapV = wrap(s->wrap_t);
            const bool blocky = s->min_filter == cgltf_filter_type_nearest || s->min_filter == cgltf_filter_type_nearest_mipmap_nearest ||
                                s->min_filter == cgltf_filter_type_nearest_mipmap_linear;
            if (s->mag_filter == cgltf_filter_type_nearest || (!s->mag_filter && blocky)) t.filter = render::Filter::Nearest;
            if (s->mag_filter && s->min_filter && blocky != (s->mag_filter == cgltf_filter_type_nearest))
                losses.push_back({where, "one filter is used for both magnification and minification"});
        } else {
            t.wrap = render::Wrap::Repeat;
        }
        model.images.push_back(std::move(decoded));
        return it->second;
    }

    void texture(MaterialAsset& mat, const cgltf_texture_view& view, std::string role, Usage usage, std::string channels) {
        if (!view.texture) return;
        const auto index = image(*view.texture, usage, mat.key + "/" + role);
        render::TextureUv uv;
        uv.set = std::uint32_t(view.texcoord);
        if (view.has_transform) {
            const auto& t = view.transform;
            uv.offset = {t.offset[0], t.offset[1]};
            uv.scale = {t.scale[0], t.scale[1]};
            uv.rotation = t.rotation;
            if (t.has_texcoord) uv.set = std::uint32_t(t.texcoord);
        }
        if (uv.set > 1) {
            losses.push_back({mat.key + "/" + role, "TEXCOORD_" + std::to_string(uv.set) + " is not read (sets 0 and 1 are); the texture is left out"});
            return;
        }
        if (uv != render::TextureUv{}) mat.data.uv[*materialTexture(role)] = uv;
        mat.textures.push_back({std::move(role), index, usage, std::move(channels)});
    }

    void materials() {
        for (std::size_t i = 0; i < data->materials_count; ++i) {
            const auto& m = data->materials[i];
            MaterialAsset mat;
            mat.key = data.key("material", i);
            if (m.name) mat.name = m.name;
            auto& out = mat.data;
            const auto& p = m.pbr_metallic_roughness;
            if (m.has_pbr_metallic_roughness) {
                const auto& c = p.base_color_factor;
                out.baseColor = {c[0], c[1], c[2], c[3]};
                out.metallic = p.metallic_factor;
                out.roughness = p.roughness_factor;
            } else out.metallic = 1;
            out.doubleSided = m.double_sided;
            out.unlit = m.unlit;
            const float strength = m.has_emissive_strength ? m.emissive_strength.emissive_strength : 1;
            out.emissive = {m.emissive_factor[0] * strength, m.emissive_factor[1] * strength, m.emissive_factor[2] * strength};
            out.cutoff = m.alpha_cutoff;
            if (m.alpha_mode == cgltf_alpha_mode_mask) out.alpha = render::AlphaMode::Mask;
            if (m.alpha_mode == cgltf_alpha_mode_blend) out.alpha = render::AlphaMode::Blend;
            texture(mat, p.base_color_texture, "baseColor", Usage::Color, "rgba");
            texture(mat, m.normal_texture, "normal", Usage::Normal, "rgb");
            if (m.normal_texture.texture) out.normalScale = m.normal_texture.scale;
            texture(mat, p.metallic_roughness_texture, "metallicRoughness", Usage::Data, "g:roughness b:metallic");
            texture(mat, m.occlusion_texture, "occlusion", Usage::Data, "r");
            if (m.occlusion_texture.texture) out.occlusionStrength = m.occlusion_texture.scale;
            texture(mat, m.emissive_texture, "emissive", Usage::Color, "rgb");
            if (m.has_ior) out.ior = m.ior.ior;
            if (m.has_specular) {
                const auto& s = m.specular;
                out.specular = s.specular_factor;
                out.specularColor = {s.specular_color_factor[0], s.specular_color_factor[1], s.specular_color_factor[2]};
                texture(mat, s.specular_texture, "specular", Usage::Data, "a");
                texture(mat, s.specular_color_texture, "specularColor", Usage::Color, "rgb");
            }
            if (m.has_clearcoat) {
                const auto& c = m.clearcoat;
                out.clearcoat = c.clearcoat_factor;
                out.clearcoatRoughness = c.clearcoat_roughness_factor;
                texture(mat, c.clearcoat_texture, "clearcoat", Usage::Data, "r");
                texture(mat, c.clearcoat_roughness_texture, "clearcoatRoughness", Usage::Data, "g");
                texture(mat, c.clearcoat_normal_texture, "clearcoatNormal", Usage::Normal, "rgb");
                if (c.clearcoat_normal_texture.texture) out.clearcoatNormalScale = c.clearcoat_normal_texture.scale;
            }
            auto own = ownExtras(m.extras.data);
            if (own && !ours && own->erase("textures")) losses.push_back({mat.key, "another program saved the file, so the textures of its shader " + own->value("shader", "") + " are not known any more"});
            if (own) applyMaterial(*own, mat.key, mat, [&](std::size_t texture) {
                if (texture >= data->textures_count) fail(ErrorCode::OutOfRange, mat.key, "texture " + std::to_string(texture) + " does not exist");
                const auto at = image(data->textures[texture], Usage::Data, mat.key);
                return std::pair{at, model.images[at].usage};
            });
            model.materials.push_back(std::move(mat));
        }
    }

    std::uint32_t plain(bool unlit) {
        auto& slot = unlit ? flat : fallback;
        if (!slot) {
            slot = std::uint32_t(model.materials.size());
            MaterialAsset mat;
            mat.key = unlit ? "defaultMaterial/unlit" : "defaultMaterial";
            mat.data.metallic = 1;
            mat.data.unlit = unlit;
            model.materials.push_back(std::move(mat));
        }
        return *slot;
    }
    std::optional<std::uint32_t> flat{};
    std::map<std::uint32_t, std::uint32_t> flattened{};  // Materials of lines and points without normals.

    void mesh(std::size_t index) {
        const auto& src = data->meshes[index];
        const auto key = data.key("mesh", index);
        require(src.primitives_count > 0, key, "empty mesh");
        // cgltf keeps no text of the extras of meshes, only where it is.
        if (const auto own = ours && src.extras.end_offset ? ownExtras(std::string(data->json + src.extras.start_offset, data->json + src.extras.end_offset).c_str()) : std::nullopt) return ownMesh(src, *own, key, index);
        for (std::size_t j = 0; j < src.primitives_count; ++j) {
            const auto& p = src.primitives[j];
            MeshAsset part;
            part.key = j ? key + "/primitive/" + std::to_string(j) : key;
            if (src.name) part.name = src.name;
            const bool lit = readPrimitive(data, p, part.key, [this](const std::string& where, double bytes) { spend(where, bytes); }, losses, part.data);
            const auto& mesh = part.data;
            auto slot = p.material ? std::uint32_t(p.material - data->materials) : plain(!lit);
            if (p.material && !lit && !model.materials[slot].data.unlit) {
                // glTF draws lines and points without normals in their plain colour.
                const auto [it, added] = flattened.emplace(slot, std::uint32_t(model.materials.size()));
                if (added) {
                    auto copy = model.materials[slot];
                    copy.key += "/unlit";
                    copy.data.unlit = true;
                    model.materials.push_back(std::move(copy));
                }
                slot = it->second;
            }
            part.materials.push_back(slot);
            for (const auto& bound : model.materials[slot].textures) {
                const auto uv = model.materials[slot].data.uv.find(*materialTexture(bound.role));
                const bool second = uv != model.materials[slot].data.uv.end() && uv->second.set == 1;
                if ((second ? mesh.uvs1 : mesh.uvs).empty())
                    fail(ErrorCode::Corrupt, part.key, "the material's " + bound.role + " texture needs TEXCOORD_" + (second ? "1" : "0"));
            }
            parts[index].push_back(std::uint32_t(model.meshes.size()));
            model.meshes.push_back(std::move(part));
        }
    }

    // A mesh the engine wrote: the parts of a node, each with its submeshes and vertices as they were.
    void ownMesh(const cgltf_mesh& src, const Json& own, const std::string& key, std::size_t index) {
        const auto list = own.find("parts");
        require(list != own.end() && list->is_array(), key + "/extras/haniya/parts", "expected an array");
        std::size_t next = 0;
        for (std::size_t j = 0; j < list->size(); ++j) {
            MeshAsset part;
            part.key = j ? key + "/primitive/" + std::to_string(j) : key;
            if (src.name) part.name = src.name;
            const auto extras = meshFrom((*list)[j], key);
            const auto count = std::max<std::size_t>(extras.slots.size(), 1);
            require(count <= src.primitives_count - next, key + "/extras/haniya/parts", "names more primitives than there are");
            const auto primitives = std::span(src.primitives + next, count);
            next += count;
            readParts(data, primitives, extras, part.key, [this](const std::string& where, double bytes) { spend(where, bytes); }, losses, part.data);
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t slot = extras.slots.empty() ? 0 : extras.slots[i];
                require(slot < 65536 && primitives[i].material, part.key, "a primitive has no material");
                part.materials.resize(std::max(part.materials.size(), slot + 1), std::uint32_t(primitives[i].material - data->materials));
                part.materials[slot] = std::uint32_t(primitives[i].material - data->materials);
            }
            parts[index].push_back(std::uint32_t(model.meshes.size()));
            model.meshes.push_back(std::move(part));
        }
    }

    // EXT_mesh_gpu_instancing: one child per instance, sharing the node's meshes.
    void instances(const cgltf_node& n, const std::string& key, std::int32_t parent, const std::vector<std::uint32_t>& meshes) {
        std::vector<float> move, turn, size;
        std::size_t count = 0;
        for (const auto& a : std::span(n.mesh_gpu_instancing.attributes, n.mesh_gpu_instancing.attributes_count)) {
            const std::string_view name = a.name ? a.name : "";
            const auto where = key + "/instances/" + std::string(name);
            require(a.data && (!count || a.data->count == count), where, "instance attributes differ in length");
            count = a.data->count;
            if (name == "TRANSLATION") move = data.floats(*a.data, 3, where);
            else if (name == "ROTATION") turn = data.floats(*a.data, 4, where);
            else if (name == "SCALE") size = data.floats(*a.data, 3, where);
            else losses.push_back({where, "instance attribute is not used"});
        }
        spend(key, double(count) * sizeof(NodeAsset));
        for (std::size_t i = 0; i < count; ++i) {
            world::Transform t;
            if (!move.empty()) t.position = {move[i * 3], move[i * 3 + 1], move[i * 3 + 2]};
            if (!size.empty()) t.scale = {size[i * 3], size[i * 3 + 1], size[i * 3 + 2]};
            if (!turn.empty()) {
                const base::Quat q{turn[i * 4], turn[i * 4 + 1], turn[i * 4 + 2], turn[i * 4 + 3]};
                const float length = base::norm(q);
                if (length > 0) t.rotation = {q.x / length, q.y / length, q.z / length, q.w / length};
            }
            NodeAsset node;
            node.key = key + "/instance/" + std::to_string(i);
            node.parent = parent;
            node.local = t.matrix();
            node.meshes = meshes;
            model.nodes.push_back(std::move(node));
        }
    }

    void nodes() {
        std::vector<std::pair<const cgltf_node*, int>> todo;
        const auto* scene = data->scene ? data->scene : data->scenes_count ? data->scenes : nullptr;
        if (data->scenes_count > 1) losses.push_back({"scenes", "only the active scene is imported"});
        if (scene) {
            for (auto i = scene->nodes_count; i > 0; --i) todo.emplace_back(scene->nodes[i - 1], -1);
        } else {
            for (auto i = data->nodes_count; i > 0; --i)
                if (!data->nodes[i - 1].parent) todo.emplace_back(data->nodes + i - 1, -1);
        }
        std::vector<bool> seen(data->nodes_count);
        while (!todo.empty()) {
            auto [n, parent] = todo.back();
            todo.pop_back();
            const auto index = std::size_t(n - data->nodes);
            NodeAsset node;
            node.key = data.key("node", index);
            if (n->name) node.name = n->name;
            require(!seen[index], node.key, "node referenced more than once");
            seen[index] = true;
            if (const auto own = ownExtras(n->extras.data)) {
                node.object = objectFrom(*own, node.key, [&](std::size_t at) -> std::string {
                    if (!ours) {
                        losses.push_back({node.key, "another program saved the file, so a component does not know the object it named any more"});
                        return {};
                    }
                    if (at >= data->nodes_count) fail(ErrorCode::OutOfRange, node.key, "node " + std::to_string(at) + " does not exist");
                    return data.key("node", at);
                });
            }
            if (n->camera && !node.object) losses.push_back({node.key, "camera left out"});
            if (n->light && !node.object) losses.push_back({node.key, "light left out"});
            float matrix[16];
            cgltf_node_transform_local(n, matrix);
            require(matrix[3] == 0 && matrix[7] == 0 && matrix[11] == 0 && matrix[15] == 1 &&
                    !(n->has_matrix && (n->has_translation || n->has_rotation || n->has_scale)), node.key, "expected TRS or affine matrix");
            for (unsigned k = 0; k < 3; ++k) node.local.axis[k] = {matrix[4 * k], matrix[4 * k + 1], matrix[4 * k + 2]};
            node.local.origin = {matrix[12], matrix[13], matrix[14]};
            node.parent = parent;
            const auto self = std::int32_t(model.nodes.size());
            const auto key = node.key;
            const std::vector<std::uint32_t> meshes = n->mesh ? parts[std::size_t(n->mesh - data->meshes)] : std::vector<std::uint32_t>{};
            if (!n->has_mesh_gpu_instancing) node.meshes = meshes;
            for (auto i = n->children_count; i > 0; --i) todo.emplace_back(n->children[i - 1], self);
            model.nodes.push_back(std::move(node));
            if (n->has_mesh_gpu_instancing && !meshes.empty()) instances(*n, key, self, meshes);
        }
    }
};
}

ModelAsset readGltf(const Source& source, bool binary, const assets::Scan& scan, const Settings& settings, std::vector<Loss>& losses) {
    GltfData data(source, binary, scan, settings);
    Builder builder{data, source, settings, losses};
    builder.parts.resize(data->meshes_count);
    builder.extensions();
    builder.materials();
    for (std::size_t i = 0; i < data->meshes_count; ++i) builder.mesh(i);
    builder.nodes();
    if (auto error = normalize(builder.model, settings.scale, settings.origin)) throw *error;
    return std::move(builder.model);
}
}
