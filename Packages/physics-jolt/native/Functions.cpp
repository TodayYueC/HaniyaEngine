// Settings, pushes, shapes made while the game runs, and what the package tells about itself.
#include "Functions.hpp"
#include "Plan.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>

namespace physics {
namespace {
using namespace haniya::ext;
Physics& self(void* user) { return *static_cast<Physics*>(user); }

int32_t layers(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        std::vector<std::string> names;
        const auto text = a.text(0);
        for (std::size_t i = 0; i <= text.size();) {
            const auto end = std::min(text.find('\n', i), text.size());
            names.emplace_back(text.substr(i, end - i));
            i = end + 1;
        }
        const auto pairs = a.span<std::uint32_t>(1);
        auto& p = self(user);
        // A module that runs again after a change of the game says the same as before.
        Layers next;
        next.set(names, pairs);
        bool same = p.layers.names() == names;
        for (std::uint32_t i = 0; same && i < names.size(); ++i)
            for (std::uint32_t k = 0; same && k < names.size(); ++k) same = next.meet(i, k) == p.layers.meet(i, k);
        if (!same) p.setLayers(std::move(names), pairs);
    });
}

// steps, threads, bodies, pairs, contacts, sleepSpeed, sleepSeconds; below 0 leaves one as it is.
int32_t settings(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        const auto n = Args{args, count}.span<double>(0);
        auto next = p.settings;
        const auto whole = [&](std::size_t i, std::uint32_t& to) { if (n[i] >= 0) to = std::uint32_t(n[i]); };
        whole(0, next.steps), whole(1, next.threads), whole(2, next.bodies), whole(3, next.pairs), whole(4, next.contacts);
        if (n[5] >= 0) next.sleepSpeed = float(n[5]);
        if (n[6] >= 0) next.sleepSeconds = float(n[6]);
        if (next.bodies > JPH::BodyID::cMaxBodyIndex || next.pairs > JPH::PhysicsSystem::cMaxBodyPairsLimit || next.contacts > JPH::PhysicsSystem::cMaxContactConstraintsLimit)
            wrong("limits can be up to " + std::to_string(JPH::BodyID::cMaxBodyIndex) + " bodies, " + std::to_string(JPH::PhysicsSystem::cMaxBodyPairsLimit) + " pairs and " + std::to_string(JPH::PhysicsSystem::cMaxContactConstraintsLimit) + " contacts");
        if (std::tie(next.threads, next.bodies, next.pairs, next.contacts, next.sleepSpeed, next.sleepSeconds) !=
            std::tie(p.settings.threads, p.settings.bodies, p.settings.pairs, p.settings.contacts, p.settings.sleepSpeed, p.settings.sleepSeconds)) p.relayer = true;
        p.settings = next;
    });
}

int32_t gravity(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        if (count) p.gravity = vec(Args{args, count}.span<float>(0).data());
        thread_local float now[3];
        p.gravity.StoreFloat3(reinterpret_cast<JPH::Float3*>(now));
        *out = makeBuffer(std::span<const float>(now));
    });
}

int32_t push(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        const auto n = a.span<float>(2);
        self(user).pushes.push_back({Push::Kind(std::uint32_t(a.number(1))), a.entity(0), vec(n.data()), n.size() > 3 ? vec(&n[3]) : Vec3::sZero(), n.size() > 3});
    });
}

std::vector<JPH::Float3> points(std::span<const float> flat) {
    std::vector<JPH::Float3> out;
    for (std::size_t i = 0; i + 2 < flat.size(); i += 3) out.emplace_back(flat[i], flat[i + 1], flat[i + 2]);
    return out;
}
int32_t putMesh(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        const auto at = points(a.span<float>(1));
        const auto indices = a.span<std::uint32_t>(2);
        for (const auto i : indices) if (i >= at.size()) wrong("an index is outside the positions", HANIYA_EXT_OUT_OF_RANGE);
        self(user).shapes.put(std::string(a.text(0)), meshShape(at, indices, false));
    });
}
int32_t putHull(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        std::vector<Vec3> cloud;
        for (const auto& p : points(a.span<float>(1))) cloud.emplace_back(p);
        self(user).shapes.put(std::string(a.text(0)), hullShape(cloud, float(a.number(2))));
    });
}
// heights, how many in a row, [width, depth]; around the origin, rows along x, from -z to +z. NaN is a hole.
int32_t putHeights(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        const auto heights = a.span<float>(1);
        const auto side = std::uint32_t(a.number(2));
        const auto size = a.span<float>(3);
        if (side < 2 || heights.size() != std::size_t(side) * side) wrong("heights must be a square of at least 2 x 2 numbers, row after row");
        std::vector<float> samples(heights.begin(), heights.end());
        for (auto& h : samples) if (h != h) h = JPH::HeightFieldShapeConstants::cNoCollisionValue;
        const float dx = size[0] / float(side - 1), dz = size[1] / float(side - 1);
        JPH::HeightFieldShapeSettings s(samples.data(), Vec3(-size[0] / 2, 0, -size[1] / 2), Vec3(dx, 1, dz), side);
        self(user).shapes.put(std::string(a.text(0)), made(s));
    });
}
int32_t drop(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] { *out = makeBool(self(user).shapes.drop(std::string(Args{args, count}.text(0)))); });
}

int32_t counts(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        const auto s = p.system->GetBodyStats();
        std::size_t joints = 0;
        p.joints.each([&](Hinged& j) { joints += j.joint != nullptr; });
        auto& all = p.answers.numbers;
        const double now[]{double(s.mNumBodiesStatic), double(s.mNumBodiesDynamic), double(s.mNumActiveBodiesDynamic), double(s.mNumBodiesKinematic), double(s.mNumActiveBodiesKinematic),
                           double(s.mNumSoftBodies), double(s.mNumActiveSoftBodies), double(p.crowd.mCharacters.size()), double(joints), double(p.tables.vehicles.size()),
                           double(p.contacts.touching().size()), double(p.shapes.count()), p.milliseconds, double(p.pushes.size())};
        all.assign(std::begin(now), std::end(now));
        *out = makeBuffer(std::span<const double>(all));
    });
}

// Edges of the shapes around a point: from, to and what it is (0 still, 1 awake, 2 asleep, 3 sensor, 4 character, 5 soft).
int32_t lines(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        const Args a{args, count};
        const auto n = a.span<float>(0);
        const auto only = a.entity(1);
        auto& rows = p.answers.rows;
        rows.clear();
        const JPH::AABox around(vec(&n[0]) - Vec3::sReplicate(n[3]), vec(&n[0]) + Vec3::sReplicate(n[3]));
        p.things.each([&](Thing& t) {
            if (only && t.entity != only) return;
            JPH::BodyLockRead lock(p.system->GetBodyLockInterfaceNoLock(), t.id);
            const auto& b = lock.GetBody();
            if (!b.GetWorldSpaceBounds().Overlaps(around)) return;
            const float kind = t.role == Role::Character ? 4.f : t.role == Role::Soft ? 5.f : b.IsSensor() ? 3.f : b.IsStatic() ? 0.f : b.IsActive() ? 1.f : 2.f;
            struct Edge {
                Vec3 a, b, normal;
                bool flat;
            };
            std::map<std::array<std::int64_t, 6>, Edge> edges;
            JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> leaves;
            b.GetTransformedShape().CollectTransformedShapes(around, leaves);
            for (const auto& leaf : leaves.mHits) {
                JPH::Shape::GetTrianglesContext context;
                leaf.GetTrianglesStart(context, around, JPH::RVec3::sZero());
                JPH::Float3 corners[JPH::Shape::cGetTrianglesMinTrianglesRequested * 3];
                while (const int got = leaf.GetTrianglesNext(context, JPH::Shape::cGetTrianglesMinTrianglesRequested, corners)) {
                    for (int i = 0; i < got; ++i) {
                        const Vec3 at[]{Vec3(corners[i * 3]), Vec3(corners[i * 3 + 1]), Vec3(corners[i * 3 + 2])};
                        const Vec3 normal = (at[1] - at[0]).Cross(at[2] - at[0]).NormalizedOr(Vec3::sZero());
                        for (int k = 0; k < 3; ++k) {
                            Vec3 x = at[k], y = at[(k + 1) % 3];
                            const auto key = [](Vec3 v) { return std::array<std::int64_t, 3>{std::llround(v.GetX() * 1e3), std::llround(v.GetY() * 1e3), std::llround(v.GetZ() * 1e3)}; };
                            auto from = key(x), to = key(y);
                            if (to < from) std::swap(from, to);
                            const auto [found, fresh] = edges.try_emplace({from[0], from[1], from[2], to[0], to[1], to[2]}, Edge{x, y, normal, false});
                            if (!fresh && found->second.normal.Dot(normal) > 0.999f) found->second.flat = true;  // Inside a face.
                        }
                    }
                }
            }
            for (const auto& [key, e] : edges)
                if (!e.flat) rows.insert(rows.end(), {e.a.GetX(), e.a.GetY(), e.a.GetZ(), e.b.GetX(), e.b.GetY(), e.b.GetZ(), kind});
        });
        *out = makeBuffer(std::span<const float>(rows));
    });
}

int32_t softs(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) {
    auto& list = self(user).answers.entities;
    list.clear();
    self(user).sheets.each([&](Sheet& s) { list.push_back(s.entity); });
    return *out = makeBuffer(std::span<const Entity>(list)), HANIYA_EXT_OK;
}
int32_t softPoints(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        auto &positions = self(user).answers.rows, &normals = self(user).answers.normals;
        if (a.number(1) == 0) self(user).readSoft(a.entity(0), positions, normals);
        *out = makeBuffer(std::span<const float>(a.number(1) == 0 ? positions : normals));
    });
}
// The mesh that shows a soft body from now on; without one, tells which it is, or 0.
int32_t softOwn(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        auto& all = self(user).softMeshes;
        if (count > 1) all[a.entity(0)] = a.entity(1);
        const auto found = all.find(a.entity(0));
        *out = makeU64(found == all.end() ? 0 : found->second);
    });
}
// The meshes of those that are gone, once.
int32_t softGone(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) {
    auto& p = self(user);
    auto& list = p.answers.entities;
    list.clear();
    std::erase_if(p.softMeshes, [&](const auto& one) { return !p.sheets.find(one.first) && (list.push_back(one.second), true); });
    return *out = makeBuffer(std::span<const std::uint64_t>(list)), HANIYA_EXT_OK;
}

int32_t save(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& a = self(user).answers;
        a.saved.clear();
        a.text = toText(self(user).save(a.saved));
        *out = makeString(a.text);
    });
}
int32_t savedEntities(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(self(user).answers.saved)), HANIYA_EXT_OK; }
int32_t restore(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        const auto entities = a.span<Entity>(1);
        self(user).restore(fromText(a.text(0)), {entities.begin(), entities.end()});
    });
}
}

int32_t registerFunctions(const Host& host, Physics* p, HaniyaExtError* err) {
    struct {
        const char* name;
        const char* type;
        HaniyaTsNativeFn fn;
    } const all[]{
        {"physics_layers", "(names: string, apart: Uint32Array) => void", layers},
        {"physics_settings", "(numbers: Float64Array) => void", settings},
        {"physics_gravity", "(gravity?: Float32Array) => Float32Array", gravity},
        {"physics_push", "(entity: bigint, kind: number, valueAndPoint: Float32Array) => void", push},
        {"physics_putMesh", "(name: string, positions: Float32Array, indices: Uint32Array) => void", putMesh},
        {"physics_putHull", "(name: string, positions: Float32Array, density: number) => void", putHull},
        {"physics_putHeights", "(name: string, heights: Float32Array, side: number, size: Float32Array) => void", putHeights},
        {"physics_drop", "(name: string) => boolean", drop},
        {"physics_counts", "() => Float64Array", counts},
        {"physics_lines", "(around: Float32Array, entity: bigint | null) => Float32Array", lines},
        {"physics_softs", "() => BigUint64Array", softs},
        {"physics_softPoints", "(entity: bigint, what: 0 | 1) => Float32Array", softPoints},
        {"physics_softOwn", "(entity: bigint, mesh?: bigint) => bigint", softOwn},
        {"physics_softGone", "() => BigUint64Array", softGone},
        {"physics_save", "() => string", save},
        {"physics_saved", "() => BigUint64Array", savedEntities},
        {"physics_restore", "(text: string, entities: BigUint64Array) => void", restore},
    };
    for (const auto& f : all)
        if (const auto code = host.registerFunction(f.name, f.type, f.fn, p, err)) return code;
    return HANIYA_EXT_OK;
}
}
