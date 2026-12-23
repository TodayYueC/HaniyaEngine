// Parses JS AtmosphereDesc for StepContext::setAtmosphere.
#include "Internal.hpp"

namespace haniya::script {
namespace {

bool parseToneMap(std::string_view s, ToneMapKind& out) noexcept {
    if (s == "agx") { out = ToneMapKind::AgX; return true; }
    if (s == "acesFilmic") { out = ToneMapKind::ACESFilmic; return true; }
    if (s == "neutral") { out = ToneMapKind::Neutral; return true; }
    if (s == "none") { out = ToneMapKind::None; return true; }
    return false;
}

bool parseSkyMode(std::string_view s, SkyModeKind& out) noexcept {
    if (s == "gradient") { out = SkyModeKind::Gradient; return true; }
    if (s == "rayleighMie") { out = SkyModeKind::RayleighMie; return true; }
    if (s == "none") { out = SkyModeKind::None; return true; }
    return false;
}

Status jsOptVec3(JSContext* ctx, JSValueConst obj, const char* key, render::Vec3& dst, std::string_view path) {
    float a[3]{dst.x, dst.y, dst.z};
    if (auto e = jsOptFloatArray(ctx, obj, key, a, 3, path)) return e;
    dst = {a[0], a[1], a[2]};
    return {};
}

Status jsOptOptionalVec3(JSContext* ctx, JSValueConst obj, const char* key,
                         std::optional<render::Vec3>& dst, std::string_view path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(v) || JS_IsNull(v)) { JS_FreeValue(ctx, v); return {}; }
    float a[3]{};
    const bool ok = jsReadFloatArray(ctx, v, a, 3);
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected 3-element finite number array"};
    dst = render::Vec3{a[0], a[1], a[2]};
    return {};
}

Status parseSubObj(JSContext* ctx, JSValueConst obj, const char* key, std::string_view path,
                   const std::function<Status(JSValueConst)>& fn) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(v)) { JS_FreeValue(ctx, v); return {}; }
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v)) {
        JS_FreeValue(ctx, v);
        return Error{ErrorCode::InvalidValue, std::string(path), "expected object"};
    }
    auto err = fn(v);
    JS_FreeValue(ctx, v);
    return err;
}

Status parseAtmosphere(JSContext* ctx, JSValueConst obj, AtmosphereDesc& a) {
    if (!JS_IsObject(obj) || JS_IsNull(obj) || JS_IsArray(obj))
        return Error{ErrorCode::InvalidValue, "atmosphere", "expected atmosphere descriptor"};
    if (auto e = jsOptBool(ctx, obj, "hdr", a.hdr, "atmosphere.hdr")) return e;
    std::string tm;
    bool hasTm = false;
    if (auto e = jsOptString(ctx, obj, "toneMap", tm, "atmosphere.toneMap", &hasTm)) return e;
    if (hasTm && !parseToneMap(tm, a.toneMap))
        return Error{ErrorCode::InvalidValue, "atmosphere.toneMap", "expected 'agx', 'acesFilmic', 'neutral', or 'none'"};
    if (auto e = jsOptFloat(ctx, obj, "exposure", a.exposure, "atmosphere.exposure")) return e;

    if (auto e = parseSubObj(ctx, obj, "bloom", "atmosphere.bloom", [&](JSValueConst b) -> Status {
            if (auto r = jsOptBool(ctx, b, "enabled", a.bloom.enabled, "atmosphere.bloom.enabled")) return r;
            if (auto r = jsOptFloat(ctx, b, "threshold", a.bloom.threshold, "atmosphere.bloom.threshold")) return r;
            if (auto r = jsOptFloat(ctx, b, "softKnee", a.bloom.softKnee, "atmosphere.bloom.softKnee")) return r;
            if (auto r = jsOptFloat(ctx, b, "intensity", a.bloom.intensity, "atmosphere.bloom.intensity")) return r;
            return jsOptUint32(ctx, b, "iterations", a.bloom.iterations, "atmosphere.bloom.iterations");
        }))
        return e;

    if (auto e = parseSubObj(ctx, obj, "fog", "atmosphere.fog", [&](JSValueConst f) -> Status {
            if (auto r = jsOptBool(ctx, f, "enabled", a.fog.enabled, "atmosphere.fog.enabled")) return r;
            if (auto r = jsOptString(ctx, f, "shader", a.fog.shader, "atmosphere.fog.shader")) return r;
            if (auto r = jsOptFloat(ctx, f, "density", a.fog.density, "atmosphere.fog.density")) return r;
            if (auto r = jsOptFloat(ctx, f, "start", a.fog.start, "atmosphere.fog.start")) return r;
            if (auto r = jsOptFloat(ctx, f, "end", a.fog.end, "atmosphere.fog.end")) return r;
            if (auto r = jsOptFloat(ctx, f, "height", a.fog.height, "atmosphere.fog.height")) return r;
            if (auto r = jsOptFloat(ctx, f, "heightFalloff", a.fog.heightFalloff, "atmosphere.fog.heightFalloff")) return r;
            if (auto r = jsOptVec3(ctx, f, "color", a.fog.color, "atmosphere.fog.color")) return r;
            if (auto r = jsOptFloat(ctx, f, "sunScatter", a.fog.sunScatter, "atmosphere.fog.sunScatter")) return r;
            return jsOptVec3(ctx, f, "sunColor", a.fog.sunColor, "atmosphere.fog.sunColor");
        }))
        return e;

    if (auto e = parseSubObj(ctx, obj, "sky", "atmosphere.sky", [&](JSValueConst s) -> Status {
            std::string m;
            bool hasM = false;
            if (auto r = jsOptString(ctx, s, "mode", m, "atmosphere.sky.mode", &hasM)) return r;
            if (auto r = jsOptString(ctx, s, "shader", a.sky.shader, "atmosphere.sky.shader")) return r;
            if (hasM && !parseSkyMode(m, a.sky.mode))
                return Error{ErrorCode::InvalidValue, "atmosphere.sky.mode", "expected 'gradient', 'rayleighMie', or 'none'"};
            if (auto r = jsOptVec3(ctx, s, "zenith", a.sky.zenith, "atmosphere.sky.zenith")) return r;
            if (auto r = jsOptVec3(ctx, s, "horizon", a.sky.horizon, "atmosphere.sky.horizon")) return r;
            if (auto r = jsOptVec3(ctx, s, "ground", a.sky.ground, "atmosphere.sky.ground")) return r;
            if (auto r = jsOptOptionalVec3(ctx, s, "sunDirection", a.sky.sunDirection, "atmosphere.sky.sunDirection")) return r;
            if (auto r = jsOptOptionalVec3(ctx, s, "sunColor", a.sky.sunColor, "atmosphere.sky.sunColor")) return r;
            if (auto r = jsOptFloat(ctx, s, "sunIntensity", a.sky.sunIntensity, "atmosphere.sky.sunIntensity")) return r;
            return jsOptFloat(ctx, s, "exposure", a.sky.exposure, "atmosphere.sky.exposure");
        }))
        return e;

    if (auto e = parseSubObj(ctx, obj, "ibl", "atmosphere.ibl", [&](JSValueConst i) -> Status {
            if (auto r = jsOptBool(ctx, i, "enabled", a.ibl.enabled, "atmosphere.ibl.enabled")) return r;
            if (auto r = jsOptFloat(ctx, i, "intensity", a.ibl.intensity, "atmosphere.ibl.intensity")) return r;
            if (auto r = jsOptUint32(ctx, i, "envSize", a.ibl.envSize, "atmosphere.ibl.envSize")) return r;
            if (auto r = jsOptUint32(ctx, i, "irradianceSize", a.ibl.irradianceSize, "atmosphere.ibl.irradianceSize")) return r;
            if (auto r = jsOptUint32(ctx, i, "prefilterSize", a.ibl.prefilterSize, "atmosphere.ibl.prefilterSize")) return r;
            return jsOptUint32(ctx, i, "version", a.ibl.version, "atmosphere.ibl.version");
        }))
        return e;

    return parseSubObj(ctx, obj, "lut", "atmosphere.lut", [&](JSValueConst l) -> Status {
        JSValue tv = JS_GetPropertyStr(ctx, l, "texture");
        if (!JS_IsUndefined(tv) && !JS_IsNull(tv)) {
            auto h = unpackHandle<render::TextureTag>(ctx, tv, "atmosphere.lut.texture");
            JS_FreeValue(ctx, tv);
            if (auto* err = std::get_if<Error>(&h)) return *err;
            a.lut.texture = std::get<render::TextureHandle>(h);
        } else {
            JS_FreeValue(ctx, tv);
        }
        return jsOptFloat(ctx, l, "intensity", a.lut.intensity, "atmosphere.lut.intensity");
    });
}

}  // namespace

JSValue jsSetAtmosphere(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx)
        return throwError(ctx, Error{ErrorCode::Locked, "setAtmosphere", "outside step"});
    if (inst->activePhase == world::Phase::Publish)
        return throwError(ctx, Error{ErrorCode::Locked, "setAtmosphere", "cannot modify atmosphere in Publish phase"});
    if (!inst->host || !inst->host->services.setAtmosphere)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setAtmosphere", "atmosphere control not enabled"});
    if (argc < 1)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setAtmosphere", "expected atmosphere descriptor or null"});
    if (JS_IsNull(argv[0])) {
        if (auto e = inst->host->services.setAtmosphere(std::nullopt)) return throwError(ctx, *e);
        inst->host->atmosphere.reset();
        return JS_UNDEFINED;
    }
    AtmosphereDesc atm;
    if (auto e = parseAtmosphere(ctx, argv[0], atm)) return throwError(ctx, *e);
    if (auto e = inst->host->services.setAtmosphere(atm)) return throwError(ctx, *e);
    inst->host->atmosphere = std::move(atm);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
