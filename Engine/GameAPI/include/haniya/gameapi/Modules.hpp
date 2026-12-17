#pragma once
// Game modules written in Lua 5.4. A module declares components, systems and saved state in its
// register function; systems read and write whole batches of components as column arrays.
#include <haniya/content/Graph.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/world/Replay.hpp>
#include <haniya/world/Simulation.hpp>
#include <functional>
#include <map>
#include <memory>

namespace haniya::gameapi {
using world::EntityHandle;
using world::Error;
using world::ErrorCode;
using world::Simulation;
using world::Status;
template<class T> using Result = world::Result<T>;

struct Source {
    std::string name;  // Module name. The module table must return the same name.
    std::string path;  // Shown in diagnostics, for example Modules/traffic.lua.
    std::string text;
};

// Per module VM. Exceeding a limit fails the call with a diagnostic; reload keeps the old modules.
struct Budget {
    std::size_t memory = 32u << 20;          // Bytes per module VM.
    std::uint32_t instructions = 5'000'000;  // VM instructions per register, system run, save or restore call.
    std::size_t commands = 20'000;           // Structural commands per system run.
    std::size_t metrics = 64;
    std::size_t log = 64u << 10;             // Bytes of print output kept per module.
};

// Engine services a game may enable. Without resources, ctx:mesh and friends report that
// rendering is not enabled; without an importer, ctx:model does.
struct Services {
    render::Resources* resources = nullptr;  // Must outlive the simulation.
    std::function<Result<render::ModelData>(std::string_view path)> importModel;
    std::function<Status(content::Registry&)> registerOperators;
    content::FileReader readFile;
};

enum class Kind { Number, Integer, Boolean, Vec3, Entity };
std::string_view kindName(Kind kind) noexcept;

struct Field {
    std::string name;
    Kind kind = Kind::Number;
    std::array<double,3> fallback{};
    std::optional<double> minimum, maximum;
    std::size_t offset = 0;  // First double of this field in the record.
    bool operator==(const Field&) const = default;
};

struct Component {
    std::string name, module;
    std::vector<Field> fields;  // Sorted by name.
    std::size_t stride = 0;
};

class Modules {
public:
    // Call after the engine systems are installed and before Simulation::start.
    // Call render::install(world) first to use core.MeshInstance, core.Light and core.Lens.
    static Result<std::unique_ptr<Modules>> load(Simulation& simulation, std::vector<Source> sources, Budget budget = {},
                                                 Services services = {});
    ~Modules();

    // Between steps: compile, register, migrate records and module state, then swap all at once.
    // Any failure, including a dependency cycle, a budget overrun or a failed restore, keeps the
    // previous modules running and changes nothing in the world or schedule.
    [[nodiscard]] Status reload(std::vector<Source> sources);

    // Capabilities as JSON: modules, components with kinds, defaults and ranges, systems with
    // phases and access, the Lua API and the active limits.
    std::string describe() const;
    const Component* component(std::string_view name) const;
    std::map<std::string, double> metrics() const;
    // What a replay of this game is bound to: one "module" binding per source with a digest of its
    // text, and one "asset" binding per imported model with a digest of the imported data.
    std::vector<world::Binding> bindings() const;
    // Names record fields for replay reports: "Signal.phase", or "Car.velocity.y" for vectors.
    world::FieldNames fieldNames() const;
    std::string log(std::string_view module) const;
    std::size_t reloads() const noexcept;

    struct Impl;  // Opaque; bindings in Modules.cpp refer to it.

private:
    Modules();
    std::unique_ptr<Impl> impl_;
};
}
