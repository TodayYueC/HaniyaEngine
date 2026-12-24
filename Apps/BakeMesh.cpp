#include "BakeMesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya {
namespace {
using base::Vec3;
using render::Vec2;
using render::Vec4;

Vec3 unit(Vec3 v) {
    const auto size = base::length(v);
    return size > 1e-20f ? v * (1 / size) : Vec3{};
}
struct Corner {
    Vec3 position, normal;
    Vec2 uv, first, second;
};
struct Canvas {
    MeshTexels out;
    std::uint32_t width, height;
    Vec4* at(render::TextureData& t, std::size_t i) { return reinterpret_cast<Vec4*>(t.pixels.data()) + i; }

    void triangle(const Corner (&c)[3]) {
        const double x[3]{c[0].uv.x * double(width), c[1].uv.x * double(width), c[2].uv.x * double(width)};
        const double y[3]{c[0].uv.y * double(height), c[1].uv.y * double(height), c[2].uv.y * double(height)};
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0 || !std::isfinite(area)) return;
        const double turn = area < 0 ? -1 : 1;
        // The place in the model along u and v, the same everywhere on a triangle.
        const auto e1 = c[1].position - c[0].position, e2 = c[2].position - c[0].position;
        const float u1 = c[1].uv.x - c[0].uv.x, v1 = c[1].uv.y - c[0].uv.y, u2 = c[2].uv.x - c[0].uv.x, v2 = c[2].uv.y - c[0].uv.y;
        const auto du = (e1 * v2 - e2 * v1) * float(turn), dv = (e2 * u1 - e1 * u2) * float(turn);
        const auto flat = unit(base::cross(e1, e2));
        const auto low = [](const double (&v)[3]) { return std::int64_t(std::ceil(std::min({v[0], v[1], v[2]}) - .5)); };
        const auto high = [](const double (&v)[3]) { return std::int64_t(std::floor(std::max({v[0], v[1], v[2]}) - .5)); };
        // What goes round the picture more than once shares texels with itself.
        const auto top = std::min(high(y), low(y) + std::int64_t(height) - 1), right = std::min(high(x), low(x) + std::int64_t(width) - 1);
        if (top < high(y) || right < high(x)) ++out.shared;
        for (auto py = low(y); py <= top; ++py)
            for (auto px = low(x); px <= right; ++px) {
                double w[3];
                bool inside = true;
                for (int k = 0; k < 3 && inside; ++k) {
                    const int a = (k + 1) % 3, b = (k + 2) % 3;
                    const double ex = (x[b] - x[a]) * turn, ey = (y[b] - y[a]) * turn;
                    w[k] = ex * (py + .5 - y[a]) - ey * (px + .5 - x[a]);
                    // A texel on the edge of two triangles belongs to one of them.
                    inside = w[k] > 0 || (w[k] == 0 && (ey < 0 || (ey == 0 && ex > 0)));
                }
                if (!inside) continue;
                const float f[3]{float(w[0] / (area * turn)), float(w[1] / (area * turn)), float(w[2] / (area * turn))};
                const auto wrapped = [](std::int64_t v, std::int64_t n) { return std::size_t(((v % n) + n) % n); };
                const auto i = wrapped(py, height) * width + wrapped(px, width);
                auto normal = unit(c[0].normal * f[0] + c[1].normal * f[1] + c[2].normal * f[2]);
                if (base::dot(normal, normal) == 0) normal = flat;
                const auto along = unit(du - normal * base::dot(normal, du));
                auto& place = *at(out.places, i);
                if (place.w == 0) ++out.covered;
                else if (place.w == 1) ++out.shared;
                const auto p = c[0].position * f[0] + c[1].position * f[1] + c[2].position * f[2];
                place = {p.x, p.y, p.z, place.w + 1};
                *at(out.normals, i) = {normal.x, normal.y, normal.z, 0};
                *at(out.tangents, i) = {along.x, along.y, along.z, base::dot(base::cross(normal, along), dv) > 0 ? -1.f : 1.f};
                const auto mixed = [&](Vec2 Corner::*uv) { return Vec2{(c[0].*uv).x * f[0] + (c[1].*uv).x * f[1] + (c[2].*uv).x * f[2], (c[0].*uv).y * f[0] + (c[1].*uv).y * f[1] + (c[2].*uv).y * f[2]}; };
                const auto a = mixed(&Corner::first), b = mixed(&Corner::second);
                *at(out.coordinates, i) = {a.x, a.y, b.x, b.y};
            }
    }
};
}  // namespace

content::Result<MeshTexels> texelsOf(const content::ModelAsset& model, std::uint32_t width, std::uint32_t height, bool secondUv, std::optional<std::uint32_t> slot) {
    Canvas canvas{{}, width, height};
    for (auto* t : {&canvas.out.places, &canvas.out.normals, &canvas.out.tangents, &canvas.out.coordinates}) {
        t->width = width, t->height = height, t->format = render::PixelFormat::RGBA32F, t->srgb = false, t->filter = render::Filter::Nearest, t->mipmaps = false;
        t->pixels.resize(std::size_t(width) * height * sizeof(Vec4));
    }
    std::vector<base::Affine> worlds;
    for (const auto& node : model.nodes) {
        worlds.push_back(node.parent < 0 ? node.local : worlds[std::size_t(node.parent)] * node.local);
        const auto& world = worlds.back();
        // Normals keep their right angle to surfaces that a scale stretches.
        const Vec3 turned[3]{base::cross(world.axis[1], world.axis[2]), base::cross(world.axis[2], world.axis[0]), base::cross(world.axis[0], world.axis[1])};
        const float side = base::dot(world.axis[0], turned[0]) < 0 ? -1.f : 1.f;
        for (const auto part : node.meshes) {
            const auto& asset = model.meshes[part];
            const auto& mesh = asset.data;
            const auto& uvs = secondUv ? mesh.uvs1 : mesh.uvs;
            if (mesh.topology != render::Topology::Triangles || mesh.positions.empty() || uvs.size() != mesh.positions.size())
                return base::Error{base::ErrorCode::InvalidValue, "mesh", asset.key + " has no " + (secondUv ? "second " : "") + "texture coordinates to put an image on"};
            const auto whole = std::vector<render::Submesh>{{0, std::uint32_t(mesh.indices.size()), 0}};
            for (const auto& range : mesh.submeshes.empty() ? whole : mesh.submeshes) {
                if (slot && (range.slot >= asset.materials.size() || asset.materials[range.slot] != *slot)) continue;
                for (auto i = range.first; i + 2 < range.first + range.count; i += 3) {
                    Corner c[3];
                    for (int k = 0; k < 3; ++k) {
                        const auto v = mesh.indices[i + k];
                        const auto n = mesh.normals.empty() ? Vec3{} : mesh.normals[v];
                        c[k] = {world.point(mesh.positions[v]), (turned[0] * n.x + turned[1] * n.y + turned[2] * n.z) * side, uvs[v], mesh.uvs.empty() ? Vec2{} : mesh.uvs[v],
                                mesh.uvs1.empty() ? Vec2{} : mesh.uvs1[v]};
                    }
                    canvas.triangle(c);
                }
            }
        }
    }
    if (!canvas.out.covered) return base::Error{base::ErrorCode::InvalidValue, "mesh", slot ? "nothing of it wears material " + std::to_string(*slot) : "none of its triangles shows a texel"};
    return std::move(canvas.out);
}

void spread(const MeshTexels& texels, std::vector<std::uint8_t>& pixels, std::size_t bytes) {
    const std::size_t width = texels.places.width, height = texels.places.height;
    const auto* place = reinterpret_cast<const Vec4*>(texels.places.pixels.data());
    std::vector<char> done(width * height);
    std::vector<std::size_t> edge, next;
    for (std::size_t i = 0; i < done.size(); ++i)
        if (place[i].w != 0) done[i] = 1, edge.push_back(i);
    for (; !edge.empty(); edge.swap(next), next.clear())
        for (const auto i : edge) {
            const auto x = i % width, y = i / width;
            for (const auto to : {y * width + (x + 1) % width, y * width + (x + width - 1) % width, (y + 1) % height * width + x, (y + height - 1) % height * width + x}) {
                if (done[to]) continue;
                done[to] = 1;
                std::memcpy(pixels.data() + to * bytes, pixels.data() + i * bytes, bytes);
                next.push_back(to);
            }
        }
}
}
