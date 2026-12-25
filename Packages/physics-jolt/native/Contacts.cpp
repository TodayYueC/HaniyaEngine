// What touches what: how parts of bodies meet, and the event physics.Contact.
#include "Physics.hpp"
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <cmath>

namespace physics {
const Part& partOf(const Thing& t, const JPH::Shape* shape, JPH::SubShapeID id) {
    if (t.parts.size() < 2) return t.parts[0];
    JPH::SubShapeID rest;
    return t.parts[static_cast<const JPH::CompoundShape*>(shape)->GetSubShapeIndexFromID(id, rest)];
}

namespace {
const Thing& of(const JPH::Body& b) { return *reinterpret_cast<const Thing*>(b.GetUserData()); }
// A character meets the world through its listener; its body is there for sensors, rays and bodies that hit it.
bool walks(const JPH::Body& b) { return of(b).role == Role::Character; }
JPH::SubShapeIDPair keyOf(const JPH::CharacterVirtual* c, std::uint32_t other, JPH::SubShapeID sub) {
    // Ids of bodies never have this bit, so these pairs are like no others.
    return {JPH::BodyID(c->GetInnerBodyID()), JPH::SubShapeID(), JPH::BodyID(other), sub};
}
}

JPH::ValidateResult Contacts::OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult& hit) {
    const auto &x = of(a), &y = of(b);
    if (!x.mixed && !y.mixed) return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    return p_.layers.meet(partOf(x, a.GetShape(), hit.mSubShapeID1).layer, partOf(y, b.GetShape(), hit.mSubShapeID2).layer) ? JPH::ValidateResult::AcceptContact
                                                                                                                               : JPH::ValidateResult::RejectContact;
}

void Contacts::settle(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings& s) const {
    const auto &x = of(a), &y = of(b);
    if (!x.mixed && !y.mixed) return;
    const auto &i = partOf(x, a.GetShape(), m.mSubShapeID1), &j = partOf(y, b.GetShape(), m.mSubShapeID2);
    s.mCombinedFriction = std::sqrt(i.friction * j.friction);
    s.mCombinedRestitution = std::max(i.bounce, j.bounce);
    s.mIsSensor = s.mIsSensor || i.sensor || j.sensor;
    s.mRelativeLinearSurfaceVelocity = b.GetRotation() * j.surface - a.GetRotation() * i.surface;
}

void Contacts::note(Note n) {
    const std::lock_guard guard(lock_);
    notes_.push_back(n);
}

void Contacts::OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings& s) {
    settle(a, b, m, s);
    if (walks(a) || walks(b)) return;
    const auto &x = of(a), &y = of(b);
    const auto at = m.GetWorldSpaceContactPointOn1(0);
    const float speed = (a.GetPointVelocity(at) - b.GetPointVelocity(at)).Dot(m.mWorldSpaceNormal);
    note({{a.GetID(), m.mSubShapeID1, b.GetID(), m.mSubShapeID2}, x.entity, y.entity, partOf(x, a.GetShape(), m.mSubShapeID1).entity, partOf(y, b.GetShape(), m.mSubShapeID2).entity,
          true, s.mIsSensor, Vec3(at), m.mWorldSpaceNormal, std::max(speed, 0.f)});
}
void Contacts::OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings& s) { settle(a, b, m, s); }
void Contacts::OnContactRemoved(const JPH::SubShapeIDPair& pair) { note({pair, 0, 0, 0, 0, false, false, Vec3::sZero(), Vec3::sZero(), 0}); }

bool Contacts::OnContactValidate(const JPH::CharacterVirtual* c, const JPH::CharacterContact& hit) {
    const auto* t = reinterpret_cast<const Thing*>(hit.mUserData);
    if (!t->mixed) return true;
    const auto shape = p_.system->GetBodyInterfaceNoLock().GetShape(hit.mBodyB);
    return p_.layers.meet(p_.walkers.find(c->GetUserData())->layer, partOf(*t, shape, hit.mSubShapeIDB).layer);
}
void Contacts::OnContactAdded(const JPH::CharacterVirtual* c, const JPH::CharacterContact& hit, JPH::CharacterContactSettings& s) {
    const auto* t = reinterpret_cast<const Thing*>(hit.mUserData);
    const auto shape = p_.system->GetBodyInterfaceNoLock().GetShape(hit.mBodyB);
    const auto& part = partOf(*t, shape, hit.mSubShapeIDB);
    if (part.sensor) s.mCanPushCharacter = false, s.mCanReceiveImpulses = false;
    const auto me = Entity(c->GetUserData());
    note({keyOf(c, hit.mBodyB.GetIndexAndSequenceNumber(), hit.mSubShapeIDB), me, t->entity, me, part.entity, true, part.sensor || hit.mIsSensorB, Vec3(hit.mPosition),
          -hit.mContactNormal, std::max((hit.mLinearVelocity - c->GetLinearVelocity()).Dot(hit.mContactNormal), 0.f)});
}
void Contacts::OnContactPersisted(const JPH::CharacterVirtual*, const JPH::CharacterContact& hit, JPH::CharacterContactSettings& s) {
    const auto* t = reinterpret_cast<const Thing*>(hit.mUserData);
    if (t->mixed && partOf(*t, p_.system->GetBodyInterfaceNoLock().GetShape(hit.mBodyB), hit.mSubShapeIDB).sensor) s.mCanPushCharacter = false, s.mCanReceiveImpulses = false;
}
void Contacts::OnContactRemoved(const JPH::CharacterVirtual* c, const JPH::BodyID& body, const JPH::SubShapeID& sub) {
    note({keyOf(c, body.GetIndexAndSequenceNumber(), sub), 0, 0, 0, 0, false, false, Vec3::sZero(), Vec3::sZero(), 0});
}
bool Contacts::OnCharacterContactValidate(const JPH::CharacterVirtual* c, const JPH::CharacterContact& hit) {
    return p_.layers.meet(p_.walkers.find(c->GetUserData())->layer, p_.walkers.find(hit.mCharacterB->GetUserData())->layer);
}
void Contacts::OnCharacterContactAdded(const JPH::CharacterVirtual* c, const JPH::CharacterContact& hit, JPH::CharacterContactSettings&) {
    const auto me = Entity(c->GetUserData()), other = Entity(hit.mCharacterB->GetUserData());
    note({keyOf(c, hit.mCharacterB->GetInnerBodyID().GetIndexAndSequenceNumber(), hit.mSubShapeIDB), me, other, me, other, true, false, Vec3(hit.mPosition), -hit.mContactNormal,
          std::max((hit.mLinearVelocity - c->GetLinearVelocity()).Dot(hit.mContactNormal), 0.f)});
}
void Contacts::OnCharacterContactRemoved(const JPH::CharacterVirtual* c, const JPH::CharacterID& other, const JPH::SubShapeID& sub) {
    for (const auto* one : p_.crowd.mCharacters)
        if (one->GetID() == other) return note({keyOf(c, one->GetInnerBodyID().GetIndexAndSequenceNumber(), sub), 0, 0, 0, 0, false, false, Vec3::sZero(), Vec3::sZero(), 0});
}
void Contacts::OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body& b, Vec3& linear, Vec3&) {
    // A conveyor carries who stands on it; which part that is does not matter to a body with one.
    const auto& t = of(b);
    if (t.parts.size() == 1 && t.parts[0].surface != Vec3::sZero()) linear += b.GetRotation() * t.parts[0].surface;
}

std::vector<Contacts::Touch> Contacts::touching() const {
    std::vector<Touch> out;
    for (const auto& [pair, touch] : touching_) out.push_back(touch);
    std::sort(out.begin(), out.end(), [](const Touch& a, const Touch& b) { return a.pair < b.pair; });
    return out;
}
void Contacts::restore(const Touch& t) {
    if (touching_.emplace(t.pair, t).second) ++pairs_[{std::min(t.aPart, t.bPart), std::max(t.aPart, t.bPart), t.sensor}];
}

void Contacts::emit(const HaniyaSystemCtx* ctx) {
    // Threads add in any order; one pair of shapes is always in order, and the rest is sorted.
    std::stable_sort(notes_.begin(), notes_.end(), [](const Note& a, const Note& b) { return a.pair < b.pair; });
    struct Change {
        int before;
        const Note* first = nullptr;
        Touch touch{};
    };
    std::map<Pair, Change> changes;
    const auto count = [&](const Touch& t, int by) -> Change& {
        const Pair key{std::min(t.aPart, t.bPart), std::max(t.aPart, t.bPart), t.sensor};
        auto& now = pairs_[key];
        auto& change = changes.try_emplace(key, Change{now}).first->second;
        now += by;
        return change;
    };
    for (const auto& n : notes_) {
        if (n.added) {
            const Touch t{n.pair, n.a, n.b, n.aPart, n.bPart, n.sensor};
            const auto [at, fresh] = touching_.try_emplace(n.pair, t);
            if (!fresh) {  // A shape was replaced, and its number now stands for another part.
                count(at->second, -1).touch = at->second;
                at->second = t;
            }
            auto& change = count(t, 1);
            if (!change.first || n.speed > change.first->speed) change.first = &n;
            change.touch = t;
        } else if (const auto at = touching_.find(n.pair); at != touching_.end()) {
            count(at->second, -1).touch = at->second;
            touching_.erase(at);
        }
    }
    using namespace haniya::ext;
    for (const auto& [key, change] : changes) {
        const auto now = pairs_.find(key);
        const bool begins = now->second > 0, was = change.before > 0;
        if (!begins) pairs_.erase(now);
        if (begins == was) continue;
        const auto& t = change.touch;
        const auto* n = begins ? change.first : nullptr;
        const bool same = n && n->a == t.a;
        const Vec3 point = n ? n->point : Vec3::sZero(), normal = n ? (same ? n->normal : -n->normal) : Vec3::sZero();
        call([&](HaniyaExtError* err) {
            return haniya::ext::emit(ctx, "physics.Contact", {{"a", makeU64(t.a)}, {"b", makeU64(t.b)}, {"aPart", makeU64(t.aPart)}, {"bPart", makeU64(t.bPart)},
                                     {"begins", makeBool(begins)}, {"sensor", makeBool(t.sensor)}, {"point", makeBuffer(std::span<const float>(point.mF32, 3))},
                                     {"normal", makeBuffer(std::span<const float>(normal.mF32, 3))}, {"speed", makeF64(n ? n->speed : 0)}}, err);
        });
    }
    notes_.clear();
}
}
