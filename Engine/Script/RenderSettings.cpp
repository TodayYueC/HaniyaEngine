// ctx.setRenderSettings and ctx.skipInterpolation.
#include "Internal.hpp"
#include <ostream>

namespace haniya::script {
namespace {

// The object under `key`, or nothing when it is left out.
Status part(JSContext* ctx, JSValueConst obj, const char* key, const std::string& path, const std::function<Status(JSValueConst)>& read) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    Status e;
    if (JS_IsObject(v) && !JS_IsArray(v)) e = read(v);
    else if (!JS_IsUndefined(v)) e = Error{ErrorCode::InvalidValue, path, "expected an object"};
    JS_FreeValue(ctx, v);
    return e;
}

// A misspelt setting would otherwise silently do nothing.
Status onlyKnown(JSContext* ctx, JSValueConst obj, const std::string& path, std::initializer_list<std::string_view> names) {
    JSPropertyEnum* keys = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &keys, &count, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0)
        return Error{ErrorCode::InvalidValue, path, "cannot read its properties"};
    Status e;
    for (std::uint32_t i = 0; i < count && !e; ++i) {
        const char* text = JS_AtomToCString(ctx, keys[i].atom);
        const std::string key = text ? text : "";
        JS_FreeCString(ctx, text);
        if (std::find(names.begin(), names.end(), key) != names.end()) continue;
        std::string known;
        for (const auto n : names) (known += known.empty() ? "" : ", ") += n;
        e = Error{ErrorCode::InvalidValue, path + "." + key, "unknown setting; use " + known};
    }
    JS_FreePropertyEnum(ctx, keys, count);
    return e;
}

Status parse(JSContext* ctx, JSValueConst o, RenderSettings& s) {
    const std::string root = "setRenderSettings";
    if (auto e = onlyKnown(ctx, o, root, {"antialias", "renderScale", "levelOfDetail", "shadows", "ambient", "interpolate"})) return e;
    if (auto e = part(ctx, o, "antialias", root + ".antialias", [&](JSValueConst a) -> Status {
            const auto path = root + ".antialias";
            if (auto r = onlyKnown(ctx, a, path, {"msaa", "taa", "fxaa"})) return r;
            if (auto r = jsOptUint32(ctx, a, "msaa", s.msaa, path + ".msaa")) return r;
            if (auto r = jsOptBool(ctx, a, "taa", s.taa, path + ".taa")) return r;
            return jsOptBool(ctx, a, "fxaa", s.fxaa, path + ".fxaa");
        }))
        return e;
    if (auto e = jsOptFloat(ctx, o, "renderScale", s.renderScale, root + ".renderScale")) return e;
    if (!(s.renderScale > 0)) return Error{ErrorCode::OutOfRange, root + ".renderScale", "must be above 0; 1 draws at the window's own size"};
    if (auto e = jsOptFloat(ctx, o, "levelOfDetail", s.levelOfDetail, root + ".levelOfDetail")) return e;
    if (!(s.levelOfDetail >= 0)) return Error{ErrorCode::OutOfRange, root + ".levelOfDetail", "must be 0 or more pixels; 0 always draws the full models"};
    float ambient[3]{s.ambient.x, s.ambient.y, s.ambient.z};
    if (auto e = jsOptFloatArray(ctx, o, "ambient", ambient, 3, root + ".ambient")) return e;
    s.ambient = {ambient[0], ambient[1], ambient[2]};
    if (ambient[0] < 0 || ambient[1] < 0 || ambient[2] < 0) return Error{ErrorCode::OutOfRange, root + ".ambient", "must not be negative"};
    if (auto e = jsOptBool(ctx, o, "interpolate", s.interpolate, root + ".interpolate")) return e;
    return part(ctx, o, "shadows", root + ".shadows", [&](JSValueConst v) -> Status {
        const auto path = root + ".shadows";
        auto& d = s.shadows;
        if (auto r = onlyKnown(ctx, v, path, {"enabled", "distance", "cascades", "resolution", "bias", "normalBias", "lampResolution", "lampAtlas", "samples"})) return r;
        if (auto r = jsOptBool(ctx, v, "enabled", d.enabled, path + ".enabled")) return r;
        if (auto r = jsOptFloat(ctx, v, "distance", d.distance, path + ".distance")) return r;
        if (auto r = jsOptUint32(ctx, v, "cascades", d.cascades, path + ".cascades")) return r;
        if (auto r = jsOptUint32(ctx, v, "resolution", d.resolution, path + ".resolution")) return r;
        if (auto r = jsOptFloat(ctx, v, "bias", d.bias, path + ".bias")) return r;
        if (auto r = jsOptFloat(ctx, v, "normalBias", d.normalBias, path + ".normalBias")) return r;
        if (auto r = jsOptUint32(ctx, v, "lampResolution", d.lampResolution, path + ".lampResolution")) return r;
        if (auto r = jsOptUint32(ctx, v, "lampAtlas", d.lampAtlas, path + ".lampAtlas")) return r;
        if (auto r = jsOptUint32(ctx, v, "samples", d.samples, path + ".samples")) return r;
        if (d.lampResolution < 32 || d.lampAtlas < 32) return Error{ErrorCode::OutOfRange, path, "lampResolution and lampAtlas must be at least 32 pixels"};
        if (!d.samples || d.samples > 65535) return Error{ErrorCode::OutOfRange, path + ".samples", "must be 1 to 65535"};
        if (!(d.distance > 0)) return Error{ErrorCode::OutOfRange, path + ".distance", "must be above 0"};
        if (!d.cascades || !d.resolution)
            return Error{ErrorCode::OutOfRange, path, "cascades and resolution must be at least 1; turn shadows off with enabled: false"};
        return {};
    });
}

JSValue jsSetRenderSettings(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "setRenderSettings", "outside step"});
    if (inst->activePhase == world::Phase::Publish)
        return throwError(ctx, Error{ErrorCode::Locked, "setRenderSettings", "cannot change render settings in Publish phase"});
    if (!inst->host->services.setRenderSettings)
        return throwError(ctx, Error{ErrorCode::Unsupported, "setRenderSettings", "render settings are not enabled"});
    if (argc < 1 || !(JS_IsNull(argv[0]) || (JS_IsObject(argv[0]) && !JS_IsArray(argv[0]))))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setRenderSettings", "expected an object of settings, or null for the defaults"});
    RenderSettings settings;
    if (!JS_IsNull(argv[0]))
        if (auto e = parse(ctx, argv[0], settings)) return throwError(ctx, *e);
    if (auto e = inst->host->services.setRenderSettings(settings)) return throwError(ctx, *e);
    return JS_UNDEFINED;
}

JSValue jsSkipInterpolation(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "skipInterpolation", "outside step"});
    if (!inst->host->services.skipInterpolation)
        return throwError(ctx, Error{ErrorCode::Unsupported, "skipInterpolation", "interpolation is not enabled"});
    auto target = unpackTarget(ctx, argc ? argv[0] : JS_UNDEFINED, *inst, "skipInterpolation");
    if (auto* err = std::get_if<Error>(&target)) return throwError(ctx, *err);
    // What is spawned in this step has no earlier place to come from.
    if (const auto* entity = std::get_if<EntityHandle>(&std::get<world::Target>(target))) inst->host->services.skipInterpolation(*entity);
    return JS_UNDEFINED;
}

}  // namespace

void attachRenderSettings(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "setRenderSettings", JS_NewCFunction(ctx, jsSetRenderSettings, "setRenderSettings", 1));
    JS_SetPropertyStr(ctx, obj, "skipInterpolation", JS_NewCFunction(ctx, jsSkipInterpolation, "skipInterpolation", 1));
}

void emitRenderSettingsDts(std::ostream& out) {
    out << R"(  /** Smooths the edges of the 3D image; the canvas keeps the window's own pixels. The three work alone or together. */
  export interface AntialiasDesc {
    /** Samples per pixel for the outlines of geometry and masked materials: 1 is off, others are listed in ctx.input.msaa. */
    msaa?: number;
    /** Averages slightly shifted frames, which also calms thin lines, highlights and passes before "afterPost". Moving things
        are followed, vertex hooks and instancing included; call skipInterpolation when something jumps. */
    taa?: boolean;
    /** One cheap pass over the finished image that blends along visible edges. */
    fxaa?: boolean;
  }
  /** Shadows of the lights with castShadows. Give a light a radius to make its shadows soft. */
  export interface ShadowDesc {
    enabled?: boolean;
    /** Directional lights: how far from the first camera shadows reach. Default 60. */
    distance?: number;
    /** The distance is split into this many maps of resolution x resolution pixels, side by side in one texture with a row for
        each directional light, so cascades * resolution is limited by the GPU's texture size. Defaults 3 and 1024. */
    cascades?: number; resolution?: number;
    /** Raise these against stripes on lit surfaces, lower them when shadows come loose. bias is a depth from 0 to 1 over a
        cascade (default 0.0001), normalBias a number of shadow pixels along the surface normal (default 1.5). */
    bias?: number; normalBias?: number;
    /** Point and spot lights: their maps share a square texture of lampAtlas pixels (default 4096, which takes 64 MB). Each map is as
        large as its light is in the picture, up to lampResolution pixels (default 1024) for a spot light and for each of the six
        sides of a point light; where they do not all fit they get smaller. A map is drawn again only when something in it changes. */
    lampResolution?: number; lampAtlas?: number;
    /** Soft shadows look up this many places twice: more are smoother and slower. antialias.taa smooths them as well. Default 16. */
    samples?: number;
  }
  /** Every call replaces all settings; what is left out has its default. */
  export interface RenderSettings {
    antialias?: AntialiasDesc;
    /** Size of the 3D image relative to the window, for speed below 1 and for quality above. Default 1. */
    renderScale?: number;
    /** How many pixels the shape of a model may be off before a coarser level of detail is drawn: larger is faster, 0 always draws
        the full models. Static models have levels by themselves; gen.levels decides about them. Default 1. */
    levelOfDetail?: number;
    shadows?: ShadowDesc;
    /** Light from everywhere, linear RGB, where no image based light is used. Default [0.25, 0.25, 0.28]. */
    ambient?: [number, number, number];
    /** Draws moving things, lights and cameras between the last two steps, so they move evenly whatever the frame rate. It delays
        the picture by up to one step and never changes the simulation. Default true. */
    interpolate?: boolean;
  }
)";
}

}  // namespace haniya::script
