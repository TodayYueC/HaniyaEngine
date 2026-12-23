#pragma once
// Loading a project's modules for the build: nothing is uploaded or simulated, but every declaration
// is noted with the statement that made it, functions of static generators can be answered from a
// cache, and what must not decide a static product is found out. Players do not link this.
#include <haniya/script/Types.hpp>
#include <memory>

namespace haniya::script {
// The value of a top-level variable as text; see Engine/Cook/Js/Capture.js.
struct Captured {
    std::string text;
    std::string why;     // Why there is no text.
    bool unset = false;  // Its declaration has not run yet.
};

struct GeneratorProduct {
    std::vector<content::Node> nodes;  // Keys the generator did not choose are "\1" and a number.
    std::string result;                // Key of the node it returned.
};
// defineAsset(key, function) about to run its function.
struct GeneratorCall {
    std::string key, location;   // The asset, and the TypeScript that defines it.
    std::string place;           // The call at the top of a module that led here, in the JavaScript.
    std::uint64_t seed{};
    std::vector<std::string> files;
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
    std::map<std::string, Module> modules;
    std::string capture;  // The source of Capture.js.
};

class Modules {  // What a BuildObserver can ask while modules load, and afterwards.
public:
    virtual ~Modules() = default;
    // `functions`: functions in it come straight from the source text. `literal`: as JavaScript.
    virtual Captured capture(const std::string& module, const std::string& name, bool functions, bool literal) = 0;
};
class BuildObserver {
public:
    virtual ~BuildObserver() = default;
    // The previous announced statement ended and `next` is about to run; -1 for none.
    virtual void statement(Modules&, const std::string& module, int next) = 0;
    // Gives the product of a static generator, by call.run() or from elsewhere.
    virtual Result<GeneratorProduct> generate(Modules&, GeneratorCall& call) = 0;
    virtual void finished(Modules&) = 0;  // All modules ran.
};

struct Declared {
    enum class Kind { Node, Component, Event, System, Test };
    Kind kind{};
    std::string name;
    std::string text;       // Everything about it that a release must have in common with its project.
    std::string location;   // The TypeScript.
    std::string code;       // The JavaScript that called the engine.
    std::string place;      // The place at the top of a module that led there.
};
struct ClockRead {
    std::string what;       // "Date.now()"
    std::string location;   // The TypeScript.
    std::string place;      // At the top of a module.
};
struct Program {
    std::vector<content::Node> nodes;
    std::vector<Declared> declared;  // Nodes come first and in the order of `nodes`.
    std::vector<ClockRead> reads;    // Outside of generator functions.
};

// `known` are products a release already has; modules may name them but not declare them again.
[[nodiscard]] Result<Program> loadForBuild(Simulation&, std::vector<Source> sources, const std::string& entry, const Budget&,
                                           Services, const BuildPlan&, BuildObserver&, const std::vector<content::Node>& known = {});

// Runs JavaScript that belongs to a tool: `files` in order, each a script; the last one is a function
// from a text to a text. It sees neither the engine nor any file.
[[nodiscard]] Result<std::string> runTool(const std::vector<std::pair<std::string, std::string_view>>& files, std::string_view argument);

// The module an import names, seen from the module that has it. Empty when it leaves the project.
std::string resolveImport(std::string_view importer, std::string_view specifier);
std::string runtimeVersion();  // Of the JavaScript engine and the part of @haniya/engine written in it.
}
