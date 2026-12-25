#pragma once
// The functions of a game as the compiler sees them: instructions of the script runtime with their operands read,
// and which variables always hold the same function.
#include "Describe.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace haniya::script::native {
enum class Op : std::uint8_t {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) id,
#define def(id, size, n_pop, n_push, f)
#include "Opcodes.inc"
#undef FMT
    count
};

struct Instruction {
    Op op{};
    int pc{}, next{};
    int a{}, b{};  // Operands: index, number, target of a jump, atom; then flags.
    int pops{}, pushes{};
};

struct Variable {
    int owner{}, index{};
    enum Kind { Local, Argument, Module, Unknown } kind{Unknown};
    auto operator<=>(const Variable&) const = default;
};

struct Function {
    HnFunctionView view{};
    int module{}, id{};
    std::string name;
    std::vector<Instruction> code;
    std::map<int, int> at;           // pc -> index in code
    std::vector<int> blocks;         // Where they begin, sorted.
    std::vector<std::string> atoms;  // By instruction.
    std::vector<Variable> outer;     // What each variable from outside is.
    std::string refused;             // Why it stays with the interpreter.
    bool special{};                  // Reads arguments, rest, new.target or this function itself.
};

struct Program {
    struct Module {
        std::string name;
        int first{}, count{};
    };
    std::vector<Module> modules;
    std::vector<Function> functions;
    std::map<Variable, int> constant;  // Variables that only ever hold this function; -1: something else.

    void add(JSContext*, std::string name, JSValueConst compiled);
    void link();  // After the last add.
    // Where a function begins and its name, for people and comments in C.
    std::string place(const Function& f) const {
        return modules[static_cast<std::size_t>(f.module)].name + ":" + std::to_string(f.view.line) + " " + (f.name.find("*/") == std::string::npos ? f.name : "");
    }
    // The function a variable always holds, or -1.
    int known(const Variable& v) const {
        const auto it = constant.find(v);
        return it == constant.end() ? -1 : it->second;
    }
};

// The C code of a program, and what had to stay with the interpreter.
struct Translation {
    std::vector<std::string> files;  // Compiled separately and linked into one library.
    int compiled{}, interpreted{};
    std::vector<std::string> refused;  // "module:line name: reason"
};
Translation translate(const Program&, const std::string& runtimeVersion);
}  // namespace haniya::script::native
