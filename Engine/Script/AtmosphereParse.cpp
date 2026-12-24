// Parses JS AtmosphereDesc for StepContext::setAtmosphere.
#include "Fields.hpp"

namespace haniya::script {
namespace {

Status jsOptVec3(JSContext* ctx, JSValueConst obj, JsName key, render::Vec3& dst, std::string_view path) {
    float a[3]{dst.x, dst.y, dst.z};
    if (auto e = jsOptFloatArray(ctx, obj, key, a, 3, path)) return e;
    dst = {a[0], a[1], a[2]};
    return {};
}

Status jsOptOptionalVec3(JSContext* ctx, JSValueConst obj, JsName key,
                         std::optional<render::Vec3>& dst, std::string_view path) {
    JSValue v = jsGetProp(ctx, obj, key);
    if (JS_IsUndefined(v) || JS_IsNull(v)) { JS_FreeValue(ctx, v); return {}; }
    float a[3]{};
    const bool ok = jsReadFloatArray(ctx, v, a, 3);
    JS_FreeValue(ctx, v);
    if (!ok) return Error{ErrorCode::InvalidValue, std::string(path), "expected 3-element finite number array"};
    dst = render::Vec3{a[0], a[1], a[2]};
    return {};
}

// What defineSky returned, or its name.
Status readBakedSky(JSContext* ctx, JSValueConst sky, AtmosphereDesc& a) {
    JSValue v = JS_GetPropertyStr(ctx, sky, "baked");
    if (JS_IsUndefined(v) || JS_IsNull(v)) return JS_FreeValue(ctx, v), Status{};
    const auto key = JS_IsString(v) ? jsReadString(ctx, v) : JS_IsObject(v) ? jsReadStringProp(ctx, v, "__sky") : std::string{};
    JS_FreeValue(ctx, v);
    const auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto& assets = inst.uploadedAssets;
    if (auto err = notWaiting(inst, key + "/sky")) return Error{err->code, "atmosphere.sky.baked", "the sky " + key + " is not loaded; it is declared with onDemand, so give what defineSky returned to ctx.assets.load first"};
    for (const auto& [part, to] : {std::pair{"/sky", &a.sky.texture}, {"/irradiance", &a.ibl.irradiance}, {"/reflections", &a.ibl.reflections}}) {
        const auto found = assets.find(key + part);
        if (key.empty() || found == assets.end() || found->second.textures.empty())
            return Error{ErrorCode::MissingInput, "atmosphere.sky.baked", key.empty() ? "expected what defineSky returned" : "no sky named " + key + " is defined"};
        *to = found->second.textures.front();
    }
    return {};
}

Status parseAtmosphere(JSContext* ctx, JSValueConst obj, AtmosphereDesc& a) {
    if (!JS_IsObject(obj) || JS_IsNull(obj) || JS_IsArray(obj))
        return Error{ErrorCode::InvalidValue, "atmosphere", "expected atmosphere descriptor"};
    if (auto e = jsOptBool(ctx, obj, "hdr", a.hdr, "atmosphere.hdr")) return e;
    if (auto e = jsOptName(ctx, obj, "toneMap", a.toneMap, "atmosphere.toneMap")) return e;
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
            if (auto r = jsOptVec3(ctx, f, "sunColor", a.fog.sunColor, "atmosphere.fog.sunColor")) return r;
            return parsePassBindings(ctx, f, a.fog.inputs, "atmosphere.fog");
        }))
        return e;

    if (auto e = parseSubObj(ctx, obj, "sky", "atmosphere.sky", [&](JSValueConst s) -> Status {
            if (auto r = readBakedSky(ctx, s, a)) return r;
            if (auto r = jsOptHandle<render::TextureTag>(ctx, s, "texture", a.sky.texture, "atmosphere.sky.texture")) return r;
            if (auto r = jsOptName(ctx, s, "mode", a.sky.mode, "atmosphere.sky.mode")) return r;
            if (auto r = jsOptString(ctx, s, "shader", a.sky.shader, "atmosphere.sky.shader")) return r;
            if (auto r = jsOptVec3(ctx, s, "zenith", a.sky.zenith, "atmosphere.sky.zenith")) return r;
            if (auto r = jsOptVec3(ctx, s, "horizon", a.sky.horizon, "atmosphere.sky.horizon")) return r;
            if (auto r = jsOptVec3(ctx, s, "ground", a.sky.ground, "atmosphere.sky.ground")) return r;
            if (auto r = jsOptOptionalVec3(ctx, s, "sunDirection", a.sky.sunDirection, "atmosphere.sky.sunDirection")) return r;
            if (auto r = jsOptOptionalVec3(ctx, s, "sunColor", a.sky.sunColor, "atmosphere.sky.sunColor")) return r;
            if (auto r = jsOptFloat(ctx, s, "sunIntensity", a.sky.sunIntensity, "atmosphere.sky.sunIntensity")) return r;
            if (auto r = jsOptFloat(ctx, s, "exposure", a.sky.exposure, "atmosphere.sky.exposure")) return r;
            return parsePassBindings(ctx, s, a.sky.inputs, "atmosphere.sky");
        }))
        return e;

    if (auto e = parseSubObj(ctx, obj, "ibl", "atmosphere.ibl", [&](JSValueConst i) -> Status {
            if (auto r = jsOptBool(ctx, i, "enabled", a.ibl.enabled, "atmosphere.ibl.enabled")) return r;
            if (auto r = jsOptFloat(ctx, i, "intensity", a.ibl.intensity, "atmosphere.ibl.intensity")) return r;
            if (auto r = jsOptHandle<render::TextureTag>(ctx, i, "irradiance", a.ibl.irradiance, "atmosphere.ibl.irradiance")) return r;
            if (auto r = jsOptHandle<render::TextureTag>(ctx, i, "reflections", a.ibl.reflections, "atmosphere.ibl.reflections")) return r;
            if (auto r = jsOptUint32(ctx, i, "envSize", a.ibl.envSize, "atmosphere.ibl.envSize")) return r;
            if (auto r = jsOptUint32(ctx, i, "irradianceSize", a.ibl.irradianceSize, "atmosphere.ibl.irradianceSize")) return r;
            if (auto r = jsOptUint32(ctx, i, "prefilterSize", a.ibl.prefilterSize, "atmosphere.ibl.prefilterSize")) return r;
            return jsOptUint32(ctx, i, "version", a.ibl.version, "atmosphere.ibl.version");
        }))
        return e;

    return parseSubObj(ctx, obj, "lut", "atmosphere.lut", [&](JSValueConst l) -> Status {
        if (auto r = jsOptHandle<render::TextureTag>(ctx, l, "texture", a.lut.texture, "atmosphere.lut.texture")) return r;
        if (auto r = jsOptBool(ctx, l, "encoded", a.lut.encoded, "atmosphere.lut.encoded")) return r;
        render::TextureHandle baked;
        if (auto r = jsOptHandle<render::TextureTag>(ctx, l, "baked", baked, "atmosphere.lut.baked")) return r;
        if (baked) a.lut.texture = baked, a.lut.encoded = true;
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
