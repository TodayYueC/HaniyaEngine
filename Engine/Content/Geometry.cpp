#include <haniya/content/Geometry.hpp>
#include <algorithm>
#include <cmath>
#include <tuple>

namespace haniya::content {
namespace {
using base::Vec3;
Error invalid(std::string path, std::string reason) {
    return {ErrorCode::InvalidValue, std::move(path), std::move(reason)};
}
}

Status ByteLimit::check(std::string path, double needed) const {
    if (needed <= double(bytes)) return {};
    return Error{ErrorCode::OutOfRange, std::move(path),
                 "needs " + std::to_string(std::uint64_t(std::ceil(std::min(needed, 1e18) / (1 << 20)))) + " MiB and the limit is " +
                 std::to_string(bytes >> 20) + " MiB; raise " + std::string(setting) + " in project.haniya"};
}

Vec3 Cubic::point(float t) const {
    const float u = 1-t;
    return a*(u*u*u) + b*(3*u*u*t) + c*(3*u*t*t) + d*(t*t*t);
}
Vec3 Cubic::tangent(float t) const {
    const float u = 1-t;
    return (b-a)*(3*u*u) + (c-b)*(6*u*t) + (d-c)*(3*t*t);
}

Result<render::MeshData> ribbon(const Cubic& curve, float width, unsigned segments, const ByteLimit& limit) {
    if (segments < 1) return invalid("segments","expected at least one segment");
    if (segments > UINT32_MAX/6) return Error{ErrorCode::OutOfRange,"segments","more segments than 32-bit indices can address"};
    if (auto error = limit.check("segments", 88. * segments)) return *error;
    if (!std::isfinite(width) || width <= 0) return invalid("width","expected positive width");
    if (curve.a.y != curve.b.y || curve.a.y != curve.c.y || curve.a.y != curve.d.y)
        return invalid("curve","expected a horizontal curve");
    render::MeshData mesh;
    mesh.positions.reserve(2*(std::size_t(segments)+1));
    mesh.uvs.reserve(2*(std::size_t(segments)+1));
    mesh.indices.reserve(std::size_t(6)*segments);
    mesh.normals.assign(2*(std::size_t(segments)+1), {0,1,0});
    float arc = 0;
    auto previous = curve.a;
    for (unsigned i = 0; i <= segments; ++i) {
        const float t = float(i)/segments;
        const auto p = curve.point(t);
        const auto tangent = curve.tangent(t);
        const auto size = base::length(tangent);
        if (!(size > 1e-7f) || !std::isfinite(size)) return invalid("curve","stationary or invalid tangent");
        const auto right = base::cross(tangent,{0,1,0}) * (.5f * width / size);
        mesh.positions.push_back(p-right);
        mesh.positions.push_back(p+right);
        arc += base::length(p-previous);
        previous = p;
        mesh.uvs.push_back({0,arc});
        mesh.uvs.push_back({1,arc});
        if (!i) continue;
        const auto j = 2*i-2;
        const auto& v = mesh.positions;
        const auto up = [&](unsigned a, unsigned b, unsigned c) {
            return base::cross(v[b]-v[a],v[c]-v[a]).y > 0;
        };
        if (!up(j,j+1,j+3) || !up(j,j+3,j+2))
            return invalid("curve/" + std::to_string(i), "folded ribbon: reduce width or increase segments");
        mesh.indices.insert(mesh.indices.end(), {j,j+1,j+3,j,j+3,j+2});
    }
    if (!(arc > 0) || !std::isfinite(arc)) return invalid("curve","invalid length");
    for (auto& uv : mesh.uvs) uv.y /= arc;
    if (auto error = render::validate(mesh)) return *error;
    return mesh;
}

Status smoothNormals(render::MeshData& mesh) {
    if (auto error = render::validate(mesh)) return error;
    std::map<std::tuple<float,float,float>,std::uint32_t> byPosition;
    std::vector<std::uint32_t> remap;
    render::MeshData welded;
    remap.reserve(mesh.positions.size());
    for (const auto p : mesh.positions) {
        const auto [it, inserted] = byPosition.try_emplace({p.x,p.y,p.z}, std::uint32_t(welded.positions.size()));
        if (inserted) welded.positions.push_back(p);
        remap.push_back(it->second);
    }
    welded.indices.reserve(mesh.indices.size());
    for (auto index : mesh.indices) welded.indices.push_back(remap[index]);
    if (auto error = render::computeNormals(welded)) return error;
    mesh.normals.resize(remap.size());
    for (std::size_t i = 0; i < remap.size(); ++i) mesh.normals[i] = welded.normals[remap[i]];
    return {};
}

// Concatenate without welding vertices across UV, colour or normal seams.
// Each source contributes its own material slots, even for identical materials.
Result<ModelAsset> combine(const ModelAsset& left, const ModelAsset& right) {
    ModelAsset out;
    MeshAsset merged;
    merged.key = "mesh/body";
    merged.name = "body";
    auto& mesh = merged.data;
    for (const auto* source : {&left,&right}) {
        if (auto error = validate(*source)) return *error;
        if (source->nodes.size() != 1 || source->meshes.size() != 1 ||
            source->nodes[0].local != base::Affine{} || source->nodes[0].meshes != std::vector<std::uint32_t>{0})
            return invalid("inputs","combine expects a single mesh at the origin");
        if (!source->rig.empty() || !source->clips.empty()) return invalid("inputs","combine takes no models with a skeleton");
        const auto& part = source->meshes[0];
        const auto& src = part.data;
        if (source == &left) mesh.topology = src.topology;
        if (!mesh.positions.empty() && (mesh.uvs.empty() != src.uvs.empty() ||
            mesh.uvs1.empty() != src.uvs1.empty() || mesh.topology != src.topology ||
            mesh.normals.empty() != src.normals.empty() || mesh.colors.empty() != src.colors.empty() ||
            mesh.tangents.empty() != src.tangents.empty()))
            return invalid("inputs","vertex attributes differ");
        if (src.positions.size() > UINT32_MAX - mesh.positions.size() ||
            src.indices.size() > UINT32_MAX - mesh.indices.size())
            return Error{ErrorCode::OutOfRange,"inputs","mesh exceeds 32-bit indexing"};
        const auto vertex = std::uint32_t(mesh.positions.size()), first = std::uint32_t(mesh.indices.size());
        const auto slot = std::uint32_t(merged.materials.size());
        const auto image = std::uint32_t(out.images.size()), material = std::uint32_t(out.materials.size());
        mesh.positions.insert(mesh.positions.end(), src.positions.begin(), src.positions.end());
        mesh.normals.insert(mesh.normals.end(), src.normals.begin(), src.normals.end());
        mesh.uvs.insert(mesh.uvs.end(), src.uvs.begin(), src.uvs.end());
        mesh.uvs1.insert(mesh.uvs1.end(), src.uvs1.begin(), src.uvs1.end());
        mesh.colors.insert(mesh.colors.end(), src.colors.begin(), src.colors.end());
        mesh.tangents.insert(mesh.tangents.end(), src.tangents.begin(), src.tangents.end());
        for (auto index : src.indices) mesh.indices.push_back(vertex+index);
        if (src.submeshes.empty()) mesh.submeshes.push_back({first,std::uint32_t(src.indices.size()),slot});
        for (const auto& range : src.submeshes)
            mesh.submeshes.push_back({first+range.first,range.count,slot+range.slot});
        for (auto index : part.materials) merged.materials.push_back(material+index);
        out.images.insert(out.images.end(), source->images.begin(), source->images.end());
        for (auto m : source->materials) {
            m.key.insert(0,source == &left && material == 0 ? "a/" : "b/");
            for (auto& texture : m.textures) texture.image += image;
            out.materials.push_back(std::move(m));
        }
    }
    out.meshes.push_back(std::move(merged));
    out.nodes.push_back({"node/body","body",-1,{},{0}});
    if (auto error = normalize(out)) return *error;
    return out;
}
}
