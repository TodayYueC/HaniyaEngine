// Variables, properties and elements.
#include "Writer.hpp"

namespace haniya::script::native {
void Writer::read(const Instruction& i) {
    const bool checked = i.op == Op::get_loc_check;
    const auto k = static_cast<std::size_t>(i.a);
    if (f_.view.locals[f_.view.arguments + i.a].captured) {
        const auto place = cat("M[", f_.view.arguments + i.a, "]");
        if (checked && !assigned_[k]) line(cat("if (HN_UNLIKELY(HN_TAG(", place, ") == JS_TAG_UNINITIALIZED)) goto ", rest(i.pc, 2), ";"));
        auto& v = push(Rep::Any, place);
        v.own = Value::Loose;
        if (const int known = all_.program.known({f_.id, i.a, Variable::Local}); known >= 0) v.known = Value::Closure, v.id = known;
        return;
    }
    auto& l = self_.locals[k];
    if (!assigned_[k]) {
        set(l.unset);
        raise(l.rep, Rep::Any);
        if (checked) line(cat("if (HN_UNLIKELY(HN_TAG(L", i.a, ") == JS_TAG_UNINITIALIZED)) goto ", rest(i.pc, 2), ";"));
    }
    Value v;
    v.rep = l.rep == Rep::None ? Rep::Int : l.rep;
    v.c = temp(v.rep, cat("L", i.a));
    v.own = Value::Held, v.local = i.a;
    if (l.known >= 0) v.known = Value::Closure, v.id = l.known;
    push(std::move(v));
}

void Writer::write(const Instruction& i, bool keep) {
    const auto k = static_cast<std::size_t>(i.a);
    const bool captured = f_.view.locals[f_.view.arguments + i.a].captured;
    const auto place = captured ? cat("M[", f_.view.arguments + i.a, "]") : cat("L", i.a);
    auto& l = self_.locals[k];
    if ((i.op == Op::put_loc_check && !assigned_[k]) || i.op == Op::put_loc_check_init) {
        if (!captured) set(l.unset), raise(l.rep, Rep::Any);
        const bool first = i.op == Op::put_loc_check_init;
        line(cat("if (HN_UNLIKELY(HN_TAG(", place, first ? ") != " : ") == ", "JS_TAG_UNINITIALIZED)) goto ", rest(i.pc, 2), ";"));
    }
    if (keep) own(stack_.back());
    Value v = keep ? stack_.back() : pop();
    if (keep) v.own = Value::Held;
    if (!captured) {
        const int known = v.known == Value::Closure ? v.id : -1;
        if (l.known == -2) l.known = known, all_.changed();
        else if (l.known != known && l.known != -1) l.known = -1, all_.changed();
        raise(l.rep, v.rep);
    }
    assigned_[k] = true;
    if (!captured && l.rep != Rep::Any) return line(cat(place, " = ", l.rep == Rep::Real ? number(v) : v.c, ";"));
    settle();
    for (auto& s : stack_)
        if (s.own == Value::Held && s.local == i.a) own(s);
    const auto value = box(v);
    line(cat("{ JSValue o_ = ", place, "; ", place, " = ", value, "; hnFree(U, o_); }"));
}

void Writer::readArgument(const Instruction& i) {
    auto& a = self_.arguments[static_cast<std::size_t>(i.a)];
    if (f_.view.locals[i.a].captured) {
        push(Rep::Any, cat("M[", i.a, "]")).own = Value::Loose;
        return;
    }
    Value v;
    v.rep = a.rep;
    v.c = a.known == -1 ? temp(a.rep, cat("A", i.a)) : cat("A", i.a);
    v.own = Value::Held, v.local = -2 - i.a;
    push(std::move(v));
}
void Writer::writeArgument(const Instruction& i, bool keep) {
    auto& a = self_.arguments[static_cast<std::size_t>(i.a)];
    const bool captured = f_.view.locals[i.a].captured;
    if (keep) own(stack_.back());
    Value v = keep ? stack_.back() : pop();
    if (keep) v.own = Value::Held;
    if (a.known != -1) a.known = -1, all_.changed();
    raise(a.rep, v.rep);
    const auto place = cat(captured ? "M[" : "A", i.a, captured ? "]" : "");
    if (!captured && a.rep != Rep::Any) return line(cat(place, " = ", a.rep == Rep::Real ? number(v) : v.c, ";"));
    settle();
    for (auto& s : stack_)
        if (s.own == Value::Held && s.local == -2 - i.a) own(s);
    line(cat("{ JSValue o_ = ", place, "; ", place, " = ", box(v), "; hnFree(U, o_); }"));
}

void Writer::readOuter(const Instruction& i) {
    auto& v = push(Rep::Any, cat("*V[", i.a, "]->pvalue"));
    v.own = Value::Loose;
    if (const int known = all_.program.known(f_.outer[i.a]); known >= 0) v.known = Value::Closure, v.id = known;
    if (i.op != Op::get_var_ref_check) return;
    const auto name = v.c;
    line(cat("if (HN_UNLIKELY(HN_TAG(", name, ") == JS_TAG_UNINITIALIZED)) goto ", rest(i.pc, 2, 1), ";"));
}
void Writer::writeOuter(const Instruction& i, bool keep) {
    const auto place = cat("*V[", i.a, "]->pvalue");
    if (i.op != Op::put_var_ref && i.op != Op::set_var_ref)
        line(cat("if (HN_UNLIKELY(HN_TAG(", place, i.op == Op::put_var_ref_check_init ? ") != " : ") == ", "JS_TAG_UNINITIALIZED)) goto ", rest(i.pc, 2), ";"));
    if (keep) own(stack_.back());
    Value v = keep ? stack_.back() : pop();
    if (keep) v.own = Value::Held;
    settle();
    set(self_.effects);
    line(cat("{ JSValue o_ = ", place, "; ", place, " = ", box(v), "; hnFree(U, o_); }"));
}

std::string Writer::cache(int pc) {
    const auto [it, fresh] = self_.caches.try_emplace(pc, all_.caches);
    if (fresh) ++all_.caches;
    return cat("&U->ics[", it->second, "]");
}

// Keeps what the rare way through an access returned until the function ends or comes by again.
void Writer::stash(const std::string& value) {
    const auto name = cat("h", stashes_++);
    line(cat("    hnFree(U, ", name, "); ", name, " = ", value, ";"));
}

// a.b, and a.b(...) which keeps a.
void Writer::load(const Instruction& i, bool keep) {
    const auto& name = f_.atoms[static_cast<std::size_t>(&i - f_.code.data())];
    if (stack_.back().known == Value::Math) {
        double constant{};
        if (const int function = mathFunction(name); function || mathConstant(name, constant)) {
            intactNow(i.pc);
            if (!keep) pop();
            Value v;
            if (function) v.known = Value::MathFunction, v.id = function;
            else v.rep = Rep::Real, v.c = literal(constant);
            push(std::move(v));
            return;
        }
        auto& math = stack_.back();
        math.known = Value::Nothing, math.c = temp(Rep::Any, "U->maths[0]"), math.own = Value::Held;
    }
    realise(stack_.size() - 1);
    const auto object = borrow(stack_.back());
    const auto cache = this->cache(i.pc);
    const auto t = temp(Rep::Any, "");
    line(cat("if (HN_UNLIKELY(!hnPeek(", cache, ", ", object, ", &", t, "))) {"));
    const auto atom = cat("U->atoms[", all_.atom(f_.id, i.pc), "]");
    if (const auto held = loose(1); !held.empty())
        line(cat("    if (", held, ") { if (!U->api->find(ctx, ", cache, ", ", object, ", ", atom, ", &", t, ")) goto ", rest(i.pc, 0), "; } else"));
    line(cat("    { ", at_(i.next), t, " = U->api->load(ctx, ", cache, ", ", object, ", ", atom, "); }"));
    line(cat("    if (HN_UNLIKELY(JS_IsException(", t, "))) goto ", rest(i.next, 1), ";"));
    stash(t);
    line("}");
    effect();
    Value v;
    v.c = t, v.own = Value::Loose, v.method = name;
    if (keep) {
        push(std::move(v));
        return;
    }
    const Value from = pop();
    push(std::move(v));
    if (from.own == Value::Owned) own(stack_.back()), release(from);
}

void Writer::storeField(const Instruction& i) {
    const Value value = pop();
    settle();
    const auto v = temp(Rep::Any, box(value));
    const auto object = borrow(stack_.back());
    const auto cache = this->cache(i.pc);
    const Value target = stack_.back();
    line(cat("{ JSValue o_; if (HN_LIKELY(hnPoke(", cache, ", ", object, ", ", v, ", &o_))) hnFree(U, o_);"));
    line(cat("else if (!hnGrow(U, ", cache, ", ", object, ", ", v, ")) { ", at_(i.next)));
    line(cat("    if (U->api->store(ctx, ", cache, ", ", object, ", U->atoms[", all_.atom(f_.id, i.pc), "], ", v, ")) goto ", rest(i.next, 1), "; } }"));
    pop();
    release(target);
    effect();
}

void Writer::defineField(const Instruction& i) {
    const Value value = pop();
    settle();
    const auto v = temp(Rep::Any, box(value));
    const auto object = borrow(stack_.back());
    const auto cache = this->cache(i.pc);
    line(cat("if (!hnGrow(U, ", cache, ", ", object, ", ", v, ")) { ", at_(i.next)));
    line(cat("    if (U->api->define(ctx, ", cache, ", ", object, ", U->atoms[", all_.atom(f_.id, i.pc), "], ", v, ")) goto ", rest(i.next, 1), "; }"));
    set(self_.effects);
}

void Writer::length(const Instruction& i) {
    realise(stack_.size() - 1);
    const auto object = borrow(stack_.back());
    const auto n = temp(Rep::Int, "");
    line(cat("if (HN_UNLIKELY(!hnLength(U, ", object, ", &", n, "))) {"));
    line("    JSValue v_;");
    if (const auto held = loose(1); !held.empty())
        line(cat("    if (", held, ") { if (!U->api->findLength(ctx, ", object, ", &v_)) goto ", rest(i.pc, 0), "; } else"));
    line(cat("    { ", at_(i.next), "v_ = U->api->lengthOf(ctx, ", object, "); }"));
    line(cat("    if (HN_UNLIKELY(JS_IsException(v_))) goto ", rest(i.next, 1), ";"));
    stash("v_");
    const auto kept = cat("h", stashes_ - 1);
    line(cat("    if (HN_UNLIKELY(HN_TAG(v_) != JS_TAG_INT)) {"));
    release(stack_.back());
    line(cat("    goto ", rest(i.next, 0, 1, cat("hnDup(", kept, ")")), "; }"));
    line(cat("    ", n, " = JS_VALUE_GET_INT(v_);\n    }"));
    effect();
    const Value from = pop();
    release(from);
    Value v;
    v.rep = Rep::Int, v.c = n;
    push(std::move(v));
}

// An expression that says whether v is an index, and writes it to `out`.
std::string Writer::index(const Value& v, const std::string& out) {
    if (v.rep == Rep::Int) return cat("(", out, " = (uint32_t)", v.c, ", ", v.c, " >= 0)");
    if (v.rep == Rep::Uint) return cat("(", out, " = ", v.c, ", 1)");
    if (v.rep == Rep::Real) return cat("hnIndexOfReal(", v.c, ", &", out, ")");
    if (v.rep == Rep::Bool || v.pseudo()) return "0";
    return cat("hnIndexOf(", v.c, ", &", out, ")");
}

void Writer::element(const Instruction& i, bool keep) {
    const Value key = stack_.back();
    const auto object = borrow(stack_[stack_.size() - 2]);
    const auto t = temp(Rep::Any, "");
    const auto k = temp(Rep::Uint, "");
    line(cat("if (HN_UNLIKELY(!(", index(key, k), " && hnElement(", object, ", ", k, ", &", t, ")))) {"));
    if (const auto held = loose(2); !held.empty()) {
        line(cat("    if (", held, ") {\n    JSValueConst k_ = ", borrow(key), ";"));
        line(cat("    if (!U->api->findElement(ctx, ", object, ", k_, &", t, ")) goto ", rest(i.pc, 0), ";"));
        release(key);
        line("    } else");
    }
    pop();  // The key belongs to the call from here on.
    line(cat("    { ", at_(i.next), t, " = U->api->element(ctx, ", object, ", ", box(key), "); }"));
    line(cat("    if (HN_UNLIKELY(JS_IsException(", t, "))) goto ", rest(i.next, 1), ";"));
    stash(t);
    line("}");  // On the usual way the key is a number, which nobody has to free.
    effect();
    Value v;
    v.c = t, v.own = Value::Loose;
    if (keep) {
        push(std::move(v));
        return;
    }
    const Value from = pop();
    push(std::move(v));
    if (from.own == Value::Owned) own(stack_.back()), release(from);
}

void Writer::setElement(const Instruction& i) {
    const Value value = pop(), key = pop(), target = pop();
    settle();
    const auto object = borrow(target);
    const auto v = temp(Rep::Any, box(value)), k = temp(Rep::Uint, "");
    const auto direct = numeric(value.rep) ? cat("hnSetReal(", object, ", ", k, ", ", number(value), ")")
                                           : cat("(HN_IS_NUMBER(", v, ") && hnSetReal(", object, ", ", k, ", hnToReal(", v, ")))");
    line(cat("if (", index(key, k), " && ", direct, ") { }"));
    line(cat("else { JSValue o_; if (", index(key, k), " && hnSwap(", object, ", ", k, ", ", v, ", &o_)) hnFree(U, o_);"));
    line(cat("    else { int bad_; ", at_(i.next), "bad_ = U->api->setElement(ctx, ", object, ", ", box(key), ", ", v, "); "));
    const bool owned = target.rep == Rep::Any && target.own == Value::Owned && !target.pseudo();
    line(cat("    if (HN_UNLIKELY(bad_)) { ", owned ? cat("hnFree(U, ", target.c, "); ") : "", "goto ", rest(i.next, 1), "; } } }"));
    release(target);
    effect();
}
}  // namespace haniya::script::native
