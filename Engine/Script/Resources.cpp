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

}  // namespace

void attachResourceMethods(JSContext* ctx, JSValue obj, Instance&) {
    attachReleaseMethods(ctx, obj);
    attachModelMethods(ctx, obj);
    JS_SetPropertyStr(ctx, obj, "createMesh", JS_NewCFunction(ctx, jsCreateMesh, "createMesh", 1));
    JS_SetPropertyStr(ctx, obj, "readMesh", JS_NewCFunction(ctx, jsReadMesh, "readMesh", 1));
    JS_SetPropertyStr(ctx, obj, "readData", JS_NewCFunctionMagic(ctx, jsReadData, "readData", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, obj, "readText", JS_NewCFunctionMagic(ctx, jsReadData, "readText", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, obj, "updateMesh", JS_NewCFunction(ctx, jsUpdateMesh, "updateMesh", 2));
    JS_SetPropertyStr(ctx, obj, "createTexture", JS_NewCFunction(ctx, jsCreateTexture, "createTexture", 1));
    JS_SetPropertyStr(ctx, obj, "updateTexture", JS_NewCFunction(ctx, jsUpdateTexture, "updateTexture", 2));
    JS_SetPropertyStr(ctx, obj, "replaceTexture", JS_NewCFunction(ctx, jsReplaceTexture, "replaceTexture", 2));
    JS_SetPropertyStr(ctx, obj, "renderTexture", JS_NewCFunction(ctx, jsRenderTexture, "renderTexture", 1));
    JS_SetPropertyStr(ctx, obj, "createBuffer", JS_NewCFunction(ctx, jsCreateBuffer, "createBuffer", 1));
    JS_SetPropertyStr(ctx, obj, "updateBuffer", JS_NewCFunction(ctx, jsUpdateBuffer, "updateBuffer", 3));
    JS_SetPropertyStr(ctx, obj, "createMaterial", JS_NewCFunction(ctx, jsCreateMaterial, "createMaterial", 1));
    JS_SetPropertyStr(ctx, obj, "setUniforms", JS_NewCFunction(ctx, jsSetUniforms, "setUniforms", 1));
    JS_SetPropertyStr(ctx, obj, "replaceMaterial", JS_NewCFunction(ctx, jsReplaceMaterial, "replaceMaterial", 2));
    JS_SetPropertyStr(ctx, obj, "compileShader", JS_NewCFunction(ctx, jsCompileShader, "compileShader", 1));
    JS_SetPropertyStr(ctx, obj, "setAtmosphere", JS_NewCFunction(ctx, jsSetAtmosphere, "setAtmosphere", 1));
    JS_SetPropertyStr(ctx, obj, "setRenderPipeline", JS_NewCFunction(ctx, jsSetRenderPipeline, "setRenderPipeline", 1));
}

}  // namespace haniya::script
