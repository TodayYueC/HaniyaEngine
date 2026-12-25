// What moves bodies from outside, and where they went.
#include "Physics.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>

namespace physics {
void Physics::moveKinematic(float dt) {
    auto& bodies = system->GetBodyInterfaceNoLock();
    const auto& B = tables.bodies;
    for (std::size_t row = 0; row < B.size(); ++row) {
        auto& t = *things.find(B.entity(row));
        if (t.moved) bodies.MoveKinematic(t.id, t.pose.position, t.pose.rotation, dt);
        else if (t.carried) bodies.SetLinearAndAngularVelocity(t.id, vec(B.at<float>(body::Velocity, row)), vec(B.at<float>(body::Spin, row)));
    }
}

void Physics::push(const HaniyaSystemCtx* ctx) {
    auto& bodies = system->GetBodyInterfaceNoLock();
    for (const auto& p : pushes) {
        uint8_t alive = 0;
        char text[8];
        HaniyaExtError err{0, text, sizeof(text)};
        if (ctx->changes(ctx->ctx, &p.entity, 1, 0, &alive, &err) != HANIYA_EXT_OK) continue;  // It is gone since.
        if (auto* w = walkers.find(p.entity)) {
            if (p.kind == Push::Impulse) w->character->SetLinearVelocity(w->character->GetLinearVelocity() + p.value / w->character->GetMass());
            else if (p.kind == Push::Force) w->character->SetLinearVelocity(w->character->GetLinearVelocity() + p.value * ctx->dt / w->character->GetMass());
            else wrong(haniya::ext::nameOf(ctx, p.entity) + ": a Character does not turn by a push; set its rotation");
            const Vec3 now = w->character->GetLinearVelocity();
            tables.characters.set(character::Velocity, std::size_t(tables.characters.row(p.entity)), now.mF32);
            continue;
        }
        const auto* t = holderOf(ctx, p.entity);
        if (!t || t->role == Role::Fixed) wrong(haniya::ext::nameOf(ctx, p.entity) + " has no Body, so nothing can push it");
        switch (p.kind) {
        case Push::Impulse: p.hasPoint ? bodies.AddImpulse(t->id, p.value, p.at) : bodies.AddImpulse(t->id, p.value); break;
        case Push::Force: p.hasPoint ? bodies.AddForce(t->id, p.value, p.at) : bodies.AddForce(t->id, p.value); break;
        case Push::Twist: bodies.AddAngularImpulse(t->id, p.value); break;
        case Push::Torque: bodies.AddTorque(t->id, p.value); break;
        }
    }
    pushes.clear();
}

void Physics::writeBodies(const HaniyaSystemCtx* ctx) {
    auto& B = tables.bodies;
    const auto& bodies = system->GetBodyInterfaceNoLock();
    std::vector<Entity> now;
    std::vector<std::pair<int, Entity>> all;
    const auto depth = [&](Entity e) {
        int n = 0;
        for (Entity up = 0;; e = up, ++n) {
            haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &e, 1, &up, err); });
            if (!up) return n;
        }
    };
    for (const auto kind : {JPH::EBodyType::RigidBody, JPH::EBodyType::SoftBody}) {
        const auto* list = system->GetActiveBodiesUnsafe(kind);
        for (std::uint32_t i = 0; i < system->GetNumActiveBodies(kind); ++i) {
            const auto* t = thingOf(list[i]);
            if (t->role == Role::Body || t->role == Role::Soft) now.push_back(t->entity);
        }
    }
    std::sort(now.begin(), now.end());
    std::vector<Entity> changed;
    std::set_union(now.begin(), now.end(), awake.begin(), awake.end(), std::back_inserter(changed));
    bool nested = false;
    for (std::size_t row = 0; row < B.size(); ++row)
        if (const auto* t = things.find(B.entity(row)); t->below) {
            nested = true;
            if (!std::binary_search(changed.begin(), changed.end(), t->entity)) all.emplace_back(0, t->entity);
        }
    for (const auto e : changed) if (things.find(e)) all.emplace_back(0, e);
    if (nested) {  // Parents first, as they carry the others.
        for (auto& [n, e] : all) n = depth(e);
        std::sort(all.begin(), all.end());
    }
    std::vector<Entity> list;
    std::vector<HaniyaPose> places;
    for (const auto& [n, e] : all) {
        auto& t = *things.find(e);
        JPH::BodyLockRead lock(system->GetBodyLockInterfaceNoLock(), t.id);
        const auto& b = lock.GetBody();
        if (t.role == Role::Body) {
            const auto row = std::size_t(B.row(e));
            if (!t.moved) {
                const JPH::Vec3 v = b.GetLinearVelocity(), w = b.GetAngularVelocity();
                B.set(body::Velocity, row, &v.mF32[0]);
                B.set(body::Spin, row, &w.mF32[0]);
            }
            B.set(body::Asleep, row, !b.IsActive());
        }
        // One that the game moves is where the game put it.
        if (t.moved || (t.role == Role::Soft && !static_cast<const JPH::SoftBodyMotionProperties*>(b.GetMotionPropertiesUnchecked())->GetUpdatePosition())) continue;
        t.pose.position = b.GetPosition(), t.pose.rotation = b.GetRotation();
        const auto& [p, q, s] = t.pose;
        list.push_back(e);
        places.push_back({{p.GetX(), p.GetY(), p.GetZ()}, {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}, {1, 1, 1}});
    }
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->set_poses(ctx->ctx, list.data(), list.size(), places.data(), err); });
    for (std::size_t row = 0; row < B.size(); ++row) {
        auto& t = *things.find(B.entity(row));
        t.carried = std::exchange(t.moved, false);
    }
    awake = std::move(now);
    (void)bodies;
}
}
