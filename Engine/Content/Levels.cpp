// Levels of detail with meshoptimizer.
#include <haniya/content/Levels.hpp>
#include <meshoptimizer.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <map>
#include <span>
#include <thread>

namespace haniya::content {
namespace {
constexpr std::size_t attributes = 11;  // Normal, color and two sets of texture coordinates.

// How far texture coordinates move over the surface, so that their error compares to that of positions.
float uvWeight(const render::MeshData& m, const std::vector<render::Vec2>& uvs) {
    double area = 0;
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const auto a = uvs[m.indices[i]], b = uvs[m.indices[i + 1]], c = uvs[m.indices[i + 2]];
        area += std::abs(double(b.x - a.x) * (c.y - a.y) - double(c.x - a.x) * (b.y - a.y)) / 2;
    }
    return area > 0 ? float(1 / std::sqrt(area / double(m.indices.size() / 3))) : 0;
}

double areaOf(const std::vector<base::Vec3>& positions, const std::uint32_t* t) {
    return base::length(base::cross(positions[t[1]] - positions[t[0]], positions[t[2]] - positions[t[0]])) / 2;
}

// The connected piece that each vertex belongs to, by the number of one of its vertices.
std::vector<std::uint32_t> pieces(const std::vector<base::Vec3>& positions, const std::vector<std::uint32_t>& indices) {
    std::vector<std::uint32_t> up(positions.size());
    meshopt_generatePositionRemap(up.data(), &positions[0].x, positions.size(), sizeof(base::Vec3));
    const auto top = [&](std::uint32_t i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    };
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const auto a = top(indices[i]);
        up[top(indices[i + 1])] = a;
        up[top(indices[i + 2])] = a;
    }
    for (std::uint32_t i = 0; i < up.size(); ++i) up[i] = top(i);
    return up;
}

// The triangles in groups of at most `most` that lie together: halves along the longest side, again and again.
std::vector<std::vector<std::uint32_t>> split(const std::vector<base::Vec3>& positions, std::span<const std::uint32_t> indices, std::size_t most) {
    struct Triangle {
        std::array<float, 3> middle;
        std::uint32_t at;
    };
    std::vector<Triangle> all(indices.size() / 3);
    for (std::uint32_t t = 0; t < all.size(); ++t) {
        const auto &a = positions[indices[t * 3]], &b = positions[indices[t * 3 + 1]], &c = positions[indices[t * 3 + 2]];
        all[t] = {{a.x + b.x + c.x, a.y + b.y + c.y, a.z + b.z + c.z}, t};
    }
    std::vector<std::vector<std::uint32_t>> out;
    const auto visit = [&](auto& self, std::span<Triangle> group) -> void {
        if (group.size() <= most) {
            // As they came, so that what was fast to draw stays so.
            std::ranges::sort(group, {}, &Triangle::at);
            auto& cluster = out.emplace_back();
            for (const auto& t : group) cluster.insert(cluster.end(), &indices[t.at * 3], &indices[t.at * 3] + 3);
            return;
        }
        auto low = group[0].middle, high = low;
        for (const auto& t : group)
            for (int k = 0; k < 3; ++k) low[k] = std::min(low[k], t.middle[k]), high[k] = std::max(high[k], t.middle[k]);
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (high[k] - low[k] > high[axis] - low[axis]) axis = k;
        const auto half = group.size() / 2;
        std::ranges::nth_element(group, group.begin() + std::ptrdiff_t(half), {}, [&](const Triangle& t) { return std::pair(t.middle[axis], t.at); });
        self(self, group.first(half));
        self(self, group.subspan(half));
    };
    visit(visit, all);
    return out;
}
}

bool wantsLevels(const render::MeshData& m) {
    return !m.levelsChosen && m.levels.empty() && m.layout.empty() && m.topology == render::Topology::Triangles &&
           m.indices.size() / 3 >= LevelSettings{}.leastTriangles * 4;
}

Status addLevels(render::MeshData& m, const LevelSettings& settings) {
    m.levels.clear();
    m.clusters.clear();
    m.levelIndices.clear();
    if (!settings.count) return {};
    if (!(settings.ratio > 0 && settings.ratio < 1)) return Error{ErrorCode::OutOfRange, "ratio", "expected a number between 0 and 1"};
    if (m.topology != render::Topology::Triangles) return Error{ErrorCode::Unsupported, "mesh.topology", "only meshes made of triangles have levels"};
    const auto vertices = render::vertexCount(m);
    std::vector<base::Vec3> positions(m.positions);
    if (positions.empty())
        for (std::uint32_t i = 0; i < vertices; ++i) positions.push_back(render::vertexPosition(m, i));
    std::vector<float> values(std::size_t(vertices) * attributes);
    float weights[attributes]{};
    const auto fill = [&](std::size_t at, std::size_t count, const auto& source, float weight) {
        if (source.empty()) return;
        std::fill_n(weights + at, count, weight);
        for (std::size_t i = 0; i < source.size(); ++i) std::copy_n(&source[i].x, count, &values[i * attributes + at]);
    };
    fill(0, 3, m.normals, .5f);
    if (!m.colors.empty()) {
        std::fill_n(weights + 3, 4, 1.f);
        for (std::size_t i = 0; i < m.colors.size(); ++i) std::copy_n(&m.colors[i].r, 4, &values[i * attributes + 3]);
    }
    if (!m.uvs.empty()) fill(7, 2, m.uvs, uvWeight(m, m.uvs));
    if (!m.uvs1.empty()) fill(9, 2, m.uvs1, uvWeight(m, m.uvs1));

    auto parts = m.submeshes;
    if (parts.empty()) parts.push_back({0, std::uint32_t(m.indices.size()), 0});
    // One chain of levels: of a part, or of a cluster, which begins with all of its triangles.
    struct Chain {
        std::uint32_t part, cluster;
        std::vector<std::uint32_t> source;
        double wanted;  // triangles of the first simpler level
        std::vector<render::MeshLevel> levels{};
        std::vector<std::uint32_t> indices{};

        void add(std::vector<std::uint32_t>& made, std::size_t vertices, float error) {
            const auto first = indices.size();
            indices.resize(first + made.size());
            meshopt_optimizeVertexCache(indices.data() + first, made.data(), made.size(), vertices);
            levels.push_back({part, cluster, std::uint32_t(first), std::uint32_t(made.size()), error});
        }
    };
    std::vector<Chain> chains;
    const auto piece = pieces(positions, m.indices);
    for (std::uint32_t part = 0; part < parts.size(); ++part) {
        const auto full = std::span(m.indices).subspan(parts[part].first, parts[part].count);
        const auto triangles = full.size() / 3;
        const auto most = settings.clusterTriangles;
        const bool large = !m.bends() && most && triangles > std::size_t(most) * 2;
        auto clusters = large ? split(positions, full, most) : std::vector<std::vector<std::uint32_t>>{};
        // Their outlines keep clusters from getting much simpler than 512 triangles each; the whole part goes on from there.
        chains.push_back({part, render::MeshLevel::whole, {full.begin(), full.end()}, large ? double(clusters.size()) * 512 : double(triangles) * settings.ratio});
        for (auto& cluster : clusters) {
            auto low = positions[cluster[0]], high = low;
            for (const auto i : cluster) {
                const auto& p = positions[i];
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            const auto wanted = double(cluster.size() / 3) * settings.ratio;
            chains.push_back({part, std::uint32_t(m.clusters.size()), std::move(cluster), wanted});
            m.clusters.push_back({part, low, high});
        }
    }
    // Each level comes from the full triangles, or of very many from the finest level that is still large.
    const auto simplify = [&](Chain& c) {
        unsigned options = meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive | meshopt_SimplifyPrune | meshopt_SimplifyErrorClamped;
        if (chains.size() > 1) options |= meshopt_SimplifySparse;
        if (c.cluster != render::MeshLevel::whole) c.add(c.source, vertices, 0);
        std::map<std::uint32_t, double> areas;  // Of its pieces.
        double whole = 0;
        for (std::size_t i = 0; i < c.source.size(); i += 3) {
            const auto area = areaOf(positions, &c.source[i]);
            areas[piece[c.source[i]]] += area;
            whole += area;
        }
        // Pieces that are left out are too small to see one by one, but not the thousand leaves of a tree. Up to a tenth of all
        // may be missing; more counts with its whole area.
        const auto missing = [&](const std::vector<std::uint32_t>& made) {
            auto lost = areas;
            for (std::size_t i = 0; i < made.size() && !lost.empty(); i += 3) lost.erase(piece[made[i]]);
            double area = 0;
            for (const auto& [_, each] : lost) area += each;
            return area > whole / 10 ? float(std::sqrt(area)) : 0.f;
        };
        std::vector<std::uint32_t> made;
        std::size_t before = c.source.size();
        float error = 0, start = 0;
        for (std::uint32_t i = 0; i < settings.count && c.wanted >= settings.leastTriangles; ++i, c.wanted *= settings.ratio) {
            made.resize(c.source.size());
            float off = 0;
            made.resize(meshopt_simplifyWithAttributes(made.data(), c.source.data(), c.source.size(), &positions[0].x, vertices, sizeof(base::Vec3), values.data(),
                                                       attributes * sizeof(float), weights, attributes, nullptr, std::size_t(c.wanted) * 3, FLT_MAX, options, &off));
            // Shapes that cannot get simpler have no use for more levels.
            if (made.empty() || made.size() > before - before / 8) break;
            before = made.size();
            error = std::max({error, start + off, missing(made)});
            c.add(made, vertices, error);
            if (c.source.size() / 3 > 65536) c.source = made, start = error;
        }
    };
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i; (i = next++) < chains.size();) simplify(chains[i]);
    };
    {
        std::vector<std::jthread> helpers;
        for (std::size_t i = 1; i < std::min<std::size_t>(std::thread::hardware_concurrency(), chains.size()); ++i) helpers.emplace_back(work);
        work();
    }
    for (auto& c : chains) {
        const auto first = std::uint32_t(m.levelIndices.size());
        for (auto level : c.levels) {
            level.first += first;
            m.levels.push_back(level);
        }
        m.levelIndices.insert(m.levelIndices.end(), c.indices.begin(), c.indices.end());
    }
    return {};
}

std::optional<ModelAsset> withLevels(const ModelAsset& model) {
    if (std::none_of(model.meshes.begin(), model.meshes.end(), [](const auto& each) { return wantsLevels(each.data); })) return {};
    auto out = model;
    for (auto& each : out.meshes)
        if (wantsLevels(each.data)) (void)addLevels(each.data);  // Its settings and what it is made of are fine.
    return out;
}
}
