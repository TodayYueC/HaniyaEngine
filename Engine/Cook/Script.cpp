// Runs the modules of a project for the build. A static generator is answered from the cache while
// its code, everything the code uses and the files it declares are the same.
#include "Observer.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Codec.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <utility>

namespace haniya::cook {
namespace {
using Json = nlohmann::json;
using script::Captured;
using script::GeneratorProduct;

// "<length of the text as 8 bytes><text><nodes>"; the text is JSON: { result, assigned }.
Bytes join(std::string_view text, const std::vector<content::Node>& nodes) {
    Bytes out(8);
    for (int i = 0; i < 8; ++i) out[std::size_t(i)] = std::uint8_t(std::uint64_t(text.size()) >> (8 * i));
    out.insert(out.end(), text.begin(), text.end());
    const auto rest = content::encode(nodes);
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}
Result<std::pair<std::string, std::vector<content::Node>>> split(const Bytes& bytes, const std::string& name) {
    std::uint64_t size = 0;
    for (std::size_t i = 0; i < 8 && i < bytes.size(); ++i) size |= std::uint64_t(bytes[i]) << (8 * i);
    if (bytes.size() < 8 || size > bytes.size() - 8) return Error{ErrorCode::Corrupt, name, "damaged build product"};
    auto nodes = content::decodeNodes(content::ByteView(bytes).subspan(8 + std::size_t(size)), name);
    if (auto* error = std::get_if<Error>(&nodes)) return *error;
    return std::pair{std::string(bytes.begin() + 8, bytes.begin() + 8 + std::ptrdiff_t(size)), std::get<0>(std::move(nodes))};
}

std::string textOf(const Result<Bytes>& bytes) {
    const auto* data = std::get_if<Bytes>(&bytes);
    return data ? std::string(data->begin(), data->end()) : std::string{};
}
std::string brief(const std::string& text) { return text.size() <= 64 ? text : base::sha256(text); }
std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

}  // namespace

std::set<std::string> differences(const script::SharedChanges& a, const script::SharedChanges& b) {
    std::set<std::string> out;
    for (const auto& [from, to] : {std::pair{&a, &b}, std::pair{&b, &a}})
        for (const auto& [name, change] : *from)
            if (const auto it = to->find(name); it == to->end() || it->second.look != change.look) out.insert(name);
    return out;
}

script::BuildPlan planOf(const ModuleGraph& graph) {
    script::BuildPlan plan;
    plan.capture = cookScript("Capture.js");
    plan.look = cookScript("Look.js");
    plan.restore = cookScript("Restore.js");
    for (const auto& [path, m] : graph.modules()) {
        auto& out = plan.modules[path];
        for (const auto& [name, facts] : m.names) if (name != "*default*") out.names.push_back(name);
        // One stop is enough to make the variables known: before the first statement that calls anything.
        for (std::size_t i = 1; i < m.statements.size(); ++i)
            if (m.statements[i].calls) {
                out.stops.push_back({m.statements[i - 1].to, int(i)});
                break;
            }
    }
    return plan;
}

Observer::Observer(const ModuleGraph& graph, Store& store, Sources& sources, Options options, const KnownNodes& before, const Values& common, Context*& reading)
    : graph_(graph), builder_(store, sources, [&] { options.jobs = 1; return options; }()), sources_(sources), before_(before), common_(common), reading_(reading) {}

std::string Observer::readFiles(Context& context, const std::vector<std::string>& files) {
    for (const auto& file : files) (void)context.read(file);
    return {};
}

Result<GeneratorProduct> Observer::generate(script::Modules& modules, script::GeneratorCall& call) {
    Node node{"generator:" + call.key, "generator", "quickjs", engineVersion()};
    node.place = call.location;
    node.seed = call.seed;
    node.params = common_;
    node.params.emplace_back("asset", call.key);
    std::vector<std::tuple<NameId, bool, std::string>> values;  // As the generator found them.
    sharedAfter_ = sharedBefore_ = modules.shared();
    describe(modules, call, node, values);
    std::optional<GeneratorProduct> made;
    node.run = [&](Context& context) -> Result<Made> {
        const auto lost = readFiles(context, call.files);
        std::vector<script::Modules::Variable> variables;
        for (const auto& value : values) variables.push_back(std::get<0>(value));
        modules.hold(variables);
        auto* outer = std::exchange(reading_, &context);
        auto product = call.run();
        reading_ = outer;
        if (auto* error = std::get_if<Error>(&product)) return *error;
        made = std::get<GeneratorProduct>(std::move(product));
        sharedAfter_ = modules.shared();
        Made out;
        out.uncacheable = made->result.empty() ? "it does more than declare content" : lost;
        std::vector<std::size_t> altered;
        for (std::size_t i = 0; i < values.size() && out.uncacheable.empty(); ++i) {
            const auto& [name, functions, text] = values[i];
            if (modules.capture(name.first, name.second, functions, false).text != text) altered.push_back(i);
        }
        Json text{{"result", made->result}, {"assigned", Json::array()}};
        if (!altered.empty()) {
            const auto assigned = modules.changes(altered);
            if (const auto* error = std::get_if<Error>(&assigned))
                out.uncacheable = "it changes the variable " + variables[altered[0]].second + " of " + variables[altered[0]].first + ", which " + error->message;
            else for (const auto& each : std::get<0>(assigned)) text["assigned"].push_back({each.module, each.name, each.value, each.same});
        }
        out.product = join(text.dump(-1, ' ', false, Json::error_handler_t::replace), made->nodes);
        if (const auto changed = differences(sharedBefore_, sharedAfter_); !changed.empty())
            out.uncacheable = "it changes " + *changed.begin() + ", which all modules share";
        return out;
    };
    const auto id = node.id;
    if (auto error = builder_.run({std::move(node)}, before_)) return *error;
    const auto& outcome = builder_.outcomes().at(id);
    notes.push_back({id, call.location, outcome});
    // What decides a generator decides the script too.
    for (const auto& [name, value] : outcome.inputs) if (name.starts_with("file ")) (void)reading_->read(name.substr(5));
    if (outcome.error) return *outcome.error;
    if (outcome.state == State::Cancelled) return Error{ErrorCode::Exhausted, call.location, "the build was cancelled"};
    if (made) return std::move(*made);
    auto bytes = builder_.product(id);
    if (auto* error = std::get_if<Error>(&bytes)) return *error;
    auto parts = split(*std::get<0>(bytes), id);
    if (auto* error = std::get_if<Error>(&parts)) return *error;
    auto& [text, nodes] = std::get<0>(parts);
    const auto rest = Json::parse(text);
    std::vector<script::Assigned> assigned;  // What it left for those that come later.
    for (const auto& each : rest.at("assigned")) assigned.push_back({each.at(0), each.at(1), each.at(2), each.at(3)});
    if (auto error = modules.assign(assigned)) return *error;
    return GeneratorProduct{std::move(nodes), rest.at("result")};
}

// The code that leads to the generator and everything it uses, as parameters of its node.
void Observer::describe(script::Modules& modules, const script::GeneratorCall& call, Node& node, std::vector<std::tuple<NameId, bool, std::string>>& values) {
    const auto place = Place::parse(call.place);
    std::size_t index = 0;
    const auto* statement = graph_.statementAt(place, &index);
    if (!statement) {
        node.uncacheable = "the place that defines it was not found in " + (place.module.empty() ? "the project" : place.module);
        return;
    }
    const auto& m = graph_.modules().at(place.module);
    const auto* around = graph_.callAt(place, index);
    const Range& range = around ? static_cast<const Range&>(*around) : *statement;
    node.params.emplace_back("call", brief(std::string(m.textOf(range))));
    node.params.emplace_back("call number", std::to_string(++calls_[{place.module, range.from}]));
    const auto closure = graph_.closure(place.module, around ? around->uses : statement->uses);
    if (!closure.obstacle.empty()) node.uncacheable = closure.obstacle;
    // No text tells which code sees these, so they count for every generator that comes later.
    for (const auto& [name, change] : sharedBefore_) {
        if (!change.value.why.empty()) node.uncacheable = name + ", which all modules share, was changed before and " + change.value.why;
        node.params.emplace_back("value of the shared " + name, brief(change.value.text));
    }
    if (call.places) {
        std::map<std::string, std::vector<std::array<std::uint32_t, 4>>> used{{place.module, {{range.start.line, range.start.column, range.end.line, range.end.column}}}};
        for (const auto& [module, at] : closure.statements) {
            const auto& s = graph_.modules().at(module).statements[at];
            used[module].push_back({s.start.line, s.start.column, s.end.line, s.end.column});
        }
        for (const auto& [module, ranges] : used)
            node.params.emplace_back("places in " + module, brief(joined(script::sourcePlaces(textOf(sources_.read(module + ".map").bytes), module, ranges))));
    }
    for (const auto& [module, at] : closure.statements) {
        const auto& used = graph_.modules().at(module);
        const auto& s = used.statements[at];
        node.params.emplace_back("code of " + joined(s.names) + " in " + module, base::sha256(used.textOf(s)));
    }
    for (const auto& name : closure.code) {
        if (name.second == "*default*") continue;
        const auto value = modules.capture(name.first, name.second, true, false);
        if (!value.why.empty() && !value.unset) node.uncacheable = "it uses " + name.second + " of " + name.first + ", which " + value.why;
        values.emplace_back(name, true, value.text);
    }
    for (const auto& name : closure.variables) {
        if (name.second == "*default*") {
            node.uncacheable = "it uses the default export of " + name.first + ", which has no name";
            continue;
        }
        const bool functions = graph_.modules().at(name.first).names.at(name.second).functions;
        const auto value = modules.capture(name.first, name.second, functions, false);
        if (!value.why.empty() && !value.unset) node.uncacheable = "it uses " + name.second + " of " + name.first + ", which " + value.why;
        node.params.emplace_back("value of " + name.second + " in " + name.first, value.unset ? "not set yet" : brief(value.text));
        values.emplace_back(name, functions, value.text);
    }
}

namespace {
Json programJson(const script::Program& program, const std::vector<GeneratorNote>& notes) {
    Json out{{"declared", Json::array()}, {"reads", Json::array()}, {"generators", Json::array()}, {"functions", Json::array()}};
    for (const auto& g : program.generators) out["functions"].push_back({g.key, int(g.lifetime), g.location, g.function});
    for (const auto& d : program.declared) out["declared"].push_back({int(d.kind), d.name, d.text, d.location, d.code, d.place, d.from});
    for (const auto& r : program.reads) out["reads"].push_back({r.what, r.location, r.place});
    for (const auto& g : notes) out["generators"].push_back({g.id, g.place, g.outcome.key, g.outcome.product, g.outcome.bytes});
    return out;
}
Evaluation evaluationOf(const Json& j, std::vector<content::Node> nodes) {
    Evaluation out;
    out.program.nodes = std::move(nodes);
    for (const auto& d : j.at("declared"))
        out.program.declared.push_back({script::Declared::Kind(d.at(0).get<int>()), d.at(1), d.at(2), d.at(3), d.at(4), d.at(5), d.at(6)});
    for (const auto& r : j.at("reads")) out.program.reads.push_back({r.at(0), r.at(1), r.at(2)});
    for (const auto& g : j.at("functions")) out.program.generators.push_back({g.at(0), content::Lifetime(g.at(1).get<int>()), g.at(2), g.at(3)});
    for (const auto& g : j.at("generators")) {
        auto& note = out.generators.emplace_back(GeneratorNote{g.at(0), g.at(1), {}});
        note.outcome.state = State::Reused;
        note.outcome.key = g.at(2);
        note.outcome.product = g.at(3);
        note.outcome.bytes = g.at(4);
    }
    return out;
}
}  // namespace

Values commonValues(const runtime::ProjectManifest& manifest, const std::string& fonts, Sources& sources) {
    Values common{{"runtime", script::runtimeVersion()}, {"fonts", brief(fonts)}};
    for (const auto& [name, file] : manifest.fonts) common.emplace_back("font " + name, sources.read(file).digest);
    return common;
}
Values commonValues(const Opened& project, const Hosting& hosting, Sources& sources) {
    Values common = project.libraries;
    const auto rest = commonValues(project.manifest, hosting.fonts, sources);
    common.insert(common.end(), rest.begin(), rest.end());
    return common;
}

Node moduleNode(const std::string& path) {
    Node node{"module:" + path, "module", "acorn", ModuleGraph::readerVersion()};
    node.place = path;
    node.params = {{"file", path}};
    node.run = [path](Context& context) -> Result<Made> {
        const auto& bytes = context.read(path);
        if (auto* error = std::get_if<Error>(&bytes)) return *error;
        auto facts = ModuleGraph::read(path, textOf(bytes));
        if (auto* error = std::get_if<Error>(&facts)) return *error;
        const auto& text = std::get<0>(facts);
        return Made{Bytes(text.begin(), text.end())};
    };
    return node;
}

Node scriptNode(const Opened& project, Sources& sources, const std::vector<std::string>& paths, const Values& common, const std::string& id) {
    Node all{id, id, "quickjs", engineVersion()};
    all.place = project.manifest.entry;
    all.params = common;
    all.params.emplace_back("entry", project.manifest.entry);
    for (const auto& path : paths) {
        all.params.emplace_back("module " + path, sources.read(path).digest);
        all.inputs.push_back("module:" + path);
    }
    return all;
}

Result<Linked> linkModules(const std::vector<std::string>& paths, Sources& sources, Context& context) {
    std::map<std::string, std::pair<std::string, std::string>> facts;
    std::vector<script::Source> modules;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto text = textOf(sources.read(paths[i]).bytes);
        facts[paths[i]] = {text, std::string(context.inputs[i]->begin(), context.inputs[i]->end())};
        modules.push_back({paths[i], text, textOf(context.read(paths[i] + ".map"))});
    }
    auto linked = ModuleGraph::link(facts);
    if (auto* error = std::get_if<Error>(&linked)) return *error;
    return Linked{std::get<ModuleGraph>(std::move(linked)), std::move(modules)};
}

Result<script::Program> loadModules(Opened& project, const Hosting& hosting, Context*& reading, std::vector<script::Source> modules, const script::BuildPlan& plan,
                                    script::BuildObserver& observer, const std::vector<content::Packed>& known) {
    auto services = project.services;
    services.measureText = hosting.measureText;
    services.textOutline = hosting.textOutline;
    services.layoutText = hosting.layoutText;
    services.readFile = [&](std::string_view path) { return readerOf(project, *reading)(path); };
    return script::loadForBuild(*project.simulation, std::move(modules), project.manifest.entry, runtime::scriptBudget(project.manifest.limits),
                                std::move(services), plan, observer, known);
}

namespace {
// Static content is made once, so nothing it is made from may differ from run to run.
Status audit(const ModuleGraph& graph, const script::Program& program) {
    if (program.reads.empty()) return {};
    std::vector<std::size_t> order;  // Those with names first: they say more in an error.
    for (const bool internal : {false, true})
        for (std::size_t i = 0; i < program.nodes.size(); ++i)
            if (program.nodes[i].internal == internal && program.nodes[i].lifetime == content::Lifetime::Static) order.push_back(i);
    for (const auto i : order) {
        const auto place = Place::parse(program.declared[i].place);
        std::size_t index = 0;
        const auto* statement = graph.statementAt(place, &index);
        if (!statement) continue;
        const auto* call = graph.callAt(place, index);
        const Range& range = call ? static_cast<const Range&>(*call) : *statement;
        const auto closure = graph.closure(place.module, call ? call->uses : statement->uses);
        for (const auto& read : program.reads) {
            const auto from = Place::parse(read.place);
            std::size_t at = 0;
            const bool inside = from.module == place.module && range.start <= from.spot && from.spot < range.end;
            if (!inside && !(graph.statementAt(from, &at) && closure.statements.contains({from.module, at}))) continue;
            const auto& node = program.nodes[i];
            return Error{ErrorCode::Undeclared, read.location, "the static asset " + (node.internal ? "of " + program.declared[i].location : "\"" + node.key + "\"") + " depends on " + read.what +
                         ", which differs from run to run; static content is made once by the build. Use a constant or a SeededRng, or make the asset in a generator with lifetime \"load\""};
        }
    }
    return {};
}
}  // namespace

Result<Evaluation> evaluateScripts(Opened& project, const Hosting& hosting, Store& store, Sources& sources, const Options& options,
                                   Builder& builder, const KnownNodes& before) {
    if (project.manifest.entry.empty()) return Evaluation{};
    auto listed = runtime::Session::loadSources(project.manifest);
    if (auto* error = std::get_if<Error>(&listed)) return *error;
    std::vector<std::string> paths;
    for (const auto& source : std::get<0>(listed)) paths.push_back(source.path);

    std::vector<Node> nodes;
    for (const auto& path : paths) nodes.push_back(moduleNode(path));

    const auto common = commonValues(project, hosting, sources);
    auto all = scriptNode(project, sources, paths, common, "script");
    std::vector<GeneratorNote> notes;
    all.run = [&](Context& context) -> Result<Made> {
        auto linked = linkModules(paths, sources, context);
        if (auto* error = std::get_if<Error>(&linked)) return *error;
        const auto& [graph, modules] = std::get<Linked>(linked);
        Context* reading = &context;
        Observer observer(graph, store, sources, options, before, common, reading);
        auto loaded = loadModules(project, hosting, reading, modules, planOf(graph), observer);
        notes = observer.notes;
        if (auto* error = std::get_if<Error>(&loaded)) return *error;
        const auto& program = std::get<script::Program>(loaded);
        if (auto error = audit(graph, program)) return *error;
        Made out{join(programJson(program, notes).dump(-1, ' ', false, Json::error_handler_t::replace), program.nodes)};
        if (!program.reads.empty()) out.uncacheable = "the modules read " + program.reads[0].what + " at " + program.reads[0].location + " while loading";
        return out;
    };
    nodes.push_back(std::move(all));
    // The script itself runs on this thread, which has the stack that games have.
    auto script = std::move(nodes.back());
    nodes.pop_back();
    if (auto error = builder.run(std::move(nodes), before)) return *error;
    if (auto error = builder.run({std::move(script)}, before)) return *error;
    const auto& outcome = builder.outcomes().at("script");
    if (outcome.state != State::Reused && outcome.state != State::Built) {
        Evaluation out;
        out.generators = std::move(notes);
        return out;
    }
    auto bytes = builder.product("script");
    if (auto* error = std::get_if<Error>(&bytes)) return *error;
    auto parts = split(*std::get<0>(bytes), "script");
    if (auto* error = std::get_if<Error>(&parts)) return *error;
    auto& [text, content] = std::get<0>(parts);
    auto out = evaluationOf(Json::parse(text), std::move(content));
    if (!notes.empty()) out.generators = std::move(notes);
    return out;
}
}
