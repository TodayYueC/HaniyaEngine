// Building whole projects: what is made again after which change, and why.
#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Project.hpp>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace haniya;
using namespace haniya::cook;
namespace fs = std::filesystem;

namespace {
void need(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
struct Folder {
    fs::path path;
    explicit Folder(const std::string& name) : path(fs::temp_directory_path() / ("haniya-cook-project-" + name)) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void write(const std::string& name, std::string_view text) const {
        const auto file = path / name;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }
};

constexpr const char* manifest = R"({"format":2,"id":"0123456789abcdef0123456789abcdef","name":"Cook","entry":"dist/main.js","limits":{"scriptStackKiB":2048}})";

void project(const Folder& f) {
    f.write("project.haniya", manifest);
    f.write("Art/color.txt", "0.5");
    f.write("dist/shapes.js", R"(import { defineAsset, gen, Vec3 } from "@haniya/engine";
import { height } from "./numbers.js";
export const sizes = { tower: 2, post: 1 };
const half = (x) => x / 2;
export function slab(width) {
  return gen.box({ width, height: height(width), depth: half(width) });
}
export const tower = defineAsset("tower", () => slab(sizes.tower));
export const post = defineAsset("post", () => gen.capsule({ radius: 0.25, height: sizes.post }));
export const posts = [1, 2, 3].map((n) => defineAsset("post" + n, () => gen.capsule({ radius: 0.1 * n, height: 1 })));
export const both = defineAsset("both", gen.combine(tower, post));
)");
    f.write("dist/numbers.js", R"(let calls = 0;
export const unrelated = 1;
export function height(x) {
  return x * 3;
}
)");
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen } from "@haniya/engine";
import * as shapes from "./shapes.js";
const tinted = defineAsset("tinted", (g) => gen.box({ width: Number(g.readText("Art/color.txt")) }), { files: ["Art/color.txt"] });
defineSystem({ name: "nothing", run() { return shapes.both; } });
)");
}

Report run(const Folder& f, const fs::path& cache, unsigned jobs = 0, const Hosting& hosting = {}) {
    BuildOptions options;
    options.cache = cache;
    options.jobs = jobs;
    auto report = build(f.path, hosting, options);
    if (auto* error = std::get_if<Error>(&report)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<Report>(std::move(report));
}
Report good(const Folder& f, const fs::path& cache, unsigned jobs = 0, const Hosting& hosting = {}) {
    auto report = run(f, cache, jobs, hosting);
    if (report.error) throw std::runtime_error(report.error->path + ": " + report.error->message);
    return report;
}
Error failure(const Folder& f, const fs::path& cache) {
    BuildOptions options;
    options.cache = cache;
    auto report = build(f.path, {}, options);
    if (auto* error = std::get_if<Error>(&report)) return *error;
    if (!std::get<Report>(report).error) throw std::runtime_error("the build should have failed");
    return *std::get<Report>(report).error;
}
const NodeReport& node(const Report& report, const std::string& id) {
    for (const auto& n : report.nodes) if (n.id == id) return n;
    std::string known;
    for (const auto& n : report.nodes) known += " " + n.id;
    throw std::runtime_error("no node " + id + " among" + known);
}
std::set<std::string> built(const Report& report, const std::string& prefix = "") {
    std::set<std::string> out;
    for (const auto& n : report.nodes) if (n.outcome.state == State::Built && n.id.starts_with(prefix)) out.insert(n.id);
    return out;
}
std::string list(const std::set<std::string>& ids) {
    std::string out;
    for (const auto& id : ids) out += id + " ";
    return out;
}
void only(const Report& report, const std::string& prefix, const std::set<std::string>& expected, const std::string& what) {
    const auto got = built(report, prefix);
    need(got == expected, what + ": built " + list(got) + "instead of " + list(expected));
}
void has(const Report& report, const std::string& id, const std::string& reason) {
    const auto& got = node(report, id).outcome.reason;
    need(got.find(reason) != got.npos, id + " says \"" + got + "\" instead of \"" + reason + "\"");
}
std::map<std::string, std::pair<std::string, std::string>> results(const Report& report) {
    std::map<std::string, std::pair<std::string, std::string>> out;
    for (const auto& n : report.nodes) out[n.id] = {n.outcome.key, n.outcome.product};
    return out;
}

void incremental() {
    Folder f("incremental"), cache("cache");
    project(f);
    const auto first = good(f, cache.path);
    only(first, "generator:", {"generator:post", "generator:post1", "generator:post2", "generator:post3", "generator:tinted", "generator:tower"}, "first build");
    has(first, "content:tower", "first build");
    const auto second = good(f, cache.path);
    need(built(second).empty(), "a second build made " + list(built(second)));
    need(results(first) == results(second), "a second build has other keys or products");
    need(!node(second, "generator:tower").outcome.inputs.empty(), "a reused generator does not say what it depends on");

    // One parameter in a table two generators use: both ran again, one gave the same as before.
    f.write("dist/shapes.js", [&] {
        std::ifstream in(f.path / "dist/shapes.js", std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(in), {}};
        text.replace(text.find("post: 1"), 7, "post: 4");
        return text;
    }());
    const auto third = good(f, cache.path);
    only(third, "generator:", {"generator:post", "generator:tower"}, "after changing sizes.post");
    only(third, "content:", {"content:post", "content:both"}, "after changing sizes.post");
    has(third, "content:post", "param height changed from 1 to 4");
    has(third, "generator:post", "value of sizes in dist/shapes.js changed from {\"tower\":2,\"post\":1} to {\"tower\":2,\"post\":4}");

    // A function another module exports.
    f.write("dist/numbers.js", "let calls = 0;\nexport const unrelated = 2;\nexport function height(x) {\n  return x * 5;\n}\n");
    const auto fourth = good(f, cache.path);
    only(fourth, "generator:", {"generator:tower"}, "after changing height()");
    has(fourth, "generator:tower", "code of height in dist/numbers.js changed");
    only(fourth, "module:", {"module:dist/numbers.js"}, "after changing one module");
    only(fourth, "content:", {"content:tower", "content:both"}, "after changing height()");

    f.write("Art/color.txt", "0.75");
    const auto fifth = good(f, cache.path);
    only(fifth, "generator:", {"generator:tinted"}, "after changing a declared file");
    has(fifth, "generator:tinted", "file Art/color.txt changed");

    // What was there before is still in the cache.
    project(f);
    need(built(good(f, cache.path)).empty(), "going back made something again");
}

void places() {
    Folder a("one"), b("two"), cacheA("cache-one"), cacheB("cache-two");
    project(a);
    project(b);
    const auto one = good(a, cacheA.path, 1), many = good(b, cacheB.path, 16);
    need(results(one) == results(many), "another folder or number of threads gives other keys or products");
    for (const auto& n : one.nodes) {
        const auto read = [&](const fs::path& root) {
            auto store = std::get<0>(Store::open(root));
            return *store->product(n.outcome.product).bytes;
        };
        need(read(cacheA.path) == read(cacheB.path), n.id + " differs in its bytes");
    }
    BuildOptions options;
    options.cache = cacheA.path;
    need(built(good(b, cacheA.path)).empty(), "a copy of a project does not share the cache");
    const auto last = std::get<Report>(lastReport(a.path, options));
    need(results(last) == results(one) && last.nodes.size() == one.nodes.size(), "the kept report differs");
    need(reportJson(last, "content:tower").find("\"param height\"") != std::string::npos, "the report does not list inputs");
}

// What only looks reusable must run every time.
void uncacheable() {
    Folder f("uncacheable"), cache("cache-uncacheable");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", R"(import { defineAsset, gen, SeededRng } from "@haniya/engine";
const random = new SeededRng(4);
const counter = (() => { let n = 0; return () => ++n; })();
let state = 1;
let n = 1;
const list = [1];
class Kept { static total = 0; }
export const a = defineAsset("random", () => gen.box({ width: 1 + random.next() }));
export const b = defineAsset("counter", () => gen.box({ width: counter() }));
export const c = defineAsset("state", () => gen.box({ width: ++state }));
export const h = defineAsset("short", () => gen.box({ width: ++n }));
export const d = defineAsset("list", () => { list.push(2); return gen.box({ width: list.length }); });
export const e = defineAsset("class", () => gen.box({ width: ++Kept.total }));
export const f = defineAsset("plain", () => gen.box({ width: 5 }));
export const g = defineAsset("after", () => gen.box({ width: state }));
)");
    const std::string edit = "// edited\n";
    const auto first = good(f, cache.path);
    {
        std::ofstream out(f.path / "dist/main.js", std::ios::binary | std::ios::app);
        out << edit;
    }
    const auto second = good(f, cache.path);
    only(second, "generator:", {"generator:random", "generator:counter", "generator:state", "generator:short", "generator:list", "generator:class"}, "after a comment");
    only(second, "content:", {}, "after a comment");
    has(second, "generator:random", "random of dist/main.js, which holds an object of class SeededRng");
    has(second, "generator:counter", "counter of dist/main.js, which holds a function made while loading");
    has(second, "generator:state", "it changes the variable state");
    has(second, "generator:list", "it changes the variable list");
    need(node(first, "generator:after").outcome.product == node(second, "generator:after").outcome.product, "a value after a change is not followed");
}

// However a module changes what all modules share, an old cache gives what an empty one does.
void shared() {
    const std::string head = "import { defineAsset, gen } from \"@haniya/engine\";\n";
    const auto asset = [](const std::string& width) { return "export const a = defineAsset(\"a\", () => gen.box({ width: " + width + " }));\n"; };
    const std::pair<std::string, std::string> ways[] = {  // "@" is the number that changes.
        {"Object.defineProperty(Number.prototype, 'twice', { configurable: true, get() { return this * @; } });\n", "(3).twice"},
        {"import { patch } from './patch.js';\npatch(Math);\n", "Math.extra()"},
        {"(0, globalThis).size = @;\n", "size"},
        {"(0, eval)('var made = @');\n", "made"},
        {"Object.setPrototypeOf(Math, { below: @ });\n", "Math.below"},
        {"import { patch } from './patch.js';\nclass Shape { width() { return 5; } }\npatch(Shape.prototype);\n", "new Shape().extra()"},
        {"const inner = Object.getPrototypeOf([][Symbol.iterator]()), { next } = inner;\ninner.next = function () { const r = next.call(this); return r.done ? r : { value: r.value + @, done: false }; };\n", "[...[1]][0]"},
    };
    for (const auto& [change, width] : ways) {
        Folder f("shared"), cache("cache-shared");
        f.write("project.haniya", manifest);
        const auto with = [&](const std::string& number) {
            const auto put = [&](std::string text) {
                for (auto at = text.find('@'); at != text.npos; at = text.find('@')) text.replace(at, 1, number);
                return text;
            };
            f.write("dist/patch.js", put("export function patch(t) { t.extra = () => @; }\n"));
            f.write("dist/main.js", head + put(change) + asset(width));
        };
        with("1");
        const auto first = good(f, cache.path);
        with("2");
        Folder empty("cache-shared-empty");
        const auto old = good(f, cache.path), fresh = good(f, empty.path);
        const auto product = [](const Report& r) { return node(r, "content:a").outcome.product; };
        need(product(old) == product(fresh), "an old cache gives another product after " + change);
        need(product(old) != product(first), "the number does not matter in " + change);
        const auto& again = node(good(f, cache.path), "generator:a").outcome;
        need(again.state == State::Reused || !again.reason.empty(), "no reason after " + change);
    }
    // Plain values count by themselves, and a generator that makes the change says so.
    Folder f("shared"), cache("cache-shared");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", head + "globalThis.size = 2;\n" + asset("size"));
    good(f, cache.path);
    f.write("dist/main.js", head + "globalThis.size = 2;\n" + asset("size") + "// edited\n");
    need(node(good(f, cache.path), "generator:a").outcome.state == State::Reused, "a plain global makes the generator run again");
    f.write("dist/main.js", head + asset("Object.assign(Math, { extra: 3 }).extra"));
    has(good(f, cache.path), "generator:a", "it changes Math.extra, which all modules share");
}

void errors() {
    Folder f("errors"), cache("cache-errors");
    f.write("project.haniya", manifest);
    const auto fails = [&](const std::string& body, const std::string& path, const std::string& message) {
        f.write("dist/main.js", "import { defineAsset, gen, asset } from \"@haniya/engine\";\n" + body);
        const auto e = failure(f, cache.path);
        need((e.path + ": " + e.message).find(path) != std::string::npos && e.message.find(message) != std::string::npos,
             "expected " + path + " \"" + message + "\" but got " + e.path + ": " + e.message);
    };
    fails("defineAsset(\"a\", () => gen.box({ width: Math.random() }));\n", "dist/main.js:2:", "Math.random()");
    fails("defineAsset(\"a\", (g) => gen.box({ width: Number(g.readText(\"x.txt\")) }));\n", "dist/main.js:2:", "undeclared file \"x.txt\"");
    fails("defineAsset(\"a\", gen.box({ width: -1 }));\n", "a/width", "dimension must be");
    fails("defineAsset(\"a\", asset.model(\"no.glb\"));\n", "no.glb", "not found");
    fails("const x = ;\n", "dist/main.js:2:11", "Unexpected token");
    // The rest is built all the same.
    f.write("dist/main.js", "import { defineAsset, gen, asset } from \"@haniya/engine\";\ndefineAsset(\"a\", asset.model(\"no.glb\"));\ndefineAsset(\"b\", gen.box());\n");
    need(node(run(f, cache.path), "content:b").outcome.state == State::Built, "an error stopped what does not depend on it");
}

void bakes() {
    Folder f("bakes"), cache("cache-bakes");
    project(f);
    Hosting hosting;
    hosting.bakes.push_back([](const runtime::ProjectManifest&, const script::Program&, std::vector<Node>& nodes) -> Status {
        Node bake{"bake:tower", "bake", "size", "1"};
        bake.inputs = {"content:tower"};
        bake.run = [](Context& context) -> Result<Made> {
            const auto text = std::to_string(context.inputs[0]->size());
            return Made{Bytes(text.begin(), text.end())};
        };
        nodes.push_back(std::move(bake));
        return {};
    });
    need(node(good(f, cache.path, 0, hosting), "bake:tower").outcome.state == State::Built, "a bake did not run");
    need(node(good(f, cache.path, 0, hosting), "bake:tower").outcome.state == State::Reused, "a bake ran again");
}

// Not a test: builds a project from outside, for measurements and other tools.
int outside(int argc, char** argv) {
    BuildOptions options;
    options.cache = argv[2];
    if (argc > 3) options.jobs = unsigned(std::stoul(argv[3]));
    auto report = build(argv[1], {}, options);
    if (auto* error = std::get_if<Error>(&report)) {
        std::cout << error->path << ": " << error->message << "\n";
        return 1;
    }
    std::cout << reportJson(std::get<Report>(report), argc > 4 ? argv[4] : "changed") << "\n";
    return std::get<Report>(report).error ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) return outside(argc, argv);
    try {
        incremental();
        places();
        uncacheable();
        shared();
        errors();
        bakes();
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    std::cout << "cook project ok\n";
}
