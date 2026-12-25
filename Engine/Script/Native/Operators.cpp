// Operators, jumps and the order of the stack.
#include "Writer.hpp"
#include <algorithm>

namespace haniya::script::native {
// Instructions that only move values around. Written as in the interpreter's comments: which old value goes where.
bool Writer::shuffle(const Instruction& i) {
    const auto rearrange = [&](std::initializer_list<int> order, int taken) {
        const auto first = stack_.size() - static_cast<std::size_t>(taken);
        for (std::size_t n = first; n < stack_.size(); ++n) realise(n);
        std::vector<Value> old(stack_.begin() + static_cast<std::ptrdiff_t>(first), stack_.end());
        stack_.resize(first);
        std::vector<bool> used(old.size());
        for (const int n : order) {
            Value v = old[static_cast<std::size_t>(n)];
            if (used[static_cast<std::size_t>(n)] && v.rep == Rep::Any && v.own == Value::Owned && !v.pseudo()) {
                v.c = temp(Rep::Any, cat("hnDup(", v.c, ")"));
            }
            used[static_cast<std::size_t>(n)] = true;
            push(std::move(v));
        }
        for (std::size_t n = 0; n < old.size(); ++n)
            if (!used[n]) release(old[n]);
        return true;
    };
    switch (i.op) {
    case Op::drop: return rearrange({}, 1);
    case Op::nip: return rearrange({1}, 2);
    case Op::nip1: return rearrange({1, 2}, 3);
    case Op::dup: return rearrange({0, 0}, 1);
    case Op::dup1: return rearrange({0, 0, 1}, 2);
    case Op::dup2: return rearrange({0, 1, 0, 1}, 2);
    case Op::dup3: return rearrange({0, 1, 2, 0, 1, 2}, 3);
    case Op::insert2: return rearrange({1, 0, 1}, 2);
    case Op::insert3: return rearrange({2, 0, 1, 2}, 3);
    case Op::insert4: return rearrange({3, 0, 1, 2, 3}, 4);
    case Op::perm3: return rearrange({1, 0, 2}, 3);
    case Op::perm4: return rearrange({2, 0, 1, 3}, 4);
    case Op::perm5: return rearrange({3, 0, 1, 2, 4}, 5);
    case Op::swap: return rearrange({1, 0}, 2);
    case Op::swap2: return rearrange({2, 3, 0, 1}, 4);
    case Op::rot3l: return rearrange({1, 2, 0}, 3);
    case Op::rot3r: return rearrange({2, 0, 1}, 3);
    case Op::rot4l: return rearrange({1, 2, 3, 0}, 4);
    case Op::rot5l: return rearrange({1, 2, 3, 4, 0}, 5);
    default: return false;
    }
}

void Writer::arithmetic(const Instruction& i) {
    if (stack_.back().known == Value::Big || stack_[stack_.size() - 2].known == Value::Big) return step(i, 2);
    const auto otherwise = stack_.back().rep == Rep::Any || stack_[stack_.size() - 2].rep == Rep::Any ? rest(i.pc, 0) : std::string();
    const auto a = real(stack_[stack_.size() - 2], otherwise), b = real(stack_.back(), otherwise);
    pop(), pop();
    switch (i.op) {
    case Op::sub: push(Rep::Real, cat(a, " - ", b)); break;
    case Op::mul: push(Rep::Real, cat(a, " * ", b)); break;
    case Op::div: push(Rep::Real, cat("hnDivide(", a, ", ", b, ")")); break;
    case Op::mod: push(Rep::Real, cat("hnMod(U, ", a, ", ", b, ")")); break;
    default: push(Rep::Real, cat("U->api->real2[1](", a, ", ", b, ")")); break;
    }
}

void Writer::add(const Instruction& i) {
    const Value a = stack_[stack_.size() - 2], b = stack_.back();
    const bool text = a.known == Value::Text || b.known == Value::Text || a.known == Value::Big || b.known == Value::Big;
    if (numeric(a.rep) && numeric(b.rep)) {
        pop(), pop();
        push(Rep::Real, cat(number(a), " + ", number(b)));
        return;
    }
    if (!text && (numeric(a.rep) || numeric(b.rep))) {
        const auto otherwise = rest(i.pc, 0);
        const auto x = real(a, otherwise), y = real(b, otherwise);
        pop(), pop();
        push(Rep::Real, cat(x, " + ", y));
        return;
    }
    pop(), pop();
    settle();
    set(self_.frame);
    const auto t = temp(Rep::Any, "");
    const bool unknown = a.rep == Rep::Any && b.rep == Rep::Any && !text && !a.pseudo() && !b.pseudo();
    if (unknown) line(cat("if (HN_IS_NUMBER(", a.c, ") && HN_IS_NUMBER(", b.c, ")) ", t, " = hnNumber(hnToReal(", a.c, ") + hnToReal(", b.c, ")); else"));
    line(cat("{ JSValue p_[2]; p_[0] = ", box(a), "; p_[1] = ", box(b), "; ", at_(i.next)));
    line(cat("  if (HN_UNLIKELY(U->api->add(ctx, p_))) goto ", rest(i.next, 1), "; ", t, " = p_[0]; }"));
    Value v;
    v.c = t;
    if (text && a.known != Value::Big && b.known != Value::Big) v.known = Value::Text;
    push(std::move(v));
    effect();
}

void Writer::bits(const Instruction& i) {
    if (stack_.back().known == Value::Big || stack_[stack_.size() - 2].known == Value::Big) return step(i, 2);
    const auto otherwise = stack_.back().rep == Rep::Any || stack_[stack_.size() - 2].rep == Rep::Any ? rest(i.pc, 0) : std::string();
    const auto a = wrap(stack_[stack_.size() - 2], otherwise), b = wrap(stack_.back(), otherwise);
    pop(), pop();
    switch (i.op) {
    case Op::and_: push(Rep::Int, cat(a, " & ", b)); break;
    case Op::or_: push(Rep::Int, cat(a, " | ", b)); break;
    case Op::xor_: push(Rep::Int, cat(a, " ^ ", b)); break;
    case Op::shl: push(Rep::Int, cat("(int32_t)((uint32_t)", a, " << (", b, " & 31))")); break;
    case Op::sar: push(Rep::Int, cat(a, " >> (", b, " & 31)")); break;
    default: push(Rep::Uint, cat("(uint32_t)", a, " >> (", b, " & 31)")); break;
    }
}

void Writer::compare(const Instruction& i) {
    static const std::map<Op, std::pair<int, const char*>> operators{{Op::lt, {0, "<"}}, {Op::lte, {1, "<="}}, {Op::gt, {2, ">"}}, {Op::gte, {3, ">="}},
        {Op::eq, {4, "=="}}, {Op::neq, {5, "!="}}, {Op::strict_eq, {6, "=="}}, {Op::strict_neq, {7, "!="}}};
    const auto& [id, sign] = operators.at(i.op);
    const Value a = stack_[stack_.size() - 2], b = stack_.back();
    const auto isReal = [](const Value& v) { return numeric(v.rep) && v.rep != Rep::Bool; };
    if (isReal(a) && isReal(b)) {
        pop(), pop();
        push(Rep::Bool, a.rep == b.rep ? cat(a.c, " ", sign, " ", b.c) : cat(number(a), " ", sign, " ", number(b)));
        return;
    }
    pop(), pop();
    settle();
    set(self_.frame);
    const bool same = id >= 6;
    if (isReal(a) || isReal(b)) {  // Only one of them has to be looked at.
        const Value& other = isReal(a) ? b : a;
        const auto t = temp(Rep::Bool, "");
        const auto reals = isReal(a) ? cat(number(a), " ", sign, " hnToReal(", borrow(other), ")") : cat("hnToReal(", borrow(other), ") ", sign, " ", number(b));
        line(cat("if (HN_LIKELY(HN_IS_NUMBER(", borrow(other), "))) ", t, " = ", reals, "; else"));
        line(cat("{ JSValue p_[2]; p_[0] = ", box(a), "; p_[1] = ", box(b), "; ", at_(i.next), t, " = U->api->compare(ctx, p_, ", id, "); }"));
        line(cat("if (HN_UNLIKELY(", t, " < 0)) goto ", rest(i.next, 1), ";"));
        Value v;
        v.rep = Rep::Bool, v.c = t;
        push(std::move(v));
        effect();
        return;
    }
    const auto x = temp(Rep::Any, borrow(a)), y = temp(Rep::Any, borrow(b)), t = temp(Rep::Bool, "");
    if (same) line(cat(t, " = hnSame(", x, ", ", y, "); if (HN_UNLIKELY(", t, " == 2))"));
    else line(cat("if (HN_LIKELY(HN_IS_NUMBER(", x, ") && HN_IS_NUMBER(", y, "))) ", t, " = hnToReal(", x, ") ", sign, " hnToReal(", y, "); else"));
    // The operands stay ours on the short way and go to the comparison on the long one.
    line(cat("{ JSValue p_[2]; p_[0] = hnDup(", x, "); p_[1] = hnDup(", y, "); ", at_(i.next), t, " = U->api->compare(ctx, p_, ", same ? 6 : id, "); }"));
    if (id == 7) line(cat("if (", t, " >= 0) ", t, " = !", t, ";"));
    release(a), release(b);
    line(cat("if (HN_UNLIKELY(", t, " < 0)) goto ", rest(i.next, 1), ";"));
    Value v;
    v.rep = Rep::Bool, v.c = t;
    push(std::move(v));
    effect();
}

void Writer::unary(const Instruction& i) {
    if (stack_.back().known == Value::Big) return step(i, 1);
    const auto otherwise = stack_.back().rep == Rep::Any ? rest(i.pc, 0) : std::string();
    if (i.op == Op::not_) {
        const auto a = wrap(stack_.back(), otherwise);
        pop();
        push(Rep::Int, cat("~", a));
        return;
    }
    const auto a = real(stack_.back(), otherwise);
    pop();
    push(Rep::Real, i.op == Op::neg ? cat("-", a) : a);
}

void Writer::increment(const Instruction& i, bool keep) {
    const bool up = i.op == Op::inc || i.op == Op::post_inc || i.op == Op::inc_loc;
    const Value v = stack_.back();
    if (v.known == Value::Big) return step(i, 1);
    if (v.rep == Rep::Int) {
        line(cat("if (HN_UNLIKELY(", v.c, " == ", up ? "INT32_MAX" : "INT32_MIN", ")) goto ", rest(i.pc, 2), ";"));
        if (!keep) pop();
        push(Rep::Int, cat(v.c, up ? " + 1" : " - 1"));
        return;
    }
    const auto a = real(v, v.rep == Rep::Any ? rest(i.pc, 0) : std::string());
    pop();
    if (keep) push(Rep::Real, a);
    push(Rep::Real, cat(a, up ? " + 1.0" : " - 1.0"));
}

// Questions about one value: !a, a == null, typeof a == "function"...
void Writer::test(const Instruction& i) {
    const Value v = pop();
    std::string e;
    const auto tag = [&](const char* name) { return numeric(v.rep) || v.pseudo() ? std::string("0") : cat("HN_TAG(", v.c, ") == JS_TAG_", name); };
    switch (i.op) {
    case Op::lnot: e = cat("!", truth(v)); break;
    case Op::is_undefined: e = tag("UNDEFINED"); break;
    case Op::is_null: e = tag("NULL"); break;
    case Op::is_undefined_or_null: e = cat(tag("UNDEFINED"), " || ", tag("NULL")); break;
    default: e = numeric(v.rep) ? "0" : cat("U->api->typeOf(ctx, ", borrow(v), ") == ", i.op == Op::typeof_is_function ? 1 : 0); break;
    }
    push(Rep::Bool, e);
    release(v);
}

void Writer::one(const Instruction& i) {
    if (shuffle(i)) return;
    const auto constant = [&](Rep rep, std::string c, Value::Known known = Value::Nothing) {
        Value v;
        v.rep = rep, v.c = std::move(c), v.known = known, v.own = Value::Held;
        push(std::move(v));
    };
    const auto jump = [&](int target, int from) {
        if (target <= from) {
            set(self_.frame), settle();
            line(cat("if (HN_UNLIKELY(--*U->polls <= 0) && (F.pc = F.code->bytes + ", i.next, ", U->api->poll(ctx))) goto ", rest(i.next, 1), ";"));
        }
        flow(target);
    };
    const auto end = [&](int thrown) {
        line(cat("goto ", rest(i.pc, thrown), ";"));
        ended_ = true;
    };
    switch (i.op) {
    case Op::push_i32: constant(Rep::Int, i.a == INT32_MIN ? "INT32_MIN" : cat("(", i.a, ")")); break;
    case Op::push_const: {
        const auto& c = f_.view.constants[i.a];
        if (c.kind == HN_NUMBER) constant(Rep::Real, literal(c.number));
        else constant(Rep::Any, cat("U->constants[", all_.constant(f_.id, i.a), "]"), c.kind == HN_STRING ? Value::Text : Value::Nothing);
        break;
    }
    case Op::push_true: constant(Rep::Bool, "1"); break;
    case Op::push_false: constant(Rep::Bool, "0"); break;
    case Op::undefined: constant(Rep::Any, "JS_UNDEFINED"); break;
    case Op::null: constant(Rep::Any, "JS_NULL"); break;
    case Op::push_this: constant(Rep::Any, "thisValue"); break;
    case Op::push_atom_value: case Op::push_empty_string: step(i, 0), stack_.back().known = Value::Text, own(stack_.back()); break;
    case Op::push_bigint_i32: step(i, 0), stack_.back().known = Value::Big; break;
    case Op::object: {
        const auto& v = push(Rep::Any, "U->api->object(ctx)");
        line(cat("if (HN_UNLIKELY(JS_IsException(", v.c, "))) goto ", rest(i.next, 1, 1), ";"));
        break;
    }
    case Op::array_from: {
        const auto first = stack_.size() - static_cast<std::size_t>(i.a);
        const auto name = cat("t", temps_++);
        line(cat("JSValue ", name, "[", i.a + 1, "];"));
        for (int n = 0; n < i.a; ++n) line(cat(name, "[", n, "] = ", box(stack_[first + static_cast<std::size_t>(n)]), ";"));
        stack_.resize(first);
        const auto& v = push(Rep::Any, cat("U->api->array(ctx, ", i.a, ", ", name, ")"));
        line(cat("if (HN_UNLIKELY(JS_IsException(", v.c, "))) goto ", rest(i.next, 1, 1), ";"));
        break;
    }
    case Op::fclosure: {
        set(self_.frame);
        settle();
        auto& v = push(Rep::Any, cat("U->api->closure(&F, U->constants[", all_.constant(f_.id, i.a), "])"));
        const auto c = v.c;
        line(cat("if (HN_UNLIKELY(JS_IsException(", c, "))) goto ", rest(i.next, 1, 1), ";"));
        stack_.back().known = Value::Closure, stack_.back().id = f_.view.constants[i.a].function;
        break;
    }
    case Op::set_name: {
        const Value v = stack_.back();
        step(i, 1);
        stack_.back().known = v.known, stack_.back().id = v.id;
        break;
    }
    case Op::get_loc: case Op::get_loc_check: read(i); break;
    case Op::put_loc: case Op::put_loc_check: case Op::put_loc_check_init: write(i, false); break;
    case Op::set_loc: write(i, true); break;
    case Op::inc_loc: case Op::dec_loc: inner_ = stack_.size(), read(i), increment(i, false), inner_ = NoValue, write(i, false); break;
    case Op::add_loc: {
        const Value v = pop();
        inner_ = stack_.size(), read(i);
        push(v);
        add(i), inner_ = NoValue, write(i, false);
        break;
    }
    case Op::set_loc_uninitialized: {
        const int m = f_.view.arguments + i.a;
        const bool captured = f_.view.locals[m].captured;
        assigned_[static_cast<std::size_t>(i.a)] = false;
        if (!captured && !self_.locals[static_cast<std::size_t>(i.a)].unset) break;
        settle();
        const auto place = captured ? cat("M[", m, "]") : cat("L", i.a);
        for (auto& s : stack_)
            if (s.own == Value::Held && s.local == i.a) own(s);
        line(cat("hnFree(U, ", place, "); ", place, " = JS_UNINITIALIZED;"));
        break;
    }
    case Op::close_loc: set(self_.frame), line(cat("U->api->closeVariable(&F, ", i.a, ");")); break;
    case Op::get_arg: readArgument(i); break;
    case Op::put_arg: writeArgument(i, false); break;
    case Op::set_arg: writeArgument(i, true); break;
    case Op::get_var_ref: case Op::get_var_ref_check: readOuter(i); break;
    case Op::put_var_ref: case Op::put_var_ref_check: case Op::put_var_ref_check_init: writeOuter(i, false); break;
    case Op::set_var_ref: writeOuter(i, true); break;
    case Op::get_var: global(i); break;
    case Op::get_field: load(i, false); break;
    case Op::get_field2: load(i, true); break;
    case Op::put_field: storeField(i); break;
    case Op::define_field: defineField(i); break;
    case Op::get_length: length(i); break;
    case Op::get_array_el: element(i, false); break;
    case Op::get_array_el2: element(i, true); break;
    case Op::put_array_el: setElement(i); break;
    case Op::call: case Op::tail_call: call(i, false); break;
    case Op::call_method: case Op::tail_call_method: call(i, true); break;
    case Op::call_constructor: construct(i); break;
    case Op::sub: case Op::mul: case Op::div: case Op::mod: case Op::pow: arithmetic(i); break;
    case Op::add: add(i); break;
    case Op::and_: case Op::or_: case Op::xor_: case Op::shl: case Op::sar: case Op::shr: bits(i); break;
    case Op::lt: case Op::lte: case Op::gt: case Op::gte: case Op::eq: case Op::neq: case Op::strict_eq: case Op::strict_neq: compare(i); break;
    case Op::neg: case Op::plus: case Op::not_: unary(i); break;
    case Op::inc: case Op::dec: increment(i, false); break;
    case Op::post_inc: case Op::post_dec: increment(i, true); break;
    case Op::lnot: case Op::is_undefined: case Op::is_null: case Op::is_undefined_or_null: case Op::typeof_is_undefined: case Op::typeof_is_function: test(i); break;
    case Op::return_: giveBack(pop()); break;
    case Op::return_undef: {
        Value v;
        v.c = "JS_UNDEFINED", v.own = Value::Held;
        giveBack(v);
        break;
    }
    case Op::throw_: case Op::throw_error: end(2); break;
    case Op::goto_: jump(i.a, i.pc), ended_ = true; break;
    case Op::if_true: case Op::if_false: {
        const Value v = pop();
        const auto t = temp(Rep::Bool, truth(v));
        release(v);
        if (i.a <= i.pc) settle();  // Not inside the braces: the ways out to the interpreter name what is owned there.
        const auto before = stack_;
        line(cat("if (", i.op == Op::if_true ? "" : "!", t, ") {"));
        jump(i.a, i.pc);
        line("}");
        stack_ = before;
        flow(i.next);
        ended_ = true;
        break;
    }
    case Op::catch_: {
        Value v;
        v.known = Value::Catch, v.id = i.a;
        push(std::move(v));
        break;
    }
    case Op::nip_catch: {
        const Value v = pop();
        while (stack_.back().known != Value::Catch) release(pop());
        pop();
        push(v);
        break;
    }
    case Op::gosub: {
        Value v;
        v.rep = Rep::Int, v.known = Value::Returns, v.c = std::to_string(i.next), v.returns = {i.next};
        push(std::move(v));
        flow(i.a);
        ended_ = true;
        break;
    }
    case Op::ret: {
        const Value v = pop();
        const auto before = stack_;
        for (const int pc : v.returns) {
            line(cat("if (", v.c, " == ", pc, ") {"));
            flow(pc);
            line("}");
            stack_ = before;
        }
        end(2);
        break;
    }
    case Op::for_of_start: iterate(i); break;
    case Op::for_of_next: following(i); break;
    case Op::iterator_close: closeIterator(i); break;
    case Op::copy_data_properties: step(i, 1 + std::max({i.a & 3, i.a >> 2 & 7, i.a >> 5 & 7})); break;
    case Op::apply: step(i, 3); break;
    case Op::nop: break;
    default: step(i, i.pops); break;
    }
}
}  // namespace haniya::script::native
