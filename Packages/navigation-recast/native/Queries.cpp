// What scripts ask the meshes: ways, the nearest ground, rays, places by chance, and lines to look at.
#include "Queries.hpp"

namespace nav {
namespace {
constexpr int kMost = 1 << 16;  // Polygons of one way: with pieces of ten metres, hundreds of kilometres.

struct Asked {
    Mesh& mesh;
    const Filter& filter;
    dtNavMeshQuery& query;
    V3 reach;
};
// The first arguments of every question: mesh, filter, and how far around a place ground is looked for, across and up.
Asked asked(Navigation& n, const Args& a, std::uint32_t reach) {
    auto& mesh = n.mesh(a.text(0));
    const auto r = a.span<float>(reach);
    const auto& s = mesh.settings;
    const float across = r.size() > 0 && r[0] >= 0 ? r[0] : s.radius * 4 + s.cell * 2, up = r.size() > 1 && r[1] >= 0 ? r[1] : s.height * 2;
    return {mesh, n.filterOf(a.text(1)), mesh.query(0), {across, up, across}};
}
void add(std::vector<float>& to, V3 p) { to.insert(to.end(), {p.x, p.y, p.z}); }

// mesh, filter, reach, from, to -> [found, complete, for every corner x y z and the number of the link that starts there, or 0]
void path(Navigation& n, const Args& a, HaniyaValue& out) {
    n.answers.links.clear();
    const auto q = asked(n, a, 2);
    auto& numbers = n.answers.numbers;
    auto& refs = n.answers.longs;
    numbers.assign({0, 0}), refs.assign({q.mesh.era});
    const auto from = nearest(q.mesh, q.query, a.place(3), q.reach, q.filter), to = nearest(q.mesh, q.query, a.place(4), q.reach, q.filter);
    if (!from.polygon || !to.polygon) return give(n, out);
    const auto found = course(q.mesh, 0, from, to, q.filter, kMost);
    auto& query = q.mesh.query(0);
    V3 end = found.to;
    if (!found.complete) query.closestPointOnPoly(found.polygons.back(), raw(found.to), raw(end), nullptr);
    numbers[0] = 1, numbers[1] = found.complete && !found.cut;
    refs.insert(refs.end(), found.polygons.begin(), found.polygons.end());
    std::vector<float> corners(256 * 3);
    std::vector<unsigned char> flags(256);
    std::vector<dtPolyRef> at(256);
    int count = 0;
    for (;;) {
        const auto s = query.findStraightPath(raw(from.point), raw(end), found.polygons.data(), int(found.polygons.size()), corners.data(), flags.data(), at.data(), &count, int(flags.size()));
        if (!dtStatusDetail(s, DT_BUFFER_TOO_SMALL)) break;
        const auto more = flags.size() * 4;
        corners.resize(more * 3), flags.resize(more), at.resize(more);
    }
    for (int i = 0; i < count; ++i) {
        numbers.insert(numbers.end(), &corners[std::size_t(i) * 3], &corners[std::size_t(i) * 3] + 3);
        const auto* link = flags[std::size_t(i)] & DT_STRAIGHTPATH_OFFMESH_CONNECTION ? q.mesh.net().getOffMeshConnectionByRef(at[std::size_t(i)]) : nullptr;
        // Links that begin here are named in the order they come.
        numbers.push_back(link ? 1.f : 0.f);
        if (link) n.answers.links.push_back(n.linkOf(link->userId));
    }
    give(n, out);
}
void refs(Navigation& n, const Args&, HaniyaValue& out) { out = haniya::ext::makeBuffer(std::span<const std::uint64_t>(n.answers.longs)); }
void linksOf(Navigation& n, const Args&, HaniyaValue& out) { out = haniya::ext::makeBuffer(std::span<const Entity>(n.answers.links)); }

// mesh, filter, refs of a path
void valid(Navigation& n, const Args& a, HaniyaValue& out) {
    auto& mesh = n.mesh(a.text(0));
    const auto& filter = n.filterOf(a.text(1));
    const auto all = a.span<std::uint64_t>(2);
    auto& query = mesh.query(0);
    out = haniya::ext::makeBool(all.size() > 1 && all[0] == mesh.era && std::all_of(all.begin() + 1, all.end(), [&](auto ref) { return query.isValidPolyRef(ref, &filter); }));
}

// mesh, filter, reach, place -> [] or x y z and the kind
void near(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto q = asked(n, a, 2);
    const auto spot = nearest(q.mesh, q.query, a.place(3), q.reach, q.filter);
    n.answers.numbers.clear();
    if (spot.polygon) {
        unsigned char kind = 0;
        q.mesh.net().getPolyArea(spot.polygon, &kind);
        add(n.answers.numbers, spot.point), n.answers.numbers.push_back(kind);
    }
    give(n, out);
}

// mesh, filter, reach, from, to -> [] or hit, x y z, normal
void ray(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto q = asked(n, a, 2);
    const auto from = nearest(q.mesh, q.query, a.place(3), q.reach, q.filter);
    const V3 to = a.place(4);
    n.answers.numbers.clear();
    if (from.polygon) {
        float t = 0;
        V3 normal;
        std::vector<dtPolyRef> way(256);
        int count = 0;
        while (dtStatusDetail(q.query.raycast(from.polygon, raw(from.point), raw(to), &q.filter, &t, raw(normal), way.data(), &count, int(way.size())), DT_BUFFER_TOO_SMALL)) way.resize(way.size() * 4);
        const bool hit = t < 1;
        V3 at = hit ? from.point + (to - from.point) * t : to;
        // The ray is seen from above; the ground says how high it is there.
        if (count) q.query.getPolyHeight(way[std::size_t(count - 1)], raw(at), &at.y);
        n.answers.numbers.push_back(hit), add(n.answers.numbers, at), add(n.answers.numbers, normal);
    }
    give(n, out);
}

// mesh, filter, reach, place, most -> [] or distance, x y z, normal
void wall(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto q = asked(n, a, 2);
    const auto from = nearest(q.mesh, q.query, a.place(3), q.reach, q.filter);
    n.answers.numbers.clear();
    if (from.polygon) {
        float distance = 0;
        V3 at, normal;
        q.query.findDistanceToWall(from.polygon, raw(from.point), float(a.number(4)), &q.filter, &distance, raw(at), raw(normal));
        n.answers.numbers.push_back(distance), add(n.answers.numbers, at), add(n.answers.numbers, normal);
    }
    give(n, out);
}

// Numbers from 0 to below 1 for Detour, which asks a function without a word about who asks.
thread_local std::uint64_t dice;
float roll() {
    dice += 0x9e3779b97f4a7c15ull;
    auto z = dice;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull, z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return float((z ^ (z >> 31)) >> 40) / 16777216.f;
}
// mesh, filter, reach, chance, [] or place and radius -> [] or x y z
void chance(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto q = asked(n, a, 2);
    dice = std::uint64_t(a.number(3) * 9007199254740992.);
    const auto around = a.span<float>(4);
    n.answers.numbers.clear();
    dtPolyRef polygon = 0;
    V3 at;
    if (around.empty()) q.query.findRandomPoint(&q.filter, roll, &polygon, raw(at));
    else if (const auto from = nearest(q.mesh, q.query, a.place(4), q.reach, q.filter); from.polygon) {
        // Detour chooses among whole polygons that touch the circle, which may reach far out of it.
        const float radius = around[3];
        for (int tries = 0; tries < 64; ++tries) {
            q.query.findRandomPointAroundCircle(from.polygon, raw(from.point), radius, &q.filter, roll, &polygon, raw(at));
            if (polygon && flat(at - from.point) <= radius) break;
            polygon = 0;
        }
        if (!polygon) polygon = from.polygon, at = from.point;
    }
    if (polygon) q.query.getPolyHeight(polygon, raw(at), &at.y), add(n.answers.numbers, at);
    give(n, out);
}

// mesh, [x y z radius] -> lines: x y z x y z and a colour: 0 inner edges, 1 borders, 2 links; the kind of ground follows
void lines(Navigation& n, const Args& a, HaniyaValue& out) {
    const auto& mesh = n.mesh(a.text(0));
    const V3 center = a.place(1);
    const float radius = a.span<float>(1)[3];
    auto& to = n.answers.numbers;
    to.clear();
    for (const auto& [cell, tile] : mesh.tiles) {
        if (!tile.ref) continue;
        const auto* t = mesh.net().getTileByRef(tile.ref);
        for (int i = 0; i < t->header->polyCount; ++i) {
            const auto& p = t->polys[i];
            const auto corner = [&](int k) { const float* v = &t->verts[p.verts[k] * 3]; return V3{v[0], v[1], v[2]}; };
            const auto line = [&](V3 x, V3 y, float kind) {
                if (flat(x - center) > radius && flat(y - center) > radius) return;
                add(to, x), add(to, y), to.push_back(kind), to.push_back(p.getArea());
            };
            if (p.getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
                line(corner(0), corner(1), 2);
                continue;
            }
            for (int k = 0; k < p.vertCount; ++k) {
                const auto beside = p.neis[k];
                bool open = beside != 0 && !(beside & DT_EXT_LINK);
                if (beside & DT_EXT_LINK)
                    for (auto l = p.firstLink; l != DT_NULL_LINK; l = t->links[l].next) open |= t->links[l].edge == k;
                line(corner(k), corner((k + 1) % p.vertCount), open ? 0.f : 1.f);
            }
        }
    }
    give(n, out);
}
}

std::int32_t registerQueries(const haniya::ext::Host& host, Navigation* n, HaniyaExtError* err) {
    struct Entry {
        const char *name, *signature;
        HaniyaTsNativeFn fn;
    };
    constexpr Entry functions[]{
        {"nav_path", "(mesh: string, filter: string, reach: Float32Array, from: Float32Array, to: Float32Array) => Float32Array", run<path>},
        {"nav_refs", "() => BigUint64Array", run<refs>},
        {"nav_linksOf", "() => BigUint64Array", run<linksOf>},
        {"nav_valid", "(mesh: string, filter: string, refs: BigUint64Array) => boolean", run<valid>},
        {"nav_near", "(mesh: string, filter: string, reach: Float32Array, place: Float32Array) => Float32Array", run<near>},
        {"nav_ray", "(mesh: string, filter: string, reach: Float32Array, from: Float32Array, to: Float32Array) => Float32Array", run<ray>},
        {"nav_wall", "(mesh: string, filter: string, reach: Float32Array, place: Float32Array, most: number) => Float32Array", run<wall>},
        {"nav_random", "(mesh: string, filter: string, reach: Float32Array, chance: number, around: Float32Array) => Float32Array", run<chance>},
        {"nav_lines", "(mesh: string, around: Float32Array) => Float32Array", run<lines>},
    };
    for (const auto& f : functions)
        if (const auto code = host.registerFunction(f.name, f.signature, f.fn, n, err)) return code;
    return HANIYA_EXT_OK;
}
}
