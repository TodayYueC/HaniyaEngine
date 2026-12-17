// Project-level C++20 native extension for Samples/Games/Starter (zero Engine/ modifications).
#include <haniya/ext.hpp>
#include <cmath>
#include <cstdint>

namespace {

// Batch-steps hazard positions, bounces against arena bounds, and returns hit count against player.
int32_t stepHazardsFn(void*, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err) {
    if (argc != 9) return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "starter_step_hazards expects 9 arguments");
    std::span<float> pos, vel;
    if (!haniya::ext::asMutSpan<float>(args[0], pos) || !haniya::ext::asMutSpan<float>(args[1], vel))
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "pos and vel must be Float32Array");
    for (uint32_t i = 2; i < 9; ++i) {
        if (args[i].kind != HANIYA_ARG_F64 || !std::isfinite(args[i].as.f64))
            return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "scalar arguments must be finite numbers");
    }
    const int64_t count = static_cast<int64_t>(args[2].as.f64);
    if (count < 0 || static_cast<size_t>(count) * 2 > pos.size() || static_cast<size_t>(count) * 2 > vel.size())
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "count exceeds pos/vel buffer length");

    const float dt = static_cast<float>(args[3].as.f64);
    const float halfW = static_cast<float>(args[4].as.f64);
    const float halfH = static_cast<float>(args[5].as.f64);
    const float px = static_cast<float>(args[6].as.f64);
    const float py = static_cast<float>(args[7].as.f64);
    const float hitRadiusSq = static_cast<float>(args[8].as.f64);

    int32_t hits = 0;
    for (int64_t i = 0; i < count; ++i) {
        const size_t k = static_cast<size_t>(i) * 2;
        float x = pos[k] + vel[k] * dt;
        float y = pos[k + 1] + vel[k + 1] * dt;
        if (x > halfW) { x = halfW; vel[k] = -std::fabs(vel[k]); }
        else if (x < -halfW) { x = -halfW; vel[k] = std::fabs(vel[k]); }
        if (y > halfH) { y = halfH; vel[k + 1] = -std::fabs(vel[k + 1]); }
        else if (y < -halfH) { y = -halfH; vel[k + 1] = std::fabs(vel[k + 1]); }
        pos[k] = x;
        pos[k + 1] = y;
        const float dx = x - px;
        const float dy = y - py;
        if (dx * dx + dy * dy <= hitRadiusSq) ++hits;
    }
    *out = haniya::ext::makeF64(static_cast<double>(hits));
    return HANIYA_EXT_OK;
}

// Procedural 3D bipyramid / crystal prism mesh operator for collectible shards.
int32_t evalPrismOp(void*, const HaniyaOpRequest* req, const HaniyaMeshOutput* out, HaniyaExtError* err) {
    const float r = static_cast<float>(haniya::ext::paramOf(req, "radius", 16.0));
    const float h = static_cast<float>(haniya::ext::paramOf(req, "height", 26.0));
    if (!(r > 0.0f) || !(h > 0.0f))
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "radius and height must be positive");
    const float hh = h * 0.5f;
    const float pos[18] = {
         0.0f,  0.0f,  hh,  // top apex
         r,     0.0f,  0.0f,
         0.0f,  r,     0.0f,
        -r,     0.0f,  0.0f,
         0.0f, -r,     0.0f,
         0.0f,  0.0f, -hh,  // bottom apex
    };
    const float uvs[12] = {
        0.5f, 1.0f, 0.0f, 0.5f, 0.25f, 0.5f, 0.5f, 0.5f, 0.75f, 0.5f, 0.5f, 0.0f,
    };
    const uint32_t idx[24] = {
        0, 1, 2,  0, 2, 3,  0, 3, 4,  0, 4, 1,
        5, 2, 1,  5, 3, 2,  5, 4, 3,  5, 1, 4,
    };
    return out->emit_mesh(out->out_ctx, pos, 6, nullptr, uvs, idx, 24);
}

// Native ECS system that records a lightweight deterministic pulse metric each tick.
int32_t pulseSystemFn(void*, const HaniyaSystemCtx* ctx, HaniyaExtError*) {
    if (ctx && ctx->set_metric) {
        const double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(ctx->tick) * 0.12);
        ctx->set_metric(ctx->ctx, "ext.pulse", pulse);
    }
    return HANIYA_EXT_OK;
}

}  // namespace

extern "C" {

HANIYA_EXT_EXPORT int32_t haniya_extension_register(
    const HaniyaHostApi* host, HaniyaExtensionDesc* outDesc, HaniyaExtError* err) {
    haniya::ext::Host h(host);
    if (!h.valid() || !outDesc)
        return haniya::ext::fail(err, HANIYA_EXT_UNSUPPORTED, "incompatible host ABI");

    static constexpr const char* kSig =
        "(pos: Float32Array, vel: Float32Array, count: number, dt: number, halfW: number, halfH: number, px: number, py: number, hitRadiusSq: number) => number";
    if (int32_t rc = h.registerFunction("starter_step_hazards", kSig, &stepHazardsFn, nullptr, err); rc != HANIYA_EXT_OK)
        return rc;

    static const HaniyaOpParamDesc kDefaults[] = {{"radius", 16.0}, {"height", 26.0}};
    if (int32_t rc = h.registerOperator("starter_prism", 1, kDefaults, &evalPrismOp, nullptr, err); rc != HANIYA_EXT_OK)
        return rc;

    if (int32_t rc = h.registerSystem("starter.pulse", HANIYA_PHASE_POST_GAME, {}, {}, &pulseSystemFn, nullptr, {}, {}, err);
        rc != HANIYA_EXT_OK)
        return rc;

    outDesc->abi_version = HANIYA_EXT_ABI_VERSION;
    outDesc->struct_size = sizeof(HaniyaExtensionDesc);
    outDesc->name = "starter_ext";
    outDesc->version = "0.1.0";
    outDesc->license = "MIT";
    outDesc->state = nullptr;
    return HANIYA_EXT_OK;
}

HANIYA_EXT_EXPORT void haniya_extension_unregister(void*) {}

}  // extern "C"
