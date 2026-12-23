// Vertices and indices of glTF primitives.
#include "GltfMesh.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::importers {
namespace {
// Strips, loops and fans become plain lists.
std::vector<std::uint32_t> list(const std::vector<std::uint32_t>& in, cgltf_primitive_type type, const std::string& where) {
    std::vector<std::uint32_t> out;
    const auto n = in.size();
    const auto need = [&](std::size_t least, std::size_t multiple) {
        require(n >= least && n % multiple == 0, where, "the index count does not fit the primitive mode");
    };
    switch (type) {
    case cgltf_primitive_type_triangles: need(3, 3); return in;
    case cgltf_primitive_type_lines: need(2, 2); return in;
    case cgltf_primitive_type_points: return in;
    case cgltf_primitive_type_line_strip:
    case cgltf_primitive_type_line_loop:
        need(2, 1);
        for (std::size_t i = 1; i < n; ++i) out.insert(out.end(), {in[i - 1], in[i]});
        if (type == cgltf_primitive_type_line_loop) out.insert(out.end(), {in[n - 1], in[0]});
        return out;
    case cgltf_primitive_type_triangle_strip:
        need(3, 1);
        for (std::size_t i = 0; i + 2 < n; ++i) out.insert(out.end(), {in[i], in[i + 1 + i % 2], in[i + 2 - i % 2]});
        return out;
    case cgltf_primitive_type_triangle_fan:
        need(3, 1);
        for (std::size_t i = 1; i + 1 < n; ++i) out.insert(out.end(), {in[i], in[i + 1], in[0]});
        return out;
    default: fail(ErrorCode::Corrupt, where, "unknown primitive mode");
    }
}

render::Topology topologyOf(const cgltf_primitive& p) {
    switch (p.type) {
    case cgltf_primitive_type_points: return render::Topology::Points;
    case cgltf_primitive_type_lines:
    case cgltf_primitive_type_line_loop:
    case cgltf_primitive_type_line_strip: return render::Topology::Lines;
    default: return render::Topology::Triangles;
    }
}

void readVertices(const GltfData& data, const cgltf_primitive& p, const std::string& key, const Spend& spend, std::vector<Loss>& losses, render::MeshData& mesh,
                  bool own = false) {
    const auto* positions = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
    require(positions && positions->type == cgltf_type_vec3, key, "missing VEC3 POSITION");
    require(positions->count < UINT32_MAX, key, "more vertices than 32-bit indices can name", ErrorCode::OutOfRange);
    if (p.targets_count) losses.push_back({key, "morph targets left out (planned for M4-C)"});
    const auto count = positions->count;
    mesh.topology = topologyOf(p);
    for (const auto& a : std::span(p.attributes, p.attributes_count)) {
        if (own && a.data && !a.data->buffer_view) continue;  // Zeros the writer added for other programs.
        const auto name = std::string(a.name ? a.name : "");
        const bool uv = a.type == cgltf_attribute_type_texcoord && a.index < 2;
        const bool used_ = uv || (!a.index && (a.type == cgltf_attribute_type_color || a.type == cgltf_attribute_type_position ||
                                               a.type == cgltf_attribute_type_normal || a.type == cgltf_attribute_type_tangent));
        if (!used_) {
            if (a.type != cgltf_attribute_type_joints && a.type != cgltf_attribute_type_weights) losses.push_back({key, "unused attribute " + name});
            continue;
        }
        require(a.data && a.data->count == count, key, "attributes differ in length");
        const auto width = cgltf_num_components(a.data->type);
        const auto where = key + "/" + name;
        spend(where, double(count) * double(width) * 4);
        const auto v = data.floats(*a.data, uv ? 2 : a.type == cgltf_attribute_type_color ? (width == 3 ? 3 : 4) : a.type == cgltf_attribute_type_tangent ? 4 : 3, where);
        if (uv) {
            auto& to = a.index ? mesh.uvs1 : mesh.uvs;
            to.resize(count);
            for (std::size_t i = 0; i < count; ++i) to[i] = {v[i * 2], v[i * 2 + 1]};
        } else if (a.type == cgltf_attribute_type_color) {
            mesh.colors.resize(count);
            for (std::size_t i = 0; i < count; ++i) mesh.colors[i] = {v[i * width], v[i * width + 1], v[i * width + 2], width == 4 ? v[i * width + 3] : 1};
        } else if (a.type == cgltf_attribute_type_tangent) {
            mesh.tangents.resize(count);
            for (std::size_t i = 0; i < count; ++i) mesh.tangents[i] = {v[i * 4], v[i * 4 + 1], v[i * 4 + 2], v[i * 4 + 3] < 0 ? -1.f : 1.f};
        } else {
            auto& to = a.type == cgltf_attribute_type_position ? mesh.positions : mesh.normals;
            to.resize(count);
            for (std::size_t i = 0; i < count; ++i) to[i] = {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]};
        }
    }
}

std::vector<std::uint32_t> readIndices(const GltfData& data, const cgltf_primitive& p, std::size_t count, const std::string& key, const Spend& spend) {
    std::vector<std::uint32_t> order;
    if (p.indices) {
        order = data.indices(*p.indices, key + "/indices");
    } else {
        order.resize(count);
        for (std::size_t i = 0; i < count; ++i) order[i] = std::uint32_t(i);
    }
    for (const auto v : order) require(v < count, key, "index outside vertex array");
    auto out = list(order, p.type, key + "/indices");
    spend(key, double(out.size()) * 4);
    return out;
}
}  // namespace

bool readPrimitive(const GltfData& data, const cgltf_primitive& p, const std::string& key, const Spend& spend, std::vector<Loss>& losses, render::MeshData& mesh) {
    require(!p.has_draco_mesh_compression, key, "Draco compression is not supported (planned for M3-G)", ErrorCode::Unsupported);
    readVertices(data, p, key, spend, losses, mesh);
    mesh.indices = readIndices(data, p, mesh.positions.size(), key, spend);
    // Quantized normals and tangents are only nearly unit length.
    for (auto& n : mesh.normals) {
        const float size = base::length(n);
        n = size > 0 ? n * (1 / size) : base::Vec3{0, 1, 0};
    }
    for (auto& t : mesh.tangents) {
        const float size = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
        t = size > 0 ? render::Vec4{t.x / size, t.y / size, t.z / size, t.w} : render::Vec4{1, 0, 0, t.w};
    }
    const bool lit = !mesh.normals.empty() || mesh.topology == render::Topology::Triangles;
    if (mesh.normals.empty())
        if (auto error = render::computeNormals(mesh)) throw *error;
    return lit;
}

void readParts(const GltfData& data, std::span<const cgltf_primitive> primitives, const MeshExtras& extras, const std::string& key, const Spend& spend, std::vector<Loss>& losses,
               render::MeshData& mesh) {
    if (extras.layout.empty()) {
        readVertices(data, primitives[0], key, spend, losses, mesh, true);
    } else {
        mesh.topology = topologyOf(primitives[0]);
        mesh.layout = extras.layout;
        mesh.vertexCount = extras.vertexCount;
        for (const auto view : extras.views) mesh.vertexStreams.push_back(data.view(view, key));
    }
    for (std::size_t i = 0; i < primitives.size(); ++i) {
        const auto indices = readIndices(data, primitives[i], render::vertexCount(mesh), key, spend);
        if (!extras.slots.empty()) mesh.submeshes.push_back({std::uint32_t(mesh.indices.size()), std::uint32_t(indices.size()), extras.slots[i]});
        mesh.indices.insert(mesh.indices.end(), indices.begin(), indices.end());
    }
}
}
