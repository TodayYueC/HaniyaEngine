#include "Internal.hpp"
#include <algorithm>
#include <set>

namespace haniya::script {
namespace {

std::vector<world::System> buildWorldSystems(Host::Impl& impl, Instance& inst) {
    std::vector<world::System> out;
    out.reserve(inst.systems.size());
    for (std::size_t idx = 0; idx < inst.systems.size(); ++idx) {
        const auto& entry = inst.systems[idx];
        world::System sys;
        sys.name = entry.desc.name;
        sys.phase = entry.desc.phase;
        sys.reads = entry.desc.reads;
        sys.writes = entry.desc.writes;
        sys.after = entry.desc.after;
        sys.before = entry.desc.before;
        sys.run = [&impl, idx](world::StepContext& stepCtx) -> Status {
            auto& active = *impl.active;
            active.resetInterrupt();
            active.stepCtx = &stepCtx;
            active.activeSystem = active.systems[idx].desc.name;
            active.activeModule = active.systems[idx].desc.module;
            active.stepCommands = 0;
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
    if (!stepTx) return;
    if (committed) (void)stepTx->commit();
    else stepTx->rollback();
    stepTx.reset();
}

Host::Host() : impl_(std::make_unique<Impl>()) {}
Host::~Host() = default;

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

    std::set<std::string> candidateComps;
    for (const auto& c : candidate->components) candidateComps.insert(c.name);
    auto known = [&](std::string_view name) {
        return simulation.world().hasComponentName(name) || simulation.hasChannel(name) ||
               candidateComps.contains(std::string(name));
    };
    auto worldSystems = buildWorldSystems(impl, *candidate);
    if (auto err = simulation.checkReplace({}, worldSystems, known)) return *err;

    // Commit pools, systems, and resource transaction atomically.
    std::vector<std::uint32_t> addedTypes;
    for (const auto& c : candidate->components) {
        auto pool = std::make_unique<TypedPool>(c);
        auto t = simulation.world().registerPool(std::move(pool));
        if (auto* err = std::get_if<Error>(&t)) {
            for (auto id : addedTypes) (void)simulation.world().unregisterPool(id);
            return *err;
        }
        const auto typeId = std::get<std::uint32_t>(t);
        addedTypes.push_back(typeId);
        impl.componentTypes[c.name] = typeId;
    }
    impl.active = std::move(candidate);
    if (auto err = simulation.replaceSystems({}, std::move(worldSystems))) {
        impl.active.reset();
        for (auto id : addedTypes) (void)simulation.world().unregisterPool(id);
        impl.componentTypes.clear();
        return *err;
    }
    if (tx) {
        if (auto err = tx->commit()) return *err;
    }
    simulation.observeCommits([&impl](bool ok) { impl.finishStepTx(ok); });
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

    std::vector<std::string> oldSystemNames;
    if (impl.active) {
        for (const auto& s : impl.active->systems) oldSystemNames.push_back(s.desc.name);
    }
    std::set<std::string> candidateComps;
    for (const auto& c : candidate->components) candidateComps.insert(c.name);
    std::set<std::string> oldComps;
    if (impl.active) {
        for (const auto& c : impl.active->components) oldComps.insert(c.name);
    }
    auto known = [&](std::string_view name) {
        const std::string s(name);
        if (candidateComps.contains(s)) return true;
        if (oldComps.contains(s)) return false;
        return sim.world().hasComponentName(name) || sim.hasChannel(name);
    };

    auto worldSystems = buildWorldSystems(impl, *candidate);
    if (auto err = sim.checkReplace(oldSystemNames, worldSystems, known)) return err;

    // Apply pool additions/migrations/removals, then swap systems and commit resources.
    std::map<std::string, std::uint32_t> nextTypes;
    for (const auto& c : candidate->components) {
        auto it = impl.componentTypes.find(c.name);
        if (it != impl.componentTypes.end()) {
            auto* existing = dynamic_cast<TypedPool*>(sim.world().mutablePool(it->second));
            if (existing && existing->desc().fields == c.fields) {
                nextTypes[c.name] = it->second;
            } else {
                auto migrated = std::make_unique<TypedPool>(c);
                if (existing) migrated->migrateFrom(*existing);
                (void)sim.world().unregisterPool(it->second);
                auto t = sim.world().registerPool(std::move(migrated));
                if (auto* err = std::get_if<Error>(&t)) return *err;
                nextTypes[c.name] = std::get<std::uint32_t>(t);
            }
        } else {
            auto t = sim.world().registerPool(std::make_unique<TypedPool>(c));
            if (auto* err = std::get_if<Error>(&t)) return *err;
            nextTypes[c.name] = std::get<std::uint32_t>(t);
        }
    }
    for (const auto& [name, typeId] : impl.componentTypes) {
        if (!nextTypes.contains(name)) (void)sim.world().unregisterPool(typeId);
    }
    impl.componentTypes = std::move(nextTypes);
    impl.active = std::move(candidate);
    if (auto err = sim.replaceSystems(oldSystemNames, std::move(worldSystems))) return err;
    if (tx) {
        if (auto err = tx->commit()) return err;
    }
    ++impl.reloads;
    return {};
}

void Host::setInput(const InputState& input) { impl_->input = input; }
const InputState& Host::input() const noexcept { return impl_->input; }
std::string Host::describe() const { return buildDescribeJson(*impl_); }
std::string Host::generateDts() const { return buildHostDts(*impl_); }
std::string Host::builtinDts() { return buildBuiltinDts(content::Registry::standard()); }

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

std::string Host::log() const { return impl_->active ? impl_->active->log : std::string{}; }
std::size_t Host::reloads() const noexcept { return impl_->reloads; }

}  // namespace haniya::script
