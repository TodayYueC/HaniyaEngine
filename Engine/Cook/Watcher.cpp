#include "Watcher.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace haniya::cook {
Result<std::map<std::string, Chain>> callsAround(const ModuleGraph& graph, const std::set<std::string>& places) {
    std::map<std::string, std::vector<std::string>> byModule;
    for (const auto& place : places)
        if (const auto module = Place::parse(place).module; graph.modules().contains(module)) byModule[module].push_back(place);
    std::map<std::string, Chain> out;
    for (const auto& [module, list] : byModule) {
        nlohmann::json ask{{"text", graph.modules().at(module).text}, {"places", nlohmann::json::array()}};
        for (const auto& place : list) {
            const auto spot = Place::parse(place).spot;
            ask["places"].push_back({spot.line, spot.column});
        }
        auto answer = script::runTool({{"acorn.js", cookScript("acorn.js")}, {"Calls.js", cookScript("Calls.js")}}, ask.dump());
        if (auto* error = std::get_if<Error>(&answer)) return *error;
        const auto chains = nlohmann::json::parse(std::get<0>(answer));
        for (std::size_t i = 0; i < list.size(); ++i)
            for (const auto& c : chains.at(i)) out[list[i]].push_back({module, c.at(0), c.at(1), c.at(2), c.at(3), c.at(4)});
    }
    return out;
}

void Watcher::follow(const script::SharedChanges& now) {
    for (const auto& name : differences(shared_, now)) changedShared_.push_back(name);
    shared_ = now;
}

void Watcher::statement(script::Modules& modules, const std::string& module, int next) {
    const auto& m = graph_.modules().at(module);
    follow(modules.shared());
    if (const auto it = running_.find(module); it != running_.end()) {
        const auto& [index, before, others, shared] = it->second;
        compare(modules, before, changed[{module, index}], unsure[{module, index}]);
        if (modules.others() != others || changedShared_.size() != shared) declares.insert({module, index});
        running_.erase(it);
    }
    if (next < 0 || m.statements[std::size_t(next)].quiet) return;
    const auto& s = m.statements[std::size_t(next)];
    auto variables = graph_.closure(module, s.uses).variables;
    for (const auto& name : s.names) variables.erase({module, name});
    running_[module] = {std::size_t(next), look(modules, variables), modules.others(), changedShared_.size()};
}

void Watcher::enter(script::Modules& modules, std::size_t site) {
    sites.resize(places.size());
    follow(modules.shared());
    Open open{site, modules.nodes(), modules.others(), changedShared_.size(), {}};
    if (const auto it = running_.find(places[site].module); it != running_.end())
        if (const auto s = suspects.find({places[site].module, it->second.index}); s != suspects.end()) open.before = look(modules, s->second);
    open_.push_back(std::move(open));
}

void Watcher::leave(script::Modules& modules, std::size_t site, const Captured& value) {
    const auto open = std::move(open_.back());
    open_.pop_back();
    auto& out = sites[site];
    SiteRun run{value.text, {}};
    for (const auto& each : open_) run.within.insert(each.site);
    out.runs.push_back(std::move(run));
    for (auto i = open.nodes; i < modules.nodes(); ++i) out.nodes.insert(i);
    if (!value.why.empty()) out.why = "its value " + value.why;
    if (modules.others() != open.others) out.why = "it does more than declare content";
    follow(modules.shared());
    if (changedShared_.size() != open.shared) out.why = "it changes " + changedShared_[open.shared] + ", which all modules share";
    std::set<NameId> ignored;
    compare(modules, open.before, out.changes, ignored);
}

Result<GeneratorProduct> Watcher::generate(script::Modules& modules, script::GeneratorCall& call) {
    const auto place = Place::parse(call.place);
    std::size_t index = 0;
    std::map<NameId, Captured> before;
    if (const auto* s = graph_.statementAt(place, &index)) before = look(modules, graph_.closure(place.module, s->uses).variables);
    auto out = Observer::generate(modules, call);
    follow(sharedBefore_);
    if (auto names = differences(sharedBefore_, sharedAfter_); !names.empty()) sharedByGenerator[call.key].merge(names);
    shared_ = sharedAfter_;
    compare(modules, before, byGenerator[call.key], unsureGenerator[call.key]);
    return out;
}

void Watcher::finished(script::Modules& modules) {
    sharedFinals = modules.shared();
    for (const auto& [path, m] : graph_.modules())
        for (const auto& [name, facts] : m.names)
            if (!m.isCode(name) && name != "*default*") finals[{path, name}] = modules.look(path, name, facts.functions);
}

std::map<NameId, Captured> Watcher::look(script::Modules& modules, const std::set<NameId>& names) const {
    std::map<NameId, Captured> out;
    for (const auto& name : names)
        if (name.second != "*default*") out.emplace(name, modules.look(name.first, name.second, graph_.modules().at(name.first).names.at(name.second).functions));
    return out;
}

void Watcher::compare(script::Modules& modules, const std::map<NameId, Captured>& before, std::set<NameId>& changes, std::set<NameId>& unknown) const {
    for (const auto& [name, was] : before) {
        const auto now = modules.look(name.first, name.second, graph_.modules().at(name.first).names.at(name.second).functions);
        if (now.text != was.text || now.unset != was.unset) changes.insert(name);
        else if (!now.why.empty() && !now.unset) unknown.insert(name);
    }
}

script::BuildPlan watchingPlan(const ModuleGraph& graph, const std::vector<script::BuildPlan::Site>& sites) {
    auto plan = planOf(graph);
    plan.sites = sites;
    for (const auto& [path, m] : graph.modules()) {
        auto& stops = plan.modules.at(path).stops;
        stops.clear();
        for (std::size_t i = 0; i < m.statements.size(); ++i)
            if (!m.statements[i].quiet || (i && !m.statements[i - 1].quiet)) stops.push_back({i ? m.statements[i - 1].to : 0, int(i)});
    }
    return plan;
}
}
