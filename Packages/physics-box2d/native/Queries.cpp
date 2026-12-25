// What scripts ask the world: rays, moving shapes, overlaps, contacts, penetrations, and steps of a character.
#include "Functions.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace physics2d {
namespace {
using namespace haniya::ext;
enum : std::uint32_t { kSensors = 1, kAll = 2, kStill = 4 };  // As in src/queries.ts.

// Which things a question is about.
struct About {
    Physics2D& p;
    std::uint64_t mask;
    std::span<const Entity> except;
    std::uint32_t flags;
    const ShapeInfo* takes(b2ShapeId id) const {
        const auto* info = p.infoOf(id);
        if (!info || (info->sensor && !(flags & kSensors))) return nullptr;
        if (flags & kStill && b2Body_GetType(b2Shape_GetBody(id)) != b2_staticBody) return nullptr;
        for (const auto e : except) if (info->owner == e || info->part == e) return nullptr;
        return info;
    }
    b2QueryFilter filter() const { return {~0ull, mask}; }
};
About about(Physics2D& p, const Args& a, std::uint32_t first) {
    const auto wanted = a.span<std::uint8_t>(first);
    std::uint64_t mask = wanted.empty() ? ~0ull : 0;
    for (std::size_t i = 0; i < wanted.size(); ++i) if (wanted[i]) mask |= 1ull << i;
    return {p, mask, a.span<Entity>(first + 1), std::uint32_t(a.number(first + 2))};
}

// Nearest first, one row for a part: its first hit, or for overlaps its deepest.
void give(Physics2D& p, HaniyaValue* out, bool deepest) {
    auto &found = p.answers.found;
    auto &rows = p.answers.rows;
    auto &entities = p.answers.entities;
    std::stable_sort(found.begin(), found.end(), [&](const Found& a, const Found& b) {
        if (a.question != b.question) return a.question < b.question;
        return a.distance != b.distance ? (deepest ? a.distance > b.distance : a.distance < b.distance) : a.part < b.part;
    });
    rows.clear(), entities.clear();
    std::size_t first = 0;
    for (std::size_t i = 0; i < found.size(); ++i) {
        if (found[i].question != found[first].question) first = i;
        const auto& f = found[i];
        if (std::any_of(found.begin() + std::ptrdiff_t(first), found.begin() + std::ptrdiff_t(i), [&](const Found& b) { return b.part == f.part; })) continue;
        const float units = p.settings.unitsPerMetre;
        rows.insert(rows.end(), {f.question, f.distance * units, f.point.x * units, f.point.y * units, f.normal.x, f.normal.y});
        entities.insert(entities.end(), {f.owner, f.part});
    }
    *out = makeBuffer(std::span<const float>(rows));
}

struct Cast {
    const About& about;
    float question, length;
    bool all;
    float best = 2;
};
float onCast(b2ShapeId id, b2Vec2 point, b2Vec2 normal, float fraction, void* user) {
    auto& c = *static_cast<Cast*>(user);
    const auto* info = c.about.takes(id);
    if (!info) return -1;
    if (!c.all) {
        if (fraction >= c.best) return c.best;
        if (c.best <= 1) c.about.p.answers.found.pop_back();
        c.best = fraction;
    }
    c.about.p.answers.found.push_back({c.question, fraction * c.length, point, normal, info->owner, info->part});
    return c.all ? 1 : fraction;
}

// rays: from, direction of length 1 and distance, 5 numbers each.
int32_t cast(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics2D*>(user);
        const Args a{args, count};
        const auto rays = a.span<float>(0);
        const auto which = about(p, a, 1);
        p.answers.found.clear();
        for (std::size_t i = 0; i + 5 <= rays.size(); i += 5) {
            const float length = rays[i + 4] * p.in();
            Cast c{which, float(i / 5), length, (which.flags & kAll) != 0};
            b2World_CastRay(p.world, p.in(&rays[i]), b2MulSV(length, {rays[i + 2], rays[i + 3]}), which.filter(), onCast, &c);
        }
        give(p, out, false);
    });
}

// Of the kind and [width, height, angle], around the origin.
b2ShapeProxy proxyOf(const Physics2D& p, std::string_view kind, const float* n) {
    const b2Vec2 half = b2MulSV(0.5f, p.in(n));
    if (!(half.x > 0 && half.y > 0)) wrong("the shape of a question needs a size above 0");
    const b2Rot turn = b2MakeRot(n[2]);
    if (kind == "box") {
        b2Vec2 corners[]{{-half.x, -half.y}, {half.x, -half.y}, {half.x, half.y}, {-half.x, half.y}};
        for (auto& c : corners) c = b2RotateVector(turn, c);
        return b2MakeProxy(corners, 4, 0);
    }
    const float radius = kind == "circle" ? std::max(half.x, half.y) : std::min(half.x, half.y), rest = kind == "circle" ? 0 : std::max(half.x, half.y) - radius;
    const b2Vec2 along = b2RotateVector(turn, half.x > half.y ? b2Vec2{rest, 0} : b2Vec2{0, rest});
    const b2Vec2 ends[]{b2Neg(along), along};
    return b2MakeProxy(ends, rest > 0 ? 2 : 1, radius);
}

// kind, [width, height, angle, at, direction, distance]
int32_t sweep(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics2D*>(user);
        const Args a{args, count};
        const auto n = a.span<float>(1);
        const auto which = about(p, a, 2);
        const auto proxy = proxyOf(p, a.text(0), n.data());
        p.answers.found.clear();
        const float length = n[7] * p.in();
        Cast c{which, 0, length, (which.flags & kAll) != 0};
        b2World_CastShape(p.world, p.in(&n[3]), &proxy, b2MulSV(length, {n[5], n[6]}), which.filter(), onCast, &c);
        give(p, out, false);
    });
}

// How deep a shape of the world is in a proxy, and where.
void deep(const About& which, b2ShapeId id, const b2ShapeProxy& proxy, b2Vec2 at, float question) {
    const auto* info = which.takes(id);
    if (!info) return;
    // The way out: half planes of the shape's own, or towards the nearest point of its core.
    const auto point = b2Shape_GetClosestPoint(id, at);
    float reach = 0;
    b2Vec2 away = b2Sub(at, point);
    float distance = 0;
    const b2Vec2 normal = b2GetLengthAndNormalize(&distance, away);
    for (int i = 0; i < proxy.count; ++i) reach = std::max(reach, -b2Dot(proxy.points[i], normal));
    which.p.answers.found.push_back({question, std::max(reach + proxy.radius - distance, 0.f), point, normal, info->owner, info->part});
}

// kind, [width, height, angle, at]
int32_t overlap(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics2D*>(user);
        const Args a{args, count};
        const auto n = a.span<float>(1);
        const auto which = about(p, a, 2);
        const auto proxy = proxyOf(p, a.text(0), n.data());
        p.answers.found.clear();
        struct Context {
            const About& which;
            const b2ShapeProxy& proxy;
            b2Vec2 at;
        } context{which, proxy, p.in(&n[3])};
        b2World_OverlapShape(p.world, context.at, &proxy, which.filter(), [](b2ShapeId id, void* c) {
            const auto& x = *static_cast<Context*>(c);
            deep(x.which, id, x.proxy, x.at, 0);
            return true;
        }, &context);
        give(p, out, true);
    });
}

// What touches an entity now; or for null, everything that is deeper in something than a number.
int32_t contacts(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics2D*>(user);
        const Args a{args, count};
        p.answers.found.clear(), p.answers.asked.clear();
        const auto look = [&](const Thing& t, Entity only, float least) {
            std::vector<b2ContactData> all(std::size_t(b2Body_GetContactCapacity(t.id)));
            all.resize(std::size_t(b2Body_GetContactData(t.id, all.data(), int(all.size()))));
            for (const auto& c : all) {
                const auto *ia = p.infoOf(c.shapeIdA), *ib = p.infoOf(c.shapeIdB);
                const bool first = ia->owner == t.entity;
                const auto &mine = first ? *ia : *ib, &other = first ? *ib : *ia;
                if (only && mine.part != only && mine.owner != only) continue;
                const auto from = b2Body_GetWorldCenter(b2Shape_GetBody(c.shapeIdA));
                for (int i = 0; i < c.manifold.pointCount; ++i) {
                    const float depth = -c.manifold.points[i].separation;
                    if (depth < least) continue;
                    p.answers.found.push_back({float(p.answers.asked.size()), depth, b2Add(from, c.manifold.points[i].anchorA), first ? b2Neg(c.manifold.normal) : c.manifold.normal, other.owner, other.part});
                }
            }
            p.answers.asked.push_back(t.entity);
        };
        if (const auto e = a.entity(0)) {
            const auto* t = p.things.find(e);
            if (const auto* one = t ? nullptr : p.placed.find(e)) t = p.things.find(one->owner);
            if (!t) wrong("the entity has no Body or Collider, or not yet: bodies are made in the first physics step after their components");
            look(*t, e, -FLT_MAX);
        } else {
            const float least = float(a.number(1)) * p.in();
            p.things.each([&](Thing& t) { if (t.role == Role::Body) look(t, 0, least); });
        }
        give(p, out, true);
    });
}

// A capsule that slides along what is in its way: [width, height, at, way], how steep a floor may be as its cosine. Gives where it is and
// [grounded, normal of the ground]; hits() names what it stands on and what it touched.
int32_t slide(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics2D*>(user);
        const Args a{args, count};
        const auto n = a.span<float>(0);
        const auto which = about(p, a, 1);
        const float steep = float(a.number(4));
        const b2Vec2 half = b2MulSV(0.5f, p.in(&n[0]));
        const float radius = std::min(half.x, half.y), rest = std::max(half.y - radius, 0.005f);
        if (!(radius > 0)) wrong("the capsule needs a size above 0");
        const b2Capsule mover{{0, -rest}, {0, rest}, radius};
        struct Plane {
            b2CollisionPlane plane;
            const ShapeInfo* info;
        };
        struct Context {
            const About& which;
            bool rising;
            std::vector<Plane> planes{};
        };
        b2Vec2 at = p.in(&n[2]);
        const b2Vec2 way = p.in(&n[4]), goal = b2Add(at, way);
        Context c{which, way.y > 1e-6f};
        const auto look = [&] {
            c.planes.clear();
            b2World_CollideMover(p.world, at, &mover, which.filter(), [](b2ShapeId id, const b2PlaneResult* r, void* user) {
                auto& c = *static_cast<Context*>(user);
                const auto* info = r->hit ? c.which.takes(id) : nullptr;
                if (!info) return true;
                if (info->oneWay && (c.rising || r->plane.normal.y < 0.7f || r->plane.offset < -0.05f)) return true;
                c.planes.push_back({{r->plane, FLT_MAX, 0, true}, info});
                return true;
            }, &c);
        };
        for (int round = 0; round < 5; ++round) {
            look();
            std::vector<b2CollisionPlane> planes;
            for (const auto& one : c.planes) planes.push_back(one.plane);
            const b2Vec2 step = b2SolvePlanes(b2Sub(goal, at), planes.data(), int(planes.size())).delta;
            // As far as there is room, so that nothing thin is skipped.
            const b2Vec2 ends[]{mover.center1, mover.center2};
            const auto proxy = b2MakeProxy(ends, 2, radius * 0.9f);
            struct Room {
                const Context& c;
                float fraction = 1;
            } room{c};
            b2World_CastShape(p.world, at, &proxy, step, which.filter(), [](b2ShapeId id, b2Vec2, b2Vec2 normal, float fraction, void* user) {
                auto& r = *static_cast<Room*>(user);
                const auto* info = r.c.which.takes(id);
                if (!info || fraction == 0 || (info->oneWay && (r.c.rising || normal.y < 0.7f))) return -1.f;
                return r.fraction = std::min(r.fraction, fraction);
            }, &room);
            const b2Vec2 moved = b2MulSV(room.fraction, step);
            at = b2Add(at, moved);
            if (b2LengthSquared(moved) < 1e-8f) break;
        }
        look();
        p.answers.rows.assign({at.x * p.settings.unitsPerMetre, at.y * p.settings.unitsPerMetre, 0, 0, 0});
        p.answers.entities.clear();
        const Plane* ground = nullptr;
        for (const auto& one : c.planes)
            if (one.plane.plane.normal.y >= steep && (!ground || one.plane.plane.normal.y > ground->plane.plane.normal.y)) ground = &one;
        if (ground) p.answers.rows[2] = 1, p.answers.rows[3] = ground->plane.plane.normal.x, p.answers.rows[4] = ground->plane.plane.normal.y, p.answers.entities = {ground->info->owner, ground->info->part};
        for (const auto& one : c.planes) if (&one != ground) p.answers.entities.insert(p.answers.entities.end(), {one.info->owner, one.info->part});
        *out = makeBuffer(std::span<const float>(p.answers.rows));
    });
}

int32_t hits(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(static_cast<Physics2D*>(user)->answers.entities)), HANIYA_EXT_OK; }
int32_t askers(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(static_cast<Physics2D*>(user)->answers.asked)), HANIYA_EXT_OK; }
}

int32_t registerQueries(const Host& host, Physics2D* p, HaniyaExtError* err) {
    struct {
        const char* name;
        const char* type;
        HaniyaTsNativeFn fn;
    } const all[]{
        {"physics2d_cast", "(rays: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", cast},
        {"physics2d_sweep", "(shape: string, numbers: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", sweep},
        {"physics2d_overlap", "(shape: string, numbers: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", overlap},
        {"physics2d_contacts", "(entity: bigint | null, deeper: number) => Float32Array", contacts},
        {"physics2d_slide", "(numbers: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number, steep: number) => Float32Array", slide},
        {"physics2d_hits", "() => BigUint64Array", hits},
        {"physics2d_askers", "() => BigUint64Array", askers},
    };
    for (const auto& f : all)
        if (const auto code = host.registerFunction(f.name, f.type, f.fn, p, err)) return code;
    return HANIYA_EXT_OK;
}
}
