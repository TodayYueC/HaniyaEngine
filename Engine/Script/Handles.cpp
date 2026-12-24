#include "Internal.hpp"
#include "Native/Describe.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>

namespace haniya::script {

bool jsReadNumber(JSContext* ctx, JSValueConst v, double& out) {
    return JS_IsNumber(v) && JS_ToFloat64(ctx, &out, v) == 0 && std::isfinite(out);
}

bool jsReadFloatArray(JSContext* ctx, JSValueConst v, float* dst, std::size_t count) {
    if (!JS_IsObject(v)) return false;
    if (JS_IsArray(v)) {
        std::int64_t len = 0;
        if (JS_GetLength(ctx, v, &len) != 0 || len != static_cast<std::int64_t>(count)) return false;
    } else if (JS_GetTypedArrayType(v) >= 0) {
        std::int64_t len = 0;
        if (JS_GetLength(ctx, v, &len) != 0 || len != static_cast<std::int64_t>(count)) return false;
    }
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

bool jsReadNumbers(JSContext* ctx, JSValueConst v, std::vector<double>& out) {
    if (JS_GetTypedArrayType(v) == JS_TYPED_ARRAY_FLOAT64) {
        std::vector<std::uint8_t> bytes;
        if (!jsReadByteView(ctx, v, bytes)) return false;
        out.resize(bytes.size() / sizeof(double));
        if (!out.empty()) std::memcpy(out.data(), bytes.data(), out.size() * sizeof(double));
        return std::all_of(out.begin(), out.end(), [](double d) { return std::isfinite(d); });
    }
    if (!JS_IsArray(v) && JS_GetTypedArrayType(v) < 0) return false;
    std::int64_t len = 0;
    if (JS_GetLength(ctx, v, &len) != 0) return false;
    out.resize(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(i));
        const bool ok = jsReadNumber(ctx, e, out[static_cast<std::size_t>(i)]);
        JS_FreeValue(ctx, e);
        if (!ok) return false;
    }
    return true;
}

bool jsReadByteView(JSContext* ctx, JSValueConst v, std::vector<std::uint8_t>& out) {
    if (!JS_IsObject(v)) return false;
    std::size_t off = 0, len = 0, bpe = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, v, &off, &len, &bpe);
    if (!JS_IsException(ab)) {
        std::size_t total = 0;
        const auto* ptr = JS_GetArrayBuffer(ctx, &total, ab);
        if (!ptr || off > total || len > total - off) {
            JS_FreeValue(ctx, ab);
            return false;
        }
        out.resize(len);
        if (len) std::memcpy(out.data(), ptr + off, len);
        JS_FreeValue(ctx, ab);
        return true;
    }
    JS_FreeValue(ctx, JS_GetException(ctx));
    std::size_t total = 0;
    const auto* ptr = JS_GetArrayBuffer(ctx, &total, v);
    if (!ptr) {
        JSValue exc = JS_GetException(ctx);
        JS_FreeValue(ctx, exc);
        return false;
    }
    out.resize(total);
    if (total) std::memcpy(out.data(), ptr, total);
    return true;
}

JSValue jsNewFloats(JSContext* ctx, std::span<const float> values) {
    std::array<JSValue, 16> list;  // A matrix is the longest that a component has.
    assert(values.size() <= list.size());
    for (std::size_t i = 0; i < values.size(); ++i) list[i] = JS_NewFloat64(ctx, values[i]);
    return JS_NewArrayFrom(ctx, int(values.size()), list.data());
}

std::string jsReadString(JSContext* ctx, JSValueConst v) {
    if (!JS_IsString(v)) return {};
    const char* s = JS_ToCString(ctx, v);
    std::string out = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
    return out;
}

std::string jsReadStringProp(JSContext* ctx, JSValueConst obj, const char* key) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    std::string out = jsReadString(ctx, v);
    JS_FreeValue(ctx, v);
    return out;
}

std::string jsCompName(JSContext* ctx, JSValueConst v) {
    if (JS_IsString(v)) return jsReadString(ctx, v);
    if (JS_IsObject(v)) return jsReadStringProp(ctx, v, "__component");
    return {};
}

JSValue jsGetProp(JSContext* ctx, JSValueConst obj, JsName name) {
    return JS_GetProperty(ctx, obj, static_cast<Instance*>(JS_GetContextOpaque(ctx))->literal(name.text));
}

Status jsOptFloat(JSContext* ctx, JSValueConst obj, JsName key, float& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    double d = 0;
    const bool ok = jsReadNumber(ctx, v, d);
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected finite number"};
    dst = static_cast<float>(d);
    return {};
}

Status jsOptInt32(JSContext* ctx, JSValueConst obj, JsName key, std::int32_t& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    double d = 0;
    const bool ok = jsReadNumber(ctx, v, d) && std::floor(d) == d &&
                    d >= static_cast<double>(std::numeric_limits<std::int32_t>::min()) &&
                    d <= static_cast<double>(std::numeric_limits<std::int32_t>::max());
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected 32-bit signed integer"};
    dst = static_cast<std::int32_t>(d);
    return {};
}

Status jsOptUint32(JSContext* ctx, JSValueConst obj, JsName key, std::uint32_t& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    double d = 0;
    const bool ok = jsReadNumber(ctx, v, d) && std::floor(d) == d &&
                    d >= 0.0 && d <= static_cast<double>(std::numeric_limits<std::uint32_t>::max());
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected 32-bit unsigned integer"};
    dst = static_cast<std::uint32_t>(d);
    return {};
}

Status jsOptSize(JSContext* ctx, JSValueConst obj, JsName key, std::size_t& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    double d = 0;
    const bool ok = jsReadNumber(ctx, v, d) && std::floor(d) == d && d >= 0.0 && d <= 9007199254740991.0;
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected non-negative integer"};
    dst = static_cast<std::size_t>(d);
    return {};
}

Status jsOptBool(JSContext* ctx, JSValueConst obj, JsName key, bool& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    if (!JS_IsBool(v)) {
        JS_FreeValue(ctx, v);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected boolean"};
    }
    dst = JS_ToBool(ctx, v) != 0;
    JS_FreeValue(ctx, v);
    return {};
}

Status jsOptString(JSContext* ctx, JSValueConst obj, JsName key, std::string& dst, std::string_view path,
                   bool* present) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) {
        JS_FreeValue(ctx, v);
        if (present) *present = false;
        return {};
    }
    if (!JS_IsString(v)) {
        JS_FreeValue(ctx, v);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected string"};
    }
    dst = jsReadString(ctx, v);
    JS_FreeValue(ctx, v);
    if (present) *present = true;
    return {};
}

Status jsOptFloatArray(JSContext* ctx, JSValueConst obj, JsName key, float* dst, std::size_t count, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    const bool ok = jsReadFloatArray(ctx, v, dst, count);
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected finite float array of length " + std::to_string(count)};
    return {};
}

JSValue packEntity(JSContext* ctx, EntityHandle h) {
    const std::uint64_t packed = h.valid() ? ((std::uint64_t(h.generation) << 32) | std::uint64_t(h.slot)) : 0ull;
    return JS_NewBigUint64(ctx, packed);
}

Result<std::uint64_t> unpackSeed64(JSContext* ctx, JSValueConst val, std::string_view path) {
    if (const auto key = JS_IsObject(val) ? assetKeyOf(ctx, val) : std::string{}; !key.empty())
        return Error{ErrorCode::InvalidValue, std::string(path), "is the asset \"" + key + "\", not its handle; use ctx.mesh(\"" + key + "\"), ctx.material(\"" + key + "\") or ctx.texture(\"" + key + "\")"};
    if (!JS_IsBigInt(val))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected 64-bit unsigned bigint, not number or other type"};
    std::uint64_t out = 0;
    if (!hnUnsigned64(val, &out)) return Error{ErrorCode::OutOfRange, std::string(path), "bigint must be in [0, 2^64 - 1]"};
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
    const auto& world = inst.host->simulation->world();
    auto handle = unpackEntity(ctx, val, world.id(), path);
    if (auto* err = std::get_if<Error>(&handle)) return *err;
    const auto h = std::get<EntityHandle>(handle);
    if (world.alive(h)) return world::Target{h};
    const auto packed = std::uint64_t(h.generation) << 32 | h.slot;
    if (auto it = inst.spawned.find(packed); it != inst.spawned.end()) return world::Target{it->second};
    return Error{ErrorCode::StaleHandle, std::string(path),
                 h.valid() ? "entity " + std::to_string(packed) + " was destroyed" : "null entity handle"};
}

Result<EntityHandle> unpackLive(JSContext* ctx, JSValueConst val, Instance& inst, std::string_view path) {
    auto target = unpackTarget(ctx, val, inst, path);
    if (auto* err = std::get_if<Error>(&target)) return *err;
    if (const auto* handle = std::get_if<EntityHandle>(&std::get<world::Target>(target))) return *handle;
    return Error{ErrorCode::StaleHandle, std::string(path),
                 "the entity was spawned in this step and exists from its end on; until then only commands such as add can name it"};
}

}  // namespace haniya::script
