// src/ becomes dist/: types, places of mistakes, what is written and removed, and whether dist/ is out of date.
#include <haniya/cook/TypeScript.hpp>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

using namespace haniya;
using namespace haniya::cook;
namespace fs = std::filesystem;

namespace {
void need(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
struct Project {
    fs::path path, tools;
    Project(const char8_t* name, fs::path with, const std::string& more = {}) : path(fs::temp_directory_path() / name), tools(std::move(with)) {
        fs::remove_all(path);
        write("project.haniya", R"({"format":2,"id":"55555555555555555555555555555555","name":"Types","entry":"dist/main.js","actions":{"jump":["key:Space"]})" + more + "}");
    }
    ~Project() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void write(const std::string& name, const std::string& text) const {
        fs::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << text;
    }
    std::string read(const std::string& name) const {
        std::ifstream in(path / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    Result<ScriptsMade> make(ScriptJob job = {}) const {
        job.tools = tools;
        return makeScripts(path, job);
    }
    ScriptsMade good(ScriptJob job = {}) const {
        auto made = make(std::move(job));
        if (const auto* error = std::get_if<Error>(&made)) throw std::runtime_error(error->path + ": " + error->message);
        return std::get<0>(made);
    }
    std::string wrong(ScriptJob job = {}) const {
        const auto made = make(std::move(job));
        const auto* error = std::get_if<Error>(&made);
        need(error, "this should have failed");
        return error->path + error->message;
    }
};
void has(const std::string& text, const std::string& what) { need(text.find(what) != text.npos, "\"" + what + "\" is not in:\n" + text); }

void makes(const fs::path& tools) {
    const Project p(u8"haniya types 'a' 游戏", tools);
    need(scriptState(p.path) == ScriptState::None, "a project without scripts has some");
    has(p.wrong(), "has no .ts files");
    p.write("src/main.ts", "import { defineSystem } from \"@haniya/engine\";\nimport { speed } from \"./deep/speed\";\ndefineSystem({ name: \"a\", run(ctx) { ctx.metric(\"speed\", speed * ctx.action(\"jump\")); } });\n");
    p.write("src/deep/speed.ts", "export const speed: number = 4;\nexport const text = \"not/a package\";\n");
    p.write("src/ambient.d.ts", "declare const ambient: number;\n");
    need(scriptState(p.path) == ScriptState::Missing, "dist/ is not missing");
    const auto first = p.good();
    need(first.modules == 2 && first.changed == 4, "not two modules with their maps");
    has(p.read("dist/deep/speed.js"), "const speed = 4;");
    has(p.read("dist/deep/speed.js.map"), "\"sources\":[\"../../src/deep/speed.ts\"]");
    has(p.read(".haniya/engine.d.ts"), "\"jump\"");
    need(!fs::exists(p.path / "dist/npm"), "a text that looks like an import is none");
    need(scriptState(p.path) == ScriptState::Current && p.good().changed == 0, "the same sources give something else");

    // Another end of lines is no change, as Git writes them on Windows.
    p.write("src/deep/speed.ts", "export const speed: number = 4;\r\nexport const text = \"not/a package\";\r\n");
    need(scriptState(p.path) == ScriptState::Current, "ends of lines count as a change");
    ScriptJob check;
    check.check = true;
    (void)p.good(check);

    // A wrong type: nothing is written, unless somebody wants to see it at once.
    p.write("src/deep/speed.ts", "export const speed: number =\n  \"fast\";\n");
    need(scriptState(p.path) == ScriptState::Stale, "a change is not seen");
    has(p.wrong(), "src/deep/speed.ts:1:14: TS2322: ");
    has(p.read("dist/deep/speed.js"), "speed = 4");
    has(p.wrong(check), "TS2322");
    check.types = false;
    has(p.wrong(check), "dist/deep/speed.js is not what its source gives\nrun: haniya scripts ");
    ScriptJob live;
    int written = 0;
    live.written = [&] { ++written; };
    has(p.wrong(live), "TS2322");
    need(written == 1, "the code was not ready before its types");
    has(p.read("dist/deep/speed.js"), "\"fast\"");

    // Two files that cannot be read, with their places.
    p.write("src/deep/speed.ts", "export const speed = 1;\nconst = 2;\n");
    p.write("src/more.ts", "let a = ;\n");
    const auto syntax = p.wrong(live);
    has(syntax, "src/deep/speed.ts:2:7: ");
    has(syntax, "src/more.ts:1:9: ");
    need(written == 1 && !fs::exists(p.path / "dist/more.js"), "something was written of files that cannot be read");

    // What has no source any more goes.
    p.write("src/deep/speed.ts", "export const speed = 1;\n");
    p.write("src/more.ts", "export {};\n");
    p.write("dist/old/stale.js", "export {};\n");
    need(p.good().modules == 3 && !fs::exists(p.path / "dist/old/stale.js"), "an old module is still there");
    fs::remove(p.path / "src/more.ts");
    need(scriptState(p.path) == ScriptState::Stale, "a removed source is not seen");
    need(p.good().modules == 2 && !fs::exists(p.path / "dist/more.js") && !fs::exists(p.path / "dist/more.js.map"), "a module without a source is still there");
    p.write("node_modules/.package-lock.json", "{}");
    need(scriptState(p.path) == ScriptState::Stale, "another package is not seen");
    (void)p.good();
    fs::remove(p.path / "dist/main.js.map");
    fs::remove(p.path / "dist/deep/speed.js.map");
    need(scriptState(p.path) == ScriptState::Foreign, "nobody knows where this dist/ comes from");

    std::atomic<bool> stop = true;
    ScriptJob stopped;
    stopped.stop = &stop;
    need(p.good(stopped).stopped, "it was not stopped");
}

void many(const fs::path& tools) {
    const Project p(u8"haniya-types-many", tools);
    std::string main;
    const std::string name(60, 'n');
    for (int i = 0; i < 700; ++i) {
        p.write("src/" + name + std::to_string(i) + ".ts", "export const a = " + std::to_string(i) + ";\n");
        main += "import \"./" + name + std::to_string(i) + "\";\n";
    }
    p.write("src/main.ts", main);
    need(p.good().modules == 701, "a command line is too short for many files");
}

void extends(const fs::path& tools, const fs::path& extension) {
    const Project p(u8"haniya-types-extension", tools, ",\"extensions\":[\"Extensions/" + extension.stem().string() + "\"]");
    fs::create_directories(p.path / "Extensions");
    fs::copy_file(extension, p.path / "Extensions" / extension.filename());
    p.write("src/main.ts", R"(import { defineComponent, defineSystem, defineAsset, f32, gen, ext } from "@haniya/engine";
const Val = defineComponent("demo.Val", { x: f32(0) });
defineAsset("quad", gen.ext_quad({ width: 2, height: 2 }));
defineSystem({ name: "demo.run", reads: [Val], writes: [Val], run(ctx) {
  ctx.metric("s", ext.scaleAdd(new Float32Array([1, 2]), 2, 1));
} });
)");
    need(p.good().modules == 1, "the extension is not declared");
}

// This program under the name of a compiler: each start takes one word from the file "behave" beside it.
int pretend(const fs::path& self) {
    const auto file = self.parent_path() / "behave";
    std::ifstream in(file);
    std::string word, rest;
    std::getline(in, word), std::getline(in, rest, '\0');
    in.close();
    std::ofstream(file) << rest;
    std::ofstream(self.parent_path() / "starts", std::ios::app) << word << ' ';
    if (word == "crash") std::cerr << "runtime.minit: duplicatehandle failed; errno=6\nfatal error: runtime.minit: duplicatehandle failed\n\nruntime stack:\ngoroutine 1 [running]:\n\tdeep/inside.go:12\n";
    else if (word == "types") std::cout << "src/main.ts(1,14): error TS2322: Type 'panic: ' is not assignable.\n";
    else if (word != "silent") return 0;
    return 2;
}
// A compiler that breaks down is started once more, and only then; mistakes in the code are not tried again.
void breaksDown(const fs::path& tools, const fs::path& self) {
    const Project p(u8"haniya-types-crash", tools);
    p.write("src/main.ts", "export const a = 1;\n");
    const auto fake = p.path / "tools";
    fs::create_directories(fake);
    const auto ending = self.extension();
    fs::copy_file(self, (fake / "tsc").replace_extension(ending));
    fs::copy_file((tools / "esbuild").replace_extension(ending), (fake / "esbuild").replace_extension(ending));
    const auto run = [&](const char* behave) {
        p.write("tools/behave", behave), p.write("tools/starts", "");
        ScriptJob job{fake};
        return makeScripts(p.path, job);
    };
    const auto text = [](const Result<ScriptsMade>& made) {
        const auto* error = std::get_if<Error>(&made);
        need(error, "this should have failed");
        return error->message;
    };
    const auto once = run("crash\ngood\n");
    need(std::holds_alternative<ScriptsMade>(once) && p.read("tools/starts") == "crash good ", "not started again");
    need(std::get<0>(once).notes.size() == 1, "the second start is not told");
    has(std::get<0>(once).notes[0], "was started again");
    has(p.read(".haniya/tsc.log"), "deep/inside.go:12");
    const auto both = text(run("crash\ntypes\n"));
    has(both, "src/main.ts:1:14: TS2322: "), has(both, "was started again");
    const auto twice = text(run("crash\nsilent\ngood\n"));
    has(twice, "no mistake in your code"), has(twice, ".haniya/tsc.log");
    need(twice.find("goroutine") == twice.npos && twice.find('\n') == twice.npos && p.read("tools/starts") == "crash silent ", "not one sentence after two starts: " + twice);
    has(p.read(".haniya/tsc.log"), "second try, exit code 2");
    has(text(run("types\ngood\n")), "TS2322");
    need(p.read("tools/starts") == "types ", "a mistake in the code was tried again");
}
}  // namespace

int main(int argc, char** argv) try {
    const auto self = fs::absolute(argv[0]);
    if (self.stem() == "tsc") return pretend(self);
    need(argc == 4, "TypeScriptTests <typescript folder> <extension> <Samples>");
    const fs::path tools = argv[1], samples = argv[3];
    makes(tools);
    many(tools);
    breaksDown(tools, self);
    extends(tools, argv[2]);
    // The scripts kept in the repository are the ones its sources give.
    ScriptJob check{tools};
    check.check = true;
    const auto bay = makeScripts(samples / "Games/StylizedBay", check);
    if (const auto* error = std::get_if<Error>(&bay)) throw std::runtime_error("StylizedBay: " + error->path + error->message);
    std::cout << "TypeScript ok\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
