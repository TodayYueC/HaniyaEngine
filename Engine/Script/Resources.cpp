#include "Internal.hpp"

namespace haniya::script {

render::Resources::Transaction* requireResourceTx(JSContext* ctx, Instance* inst, std::string_view op) {
    if (!inst || !inst->stepCtx) {
        throwError(ctx, Error{ErrorCode::Locked, std::string(op), "outside step"});
        return nullptr;
    }
    if (inst->activePhase == world::Phase::Publish) {
        throwError(ctx, Error{ErrorCode::Locked, std::string(op), "cannot create render resources in Publish phase"});
        return nullptr;
    }
    auto* tx = inst->host ? inst->host->ensureStepTx() : nullptr;
    if (!tx) throwError(ctx, Error{ErrorCode::Unsupported, std::string(op), "render resources not enabled"});
    return tx;
}

namespace {

JSValue jsCreateTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createTexture");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "createTexture", "expected texture descriptor"});
    render::TextureData tex;
    std::string name;
    if (auto err = parseTextureDesc(ctx, argv[0], tex, name)) return throwError(ctx, *err);
    auto res = tx->texture(std::move(tex), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::TextureHandle>(res));
}

JSValue jsCreateMaterial(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "createMaterial");
    if (!tx) return JS_EXCEPTION;
    render::MaterialData mat;
    std::string name;
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (!JS_IsObject(argv[0]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "createMaterial", "expected material descriptor"});
        float bc[4]{mat.baseColor.r, mat.baseColor.g, mat.baseColor.b, mat.baseColor.a};
        if (auto e = jsOptFloatArray(ctx, argv[0], "baseColor", bc, 4, "material.baseColor")) return throwError(ctx, *e);
        mat.baseColor = {bc[0], bc[1], bc[2], bc[3]};
        JSValue bt = JS_GetPropertyStr(ctx, argv[0], "baseTexture");
        if (!JS_IsUndefined(bt) && !JS_IsNull(bt)) {
            auto th = unpackHandle<render::TextureTag>(ctx, bt, "material.baseTexture");
            JS_FreeValue(ctx, bt);
            if (auto* err = std::get_if<Error>(&th)) return throwError(ctx, *err);
            mat.baseTexture = std::get<render::TextureHandle>(th);
        } else JS_FreeValue(ctx, bt);
        if (auto e = jsOptFloat(ctx, argv[0], "metallic", mat.metallic, "material.metallic")) return throwError(ctx, *e);
        if (auto e = jsOptFloat(ctx, argv[0], "roughness", mat.roughness, "material.roughness")) return throwError(ctx, *e);
        if (auto e = jsOptFloat(ctx, argv[0], "cutoff", mat.cutoff, "material.cutoff")) return throwError(ctx, *e);
        if (auto e = jsOptBool(ctx, argv[0], "unlit", mat.unlit, "material.unlit")) return throwError(ctx, *e);
        if (auto e = jsOptBool(ctx, argv[0], "doubleSided", mat.doubleSided, "material.doubleSided")) return throwError(ctx, *e);
        std::string alpha;
        bool hasAlpha = false;
        if (auto e = jsOptString(ctx, argv[0], "alpha", alpha, "material.alpha", &hasAlpha)) return throwError(ctx, *e);
        if (hasAlpha) {
            if (alpha == "mask") mat.alpha = render::AlphaMode::Mask;
            else if (alpha == "blend") mat.alpha = render::AlphaMode::Blend;
            else if (alpha != "opaque")
                return throwError(ctx, Error{ErrorCode::InvalidValue, "material.alpha", "expected 'opaque', 'mask', or 'blend'"});
        }
        if (auto e = jsOptString(ctx, argv[0], "shader", mat.shader, "material.shader")) return throwError(ctx, *e);
        if (auto e = jsOptString(ctx, argv[0], "name", name, "material.name")) return throwError(ctx, *e);
    }
    auto res = tx->material(std::move(mat), std::move(name));
    if (auto* err = std::get_if<Error>(&res)) return throwError(ctx, *err);
    return packHandle(ctx, std::get<render::MaterialHandle>(res));
}

JSValue jsAssetHandle(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || argc < 1 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "asset", "expected asset key string"});
    const std::string key = jsReadString(ctx, argv[0]);
    auto it = inst->uploadedAssets.find(key);
    if (it == inst->uploadedAssets.end())
        return throwError(ctx, Error{ErrorCode::MissingInput, key, "content asset not found"});
    const auto& a = it->second;
    if (magic == 0) return a.meshes.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.meshes.front());
    if (magic == 1) return a.materials.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.materials.front());
    return a.textures.empty() ? JS_NewBigUint64(ctx, 0) : packHandle(ctx, a.textures.front());
}

}  // namespace

void attachResourceMethods(JSContext* ctx, JSValue obj, Instance&) {
    JS_SetPropertyStr(ctx, obj, "createMesh", JS_NewCFunction(ctx, jsCreateMesh, "createMesh", 1));
    JS_SetPropertyStr(ctx, obj, "updateMesh", JS_NewCFunction(ctx, jsUpdateMesh, "updateMesh", 2));
    JS_SetPropertyStr(ctx, obj, "createTexture", JS_NewCFunction(ctx, jsCreateTexture, "createTexture", 1));
    JS_SetPropertyStr(ctx, obj, "replaceTexture", JS_NewCFunction(ctx, jsReplaceTexture, "replaceTexture", 2));
    JS_SetPropertyStr(ctx, obj, "createBuffer", JS_NewCFunction(ctx, jsCreateBuffer, "createBuffer", 1));
    JS_SetPropertyStr(ctx, obj, "updateBuffer", JS_NewCFunction(ctx, jsUpdateBuffer, "updateBuffer", 3));
    JS_SetPropertyStr(ctx, obj, "createMaterial", JS_NewCFunction(ctx, jsCreateMaterial, "createMaterial", 1));
    JS_SetPropertyStr(ctx, obj, "mesh", JS_NewCFunctionMagic(ctx, jsAssetHandle, "mesh", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "material", JS_NewCFunctionMagic(ctx, jsAssetHandle, "material", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, obj, "texture", JS_NewCFunctionMagic(ctx, jsAssetHandle, "texture", 1, JS_CFUNC_generic_magic, 2));
}

}  // namespace haniya::script
