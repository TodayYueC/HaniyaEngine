// Calls, iteration, and the instructions that the interpreter carries out one at a time.
#include "Writer.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace haniya::script::native {
namespace {
// The order of hn_watch_all in Bind.h; the first ones also that of HnApi.real.
constexpr const char* maths[] = {"acos", "asin", "atan", "cos", "exp", "log", "sin", "tan", "cosh", "sinh", "tanh", "acosh", "asinh", "atanh",
                                 "expm1", "log1p", "log2", "log10", "cbrt", "round", "sqrt", "atan2", "pow", "floor", "ceil", "trunc", "abs",
                                 "sign", "fround", "min", "max", "imul", "clz32"};
constexpr int Unary = 21;
}  // namespace

int mathFunction(const std::string& name) {
    const auto it = std::ranges::find(maths, name);
    return it == std::end(maths) ? 0 : static_cast<int>(it - std::begin(maths)) + 1;
}
bool mathConstant(const std::string& name, double& value) {
    static const std::map<std::string, double> constants{{"PI", std::numbers::pi}, {"E", std::numbers::e}, {"SQRT2", 1.4142135623730951},
        {"SQRT1_2", 0.7071067811865476}, {"LN2", 0.6931471805599453}, {"LN10", 2.302585092994046}, {"LOG2E", 1.4426950408889634}, {"LOG10E", 0.4342944819032518}};
    const auto it = constants.find(name);
    if (it == constants.end()) return false;
    value = it->second;
    return true;
}

// Math.f(...): on the stack are Math, the function and `count` arguments.
bool Writer::mathCall(const Instruction& i, int count) {
    const auto first = stack_.size() - static_cast<std::size_t>(count);
    const std::string name = maths[stack_[first - 1].id - 1];
    const int needed = name == "atan2" || name == "pow" || name == "imul" ? 2 : 1;
    if (count < needed) return false;
    const bool whole = name == "imul" || name == "clz32";
    const int used = name == "min" || name == "max" ? count : needed;
    for (int n = used; n < count; ++n)
        if (stack_[first + static_cast<std::size_t>(n)].rep == Rep::Any) return false;
    // Everything is converted before anything is taken from the stack: the interpreter may have to do the call.
    std::string label;
    bool ints = true;
    for (int n = 0; n < used; ++n) {
        const Rep r = stack_[first + static_cast<std::size_t>(n)].rep;
        if (r != Rep::Int) ints = false;
        if (r == Rep::Any && label.empty()) label = rest(i.pc, 0);
    }
    std::vector<std::string> values;
    for (int n = 0; n < used; ++n) {
        const auto& v = stack_[first + static_cast<std::size_t>(n)];
        values.push_back(whole ? wrap(v, label) : ints ? v.c : real(v, label));
    }
    const auto x = ints && !whole ? cat("(double)", values[0]) : values[0];
    const int id = mathFunction(name) - 1;
    Rep rep = Rep::Real;
    std::string e;
    if (name == "imul") rep = Rep::Int, e = cat("(int32_t)((uint32_t)", values[0], " * (uint32_t)", values[1], ")");
    else if (name == "clz32") rep = Rep::Int, e = cat("hnClz((uint32_t)", values[0], ")");
    else if (ints && (name == "round" || name == "floor" || name == "ceil" || name == "trunc")) rep = Rep::Int, e = values[0];
    else if (name == "min" || name == "max") {
        rep = ints ? Rep::Int : Rep::Real, e = values[0];
        for (std::size_t n = 1; n < values.size(); ++n)
            e = temp(rep, ints ? cat(e, name == "min" ? " < " : " > ", values[n], " ? ", e, " : ", values[n]) : cat(name == "min" ? "hnMin(" : "hnMax(", e, ", ", values[n], ")"));
    } else if (name == "atan2" || name == "pow") e = cat("U->api->real2[", id - Unary, "](", x, ", ", ints ? "(double)" : "", values[1], ")");
    else if (name == "fround") e = cat("(double)(float)", x);
    else if (name == "sqrt") e = cat("sqrt(", x, ")");
    else if (id < Unary) e = cat("U->api->real[", id, "](", x, ")");
    else e = cat("hn", static_cast<char>(name[0] - 32) == 'F' ? "Floor" : name == "ceil" ? "Ceil" : name == "trunc" ? "Trunc" : name == "abs" ? "Abs" : "Sign", "(", x, ")");
    for (int n = 0; n < count + 2; ++n) pop();
    push(rep, e);
    return true;
}

// The arguments as an array; they still belong to the stack.
std::string Writer::list(std::size_t first, int count) {
    if (!count) return "0";
    const auto name = cat("t", temps_++);
    line(cat("JSValueConst ", name, "[", count, "]; "));
    for (int n = 0; n < count; ++n) line(cat(name, "[", n, "] = ", borrow(stack_[first + static_cast<std::size_t>(n)]), ";"));
    return name;
}

void Writer::giveBack(const Value& v) {
    Value out = v;
    raise(self_.returns, self_.any || v.pseudo() ? Rep::Any : v.rep);
    const auto value = self_.returns == Rep::Any ? box(out) : self_.returns == Rep::Real ? number(out) : out.c;
    line(cat("ret_ = ", value, ";"));
    for (const auto& left : stack_) release(left);
    line("goto done_;");
    ended_ = true;
}

bool Variant::reaches(const Variant& other) const {
    std::set<const Variant*> seen;
    std::vector<const Variant*> open{this};
    while (!open.empty()) {
        const auto* const v = open.back();
        open.pop_back();
        if (v == &other) return true;
        if (seen.insert(v).second) open.insert(open.end(), v->calls.begin(), v->calls.end());
    }
    return false;
}

// A function that is known when the game is built, called with the types the arguments have.
bool Writer::directCall(const Instruction& i, std::size_t at, int count, bool last) {
    if (stack_[at].known != Value::Closure) return false;
    const auto& callee = all_.program.functions[static_cast<std::size_t>(stack_[at].id)];
    if (!callee.refused.empty() || callee.special) return false;
    std::vector<Rep> types;
    for (int n = 0; n < callee.view.arguments; ++n) {
        const Rep r = n < count ? stack_[at + 1 + static_cast<std::size_t>(n)].rep : Rep::Any;
        types.push_back(r == Rep::Uint || r == Rep::Bool ? (r == Rep::Bool ? Rep::Any : Rep::Real) : r == Rep::None ? Rep::Int : r);
    }
    Variant* const v = all_.variant(callee.id, types);
    if (!v) return false;
    self_.calls.insert(v);
    if (v->reaches(self_)) set(self_.frame);  // A recursion has to look at the stack.
    if (v->intact) intactNow(i.pc);
    if (v->effects) settle();
    std::string arguments;
    for (int n = 0; n < callee.view.arguments; ++n) {
        std::string value = "JS_UNDEFINED";
        if (n < count) {
            const auto& a = stack_[at + 1 + static_cast<std::size_t>(n)];
            value = v->parameters[n] == Rep::Any ? borrow(a) : v->parameters[n] == Rep::Real ? number(a) : a.c;
        }
        arguments += cat(", ", value);
    }
    if (v->fails || v->frame) set(self_.frame), line(at_(i.next));
    const Rep returns = v->returns == Rep::None ? Rep::Any : v->returns;
    const auto t = temp(returns, cat(v->name, "(U, ctx, ", borrow(stack_[at]), arguments, ")"));
    if (v->effects) effect();
    if (v->fails) {
        const auto drop = static_cast<std::size_t>(count) + 1;
        const auto thrown = rest(i.next, 1);
        if (returns == Rep::Any) line(cat("if (HN_UNLIKELY(JS_IsException(", t, "))) goto ", thrown, ";"));
        else {
            line("if (HN_UNLIKELY(U->pending)) {");
            line(cat("    if (U->pending == 1) { U->pending = 0; goto ", thrown, "; }"));
            if (last) {  // Nothing follows: what came instead of a number is this function's result too.
                const bool typed = self_.returns != Rep::Any && !self_.any;
                line(typed ? "    ret_ = 0;" : "    U->pending = 0; ret_ = U->result;");
                for (const auto& left : stack_) release(left);
                line("    goto done_;\n    }");
            } else {
                line("    U->pending = 0;");
                for (std::size_t n = at; n < stack_.size(); ++n) release(stack_[n]);
                line(cat("    goto ", rest(i.next, 0, drop, "U->result"), ";\n    }"));
            }
        }
    }
    for (int n = 0; n <= count; ++n) release(pop());
    Value out;
    out.rep = returns, out.c = t;
    push(std::move(out));
    return true;
}

void Writer::call(const Instruction& i, bool method) {
    const int count = i.a;
    const auto callee = stack_.size() - static_cast<std::size_t>(count) - 1;
    const bool last = i.op == Op::tail_call || i.op == Op::tail_call_method;
    const auto finish = [&] {
        if (last) giveBack(pop());
    };
    if (method && stack_[callee].known == Value::MathFunction && stack_[callee - 1].known == Value::Math && mathCall(i, count)) return finish();
    if (method) realise(callee - 1);
    if (!method && directCall(i, callee, count, last)) return finish();
    settle();
    set(self_.frame);
    const auto function = borrow(stack_[callee]);
    const std::string self = method ? borrow(stack_[callee - 1]) : "JS_UNDEFINED";
    const auto result = temp(Rep::Any, "");
    const auto& name = stack_[callee].method;
    bool open = false;
    if (method && name == "get" && count == 1) {
        const auto& key = stack_.back();
        const bool real = numeric(key.rep) && key.rep != Rep::Bool;
        const auto k = real ? number(key) : cat("&", temp(Rep::Any, borrow(key)));
        const auto found = cat("t", temps_++);
        line(cat("if (HN_LIKELY(hnIsMapGet(U, ", function, ", ", self, "))) { const JSValue* ", found, " = U->api->", real ? "mapReal" : "mapAny", "(ctx, ", self, ", ", k, "); if (", found, ") ",
                 result, " = hnDup(*", found, "); else ", result, " = JS_UNDEFINED; }"));
        line("else {"), open = true;
    } else if (method && name == "push" && count == 1) {
        const auto v = temp(Rep::Any, cat("hnDup(", borrow(stack_.back()), ")"));
        line(cat("if (HN_LIKELY(hnPush(U, ", function, ", ", self, ", ", v, "))) ", result, " = HN_VIEW(", self, ")->properties[0];"));
        line(cat("else { hnFree(U, ", v, ");")), open = true;
    }
    line(at_(i.next));
    line(cat(result, " = hnCall(U, ", function, ", ", self, ", ", count, ", ", list(callee + 1, count), ");"));
    if (open) line("}");
    line(cat("if (HN_UNLIKELY(JS_IsException(", result, "))) goto ", rest(i.next, 1), ";"));
    for (int n = 0; n < count + 1 + method; ++n) release(pop());
    Value v;
    v.c = result;
    push(std::move(v));
    effect();
    finish();
}

void Writer::construct(const Instruction& i) {
    const int count = i.a;
    settle();
    set(self_.frame);
    const auto first = stack_.size() - static_cast<std::size_t>(count);
    line(at_(i.next));
    const auto arguments = list(first, count);
    const auto t = temp(Rep::Any, cat("U->api->construct(ctx, ", borrow(stack_[first - 2]), ", ", borrow(stack_[first - 1]), ", ", count, ", ", arguments, ")"));
    line(cat("if (HN_UNLIKELY(JS_IsException(", t, "))) goto ", rest(i.next, 1), ";"));
    for (int n = 0; n < count + 2; ++n) release(pop());
    Value v;
    v.c = t;
    push(std::move(v));
    effect();
}

void Writer::global(const Instruction& i) {
    const auto& name = f_.atoms[static_cast<std::size_t>(&i - f_.code.data())];
    if (name == "Math") {
        intactNow(i.pc);
        Value v;
        v.known = Value::Math;
        push(std::move(v));
        return;
    }
    if (name == "NaN" || name == "Infinity") {  // Neither can be changed.
        Value v;
        v.rep = Rep::Real, v.c = literal(name == "NaN" ? std::nan("") : INFINITY);
        push(std::move(v));
        return;
    }
    settle();
    line(at_(i.next));
    const auto t = temp(Rep::Any, cat("U->api->global(ctx, U->atoms[", all_.atom(f_.id, i.pc), "])"));
    line(cat("if (HN_UNLIKELY(JS_IsException(", t, "))) goto ", rest(i.next, 1), ";"));
    Value v;
    v.c = t;
    push(std::move(v));
    effect();
}

void Writer::iterate(const Instruction& i) {
    const Value from = pop();
    settle();
    const auto d = stack_.size();
    const auto value = box(from);
    Value it, next, end;
    it.c = cat("s", d, "v"), it.known = Value::Iterator, it.id = static_cast<int>(d);
    next.c = cat("s", d + 1, "v"), next.known = Value::Next, next.id = static_cast<int>(d);
    end.known = Value::Catch;
    line(cat("/*new:", d, "*/ { int bad_; ", at_(i.next), "bad_ = U->api->iterate(ctx, ", value, ", &", it.c, ", &", next.c, "); n", d, " = 0;"));
    Value plain = it;
    plain.known = Value::Nothing;
    push(plain);
    line(cat("if (HN_UNLIKELY(bad_)) goto ", rest(i.next, 1), "; }"));
    stack_.back() = it;
    push(next), push(end);
    effect();
}

void Writer::following(const Instruction& i) {
    const auto at = stack_.size() - 3 - static_cast<std::size_t>(i.a);
    settle();
    const auto it = stack_[at].c, next = stack_[at + 1].c;
    const auto t = temp(Rep::Any, "JS_UNDEFINED"), done = temp(Rep::Bool, "0");
    const bool walked = stack_[at].known == Value::Iterator;
    if (walked) {
        const auto n = cat("n", stack_[at].id);
        line(cat("if (HN_LIKELY(HN_TAG(", next, ") == JS_TAG_UNINITIALIZED)) {"));
        line(cat("    if (HN_LIKELY(HN_TAG(", it, ") == JS_TAG_OBJECT && HN_VIEW(", it, ")->kind == HN_ARRAY && ", n, " < HN_VIEW(", it, ")->u.array.count)) ", t,
                 " = hnDup(((JSValue*)HN_VIEW(", it, ")->u.array.data)[", n, "++]);"));
        line(cat("    else { ", at_(i.next), done, " = U->api->arrayNext(ctx, &", it, ", &", n, ", &", t, "); }\n    } else"));
    }
    line(cat("{ ", at_(i.next), done, " = U->api->following(ctx, &", it, ", ", next, ", &", t, "); }"));
    line(cat("if (HN_UNLIKELY(", done, " < 0)) goto ", rest(i.next, 1), ";"));
    Value v;
    v.c = t;
    push(std::move(v));
    v = {};
    v.rep = Rep::Bool, v.c = done;
    push(std::move(v));
    effect();
}

void Writer::closeIterator(const Instruction& i) {
    const auto at = stack_.size() - 3;
    if (stack_[at].known != Value::Iterator) return step(i, 3);
    settle();
    const auto it = stack_[at].c, next = stack_[at + 1].c;
    line(cat("if (HN_LIKELY(HN_TAG(", next, ") == JS_TAG_UNINITIALIZED)) hnFree(U, ", it, ");\n    else {"));
    stack_[at].known = stack_[at + 1].known = Value::Nothing;
    step(i, 3);
    line("}");
}

// Has the interpreter do this one instruction. `reads`: how many values from the top it looks at.
void Writer::step(const Instruction& i, int reads) {
    const auto low = stack_.size() - static_cast<std::size_t>(reads);
    for (std::size_t n = low; n < stack_.size(); ++n) realise(n);
    settle();
    set(self_.frame);
    std::string stores;
    for (std::size_t n = low; n < stack_.size(); ++n) stores += cat(memory(n), " = ", box(stack_[n]), "; ");
    line(stores);
    std::vector<Value> kept;
    for (int n = 0; n < reads; ++n) kept.insert(kept.begin(), pop());
    line(cat("if (HN_UNLIKELY(U->api->step(&F, (HnRest){", i.pc, ", ", low + static_cast<std::size_t>(reads), "}))) goto ", rest(i.next, 1, 0, {}, true), ";"));
    const int left = reads - i.pops + i.pushes;
    for (int n = 0; n < left; ++n) {
        const auto place = memory(low + static_cast<std::size_t>(n));
        const bool same = n < reads - i.pops && kept[static_cast<std::size_t>(n)].known == Value::Catch;
        if (same) push(kept[static_cast<std::size_t>(n)]);
        else push(Rep::Any, place);
    }
    effect();
}
}  // namespace haniya::script::native
