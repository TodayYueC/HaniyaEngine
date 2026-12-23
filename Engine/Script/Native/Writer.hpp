#pragma once
// Writes the C code of one function. It runs the instructions of every block with descriptions of values in place
// of the values. That says which variables always hold numbers; once nothing new turns up, the text of the last
// run is the code.
#include "Program.hpp"
#include <memory>
#include <set>

namespace haniya::script::native {
enum class Rep : std::uint8_t { None, Int, Uint, Bool, Real, Any };  // Any: a JSValue.
Rep join(Rep, Rep);
const char* cType(Rep);
inline bool numeric(Rep r) { return r == Rep::Int || r == Rep::Uint || r == Rep::Bool || r == Rep::Real; }

template <class... T>
std::string cat(const T&... parts) {
    std::string out;
    const auto one = [&](const auto& p) {
        if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(p)>>) out += std::to_string(p);
        else out += p;
    };
    (one(parts), ...);
    return out;
}
std::string literal(double);

struct Value {
    enum Own : std::uint8_t {
        Owned,  // Counted: whoever takes it from the stack frees it.
        Held,   // Belongs to a variable or a constant; good until `local` is written.
        Loose,  // Belongs to an object; good until anything else runs.
    };
    enum Known : std::uint8_t { Nothing, Math, MathFunction, Closure, Catch, Returns, Iterator, Next, Text, Big };
    Rep rep{Rep::Any};
    std::string c;
    Own own{Owned};
    int local{-1};  // Of a held value: variable n, or -2 - n for an argument.
    Known known{};
    int id{};       // Function, entry of the table of Math, target of a catch, depth of an iterator.
    std::set<int> returns;
    std::string method;
    bool pseudo() const { return known == Math || known == MathFunction || known == Catch || known == Returns; }
};

struct Slot {
    Rep rep{};
    Value::Known known{};
    int id{};
    std::set<int> returns;
    bool operator==(const Slot&) const = default;
};
struct Entry {
    std::vector<Slot> stack;
    std::vector<bool> assigned;  // Variables that certainly have a value.
};
struct Local {
    Rep rep{};
    bool unset{};  // May be read before it has a value.
    int known{-2}; // The function it always holds, -1 for something else, -2 not yet written.
};

// One C function: a script function for arguments of certain types, or for any call.
struct Variant {
    int function{}, number{};
    bool any{};  // The entry for calls that know nothing.
    std::vector<Rep> parameters;
    Rep returns{};
    std::vector<Local> locals, arguments;
    std::vector<int> numbers;  // How often an argument was needed as a number.
    std::map<int, Entry> entries;
    std::map<int, int> caches;  // By instruction.
    bool effects{}, intact{}, frame{}, fails{};
    int stashes{};
    std::set<const Variant*> calls;  // Directly.
    std::string text;
    std::string name;  // Of the C function. Changes elsewhere in the program leave it alone as far as possible.
    bool reaches(const Variant& other) const;
};

class Compiler {
public:
    explicit Compiler(const Program& p) : program(p) {}
    const Program& program;
    Variant* variant(int function, const std::vector<Rep>& parameters);  // Null: only the general entry.
    void changed() { again = true; }
    Translation run(const std::string& runtimeVersion);
    int caches{};
    int atom(int function, int pc);
    int constant(int function, int index);

private:
    Variant& create(int function, bool any, std::vector<Rep> parameters);
    std::map<int, std::vector<std::unique_ptr<Variant>>> variants_;
    std::map<int, std::map<int, int>> atoms_, constants_;
    int atomCount_{}, constantCount_{};
    bool again{};
};

class Writer {
public:
    Writer(Compiler& all, Variant& self) : all_(all), self_(self), f_(all.program.functions[self.function]) {}
    void run();

private:
    // Writer.cpp
    void block(int start, int end);
    void body(std::string blocks);
    void enter(int pc);
    void flow(int pc);  // Ends the block by going to pc.
    void raise(Rep& at, Rep with);
    void set(bool& fact);
    std::string rest(int pc, int thrown, std::size_t drop = 0, const std::string& push = {}, bool stepped = false);
    std::string store(std::size_t count);
    // Values.cpp
    Value pop();
    Value& push(Value);
    Value& push(Rep, const std::string& expression);
    std::string temp(Rep, const std::string& expression);
    std::string box(const Value&), borrow(const Value&);
    std::string real(const Value&, const std::string& otherwise), wrap(const Value&, const std::string& otherwise);
    std::string number(const Value&);
    std::string truth(const Value&);
    void release(const Value&);
    void own(Value&);
    void settle();
    void realise(std::size_t depth);
    void needNumber(const Value&);
    void intactNow(int pc);
    void line(const std::string& text) { out_ += "    " + text + "\n"; }
    std::string at_(int next) { return cat("F.pc = F.code->bytes + ", next, "; "); }
    void ran() { settle(), effect(); }
    void effect();
    std::string loose(std::size_t operands);
    // Variables.cpp
    void read(const Instruction&), write(const Instruction&, bool keep);
    void readOuter(const Instruction&), writeOuter(const Instruction&, bool keep);
    void readArgument(const Instruction&), writeArgument(const Instruction&, bool keep);
    void load(const Instruction&, bool keep), storeField(const Instruction&), defineField(const Instruction&), length(const Instruction&);
    void element(const Instruction&, bool keep), setElement(const Instruction&);
    std::string index(const Value&, const std::string& out);
    void stash(const std::string& value);
    std::string cache(int pc);
    // Calls.cpp
    void call(const Instruction&, bool method), construct(const Instruction&);
    bool mathCall(const Instruction&, int count);
    bool directCall(const Instruction&, std::size_t callee, int count, bool last);
    void global(const Instruction&);
    void iterate(const Instruction&), following(const Instruction&), closeIterator(const Instruction&);
    void step(const Instruction&, int reads);
    void giveBack(const Value&);
    std::string list(std::size_t first, int count);
    // Operators.cpp
    bool shuffle(const Instruction&);
    void one(const Instruction&);
    void arithmetic(const Instruction&), add(const Instruction&), bits(const Instruction&), compare(const Instruction&), unary(const Instruction&);
    void increment(const Instruction&, bool keep);
    void test(const Instruction&);

    Compiler& all_;
    Variant& self_;
    const Function& f_;
    std::string out_, cold_;
    std::vector<Value> stack_;
    std::vector<bool> assigned_;
    int temps_{}, labels_{}, stashes_{};
    bool intact_{}, ended_{};
    std::vector<std::pair<int, int>> loops_;  // First and last instruction.
    std::size_t inner_{NoValue};  // A value the instruction itself fetched: the interpreter will do that again.
    static constexpr auto NoValue = static_cast<std::size_t>(-1);
    int base() const { return f_.view.arguments + f_.view.variables; }
    std::string memory(std::size_t depth) const { return cat("M[", base() + static_cast<int>(depth), "]"); }
};

// Math: the names in the order of hn_watch_all (Bind.h). 0 is Math itself.
int mathFunction(const std::string& name);
bool mathConstant(const std::string& name, double& value);
}  // namespace haniya::script::native
