// Loads modules for the build and tells an observer what happens on the way.
#include "Internal.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/script/Build.hpp>
#include <haniya/world/Replay.hpp>
#include <charconv>
#include <sstream>

namespace haniya::script {
namespace {
constexpr const char* itself = "generator failed";  // The exception still waits in the context.

// Keys the engine chose count from the first node of the generator, so that they fit wherever it runs.
std::string relative(const std::string& key, std::size_t base) {
    if (!key.starts_with("__n")) return key;
    std::size_t index = 0;
    const auto* end = key.data() + key.size();
    if (std::from_chars(key.data() + 3, end, index).ptr != end || index < base) return key;
    return "\1" + std::to_string(index - base);
}
std::string absolute(const std::string& key, std::size_t base) {
    return key.starts_with('\1') ? "__n" + std::to_string(base + std::stoull(key.substr(1))) : key;
}

std::string fieldsText(const ComponentDesc& c) {
    std::ostringstream out;
    out.precision(17);
    for (const auto& f : c.fields) {
        out << f.name << ":" << kindName(f.kind) << "=";
        std::visit([&](const auto& v) {
            if constexpr (requires { v.size(); v[0] + 0.0f; }) for (const auto& each : v) out << each << ",";
            else out << v;
        }, f.fallback);
        out << ";";
    }
    return out.str();
}

// The module with what the build adds: nothing moves, because additions follow statements at the end of
// their lines, and hidden functions come last.
std::string instrumented(const BuildPlan& plan, const std::string& module, const std::string& text) {
    const auto it = plan.modules.find(module);
    if (it == plan.modules.end()) return text;
    const auto call = [&](int next) { return ";__haniya_statement(" + std::to_string(next) + ",\"" + module + "\",__haniya_top);"; };
    std::string out;
    std::size_t at = 0;
    for (const auto& stop : it->second.stops) {
        out += text.substr(at, stop.offset - at) + call(stop.next);
        at = stop.offset;
    }
    out += text.substr(at) + "\n" + call(-1) + "\nfunction __haniya_top(n){switch(n){";
    for (std::size_t i = 0; i < it->second.names.size(); ++i) out += "case " + std::to_string(i) + ":return " + it->second.names[i] + ";";
    return out + "}}\n";
}

class Run final : public BuildRun, public Modules {
public:
    Run(Instance& inst, BuildObserver& observer, const BuildPlan& plan, Program& program)
        : inst_(inst), observer_(observer), plan_(plan), program_(program) {}
    ~Run() override {
        for (auto& [module, get] : tops_) JS_FreeValue(inst_.ctx, get);
        JS_FreeValue(inst_.ctx, capture_);
    }

    Status prepare() {
        auto* ctx = inst_.ctx;
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "__haniya_statement", JS_NewCFunction(ctx, statement, "statement", 3));
        // The top of the module is the last frame, however deep a generator calls.
        JSValue error = JS_GetPropertyStr(ctx, global, "Error");
        JS_SetPropertyStr(ctx, error, "stackTraceLimit", JS_NewInt32(ctx, 1 << 20));
        JS_FreeValue(ctx, error);
        JS_FreeValue(ctx, global);
        JSValue make = JS_Eval(ctx, plan_.capture.data(), plan_.capture.size(), "@haniya/engine/Capture.js", JS_EVAL_TYPE_GLOBAL);
        JSValue digest = JS_NewCFunction(ctx, sha256, "sha256", 1);
        capture_ = JS_IsException(make) ? JS_EXCEPTION : JS_Call(ctx, make, JS_UNDEFINED, 1, &digest);
        JS_FreeValue(ctx, digest);
        JS_FreeValue(ctx, make);
        if (!JS_IsException(capture_)) return {};
        capture_ = JS_UNDEFINED;
        return formatException(ctx, inst_, "Capture.js");
    }

    void declared(JSContext* ctx, Kind kind, const std::string& name) override {
        Declared d{Declared::Kind(int(kind)), name, {}, callerSource(ctx), callerLocation(ctx), outerLocation(ctx)};
        if (kind == Kind::Component) d.text = fieldsText(inst_.components.back());
        else if (kind == Kind::Event) d.text = fieldsText(inst_.events.back());
        else if (kind == Kind::System) {
            const auto& s = inst_.systems.back().desc;
            d.text = std::string(world::phaseName(s.phase));
            for (const auto* list : {&s.reads, &s.writes, &s.after, &s.before}) {
                d.text += "|";
                for (const auto& each : *list) d.text += each + ",";
            }
        } else if (kind == Kind::Node) {
            const auto& n = inst_.contentNodes.back();
            d.text = n.op + "|" + std::string(content::lifetimeName(n.lifetime));
            // A generator that is answered from the cache does not run, so its nodes are where it is defined.
            if (replaying_) d.location = replaying_->location, d.code = replaying_->place;
            nodes_.push_back(std::move(d));
            return;
        }
        others_.push_back(std::move(d));
    }

    JSValue generate(JSContext* ctx, const Generating& about, JSValueConst fn) override {
        auto audited = about;
        audited.audited = about.lifetime == content::Lifetime::Static;
        if (!audited.audited || inst_.generating) return runGenerator(ctx, inst_, audited, fn);
        const auto base = inst_.contentNodes.size();
        const auto others = others_.size();
        JSValue made = JS_UNDEFINED;
        bool ran = false;
        GeneratorCall call{about.key, callerSource(ctx), outerLocation(ctx), about.seed, about.files, {}};
        call.run = [&]() -> Result<GeneratorProduct> {
            ran = true;
            made = runGenerator(ctx, inst_, audited, fn);
            if (JS_IsException(made)) return Error{ErrorCode::Script, about.key, itself};
            GeneratorProduct out;
            for (auto i = base; i < inst_.contentNodes.size(); ++i) {
                auto node = inst_.contentNodes[i];
                node.key = relative(node.key, base);
                for (auto& input : node.inputs) input = relative(input, base);
                node.location.clear();  // It changes without the generator changing.
                out.nodes.push_back(std::move(node));
            }
            out.result = relative(assetKeyOf(ctx, made), base);
            if (others_.size() != others) out.nodes.clear(), out.result.clear();  // It declared more than content.
            return out;
        };
        auto product = observer_.generate(*this, call);
        if (ran) return made;  // Its nodes are there already, or its exception waits.
        if (auto* error = std::get_if<Error>(&product)) return throwError(ctx, *error);
        auto& [nodes, result] = std::get<GeneratorProduct>(product);
        replaying_ = &call;
        for (auto& node : nodes) {
            node.key = absolute(node.key, base);
            for (auto& input : node.inputs) input = absolute(input, base);
            if (inst_.contentKeys.contains(node.key)) {
                replaying_ = nullptr;
                return throwError(ctx, Error{ErrorCode::Conflict, node.key, "duplicate content node key"});
            }
            node.location = call.location;
            inst_.contentKeys.emplace(node.key, inst_.contentNodes.size());
            inst_.contentNodes.push_back(std::move(node));
            declared(ctx, Kind::Node, inst_.contentNodes.back().key);
        }
        replaying_ = nullptr;
        JSValue ref = JS_NewObject(ctx);
        const auto key = absolute(result, base);
        JS_SetPropertyStr(ctx, ref, "__nodeKey", JS_NewStringLen(ctx, key.data(), key.size()));
        return ref;
    }

    void observed(JSContext* ctx, const std::string& what) override {
        program_.reads.push_back({what, callerSource(ctx), outerLocation(ctx)});
    }

    Captured capture(const std::string& module, const std::string& name, bool functions, bool literal) override {
        auto* ctx = inst_.ctx;
        const auto get = tops_.find(module);
        const auto& names = plan_.modules.at(module).names;
        const auto at = std::find(names.begin(), names.end(), name);
        if (get == tops_.end() || at == names.end()) return {{}, "is not known here", false};
        JSValue index = JS_NewInt32(ctx, int(at - names.begin()));
        JSValue value = JS_Call(ctx, get->second, JS_UNDEFINED, 1, &index);
        if (JS_IsException(value)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return {{}, "has no value yet", true};
        }
        JSValue args[3]{value, JS_NewBool(ctx, literal), JS_NewBool(ctx, functions)};
        JSValue text = JS_Call(ctx, capture_, JS_UNDEFINED, 3, args);
        JS_FreeValue(ctx, value);
        Captured out;
        if (JS_IsString(text)) out.text = jsReadString(ctx, text);
        else if (JS_IsException(text)) out.why = formatException(ctx, inst_, module).message;
        else out.why = jsReadStringProp(ctx, text, "why");
        JS_FreeValue(ctx, text);
        return out;
    }

    void finish() {
        observer_.finished(*this);
        program_.nodes = inst_.contentNodes;
        program_.declared = std::move(nodes_);
        program_.declared.insert(program_.declared.end(), std::make_move_iterator(others_.begin()), std::make_move_iterator(others_.end()));
    }

private:
    static Run& self(JSContext* ctx) { return static_cast<Run&>(*static_cast<Instance*>(JS_GetContextOpaque(ctx))->build); }
    static JSValue statement(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        auto& run = self(ctx);
        std::int32_t next = -1;
        JS_ToInt32(ctx, &next, argv[0]);
        const auto module = jsReadString(ctx, argv[1]);
        if (!run.tops_.contains(module)) run.tops_.emplace(module, JS_DupValue(ctx, argv[2]));
        run.observer_.statement(run, module, next);
        return JS_UNDEFINED;
    }
    static JSValue sha256(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        std::vector<std::uint8_t> bytes;
        if (!jsReadByteView(ctx, argv[0], bytes)) return throwError(ctx, Error{ErrorCode::InvalidValue, {}, "detached TypedArray"});
        const auto text = base::sha256(std::span<const std::uint8_t>(bytes));
        return JS_NewStringLen(ctx, text.data(), text.size());
    }

    Instance& inst_;
    BuildObserver& observer_;
    const BuildPlan& plan_;
    Program& program_;
    std::map<std::string, JSValue> tops_;
    JSValue capture_ = JS_UNDEFINED;
    std::vector<Declared> nodes_, others_;
    const GeneratorCall* replaying_{};
};
}  // namespace

Result<Program> loadForBuild(Simulation& simulation, std::vector<Source> sources, const std::string& entry, const Budget& budget,
                             Services services, const BuildPlan& plan, BuildObserver& observer, const std::vector<content::Node>& known) {
    Host::Impl impl;
    impl.simulation = &simulation;
    impl.budget = budget;
    impl.services = std::move(services);
    impl.registry = content::Registry::standard();
    if (impl.services.registerOperators)
        if (auto err = impl.services.registerOperators(impl.registry)) return *err;
    Program program;
    Instance inst;
    inst.host = &impl;
    inst.entry = entry;
    for (const auto& s : sources) {
        inst.sourceMap.emplace(s.path, instrumented(plan, s.path, s.text));
        if (s.map.empty()) continue;
        auto map = SourceMap::parse(s.map, s.path);
        if (auto* err = std::get_if<Error>(&map)) return *err;
        inst.maps.emplace(s.path, std::get<SourceMap>(std::move(map)));
    }
    if (auto err = initRuntime(inst, budget)) return *err;
    Run run(inst, observer, plan, program);
    if (auto err = run.prepare()) return *err;
    for (const auto& node : known) {
        inst.contentKeys.emplace(node.key, inst.contentNodes.size());
        inst.contentNodes.push_back(node);
    }
    inst.build = &run;
    if (auto err = evalModule(inst, entry)) return *err;
    inst.registering = false;
    run.finish();
    inst.build = nullptr;
    program.nodes.erase(program.nodes.begin(), program.nodes.begin() + std::ptrdiff_t(known.size()));
    return program;
}

Result<std::string> runTool(const std::vector<std::pair<std::string, std::string_view>>& files, std::string_view argument) {
    Host::Impl impl;
    Instance inst;
    inst.host = &impl;
    impl.budget.maxStack = stackHere(impl.budget.maxStack);  // Threads of a build may have less than a game.
    if (auto err = initRuntime(inst, impl.budget)) return *err;
    auto* ctx = inst.ctx;
    JSValue last = JS_UNDEFINED;
    for (const auto& [name, code] : files) {
        JS_FreeValue(ctx, last);
        const std::string text(code);  // QuickJS wants a zero behind it.
        last = JS_Eval(ctx, text.data(), text.size(), name.c_str(), JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(last)) return formatException(ctx, inst, name);
    }
    JSValue input = JS_NewStringLen(ctx, argument.data(), argument.size());
    JSValue out = JS_Call(ctx, last, JS_UNDEFINED, 1, &input);
    JS_FreeValue(ctx, input);
    JS_FreeValue(ctx, last);
    if (JS_IsException(out)) return formatException(ctx, inst, files.back().first);
    auto text = jsReadString(ctx, out);
    JS_FreeValue(ctx, out);
    return text;
}
}  // namespace haniya::script
