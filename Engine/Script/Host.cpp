#include "Events.hpp"
#include "Demand.hpp"
#include "Scenes.hpp"
#include <haniya/content/Bake.hpp>
#include <algorithm>
#include <set>
#include <utility>

namespace haniya::script {
namespace {

std::vector<world::System> buildWorldSystems(Host::Impl& impl, Instance& inst) {
    std::vector<world::System> out;
    out.reserve(inst.systems.size());
    auto alive = impl.alive;
    Host::Impl* implPtr = &impl;
    for (std::size_t idx = 0; idx < inst.systems.size(); ++idx) {
        const auto& entry = inst.systems[idx];
        world::System sys;
        sys.name = entry.desc.name;
        sys.phase = entry.desc.phase;
        sys.reads = entry.desc.reads;
        sys.writes = entry.desc.writes;
        sys.after = entry.desc.after;
        sys.before = entry.desc.before;
        sys.run = [alive, implPtr, idx](world::StepContext& stepCtx) -> Status {
            if (!*alive || !implPtr->active)
                return Error{ErrorCode::Locked, "script", "script host has been destroyed"};
            auto& active = *implPtr->active;
            active.resetInterrupt();
            const auto& desc = active.systems[idx].desc;
            active.enter(stepCtx, desc.phase, desc.name, desc.module);
            JSValue ctxObj = buildStepContext(active.ctx, active);
            JSValue ret = JS_Call(active.ctx, active.systems[idx].fn, JS_UNDEFINED, 1, &ctxObj);
            JS_FreeValue(active.ctx, ctxObj);
            active.stepCtx = nullptr;
            if (JS_IsException(ret)) {
                return formatException(active.ctx, active, active.systems[idx].desc.module);
            }
            JS_FreeValue(active.ctx, ret);
            if (stepCtx.violation()) return *stepCtx.violation();
            return {};
        };
        out.push_back(std::move(sys));
    }
    return out;
}

}  // namespace

Result<std::unique_ptr<Instance>> prepareInstance(Host::Impl& impl, std::vector<Source> sources, std::string entry) {
    if (sources.empty())
        return Error{ErrorCode::MissingInput, "script", "at least one JS module source is required"};
    if (entry.empty()) entry = sources.front().path;
    auto inst = std::make_unique<Instance>();
    inst->host = &impl;
    inst->entry = std::move(entry);
    inst->sources = std::move(sources);
    for (const auto& s : inst->sources) {
        if (s.path.empty()) return Error{ErrorCode::InvalidValue, "script", "module path is empty"};
        if (!inst->sourceMap.emplace(s.path, s.text).second)
            return Error{ErrorCode::Conflict, s.path, "duplicate module path"};
        if (s.map.empty()) continue;
        auto map = SourceMap::parse(s.map, s.path);
        if (auto* err = std::get_if<Error>(&map)) return *err;
        inst->maps.emplace(s.path, std::get<SourceMap>(std::move(map)));
    }
    if (impl.services.opening) inst->stop = &impl.services.opening->stop;
    if (auto err = initRuntime(*inst, impl.budget)) return *err;
    if (impl.services.packed) knowPacked(*inst, *impl.services.packed);
    return inst;
}

namespace {
Result<std::unique_ptr<Instance>> compileCandidate(Host::Impl& impl, std::vector<Source> sources, std::string entry) {
    auto prepared = prepareInstance(impl, std::move(sources), std::move(entry));
    if (auto* err = std::get_if<Error>(&prepared)) return *err;
    auto inst = std::get<0>(std::move(prepared));
    inst->defers = true;
    seedChance(*inst, "game", impl.reloads);
    std::unique_ptr<BuildRun> watch;
    if (impl.services.loading) {
        auto begun = impl.services.loading->begin(*inst);
        if (auto* err = std::get_if<Error>(&begun)) return *err;
        watch = std::get<0>(std::move(begun));
        inst->build = watch.get();
    }
    if (auto err = evalModule(*inst, inst->entry)) return *err;
    if (impl.services.tests)
        for (const auto& s : inst->sources)
            if (s.path.ends_with(".test.js"))
                if (auto err = evalModule(*inst, s.path)) return *err;
    for (const auto& node : impl.services.content) {
        if (const auto* other = findNodeByKey(*inst, node.key))
            return Error{ErrorCode::Conflict, node.location, node.op == "scene.file" ? "the scene is called " + node.key + ", and so is content at " + other->location + "; give the scene another \"name\" in project.haniya"
                                                                                     : "the modules declare the content " + node.key + " too"};
        inst->contentKeys.emplace(node.key, inst->contentNodes.size());
        inst->contentNodes.push_back(node);
    }
    leaveOutMissing(*inst);
    settleOnDemand(*inst);
    if (impl.active)  // What the game has asked for stays.
        for (const auto& asset : impl.active->asked)
            if (const auto* node = findNodeByKey(*inst, asset); node && node->onDemand) inst->asked.insert(asset);
    auto roots = startRoots(*inst);
    roots.insert(roots.end(), inst->asked.begin(), inst->asked.end());
    for (auto& scene : sceneRoots(impl, false)) roots.push_back(std::move(scene));
    if (auto err = runWaiting(*inst, roots)) return *err;
    if (auto err = findSceneCycle(*inst)) return *err;
    inst->registering = false;
    if (auto err = findBakedShaders(*inst)) return *err;
    if (watch) watch->loaded();
    inst->build = nullptr;
    watch.reset();
    releaseClocks(*inst);
    return inst;
}

void addWork(Host::ContentWork& work, const Instance& inst) {
    for (std::size_t i = 0; i < 3; ++i) {
        work.generators[i] += inst.generatorCalls[i];
        if (inst.contentGraph) work.evaluated[i] += inst.contentGraph->evaluatedByLifetime(content::Lifetime(i));
    }
    work.packed = inst.contentGraph ? inst.contentGraph->provided() : 0;
}

}  // namespace

Status Host::moveHere() { return moveToThisThread(*impl_->active, impl_->budget); }

const Host::ContentWork& Host::contentWork() const noexcept { return impl_->work; }

void Instance::enter(world::StepContext& step, world::Phase phase, const std::string& system, const std::string& module) {
    stepCtx = &step;
    ++turn;
    host->rays.look();
    activePhase = phase;
    activeSystem = system;
    activeModule = module;
    stepCommandBytes = 0;
    if (spawnTick != step.tick().value) {
        spawned.clear();
        spawnTick = step.tick().value;
    }
}

render::Resources::Transaction* Host::Impl::ensureStepTx() {
    if (!services.resources) return nullptr;
    if (!stepTx) stepTx.emplace(services.resources->begin());
    return &*stepTx;
}

void Host::Impl::finishStepTx(bool committed) {
    if (stepTx) {
        if (committed) (void)stepTx->commit();
        else stepTx->rollback();
        stepTx.reset();
    }
    settleScenes(*this, committed);
    if (committed) {
        for (const auto& asset : leaving) active->asked.erase(asset);
        if (!leaving.empty()) letGo(*active, std::exchange(leaving, {}));
        textureJobs.insert(textureJobs.end(), std::make_move_iterator(stepTextureJobs.begin()), std::make_move_iterator(stepTextureJobs.end()));
        sweepResources();
    }
    stepTextureJobs.clear();
    leaving.clear();
}

std::vector<TextureJob> Host::drainTextureJobs() { return std::exchange(impl_->textureJobs, {}); }

Host::Impl::Impl() = default;
Host::Impl::~Impl() = default;
Host::Host() : impl_(std::make_unique<Impl>()) {}
Host::~Host() {
    if (impl_) {
        *impl_->alive = false;
        impl_->demand.reset();
        impl_->tasks.reset();
        impl_->finishStepTx(false);
    }
}

Result<std::unique_ptr<Host>> Host::load(Simulation& simulation, std::vector<Source> sources,
                                         std::string entry, Budget budget, Services services) {
    auto host = std::unique_ptr<Host>(new Host());
    auto& impl = *host->impl_;
    impl.simulation = &simulation;
    impl.sessionSeed = simulation.seed();
    impl.budget = budget;
    impl.services = std::move(services);
    if (impl.services.packed)
        for (const auto& each : *impl.services.packed) impl.packedByKey.emplace(each.node.key, &each);
    impl.registry = content::Registry::standard();
    if (impl.services.registerOperators) {
        if (auto err = impl.services.registerOperators(impl.registry)) return *err;
    }

    if (!impl.registry.operators().contains("scene.map"))
        if (auto err = content::addSceneContent(impl.registry)) return *err;
    if (!impl.registry.operators().contains("bake.image"))
        if (auto err = content::addBakeContent(impl.registry)) return *err;

    impl.scenes.push_back({.name = impl.services.startScene, .state = OpenScene::State::Open});
    auto candRes = compileCandidate(impl, std::move(sources), std::move(entry));
    if (auto* err = std::get_if<Error>(&candRes)) return *err;
    auto candidate = std::get<std::unique_ptr<Instance>>(std::move(candRes));

    std::optional<render::Resources::Transaction> tx;
    if (impl.services.resources) tx.emplace(impl.services.resources->begin());
    if (auto err = evaluateAndUploadContent(*candidate, tx ? &*tx : nullptr, nullptr)) return *err;
    auto fonts = prepareFonts(*candidate, nullptr);
    if (auto* err = std::get_if<Error>(&fonts)) return *err;
    if (auto err = compileShaders(impl.services, *candidate, nullptr)) return *err;

    if (auto err = simulation.world().checkStructural("load")) return *err;
    std::set<std::string> candidateComps;
    for (const auto& c : candidate->components) {
        if (simulation.world().hasComponentName(c.name))
            return Error{ErrorCode::DuplicateComponent, c.name, "component name already registered in world"};
        candidateComps.insert(c.name);
    }
    auto known = [&](std::string_view name) {
        return simulation.world().hasComponentName(name) || simulation.hasChannel(name) ||
               candidateComps.contains(std::string(name));
    };
    auto events = prepareEvents(simulation, candidate->events, {});
    if (auto* err = std::get_if<Error>(&events)) return *err;
    auto worldSystems = buildWorldSystems(impl, *candidate);
    if (auto err = simulation.replaceSystems({}, std::move(worldSystems), known)) {
        undoEvents(simulation, std::get<EventChanges>(events));
        return *err;
    }
    impl.ownEvents = std::move(std::get<EventChanges>(events).own);

    // Commit pools and resources (all fallible checks passed above).
    for (const auto& c : candidate->components) {
        auto t = simulation.world().registerPool(std::make_unique<TypedPool>(c));
        if (auto* err = std::get_if<Error>(&t)) return *err;
        impl.componentTypes[c.name] = std::get<std::uint32_t>(t);
    }
    if (tx) (void)tx->commit();
    for (const auto& publish : std::get<0>(fonts)) publish();
    publishSounds(*candidate, nullptr);
    tellLosses(*candidate, nullptr);
    addWork(impl.work, *candidate);
    impl.active = std::move(candidate);
    auto alive = impl.alive;
    Host::Impl* implPtr = &impl;
    simulation.observeCommits([alive, implPtr](bool ok) {
        if (*alive) implPtr->finishStepTx(ok);
    });
    impl.observerInstalled = true;
    return host;
}

Status Host::reload(std::vector<Source> sources, std::string entry) {
    auto& impl = *impl_;
    auto& sim = *impl.simulation;
    if (entry.empty() && impl.active) entry = impl.active->entry;

    auto candRes = compileCandidate(impl, std::move(sources), std::move(entry));
    if (auto* err = std::get_if<Error>(&candRes)) return *err;
    auto candidate = std::get<std::unique_ptr<Instance>>(std::move(candRes));

    std::optional<render::Resources::Transaction> tx;
    if (impl.services.resources) tx.emplace(impl.services.resources->begin());
    if (auto err = evaluateAndUploadContent(*candidate, tx ? &*tx : nullptr, impl.active.get())) return err;
    auto fonts = prepareFonts(*candidate, impl.active.get());
    if (auto* err = std::get_if<Error>(&fonts)) return *err;
    if (auto err = compileShaders(impl.services, *candidate, impl.active.get())) return err;

    if (auto err = sim.world().checkStructural("reload")) return err;

    std::vector<std::string> oldSystemNames;
    if (impl.active) {
        for (const auto& s : impl.active->systems) oldSystemNames.push_back(s.desc.name);
    }
    std::set<std::string> candidateComps, oldComps;
    for (const auto& c : candidate->components) {
        if (!impl.componentTypes.contains(c.name) && sim.world().hasComponentName(c.name))
            return Error{ErrorCode::DuplicateComponent, c.name, "component collides with an existing non-script component"};
        candidateComps.insert(c.name);
    }
    if (impl.active) {
        for (const auto& c : impl.active->components) oldComps.insert(c.name);
    }
    auto events = prepareEvents(sim, candidate->events, impl.ownEvents);
    if (auto* err = std::get_if<Error>(&events)) return *err;
    auto& changes = std::get<EventChanges>(events);
    auto known = [&](std::string_view name) {
        const std::string s(name);
        if (candidateComps.contains(s)) return true;
        if (changes.removed.contains(s)) return false;
        if (oldComps.contains(s)) return false;
        return sim.world().hasComponentName(name) || sim.hasChannel(name);
    };

    // Pre-build migrated and newly added pools before mutating World or Simulation.
    struct PendingPool {
        std::string name;
        std::optional<std::uint32_t> replaceOldId;
        std::unique_ptr<TypedPool> pool;
    };
    std::map<std::string, std::uint32_t> nextTypes;
    std::vector<PendingPool> pendingPools;
    for (const auto& c : candidate->components) {
        auto it = impl.componentTypes.find(c.name);
        if (it != impl.componentTypes.end()) {
            auto* existing = dynamic_cast<TypedPool*>(sim.world().mutablePool(it->second));
            if (existing && existing->desc().fields == c.fields) {
                nextTypes[c.name] = it->second;
            } else {
                auto migrated = std::make_unique<TypedPool>(c);
                if (existing) migrated->migrateFrom(*existing);
                pendingPools.push_back({c.name, it->second, std::move(migrated)});
            }
        } else {
            pendingPools.push_back({c.name, std::nullopt, std::make_unique<TypedPool>(c)});
        }
    }

    auto worldSystems = buildWorldSystems(impl, *candidate);
    if (auto err = sim.replaceSystems(oldSystemNames, std::move(worldSystems), known)) {
        undoEvents(sim, changes);
        return err;
    }
    applyEvents(sim, changes);
    impl.ownEvents = std::move(changes.own);

    // Non-failing commit point: swap pools, commit resource tx, switch active VM, release unused assets.
    for (auto& pp : pendingPools) {
        if (pp.replaceOldId) (void)sim.world().unregisterPool(*pp.replaceOldId);
        auto t = sim.world().registerPool(std::move(pp.pool));
        if (auto* err = std::get_if<Error>(&t)) return *err;
        nextTypes[pp.name] = std::get<std::uint32_t>(t);
    }
    for (const auto& [name, typeId] : impl.componentTypes) {
        if (!nextTypes.contains(name)) (void)sim.world().unregisterPool(typeId);
    }
    if (tx) (void)tx->commit();
    for (const auto& publish : std::get<0>(fonts)) publish();
    publishSounds(*candidate, impl.active.get());
    tellLosses(*candidate, impl.active.get());

    impl.demand.reset();
    impl.tasks.reset();  // They run the modules as they were, for those that are gone.
    auto oldActive = std::move(impl.active);
    if (oldActive && impl.services.cancel)
        for (const auto& [id, link] : oldActive->openLinks) impl.services.cancel(id);
    if (oldActive && impl.services.feedSound)
        for (const auto id : oldActive->madeSounds) impl.services.feedSound({id, SoundFeed::Kind::Release});
    impl.componentTypes = std::move(nextTypes);
    addWork(impl.work, *candidate);
    impl.active = std::move(candidate);
    ++impl.reloads;
    ++impl.contentTurn;
    if (impl.services.resources && oldActive) {
        releaseUnusedAssets(*impl.services.resources, oldActive->uploadedAssets, impl.active->uploadedAssets);
        impl.sweepResources();
    }
    for (auto& scene : impl.scenes) {  // What they were waiting for went with the old modules.
        if (scene.state != OpenScene::State::Loading || scene.closing) continue;
        if (findNodeByKey(*impl.active, scene.name)) loadScene(impl, scene);
        else scene.waits.clear(), scene.state = OpenScene::State::Failed, scene.error = "the project has no scene " + scene.name + " any more";
    }
    return {};
}

void Host::setInput(const InputState& input) {
    impl_->input = input;
    if (auto* inst = impl_->active.get()) JS_FreeValue(inst->ctx, std::exchange(inst->inputObject, JS_UNDEFINED));
}
std::size_t Host::scriptBytes() const noexcept { return impl_->active ? impl_->active->memory.used : 0; }
std::vector<SystemDesc> Host::systems() const {
    std::vector<SystemDesc> out;
    if (impl_->active)
        for (const auto& s : impl_->active->systems) out.push_back(s.desc);
    return out;
}
const InputState& Host::input() const noexcept { return impl_->input; }
std::string Host::describe() const { return buildDescribeJson(*impl_, compiled()); }
std::string Host::generateDts() const { return buildHostDts(*impl_); }
std::string Host::builtinDts() { return buildBuiltinDts(content::Registry::standard()); }
std::string Host::generateDtsFor(const content::Registry& registry, const Services& services) {
    return buildDtsFor(registry, services);
}

std::optional<Host::Model> Host::model(const std::string& key) const {
    const auto* inst = impl_->active.get();
    if (!inst || !inst->contentGraph) return {};
    const auto uploaded = inst->uploadedAssets.find(key);
    if (uploaded == inst->uploadedAssets.end()) return {};
    const auto& value = inst->contentGraph->products().at(key).value;
    const auto* model = std::get_if<content::ModelAsset>(value.get());
    if (!model) return {};
    return Model{value, model, uploaded->second.meshes, uploaded->second.materials};
}

std::uint64_t Host::contentVersion(const std::string& key) const {
    const auto* inst = impl_->active.get();
    const auto product = inst && inst->contentGraph ? inst->contentGraph->products().find(key) : decltype(inst->contentGraph->products().end()){};
    return !inst || !inst->contentGraph || product == inst->contentGraph->products().end() ? 0 : product->second.fingerprint;
}
const render::Resources* Host::resources() const noexcept { return impl_->services.resources; }
bool Host::declares(const std::string& key) const {
    const auto* node = impl_->active ? findNodeByKey(*impl_->active, key) : nullptr;
    return node && !node->internal;
}
std::shared_ptr<const content::Value> Host::content(const std::string& key) const {
    const auto* inst = impl_->active.get();
    if (!inst || !inst->contentGraph) return {};
    const auto product = inst->contentGraph->products().find(key);
    return product == inst->contentGraph->products().end() ? nullptr : product->second.value;
}

namespace {
template<class T> std::optional<Host::Made> madeFrom(const Instance* inst, T handle, std::vector<T> UploadedAsset::*list) {
    if (!inst || !inst->contentGraph) return {};
    for (const auto& [key, asset] : inst->uploadedAssets) {
        const auto& all = asset.*list;
        const auto it = std::find(all.begin(), all.end(), handle);
        if (it != all.end()) return Host::Made{key, std::size_t(it - all.begin()), inst->contentGraph->products().at(key).value};
    }
    return {};
}
}  // namespace
std::optional<Host::Made> Host::sourceOf(render::MeshHandle handle) const { return madeFrom(impl_->active.get(), handle, &UploadedAsset::meshes); }
std::optional<Host::Made> Host::sourceOf(render::MaterialHandle handle) const { return madeFrom(impl_->active.get(), handle, &UploadedAsset::materials); }

const ComponentDesc* Host::component(std::string_view name) const {
    if (!impl_->active) return nullptr;
    auto it = impl_->active->componentByName.find(std::string(name));
    return it == impl_->active->componentByName.end() ? nullptr : &impl_->active->components[it->second];
}

std::map<std::string, double> Host::metrics() const {
    return impl_->active ? impl_->active->metrics : std::map<std::string, double>{};
}

std::vector<world::Binding> Host::bindings() const {
    std::vector<world::Binding> out = impl_->assetBindings;
    out.insert(out.end(), impl_->services.extraBindings.begin(), impl_->services.extraBindings.end());
    if (!impl_->active) return out;
    std::map<std::string, std::string> modules;
    for (const auto& s : impl_->active->sources) modules.emplace(s.path, base::hex(base::Hasher{}.text(s.text).value()));
    // As long as the modules are those of the build, the game is the project it was built from.
    const auto& stripped = impl_->services.stripped;
    const auto same = [&](const auto& s) { const auto it = modules.find(s.path); return s.text.empty() ? it == modules.end() : it != modules.end() && it->second == s.text; };
    if (!stripped.empty() && std::all_of(stripped.begin(), stripped.end(), same))
        for (const auto& s : stripped) modules[s.path] = s.original;
    for (const auto& [path, digest] : modules) out.push_back({"module", path, digest});
    std::sort(out.begin(), out.end());
    return out;
}

std::string Host::log() const { return impl_->active ? impl_->active->log : std::string{}; }
std::size_t Host::reloads() const noexcept { return impl_->reloads; }

}  // namespace haniya::script
