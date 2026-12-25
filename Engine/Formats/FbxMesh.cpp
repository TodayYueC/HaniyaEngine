// Vertices and faces of FBX meshes, and lines.
#include "Fbx.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::formats::fbx {
namespace {
base::Vec3 unit(base::Vec3 v, base::Vec3 otherwise) {
    const float size = base::length(v);
    return size > 0 && std::isfinite(size) ? v * (1 / size) : otherwise;
}
render::Vec2 uv(const ufbx_vec2& v) { return {float(v.x), 1 - float(v.y)}; }

struct Builder {
    const ufbx_mesh& mesh;
    const int (&take)[2];
    bool tangents;
    bool bends;
    render::MeshData out{};
    std::vector<std::uint32_t> from{};  // The vertex of the file at every corner.

    void corner(std::uint32_t at) {
        if (bends) from.push_back(mesh.vertex_indices.data[at]);
        out.positions.push_back(vec(ufbx_get_vertex_vec3(&mesh.vertex_position, at)));
        const auto normal = unit(vec(ufbx_get_vertex_vec3(&mesh.vertex_normal, at)), {0, 1, 0});
        out.normals.push_back(normal);
        if (take[0] >= 0) out.uvs.push_back(uv(ufbx_get_vertex_vec2(&mesh.uv_sets.data[take[0]].vertex_uv, at)));
        if (take[1] >= 0) out.uvs1.push_back(uv(ufbx_get_vertex_vec2(&mesh.uv_sets.data[take[1]].vertex_uv, at)));
        if (mesh.vertex_color.exists) {
            const auto c = ufbx_get_vertex_vec4(&mesh.vertex_color, at);
            out.colors.push_back({toLinear(float(c.x)), toLinear(float(c.y)), toLinear(float(c.z)), float(c.w)});
        }
        if (tangents) {
            const auto t = unit(vec(ufbx_get_vertex_vec3(&mesh.vertex_tangent, at)), {});
            const auto b = vec(ufbx_get_vertex_vec3(&mesh.vertex_bitangent, at));
            tangents = t != base::Vec3{};
            out.tangents.push_back({t.x, t.y, t.z, base::dot(base::cross(normal, t), b) < 0 ? -1.f : 1.f});
        }
    }
    void finish() {
        if (!tangents) out.tangents.clear();
        weld(out, bends ? &from : nullptr);
    }
};
}

std::vector<std::uint32_t> addMesh(ModelAsset& model, const ufbx_mesh& mesh, const ufbx_material_list& worn, const std::string& key, Looks& looks, const Settings& settings,
                                   double& used, std::vector<Loss>& losses) {
    const double corners = double(mesh.num_triangles) * 3 + double(mesh.num_line_faces) * 2;
    used += corners * (sizeof(base::Vec3) * 2 + sizeof(render::Vec2) * 2 + sizeof(render::Color) + sizeof(render::Vec4) + 4);
    afford(settings, key, used);
    if (mesh.cache_deformers.count) losses.push_back({key, "a cache of moving vertices is left out"});
    if (mesh.color_sets.count > 1) losses.push_back({key, "only the first of " + std::to_string(mesh.color_sets.count) + " sets of vertex colours is used"});
    if (mesh.subdivision_display_mode == UFBX_SUBDIVISION_DISPLAY_SMOOTH || mesh.subdivision_display_mode == UFBX_SUBDIVISION_DISPLAY_HULL_AND_SMOOTH)
        losses.push_back({key, "is shown subdivided in the other program; its control mesh is used, so export it subdivided for the smooth one"});

    std::vector<const ufbx_mesh_part*> parts;
    std::vector<const Materials::Draft*> slots;
    for (const auto& part : mesh.material_parts) {
        if (!part.num_triangles && !part.num_line_faces) continue;
        parts.push_back(&part);
        slots.push_back(looks.of(part.index < worn.count ? worn.data[part.index] : nullptr));
    }
    std::vector<std::string> sets;
    for (const auto& set : mesh.uv_sets) sets.emplace_back(text(set.name));
    int take[2];
    const auto materials = looks.worn.wear(slots, sets, key, take);

    std::vector<std::uint32_t> made, corner(mesh.max_face_triangles * 3);
    for (const bool lines : {false, true}) {
        Builder build{mesh, take, !lines && mesh.vertex_tangent.exists && mesh.vertex_bitangent.exists && take[0] == 0, mesh.skin_deformers.count || mesh.blend_deformers.count};
        MeshAsset out;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const auto first = std::uint32_t(build.out.positions.size());
            for (const auto at : parts[i]->face_indices) {
                const auto face = mesh.faces.data[at];
                if (mesh.face_hole.count && mesh.face_hole.data[at]) continue;
                if (lines) {
                    if (face.num_indices == 2) build.corner(face.index_begin), build.corner(face.index_begin + 1);
                    continue;
                }
                const auto count = ufbx_triangulate_face(corner.data(), corner.size(), &mesh, face) * 3;
                for (std::uint32_t c = 0; c < count; ++c) build.corner(corner[c]);
            }
            const auto count = std::uint32_t(build.out.positions.size()) - first;
            if (!count) continue;
            build.out.submeshes.push_back({first, count, std::uint32_t(out.materials.size())});
            out.materials.push_back(materials[i]);
        }
        if (build.out.positions.empty()) continue;
        build.finish();
        if (build.bends) addBends(mesh, build.from, key, build.out, losses);
        out.key = lines ? key + "/lines" : key;
        out.name = text(mesh.name);
        out.data = std::move(build.out);
        if (lines) out.data.topology = render::Topology::Lines;
        if (out.data.submeshes.size() == 1) out.data.submeshes.clear();
        made.push_back(std::uint32_t(model.meshes.size()));
        model.meshes.push_back(std::move(out));
    }
    return made;
}

std::vector<std::uint32_t> addCurve(ModelAsset& model, const ufbx_line_curve& curve, const ufbx_material_list& worn, const std::string& key, Looks& looks) {
    MeshAsset out;
    auto& mesh = out.data;
    mesh.topology = render::Topology::Lines;
    for (const auto& segment : curve.segments)
        for (std::uint32_t i = 1; i < segment.num_indices; ++i)
            for (const auto at : {i - 1, i}) {
                mesh.positions.push_back(vec(curve.control_points.data[curve.point_indices.data[segment.index_begin + at]]));
                mesh.normals.push_back({0, 1, 0});
            }
    if (mesh.positions.empty()) return {};
    weld(mesh);
    int take[2];
    out.materials = looks.worn.wear({looks.of(worn.count ? worn.data[0] : nullptr)}, {}, key, take);
    out.key = key;
    out.name = text(curve.name);
    model.meshes.push_back(std::move(out));
    return {std::uint32_t(model.meshes.size() - 1)};
}
}
