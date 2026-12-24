#include "Fields.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace haniya::script {
namespace {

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
        std::optional<render::UniformType> type;
        if (auto e = jsOptName(ctx, v, "type", type, std::string(path))) return *e;
        if (!type) return Error{ErrorCode::InvalidValue, std::string(path), "give the type, " + render::expected<render::UniformType>()};
        JSValue val = JS_GetPropertyStr(ctx, v, "value");
        auto parsed = parseTypedUniform(ctx, *type, val, path);
        JS_FreeValue(ctx, val);
        return parsed;
    }
    return Error{ErrorCode::InvalidValue, std::string(path), "expected uniform value"};
}

// ["ramp"], or { sky: "cube" } where a texture is not an ordinary one.
static Status parseShaderTextures(JSContext* ctx, JSValueConst obj, const char* key, std::vector<render::ShaderTexture>& out, const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    Status error;
    if (JS_IsArray(v)) {
        std::vector<std::string> names;
        error = parseStringArray(ctx, obj, key, names, path);
        for (auto& name : names) out.emplace_back(std::move(name));
    } else if (!JS_IsUndefined(v)) {
        error = forEachJsOwnProp(ctx, v, path, [&](const std::string& name, JSValueConst kind) -> Status {
            const auto known = JS_IsString(kind) ? render::named<render::TextureKind>(jsReadString(ctx, kind)) : std::nullopt;
            if (!known) return Error{ErrorCode::InvalidValue, path + "." + name, render::expected<render::TextureKind>()};
            out.emplace_back(name, *known);
            return {};
        });
    }
    JS_FreeValue(ctx, v);
    return error;
}

std::vector<std::string_view> shaderHookNames(render::ShaderHook hooks) {
    std::vector<std::string_view> out;
    for (const auto& [name, hook] : render::names<render::ShaderHook>())
        if (render::hasHook(hooks, hook)) out.push_back(name);
    return out;
}

static Result<ShaderCompileRequest> readShader(JSContext* ctx, JSValueConst desc) {
    ShaderCompileRequest req;
    bool hasName = false, hasCode = false;
    if (auto e = jsOptString(ctx, desc, "name", req.name, "shader.name", &hasName)) return *e;
    if (!hasName || req.name.empty())
        return Error{ErrorCode::InvalidValue, "shader.name", "expected non-empty string"};
    if (auto e = jsOptString(ctx, desc, "code", req.code, "shader.code", &hasCode)) return *e;
    if (!hasCode)
        return Error{ErrorCode::InvalidValue, "shader.code", "expected string"};
    if (auto e = parseStringArray(ctx, desc, "params", req.params, "shader.params")) return *e;
    std::optional<render::ShaderMode> mode;
    if (auto e = jsOptName(ctx, desc, "mode", mode, "shader.mode")) return *e;
    if (auto e = jsOptFlags(ctx, desc, "hooks", req.hooks, "shader.hooks")) return *e;
    req.mode = mode.value_or(req.hooks == render::ShaderHook::None ? render::ShaderMode::Legacy : render::ShaderMode::Hooks);
    {
        JSValue uo = JS_GetPropertyStr(ctx, desc, "uniforms");
        if (!JS_IsUndefined(uo)) {
            auto e = forEachJsOwnProp(ctx, uo, "shader.uniforms", [&](const std::string& k, JSValueConst v) -> Status {
                if (!JS_IsString(v))
                    return Error{ErrorCode::InvalidValue, "shader.uniforms." + k, "expected uniform type name"};
                const std::string ts = jsReadString(ctx, v);
                const auto type = render::named<render::UniformType>(ts);
                if (!type) return Error{ErrorCode::InvalidValue, "shader.uniforms." + k, "unknown uniform type '" + ts + "', " + render::expected<render::UniformType>()};
                req.uniforms.push_back({k, *type});
                return {};
            });
            JS_FreeValue(ctx, uo);
            if (e) return *e;
        } else JS_FreeValue(ctx, uo);
    }
    if (auto e = parseShaderTextures(ctx, desc, "textures", req.textures, "shader.textures")) return *e;
    if (auto e = parseStringArray(ctx, desc, "buffers", req.buffers, "shader.buffers")) return *e;
    if (auto e = parseStringArray(ctx, desc, "attributes", req.attributes, "shader.attributes")) return *e;
    if (auto e = parseSubObj(ctx, desc, "outputs", "shader.outputs", [&](JSValueConst all) {
            return forEachJsOwnProp(ctx, all, "shader.outputs", [&](const std::string& name, JSValueConst v) -> Status {
                const auto type = render::named<render::UniformType>(jsReadString(ctx, v));
                if (!type) return Error{ErrorCode::InvalidValue, "shader.outputs." + name, "expected a type such as 'vec4' or 'uint'"};
                req.outputs.push_back({name, *type});
                return {};
            });
        }))
        return *e;
    if (auto e = parseShaderTextures(ctx, desc, "storageTextures", req.storageTextures, "shader.storageTextures")) return *e;
    if (auto e = jsOptBool(ctx, desc, "levels", req.levels, "shader.levels")) return *e;
    return req;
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
    const auto req = readShader(ctx, argv[0]);
    if (auto* e = std::get_if<Error>(&req)) return throwError(ctx, *e);
    if (auto e = inst->host->services.compileShader(std::get<0>(req))) return throwError(ctx, *e);
    return JS_UNDEFINED;
}

static JSValue jsDefineShader(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineShader", "shaders must be defined at module load; ctx.compileShader makes them later"});
    if (argc < 1 || !JS_IsObject(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineShader", "expected shader descriptor"});
    auto req = readShader(ctx, argv[0]);
    if (auto* e = std::get_if<Error>(&req)) return throwError(ctx, *e);
    auto& shader = std::get<0>(req);
    if (std::ranges::any_of(inst->shaders, [&](const DefinedShader& s) { return s.source.name == shader.name; }))
        return throwError(ctx, Error{ErrorCode::Conflict, "shader." + shader.name, "defined twice"});
    inst->shaders.push_back({std::move(shader), callerSource(ctx)});
    const auto& made = inst->shaders.back().source;
    if (inst->build) inst->build->declared(ctx, BuildRun::Kind::Shader, made.name);
    return JS_NewStringLen(ctx, made.name.data(), made.name.size());
}

void registerShaderExports(JSContext* ctx, JSModuleDef* mod) { JS_AddModuleExport(ctx, mod, "defineShader"); }
void attachShaderModule(JSContext* ctx, JSModuleDef* mod) {
    JS_SetModuleExport(ctx, mod, "defineShader", JS_NewCFunction(ctx, jsDefineShader, "defineShader", 1));
}

Status compileShaders(const Services& services, const Instance& inst, const Instance* before) {
    for (const auto& [source, location] : inst.shaders) {
        if (before && std::ranges::any_of(before->shaders, [&](const DefinedShader& s) { return s.source == source; })) continue;
        if (!services.compileShader) return Error{ErrorCode::Unsupported, "defineShader", "shader compiler not enabled"};
        if (auto e = services.compileShader(source)) {
            e->message += " (defined at " + location + ")";
            return e;
        }
    }
    return {};
}

}  // namespace haniya::script
