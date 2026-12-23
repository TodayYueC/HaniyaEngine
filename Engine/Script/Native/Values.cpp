// How a value is written in C: conversions, ownership and the ways out to the interpreter.
#include "Writer.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace haniya::script::native {
Rep join(Rep a, Rep b) {
    if (a == b || b == Rep::None) return a;
    if (a == Rep::None) return b;
    if (a == Rep::Any || b == Rep::Any || a == Rep::Bool || b == Rep::Bool) return Rep::Any;
    return Rep::Real;
}
const char* cType(Rep r) {
    switch (r) {
    case Rep::Int: case Rep::Bool: return "int32_t";
    case Rep::Uint: return "uint32_t";
    case Rep::Real: return "double";
    default: return "JSValue";
    }
}
std::string literal(double d) {
    if (std::isnan(d)) return "hnReal(0x7ff8000000000000ull)";
    if (std::isinf(d)) return d < 0 ? "hnReal(0xfff0000000000000ull)" : "hnReal(0x7ff0000000000000ull)";
    char text[40];
    std::snprintf(text, sizeof text, "%.17g", d);
    std::string s = text;
    if (s.find_first_of(".e") == std::string::npos) s += ".0";
    return "(" + s + ")";
}

Value Writer::pop() {
    Value v = std::move(stack_.back());
    stack_.pop_back();
    return v;
}
Value& Writer::push(Value v) { return stack_.emplace_back(std::move(v)); }
Value& Writer::push(Rep rep, const std::string& expression) {
    Value v;
    v.rep = rep;
    v.c = temp(rep, expression);
    return push(std::move(v));
}
std::string Writer::temp(Rep rep, const std::string& expression) {
    const auto name = cat("t", temps_++);
    line(expression.empty() ? cat(cType(rep), " ", name, ";") : cat(cType(rep), " ", name, " = ", expression, ";"));
    return name;
}

// A JSValue without a new count.
std::string Writer::borrow(const Value& v) {
    switch (v.known) {
    case Value::Math: return "U->maths[0]";
    case Value::MathFunction: return cat("U->maths[", v.id, "]");
    case Value::Catch: return cat("JS_MKVAL(JS_TAG_CATCH_OFFSET, ", v.id, ")");
    default: break;
    }
    switch (v.rep) {
    case Rep::Int: return cat("hnInt(", v.c, ")");
    case Rep::Uint: return cat("hnUint(", v.c, ")");
    case Rep::Bool: return cat("hnBool(", v.c, ")");
    case Rep::Real: return cat("hnNumber(", v.c, ")");
    default: return v.c;
    }
}
// A JSValue the receiver has to free.
std::string Writer::box(const Value& v) {
    const bool counted = v.rep == Rep::Any && v.known != Value::Catch;
    return counted && (v.own != Value::Owned || v.known == Value::Math || v.known == Value::MathFunction) ? cat("hnDup(", borrow(v), ")") : borrow(v);
}
std::string Writer::number(const Value& v) { return v.rep == Rep::Real ? v.c : cat("(double)", v.c); }
void Writer::needNumber(const Value& v) {
    if (v.own == Value::Held && v.local <= -2 && self_.any) ++self_.numbers[-2 - v.local];
}
std::string Writer::real(const Value& v, const std::string& otherwise) {
    if (numeric(v.rep)) return number(v);
    if (v.c == "JS_UNDEFINED") return literal(std::nan(""));
    if (v.c == "JS_NULL") return "(0.0)";
    needNumber(v);
    const auto t = temp(Rep::Real, "");
    line(cat("HN_REAL(", t, ", ", borrow(v), ", ", otherwise, ");"));
    return t;
}
std::string Writer::wrap(const Value& v, const std::string& otherwise) {
    if (v.rep == Rep::Int || v.rep == Rep::Bool) return v.c;
    if (v.rep == Rep::Uint) return cat("(int32_t)", v.c);
    if (v.rep == Rep::Real) return cat("hnWrap(", v.c, ")");
    if (v.c == "JS_UNDEFINED" || v.c == "JS_NULL") return "(0)";
    needNumber(v);
    const auto t = temp(Rep::Int, "");
    line(cat("HN_WRAP(", t, ", ", borrow(v), ", ", otherwise, ");"));
    return t;
}
std::string Writer::truth(const Value& v) {
    if (v.known == Value::Math || v.known == Value::MathFunction) return "1";
    if (v.rep == Rep::Real) return cat("hnTruthOfReal(", v.c, ")");
    if (numeric(v.rep)) return cat("(", v.c, " != 0)");
    return cat("hnTruth(U, ", v.c, ")");
}
void Writer::release(const Value& v) {
    if (v.rep == Rep::Any && v.own == Value::Owned && !v.pseudo()) line(cat("hnFree(U, ", v.c, ");"));
}
void Writer::own(Value& v) {
    if (v.rep != Rep::Any || v.own == Value::Owned || v.pseudo()) return;
    v.c = temp(Rep::Any, cat("hnDup(", v.c, ")"));
    v.own = Value::Owned;
    v.local = -1;
}
// Before anything that may run other code or free an object.
void Writer::settle() {
    for (auto& v : stack_)
        if (v.own == Value::Loose) own(v);
}
void Writer::effect() {
    set(self_.effects);
    intact_ = false;
}
// For the rare way through a property access, which may run a getter: numbers do not mind, counted values do.
std::string Writer::loose(std::size_t operands) {
    std::string any;
    for (std::size_t i = 0; i + operands < stack_.size(); ++i)
        if (stack_[i].own == Value::Loose && stack_[i].rep == Rep::Any && !stack_[i].pseudo())
            any += cat(any.empty() ? "" : " || ", "HN_TAG(", stack_[i].c, ") < 0");
    return any;
}
// The interpreter's iterator for an array that is being walked by index.
void Writer::realise(std::size_t depth) {
    auto& it = stack_[depth];
    if (it.known == Value::Next) return realise(depth - 1);
    if (it.known != Value::Iterator) return;
    auto& next = stack_[depth + 1];
    line(cat("if (HN_TAG(", next.c, ") == JS_TAG_UNINITIALIZED) ", it.c, " = U->api->arrayIterator(ctx, ", it.c, ", n", it.id, ", &", next.c, ");"));
    it.known = next.known = Value::Nothing;
}
// Built-in functions are only used directly while nobody has replaced them. Whoever enters a function has made
// sure of it; after other code ran, it has to be asked again.
void Writer::intactNow(int pc) {
    set(self_.intact);
    if (!self_.effects || intact_) return;
    intact_ = true;
    line(cat("if (HN_UNLIKELY(*U->moved)) goto ", rest(pc, 0), ";"));
}

// Stores the lower values of the stack where the interpreter looks for them.
std::string Writer::store(std::size_t count) {
    std::string text;
    for (std::size_t i = 0, at = 0; i < count; ++i) {
        const auto& v = stack_[i];
        if (i == inner_) continue;
        const auto place = memory(at++);
        if (v.known == Value::Returns) {
            text += cat(place, " = hnInt(", v.c, "); ");
            continue;
        }
        if (v.known == Value::Iterator && i + 1 < stack_.size())
            text += cat("if (HN_TAG(", stack_[i + 1].c, ") == JS_TAG_UNINITIALIZED) ", v.c, " = U->api->arrayIterator(ctx, ", v.c, ", n", v.id, ", &", stack_[i + 1].c, "); ");
        text += cat(place, " = ", box(v), "; ");
    }
    return text;
}
// A label where the interpreter takes over: at instruction pc with the stack as it is now, less `drop` values and
// plus `push`. thrown 1: there is an exception. 2: it happens now and then, so that it does not count.
std::string Writer::rest(int pc, int thrown, std::size_t drop, const std::string& push, bool stepped) {
    set(self_.fails);
    if (thrown == 1) set(self_.frame);
    const auto label = cat("x", labels_++);
    const auto count = stack_.size() - drop;
    auto stored = count - (inner_ < count);
    if (thrown == 1 && !stepped && push.empty() && inner_ == NoValue) {
        // Of what lies above the last catch, the interpreter only frees what is ours.
        auto kept = count;
        while (kept && stack_[kept - 1].known != Value::Catch) --kept;
        auto text = store(kept);
        stored = kept;
        for (auto i = kept; i < count; ++i)
            if (const auto& v = stack_[i]; v.rep == Rep::Any && v.own == Value::Owned && !v.pseudo()) text += cat(memory(stored++), " = ", v.c, "; ");
        cold_ += cat("  ", label, ": ", text);
    } else cold_ += cat("  ", label, ": ", store(count));
    if (!push.empty()) cold_ += cat(memory(stored), " = ", push, "; ");
    cold_ += cat("pc_ = ", pc, "; depth_ = ");
    if (stepped) cold_ += cat("(int32_t)(F.top - (M + ", base(), "))");
    else cold_ += std::to_string(stored + !push.empty());
    cold_ += cat("; thrown_ = ", thrown, "; goto rest_;\n");
    return label;
}
}  // namespace haniya::script::native
