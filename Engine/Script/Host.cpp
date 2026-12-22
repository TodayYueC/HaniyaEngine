#include "Internal.hpp"
#include <algorithm>
#include <set>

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
            active.stepCtx = &stepCtx;
            active.activePhase = active.systems[idx].desc.phase;
            active.activeSystem = active.systems[idx].desc.name;
            active.activeModule = active.systems[idx].desc.module;
            active.stepCommandBytes = 0;
            active.pendingBase = active.nextPendingToken;
            active.pendingSpawns.clear();
            JSValue ctxObj = buildStepContext(active.ctx, active);
            JSValue ret = JS_Call(active.ctx, active.systems[idx].fn, JS_UNDEFINED, 1, &ctxObj);
            JS_FreeValue(active.ctx, ctxObj);
            active.stepCtx = nullptr;
            active.pendingSpawns.clear();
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

Result<std::unique_ptr<Instance>> compileCandidate(Host::Impl& impl, std::vector<Source> sources, std::string entry) {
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
    }
    if (auto err = initRuntime(*inst, impl.budget)) return *err;
    if (auto err = evalEntryModule(*inst)) return *err;
    inst->registering = false;
    return inst;
}

}  // namespace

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
    if (committed) {
        textureJobs.insert(textureJobs.end(), std::make_move_iterator(stepTextureJobs.begin()), std::make_move_iterator(stepTextureJobs.end()));
        sweepResources();
    }
    stepTextureJobs.clear();
}

std::vector<TextureJob> Host::drainTextureJobs() { return std::exchange(impl_->textureJobs, {}); }

Host::Host() : impl_(std::make_unique<Impl>()) {}
Host::~Host() {
    if (impl_) {
        *impl_->alive = false;
        impl_->finishStepTx(false);
    }
}

Result<std::unique_ptr<Host>> Host::load(Simulation& simulation, std::vector<Source> sources,
                                         std::string entry, Budget budget, Services services) {
    auto host = std::unique_ptr<Host>(new Host());
    auto& impl = *host->impl_;
    impl.simulation = &simulation;
    impl.budget = budget;
    impl.services = std::move(services);
    impl.registry = content::Registry::standard();
    if (impl.services.registerOperators) {
        if (auto err = impl.services.registerOperators(impl.registry)) return *err;
    }

    auto candRes = compileCandidate(impl, std::move(sources), std::move(entry));
    if (auto* err = std::get_if<Error>(&candRes)) return *err;
    auto candidate = std::get<std::unique_ptr<Instance>>(std::move(candRes));

    std::optional<render::Resources::Transaction> tx;
    if (impl.services.resources) tx.emplace(impl.services.resources->begin());
    if (auto err = evaluateAndUploadContent(*candidate, tx ? &*tx : nullptr, nullptr)) return *err;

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
    auto worldSystems = buildWorldSystems(impl, *candidate);
    if (auto err = simulation.replaceSystems({}, std::move(worldSystems), known)) return *err;

    // Commit pools and resources (all fallible checks passed above).
    for (const auto& c : candidate->components) {
        auto t = simulation.world().registerPool(std::make_unique<TypedPool>(c));
        if (auto* err = std::get_if<Error>(&t)) return *err;
        impl.componentTypes[c.name] = std::get<std::uint32_t>(t);
    }
    if (tx) (void)tx->commit();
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
    const auto* prevAssets = impl.active ? &impl.active->uploadedAssets : nullptr;
    if (auto err = evaluateAndUploadContent(*candidate, tx ? &*tx : nullptr, prevAssets)) return err;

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
    auto known = [&](std::string_view name) {
        const std::string s(name);
        if (candidateComps.contains(s)) return true;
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
    if (auto err = sim.replaceSystems(oldSystemNames, std::move(worldSystems), known)) return err;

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

    auto oldActive = std::move(impl.active);
    impl.componentTypes = std::move(nextTypes);
    impl.active = std::move(candidate);
    ++impl.reloads;
    if (impl.services.resources && oldActive) {
        releaseUnusedAssets(*impl.services.resources, oldActive->uploadedAssets, impl.active->uploadedAssets);
        impl.sweepResources();
    }
    return {};
}

void Host::setInput(const InputState& input) { impl_->input = input; }
const InputState& Host::input() const noexcept { return impl_->input; }
std::string Host::describe() const { return buildDescribeJson(*impl_); }
std::string Host::generateDts() const { return buildHostDts(*impl_); }
std::string Host::builtinDts() { return buildBuiltinDts(content::Registry::standard()); }
std::string Host::generateDtsFor(const content::Registry& registry, const Services& services) {
    return buildDtsFor(registry, services);
}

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
    if (impl_->active) {
        for (const auto& s : impl_->active->sources) {
            base::Hasher h;
            h.text(s.text);
            out.push_back({"module", s.path, base::hex(h.value())});
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Result<ColumnView> Host::columnOf(world::StepContext& step, std::string_view component,
                                  std::string_view field, bool write) {
    const auto typeOpt = step.view().typeNamed(component);
    if (!typeOpt) return Error{ErrorCode::MissingComponent, std::string(component), "component not registered in world"};
    auto* basePool = write ? step.writePool(*typeOpt) : const_cast<world::detail::PoolBase*>(step.readPool(*typeOpt));
    if (step.violation()) return *step.violation();
    auto* typed = dynamic_cast<TypedPool*>(basePool);
    if (!typed) return Error{ErrorCode::Unsupported, std::string(component), "component is not a typed column pool"};
    const auto& fields = typed->desc().fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name != field) continue;
        switch (fields[i].kind) {
        case FieldKind::F32: case FieldKind::Vec2: case FieldKind::Vec3: case FieldKind::Vec4: {
            auto& v = typed->f32Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::F32};
        }
        case FieldKind::F64: {
            auto& v = typed->f64Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::F64};
        }
        case FieldKind::I32: {
            auto& v = typed->i32Col(i);
            return ColumnView{v.data(), v.size(), NativeDType::I32};
        }
        case FieldKind::Bool: {
            auto& v = typed->boolCol(i);
            return ColumnView{v.data(), v.size(), NativeDType::U8};
        }
        case FieldKind::Entity: {
            auto& v = typed->entityCol(i);
            return ColumnView{v.data(), v.size(), NativeDType::U64};
        }
        case FieldKind::String:
            return Error{ErrorCode::Unsupported, std::string(component) + "." + std::string(field),
                         "string columns are not exposed as raw native buffers"};
        }
    }
    return Error{ErrorCode::MissingInput, std::string(component) + "." + std::string(field), "field not found"};
}

std::string Host::log() const { return impl_->active ? impl_->active->log : std::string{}; }
std::size_t Host::reloads() const noexcept { return impl_->reloads; }

}  // namespace haniya::script
