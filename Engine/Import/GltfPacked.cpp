// Compressed data in glTF: EXT_meshopt_compression, KHR_meshopt_compression and KHR_draco_mesh_compression. Everything
// is unpacked before anything reads it, and accessors then point at plain values.
#include "GltfData.hpp"
#include <nlohmann/json.hpp>
#include <meshoptimizer.h>
#include <cstdlib>
#include <cstring>

namespace haniya::importers {
namespace {
struct Packed {
    const std::uint8_t* from{};
    std::size_t size = 0, stride = 0, count = 0;
    std::string mode, filter = "NONE";
};

// What cgltf keeps as text: the ratified name of the extension that it knows as EXT_meshopt_compression.
std::optional<Packed> ratified(const cgltf_data& data, const cgltf_buffer_view& view, const std::string& where) {
    for (const auto& e : std::span(view.extensions, view.extensions_count)) {
        if (std::string_view(e.name) != "KHR_meshopt_compression") continue;
        const auto json = nlohmann::json::parse(e.data, nullptr, false);
        const auto number = [&](const char* name, std::size_t otherwise) -> std::size_t {
            const auto it = json.find(name);
            return it != json.end() && it->is_number_unsigned() ? it->get<std::size_t>() : otherwise;
        };
        require(json.is_object(), where, "expected an object");
        const auto buffer = number("buffer", SIZE_MAX), offset = number("byteOffset", 0);
        Packed out;
        out.size = number("byteLength", 0), out.stride = number("byteStride", 0), out.count = number("count", 0);
        require(buffer < data.buffers_count && data.buffers[buffer].data, where, "names a buffer without data");
        require(offset <= data.buffers[buffer].size && out.size <= data.buffers[buffer].size - offset, where, "exceeds its buffer");
        out.from = static_cast<const std::uint8_t*>(data.buffers[buffer].data) + offset;
        if (const auto it = json.find("mode"); it != json.end() && it->is_string()) out.mode = *it;
        if (const auto it = json.find("filter"); it != json.end() && it->is_string()) out.filter = *it;
        return out;
    }
    return std::nullopt;
}

std::optional<Packed> packed(const cgltf_data& data, const cgltf_buffer_view& view, const std::string& where) {
    if (!view.has_meshopt_compression) return ratified(data, view, where);
    const auto& m = view.meshopt_compression;
    require(m.buffer && m.buffer->data, where, "names a buffer without data");
    require(m.offset <= m.buffer->size && m.size <= m.buffer->size - m.offset, where, "exceeds its buffer");
    static constexpr const char* modes[] = {"", "ATTRIBUTES", "TRIANGLES", "INDICES"};
    static constexpr const char* filters[] = {"NONE", "OCTAHEDRAL", "QUATERNION", "EXPONENTIAL"};
    return Packed{static_cast<const std::uint8_t*>(m.buffer->data) + m.offset, m.size, m.stride, m.count, modes[std::min<std::size_t>(m.mode, 3)], filters[std::min<std::size_t>(m.filter, 3)]};
}
}

void GltfData::unpackViews() {
    auto& data = *data_;
    double used = 0;
    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        auto& view = data.buffer_views[i];
        const auto where = "bufferViews/" + std::to_string(i) + "/meshopt";
        const auto p = packed(data, view, where);
        if (!p) {
            require(view.buffer->data != nullptr, "bufferViews/" + std::to_string(i), "its buffer has no data");
            continue;
        }
        const bool attributes = p->mode == "ATTRIBUTES", triangles = p->mode == "TRIANGLES";
        require(attributes || triangles || p->mode == "INDICES", where, "unknown compression mode");
        require(p->count > 0 && (attributes ? p->stride % 4 == 0 && p->stride > 0 && p->stride <= 256 : p->stride == 2 || p->stride == 4) && (!triangles || p->count % 3 == 0), where, "invalid stride or count");
        require(p->count <= SIZE_MAX / p->stride && p->count * p->stride == view.size, where, "does not fill its view");
        afford(settings_, where, used += double(view.size));
        view.data = std::malloc(view.size);  // cgltf_free releases it.
        if (!view.data) throw std::bad_alloc();
        const int failed = attributes ? meshopt_decodeVertexBuffer(view.data, p->count, p->stride, p->from, p->size)
                         : triangles  ? meshopt_decodeIndexBuffer(view.data, p->count, p->stride, p->from, p->size)
                                      : meshopt_decodeIndexSequence(view.data, p->count, p->stride, p->from, p->size);
        require(!failed, where, "the compressed data is damaged");
        const bool small = p->stride == 4 || p->stride == 8;
        if (p->filter == "NONE") continue;
        if (p->filter == "OCTAHEDRAL" && attributes && small) meshopt_decodeFilterOct(view.data, p->count, p->stride);
        else if (p->filter == "QUATERNION" && attributes && p->stride == 8) meshopt_decodeFilterQuat(view.data, p->count, p->stride);
        else if (p->filter == "EXPONENTIAL" && attributes) meshopt_decodeFilterExp(view.data, p->count, p->stride);
        else if (p->filter == "COLOR" && attributes && small) meshopt_decodeFilterColor(view.data, p->count, p->stride);
        else fail(ErrorCode::Corrupt, where, "filter " + p->filter + " does not fit the data");
    }
}

void GltfData::unpackDraco() {
    auto& data = *data_;
    double used = 0;
    const auto point = [&](cgltf_accessor& accessor, std::vector<std::uint8_t> bytes) {
        auto& kept = unpacked_.emplace_back();
        kept.bytes = std::move(bytes);
        kept.buffer.data = kept.view.data = kept.bytes.data();  // cgltf looks at either.
        kept.buffer.size = kept.view.size = kept.bytes.size();
        kept.view.buffer = &kept.buffer;
        accessor.buffer_view = &kept.view;
        accessor.offset = 0;
        accessor.stride = cgltf_calc_size(accessor.type, accessor.component_type);
    };
    for (std::size_t m = 0; m < data.meshes_count; ++m)
        for (std::size_t k = 0; k < data.meshes[m].primitives_count; ++k) {
            auto& p = data.meshes[m].primitives[k];
            if (!p.has_draco_mesh_compression) continue;
            const auto where = "meshes/" + std::to_string(m) + "/primitives/" + std::to_string(k);
            const auto& packed = p.draco_mesh_compression;
            require(packed.buffer_view && p.indices, where, "Draco: no data or no indices");
            const auto* bytes = reinterpret_cast<const char*>(cgltf_buffer_view_data(packed.buffer_view));
            std::vector<cgltf_accessor*> to;
            std::string wanted;
            for (const auto& each : std::span(packed.attributes, packed.attributes_count)) {
                const auto id = std::size_t(each.data - data.accessors);  // cgltf takes the ids of Draco for accessors.
                for (const auto& a : std::span(p.attributes, p.attributes_count)) {
                    if (std::string_view(a.name) != each.name || !a.data) continue;
                    static constexpr int types[] = {0, 5120, 5121, 5122, 5123, 5125, 5126};
                    to.push_back(a.data);
                    wanted += std::to_string(id) + "," + std::to_string(types[a.data->component_type]) + "," + std::to_string(cgltf_num_components(a.data->type)) + ";";
                }
            }
            auto one = settings_;
            one.limit.bytes -= std::min(one.limit.bytes, std::size_t(used));
            auto result = unpackMesh({bytes, packed.buffer_view->size}, wanted, one);
            if (auto* error = std::get_if<Error>(&result)) fail(error->code, where, error->message);
            auto& mesh = std::get<render::MeshData>(result);
            require(p.type == cgltf_primitive_type_triangles || p.type == cgltf_primitive_type_triangle_strip, where, "Draco holds triangles, and this is something else");
            for (std::size_t i = 0; i < to.size(); ++i) {
                require(to[i]->count == mesh.vertexCount, where, "Draco: another number of vertices than the accessor says");
                used += double(mesh.vertexStreams[i].size());
                point(*to[i], std::move(mesh.vertexStreams[i]));
            }
            used += double(mesh.indices.size()) * 4;
            p.type = cgltf_primitive_type_triangles;  // Strips come back as triangles.
            std::vector<std::uint8_t> indices(mesh.indices.size() * 4);
            std::memcpy(indices.data(), mesh.indices.data(), indices.size());
            p.indices->component_type = cgltf_component_type_r_32u;
            p.indices->count = mesh.indices.size();
            point(*p.indices, std::move(indices));
        }
}
}
