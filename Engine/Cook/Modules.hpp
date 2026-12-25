#pragma once
// The transpiled modules of a project as the build sees them: top-level statements, what they declare
// and what they need. Facts.js reads one module; ModuleGraph joins them along their imports.
#include <haniya/cook/Store.hpp>
#include <map>

namespace haniya::cook {
struct Spot {
    std::uint32_t line{}, column{};  // From 1.
    auto operator<=>(const Spot&) const = default;
};
// "dist/main.js:3:9"
struct Place {
    std::string module;
    Spot spot;
    static Place parse(std::string_view text);
};

// Names, each with the members taken from it when it is never used as a whole.
using Uses = std::map<std::string, std::optional<std::set<std::string>>>;

struct Range {
    std::size_t from{}, to{};  // Bytes.
    Spot start, end;
};
struct Statement : Range {
    std::string kind;                // See Facts.js.
    std::string keyword;             // const, let or var.
    std::string module;              // Resolved, for imports and exports from others.
    std::vector<std::string> names;  // Declared.
    Uses uses;
    std::set<std::string> assigns;   // Names whose values it, or a function in it, changes.
    bool quiet = false;              // Running it only makes values.
    bool calls = false, exported = false;
};
struct Name {
    std::size_t statement{};
    bool code = false;       // A function or class: its text says everything about it.
    bool functions = false;  // Functions in its value come straight from the text.
    bool constant = false;
};
struct Import : Range {
    std::string local, module, name;  // name: "*" for all, "default" or the exported name.
    std::size_t statement{};
};
struct Export : Range {
    std::string name, local, module, from;  // From another module when `module` is set.
    std::size_t statement{};
};
struct Call : Range {
    std::size_t statement{};
    Uses uses;
    bool local = false;  // Uses names of a block, so only the whole statement explains it.
};
struct ModuleFacts {
    std::string path, text;
    std::vector<Statement> statements;
    std::map<std::string, Name> names;
    std::map<std::string, Import> imports;  // By local name.
    std::vector<Export> exports;
    std::vector<Call> calls;
    std::set<std::string> assigned;         // By any of its statements.
    std::string_view textOf(const Range& r) const { return std::string_view(text).substr(r.from, r.to - r.from); }
    // Whether the text of the name's declaration is all there is to know.
    bool isCode(const std::string& name) const { return names.at(name).code && !assigned.contains(name); }
};

using StatementId = std::pair<std::string, std::size_t>;
using NameId = std::pair<std::string, std::string>;
struct Closure {
    std::set<StatementId> statements;  // That declare what is needed, directly or not.
    std::set<NameId> variables;        // Among them those with values.
    std::set<NameId> code;             // And functions and classes.
    std::set<std::string> engine;      // Names taken from @haniya/engine.
    std::string obstacle;              // What makes the closure incomplete.
    std::set<NameId> exports;          // Followed already.
};

inline constexpr const char* engineModule = "@haniya/engine";

class ModuleGraph {
public:
    // Runs Facts.js. An error of the syntax is a script.error at its place in the JavaScript.
    static Result<std::string> read(const std::string& path, std::string_view text);
    static std::string readerVersion();
    // `facts` are results of read, by path, with the texts they came from.
    static Result<ModuleGraph> link(const std::map<std::string, std::pair<std::string, std::string>>& facts);

    const std::map<std::string, ModuleFacts>& modules() const noexcept { return modules_; }
    Closure closure(const std::string& module, const Uses& uses) const;
    const Statement* statementAt(const Place&, std::size_t* index = nullptr) const;
    // The outermost call around the place, or none when only the whole statement explains it. A frame of the stack may point into the
    // arguments of its call, so an inner one could be another call, and leave out what the generator depends on.
    const Call* callAt(const Place&, std::size_t statement) const;
    // The module and name an import or export stands for; no name when it is all of a module or unknown.
    std::optional<NameId> origin(const std::string& module, const std::string& exported) const;

private:
    void visit(Closure& out, const std::string& module, const std::string& name, const std::optional<std::set<std::string>>& members) const;
    // Modules may import each other, so what was asked of one before is not asked again.
    void visitExport(Closure& out, const std::string& module, const std::string& exported) const;
    std::optional<NameId> origin(const std::string& module, const std::string& exported, std::set<NameId>& asked) const;
    std::map<std::string, ModuleFacts> modules_;
};
}
