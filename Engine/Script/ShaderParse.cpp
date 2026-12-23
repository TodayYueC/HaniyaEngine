#include "Internal.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace haniya::script {
namespace {

constexpr std::pair<std::string_view, render::UniformType> uniformTypes[]{
    {"float", render::UniformType::Float}, {"vec2", render::UniformType::Vec2}, {"vec3", render::UniformType::Vec3},
    {"vec4", render::UniformType::Vec4}, {"int", render::UniformType::Int}, {"ivec2", render::UniformType::IVec2},
    {"ivec4", render::UniformType::IVec4}, {"uint", render::UniformType::Uint}, {"uvec2", render::UniformType::UVec2},
    {"uvec4", render::UniformType::UVec4}, {"bool", render::UniformType::Bool}, {"mat3", render::UniformType::Mat3},
    {"mat4", render::UniformType::Mat4}};
constexpr std::string_view shaderModes[]{"legacy", "hooks", "raw", "compute", "pass"};  // ShaderCompileRequest::mode
constexpr std::string_view shaderHooks[]{"vertex", "surface", "light", "sky", "fog", "ambient"};   // Bits of ShaderCompileRequest::hooks

bool readInt32(JSContext* ctx, JSValueConst v, std::int32_t& out) {
    double d = 0;
    if (!jsReadNumber(ctx, v, d) || std::floor(d) != d) return false;
    if (d < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
        d > static_cast<double>(std::numeric_limits<std::int32_t>::max())) return false;
    out = static_cast<std::int32_t>(d);
    return true;
}

bool readUint32(JSContext* ctx, JSValueConst v, std::uint32_t& out) {
    double d = 0;
    if (!jsReadNumber(ctx, v, d) || std::floor(d) != d) return false;
    if (d < 0.0 || d > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) return false;
    out = static_cast<std::uint32_t>(d);
    return true;
}

template<class T, class Fn>
bool readScalarArray(JSContext* ctx, JSValueConst v, T* dst, std::size_t n, Fn&& readOne) {
    if (!JS_IsObject(v)) return false;
    std::int64_t len = 0;
    if (JS_GetLength(ctx, v, &len) != 0 || len != static_cast<std::int64_t>(n)) return false;
    for (std::size_t i = 0; i < n; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(i));
        const bool ok = readOne(ctx, e, dst[i]);
        JS_FreeValue(ctx, e);
        if (!ok) return false;
    }
    return true;
}

Result<render::UniformValue> parseTypedUniform(JSContext* ctx, render::UniformType type, JSValueConst v,
                                               std::string_view path) {
    using U = render::UniformType;
    using UV = render::UniformValue;
    auto bad = [&](const char* msg) { return Error{ErrorCode::InvalidValue, std::string(path), msg}; };
    switch (type) {
    case U::Float: {
        double d = 0;
        if (!jsReadNumber(ctx, v, d)) return bad("expected finite number");
        return UV::fromFloat(static_cast<float>(d));
    }
    case U::Vec2: {
        float a[2]{};
        if (!jsReadFloatArray(ctx, v, a, 2)) return bad("expected 2-element float array");
        return UV::fromVec2(a[0], a[1]);
    }
    case U::Vec3: {
        float a[3]{};
        if (!jsReadFloatArray(ctx, v, a, 3)) return bad("expected 3-element float array");
        return UV::fromVec3(a[0], a[1], a[2]);
    }
    case U::Vec4: {
        float a[4]{};
        if (!jsReadFloatArray(ctx, v, a, 4)) return bad("expected 4-element float array");
        return UV::fromVec4(a[0], a[1], a[2], a[3]);
    }
    case U::Int: {
        std::int32_t x = 0;
        if (!readInt32(ctx, v, x)) return bad("expected int32");
        return UV::fromInt(x);
    }
    case U::IVec2: {
        std::int32_t a[2]{};
        if (!readScalarArray(ctx, v, a, 2, readInt32)) return bad("expected 2-element int32 array");
        return UV::fromIVec2(a[0], a[1]);
    }
    case U::IVec4: {
        std::int32_t a[4]{};
        if (!readScalarArray(ctx, v, a, 4, readInt32)) return bad("expected 4-element int32 array");
        return UV::fromIVec4(a[0], a[1], a[2], a[3]);
    }
    case U::Uint: {
        std::uint32_t x = 0;
        if (!readUint32(ctx, v, x)) return bad("expected uint32");
        return UV::fromUint(x);
    }
    case U::UVec2: {
        std::uint32_t a[2]{};
        if (!readScalarArray(ctx, v, a, 2, readUint32)) return bad("expected 2-element uint32 array");
        return UV::fromUVec2(a[0], a[1]);
    }
    case U::UVec4: {
        std::uint32_t a[4]{};
        if (!readScalarArray(ctx, v, a, 4, readUint32)) return bad("expected 4-element uint32 array");
        return UV::fromUVec4(a[0], a[1], a[2], a[3]);
    }
    case U::Bool: {
        if (!JS_IsBool(v)) return bad("expected boolean");
        return UV::fromBool(JS_ToBool(ctx, v) != 0);
    }
    case U::Mat3: {
        std::array<float, 9> a{};
        if (!jsReadFloatArray(ctx, v, a.data(), 9)) return bad("expected 9-element float array");
        return UV::fromMat3(a);
    }
    case U::Mat4: {
        std::array<float, 16> a{};
        if (!jsReadFloatArray(ctx, v, a.data(), 16)) return bad("expected 16-element float array");
        return UV::fromMat4(a);
    }
    }
    return bad("unknown uniform type");
}

}  // namespace

Status parseStringArray(JSContext* ctx, JSValueConst obj, const char* key, std::vector<std::string>& out,
                        std::string_view path) {
    JSValue arr = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(arr)) { JS_FreeValue(ctx, arr); return {}; }
    if (!JS_IsArray(arr)) {
        JS_FreeValue(ctx, arr);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected string array"};
    }
    std::int64_t len = 0;
    (void)JS_GetLength(ctx, arr, &len);
    out.reserve(static_cast<std::size_t>(std::max<std::int64_t>(len, 0)));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i));
        if (!JS_IsString(e)) {
            JS_FreeValue(ctx, e);
            JS_FreeValue(ctx, arr);
            return Error{ErrorCode::InvalidValue, std::string(path), "expected string element"};
        }
        out.push_back(jsReadString(ctx, e));
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, arr);
    return {};
}

Status forEachJsOwnProp(JSContext* ctx, JSValueConst obj, std::string_view path,
                        const std::function<Status(const std::string&, JSValueConst)>& fn) {
    if (!JS_IsObject(obj) || JS_IsNull(obj) || JS_IsArray(obj))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected plain object"};
    JSPropertyEnum* props = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &count, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0)
        return Error{ErrorCode::InvalidValue, std::string(path), "cannot enumerate properties"};
    Status err;
    for (std::uint32_t i = 0; i < count && !err; ++i) {
        const char* ks = JS_AtomToCString(ctx, props[i].atom);
        std::string key = ks ? ks : "";
        if (ks) JS_FreeCString(ctx, ks);
        JSValue val = JS_GetProperty(ctx, obj, props[i].atom);
        err = fn(key, val);
        JS_FreeValue(ctx, val);
    }
    for (std::uint32_t i = 0; i < count; ++i) JS_FreeAtom(ctx, props[i].atom);
    js_free(ctx, props);
    return err;
}

Result<render::UniformValue> parseUniformInput(JSContext* ctx, JSValueConst v, std::string_view path) {
    if (JS_IsBool(v)) return render::UniformValue::fromBool(JS_ToBool(ctx, v) != 0);
    if (JS_IsNumber(v)) return parseTypedUniform(ctx, render::UniformType::Float, v, path);
    if (JS_IsArray(v) || JS_GetTypedArrayType(v) >= 0) {
        std::int64_t len = 0;
        if (JS_GetLength(ctx, v, &len) != 0)
            return Error{ErrorCode::InvalidValue, std::string(path), "invalid array uniform"};
        if (len == 2) return parseTypedUniform(ctx, render::UniformType::Vec2, v, path);
        if (len == 3) return parseTypedUniform(ctx, render::UniformType::Vec3, v, path);
        if (len == 4) return parseTypedUniform(ctx, render::UniformType::Vec4, v, path);
        return Error{ErrorCode::InvalidValue, std::string(path), "shorthand array uniform must have 2, 3, or 4 elements"};
    }
    if (JS_IsObject(v)) {
        std::string typeStr;
        bool hasType = false;
        if (auto e = jsOptString(ctx, v, "type", typeStr, path, &hasType)) return *e;
        render::UniformType ut{};
        if (!hasType || !parseUniformType(typeStr, ut))
            return Error{ErrorCode::InvalidValue, std::string(path), "unknown uniform type '" + typeStr + "'"};
        JSValue val = JS_GetPropertyStr(ctx, v, "value");
        auto parsed = parseTypedUniform(ctx, ut, val, path);
        JS_FreeValue(ctx, val);
        return parsed;
    }
    return Error{ErrorCode::InvalidValue, std::string(path), "expected uniform value"};
}

bool parseUniformType(std::string_view name, render::UniformType& out) noexcept {
    for (const auto& [known, type] : uniformTypes)
        if (known == name) { out = type; return true; }
    return false;
}
std::string_view uniformTypeName(render::UniformType type) noexcept {
    for (const auto& [name, known] : uniformTypes)
        if (known == type) return name;
    return {};
}
bool parseShaderMode(std::string_view name, std::uint8_t& out) noexcept {
    for (std::size_t i = 0; i < std::size(shaderModes); ++i)
        if (shaderModes[i] == name) { out = std::uint8_t(i); return true; }
    return false;
}
std::string_view shaderModeName(std::uint8_t mode) noexcept { return shaderModes[mode]; }
bool parseShaderHook(std::string_view name, std::uint32_t& bits) noexcept {
    for (std::size_t i = 0; i < std::size(shaderHooks); ++i)
        if (shaderHooks[i] == name) { bits |= 1u << i; return true; }
    return false;
}
std::vector<std::string_view> shaderHookNames(std::uint32_t bits) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < std::size(shaderHooks); ++i)
        if (bits & 1u << i) out.push_back(shaderHooks[i]);
    return out;
}

JSValue jsCompileShader(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "compileShader", "outside step"});
    if (inst->activePhase == world::Phase::Publish)
        return throwError(ctx, Error{ErrorCode::Locked, "compileShader", "cannot compile shaders in Publish phase"});
    if (!inst->host || !inst->host->services.compileShader)
        return throwError(ctx, Error{ErrorCode::Unsupported, "compileShader", "shader compiler not enabled"});
    if (argc < 1 || !JS_IsObject(argv[0]) || JS_IsNull(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "compileShader", "expected shader descriptor"});
    ShaderCompileRequest req;
    bool hasName = false, hasCode = false;
    if (auto e = jsOptString(ctx, argv[0], "name", req.name, "shader.name", &hasName)) return throwError(ctx, *e);
    if (!hasName || req.name.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "shader.name", "expected non-empty string"});
    if (auto e = jsOptString(ctx, argv[0], "code", req.code, "shader.code", &hasCode)) return throwError(ctx, *e);
    if (!hasCode)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "shader.code", "expected string"});
    if (auto e = parseStringArray(ctx, argv[0], "params", req.params, "shader.params")) return throwError(ctx, *e);
    std::string modeStr;
    bool hasMode = false;
    if (auto e = jsOptString(ctx, argv[0], "mode", modeStr, "shader.mode", &hasMode)) return throwError(ctx, *e);
    if (hasMode && !parseShaderMode(modeStr, req.mode))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "shader.mode", "expected 'legacy', 'hooks', 'raw', 'compute', or 'pass'"});
    std::vector<std::string> hookNames;
    if (auto e = parseStringArray(ctx, argv[0], "hooks", hookNames, "shader.hooks")) return throwError(ctx, *e);
    for (const auto& h : hookNames) {
        if (!parseShaderHook(h, req.hooks))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "shader.hooks", "unknown hook '" + h + "'"});
    }
    if (!hasMode && req.hooks != 0) req.mode = 1;
    {
        JSValue uo = JS_GetPropertyStr(ctx, argv[0], "uniforms");
        if (!JS_IsUndefined(uo)) {
            auto e = forEachJsOwnProp(ctx, uo, "shader.uniforms", [&](const std::string& k, JSValueConst v) -> Status {
                if (!JS_IsString(v))
                    return Error{ErrorCode::InvalidValue, "shader.uniforms." + k, "expected uniform type name"};
                render::UniformType ut{};
                const std::string ts = jsReadString(ctx, v);
                if (!parseUniformType(ts, ut))
                    return Error{ErrorCode::InvalidValue, "shader.uniforms." + k, "unknown uniform type '" + ts + "'"};
                req.uniforms.push_back({k, ut});
                return {};
            });
            JS_FreeValue(ctx, uo);
            if (e) return throwError(ctx, *e);
        } else JS_FreeValue(ctx, uo);
    }
    if (auto e = parseStringArray(ctx, argv[0], "textures", req.textures, "shader.textures")) return throwError(ctx, *e);
    if (auto e = parseStringArray(ctx, argv[0], "buffers", req.buffers, "shader.buffers")) return throwError(ctx, *e);
    if (auto e = parseStringArray(ctx, argv[0], "attributes", req.attributes, "shader.attributes")) return throwError(ctx, *e);
    if (auto e = parseStringArray(ctx, argv[0], "storageTextures", req.storageTextures, "shader.storageTextures")) return throwError(ctx, *e);
    if (auto e = inst->host->services.compileShader(req)) return throwError(ctx, *e);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
