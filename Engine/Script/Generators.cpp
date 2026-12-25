// Functions given to defineAsset: what they may read, and finding out when a static one reads what
// changes from run to run.
#include "Internal.hpp"
#include <utility>

namespace haniya::script {
namespace {
// Watches the clock and random numbers while modules load, and puts the originals back afterwards.
constexpr char clocks[] = R"js((observe) => {
  "use strict";
  const { now } = Date, { random } = Math, Real = Date, clock = globalThis.performance;
  const Watched = new Proxy(Real, {
    construct: (target, args) => (args.length || observe("new Date()"), Reflect.construct(target, args)),
    apply: (target) => (observe("Date()"), target()),
  });
  Date.now = () => (observe("Date.now()"), now());
  Math.random = () => (observe("Math.random()"), random());
  globalThis.Date = Watched;
  const watchedClock = Object.create(clock, { now: { value: () => (observe("performance.now()"), clock.now()) } });
  globalThis.performance = watchedClock;
  return () => {
    Real.now = now;
    Math.random = random;
    if (globalThis.Date === Watched) globalThis.Date = Real;
    if (globalThis.performance === watchedClock) globalThis.performance = clock;
  };
})js";

Error refused(const Generating& g, const std::string& what, const std::string& advice) {
    return Error{ErrorCode::Undeclared, {}, "the " + std::string(content::lifetimeName(g.lifetime)) + " generator of \"" + g.key + "\" " + what + "; " + advice};
}

JSValue jsObserve(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering) return JS_UNDEFINED;
    const auto what = jsReadString(ctx, argv[0]);
    if (const auto* g = inst->generating) {
        if (!g->audited) {
            inst->clockInGenerator = true;
            return JS_UNDEFINED;
        }
        return throwError(ctx, refused(*g, "reads " + what, "its result is made once by the build. Use a constant or generator.seed, or declare the asset with lifetime \"load\""));
    }
    if (inst->build) inst->build->observed(ctx, what);
    return JS_UNDEFINED;
}

const Generating* running(JSContext* ctx) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    return inst ? inst->generating : nullptr;
}
JSValue over(JSContext* ctx) {
    return throwError(ctx, Error{ErrorCode::Locked, {}, "the generator context is only valid while the generator runs"});
}

JSValue jsReadFile(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int asText) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto* g = running(ctx);
    if (!g) return over(ctx);
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, {}, "expected the path of a project file"});
    const auto path = jsReadString(ctx, argv[0]);
    if (std::find(g->files.begin(), g->files.end(), path) == g->files.end())
        return throwError(ctx, refused(*g, "reads the undeclared file \"" + path + "\"", "add it to the options: { files: [\"" + path + "\"] }"));
    if (!inst->host->services.readFile) return throwError(ctx, Error{ErrorCode::MissingInput, {}, path + ": this host has no files"});
    auto bytes = inst->host->services.readFile(path);
    if (auto* err = std::get_if<Error>(&bytes)) return throwError(ctx, Error{err->code, {}, path + ": " + err->message});
    const auto& data = std::get<0>(bytes);
    if (asText) return JS_NewStringLen(ctx, reinterpret_cast<const char*>(data.data()), data.size());
    return jsNewTypedArray(ctx, JS_TYPED_ARRAY_UINT8, data.data(), data.size());
}

// Reads and records files like readText. Those that a model refers to need no word in the options: what is read decides the cache.
JSValue jsReadModel(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto* g = running(ctx);
    if (!g) return over(ctx);
    if (argc < 1 || !JS_IsString(argv[0])) return throwError(ctx, Error{ErrorCode::InvalidValue, {}, "expected the path of a model file"});
    const auto path = jsReadString(ctx, argv[0]);
    if (std::find(g->files.begin(), g->files.end(), path) == g->files.end())
        return throwError(ctx, refused(*g, "reads the undeclared file \"" + path + "\"", "add it to the options: { files: [\"" + path + "\"] }"));
    const auto& registry = inst->host->registry;
    content::Node node;
    node.key = "model";
    node.op = "asset.model";
    node.location = path;
    const auto op = registry.operators().find(node.op);
    if (op == registry.operators().end() || !inst->host->services.readFile) return throwError(ctx, Error{ErrorCode::MissingInput, {}, path + ": this host reads no models"});
    if (argc > 1 && !JS_IsUndefined(argv[1]))
        if (auto err = readOperatorParams(ctx, argv[1], path, op->second, node)) return throwError(ctx, *err);
    node.options["path"] = path;
    content::Graph graph("geometry", {inst->host->budget.memory, "limits.scriptMemoryMiB"});
    if (auto err = graph.update(registry, std::span(&node, 1), 0, {}, inst->host->services.readFile)) return throwError(ctx, *err);
    return modelGeometry(ctx, std::get<content::ModelAsset>(*graph.products().at("model").value));
}

// What belongs to one run of the game. A static generator has none of it.
JSValue jsRunState(JSContext* ctx, JSValueConst, int which) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto* g = running(ctx);
    if (!g) return over(ctx);
    const char* names[] = {"tick", "sessionSeed"};
    if (g->lifetime == content::Lifetime::Static || (which == 0 && g->lifetime == content::Lifetime::Load))
        return throwError(ctx, refused(*g, "reads generator." + std::string(names[which]) + ", which belongs to a running game",
                                       which == 0 ? "declare the asset with lifetime \"dynamic\"" : "declare the asset with lifetime \"load\""));
    return which == 0 ? JS_NewFloat64(ctx, double(inst->host->simulation->tick().value)) : JS_NewBigUint64(ctx, inst->host->sessionSeed);
}

const JSCFunctionListEntry members[] = {
    JS_CFUNC_MAGIC_DEF("readText", 1, jsReadFile, 1),
    JS_CFUNC_MAGIC_DEF("readBytes", 1, jsReadFile, 0),
    JS_CFUNC_DEF("readModel", 2, jsReadModel),
    JS_CGETSET_MAGIC_DEF("tick", jsRunState, nullptr, 0),
    JS_CGETSET_MAGIC_DEF("sessionSeed", jsRunState, nullptr, 1),
};
}  // namespace

Result<Generating> readGenerator(JSContext* ctx, const std::string& key, JSValueConst options) {
    Generating out{key};
    if (JS_IsUndefined(options)) return out;
    if (!JS_IsObject(options)) return Error{ErrorCode::InvalidValue, key, "defineAsset options must be an object"};
    auto lifetime = parseLifetimeOpt(ctx, options);
    if (auto* err = std::get_if<Error>(&lifetime)) return *err;
    if (const auto given = std::get<0>(lifetime)) {
        out.lifetime = *given;
        // Without a word about lifetimes an asset behaves as it always did until it is built.
        out.audited = *given == content::Lifetime::Static;
    }
    JSValue seed = JS_GetPropertyStr(ctx, options, "seed");
    if (!JS_IsUndefined(seed)) {
        auto value = unpackSeed64(ctx, seed, key + ".seed");
        JS_FreeValue(ctx, seed);
        if (auto* err = std::get_if<Error>(&value)) return *err;
        out.seed = std::get<0>(value);
    }
    if (auto err = jsOptBool(ctx, options, "onDemand", out.onDemand, key + ".onDemand")) return *err;
    if (auto err = parseStringArray(ctx, options, "files", out.files, key + ".files")) return *err;
    return out;
}

JSValue runGenerator(JSContext* ctx, Instance& inst, const Generating& generator, JSValueConst fn) {
    ++inst.generatorCalls[std::size_t(generator.lifetime)];
    JSValue context = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, context, members, int(std::size(members)));
    JS_SetPropertyStr(ctx, context, "seed", JS_NewBigUint64(ctx, generator.seed));
    const auto* outer = std::exchange(inst.generating, &generator);
    JSValueConst args[2]{fn, context};
    JSValue out = JS_IsUndefined(generator.through) ? JS_Call(ctx, fn, JS_UNDEFINED, 1, &context) : JS_Call(ctx, generator.through, JS_UNDEFINED, 2, args);
    inst.generating = outer;
    JS_FreeValue(ctx, context);
    return out;
}

Status watchClocks(Instance& inst) {
    auto* ctx = inst.ctx;
    JSValue install = JS_Eval(ctx, clocks, sizeof clocks - 1, "@haniya/engine/Clocks.js", JS_EVAL_TYPE_GLOBAL);
    JSValue observe = JS_NewCFunction(ctx, jsObserve, "observe", 1);
    inst.restoreClocks = JS_IsException(install) ? JS_EXCEPTION : JS_Call(ctx, install, JS_UNDEFINED, 1, &observe);
    JS_FreeValue(ctx, observe);
    JS_FreeValue(ctx, install);
    if (!JS_IsException(inst.restoreClocks)) return {};
    inst.restoreClocks = JS_UNDEFINED;
    return formatException(ctx, inst, "@haniya/engine");
}

void releaseClocks(Instance& inst) {
    JS_FreeValue(inst.ctx, JS_Call(inst.ctx, inst.restoreClocks, JS_UNDEFINED, 0, nullptr));
    JS_FreeValue(inst.ctx, std::exchange(inst.restoreClocks, JS_UNDEFINED));
}
}  // namespace haniya::script
