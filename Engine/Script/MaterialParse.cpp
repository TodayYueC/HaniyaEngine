#include "Fields.hpp"

namespace haniya::script {

namespace {

// A texture handle, or { texture, uv, offset, scale, rotation } to say where it reads.
Status parseTextureSlot(JSContext* ctx, JSValueConst v, render::MaterialTexture which, render::MaterialData& mat, const std::string& path) {
    JSValue inner = JS_UNDEFINED;
    render::TextureUv uv;
    if (JS_IsObject(v)) {
        auto e = jsOptUint32(ctx, v, "uv", uv.set, path + ".uv");
        float offset[2]{0, 0}, scale[2]{1, 1};
        if (!e) e = jsOptFloatArray(ctx, v, "offset", offset, 2, path + ".offset");
        if (!e) e = jsOptFloatArray(ctx, v, "scale", scale, 2, path + ".scale");
        if (!e) e = jsOptFloat(ctx, v, "rotation", uv.rotation, path + ".rotation");
        if (e) return e;
        uv.offset = {offset[0], offset[1]};
        uv.scale = {scale[0], scale[1]};
        inner = JS_GetPropertyStr(ctx, v, "texture");
    }
    auto h = unpackHandle<render::TextureTag>(ctx, JS_IsObject(v) ? inner : v, path);
    JS_FreeValue(ctx, inner);
    if (auto* err = std::get_if<Error>(&h)) return *err;
    mat.texture(which) = std::get<render::TextureHandle>(h);
    if (uv != render::TextureUv{}) mat.uv[which] = uv;
    else mat.uv.erase(which);
    return {};
}

Status parseTextureSlots(JSContext* ctx, JSValueConst obj, render::MaterialData& mat) {
    static constexpr const char* names[render::materialTextureCount] = {
        "baseTexture", "normalTexture", "metallicRoughnessTexture", "occlusionTexture", "emissiveTexture",
        "specularTexture", "specularColorTexture", "clearcoatTexture", "clearcoatRoughnessTexture", "clearcoatNormalTexture",
        "sheenColorTexture", "sheenRoughnessTexture", "anisotropyTexture", "iridescenceTexture", "iridescenceThicknessTexture"};
    for (std::size_t i = 0; i < render::materialTextureCount; ++i) {
        JSValue v = JS_GetPropertyStr(ctx, obj, names[i]);
        if (JS_IsNull(v)) {
            mat.texture(render::MaterialTexture(i)) = {};
            mat.uv.erase(render::MaterialTexture(i));
        }
        auto e = JS_IsUndefined(v) || JS_IsNull(v) ? Status{}
               : parseTextureSlot(ctx, v, render::MaterialTexture(i), mat, std::string("material.") + names[i]);
        JS_FreeValue(ctx, v);
        if (e) return e;
    }
    return {};
}

// One thickness everywhere, or the two that the texture chooses between.
Status parseThickness(JSContext* ctx, JSValueConst obj, render::Vec2& out) {
    constexpr const char* path = "material.iridescenceThickness";
    JSValue v = JS_GetPropertyStr(ctx, obj, "iridescenceThickness");
    const bool one = JS_IsNumber(v);
    JS_FreeValue(ctx, v);
    float both[2]{out.x, out.y};
    if (one) {
        if (auto e = jsOptFloat(ctx, obj, "iridescenceThickness", both[0], path)) return e;
        both[1] = both[0];
    } else if (auto e = jsOptFloatArray(ctx, obj, "iridescenceThickness", both, 2, path)) return e;
    out = {both[0], both[1]};
    return {};
}

}  // namespace

Status parseMaterialDesc(JSContext* ctx, JSValueConst obj, render::MaterialData& mat, std::string* name) {
    if (!JS_IsObject(obj) || JS_IsNull(obj))
        return Error{ErrorCode::InvalidValue, "material", "expected material descriptor"};
    JSValue from = JS_GetPropertyStr(ctx, obj, "from");
    if (!JS_IsUndefined(from)) {
        auto handle = unpackHandle<render::MaterialTag>(ctx, from, "material.from");
        JS_FreeValue(ctx, from);
        if (auto* err = std::get_if<Error>(&handle)) return *err;
        const auto* source = static_cast<Instance*>(JS_GetContextOpaque(ctx))->host->services.resources->staged(std::get<render::MaterialHandle>(handle));
        if (!source) return Error{ErrorCode::StaleHandle, "material.from", "material was released or never committed"};
        mat = *source;
    }
    float bc[4]{mat.baseColor.r, mat.baseColor.g, mat.baseColor.b, mat.baseColor.a};
    if (auto e = jsOptFloatArray(ctx, obj, "baseColor", bc, 4, "material.baseColor")) return e;
    mat.baseColor = {bc[0], bc[1], bc[2], bc[3]};
    if (auto e = parseTextureSlots(ctx, obj, mat)) return e;
    if (auto e = jsOptFloat(ctx, obj, "normalScale", mat.normalScale, "material.normalScale")) return e;
    if (auto e = jsOptFloat(ctx, obj, "occlusionStrength", mat.occlusionStrength, "material.occlusionStrength")) return e;
    float em[3]{mat.emissive.x, mat.emissive.y, mat.emissive.z};
    if (auto e = jsOptFloatArray(ctx, obj, "emissive", em, 3, "material.emissive")) return e;
    mat.emissive = {em[0], em[1], em[2]};
    if (auto e = jsOptFloat(ctx, obj, "metallic", mat.metallic, "material.metallic")) return e;
    if (auto e = jsOptFloat(ctx, obj, "roughness", mat.roughness, "material.roughness")) return e;
    if (auto e = jsOptFloat(ctx, obj, "ior", mat.ior, "material.ior")) return e;
    if (auto e = jsOptFloat(ctx, obj, "specular", mat.specular, "material.specular")) return e;
    float sc[3]{mat.specularColor.x, mat.specularColor.y, mat.specularColor.z};
    if (auto e = jsOptFloatArray(ctx, obj, "specularColor", sc, 3, "material.specularColor")) return e;
    mat.specularColor = {sc[0], sc[1], sc[2]};
    if (auto e = jsOptFloat(ctx, obj, "clearcoat", mat.clearcoat, "material.clearcoat")) return e;
    if (auto e = jsOptFloat(ctx, obj, "clearcoatRoughness", mat.clearcoatRoughness, "material.clearcoatRoughness")) return e;
    if (auto e = jsOptFloat(ctx, obj, "clearcoatNormalScale", mat.clearcoatNormalScale, "material.clearcoatNormalScale")) return e;
    float sheen[3]{mat.sheenColor.x, mat.sheenColor.y, mat.sheenColor.z};
    if (auto e = jsOptFloatArray(ctx, obj, "sheenColor", sheen, 3, "material.sheenColor")) return e;
    mat.sheenColor = {sheen[0], sheen[1], sheen[2]};
    if (auto e = jsOptFloat(ctx, obj, "sheenRoughness", mat.sheenRoughness, "material.sheenRoughness")) return e;
    if (auto e = jsOptFloat(ctx, obj, "anisotropy", mat.anisotropy, "material.anisotropy")) return e;
    if (auto e = jsOptFloat(ctx, obj, "anisotropyRotation", mat.anisotropyRotation, "material.anisotropyRotation")) return e;
    if (auto e = jsOptFloat(ctx, obj, "iridescence", mat.iridescence, "material.iridescence")) return e;
    if (auto e = jsOptFloat(ctx, obj, "iridescenceIor", mat.iridescenceIor, "material.iridescenceIor")) return e;
    if (auto e = parseThickness(ctx, obj, mat.iridescenceThickness)) return e;
    if (auto e = jsOptFloat(ctx, obj, "pointSize", mat.pointSize, "material.pointSize")) return e;
    if (auto e = jsOptFloat(ctx, obj, "lineWidth", mat.lineWidth, "material.lineWidth")) return e;
    if (auto e = jsOptFloat(ctx, obj, "cutoff", mat.cutoff, "material.cutoff")) return e;
    if (auto e = jsOptBool(ctx, obj, "unlit", mat.unlit, "material.unlit")) return e;
    if (auto e = jsOptBool(ctx, obj, "doubleSided", mat.doubleSided, "material.doubleSided")) return e;
    if (auto e = jsOptFloatArray(ctx, obj, "params", mat.params.data(), 4, "material.params")) return e;
    if (auto e = jsOptName(ctx, obj, "alpha", mat.alpha, "material.alpha")) return e;
    if (auto e = parsePixelState(ctx, obj, mat.blend, mat.pixels, "material")) return e;
    if (auto e = jsOptBool(ctx, obj, "depthTest", mat.depthTest, "material.depthTest")) return e;
    {
        JSValue dw = JS_GetPropertyStr(ctx, obj, "depthWrite");
        if (!JS_IsUndefined(dw)) {
            if (!JS_IsBool(dw)) {
                JS_FreeValue(ctx, dw);
                return Error{ErrorCode::InvalidValue, "material.depthWrite", "expected boolean"};
            }
            mat.depthWrite = JS_ToBool(ctx, dw) != 0;
        }
        JS_FreeValue(ctx, dw);
    }
    if (auto e = jsOptName(ctx, obj, "cull", mat.cull, "material.cull")) return e;
    {
        JSValue po = JS_GetPropertyStr(ctx, obj, "polygonOffset");
        if (!JS_IsUndefined(po)) {
            if (!JS_IsObject(po) || JS_IsNull(po)) {
                JS_FreeValue(ctx, po);
                return Error{ErrorCode::InvalidValue, "material.polygonOffset", "expected object"};
            }
            if (auto e = jsOptFloat(ctx, po, "factor", mat.polygonOffset.factor, "material.polygonOffset.factor")) {
                JS_FreeValue(ctx, po);
                return e;
            }
            if (auto e = jsOptFloat(ctx, po, "units", mat.polygonOffset.units, "material.polygonOffset.units")) {
                JS_FreeValue(ctx, po);
                return e;
            }
        }
        JS_FreeValue(ctx, po);
    }
    float db[3]{mat.displacementBounds.x, mat.displacementBounds.y, mat.displacementBounds.z};
    if (auto e = jsOptFloatArray(ctx, obj, "displacementBounds", db, 3, "material.displacementBounds")) return e;
    mat.displacementBounds = {db[0], db[1], db[2]};
    if (auto e = jsOptString(ctx, obj, "shader", mat.shader, "material.shader")) return e;
    if (name) {
        if (auto e = jsOptString(ctx, obj, "name", *name, "material.name")) return e;
    }
    {
        JSValue uo = JS_GetPropertyStr(ctx, obj, "uniforms");
        if (!JS_IsUndefined(uo)) {
            auto e = forEachJsOwnProp(ctx, uo, "material.uniforms", [&](const std::string& k, JSValueConst v) -> Status {
                auto parsed = parseUniformInput(ctx, v, "material.uniforms." + k);
                if (auto* err = std::get_if<Error>(&parsed)) return *err;
                mat.uniforms[k] = std::get<render::UniformValue>(parsed);
                return {};
            });
            JS_FreeValue(ctx, uo);
            if (e) return e;
        } else JS_FreeValue(ctx, uo);
    }
    {
        JSValue to = JS_GetPropertyStr(ctx, obj, "textures");
        if (!JS_IsUndefined(to)) {
            auto e = forEachJsOwnProp(ctx, to, "material.textures", [&](const std::string& k, JSValueConst v) -> Status {
                const std::string p = "material.textures." + k;
                render::TextureBinding tb;
                if (JS_IsBigInt(v)) {
                    auto h = unpackHandle<render::TextureTag>(ctx, v, p);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    tb.texture = std::get<render::TextureHandle>(h);
                } else if (JS_IsObject(v) && !JS_IsNull(v)) {
                    JSValue tv = JS_GetPropertyStr(ctx, v, "texture");
                    auto h = unpackHandle<render::TextureTag>(ctx, tv, p + ".texture");
                    JS_FreeValue(ctx, tv);
                    if (auto* err = std::get_if<Error>(&h)) return *err;
                    tb.texture = std::get<render::TextureHandle>(h);
                    if (auto fe = jsOptName(ctx, v, "filter", tb.filter, p + ".filter")) return fe;
                    if (auto we = jsOptWrap(ctx, v, tb.wrap, tb.wrapV, p + ".wrap")) return we;
                } else {
                    return Error{ErrorCode::InvalidValue, p, "expected TextureHandle bigint or { texture, filter?, wrap? }"};
                }
                mat.textures[k] = tb;
                return {};
            });
            JS_FreeValue(ctx, to);
            if (e) return e;
        } else JS_FreeValue(ctx, to);
    }
    {
        JSValue bo = JS_GetPropertyStr(ctx, obj, "buffers");
        if (!JS_IsUndefined(bo)) {
            auto e = forEachJsOwnProp(ctx, bo, "material.buffers", [&](const std::string& k, JSValueConst v) -> Status {
                auto h = unpackHandle<render::BufferTag>(ctx, v, "material.buffers." + k);
                if (auto* err = std::get_if<Error>(&h)) return *err;
                mat.buffers[k] = std::get<render::BufferHandle>(h);
                return {};
            });
            JS_FreeValue(ctx, bo);
            if (e) return e;
        } else JS_FreeValue(ctx, bo);
    }
    return {};
}

JSValue jsCreateMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createMaterial");
    if (!tx) return JS_EXCEPTION;
    render::MaterialData mat;
    std::string name;
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (auto e = parseMaterialDesc(ctx, argv[0], mat, &name)) return throwError(ctx, *e);
    }
    auto res = tx->material(std::move(mat), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MaterialHandle>(res));
}

JSValue jsSetUniforms(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "setUniforms");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1 || !JS_IsObject(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, "setUniforms", "expected an object of values, such as { snow: 0.5 }"});
    const auto error = forEachJsOwnProp(ctx, argv[0], "setUniforms", [&](const std::string& name, JSValueConst value) -> Status {
        if (JS_IsNull(value)) return tx->share(name, {}), Status{};
        auto parsed = parseUniformInput(ctx, value, "setUniforms." + name);
        if (auto* wrong = std::get_if<Error>(&parsed)) return *wrong;
        return tx->share(name, std::get<render::UniformValue>(std::move(parsed))), Status{};
    });
    return error ? throwError(ctx, *error) : JS_UNDEFINED;
}

JSValue jsReplaceMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "replaceMaterial");
    if (!tx) return JS_EXCEPTION;
    if (argc < 2)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "replaceMaterial", "expected (handle, materialDesc)"});
    auto mh = unpackHandle<render::MaterialTag>(ctx, argv[0], "replaceMaterial.handle");
    if (auto* err = std::get_if<Error>(&mh)) return throwError(ctx, *err);
    render::MaterialData mat;
    if (auto e = parseMaterialDesc(ctx, argv[1], mat, nullptr)) return throwError(ctx, *e);
    if (auto e = tx->replace(std::get<render::MaterialHandle>(mh), std::move(mat))) return throwError(ctx, *e);
    return JS_UNDEFINED;
}

}  // namespace haniya::script
