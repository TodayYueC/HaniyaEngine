#pragma once
// R09: where runtime entities come from, state digests, replay recordings and run comparison.
#include <haniya/world/Simulation.hpp>
#include <span>

namespace haniya::world {

// ---------------------------------------------------------------- origins

// Where a runtime entity comes from: a source object (and generated member) or the code that
// spawned it. Loaders and spawners fill it; queries go both ways.
struct Origin {
    std::string scene;   // SceneId text, or the path of a legacy scene. Empty for code spawns.
    std::string object;  // ObjectId text, or the id of a legacy entity.
    std::string member;  // Generated member key under the object, such as "B17/east/W03".
    std::string module, system, location;  // Code spawns: module, system and "file:line".
    Tick tick;           // Code spawns: the tick whose commit created the entity.
    bool operator==(const Origin&) const = default;
};
void hashValue(base::Hasher& h, const Origin& origin) noexcept;

// Registers core.Origin.
[[nodiscard]] Status installOrigins(World& world);
const Origin* originOf(const World& world, EntityHandle handle);
// Live entities made from a source object, in slot order. An empty member matches every member.
std::vector<EntityHandle> instancesOf(const World& world, std::string_view object, std::string_view member = {});

// ---------------------------------------------------------------- digests

// One part of the state. Names are "entities", component names, "random:<stream>" and
// "event:<channel>". Components without hashValue compare their count only.
struct Part {
    std::string name;
    std::size_t count{};
    std::uint64_t hash{};
    bool compared = true;
    bool operator==(const Part&) const = default;
};

struct StateDigest {
    Tick tick;  // The last completed tick.
    std::uint64_t total{};
    std::vector<Part> parts;  // Sorted by name.
    const Part* part(std::string_view name) const;
};

// Entities, components, random streams and queued events, in stable slot order.
StateDigest digest(const Simulation& simulation);
StateDigest digest(const World& world);  // Entities and components only.

struct PartDifference {
    std::string name;
    std::optional<Part> expected, actual;  // Empty when the part exists on one side only.
};
std::vector<PartDifference> compare(const StateDigest& expected, const StateDigest& actual);

struct FieldDifference {
    std::string field;  // Record field name, or its index when unnamed.
    double expected{}, actual{};
};
struct EntityDifference {
    std::string part;
    EntityHandle entity;  // Slot and generation; the world id is not compared.
    bool expected = false, actual = false;  // Whether each side has the entity or component.
    std::vector<FieldDifference> fields;    // Record fields that differ, when both have it.
};
// Names record fields: (component, index of the first double) -> name. Empty uses the index.
using FieldNames = std::function<std::string(std::string_view component, std::size_t index)>;
// Entities whose part differs, in slot order, at most limit. part is "entities" or a component.
std::vector<EntityDifference> differences(const World& expected, const World& actual, std::string_view part,
                                          std::size_t limit = 16, const FieldNames& names = {});

// ---------------------------------------------------------------- recordings

// What a run is bound to besides the engine: module sources, assets and other inputs, each with
// a digest. Kinds and names are free text; "module" and "asset" are the common kinds.
struct Binding {
    std::string kind, name, value;
    auto operator<=>(const Binding&) const = default;
};

// Something the host changed between steps, such as a module reload: applied before `tick` runs.
struct Change {
    Tick tick;
    Binding binding;  // What was applied, with its digest.
    bool operator==(const Change&) const = default;
};

struct Recording {
    unsigned contract{};
    float dt{};
    std::uint64_t seed{};
    std::uint64_t ticks{};                // Steps recorded.
    std::vector<std::string> systems;     // "phase/system" in execution order.
    std::vector<Binding> bindings;        // Sorted.
    std::vector<ActionInput> inputs;      // In the order they were applied.
    std::vector<Change> changes;          // Host changes in tick order, such as module reloads.
    std::vector<StateDigest> digests;     // Ascending ticks.
};
// Plain text, one item per line; names are percent-encoded. decode reports "replay:<line>".
std::string encode(const Recording& recording);
Result<Recording> decode(std::string_view text);

// Records a running simulation. Create it after start and before the first step; call capture
// after every successful step. Module reloads during a recording are not supported.
class Recorder {
public:
    // Digest every `every` ticks; the last tick is always digested by finish.
    explicit Recorder(const Simulation& simulation, std::uint64_t every = 1);
    void capture();
    // Records a host change applied now, before the next tick runs, or one that `tick` needs and is only known after it.
    void change(Binding binding);
    void change(Tick tick, Binding binding);
    Recording finish(std::vector<Binding> bindings) const;

private:
    const Simulation* simulation_;
    std::uint64_t every_;
    Recording recording_;
};

// ---------------------------------------------------------------- replay

// A difference between the recorded run and this one that is not state: engine contract, step,
// system order or a binding. Empty recorded or current means missing on that side.
struct Mismatch {
    std::string what, name, recorded, current;
};

struct ReplayReport {
    std::vector<Mismatch> mismatches;  // Non-empty: a rebound run, not the original binding.
    std::uint64_t compared{};          // Digests compared.
    std::optional<Tick> divergedAt;    // First recorded tick whose state differs.
    std::vector<PartDifference> parts;  // The differing parts at that tick.
    std::optional<Error> error;        // The replayed simulation halted.
    bool rebound() const noexcept { return !mismatches.empty(); }
    bool matches() const noexcept { return !divergedAt && !error; }
};

// Applies a recorded change to the replayed game and returns what it actually applied.
using ApplyChange = std::function<Result<Binding>(const Change& change)>;

// A recording that is played step by step, for a game that is watched meanwhile. The host steps the simulation:
//   while (!playback.over()) if (playback.before()) { step; playback.after(); }
class Playback {
public:
    // The simulation must be started and unstepped, set up like the recorded run. Seeds it and queues the inputs.
    static Result<Playback> start(std::shared_ptr<const Recording> recording, Simulation& simulation, ApplyChange apply = {});
    bool over() const noexcept;  // At the end of the recording or after an error.
    bool differs() const noexcept { return report_.divergedAt.has_value(); }  // From here on the inputs go into another run than the recorded one.
    bool before();               // Applies what changed before the next tick. False when that failed.
    void after();                // Compares the digest of the tick that ran.
    void failed(Error error) { report_.error = std::move(error); }  // The step did.
    const Recording& recording() const noexcept { return *recording_; }
    ReplayReport finish(std::vector<Binding> bindings) const;  // What there is so far; those of the game as it is now.
    ReplayReport finish() const { return report_; }

private:
    Playback() = default;
    std::shared_ptr<const Recording> recording_;
    Simulation* simulation_ = nullptr;
    ApplyChange apply_;
    ReplayReport report_;
    std::size_t digest_ = 0, change_ = 0;  // The next ones.
};

// simulation must be started and unstepped, set up like the recorded run. Seeds it, queues the
// recorded inputs and steps to the recorded end, stopping at the first differing digest. bindings
// is called after the run, when imported assets are known. Recorded changes go to apply before
// their tick; a recording with changes needs it. A change applied with a different digest is a
// mismatch of kind "change". Optional afterStep runs after each successful step before digesting.
Result<ReplayReport> replay(const Recording& recording, Simulation& simulation,
                            const std::function<std::vector<Binding>()>& bindings = {}, const ApplyChange& apply = {},
                            const std::function<Status()>& afterStep = {});

// ---------------------------------------------------------------- comparing two runs

struct Divergence {
    Tick tick;
    // The first system after which the states differ, "commit" when only the structural commit
    // differs, or "systems" when the two schedules differ before any state does.
    std::string system;
    std::vector<PartDifference> parts;
    std::vector<EntityDifference> entities;  // For each differing part, the first entities.
};

// Steps two started, unstepped simulations with the same seed and inputs for `ticks` steps,
// digesting after every system, and stops at the first difference. Used to compare candidate
// versions of a game; slower than replay because it digests between systems.
Result<std::optional<Divergence>> compareRuns(Simulation& expected, Simulation& actual, std::span<const ActionInput> inputs,
                                              std::uint64_t ticks, const FieldNames& names = {});
}
