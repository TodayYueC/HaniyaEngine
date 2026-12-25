// The component Joint: what holds two bodies together, or one to the world.
#include "Physics2D.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace physics2d {
void Physics2D::dropJoint(Hinged& j) {
    for (const auto e : {j.a, j.b})
        if (auto* t = things.find(e)) std::erase(t->held, j.entity);
    if (B2_IS_NON_NULL(j.id)) {
        b2Joint_WakeBodies(j.id);
        b2DestroyJoint(j.id);
        j.id = b2_nullJointId;
    }
}

void Physics2D::syncJoints(const HaniyaSystemCtx* ctx) {
    auto& T = tables.joints;
    for (std::size_t row = 0; row < T.size(); ++row) {
        const auto e = T.entity(row);
        auto* j = joints.find(e);
        if (!j) j = &joints.add(e);
        const auto n = [&](std::size_t column) { return T.number(column, row); };
        const bool changed = T.state(row) == Row::Changed;
        if (T.flag(joint::Broken, row)) {
            dropJoint(*j);
            j->framed = false;
            continue;
        }
        if (B2_IS_NON_NULL(j->id) && !changed) continue;  // A body that goes takes its joints along.
        try {
            const auto to = *T.at<Entity>(joint::To, row);
            const auto* a = holderOf(ctx, e);
            std::uint8_t alive = 0;
            if (to && ctx->changes(ctx->ctx, &to, 1, 0, &alive, nullptr) != HANIYA_EXT_OK) {
                dropJoint(*j);  // Nothing is left to hold on to.
                continue;
            }
            const auto* b = to ? holderOf(ctx, to) : nullptr;
            if (!a) wrong("a Joint needs a Body or a Collider at its entity or above it");
            if (to && !b) wrong("Joint.to is " + haniya::ext::nameOf(ctx, to) + ", which has neither a Body nor a Collider");
            if (b == a) wrong("the Joint would hold the body to itself; Joint.to names the other one, or nothing for the world");
            const auto kind = T.text(joint::Kind, row), motor = T.text(joint::Motor, row);
            const bool distance = kind == "distance", hinge = kind == "hinge", slider = kind == "slider", wheel = kind == "wheel", pull = kind == "pull";
            if (!distance && !hinge && !slider && !wheel && !pull && kind != "fixed") wrong("Joint.kind is '" + std::string(kind) + "'; expected hinge, slider, distance, fixed, wheel or pull");
            if (!motor.empty() && motor != "speed" && motor != "place") wrong("Joint.motor is '" + std::string(motor) + "'; expected speed or place, or \"\" for none");
            if (!motor.empty() && !hinge && !slider && !(wheel && motor == "speed")) wrong("a joint of the kind " + std::string(kind) + " has no such motor; hinge and slider have both, a wheel has speed");
            if (n(joint::Min) > n(joint::Max)) wrong("Joint.min is above Joint.max");
            dropJoint(*j);
            if (!j->framed || pull || (changed && T.changed(row, joint::Kind, joint::To, joint::Anchor, joint::ToAnchor, joint::Axis)) || j->a != a->entity || j->b != (b ? b->entity : 0)) {
                const auto own = poses(ctx, {&e, 1})[0];
                Pose other;
                if (to) other = poses(ctx, {&to, 1})[0];
                const Pose nowhere;
                const Pose &pa = a->pose, &pb = b ? b->pose : nowhere;
                const auto local = [&](const Pose& p, std::size_t column) { return p.to(b2Mul(p.scale, in(T.at<float>(column, row)))); };
                const b2Vec2 at = local(own, joint::Anchor), there = distance || pull ? local(other, joint::ToAnchor) : at;
                const auto* v = T.at<float>(joint::Axis, row);
                const b2Vec2 axis = b2Normalize({v[0], v[1]});
                if (axis.x == 0 && axis.y == 0) wrong("Joint.axis is [0, 0]; it needs a direction");
                const b2Rot along = slider || wheel ? b2MulRot(own.q, {axis.x, axis.y}) : b2Rot_identity;
                j->own = {pa.from(at), b2InvMulRot(pa.q, along)}, j->other = {pb.from(there), b2InvMulRot(pb.q, along)};
                j->length = b2Distance(at, there);
                j->framed = true;
            }
            j->a = a->entity, j->b = b ? b->entity : 0;
            const auto other = b ? b->id : ground;
            if (b2Body_GetType(a->id) != b2_dynamicBody && b2Body_GetType(other) != b2_dynamicBody) continue;  // Nothing to hold.
            const float strength = n(joint::Strength) > 0 ? n(joint::Strength) * in() : FLT_MAX, turning = n(joint::Strength) > 0 ? strength * in() : FLT_MAX;
            const bool limited = n(joint::Min) != 0 || n(joint::Max) != 0, speed = motor == "speed", aim = motor == "place";
            const float hertz = n(joint::Spring) > 0 ? n(joint::Spring) : aim ? 5.f : 0.f, damping = n(joint::SpringDamping);
            // Box2D moves the second body against the first: ours against the other.
            const auto base = [&](b2JointDef& d) {
                d.bodyIdA = other, d.bodyIdB = a->id, d.localFrameA = j->other, d.localFrameB = j->own, d.collideConnected = T.flag(joint::Collide, row);
            };
            if (hinge) {
                auto d = b2DefaultRevoluteJointDef();
                base(d.base);
                d.enableLimit = limited, d.lowerAngle = std::max(n(joint::Min), -0.99f * B2_PI), d.upperAngle = std::min(n(joint::Max), 0.99f * B2_PI);
                d.enableMotor = speed, d.motorSpeed = n(joint::Target), d.maxMotorTorque = turning;
                d.enableSpring = aim, d.targetAngle = n(joint::Target), d.hertz = hertz, d.dampingRatio = damping;
                j->id = b2CreateRevoluteJoint(world, &d);
            } else if (slider) {
                auto d = b2DefaultPrismaticJointDef();
                base(d.base);
                d.enableLimit = limited, d.lowerTranslation = n(joint::Min) * in(), d.upperTranslation = n(joint::Max) * in();
                d.enableMotor = speed, d.motorSpeed = n(joint::Target) * in(), d.maxMotorForce = strength;
                d.enableSpring = aim, d.targetTranslation = n(joint::Target) * in(), d.hertz = hertz, d.dampingRatio = damping;
                j->id = b2CreatePrismaticJoint(world, &d);
            } else if (wheel) {
                auto d = b2DefaultWheelJointDef();
                base(d.base);
                d.enableSpring = true, d.hertz = hertz > 0 ? hertz : 4, d.dampingRatio = damping;
                d.enableLimit = limited, d.lowerTranslation = n(joint::Min) * in(), d.upperTranslation = n(joint::Max) * in();
                d.enableMotor = speed, d.motorSpeed = n(joint::Target), d.maxMotorTorque = turning;
                // The axle belongs to the car, so the wheel is the second one: ours, with `to` the car.
                j->id = b2CreateWheelJoint(world, &d);
            } else if (distance) {
                auto d = b2DefaultDistanceJointDef();
                base(d.base);
                d.enableSpring = hertz > 0 || limited, d.hertz = hertz, d.dampingRatio = damping;
                d.length = limited ? std::max(n(joint::Max) * in(), 0.005f) : std::max(j->length, 0.005f);
                if (limited && hertz <= 0) d.enableLimit = true, d.minLength = std::max(n(joint::Min) * in(), 0.005f), d.maxLength = d.length;
                j->id = b2CreateDistanceJoint(world, &d);
            } else if (pull) {
                auto d = b2DefaultMotorJointDef();
                base(d.base);
                d.linearHertz = hertz > 0 ? hertz : 5, d.linearDampingRatio = damping, d.maxSpringForce = strength;
                j->id = b2CreateMotorJoint(world, &d);
            } else {
                auto d = b2DefaultWeldJointDef();
                base(d.base);
                d.linearHertz = d.angularHertz = hertz, d.linearDampingRatio = d.angularDampingRatio = damping;
                j->id = b2CreateWeldJoint(world, &d);
            }
            things.find(j->a)->held.push_back(e);
            if (b) things.find(j->b)->held.push_back(e);
            b2Joint_WakeBodies(j->id);
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
    }
}

void Physics2D::readJoints(const HaniyaSystemCtx* ctx) {
    auto& T = tables.joints;
    for (std::size_t row = 0; row < T.size(); ++row) {
        auto& j = *joints.find(T.entity(row));
        if (B2_IS_NULL(j.id)) continue;
        const b2BodyId a = b2Joint_GetBodyA(j.id), b = b2Joint_GetBodyB(j.id);
        if (!b2Body_IsAwake(a) && !b2Body_IsAwake(b)) continue;
        const float force = b2Length(b2Joint_GetConstraintForce(j.id)) * settings.unitsPerMetre, breaks = T.number(joint::Breaks, row);
        T.set(joint::Force, row, force);
        const auto fa = b2Joint_GetLocalFrameA(j.id), fb = b2Joint_GetLocalFrameB(j.id);
        const auto ta = b2Body_GetTransform(a), tb = b2Body_GetTransform(b);
        const auto kind = b2Joint_GetType(j.id);
        if (kind == b2_revoluteJoint || kind == b2_wheelJoint) T.set(joint::At, row, b2RelativeAngle(b2MulRot(ta.q, fa.q), b2MulRot(tb.q, fb.q)));
        else {
            const auto d = b2Sub(b2TransformWorldPoint(tb, fb.p), b2TransformWorldPoint(ta, fa.p));
            T.set(joint::At, row, (kind == b2_prismaticJoint ? b2Dot(d, b2Rot_GetXAxis(b2MulRot(ta.q, fa.q))) : b2Length(d)) * settings.unitsPerMetre);
        }
        if (!(breaks > 0) || force <= breaks) continue;
        T.set(joint::Broken, row, true);
        const auto ea = j.a, eb = j.b;
        dropJoint(j);
        j.framed = false;
        using namespace haniya::ext;
        call([&](HaniyaExtError* err) {
            return emit(ctx, "physics2d.JointBroke", {{"joint", makeU64(j.entity)}, {"a", makeU64(ea)}, {"b", makeU64(eb)}, {"force", makeF64(force)}}, err);
        });
    }
}
}
