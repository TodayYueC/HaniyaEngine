#pragma once
#include <haniya/world/Actions.hpp>
#include <haniya/world/Commands.hpp>
#include <haniya/world/Random.hpp>
#include <haniya/world/World.hpp>
#include <functional>
#include <map>
#include <memory>
#include <set>

namespace haniya::world {
// Commit runs between PostGame and Publish and is not available to systems.
enum class Phase : std::uint8_t { Begin, PreGame, Physics, PostGame, Publish };
std::string_view phaseName(Phase phase) noexcept;

class StepContext;

// reads and writes name registered components or events. Same-phase systems writing the same
// component need an after/before path between them. Emitting an event counts as writing it.
struct System {
    std::string name;
    Phase phase = Phase::PreGame;
    std::vector<std::string> reads, writes, after, before;
    std::function<Status(StepContext&)> run;
};

struct StepReport {
    Tick tick;
    std::size_t commands{};
    std::vector<EntityHandle> spawned;  // In spawn order, one per Pending index.
    std::vector<std::pair<std::string, std::size_t>> expired;  // Events nobody read during their tick.
};

namespace detail {
class ChannelBase {
public:
    ChannelBase(std::string name, bool stream) : name_(std::move(name)), stream_(stream) {}
    virtual ~ChannelBase() = default;
    const std::string& name() const noexcept { return name_; }
    // Streams are read in the tick that wrote them. Events wait for the next tick.
    bool stream() const noexcept { return stream_; }
    // Starts a tick. Returns how many events expire unread; streams just clear.
    virtual std::size_t flip() = 0;
    // Events waiting for readers now or next tick, for state digests.
    virtual std::size_t queued() const noexcept = 0;
    // What the digest compares; channels that can hash their events do.
    virtual std::uint64_t fingerprint() const { return queued(); }

private:
    std::string name_;
    bool stream_;
};

template<class E>
class Channel : public ChannelBase {
public:
    using ChannelBase::ChannelBase;
    void emit(E event) { (stream() ? current_ : next_).push_back(std::move(event)); }
    std::span<const E> read() noexcept {
        read_ = true;
        return current_;
    }
    std::span<const E> peek() const noexcept { return current_; }
    std::size_t flip() override {
        const auto expired = read_ || stream() ? 0 : current_.size();
        current_ = std::move(next_);
        next_.clear();
        read_ = false;
        return expired;
    }
    std::size_t queued() const noexcept override { return current_.size() + next_.size(); }

protected:
    std::vector<E> current_, next_;

private:
    bool read_{};
};
}

class Simulation {
public:
    // dt is the fixed step in seconds that systems receive.
    explicit Simulation(World& world, double dt = 1. / 60);
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    template<class E> [[nodiscard]] Status registerEvent(std::string name) { return registerChannel<E>(std::move(name), false); }
    // Same-tick output. Readers must run after every writer; the host reads it after step.
    template<class E> [[nodiscard]] Status registerStream(std::string name) { return registerChannel<E>(std::move(name), true); }
    // Host view of the last step: streams written in it, or events delivered to it.
    template<class E> std::span<const E> read() const noexcept {
        const auto type = detail::componentType<E>();
        auto* base = type < channels_.size() ? channels_[type].get() : nullptr;
        return base ? static_cast<const detail::Channel<E>*>(base)->peek() : std::span<const E>{};
    }
    // Channels of other makers. One for the C++ type E takes the place registerEvent<E> would give it; the others
    // are found by name only. Those can also come and go between steps, for script reloads.
    template<class E> [[nodiscard]] Status addChannel(std::unique_ptr<detail::Channel<E>> channel) {
        return placeChannel(detail::componentType<E>(), std::move(channel));
    }
    [[nodiscard]] Status addChannel(std::unique_ptr<detail::ChannelBase> channel);
    void removeChannel(std::string_view name);  // One found by name only.
    detail::ChannelBase* channelNamed(std::string_view name) const;
    [[nodiscard]] Status addSystem(System system);
    [[nodiscard]] Status addSystems(std::vector<System> systems);
    // Validates names and access, orders every phase and reports the full cycle on failure.
    [[nodiscard]] Status start();
    // Whether a name refers to a component or event. Reloads pass one that anticipates their changes.
    using Known = std::function<bool(std::string_view)>;
    // Swaps systems between steps with the same checks as start. Failure changes nothing.
    [[nodiscard]] Status replaceSystems(const std::vector<std::string>& remove, std::vector<System> add,
                                        const Known& known = {});
    [[nodiscard]] Status checkReplace(const std::vector<std::string>& remove, std::vector<System> add,
                                      const Known& known = {}) const;
    // Runs one tick. After a failing system or commit the simulation halts and keeps the error.
    [[nodiscard]] Result<StepReport> step();

    World& world() noexcept { return world_; }
    bool hasChannel(std::string_view name) const { return isEvent(name); }
    // Called once per step with whether that step's commands were committed. A step that halts
    // before or during commit reports false, so staged side effects can be rolled back.
    void observeCommits(std::function<void(bool)> observer) { commitObservers_.push_back(std::move(observer)); }
    Actions& actions() noexcept { return actions_; }
    const Actions& actions() const noexcept { return actions_; }
    Tick tick() const noexcept { return tick_; }  // The next tick to run.
    float dt() const noexcept { return float(dt_); }
    double exactDt() const noexcept { return dt_; }
    const World& world() const noexcept { return world_; }
    // Seeds every random stream. Only before the first step; later calls return world.locked.
    [[nodiscard]] Status seed(std::uint64_t value);
    std::uint64_t seed() const noexcept { return seed_; }
    // Streams drawn from so far, by name ("system" or "system/stream").
    const std::map<std::string, Random, std::less<>>& randoms() const noexcept { return randoms_; }
    // Those of a saved game; streams not in it start as they do in a new one.
    void setRandoms(std::map<std::string, Random, std::less<>> streams) { randoms_ = std::move(streams); }
    // Events queued per channel, by name.
    struct Queued {
        std::string name;
        std::size_t count{};
        std::uint64_t fingerprint{};
    };
    std::vector<Queued> queuedEvents() const;
    // Called after every system that returns successfully, before the step commits. Diagnostics
    // use it to digest the state between systems. One observer; an empty function removes it.
    // Looks at the world between steps with read access to everything. Recording structural commands is an error.
    [[nodiscard]] Status inspect(std::string name, const std::function<Status(StepContext&)>& look);
    // How long each system ran, in milliseconds. Without an observer no clock is read.
    void timeSystems(std::function<void(const System&, double)> observer) { systemTimer_ = std::move(observer); }
    void observeSystems(std::function<void(const System&)> observer) { systemObserver_ = std::move(observer); }
    bool started() const noexcept { return started_; }
    const std::optional<Error>& halted() const noexcept { return halted_; }
    // "phase/system" in execution order.
    std::vector<std::string> order() const;

private:
    friend class StepContext;
    struct Entry {
        System system;
        std::set<std::string, std::less<>> reads, writes;
        bool readsAll = false;
    };
    Result<std::vector<std::size_t>> schedule(const std::vector<Entry>& systems, const Known& known) const;
    Result<std::pair<std::vector<Entry>, std::vector<std::size_t>>> prepare(
        const std::vector<std::string>& remove, std::vector<System> add, const Known& known) const;
    Known defaultKnown() const;
    Status run(Entry& entry, Commands& commands, StepReport& report);
    Status commit(const std::vector<std::pair<const Entry*, Commands>>& buffers, StepReport& report);
    Status halt(Error error);
    bool isEvent(std::string_view name) const;
    template<class E> Status registerChannel(std::string name, bool stream) {
        return placeChannel(detail::componentType<E>(), std::make_unique<detail::Channel<E>>(std::move(name), stream));
    }
    Status placeChannel(std::uint32_t type, std::unique_ptr<detail::ChannelBase> channel);
    Status checkChannel(const detail::ChannelBase& channel) const;
    template<class Fn> void eachChannel(Fn&& fn) const {
        for (const auto* list : {&channels_, &named_})
            for (const auto& channel : *list)
                if (channel) fn(*channel);
    }

    Random& stream(const std::string& system, std::string_view name);
    World& world_;
    double dt_;
    std::uint64_t seed_{};
    std::map<std::string, Random, std::less<>> randoms_;
    std::function<void(const System&)> systemObserver_;
    std::function<void(const System&, double)> systemTimer_;
    Actions actions_;
    Tick tick_{};
    bool started_{};
    bool stepping_{};
    std::vector<std::function<void(bool)>> commitObservers_;
    std::optional<Error> halted_;
    std::vector<Entry> systems_;
    std::vector<std::size_t> order_;
    std::vector<std::unique_ptr<detail::ChannelBase>> channels_;  // By the type index of their event.
    std::vector<std::unique_ptr<detail::ChannelBase>> named_;
};

// What a system may touch during its run. Undeclared access returns access.undeclared, the
// call does nothing and the simulation halts after the system returns.
class StepContext {
public:
    Tick tick() const noexcept { return simulation_.tick_; }
    float dt() const noexcept { return simulation_.dt(); }
    double exactDt() const noexcept { return simulation_.dt_; }  // 1 divided by the steps of a second, as scripts see it.
    const Actions& actions() const noexcept { return simulation_.actions_; }
    Commands& commands() noexcept { return commands_; }
    const std::string& system() const noexcept { return entry_.system.name; }
    // This system's random stream, or a named one of its own. Same seed, same numbers.
    Random& random(std::string_view stream = {}) { return simulation_.stream(entry_.system.name, stream); }

    template<class... Ts, class Fn> [[nodiscard]] Status each(Fn&& fn) {
        Status error;
        ((error ? void() : void(error = access<Ts>())), ...);
        if (error) return error;
        return simulation_.world_.each<Ts...>(std::forward<Fn>(fn));
    }
    template<class T> const T* read(EntityHandle handle) {
        if (access<const T>()) return nullptr;
        return std::as_const(simulation_.world_).template find<T>(handle);
    }
    template<class T> T* write(EntityHandle handle) {
        static_assert(!std::is_same_v<T,Transform>, "write transforms through setTransform");
        if (access<T>()) return nullptr;
        return simulation_.world_.template find<T>(handle);
    }
    // Replaces an existing transform. Adding one is structural and must use commands().
    [[nodiscard]] Status setTransform(EntityHandle handle, const Transform& local) {
        if (auto error = access<Transform>()) return error;
        return simulation_.world_.setTransform(handle, local);
    }
    [[nodiscard]] Result<Affine> worldTransform(EntityHandle handle) {
        if (auto error = access<const Transform>()) return *error;
        return simulation_.world_.worldTransform(handle);
    }
    // Runtime-defined components by type index, checked against the declared names.
    const detail::PoolBase* readPool(std::uint32_t type) {
        const auto* pool = simulation_.world_.pool(type);
        if (!pool || check(pool->name(), false)) return nullptr;
        return pool;
    }
    detail::PoolBase* writePool(std::uint32_t type) {
        auto* pool = simulation_.world_.mutablePool(type);
        if (!pool || check(pool->name(), true)) return nullptr;
        return pool;
    }
    const double* readRecord(std::uint32_t type, EntityHandle handle) {
        const auto* pool = simulation_.world_.recordPool(type);
        if (!pool || check(pool->name(), false)) return nullptr;
        return std::as_const(simulation_.world_).record(type, handle);
    }
    double* writeRecord(std::uint32_t type, EntityHandle handle) {
        const auto* pool = simulation_.world_.recordPool(type);
        if (!pool || check(pool->name(), true)) return nullptr;
        return simulation_.world_.record(type, handle);
    }
    // One access check for a whole batch; out receives a row pointer per handle (null if absent).
    [[nodiscard]] Status writeRecords(std::uint32_t type, std::span<const EntityHandle> handles, std::span<double*> out) {
        const auto* pool = simulation_.world_.recordPool(type);
        if (!pool) return Error{ErrorCode::MissingComponent, "component", "component type not registered"};
        if (auto error = check(pool->name(), true)) return error;
        for (std::size_t i = 0; i < handles.size() && i < out.size(); ++i) out[i] = simulation_.world_.record(type, handles[i]);
        return {};
    }
    // Collects entities holding every type; each name must be declared (write or read per flag).
    [[nodiscard]] Status join(std::span<const std::uint32_t> types, std::span<const char> writes,
                              std::vector<EntityHandle>& out) {
        for (std::size_t i = 0; i < types.size(); ++i) {
            const auto* pool = simulation_.world_.pool(types[i]);
            if (!pool) return Error{ErrorCode::MissingComponent, "component", "component type not registered"};
            if (auto error = check(pool->name(), i < writes.size() && writes[i] != 0)) return error;
        }
        return simulation_.world_.join(types, [&](EntityHandle h) { out.push_back(h); });
    }
    // Read-only view for engine bindings that have already checked declared access.
    const World& view() const noexcept { return simulation_.world_; }
    // Whether this system declared access to a name.
    bool declared(std::string_view name, bool write) const {
        return entry_.writes.contains(name) || (!write && (entry_.readsAll || entry_.reads.contains(name)));
    }
    bool lookingOnly() const { return entry_.readsAll; }  // Simulation::inspect
    // Hierarchy reads count as reading core.Transform.
    std::optional<EntityHandle> parent(EntityHandle handle) {
        if (access<const Transform>()) return {};
        return simulation_.world_.parent(handle);
    }
    std::vector<EntityHandle> children(EntityHandle handle) {
        if (access<const Transform>()) return {};
        return simulation_.world_.children(handle);
    }
    bool alive(EntityHandle handle) const noexcept { return simulation_.world_.alive(handle); }
    template<class E> [[nodiscard]] Status emit(E event) {
        auto* channel = this->channel<E>(true);
        if (!channel) return violation_;
        channel->emit(std::move(event));
        return {};
    }
    // Events emitted during the previous tick, or stream entries written earlier in this tick.
    template<class E> std::span<const E> events() {
        auto* channel = this->channel<E>(false);
        return channel ? channel->read() : std::span<const E>{};
    }
    // The channel behind an event name, for callers that know events only at run time; null after a refused access.
    detail::ChannelBase* channelNamed(std::string_view name, bool write) {
        auto* channel = simulation_.channelNamed(name);
        if (!channel) {
            deny(name, write);
            return nullptr;
        }
        return check(name, write) ? nullptr : channel;
    }
    const std::optional<Error>& violation() const noexcept { return violation_; }

private:
    friend class Simulation;
    StepContext(Simulation& simulation, const Simulation::Entry& entry, Commands& commands)
        : simulation_(simulation), entry_(entry), commands_(commands) {}

    Status deny(std::string_view name, bool write);
    Status check(std::string_view name, bool write) {
        if (declared(name, write)) return {};
        return deny(name, write);
    }
    template<class T> Status access() {
        const auto* name = simulation_.world_.template componentName<std::remove_const_t<T>>();
        if (!name) return deny("unregistered component", !std::is_const_v<T>);
        return check(*name, !std::is_const_v<T>);
    }
    template<class E> detail::Channel<E>* channel(bool write) {
        const auto type = detail::componentType<E>();
        auto* base = type < simulation_.channels_.size() ? simulation_.channels_[type].get() : nullptr;
        if (!base) {
            deny("unregistered event", write);
            return nullptr;
        }
        if (check(base->name(), write)) return nullptr;
        return static_cast<detail::Channel<E>*>(base);
    }

    Simulation& simulation_;
    const Simulation::Entry& entry_;
    Commands& commands_;
    std::optional<Error> violation_;
};
}
