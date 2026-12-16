#include "Readers.hpp"
#include <cgltf.h>
#include <memory>
#include <span>
#include <stdexcept>

namespace haniya::importers {
namespace {
using Files = std::map<std::string, std::string>;
void require(bool ok, const std::string& where, const char* why, ErrorCode code = ErrorCode::Corrupt) {
    if (!ok) throw Error{code, where, why};
}

std::string_view external(const Files& files, const std::string& field) {
    auto it = files.find(field);
    require(it != files.end(), field, "expected local file or embedded buffer view", ErrorCode::Unsupported);
    return it->second;
}

// Report the first node consuming an unavailable input. Do not expand shared meshes.
std::string owner(const cgltf_data& data, const assets::Reference& ref) {
    auto matches = [&](const cgltf_buffer_view* v) {
        return v && v->buffer && ref.field == "buffers/" + std::to_string(v->buffer - data.buffers) + "/uri";
    };
    auto uses = [&](const cgltf_texture_view& slot) {
        const auto* image = slot.texture ? slot.texture->image : nullptr;
        return image && (matches(image->buffer_view) ||
                         ref.field == "images/" + std::to_string(image - data.images) + "/uri");
    };
    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        const auto& n = data.nodes[i];
        if (!n.mesh) continue;
        for (const auto& p : std::span(n.mesh->primitives, n.mesh->primitives_count)) {
            bool found = p.indices && matches(p.indices->buffer_view);
            for (const auto& a : std::span(p.attributes, p.attributes_count))
                found |= a.data && matches(a.data->buffer_view);
            if (auto* m = p.material)
                found |= uses(m->normal_texture) || uses(m->emissive_texture) || uses(m->occlusion_texture) ||
                         uses(m->pbr_metallic_roughness.base_color_texture) || uses(m->pbr_metallic_roughness.metallic_roughness_texture);
            if (found) return "nodes/" + std::to_string(i) + (n.name ? " (" + std::string(n.name) + ")" : "") + ": ";
        }
    }
    return {};
}

Files inputs(assets::SourceRoot& root, std::string_view path, const assets::Scan& scan,
             const cgltf_data& data, std::vector<std::string>& dependencies) {
    Files files;
    std::uint64_t remaining = assets::SourceRoot::defaultLimit;
    for (const auto& ref : scan.references) {
        auto name = ref.uri;
        auto check = [&](auto result) {
            if (auto* e = std::get_if<Error>(&result))
                throw Error{e->code, ref.field, owner(data,ref) + name + ": " + e->message};
            return std::get<0>(std::move(result));
        };
        name = check(assets::resolve(path, name));
        const auto size = check(root.size(name));
        require(size <= remaining, ref.field, "external inputs exceed 256 MiB", ErrorCode::OutOfRange);
        auto bytes = check(root.read(name));
        if (bytes.size() != size || (ref.bytes && size < *ref.bytes))
            throw Error{ErrorCode::Corrupt, ref.field, owner(data,ref) + name + ": changed size or truncated input"};
        remaining -= size;
        files.emplace(ref.field, std::move(bytes));
        dependencies.push_back(name);
    }
    return files;
}

// The input strings outlive the document. No file access through cgltf.
void bindBuffers(cgltf_data& data, const Files& files) {
    require(data.nodes_count <= 65536, "nodes", "too many nodes", ErrorCode::OutOfRange);
    require(!data.animations_count && !data.skins_count, "asset", "static models only", ErrorCode::Unsupported);
    for (auto name : std::span(data.extensions_required, data.extensions_required_count))
        require(std::string_view(name) == "KHR_materials_unlit", "extensionsRequired", name, ErrorCode::Unsupported);
    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        auto& b = data.buffers[i];
        const auto field = "buffers/" + std::to_string(i);
        if (b.uri) {
            auto bytes = external(files, field + "/uri");
            require(b.size <= bytes.size(), field, "short buffer");
            b.data = const_cast<char*>(bytes.data());
        } else {
            require(!i && data.bin && b.size <= data.bin_size, field, "missing GLB binary data");
            b.data = const_cast<void*>(data.bin);
        }
        b.data_free_method = cgltf_data_free_method_none;
    }
    for (const auto& v : std::span(data.buffer_views, data.buffer_views_count)) {
        require(v.buffer && v.offset <= v.buffer->size && v.size <= v.buffer->size - v.offset,
                "bufferViews", "view exceeds buffer");
        require(!v.has_meshopt_compression, "bufferViews", "compressed view", ErrorCode::Unsupported);
    }
    for (const auto& a : std::span(data.accessors, data.accessors_count)) {
        require(a.buffer_view && !a.is_sparse, "accessors", "expected dense storage", ErrorCode::Unsupported);
        const auto& v = *a.buffer_view;
        const auto unit = cgltf_component_size(a.component_type), width = cgltf_calc_size(a.type, a.component_type);
        require(unit && width && a.count && a.stride >= width && a.stride % unit == 0 &&
                a.offset % unit == 0 && v.offset % unit == 0 && a.offset <= v.size &&
                width <= v.size - a.offset && a.count - 1 <= (v.size - a.offset - width) / a.stride,
                "accessors", "invalid alignment, stride or length");
    }
    require(cgltf_validate(&data) == cgltf_result_success, "asset", "invalid glTF layout or hierarchy");
}

struct Builder {
    const cgltf_data& data;
    const Files& files;
    std::vector<Loss>& losses;
    ModelAsset model;
    std::map<std::pair<std::string, std::size_t>, std::string> keys;
    std::map<std::pair<const cgltf_texture*, Usage>, std::uint32_t> images;
    std::vector<std::vector<std::uint32_t>> parts;
    std::size_t vertices = 0, indices = 0, pixels = 0;
    std::optional<std::uint32_t> fallback;

    Builder(const cgltf_data& d, const Files& f, const assets::Scan& scan, std::vector<Loss>& l)
        : data(d), files(f), losses(l), parts(d.meshes_count) {
        for (const auto& sub : scan.subresources) keys.emplace(std::pair{sub.kind, std::size_t(sub.index)}, sub.key);
    }

    void texture(MaterialAsset& mat, const cgltf_texture_view& view, std::string role, Usage usage, std::string channels) {
        if (!view.texture) return;
        const auto where = mat.key + "/" + role;
        const auto* image = view.texture->image;
        require(image && !view.texcoord && !view.has_transform, where, "expected untransformed UV0 and image", ErrorCode::Unsupported);
        auto [it, added] = images.emplace(std::pair{view.texture, usage}, std::uint32_t(model.images.size()));
        if (added) {
            const auto field = "images/" + std::to_string(image - data.images);
            std::string_view bytes;
            if (image->buffer_view) {
                const auto& v = *image->buffer_view;
                bytes = {static_cast<const char*>(v.buffer->data) + v.offset, v.size};
            } else bytes = external(files, field + "/uri");
            auto start = losses.size();
            auto result = png(bytes, usage, losses);
            if (auto* error = std::get_if<Error>(&result)) {
                error->path = field + "/" + error->path;
                throw *error;
            }
            for (; start < losses.size(); ++start) losses[start].where = field + "/" + losses[start].where;
            auto& decoded = std::get<ImageAsset>(result);
            auto& t = decoded.texture;
            pixels += t.pixels.size();
            require(pixels <= (256u << 20), field, "decoded images exceed 256 MiB", ErrorCode::OutOfRange);
            if (const auto* s = view.texture->sampler) {
                require(s->wrap_s == s->wrap_t && s->wrap_s != cgltf_wrap_mode_mirrored_repeat,
                        where, "unsupported wrapping", ErrorCode::Unsupported);
                t.wrap = s->wrap_s == cgltf_wrap_mode_clamp_to_edge ? render::Wrap::Clamp : render::Wrap::Repeat;
                if (s->mag_filter == cgltf_filter_type_nearest || (!s->mag_filter && s->min_filter == cgltf_filter_type_nearest))
                    t.filter = render::Filter::Nearest;
                if (s->min_filter > cgltf_filter_type_linear || (s->min_filter && s->mag_filter && s->min_filter != s->mag_filter))
                    losses.push_back({where, "sampler reduced to a single filter"});
            }
            model.images.push_back(std::move(decoded));
        }
        if (role != "normal" && role != "baseColor")
            losses.push_back({where, "channel retained in content but not bound by the render material"});
        if (view.scale != 1.f) losses.push_back({where, "texture scale not represented"});
        mat.textures.push_back({std::move(role), it->second, usage, std::move(channels), 0});
    }

    void materials() {
        for (auto name : std::span(data.extensions_used, data.extensions_used_count))
            if (std::string_view(name) != "KHR_materials_unlit")
                losses.push_back({"extensionsUsed", "optional extension not preserved: " + std::string(name)});
        for (std::size_t i = 0; i < data.materials_count; ++i) {
            const auto& m = data.materials[i];
            MaterialAsset mat;
            mat.key = keys.at({"material", i});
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
            out.emissive = {m.emissive_factor[0], m.emissive_factor[1], m.emissive_factor[2]};
            out.cutoff = m.alpha_cutoff;
            if (m.alpha_mode == cgltf_alpha_mode_mask) out.alpha = render::AlphaMode::Mask;
            if (m.alpha_mode == cgltf_alpha_mode_blend) out.alpha = render::AlphaMode::Blend;
            texture(mat, p.base_color_texture, "baseColor", Usage::Color, "rgba");
            texture(mat, m.normal_texture, "normal", Usage::Normal, "rgb");
            texture(mat, p.metallic_roughness_texture, "metallicRoughness", Usage::Data, "g:roughness b:metallic");
            texture(mat, m.occlusion_texture, "occlusion", Usage::Data, "r");
            texture(mat, m.emissive_texture, "emissive", Usage::Color, "rgb");
            model.materials.push_back(std::move(mat));
        }
    }

    void mesh(std::size_t index) {
        const auto& src = data.meshes[index];
        const auto& key = keys.at({"mesh", index});
        require(src.primitives_count > 0, key, "empty mesh");
        for (std::size_t j = 0; j < src.primitives_count; ++j) {
            const auto& p = src.primitives[j];
            MeshAsset part;
            part.key = j ? key + "/primitive/" + std::to_string(j) : key;
            if (src.name) part.name = src.name;
            require(p.type == cgltf_primitive_type_triangles && !p.targets_count && !p.has_draco_mesh_compression,
                    part.key, "only static triangles are supported", ErrorCode::Unsupported);
            const auto* positions = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
            require(positions && positions->type == cgltf_type_vec3, part.key, "missing VEC3 POSITION");
            const auto count = p.indices ? p.indices->count : positions->count;
            vertices += positions->count;
            indices += count;
            require(vertices <= 4000000 && indices <= 16000000, part.key, "geometry budget exceeded", ErrorCode::OutOfRange);
            auto& mesh = part.data;
            for (const auto& a : std::span(p.attributes, p.attributes_count)) {
                const auto* attr = a.data;
                const auto color = a.type == cgltf_attribute_type_color;
                const auto uv = a.type == cgltf_attribute_type_texcoord;
                if (a.index || !(color || uv || a.type == cgltf_attribute_type_position || a.type == cgltf_attribute_type_normal)) {
                    losses.push_back({part.key, "unused attribute " + std::string(a.name ? a.name : "")});
                    continue;
                }
                require(attr && attr->count == positions->count &&
                        (attr->type == (uv ? cgltf_type_vec2 : cgltf_type_vec3) || (color && attr->type == cgltf_type_vec4)),
                        part.key, "invalid attribute shape");
                for (std::size_t v = 0; v < attr->count; ++v) {
                    float value[4]{0,0,0,1};
                    require(cgltf_accessor_read_float(attr, v, value, 4), part.key, "invalid vertex");
                    if (uv) mesh.uvs.push_back({value[0],value[1]});
                    else if (color) mesh.colors.push_back({value[0],value[1],value[2],value[3]});
                    else (a.type == cgltf_attribute_type_position ? mesh.positions : mesh.normals)
                        .push_back({value[0],value[1],value[2]});
                }
            }
            mesh.indices.reserve(count);
            for (std::size_t k = 0; k < count; ++k) {
                const auto v = p.indices ? cgltf_accessor_read_index(p.indices, k) : k;
                require(v < positions->count, part.key, "index outside vertex array");
                mesh.indices.push_back(std::uint32_t(v));
            }
            if (mesh.normals.empty()) {
                if (auto error = render::computeNormals(mesh)) throw *error;
            }
            if (!p.material && !fallback) {
                fallback = std::uint32_t(model.materials.size());
                MaterialAsset mat;
                mat.key = "defaultMaterial";
                mat.data.metallic = 1;
                model.materials.push_back(std::move(mat));
            }
            part.materials.push_back(p.material ? std::uint32_t(p.material - data.materials) : *fallback);
            if (!model.materials[part.materials[0]].textures.empty())
                require(!mesh.uvs.empty(), part.key, "textured primitive is missing TEXCOORD_0");
            parts[index].push_back(std::uint32_t(model.meshes.size()));
            model.meshes.push_back(std::move(part));
        }
    }

    void nodes() {
        std::vector<std::pair<const cgltf_node*, int>> todo;
        const auto* scene = data.scene ? data.scene : data.scenes_count ? data.scenes : nullptr;
        if (data.scenes_count > 1) losses.push_back({"scenes", "only the active scene is imported"});
        if (scene) {
            for (auto i = scene->nodes_count; i > 0; --i) todo.emplace_back(scene->nodes[i-1], -1);
        } else {
            for (auto i = data.nodes_count; i > 0; --i)
                if (!data.nodes[i-1].parent) todo.emplace_back(data.nodes + i - 1, -1);
        }
        std::vector<bool> seen(data.nodes_count);
        while (!todo.empty()) {
            auto [n, parent] = todo.back();
            todo.pop_back();
            const auto index = std::size_t(n - data.nodes);
            NodeAsset node;
            node.key = keys.at({"node", index});
            if (n->name) node.name = n->name;
            require(!seen[index], node.key, "node referenced more than once");
            seen[index] = true;
            require(!n->skin && !n->has_mesh_gpu_instancing && !n->weights_count, node.key, "unsupported node data", ErrorCode::Unsupported);
            if (n->camera || n->light) losses.push_back({node.key, "camera or light component omitted"});
            float matrix[16];
            cgltf_node_transform_local(n, matrix);
            require(matrix[3] == 0 && matrix[7] == 0 && matrix[11] == 0 && matrix[15] == 1 &&
                    !(n->has_matrix && (n->has_translation || n->has_rotation || n->has_scale)), node.key, "expected TRS or affine matrix");
            for (unsigned k = 0; k < 3; ++k) node.local.axis[k] = {matrix[4*k],matrix[4*k+1],matrix[4*k+2]};
            node.local.origin = {matrix[12],matrix[13],matrix[14]};
            node.parent = parent;
            if (n->mesh) node.meshes = parts[std::size_t(n->mesh - data.meshes)];
            for (auto i = n->children_count; i > 0; --i) todo.emplace_back(n->children[i-1], int(model.nodes.size()));
            model.nodes.push_back(std::move(node));
        }
    }
};
}

Result<ModelAsset> gltf(assets::SourceRoot& root, std::string_view path, std::string_view bytes, const assets::Scan& scan,
                        const Settings& settings, std::vector<Loss>& losses, std::vector<std::string>& dependencies) try {
    cgltf_options options{};
    options.type = assets::extension(path) == ".glb" ? cgltf_file_type_glb : cgltf_file_type_gltf;
    cgltf_data* raw = nullptr;
    require(cgltf_parse(&options, bytes.data(), bytes.size(), &raw) == cgltf_result_success, "asset", "invalid glTF");
    Files files;
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    files = inputs(root, path, scan, *data, dependencies);
    bindBuffers(*data, files);
    Builder builder(*data, files, scan, losses);
    builder.materials();
    for (std::size_t i = 0; i < data->meshes_count; ++i) builder.mesh(i);
    builder.nodes();
    if (auto error = normalize(builder.model, settings.scale, settings.origin)) return *error;
    return std::move(builder.model);
} catch (const Error& error) {
    return error;
} catch (const std::out_of_range&) {
    return Error{ErrorCode::Corrupt, "asset", "subresource index differs from dependency scan"};
}
}
