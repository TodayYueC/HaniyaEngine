// Any flat outline or mesh as convex pieces of up to eight corners, which is what Box2D takes.
#include "Physics2D.hpp"
#include <algorithm>
#include <cmath>

namespace physics2d {
namespace {
float turn(b2Vec2 a, b2Vec2 b, b2Vec2 c) { return b2Cross(b2Sub(b, a), b2Sub(c, a)); }
bool convex(const std::vector<std::uint32_t>& ring, const Points& at) {
    for (std::size_t i = 0, n = ring.size(); i < n; ++i)
        if (turn(at[ring[i]], at[ring[(i + 1) % n]], at[ring[(i + 2) % n]]) < -1e-7f) return false;
    return true;
}
}

bool near(const Pose& a, const Pose& b) {
    return std::abs(a.p.x - b.p.x) < 1e-5f && std::abs(a.p.y - b.p.y) < 1e-5f && std::abs(a.q.c - b.q.c) < 1e-5f && std::abs(a.q.s - b.q.s) < 1e-5f;
}

Points hullOf(Points cloud) {
    std::sort(cloud.begin(), cloud.end(), [](b2Vec2 a, b2Vec2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    Points out;
    for (int side = 0; side < 2; ++side) {
        const auto start = out.size();
        for (const auto p : cloud) {
            while (out.size() >= start + 2 && turn(out[out.size() - 2], out.back(), p) <= 1e-9f) out.pop_back();
            out.push_back(p);
        }
        out.pop_back();
        std::reverse(cloud.begin(), cloud.end());
    }
    return out;
}

// Joins triangles along their common edges for as long as the result is convex.
std::vector<Points> piecesOf(const Points& corners, std::vector<std::uint32_t> triangles) {
    // Points at the same place are one.
    std::map<std::pair<std::int64_t, std::int64_t>, std::uint32_t> known;
    Points at;
    std::vector<std::uint32_t> of;
    for (const auto p : corners) {
        const auto [found, fresh] = known.try_emplace({std::llround(p.x * 1e5), std::llround(p.y * 1e5)}, std::uint32_t(at.size()));
        if (fresh) at.push_back(p);
        of.push_back(found->second);
    }
    std::vector<std::vector<std::uint32_t>> rings;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> edges;  // From, to: the ring that has it.
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        std::uint32_t a = of[triangles[i]], b = of[triangles[i + 1]], c = of[triangles[i + 2]];
        const float area = turn(at[a], at[b], at[c]);
        if (std::abs(area) < 1e-9f) continue;  // Seen from the side.
        if (area < 0) std::swap(b, c);
        for (const auto& e : {std::pair{a, b}, {b, c}, {c, a}}) edges[e] = rings.size();
        rings.push_back({a, b, c});
    }
    for (std::size_t i = 0; i < rings.size(); ++i) {
        for (bool joined = true; joined && !rings[i].empty();) {
            joined = false;
            for (std::size_t k = 0; k < rings[i].size() && !joined; ++k) {
                const auto a = rings[i][k], b = rings[i][(k + 1) % rings[i].size()];
                const auto over = edges.find({b, a});
                if (over == edges.end() || over->second == i) continue;
                const auto other = over->second;
                auto& theirs = rings[other];
                if (rings[i].size() + theirs.size() - 2 > B2_MAX_POLYGON_VERTICES) continue;
                std::vector<std::uint32_t> both;
                for (std::size_t j = 0; j < rings[i].size(); ++j) both.push_back(rings[i][(k + 1 + j) % rings[i].size()]);
                const auto start = std::size_t(std::find(theirs.begin(), theirs.end(), a) - theirs.begin());
                for (std::size_t j = 1; j + 1 < theirs.size(); ++j) both.push_back(theirs[(start + j) % theirs.size()]);
                if (!convex(both, at)) continue;
                rings[i] = std::move(both);
                theirs.clear();
                edges.erase({a, b}), edges.erase({b, a});
                for (auto& [edge, ring] : edges) if (ring == other) ring = i;
                joined = true;
            }
        }
    }
    std::vector<Points> out;
    for (const auto& ring : rings) {
        if (ring.empty()) continue;
        Points one;
        for (const auto i : ring) one.push_back(at[i]);
        out.push_back(std::move(one));
    }
    return out;
}

std::vector<Points> piecesOfOutline(Points outline) {
    if (outline.size() < 3) wrong("an outline needs at least three points");
    float area = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) area += b2Cross(outline[i], outline[(i + 1) % outline.size()]);
    if (area < 0) std::reverse(outline.begin(), outline.end());
    // Cuts off one corner after the other that has no other point inside.
    std::vector<std::uint32_t> left(outline.size()), triangles;
    for (std::uint32_t i = 0; i < left.size(); ++i) left[i] = i;
    while (left.size() > 2) {
        bool cut = false;
        for (std::size_t i = 0; i < left.size() && !cut; ++i) {
            const auto n = left.size();
            const auto ia = left[(i + n - 1) % n], ib = left[i], ic = left[(i + 1) % n];
            const auto a = outline[ia], b = outline[ib], c = outline[ic];
            const float corner = turn(a, b, c);
            if (corner < -1e-9f) continue;
            const bool inside = corner > 1e-9f && std::any_of(left.begin(), left.end(), [&](std::uint32_t k) {
                const auto p = outline[k];
                return k != ia && k != ib && k != ic && turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0;
            });
            if (inside) continue;
            if (corner > 1e-9f) triangles.insert(triangles.end(), {ia, ib, ic});
            left.erase(left.begin() + std::ptrdiff_t(i));
            cut = true;
        }
        if (!cut) wrong("the outline crosses itself");
    }
    return piecesOf(outline, std::move(triangles));
}
}
