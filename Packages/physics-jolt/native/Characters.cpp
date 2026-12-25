// Characters: capsules, or the shape of their Collider, that a script steers and that walk over steps and slopes.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <cmath>

namespace physics {
namespace {
// Standing on its origin.
RefConst<JPH::Shape> capsule(float height, float radius) {
    if (!(radius > 0) || !(height >= radius * 2)) wrong("Character.height must be at least twice Character.radius, and that above 0");
    RefConst<JPH::Shape> inner;
    if (height <= radius * 2.0001f) inner = made(JPH::SphereShapeSettings(radius));
    else inner = made(JPH::CapsuleShapeSettings(height * 0.5f - radius, radius));
    return made(JPH::RotatedTranslatedShapeSettings(Vec3(0, height * 0.5f, 0), Quat::sIdentity(), inner));
}
Vec3 upOf(const float* v) {
    const Vec3 up = vec(v);
    if (up.LengthSq() < 1e-12f) wrong("Character.up is [0, 0, 0]");
    return up.Normalized();
}
Vec3 across(Vec3 v, Vec3 up) { return v - up * v.Dot(up); }
// Turned by its entity, and standing along `up`.
Quat stand(const Pose& pose, Vec3 up, bool plain) { return plain ? Quat::sFromTo(Vec3::sAxisY(), up) : pose.rotation; }
}

void Physics::syncCharacters(const HaniyaSystemCtx* ctx) {
    auto& T = tables.characters;
    const auto leave = [&](Entity e) {
        const auto w = walkers.take(e);
        if (!w) return;
        crowd.Remove(w->character);
        freeId(w->character->GetInnerBodyID());
        w->character = nullptr;  // Destroys its body, too.
        things.take(e);
    };
    for (const auto e : T.gone()) leave(e);
    if (!T.size()) return;
    std::vector<std::uint8_t> bits(T.size(), 1);
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, T.entities().data(), T.size(), seen, bits.data(), err); });
    std::vector<Entity> order = T.entities();
    if (plan) Plan::sorted(order, [&](Entity e) { return std::find(plan->characterOrder.begin(), plan->characterOrder.end(), e) - plan->characterOrder.begin(); });
    for (const auto e : order) {
        const auto row = std::size_t(T.row(e));
        const auto shaped = tables.colliders.row(e);
        auto* w = walkers.find(e);
        try {
            const auto layer = layers.index(T.text(character::Layer, row));
            const bool plain = shaped < 0;
            if (w && w->plain != plain) leave(e), w = nullptr;
            const auto custom = [&](const Pose& pose) {
                auto& one = *placed.find(e);
                one.owner = e;
                const auto m = shapes.of(*this, ctx, std::size_t(shaped), pose, one);
                return made(JPH::RotatedTranslatedShapeSettings(m.center, quat(tables.colliders.at<float>(collider::Turn, std::size_t(shaped)), "Collider.turn"), m.shape));
            };
            const Vec3 up = upOf(T.at<float>(character::Up, row));
            const float height = T.number(character::Height, row), radius = T.number(character::Radius, row);
            const bool fresh = !w;
            if (fresh) {
                auto& t = things.add(e);
                t.role = Role::Character;
                t.pose = poses(ctx, {&e, 1})[0];
                t.parts.push_back({e, 0.5f, 0, Vec3::sZero(), layer, false});
                w = &walkers.add(e);
                w->pose = t.pose, w->plain = plain;
                w->height = height, w->radius = radius;
                if (plan)
                    if (const auto was = plan->sizes.find(e); was != plan->sizes.end()) w->height = was->second.first, w->radius = was->second.second;
                JPH::CharacterVirtualSettings s;
                s.mID = JPH::CharacterID(plan && plan->characters.contains(e) ? plan->characters[e] : nextCharacter++);
                s.mShape = plain ? capsule(w->height, w->radius) : custom(t.pose);
                s.mInnerBodyShape = s.mShape;
                t.id = plan ? plan->idOf(e) : JPH::BodyID();
                if (t.id.IsInvalid()) t.id = newId();
                s.mInnerBodyIDOverride = t.id;
                s.mInnerBodyLayer = layers.of({layer}, true, false);
                // Only what is below its middle holds it.
                s.mSupportingVolume = JPH::Plane(Vec3::sAxisY(), -(s.mShape->GetLocalBounds().GetSize().GetY() * 0.5f + s.mShape->GetCenterOfMass().GetY() - s.mShape->GetLocalBounds().GetExtent().GetY()));
                s.mEnhancedInternalEdgeRemoval = true;
                w->character = new JPH::CharacterVirtual(&s, t.pose.position, stand(t.pose, up, plain), e, system.get());
                JPH::BodyLockWrite lock(system->GetBodyLockInterfaceNoLock(), t.id);
                lock.GetBody().SetUserData(reinterpret_cast<std::uint64_t>(&t));
                lock.GetBody().SetCollisionGroup(JPH::CollisionGroup(apart, t.id.GetIndex(), 0));
                w->character->SetListener(&contacts);
                w->character->SetCharacterVsCharacterCollision(&crowd);
                crowd.Add(w->character);
            }
            auto& c = *w->character;
            const bool changed = fresh || T.state(row) == Row::Changed;
            if (fresh || w->layer != layer) {
                w->layer = layer;
                things.find(e)->parts[0].layer = layer;
                system->GetBodyInterfaceNoLock().SetObjectLayer(c.GetInnerBodyID(), layers.of({layer}, true, false));
            }
            if (changed) {
                c.SetUp(up);
                c.SetMass(T.number(character::Mass, row));
                c.SetMaxStrength(T.number(character::Push, row));
                c.SetMaxSlopeAngle(T.number(character::Slope, row));
                if (fresh || T.changed(row, character::Velocity)) c.SetLinearVelocity(vec(T.at<float>(character::Velocity, row)));
                w->wantedHeight = height, w->wantedRadius = radius;
            }
            if (bits[row] & 1 && !fresh) {
                const auto pose = poses(ctx, {&e, 1})[0];
                if (pose.position != w->pose.position) c.SetPosition(pose.position);
                w->pose = pose;
            }
            if (const auto turn = stand(w->pose, up, plain); !turn.IsClose(c.GetRotation(), 1e-10f)) c.SetRotation(turn);
            RefConst<JPH::Shape> next;
            if (plain && (w->height != w->wantedHeight || w->radius != w->wantedRadius)) next = capsule(w->wantedHeight, w->wantedRadius);
            else if (!plain && !fresh) {
                auto& one = *placed.find(e);
                std::vector<std::uint64_t> meshes(one.shows.size()), versions(one.shows.size());
                haniya::ext::call([&](HaniyaExtError* err) { return ctx->meshes(ctx->ctx, one.shows.data(), one.shows.size(), meshes.data(), versions.data(), err); });
                if (tables.colliders.state(std::size_t(shaped)) != Row::Same || meshes != one.meshes || versions != one.versions) next = custom(w->pose);
            }
            if (next) {  // It stays small while there is no room to stand up.
                const auto object = layers.of({layer}, true, false);
                const JPH::IgnoreSingleBodyFilter others(c.GetInnerBodyID());
                if (c.SetShape(next, 1.5f * system->GetPhysicsSettings().mPenetrationSlop, system->GetDefaultBroadPhaseLayerFilter(object), system->GetDefaultLayerFilter(object), others, {}, *scratch)) {
                    c.SetInnerBodyShape(next);
                    w->height = w->wantedHeight, w->radius = w->wantedRadius;
                }
            }
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
    }
}

void Physics::walk(const HaniyaSystemCtx* ctx) {
    auto& T = tables.characters;
    std::vector<Entity> list;
    std::vector<HaniyaPose> places;
    for (auto* one : crowd.mCharacters) {
        const auto e = Entity(one->GetUserData());
        const auto row = std::size_t(T.row(e));
        auto& w = *walkers.find(e);
        auto& c = *w.character;
        const Vec3 up = c.GetUp(), pull = gravity * T.number(character::Gravity, row);
        const Vec3 wants = vec(T.at<float>(character::Velocity, row));
        c.UpdateGroundVelocity();
        const Vec3 ground = c.GetGroundVelocity();
        const bool stood = c.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        const bool leaps = wants.Dot(up) > 0.1f;
        // Its velocity is that over the ground it stands on.
        Vec3 v = wants;
        if (stood) v += leaps ? across(ground, up) : ground;
        if (!stood || leaps) v += pull * ctx->dt;
        else if (pull == Vec3::sZero()) v = wants;
        c.SetLinearVelocity(stood && !leaps ? v : c.CancelVelocityTowardsSteepSlopes(v));
        JPH::CharacterVirtual::ExtendedUpdateSettings s;
        const bool falls = pull != Vec3::sZero();
        s.mStickToFloorStepDown = stood && !leaps && falls ? up * -T.number(character::Stick, row) : Vec3::sZero();
        s.mWalkStairsStepUp = falls ? up * T.number(character::Step, row) : Vec3::sZero();
        const auto object = layers.of({w.layer}, true, false);
        const JPH::IgnoreSingleBodyFilter others(c.GetInnerBodyID());
        c.ExtendedUpdate(ctx->dt, pull, s, system->GetDefaultBroadPhaseLayerFilter(object), system->GetDefaultLayerFilter(object), others, {}, *scratch);

        const auto state = c.GetGroundState();
        const bool stands = state == JPH::CharacterVirtual::EGroundState::OnGround;
        Vec3 now = c.GetLinearVelocity();
        const Vec3 carries = stands ? c.GetGroundVelocity() : Vec3::sZero();
        if (stood && !leaps) now -= ground;
        else if (stands) now -= carries;
        if (stands && !leaps && now.Dot(up) < 0) now = across(now, up);
        T.set(character::Velocity, row, now.mF32);
        T.set(character::Grounded, row, stands);
        T.set(character::Steep, row, state == JPH::CharacterVirtual::EGroundState::OnSteepGround);
        const Vec3 normal = c.IsSupported() ? c.GetGroundNormal() : Vec3::sZero();
        T.set(character::Normal, row, normal.mF32);
        T.set(character::GroundVelocity, row, carries.mF32);
        Entity below = 0;
        if (c.IsSupported())
            if (const auto* t = thingOf(c.GetGroundBodyID())) below = partOf(*t, system->GetBodyInterfaceNoLock().GetShape(t->id), c.GetGroundSubShapeID()).entity;
        T.set(character::Ground, row, &below);
        T.set(character::Tall, row, w.plain ? w.height : c.GetShape()->GetLocalBounds().GetSize().GetY());
        w.pose.position = c.GetPosition();

        const auto &p = w.pose.position;
        const auto &q = w.pose.rotation;
        list.push_back(e);
        places.push_back({{p.GetX(), p.GetY(), p.GetZ()}, {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}, {1, 1, 1}});
    }
    if (!list.empty()) haniya::ext::call([&](HaniyaExtError* err) { return ctx->set_poses(ctx->ctx, list.data(), list.size(), places.data(), err); });
}
}
