#include "Internal.hpp"
#include <algorithm>
#include <cstring>

namespace haniya::script {
namespace {

std::string normalizePath(std::string_view base, std::string_view spec) {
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
    std::string resolved = normalizePath(baseName ? baseName : "", name ? name : "");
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
    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(func));
    JS_FreeValue(ctx, func);
    return mod;
}

int onInterrupt(JSContext*, void* opaque) {
    auto& inst = *static_cast<Instance*>(opaque);
    ++inst.interruptChecks;
    if (inst.host && inst.host->budget.interrupts > 0 && inst.interruptChecks >= inst.host->budget.interrupts) {
        inst.interruptHit = true;
        return 1;
    }
    return 0;
}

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

int initEngineModule(JSContext* ctx, JSModuleDef* mod) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    attachCoreModule(ctx, mod, *inst);
    attachContentModule(ctx, mod, *inst);
    return 0;
}

}  // namespace

Instance::~Instance() {
    if (ctx) {
        for (auto& s : systems) {
            if (!JS_IsUndefined(s.fn)) JS_FreeValue(ctx, s.fn);
            s.fn = JS_UNDEFINED;
        }
        JS_FreeContext(ctx);
        ctx = nullptr;
    }
    if (rt) {
        JS_FreeRuntime(rt);
        rt = nullptr;
    }
}

void Instance::appendLog(std::string_view line, std::size_t cap) {
    if (log.size() >= cap) return;
    const std::size_t take = std::min(line.size(), cap - log.size());
    log.append(line.data(), take);
}

Status initRuntime(Instance& inst, const Budget& budget) {
    inst.rt = JS_NewRuntime();
    if (!inst.rt) return Error{ErrorCode::Exhausted, "script", "failed to create QuickJS runtime"};
    JS_SetMemoryLimit(inst.rt, budget.memory);
    JS_SetMaxStackSize(inst.rt, budget.maxStack);
    JS_SetInterruptHandler(inst.rt, onInterrupt, &inst);
    JS_SetModuleLoaderFunc(inst.rt, moduleNormalize, moduleLoader, &inst);
    inst.ctx = JS_NewContext(inst.rt);
    if (!inst.ctx) return Error{ErrorCode::Exhausted, "script", "failed to create QuickJS context"};
    JS_SetContextOpaque(inst.ctx, &inst);

    JSValue global = JS_GetGlobalObject(inst.ctx);
    JSValue console = JS_NewObject(inst.ctx);
    JS_SetPropertyStr(inst.ctx, console, "log", JS_NewCFunction(inst.ctx, jsConsoleLog, "log", 1));
    JS_SetPropertyStr(inst.ctx, console, "warn", JS_NewCFunction(inst.ctx, jsConsoleLog, "warn", 1));
    JS_SetPropertyStr(inst.ctx, console, "error", JS_NewCFunction(inst.ctx, jsConsoleLog, "error", 1));
    JS_SetPropertyStr(inst.ctx, global, "console", console);
    JS_FreeValue(inst.ctx, global);

    JSModuleDef* mod = JS_NewCModule(inst.ctx, "@haniya/engine", initEngineModule);
    if (!mod) return Error{ErrorCode::Script, "@haniya/engine", "failed to register @haniya/engine module"};
    registerCoreExports(inst.ctx, mod);
    registerContentExports(inst.ctx, mod, inst);
    return {};
}

Error formatException(JSContext* ctx, Instance& inst, std::string_view fallbackPath) {
    JSValue ex = JS_GetException(ctx);
    const char* msg = JS_ToCString(ctx, ex);
    std::string text = msg ? msg : "script exception";
    if (msg) JS_FreeCString(ctx, msg);

    std::string path(fallbackPath);
    JSValue file = JS_GetPropertyStr(ctx, ex, "fileName");
    JSValue line = JS_GetPropertyStr(ctx, ex, "lineNumber");
    JSValue col = JS_GetPropertyStr(ctx, ex, "columnNumber");
    JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
    JSValue codeProp = JS_GetPropertyStr(ctx, ex, "__haniyaCode");
    JSValue pathProp = JS_GetPropertyStr(ctx, ex, "__haniyaPath");

    std::string customCode;
    if (JS_IsString(codeProp)) {
        if (const char* c = JS_ToCString(ctx, codeProp)) {
            customCode = c;
            JS_FreeCString(ctx, c);
        }
    }
    if (JS_IsString(pathProp)) {
        if (const char* p = JS_ToCString(ctx, pathProp)) {
            path = p;
            JS_FreeCString(ctx, p);
        }
    }

    std::string loc;
    if (JS_IsString(file)) {
        if (const char* f = JS_ToCString(ctx, file)) {
            loc = f;
            JS_FreeCString(ctx, f);
        }
    }
    std::int32_t ln = -1, cn = -1;
    if (JS_IsNumber(line)) JS_ToInt32(ctx, &ln, line);
    if (JS_IsNumber(col)) JS_ToInt32(ctx, &cn, col);
    std::string stackText;
    if (JS_IsString(stack)) {
        if (const char* s = JS_ToCString(ctx, stack)) {
            stackText = s;
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, file);
    JS_FreeValue(ctx, line);
    JS_FreeValue(ctx, col);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, codeProp);
    JS_FreeValue(ctx, pathProp);
    JS_FreeValue(ctx, ex);

    if (inst.loaderError) {
        Error e = *inst.loaderError;
        inst.loaderError.reset();
        return e;
    }

    if (!loc.empty() && ln > 0) {
        path = loc + ":" + std::to_string(ln);
        if (cn > 0) path += ":" + std::to_string(cn);
    } else if (!stackText.empty()) {
        const auto nl = stackText.find('\n');
        std::string first = stackText.substr(0, nl);
        const auto lp = first.find('(');
        const auto rp = first.find(')', lp == std::string::npos ? 0 : lp);
        if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1) {
            if (path == fallbackPath) path = first.substr(lp + 1, rp - lp - 1);
        } else if (const auto at = first.find("at "); at != std::string::npos) {
            auto locPart = first.substr(at + 3);
            while (!locPart.empty() && (locPart.back() == '\r' || locPart.back() == ' ')) locPart.pop_back();
            if (!locPart.empty() && path == fallbackPath) path = locPart;
        }
    }

    ErrorCode code = ErrorCode::Script;
    if (inst.interruptHit || text.find("interrupted") != std::string::npos || text.find("out of memory") != std::string::npos) {
        code = ErrorCode::Exhausted;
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
    }
    return Error{code, std::move(path), std::move(text)};
}

std::string callerLocation(JSContext* ctx) {
    JSValue err = JS_NewError(ctx);
    JSValue stack = JS_GetPropertyStr(ctx, err, "stack");
    std::string result;
    if (JS_IsString(stack)) {
        if (const char* s = JS_ToCString(ctx, stack)) {
            std::string_view sv(s);
            std::size_t pos = 0;
            while (pos < sv.size()) {
                const auto nl = sv.find('\n', pos);
                auto line = sv.substr(pos, nl == std::string_view::npos ? sv.size() - pos : nl - pos);
                const auto lp = line.find('(');
                const auto rp = line.rfind(')');
                if (lp != std::string_view::npos && rp != std::string_view::npos && rp > lp + 1) {
                    auto inside = line.substr(lp + 1, rp - lp - 1);
                    if (inside != "native" && inside.find(':') != std::string_view::npos) {
                        result = std::string(inside);
                        break;
                    }
                }
                if (nl == std::string_view::npos) break;
                pos = nl + 1;
            }
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, err);
    return result;
}

JSValue throwError(JSContext* ctx, const Error& err) {
    JSValue e = JS_NewError(ctx);
    JS_SetPropertyStr(ctx, e, "message", JS_NewStringLen(ctx, err.message.data(), err.message.size()));
    const auto cname = base::codeName(err.code);
    JS_SetPropertyStr(ctx, e, "__haniyaCode", JS_NewStringLen(ctx, cname.data(), cname.size()));
    JS_SetPropertyStr(ctx, e, "__haniyaPath", JS_NewStringLen(ctx, err.path.data(), err.path.size()));
    return JS_Throw(ctx, e);
}

Status evalEntryModule(Instance& inst) {
    auto it = inst.sourceMap.find(inst.entry);
    if (it == inst.sourceMap.end())
        return Error{ErrorCode::MissingInput, inst.entry, "entry module not found"};
    inst.resetInterrupt();
    inst.currentModule = inst.entry;
    JSValue func = JS_Eval(inst.ctx, it->second.data(), it->second.size(), inst.entry.c_str(),
                           JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(func)) return formatException(inst.ctx, inst, inst.entry);
    if (JS_ResolveModule(inst.ctx, func) < 0) {
        JS_FreeValue(inst.ctx, func);
        return formatException(inst.ctx, inst, inst.entry);
    }
    JSValue res = JS_EvalFunction(inst.ctx, func);
    if (JS_IsException(res)) return formatException(inst.ctx, inst, inst.entry);
    if (JS_IsPromise(res)) {
        JSContext* pending{};
        while (JS_ExecutePendingJob(inst.rt, &pending) > 0) {}
        if (JS_PromiseState(inst.ctx, res) == JS_PROMISE_REJECTED) {
            JSValue reason = JS_PromiseResult(inst.ctx, res);
            JS_FreeValue(inst.ctx, res);
            JS_Throw(inst.ctx, reason);
            return formatException(inst.ctx, inst, inst.entry);
        }
    }
    JS_FreeValue(inst.ctx, res);
    return {};
}

}  // namespace haniya::script
