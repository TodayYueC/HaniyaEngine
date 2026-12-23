#include "Internal.hpp"
#include <haniya/render/Names.hpp>

namespace haniya::script {
namespace {

bool mapTypedArray(int taType, NativeDType& out) {
    switch (taType) {
    case JS_TYPED_ARRAY_FLOAT32: out = NativeDType::F32; return true;
    case JS_TYPED_ARRAY_FLOAT64: out = NativeDType::F64; return true;
    case JS_TYPED_ARRAY_INT32: out = NativeDType::I32; return true;
    case JS_TYPED_ARRAY_UINT32: out = NativeDType::U32; return true;
    case JS_TYPED_ARRAY_UINT8: out = NativeDType::U8; return true;
    case JS_TYPED_ARRAY_BIG_UINT64: out = NativeDType::U64; return true;
    default: return false;
    }
}

JSValue newTypedArray(JSContext* ctx, const NativeBuffer& b) {
    static constexpr std::pair<JSTypedArrayEnum, std::size_t> types[]{
        {JS_TYPED_ARRAY_FLOAT32, 4}, {JS_TYPED_ARRAY_FLOAT64, 8}, {JS_TYPED_ARRAY_INT32, 4},
        {JS_TYPED_ARRAY_UINT32, 4}, {JS_TYPED_ARRAY_UINT8, 1}, {JS_TYPED_ARRAY_BIG_UINT64, 8}};
    const auto [type, size] = types[std::size_t(b.dtype)];
    JSValue bytes = JS_NewArrayBufferCopy(ctx, static_cast<const std::uint8_t*>(b.data), b.count * size);
    if (JS_IsException(bytes)) return bytes;
    JSValue out = JS_NewTypedArray(ctx, 1, &bytes, type);
    JS_FreeValue(ctx, bytes);
    return out;
}

JSValue gpuOperator(JSContext* ctx, const ShaderCompileRequest& s) {
    const auto text = [&](std::string_view v) { return JS_NewStringLen(ctx, v.data(), v.size()); };
    const auto names = [&](const auto& list) {
        JSValue out = JS_NewArray(ctx);
        std::uint32_t i = 0;
        for (const auto& name : list) JS_SetPropertyUint32(ctx, out, i++, text(name));
        return out;
    };
    const auto textures = [&](const std::vector<render::ShaderTexture>& list) {
        JSValue out = JS_NewObject(ctx);
        for (const auto& t : list) JS_SetPropertyStr(ctx, out, t.name.c_str(), text(render::nameOf(t.kind)));
        return out;
    };
    JSValue out = JS_NewObject(ctx), uniforms = JS_NewObject(ctx);
    for (const auto& u : s.uniforms) JS_SetPropertyStr(ctx, uniforms, u.name.c_str(), text(render::nameOf(u.type)));
    JS_SetPropertyStr(ctx, out, "name", text(s.name));
    JS_SetPropertyStr(ctx, out, "code", text(s.code));
    JS_SetPropertyStr(ctx, out, "mode", text(render::nameOf(s.mode)));
    JS_SetPropertyStr(ctx, out, "uniforms", uniforms);
    JS_SetPropertyStr(ctx, out, "hooks", names(shaderHookNames(s.hooks)));
    JS_SetPropertyStr(ctx, out, "textures", textures(s.textures));
    JS_SetPropertyStr(ctx, out, "buffers", names(s.buffers));
    JS_SetPropertyStr(ctx, out, "storageTextures", textures(s.storageTextures));
    if (!s.outputs.empty()) {
        JSValue outputs = JS_NewObject(ctx);
        for (const auto& o : s.outputs) JS_SetPropertyStr(ctx, outputs, o.name.c_str(), text(render::nameOf(o.type)));
        JS_SetPropertyStr(ctx, out, "outputs", outputs);
    }
    return out;
}

JSValue jsNativeCall(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValue* funcData) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::uint32_t idx = 0;
    if (!inst || !inst->host || JS_ToUint32(ctx, &idx, funcData[0]) != 0 ||
        idx >= inst->host->services.nativeFunctions.size())
        return throwError(ctx, Error{ErrorCode::MissingInput, "ext", "native extension function unavailable"});

    const auto& fn = inst->host->services.nativeFunctions[idx];
    std::vector<NativeValue> args;
    args.reserve(static_cast<std::size_t>(argc));
    std::vector<JSValue> heldBuffers;

    auto releaseHeld = [&] {
        for (JSValue ab : heldBuffers) JS_FreeValue(ctx, ab);
        heldBuffers.clear();
    };

    for (int i = 0; i < argc; ++i) {
        NativeValue nv;
        JSValueConst a = argv[i];
        if (JS_IsUndefined(a) || JS_IsNull(a)) {
            nv.kind = NativeValue::Kind::None;
        } else if (JS_IsBool(a)) {
            nv.kind = NativeValue::Kind::Bool;
            nv.b = JS_ToBool(ctx, a) != 0;
        } else if (JS_IsNumber(a)) {
            double d = 0;
            if (!jsReadNumber(ctx, a, d)) {
                releaseHeld();
                return throwError(ctx, Error{ErrorCode::InvalidValue, "ext." + fn.name, "number argument must be finite"});
            }
            nv.kind = NativeValue::Kind::F64;
            nv.f64 = d;
        } else if (JS_IsString(a)) {
            nv.kind = NativeValue::Kind::String;
            nv.str = jsReadString(ctx, a);
        } else if (JS_IsBigInt(a)) {
            auto u = unpackSeed64(ctx, a, "ext." + fn.name);
            if (auto* err = std::get_if<Error>(&u)) { releaseHeld(); return throwError(ctx, *err); }
            nv.kind = NativeValue::Kind::U64;
            nv.u64 = std::get<std::uint64_t>(u);
        } else {
            const int ta = JS_GetTypedArrayType(a);
            NativeDType dt{};
            if (ta < 0 || !mapTypedArray(ta, dt)) {
                releaseHeld();
                return throwError(ctx, Error{ErrorCode::InvalidValue, "ext." + fn.name,
                                             "unsupported argument type (expected scalar, bigint, string, or TypedArray)"});
            }
            std::size_t off = 0, byteLen = 0, bpe = 0;
            JSValue ab = JS_GetTypedArrayBuffer(ctx, a, &off, &byteLen, &bpe);
            if (JS_IsException(ab)) { releaseHeld(); return JS_EXCEPTION; }
            std::size_t total = 0;
            std::uint8_t* ptr = JS_GetArrayBuffer(ctx, &total, ab);
            if (!ptr || bpe == 0) {
                JS_FreeValue(ctx, ab);
                releaseHeld();
                return throwError(ctx, Error{ErrorCode::InvalidValue, "ext." + fn.name, "detached or invalid TypedArray"});
            }
            heldBuffers.push_back(ab);
            nv.kind = NativeValue::Kind::Buffer;
            nv.buf = {ptr + off, byteLen / bpe, dt, true};
        }
        args.push_back(std::move(nv));
    }

    auto res = fn.invoke(args);
    releaseHeld();
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    const auto& out = std::get<NativeValue>(res);
    switch (out.kind) {
    case NativeValue::Kind::None: return JS_UNDEFINED;
    case NativeValue::Kind::F64: return JS_NewFloat64(ctx, out.f64);
    case NativeValue::Kind::Bool: return JS_NewBool(ctx, out.b);
    case NativeValue::Kind::String: return JS_NewStringLen(ctx, out.str.data(), out.str.size());
    case NativeValue::Kind::U64: return JS_NewBigUint64(ctx, out.u64);
    case NativeValue::Kind::Buffer: return newTypedArray(ctx, out.buf);
    }
    return JS_UNDEFINED;
}

}  // namespace

void registerExtExports(JSContext* ctx, JSModuleDef* mod) {
    JS_AddModuleExport(ctx, mod, "ext");
    JS_AddModuleExport(ctx, mod, "gpu");
}

void attachExtModule(JSContext* ctx, JSModuleDef* mod, Instance& inst) {
    JSValue extObj = JS_NewObject(ctx);
    if (inst.host) {
        const auto& fns = inst.host->services.nativeFunctions;
        for (std::size_t i = 0; i < fns.size(); ++i) {
            JSValue idxVal = JS_NewUint32(ctx, static_cast<std::uint32_t>(i));
            JSValue fn = JS_NewCFunctionData(ctx, jsNativeCall, 0, 0, 1, &idxVal);
            JS_FreeValue(ctx, idxVal);
            JS_SetPropertyStr(ctx, extObj, fns[i].name.c_str(), fn);
        }
    }
    JS_SetModuleExport(ctx, mod, "ext", extObj);
    JSValue gpu = JS_NewObject(ctx);
    if (inst.host)
        for (const auto& s : inst.host->services.gpuOperators) JS_SetPropertyStr(ctx, gpu, s.name.c_str(), gpuOperator(ctx, s));
    JS_SetModuleExport(ctx, mod, "gpu", gpu);
}

}  // namespace haniya::script
