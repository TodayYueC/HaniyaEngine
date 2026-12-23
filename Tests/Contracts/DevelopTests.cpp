// What scripts have for development: debug lines, measured parts, system times, tests and looking between steps.
#include <haniya/script/Host.hpp>
#include <haniya/world/Replay.hpp>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace haniya;

void check(bool cond, const std::string& msg) {
    if (!cond) throw std::runtime_error("DevelopTests failed: " + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void ok(const world::Status& s) {
    if (s) throw std::runtime_error(s->path + ": " + s->message);
}

struct Game {
    world::World world;
    world::Simulation sim{world};
    std::unique_ptr<script::Host> host;
    explicit Game(const std::string& code, script::Services services = {}, const std::string& test = "") {
        std::vector<script::Source> modules{{"main.js", "import { defineSystem, defineComponent, defineTest, i32 } from \"@haniya/engine\";\n" + code}};
        if (!test.empty()) modules.push_back({"a.test.js", "import { defineTest } from \"@haniya/engine\";\n" + test});
        ok(world::installOrigins(world));
        host = ok(script::Host::load(sim, std::move(modules), "main.js", {}, std::move(services)));
        ok(sim.start());
    }
    std::string failure() {
        auto r = sim.step();
        auto* e = std::get_if<world::Error>(&r);
        return e ? e->path + ": " + e->message : "";
    }
};

std::string system(const std::string& body) { return "defineSystem({ name: \"s\", run(ctx) { " + body + " } });"; }

void testLines() {
    std::vector<script::DebugLine> drawn;
    script::Services services;
    services.debugLines = [&](std::span<const script::DebugLine> lines) { drawn.insert(drawn.end(), lines.begin(), lines.end()); };
    const auto count = [&](const std::string& body) {
        drawn.clear();
        Game game(system(body), services);
        ok(game.sim.step());
        return drawn.size();
    };
    check(count("ctx.debug.line([0, 0, 0], [1, 2, 3], { color: [1, 0, 0], seconds: 2 }); ctx.metric(\"on\", ctx.debug.enabled ? 1 : 0);") == 1, "a line");
    check(drawn[0].to.y == 2 && drawn[0].color.g == 0 && drawn[0].color.a == 1 && drawn[0].seconds == 2, "as it was asked");
    check(count("ctx.debug.box([0, 0, 0], [2, 4, 6]);") == 12, "twelve edges");
    for (const auto& l : drawn) {
        check(std::abs(l.from.x) == 1 && std::abs(l.from.y) == 2 && std::abs(l.from.z) == 3, "at the corners");
        const auto d = l.to - l.from;
        check((d.x == 2) + (d.y == 4) + (d.z == 6) == 1 && (d.x != 0) + (d.y != 0) + (d.z != 0) == 1, "along one axis each");
    }
    check(count("ctx.debug.path([[0, 0, 0], [1, 0, 0], [1, 1, 0]]);") == 2 && count("ctx.debug.path([[0, 0, 0], [1, 0, 0], [1, 1, 0]], { closed: true });") == 3, "a path");
    check(count("ctx.debug.arrow([0, 0, 0], [0, 5, 0]); ctx.debug.arrow([1, 1, 1], [1, 1, 1]);") == 6, "arrows, one without length");
    check(count("ctx.debug.sphere([1, 0, 0], 2); ctx.debug.axes([0, 0, 0]);") == 99, "three circles and three axes");
    check(drawn[96].color.r == 1 && drawn[97].to.y == 1 && drawn[98].color.b == 1, "x red, y green, z blue");
    Game wrong(system("ctx.debug.line([0, 0], [1, 2, 3]);"), services);
    check(wrong.failure().find("debug.line") != std::string::npos, "a wrong call says so");

    // Without anyone to draw them the calls end before looking at what they were given.
    Game off(system("ctx.metric(\"on\", ctx.debug.enabled ? 1 : 0); ctx.debug.line(\"nonsense\"); ctx.debug.box();"));
    check(off.failure().empty() && off.host->metrics().at("on") == 0, "nothing happens in a released game");
}

void testTimes() {
    std::map<std::string, double> parts, systems;
    script::Services services;
    services.partTime = [&](std::string_view system, std::string_view part, double ms) { parts[std::string(system) + "/" + std::string(part)] += ms; };
    const std::string code = R"(defineSystem({ name: "slow", run(ctx) {
  let n = 0; const got = ctx.measure("loop", () => { for (let i = 0; i < 200000; i++) n += i; return 7; }); ctx.metric("got", got);
} });
defineSystem({ name: "quick", after: ["slow"], run() {} });)";
    Game game(code, services);
    game.sim.timeSystems([&](const world::System& s, double ms) { systems[s.name] += ms; });
    ok(game.sim.step());
    check(systems.size() == 2 && systems.at("slow") > systems.at("quick") * 10, "each system's time");
    check(parts.size() == 1 && parts.at("slow/loop") > 0 && parts.at("slow/loop") <= systems.at("slow"), "a part is inside its system");
    check(game.host->metrics().at("got") == 7, "measure returns what its function returned");
    systems.clear();
    game.sim.timeSystems({});
    ok(game.sim.step());
    check(systems.empty(), "off again");
    const auto described = game.host->systems();
    check(described.size() == 2 && described[0].location.starts_with("main.js:2:"), "where a system was defined");

    Game thrown(system("ctx.measure(\"x\", () => { throw new Error(\"inside\"); });"), services);
    check(thrown.failure().find("inside") != std::string::npos, "an error passes through");
    Game plain(code);
    ok(plain.sim.step());
    check(plain.host->metrics().at("got") == 7, "without a profiler the function just runs");
}

void testTests() {
    const std::string game = "const H = defineComponent(\"H\", { n: i32(4) }); export { H };"
                             "defineSystem({ name: \"s\", writes: [H], run(ctx) { if (ctx.tick === 0n) ctx.add(ctx.spawn({ member: \"h\" }), H, {}); } });";
    const std::string tests = "import { H } from \"./main.js\";\n"
                              "defineTest(\"one\", function* (t) { yield 1; t.check(t.find(\"h\"), H, { n: 5 }); });\n"
                              "defineTest(\"two\", function* (t) { yield; const e = t.find(\"h\"); t.near(t.get(e, H).n, 4.0, 0); });\n"
                              "defineTest(\"three\", function* (t) { yield; t.ctx.set(t.find(\"h\"), H, { n: 9 }); });";
    // A module of tests is left out unless someone runs tests, even if it is broken.
    Game without(game, {}, "this is not JavaScript");
    check(without.host->tests().empty(), "no tests in a normal game");

    script::Services services;
    services.tests = true;
    Game g(game, services, tests);
    const auto list = g.host->tests();
    check(list.size() == 3 && list[0].name == "one" && list[0].location.starts_with("a.test.js:3:"), "names and places");
    const auto run = [&](std::size_t i) {
        auto first = ok(g.host->resumeTest(i, "null", true));
        check(first.find("\"steps\":1") != std::string::npos, "asks for a step, not " + first);
        return g.host->resumeTest(i);
    };
    {
        auto first = ok(g.host->resumeTest(0, "null", true));
        ok(g.sim.step());
    }
    const auto failed = ok(g.host->resumeTest(0));
    for (const char* part : {"\"what\":\"H.n\"", "\"expected\":5", "\"actual\":4", "a.test.js:3:", "\\\"h\\\""})
        check(failed.find(part) != std::string::npos, std::string("a failure names ") + part + ", not " + failed);
    const auto second = ok(run(1));
    check(second.find("done") != std::string::npos, "passes: " + second);
    auto third = run(2);
    auto* e = std::get_if<base::Error>(&third);
    check(e && e->message.find("change") != std::string::npos, std::string("a test cannot change the world: ") + (e ? e->path + ": " + e->message : std::get<0>(third)));
    ok(g.sim.step());  // And the refusal leaves the game as it was.
}

void testSources() {
    // What esbuild writes for "const a: number = 1;\\n\\ntype T = string;\\nexport function go(): T {\\n    throw new Error(\"x\");\\n}".
    const std::string js = "const a = 1;\nexport function go() {\n  throw new Error(\"x\");\n}\n";
    const std::string map = R"({"version":3,"sources":["../src/a.ts"],"mappings":"AAAA,MAAM,IAAY;AAGX,gBAAS,KAAQ;AACpB,QAAM,IAAI,MAAM,GAAG;AACvB;","names":[]})";
    const auto start = [&](std::string given) {
        world::World world;
        world::Simulation sim{world};
        ok(world::installOrigins(world));
        auto host = script::Host::load(sim, {{"dist/main.js", "import { defineSystem } from \"@haniya/engine\"; import { go } from \"./a.js\"; defineSystem({ name: \"s\", run() { go(); } });"},
                                             {"dist/a.js", js, std::move(given)}});
        if (auto* e = std::get_if<world::Error>(&host)) return e->path + ": " + e->message;
        ok(sim.start());
        auto r = sim.step();
        auto* e = std::get_if<world::Error>(&r);
        check(e, "the step fails");
        return e->path + ": " + e->message;
    };
    check(start("").find("dist/a.js:3:") != std::string::npos, "without a map the module is named");
    const auto mapped = start(map);
    check(mapped.find("src/a.ts:5:") != std::string::npos && mapped.find("a.js") == std::string::npos, "with one, the TypeScript: " + mapped);
    for (const char* bad : {"{", "[]", R"({"version":3,"sources":["a.ts"],"mappings":"A!AA"})", R"({"version":3,"sources":["a.ts"],"mappings":"AZAA"})", R"({"version":3,"sources":[1],"mappings":""})"})
        check(start(bad).starts_with("dist/a.js.map: "), std::string("a damaged map is refused: ") + bad);
}
}  // namespace

int main() {
    try {
        testLines();
        testTimes();
        testTests();
        testSources();
        std::cout << "DevelopTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
