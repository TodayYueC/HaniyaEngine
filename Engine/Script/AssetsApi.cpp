// ctx.assets; see Lib/Assets.js.
#include "Demand.hpp"
#include "Scenes.hpp"
#include <ostream>

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }

// The keys behind what a script names: one asset, or the three images of a sky.
JSValue jsParts(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    const auto& inst = instance(ctx);
    auto key = argc ? assetKeyOf(ctx, argv[0]) : std::string{};
    if (argc && key.empty() && JS_IsObject(argv[0])) key = jsReadStringProp(ctx, argv[0], "__sky");
    if (key.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, "assets", "expected an asset by its key or by what defineAsset, asset.*, defineMaterial or defineSky returned"});
    std::vector<std::string> keys{key};
    if (const auto* node = findNodeByKey(inst, key); node && (node->op == "scene.file" || node->op == "scene.map")) keys = partsOfScene(inst, key);
    else if (!node) {
        keys = {key + "/sky", key + "/irradiance", key + "/reflections"};
        if (!std::all_of(keys.begin(), keys.end(), [&](const auto& each) { return inst.contentKeys.contains(each); })) return throwError(ctx, noAsset(inst, key));
    }
    JSValue out = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < keys.size(); ++i) JS_SetPropertyUint32(ctx, out, i, JS_NewStringLen(ctx, keys[i].data(), keys[i].size()));
    return out;
}

bool isLoaded(const Instance& inst, const std::string& key) { return inst.contentGraph && inst.contentGraph->products().contains(key); }

// The number of the request, or 0 when it is there already.
JSValue jsLoad(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "assets.load", "outside step"});
    const auto key = jsReadString(ctx, argv[0]);
    const auto& node = inst.contentNodes[inst.contentKeys.at(key)];
    if (node.internal) return throwError(ctx, noAsset(inst, key));
    auto& host = *inst.host;
    std::erase(host.leaving, key);
    if (isLoaded(inst, key)) {
        if (node.onDemand) inst.asked.insert(key);  // Also when only something made of it was asked for.
        return JS_NewInt32(ctx, 0);
    }
    if (!host.demand) host.demand = std::make_unique<Demand>(host);
    const auto id = host.nextRequest++;
    host.demand->load(id, key);
    return JS_NewInt64(ctx, std::int64_t(id));
}

JSValue jsUnload(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "assets.unload", "outside step"});
    const auto key = jsReadString(ctx, argv[0]);
    if (!inst.contentNodes[inst.contentKeys.at(key)].onDemand)
        return throwError(ctx, Error{ErrorCode::InvalidValue, key, "is loaded with the game; only what is declared with { onDemand: true } can be unloaded"});
    inst.host->leaving.push_back(key);
    return JS_UNDEFINED;
}

JSValue jsLoaded(JSContext* ctx, JSValueConst, int, JSValueConst* argv) { return JS_NewBool(ctx, isLoaded(instance(ctx), jsReadString(ctx, argv[0]))); }
}  // namespace

void attachAssetNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "assetParts", JS_NewCFunction(ctx, jsParts, "assetParts", 1));
    JS_SetPropertyStr(ctx, native, "loadAsset", JS_NewCFunction(ctx, jsLoad, "loadAsset", 1));
    JS_SetPropertyStr(ctx, native, "unloadAsset", JS_NewCFunction(ctx, jsUnload, "unloadAsset", 1));
    JS_SetPropertyStr(ctx, native, "assetLoaded", JS_NewCFunction(ctx, jsLoaded, "assetLoaded", 1));
}

void emitAssetLoadingDts(std::ostream& out) {
    out << R"(
  export type AssetName = string | ContentNode | BakedSky;
  /** Assets on their way into memory; `progress` is the part of them that is there, from 0 to 1. */
  export type LoadingAssets = Pending<void, "failed"> & { readonly progress: number };
  /**
   * Content that is not in memory all the time: levels, characters that come later, music. Declare it with { onDemand: true }, as in
   *   const boss = defineAsset("boss", asset.model("Art/boss.glb"), { onDemand: true });
   * and bring it in before it is needed. Reading files and running generators with lifetime "load" happen on other processor cores
   * while the game goes on, and what the graphics card needs is ready when the state is "done".
   *   if (!this.boss) this.boss = ctx.assets.load(boss);
   *   else if (this.boss.state === "done") ctx.spawnModel(boss);
   */
  export interface AssetLoading {
    /** With all that the assets are made of; for a scene, with all that it shows. Those that are there are "done" at once. */
    load(assets: AssetName | readonly AssetName[]): LoadingAssets;
    /** Gives the memory back at the end of the step, also that of what the assets alone used. Entities that still show them keep what they
        show until they are gone. Fonts stay. Loading that is under way fails with "cancelled". */
    unload(assets: AssetName | readonly AssetName[]): void;
    /** Whether ctx.mesh, ctx.spawnModel and the like can use it now. */
    loaded(asset: AssetName): boolean;
  }
)";
}
}  // namespace haniya::script
