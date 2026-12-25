// What scripts ask the world: rays, moving shapes, overlaps, contacts and penetrations.
#include "Physics.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include "Functions.hpp"

namespace physics {
namespace {
using namespace haniya::ext;
enum : std::uint32_t { kSensors = 1, kAll = 2, kStill = 4 };  // As in src/queries.ts.

// Which things a question is about.
class About final : public JPH::ObjectLayerFilter, public JPH::BodyFilter, public JPH::ShapeFilter {
public:
    About(Physics& p, std::span<const std::uint8_t> layers, std::span<const Entity> except, std::uint32_t flags)
        : p_(p), layers_(layers.begin(), layers.end()), except_(except.begin(), except.end()), flags_(flags) {}
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return p_.layers.among(layer, layers_) && ((flags_ & kSensors) || !(layer & 2)); }
    bool ShouldCollideLocked(const JPH::Body& b) const override {
        const auto& t = *reinterpret_cast<const Thing*>(b.GetUserData());
        if ((flags_ & kStill) && (t.role != Role::Fixed)) return false;
        for (const auto e : except_) {
            if (t.entity == e) return false;
            for (const auto& part : t.parts) if (part.entity == e) return false;
        }
        return true;
    }
    using JPH::BodyFilter::ShouldCollide;
    bool ShouldCollide(const JPH::Shape* shape, const JPH::SubShapeID& id) const override {
        const auto* t = p_.thingOf(mBodyID2);
        if (!t || !t->mixed) return true;
        const auto whole = p_.system->GetBodyInterfaceNoLock().GetShape(mBodyID2);
        if (shape == whole.GetPtr() && t->parts.size() > 1) return true;
        const auto& part = partOf(*t, whole, id);
        return (layers_.empty() || layers_[part.layer]) && ((flags_ & kSensors) || !part.sensor);
    }
    bool ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&, const JPH::Shape* shape, const JPH::SubShapeID& id) const override { return ShouldCollide(shape, id); }

private:
    Physics& p_;
    std::vector<std::uint8_t> layers_;
    std::vector<Entity> except_;
    std::uint32_t flags_;
};

// Everything but one body; for penetrations only what is solid.
class Others final : public JPH::BodyFilter {
public:
    Others(Physics& p, JPH::BodyID self, bool solid) : p_(p), self_(self), solid_(solid) {}
    bool ShouldCollide(const JPH::BodyID& id) const override { return id != self_ && !(solid_ && (p_.system->GetBodyInterfaceNoLock().GetObjectLayer(id) & 2)); }
    // Bodies that a joint holds together do not meet.
    bool ShouldCollideLocked(const JPH::Body& b) const override { return p_.apart->pairs.empty() || !p_.apart->pairs.contains(Apart::key(self_.GetIndex(), b.GetID().GetIndex())); }

private:
    Physics& p_;
    JPH::BodyID self_;
    bool solid_;
};

// A row of an answer: question, distance or depth, point and normal; and its body and part.
void note(Physics& p, float question, float distance, Vec3 at, Vec3 normal, JPH::BodyID body, JPH::SubShapeID sub) {
    const auto* t = p.thingOf(body);
    auto& a = p.answers;
    a.rows.insert(a.rows.end(), {question, distance, at.GetX(), at.GetY(), at.GetZ(), normal.GetX(), normal.GetY(), normal.GetZ()});
    a.entities.insert(a.entities.end(), {t->entity, partOf(*t, p.system->GetBodyInterfaceNoLock().GetShape(body), sub).entity});
}
void give(const Physics& p, HaniyaValue* out) { *out = makeBuffer(std::span<const float>(p.answers.rows)); }

About about(Physics& p, const Args& a, std::uint32_t first) { return {p, a.span<std::uint8_t>(first), a.span<Entity>(first + 1), std::uint32_t(a.number(first + 2))}; }

RefConst<JPH::Shape> shapeNamed(std::string_view kind, Vec3 size) {
    const Vec3 half = size * 0.5f;
    if (!(half.ReduceMin() > 0)) wrong("the shape of a question needs a size above 0");
    const float wide = std::max(half.GetX(), half.GetZ()), round = std::min(0.02f, half.ReduceMin() * 0.5f);
    if (kind == "box") return made(JPH::BoxShapeSettings(half, round));
    if (kind == "sphere") return made(JPH::SphereShapeSettings(half.ReduceMax()));
    if (kind == "cylinder") return made(JPH::CylinderShapeSettings(half.GetY(), wide, round));
    if (half.GetY() <= wide * 1.0001f) return made(JPH::SphereShapeSettings(wide));
    return made(JPH::CapsuleShapeSettings(half.GetY() - wide, wide));
}

// rays: from, direction of length 1 and distance, 7 numbers each.
int32_t cast(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics*>(user);
        const Args a{args, count};
        const auto rays = a.span<float>(0);
        const auto filter = about(p, a, 1);
        const bool all = std::uint32_t(a.number(3)) & kAll;
        const auto& query = p.system->GetNarrowPhaseQueryNoLock();
        p.answers.clear();
        for (std::size_t i = 0; i + 7 <= rays.size(); i += 7) {
            const JPH::RRayCast ray{JPH::RVec3(vec(&rays[i])), vec(&rays[i + 3]) * rays[i + 6]};
            const auto add = [&](const JPH::RayCastResult& hit) {
                const auto at = ray.GetPointOnRay(hit.mFraction);
                JPH::BodyLockRead lock(p.system->GetBodyLockInterfaceNoLock(), hit.mBodyID);
                Vec3 normal = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, at);
                if (normal.Dot(ray.mDirection) > 0) normal = -normal;  // The back of a triangle.
                note(p, float(i / 7), hit.mFraction * rays[i + 6], Vec3(at), normal, hit.mBodyID, hit.mSubShapeID2);
            };
            JPH::RayCastSettings settings;
            settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
            if (all) {
                JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
                query.CastRay(ray, settings, hits, {}, filter, filter, filter);
                std::sort(hits.mHits.begin(), hits.mHits.end(), [](const auto& x, const auto& y) { return std::tuple(x.mFraction, x.mBodyID, x.mSubShapeID2.GetValue()) < std::tuple(y.mFraction, y.mBodyID, y.mSubShapeID2.GetValue()); });
                for (const auto& hit : hits.mHits) add(hit);
            } else {
                JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> hit;
                query.CastRay(ray, settings, hit, {}, filter, filter, filter);
                if (hit.HadHit()) add(hit.mHit);
            }
        }
        give(p, out);
    });
}

// kind, [size, at, rotation, direction, distance]
int32_t sweep(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics*>(user);
        const Args a{args, count};
        const auto n = a.span<float>(1);
        const auto filter = about(p, a, 2);
        const auto shape = shapeNamed(a.text(0), vec(&n[0]));
        const auto start = JPH::RMat44::sRotationTranslation(quat(&n[6], "rotation"), JPH::RVec3(vec(&n[3])));
        const JPH::RShapeCast ray(shape, Vec3::sReplicate(1), start, vec(&n[10]) * n[13]);
        JPH::ShapeCastSettings settings;
        settings.mReturnDeepestPoint = true;
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
        p.answers.clear();
        const auto add = [&](const JPH::ShapeCastResult& hit) {
            note(p, 0, hit.mFraction > 0 ? hit.mFraction * n[13] : -hit.mPenetrationDepth, hit.mContactPointOn2, -hit.mPenetrationAxis.NormalizedOr(Vec3::sAxisY()), hit.mBodyID2, hit.mSubShapeID2);
        };
        const auto& query = p.system->GetNarrowPhaseQueryNoLock();
        if (std::uint32_t(a.number(4)) & kAll) {
            JPH::ClosestHitPerBodyCollisionCollector<JPH::CastShapeCollector> hits;
            query.CastShape(ray, settings, JPH::RVec3::sZero(), hits, {}, filter, filter, filter);
            hits.Sort();
            for (const auto& hit : hits.mHits) add(hit);
        } else {
            JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
            query.CastShape(ray, settings, JPH::RVec3::sZero(), hit, {}, filter, filter, filter);
            if (hit.HadHit()) add(hit.mHit);
        }
        give(p, out);
    });
}

void collide(Physics& p, const JPH::Shape& shape, JPH::RMat44Arg at, float room, const JPH::ObjectLayerFilter& layers, const JPH::BodyFilter& bodies, const JPH::ShapeFilter& shapes, float question, float least) {
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = room;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
    p.system->GetNarrowPhaseQueryNoLock().CollideShape(&shape, Vec3::sReplicate(1), at, settings, JPH::RVec3::sZero(), hits, {}, layers, bodies, shapes);
    // One row for every part, with its deepest point.
    std::sort(hits.mHits.begin(), hits.mHits.end(), [](const auto& x, const auto& y) { return std::tuple(-x.mPenetrationDepth, x.mBodyID2, x.mSubShapeID2.GetValue()) < std::tuple(-y.mPenetrationDepth, y.mBodyID2, y.mSubShapeID2.GetValue()); });
    const auto first = p.answers.entities.size();
    for (const auto& hit : hits.mHits) {
        if (hit.mPenetrationDepth < least) break;
        note(p, question, hit.mPenetrationDepth, hit.mContactPointOn2, -hit.mPenetrationAxis.NormalizedOr(Vec3::sAxisY()), hit.mBodyID2, hit.mSubShapeID2);
        const auto part = p.answers.entities.back();
        for (auto i = first + 1; i + 2 < p.answers.entities.size(); i += 2)
            if (p.answers.entities[i] == part) {
                p.answers.entities.resize(p.answers.entities.size() - 2), p.answers.rows.resize(p.answers.rows.size() - 8);
                break;
            }
    }
}

// kind, [size, at, rotation]
int32_t overlap(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics*>(user);
        const Args a{args, count};
        const auto n = a.span<float>(1);
        const auto filter = about(p, a, 2);
        p.answers.clear();
        collide(p, *shapeNamed(a.text(0), vec(&n[0])), JPH::RMat44::sRotationTranslation(quat(&n[6], "rotation"), JPH::RVec3(vec(&n[3]))), 0, filter, filter, filter, 0, 0);
        give(p, out);
    });
}

// What touches an entity now; or for null, everything that is deeper in something than a number.
int32_t contacts(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = *static_cast<Physics*>(user);
        const Args a{args, count};
        p.answers.clear();
        const auto look = [&](const Thing& t, float room, float least) {
            JPH::BodyLockRead lock(p.system->GetBodyLockInterfaceNoLock(), t.id);
            const auto& b = lock.GetBody();
            if (!b.IsRigidBody() || b.GetShape()->MustBeStatic() || b.GetShape()->GetSubType() == JPH::EShapeSubType::Empty) return;
            const auto layer = p.system->GetDefaultLayerFilter(b.GetObjectLayer());
            const Others others(p, t.id, least > 0);
            const auto first = p.answers.entities.size();
            collide(p, *b.GetShape(), b.GetCenterOfMassTransform(), room, layer, others, {}, 0, least);
            for (auto i = first; i < p.answers.entities.size(); i += 2) p.answers.rows[i / 2 * 8] = float(p.answers.asked.size());
            p.answers.asked.push_back(t.entity);
        };
        p.answers.asked.clear();
        if (const auto e = a.entity(0)) {
            const auto* t = p.things.find(e);
            if (const auto* one = t ? nullptr : p.placed.find(e)) t = p.things.find(one->owner);
            if (!t) wrong("the entity has no Body, Collider or Character, or not yet: bodies are made in the first physics step after their components");
            look(*t, 0.03f, -0.03f);
        } else {
            std::vector<const Thing*> all;
            p.things.each([&](Thing& t) { if (t.role == Role::Body && !(p.system->GetBodyInterfaceNoLock().GetObjectLayer(t.id) & 2)) all.push_back(&t); });
            for (const auto* t : all) look(*t, 0, float(a.number(1)));
        }
        give(p, out);
    });
}

int32_t hits(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(static_cast<Physics*>(user)->answers.entities)), HANIYA_EXT_OK; }
int32_t askers(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(static_cast<Physics*>(user)->answers.asked)), HANIYA_EXT_OK; }
}

int32_t registerQueries(const Host& host, Physics* p, HaniyaExtError* err) {
    struct {
        const char* name;
        const char* type;
        HaniyaTsNativeFn fn;
    } const all[]{
        {"physics_cast", "(rays: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", cast},
        {"physics_sweep", "(shape: string, numbers: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", sweep},
        {"physics_overlap", "(shape: string, numbers: Float32Array, layers: Uint8Array, except: BigUint64Array, flags: number) => Float32Array", overlap},
        {"physics_contacts", "(entity: bigint | null, deeper: number) => Float32Array", contacts},
        {"physics_hits", "() => BigUint64Array", hits},
        {"physics_askers", "() => BigUint64Array", askers},
    };
    for (const auto& f : all)
        if (const auto code = host.registerFunction(f.name, f.type, f.fn, p, err)) return code;
    return HANIYA_EXT_OK;
}
}
