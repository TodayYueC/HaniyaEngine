#include "Program.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <set>

namespace haniya::script::native {
namespace {
enum class Format {
#define FMT(f) f,
#define DEF(id, size, n_pop, n_push, f)
#define def(id, size, n_pop, n_push, f)
#include "Opcodes.inc"
#undef FMT
};
struct Info {
    int size, pops, pushes;
    Format format;
};
constexpr Info infos[] = {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) {size, n_pop, n_push, Format::f},
#define def(id, size, n_pop, n_push, f)
#include "Opcodes.inc"
#undef FMT
};

template <class T>
T read(const std::uint8_t* p) {
    T value;
    std::memcpy(&value, p, sizeof value);
    return value;
}

bool jumps(Op op) {
    return op == Op::if_false || op == Op::if_true || op == Op::goto_ || op == Op::gosub;
}

// Short forms become the long ones, so that the rest of the compiler knows each operation once.
void widen(Instruction& i, std::vector<Instruction>& out) {
    const auto family = [&](Op first, Op last, Op wide, int offset = 0) {
        if (i.op < first || i.op > last) return false;
        i.a = static_cast<int>(i.op) - static_cast<int>(first) + offset;
        i.op = wide;
        return true;
    };
    if (i.op == Op::get_loc0_loc1) {
        Instruction one = i;
        one.op = Op::get_loc, one.a = 0, one.pushes = 1, one.next = i.pc;
        out.push_back(one);
        i.op = Op::get_loc, i.a = 1, i.pushes = 1;
        return;
    }
    family(Op::push_minus1, Op::push_7, Op::push_i32, -1) || family(Op::get_loc0, Op::get_loc3, Op::get_loc) ||
        family(Op::put_loc0, Op::put_loc3, Op::put_loc) || family(Op::set_loc0, Op::set_loc3, Op::set_loc) ||
        family(Op::get_arg0, Op::get_arg3, Op::get_arg) || family(Op::put_arg0, Op::put_arg3, Op::put_arg) ||
        family(Op::set_arg0, Op::set_arg3, Op::set_arg) || family(Op::get_var_ref0, Op::get_var_ref3, Op::get_var_ref) ||
        family(Op::put_var_ref0, Op::put_var_ref3, Op::put_var_ref) || family(Op::set_var_ref0, Op::set_var_ref3, Op::set_var_ref) ||
        family(Op::call0, Op::call3, Op::call);
    switch (i.op) {
    case Op::push_i8: case Op::push_i16: i.op = Op::push_i32; break;
    case Op::push_const8: i.op = Op::push_const; break;
    case Op::fclosure8: i.op = Op::fclosure; break;
    case Op::get_loc8: i.op = Op::get_loc; break;
    case Op::put_loc8: i.op = Op::put_loc; break;
    case Op::set_loc8: i.op = Op::set_loc; break;
    case Op::if_false8: i.op = Op::if_false; break;
    case Op::if_true8: i.op = Op::if_true; break;
    case Op::goto8: case Op::goto16: i.op = Op::goto_; break;
    default: break;
    }
}

const char* refusal(Op op) {
    switch (op) {
    case Op::eval: case Op::apply_eval: return "eval";
    case Op::with_get_var: case Op::with_put_var: case Op::with_delete_var: case Op::with_make_ref: case Op::with_get_ref:
    case Op::with_get_ref_undef: return "with";
    case Op::make_loc_ref: case Op::make_arg_ref: case Op::make_var_ref_ref: case Op::make_var_ref: return "a reference to a variable";
    case Op::using_dispose_init: case Op::using_dispose: case Op::using_dispose_async: case Op::using_dispose_merge:
    case Op::using_dispose_end: case Op::using_check: return "using";
    case Op::for_await_of_start: case Op::iterator_next: case Op::iterator_call: case Op::iterator_get_value_done:
    case Op::initial_yield: case Op::yield: case Op::yield_star: case Op::async_yield_star: case Op::await: case Op::return_async:
        return "a generator or asynchronous function";
    default: return nullptr;
    }
}

void decode(JSContext* ctx, Function& f) {
    const auto* const code = f.view.code;
    const auto name = [&](std::uint32_t atom) {
        const char* text = hnAtomText(ctx, atom);
        std::string out = text ? text : "";
        if (text) JS_FreeCString(ctx, text);
        return out;
    };
    f.name = name(f.view.name);
    std::set<int> blocks{0};
    for (int pc = 0; pc < f.view.size;) {
        Instruction i;
        i.op = static_cast<Op>(code[pc]);
        i.pc = pc;
        const auto& info = infos[code[pc]];
        i.next = pc + info.size;
        i.pops = info.pops, i.pushes = info.pushes;
        const auto* const p = code + pc + 1;
        switch (info.format) {
        case Format::u8: case Format::loc8: case Format::const8: i.a = p[0]; break;
        case Format::i8: i.a = static_cast<std::int8_t>(p[0]); break;
        case Format::i16: i.a = read<std::int16_t>(p); break;
        case Format::u16: case Format::npop: case Format::loc: case Format::arg: case Format::var_ref: i.a = read<std::uint16_t>(p); break;
        case Format::i32: case Format::u32: case Format::const_: case Format::atom: i.a = read<std::int32_t>(p); break;
        case Format::atom_u8: i.a = read<std::int32_t>(p), i.b = p[4]; break;
        case Format::atom_u16: i.a = read<std::int32_t>(p), i.b = read<std::uint16_t>(p + 4); break;
        case Format::label8: i.a = pc + 1 + static_cast<std::int8_t>(p[0]); break;
        case Format::label16: i.a = pc + 1 + read<std::int16_t>(p); break;
        case Format::label: i.a = pc + 1 + read<std::int32_t>(p); break;
        default: break;
        }
        const bool named = info.format == Format::atom || info.format == Format::atom_u8;
        widen(i, f.code);
        if (const char* why = refusal(i.op); why && f.refused.empty()) f.refused = why;
        if (i.op == Op::special_object || i.op == Op::rest) f.special = true;
        if (jumps(i.op)) blocks.insert({i.a, i.next});
        if (i.op == Op::return_ || i.op == Op::return_undef || i.op == Op::throw_ || i.op == Op::throw_error || i.op == Op::ret ||
            i.op == Op::tail_call || i.op == Op::tail_call_method)
            blocks.insert(i.next);
        f.code.push_back(i);
        f.atoms.resize(f.code.size());
        if (named) f.atoms.back() = name(static_cast<std::uint32_t>(i.a));
        pc = i.next;
    }
    for (std::size_t i = 0; i < f.code.size(); ++i) f.at.try_emplace(f.code[i].pc, static_cast<int>(i));
    blocks.erase(f.view.size);
    f.blocks.assign(blocks.begin(), blocks.end());
    if (!f.view.plain) f.refused = "a generator or asynchronous function";
    else if (!f.view.strict) f.refused = "not in strict mode";
    // The view's lists are read below and in the translation, which happens before the runtime goes away.
}
}  // namespace

void Program::add(JSContext* ctx, std::string name, JSValueConst compiled) {
    int count{};
    auto* const views = hnDescribe(ctx, compiled, &count);
    const int first = static_cast<int>(functions.size());
    modules.push_back({std::move(name), first, count});
    for (int n = 0; n < count; ++n) {
        Function f;
        f.view = views[n];
        f.module = static_cast<int>(modules.size()) - 1;
        f.id = first + n;
        if (f.view.parent >= 0) f.view.parent += first;
        for (int c = 0; c < f.view.constantCount; ++c)
            if (f.view.constants[c].kind == HN_CODE) f.view.constants[c].function += first;
        decode(ctx, f);
        functions.push_back(std::move(f));
    }
    js_free(ctx, views);  // The lists inside stay with the functions.
}

void Program::link() {
    // Outer functions come first, so that what a variable of theirs is has already been found.
    for (auto& f : functions) {
        for (int n = 0; n < f.view.outerCount; ++n) {
            const auto& from = f.view.outer[n];
            Variable v{f.id, n, Variable::Module};
            if (from.from == HN_FROM_LOCAL) v = {f.view.parent, from.index, Variable::Local};
            else if (from.from == HN_FROM_ARGUMENT) v = {f.view.parent, from.index, Variable::Argument};
            else if (from.from == HN_FROM_OUTER) v = functions[f.view.parent].outer[from.index];
            else if (from.from != HN_FROM_MODULE) v = {};
            f.outer.push_back(v);
        }
    }
    const auto holds = [&](const Variable& v, int function) {
        if (v.kind == Variable::Unknown) return;
        if (const auto [it, fresh] = constant.try_emplace(v, function); !fresh && it->second != function) it->second = -1;
    };
    for (const auto& f : functions) {
        for (std::size_t i = 0; i < f.code.size(); ++i) {
            // The function just made, perhaps after getting its name.
            const auto made = [&] {
                std::size_t k = i;
                if (k && f.code[k - 1].op == Op::set_name) --k;
                if (!k || f.code[k - 1].op != Op::fclosure) return -1;
                return f.view.constants[f.code[k - 1].a].function;
            };
            switch (const auto& o = f.code[i]; o.op) {
            case Op::put_loc: case Op::put_loc_check: case Op::put_loc_check_init: case Op::set_loc:
                holds({f.id, o.a, Variable::Local}, made());
                break;
            case Op::inc_loc: case Op::dec_loc: case Op::add_loc: holds({f.id, o.a, Variable::Local}, -1); break;
            case Op::put_arg: case Op::set_arg: holds({f.id, o.a, Variable::Argument}, -1); break;
            case Op::put_var_ref: case Op::put_var_ref_check: case Op::put_var_ref_check_init: case Op::set_var_ref:
                holds(f.outer[o.a], made());
                break;
            default: break;
            }
        }
        for (int n = 0; n < f.view.arguments; ++n) holds({f.id, n, Variable::Argument}, -1);
    }
}
}  // namespace haniya::script::native
