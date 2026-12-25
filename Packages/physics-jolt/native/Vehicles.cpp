// The components Vehicle and Wheel: cars, bikes and tracked vehicles on a body.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Vehicle/MotorcycleController.h>
#include <Jolt/Physics/Vehicle/TrackedVehicleController.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <charconv>
#include <cmath>

namespace physics {
namespace {
JPH::Array<float> numbers(std::string_view text) {
    JPH::Array<float> out;
    const char* at = text.data();
    const char* end = at + text.size();
    while (at != end) {
        if (*at == ' ' || *at == ',') {
            ++at;
            continue;
        }
        float value = 0;
        const auto [next, bad] = std::from_chars(at, end, value);
        if (bad != std::errc{} || !(value > 0)) wrong("Vehicle.gears is '" + std::string(text) + "'; expected ratios above 0, first gear first, such as \"2.7 1.8 1.3 1\"");
        out.push_back(value);
        at = next;
    }
    if (out.empty()) wrong("Vehicle.gears is empty; one gear is \"2.7\"");
    return out;
}
struct Axes {
    Vec3 forward, up, right;
};
Axes axesOf(const Table& t, std::size_t row) {
    Vec3 forward = vec(t.at<float>(vehicle::Forward, row));
    forward.SetY(0);
    if (forward.LengthSq() < 1e-8f) wrong("Vehicle.forward must point ahead, across the vehicle's up, which is its y axis");
    forward = forward.Normalized();
    return {forward, Vec3::sAxisY(), forward.Cross(Vec3::sAxisY())};
}
Quat turnOf(const JPH::Mat44& m) { return m.GetRotation().GetQuaternion().Normalized(); }
}

void Physics::dropVehicle(Driven& c) {
    if (!c.constraint) return;
    system->RemoveStepListener(c.constraint);
    system->RemoveConstraint(c.constraint);
    c.constraint = nullptr;
}

void Physics::syncVehicles(const HaniyaSystemCtx* ctx) {
    auto &V = tables.vehicles, &W = tables.wheels;
    if (!V.size()) return;
    // Which wheels belong to which vehicle only changes with the structure of the world.
    if (ctx->structure != structure || plan) {
        std::unordered_map<Entity, std::vector<Entity>> found;
        for (const auto e : W.entities()) {
            Entity at = e;
            while (at && V.row(at) < 0) {
                Entity up = 0;
                haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
                at = up;
            }
            if (!at) wrong(haniya::ext::nameOf(ctx, e) + ": a Wheel needs an entity with a Vehicle above it");
            found[at].push_back(e);
        }
        for (const auto e : V.entities()) {
            auto* c = cars.find(e);
            if (!c) c = &cars.add(e);
            auto& now = found[e];
            if (plan)
                if (const auto was = plan->wheels.find(e); was != plan->wheels.end()) {
                    c->wheels = was->second;
                    Plan::sorted(now, [&](Entity w) { return std::find_if(c->wheels.begin(), c->wheels.end(), [&](const auto& r) { return r.entity == w; }) - c->wheels.begin(); });
                }
            const bool same = std::equal(now.begin(), now.end(), c->wheels.begin(), c->wheels.end(), [](Entity a, const Driven::Rest& b) { return a == b.entity; });
            if (same && c->constraint) continue;
            dropVehicle(*c);
            const auto was = std::move(c->wheels);
            c->wheels.clear();
            const auto base = poses(ctx, {&e, 1})[0];
            const auto places = poses(ctx, now);
            for (std::size_t i = 0; i < now.size(); ++i) {
                const auto old = std::find_if(was.begin(), was.end(), [&](const auto& r) { return r.entity == now[i]; });
                if (old != was.end()) c->wheels.push_back(*old);
                else c->wheels.push_back({now[i], base.from(places[i].position), (base.rotation.Conjugated() * places[i].rotation).Normalized()});
            }
        }
    }
    for (std::size_t row = 0; row < V.size(); ++row) {
        const auto e = V.entity(row);
        auto& c = *cars.find(e);
        try {
            const auto* t = things.find(e);
            if (!t || t->role != Role::Body) wrong("a Vehicle needs a Body at the same entity");
            if (c.wheels.empty()) wrong("a Vehicle needs entities with Wheel below it");
            bool rebuild = !c.constraint || c.body != t->id;
            if (V.state(row) == Row::Changed && !rebuild)
                rebuild = V.changed(row, vehicle::Kind, vehicle::Forward, vehicle::Torque, vehicle::MinRpm, vehicle::MaxRpm, vehicle::Gears, vehicle::Reverse, vehicle::ShiftUp, vehicle::ShiftDown, vehicle::AntiRoll);
            for (const auto& w : c.wheels) rebuild = rebuild || W.state(std::size_t(W.row(w.entity))) != Row::Same;
            if (rebuild) dropVehicle(c), c.body = t->id, makeVehicle(c, row, *t);
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
        const float throttle = V.number(vehicle::Throttle, row), steer = V.number(vehicle::Steer, row), brake = V.number(vehicle::Brake, row), hand = V.number(vehicle::HandBrake, row);
        if (throttle != 0 || steer != 0) system->GetBodyInterfaceNoLock().ActivateBody(c.body);
        const auto within = [](float v, float low) { return std::clamp(v, low, 1.f); };
        if (V.text(vehicle::Kind, row) == "tracks") {
            // Alone, steering turns it on the spot; otherwise the inner track slows down and then runs backwards.
            const float s = within(steer, -1), f = within(throttle, -1);
            const auto ratio = [](float r) { return std::abs(r) < 0.05f ? std::copysign(0.05f, r) : r; };
            auto& control = *static_cast<JPH::TrackedVehicleController*>(c.constraint->GetController());
            if (f == 0 && s != 0) control.SetDriverInput(std::abs(s), s > 0 ? 1.f : -1.f, s > 0 ? -1.f : 1.f, within(std::max(brake, hand), 0));
            else control.SetDriverInput(f, ratio(s < 0 ? 1 + 2 * s : 1), ratio(s > 0 ? 1 - 2 * s : 1), within(std::max(brake, hand), 0));
        } else static_cast<JPH::WheeledVehicleController*>(c.constraint->GetController())->SetDriverInput(within(throttle, -1), within(steer, -1), within(brake, 0), within(hand, 0));
    }
}

void Physics::makeVehicle(Driven& c, std::size_t row, const Thing& t) {
    const auto &V = tables.vehicles, &W = tables.wheels;
    const auto kind = V.text(vehicle::Kind, row);
    const bool tracks = kind == "tracks", bike = kind == "bike";
    if (!tracks && !bike && kind != "wheels") wrong("Vehicle.kind is '" + std::string(kind) + "'; expected wheels, bike or tracks");
    const auto axes = axesOf(V, row);
    JPH::VehicleConstraintSettings s;
    s.mUp = axes.up, s.mForward = axes.forward;
    float power = 0;
    for (const auto& w : c.wheels) power += W.number(wheel::Drive, std::size_t(W.row(w.entity)));
    for (const auto& w : c.wheels) {
        const auto at = std::size_t(W.row(w.entity));
        const auto n = [&](std::size_t column) { return W.number(column, at); };
        if (!(n(wheel::Radius) > 0) || !(n(wheel::Width) > 0)) wrong("Wheel.radius and Wheel.width must be above 0");
        const auto common = [&](JPH::WheelSettings& x) {
            // It hangs from a point above the highest place that it can reach.
            const float least = n(wheel::Radius) * 0.5f;
            x.mPosition = w.position + axes.up * (n(wheel::Up) + least);
            x.mSuspensionMinLength = least, x.mSuspensionMaxLength = least + n(wheel::Up) + n(wheel::Down);
            x.mSuspensionSpring = {JPH::ESpringMode::FrequencyAndDamping, n(wheel::Spring), n(wheel::Damping)};
            x.mSuspensionDirection = -axes.up, x.mSteeringAxis = axes.up, x.mWheelUp = axes.up, x.mWheelForward = axes.forward;
            x.mRadius = n(wheel::Radius), x.mWidth = n(wheel::Width);
        };
        if (tracks) {
            auto* x = new JPH::WheelSettingsTV;
            common(*x);
            x->mLongitudinalFriction *= n(wheel::Grip), x->mLateralFriction *= n(wheel::SideGrip);
            s.mWheels.push_back(x);
            continue;
        }
        auto* x = new JPH::WheelSettingsWV;
        common(*x);
        x->mMaxSteerAngle = n(wheel::Steers);
        x->mMaxBrakeTorque = n(wheel::Brake), x->mMaxHandBrakeTorque = n(wheel::HandBrake);
        for (auto& p : x->mLongitudinalFriction.mPoints) p.mY *= n(wheel::Grip);
        for (auto& p : x->mLateralFriction.mPoints) p.mY *= n(wheel::SideGrip);
        s.mWheels.push_back(x);
    }
    const auto side = [&](std::size_t i) { return c.wheels[i].position.Dot(axes.right); };
    // The wheel across from this one, or itself.
    const auto partner = [&](std::size_t i) {
        for (std::size_t k = 0; k < c.wheels.size(); ++k)
            if (k != i && side(k) * side(i) < 0 && std::abs((c.wheels[k].position - c.wheels[i].position).Dot(axes.forward)) < 0.1f) return k;
        return i;
    };
    const auto engine = [&](auto& control) {
        control.mEngine.mMaxTorque = V.number(vehicle::Torque, row);
        control.mEngine.mMinRPM = V.number(vehicle::MinRpm, row), control.mEngine.mMaxRPM = V.number(vehicle::MaxRpm, row);
        control.mTransmission.mGearRatios = numbers(V.text(vehicle::Gears, row));
        control.mTransmission.mReverseGearRatios = {-V.number(vehicle::Reverse, row)};
        control.mTransmission.mShiftUpRPM = V.number(vehicle::ShiftUp, row), control.mTransmission.mShiftDownRPM = V.number(vehicle::ShiftDown, row);
    };
    if (tracks) {
        auto* control = new JPH::TrackedVehicleControllerSettings;
        engine(*control);
        for (int k = 0; k < 2; ++k) {
            auto& track = control->mTracks[k];
            track.mWheels.clear();
            for (std::size_t i = 0; i < c.wheels.size(); ++i)
                if ((side(i) < 0) == (k == int(JPH::ETrackSide::Left))) track.mWheels.push_back(JPH::uint(i));
            if (track.mWheels.empty()) wrong("a Vehicle with tracks needs wheels on both sides");
            track.mDrivenWheel = track.mWheels[0];
            for (const auto i : track.mWheels) if (W.number(wheel::Drive, std::size_t(W.row(c.wheels[i].entity))) > 0) track.mDrivenWheel = i;
        }
        s.mController = control;
    } else {
        auto* control = bike ? new JPH::MotorcycleControllerSettings : new JPH::WheeledVehicleControllerSettings;
        engine(*control);
        for (std::size_t i = 0; i < c.wheels.size(); ++i) {
            const auto k = partner(i);
            if (k < i) continue;
            const auto share = [&](std::size_t one) { return std::max(W.number(wheel::Drive, std::size_t(W.row(c.wheels[one].entity))), 0.f); };
            const float both = share(i) + (k == i ? 0 : share(k));
            const bool left = side(i) < 0;
            if (both > 0) {
                JPH::VehicleDifferentialSettings d;
                d.mLeftWheel = left || k != i ? int(left ? i : k) : -1, d.mRightWheel = !left || k != i ? int(left ? k : i) : -1;
                if (k == i) d.mLeftRightSplit = left ? 0.f : 1.f;
                else d.mLeftRightSplit = share(std::size_t(d.mRightWheel)) / both;
                d.mEngineTorqueRatio = both / power;
                control->mDifferentials.push_back(d);
            }
            if (k != i && V.number(vehicle::AntiRoll, row) > 0) {
                JPH::VehicleAntiRollBar bar;
                bar.mLeftWheel = int(left ? i : k), bar.mRightWheel = int(left ? k : i), bar.mStiffness = V.number(vehicle::AntiRoll, row);
                s.mAntiRollBars.push_back(bar);
            }
        }
        s.mController = control;
    }
    JPH::BodyLockWrite lock(system->GetBodyLockInterfaceNoLock(), t.id);
    c.constraint = new JPH::VehicleConstraint(lock.GetBody(), s);
    c.constraint->SetVehicleCollisionTester(new JPH::VehicleCollisionTesterCastCylinder(lock.GetBody().GetObjectLayer(), 0.5f));
    system->AddConstraint(c.constraint);
    system->AddStepListener(c.constraint);
}

void Physics::readVehicles(const HaniyaSystemCtx* ctx) {
    auto &V = tables.vehicles, &W = tables.wheels;
    std::vector<Entity> list;
    std::vector<HaniyaPose> places;
    for (std::size_t row = 0; row < V.size(); ++row) {
        const auto e = V.entity(row);
        auto& c = *cars.find(e);
        const auto& t = *things.find(e);
        if (!c.constraint->IsActive()) continue;
        const auto axes = axesOf(V, row);
        const auto told = [&](const auto& control) {
            V.set(vehicle::Rpm, row, control.GetEngine().GetCurrentRPM());
            V.set(vehicle::Gear, row, float(control.GetTransmission().GetCurrentGear()));
        };
        const bool tracks = V.text(vehicle::Kind, row) == "tracks";
        if (tracks) told(*static_cast<JPH::TrackedVehicleController*>(c.constraint->GetController()));
        else told(*static_cast<JPH::WheeledVehicleController*>(c.constraint->GetController()));
        V.set(vehicle::Speed, row, c.constraint->GetVehicleBody()->GetLinearVelocity().Dot(t.pose.rotation * axes.forward));
        for (std::size_t i = 0; i < c.wheels.size(); ++i) {
            const auto& x = *c.constraint->GetWheel(JPH::uint(i));
            const auto at = std::size_t(W.row(c.wheels[i].entity));
            W.set(wheel::Grounded, at, x.HasContact());
            W.set(wheel::Turning, at, x.GetAngularVelocity());
            W.set(wheel::Slip, at, tracks || !x.HasContact() ? 0.f : std::max(std::abs(static_cast<const JPH::WheelWV&>(x).mLongitudinalSlip), std::abs(static_cast<const JPH::WheelWV&>(x).mLateralSlip)));
            const auto m = c.constraint->GetWheelLocalTransform(JPH::uint(i), axes.right, axes.up);
            const Vec3 p = t.pose.to(m.GetTranslation());
            const Quat q = (t.pose.rotation * turnOf(m) * c.wheels[i].rotation).Normalized();
            list.push_back(c.wheels[i].entity);
            places.push_back({{p.GetX(), p.GetY(), p.GetZ()}, {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}, {1, 1, 1}});
        }
    }
    if (!list.empty()) haniya::ext::call([&](HaniyaExtError* err) { return ctx->set_poses(ctx->ctx, list.data(), list.size(), places.data(), err); });
}
}
