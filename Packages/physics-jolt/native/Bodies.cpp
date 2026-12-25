// Bodies for the components Body and Collider: made, changed and removed as those are, and their motion written back.
#include "Physics.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include "Plan.hpp"

namespace physics {
namespace {
enum : std::uint8_t { kNew = 1, kShape = 2, kSettings = 4, kPose = 8, kVelocity = 16, kSleep = 32, kBuilt = 128 };

JPH::EMotionType motionOf(const Table& bodies, std::size_t row) {
    const auto kind = bodies.text(body::Kind, row);
    if (kind == "dynamic") return JPH::EMotionType::Dynamic;
    if (kind == "kinematic") return JPH::EMotionType::Kinematic;
    wrong("Body.kind is '" + std::string(kind) + "'; expected dynamic or kinematic, and no Body for what never moves");
}

JPH::EAllowedDOFs freedom(const Table& bodies, std::size_t row) {
    const float* moves = bodies.at<float>(body::Moves, row);
    const float* turns = bodies.at<float>(body::Turns, row);
    unsigned bits = 0;
    for (unsigned i = 0; i < 3; ++i) bits |= (moves[i] != 0 ? 1u << i : 0) | (turns[i] != 0 ? 8u << i : 0);
    if (!bits) wrong("Body.moves and Body.turns are all 0; make the body kinematic to keep it where it is");
    return JPH::EAllowedDOFs(bits);
}

JPH::MassProperties massOf(const JPH::Shape& shape, float mass, bool dynamic) {
    JPH::MassProperties out;
    if (!shape.MustBeStatic() && shape.GetSubType() != JPH::EShapeSubType::Empty) {
        out = shape.GetMassProperties();
        if (mass > 0) out.ScaleToMass(mass);
        return out;
    }
    if (dynamic && !(mass > 0))
        wrong(shape.GetSubType() == JPH::EShapeSubType::Empty ? "a dynamic Body needs a Collider, or a mass" : "a dynamic Body whose Collider is a mesh needs a mass; better, use the shape hull, or gen.collision with kind parts");
    out.SetMassAndInertiaOfSolidBox(Vec3::sMax(shape.GetLocalBounds().GetSize(), Vec3::sReplicate(0.1f)), 1000);
    out.ScaleToMass(mass > 0 ? mass : 1);
    return out;
}
}

std::vector<Pose> Physics::poses(const HaniyaSystemCtx* ctx, std::span<const Entity> list) const {
    std::vector<HaniyaPose> raw(list.size());
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, list.data(), list.size(), raw.data(), err); });
    std::vector<Pose> out(list.size());
    for (std::size_t i = 0; i < raw.size(); ++i)
        out[i] = {vec(raw[i].position), Quat(raw[i].rotation[0], raw[i].rotation[1], raw[i].rotation[2], raw[i].rotation[3]).Normalized(), vec(raw[i].scale)};
    return out;
}

JPH::BodyID Physics::newId() {
    if (freeIds.empty()) {
        if (sequences.size() >= settings.bodies)
            wrong("there are more than " + std::to_string(settings.bodies) + " bodies; raise it with physics.configure({ limits: { bodies: … } })", HANIYA_EXT_OUT_OF_RANGE);
        sequences.push_back(1);
        return JPH::BodyID(JPH::uint32(sequences.size() - 1), 1);
    }
    const auto index = freeIds.back();
    freeIds.pop_back();
    return JPH::BodyID(index, ++sequences[index]);
}
void Physics::freeId(JPH::BodyID id) { freeIds.push_back(id.GetIndex()); }

Thing* Physics::thingOf(JPH::BodyID id) const {
    JPH::BodyLockRead lock(system->GetBodyLockInterfaceNoLock(), id);
    return lock.Succeeded() ? reinterpret_cast<Thing*>(lock.GetBody().GetUserData()) : nullptr;
}

Entity Physics::ownerOf(const HaniyaSystemCtx* ctx, Entity collider, bool& hangs) const {
    hangs = false;
    if (tables.characters.row(collider) >= 0) return collider;
    for (Entity at = collider;;) {
        if (tables.bodies.row(at) >= 0) return at;
        Entity up = 0;
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
        if (!up) return collider;
        hangs = true;
        at = up;
    }
}

Thing* Physics::holderOf(const HaniyaSystemCtx* ctx, Entity entity) const {
    while (entity) {
        if (auto* thing = things.find(entity)) return thing;
        Entity up = 0;
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &entity, 1, &up, err); });
        entity = up;
    }
    return nullptr;
}

void Physics::destroy(Entity entity) {
    auto* known = things.find(entity);
    if (!known) return;
    for (const auto e : std::vector(known->held))
        if (auto* j = joints.find(e)) dropJoint(*j);
    if (auto* c = cars.find(entity)) dropVehicle(*c);
    const auto thing = things.take(entity);
    if (thing->id.IsInvalid()) return;
    auto& bodies = system->GetBodyInterfaceNoLock();
    if (thing->role == Role::Fixed || thing->role == Role::Body) {  // What lay on it must notice.
        JPH::BodyLockRead lock(system->GetBodyLockInterfaceNoLock(), thing->id);
        auto around = lock.GetBody().GetWorldSpaceBounds();
        around.ExpandBy(Vec3::sReplicate(0.1f));
        const auto layer = lock.GetBody().GetObjectLayer();
        bodies.ActivateBodiesInAABox(around, system->GetDefaultBroadPhaseLayerFilter(layer | 1), system->GetDefaultLayerFilter(layer | 1));
    }
    bodies.RemoveBody(thing->id);
    bodies.DestroyBody(thing->id);
    freeId(thing->id);
}

void Physics::syncBodies(const HaniyaSystemCtx* ctx) {
    auto& C = tables.colliders;
    auto& B = tables.bodies;
    std::vector<Entity> todo;
    const auto mark = [&](Thing& t, std::uint8_t what) {
        if (!t.todo) todo.push_back(t.entity);
        t.todo |= what;
    };
    const auto leave = [&](Entity owner, Entity collider) {
        auto* t = things.find(owner);
        if (!t) return;
        std::erase(t->colliders, collider);
        if (t->role == Role::Fixed) destroy(owner);
        else mark(*t, kShape);
    };
    const auto each = [](const Table& t, Row state) {
        for (std::size_t i = 0; i < t.size(); ++i) if (t.state(i) == state) return true;
        return false;
    };
    const bool regrouped = !B.gone().empty() || !tables.characters.gone().empty() || each(B, Row::New) || each(tables.characters, Row::New);
    for (const auto e : C.gone())
        if (const auto one = placed.take(e)) leave(one->owner, e);
    // Their colliders look for another owner below.
    const auto release = [&](Entity e) {
        if (const auto* t = things.find(e))
            for (const auto one : t->colliders) placed.find(one)->owner = 0;
        destroy(e);
    };
    for (const auto e : B.gone()) release(e);
    for (std::size_t row = 0; row < tables.characters.size(); ++row) {
        const auto e = tables.characters.entity(row);
        if (const auto* t = tables.characters.state(row) == Row::New ? things.find(e) : nullptr; t && t->role == Role::Fixed) release(e);
    }
    for (const auto e : tables.characters.gone())
        if (auto* one = placed.find(e)) one->owner = 0;

    const auto flags = [&](const Table& t) {
        std::vector<std::uint8_t> bits(t.size());
        if (ctx->moves(ctx->ctx) != seen)
            haniya::ext::call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, t.entities().data(), t.size(), seen, bits.data(), err); });
        return bits;
    };
    // Bodies first, as colliders are placed in their space.
    const auto bodyBits = flags(B);
    std::vector<Entity> moved;
    for (std::size_t row = 0; row < B.size(); ++row) {
        const auto e = B.entity(row);
        auto* t = things.find(e);
        if (t && t->role != Role::Body) {  // A collider that became one.
            release(e);
            t = nullptr;
        }
        if (!t) {
            t = &things.add(e);
            t->role = Role::Body;
            mark(*t, kNew);
        } else if (B.state(row) == Row::Changed) {
            if (B.changed(row, body::Kind, body::Mass, body::Gravity, body::Damping, body::SpinDamping, body::Bullet, body::Sleeps, body::Moves, body::Turns)) mark(*t, kSettings);
            if (B.changed(row, body::Velocity, body::Spin)) mark(*t, kVelocity);
            if (B.changed(row, body::Asleep)) mark(*t, kSleep);
        }
        if (t->todo & kNew || bodyBits[row] & 1) moved.push_back(e);
        if (t->todo & kNew || regrouped || bodyBits[row] & 1) {
            Entity up = 0;
            t->below = false;
            for (Entity at = e; !t->below; at = up) {
                haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
                if (!up) break;
                t->below = B.row(up) >= 0;
            }
        }
    }
    const auto places = poses(ctx, moved);
    for (std::size_t i = 0; i < moved.size(); ++i) {
        auto& t = *things.find(moved[i]);
        // Rotations come back from a saved world a hair different, and so does what hangs on another.
        const bool same = resumed ? t.pose.position.IsClose(places[i].position, 1e-10f) && sameTurn(t.pose.rotation, places[i].rotation)
                                             : t.pose.position == places[i].position && t.pose.rotation == places[i].rotation;
        if (!same) mark(t, kPose);
        t.pose = places[i];
    }

    const auto bits = flags(C);
    std::vector<Entity> shows;
    std::map<std::string, std::uint64_t, std::less<>> versions;
    for (std::size_t row = 0; row < C.size(); ++row) {
        const auto e = C.entity(row);
        auto* one = placed.find(e);
        if (!one) one = &placed.add(e);
        const bool fresh = !one->owner;
        if (fresh || regrouped || bits[row] & 1) {
            const auto owner = ownerOf(ctx, e, one->hangs);
            auto pose = poses(ctx, {&e, 1})[0];
            const bool walks = tables.characters.row(e) >= 0;
            auto* t = things.find(owner);
            if (owner != one->owner) {
                if (one->owner) leave(one->owner, e);
                if (!walks) {
                    if (!t) {
                        t = &things.add(owner);
                        t->pose = pose;
                        mark(*t, kNew);
                    }
                    if (std::find(t->colliders.begin(), t->colliders.end(), e) == t->colliders.end()) t->colliders.push_back(e);
                    mark(*t, kShape);
                }
                one->owner = owner;
            }
            if (owner == e) {
                if (t && t->role == Role::Fixed && (t->pose.position != pose.position || t->pose.rotation != pose.rotation)) mark(*t, kPose), t->pose = pose;
                pose.position = Vec3::sZero(), pose.rotation = Quat::sIdentity();
            } else {
                const auto& base = t->pose;
                pose.position = base.from(pose.position), pose.rotation = (base.rotation.Conjugated() * pose.rotation).Normalized();
            }
            if (t && (!pose.position.IsClose(one->pose.position, 1e-8f) || !pose.rotation.IsClose(one->pose.rotation, 1e-8f) || !pose.scale.IsClose(one->pose.scale, 1e-10f))) mark(*t, kShape);
            one->pose = pose;
        }
        auto* t = things.find(one->owner);
        if (!t || t->role == Role::Character) continue;  // Characters.cpp looks after those.
        if (!fresh && C.state(row) == Row::Changed)
            mark(*t, C.changed(row, collider::Shape, collider::Baked, collider::Size, collider::Center, collider::Turn, collider::Density) ? kShape : kSettings);
        if (bits[row] & 2 && !resumed && !one->shows.empty()) mark(*t, kShape);
        shows.insert(shows.end(), one->shows.begin(), one->shows.end());
        if (one->version) {
            const auto name = std::string(C.text(collider::Baked, row));
            if (shapes.dropped(name, one->version)) continue;  // It keeps what it has.
            auto [found, first] = versions.try_emplace(name, 0);
            if (first) found->second = shapes.versionOf(ctx, name);
            if (found->second != one->version) mark(*t, kShape);
        }
    }
    if (!shows.empty()) {
        std::vector<std::uint64_t> meshes(shows.size()), version(shows.size());
        // Those that do not exist any more were noticed above.
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->meshes(ctx->ctx, shows.data(), shows.size(), meshes.data(), version.data(), err); });
        std::size_t at = 0;
        for (std::size_t row = 0; row < C.size(); ++row) {
            const auto& one = *placed.find(C.entity(row));
            auto* t = things.find(one.owner);
            if (!t || t->role == Role::Character) continue;
            for (std::size_t i = 0; i < one.shows.size(); ++i, ++at)
                if (meshes[at] != one.meshes[i] || version[at] != one.versions[i]) mark(*t, kShape);
        }
    }
    if (plan) plan->order(todo);
    std::vector<JPH::BodyID> still, moving;
    for (const auto e : todo) {
        auto* t = things.find(e);
        if (!t || t->todo & kBuilt) continue;
        try {
            build(ctx, *t, still, moving);
            t->todo |= kBuilt;
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
    }
    auto& bodies = system->GetBodyInterfaceNoLock();
    if (!still.empty()) bodies.AddBodiesFinalize(still.data(), int(still.size()), bodies.AddBodiesPrepare(still.data(), int(still.size())), JPH::EActivation::DontActivate);
    if (!moving.empty()) bodies.AddBodiesFinalize(moving.data(), int(moving.size()), bodies.AddBodiesPrepare(moving.data(), int(moving.size())), JPH::EActivation::Activate);
    if (still.size() > 256) system->OptimizeBroadPhase();
    for (const auto e : todo) {  // Now that they are in the world.
        auto* t = things.find(e);
        if (!t) continue;
        const auto row = B.row(e);
        if (row >= 0 && t->todo & (kNew | kSleep)) {
            if (B.flag(body::Asleep, std::size_t(row))) bodies.DeactivateBody(t->id);
            else bodies.ActivateBody(t->id);
        }
        t->todo = 0;
    }
}

RefConst<JPH::Shape> Physics::assemble(const HaniyaSystemCtx* ctx, Thing& t) {
    if (plan) plan->arrange(t);
    struct Piece {
        RefConst<JPH::Shape> shape;
        Vec3 position;
        Quat rotation;
    };
    std::vector<Piece> pieces;
    for (const auto e : t.colliders) {
        auto& one = *placed.find(e);
        const auto row = std::size_t(tables.colliders.row(e));
        if (plan)
            if (const auto was = plan->fits.find(e); was != plan->fits.end()) one.pose = was->second.pose;
        Pose world{t.pose.to(one.pose.position), (t.pose.rotation * one.pose.rotation).Normalized(), one.pose.scale};
        const auto made = shapes.of(*this, ctx, row, world, one);
        pieces.push_back({made.shape, one.pose.position + one.pose.rotation * made.center, (one.pose.rotation * quat(tables.colliders.at<float>(collider::Turn, row), "Collider.turn")).Normalized()});
    }
    if (pieces.empty()) return new JPH::EmptyShape;
    if (pieces.size() == 1) {
        const auto& p = pieces[0];
        if (p.position == Vec3::sZero() && p.rotation == Quat::sIdentity()) return p.shape;
        return made(JPH::RotatedTranslatedShapeSettings(p.position, p.rotation, p.shape));
    }
    JPH::StaticCompoundShapeSettings all;
    for (const auto& p : pieces) all.AddShape(p.position, p.rotation, p.shape);
    return made(all);
}

void Physics::build(const HaniyaSystemCtx* ctx, Thing& t, std::vector<JPH::BodyID>& still, std::vector<JPH::BodyID>& moving) {
    auto& bodies = system->GetBodyInterfaceNoLock();
    const auto& B = tables.bodies;
    const auto bodyRow = B.row(t.entity);
    const auto row = std::size_t(bodyRow);
    const bool body = bodyRow >= 0;
    const auto motion = body ? motionOf(B, row) : JPH::EMotionType::Static;

    RefConst<JPH::Shape> shape;
    if (t.todo & (kNew | kShape)) shape = assemble(ctx, t);
    JPH::ObjectLayer layer = 0;
    bool sensor = false;
    if (t.todo & (kNew | kShape | kSettings)) {
        t.parts.clear();
        std::vector<std::uint32_t> list;
        const auto& C = tables.colliders;
        sensor = !t.colliders.empty();
        for (const auto e : t.colliders) {
            const auto at = std::size_t(C.row(e));
            Part part{e, C.number(collider::Friction, at), C.number(collider::Bounce, at), placed.find(e)->pose.rotation * vec(C.at<float>(collider::Surface, at)),
                      layers.index(C.text(collider::Layer, at)), C.flag(collider::Sensor, at)};
            sensor = sensor && part.sensor;
            list.push_back(part.layer);
            t.parts.push_back(part);
        }
        if (t.parts.empty()) t.parts.push_back({t.entity, 0.5f, 0, Vec3::sZero(), layers.index("default"), false}), list.push_back(t.parts[0].layer);
        t.mixed = false;
        for (const auto& part : t.parts) t.mixed = t.mixed || !(Part{t.parts[0].entity, part.friction, part.bounce, part.surface, part.layer, part.sensor} == t.parts[0]) || part.surface != Vec3::sZero();
        layer = layers.of(std::move(list), body || sensor, sensor);
        // What only watches must stay awake to see what sleeps, so a thing without Body changes its nature with it.
        if (!(t.todo & kNew) && !body && bodies.IsSensor(t.id) != sensor) {
            auto kept = std::move(t);
            t = Thing{};
            t.entity = kept.entity;
            bodies.RemoveBody(kept.id), bodies.DestroyBody(kept.id), freeId(kept.id);
            t.colliders = kept.colliders, t.parts = kept.parts, t.mixed = kept.mixed, t.pose = kept.pose;
            t.todo = kNew;
            if (!shape) shape = assemble(ctx, t);
        }
    }
    if (t.todo & kNew) {
        JPH::BodyCreationSettings s(shape, t.pose.position, t.pose.rotation, body ? motion : sensor ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static, layer);
        s.mUserData = reinterpret_cast<std::uint64_t>(&t);
        s.mFriction = t.parts[0].friction, s.mRestitution = t.parts[0].bounce;
        s.mIsSensor = sensor;
        s.mCollideKinematicVsNonDynamic = sensor;
        if (body) {
            s.mLinearVelocity = vec(B.at<float>(body::Velocity, row)), s.mAngularVelocity = vec(B.at<float>(body::Spin, row));
            s.mAllowDynamicOrKinematic = true;
            s.mAllowedDOFs = freedom(B, row);
            s.mMotionQuality = B.flag(body::Bullet, row) && !sensor ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            s.mAllowSleeping = B.flag(body::Sleeps, row);
            s.mLinearDamping = B.number(body::Damping, row), s.mAngularDamping = B.number(body::SpinDamping, row);
            s.mGravityFactor = B.number(body::Gravity, row);
            s.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
            s.mMassPropertiesOverride = massOf(*shape, B.number(body::Mass, row), motion == JPH::EMotionType::Dynamic);
            s.mMaxLinearVelocity = 1e4f;  // Faster than that is a mistake of the game.
        } else s.mAllowSleeping = !sensor;
        if (sensor && !body) s.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided, s.mMassPropertiesOverride = massOf(*shape, 1, false);
        t.id = plan ? plan->idOf(t.entity) : JPH::BodyID();
        if (t.id.IsInvalid()) t.id = newId();
        s.mCollisionGroup = JPH::CollisionGroup(apart, t.id.GetIndex(), 0);
        if (!bodies.CreateBodyWithID(t.id, s)) wrong("the body could not be made");
        (body || sensor ? moving : still).push_back(t.id);
        return;
    }
    JPH::BodyLockWrite lock(system->GetBodyLockInterfaceNoLock(), t.id);
    auto& b = lock.GetBody();
    const auto stir = [&] {  // What rests on something that does not move does not notice by itself that it changed.
        if (body) return bodies.ActivateBody(t.id);
        auto around = b.GetWorldSpaceBounds();
        around.ExpandBy(Vec3::sReplicate(0.1f));
        bodies.ActivateBodiesInAABox(around, system->GetDefaultBroadPhaseLayerFilter(b.GetObjectLayer() | 1), system->GetDefaultLayerFilter(b.GetObjectLayer() | 1));
    };
    if (shape) stir(), bodies.SetShape(t.id, shape, false, JPH::EActivation::DontActivate);
    if (t.todo & (kShape | kSettings)) {
        b.SetFriction(t.parts[0].friction), b.SetRestitution(t.parts[0].bounce);
        if (b.GetObjectLayer() != layer) bodies.SetObjectLayer(t.id, layer);
        if (body) {
            b.SetIsSensor(sensor);
            b.SetCollideKinematicVsNonDynamic(sensor);
            bodies.SetMotionType(t.id, motion, JPH::EActivation::DontActivate);
            bodies.SetMotionQuality(t.id, B.flag(body::Bullet, row) && !sensor ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
            auto& m = *b.GetMotionPropertiesUnchecked();
            m.SetMassProperties(freedom(B, row), massOf(*b.GetShape(), B.number(body::Mass, row), motion == JPH::EMotionType::Dynamic));
            m.SetLinearDamping(B.number(body::Damping, row)), m.SetAngularDamping(B.number(body::SpinDamping, row));
            m.SetGravityFactor(B.number(body::Gravity, row));
            b.SetAllowSleeping(B.flag(body::Sleeps, row));
        }
        bodies.InvalidateContactCache(t.id);
        stir();
    }
    if (t.todo & kPose) {
        if (body && motion == JPH::EMotionType::Kinematic) t.moved = true;
        else {
            stir();
            bodies.SetPositionAndRotation(t.id, t.pose.position, t.pose.rotation, body || sensor ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
            stir();
        }
    }
    if (t.todo & kVelocity) {
        bodies.ActivateBody(t.id);
        bodies.SetLinearAndAngularVelocity(t.id, vec(B.at<float>(body::Velocity, row)), vec(B.at<float>(body::Spin, row)));
    }
}
}
