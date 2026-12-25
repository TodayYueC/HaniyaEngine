// The component Joint: what holds two bodies together, or one to the world.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/GearConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/PulleyConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

namespace physics {
namespace {
using Six = JPH::SixDOFConstraintSettings;
constexpr float kFree = FLT_MAX;

Vec3 unit(const float* v, const char* what) {
    const Vec3 out = vec(v);
    if (out.LengthSq() < 1e-12f) wrong(std::string(what) + " is [0, 0, 0]; it needs a direction");
    return out.Normalized();
}
// Perpendicular to the axis, as near to `side` as that allows.
Vec3 beside(Vec3 axis, const float* side) {
    const Vec3 v = vec(side) - axis * axis.Dot(vec(side));
    return v.LengthSq() < 1e-8f ? axis.GetNormalizedPerpendicular() : v.Normalized();
}
JPH::EMotorState motorOf(std::string_view text) {
    if (text.empty()) return JPH::EMotorState::Off;
    if (text == "speed") return JPH::EMotorState::Velocity;
    if (text == "place") return JPH::EMotorState::Position;
    wrong("Joint.motor is '" + std::string(text) + "'; expected speed or place, or \"\" for none");
}

// What a row of the table says, beside the frame.
struct Asks {
    const Table& t;
    std::size_t row;
    float n(std::size_t c) const { return t.number(c, row); }
    const float* v(std::size_t c) const { return t.at<float>(c, row); }
    std::string_view kind() const { return t.text(joint::Kind, row); }
    JPH::SpringSettings spring() const { return {JPH::ESpringMode::FrequencyAndDamping, n(joint::Spring), n(joint::SpringDamping)}; }
    JPH::MotorSettings motor() const {
        JPH::MotorSettings m(n(joint::MotorHz), n(joint::MotorDamping));
        if (n(joint::Strength) > 0) m.SetForceLimit(n(joint::Strength)), m.SetTorqueLimit(n(joint::Strength));
        return m;
    }
    bool limited() const { return n(joint::Min) != 0 || n(joint::Max) != 0; }
    void sortedLimits(const char* what) const {
        if (n(joint::Min) > n(joint::Max)) wrong(std::string("Joint.min is above Joint.max of a ") + what);
    }
};

// From the space of the entity to that of the centre of mass, which Jolt counts from.
struct Side {
    JPH::Body* body;
    JPH::RVec3 at(Vec3 local) const { return body->IsStatic() && body->GetID().IsInvalid() ? JPH::RVec3(local) : JPH::RVec3(local - body->GetShape()->GetCenterOfMass()); }
};

Ref<JPH::Constraint> hold(const Asks& ask, const Frame& f, const Side& a, const Side& b) {
    const auto kind = ask.kind();
    const auto space = JPH::EConstraintSpace::LocalToBodyCOM;
    const auto create = [&](auto& s) -> Ref<JPH::Constraint> {
        s.mSpace = space;
        return s.Create(*a.body, *b.body);
    };
    if (kind == "fixed") {
        JPH::FixedConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b), s.mAxisX1 = f.xa, s.mAxisY1 = f.ya, s.mAxisX2 = f.xb, s.mAxisY2 = f.yb;
        return create(s);
    }
    if (kind == "point") {
        JPH::PointConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b);
        return create(s);
    }
    if (kind == "distance") {
        ask.sortedLimits("distance joint");
        JPH::DistanceConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b);
        s.mMinDistance = ask.limited() ? ask.n(joint::Min) : f.length, s.mMaxDistance = ask.limited() ? ask.n(joint::Max) : f.length;
        s.mLimitsSpringSettings = ask.spring();
        return create(s);
    }
    if (kind == "hinge") {
        ask.sortedLimits("hinge");
        if (ask.limited() && (ask.n(joint::Min) > 0 || ask.n(joint::Max) < 0)) wrong("the limits of a hinge need 0 between them, which is how it stands when it is made");
        JPH::HingeConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b), s.mHingeAxis1 = f.xa, s.mNormalAxis1 = f.ya, s.mHingeAxis2 = f.xb, s.mNormalAxis2 = f.yb;
        if (ask.limited()) s.mLimitsMin = std::max(ask.n(joint::Min), -JPH::JPH_PI), s.mLimitsMax = std::min(ask.n(joint::Max), JPH::JPH_PI);
        s.mLimitsSpringSettings = ask.spring();
        s.mMaxFrictionTorque = ask.n(joint::Friction);
        s.mMotorSettings = ask.motor();
        return create(s);
    }
    if (kind == "slider") {
        ask.sortedLimits("slider");
        if (ask.limited() && (ask.n(joint::Min) > 0 || ask.n(joint::Max) < 0)) wrong("the limits of a slider need 0 between them, which is where it stands when it is made");
        JPH::SliderConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b), s.mSliderAxis1 = f.xa, s.mNormalAxis1 = f.ya, s.mSliderAxis2 = f.xb, s.mNormalAxis2 = f.yb;
        if (ask.limited()) s.mLimitsMin = ask.n(joint::Min), s.mLimitsMax = ask.n(joint::Max);
        s.mLimitsSpringSettings = ask.spring();
        s.mMaxFrictionForce = ask.n(joint::Friction);
        s.mMotorSettings = ask.motor();
        return create(s);
    }
    if (kind == "cone") {
        JPH::ConeConstraintSettings s;
        s.mPoint1 = a.at(f.a), s.mPoint2 = b.at(f.b), s.mTwistAxis1 = f.xa, s.mTwistAxis2 = f.xb;
        s.mHalfConeAngle = ask.v(joint::Swing)[0];
        return create(s);
    }
    if (kind == "swingTwist") {
        ask.sortedLimits("swingTwist joint");
        JPH::SwingTwistConstraintSettings s;
        s.mPosition1 = a.at(f.a), s.mPosition2 = b.at(f.b), s.mTwistAxis1 = f.xa, s.mPlaneAxis1 = f.ya, s.mTwistAxis2 = f.xb, s.mPlaneAxis2 = f.yb;
        s.mNormalHalfConeAngle = ask.v(joint::Swing)[0], s.mPlaneHalfConeAngle = ask.v(joint::Swing)[1];
        s.mTwistMinAngle = std::max(ask.n(joint::Min), -JPH::JPH_PI), s.mTwistMaxAngle = std::min(ask.n(joint::Max), JPH::JPH_PI);
        s.mMaxFrictionTorque = ask.n(joint::Friction);
        s.mSwingMotorSettings = s.mTwistMotorSettings = ask.motor();
        return create(s);
    }
    if (kind == "sixDof") {
        Six s;
        s.mPosition1 = a.at(f.a), s.mPosition2 = b.at(f.b), s.mAxisX1 = f.xa, s.mAxisY1 = f.ya, s.mAxisX2 = f.xb, s.mAxisY2 = f.yb;
        s.mSwingType = JPH::ESwingType::Pyramid;
        for (int i = 0; i < 6; ++i) {
            const float low = ask.v(i < 3 ? joint::MoveMin : joint::TurnMin)[i % 3], high = ask.v(i < 3 ? joint::MoveMax : joint::TurnMax)[i % 3];
            const auto axis = Six::EAxis(i);
            if (low > high) s.MakeFreeAxis(axis);
            else if (low == high && low == 0) s.MakeFixedAxis(axis);
            else s.SetLimitedAxis(axis, i < 3 ? low : std::max(low, -JPH::JPH_PI), i < 3 ? high : std::min(high, JPH::JPH_PI));
            s.mMaxFriction[i] = ask.n(joint::Friction);
            s.mMotorSettings[i] = ask.motor();
            if (i < 3) s.mLimitsSpringSettings[i] = ask.spring();
        }
        return create(s);
    }
    if (kind == "gear") {
        JPH::GearConstraintSettings s;
        s.mHingeAxis1 = f.xa, s.mHingeAxis2 = f.xb, s.mRatio = ask.n(joint::Ratio);
        return create(s);
    }
    if (kind == "pulley") {
        ask.sortedLimits("pulley");
        JPH::PulleyConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mBodyPoint1 = a.body->GetWorldTransform() * f.a, s.mBodyPoint2 = b.body->GetWorldTransform() * f.b;
        s.mFixedPoint1 = vec(ask.v(joint::Over)), s.mFixedPoint2 = vec(ask.v(joint::ToOver));
        s.mRatio = ask.n(joint::Ratio);
        s.mMinLength = ask.limited() ? ask.n(joint::Min) : 0, s.mMaxLength = ask.limited() ? ask.n(joint::Max) : f.length;
        return s.Create(*a.body, *b.body);
    }
    wrong("Joint.kind is '" + std::string(kind) + "'; expected fixed, point, distance, hinge, slider, cone, swingTwist, sixDof, gear or pulley");
}

void drive(const Asks& ask, JPH::Constraint& c) {
    const auto state = motorOf(ask.t.text(joint::Motor, ask.row));
    const float target = ask.n(joint::Target);
    const auto turn = [&] { return quat(ask.v(joint::TargetTurn), "Joint.targetTurn"); };
    switch (c.GetSubType()) {
    case JPH::EConstraintSubType::Hinge: {
        auto& h = static_cast<JPH::HingeConstraint&>(c);
        h.GetMotorSettings() = ask.motor();
        h.SetMotorState(state), h.SetTargetAngularVelocity(target), h.SetTargetAngle(target);
        break;
    }
    case JPH::EConstraintSubType::Slider: {
        auto& s = static_cast<JPH::SliderConstraint&>(c);
        s.GetMotorSettings() = ask.motor();
        s.SetMotorState(state), s.SetTargetVelocity(target), s.SetTargetPosition(target);
        break;
    }
    case JPH::EConstraintSubType::SwingTwist: {
        auto& s = static_cast<JPH::SwingTwistConstraint&>(c);
        if (state == JPH::EMotorState::Velocity) wrong("a swingTwist joint is driven to a place: motor \"place\" with targetTurn");
        s.GetSwingMotorSettings() = s.GetTwistMotorSettings() = ask.motor();
        s.SetSwingMotorState(state), s.SetTwistMotorState(state), s.SetTargetOrientationBS(turn());
        break;
    }
    case JPH::EConstraintSubType::SixDOF: {
        auto& s = static_cast<JPH::SixDOFConstraint&>(c);
        if (state == JPH::EMotorState::Velocity) wrong("a sixDof joint is driven to a place: motor \"place\" with targetTurn");
        for (int i = 3; i < 6; ++i)
            if (!s.IsFixedAxis(Six::EAxis(i))) s.GetMotorSettings(Six::EAxis(i)) = ask.motor(), s.SetMotorState(Six::EAxis(i), state);
        s.SetTargetOrientationBS(turn());
        break;
    }
    default:
        if (state != JPH::EMotorState::Off) wrong("a joint of the kind " + std::string(ask.kind()) + " has no motor; hinge, slider, swingTwist and sixDof do");
    }
}

float forceOf(const JPH::Constraint& c) {
    switch (c.GetSubType()) {
    case JPH::EConstraintSubType::Fixed: return static_cast<const JPH::FixedConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::Point: return static_cast<const JPH::PointConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::Distance: return std::abs(static_cast<const JPH::DistanceConstraint&>(c).GetTotalLambdaPosition());
    case JPH::EConstraintSubType::Hinge: return static_cast<const JPH::HingeConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::Slider: {
        const auto& s = static_cast<const JPH::SliderConstraint&>(c);
        const auto across = s.GetTotalLambdaPosition();
        return Vec3(across[0], across[1], s.GetTotalLambdaPositionLimits()).Length();
    }
    case JPH::EConstraintSubType::Cone: return static_cast<const JPH::ConeConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::SwingTwist: return static_cast<const JPH::SwingTwistConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::SixDOF: return static_cast<const JPH::SixDOFConstraint&>(c).GetTotalLambdaPosition().Length();
    case JPH::EConstraintSubType::Gear: return std::abs(static_cast<const JPH::GearConstraint&>(c).GetTotalLambda());
    case JPH::EConstraintSubType::Pulley: return std::abs(static_cast<const JPH::PulleyConstraint&>(c).GetTotalLambdaPosition());
    default: return 0;
    }
}
}

void Physics::dropJoint(Hinged& j) {
    for (const auto e : {j.a, j.b})
        if (auto* t = things.find(e)) std::erase(t->held, j.entity);
    if (j.joint) {
        auto* two = static_cast<JPH::TwoBodyConstraint*>(j.joint.GetPtr());
        auto& bodies = system->GetBodyInterfaceNoLock();
        for (const auto* b : {two->GetBody1(), two->GetBody2()})
            if (!b->GetID().IsInvalid() && !b->IsStatic() && b->IsInBroadPhase()) bodies.ActivateBody(b->GetID());
        system->RemoveConstraint(j.joint);
        j.joint = nullptr;
    }
    if (j.apart) {
        if (const auto at = apart->pairs.find(j.apart); at != apart->pairs.end() && !--at->second) apart->pairs.erase(at);
        j.apart = 0;
    }
}

void Physics::syncJoints(const HaniyaSystemCtx* ctx) {
    auto& T = tables.joints;
    std::vector<Entity> order = T.entities();
    if (plan) Plan::sorted(order, [&](Entity e) { return std::find(plan->jointOrder.begin(), plan->jointOrder.end(), e) - plan->jointOrder.begin(); });
    for (const auto e : order) {
        const auto row = std::size_t(T.row(e));
        const Asks ask{T, row};
        auto* j = joints.find(e);
        if (!j) {
            j = &joints.add(e);
            if (plan)
                if (const auto was = plan->joints.find(e); was != plan->joints.end()) j->frame = was->second.frame, j->framed = true;
        }
        const bool changed = T.state(row) == Row::Changed;
        if (T.flag(joint::Broken, row)) {
            dropJoint(*j);
            j->framed = false;  // Mended, it holds them as they are then.
            continue;
        }
        const auto body = [&](Entity held) { const auto* t = things.find(held); return t ? t->id : JPH::BodyID(); };
        // A body that was made anew, or is gone, takes the joint with it.
        if (j->joint && !changed && body(j->a) == j->idA && (!j->b || body(j->b) == j->idB)) continue;
        if (j->joint && changed && T.changed(row, joint::Motor, joint::Target, joint::TargetTurn, joint::Strength, joint::MotorHz, joint::MotorDamping, joint::Breaks) &&
            !T.changed(row, joint::Kind, joint::To, joint::Anchor, joint::ToAnchor, joint::Axis, joint::ToAxis, joint::Side, joint::Over, joint::ToOver, joint::Min, joint::Max, joint::Swing,
                       joint::MoveMin, joint::MoveMax, joint::TurnMin, joint::TurnMax, joint::Spring, joint::SpringDamping, joint::Friction, joint::Ratio, joint::Collide)) {
            drive(ask, *j->joint);
            system->GetBodyInterfaceNoLock().ActivateConstraint(static_cast<JPH::TwoBodyConstraint*>(j->joint.GetPtr()));
            continue;
        }
        try {
            const auto to = *T.at<Entity>(joint::To, row);
            const auto* a = holderOf(ctx, e);
            uint8_t alive = 0;
            if (to && ctx->changes(ctx->ctx, &to, 1, 0, &alive, nullptr) != HANIYA_EXT_OK) {
                dropJoint(*j);  // Nothing is left to hold on to.
                continue;
            }
            const auto* b = to ? holderOf(ctx, to) : nullptr;
            if (!a) wrong("a Joint needs a Body or a Collider at its entity or above it");
            if (to && !b) wrong("Joint.to is " + haniya::ext::nameOf(ctx, to) + ", which has neither a Body nor a Collider");
            if (b && b->entity == a->entity) wrong("the Joint would hold the body to itself; Joint.to names the other one, or nothing for the world");
            if (a->role == Role::Character || (b && b->role == Role::Character)) wrong("a Character cannot be held by a Joint; hold a kinematic Body that follows it");
            dropJoint(*j);
            if (!j->framed || (changed && T.changed(row, joint::Kind, joint::To, joint::Anchor, joint::ToAnchor, joint::Axis, joint::ToAxis, joint::Side, joint::Over, joint::ToOver)) || (j->a && (j->a != a->entity || j->b != (b ? b->entity : 0)))) {
                const auto own = poses(ctx, {&e, 1})[0];
                Pose other;
                if (to) other = poses(ctx, {&to, 1})[0];
                const Pose nowhere;
                const Pose &pa = a->pose, &pb = b ? b->pose : nowhere;
                const auto kind = ask.kind();
                const Vec3 at = own.to(own.scale * vec(ask.v(joint::Anchor)));
                const Vec3 axis = own.rotation * unit(ask.v(joint::Axis), "Joint.axis"), side = own.rotation * beside(unit(ask.v(joint::Axis), "Joint.axis"), ask.v(joint::Side));
                // Kinds that keep a distance hold another point of the other body, and gears have their own axis there.
                const bool apartPoint = kind == "distance" || kind == "pulley";
                const Vec3 there = apartPoint ? other.to(other.scale * vec(ask.v(joint::ToAnchor))) : at;
                const Vec3 axisThere = kind == "gear" ? other.rotation * unit(ask.v(joint::ToAxis), "Joint.toAxis") : axis;
                auto& f = j->frame;
                f.a = pa.from(at), f.b = pb.from(there);
                f.xa = pa.rotation.Conjugated() * axis, f.ya = pa.rotation.Conjugated() * side;
                f.xb = pb.rotation.Conjugated() * axisThere, f.yb = pb.rotation.Conjugated() * side;
                f.length = kind == "pulley" ? (at - vec(ask.v(joint::Over))).Length() + ask.n(joint::Ratio) * (there - vec(ask.v(joint::ToOver))).Length() : (at - there).Length();
                j->framed = true;
            }
            const auto& lock = system->GetBodyLockInterfaceNoLock();
            JPH::Body& world = JPH::Body::sFixedToWorld;
            const Side sa{lock.TryGetBody(a->id)}, sb{b ? lock.TryGetBody(b->id) : &world};
            if (!sa.body->IsRigidBody() || !sb.body->IsRigidBody()) wrong("a Soft body cannot be held by a Joint; pin its points instead");
            j->a = a->entity, j->b = b ? b->entity : 0;
            j->idA = a->id, j->idB = b ? b->id : JPH::BodyID();
            if (sa.body->IsStatic() && sb.body->IsStatic()) continue;  // Neither moves.
            // Jolt moves the second body against the first: ours against the other. Only a pulley counts from ours.
            const auto& f = j->frame;
            j->joint = ask.kind() == "pulley" ? hold(ask, f, sa, sb) : hold(ask, {f.b, f.xb, f.yb, f.a, f.xa, f.ya, f.length}, sb, sa);
            things.find(j->a)->held.push_back(e);
            if (b) things.find(j->b)->held.push_back(e);
            drive(ask, *j->joint);
            system->AddConstraint(j->joint);
            system->GetBodyInterfaceNoLock().ActivateConstraint(static_cast<JPH::TwoBodyConstraint*>(j->joint.GetPtr()));
            if (b && !T.flag(joint::Collide, row)) ++apart->pairs[j->apart = Apart::key(a->id.GetIndex(), b->id.GetIndex())];
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
    }
}

void Physics::readJoints(const HaniyaSystemCtx* ctx) {
    auto& T = tables.joints;
    const float dt = ctx->dt / float(settings.steps);
    for (std::size_t row = 0; row < T.size(); ++row) {
        auto& j = *joints.find(T.entity(row));
        if (!j.joint || !j.joint->IsActive()) continue;
        const float force = forceOf(*j.joint) / dt, breaks = T.number(joint::Breaks, row);
        T.set(joint::Force, row, force);
        if (j.joint->GetSubType() == JPH::EConstraintSubType::Hinge) T.set(joint::At, row, static_cast<JPH::HingeConstraint*>(j.joint.GetPtr())->GetCurrentAngle());
        else if (j.joint->GetSubType() == JPH::EConstraintSubType::Slider) T.set(joint::At, row, static_cast<JPH::SliderConstraint*>(j.joint.GetPtr())->GetCurrentPosition());
        if (!(breaks > 0) || force <= breaks) continue;
        T.set(joint::Broken, row, true);
        const auto a = j.a, b = j.b;
        dropJoint(j);
        j.framed = false;
        using namespace haniya::ext;
        call([&](HaniyaExtError* err) {
            return emit(ctx, "physics.JointBroke", {{"joint", makeU64(j.entity)}, {"a", makeU64(a)}, {"b", makeU64(b)}, {"force", makeF64(force)}}, err);
        });
    }
}
}
