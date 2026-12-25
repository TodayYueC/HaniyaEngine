// Scripts as machine code: releases do exactly what the project does, and say so when they run interpreted.
#include <haniya/cook/Project.hpp>
#include <haniya/runtime/Session.hpp>
#include <Compile.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace haniya;
using namespace haniya::cook;
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {
void need(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
template<class T> T take(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
bool has(const std::string& text, const std::string& what) { return text.find(what) != text.npos; }
std::string readFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void writeFile(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}
void setCompiler(const char* command) {
#ifdef _WIN32
    _putenv_s("HANIYA_CC", command);
#else
    if (*command) setenv("HANIYA_CC", command, 1); else unsetenv("HANIYA_CC");
#endif
}

// Numbers that depend on rounding, a class, closures, exceptions with their places, a generator and a Map.
constexpr const char* game = R"(import { defineSystem } from "@haniya/engine";
import { mix } from "./mix.js";
import { reads, second, walk } from "./pairs.js";
class Walker {
  constructor(x) { this.x = x; this.seen = new Map(); }
  move(t) { this.x += Math.sin(t * 0.1) / 3; this.seen.set(t % 7, (this.seen.get(t % 7) ?? 0) + this.x); return this; }
}
function* odd(n) { for (let i = 1; i < n; i += 2) yield i; }
const walkers = Array.from({ length: 20 }, (_, i) => new Walker(i / 7));
let tick = 0;
defineSystem({ name: "walk", run() {
  ++tick;
  let sum = 0;
  for (const w of walkers) sum += w.move(tick).x * mix(tick, w.x);
  for (const i of odd(9)) sum += i;
  try { if (tick % 3 === 0) null.x; } catch (e) { console.log(e.message, e.stack); }
  const o = { a: [1, tick], b: { at: [1, 2, 3], x: null }, c: { at: "word" } };
  console.log(second(o, "a"), second(o, "none"), walk(o, ["b", "c", "none"]));
  console.log(reads(o, ["a", "b", "missing", 1, -1, "length"]));
  console.log(tick, sum, [...walkers[3].seen].join(";"));
} });
)";
// Loops that end in a condition, with a value on the way that is a new object or belongs to another one.
constexpr const char* pairs = R"(export function second(o, k) { const [a, b] = o[k] ?? [1, 0]; return b; }
export function walk(o, keys) { let n = 0; for (const k of keys) { const { at, x } = o[k] ?? { at: [k], x: { y: 1 } }; n += at.length + (x?.y ?? 2); } return n; }
// Reads that no kept place answers, while the names before them belong to other objects.
const many = Array.from({ length: 12 }, (_, i) => ({ name: "n" + i, ["k" + i]: i, x: { v: [i, "t" + i] } }));
class Base { get late() { return "got " + this.name; } } many.push(Object.assign(new Base(), { name: "last" }));
export function reads(o, keys) {
  let s = "";
  for (const m of many) s = [m.name, m.x?.v, m.nothing, m.k3, m.name.length, m.late, m.toString.name].join() + s.slice(0, 200);
  for (const k of keys) s = [o.a, o[k], many[k]?.name, o.a[k], o.c.at[k]].join() + s;
  return s;
}
)";
constexpr const char* mix = "export function mix(a, b) {\n  let h = a | 0;\n  for (let i = 0; i < 8; ++i) h = Math.imul(h ^ (h >>> 13), 1274126177) + (b * 1000 | 0);\n  return (h >>> 0) / 4294967296;\n}\n";

struct Heard { std::string log, warnings; script::Host::Compiled compiled; };
Heard play(const fs::path& folder) {
    Heard out;
    runtime::HostCallbacks callbacks;
    callbacks.warn = [&](const std::string& text) { out.warnings += text + "\n"; };
    auto session = take(runtime::Session::open(folder, 7, callbacks));
    for (int i = 0; i < 40; ++i) (void)take(session->step());
    out.log = session->host().log();
    out.compiled = session->host().compiled();
    return out;
}

void run(const fs::path& at) {
    const auto project = at / "项目", out = at / "游戏 out";
    writeFile(project / "project.haniya", R"({"format":2,"id":"0123456789abcdef0123456789abcdef","name":"Compiled","entry":"dist/main.js"})");
    writeFile(project / "dist/main.js", game);
    writeFile(project / "dist/mix.js", mix);
    writeFile(project / "dist/pairs.js", pairs);
    const auto build = [&](BuildOptions::Scripts scripts) {
        BuildOptions options;
        options.cache = at / "cache", options.out = out, options.scripts = scripts;
        return take(cook::build(project, {}, options));
    };
    const auto made = [&](BuildOptions::Scripts scripts) {
        auto report = build(scripts);
        if (report.error) throw std::runtime_error(report.error->path + ": " + report.error->message);
        return report;
    };
    const auto compiled = [](const Report& r) {
        std::size_t count = 0;
        for (const auto& n : r.nodes) count += n.id.starts_with("scripts/") && n.outcome.state != State::Reused;
        return count;
    };
    const auto expected = play(project);
    need(has(expected.log, "40 "), "the game logs nothing: " + expected.log);

    const auto first = made(BuildOptions::Scripts::Compiled);
    need(!first.released->compiler.empty() && first.released->compiledFunctions > 100 && first.released->scriptBytes > 0, "nothing was compiled");
    auto heard = play(out);
    need(heard.log == expected.log && heard.warnings.empty(), "compiled scripts do something else:\n" + heard.log + heard.warnings + "instead of\n" + expected.log);

    need(heard.compiled.functions > 100 && heard.compiled.stopped == 0, "compiled functions run interpreted");
    // Per step: three exceptions are thrown now and then, a getter, and places outside of a text.
    need(heard.compiled.returns < 40 * 40, "compiled functions went back to the interpreter " + std::to_string(heard.compiled.returns) + " times");

    // The same again, and only what changed.
    need(compiled(made(BuildOptions::Scripts::Compiled)) == 0, "the second build compiles again");
    writeFile(project / "dist/mix.js", std::string(mix).replace(std::string(mix).find("return"), 6, "const more = () => 1;\n  if (!more()) return 0;\n  return"));
    const auto again = compiled(made(BuildOptions::Scripts::Compiled));
    need(again > 0 && again <= 3, "one small module makes " + std::to_string(again) + " files compile");

#ifndef _WIN32
    // Should haniya write C that does not compile, the release is made with that function interpreted, and says so.
    {
        const auto code = take(script::native::compileScripts({{"dist/main.js", game}, {"dist/mix.js", mix}}));
        std::string name;
        for (const auto& text : code.sources)
            if (const auto at = text.find("/* dist/mix.js:1 mix */"); at != text.npos) name = text.substr(text.rfind('m', text.rfind("(HnUnit", at)), 40), name.resize(name.find('('));
        need(!name.empty(), "no C function for mix");
        writeFile(project / "dist/mix.js", mix);
        // The body begins with a macro that is no C, which the compiler reports at the macro and not in the script.
        const auto cc = project.parent_path() / "wrong.sh";
        writeFile(cc, "[ -f scripts.c ] && sed -i 's|^JSValue " + name + "(.*{  /.*|& WRONG|' scripts.c\nexec cc '-DWRONG=0 0;' \"$@\"\n");
        setCompiler(("sh '" + cc.string() + "'").c_str());
        const auto partly = made(BuildOptions::Scripts::Compiled);
        need(std::ranges::any_of(partly.released->interpreted, [](const auto& line) { return has(line, "dist/mix.js:1 mix: ") && has(line, "error"); }), "a function that did not compile was not told");
        const auto heard = play(out);
        need(heard.log == expected.log && heard.compiled.functions > 100, "without one function: " + heard.log);
        setCompiler("");
    }
#endif

    // Replacing what is built in works as in the project, and is told.
    writeFile(project / "dist/main.js", std::string("const sine = Math.sin;\nMath.sin = x => sine(x) * 2;\nMath.random = () => 0.5;\n") + game);
    const auto replaced = play(project);
    (void)made(BuildOptions::Scripts::Compiled);
    heard = play(out);
    need(replaced.log != expected.log && heard.log == replaced.log && heard.compiled.stopped > 0, "a replaced Math.sin: " + heard.log);
    writeFile(project / "dist/main.js", std::string("Math.random = () => 0.5; ") + game);
    (void)made(BuildOptions::Scripts::Compiled);
    heard = play(out);
    need(heard.log == expected.log && heard.compiled.stopped == 0, "replacing Math.random stops compiled functions");

    const auto manifest = Json::parse(readFile(out / "project.haniya"));
    const auto library = out / manifest.at("built").at("scripts").at("file").get<std::string>();

    // A changed module runs interpreted, and the log says so; the other modules stay compiled.
    const auto original = readFile(out / "dist/mix.js");
    writeFile(out / "dist/mix.js", "export function mix(a, b) { return 1; }\n");
    heard = play(out);
    need(heard.log != expected.log && has(heard.log, "dist/mix.js is not the module") && !has(heard.log, "dist/main.js is not"), "a changed module goes unnoticed:\n" + heard.log);
    writeFile(out / "dist/mix.js", original);

    // Another platform interprets. A damaged library is an error.
    auto other = manifest;
    other["built"]["scripts"]["platform"] = "elsewhere-x64";
    const auto kept = readFile(out / "project.haniya");
    writeFile(out / "project.haniya", other.dump());
    heard = play(out);
    need(heard.log == expected.log && has(heard.warnings, "elsewhere-x64"), "another platform: " + heard.warnings);
    writeFile(out / "project.haniya", kept);
    writeFile(library, readFile(library) + "x");
    const auto damaged = runtime::Session::open(out, 7);
    need(std::holds_alternative<Error>(damaged) && std::get<Error>(damaged).code == ErrorCode::Corrupt, "a damaged library is loaded");

    // Without a compiler the release works, and the report tells that it is slower.
    setCompiler("haniya-no-such-compiler");
    const auto plain = made(BuildOptions::Scripts::CompiledIfPossible);
    need(plain.released->compiler.empty() && plain.released->notes.size() == 1 && has(plain.released->notes[0], "interpreted"), "no word about the missing compiler");
    need(!fs::exists(library) && play(out).log == expected.log, "the interpreted release differs");
    const auto refused = build(BuildOptions::Scripts::Compiled);
    need(refused.error && has(refused.error->message, "no C compiler"), "compiling without a compiler does not fail");
    need(play(out).log == expected.log, "a failed build damaged the release");

    // One that ends without a word is started once more, and its exit code told when that does not help. Several files compile
    // at the same time and Windows locks the count, so it may be low.
    const auto fake = at / "fake";
    fs::create_directories(fake);
    const auto starts = [&] {
        const auto text = readFile(fake / "starts");
        return std::count(text.begin(), text.end(), 'x');
    };
#ifdef _WIN32
    writeFile(fake / "cc.bat", "@if \"%1\"==\"--version\" (echo Fake 1) else (echo x>>\"%~dp0starts\"& exit /b 3)\r\n");
    setCompiler(("call \"" + (fake / "cc.bat").string() + "\"").c_str());
#else
    writeFile(fake / "cc.sh", "[ \"$1\" = --version ] && { echo Fake 1; exit 0; }\necho x >> \"$(dirname \"$0\")/starts\"\n[ -f \"$(dirname \"$0\")/works\" ] && ! mkdir \"$(dirname \"$0\")/once\" 2>/dev/null && exec cc \"$@\"\nexit 3\n");
    setCompiler(("sh '" + (fake / "cc.sh").string() + "'").c_str());
#endif
    const auto silent = build(BuildOptions::Scripts::Compiled);
    need(silent.error && has(silent.error->message, "Exit code ") && starts() >= 2, "a compiler that ends without a word: " + (silent.error ? silent.error->message : "no error"));
#ifndef _WIN32
    fs::remove(fake / "starts");
    writeFile(fake / "works", "");
    const auto second = build(BuildOptions::Scripts::Compiled);
    need(!second.error && second.released->notes.size() == 1 && has(second.released->notes[0], "was started again"), "a compiler that works the second time: " + (second.error ? second.error->message : std::to_string(starts())));
#endif
    setCompiler("");
    need(made(BuildOptions::Scripts::Interpreted).released->notes.empty(), "interpreting on request needs no note");
}
}  // namespace

int main() {
    const auto at = fs::temp_directory_path() / "haniya-compiled";
    std::error_code ec;
    fs::remove_all(at, ec);
    int result = 0;
    try {
        run(at);
        std::cout << "compiled scripts ok\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        result = 1;
    }
    fs::remove_all(at, ec);
    return result;
}
