#include <haniya/world/Simulation.hpp>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <cmath>

namespace haniya::world {
namespace {
std::atomic<std::uint64_t> nextGroup{1};
constexpr std::uint64_t pendingBit = 1ull << 63;

std::string join(const std::vector<std::string>& names, std::string_view separator) {
    std::string result;
    for (const auto& name : names) {
        if (!result.empty()) result += separator;
        result += name;
    }
    return result;
}
}

std::string_view phaseName(Phase phase) noexcept {
    switch (phase) {
    case Phase::Begin: return "begin";
    case Phase::PreGame: return "pregame";
    case Phase::Physics: return "physics";
    case Phase::PostGame: return "postgame";
    case Phase::Publish: return "publish";
    }
    return "unknown";
}

Status StepContext::deny(std::string_view name, bool write) {
    if (write && entry_.readsAll)
        return violation_ = Error{ErrorCode::Locked, entry_.system.name, "can look at the world but not change it: write of " + std::string(name)};
    Error error{ErrorCode::Undeclared, std::string(name),
                std::string(write ? "write" : "read") + " of " + std::string(name) + " is not declared by system " +
                    entry_.system.name};
    if (!violation_) violation_ = error;
    return error;
}

Simulation::Simulation(World& world, double dt) : world_(world), dt_(dt) {}

Status Simulation::seed(std::uint64_t value) {
    if (tick_.value != 0 || stepping_) return Error{ErrorCode::Locked, "simulation.seed", "seed before the first step"};
    seed_ = value;
    randoms_.clear();
    return {};
}

Random& Simulation::stream(const std::string& system, std::string_view name) {
    std::string key = system;
    if (!name.empty()) key.append("/").append(name);
    auto it = randoms_.find(key);
    if (it == randoms_.end()) it = randoms_.emplace(key, Random(seed_, key)).first;
    return it->second;
}

std::vector<Simulation::Queued> Simulation::queuedEvents() const {
    std::vector<Queued> out;
    eachChannel([&](const detail::ChannelBase& c) { out.push_back({c.name(), c.queued(), c.fingerprint()}); });
    std::sort(out.begin(), out.end(), [](const Queued& a, const Queued& b) { return a.name < b.name; });
    return out;
}

detail::ChannelBase* Simulation::channelNamed(std::string_view name) const {
    detail::ChannelBase* found = nullptr;
    eachChannel([&](detail::ChannelBase& c) { if (c.name() == name) found = &c; });
    return found;
}

Status Simulation::checkChannel(const detail::ChannelBase& channel) const {
    if (channel.name().empty()) return Error{ErrorCode::InvalidValue, "events", "event name is empty"};
    if (isEvent(channel.name()) || world_.hasComponentName(channel.name()))
        return Error{ErrorCode::DuplicateComponent, channel.name(), "name already used by a component or event"};
    return {};
}

Status Simulation::placeChannel(std::uint32_t type, std::unique_ptr<detail::ChannelBase> channel) {
    if (started_) return Error{ErrorCode::Locked, "events", "register events before start"};
    if (type < channels_.size() && channels_[type])
        return Error{ErrorCode::DuplicateComponent, channel->name(), "event type already registered as " + channels_[type]->name()};
    if (auto error = checkChannel(*channel)) return error;
    if (channels_.size() <= type) channels_.resize(std::size_t(type) + 1);
    channels_[type] = std::move(channel);
    return {};
}

Status Simulation::addChannel(std::unique_ptr<detail::ChannelBase> channel) {
    if (stepping_) return Error{ErrorCode::Locked, channel->name(), "events cannot be added during a step"};
    if (auto error = checkChannel(*channel)) return error;
    named_.push_back(std::move(channel));
    return {};
}

void Simulation::removeChannel(std::string_view name) {
    std::erase_if(named_, [&](const auto& channel) { return channel->name() == name; });
}

bool Simulation::isEvent(std::string_view name) const { return channelNamed(name) != nullptr; }

Status Simulation::addSystem(System system) {
    if (started_) return Error{ErrorCode::Locked, "systems", "add systems before start; use replaceSystems between steps"};
    if (system.name.empty()) return Error{ErrorCode::InvalidValue, "systems", "system name is empty"};
    if (!system.run) return Error{ErrorCode::InvalidValue, "systems." + system.name, "system has no run function"};
    for (const auto& entry : systems_)
        if (entry.system.name == system.name)
            return Error{ErrorCode::Conflict, "systems." + system.name, "system name already registered"};
    Entry entry{std::move(system), {}, {}};
    entry.reads.insert(entry.system.reads.begin(), entry.system.reads.end());
    entry.writes.insert(entry.system.writes.begin(), entry.system.writes.end());
    systems_.push_back(std::move(entry));
    return {};
}

Status Simulation::addSystems(std::vector<System> systems) {
    if (started_) return Error{ErrorCode::Locked, "systems", "add systems before start; use replaceSystems between steps"};
    std::set<std::string_view> seen;
    for (const auto& system : systems) {
        if (system.name.empty()) return Error{ErrorCode::InvalidValue, "systems", "system name is empty"};
        if (!system.run) return Error{ErrorCode::InvalidValue, "systems." + system.name, "system has no run function"};
        if (!seen.insert(system.name).second)
            return Error{ErrorCode::Conflict, "systems." + system.name, "duplicate system name in batch"};
        for (const auto& entry : systems_)
            if (entry.system.name == system.name)
                return Error{ErrorCode::Conflict, "systems." + system.name, "system name already registered"};
    }
    for (auto& system : systems) {
        Entry entry{std::move(system), {}, {}};
        entry.reads.insert(entry.system.reads.begin(), entry.system.reads.end());
        entry.writes.insert(entry.system.writes.begin(), entry.system.writes.end());
        systems_.push_back(std::move(entry));
    }
    return {};
}

Result<std::vector<std::size_t>> Simulation::schedule(const std::vector<Entry>& systems, const Known& known) const {
    const auto n = systems.size();
    std::map<std::string, std::size_t, std::less<>> index;
    for (std::size_t i = 0; i < n; ++i) index.emplace(systems[i].system.name, i);

    for (const auto& entry : systems) {
        const auto& s = entry.system;
        for (const auto* list : {&entry.reads, &entry.writes})
            for (const auto& name : *list)
                if (!known(name))
                    return Error{ErrorCode::MissingComponent, "systems." + s.name,
                                 "unknown component or event " + name};
        if (s.phase == Phase::Publish)
            for (const auto& name : entry.writes)
                if (!isEvent(name))
                    return Error{ErrorCode::Conflict, "systems." + s.name,
                                 "publish phase is read-only but the system writes " + name};
    }

    std::vector<std::set<std::size_t>> out(n), in(n);
    auto edge = [&](std::size_t from, std::size_t to) {
        out[from].insert(to);
        in[to].insert(from);
    };
    for (std::size_t i = 0; i < n; ++i) {
        const auto& s = systems[i].system;
        for (bool afterList : {true, false})
            for (const auto& written : afterList ? s.after : s.before) {
                // "name?" stands for a system that may not be there, such as one of an optional package.
                const bool optional = written.ends_with('?');
                const auto other = optional ? written.substr(0, written.size() - 1) : written;
                const auto it = index.find(other);
                if (it == index.end() && optional) continue;
                if (it == index.end())
                    return Error{ErrorCode::InvalidValue, "systems." + s.name, "unknown system " + other};
                const auto j = it->second;
                const auto pj = systems[j].system.phase;
                if (afterList ? pj > s.phase : pj < s.phase)
                    return Error{ErrorCode::Conflict, "systems." + s.name,
                                 std::string(afterList ? "after " : "before ") + other + " contradicts phases " +
                                     std::string(phaseName(s.phase)) + " and " + std::string(phaseName(pj))};
                if (pj == s.phase) afterList ? edge(j, i) : edge(i, j);
            }
    }

    std::vector<std::size_t> order;
    for (auto phase : {Phase::Begin, Phase::PreGame, Phase::Physics, Phase::PostGame, Phase::Publish}) {
        std::vector<std::size_t> nodes, degree(n);
        std::set<std::pair<std::string, std::size_t>> ready;  // Name order breaks ties.
        for (std::size_t i = 0; i < n; ++i)
            if (systems[i].system.phase == phase) {
                nodes.push_back(i);
                degree[i] = in[i].size();
                if (!degree[i]) ready.emplace(systems[i].system.name, i);
            }
        std::size_t emitted = 0;
        while (!ready.empty()) {
            const auto i = ready.begin()->second;
            ready.erase(ready.begin());
            order.push_back(i);
            ++emitted;
            for (auto j : out[i])
                if (--degree[j] == 0) ready.emplace(systems[j].system.name, j);
        }
        if (emitted == nodes.size()) continue;
        // Every remaining node has a remaining predecessor, so walking backwards must repeat.
        std::size_t at = nodes.size();
        for (auto i : nodes)
            if (degree[i] && (at == nodes.size() || systems[i].system.name < systems[at].system.name)) at = i;
        std::vector<std::size_t> walk;
        std::map<std::size_t, std::size_t> seen;
        while (!seen.contains(at)) {
            seen[at] = walk.size();
            walk.push_back(at);
            std::size_t previous = n;
            for (auto p : in[at])
                if (degree[p] && (previous == n || systems[p].system.name < systems[previous].system.name))
                    previous = p;
            at = previous;
        }
        std::vector<std::string> cycle;
        for (auto it = walk.rbegin(); it != walk.rend(); ++it) {
            cycle.push_back(systems[*it].system.name);
            if (*it == at) break;
        }
        cycle.push_back(cycle.front());
        return Error{ErrorCode::Cycle, "schedule." + std::string(phaseName(phase)), join(cycle, " -> ")};
    }

    // Unordered writers of the same component would depend on name order.
    std::vector<std::set<std::size_t>> reach(n);
    for (std::size_t i = 0; i < n; ++i) {
        std::vector<std::size_t> stack(out[i].begin(), out[i].end());
        while (!stack.empty()) {
            const auto j = stack.back();
            stack.pop_back();
            if (reach[i].insert(j).second) stack.insert(stack.end(), out[j].begin(), out[j].end());
        }
    }
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j) {
            if (systems[i].system.phase != systems[j].system.phase) continue;
            if (reach[i].contains(j) || reach[j].contains(i)) continue;
            for (const auto& name : systems[i].writes)
                if (systems[j].writes.contains(name) && !isEvent(name))
                    return Error{ErrorCode::Conflict, "schedule." + std::string(phaseName(systems[i].system.phase)),
                                 systems[i].system.name + " and " + systems[j].system.name + " both write " + name +
                                     "; declare after or before"};
        }
    // Stream readers must observe every writer of the tick.
    for (std::size_t r = 0; r < n; ++r)
        for (const auto& name : systems[r].reads) {
            const auto* channel = channelNamed(name);
            if (!channel || !channel->stream()) continue;
            for (std::size_t w = 0; w < n; ++w) {
                if (w == r || !systems[w].writes.contains(name)) continue;
                const auto pw = systems[w].system.phase, pr = systems[r].system.phase;
                if (pw < pr || (pw == pr && reach[w].contains(r))) continue;
                return Error{ErrorCode::Conflict, "systems." + systems[r].system.name,
                             "reads stream " + name + " before its writer " + systems[w].system.name +
                                 "; declare after"};
            }
        }
    return order;
}

Simulation::Known Simulation::defaultKnown() const {
    return [this](std::string_view name) { return world_.hasComponentName(name) || isEvent(name); };
}

Status Simulation::start() {
    if (started_) return Error{ErrorCode::Locked, "simulation", "already started"};
    auto order = schedule(systems_, defaultKnown());
    if (auto* error = std::get_if<Error>(&order)) return *error;
    order_ = std::move(std::get<std::vector<std::size_t>>(order));
    started_ = true;
    return {};
}

Result<std::pair<std::vector<Simulation::Entry>, std::vector<std::size_t>>> Simulation::prepare(
    const std::vector<std::string>& remove, std::vector<System> add, const Known& known) const {
    if (stepping_) return Error{ErrorCode::Locked, "systems", "systems change only between steps"};
    std::vector<Entry> candidate;
    for (const auto& name : remove)
        if (std::none_of(systems_.begin(), systems_.end(), [&](const Entry& e) { return e.system.name == name; }))
            return Error{ErrorCode::InvalidValue, "systems." + name, "system to replace is not registered"};
    for (const auto& entry : systems_)
        if (std::find(remove.begin(), remove.end(), entry.system.name) == remove.end()) candidate.push_back(entry);
    for (auto& system : add) {
        if (system.name.empty()) return Error{ErrorCode::InvalidValue, "systems", "system name is empty"};
        if (!system.run) return Error{ErrorCode::InvalidValue, "systems." + system.name, "system has no run function"};
        for (const auto& entry : candidate)
            if (entry.system.name == system.name)
                return Error{ErrorCode::Conflict, "systems." + system.name, "system name already registered"};
        Entry entry{std::move(system), {}, {}};
        entry.reads.insert(entry.system.reads.begin(), entry.system.reads.end());
        entry.writes.insert(entry.system.writes.begin(), entry.system.writes.end());
        candidate.push_back(std::move(entry));
    }
    auto order = schedule(candidate, known ? known : defaultKnown());
    if (auto* error = std::get_if<Error>(&order)) return *error;
    return std::pair{std::move(candidate), std::move(std::get<std::vector<std::size_t>>(order))};
}

Status Simulation::checkReplace(const std::vector<std::string>& remove, std::vector<System> add, const Known& known) const {
    auto prepared = prepare(remove, std::move(add), known);
    if (auto* error = std::get_if<Error>(&prepared)) return *error;
    return {};
}

Status Simulation::replaceSystems(const std::vector<std::string>& remove, std::vector<System> add, const Known& known) {
    auto prepared = prepare(remove, std::move(add), known);
    if (auto* error = std::get_if<Error>(&prepared)) return *error;
    auto& [candidate, order] = std::get<std::pair<std::vector<Entry>, std::vector<std::size_t>>>(prepared);
    systems_ = std::move(candidate);
    if (started_) order_ = std::move(order);
    return {};
}

std::vector<std::string> Simulation::order() const {
    std::vector<std::string> result;
    for (auto i : order_)
        result.push_back(std::string(phaseName(systems_[i].system.phase)) + "/" + systems_[i].system.name);
    return result;
}

Status Simulation::halt(Error error) {
    halted_ = error;
    return error;
}

Status Simulation::run(Entry& entry, Commands& commands, StepReport&) {
    Status result;
    std::optional<Error> violation;
    {
        World::Freeze freeze(world_);
        StepContext context(*this, entry, commands);
        using Clock = std::chrono::steady_clock;
        const auto start = systemTimer_ ? Clock::now() : Clock::time_point{};
        try {
            result = entry.system.run(context);
        } catch (const std::exception& exception) {
            result = Error{ErrorCode::Unknown, "", std::string("exception: ") + exception.what()};
        } catch (...) {
            result = Error{ErrorCode::Unknown, "", "unknown exception"};
        }
        if (systemTimer_) systemTimer_(entry.system, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        violation = context.violation();
    }
    if (!result && violation) result = violation;
    if (!result && entry.system.phase == Phase::Publish && commands.size())
        result = Error{ErrorCode::Locked, "commands", "publish systems cannot record structural commands"};
    if (!result) {
        if (systemObserver_) systemObserver_(entry.system);
        return {};
    }
    auto error = *result;
    error.path = "systems." + entry.system.name + (error.path.empty() ? "" : "." + error.path);
    error.message = "tick " + std::to_string(tick_.value) + ": " + error.message;
    return halt(std::move(error));
}

Status Simulation::inspect(std::string name, const std::function<Status(StepContext&)>& look) {
    if (stepping_) return Error{ErrorCode::Locked, name, "only between steps"};
    Entry entry;
    entry.system.name = std::move(name);
    entry.system.phase = Phase::Publish;
    entry.readsAll = true;
    std::uint32_t spawned = 0;
    Commands commands(nextGroup.fetch_add(1, std::memory_order_relaxed), &spawned);
    World::Freeze freeze(world_);
    StepContext context(*this, entry, commands);
    if (auto error = look(context)) return error;
    if (context.violation()) return context.violation();
    if (commands.size()) return Error{ErrorCode::Locked, entry.system.name, "can look at the world but not change it"};
    return {};
}

Result<StepReport> Simulation::step() {
    if (halted_) return *halted_;
    if (!started_) return Error{ErrorCode::Locked, "simulation", "call start before step"};
    if (!tick_.next()) return Error{ErrorCode::Exhausted, "simulation", "tick counter exhausted"};
    struct Stepping {
        bool& flag;
        explicit Stepping(bool& f) : flag(f) { flag = true; }
        ~Stepping() { flag = false; }
    } stepping(stepping_);
    StepReport report;
    report.tick = tick_;
    actions_.sample(tick_);
    eachChannel([&](detail::ChannelBase& channel) {
        if (const auto expired = channel.flip()) report.expired.emplace_back(channel.name(), expired);
    });

    const auto group = nextGroup.fetch_add(1, std::memory_order_relaxed);
    std::uint32_t spawned = 0;
    std::vector<std::pair<const Entry*, Commands>> buffers;
    buffers.reserve(order_.size());
    bool committed = false;
    auto notify = [this](bool ok) {
        for (const auto& observer : commitObservers_) observer(ok);
    };
    for (auto i : order_) {
        auto& entry = systems_[i];
        if (!committed && entry.system.phase == Phase::Publish) {
            auto error = commit(buffers, report);
            notify(!error);
            if (error) return *error;
            committed = true;
        }
        buffers.emplace_back(&entry, Commands(group, &spawned));
        if (auto error = run(entry, buffers.back().second, report)) {
            if (!committed) notify(false);
            return *error;
        }
    }
    if (!committed) {
        auto error = commit(buffers, report);
        notify(!error);
        if (error) return *error;
    }
    tick_ = *tick_.next();
    return report;
}

Status Simulation::commit(const std::vector<std::pair<const Entry*, Commands>>& buffers, StepReport& report) {
    struct Node {
        std::uint64_t key{};
        EntityHandle handle{};  // Null for pending entities.
    };
    const auto transformType = detail::componentType<Transform>();
    std::uint64_t group = 0;
    std::size_t spawnCount = 0, total = 0;
    for (const auto& [entry, commands] : buffers)
        for (const auto& command : commands.list()) {
            ++total;
            if (command.kind == Commands::Kind::Spawn) {
                ++spawnCount;
                group = std::get<Pending>(command.target).group;
            }
        }
    if (!total) return {};
    if (std::uint64_t(world_.size()) + spawnCount > world_.limits().maxEntities)
        return halt(Error{ErrorCode::Exhausted, "commands",
                          "tick " + std::to_string(tick_.value) + ": spawning " + std::to_string(spawnCount) +
                              " entities exceeds the entity limit"});

    std::set<std::uint64_t> destroyed, spawned;
    std::map<std::uint64_t, std::optional<Node>> parents;
    std::map<std::pair<std::uint64_t, std::uint32_t>, bool> components;
    auto parentOf = [&](const Node& node) -> std::optional<Node> {
        if (auto it = parents.find(node.key); it != parents.end()) return it->second;
        if (node.key & pendingBit) return {};
        if (auto p = world_.parent(node.handle)) return Node{p->slot, *p};
        return {};
    };
    auto has = [&](const Node& node, std::uint32_t type) {
        if (auto it = components.find({node.key, type}); it != components.end()) return it->second;
        if (node.key & pendingBit) return false;
        const auto* pool = world_.pool(type);
        return pool && pool->contains(node.handle.slot);
    };
    auto resolve = [&](const Target& target, std::string_view path) -> Result<Node> {
        Node node;
        if (const auto* handle = std::get_if<EntityHandle>(&target)) {
            if (auto error = world_.check(*handle, path)) return *error;
            node = {handle->slot, *handle};
        } else {
            const auto& token = std::get<Pending>(target);
            if (token.group != group || group == 0)
                return Error{ErrorCode::StaleHandle, std::string(path),
                             "temporary token from commit group " + std::to_string(token.group) +
                                 " used in another group"};
            node = {pendingBit | token.index, {}};
            if (!spawned.contains(node.key))
                return Error{ErrorCode::InvalidId, std::string(path), "temporary token was not spawned before use"};
        }
        for (std::optional<Node> at = node; at; at = parentOf(*at))
            if (destroyed.contains(at->key))
                return Error{ErrorCode::StaleHandle, std::string(path), "target was destroyed earlier in this commit"};
        return node;
    };

    for (const auto& [entry, commands] : buffers) {
        const auto& list = commands.list();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& command = list[i];
            auto fail = [&](Error error) {
                error.message = "tick " + std::to_string(tick_.value) + ": " + error.message;
                error.path = "commands." + entry->system.name + "[" + std::to_string(i) + "]." + error.path;
                return halt(std::move(error));
            };
            if (command.kind == Commands::Kind::Spawn) {
                spawned.insert(pendingBit | std::get<Pending>(command.target).index);
                continue;
            }
            auto target = resolve(command.target, "target");
            if (auto* error = std::get_if<Error>(&target)) return fail(*error);
            const auto node = std::get<Node>(target);
            switch (command.kind) {
            case Commands::Kind::Destroy:
                destroyed.insert(node.key);
                break;
            case Commands::Kind::Add:
            case Commands::Kind::Remove: {
                const auto* pool = world_.pool(command.type);
                if (!pool) return fail({ErrorCode::MissingComponent, "component", "component type not registered"});
                const bool adding = command.kind == Commands::Kind::Add;
                if (adding && pool->stride()) {
                    const auto& values = static_cast<const detail::AddRecordPayload&>(*command.payload).values;
                    if (values.size() != pool->stride())
                        return fail({ErrorCode::InvalidValue, pool->name(),
                                     "expected " + std::to_string(pool->stride()) + " values, got " +
                                         std::to_string(values.size())});
                    for (auto v : values)
                        if (!std::isfinite(v)) return fail({ErrorCode::InvalidValue, pool->name(), "record values must be finite"});
                }
                if (has(node, command.type) == adding)
                    return fail({adding ? ErrorCode::DuplicateComponent : ErrorCode::MissingComponent, pool->name(),
                                 adding ? "entity already has this component" : "entity does not have this component"});
                components[{node.key, command.type}] = adding;
                break;
            }
            case Commands::Kind::SetTransform:
                if (!command.transform.valid())
                    return fail({ErrorCode::InvalidValue, "core.Transform",
                                 "transform needs finite values and a unit quaternion"});
                components[{node.key, transformType}] = true;
                break;
            case Commands::Kind::SetParent: {
                std::optional<Node> parent;
                if (command.parent) {
                    auto resolved = resolve(*command.parent, "parent");
                    if (auto* error = std::get_if<Error>(&resolved)) return fail(*error);
                    parent = std::get<Node>(resolved);
                    for (std::optional<Node> at = parent; at; at = parentOf(*at))
                        if (at->key == node.key)
                            return fail({ErrorCode::Cycle, "parent", "parent is the child or one of its descendants"});
                }
                parents[node.key] = parent;
                break;
            }
            case Commands::Kind::Spawn:
                break;
            }
        }
    }

    // Validation succeeded, so every call below is expected to pass.
    // Spawns come first, so the handles World::upcoming named while the systems ran are the ones made here.
    std::vector<EntityHandle> created(spawnCount);
    for (auto& handle : created) {
        auto made = world_.create();
        if (auto* error = std::get_if<Error>(&made)) {
            error->path = "commit." + error->path;
            return halt(*error);
        }
        handle = std::get<EntityHandle>(made);
    }
    auto handleOf = [&](const Target& target) {
        if (const auto* handle = std::get_if<EntityHandle>(&target)) return *handle;
        return created[std::get<Pending>(target).index];
    };
    for (const auto& [entry, commands] : buffers)
        for (const auto& command : commands.list()) {
            Status status;
            switch (command.kind) {
            case Commands::Kind::Spawn: break;
            case Commands::Kind::Destroy: status = world_.destroy(handleOf(command.target)); break;
            case Commands::Kind::Add:
            case Commands::Kind::Remove: status = command.payload->apply(world_, handleOf(command.target)); break;
            case Commands::Kind::SetTransform:
                status = world_.setTransform(handleOf(command.target), command.transform);
                break;
            case Commands::Kind::SetParent: {
                std::optional<EntityHandle> parent;
                if (command.parent) parent = handleOf(*command.parent);
                status = world_.setParent(handleOf(command.target), parent, false);
                break;
            }
            }
            if (status) {
                auto error = *status;
                error.path = "commit." + entry->system.name + "." + error.path;
                error.message = "applying a validated command failed; the world is partially committed: " + error.message;
                return halt(std::move(error));
            }
        }
    report.commands = total;
    report.spawned = std::move(created);
    return {};
}
}
