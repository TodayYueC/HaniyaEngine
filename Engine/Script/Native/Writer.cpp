#include "Writer.hpp"
#include <algorithm>

namespace haniya::script::native {
namespace {
constexpr std::size_t LongFunction = 80;  // Instructions.

// Uses the helpers that are not written out in place.
void apart(std::string& code) {
    static constexpr std::pair<std::string_view, std::string_view> names[] = {{"hnDup(", "hnKeep("}, {"hnNumber(", "hnBoxed("}, {"hnFree(", "hnDrop("}, {"hnPeek(", "hnLook("}, {"hnGrow(", "hnGrown("}, {"hnElement(", "hnFind("}};
    for (const auto& [from, to] : names)
        for (auto at = code.find(from); at != std::string::npos; at = code.find(from, at + to.size())) code.replace(at, from.size(), to);
}
}  // namespace

void Writer::raise(Rep& at, Rep with) {
    if (const Rep r = join(at, with); r != at) at = r, all_.changed();
}
void Writer::set(bool& fact) {
    if (!fact) fact = true, all_.changed();
}

// Leaves the block for the instruction at pc: puts the stack where that block expects it.
void Writer::flow(int pc) {
    auto [it, fresh] = self_.entries.try_emplace(pc);
    auto& entry = it->second;
    if (fresh) {
        all_.changed();
        entry.assigned = assigned_;
        for (const auto& v : stack_) entry.stack.push_back({v.rep, v.known == Value::Math || v.known == Value::MathFunction ? Value::Nothing : v.known, v.id, v.returns});
    }
    for (std::size_t i = 0; i < assigned_.size(); ++i)
        if (entry.assigned[i] && !assigned_[i]) entry.assigned[i] = false, all_.changed();
    for (std::size_t i = 0; i < stack_.size(); ++i) {
        auto& slot = entry.stack[i];
        const auto& v = stack_[i];
        raise(slot.rep, v.rep);
        if (slot.known == Value::Returns) {
            for (const int r : v.returns)
                if (slot.returns.insert(r).second) all_.changed();
            continue;
        }
        const bool moved = (slot.known == Value::Iterator && slot.id != static_cast<int>(i)) || (slot.known == Value::Next && slot.id + 1 != static_cast<int>(i));
        if (slot.known != Value::Nothing && (slot.known != v.known || slot.id != v.id || moved)) slot.known = Value::Nothing, slot.id = 0, all_.changed();
    }
    for (std::size_t i = 0; i < stack_.size(); ++i)
        if ((stack_[i].known == Value::Iterator || stack_[i].known == Value::Next) && entry.stack[i].known != stack_[i].known) realise(i);
    // Values that already sit in another slot must not be overwritten before they are read.
    std::vector<std::string> values(stack_.size());
    for (std::size_t i = 0; i < stack_.size(); ++i) {
        const auto& slot = entry.stack[i];
        const auto& v = stack_[i];
        const auto home = cat("s", i, slot.rep == Rep::Any ? "v" : slot.rep == Rep::Real ? "d" : "i");
        if (slot.known == Value::Catch || (v.c == home && slot.rep == v.rep)) continue;
        std::string value = slot.rep == Rep::Any ? box(v) : slot.rep == Rep::Real ? number(v) : slot.rep == Rep::Uint ? cat("(int32_t)", v.c) : v.c;
        if (v.c.starts_with("s")) value = temp(slot.rep == Rep::Uint ? Rep::Int : slot.rep, value);
        values[i] = cat(home, " = ", value, ";");
    }
    for (const auto& v : values)
        if (!v.empty()) line(v);
    line(cat("goto L", pc, ";"));
}

void Writer::enter(int pc) {
    const auto& entry = self_.entries.at(pc);
    assigned_ = entry.assigned;
    stack_.clear();
    for (std::size_t i = 0; i < entry.stack.size(); ++i) {
        const auto& slot = entry.stack[i];
        Value v;
        v.rep = slot.rep, v.known = slot.known, v.id = slot.id, v.returns = slot.returns;
        v.c = slot.rep == Rep::Uint ? cat("((uint32_t)s", i, "i)") : cat("s", i, slot.rep == Rep::Any ? "v" : slot.rep == Rep::Real ? "d" : "i");
        stack_.push_back(std::move(v));
    }
}

void Writer::block(int start, int end) {
    enter(start);
    out_.clear(), cold_.clear();
    temps_ = stashes_ = 0;
    intact_ = ended_ = false;
    for (std::size_t i = static_cast<std::size_t>(f_.at.at(start)); i < f_.code.size() && f_.code[i].pc < end && !ended_; ++i) one(f_.code[i]);
    if (!ended_) flow(end);
    apart(cold_);
    const bool again = std::ranges::any_of(loops_, [&](const auto& loop) { return start >= loop.first && start <= loop.second; });
    if (f_.code.size() > LongFunction && !again) apart(out_);
    if (stashes_ > self_.stashes) self_.stashes = stashes_, all_.changed();
}

void Writer::run() {
    const auto& view = f_.view;
    self_.locals.resize(static_cast<std::size_t>(view.variables));
    self_.arguments.resize(static_cast<std::size_t>(view.arguments));
    self_.numbers.assign(static_cast<std::size_t>(view.arguments), 0);
    for (std::size_t i = 0; i < self_.arguments.size(); ++i) self_.arguments[i].rep = join(self_.arguments[i].rep, self_.parameters[i]);
    self_.entries.try_emplace(0, Entry{{}, std::vector<bool>(self_.locals.size())});
    for (const auto& i : f_.code)
        if ((i.op == Op::goto_ || i.op == Op::if_true || i.op == Op::if_false) && i.a <= i.pc) loops_.push_back({i.a, i.pc});
    std::string blocks;
    labels_ = 0;
    for (std::size_t i = 0; i < f_.blocks.size(); ++i) {
        const int start = f_.blocks[i], end = i + 1 < f_.blocks.size() ? f_.blocks[i + 1] : f_.view.size;
        if (!self_.entries.contains(start)) continue;
        block(start, end);
        blocks += cat("L", start, ": {\n", out_, cold_, "}\n");
    }
    body(std::move(blocks));
}

void Writer::body(std::string blocks) {
    const auto& view = f_.view;
    const bool any = self_.any, frame = self_.frame;
    const Rep returns = any || self_.returns == Rep::None ? Rep::Any : self_.returns;
    std::string t = cat(cType(returns), " ", self_.name, "(HnUnit* U, JSContext* ctx, JSValueConst self");
    if (any) t += ", JSValueConst thisValue, JSValueConst target, int count, JSValueConst* given, int flags";
    else
        for (int i = 0; i < view.arguments; ++i) t += cat(", ", cType(self_.parameters[i]), " a", i);
    t += cat(") {  /* ", all_.program.modules[f_.module].name, ":", view.line, " ", f_.name.find("*/") == std::string::npos ? f_.name : "", " */\n");
    t += cat("    JSValue M[", base() + view.stack + 1, "];\n    HnVarRef* R[", view.references + 1, "];\n    HnFrame F;\n");
    t += "    HnVarRef** V = HN_VIEW(self)->u.function.variables;\n    uint32_t pc_ = 0; int32_t depth_ = 0; int thrown_ = 0;\n";
    t += cat("    ", cType(returns), " ret_;\n");
    if (!any) t += "    const JSValueConst thisValue = JS_UNDEFINED, target = JS_UNDEFINED; JSValueConst* const given = 0; const int count = 0, flags = 0;\n";
    for (int i = 0; i < view.arguments; ++i) {
        const auto& a = self_.arguments[i];
        const std::string from = any ? cat("(count > ", i, " ? given[", i, "] : JS_UNDEFINED)") : cat("a", i);
        Value v;
        v.rep = self_.parameters[i], v.c = from, v.own = Value::Held;
        if (view.locals[i].captured) t += cat("    M[", i, "] = ", box(v), ";\n");
        else if (a.known == -1) t += cat("    ", cType(a.rep), " A", i, " = ", a.rep == Rep::Any ? box(v) : a.rep == Rep::Real ? number(v) : v.c, ";\n");
        else t += cat("    const ", cType(a.rep), " A", i, " = ", from, ";\n");
    }
    for (int i = 0; i < view.variables; ++i) {
        const auto& l = self_.locals[i];
        if (view.locals[view.arguments + i].captured) t += cat("    M[", view.arguments + i, "] = JS_UNDEFINED;\n");
        else if (l.rep == Rep::Any || l.rep == Rep::None) t += cat("    JSValue L", i, " = JS_UNDEFINED;\n");
        else t += cat("    ", cType(l.rep), " L", i, " = 0;\n");
    }
    for (int i = 0; i < self_.stashes; ++i) t += cat("    JSValue h", i, " = JS_UNDEFINED;\n");
    std::set<std::string> slots;
    for (const auto& [pc, entry] : self_.entries)
        for (std::size_t i = 0; i < entry.stack.size(); ++i) {
            const auto& slot = entry.stack[i];
            slots.insert(slot.rep == Rep::Any ? cat("JSValue s", i, "v = JS_UNDEFINED") : slot.rep == Rep::Real ? cat("double s", i, "d = 0") : cat("int32_t s", i, "i = 0"));
            if (slot.known == Value::Iterator) slots.insert(cat("uint32_t n", slot.id, " = 0"));
        }
    for (std::size_t at = blocks.find("/*new:"); at != std::string::npos; at = blocks.find("/*new:", at + 1)) {  // Iterators made and used in one block.
        const auto depth = blocks.substr(at + 6, blocks.find("*/", at) - at - 6);
        const int d = std::stoi(depth);
        slots.insert(cat("JSValue s", d, "v = JS_UNDEFINED")), slots.insert(cat("JSValue s", d + 1, "v = JS_UNDEFINED")), slots.insert(cat("uint32_t n", d, " = 0"));
    }
    for (const auto& s : slots) t += cat("    ", s, ";\n");
    t += "    (void)V, (void)pc_, (void)depth_, (void)thrown_, (void)thisValue, (void)target, (void)given, (void)count, (void)flags, (void)M, (void)R, (void)F;\n";

    const auto entering = cat("hnEnter(&F, U, self, thisValue, target, count, given, M, ", view.arguments, ", R, ", view.references, ", flags);");
    if (frame) {
        t += cat("    ", entering, "\n");
        t += "    if (HN_UNLIKELY((uintptr_t)&F < *U->stackLimit) && U->api->overflow(ctx)) { thrown_ = 1; goto rest_; }\n";
        t += "    if (HN_UNLIKELY(--*U->polls <= 0) && U->api->poll(ctx)) { thrown_ = 1; goto rest_; }\n";
        set(self_.fails);
    }
    if (any && self_.intact) t += "    if (HN_UNLIKELY(*U->moved)) goto rest_;\n";
    t += "    goto L0;\n" + std::move(blocks);

    // The end of the function, and the way back to the interpreter. Both free what the function still holds.
    std::string stashes, frees, locals;
    for (int i = 0; i < self_.stashes; ++i) stashes += cat("hnFree(U, h", i, "); ");
    for (int i = 0; i < view.arguments; ++i) {
        if (view.locals[i].captured) {
            frees += cat("hnFree(U, M[", i, "]); ");
            continue;
        }
        const auto& a = self_.arguments[i];
        Value v;
        v.rep = a.rep, v.c = cat("A", i), v.own = a.known == -1 ? Value::Owned : Value::Held;
        locals += cat("M[", i, "] = ", box(v), "; ");
        if (a.known == -1 && a.rep == Rep::Any) frees += cat("hnFree(U, A", i, "); ");
    }
    for (int i = 0; i < view.variables; ++i) {
        const int m = view.arguments + i;
        if (view.locals[m].captured) {
            frees += cat("hnFree(U, M[", m, "]); ");
            continue;
        }
        Value v;
        v.rep = self_.locals[i].rep == Rep::None ? Rep::Any : self_.locals[i].rep, v.c = cat("L", i);
        locals += cat("M[", m, "] = ", box(v), "; ");
        if (v.rep == Rep::Any) frees += cat("hnFree(U, L", i, "); ");
    }
    if (self_.returns != Rep::None) {
        t += cat("done_:\n    ", view.references && frame ? "U->api->leave(&F); " : "", stashes, frees, "\n");
        t += cat("    ", frame ? "hnLeave(F, U); " : "", "return ret_;\n");
    }
    if (self_.fails || self_.intact) {
        t += cat("rest_:\n    ", stashes, locals, "\n");
        if (!frame) t += cat("    ", entering, "\n");
        t += "    {\n        JSValue r_ = U->api->resume(&F, (HnRest){pc_, depth_}, thrown_);\n";
        if (returns == Rep::Any) t += "        return r_;\n";
        else {
            const std::string fits = returns == Rep::Real ? "HN_IS_NUMBER(r_)" : returns == Rep::Bool ? "HN_TAG(r_) == JS_TAG_BOOL" : returns == Rep::Int ? "HN_TAG(r_) == JS_TAG_INT" : "HN_TAG(r_) == JS_TAG_INT && JS_VALUE_GET_INT(r_) >= 0";
            t += cat("        if (", fits, ") return ", returns == Rep::Real ? "hnToReal(r_)" : returns == Rep::Uint ? "(uint32_t)JS_VALUE_GET_INT(r_)" : "JS_VALUE_GET_INT(r_)", ";\n");
            t += "        U->pending = JS_IsException(r_) ? 1 : 2;\n        U->result = r_;\n        return 0;\n";
        }
        t += "    }\n";
    }
    self_.text = t + "}\n";
}
}  // namespace haniya::script::native
