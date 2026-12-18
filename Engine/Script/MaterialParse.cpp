#include "Internal.hpp"

namespace haniya::script {

bool parseBlendMode(std::string_view s, render::BlendMode& out) noexcept {
    if (s == "opaque") { out = render::BlendMode::Opaque; return true; }
    if (s == "mask") { out = render::BlendMode::Mask; return true; }
    if (s == "alpha") { out = render::BlendMode::AlphaBlend; return true; }
    if (s == "additive") { out = render::BlendMode::Additive; return true; }
    if (s == "multiply") { out = render::BlendMode::Multiply; return true; }
    if (s == "premultiplied") { out = render::BlendMode::Premultiplied; return true; }
    return false;
}

bool parseCullMode(std::string_view s, render::CullMode& out) noexcept {
    if (s == "back") { out = render::CullMode::Back; return true; }
    if (s == "front") { out = render::CullMode::Front; return true; }
    if (s == "none") { out = render::CullMode::None; return true; }
    return false;
}

namespace {

Status parseOptionalTex(JSContext* ctx, JSValueConst obj, const char* key, render::TextureHandle& dst,
                        std::string_view path) {
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(ctx, v);
        return {};
    }
    auto h = unpackHandle<render::TextureTag>(ctx, v, path);
    JS_FreeValue(ctx, v);
    if (auto* err = std::get_if<Error>(&h)) return *err;
    dst = std::get<render::TextureHandle>(h);
    return {};
}

Status parseMaterialDesc(JSContext* ctx, JSValueConst obj, render::MaterialData& mat, std::string* name) {
    if (!JS_IsObject(obj) || JS_IsNull(obj))
        return Error{ErrorCode::InvalidValue, "material", "expected material descriptor"};
    float bc[4]{mat.baseColor.r, mat.baseColor.g, mat.baseColor.b, mat.baseColor.a};
    if (auto e = jsOptFloatArray(ctx, obj, "baseColor", bc, 4, "material.baseColor")) return e;
    mat.baseColor = {bc[0], bc[1], bc[2], bc[3]};
    if (auto e = parseOptionalTex(ctx, obj, "baseTexture", mat.baseTexture, "material.baseTexture")) return e;
    if (auto e = parseOptionalTex(ctx, obj, "normalTexture", mat.normalTexture, "material.normalTexture")) return e;
    if (auto e = jsOptFloat(ctx, obj, "normalScale", mat.normalScale, "material.normalScale")) return e;
    if (auto e = parseOptionalTex(ctx, obj, "metallicRoughnessTexture", mat.metallicRoughnessTexture,
                                  "material.metallicRoughnessTexture")) return e;
    if (auto e = parseOptionalTex(ctx, obj, "occlusionTexture", mat.occlusionTexture, "material.occlusionTexture")) return e;
    if (auto e = jsOptFloat(ctx, obj, "occlusionStrength", mat.occlusionStrength, "material.occlusionStrength")) return e;
    if (auto e = parseOptionalTex(ctx, obj, "emissiveTexture", mat.emissiveTexture, "material.emissiveTexture")) return e;
    float em[3]{mat.emissive.x, mat.emissive.y, mat.emissive.z};
    if (auto e = jsOptFloatArray(ctx, obj, "emissive", em, 3, "material.emissive")) return e;
    mat.emissive = {em[0], em[1], em[2]};
    if (auto e = jsOptFloat(ctx, obj, "metallic", mat.metallic, "material.metallic")) return e;
    if (auto e = jsOptFloat(ctx, obj, "roughness", mat.roughness, "material.roughness")) return e;
    if (auto e = jsOptFloat(ctx, obj, "cutoff", mat.cutoff, "material.cutoff")) return e;
    if (auto e = jsOptBool(ctx, obj, "unlit", mat.unlit, "material.unlit")) return e;
    if (auto e = jsOptBool(ctx, obj, "doubleSided", mat.doubleSided, "material.doubleSided")) return e;
    if (auto e = jsOptFloatArray(ctx, obj, "params", mat.params.data(), 4, "material.params")) return e;
    std::string alpha;
    bool hasAlpha = false;
    if (auto e = jsOptString(ctx, obj, "alpha", alpha, "material.alpha", &hasAlpha)) return e;
    if (hasAlpha) {
        if (alpha == "mask") mat.alpha = render::AlphaMode::Mask;
        else if (alpha == "blend") mat.alpha = render::AlphaMode::Blend;
        else if (alpha != "opaque")
            return Error{ErrorCode::InvalidValue, "material.alpha", "expected 'opaque', 'mask', or 'blend'"};
    }
    std::string blendStr;
    bool hasBlend = false;
    if (auto e = jsOptString(ctx, obj, "blend", blendStr, "material.blend", &hasBlend)) return e;
    if (hasBlend) {
        render::BlendMode bm{};
        if (!parseBlendMode(blendStr, bm))
            return Error{ErrorCode::InvalidValue, "material.blend", "unknown blend mode '" + blendStr + "'"};
        mat.blend = bm;
    }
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
    std::string cullStr;
    bool hasCull = false;
    if (auto e = jsOptString(ctx, obj, "cull", cullStr, "material.cull", &hasCull)) return e;
    if (hasCull) {
        render::CullMode cm{};
        if (!parseCullMode(cullStr, cm))
            return Error{ErrorCode::InvalidValue, "material.cull", "expected 'back', 'front', or 'none'"};
        mat.cull = cm;
    }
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
                    std::string fStr, wStr;
                    bool hasF = false, hasW = false;
                    if (auto fe = jsOptString(ctx, v, "filter", fStr, p + ".filter", &hasF)) return fe;
                    if (hasF) {
                        if (fStr == "linear") tb.filter = render::Filter::Linear;
                        else if (fStr == "nearest") tb.filter = render::Filter::Nearest;
                        else return Error{ErrorCode::InvalidValue, p + ".filter", "expected 'linear' or 'nearest'"};
                    }
                    if (auto we = jsOptString(ctx, v, "wrap", wStr, p + ".wrap", &hasW)) return we;
                    if (hasW) {
                        if (wStr == "repeat") tb.wrap = render::Wrap::Repeat;
                        else if (wStr == "clamp") tb.wrap = render::Wrap::Clamp;
                        else return Error{ErrorCode::InvalidValue, p + ".wrap", "expected 'repeat' or 'clamp'"};
                    }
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

}  // namespace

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
