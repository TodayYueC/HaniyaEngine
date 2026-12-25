// From ground to one piece of a navigation mesh, by Recast. Runs on any thread and gives the same bytes on every one.
#include "Ground.hpp"
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourAlloc.h>
#include <Recast.h>
#include <algorithm>

namespace nav {
namespace {
template<class T, void (*Free)(T*)> struct Freed { void operator()(T* p) const { Free(p); } };
using Field = std::unique_ptr<rcHeightfield, Freed<rcHeightfield, rcFreeHeightField>>;
using Compact = std::unique_ptr<rcCompactHeightfield, Freed<rcCompactHeightfield, rcFreeCompactHeightfield>>;
using Contours = std::unique_ptr<rcContourSet, Freed<rcContourSet, rcFreeContourSet>>;
using Poly = std::unique_ptr<rcPolyMesh, Freed<rcPolyMesh, rcFreePolyMesh>>;
using Detail = std::unique_ptr<rcPolyMeshDetail, Freed<rcPolyMeshDetail, rcFreePolyMeshDetail>>;

void need(bool done, const char* what) { if (!done) wrong(std::string("navigation: ") + what + " failed for a piece of the mesh; it is out of memory, or the ground is too detailed for its cell"); }

struct Found {
    std::vector<const Source*> sources;
    std::vector<const Mark*> marks;
    std::vector<const Way*> ways;
    std::uint64_t hash = 0;
};

// What of the world belongs to the piece, in an order that does not depend on who came first.
Found gather(const Settings& s, const World& world, int x, int z, const Baked* base) {
    Found out;
    const auto box = around(s, x, z);
    const auto pick = [&](const auto& all, auto& to, auto&& meets) {
        for (const auto& one : all) if (meets(*one)) to.push_back(one.get());
        std::stable_sort(to.begin(), to.end(), [](const auto* a, const auto* b) { return a->hash < b->hash; });
    };
    pick(world.sources, out.sources, [&](const Source& a) { return !a.indices.empty() && a.bounds.meets(box); });
    pick(world.marks, out.marks, [&](const Mark& a) { return a.bounds.meets(box); });
    const auto at = [&](float v) { return int(std::floor(v / s.side())); };
    const auto here = [&](V3 p) { return at(p.x) == x && at(p.z) == z; };
    pick(world.ways, out.ways, [&](const Way& a) { return here(a.from) || here(a.to); });  // Where one lands, Detour keeps room for the way back.
    if (out.sources.empty() && !base) return out;
    Hash h;
    h.add(x), h.add(z);  // Pieces of one large source are not each other.
    for (const auto* a : out.sources) h.add(a->hash);
    h.add(out.sources.size());
    for (const auto* a : out.marks) h.add(a->hash);
    h.add(out.marks.size());
    for (const auto* a : out.ways) h.add(a->hash);
    if (base) h.add(base->ground.hash);
    out.hash = h.value | 1;
    return out;
}

void rasterize(rcContext& ctx, const Settings& s, const Box& box, const Found& found, rcHeightfield& field, int climb) {
    const float steep = std::cos(s.slope);
    std::vector<float> corners;
    std::vector<unsigned char> areas;
    for (const auto* source : found.sources) {
        corners.clear(), areas.clear();
        source->near(box, [&](std::uint32_t t) {
            V3 p[3];
            Box own;
            for (std::uint32_t k = 0; k < 3; ++k) p[k] = source->points[source->indices[t * 3 + k]], own.add(p[k]);
            if (!own.meets(box)) return;
            const V3 a = p[1] - p[0], b = p[2] - p[0], n{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
            for (const auto& c : p) corners.insert(corners.end(), {c.x, c.y, c.z});
            areas.push_back(!source->solid && n.y > steep * length(n) ? source->area : RC_NULL_AREA);
        });
        if (!areas.empty()) need(rcRasterizeTriangles(&ctx, corners.data(), areas.data(), int(areas.size()), field, climb), "rasterizing");
    }
}

Measured measure(const rcHeightfield& field) {
    Measured out;
    out.bottom = out.top = field.bmin[1];
    std::vector<std::vector<Span>> columns(std::size_t(field.width) * std::size_t(field.height));
    for (std::size_t i = 0; i < columns.size(); ++i)
        for (const auto* span = field.spans[i]; span; span = span->next) {
            columns[i].push_back({static_cast<std::uint16_t>(span->smin), static_cast<std::uint16_t>(span->smax), static_cast<std::uint8_t>(span->area)});
            out.top = std::max(out.top, field.bmin[1] + float(span->smax) * field.ch);
        }
    out.packed = packColumns(columns);
    Hash h;
    h.add(out.packed.data(), out.packed.size()), h.add(out.bottom);
    out.hash = h.value;
    return out;
}

void restore(rcContext& ctx, const Measured& from, float rise, rcHeightfield& field, int climb) {
    // The bottom may be another one now.
    const int up = int(std::floor((from.bottom - field.bmin[1]) / rise + 0.5f));
    const auto columns = unpackColumns(from.packed, std::size_t(field.width) * std::size_t(field.height));
    for (std::size_t i = 0; i < columns.size(); ++i)
        for (const auto& s : columns[i])
            need(rcAddSpan(&ctx, field, int(i) % field.width, int(i) / field.width, static_cast<unsigned short>(s.low + up), static_cast<unsigned short>(s.high + up), s.area, climb), "adding what was measured");
}

void mark(rcContext& ctx, const Settings& s, const Found& found, rcCompactHeightfield& field, bool blocked) {
    for (const auto* m : found.marks) {
        if ((m->area == kBlocked) != blocked || m->outline.size() < 3) continue;
        std::vector<float> outline;
        for (const auto& p : m->outline) outline.insert(outline.end(), {p.x, 0, p.z});
        // Whoever stands lower than this above the ground meets a thing that hangs there.
        rcMarkConvexPolyArea(&ctx, outline.data(), int(m->outline.size()), m->low - (blocked ? s.height : s.climb), m->high + s.rise, m->area, field);
    }
}

// Recast counts heights in steps and rounds them up. These are the heights of the ground itself, where there is a triangle.
void lower(std::vector<std::uint8_t>& piece, const Settings& s, const Found& found, float rise) {
    auto& head = *reinterpret_cast<dtMeshHeader*>(piece.data());
    auto* verts = reinterpret_cast<float*>(piece.data() + dtAlign4(sizeof(dtMeshHeader)));
    auto* more = reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(verts) + dtAlign4(int(sizeof(float)) * 3 * head.vertCount) + dtAlign4(int(sizeof(dtPoly)) * head.polyCount) +
                                          dtAlign4(int(sizeof(dtLink)) * head.maxLinkCount) + dtAlign4(int(sizeof(dtPolyDetail)) * head.detailMeshCount));
    const float far = rise * 2 + s.cell * 2;
    const auto set = [&](float* v, float rounded) {
        const float x = v[0], z = v[2], guess = v[1] - rounded;
        float best = guess, off = far;
        Box here;
        here.add(V3{x, 0, z});
        for (const auto* source : found.sources)
            source->near(here, [&](std::uint32_t t) {
                const auto& a = source->points[source->indices[t * 3]];
                const V3 b = source->points[source->indices[t * 3 + 1]] - a, c = source->points[source->indices[t * 3 + 2]] - a;
                const float area = b.x * c.z - b.z * c.x;
                if (std::fabs(area) < 1e-9f) return;
                const float u = ((x - a.x) * c.z - (z - a.z) * c.x) / area, w = (b.x * (z - a.z) - b.z * (x - a.x)) / area;
                if (u < -1e-3f || w < -1e-3f || u + w > 1.001f) return;
                const float y = a.y + u * b.y + w * c.y;
                if (std::fabs(y - guess) < off) off = std::fabs(y - guess), best = y;
            });
        v[1] = best;
    };
    for (int i = 0; i < head.vertCount - head.offMeshConCount * 2; ++i) set(verts + i * 3, rise * 0.5f);
    for (int i = 0; i < head.detailVertCount; ++i) set(more + i * 3, rise * 1.5f);
}
}

Piece build(const Settings& s, const World& world, int x, int z, std::uint64_t before, const Baked* baked, bool keepMeasured) {
    Piece out;
    const auto found = gather(s, world, x, z, baked);
    out.hash = found.hash, out.same = out.hash == before;
    if (out.same || !out.hash) return out;
    if (baked && found.sources.empty() && found.marks.empty() && found.ways.empty()) return out.bytes = baked->bytes, out;
    const auto* base = baked ? &baked->ground : nullptr;
    rcContext ctx(false);
    const auto box = around(s, x, z);
    const int border = s.border(), wide = s.tile + border * 2;

    // As high as what is there; higher than Recast can count, steps get coarser.
    float low = base ? base->bottom : 1e30f, high = -1e30f;
    for (const auto* source : found.sources)
        source->near(box, [&](std::uint32_t t) {
            for (std::uint32_t k = 0; k < 3; ++k) {
                const auto y = source->points[source->indices[t * 3 + k]].y;
                low = std::min(low, y), high = std::max(high, y);
            }
        });
    if (base) high = std::max(high, base->top);
    if (low > high) return out;
    // On the same steps wherever the bottom is, so that pieces fit each other.
    const float rise = base ? s.rise : std::max(s.rise, (high - low) / float(RC_SPAN_MAX_HEIGHT - 8));
    const float bottom = base && base->bottom <= low ? base->bottom : std::floor(low / rise - 1) * rise;
    const float bmin[3]{box.low.x, bottom, box.low.z}, bmax[3]{box.high.x, high + s.height, box.high.z};
    const int tall = std::max(3, int(std::ceil(s.height / rise))), climb = int(std::floor(s.climb / rise)), radius = int(std::ceil(s.radius / s.cell));

    Field field(rcAllocHeightfield());
    need(field && rcCreateHeightfield(&ctx, *field, wide, wide, bmin, bmax, s.cell, rise), "making room");
    if (base) restore(ctx, *base, rise, *field, climb);
    rasterize(ctx, s, box, found, *field, climb);
    if (keepMeasured) out.measured = measure(*field);
    rcFilterLowHangingWalkableObstacles(&ctx, climb, *field);
    rcFilterLedgeSpans(&ctx, tall, climb, *field);
    rcFilterWalkableLowHeightSpans(&ctx, tall, *field);

    Compact open(rcAllocCompactHeightfield());
    need(open && rcBuildCompactHeightfield(&ctx, tall, climb, *field, *open), "finding open ground");
    field.reset();
    mark(ctx, s, found, *open, true);
    need(rcErodeWalkableArea(&ctx, radius, *open), "keeping away from walls");
    mark(ctx, s, found, *open, false);
    need(rcBuildDistanceField(&ctx, *open) && rcBuildRegions(&ctx, *open, border, s.smallest * s.smallest, 400), "finding regions");

    Contours contours(rcAllocContourSet());
    need(contours && rcBuildContours(&ctx, *open, 1.3f, int(s.edge / s.cell), *contours), "finding outlines");
    if (!contours->nconts) return out;
    Poly poly(rcAllocPolyMesh());
    need(poly && rcBuildPolyMesh(&ctx, *contours, DT_VERTS_PER_POLYGON, *poly), "making polygons");
    Detail detail(rcAllocPolyMeshDetail());
    need(detail && rcBuildPolyMeshDetail(&ctx, *poly, *open, s.cell * 6, std::max(s.detail, rise), *detail), "measuring heights");
    if (!poly->npolys) return out;
    if (poly->nverts >= 0xffff) wrong("navigation: a piece of the mesh has more than 65534 corners; give the mesh a smaller `tile` or larger `cell`");
    std::fill(poly->flags, poly->flags + poly->npolys, static_cast<unsigned short>(1));

    std::vector<float> ends, reach;
    std::vector<unsigned short> flags;
    std::vector<unsigned char> areas, both;
    std::vector<unsigned> ids;
    for (const auto* w : found.ways) {
        ends.insert(ends.end(), {w->from.x, w->from.y, w->from.z, w->to.x, w->to.y, w->to.z});
        reach.push_back(w->radius), flags.push_back(1), areas.push_back(w->area), both.push_back(w->both ? DT_OFFMESH_CON_BIDIR : 0), ids.push_back(unsigned(w->hash));
    }
    dtNavMeshCreateParams p{};
    p.verts = poly->verts, p.vertCount = poly->nverts, p.polys = poly->polys, p.polyFlags = poly->flags, p.polyAreas = poly->areas, p.polyCount = poly->npolys, p.nvp = poly->nvp;
    p.detailMeshes = detail->meshes, p.detailVerts = detail->verts, p.detailVertsCount = detail->nverts, p.detailTris = detail->tris, p.detailTriCount = detail->ntris;
    p.offMeshConVerts = ends.data(), p.offMeshConRad = reach.data(), p.offMeshConFlags = flags.data(), p.offMeshConAreas = areas.data(), p.offMeshConDir = both.data(), p.offMeshConUserID = ids.data();
    p.offMeshConCount = int(ids.size());
    p.tileX = x, p.tileY = z;
    std::copy(poly->bmin, poly->bmin + 3, p.bmin), std::copy(poly->bmax, poly->bmax + 3, p.bmax);
    p.walkableHeight = s.height, p.walkableRadius = s.radius, p.walkableClimb = s.climb, p.cs = s.cell, p.ch = rise, p.buildBvTree = true;
    unsigned char* data = nullptr;
    int size = 0;
    need(dtCreateNavMeshData(&p, &data, &size), "writing it down");
    out.bytes.assign(data, data + size);
    dtFree(data);
    lower(out.bytes, s, found, rise);
    return out;
}
}
