#include "Modules.hpp"
#include "CookScripts.inc"
#include <haniya/base/Sha256.hpp>
#include <haniya/script/Build.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>

namespace haniya::cook {
namespace {
using Json = nlohmann::json;

std::string_view embedded(std::string_view name) {
    for (const auto& file : cookScripts)
        if (name == file.name) return {reinterpret_cast<const char*>(file.code), file.size};
    return {};
}

void range(const Json& j, Range& out) {
    const auto spot = [&](const char* key) { return Spot{j.at(key).at(0).get<std::uint32_t>(), j.at(key).at(1).get<std::uint32_t>()}; };
    out.from = j.at("from").get<std::size_t>();
    out.to = j.at("to").get<std::size_t>();
    out.start = spot("start");
    out.end = spot("end");
}
Uses usesOf(const Json& j) {
    Uses out;
    const auto& members = j.at("members");
    for (const auto& name : j.at("uses")) {
        const auto key = name.get<std::string>();
        const auto it = members.find(key);
        if (it == members.end() || it->is_null()) out[key] = std::nullopt;
        else out[key] = it->get<std::set<std::string>>();
    }
    return out;
}
// Changing what every module shares cannot be followed by names.
const std::set<std::string, std::less<>> shared = {"globalThis", "eval", "Function", "Reflect", "Object", "Array", "Math", "JSON", "Number", "String",
    "Boolean", "BigInt", "Symbol", "Map", "Set", "Date", "RegExp", "Promise", "Error", "ArrayBuffer", "Float32Array", "Uint8Array", "console", "performance"};
}  // namespace

Place Place::parse(std::string_view text) {
    Place out;
    const auto last = text.rfind(':');
    const auto before = last == text.npos || last == 0 ? text.npos : text.rfind(':', last - 1);
    if (before == text.npos) return out;
    std::from_chars(text.data() + before + 1, text.data() + last, out.spot.line);
    std::from_chars(text.data() + last + 1, text.data() + text.size(), out.spot.column);
    out.module = text.substr(0, before);
    return out;
}

std::string cookScript(std::string_view name) { return std::string(embedded(name)); }

std::string ModuleGraph::readerVersion() {
    return "acorn 8.15.0, " + base::sha256(embedded("Facts.js")).substr(0, 16);
}

Result<std::string> ModuleGraph::read(const std::string& path, std::string_view text) {
    auto out = script::runTool({{"acorn.js", embedded("acorn.js")}, {"Facts.js", embedded("Facts.js")}}, text);
    if (auto* error = std::get_if<Error>(&out)) return *error;
    const auto facts = Json::parse(std::get<0>(out));
    if (facts.contains("error"))
        return Error{ErrorCode::Script, path + ":" + std::to_string(facts.at("line").get<int>()) + ":" + std::to_string(facts.at("column").get<int>()),
                     facts.at("error").get<std::string>()};
    return out;
}

Result<ModuleGraph> ModuleGraph::link(const std::map<std::string, std::pair<std::string, std::string>>& facts) {
    ModuleGraph graph;
    const auto resolve = [&](const std::string& from, const std::string& specifier) {
        auto path = script::resolveImport(from, specifier);
        return path != engineModule && !facts.contains(path) && facts.contains(path + ".js") ? path + ".js" : path;
    };
    for (const auto& [path, both] : facts) {
        const auto j = Json::parse(both.second);
        auto& m = graph.modules_[path];
        m.path = path;
        m.text = both.first;
        for (const auto& s : j.at("statements")) {
            auto& out = m.statements.emplace_back();
            range(s, out);
            out.kind = s.at("kind").get<std::string>();
            out.keyword = s.value("keyword", "");
            if (s.contains("module")) out.module = resolve(path, s.at("module").get<std::string>());
            out.names = s.at("names").get<std::vector<std::string>>();
            out.uses = usesOf(s);
            out.assigns = s.at("assigns").get<std::set<std::string>>();
            out.quiet = s.value("quiet", false);
            out.calls = s.value("calls", false);
            out.exported = s.value("exported", false);
            m.assigned.insert(out.assigns.begin(), out.assigns.end());
        }
        for (const auto& [name, n] : j.at("names").items())
            m.names[name] = {n.at("statement").get<std::size_t>(), n.at("code").get<bool>(), n.at("functions").get<bool>(), n.at("constant").get<bool>()};
        for (const auto& i : j.at("imports")) {
            Import out;
            range(i, out);
            out.local = i.at("local").get<std::string>();
            out.module = resolve(path, i.at("module").get<std::string>());
            out.name = i.at("name").get<std::string>();
            out.statement = i.at("statement").get<std::size_t>();
            m.imports.emplace(out.local, std::move(out));
        }
        for (const auto& e : j.at("exports")) {
            auto& out = m.exports.emplace_back();
            if (e.contains("from") && e.at("from").is_number()) range(e, out);
            out.name = e.at("name").get<std::string>();
            out.local = e.value("local", "");
            if (e.contains("module")) {
                out.module = resolve(path, e.at("module").get<std::string>());
                out.from = e.at("from").get<std::string>();
            }
            out.statement = e.at("statement").get<std::size_t>();
        }
        for (const auto& c : j.at("calls")) {
            auto& out = m.calls.emplace_back();
            range(c, out);
            out.statement = c.at("statement").get<std::size_t>();
            out.uses = usesOf(c);
            out.local = c.at("local").get<bool>();
        }
    }
    return graph;
}

std::optional<NameId> ModuleGraph::origin(const std::string& module, const std::string& exported) const {
    const auto it = modules_.find(module);
    if (it == modules_.end()) return {};
    const auto& m = it->second;
    for (const auto& e : m.exports) {
        if (e.name != exported) continue;
        if (!e.module.empty()) return e.from == "*" || e.module == engineModule ? std::nullopt : origin(e.module, e.from);
        if (const auto imported = m.imports.find(e.local); imported != m.imports.end())
            return imported->second.name == "*" || imported->second.module == engineModule ? std::nullopt : origin(imported->second.module, imported->second.name);
        return NameId{module, e.local};
    }
    for (const auto& e : m.exports)
        if (e.name == "*" && !e.module.empty())
            if (auto found = origin(e.module, exported)) return found;
    return {};
}

void ModuleGraph::visitExport(Closure& out, const std::string& module, const std::string& exported) const {
    const auto it = modules_.find(module);
    if (it == modules_.end()) return;
    const auto& m = it->second;
    if (exported == "*") {
        for (const auto& e : m.exports) visitExport(out, e.name == "*" ? e.module : module, e.name);
        return;
    }
    for (const auto& e : m.exports) {
        if (e.name != exported) continue;
        if (e.module == engineModule) out.engine.insert(e.from);
        else if (!e.module.empty()) visitExport(out, e.module, e.from);
        else visit(out, module, e.local, std::nullopt);
        return;
    }
    for (const auto& e : m.exports)
        if (e.name == "*" && !e.module.empty()) visitExport(out, e.module, exported);
}

void ModuleGraph::visit(Closure& out, const std::string& module, const std::string& name, const std::optional<std::set<std::string>>& members) const {
    const auto& m = modules_.at(module);
    if (const auto it = m.imports.find(name); it != m.imports.end()) {
        const auto& import = it->second;
        if (import.name != "*") {
            if (import.module == engineModule) out.engine.insert(import.name);
            else visitExport(out, import.module, import.name);
        } else if (import.module == engineModule) {
            if (members) out.engine.insert(members->begin(), members->end());
            else out.engine.insert("*");
        } else if (members) {
            for (const auto& member : *members) visitExport(out, import.module, member);
        } else {
            visitExport(out, import.module, "*");
        }
        return;
    }
    const auto it = m.names.find(name);
    if (it == m.names.end()) {
        if (name == "globalThis" || name == "eval" || name == "Function") out.obstacle = "it uses " + name;
        return;
    }
    if (!m.isCode(name)) out.variables.insert({module, name});
    if (!out.statements.insert({module, it->second.statement}).second) return;
    const auto& statement = m.statements[it->second.statement];
    for (const auto& other : statement.names) if (!m.isCode(other)) out.variables.insert({module, other});
    for (const auto& [used, inside] : statement.uses) visit(out, module, used, inside);
}

Closure ModuleGraph::closure(const std::string& module, const Uses& uses) const {
    Closure out;
    for (const auto& [name, members] : uses) visit(out, module, name, members);
    for (const auto& [path, m] : modules_)
        for (const auto& name : m.assigned)
            if (shared.contains(name) && !m.names.contains(name) && !m.imports.contains(name)) out.obstacle = path + " changes the global " + name;
    return out;
}

const Statement* ModuleGraph::statementAt(const Place& place, std::size_t* index) const {
    const auto it = modules_.find(place.module);
    if (it == modules_.end()) return nullptr;
    const auto& all = it->second.statements;
    const auto after = std::upper_bound(all.begin(), all.end(), place.spot, [](Spot spot, const Statement& s) { return spot < s.start; });
    if (after == all.begin()) return nullptr;
    const auto found = std::prev(after);
    if (!(place.spot < found->end)) return nullptr;
    if (index) *index = std::size_t(found - all.begin());
    return &*found;
}

const Call* ModuleGraph::callAt(const Place& place, std::size_t statement) const {
    const Call* best = nullptr;
    for (const auto& call : modules_.at(place.module).calls)
        if (call.statement == statement && call.start <= place.spot && place.spot < call.end && (!best || call.to - call.from < best->to - best->from)) best = &call;
    return best && !best->local ? best : nullptr;
}
}
