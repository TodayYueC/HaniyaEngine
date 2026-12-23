#pragma once
// Taking static content out of the modules of a project. What is left makes the same components,
// systems and load or dynamic content, at the same lines and columns, and never runs a static generator.
#include "Observer.hpp"

namespace haniya::cook {
struct Stripped {
    std::map<std::string, std::string> modules;  // Those that still do something.
    std::vector<std::string> removed;            // Those that do not, or that nothing imports.
    std::set<std::string> kept;                  // Static nodes the game needs by key.
    std::set<std::string> copied;                // Among them those a later node repeats: it needs their description too.
    std::vector<std::string> notes;              // What the author may want to know.
};
// Works on what evaluateScripts found.
Result<Stripped> stripScripts(Opened&, const Hosting&, Store&, Sources&, const Options&, Builder&, const KnownNodes&, const script::Program&);

// The parts of it that need no JavaScript to run.
class Rewriter {
public:
    struct Replacement {
        std::string module;
        std::size_t from{}, to{};
        std::string code;      // Takes the place of the range; what is left of the range becomes blank.
    };
    // Statements whose effect was observed: the variables they changed, by statement.
    using Effects = std::map<StatementId, std::set<NameId>>;

    // `functions` go to the end of each module.
    static Result<Rewriter> make(const ModuleGraph& before, const std::vector<Replacement>&, const std::map<std::string, std::string>& functions);
    // Leaves only what has an effect in the game. `declares` are statements that declare more than static content.
    void prune(const std::string& entry, const Effects& effects, const std::set<StatementId>& declares);
    std::map<std::string, std::string> texts() const;
    const std::set<NameId>& needed() const { return needed_; }  // Variables that what is left uses.

private:
    void keep(const StatementId&);
    void use(const std::string& module, const Uses&);
    void demand(const std::string& module, const std::string& exported);
    // The names a statement still brings, as JavaScript; empty when there are none.
    std::string importText(const ModuleFacts&, std::size_t statement) const;
    std::string exportText(const ModuleFacts&, std::size_t statement) const;
    bool stays(const std::string& module) const;
    bool acts(const std::string& module, std::set<std::string>& seen) const;  // It, or a module it imports, does more than define.
    // Modules that must run where `from` imported this one, in order.
    void effects(const std::string& from, const std::string& module, std::set<std::string>& seen, std::string& out) const;

    ModuleGraph graph_;
    std::string entry_;
    std::set<std::string> reached_;
    std::set<StatementId> kept_;
    std::set<NameId> needed_, imports_;                         // Local names of imports in use.
    std::set<std::pair<std::string, std::string>> exports_;     // Exported names in use, by module.
};
}
