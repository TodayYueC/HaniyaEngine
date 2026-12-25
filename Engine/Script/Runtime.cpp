#include "Internal.hpp"
#include "Native/Describe.h"
#include <algorithm>
#include <cstring>
#include <haniya/script/Build.hpp>
#include <utility>

namespace haniya::script {
std::string resolveImport(std::string_view base, std::string_view spec) {
    if (spec == "@haniya/engine") return "@haniya/engine";
    std::vector<std::string> parts;
    auto push = [&](std::string_view p) {
        std::size_t i = 0;
        while (i <= p.size()) {
            const auto slash = p.find('/', i);
            const auto seg = p.substr(i, slash == std::string_view::npos ? p.size() - i : slash - i);
            if (seg == "..") {
                if (parts.empty()) return false;
                parts.pop_back();
            } else if (!seg.empty() && seg != ".") {
                parts.emplace_back(seg);
            }
            if (slash == std::string_view::npos) break;
            i = slash + 1;
        }
        return true;
    };
    if (spec.starts_with("./") || spec.starts_with("../")) {
        const auto slash = base.rfind('/');
        if (slash != std::string_view::npos) {
            if (!push(base.substr(0, slash))) return {};
        }
        if (!push(spec)) return {};
    } else {
        if (!push(spec)) return {};
    }
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '/';
        out += parts[i];
    }
    return out;
}

namespace {
bool findPath(const std::map<std::string, std::vector<std::string>>& edges, const std::string& from,
              const std::string& target, std::set<std::string>& seen, std::vector<std::string>& chain) {
    if (from == target) {
        chain.push_back(from);
        return true;
    }
    if (!seen.insert(from).second) return false;
    chain.push_back(from);
    if (auto it = edges.find(from); it != edges.end()) {
        for (const auto& next : it->second) {
            if (findPath(edges, next, target, seen, chain)) return true;
        }
    }
    chain.pop_back();
    return false;
}

char* moduleNormalize(JSContext* ctx, const char* baseName, const char* name, void* opaque) {
    auto& inst = *static_cast<Instance*>(opaque);
    std::string resolved = resolveImport(baseName ? baseName : "", name ? name : "");
    if (resolved.empty()) {
        inst.loaderError = Error{ErrorCode::OutsideRoot, name ? name : "", "import escapes project root"};
        JS_ThrowReferenceError(ctx, "import escapes project root: %s", name ? name : "");
        return nullptr;
    }
    if (resolved != "@haniya/engine") {
        if (!inst.sourceMap.contains(resolved) && inst.sourceMap.contains(resolved + ".js"))
            resolved += ".js";
        const std::string from = baseName ? baseName : "";
        if (!from.empty() && from != "@haniya/engine") {
            std::set<std::string> seen;
            std::vector<std::string> chain;
            if (resolved == from || findPath(inst.importEdges, resolved, from, seen, chain)) {
                std::string desc = from + " -> ";
                if (resolved == from) {
                    desc += resolved;
                } else {
                    for (std::size_t i = 0; i < chain.size(); ++i) {
                        if (i) desc += " -> ";
                        desc += chain[i];
                    }
                }
                inst.loaderError = Error{ErrorCode::Cycle, from, "circular module import: " + desc};
                JS_ThrowReferenceError(ctx, "circular module import: %s", desc.c_str());
                return nullptr;
            }
            inst.importEdges[from].push_back(resolved);
        }
    }
    char* out = static_cast<char*>(js_malloc(ctx, resolved.size() + 1));
    if (out) std::memcpy(out, resolved.c_str(), resolved.size() + 1);
    return out;
}

JSModuleDef* moduleLoader(JSContext* ctx, const char* name, void* opaque) {
    auto& inst = *static_cast<Instance*>(opaque);
    auto it = inst.sourceMap.find(name ? name : "");
    if (it == inst.sourceMap.end()) {
        inst.loaderError = Error{ErrorCode::MissingInput, name ? name : "", "module not found: " + std::string(name ? name : "")};
        JS_ThrowReferenceError(ctx, "module not found: %s", name ? name : "");
        return nullptr;
    }
    const std::string prev = inst.currentModule;
    inst.currentModule = it->first;
    JSValue func = JS_Eval(ctx, it->second.data(), it->second.size(), it->first.c_str(),
                           JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    inst.currentModule = prev;
    if (JS_IsException(func)) return nullptr;
    attachCompiled(inst, func, it->first);
    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(func));
    JS_FreeValue(ctx, func);
    return mod;
}

int onInterrupt(JSContext*, void* opaque) {
    auto& inst = *static_cast<Instance*>(opaque);
    if (inst.stop && inst.stop->load(std::memory_order_relaxed)) return 1;
    ++inst.interruptChecks;
    const auto limit = inst.registering ? inst.host->budget.loadInterrupts : inst.host->budget.interrupts;
    if (inst.interruptChecks >= limit) {
        inst.interruptHit = true;
        return 1;
    }
    return 0;
}

// The raw functions, for modules that run before the engine's own; Lib/Console.js replaces them.
JSValue jsConsoleLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    std::string line;
    for (int i = 0; i < argc; ++i) {
        if (i) line += ' ';
        const char* s = JS_ToCString(ctx, argv[i]);
        if (s) {
            line += s;
            JS_FreeCString(ctx, s);
        }
    }
    line += '\n';
    if (inst && inst->host) inst->appendLog(line, inst->host->budget.log);
    return JS_UNDEFINED;
}

JSValue jsPrint(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    inst.appendLog(jsReadString(ctx, argv[1]) + "\n", inst.host->budget.log, jsReadString(ctx, argv[0]));
    return JS_UNDEFINED;
}

int initEngineModule(JSContext* ctx, JSModuleDef* mod) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    attachCoreModule(ctx, mod, *inst);
    attachShaderModule(ctx, mod);
    attachEventModule(ctx, mod);
    attachInputModule(ctx, mod);
    attachContentModule(ctx, mod, *inst);
    attachExtModule(ctx, mod, *inst);
    return attachLibrary(ctx, mod, *inst);
}

}  // namespace

void attachConsoleNatives(JSContext* ctx, JSValue native) { JS_SetPropertyStr(ctx, native, "print", JS_NewCFunction(ctx, jsPrint, "print", 2)); }

Instance::~Instance() {
    if (ctx) {
        for (auto& s : systems) {
            if (!JS_IsUndefined(s.fn)) JS_FreeValue(ctx, s.fn);
            s.fn = JS_UNDEFINED;
        }
        for (auto& t : tests) JS_FreeValue(ctx, t.fn);
        for (auto& [name, task] : tasks) JS_FreeValue(ctx, task.run);
        for (auto& [key, w] : waiting) for (const JSValue v : {w.fn, w.options, w.about.through}) JS_FreeValue(ctx, v);
        for (JSValue buffer : moving) JS_FreeValue(ctx, buffer);
        for (auto& [atom, component] : known) {
            for (const JSAtom field : component.fields) JS_FreeAtom(ctx, field);
            JS_FreeAtom(ctx, atom);
        }
        for (const auto& [name, atom] : literals) JS_FreeAtom(ctx, atom);
        for (const auto& [name, method] : libraryMethods) {
            JS_FreeAtom(ctx, name);
            JS_FreeValue(ctx, method);
        }
        for (auto* v : {&testDriver, &packageAsker, &contextMethods, &inputObject, &restoreClocks, &arrived}) JS_FreeValue(ctx, std::exchange(*v, JS_UNDEFINED));
        JS_FreeContext(ctx);
        ctx = nullptr;
    }
    if (rt) {
        JS_FreeRuntime(rt);
        rt = nullptr;
    }
}

JSAtom Instance::literal(const char* name) {
    auto [it, added] = literals.try_emplace(name, JS_ATOM_NULL);
    if (added) it->second = JS_NewAtom(ctx, name);
    return it->second;
}

void Instance::appendLog(std::string_view line, std::size_t cap, std::string_view level) {
    if (host->services.print && !line.empty()) host->services.print(level, line.substr(0, line.size() - (line.back() == '\n')));
    if (log.size() >= cap) return;
    const std::size_t take = std::min(line.size(), cap - log.size());
    log.append(line.data(), take);
}

void attachCompiled(Instance& inst, JSValueConst made, const std::string& name) {
    const auto& compiled = inst.host->services.compiled;
    if (!compiled) return;
    if (const int functions = hnBind(inst.ctx, made, name.c_str(), static_cast<const HnImage*>(compiled.get())); functions >= 0) {
        inst.compiled += std::size_t(functions);
        return;
    }
    inst.appendLog(name + " is not the module that the release was compiled from; it runs interpreted\n", inst.host->budget.log);
}

Host::Compiled Host::compiled() const {
    Compiled out;
    if (const auto* inst = impl_->active.get()) {
        out.functions = inst->compiled;
        hnCounts(inst->rt, &out.returns, &out.stopped);
    }
    return out;
}

Status initRuntime(Instance& inst, const Budget& budget) {
    if (auto err = createRuntime(inst, budget)) return err;
    JS_SetInterruptHandler(inst.rt, onInterrupt, &inst);
    JS_SetModuleLoaderFunc(inst.rt, moduleNormalize, moduleLoader, &inst);
    inst.ctx = JS_NewContext(inst.rt);
    if (!inst.ctx) return Error{ErrorCode::Exhausted, "script", memoryMessage(inst)};
    JS_SetContextOpaque(inst.ctx, &inst);

    JSValue global = JS_GetGlobalObject(inst.ctx);
    JSValue console = JS_NewObject(inst.ctx);
    JS_SetPropertyStr(inst.ctx, console, "log", JS_NewCFunction(inst.ctx, jsConsoleLog, "log", 1));
    JS_SetPropertyStr(inst.ctx, console, "warn", JS_NewCFunction(inst.ctx, jsConsoleLog, "warn", 1));
    JS_SetPropertyStr(inst.ctx, console, "error", JS_NewCFunction(inst.ctx, jsConsoleLog, "error", 1));
    JS_SetPropertyStr(inst.ctx, global, "console", console);
    JS_FreeValue(inst.ctx, global);
    if (auto err = watchClocks(inst)) return err;

    JSModuleDef* mod = JS_NewCModule(inst.ctx, "@haniya/engine", initEngineModule);
    if (!mod) return Error{ErrorCode::Script, "@haniya/engine", "failed to register @haniya/engine module"};
    registerCoreExports(inst.ctx, mod);
    registerShaderExports(inst.ctx, mod);
    registerEventExports(inst.ctx, mod);
    registerInputExports(inst.ctx, mod);
    registerContentExports(inst.ctx, mod, inst);
    registerExtExports(inst.ctx, mod);
    registerLibraryExports(inst.ctx, mod);
    return {};
}

namespace {
// The first frame in the project's own code; the engine's library calls on its behalf.
std::string placeIn(std::string_view stack) {
    for (std::size_t at = 0; at < stack.size();) {
        const auto end = std::min(stack.find('\n', at), stack.size());
        const auto frame = stack.substr(at, end - at);
        at = end + 1;
        const auto open = frame.find('('), close = frame.find(')', open == std::string_view::npos ? 0 : open);
        std::string_view place;
        if (open != std::string_view::npos && close != std::string_view::npos) place = frame.substr(open + 1, close - open - 1);
        else if (const auto word = frame.find("at "); word != std::string_view::npos) place = frame.substr(word + 3);
        while (!place.empty() && (place.back() == '\r' || place.back() == ' ')) place.remove_suffix(1);
        if (!place.empty() && place != "native" && !place.starts_with("@haniya/engine")) return std::string(place);
    }
    return {};
}

// What to do about a name that only browsers or Node.js have, for "X is not defined".
std::string_view elsewhere(std::string_view name) {
    struct Names { std::string_view names, advice; };
    static constexpr Names known[] = {
        {" setTimeout setInterval clearTimeout clearInterval setImmediate requestAnimationFrame ", "a game has no timers; count ctx.tick or ctx.dt in a system"},
        {" window document navigator location HTMLElement HTMLCanvasElement Image Audio AudioContext customElements history screen alert ",
         "only browsers have it; pictures, sound, windows and input come from @haniya/engine"},
        {" localStorage sessionStorage indexedDB File FileReader ", "files of the player are read and written with ctx.files"},
        {" Worker ", "work on other processor cores is given to ctx.tasks; see defineTask"},
        {" fetch XMLHttpRequest WebSocket EventSource RTCPeerConnection ", "other computers are reached with ctx.net"},
        {" Blob URL URLSearchParams crypto ", "only browsers and Node.js have it"},
        {" process Buffer require module exports __dirname __filename global ", "only Node.js has it; a game can use code that only calculates, as ES modules"},
    };
    for (const auto& each : known)
        if (each.names.find(" " + std::string(name) + " ") != each.names.npos) return each.advice;
    return {};
}
}  // namespace

Error formatException(JSContext* ctx, Instance& inst, std::string_view fallbackPath) {
    JSValue ex = JS_GetException(ctx);
    const char* msg = JS_ToCString(ctx, ex);
    std::string text = msg ? msg : "script exception";
    if (msg) JS_FreeCString(ctx, msg);
    if (JS_IsObject(ex) && !JS_IsError(ex)) {  // Such as the error of a Pending.
        if (auto own = jsReadStringProp(ctx, ex, "message"); !own.empty()) text = std::move(own);
        else if (JSValue json = JS_JSONStringify(ctx, ex, JS_UNDEFINED, JS_UNDEFINED); JS_IsString(json)) text = jsReadString(ctx, json), JS_FreeValue(ctx, json);
        else JS_FreeValue(ctx, JS_IsException(json) ? JS_GetException(ctx) : json);
    }

    if (constexpr std::string_view end = " is not defined"; text.ends_with(end)) {
        const auto name = std::string_view(text).substr(0, text.size() - end.size());
        if (const auto advice = elsewhere(name.substr(name.rfind(' ') + 1)); !advice.empty()) text += ": " + std::string(advice);
    }

    std::string path(fallbackPath);
    const std::string customCode = jsReadStringProp(ctx, ex, "__haniyaCode");
    if (std::string customPath = jsReadStringProp(ctx, ex, "__haniyaPath"); !customPath.empty())
        path = std::move(customPath);
    const std::string loc = jsReadStringProp(ctx, ex, "fileName");
    const std::string stackText = jsReadStringProp(ctx, ex, "stack");
    JSValue line = JS_GetPropertyStr(ctx, ex, "lineNumber");
    JSValue col = JS_GetPropertyStr(ctx, ex, "columnNumber");
    std::int32_t ln = -1, cn = -1;
    if (JS_IsNumber(line)) JS_ToInt32(ctx, &ln, line);
    if (JS_IsNumber(col)) JS_ToInt32(ctx, &cn, col);
    JS_FreeValue(ctx, line);
    JS_FreeValue(ctx, col);
    JS_FreeValue(ctx, ex);

    if (inst.loaderError) {
        Error e = *inst.loaderError;
        inst.loaderError.reset();
        return e;
    }

    if (!loc.empty() && ln > 0) {
        path = loc + ":" + std::to_string(ln);
        if (cn > 0) path += ":" + std::to_string(cn);
    } else if (const auto place = placeIn(stackText); !place.empty()) {
        if (path == fallbackPath) path = place;
        else text += " (at " + place + ")";  // The path already names the call and its argument.
    }

    ErrorCode code = ErrorCode::Script;
    if (inst.interruptHit) {
        code = ErrorCode::Exhausted;
        text = executionMessage(inst);
    } else if (text.find("out of memory") != std::string::npos) {
        code = ErrorCode::Exhausted;
        text = memoryMessage(inst);
    } else if (text.find("Maximum call stack size exceeded") != std::string::npos) {
        code = ErrorCode::Exhausted;
        text = stackMessage(inst);
    } else if (!customCode.empty()) {
        if (customCode == "access.undeclared") code = ErrorCode::Undeclared;
        else if (customCode == "value.invalid") code = ErrorCode::InvalidValue;
        else if (customCode == "range.invalid") code = ErrorCode::OutOfRange;
        else if (customCode == "handle.stale") code = ErrorCode::StaleHandle;
        else if (customCode == "graph.cycle") code = ErrorCode::Cycle;
        else if (customCode == "counter.exhausted") code = ErrorCode::Exhausted;
        else if (customCode == "format.unsupported") code = ErrorCode::Unsupported;
        else if (customCode == "component.duplicate") code = ErrorCode::DuplicateComponent;
        else if (customCode == "component.missing") code = ErrorCode::MissingComponent;
        else if (customCode == "world.locked") code = ErrorCode::Locked;
        else if (customCode == "input.missing") code = ErrorCode::MissingInput;
        else if (customCode == "schedule.conflict") code = ErrorCode::Conflict;
    }
    return Error{code, toSource(inst.maps, std::move(path)), toSource(inst.maps, std::move(text))};
}

namespace {
// Calls each(place) for the project's frames, innermost first, until it returns true.
template<class Each> void frames(JSContext* ctx, Each&& each) {
    JSValue err = JS_NewError(ctx);
    const auto stack = jsReadStringProp(ctx, err, "stack");
    JS_FreeValue(ctx, err);
    for (std::size_t at = 0; at < stack.size();) {
        const auto end = std::min(stack.find('\n', at), stack.size());
        const auto line = std::string_view(stack).substr(at, end - at);
        at = end + 1;
        const auto open = line.find('('), close = line.rfind(')');
        if (open == line.npos || close == line.npos || close <= open + 1) continue;
        const auto place = line.substr(open + 1, close - open - 1);
        if (place != "native" && !place.starts_with("@haniya/engine") && place.find(':') != place.npos && each(place)) return;
    }
}
}  // namespace

std::string callerLocation(JSContext* ctx) {
    std::string out;
    frames(ctx, [&](std::string_view place) { out = place; return true; });
    return out;
}

std::string callerChain(JSContext* ctx) {
    std::string out;
    // Until the frames of the engine that called the project's function; those of what was called come first.
    JSValue err = JS_NewError(ctx);
    const auto stack = jsReadStringProp(ctx, err, "stack");
    JS_FreeValue(ctx, err);
    for (std::size_t at = 0; at < stack.size();) {
        const auto end = std::min(stack.find('\n', at), stack.size());
        const auto line = std::string_view(stack).substr(at, end - at);
        at = end + 1;
        const auto open = line.find('('), close = line.rfind(')');
        const auto place = open == line.npos || close == line.npos || close <= open ? std::string_view{} : line.substr(open + 1, close - open - 1);
        const bool engine = place.starts_with("@haniya/engine");
        if (engine && !out.empty()) break;
        if (engine || place == "native" || place.find(':') == place.npos) continue;
        out += (out.empty() ? "" : " < ") + toSource(static_cast<Instance*>(JS_GetContextOpaque(ctx))->maps, std::string(place));
    }
    return out;
}

std::string outerLocation(JSContext* ctx) {
    std::string out;
    frames(ctx, [&](std::string_view place) { out = place; return false; });
    return out;
}

std::string callerSource(JSContext* ctx) {
    return toSource(static_cast<Instance*>(JS_GetContextOpaque(ctx))->maps, callerLocation(ctx));
}

JSValue throwError(JSContext* ctx, const Error& err) {
    JSValue e = JS_NewError(ctx);
    JS_SetPropertyStr(ctx, e, "message", JS_NewStringLen(ctx, err.message.data(), err.message.size()));
    const auto cname = base::codeName(err.code);
    JS_SetPropertyStr(ctx, e, "__haniyaCode", JS_NewStringLen(ctx, cname.data(), cname.size()));
    JS_SetPropertyStr(ctx, e, "__haniyaPath", JS_NewStringLen(ctx, err.path.data(), err.path.size()));
    return JS_Throw(ctx, e);
}

Status evalModule(Instance& inst, const std::string& entry) {
    auto it = inst.sourceMap.find(entry);
    if (it == inst.sourceMap.end())
        return Error{ErrorCode::MissingInput, entry, "entry module not found"};
    inst.resetInterrupt();
    inst.currentModule = entry;
    JSValue func = JS_Eval(inst.ctx, it->second.data(), it->second.size(), entry.c_str(),
                           JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(func)) return formatException(inst.ctx, inst, entry);
    attachCompiled(inst, func, entry);
    if (JS_ResolveModule(inst.ctx, func) < 0) {
        JS_FreeValue(inst.ctx, func);
        return formatException(inst.ctx, inst, entry);
    }
    JSValue res = JS_EvalFunction(inst.ctx, func);
    if (JS_IsException(res)) return formatException(inst.ctx, inst, entry);
    if (JS_IsPromise(res)) {
        JSContext* pending{};
        while (JS_ExecutePendingJob(inst.rt, &pending) > 0) {}
        const auto pState = JS_PromiseState(inst.ctx, res);
        if (pState == JS_PROMISE_REJECTED) {
            JSValue reason = JS_PromiseResult(inst.ctx, res);
            JS_FreeValue(inst.ctx, res);
            JS_Throw(inst.ctx, reason);
            return formatException(inst.ctx, inst, entry);
        }
        if (pState == JS_PROMISE_PENDING) {
            JS_FreeValue(inst.ctx, res);
            return Error{ErrorCode::Unsupported, entry, "top-level unresolved await is not supported in script modules"};
        }
    }
    JS_FreeValue(inst.ctx, res);
    return {};
}

}  // namespace haniya::script
