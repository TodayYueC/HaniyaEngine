#include "GltfData.hpp"
#include <algorithm>
#include <cstring>

namespace haniya::importers {
namespace {
std::string at(const char* list, std::size_t i) { return std::string(list) + "/" + std::to_string(i); }

// What glTF allows in a data: URI: base64, or percent-encoded text.
std::string dataUri(std::string_view uri, const std::string& field) {
    const auto comma = uri.find(',');
    require(comma != uri.npos, field, "data URI without a comma");
    const auto head = uri.substr(0, comma), body = uri.substr(comma + 1);
    std::string out;
    if (!head.ends_with(";base64")) {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        for (std::size_t i = 0; i < body.size(); ++i) {
            if (body[i] != '%') {
                out += body[i];
                continue;
            }
            const int high = i + 2 < body.size() ? digit(body[i + 1]) : -1, low = i + 2 < body.size() ? digit(body[i + 2]) : -1;
            require(high >= 0 && low >= 0, field, "invalid percent escape");
            out += char(high * 16 + low);
            i += 2;
        }
        return out;
    }
    out.reserve(body.size() / 4 * 3);
    std::uint32_t bits = 0;
    int count = 0;
    for (const char c : body) {
        if (c == '=') break;
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                    : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
        require(v >= 0, field, "invalid base64 in data URI");
        bits = bits << 6 | std::uint32_t(v);
        if ((count += 6) >= 8) {
            count -= 8;
            out += char(bits >> count & 255);
        }
    }
    return out;
}
}

GltfData::GltfData(const Source& source, bool binary, const assets::Scan& scan, const Settings& settings)
    : source_(source), settings_(settings), data_(nullptr, cgltf_free) {
    cgltf_options options{};
    options.type = binary ? cgltf_file_type_glb : cgltf_file_type_gltf;
    cgltf_data* raw = nullptr;
    require(cgltf_parse(&options, source.bytes.data(), source.bytes.size(), &raw) == cgltf_result_success, "asset", "invalid glTF");
    data_.reset(raw);
    for (const auto& reference : scan.references) references_.emplace(reference.field, &reference);
    for (const auto& part : scan.subresources) keys_.emplace(std::pair{part.kind, std::size_t(part.index)}, part.key);
    auto& data = *data_;
    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        auto& b = data.buffers[i];
        const auto field = at("buffers", i);
        std::string path;
        if (b.uri) {
            const auto bytes = std::string_view(b.uri).starts_with("data:") ? keep(b.uri, field + "/uri") : external(field + "/uri", path);
            if (b.size > bytes.size())
                fail(ErrorCode::Corrupt, field, owner(field + "/uri") + (path.empty() ? "data URI" : path) + " has " + std::to_string(bytes.size()) +
                     " bytes, fewer than its byteLength " + std::to_string(b.size));
            b.data = const_cast<char*>(bytes.data());
        } else if (!i && data.bin && b.size <= data.bin_size) {
            b.data = const_cast<void*>(data.bin);
        } else {
            // Only what a program without the compression would read may be missing.
            const auto spare = std::any_of(b.extensions, b.extensions + b.extensions_count, [](const cgltf_extension& e) { return std::string_view(e.name).ends_with("_meshopt_compression"); });
            require(spare, field, "missing GLB binary data");
        }
        b.data_free_method = cgltf_data_free_method_none;
    }
    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        const auto& v = data.buffer_views[i];
        require(v.buffer && v.offset <= v.buffer->size && v.size <= v.buffer->size - v.offset, at("bufferViews", i), "view exceeds its buffer");
    }
    unpackViews();
    unpackDraco();
    for (std::size_t i = 0; i < data.accessors_count; ++i) check(data.accessors[i], at("accessors", i));
    if (cgltf_validate(&data) == cgltf_result_success) return;
    // cgltf does not say what is wrong. Name the usual mistakes before giving its answer.
    for (std::size_t m = 0; m < data.meshes_count; ++m)
        for (std::size_t k = 0; k < data.meshes[m].primitives_count; ++k) {
            const auto& p = data.meshes[m].primitives[k];
            const auto where = at("meshes", m) + "/primitives/" + std::to_string(k);
            if (!p.attributes_count) continue;
            const auto count = p.attributes[0].data->count;
            for (std::size_t i = 0; i < p.attributes_count; ++i)
                require(p.attributes[i].data->count == count, where + "/attributes/" + p.attributes[i].name, "has another number of vertices than the first attribute");
            if (!p.indices) continue;
            for (const auto index : indices(*p.indices, where + "/indices"))
                if (index >= count)
                    fail(ErrorCode::OutOfRange, where + "/indices", "index " + std::to_string(index) + " in a mesh of " + std::to_string(count) + " vertices");
        }
    fail(ErrorCode::Corrupt, "asset", "invalid glTF layout or hierarchy");
}

std::string_view GltfData::keep(const char* uri, const std::string& field) {
    auto it = embedded_.find(field);
    if (it == embedded_.end()) it = embedded_.emplace(field, dataUri(uri, field)).first;
    return it->second;
}

std::string_view GltfData::external(const std::string& field, std::string& path) const {
    const auto it = references_.find(field);
    require(it != references_.end(), field, "expected a local file or a data URI", ErrorCode::Unsupported);
    path = it->second->uri;
    const auto failed = [&](const Error& e) { fail(e.code, field, owner(field) + path + ": " + e.message); };
    auto resolved = assets::resolve(source_.path, path);
    if (auto* error = std::get_if<Error>(&resolved)) failed(*error);
    path = std::get<std::string>(resolved);
    auto bytes = source_.file(path);
    if (auto* error = std::get_if<Error>(&bytes)) failed(*error);
    return std::get<std::string_view>(bytes);
}

std::string GltfData::owner(const std::string& field) const {
    const auto& data = *data_;
    const auto matches = [&](const cgltf_buffer_view* v) { return v && v->buffer && field == at("buffers", std::size_t(v->buffer - data.buffers)) + "/uri"; };
    const auto uses = [&](const cgltf_texture_view& slot) {
        const auto* image = slot.texture ? slot.texture->image : nullptr;
        return image && (matches(image->buffer_view) || field == at("images", std::size_t(image - data.images)) + "/uri");
    };
    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        const auto& n = data.nodes[i];
        if (!n.mesh) continue;
        for (const auto& p : std::span(n.mesh->primitives, n.mesh->primitives_count)) {
            bool found = p.indices && matches(p.indices->buffer_view);
            for (const auto& a : std::span(p.attributes, p.attributes_count)) found |= a.data && matches(a.data->buffer_view);
            if (auto* m = p.material)
                found |= uses(m->normal_texture) || uses(m->emissive_texture) || uses(m->occlusion_texture) ||
                         uses(m->pbr_metallic_roughness.base_color_texture) || uses(m->pbr_metallic_roughness.metallic_roughness_texture);
            if (found) return "nodes/" + std::to_string(i) + (n.name ? " (" + std::string(n.name) + ")" : "") + ": ";
        }
    }
    return {};
}

void GltfData::check(const cgltf_accessor& a, const std::string& where) const {
    const auto unit = cgltf_component_size(a.component_type), width = cgltf_calc_size(a.type, a.component_type);
    require(unit && width && a.count, where, "invalid type or empty accessor");
    const auto fits = [&](const cgltf_buffer_view* v, std::size_t offset, std::size_t stride, std::size_t size, std::size_t count, std::size_t align) {
        require(v && stride >= size && offset % align == 0 && v->offset % align == 0 && stride % align == 0 && offset <= v->size &&
                size <= v->size - offset && count - 1 <= (v->size - offset - size) / stride, where, "invalid alignment, stride or length");
    };
    if (a.buffer_view) fits(a.buffer_view, a.offset, a.stride, width, a.count, unit);
    if (!a.is_sparse) return;  // Without a view and without sparse values an accessor is all zeros.
    const auto& s = a.sparse;
    const auto index = cgltf_component_size(s.indices_component_type);
    require(s.count && s.count <= a.count && (index == 1 || index == 2 || index == 4), where, "invalid sparse count or index type");
    fits(s.indices_buffer_view, s.indices_byte_offset, index, index, s.count, index);
    fits(s.values_buffer_view, s.values_byte_offset, width, width, s.count, unit);
    const auto* first = cgltf_buffer_view_data(s.indices_buffer_view) + s.indices_byte_offset;
    std::int64_t before = -1;
    for (std::size_t i = 0; i < s.count; ++i) {
        std::uint32_t value = 0;
        std::memcpy(&value, first + i * index, index);
        require(std::int64_t(value) > before && value < a.count, where, "sparse indices must increase and stay inside the accessor");
        before = value;
    }
}

std::vector<float> GltfData::floats(const cgltf_accessor& a, std::size_t width, const std::string& where) const {
    require(cgltf_num_components(a.type) == width, where, "unexpected accessor type");
    afford(settings_, where, double(a.count) * double(width) * 4);
    std::vector<float> out(a.count * width);
    // cgltf leaves the values of an accessor without a view untouched, and here they are zero.
    require(cgltf_accessor_unpack_floats(&a, out.data(), out.size()) == out.size(), where, "cannot read accessor");
    for (const float v : out) require(std::isfinite(v), where, "a value is not finite");
    return out;
}

std::vector<std::uint32_t> GltfData::indices(const cgltf_accessor& a, const std::string& where) const {
    const auto read = [](const std::uint8_t* from, cgltf_component_type type) {
        std::uint32_t value = 0;
        std::memcpy(&value, from, cgltf_component_size(type));
        return value;
    };
    require(a.type == cgltf_type_scalar && (a.component_type == cgltf_component_type_r_8u || a.component_type == cgltf_component_type_r_16u ||
                                            a.component_type == cgltf_component_type_r_32u), where, "indices must be unsigned integers");
    afford(settings_, where, double(a.count) * 4);
    std::vector<std::uint32_t> out(a.count);
    if (a.buffer_view) {
        const auto* from = cgltf_buffer_view_data(a.buffer_view) + a.offset;
        for (std::size_t i = 0; i < a.count; ++i) out[i] = read(from + i * a.stride, a.component_type);
    }
    if (a.is_sparse) {
        const auto& s = a.sparse;
        const auto* at = cgltf_buffer_view_data(s.indices_buffer_view) + s.indices_byte_offset;
        const auto* values = cgltf_buffer_view_data(s.values_buffer_view) + s.values_byte_offset;
        for (std::size_t i = 0; i < s.count; ++i)
            out[read(at + i * cgltf_component_size(s.indices_component_type), s.indices_component_type)] =
                read(values + i * cgltf_component_size(a.component_type), a.component_type);
    }
    return out;
}

GltfData::File GltfData::image(const cgltf_image& image) {
    const auto field = at("images", std::size_t(&image - data_->images));
    if (image.buffer_view)
        return {{}, {reinterpret_cast<const char*>(cgltf_buffer_view_data(image.buffer_view)), image.buffer_view->size}};
    require(image.uri != nullptr, field, "image without a uri or buffer view");
    if (std::string_view(image.uri).starts_with("data:")) return {{}, keep(image.uri, field + "/uri")};
    File file;
    file.bytes = external(field + "/uri", file.path);
    return file;
}

std::vector<std::uint8_t> GltfData::view(std::size_t index, const std::string& where) const {
    if (index >= data_->buffer_views_count) fail(ErrorCode::OutOfRange, where, "buffer view " + std::to_string(index) + " does not exist");
    const auto& v = data_->buffer_views[index];
    afford(settings_, where, double(v.size));
    const auto* from = cgltf_buffer_view_data(&v);
    return {from, from + v.size};
}

std::string GltfData::key(const char* kind, std::size_t index) const {
    const auto it = keys_.find({kind, index});
    require(it != keys_.end(), at(kind, index), "subresource index differs from the dependency scan");
    return it->second;
}
}
