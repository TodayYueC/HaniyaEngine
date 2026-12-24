#pragma once
// Loading a project's modules for the build: nothing is uploaded or simulated, but every declaration
// is noted with the statement that made it, functions of static generators can be answered from a
// cache, and what must not decide a static product is found out. Players do not link this.
#include <haniya/script/Types.hpp>
#include <array>
#include <map>
#include <memory>

namespace haniya::script {
// The value of a top-level variable as text; see Engine/Cook/Js/Capture.js.
struct Captured {
    std::string text;
    std::string why;     // Why there is no text.
    bool unset = false;  // Its declaration has not run yet.
};

// Something all modules share that is not as it was before the first of them ran: a global, a member of
// a built-in object or prototype, or of something @haniya/engine exports.
struct SharedChange {
    std::string look;   // To compare with another time. It starts with "?" when parts are out of sight.
    Captured value;     // All about it, as text, or why that is not known.
    std::string added;  // The name of a property that was not there before.
};
// What a generator did to a top-level variable.
struct Assigned {
    std::string module, name;
    std::string value;  // As JavaScript.
    bool same = false;  // The variable holds the object it held before, with other things in it.
};
using SharedChanges = std::map<std::string, SharedChange>;  // By name, such as "Math.extra".

struct GeneratorProduct {
    std::vector<content::Node> nodes;  // Keys the generator did not choose are "\1" and a number.
    std::string result;                // Key of the node it returned.
};
// defineAsset(key, function) about to run its function.
struct GeneratorCall {
    std::string key, location;   // The asset, and the TypeScript that defines it.
    std::string place;           // The call at the top of a module that led here, in the JavaScript.
    std::string code;            // The call of defineAsset itself.
    std::uint64_t seed{};
    std::vector<std::string> files;
    bool places = false;         // The product holds places in the TypeScript, so it follows them.
    std::function<Result<GeneratorProduct>()> run;
};

struct BuildPlan {
    struct Stop {
        std::size_t offset{};  // Right behind a statement.
        int next = -1;         // The statement after it that is to be announced; -1 for none.
    };
    struct Module {
        std::vector<std::string> names;  // Top-level variables that may be captured.
        std::vector<Stop> stops;         // By offset.
    };
    struct Site {          // A call whose value is of interest.
        std::string module;
        std::size_t from{}, to{};
    };
    std::map<std::string, Module> modules;
    std::string capture;  // The source of Capture.js.
    std::string look;     // The source of Look.js.
    std::string restore;  // The source of Restore.js.
    std::vector<Site> sites;
};

class Modules {  // What a BuildObserver can ask while modules load, and afterwards.
public:
    virtual ~Modules() = default;
    // `functions`: functions in it come straight from the source text. `literal`: as JavaScript.
    virtual Captured capture(const std::string& module, const std::string& name, bool functions, bool literal) = 0;
    // Tells whether two values look alike; with `why` set they could differ out of sight.
    virtual Captured look(const std::string& module, const std::string& name, bool functions) = 0;
    virtual SharedChanges shared() = 0;                 // However they were made.
    // Keeps the values of these variables, and afterwards tells what became of some of them: what assign() needs to do
    // it again, or why that cannot be done. The indices are those of the variables of hold().
    using Variable = std::pair<std::string, std::string>;  // Module and name.
    virtual void hold(const std::vector<Variable>&) = 0;
    virtual Result<std::vector<Assigned>> changes(const std::vector<std::size_t>& changed) = 0;
    virtual Status assign(const std::vector<Assigned>&) = 0;
    virtual std::size_t nodes() const = 0;   // Declared so far.
    virtual std::size_t others() const = 0;  // Components, events, systems and tests, and what was logged outside of static generators.
};
class BuildObserver {
public:
    virtual ~BuildObserver() = default;
    // The previous announced statement ended and `next` is about to run; -1 for none.
    virtual void statement(Modules&, const std::string& module, int next) = 0;
    // Gives the product of a static generator, by call.run() or from elsewhere.
    virtual Result<GeneratorProduct> generate(Modules&, GeneratorCall& call) = 0;
    virtual void finished(Modules&) = 0;  // All modules ran.
    // A call of BuildPlan::sites begins, and ends with this value as JavaScript.
    virtual void enter(Modules&, std::size_t) {}
    virtual void leave(Modules&, std::size_t, const Captured&) {}
};

struct Declared {
    enum class Kind { Node, Component, Event, System, Test, Shader };
    Kind kind{};
    std::string name;
    std::string text;       // Everything about it that a release must have in common with its project.
    std::string location;   // The TypeScript.
    std::string code;       // The JavaScript that called the engine.
    std::string place;      // The place at the top of a module that led there.
    std::string from{};     // The node defineAsset or group.add gave a name to.
};
struct ClockRead {
    std::string what;       // "Date.now()"
    std::string location;   // The TypeScript.
    std::string place;      // At the top of a module.
};
// A function that defineAsset ran.
struct Generator {
    std::string key;
    content::Lifetime lifetime{};
    std::string location;   // The TypeScript that defines the asset.
    std::string function;   // Where the function starts in the JavaScript.
};
struct Program {
    std::vector<content::Node> nodes;
    std::vector<Declared> declared;  // Nodes come first and in the order of `nodes`.
    std::vector<ClockRead> reads;    // Outside of generator functions.
    std::vector<Generator> generators;
    bool varies = false;             // Something read the clock or random numbers, so another run may give other values.
};

// `known` are products a release already has; modules may name them but not declare them again.
[[nodiscard]] Result<Program> loadForBuild(Simulation&, std::vector<Source> sources, const std::string& entry, const Budget&,
                                           Services, const BuildPlan&, BuildObserver&, const std::vector<content::Packed>& known = {});

// For Services::loading: `begin` gets the modules of every load of a running game and says who watches it.
// There, generators without a word about their lifetime may read the clock; their results are not kept then.
struct Loading {
    BuildPlan plan;
    std::unique_ptr<BuildObserver> observer;
};
[[nodiscard]] std::shared_ptr<LoadWatch> watchLoads(std::function<std::optional<Loading>(const std::vector<Source>&)> begin);

// Runs JavaScript that belongs to a tool: `files` in order, each a script; the last one is a function
// from a text to a text. It sees neither the engine nor any file.
[[nodiscard]] Result<std::string> runTool(const std::vector<std::pair<std::string, std::string_view>>& files, std::string_view argument);

// The module an import names, seen from the module that has it. Empty when it leaves the project.
std::string resolveImport(std::string_view importer, std::string_view specifier);
// "src/main.ts:12:5" for a place in a module, from 1, by the text of its source map; empty when that has none.
std::string sourcePlace(std::string_view map, const std::string& module, std::uint32_t line, std::uint32_t column);
// For ranges of a module, each two places from 1: text that is another when places of the TypeScript in it are.
std::vector<std::string> sourcePlaces(std::string_view map, const std::string& module, const std::vector<std::array<std::uint32_t, 4>>& ranges);
std::string runtimeVersion();  // Of the JavaScript engine and the part of @haniya/engine written in it.
}
