#pragma once
// What the modules of a project do while they load: which calls make which content and give which
// values, and which variables statements and calls change.
#include "Observer.hpp"

namespace haniya::cook {
using script::Captured;

struct SiteCall {
    std::string module;
    std::size_t from{}, to{};
    int depth = 0;           // Functions around it.
    bool statement = false;  // Nobody uses its value.
    bool assigns = false;    // Its arguments change something.
    auto operator<=>(const SiteCall&) const = default;
};
using Chain = std::vector<SiteCall>;  // From the outside in.

// The calls around places such as "dist/main.js:3:9".
Result<std::map<std::string, Chain>> callsAround(const ModuleGraph& graph, const std::set<std::string>& places);

// What a call did, each time it ran.
struct SiteRun {
    std::string value;
    std::set<std::size_t> within;  // Other calls that were running.
};
struct SiteResult {
    std::vector<SiteRun> runs;
    std::set<std::size_t> nodes;
    std::set<NameId> changes;      // Variables that have another value afterwards.
    std::string why;               // Why its value can't stand for it.
};

// Watches the modules load: what calls give, and which variables statements and calls change.
class Watcher final : public Observer {
public:
    using Observer::Observer;
    std::vector<script::BuildPlan::Site> places;
    std::map<StatementId, std::set<NameId>> suspects;  // Statements whose calls are to be compared one by one.

    std::vector<SiteResult> sites;
    std::map<StatementId, std::set<NameId>> changed, unsure;
    std::map<std::string, std::set<NameId>> byGenerator, unsureGenerator;  // By asset.
    std::map<std::string, std::set<std::string>> sharedByGenerator;       // What it changed that all modules share, by asset.
    std::set<StatementId> declares;                                       // Matter to the game whatever uses them.
    std::map<NameId, Captured> finals;
    script::SharedChanges sharedFinals;

    void statement(script::Modules& modules, const std::string& module, int next) override;

    void enter(script::Modules& modules, std::size_t site) override;
    void leave(script::Modules& modules, std::size_t site, const Captured& value) override;

    Result<GeneratorProduct> generate(script::Modules& modules, script::GeneratorCall& call) override;

    void finished(script::Modules& modules) override;

private:
    struct Open {
        std::size_t site, nodes, others, shared;
        std::map<NameId, Captured> before;
    };
    struct Running {
        std::size_t index{};
        std::map<NameId, Captured> before;
        std::size_t others{}, shared{};
    };
    void follow(const script::SharedChanges& now);
    std::map<NameId, Captured> look(script::Modules& modules, const std::set<NameId>& names) const;
    void compare(script::Modules& modules, const std::map<NameId, Captured>& before, std::set<NameId>& changes, std::set<NameId>& unknown) const;

    std::map<std::string, Running> running_;
    std::vector<Open> open_;
    script::SharedChanges shared_;
    std::vector<std::string> changedShared_;  // One after the other, apart from what static generators change.
};

script::BuildPlan watchingPlan(const ModuleGraph& graph, const std::vector<script::BuildPlan::Site>& sites);
}
