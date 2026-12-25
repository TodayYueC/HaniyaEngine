// What a game asks of the world outside it: files of the player, and the state of the world to put into them.
#include "GameUnderTest.hpp"
#include <iostream>
#include <random>

void testTasks(const std::filesystem::path& tmp);  // TaskTests.cpp

namespace {
using namespace haniya;
using namespace haniya::test;

const char* files = R"js(import { defineSystem } from "@haniya/engine";
const asked = {}, seen = new Set();
defineSystem({ name: "files", run(ctx) {
  if (ctx.tick === 1n) {
    asked.nothing = ctx.files.readText("saves/one.json");
    asked.empty = ctx.files.list();
    asked.write = ctx.files.write("saves/one.json", JSON.stringify({ name: "Zoë 冒险" }));
    asked.text = ctx.files.readText("saves/one.json");
    asked.bytes = ctx.files.write("saves/two.bin", new Uint16Array([1, 2, 65535]).subarray(1));
    asked.back = ctx.files.read("saves/two.bin");
    asked.list = ctx.files.list("saves");
    asked.none = ctx.files.write("empty", "");
    asked.nil = ctx.files.readText("empty");
    asked.under = ctx.files.write("saves/one.json/more", "x");
    const states = Object.values(asked).map((p) => p.state);
    if (states.some((s) => s !== "waiting")) throw new Error("answers come later");
    for (const path of ["", "../x", "/x", "a/../../x", "a//b", "C:/x", "a\\b", "a/", ".", "con", "saves/NUL.txt", "a.", "a?", "x\n"])
      try { ctx.files.write(path, "x"); console.log("ACCEPTED " + path); } catch (e) { if (!/files\.write|path/.test(e.message + e.__haniyaPath)) console.log(e.message); }
    try { ctx.files.write("x", { a: 1 }); console.log("ACCEPTED an object"); } catch (e) { console.log(e.message); }
  }
  if (ctx.tick === 3n) { asked.gone = ctx.files.remove("saves"); asked.twice = ctx.files.remove("saves"); asked.never = ctx.files.read("saves/one.json"); asked.never.cancel(); }
  for (const [name, p] of Object.entries(asked)) if (p.state !== "waiting" && !seen.has(name)) {
    seen.add(name);
    const shown = p.state === "done" ? (p.value instanceof Uint8Array ? [...p.value].join() : JSON.stringify(p.value)) : p.error.code + ": " + p.error.message;
    console.log(`${ctx.tick} ${name} ${p.state} ${shown}`);
  }
} });
)js";

void testFiles(const fs::path& tmp) {
    const auto user = tmp / "user";
    Game game(tmp / "files", files, user);
    check(!game.session->recordStart(), "records");
    const auto log = game.log(6);
    check(log.find("ACCEPTED") == log.npos, log);
    expect(log, "use JSON.stringify for objects");
    expect(log, "nothing failed missing: saves/one.json");
    expect(log, "empty done []");
    expect(log, "text done \"{\\\"name\\\":\\\"Zoë 冒险\\\"}\"");
    expect(log, "back done 2,0,255,255");
    expect(log, "\"folder\":false");
    expect(log, "nil done \"\"");
    expect(log, "under failed");
    expect(log, "gone done undefined");
    expect(log, "twice failed missing");
    expect(log, "never failed cancelled");
    check(!fs::exists(user / "saves") && fs::exists(user / "empty"), "removed");

    // A replay answers from the recording and leaves the files alone.
    fs::remove_all(user);
    const auto recording = ok(game.session->recordFinish());
    const auto report = ok(game.session->verifyReplay(ok(world::decode(world::encode(recording)))));
    check(report.matches() && !report.rebound(), "a replay gives the same");
    check(!fs::exists(user), "and writes nothing");
}

// Every version of the game reads what the first one wrote.
std::string saga(int version, const std::string& body) {
    return R"js(import { defineAsset, defineComponent, defineScene, defineSystem, entity, f32, gen, MeshInstance, str, Transform } from "@haniya/engine";
defineAsset("cube", () => gen.box({ width: 1, height: 1, depth: 1 }));
defineAsset("ball", () => gen.box({ width: 2, height: 1, depth: 1 }));
const town = defineScene("town", (scene) => {
  scene.add("chest", { position: [1, 0, 0] });
  scene.add("gate", { position: [2, 0, 0] });
  scene.add("post");
});
const Unit = defineComponent("Unit", { )js" + std::string(version == 1 ? "hp: f32(10)" : "health: f32(10), armour: f32(1)") + R"js(, name: str(""), foe: entity(), home: entity() });
const Loose = defineComponent("Loose", { n: f32() });
const kept = [Transform, MeshInstance, Unit];
const show = (ctx) => {
  ctx.query([Unit], (batch) => {
    for (const e of batch.entities) {
      const u = ctx.get(e, Unit), t = ctx.get(e, Transform), m = ctx.get(e, MeshInstance), parent = ctx.parent(e);
      const name = (id) => id === 0n || id === null ? "nobody" : ctx.has(id, Unit) ? ctx.get(id, Unit).name : id === ctx.sceneObject(town, "gate") ? "the gate" : "?";
      console.log(`${u.name} ${JSON.stringify({ ...u, name: undefined, foe: undefined, home: undefined })} at ${t.position} foe ${name(u.foe)} home ${name(u.home)} under ${name(parent)} mesh ${m ? (m.mesh === ctx.mesh("ball") ? "ball" : m.mesh === ctx.mesh("cube") ? "cube" : "?") : "none"} ${m ? m.tint : ""}`);
    }
  });
};
let load, dice = "";
defineSystem({ name: "saga", reads: kept, writes: [Unit], run(ctx) {
)js" + body + "\n} });\n";
}

// What the scene placed hangs on something made by the game when it is saved, and those two have changed places since.
void testParents(const fs::path& tmp) {
    Game game(tmp / "parents", R"js(import { defineComponent, defineScene, defineSystem, f32, Pose, Transform } from "@haniya/engine";
defineScene("main", (scene) => { scene.add("sword"); scene.add("shield"); });
const Kept = defineComponent("Kept", { n: f32() });
let saved, hand;
defineSystem({ name: "all", reads: [], writes: [Transform, Kept, Pose], run(ctx) {
  const sword = ctx.sceneObject("main", "sword"), shield = ctx.sceneObject("main", "shield");
  const under = (e) => { const p = ctx.parent(e); return p === null ? "nothing" : p === sword ? "sword" : p === shield ? "shield" : ctx.has(p, Kept) ? "hand " + ctx.get(p, Kept).n : "scene"; };
  if (ctx.tick === 1n) {
    hand = ctx.spawn();
    ctx.add(hand, Transform); ctx.add(hand, Kept, { n: 1 }); ctx.add(hand, Pose, { joints: new Float32Array(12).fill(0.5), morphs: [0.25] });
    ctx.add(sword, Kept); ctx.add(shield, Kept);
    ctx.setParent(shield, sword); ctx.setParent(sword, hand);
  }
  if (ctx.tick === 2n) {
    saved = JSON.stringify(ctx.capture([Kept], [Transform, Kept, Pose]));
    ctx.setParent(sword, null); ctx.setParent(shield, null);
  }
  if (ctx.tick === 3n) {
    const other = ctx.spawn();
    ctx.add(other, Transform); ctx.add(other, Kept, { n: 2 });
    ctx.setParent(shield, other); ctx.setParent(sword, shield);
  }
  if (ctx.tick === 4n) console.log("before " + under(sword) + ", " + under(shield)), console.log("lost [" + ctx.restore(JSON.parse(saved), { replace: [Kept] }).lost + "]");
  if (ctx.tick === 5n) {
    ctx.query([Pose], ({ entities }) => { for (const e of entities) console.log("pose " + [...ctx.get(e, Pose).joints].join() + " " + ctx.get(e, Pose).morphs); });
    let count = 0;
    ctx.query([Kept], (q) => { count += q.count; });
    console.log("after " + under(sword) + ", " + under(shield) + ", " + count);
  }
} });
)js", tmp / "saves");
    const auto log = game.log(7);
    expect(log, "before shield, hand 2");
    expect(log, "lost []");
    expect(log, "after hand 1, sword, 3");
    expect(log, "pose 0.5,0.5,0.5,0.5,0.5,0.5,0.5,0.5,0.5,0.5,0.5,0.5 0.25");
}

void testState(const fs::path& tmp) {
    const auto user = tmp / "saves";
    Game first(tmp / "saga1", saga(1, R"js(
  if (ctx.tick === 1n) {
    const chest = ctx.sceneObject(town, "chest");
    ctx.add(chest, Unit, { name: "chest", hp: 3 });
    const hero = ctx.spawn({ member: "hero" }), bird = ctx.spawn(), spark = ctx.spawn();
    ctx.add(hero, Transform, { position: [5, 1, 0.1] });
    ctx.add(hero, MeshInstance, { mesh: ctx.mesh("ball"), tint: [1, 0.5, 0.25, 1] });
    ctx.add(bird, Transform, { position: [0, 2, 0] });
    ctx.add(bird, Unit, { name: "bird", foe: hero, home: ctx.sceneObject(town, "gate") });
    ctx.setParent(bird, hero);
    ctx.add(spark, Transform);
    ctx.add(hero, Unit, { name: "hero", hp: 42.5, foe: spark });
    for (let i = 0; i < 5; ++i) ctx.random("dice");
  }
  if (ctx.tick === 3n) {
    const state = ctx.capture([Unit], kept, { random: true });
    console.log("lost " + state.lost.join("|"));
    ctx.files.write("save.json", JSON.stringify({ version: 1, state }));
    show(ctx);
    for (let i = 0; i < 3; ++i) dice += ctx.random("dice") + " ";
    console.log("dice " + dice);
  })js"), user);
    auto log = first.log(5);
    expect(log, "lost entities[2].Unit.foe is an entity that is not captured");
    const auto dice = log.substr(log.find("dice "));

    const char* loading = R"js(
  if (ctx.tick === 1n) {
    load = ctx.files.readText("save.json");
    const stray = ctx.spawn(), below = ctx.spawn();
    ctx.add(stray, Unit, { name: "stray" }); ctx.add(stray, Transform);
    ctx.add(below, Unit, { name: "below" }); ctx.add(below, Transform); ctx.setParent(below, stray);
    ctx.add(ctx.sceneObject(town, "chest"), Loose);
    ctx.add(ctx.sceneObject(town, "chest"), Unit, { name: "old" });
    ctx.add(ctx.sceneObject(town, "post"), Unit, { name: "post" });
  }
  if (load?.state === "done") {
    const save = JSON.parse(load.value);
    load = undefined;
    if (UPGRADE) for (const { components: { Unit: u } } of save.state.entities) { u.health = u.hp; u.armour = 7; delete u.hp; }
    const back = ctx.restore(save.state, { replace: [Unit] });
    console.log("back " + back.entities.length + " " + back.lost);
  }
  if (ctx.tick === 4n) {
    show(ctx);
    console.log("post " + ctx.sceneObject(town, "post") + " loose " + ctx.has(ctx.sceneObject(town, "chest"), Loose));
    for (let i = 0; i < 3; ++i) dice += ctx.random("dice") + " ";
    console.log("dice " + dice);
  })js";
    const auto with = [&](std::string_view upgrade) {
        std::string body = loading;
        body.replace(body.find("UPGRADE"), 7, upgrade);
        return saga(2, "if (ctx.tick < 0n) ctx.has(0n, Loose);" + body);
    };
    auto code = with("true");
    code.replace(code.find("reads: kept"), 11, "reads: [...kept, Loose]");
    Game second(tmp / "saga2", code, user);
    check(!second.session->recordStart(), "records");
    log = second.log(6);
    expect(log, "back 3 \n");
    expect(log, R"(chest {"armour":7,"health":3} at 1,0,0 foe nobody home nobody under ? mesh none)");
    expect(log, "post undefined");
    expect(log, R"(hero {"armour":7,"health":42.5} at 5,1,0.10000000149011612 foe nobody home nobody under nobody mesh ball 1,0.5,0.25,1)");
    expect(log, R"(bird {"armour":7,"health":10} at 0,2,0 foe hero home the gate under hero mesh none)");
    check(log.find("stray") == log.npos && log.find("below") == log.npos, "others are gone");
    expect(log, "loose true");
    expect(log, dice.substr(0, dice.find('\n')));
    const auto report = ok(second.session->verifyReplay(ok(second.session->recordFinish())));
    check(report.matches(), "loading a game replays");

    // A state that does not fit is refused with the reason, before anything changes.
    code = with("false");
    code.replace(code.find("reads: kept"), 11, "reads: [...kept, Loose]");
    Game third(tmp / "saga3", code, user);
    try {
        (void)third.log(6);
        check(false, "refused");
    } catch (const std::exception& e) {
        expect(e.what(), "Unit.hp: the component has no such field now");
    }
}

void testReplaceFile(const fs::path& tmp) {
    const auto file = tmp / base::pathOf("ordner/冒险.txt");
    const std::string one = "first", two = "second";
    const auto bytes = [](const std::string& s) { return std::span(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); };
    check(!runtime::replaceFile(file, bytes(one)) && get(file) == one, "written");
    check(!runtime::replaceFile(file, bytes(two)) && get(file) == two, "replaced");
    // The place of the new file is taken by a folder, as if the disk refused it.
    fs::create_directories(tmp / base::pathOf("ordner/冒险.txt.new/x"));
    const auto failed = runtime::replaceFile(file, bytes(one));
    check(failed && !failed->message.empty() && get(file) == two, "a failure keeps the old file");

    std::error_code ec;
    fs::remove_all(tmp / base::pathOf("ordner/冒险.txt.new"));
    if (fs::is_character_file("/dev/full")) {  // Takes nothing, as a full disk.
        fs::create_symlink("/dev/full", tmp / base::pathOf("ordner/冒险.txt.new"));
        const auto full = runtime::replaceFile(file, bytes(one));
        check(full && full->code == "full" && get(file) == two, "a full disk keeps the old file");
    } else {
        std::cout << "a full disk: there is no /dev/full here, not tested\n";
    }
    put(tmp / "secret/key", "k");
    fs::create_directories(tmp / "home");
    fs::create_directory_symlink(tmp / "secret", tmp / "home/link", ec);
    if (ec) {
        std::cout << "links: not allowed here, not tested\n";
        return;
    }
    runtime::UserFiles user(tmp / "home");
    user.ask({1, script::FileRequest::Kind::Read, "link/key", {}});
    user.ask({2, script::FileRequest::Kind::Write, "link/more", {1}});
    user.finish();
    for (const auto& a : user.take()) check(a.kind == script::Arrival::Kind::Failed && a.code == "denied", "links lead nowhere else");
    check(!fs::exists(tmp / "secret/more"), "nothing outside is written");
}

// What the game was started with, its last step, and what it prints.
void testLaunch(const fs::path& tmp) {
    std::vector<std::string> printed;
    {
        Game game(tmp / "launch", R"js(import { defineSystem } from "@haniya/engine";
defineSystem({ name: "a", run(ctx) {
  const { launch, closing } = ctx.input;
  if (ctx.tick === 0n) console.log(launch.server, launch.arguments, { big: 12n, list: new Uint8Array([1, 2]) }, "x");
  if (closing) { ctx.files.write("last", "written"); console.error(new RangeError("the end")); }
} });)js", tmp / "launched", false, "", [&](runtime::HostCallbacks& c) {
            c.print = [&](std::string_view level, std::string_view line) { printed.push_back(std::string(level) + " " + std::string(line)); };
        });
        check(!game.session->recordStart(), "records");
        auto input = game.session->input();
        input.system.server = true;
        input.system.arguments = {"--port", "7;=7", "名"};
        game.session->setInput(input);
        game.log(2);
        input.closing = true;
        game.session->setInput(input);
        game.log(1);
        const auto report = ok(game.session->verifyReplay(ok(game.session->recordFinish())));
        check(report.matches() && !report.rebound(), "the last step replays");
    }
    check(get(tmp / "launched/last") == "written", "the last step still writes");
    check(printed.size() == 2 && printed[0] == R"(log true ["--port","7;=7","名"] {"big":"12n","list":[1,2]} x)", "values are shown: " + printed.at(0));
    check(printed[1].starts_with("error RangeError: the end\n") && printed[1].find("dist/main.js:5:") != std::string::npos, "errors say where: " + printed[1]);
}

// What was asked for is carried out although the game ends.
void testEnding(const fs::path& tmp) {
    {
        runtime::UserFiles user(tmp / "end");
        for (std::uint64_t i = 1; i <= 50; ++i) user.ask({i, script::FileRequest::Kind::Write, "f" + std::to_string(i), script::Bytes(100000, std::uint8_t(i))});
    }
    check(fs::file_size(tmp / "end/f50") == 100000, "writes finish");
    runtime::UserFiles none{{}};
    none.ask({1, script::FileRequest::Kind::Write, "x", {}});
    none.finish();
    check(none.take().at(0).code == "unavailable", "without a folder");
}
}  // namespace

int main() {
    const auto tmp = fs::temp_directory_path() / ("haniya-outside-" + std::to_string(std::random_device{}()));
    int result = 0;
    try {
        testReplaceFile(tmp / "a");
        testLaunch(tmp);
        testEnding(tmp / "b");
        testFiles(tmp / "c");
        testState(tmp / "d");
        testParents(tmp / "p");
        testTasks(tmp / "e");
        std::cout << "OutsideTests passed\n";
    } catch (const std::exception& e) {
        std::cerr << "OutsideTests failed: " << e.what() << "\n";
        result = 1;
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    return result;
}
