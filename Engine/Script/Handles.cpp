#include "Internal.hpp"
#include <cmath>
#include <limits>

namespace haniya::script {

bool jsReadNumber(JSContext* ctx, JSValueConst v, double& out) {
    return JS_IsNumber(v) && JS_ToFloat64(ctx, &out, v) == 0 && std::isfinite(out);
}

bool jsReadFloatArray(JSContext* ctx, JSValueConst v, float* dst, std::size_t count) {
    if (!JS_IsObject(v)) return false;
    for (std::size_t i = 0; i < count; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(i));
        double d = 0;
        const bool ok = jsReadNumber(ctx, e, d);
        JS_FreeValue(ctx, e);
        if (!ok) return false;
        dst[i] = static_cast<float>(d);
    }
    return true;
}

std::string jsReadString(JSContext* ctx, JSValueConst v) {
    if (!JS_IsString(v)) return {};
    const char* s = JS_ToCString(ctx, v);
    std::string out = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
    return out;
}

std::string jsCompName(JSContext* ctx, JSValueConst v) {
    if (JS_IsString(v)) return jsReadString(ctx, v);
    if (JS_IsObject(v)) {
        JSValue p = JS_GetPropertyStr(ctx, v, "__component");
        std::string s = jsReadString(ctx, p);
        JS_FreeValue(ctx, p);
        return s;
    }
    return {};
}

JSValue packEntity(JSContext* ctx, EntityHandle h) {
    const std::uint64_t packed = h.valid() ? ((std::uint64_t(h.generation) << 32) | std::uint64_t(h.slot)) : 0ull;
    return JS_NewBigUint64(ctx, packed);
}

JSValue packPending(JSContext* ctx, std::int64_t tokenId) {
    return JS_NewBigInt64(ctx, -tokenId);
}

Result<std::uint64_t> unpackSeed64(JSContext* ctx, JSValueConst val, std::string_view path) {
    if (!JS_IsBigInt(val))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected 64-bit unsigned bigint, not number or other type"};
    std::uint64_t out = 0;
    if (JS_ToBigUint64(ctx, &out, val) != 0)
        return Error{ErrorCode::InvalidValue, std::string(path), "failed to convert bigint to uint64"};
    JSValue roundtrip = JS_NewBigUint64(ctx, out);
    const bool exact = JS_IsStrictEqual(ctx, val, roundtrip);
    JS_FreeValue(ctx, roundtrip);
    if (!exact)
        return Error{ErrorCode::OutOfRange, std::string(path), "bigint must be in [0, 2^64 - 1]"};
    return out;
}

Result<EntityHandle> unpackEntity(JSContext* ctx, JSValueConst val, std::uint64_t worldId, std::string_view path) {
    auto raw = unpackSeed64(ctx, val, path);
    if (auto* err = std::get_if<Error>(&raw)) return *err;
    const std::uint64_t v = std::get<std::uint64_t>(raw);
    if (v == 0) return EntityHandle{};
    const auto gen = static_cast<std::uint32_t>(v >> 32);
    const auto slot = static_cast<std::uint32_t>(v & 0xFFFFFFFFu);
    if (gen == 0)
        return Error{ErrorCode::StaleHandle, std::string(path), "invalid entity handle (generation 0)"};
    return EntityHandle{worldId, slot, gen};
}

Result<world::Target> unpackTarget(JSContext* ctx, JSValueConst val, Instance& inst, std::string_view path) {
    if (!JS_IsBigInt(val))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected EntityId bigint, not number or other type"};
    std::int64_t signedVal = 0;
    if (JS_ToBigInt64(ctx, &signedVal, val) == 0 && signedVal < 0) {
        JSValue roundtrip = JS_NewBigInt64(ctx, signedVal);
        const bool exact = JS_IsStrictEqual(ctx, val, roundtrip);
        JS_FreeValue(ctx, roundtrip);
        if (!exact)
            return Error{ErrorCode::StaleHandle, std::string(path), "invalid pending entity token"};
        const std::int64_t tokenId = -signedVal;
        if (tokenId < inst.pendingBase ||
            static_cast<std::size_t>(tokenId - inst.pendingBase) >= inst.pendingSpawns.size())
            return Error{ErrorCode::StaleHandle, std::string(path), "pending entity token expired or out of step"};
        return world::Target{inst.pendingSpawns[static_cast<std::size_t>(tokenId - inst.pendingBase)]};
    }
    auto handle = unpackEntity(ctx, val, inst.host->simulation->world().id(), path);
    if (auto* err = std::get_if<Error>(&handle)) return *err;
    const auto h = std::get<EntityHandle>(handle);
    if (!h.valid())
        return Error{ErrorCode::StaleHandle, std::string(path), "null entity handle"};
    return world::Target{h};
}

}  // namespace haniya::script
