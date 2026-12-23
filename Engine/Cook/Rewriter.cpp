#include "Strip.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <filesystem>

namespace haniya::cook {
namespace {
// The text with everything but line breaks turned into spaces, so that what follows stays in its column.
std::string blank(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == '\n' || c == '\r') out += char(c);
        else if ((c & 0xC0) != 0x80) out += ' ';  // One for each character, whatever its bytes.
    }
    return out;
}
// `code` in the place of `text`.
std::string inPlace(const std::string& code, std::string_view text) {
    auto rest = blank(text);
    const auto line = std::min(rest.find_first_of("\r\n"), rest.size());
    return code + rest.substr(std::min(code.size(), line));
}
std::string specifier(std::string_view statement) {  // With its quotes, as it was written.
    const auto end = statement.find_last_of("\"'"), start = statement.find_last_of(statement[end], end - 1);
    return std::string(statement.substr(start, end - start + 1));
}
// Lines keep no spaces at their ends.
std::string trimmed(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    std::size_t blanks = 0;
    for (const char c : text) {
        if (c == ' ') {
            ++blanks;
            continue;
        }
        if (c != '\n' && c != '\r') out.append(blanks, ' ');
        blanks = 0;
        out += c;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out.empty() ? out : out + "\n";
}
}  // namespace

Result<Rewriter> Rewriter::make(const ModuleGraph& before, const std::vector<Replacement>& replacements, const std::map<std::string, std::string>& functions) {
    std::map<std::string, std::pair<std::string, std::string>> facts;
    for (const auto& [path, m] : before.modules()) {
        std::vector<const Replacement*> mine;
        for (const auto& r : replacements) if (r.module == path) mine.push_back(&r);
        std::sort(mine.begin(), mine.end(), [](const auto* a, const auto* b) { return a->from < b->from; });
        std::string text;
        std::size_t at = 0;
        for (const auto* r : mine) {
            text += m.text.substr(at, r->from - at) + inPlace(r->code, std::string_view(m.text).substr(r->from, r->to - r->from));
            at = r->to;
        }
        text += m.text.substr(at);
        if (const auto it = functions.find(path); it != functions.end()) text += "\n" + it->second;
        auto read = ModuleGraph::read(path, text);
        if (auto* error = std::get_if<Error>(&read)) return *error;
        facts[path] = {std::move(text), std::get<0>(std::move(read))};
    }
    auto linked = ModuleGraph::link(facts);
    if (auto* error = std::get_if<Error>(&linked)) return *error;
    Rewriter out;
    out.graph_ = std::get<ModuleGraph>(std::move(linked));
    return out;
}

void Rewriter::keep(const StatementId& id) {
    if (!kept_.insert(id).second) return;
    const auto& m = graph_.modules().at(id.first);
    const auto& s = m.statements[id.second];
    for (const auto& name : s.names) needed_.insert({id.first, name});
    use(id.first, s.uses);
}

void Rewriter::use(const std::string& module, const Uses& uses) {
    const auto& m = graph_.modules().at(module);
    for (const auto& [name, members] : uses) {
        if (const auto it = m.imports.find(name); it != m.imports.end()) {
            const auto& import = it->second;
            const bool first = imports_.insert({module, name}).second;
            if (import.module == engineModule) continue;
            if (import.name != "*") {
                if (first) demand(import.module, import.name);
            } else if (members) {
                for (const auto& member : *members) demand(import.module, member);
            } else {
                demand(import.module, "*");
            }
        } else if (const auto own = m.names.find(name); own != m.names.end()) {
            needed_.insert({module, name});
            keep({module, own->second.statement});
        }
    }
}

void Rewriter::demand(const std::string& module, const std::string& exported) {
    const auto it = graph_.modules().find(module);
    if (it == graph_.modules().end() || !exports_.insert({module, exported}).second) return;
    const auto& m = it->second;
    if (exported == "*") {
        for (const auto& e : m.exports) {
            if (e.name == "*") demand(e.module, "*");
            else demand(module, e.name);
        }
        return;
    }
    for (const auto& e : m.exports) {
        if (e.name != exported) continue;
        if (e.module == engineModule) return;
        if (!e.module.empty()) demand(e.module, e.from);
        else use(module, {{e.local, std::nullopt}});
        return;
    }
    for (const auto& e : m.exports) if (e.name == "*" && !e.module.empty()) demand(e.module, exported);
}

void Rewriter::prune(const std::string& entry, const Effects& effects, const std::set<StatementId>& declares) {
    entry_ = entry;
    // Modules run when the entry imports them, directly or not.
    std::vector<std::string> open{entry};
    while (!open.empty()) {
        const auto path = std::move(open.back());
        open.pop_back();
        const auto it = graph_.modules().find(path);
        if (it == graph_.modules().end() || !reached_.insert(path).second) continue;
        for (const auto& s : it->second.statements) if (!s.module.empty()) open.push_back(s.module);
    }
    std::map<StatementId, const std::set<NameId>*> waiting;  // Matters only to those who use what it changes.
    for (const auto& path : reached_) {
        const auto& m = graph_.modules().at(path);
        for (std::size_t i = 0; i < m.statements.size(); ++i) {
            const auto& s = m.statements[i];
            if (s.kind == "import" || s.kind == "exports" || s.kind == "exportFrom") continue;
            const StatementId id{path, i};
            if (declares.contains(id)) {
                keep(id);
                continue;
            }
            const auto effect = effects.find(id);
            const bool changes = effect != effects.end() && !effect->second.empty();
            const bool global = std::any_of(s.assigns.begin(), s.assigns.end(), [&](const std::string& name) { return !m.names.contains(name) && !m.imports.contains(name); });
            if (global) keep(id);
            else if (changes) waiting.emplace(id, &effect->second);
            // A statement that makes no variable is there for its effect. Without calls and assignments it has none.
            else if (!s.quiet && s.names.empty() && (s.calls || !s.assigns.empty())) keep(id);
        }
    }
    for (bool more = true; more;) {
        more = false;
        for (auto it = waiting.begin(); it != waiting.end();) {
            const bool matters = std::any_of(it->second->begin(), it->second->end(), [&](const NameId& name) { return needed_.contains(name); });
            if (!matters) {
                ++it;
                continue;
            }
            keep(it->first);
            it = waiting.erase(it);
            more = true;
        }
    }
}

std::string Rewriter::importText(const ModuleFacts& m, std::size_t statement) const {
    std::string first, all, named;
    std::vector<const Import*> wanted;
    for (const auto& [local, i] : m.imports) if (i.statement == statement && imports_.contains({m.path, local})) wanted.push_back(&i);
    std::sort(wanted.begin(), wanted.end(), [](const Import* a, const Import* b) { return a->from < b->from; });
    for (const auto* i : wanted) {
        if (i->name == "default") first = i->local;
        else if (i->name == "*") all = "* as " + i->local;
        else named += (named.empty() ? "" : ", ") + (i->name == i->local ? i->name : i->name + " as " + i->local);
    }
    if (!named.empty()) all = "{ " + named + " }";
    if (first.empty() && all.empty()) return {};
    return "import " + first + (first.empty() || all.empty() ? "" : ", ") + all + " from " + specifier(m.textOf(m.statements[statement])) + ";";
}

std::string Rewriter::exportText(const ModuleFacts& m, std::size_t statement) const {
    const auto& s = m.statements[statement];
    std::string names;
    for (const auto& e : m.exports) {
        if (e.statement != statement) continue;
        if (e.name == "*" || e.from == "*") return s.module == engineModule || stays(s.module) ? std::string(m.textOf(s)) : "";
        if (!exports_.contains({m.path, e.name})) continue;
        const auto& own = e.module.empty() ? e.local : e.from;
        names += (names.empty() ? "" : ", ") + (own == e.name ? own : own + " as " + e.name);
    }
    if (names.empty()) return {};
    return "export { " + names + " }" + (s.kind == "exportFrom" ? " from " + specifier(m.textOf(s)) : "") + ";";
}

bool Rewriter::stays(const std::string& module) const {
    const auto first = kept_.lower_bound({module, 0});
    if (first != kept_.end() && first->first == module) return true;
    const auto name = exports_.lower_bound({module, ""});
    return graph_.modules().contains(module) && name != exports_.end() && name->first == module;
}

bool Rewriter::acts(const std::string& module, std::set<std::string>& seen) const {
    const auto it = graph_.modules().find(module);
    if (it == graph_.modules().end() || !seen.insert(module).second) return false;
    const auto& all = it->second.statements;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].module.empty() ? !all[i].quiet && kept_.contains({module, i}) : acts(all[i].module, seen)) return true;
    return false;
}

void Rewriter::effects(const std::string& from, const std::string& module, std::set<std::string>& seen, std::string& out) const {
    const auto it = graph_.modules().find(module);
    if (it == graph_.modules().end() || !seen.insert(module).second) return;
    if (stays(module)) {
        std::set<std::string> visited;
        if (!acts(module, visited)) return;
        auto path = base::pathText(base::pathOf(module).lexically_relative(base::pathOf(from).parent_path()));
        out += "import \"" + (path.starts_with(".") ? "" : std::string("./")) + path + "\";";
        return;
    }
    for (const auto& s : it->second.statements) if (!s.module.empty()) effects(from, s.module, seen, out);
}

std::map<std::string, std::string> Rewriter::texts() const {
    std::map<std::string, std::string> out;
    for (const auto& [path, m] : graph_.modules()) {
        if (!reached_.contains(path) || (!stays(path) && path != entry_)) continue;
        std::string text;
        std::size_t at = 0;
        for (std::size_t i = 0; i < m.statements.size(); ++i) {
            const auto& s = m.statements[i];
            text += blank(std::string_view(m.text).substr(at, s.from - at));
            at = s.to;
            if (kept_.contains({path, i})) {
                text += m.textOf(s);
                continue;
            }
            std::string code = s.kind == "import" ? importText(m, i) : s.kind == "exports" || s.kind == "exportFrom" ? exportText(m, i) : "";
            // Without names, what matters is that the module runs now and not later.
            std::set<std::string> seen{path};
            if (code.empty() && !s.module.empty()) effects(path, s.module, seen, code);
            text += inPlace(code, m.textOf(s));
        }
        out[path] = trimmed(text);
    }
    return out;
}
}
