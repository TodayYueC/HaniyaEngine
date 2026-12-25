// The life of the world: from the components to Jolt, a step, and back.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>
#include <chrono>
#include <thread>

namespace physics {
Physics::Jolt::Jolt() {
    static const bool started = [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory;
        JPH::RegisterTypes();
        return true;
    }();
    (void)started;
}

Physics::Physics(const HaniyaHostApi* api) : host(api) {
    scratch = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(64 * 1024 * 1024);
    start();
}
Physics::~Physics() { clear(); }

void Physics::start() {
    const auto threads = settings.threads ? settings.threads : std::max(1u, std::thread::hardware_concurrency() / 2);
    jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, int(threads) - 1);
    system = std::make_unique<JPH::PhysicsSystem>();
    system->Init(settings.bodies, 0, settings.pairs, settings.contacts, layers, layers, layers);
    system->SetGravity(gravity);
    system->SetContactListener(&contacts);
    auto s = system->GetPhysicsSettings();
    s.mPointVelocitySleepThreshold = settings.sleepSpeed, s.mTimeBeforeSleep = settings.sleepSeconds;
    system->SetPhysicsSettings(s);
}

void Physics::clear() {
    std::vector<Entity> all;
    cars.each([&](Driven& c) { dropVehicle(c); });
    joints.each([&](Hinged& j) { dropJoint(j); });
    crowd.mCharacters.clear();
    things.each([&](Thing& t) {
        if (t.role == Role::Character) t.id = {};  // It goes with its character.
        else all.push_back(t.entity);
    });
    walkers.clear();
    if (system) for (const auto e : all) destroy(e);
    things.clear(), placed.clear(), joints.clear(), cars.clear(), sheets.clear();
    apart->pairs.clear();
    contacts.clear();
    awake.clear(), pushes.clear(), sequences.clear(), freeIds.clear();
    tables.each([](Table& t) { t.forget(); });
    seen = 0, structure = ~0ull, nextCharacter = 1;
}

void Physics::setLayers(std::vector<std::string> names, std::span<const std::uint32_t> ignored) {
    layers.set(std::move(names), ignored);
    relayer = true;  // Everything is made anew with the numbers of the new ones.
}

void Physics::sync(const HaniyaSystemCtx* ctx) {
    if (relayer) {
        const auto waiting = std::move(pushes);
        clear();
        start();
        pushes = waiting;
        relayer = false;
    }
    if (plan) beginRestore();
    system->SetGravity(gravity);
    tables.each([&](Table& t) { t.read(ctx); });
    // Joints and vehicles hold bodies, so theirs go first.
    for (const auto e : tables.joints.gone())
        if (const auto j = joints.take(e)) dropJoint(*j);
    for (const auto e : tables.vehicles.gone())
        if (const auto c = cars.take(e)) dropVehicle(*c);
    syncBodies(ctx);
    syncCharacters(ctx);
    syncSofts(ctx);
    syncJoints(ctx);
    syncVehicles(ctx);
    resumed = false;
    if (plan) finishRestore();
    structure = ctx->structure;
    seen = resumed ? 0 : ctx->moves(ctx->ctx);
}

void Physics::step(const HaniyaSystemCtx* ctx) {
    const auto begin = std::chrono::steady_clock::now();
    if (plan && plan->tick == ctx->tick) return;  // What this step does is put back when it ends.
    sync(ctx);
    push(ctx);
    moveKinematic(ctx->dt);
    movePins(ctx->dt);
    walk(ctx);
    const auto error = system->Update(ctx->dt, int(settings.steps), scratch.get(), jobs.get());
    if (error != JPH::EPhysicsUpdateError::None) {
        const auto has = [&](JPH::EPhysicsUpdateError what) { return (error & what) != JPH::EPhysicsUpdateError::None; };
        const bool pairs = has(JPH::EPhysicsUpdateError::BodyPairCacheFull);
        wrong(std::string("more ") + (pairs ? "bodies are near each other" : "things touch") + " than there is room for; raise it with physics.configure({ limits: { " +
                  (pairs ? "pairs: " + std::to_string(settings.pairs * 2) : "contacts: " + std::to_string(settings.contacts * 2)) + " } })", HANIYA_EXT_OUT_OF_RANGE);
    }
    writeBodies(ctx);
    readJoints(ctx);
    readVehicles(ctx);
    contacts.emit(ctx);
    if (ctx->tick % 600 == 0) shapes.tidy();
    seen = ctx->moves(ctx->ctx);
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    ctx->set_metric(ctx->ctx, "physics.ms", milliseconds);
    ctx->set_metric(ctx->ctx, "physics.bodies", system->GetNumBodies());
    ctx->set_metric(ctx->ctx, "physics.awake", system->GetNumActiveBodies(JPH::EBodyType::RigidBody));
}
}
