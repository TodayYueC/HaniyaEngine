#include "Glb.hpp"
#include "AssetPath.hpp"
#include "Formats.hpp"

#include <external/cgltf.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>

namespace haniya {
namespace {

constexpr std::size_t maxVertices = 3'000'000;
constexpr std::size_t maxNodes = 4096;
constexpr std::size_t maxBytes = 64 * 1024 * 1024;
constexpr std::size_t maxJson = 2 * 1024 * 1024;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(std::string("GLB: ") + reason);
}

std::vector<char> readFile(const std::filesystem::path& file, bool binary) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    require(input.is_open(), "cannot open file");
    const std::streamoff size = input.tellg();
    require(size >= 28 && size <= static_cast<std::streamoff>(maxBytes),
            "truncated file or larger than 64 MiB");
    std::vector<char> bytes(static_cast<std::size_t>(size));
    require(bool(input.seekg(0).read(bytes.data(), size)), "cannot read file");
    if (!binary) return bytes;
    std::uint32_t total, json;
    std::memcpy(&total, bytes.data() + 8, 4);
    std::memcpy(&json, bytes.data() + 12, 4);
    require(total == bytes.size(), "incorrect file length");
    require(json <= maxJson && json % 4 == 0, "misaligned JSON or larger than 2 MiB");
    return bytes;
}

void validate(cgltf_data& data, std::size_t size) {
    require(data.asset.version && std::string_view(data.asset.version) == "2.0",
            "expected glTF 2.0");
    require(!data.animations_count && !data.skins_count, "animation and skinning unsupported");
    require(!data.textures_count && !data.images_count && !data.samplers_count,
            "textures and images unsupported");
    require(!data.extensions_used_count && !data.extensions_required_count,
            "glTF extensions unsupported");
    if (data.file_type == cgltf_file_type_glb) {
        require(data.buffers_count == 1 && !data.buffers[0].uri && data.bin,
                "expected one embedded BIN buffer, no URIs");
        const auto length = data.buffers[0].size;
        require(length && length <= data.bin_size && data.bin_size - length <= 3 &&
                data.bin_size % 4 == 0 && data.bin_size + data.json_size + 28 == size,
                "invalid BIN length or extra chunks");
    } else {
        require(data.buffers_count && data.buffers_count<=64,"glTF needs 1..64 buffers");
        std::size_t remaining = maxBytes;
        for (const auto& buffer : std::span(data.buffers,data.buffers_count)) {
            require(buffer.uri && buffer.size && buffer.size<=remaining,"missing URI or oversized glTF buffers");
            remaining -= buffer.size;
        }
    }
    require(data.nodes_count <= maxNodes, "more than 4096 nodes");

    for (const auto& v : std::span(data.buffer_views, data.buffer_views_count)) {
        require(!v.has_meshopt_compression, "meshopt compression unsupported");
        require(v.buffer && v.offset <= v.buffer->size && v.size <= v.buffer->size - v.offset,
                "buffer view outside BIN");
        require(!v.stride || (v.stride >= 4 && v.stride <= 252 && v.stride % 4 == 0),
                "invalid buffer stride");
    }
    for (const auto& a : std::span(data.accessors, data.accessors_count)) {
        require(a.buffer_view && !a.is_sparse, "missing buffer view or sparse accessor");
        const auto& v = *a.buffer_view;
        const auto unit = cgltf_component_size(a.component_type);
        const auto width = cgltf_calc_size(a.type, a.component_type);
        require(a.count && a.count <= maxVertices, "invalid accessor count (limit 3000000)");
        require(unit && width && a.stride >= width && a.offset <= v.size &&
                a.offset % unit == 0 && v.offset % unit == 0 &&
                width <= v.size - a.offset && a.count - 1 <= (v.size - a.offset - width) / a.stride,
                "misaligned or out-of-bounds accessor");
    }
    for (const auto& node : std::span(data.nodes, data.nodes_count)) {
        require(!node.has_mesh_gpu_instancing && !node.weights_count, "instancing or morph weights unsupported");
        require(!node.has_matrix || (!node.has_translation && !node.has_rotation && !node.has_scale &&
                node.matrix[3] == 0 && node.matrix[7] == 0 && node.matrix[11] == 0 && node.matrix[15] == 1),
                "expected affine matrix or TRS");
    }
    for (const auto& mesh : std::span(data.meshes, data.meshes_count)) {
        require(mesh.primitives_count && !mesh.weights_count, "empty mesh or morph weights");
        for (const auto& p : std::span(mesh.primitives, mesh.primitives_count)) {
            require(p.type == cgltf_primitive_type_triangles, "only TRIANGLES supported");
            require(!p.targets_count && !p.has_draco_mesh_compression, "morph targets or Draco unsupported");
            require(!p.indices || !p.indices->normalized, "normalized indices unsupported");
            for (const auto& attr : std::span(p.attributes, p.attributes_count)) {
                require(attr.type == cgltf_attribute_type_position || attr.type == cgltf_attribute_type_normal ||
                        attr.type == cgltf_attribute_type_tangent || attr.type == cgltf_attribute_type_texcoord,
                        "unsupported vertex attribute (including colors or skinning)");
            }
        }
    }
    for (const auto& material : std::span(data.materials, data.materials_count)) {
        require(material.alpha_mode == cgltf_alpha_mode_opaque, "only opaque materials supported");
        for (float value : material.pbr_metallic_roughness.base_color_factor)
            require(value >= 0 && value <= 1, "invalid baseColorFactor");
    }
    // Validate structure before binding BIN. Check each index during bounded expansion.
    require(cgltf_validate(&data) == cgltf_result_success, "invalid glTF layout or scene hierarchy");
}

Vec3 baseColor(const cgltf_material* material) {
    if (!material) return {1, 1, 1};
    Vec3 color{};
    for (int i = 0; i < 3; ++i) {
        const float x = material->pbr_metallic_roughness.base_color_factor[i];
        color[i] = x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f;
    }
    return color;
}

void appendMesh(Geometry& result, const cgltf_node& node) {
    float m[16];
    cgltf_node_transform_world(&node, m);
    for (float value : m) require(std::isfinite(value), "non-finite node transform");
    const double a = m[0], b = m[4], c = m[8];
    const double d = m[1], e = m[5], f = m[9];
    const double g = m[2], h = m[6], i = m[10];
    const double det = a*(e*i-f*h) - b*(d*i-f*g) + c*(d*h-e*g);
    require(det != 0, "singular node transform");

    for (const auto& p : std::span(node.mesh->primitives, node.mesh->primitives_count)) {
        const cgltf_accessor* positions = nullptr;
        for (const auto& attr : std::span(p.attributes, p.attributes_count)) {
            if (attr.type != cgltf_attribute_type_position) continue;
            require(!positions && std::string_view(attr.name) == "POSITION", "invalid POSITION attribute");
            positions = attr.data;
        }
        require(positions && positions->type == cgltf_type_vec3 &&
                positions->component_type == cgltf_component_type_r_32f && !positions->normalized,
                "expected float VEC3 POSITION");
        const auto count = p.indices ? p.indices->count : positions->count;
        require(count % 3 == 0, "incomplete triangle");
        require(count <= maxVertices - result.vertices.size(), "more than 1000000 triangles");
        const Vec3 color = baseColor(p.material);
        for (std::size_t k = 0; k < count; ++k) {
            const auto index = p.indices ? cgltf_accessor_read_index(p.indices, k) : k;
            require(index < positions->count, "triangle index out of range");
            Vec3 v{}, world{};
            require(cgltf_accessor_read_float(positions, index, v.data(), 3), "cannot read POSITION");
            for (int axis = 0; axis < 3; ++axis) {
                world[axis] = m[axis]*v[0] + m[axis+4]*v[1] + m[axis+8]*v[2] + m[axis+12];
                require(std::isfinite(world[axis]), "non-finite position");
            }
            auto& vertices = result.vertices;
            vertices.push_back({world, {}, color});
            if (det < 0 && k % 3 == 2) std::swap(vertices.back(), vertices[vertices.size() - 2]);
        }
    }
}

void normalize(Geometry& geometry) {
    auto& vertices = geometry.vertices;
    require(!vertices.empty(), "no triangles in scene");
    Vec3 low = vertices.front().position, high = low;
    for (const auto& v : vertices) {
        for (int i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], v.position[i]);
            high[i] = std::max(high[i], v.position[i]);
        }
    }
    for (int i = 0; i < 3; ++i) {
        const double extent = double(high[i]) - low[i];
        require(extent <= std::numeric_limits<float>::max(), "bounds overflow");
        geometry.sourceSize[i] = static_cast<float>(extent);
        for (auto& v : vertices)
            v.position[i] = extent ? static_cast<float>((double(v.position[i]) - low[i]) / extent - .5) : 0;
    }
    // Recompute after nonuniform normalization so normals match the returned triangles.
    for (std::size_t k = 0; k < vertices.size(); k += 3) {
        double u[3], v[3];
        for (int i = 0; i < 3; ++i) {
            u[i] = double(vertices[k+1].position[i]) - vertices[k].position[i];
            v[i] = double(vertices[k+2].position[i]) - vertices[k].position[i];
        }
        const double x = u[1]*v[2] - u[2]*v[1], y = u[2]*v[0] - u[0]*v[2], z = u[0]*v[1] - u[1]*v[0];
        const double length = std::sqrt(x*x + y*y + z*z);
        require(length > 0, "degenerate triangle");
        const Vec3 normal{float(x/length), float(y/length), float(z/length)};
        vertices[k].normal = vertices[k+1].normal = vertices[k+2].normal = normal;
    }
}

// Resolve sidecars explicitly instead of delegating arbitrary URIs to the graphics driver.
void bindBuffer(cgltf_buffer& buffer, const std::filesystem::path& root, Geometry& result,
                std::vector<char>& storage) {
    const std::string uri(buffer.uri);
    storage.resize(buffer.size);
    if (uri.starts_with("data:")) {
        const auto comma = uri.find(',');
        const auto mime = uri.substr(0,comma);
        require(comma!=uri.npos && (mime=="data:application/octet-stream;base64" ||
                mime=="data:application/gltf-buffer;base64"),"unsupported buffer data URI");
        const std::string_view payload(uri.data()+comma+1,uri.size()-comma-1);
        const auto padding = (3-buffer.size%3)%3;
        require(payload.size()==4*((buffer.size+2)/3) &&
                payload.substr(payload.size()-padding)==std::string(padding,'='),"invalid base64 length");
        cgltf_options options{};
        options.memory.user_data = storage.data();
        options.memory.alloc_func = [](void* memory, cgltf_size) { return memory; };
        options.memory.free_func = [](void*,void*) {};
        void* decoded = nullptr;
        require(cgltf_load_buffer_base64(&options,buffer.size,payload.data(),&decoded)==cgltf_result_success,
                "invalid base64 data");
    } else {
        const auto path = assetPath(uri);
        require(!path.has_root_path() && uri.find_first_of("\\:%?#")==uri.npos &&
                uri.find("//")==uri.npos && formatOf(uri,std::array{".bin"})==".bin",
                "expected a relative .bin URI or inline base64");
        for (const auto& part : path)
            require(part!="." && part!=".." && !part.empty() && part.native().back()!='.' &&
                    part.native().back()!=' ',"invalid buffer path");
        const auto file = resolveAsset(root,uri);
        require(std::filesystem::file_size(file)==buffer.size,"buffer byteLength mismatch");
        require(bool(std::ifstream(file,std::ios::binary).read(storage.data(),std::streamsize(storage.size()))),
                "cannot read buffer");
        result.dependencies.push_back(uri);
    }
    buffer.data = storage.data();
    buffer.data_free_method = cgltf_data_free_method_none;
}

Geometry loadDocument(const std::filesystem::path& file, cgltf_file_type type) {
    const auto bytes = readFile(file,type==cgltf_file_type_glb);
    std::vector<std::vector<char>> storage;
    cgltf_options options{};
    options.type = type;
    cgltf_data* raw = nullptr;
    require(cgltf_parse(&options, bytes.data(), bytes.size(), &raw) == cgltf_result_success,
            "cannot parse GLB 2.0 header, chunks or JSON");
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    require(data->file_type==type,"file type does not match extension");
    validate(*data, bytes.size());
    Geometry result{};
    if (type==cgltf_file_type_glb)
        require(cgltf_load_buffers(&options, raw, nullptr) == cgltf_result_success, "cannot bind embedded BIN");
    else {
        storage.resize(data->buffers_count);
        const auto root = std::filesystem::canonical(std::filesystem::absolute(file).parent_path());
        for (std::size_t i=0;i<data->buffers_count;++i)
            bindBuffer(data->buffers[i],root,result,storage[i]);
    }
    const auto* scene = data->scene ? data->scene : data->scenes_count ? data->scenes : nullptr;
    std::vector<const cgltf_node*> stack;
    if (scene) {
        for (auto i = scene->nodes_count; i; --i) stack.push_back(scene->nodes[i-1]);
    } else {
        for (auto i = data->nodes_count; i; --i)
            if (!data->nodes[i-1].parent) stack.push_back(&data->nodes[i-1]);
    }
    std::vector<bool> visited(data->nodes_count);
    while (!stack.empty()) {
        const auto* node = stack.back();
        stack.pop_back();
        const auto id = node - data->nodes;
        require(!visited[id], "duplicate node in scene");
        visited[id] = true;
        if (node->mesh) appendMesh(result, *node);
        for (auto i = node->children_count; i; --i) stack.push_back(node->children[i-1]);
    }
    normalize(result);
    return result;
}
} // namespace

Geometry loadGlb(const std::filesystem::path& file) { return loadDocument(file,cgltf_file_type_glb); }
Geometry loadGltf(const std::filesystem::path& file) { return loadDocument(file,cgltf_file_type_gltf); }

} // namespace haniya
