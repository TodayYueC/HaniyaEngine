// ctx.scenes: which scenes are in the world. Scripts say what they want, the content is loaded in the background, and whoever
// runs the game places it between two steps; see Lib/Scenes.js.
#include "Scenes.hpp"
#include "Demand.hpp"
#include <ostream>

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }
JSValue text(JSContext* ctx, const std::string& s) { return JS_NewStringLen(ctx, s.data(), s.size()); }

bool isScene(const Instance& inst, const content::Node& node) {
    if (const auto it = inst.waiting.find(node.key); it != inst.waiting.end()) return it->second.about.places;
    return node.op == "scene.map" || node.op == "scene.file";
}
OpenScene* find(Host::Impl& host, std::uint64_t id) {
    const auto it = std::find_if(host.scenes.begin(), host.scenes.end(), [&](const auto& s) { return s.id == id; });
    return it == host.scenes.end() ? nullptr : &*it;
}
std::uint64_t idOf(JSContext* ctx, JSValueConst v) {
    std::int64_t id = -1;
    JS_ToInt64(ctx, &id, v);
    return std::uint64_t(id);
}
// The one from the start is there as long as something is in it.
bool listed(const Host::Impl& host, const OpenScene& s) {
    if (s.closing || s.state == OpenScene::State::Failed) return false;
    if (s.id || !s.name.empty()) return true;
    const auto& products = host.active->contentGraph ? host.active->contentGraph->products() : std::map<std::string, content::Product>{};
    return std::any_of(products.begin(), products.end(), [](const auto& p) {
        const auto* map = p.second.internal ? nullptr : std::get_if<content::SceneAsset>(p.second.value.get());
        return map && map->automatic;
    });
}
void cancelLoading(Host::Impl& host, OpenScene& scene) {
    for (const auto id : scene.waits) if (host.demand) host.demand->cancel(id);
    scene.waits.clear();
}
void close(Host::Impl& host, OpenScene& scene) {
    if (scene.closing) return;
    scene.closing = true;
    host.scenesTouched.push_back(scene.id);
}

// openScene(content, { position, rotation, scale, parent }, those it replaces or true for all)
JSValue jsOpen(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    auto& host = *inst.host;
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "scenes.open", "outside step"});
    if (!host.services.sceneAt) return throwError(ctx, Error{ErrorCode::Unsupported, "scenes.open", "nothing places scenes here"});
    OpenScene scene;
    scene.name = assetKeyOf(ctx, argv[0]);
    const auto* node = findNodeByKey(inst, scene.name);
    if (!node || node->internal) {
        std::string all;
        for (const auto& n : inst.contentNodes) if (!n.internal && isScene(inst, n)) all += (all.empty() ? "" : ", ") + n.key;
        return throwError(ctx, Error{ErrorCode::MissingInput, "scenes.open", "there is no scene \"" + scene.name + "\"; " + (all.empty() ? "the project has none" : "scenes are " + all)});
    }
    if (!isScene(inst, *node)) return throwError(ctx, Error{ErrorCode::InvalidValue, "scenes.open", scene.name + " is no scene; show models with ctx.spawnModel"});
    auto place = parseTransformJs(ctx, argv[1]);
    if (auto* err = std::get_if<Error>(&place)) return throwError(ctx, *err);
    scene.work.place = std::get<0>(place);
    JSValue parent = JS_GetPropertyStr(ctx, argv[1], "parent");
    if (!JS_IsUndefined(parent) && !JS_IsNull(parent)) {
        auto entity = unpackEntity(ctx, parent, inst.stepCtx->view().id(), "scenes.open.parent");
        JS_FreeValue(ctx, parent);
        if (auto* err = std::get_if<Error>(&entity)) return throwError(ctx, *err);
        scene.work.parent = std::get<0>(entity);
    }
    scene.work.location = callerLocation(ctx);
    scene.id = scene.work.id = host.nextRequest++;
    scene.work.name = scene.name;
    scene.replacesAll = JS_IsBool(argv[2]) && JS_ToBool(ctx, argv[2]);
    if (JS_IsArray(argv[2])) (void)eachElement(ctx, argv[2], [&](std::uint32_t, JSValueConst id) -> Status { scene.replaces.push_back(idOf(ctx, id)); return {}; });
    if (scene.replacesAll)  // Those still on their way would come in later and be the ones that stay.
        for (auto& other : host.scenes) if (other.state == OpenScene::State::Loading || other.state == OpenScene::State::Ready) close(host, other);
    host.scenes.push_back(std::move(scene));
    host.scenesTouched.push_back(host.scenes.back().id);
    loadScene(host, host.scenes.back());
    return JS_NewInt64(ctx, std::int64_t(host.scenes.back().id));
}

JSValue jsClose(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "scenes", "a scene can be closed in a step only"});
    if (auto* scene = find(*inst.host, idOf(ctx, argv[0]))) close(*inst.host, *scene);
    return JS_UNDEFINED;
}

JSValue jsList(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    const auto& host = *instance(ctx).host;
    JSValue out = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& scene : host.scenes)
        if (listed(host, scene)) JS_SetPropertyUint32(ctx, out, count++, JS_NewInt64(ctx, std::int64_t(scene.id)));
    return out;
}
JSValue jsNameOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto* scene = find(*instance(ctx).host, idOf(ctx, argv[0]));
    return text(ctx, scene ? scene->name : std::string{});
}

JSValue jsState(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto* scene = find(*instance(ctx).host, idOf(ctx, argv[0]));
    if (!scene || scene->closing) return JS_NewString(ctx, "closed");
    using State = OpenScene::State;
    return JS_NewString(ctx, scene->state == State::Open ? "open" : scene->state == State::Failed ? "failed" : "loading");
}
JSValue jsProgress(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto* scene = find(*instance(ctx).host, idOf(ctx, argv[0]));
    return JS_NewFloat64(ctx, scene && scene->parts ? 1 - double(scene->waits.size()) / double(scene->parts) : 1);
}
JSValue jsError(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto* scene = find(*instance(ctx).host, idOf(ctx, argv[0]));
    return scene && scene->state == OpenScene::State::Failed ? text(ctx, scene->error) : JS_UNDEFINED;
}
JSValue jsRoot(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto* scene = find(*instance(ctx).host, idOf(ctx, argv[0]));
    return scene && scene->root.valid() && !scene->closing ? packEntity(ctx, scene->root) : JS_UNDEFINED;
}
JSValue jsObject(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    const auto& host = *instance(ctx).host;
    if (!JS_IsString(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, "scene.object", "expected the name of an object, such as \"hall/lamp\""});
    const auto found = host.services.sceneAt(idOf(ctx, argv[0]), jsReadString(ctx, argv[1]));
    return found ? packEntity(ctx, *found) : JS_UNDEFINED;
}
}  // namespace

std::vector<std::string> partsOfScene(const Instance& inst, const std::string& key) {
    std::vector<std::string> out;
    for (const auto i : madeOf(inst, {key})) if (const auto& node = inst.contentNodes[i]; !node.internal && node.onDemand && node.key != key) out.push_back(node.key);
    out.push_back(key);
    return out;
}

void loadScene(Host::Impl& host, OpenScene& scene) {
    auto& inst = *host.active;
    std::erase(host.leaving, scene.name);
    scene.waits.clear();
    scene.parts = 0;
    for (const auto& key : partsOfScene(inst, scene.name)) {  // Each by itself, so that several processor cores have something to do.
        ++scene.parts;
        if (inst.contentGraph && inst.contentGraph->products().contains(key)) continue;
        if (!host.demand) host.demand = std::make_unique<Demand>(host);
        const auto id = host.nextRequest++;
        host.demand->load(id, key);
        scene.waits.insert(id);
    }
    scene.state = scene.waits.empty() ? OpenScene::State::Ready : OpenScene::State::Loading;
}

bool sceneHears(Host::Impl& host, std::uint64_t request, const std::string* failed) {
    const auto it = std::find_if(host.scenes.begin(), host.scenes.end(), [&](const auto& s) { return s.waits.contains(request); });
    if (it == host.scenes.end()) return false;
    it->waits.erase(request);
    if (failed) {
        cancelLoading(host, *it);
        it->state = OpenScene::State::Failed;
        it->error = *failed;
        letGo(*host.active, partsOfScene(*host.active, it->name));
    } else if (it->waits.empty()) {
        it->state = OpenScene::State::Ready;
    }
    return true;
}

std::vector<std::string> sceneRoots(const Host::Impl& host, bool all) {
    std::vector<std::string> out;
    if (!host.services.startScene.empty()) out.push_back(host.services.startScene);
    for (const auto& s : host.scenes)
        if (!s.name.empty() && s.state != OpenScene::State::Failed && (all || s.state != OpenScene::State::Loading)) out.push_back(s.name);
    return out;
}

void settleScenes(Host::Impl& host, bool committed) {
    const auto touched = std::exchange(host.scenesTouched, {});
    if (committed) return;
    for (const auto id : touched) {
        auto* scene = find(host, id);
        if (!scene) continue;
        if (scene->state == OpenScene::State::Open || scene->closing) {
            scene->closing = false;
            continue;
        }
        cancelLoading(host, *scene);
        std::erase_if(host.scenes, [&](const auto& s) { return s.id == id; });
    }
}

std::vector<Host::SceneWork> Host::sceneWork() {
    std::vector<SceneWork> out;
    for (auto& scene : impl_->scenes) {
        const auto before = scene.state;
        if (scene.closing) cancelLoading(*impl_, scene);
        if (scene.closing) out.push_back({.id = scene.id, .name = scene.name, .close = true});
        else if (before == OpenScene::State::Ready) out.push_back(scene.work);
    }
    return out;
}

std::vector<std::uint64_t> Host::sceneOpened(std::uint64_t id, EntityHandle root) {
    auto& scene = *find(*impl_, id);
    scene.state = OpenScene::State::Open;
    scene.root = root;
    std::vector<std::uint64_t> gone;
    for (auto& other : impl_->scenes) {
        const bool named = std::find(scene.replaces.begin(), scene.replaces.end(), other.id) != scene.replaces.end();
        if (other.id != id && other.state == OpenScene::State::Open && !other.closing && (scene.replacesAll || named)) gone.push_back(other.id);
    }
    scene.replaces.clear(), scene.replacesAll = false;
    return gone;
}

void Host::sceneFailed(std::uint64_t id, const Error& error) {
    auto& scene = *find(*impl_, id);
    scene.state = OpenScene::State::Failed;
    scene.error = toSource(impl_->active->maps, (error.path.empty() ? "" : error.path + ": ") + error.message);
    letGo(*impl_->active, partsOfScene(*impl_->active, scene.name));
}

void Host::sceneGone(std::uint64_t id) {
    auto* scene = find(*impl_, id);
    if (!scene) return;
    const auto name = scene->name;
    std::erase_if(impl_->scenes, [&](const auto& s) { return s.id == id; });
    // Tools go on to show and change the scene a project starts with.
    if (!id && impl_->services.packed) impl_->services.startScene.clear();
    if (!name.empty() && findNodeByKey(*impl_->active, name)) letGo(*impl_->active, partsOfScene(*impl_->active, name));
}

std::optional<std::string> Host::startOpen() const {
    const auto* start = find(*impl_, 0);
    return start ? std::optional{start->name} : std::nullopt;
}
std::size_t Host::contentTurn() const noexcept { return impl_->contentTurn; }

std::vector<Host::SceneStatus> Host::openScenes() const {
    std::vector<SceneStatus> out;
    for (const auto& s : impl_->scenes) if (listed(*impl_, s)) out.push_back({s.id, s.name, s.state == OpenScene::State::Open, s.root});
    return out;
}

void leaveOutMissing(Instance& inst) {
    for (auto& node : inst.contentNodes)
        if (node.op == "scene.file") std::erase_if(node.inputs, [&](const auto& key) { return !inst.contentKeys.contains(key); });
}

Status findSceneCycle(const Instance& inst) {
    std::map<std::string_view, int> seen;  // 1 while what it shows is looked at, 2 after that.
    std::vector<std::string_view> chain;
    const std::function<Status(const content::Node&)> look = [&](const content::Node& node) -> Status {
        auto& state = seen[node.key];
        if (state == 2 || !isScene(inst, node)) return {};
        chain.push_back(node.key);
        if (state == 1) {
            std::string way;
            for (auto it = std::find(chain.begin(), chain.end(), node.key); it != chain.end(); ++it) way += (way.empty() ? "" : " -> ") + std::string(*it);
            return Error{ErrorCode::Cycle, node.location, "a scene shows itself: " + way};
        }
        state = 1;
        for (const auto& input : node.inputs) if (const auto* next = findNodeByKey(inst, input)) if (auto err = look(*next)) return err;
        seen[node.key] = 2;
        chain.pop_back();
        return {};
    };
    for (const auto& node : inst.contentNodes) if (auto err = look(node)) return err;
    return {};
}

void attachScenesNatives(JSContext* ctx, JSValue native) {
    const auto add = [&](const char* name, JSCFunction* fn, int length) { JS_SetPropertyStr(ctx, native, name, JS_NewCFunction(ctx, fn, name, length)); };
    add("openScene", jsOpen, 3);
    add("closeScene", jsClose, 1);
    add("sceneIds", jsList, 0);
    add("sceneName", jsNameOf, 1);
    add("sceneState", jsState, 1);
    add("sceneProgress", jsProgress, 1);
    add("sceneError", jsError, 1);
    add("sceneRoot", jsRoot, 1);
    add("sceneObjectAt", jsObject, 2);
}

void emitScenesDts(std::ostream& out) {
    out << R"(
  export interface OpenSceneOptions {
    position?: ReadonlyVec3; rotation?: ReadonlyVec4; scale?: ReadonlyVec3 | number;
    parent?: EntityId;
    /** These go in the same moment as the new scene comes, so no picture is without one. "all" also stops loading what was asked for before.
        If the new scene fails, they stay. */
    replace?: OpenScene | readonly OpenScene[] | "all";
  }
  export interface OpenScene {
    /** Of the scene file, or the key of defineScene. */
    readonly name: string;
    /** "loading" until its content is there, then "open". The objects are in the world from the step on that sees "open". */
    readonly state: "loading" | "open" | "failed" | "closed";
    /** The part of its content that is there, from 0 to 1. */
    readonly progress: number;
    /** What went wrong when the state is "failed". */
    readonly error: { readonly message: string } | undefined;
    /** What its objects hang on. Spawn with it as parent what should go with the scene. Undefined for the scene the game started with, whose
        objects hang on nothing, and as long as it is not open. */
    readonly root: EntityId | undefined;
    /** An object by its name behind those of the objects it hangs on, and on into the scenes and models that they show: "hall/lamp/bulb". */
    object(path: string): EntityId | undefined;
    /** Destroys what still hangs where the scene put it, and frees content that nothing else needs. */
    close(): void;
  }
  /**
   * Scenes in the world: files of the project by the name project.haniya gives them, and what defineScene returned. Everything in a scene is
   * loaded on other processor cores while the game goes on. One scene can be open several times.
   *   this.next = ctx.scenes.open("dungeon", { replace: "all" });   // Later: this.next.state === "open"
   * Declare maps that are not there from the start with { place: false }, and with { onDemand: true } to have them in memory only while open.
   * To put many small scenes into the world, such as enemies or rooms, spawn them with ctx.spawnModel or show them as model: of other scenes.
   */
  export interface Scenes {
    open(scene: string | ContentNode, options?: OpenSceneOptions): OpenScene;
    /** Those that are open or loading, the oldest first. */
    readonly all: readonly OpenScene[];
  }
)";
}
}  // namespace haniya::script
