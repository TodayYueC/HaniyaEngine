// Releases: static generators and what only they need are gone, everything else runs as in the project.
#include <haniya/content/Content.hpp>
#include <haniya/cook/Project.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <sstream>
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
struct Folder {
    fs::path path;
    explicit Folder(const std::string& name) : path(fs::temp_directory_path() / ("haniya-release-" + name)) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void write(const std::string& name, std::string_view text) const {
        fs::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << text;
    }
};
std::string readFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
std::string all(const fs::path& folder) {  // Every byte of a release.
    std::string out;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) if (entry.is_regular_file()) out += readFile(entry.path());
    return out;
}
bool has(const std::string& text, const std::string& what) { return text.find(what) != text.npos; }

constexpr const char* manifest = R"({"format":2,"id":"0123456789abcdef0123456789abcdef","name":"Release","entry":"dist/main.js","source":"src/main.ts","limits":{"scriptStackKiB":2048}})";

Report build(const Folder& f, const Folder& cache, const std::string& out = "out/game", const std::string& map = {}) {
    BuildOptions options;
    options.cache = cache.path;
    options.out = f.path / out;
    options.scripts = BuildOptions::Scripts::Interpreted;  // CompiledTests.cpp has the others.
    if (!map.empty()) options.map = f.path / map;
    return take(cook::build(f.path, {}, options));
}
Report release(const Folder& f, const Folder& cache) {
    auto report = build(f, cache);
    if (report.error) throw std::runtime_error(report.error->path + ": " + report.error->message);
    return report;
}
Error failure(const Folder& f, const Folder& cache) {
    const auto report = build(f, cache);
    if (!report.error) throw std::runtime_error("the release should have failed");
    return *report.error;
}

struct Game {
    std::unique_ptr<runtime::Session> session;
    explicit Game(const fs::path& folder) : session(take(runtime::Session::open(folder, 7))) {}
    // Everything the game knows of its content, and everything it logs.
    std::string content() const {
        const auto doc = Json::parse(session->host().describe());
        std::string out;
        for (const auto& g : doc.at("generators"))
            out += g.at("key").get<std::string>() + " " + g.at("id").get<std::string>() + " " + g.at("kind").get<std::string>() + " " + g.at("lifetime").get<std::string>() + " " +
                   g.at("digest").get<std::string>() + " " + g.at("memberPath").dump() + "\n";
        return out;
    }
    const script::Host::ContentWork& work() const { return session->host().contentWork(); }
};

// Asks both for the same and returns the modules of the release.
std::string same(const Folder& f, const Report& report) {
    const Game before(f.path), after(report.released->folder);
    need(before.content() == after.content(), "content differs:\n" + before.content() + "but the release has\n" + after.content());
    need(before.session->host().log() == after.session->host().log(), "the release logs other things: " + after.session->host().log());
    need(before.session->host().bindings() == after.session->host().bindings(), "a recording of the project does not fit the release");
    need(after.work().generators[0] == 0 && after.work().evaluated[0] == 0, "the release made static content");
    need(after.work().generators[1] == before.work().generators[1] && after.work().generators[2] == before.work().generators[2], "load or dynamic generators changed");
    std::string out;
    for (const auto& entry : fs::recursive_directory_iterator(report.released->folder / "dist")) if (entry.is_regular_file()) out += readFile(entry.path());
    return out;
}

void strips() {
    Folder f("strips"), cache("strips-cache");
    f.write("project.haniya", manifest);
    f.write("Art/wide.txt", "3");
    f.write("Art/later.txt", "4");
    f.write("dist/tools.js", R"(import { gen } from "@haniya/engine";
export const roofColour = "secret roof";
export function secretHelper(width) { return gen.box({ width, height: 2, depth: 1 }); }
export const shared = (x) => x * 2;
)");
    f.write("dist/only.js", R"(import { gen } from "@haniya/engine";
import { secretHelper } from "./tools.js";
const secretTable = [1, 2, 3];
export const secretShape = () => gen.combine(secretHelper(secretTable[1]), gen.capsule({ radius: 0.5, height: 2 }));
)");
    f.write("dist/house.js", R"(import { gen, defineAsset, group } from "@haniya/engine";
import { shared } from "./tools.js";
export function house(name, width) {
  const secretWall = gen.box({ width: shared(width), height: 3, depth: 0.2 });
  const parts = group(name);
  parts.add("wall", secretWall);
  return { name, size: { width, tall: true }, wall: parts.add("back", gen.box({ width })) };
}
)");
    f.write("dist/main.js", R"(import { defineAsset, defineComponent, defineSystem, f32, gen } from "@haniya/engine";
import * as only from "./only.js";
import { house } from "./house.js";
import { shared, roofColour } from "./tools.js";
export const Spin = defineComponent("Spin", { speed: f32(1) });
const secretWidth = 4.25;
export const tower = defineAsset("tower", only.secretShape); const speed = shared(21);
const plain = gen.sphere({ radius: 0.75 });
defineAsset("plain", plain, { member: ["plain", "ball"] });
const homes = ["red", "blue"].map((name, i) => house(name, i + 1));
defineAsset("wide", (g) => gen.box({ width: Number(g.readText("Art/wide.txt")), height: secretWidth }), { files: ["Art/wide.txt"] });
const later = defineAsset("later", (g) => gen.box({ width: Number(g.readText("Art/later.txt")) }), { lifetime: "load", files: ["Art/later.txt"] });
const both = defineAsset("both", gen.combine(tower, later, { lifetime: "load" }), { lifetime: "load" });
const again = defineAsset("again", plain, { lifetime: "load" });
defineAsset("moving", () => gen.box({ width: shared(3) }), { lifetime: "dynamic" });
if (typeof tower.key !== "string") throw new Error("no key");
console.log(`${homes.map((h) => h.wall.key + h.size.width).join()} ${tower.key} ${speed} ${both.key} ${again.key}`);
defineSystem({ name: "spin", run() { return [homes[1].name, speed]; } });
)");
    const auto report = release(f, cache);
    const auto js = same(f, report);
    for (const char* gone : {"secret", "gen.sphere", "gen.capsule", "house(", "Art/wide.txt"}) need(!has(js, gone), std::string("the release still has ") + gone + ":\n" + js);
    for (const char* kept : {"Art/later.txt", "lifetime: \"dynamic\"", "defineComponent(\"Spin\"", "const speed = shared(21)"}) need(has(js, kept), std::string("the release lost ") + kept + ":\n" + js);
    const auto everything = all(report.released->folder);
    for (const char* gone : {"secret", "src/main", "Art/wide"}) need(!has(everything, gone), std::string("a file of the release has ") + gone);
    need(fs::exists(report.released->folder / "Art/later.txt") && !fs::exists(report.released->folder / "Art/wide.txt"), "wrong files were packed");
    need(report.released->removedModules == std::vector<std::string>{"dist/house.js", "dist/only.js"}, "wrong modules were removed: " + Json(report.released->removedModules).dump() + "\n" + js);

    // Everything that stays is where it was, so errors and picks lead to the same place.
    std::istringstream before(readFile(f.path / "dist/main.js")), after(readFile(report.released->folder / "dist/main.js"));
    for (std::string a, b; std::getline(before, a);) {
        need(bool(std::getline(after, b)), "lines are missing");
        for (const char* what : {"defineSystem({", "console.log(`", "const speed", "defineComponent"}) if (has(a, what)) need(a.find(what) == b.find(what), std::string(what) + " moved: " + b);
    }

    // Nothing changed: the same bytes again, and nothing is made.
    const auto bytes = readFile(report.released->folder / "built/content.bin");
    const auto second = release(f, cache);
    need(second.count(State::Reused) == second.nodes.size(), "an unchanged release was made again");
    need(all(second.released->folder) == everything && bytes == readFile(second.released->folder / "built/content.bin"), "a second release differs");

    // Hot reload in a release: a module replaced as a whole, with the static content still there.
    Game game(second.released->folder);
    std::vector<script::Source> modules;
    for (const auto& entry : fs::recursive_directory_iterator(second.released->folder / "dist"))
        if (entry.is_regular_file()) modules.push_back({"dist/" + entry.path().filename().string(), readFile(entry.path())});
    if (auto error = game.session->host().reload(modules)) throw std::runtime_error("reload: " + error->path + ": " + error->message);
    need(game.work().generators[0] == 0 && game.work().packed > 0, "a reload made static content");
}

// Code that makes static content and does something else besides.
void mixtures() {
    Folder f("mixtures"), cache("mixtures-cache");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen } from "@haniya/engine";
let made = 0;
const names = [];
function make(secret) {
  made += 1;
  names.push("n" + made);
  return defineAsset("n" + made, gen.box({ width: secret }));
}
const a = make(1), b = make(2);
for (let i = 0; i < 3; i++) make(3 + i);
class Shelf { constructor(node) { this.node = node; } get key() { return this.node.key; } }
const shelf = new Shelf(defineAsset("shelf", gen.sphere({ radius: 2 })));
const { x, y: [z] } = { x: defineAsset("x", gen.box()), y: [defineAsset("z", gen.capsule({ radius: 1, height: 3 }))] };
const unused = defineAsset("unused", () => { if (names.length > 99) console.log("no"); return gen.box({ width: 9 }); });
let count = 5;
count *= 2;
console.log([made, names.join(), a.key, b.key, shelf.key, x.key, z.key, count].join(" "));
defineSystem({ name: "s", run() { return [made, count]; } });
)");
    const auto js = same(f, release(f, cache));
    for (const char* gone : {"gen.box", "gen.sphere", "gen.capsule", "unused"}) need(!has(js, gone), std::string("the release still has ") + gone + ":\n" + js);
    for (const char* kept : {"made += 1", "names.push", "class Shelf", "count *= 2"}) need(has(js, kept), std::string("the release lost ") + kept + ":\n" + js);

    f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\nconst a = defineAsset(\"a\", () => { console.log(\"making\"); return gen.box(); });\n");
    need(!has(readFile(release(f, cache).released->folder / "dist/main.js"), "making"), "a generator that logs is left");

    // A generator of random numbers that several assets share goes with them.
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen, SeededRng } from "@haniya/engine";
const random = new SeededRng(9);
const stones = [];
for (let i = 0; i < 4; i++) stones.push(defineAsset("stone" + i, gen.box({ width: 1 + random.next() })));
const weather = new SeededRng(2);
console.log(stones.map((s) => s.key).join() + weather.next());
defineSystem({ name: "s", run() { return stones; } });
)");
    const auto random = same(f, release(f, cache));
    need(!has(random, "random") && has(random, "stones.push(") && has(random, "new SeededRng(2)"), "wrong parts are left:\n" + random);

    const auto fails = [&](const std::string& body, const std::string& place, const std::string& message) {
        f.write("dist/main.js", "import { defineAsset, defineSystem, gen } from \"@haniya/engine\";\n" + body);
        const auto e = failure(f, cache);
        need(has(e.path, place) && has(e.message, message), "expected " + place + " \"" + message + "\" but got " + e.path + ": " + e.message);
    };
    fails("const list = [];\nfor (let i = 0; i < 2; i++) { const at = list.length; defineAsset(\"a\" + i, gen.box({ width: list.push(at) })); }\nconsole.log(list.length);\n", "dist/main.js:3:",
          "it changes the variable list of dist/main.js, which the game uses too");
    fails("let n = 0;\ndefineAsset(\"a\", () => gen.box({ width: ++n }));\nconsole.log(n);\n", "dist/main.js:3:", "changes the variable n of dist/main.js");
}

// What modules change of the things they share stays in the game. What only the build runs can't.
// Functions of an object make static content, and the game goes on using the object.
void kits() {
    Folder f("kits"), cache("kits-cache");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen } from "@haniya/engine";
const kit = {
  rock(name, width) { return defineAsset(name, gen.box({ width: width * 2 })); },
  tree: (name) => {
    const seen = { name };
    seen.key = defineAsset(name,
      gen.sphere({ radius: 0.31 })).key;
    return seen;
  },
  later: () => defineAsset("later", gen.box({ width: 9 }), { lifetime: "load" }),
  double: (x) => x * 2,
};
const sizes = new Map(), icon = (name, shape) => { sizes.set(name, defineAsset("icon/" + name, shape).key); };
icon("key", gen.box({ width: 0.17 }));  // Made from what is made on the way in, by a function that also changes what the game reads.
const rock = kit.rock("rock", 3), trees = ["a", "b"].map((n) => kit.tree(n)), later = kit.later();
defineSystem({ name: "uses", reads: [], writes: [], run() { kit.double(2); sizes.size; } });
console.log([...sizes].join(), rock.key, trees.map((t) => t.key).join(), later.key, kit.double(4));
)");
    const auto js = same(f, release(f, cache));
    need(has(js, "double: (x)") && has(js, "kit.later()") && !has(js, "kit.rock(") && has(js, "icon(\"key\"") && !has(js, "0.17"), "wrong parts are left:\n" + js);
}

// Modules that import each other, and pass on what the other has.
void circles() {
    Folder f("circles"), cache("circles-cache");
    f.write("project.haniya", manifest);
    f.write("dist/walls.js", "import { defineAsset, gen } from \"@haniya/engine\";\nimport { width } from \"./roofs.js\";\nexport * from \"./roofs.js\";\nexport const high = () => 3;\n"
                             "export const wall = () => defineAsset(\"wall\", () => gen.box({ width: width(), height: 0.43 }));\n");
    f.write("dist/roofs.js", "import { defineAsset, gen } from \"@haniya/engine\";\nimport { high } from \"./walls.js\";\nexport * from \"./walls.js\";\nexport const width = () => high() * 2;\n"
                             "export const roof = () => defineAsset(\"roof\", () => gen.box({ width: width(), depth: 0.37 }));\n");
    f.write("dist/main.js", R"(import { defineSystem } from "@haniya/engine";
import { roof, wall } from "./walls.js";
import { high } from "./roofs.js";
const made = [wall().key, roof().key];
defineSystem({ name: "uses", reads: [], writes: [], run() { high(); } });
console.log(made.join(), high());
)");
    const auto js = same(f, release(f, cache));
    need(has(js, "\"wall\"") && !has(js, "0.43") && !has(js, "0.37"), "wrong parts are left:\n" + js);
}

void shared() {
    Folder f("shared"), cache("shared-cache");
    f.write("project.haniya", manifest);
    f.write("dist/patch.js", "export function patch(t) { t.extra = () => 4; }\n");
    const std::string head = "import { defineAsset, defineSystem, gen } from \"@haniya/engine\";\n";
    f.write("dist/main.js", head + R"(import { patch } from "./patch.js";
Object.defineProperty(Number.prototype, "twice", { get() { return this * 2; } });
patch(Math);
function house(name) { patch(String); String.houses = (String.houses ?? 0) + 1; return defineAsset(name, gen.box({ width: Math.extra() })); }
house("a"); house("b");
defineAsset("c", () => gen.box({ width: (3).twice }));
console.log((3).twice, Math.extra(), String.houses);
)");
    const auto js = same(f, release(f, cache));
    need(!has(js, "gen.box"), "a generator is left:\n" + js);

    const auto changes = [&](const std::string& change, const std::string& game) {
        f.write("dist/main.js", head + "defineAsset(\"a\", () => {\n  " + change + "\n  return gen.box();\n});\n" + game);
        return build(f, cache);
    };
    const auto refused = [&](const std::string& change, const std::string& game, const std::string& what) {
        const auto e = changes(change, game).error;
        need(e && has(e->path, "dist/main.js:2:") && has(e->message, "changes " + what), "not told about " + what + (e ? ": " + e->path + ": " + e->message : ""));
    };
    refused("Reflect.set(Math, \"extra\", 1);", "console.log(Math.extra);\n", "Math.extra");
    refused("Array.prototype.at = () => 1;", "console.log([1, 2].at(1));\n", "Array.prototype.at");
    refused("Object.assign(gen, { mine: 1 });", "console.log(gen.mine);\n", "gen.mine");
    // Nobody asks for it, so the author only hears of it.
    const auto alone = changes("Math.extra = 1;", "console.log(\"on\");\n");
    need(!alone.error && alone.released->notes.size() == 1 && has(alone.released->notes[0], "changes Math.extra"), "a harmless change is refused or not mentioned");
}

// Each thing that static content may not read, with its place.
void audit() {
    Folder f("audit"), cache("audit-cache");
    f.write("project.haniya", manifest);
    f.write("Art/secret.txt", "1");
    const auto fails = [&](const std::string& body, const std::string& place, const std::string& what) {
        f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\n" + body);
        const auto e = failure(f, cache);
        need(e.path == place && has(e.message, what), "expected " + place + " \"" + what + "\" but got " + e.path + ": " + e.message);
        need(!fs::exists(f.path / "out/game"), "a failed release left files");
    };
    fails("defineAsset(\"a\", () =>\n  gen.box({ width: Date.now() }));\n", "dist/main.js:3:25", "Date.now()");
    fails("defineAsset(\"a\", () =>\n  gen.box({ width: new Date().getTime() }));\n", "dist/main.js:3:24", "new Date()");
    fails("defineAsset(\"a\", () =>\n  gen.box({ width: performance.now() }));\n", "dist/main.js:3:32", "performance.now()");
    fails("defineAsset(\"a\", () =>\n  gen.box({ width: Math.random() }));\n", "dist/main.js:3:25", "Math.random()");
    fails("defineAsset(\"a\", (g) =>\n  gen.box({ width: g.readText(\"Art/secret.txt\").length }));\n", "dist/main.js:3:22", "undeclared file \"Art/secret.txt\"");
    fails("defineAsset(\"a\", (g) =>\n  gen.box({ width: g.tick }));\n", "dist/main.js:3:20", "generator.tick");
    fails("defineAsset(\"a\", (g) =>\n  gen.box({ width: Number(g.sessionSeed) }));\n", "dist/main.js:3:27", "generator.sessionSeed");
    // The value may take a way through the module.
    fails("const now = Math.random();\nconst half = now / 2;\ndefineAsset(\"a\", gen.box({ width: 1 + half }));\n", "dist/main.js:2:18", "\"a\" depends on Math.random()");
    fails("defineAsset(\"a\", gen.box({ width: 1 + Math.random() }));\n", "dist/main.js:2:44", "depends on Math.random()");
    // What the game reads for itself is fine, and so is everything in the other lifetimes.
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen } from "@haniya/engine";
const started = Date.now();
defineAsset("a", gen.box());
defineAsset("b", (g) => gen.box({ width: 1 + Math.random() + Number(g.sessionSeed % 3n) }), { lifetime: "load" });
defineSystem({ name: "s", run() { return started; } });
)");
    release(f, cache);

    // With a source map the place is in the TypeScript.
    f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\ndefineAsset(\"a\", () => gen.box({ width: Math.random() }));\n");
    f.write("dist/main.js.map", R"({"version":3,"sources":["../src/main.ts"],"names":[],"mappings":"AAAA;AAGE,wCAEW"})");
    const auto e = failure(f, cache);
    need(e.path == "src/main.ts:6:14", "the place is not in the TypeScript: " + e.path);
}

void traces() {
    Folder f("traces"), cache("traces-cache");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", R"(import { defineAsset, defineSystem, gen } from "@haniya/engine";
defineAsset("tower", () => gen.combine(gen.box(), gen.box({ width: 2 })), { member: ["town", "tower"] });
defineSystem({ name: "s", run() {} });
)");
    f.write("dist/main.js.map", R"({"version":3,"sources":["../src/main.ts"],"names":[],"mappings":"AAAA;AAGE;AAEE"})");
    const auto report = release(f, cache);
    need(!fs::exists(report.released->folder / "dist/main.js.map") && !has(all(report.released->folder), "main.ts"), "the release has a source map");
    const auto map = readFile(report.released->map);
    const auto asked = [&](const std::string& what) { return Json::parse(take(trace(map, what))); };
    need(asked("dist/main.js:3:1").at("source") == "src/main.ts:6:5", "a place leads to " + asked("dist/main.js:3:1").dump());
    const auto roof = asked("tower/roof/2");
    need(roof.at("asset") == "tower" && roof.at("memberRef") == Json::array({"town", "tower", "roof", "2"}) && roof.at("source") == "src/main.ts:4:3", "an asset leads to " + roof.dump());
    need(has(std::get<Error>(trace(map, "nothing")).message, "neither"), "something unknown was found");
    need(has(std::get<Error>(trace(map, "dist/main.js:99:1")).message, "added this line"), "a line of the build was found");
}

constexpr const char* sceneManifest = R"({"format":2,"id":"0123456789abcdef0123456789abcdef","name":"Scenes",%s"limits":{"scriptStackKiB":2048},
"scenes":[{"id":"00000000000000000000000000000001","path":"Scenes/main.json"},{"id":"00000000000000000000000000000002","path":"Scenes/other.json"}],
"assets":[{"id":"000000000000000000000000000000a1","path":"Art/box.gltf"},{"id":"000000000000000000000000000000a2","content":"tower"},{"id":"000000000000000000000000000000a3","path":"Art/unused.gltf"}]})";
constexpr const char* triangle = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"tri"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
std::string sceneText(const std::string& id, const std::string& objects) {
    return R"({"version":2,"revision":0,"sceneId":")" + id + R"(","objects":[)" + objects + "]}";
}
std::string object(char id, const std::string& asset) {
    return R"({"id":"000000000000000000000000000000b)" + std::string(1, id) + R"(","name":"Thing","parent":null,"components":{"engine.Transform3D":{"version":1,"data":{}},"engine.Visual":{"version":1,"data":{"asset":")" + asset + R"("}}}})";
}

void scenes(bool script) {
    Folder f("scenes"), cache("scenes-cache");
    std::string text = sceneManifest;
    text.replace(text.find("%s"), 2, script ? "\"entry\":\"dist/main.js\"," : "");
    f.write("project.haniya", text);
    f.write("Art/box.gltf", triangle);
    f.write("Art/unused.gltf", triangle);
    f.write("Scenes/main.json", sceneText("00000000000000000000000000000001", object('1', "000000000000000000000000000000a1") + (script ? "," + object('2', "000000000000000000000000000000a2") : "")));
    f.write("Scenes/other.json", sceneText("00000000000000000000000000000002", ""));
    if (script) f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\ndefineAsset(\"tower\", () => gen.box({ width: 2 }));\n");
    const auto report = release(f, cache);
    const auto folder = report.released->folder;
    const Game before(f.path), after(folder);
    need(before.content() == after.content(), "content differs:\n" + before.content() + "but the release has\n" + after.content());
    need(after.work().generators[0] == 0 && after.work().evaluated[0] == 0, "the release made static content");
    need(before.session->world().size() == after.session->world().size(), "the release has other entities");
    need(!fs::exists(folder / "Art") && !fs::exists(folder / "Scenes"), "files were packed that are among the content");
    need(report.released->scenes == std::vector<std::string>{"main", "other"} || report.released->scenes == std::vector<std::string>{"other", "main"}, "a scene is missing");
    if (script) need(!has(all(folder), "gen.box"), "a generator is in the release");
    const auto found = Json::parse(take(trace(readFile(report.released->map), "000000000000000000000000000000b1/tri")));
    need(found.at("asset") == "file:Art/box.gltf" && found.at("scene") == "Scenes/main.json" && found.at("name") == "Thing", "an object leads to " + found.dump());
}

// A place written with loops and groups: the release loads its objects and has no code that placed them.
void maps() {
    Folder f("maps"), cache("maps-cache");
    std::string text = sceneManifest;
    text.replace(text.find("%s"), 2, "\"entry\":\"dist/main.js\",");
    f.write("project.haniya", text);
    f.write("Art/box.gltf", triangle);
    f.write("Scenes/other.json", sceneText("00000000000000000000000000000002", ""));
    const auto town = runtime::mapObject("town").text();
    auto scene = sceneText("00000000000000000000000000000001", "");
    scene.insert(scene.size() - 1, R"(,"overrides":{"version":1,"extractions":[],"edits":[{"generator":")" + town + R"(","segments":["row","house2"],"field":"translation",
"base":{"type":"vec3","value":[0,0,0]},"edited":{"type":"vec3","value":[7,0,7]},"pinned":false},{"generator":")" + town + R"(","segments":["row","house1"],"field":"material",
"base":{"type":"string","value":"brick"},"edited":{"type":"string","value":"plaster"},"pinned":false}]})");
    f.write("Scenes/main.json", scene);
    f.write("dist/layout.js", "export const spacing = (i) => i * 3; // spaced out\n");
    f.write("dist/main.js", R"(import { asset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry, MeshInstance, Transform } from "@haniya/engine";
import { spacing } from "./layout.js";
const Health = defineComponent("Health", { points: f32(5) });
const stripes = gen.image({ width: 2, height: 1, pixels: new Uint8Array([255, 0, 0, 255, 0, 255, 0, 255]) });
const brick = defineMaterial("brick", { shader: "wall", uniforms: { uGrime: 0.5 }, baseTexture: stripes, params: [1, 2, 3, 4] });
defineMaterial("plaster", (g) => ({ roughness: 0.25 }));
const town = defineScene("town", (scene) => {
  const row = scene.add("row");
  for (let i = 0; i < 4; ++i) row.add(`house${i}`, { mesh: geometry.box({ width: 2 }), material: brick, position: [spacing(i), 0, 0] }).with(Health, { points: i });
  scene.add("import", { model: asset.model("Art/box.gltf") });
});
defineSystem({ name: "s", reads: [Health], writes: [MeshInstance], run(ctx) {
  if (ctx.tick > 0) return;
  console.log(ctx.get(ctx.sceneObject(town, "row/house3"), Health).points, ctx.sceneObject("town", "row/house2") !== undefined);
  for (let i = 0; i < 3; ++i) { const e = ctx.spawn(); ctx.add(e, Transform, { position: [i, 9, 0] }); ctx.add(e, MeshInstance, { mesh: ctx.mesh("town/row/house0.mesh"), material: ctx.material(brick) }); }
} });
)");
    const auto report = release(f, cache);
    const auto code = same(f, report);
    need(!has(code, "defineScene") && !has(code, "spacing") && !has(code, "defineMaterial") && !fs::exists(report.released->folder / "dist/layout.js"), "code of the scene is in the release:\n" + code);
    Game game(report.released->folder);
    auto& s = *game.session;
    const auto at = [&](const std::string& member) { return take(s.world().worldTransform(s.sceneEntity("town", member).value())).origin; };
    need(at("row/house3").x == 9 && at("row/house2").x == 7 && at("row/house2").z == 7, "the release has other places");
    const auto* material = s.resources().material(s.host().material("brick").value());
    need(material && material->shader == "wall" && material->uniforms.at("uGrime") == render::UniformValue::fromFloat(.5f) && material->baseTexture && material->params[3] == 4, "a material of a shader is not whole");
    need(s.world().find<render::MeshInstance>(*s.sceneEntity("town", "row/house1"))->materials[0] == s.host().material("plaster"), "the chosen material is not in the release");
    const auto& edits = report.released->edits;
    need(edits.size() == 2 && edits[0].state == runtime::EditState::State::Applied && edits[1].state == runtime::EditState::State::CodeChanged && has(edits[1].location, "main.js:9"),
         "the build says what differs from the code" + (edits.size() == 2 ? ": " + edits[1].location : ""));
    const auto json = Json::parse(reportJson(report)).at("released");
    need(json.at("byHand").at("applied") == 1 && json.at("byHand").at("differFromCode")[0].at("code") == Json::array({6, 0, 0}) && json.at("createdAtStartAndNeverChanged")[0].at("count") == 3,
         "the report has " + json.dump());
    const auto found = Json::parse(take(trace(readFile(report.released->map), town + "/row/house2")));
    need(found.at("asset") == "town" && has(found.at("source").get<std::string>(), "main.js:9"), "an object of a scene leads to " + found.dump());
    // A changed line moves what is below it, and the places with it. The game that runs reads from its release, which has to end first.
    game.session.reset();
    f.write("dist/main.js", "// moved\n" + readFile(f.path / "dist/main.js"));
    need(has(release(f, cache).released->edits[1].location, "main.js:10"), "places in the source are out of date");
}

void folders() {
    Folder f("folders"), cache("folders-cache");
    f.write("project.haniya", manifest);
    f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\ndefineAsset(\"a\", gen.box());\n");
    f.write("out/game/mine.txt", "keep");
    const auto e = failure(f, cache);
    need(has(e.message, "is not empty") && readFile(f.path / "out/game/mine.txt") == "keep", "a folder of somebody else was replaced");
    fs::remove(f.path / "out/game/mine.txt");
    const auto report = release(f, cache);
    std::ofstream(report.released->folder / "built/content.bin", std::ios::binary | std::ios::app) << "x";
    const auto broken = runtime::Session::open(report.released->folder, 1);
    need(has(std::get<Error>(broken).message, "build the project again"), "damaged content was accepted");
    // Files that only running code asks for are named by the project.
    std::string text = manifest;
    text.insert(text.size() - 1, R"(,"build":{"include":["Data"]})");
    f.write("project.haniya", text);
    f.write("Data/levels/one.txt", "1");
    need(readFile(release(f, cache).released->folder / "Data/levels/one.txt") == "1", "build.include was not packed");
}

// Whatever goes wrong, the earlier release is there afterwards, and the next build works.
void replaces() {
    Folder f("replaces"), cache("replaces-cache");
    f.write("project.haniya", manifest);
    const auto version = [&](const std::string& text) { f.write("dist/main.js", "import { defineAsset, gen } from \"@haniya/engine\";\ndefineAsset(\"a\", gen.box());\n" + text); };
    const auto made = [&](const Report& report, const std::string& what) {
        need(!report.error, what + ": " + (report.error ? report.error->path + ": " + report.error->message : ""));
        std::size_t entries = 0;
        for (const auto& entry : fs::directory_iterator(f.path / "out")) (void)entry, ++entries;
        need(entries == 2, what + ": something else than the release and its map is left");
        return all(f.path / "out/game") + readFile(f.path / "out/game.map.json");
    };
    const auto now = [&] { return all(f.path / "out/game") + readFile(f.path / "out/game.map.json"); };
    version("console.log(1);\n");
    const auto first = made(build(f, cache), "the first release");
    need(made(build(f, cache, "out/game/"), "with a slash") == first, "a slash at the end makes another release");
    need(made(build(f, cache, (fs::path("out/game") / "").string()), "with a separator") == first, "a separator at the end makes another release");

    const auto fails = [&](const Report& report, const std::string& what) {
        need(report.error.has_value(), what + " does not fail");
        need(now() == first, what + " damaged the earlier release");
        need(Json::parse(reportJson(report)).at("error").is_object(), what + " gives no error");
        (void)Game(f.path / "out/game");
        return *report.error;
    };
    version("console.log(2;\n");
    fails(build(f, cache), "a syntax error");
    version("console.log(2);\n");
    fails(build(f, cache, "out/game", "out/game/map.json"), "a map in the release");
    fs::create_directories(f.path / "maps/full/folder");
    fails(build(f, cache, "out/game", "maps/full"), "a map that can't be written");
#ifdef _WIN32
    {
        std::ifstream held(f.path / "out/game/project.haniya");
        const auto e = fails(build(f, cache), "a file in use");
        need(has(e.path, "out/game") && has(e.message, "(error "), "the reason is missing: " + e.path + ": " + e.message);
        need(Json(e.message).dump().size() > 0, "the reason is not UTF-8");
    }
#endif
    const auto second = made(build(f, cache), "after the failures");
    need(second != first, "the next build changed nothing");
    // Killed between putting the old one away and the new one in its place.
    fs::rename(f.path / "out/game", f.path / "out/game.haniya-previous");
    need(made(build(f, cache), "after a killed build") == second, "a killed build changed the release");
}

// Not a test: releases a project from outside.
int outside(char** argv) {
    BuildOptions options;
    options.cache = argv[2];
    options.out = argv[3];
    const auto report = take(cook::build(argv[1], {}, options));
    std::cout << reportJson(report) << "\n";
    return report.error ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc == 4) return outside(argv);
    strips();
    mixtures();
    kits();
    circles();
    shared();
    audit();
    traces();
    scenes(false);
    scenes(true);
    maps();
    folders();
    replaces();
    std::cout << "releases ok\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
