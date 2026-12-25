// The part of @haniya/engine written in JavaScript: math, random numbers, curves, textures made
// by scripts and geometry. The sources live in Lib/ and are embedded by cmake/Script.cmake.
#include "Internal.hpp"
#include "ScriptLibrary.inc"
#include <haniya/base/Sha256.hpp>
#include <haniya/script/Build.hpp>

namespace haniya::script {
namespace {
constexpr const char* exports[] = {"Scalar", "Vec2", "Vec3", "Vec4", "Quat", "Mat4", "Ray", "Box3",
                                   "SeededRng", "Curve", "DataTexture", "CanvasTexture", "geometry", "asset", "defineMaterial", "defineScene", "bake", "defineSky", "defineTest", "defineTask", "transfer", "definePackage"};

// native.context({ ... }): methods and objects of ctx.
JSValue jsContext(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    JSPropertyEnum* props = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &count, argv[0], JS_GPN_STRING_MASK) != 0) return JS_EXCEPTION;
    auto& methods = static_cast<Instance*>(JS_GetContextOpaque(ctx))->libraryMethods;
    for (std::uint32_t i = 0; i < count; ++i) methods.emplace_back(JS_DupAtom(ctx, props[i].atom), JS_GetProperty(ctx, argv[0], props[i].atom));
    JS_FreePropertyEnum(ctx, props, count);
    return JS_UNDEFINED;
}
}

void registerLibraryExports(JSContext* ctx, JSModuleDef* mod) {
    for (const char* name : exports) JS_AddModuleExport(ctx, mod, name);
}

int attachLibrary(JSContext* ctx, JSModuleDef* mod, Instance& inst) {
    JSValue args[2]{JS_NewObject(ctx), JS_NewObject(ctx)};
    attachConsoleNatives(ctx, args[0]);
    attachCanvasNatives(ctx, args[0]);
    attachGeometryNatives(ctx, args[0], inst);
    attachTestNatives(ctx, args[0], inst);
    attachPackageNatives(ctx, args[0]);
    attachContentNatives(ctx, args[0]);
    attachSceneNatives(ctx, args[0]);
    attachBakeNatives(ctx, args[0]);
    JS_SetPropertyStr(ctx, args[0], "context", JS_NewCFunction(ctx, jsContext, "context", 1));
    attachOutsideNatives(ctx, args[0]);
    attachTaskNatives(ctx, args[0]);
    attachAssetNatives(ctx, args[0]);
    attachScenesNatives(ctx, args[0]);
    attachSoundNatives(ctx, args[0]);
    attachNetNatives(ctx, args[0]);
    attachStateNatives(ctx, args[0]);
    attachGpuNatives(ctx, args[0]);
    for (const char* op : {"asset.texture", "asset.model", "asset.sound", "asset.font", "asset.data"})
        JS_SetPropertyStr(ctx, args[0], op, operatorFunction(ctx, op));
    bool ok = true;
    for (const auto& file : librarySources) {
        JSValue fn = JS_Eval(ctx, reinterpret_cast<const char*>(file.code), file.size, file.name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(fn)) {
            attachCompiled(inst, fn, file.name);
            fn = JS_EvalFunction(ctx, fn);
        }
        JSValue result = JS_IsException(fn) ? JS_EXCEPTION : JS_Call(ctx, fn, JS_UNDEFINED, 2, args);
        ok = !JS_IsException(result);
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, fn);
        if (!ok) break;
    }
    if (ok)
        for (const char* name : exports) JS_SetModuleExport(ctx, mod, name, JS_GetPropertyStr(ctx, args[1], name));
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    return ok ? 0 : -1;
}

std::string runtimeVersion() {
    base::Sha256 sum;
    for (const auto& file : librarySources) sum.text(file.name).text({reinterpret_cast<const char*>(file.code), file.size});
    return std::string("quickjs-ng ") + JS_GetVersion() + ", library " + sum.hex().substr(0, 16);
}

}  // namespace haniya::script
