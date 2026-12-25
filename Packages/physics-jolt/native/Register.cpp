// The library of the package: its system, events and functions.
#include "Physics.hpp"
#include "Plan.hpp"

namespace {
using namespace haniya::ext;
constexpr const char* kReads[]{"core.MeshInstance", "physics.Collider", "physics.Soft"};
constexpr const char* kWrites[]{"core.Transform", "physics.Body", "physics.Joint", "physics.Character", "physics.Vehicle", "physics.Wheel", "physics.Contact", "physics.JointBroke"};

int32_t run(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { static_cast<physics::Physics*>(user)->step(ctx); });
}
// What came in the last step is there for the rays of the game before physics runs again.
int32_t ready(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    auto& p = *static_cast<physics::Physics*>(user);
    p.tick = ctx->tick;
    if (p.structure == ctx->structure && (!p.plan || p.plan->tick == ctx->tick)) return HANIYA_EXT_OK;
    return caught(err, [&] { p.sync(ctx); });
}
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    const Host host(api);
    auto* p = new physics::Physics(api);
    *desc = {sizeof(HaniyaExtensionDesc), "physics-jolt", "1.0.0", "MIT", p};
    const HaniyaEventField contact[]{{"a", HANIYA_FIELD_ENTITY}, {"b", HANIYA_FIELD_ENTITY}, {"aPart", HANIYA_FIELD_ENTITY}, {"bPart", HANIYA_FIELD_ENTITY},
                                     {"begins", HANIYA_FIELD_BOOL}, {"sensor", HANIYA_FIELD_BOOL}, {"point", HANIYA_FIELD_VEC3}, {"normal", HANIYA_FIELD_VEC3}, {"speed", HANIYA_FIELD_F32}};
    const HaniyaEventField broke[]{{"joint", HANIYA_FIELD_ENTITY}, {"a", HANIYA_FIELD_ENTITY}, {"b", HANIYA_FIELD_ENTITY}, {"force", HANIYA_FIELD_F32}};
    int32_t code = host.registerEvent("physics.Contact", contact, err);
    if (!code) code = host.registerEvent("physics.JointBroke", broke, err);
    if (!code) code = physics::registerFunctions(host, p, err);
    if (!code) code = physics::registerQueries(host, p, err);
    if (!code) code = physics::registerBaking(host, err);
    if (!code) code = host.registerSystem("physics.ready", HANIYA_PHASE_BEGIN, kReads, kWrites, ready, p, {}, {}, err);
    if (!code) code = host.registerSystem("physics.step", HANIYA_PHASE_PHYSICS, kReads, kWrites, run, p, {}, {}, err);
    if (code) delete p, desc->state = nullptr;
    return code;
}
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<physics::Physics*>(state); }
