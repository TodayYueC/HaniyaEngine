// Loads modules for the build and tells an observer what happens on the way.
#include "BuildShared.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/script/Build.hpp>
#include <haniya/world/Replay.hpp>
#include <charconv>
#include <sstream>
#include <utility>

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

// The module with what the build adds, which Strip.cpp takes out of the text of functions again: nothing moves, because additions follow statements at the end of
// their lines, and hidden functions come last.
std::string instrumented(const BuildPlan& plan, const std::string& module, const std::string& text) {
    const auto it = plan.modules.find(module);
    if (it == plan.modules.end()) return text;
    const auto call = [&](int next) { return ";__haniya_statement(" + std::to_string(next) + ",\"" + module + "\",__haniya_top);"; };
    std::multimap<std::size_t, std::string> added;
    for (const auto& stop : it->second.stops) added.emplace(stop.offset, call(stop.next));
    // Calls are nested or apart: around the same place the outer one opens first and closes last.
    std::map<std::size_t, std::multimap<std::size_t, std::size_t, std::greater<>>> opening, closing;
    for (std::size_t i = 0; i < plan.sites.size(); ++i) {
        if (plan.sites[i].module != module) continue;
        opening[plan.sites[i].from].emplace(plan.sites[i].to, i);
        closing[plan.sites[i].to].emplace(plan.sites[i].from, i);
    }
    std::map<std::size_t, std::string> inserts;
    for (const auto& [offset, calls] : closing) for (const auto& each : calls) (void)each, inserts[offset] += "/*__haniya*/))";
    for (const auto& [offset, code] : added) inserts[offset] += code;
    for (const auto& [offset, calls] : opening)
        for (const auto& [end, i] : calls) inserts[offset] += "(__haniya_enter(" + std::to_string(i) + "),__haniya_leave(" + std::to_string(i) + ",";
    std::string out;
    std::size_t at = 0;
    for (const auto& [offset, code] : inserts) {
        out += text.substr(at, offset - at) + code;
        at = offset;
    }
    out += text.substr(at) + "\n" + call(-1) + "\nfunction __haniya_top(__haniya_index,__haniya_set,__haniya_value){switch(__haniya_index){";
    for (std::size_t i = 0; i < it->second.names.size(); ++i) {
        const auto& name = it->second.names[i];
        out += "case " + std::to_string(i) + ":return __haniya_set?" + name + "=__haniya_value:" + name + ";";
    }
    return out + "}}\n";
}

class Run : public BuildRun, public Modules {
public:
    Run(Instance& inst, BuildObserver& observer, const BuildPlan& plan, Program& program, bool live = false)
        : live_(live), inst_(inst), observer_(observer), plan_(plan), program_(program), shared_(inst.ctx) {}
    ~Run() override {
        for (auto& [module, get] : tops_) JS_FreeValue(inst_.ctx, get);
        JS_FreeValue(inst_.ctx, capture_);
        JS_FreeValue(inst_.ctx, look_);
        JS_FreeValue(inst_.ctx, restore_);
        JS_FreeValue(inst_.ctx, held_);
        if (!live_) return;
        // The game goes on in this context as if nobody had watched.
        JSValue global = JS_GetGlobalObject(inst_.ctx);
        for (const char* name : {"__haniya_statement", "__haniya_enter", "__haniya_leave"}) {
            const auto atom = JS_NewAtom(inst_.ctx, name);
            JS_DeleteProperty(inst_.ctx, global, atom, 0);
            JS_FreeAtom(inst_.ctx, atom);
        }
        JSValue error = JS_GetPropertyStr(inst_.ctx, global, "Error");
        JS_SetPropertyStr(inst_.ctx, error, "stackTraceLimit", JS_NewInt32(inst_.ctx, stackLimit_));
        JS_FreeValue(inst_.ctx, error);
        JS_FreeValue(inst_.ctx, global);
    }

    Status prepare() {
        auto* ctx = inst_.ctx;
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "__haniya_statement", JS_NewCFunction(ctx, statement, "statement", 3));
        JS_SetPropertyStr(ctx, global, "__haniya_enter", JS_NewCFunction(ctx, enter, "enter", 1));
        JS_SetPropertyStr(ctx, global, "__haniya_leave", JS_NewCFunction(ctx, leave, "leave", 2));
        // The top of the module is the last frame, however deep a generator calls.
        JSValue error = JS_GetPropertyStr(ctx, global, "Error");
        JSValue limit = JS_GetPropertyStr(ctx, error, "stackTraceLimit");
        JS_ToInt32(ctx, &stackLimit_, limit);
        JS_FreeValue(ctx, limit);
        JS_SetPropertyStr(ctx, error, "stackTraceLimit", JS_NewInt32(ctx, 1 << 20));
        JS_FreeValue(ctx, error);
        JS_FreeValue(ctx, global);
        for (const auto& [code, name, function] : {std::tuple{&plan_.capture, "@haniya/engine/Capture.js", &capture_}, std::tuple{&plan_.look, "@haniya/engine/Look.js", &look_},
                                                 std::tuple{&plan_.restore, "@haniya/engine/Restore.js", &restore_}}) {
            if (code->empty()) continue;
            JSValue make = JS_Eval(ctx, code->data(), code->size(), name, JS_EVAL_TYPE_GLOBAL);
            JSValue named = JS_NewCFunction(ctx, sharedName, "shared", 1);
            JSValue help[2]{function == &restore_ ? JS_DupValue(ctx, named) : JS_NewCFunction(ctx, sha256, "sha256", 1), function == &restore_ ? JS_DupValue(ctx, capture_) : JS_DupValue(ctx, named)};
            JS_FreeValue(ctx, named);
            JSValue made = JS_IsException(make) ? JS_EXCEPTION : JS_Call(ctx, make, JS_UNDEFINED, 2, help);
            for (auto& each : help) JS_FreeValue(ctx, each);
            JS_FreeValue(ctx, make);
            if (JS_IsException(made)) return formatException(ctx, inst_, name);
            *function = made;
        }
        return shared_.remember(inst_);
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
        } else if (kind == Kind::Shader) {
            d.text = inst_.shaders.back().source.code;
        } else if (kind == Kind::Node) {
            const auto& n = inst_.contentNodes.back();
            d.text = n.op + "|" + std::string(content::lifetimeName(n.lifetime));
            d.from = std::exchange(inst_.copiedFrom, {});
            // A generator that is answered from the cache does not run, so all its nodes are where it is defined.
            if (generating_) d.location = generating_->location, d.code = generating_->code, d.place = generating_->place;
            nodes_.push_back(std::move(d));
            return;
        }
        others_.push_back(std::move(d));
    }

    JSValue generate(JSContext* ctx, const Generating& about, JSValueConst fn) override {
        auto audited = about;
        const bool made_once = about.lifetime == content::Lifetime::Static;
        if (!live_) audited.audited = made_once;
        if (!inst_.generating) program_.generators.push_back({about.key, about.lifetime, callerSource(ctx), functionPlace(ctx, fn)});
        if (!made_once || inst_.generating) return runGenerator(ctx, inst_, audited, fn);
        const auto base = inst_.contentNodes.size();
        const auto others = others_.size();
        JSValue made = JS_UNDEFINED;
        bool ran = false;
        GeneratorCall call{about.key, callerSource(ctx), outerLocation(ctx), callerLocation(ctx), about.seed, about.files, about.places, {}};
        call.run = [&]() -> Result<GeneratorProduct> {
            ran = true;
            generating_ = &call;
            const bool clock = std::exchange(inst_.clockInGenerator, false);
            made = runGenerator(ctx, inst_, audited, fn);
            generating_ = nullptr;
            const bool varies = std::exchange(inst_.clockInGenerator, clock || inst_.clockInGenerator);
            for (auto i = base; !live_ && i < inst_.contentNodes.size(); ++i) inst_.contentNodes[i].location = call.location;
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
            if (others_.size() != others || varies) out.nodes.clear(), out.result.clear();  // Not to be used again.
            return out;
        };
        const auto log = inst_.log.size();
        auto product = observer_.generate(*this, call);
        said_ += inst_.log.size() - log;
        if (ran) return made;  // Its nodes are there already, or its exception waits.
        if (auto* error = std::get_if<Error>(&product)) return throwError(ctx, *error);
        auto& [nodes, result] = std::get<GeneratorProduct>(product);
        generating_ = &call;
        for (auto& node : nodes) {
            node.key = absolute(node.key, base);
            for (auto& input : node.inputs) input = absolute(input, base);
            if (inst_.contentKeys.contains(node.key)) {
                generating_ = nullptr;
                return throwError(ctx, keyTaken(inst_, node.key));
            }
            node.location = call.location;
            inst_.contentKeys.emplace(node.key, inst_.contentNodes.size());
            inst_.contentNodes.push_back(std::move(node));
            declared(ctx, Kind::Node, inst_.contentNodes.back().key);
        }
        generating_ = nullptr;
        JSValue ref = JS_NewObject(ctx);
        const auto key = absolute(result, base);
        JS_SetPropertyStr(ctx, ref, "__nodeKey", JS_NewStringLen(ctx, key.data(), key.size()));
        return ref;
    }

    void observed(JSContext* ctx, const std::string& what) override {
        program_.reads.push_back({what, callerSource(ctx), outerLocation(ctx)});
    }

    Captured capture(const std::string& module, const std::string& name, bool functions, bool literal) override {
        Captured out;
        auto* ctx = inst_.ctx;
        JSValue value = valueOf(module, name, out);
        if (JS_IsUninitialized(value)) return out;
        out = describe(value, functions, literal);
        JS_FreeValue(ctx, value);
        return out;
    }
    Captured look(const std::string& module, const std::string& name, bool functions) override {
        Captured out;
        JSValue value = valueOf(module, name, out);
        if (JS_IsUninitialized(value)) return out;
        out = lookOf(value, functions, module);
        JS_FreeValue(inst_.ctx, value);
        return out;
    }
    SharedChanges shared() override {
        using Kind = SharedObjects::Change::Kind;
        SharedChanges out;
        shared_.changes([&](const SharedObjects::Change& change) {
            auto& to = out[change.name];
            if (change.kind == Kind::Removed || change.kind == Kind::Closed) {
                to.look = to.value.text = change.kind == Kind::Removed ? "removed" : "not extensible";
            } else if (change.kind == Kind::Prototype) {
                to.look = lookOf(change.prototype, false, change.name).text;
                to.value.why = "is another object";
            } else {
                const auto flags = std::to_string(change.now->flags) + " ";
                if (change.now->flags & JS_PROP_GETSET) {
                    to.look = lookOf(change.now->getter, false, change.name).text + flags + lookOf(change.now->setter, false, change.name).text;
                    to.value.why = "has a getter or setter";
                } else {
                    to.look = lookOf(change.now->value, false, change.name).text + flags;
                    to.value = describe(change.now->value, false, false);
                    to.value.text += flags;
                }
                if (change.kind == Kind::Added) to.added = change.key;
            }
        });
        return out;
    }
    void hold(const std::vector<Variable>& variables) override {
        variables_ = variables;
        JSValue values = current();
        JS_FreeValue(inst_.ctx, held_);
        held_ = invoke("hold", {values});
    }
    Result<std::vector<Assigned>> changes(const std::vector<std::size_t>& changed) override {
        auto* ctx = inst_.ctx;
        JSValue indices = JS_NewArray(ctx);
        for (std::size_t i = 0; i < changed.size(); ++i) JS_SetPropertyUint32(ctx, indices, std::uint32_t(i), JS_NewUint32(ctx, std::uint32_t(changed[i])));
        JSValue all = invoke("changes", {JS_DupValue(ctx, held_), current(), indices});
        std::vector<Assigned> out;
        std::string why;
        if (JS_IsException(all)) why = formatException(ctx, inst_, "Restore.js").message;
        else if (!JS_IsArray(all)) why = jsReadStringProp(ctx, all, "why");
        for (std::size_t i = 0; why.empty() && i < changed.size(); ++i) {
            JSValue each = JS_GetPropertyUint32(ctx, all, std::uint32_t(i));
            const auto& [module, name] = variables_[changed[i]];
            JSValue same = JS_GetPropertyStr(ctx, each, "same");
            out.push_back({module, name, jsReadStringProp(ctx, each, "text"), JS_ToBool(ctx, same) > 0});
            JS_FreeValue(ctx, same);
            why = jsReadStringProp(ctx, each, "why");
            JS_FreeValue(ctx, each);
        }
        JS_FreeValue(ctx, all);
        if (!why.empty()) return Error{ErrorCode::Unsupported, {}, why};
        return out;
    }
    Status assign(const std::vector<Assigned>& all) override {
        auto* ctx = inst_.ctx;
        for (const auto& each : all) {
            const auto code = "(" + each.value + ")";
            JSValue value = JS_Eval(ctx, code.data(), code.size(), "@haniya/engine/Value.js", JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(value)) return formatException(ctx, inst_, each.module);
            const auto& names = plan_.modules.at(each.module).names;
            const auto at = std::int32_t(std::find(names.begin(), names.end(), each.name) - names.begin());
            JSValue done;
            if (each.same) {
                Captured unset;
                done = invoke("fill", {valueOf(each.module, each.name, unset), value});
            } else {
                JSValue args[3]{JS_NewInt32(ctx, at), JS_TRUE, value};
                done = JS_Call(ctx, tops_.at(each.module), JS_UNDEFINED, 3, args);
                JS_FreeValue(ctx, value);
            }
            if (JS_IsException(done)) return formatException(ctx, inst_, each.module);
            JS_FreeValue(ctx, done);
        }
        return {};
    }
    std::size_t nodes() const override { return nodes_.size(); }
    std::size_t others() const override { return others_.size() + inst_.log.size() - said_; }

    void loaded() override { observer_.finished(*this); }
    void finish() {
        loaded();
        settleOnDemand(inst_);
        program_.nodes = inst_.contentNodes;
        program_.varies = inst_.clockInGenerator || !program_.reads.empty();
        program_.declared = std::move(nodes_);
        program_.declared.insert(program_.declared.end(), std::make_move_iterator(others_.begin()), std::make_move_iterator(others_.end()));
    }

private:
    static std::string functionPlace(JSContext* ctx, JSValueConst fn) {
        const auto number = [&](const char* name) {
            JSValue v = JS_GetPropertyStr(ctx, fn, name);
            std::int32_t n = 0;
            JS_ToInt32(ctx, &n, v);
            JS_FreeValue(ctx, v);
            return std::to_string(n);
        };
        return jsReadStringProp(ctx, fn, "fileName") + ":" + number("lineNumber") + ":" + number("columnNumber");
    }
    JSValue current() {  // The values of the variables of hold(), undefined for those without one.
        JSValue out = JS_NewArray(inst_.ctx);
        for (std::size_t i = 0; i < variables_.size(); ++i) {
            Captured unset;
            JSValue value = valueOf(variables_[i].first, variables_[i].second, unset);
            JS_SetPropertyUint32(inst_.ctx, out, std::uint32_t(i), JS_IsUninitialized(value) ? JS_UNDEFINED : value);
        }
        return out;
    }
    JSValue invoke(const char* method, std::vector<JSValue> args) {  // Of Restore.js; frees the arguments.
        JSValue function = JS_GetPropertyStr(inst_.ctx, restore_, method);
        JSValue out = JS_Call(inst_.ctx, function, restore_, int(args.size()), args.data());
        JS_FreeValue(inst_.ctx, function);
        for (auto& each : args) JS_FreeValue(inst_.ctx, each);
        return out;
    }
    // Uninitialized when it is not known or not set yet, with the reason in `out`.
    JSValue valueOf(const std::string& module, const std::string& name, Captured& out) {
        auto* ctx = inst_.ctx;
        const auto get = tops_.find(module);
        const auto& names = plan_.modules.at(module).names;
        const auto at = std::find(names.begin(), names.end(), name);
        if (get == tops_.end() || at == names.end()) {
            out.why = "is not known here";
            return JS_UNINITIALIZED;
        }
        JSValue index = JS_NewInt32(ctx, int(at - names.begin()));
        JSValue value = JS_Call(ctx, get->second, JS_UNDEFINED, 1, &index);
        if (!JS_IsException(value)) return value;
        JS_FreeValue(ctx, JS_GetException(ctx));
        out = {{}, "has no value yet", true};
        return JS_UNINITIALIZED;
    }
    Captured lookOf(JSValueConst value, bool functions, const std::string& where) {
        auto* ctx = inst_.ctx;
        JSValueConst args[2]{value, JS_NewBool(ctx, functions)};
        JSValue text = JS_Call(ctx, look_, JS_UNDEFINED, 2, args);
        Captured out;
        if (JS_IsException(text)) out.why = formatException(ctx, inst_, where).message;
        else out.text = jsReadString(ctx, text);
        if (out.text.starts_with('?')) out.why = "holds something out of sight";
        JS_FreeValue(ctx, text);
        return out;
    }
    Captured describe(JSValueConst value, bool functions, bool literal) {
        auto* ctx = inst_.ctx;
        JSValueConst args[3]{value, JS_NewBool(ctx, literal), JS_NewBool(ctx, functions)};
        JSValue text = JS_Call(ctx, capture_, JS_UNDEFINED, 3, args);
        Captured out;
        if (JS_IsString(text)) out.text = jsReadString(ctx, text);
        else if (JS_IsException(text)) out.why = formatException(ctx, inst_, "Capture.js").message;
        else out.why = jsReadStringProp(ctx, text, "why");
        JS_FreeValue(ctx, text);
        return out;
    }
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
    static JSValue enter(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        auto& run = self(ctx);
        std::uint32_t site = 0;
        JS_ToUint32(ctx, &site, argv[0]);
        run.observer_.enter(run, site);
        return JS_UNDEFINED;
    }
    static JSValue leave(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        auto& run = self(ctx);
        std::uint32_t site = 0;
        JS_ToUint32(ctx, &site, argv[0]);
        run.observer_.leave(run, site, run.describe(argv[1], false, true));
        return JS_DupValue(ctx, argv[1]);
    }
    static JSValue sha256(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        std::vector<std::uint8_t> bytes;
        if (!jsReadByteView(ctx, argv[0], bytes)) return throwError(ctx, Error{ErrorCode::InvalidValue, {}, "detached TypedArray"});
        const auto text = base::sha256(std::span<const std::uint8_t>(bytes));
        return JS_NewStringLen(ctx, text.data(), text.size());
    }
    static JSValue sharedName(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
        const auto* name = self(ctx).shared_.name(argv[0]);
        return name ? JS_NewStringLen(ctx, name->data(), name->size()) : JS_UNDEFINED;
    }

    const bool live_;  // A game goes on after this.
    std::int32_t stackLimit_{};
    Instance& inst_;
    BuildObserver& observer_;
    const BuildPlan& plan_;
    Program& program_;
    SharedObjects shared_;
    std::map<std::string, JSValue> tops_;
    JSValue capture_ = JS_UNDEFINED, look_ = JS_UNDEFINED, restore_ = JS_UNDEFINED, held_ = JS_UNDEFINED;
    std::vector<Variable> variables_;  // Of hold().
    std::vector<Declared> nodes_, others_;
    const GeneratorCall* generating_{};
    std::size_t said_{};  // By static generators, in characters: that is nothing the game does.
};

class LiveWatch final : public LoadWatch {
public:
    explicit LiveWatch(std::function<std::optional<Loading>(const std::vector<Source>&)> begin) : begin_(std::move(begin)) {}
    Result<std::unique_ptr<BuildRun>> begin(Instance& inst) override {
        struct Held {
            Loading loading;
            Program program;
        };
        struct Live final : private Held, public Run {
            Live(Instance& inst, Loading from) : Held{std::move(from), {}}, Run(inst, *loading.observer, loading.plan, program, true) {}
        };
        auto loading = begin_(inst.sources);
        if (!loading) return std::unique_ptr<BuildRun>{};
        for (auto& [path, text] : inst.sourceMap) text = instrumented(loading->plan, path, text);
        auto live = std::make_unique<Live>(inst, std::move(*loading));
        if (auto err = live->prepare()) return *err;
        return std::unique_ptr<BuildRun>(std::move(live));
    }

private:
    std::function<std::optional<Loading>(const std::vector<Source>&)> begin_;
};
}  // namespace

std::shared_ptr<LoadWatch> watchLoads(std::function<std::optional<Loading>(const std::vector<Source>&)> begin) {
    return std::make_shared<LiveWatch>(std::move(begin));
}

Result<Program> loadForBuild(Simulation& simulation, std::vector<Source> sources, const std::string& entry, const Budget& budget,
                             Services services, const BuildPlan& plan, BuildObserver& observer, const std::vector<content::Packed>& known) {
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
    knowPacked(inst, known);
    inst.build = &run;
    if (auto err = evalModule(inst, entry)) return *err;
    inst.registering = false;
    if (auto err = findBakedShaders(inst)) return *err;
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
