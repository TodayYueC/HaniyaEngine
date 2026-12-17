#include "Internal.hpp"
#include <haniya/render/Components.hpp>
#include <cmath>

namespace haniya::script {

Result<world::Transform> parseTransformJs(JSContext* ctx, JSValueConst v) {
    if (!JS_IsObject(v)) return Error{ErrorCode::InvalidValue, "core.Transform", "expected transform object"};
    world::Transform t{};
    auto vec3 = [&](const char* k, base::Vec3& dst) -> bool {
        JSValue p = JS_GetPropertyStr(ctx, v, k);
        if (JS_IsUndefined(p)) { JS_FreeValue(ctx, p); return true; }
        float a[3];
        const bool ok = jsReadFloatArray(ctx, p, a, 3);
        JS_FreeValue(ctx, p);
        if (ok) dst = {a[0], a[1], a[2]};
        return ok;
    };
    if (!vec3("position", t.position)) return Error{ErrorCode::InvalidValue, "core.Transform.position", "expected [x, y, z]"};
    if (!vec3("scale", t.scale)) return Error{ErrorCode::InvalidValue, "core.Transform.scale", "expected [x, y, z]"};
    JSValue r = JS_GetPropertyStr(ctx, v, "rotation");
    if (!JS_IsUndefined(r)) {
        float a[4];
        const bool ok = jsReadFloatArray(ctx, r, a, 4);
        JS_FreeValue(ctx, r);
        if (!ok) return Error{ErrorCode::InvalidValue, "core.Transform.rotation", "expected [x, y, z, w]"};
        t.rotation = {a[0], a[1], a[2], a[3]};
    } else JS_FreeValue(ctx, r);
    if (!t.valid()) return Error{ErrorCode::InvalidValue, "core.Transform", "non-finite transform or non-unit quaternion"};
    return t;
}

std::optional<Status> tryAddCoreComponent(JSContext* ctx, world::Commands& cmds, world::Target tgt,
                                          std::string_view name, JSValueConst data) {
    if (name == "core.Transform") {
        auto tr = JS_IsObject(data) ? parseTransformJs(ctx, data) : Result<world::Transform>{world::Transform{}};
        if (auto* err = std::get_if<Error>(&tr)) return Status{*err};
        cmds.setTransform(tgt, std::get<world::Transform>(tr));
        return Status{};
    }
    if (name == "core.Canvas") {
        render::Canvas c{};
        if (JS_IsObject(data)) {
            double d = 0;
            JSValue l = JS_GetPropertyStr(ctx, data, "layer");
            if (jsReadNumber(ctx, l, d)) c.layer = static_cast<std::int32_t>(d);
            JS_FreeValue(ctx, l);
            JSValue o = JS_GetPropertyStr(ctx, data, "order");
            if (jsReadNumber(ctx, o, d)) c.order = static_cast<std::int32_t>(d);
            JS_FreeValue(ctx, o);
            JSValue sc = JS_GetPropertyStr(ctx, data, "scissor");
            if (!JS_IsUndefined(sc) && !JS_IsNull(sc)) {
                if (!jsReadFloatArray(ctx, sc, c.scissor.data(), 4) || c.scissor[2] < 0 || c.scissor[3] < 0) {
                    JS_FreeValue(ctx, sc);
                    return Status{Error{ErrorCode::InvalidValue, "core.Canvas.scissor", "expected [x, y, width >= 0, height >= 0]"}};
                }
                c.clip = true;
            }
            JS_FreeValue(ctx, sc);
        }
        cmds.add<render::Canvas>(tgt, c);
        return Status{};
    }
    if (name == "core.MeshInstance") {
        if (!JS_IsObject(data)) return Status{Error{ErrorCode::InvalidValue, std::string(name), "expected MeshInstance object"}};
        render::MeshInstance mi{};
        JSValue mProp = JS_GetPropertyStr(ctx, data, "mesh");
        auto mh = unpackHandle<render::MeshTag>(ctx, mProp, "core.MeshInstance.mesh");
        JS_FreeValue(ctx, mProp);
        if (auto* err = std::get_if<Error>(&mh)) return Status{*err};
        mi.mesh = std::get<render::MeshHandle>(mh);
        JSValue matProp = JS_GetPropertyStr(ctx, data, "material");
        if (!JS_IsUndefined(matProp)) {
            auto math = unpackHandle<render::MaterialTag>(ctx, matProp, "core.MeshInstance.material");
            JS_FreeValue(ctx, matProp);
            if (auto* err = std::get_if<Error>(&math)) return Status{*err};
            mi.materials[0] = std::get<render::MaterialHandle>(math);
        } else JS_FreeValue(ctx, matProp);
        JSValue matsProp = JS_GetPropertyStr(ctx, data, "materials");
        if (JS_IsArray(matsProp)) {
            std::int64_t len = 0;
            JS_GetLength(ctx, matsProp, &len);
            for (std::int64_t i = 0; i < len && i < static_cast<std::int64_t>(render::maxSlots); ++i) {
                JSValue e = JS_GetPropertyUint32(ctx, matsProp, static_cast<std::uint32_t>(i));
                auto math = unpackHandle<render::MaterialTag>(ctx, e, "core.MeshInstance.materials");
                JS_FreeValue(ctx, e);
                if (auto* err = std::get_if<Error>(&math)) { JS_FreeValue(ctx, matsProp); return Status{*err}; }
                mi.materials[static_cast<std::size_t>(i)] = std::get<render::MaterialHandle>(math);
            }
        }
        JS_FreeValue(ctx, matsProp);
        JSValue tint = JS_GetPropertyStr(ctx, data, "tint");
        if (!JS_IsUndefined(tint)) {
            float c[4];
            const bool ok = jsReadFloatArray(ctx, tint, c, 4);
            JS_FreeValue(ctx, tint);
            if (!ok) return Status{Error{ErrorCode::InvalidValue, "core.MeshInstance.tint", "expected [r,g,b,a]"}};
            mi.tint = {c[0], c[1], c[2], c[3]};
        } else JS_FreeValue(ctx, tint);
        JSValue pick = JS_GetPropertyStr(ctx, data, "pickable");
        if (JS_IsBool(pick)) mi.pickable = JS_ToBool(ctx, pick) != 0;
        JS_FreeValue(ctx, pick);
        JSValue sh = JS_GetPropertyStr(ctx, data, "castShadows");
        if (JS_IsBool(sh)) mi.castShadows = JS_ToBool(ctx, sh) != 0;
        JS_FreeValue(ctx, sh);
        JSValue layers = JS_GetPropertyStr(ctx, data, "layers");
        double ld = 0;
        if (jsReadNumber(ctx, layers, ld) && ld >= 0) mi.layers = static_cast<std::uint32_t>(ld);
        JS_FreeValue(ctx, layers);
        cmds.add<render::MeshInstance>(tgt, mi);
        return Status{};
    }
    if (name == "core.Lens") {
        render::Lens lens{};
        if (JS_IsObject(data)) {
            double d = 0;
            JSValue o = JS_GetPropertyStr(ctx, data, "orthographic");
            if (JS_IsBool(o)) lens.orthographic = JS_ToBool(ctx, o) != 0;
            JS_FreeValue(ctx, o);
            auto num = [&](const char* k, float& dst) {
                JSValue p = JS_GetPropertyStr(ctx, data, k);
                if (jsReadNumber(ctx, p, d)) dst = static_cast<float>(d);
                JS_FreeValue(ctx, p);
            };
            num("fovY", lens.fovY); num("height", lens.height);
            num("near", lens.nearPlane); num("far", lens.farPlane);
            JSValue ord = JS_GetPropertyStr(ctx, data, "order");
            if (jsReadNumber(ctx, ord, d)) lens.order = static_cast<std::int32_t>(d);
            JS_FreeValue(ctx, ord);
            JSValue vp = JS_GetPropertyStr(ctx, data, "viewport");
            if (!JS_IsUndefined(vp) && !jsReadFloatArray(ctx, vp, lens.viewport.data(), 4)) {
                JS_FreeValue(ctx, vp);
                return Status{Error{ErrorCode::InvalidValue, "core.Lens.viewport", "expected [x,y,w,h]"}};
            }
            JS_FreeValue(ctx, vp);
        }
        if (auto err = render::validate(lens)) return Status{*err};
        cmds.add<render::Lens>(tgt, lens);
        return Status{};
    }
    if (name == "core.Light") {
        render::Light light{};
        if (JS_IsObject(data)) {
            double d = 0;
            JSValue k = JS_GetPropertyStr(ctx, data, "kind");
            if (JS_IsString(k)) {
                const std::string ks = jsReadString(ctx, k);
                if (ks == "point") light.kind = render::LightKind::Point;
                else if (ks == "spot") light.kind = render::LightKind::Spot;
            }
            JS_FreeValue(ctx, k);
            JSValue col = JS_GetPropertyStr(ctx, data, "color");
            if (!JS_IsUndefined(col)) {
                float c[3];
                if (jsReadFloatArray(ctx, col, c, 3)) light.color = {c[0], c[1], c[2]};
            }
            JS_FreeValue(ctx, col);
            JSValue iProp = JS_GetPropertyStr(ctx, data, "intensity");
            if (jsReadNumber(ctx, iProp, d)) light.intensity = static_cast<float>(d);
            JS_FreeValue(ctx, iProp);
            JSValue rProp = JS_GetPropertyStr(ctx, data, "range");
            if (jsReadNumber(ctx, rProp, d)) light.range = static_cast<float>(d);
            JS_FreeValue(ctx, rProp);
        }
        if (auto err = render::validate(light)) return Status{*err};
        cmds.add<render::Light>(tgt, light);
        return Status{};
    }
    return std::nullopt;
}

}  // namespace haniya::script
