// Finds the calls that make static content, puts their results in their place, removes what nothing
// needs any more and runs what is left to see that it declares the same as before.
#include "Strip.hpp"
#include "Watcher.hpp"
#include <haniya/content/Codec.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>

namespace haniya::cook {
namespace {
using Json = nlohmann::json;
using content::Lifetime;
using script::Declared;

bool isAsset(const content::Node& node) { return node.op.starts_with("asset."); }

// Names the engine chose depend on how many nodes there are, so they count from the first one mentioned.
// Functions show their code, without what the build put around calls to watch them.
std::string plain(const std::string& text) {
    constexpr std::string_view enter = "(__haniya_enter(", leave = "),__haniya_leave(", close = "/*__haniya*/))";
    std::map<std::string, std::string> seen;
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        if (text.compare(i, close.size(), close) == 0) {
            i += close.size();
            continue;
        }
        if (text.compare(i, enter.size(), enter) == 0) {
            i = text.find(',', text.find(leave, i) + leave.size()) + 1;
            continue;
        }
        if (text.compare(i, 3, "__n") != 0) {
            out += text[i++];
            continue;
        }
        auto end = i + 3;
        while (end < text.size() && text[end] >= '0' && text[end] <= '9') ++end;
        const auto [it, fresh] = seen.try_emplace(text.substr(i, end - i), "__#" + std::to_string(seen.size()));
        out += it->second;
        i = end;
    }
    return out;
}

// What a release has to declare as the project does, one line each. Values that differ from run to run do not count.
std::vector<std::string> contract(const script::Program& program, bool varies) {
    std::vector<std::string> out;
    std::map<std::string, std::string> names;  // Of nodes that the engine named by how many there were.
    for (std::size_t i = 0; i < program.declared.size(); ++i) {
        const auto& d = program.declared[i];
        if (d.kind == Declared::Kind::Node) {
            auto node = program.nodes[i];
            if (node.lifetime == Lifetime::Static) continue;
            node.location.clear();
            if (node.internal) node.key = names[node.key] = "#" + std::to_string(names.size());
            for (auto& input : node.inputs) if (const auto it = names.find(input); it != names.end()) input = it->second;
            if (varies) node.params.clear(), node.arrays.clear(), node.blobs.clear(), node.rings.clear(), node.options.clear();
            const auto bytes = content::encode(std::vector{node});
            out.push_back(std::string(bytes.begin(), bytes.end()));
        } else {
            out.push_back(std::to_string(int(d.kind)) + " " + d.name + " " + d.text);
        }
    }
    return out;
}
std::string named(const std::string& line) {
    std::string out;
    for (const char c : line.substr(0, 200)) if (c >= ' ' && c < 127) out += c;
    return out;
}

class Stripper {
public:
    Stripper(Opened& project, const Hosting& hosting, const Linked& linked, const script::Program& program)
        : project_(project), hosting_(hosting), linked_(linked), program_(program) {}

    using MakeWatcher = std::function<std::unique_ptr<Watcher>(Context*&)>;
    Result<Stripped> run(Context& context, const MakeWatcher& make) {
        if (auto error = candidates()) return *error;
        if (auto error = watch(context, make)) return *error;
        needs();
        // A generator function that other code calls while the game loads has to stay.
        for (bool stubs = true;;) {
            if (auto error = choose()) return *error;
            auto rewritten = rewrite(stubs);
            if (auto* error = std::get_if<Error>(&rewritten)) return *error;
            if (refuse()) continue;
            auto wrong = verify(context);
            if (!wrong) break;
            if (!stubs) return *wrong;
            stubs = false;
        }
        report();
        return std::move(out_);
    }

private:
    const ModuleGraph& graph() const { return linked_.graph; }
    // Files stay: asset.* gives what the build made of them. Not so those that are only inputs, and another name for one, which defineAsset would declare twice.
    bool taken(std::size_t node) const {
        const auto& n = program_.nodes[node];
        return n.lifetime == Lifetime::Static && (!isAsset(n) || n.internal || !program_.declared[node].from.empty());
    }

    // Calls that may stand for the static content they make.
    Status candidates() {
        std::set<std::string> places;
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            if (!taken(i)) continue;
            places.insert(program_.declared[i].place);
            places.insert(program_.declared[i].code);
        }
        for (const auto& g : program_.generators) if (g.lifetime == Lifetime::Static) places.insert(g.function);
        auto found = callsAround(graph(), places);
        if (auto* error = std::get_if<Error>(&found)) return *error;
        chains_ = std::get<0>(std::move(found));
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            if (!taken(i)) continue;
            const auto& d = program_.declared[i];
            for (const auto& call : chains_[d.place]) if (!call.depth) index_.try_emplace(call, 0);
            for (const auto& call : chains_[d.code]) if (call.depth == chains_[d.code].back().depth) index_.try_emplace(call, 0);
        }
        for (auto& [call, number] : index_) {
            number = calls_.size();
            calls_.push_back(call);
        }
        return {};
    }

    Status watch(Context& context, const MakeWatcher& make) {
        std::vector<script::BuildPlan::Site> sites;
        for (const auto& call : calls_) sites.push_back({call.module, call.from, call.to});
        for (int pass = 0; pass < 2; ++pass) {
            std::map<StatementId, std::set<NameId>> suspects;
            if (pass) {
                // Statements that change variables, apart from what only generators in them change.
                std::set<NameId> ofGenerators;
                for (const auto& [asset, names] : watcher_->byGenerator) ofGenerators.insert(names.begin(), names.end());
                for (const auto& call : calls_) {
                    const auto id = statementOf(call);
                    const auto it = watcher_->changed.find(id);
                    if (it == watcher_->changed.end()) continue;
                    for (const auto& name : it->second) if (!ofGenerators.contains(name)) suspects[id].insert(name);
                }
                if (suspects.empty()) break;
            }
            Context* reading = &context;
            watcher_ = make(reading);
            watcher_->places = sites;
            watcher_->suspects = std::move(suspects);
            auto loaded = loadModules(project_, hosting_, reading, linked_.modules, watchingPlan(graph(), sites), *watcher_);
            if (auto* error = std::get_if<Error>(&loaded)) return *error;
            varies_ = std::get<0>(loaded).varies;
            if (std::get<0>(loaded).nodes.size() != program_.nodes.size())
                return Error{ErrorCode::Conflict, project_.manifest.entry, "the modules declare different content each time they load"};
        }
        watcher_->sites.resize(calls_.size());
        return {};
    }
    StatementId statementOf(const SiteCall& call) const {
        const auto& all = graph().modules().at(call.module).statements;
        const auto it = std::find_if(all.begin(), all.end(), [&](const Statement& s) { return s.from <= call.from && call.to <= s.to; });
        return {call.module, std::size_t(it - all.begin())};
    }

    // Calls that change a variable go together with the change, unless what is left needs it.
    bool refuse() {
        bool any = false;
        for (const auto i : chosen_)
            for (const auto& name : watcher_->sites[i].changes)
                if (rewriter_->needed().contains(name)) any = refused_.try_emplace(i, name).second || any;
        return any;
    }

    // For each piece of static content the widest call that makes nothing else.
    Status choose() {
        chosen_.clear();
        std::vector<std::string> why(calls_.size());
        for (std::size_t i = 0; i < calls_.size(); ++i) {
            const auto& site = watcher_->sites[i];
            why[i] = site.why;
            if (calls_[i].depth && calls_[i].assigns) why[i] = "its arguments change a variable";
            if (const auto it = refused_.find(i); it != refused_.end())
                why[i] = "it changes the variable " + it->second.second + " of " + it->second.first + ", which the game uses too";
            for (const auto node : site.nodes)
                if (program_.nodes[node].lifetime != Lifetime::Static)
                    why[i] = "it also makes the " + std::string(content::lifetimeName(program_.nodes[node].lifetime)) + " asset " + program_.nodes[node].key;
        }
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            if (!taken(i)) continue;
            const auto& d = program_.declared[i];
            std::optional<std::size_t> found;
            std::string reason = "the call that makes it was not found";
            for (const auto& call : chains_[d.place]) {
                if (call.depth) break;
                const auto at = index_.at(call);
                if (!watcher_->sites[at].nodes.contains(i)) continue;  // Only what it is made from.
                if (why[at].empty() && !watcher_->sites[at].runs.empty()) {
                    found = at;
                    break;
                }
                reason = why[at];
            }
            // Otherwise the very call that declared it. The place may be that of an argument.
            const auto& own = chains_[d.code];
            for (auto call = own.rbegin(); !found && call != own.rend() && call->depth == own.back().depth; ++call) {
                const auto at = index_.at(*call);
                if (!watcher_->sites[at].nodes.contains(i)) continue;
                if (why[at].empty()) found = at;
                else reason = why[at];
                break;
            }
            if (!found)
                return Error{ErrorCode::Unsupported, d.location, "the static asset \"" + program_.nodes[i].key + "\" can't be taken out of the released modules: " + reason +
                                                                     ". Make it together with what depends on it in one function that returns plain values, or give it lifetime \"load\""};
            chosen_.insert(*found);
        }
        // Inside of a chosen call nothing is left to replace.
        std::erase_if(chosen_, [&](std::size_t i) {
            return std::any_of(chosen_.begin(), chosen_.end(), [&](std::size_t j) {
                return i != j && calls_[j].module == calls_[i].module && calls_[j].from <= calls_[i].from && calls_[i].to <= calls_[j].to;
            });
        });
        return {};
    }

    // Static nodes that a release keeps: those with names, and what later nodes are made from.
    void needs() {
        std::map<std::string, const content::Node*> all;
        for (const auto& n : program_.nodes) all.emplace(n.key, &n);
        std::vector<std::string> open;
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            const auto& n = program_.nodes[i];
            if (n.lifetime == Lifetime::Static) {
                if (!n.internal) out_.kept.insert(n.key);
                continue;
            }
            for (const auto& input : n.inputs) out_.kept.insert(input);
            if (const auto& from = program_.declared[i].from; !from.empty() && all.at(from)->lifetime == Lifetime::Static) out_.copied.insert(from), open.push_back(from);
        }
        // A description names its inputs, whose products must be there.
        for (const auto& key : open) {
            out_.kept.insert(key);
            for (const auto& input : all.at(key)->inputs) out_.kept.insert(input);
        }
        std::erase_if(out_.kept, [&](const std::string& key) { return all.at(key)->lifetime != Lifetime::Static; });
    }

    Result<bool> rewrite(bool stubs) {
        std::vector<Rewriter::Replacement> replacements;
        std::map<std::string, std::string> functions;
        std::map<std::string, int> numbers;
        for (const auto i : chosen_) {
            const auto& call = calls_[i];
            if (call.statement) {
                replacements.push_back({call.module, call.from, call.to, "0"});
                continue;
            }
            std::vector<std::string> values;
            for (const auto& run : watcher_->sites[i].runs)
                if (std::none_of(run.within.begin(), run.within.end(), [&](std::size_t j) { return chosen_.contains(j); })) values.push_back(run.value);
            if (values.empty()) continue;  // Only calls that are gone led here.
            const auto& text = graph().modules().at(call.module).text;
            std::string name;
            do name = "$" + std::to_string(numbers[call.module]++);
            while (text.find(name) != text.npos);
            replacements.push_back({call.module, call.from, call.to, name + "()"});
            auto& code = functions[call.module];
            if (values.size() == 1 && !call.depth) {
                code += "function " + name + "() { return " + values[0] + "; }\n";
                continue;
            }
            std::string all;
            for (const auto& value : values) all += (all.empty() ? "" : ", ") + value;
            code += "function " + name + "() { const s = " + name + "; if (!s.all) s.all = [" + all + "], s.next = 0; if (s.next >= s.all.length) " +
                    "throw new Error(\"assets must be defined at module load\"); return s.all[s.next++]; }\n";
        }
        if (stubs)
            if (auto error = stub(replacements)) return *error;
        rewritten_.clear();
        for (const auto& r : replacements) rewritten_.emplace_back(graph().modules().at(r.module).text.substr(r.from, r.to - r.from), r.code);
        auto made = Rewriter::make(graph(), replacements, functions);
        if (auto* error = std::get_if<Error>(&made)) return *error;
        rewriter_ = std::get<Rewriter>(std::move(made));

        std::set<StatementId> declares = watcher_->declares;
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            if (program_.nodes[i].lifetime == Lifetime::Static) continue;
            const auto place = Place::parse(program_.declared[i].place);
            std::size_t index = 0;
            if (graph().statementAt(place, &index)) declares.insert({place.module, index});
        }
        Rewriter::Effects effects = watcher_->changed;
        for (const auto& [id, names] : watcher_->unsure) effects[id].insert(names.begin(), names.end());
        rewriter_->prune(project_.manifest.entry, effects, declares);
        out_.modules = rewriter_->texts();
        return true;
    }

    // Functions given to static assets run in the build only: elsewhere gen.* refuses to work.
    Status stub(std::vector<Rewriter::Replacement>& replacements) const {
        std::set<std::string> later;
        for (const auto& g : program_.generators) if (g.lifetime != Lifetime::Static) later.insert(g.function);
        std::map<std::string, std::string> places;
        for (const auto& g : program_.generators) if (g.lifetime == Lifetime::Static && !later.contains(g.function)) places.emplace(g.function, g.key);
        for (const auto& [place, key] : places) {
            const auto at = Place::parse(place);
            const auto it = graph().modules().find(at.module);
            if (it == graph().modules().end()) continue;
            auto found = script::runTool({{"acorn.js", cookScript("acorn.js")}, {"Function.js", cookScript("Function.js")}},
                                         Json{{"text", it->second.text}, {"line", at.spot.line}, {"column", at.spot.column}}.dump());
            if (auto* error = std::get_if<Error>(&found)) return *error;
            const auto range = Json::parse(std::get<0>(found));
            if (range.is_null()) continue;
            const std::size_t from = range.at(0), to = range.at(1);
            const bool gone = std::any_of(replacements.begin(), replacements.end(), [&](const auto& r) { return r.module == at.module && r.from < to && from < r.to; });
            if (!gone) replacements.push_back({at.module, from, to, "{ throw new Error(\"made by the build\"); }"});
        }
        return {};
    }

    std::vector<content::Packed> packed() const {
        std::vector<content::Packed> out;
        for (const auto& n : program_.nodes) if (n.lifetime == Lifetime::Static && out_.kept.contains(n.key)) out.push_back({n});
        return out;
    }

    // Two functions are the same when they differ only by what was put in the place of static content.
    std::string sameCode(const std::string& text) const {
        auto out = plain(text);
        for (const auto& [was, code] : rewritten_)
            for (const auto* part : {&was, &code}) {
                for (std::size_t at = 0; (at = out.find(*part, at)) != out.npos; ++at) {
                    const auto rest = std::min(out.find_first_not_of(" \t\r\n", at + part->size()), out.size());
                    out.replace(at, rest - at, "$");
                }
            }
        return out;
    }

    // Runs what is left. Empty when it declares what the project does and its variables look the same.
    Status verify(Context& context) {
        const auto fail = [&](const std::string& where, const std::string& what) {
            return Error{ErrorCode::Conflict, where, "the modules without static content do not load as the project does: " + what};
        };
        std::map<std::string, std::pair<std::string, std::string>> facts;
        std::vector<script::Source> modules;
        for (const auto& [path, text] : out_.modules) {
            auto read = ModuleGraph::read(path, text);
            if (auto* error = std::get_if<Error>(&read)) return fail(error->path, error->message);
            facts[path] = {text, std::get<0>(std::move(read))};
            const auto source = std::find_if(linked_.modules.begin(), linked_.modules.end(), [&](const auto& m) { return m.path == path; });
            modules.push_back({path, text, source->map});
        }
        auto linked = ModuleGraph::link(facts);
        if (auto* error = std::get_if<Error>(&linked)) return *error;
        const auto& left = std::get<ModuleGraph>(linked);

        struct Checker final : script::BuildObserver {
            const ModuleGraph& graph;
            std::map<NameId, Captured> finals;
            script::SharedChanges shared;
            explicit Checker(const ModuleGraph& g) : graph(g) {}
            void statement(script::Modules&, const std::string&, int) override {}
            Result<GeneratorProduct> generate(script::Modules&, script::GeneratorCall& call) override {
                return Error{ErrorCode::Conflict, call.location, "the static generator of \"" + call.key + "\" is still there"};
            }
            void finished(script::Modules& all) override {
                shared = all.shared();
                for (const auto& [path, m] : graph.modules())
                    for (const auto& [name, f] : m.names)
                        if (!m.isCode(name) && name != "*default*") finals[{path, name}] = all.look(path, name, f.functions);
            }
        } checker(left);
        const auto plan = planOf(left);
        Context* reading = &context;
        auto loaded = loadModules(project_, hosting_, reading, std::move(modules), plan, checker, packed());
        if (auto* error = std::get_if<Error>(&loaded)) return fail(error->path, error->message);
        const auto& program = std::get<script::Program>(loaded);
        for (std::size_t i = 0; i < program.nodes.size(); ++i)
            if (program.nodes[i].lifetime == Lifetime::Static) return fail(program.declared[i].location, "static content is still declared there");
        // Generators ran in the build, not in the game: what they change must not matter there.
        for (const auto& [asset, names] : watcher_->byGenerator)
            for (const auto& name : names)
                if (rewriter_->needed().contains(name))
                    return Error{ErrorCode::Undeclared, whereIs(asset), "the static generator of \"" + asset + "\" changes the variable " + name.second + " of " + name.first +
                                                                            ", which the game uses too; the build runs it, the game does not. Give the generator its own value"};
        std::set<std::string> ofGenerators;
        for (const auto& [asset, names] : watcher_->sharedByGenerator)
            for (const auto& name : names) {
                ofGenerators.insert(name);
                if (sees(name)) return Error{ErrorCode::Undeclared, whereIs(asset), "the static generator of \"" + asset + "\" changes " + name + ", which all modules share and the game may use; "
                                                                                    "the build runs it, the game does not. Make the change at the top of a module, where both run it"};
            }
        const auto expected = contract(program_, varies_), got = contract(program, varies_);
        for (std::size_t i = 0; i < std::max(expected.size(), got.size()); ++i)
            if (i >= expected.size() || i >= got.size() || expected[i] != got[i])
                return fail(project_.manifest.entry, i < expected.size() ? "missing or different: " + named(expected[i]) : "new: " + named(got[i]));
        for (const auto& name : differences(watcher_->sharedFinals, checker.shared)) {
            if (ofGenerators.contains(name)) continue;
            const auto was = watcher_->sharedFinals.find(name), now = checker.shared.find(name);
            const bool both = was != watcher_->sharedFinals.end() && now != checker.shared.end();
            if (!both || (!varies_ && was->second.value.why.empty() && now->second.value.why.empty() && plain(was->second.look) != plain(now->second.look)))
                return fail(project_.manifest.entry, name + ", which all modules share, is not the same");
        }
        if (varies_) return {};
        for (const auto& [name, now] : checker.finals) {
            const auto was = watcher_->finals.find(name);
            if (was == watcher_->finals.end() || !was->second.why.empty() || !now.why.empty()) continue;
            if (sameCode(was->second.text) != sameCode(now.text)) return fail(name.first, "the variable " + name.second + " has another value");
        }
        return {};
    }
    // Whether what is left of the modules may notice the change. A new property has to be asked for by
    // name; what was there before is used in ways that no text shows.
    bool sees(const std::string& name) const {
        const auto it = watcher_->sharedFinals.find(name);
        const auto added = it == watcher_->sharedFinals.end() ? std::string{} : it->second.added;
        const bool symbol = added.starts_with('[');
        return std::any_of(out_.modules.begin(), out_.modules.end(), [&](const auto& m) {
            return m.second.find_first_not_of(" \t\r\n") != std::string::npos && (added.empty() || symbol || m.second.find(added) != std::string::npos);
        });
    }
    std::string whereIs(const std::string& asset) const {
        for (const auto& g : program_.generators) if (g.key == asset) return g.location;
        return asset;
    }

    void report() {
        for (const auto& [path, m] : graph().modules()) if (!out_.modules.contains(path)) out_.removed.push_back(path);
        for (const auto& [asset, names] : watcher_->sharedByGenerator)
            for (const auto& name : names)
                out_.notes.push_back(whereIs(asset) + ": the static generator of \"" + asset + "\" changes " + name + ", which all modules share. The build runs it, the game does not");
        std::set<NameId> said;
        for (const auto& [asset, names] : watcher_->unsureGenerator)
            for (const auto& name : names)
                if (rewriter_->needed().contains(name) && said.insert(name).second)
                    out_.notes.push_back(whereIs(asset) + ": the static generator of \"" + asset + "\" uses " + name.second + " of " + name.first +
                                         ", and so does the game. It has parts the build can't compare; the generator must not change them");
    }

    Opened& project_;
    const Hosting& hosting_;
    const Linked& linked_;
    const script::Program& program_;
    std::map<std::string, Chain> chains_;
    std::map<SiteCall, std::size_t> index_;
    std::vector<SiteCall> calls_;
    std::unique_ptr<Watcher> watcher_;
    std::set<std::size_t> chosen_;
    std::map<std::size_t, NameId> refused_;
    std::vector<std::pair<std::string, std::string>> rewritten_;  // Code, and what stands there now.
    bool varies_ = false;
    std::optional<Rewriter> rewriter_;
    Stripped out_;
};
}  // namespace

Result<Stripped> stripScripts(Opened& project, const Hosting& hosting, Store& store, Sources& sources, const Options& options, Builder& builder,
                              const KnownNodes& before, const script::Program& program) {
    auto listed = runtime::Session::loadSources(project.manifest);
    if (auto* error = std::get_if<Error>(&listed)) return *error;
    std::vector<std::string> paths;
    for (const auto& source : std::get<0>(listed)) paths.push_back(source.path);
    const auto common = commonValues(project, hosting, sources);
    auto node = scriptNode(project, sources, paths, common, "strip");
    node.inputs.push_back("script");
    node.run = [&](Context& context) -> Result<Made> {
        auto linked = linkModules(paths, sources, context);
        if (auto* error = std::get_if<Error>(&linked)) return *error;
        const auto& all = std::get<Linked>(linked);
        Stripper stripper(project, hosting, all, program);
        auto stripped = stripper.run(context, [&](Context*& reading) { return std::make_unique<Watcher>(all.graph, store, sources, options, before, common, reading); });
        if (auto* error = std::get_if<Error>(&stripped)) return *error;
        const auto& s = std::get<Stripped>(stripped);
        const auto text = Json{{"modules", s.modules}, {"removed", s.removed}, {"kept", s.kept}, {"copied", s.copied}, {"notes", s.notes}}.dump();
        Made out{Bytes(text.begin(), text.end())};
        for (const auto& note : s.notes) out.note += (out.note.empty() ? "" : "\n") + note;
        return out;
    };
    if (auto error = builder.run({std::move(node)}, before)) return *error;
    if (const auto& outcome = builder.outcomes().at("strip"); outcome.error) return *outcome.error;
    auto bytes = builder.product("strip");
    if (auto* error = std::get_if<Error>(&bytes)) return *error;
    const auto j = Json::parse(*std::get<0>(bytes));
    return Stripped{j.at("modules"), j.at("removed"), j.at("kept"), j.at("copied"), j.at("notes")};
}
}
