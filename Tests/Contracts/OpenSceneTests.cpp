// Scenes inside of scenes, and scenes that a game opens, replaces and closes while it runs.
#include <haniya/runtime/Session.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace haniya;
using Json = nlohmann::json;
namespace fs = std::filesystem;

void check(bool cond, const std::string& what) {
    if (!cond) throw std::runtime_error(what);
}
std::string said(const base::Error& e) { return std::string(base::codeName(e.code)) + " " + e.path + ": " + e.message; }
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(said(*e));
    return std::get<T>(std::move(r));
}
void ok(const std::optional<base::Error>& e) { if (e) throw std::runtime_error(said(*e)); }
void put(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string id(char digit) { return std::string(32, digit); }

Json object(char key, const std::string& name, world::Vec3 at, char asset = 0, char parent = 0) {
    Json all{{"engine.Transform3D", {{"version", 1}, {"data", {{"translation", {at.x, at.y, at.z}}}}}}};
    if (asset) all["engine.Visual"] = {{"version", 1}, {"data", {{"asset", id(asset)}}}};
    return {{"id", id(key)}, {"name", name}, {"parent", parent ? Json(id(parent)) : Json()}, {"components", all}};
}
Json edit(char object, Json segments, const std::string& field, Json base, Json edited) {
    return {{"generator", id(object)}, {"segments", segments}, {"field", field}, {"base", {{"type", "vec3"}, {"value", base}}}, {"edited", {{"type", "vec3"}, {"value", edited}}}, {"pinned", false}};
}
void scene(const fs::path& root, const std::string& name, char key, std::vector<Json> objects, std::vector<Json> edits = {}) {
    Json out{{"version", 2}, {"sceneId", id(key)}, {"revision", 0}, {"objects", objects}};
    if (!edits.empty()) out["overrides"] = {{"version", 1}, {"edits", edits}, {"extractions", Json::array()}};
    put(root / ("Scenes/" + name + ".json"), out.dump());
}
Json project(const std::vector<std::pair<std::string, char>>& scenes, bool entry) {
    Json out{{"format", 2}, {"id", id('a')}, {"name", "Scenes"}, {"limits", {{"scriptStackKiB", 2048}}}, {"scenes", Json::array()}, {"assets", Json::array()}};
    if (entry) out["entry"] = "dist/main.js";
    for (const auto& [name, key] : scenes) out["scenes"].push_back({{"id", id(key)}, {"path", "Scenes/" + name + ".json"}});
    const auto asset = [&](char key, const char* kind, const char* value) { out["assets"].push_back({{"id", id(key)}, {kind, value}}); };
    asset('b', "path", "Models/post.obj"), asset('c', "content", "house"), asset('d', "content", "street"), asset('e', "content", "tower"), asset('f', "content", "yard");
    return out;
}
runtime::HostCallbacks quiet(std::vector<std::string>* warnings = nullptr) {
    runtime::HostCallbacks out;
    out.waitForRequests = true;  // What is asked for is there before the next step.
    out.warn = [warnings](const std::string& w) { if (warnings) warnings->push_back(w); };
    return out;
}
world::Vec3 placeOf(runtime::Session& s, const std::string& object, const std::string& member = {}) {
    const auto entity = s.sceneEntity(object, member);
    check(entity.has_value(), object + "/" + member + " is in the world");
    return ok(s.world().worldTransform(*entity)).origin;
}
bool near(world::Vec3 a, world::Vec3 b) { return length(a - b) < 1e-4f; }

const std::string post = "o post\nv 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n";
const std::string modules = R"js(import { defineAsset, defineComponent, defineScene, defineSystem, entity, f32, gen, Light, Mat4, Transform } from "@haniya/engine";
export const Door = defineComponent("Door", { width: f32(1), lamp: entity() });
export const yard = defineScene("yard", (s) => {
  const gate = s.add("gate", { mesh: gen.box({ width: 3, height: 1, depth: 1 }), position: [0, 0, 1] });
  const lamp = gate.add("lamp", { light: { kind: "point", range: 4, intensity: 2 }, position: [0, 3, 0] });
  gate.with(Door, { width: 3, lamp });
  s.add("home", { model: "house", position: [10, 0, 0] });
}, { place: false });
export const tower = defineScene("tower", (s) => {
  s.add("stone", { mesh: gen.sphere({ radius: 5, segments: 64, rings: 64 }) });
  s.add("yard", { model: yard, position: [0, 0, 100] });
}, { onDemand: true });
)js";

// house: a post and a lamp above it. street: two houses, one moved by hand inside. The start shows the street and one yard of the code.
void write(const fs::path& root, float lamp) {
    put(root / "Models/post.obj", post);
    scene(root, "house", '2', {object('1', "post", {1, 0, 0}, 'b'), object('2', "lamp", {0, lamp, 0}, 'b', '1'), object('3', "lamp", {0, 9, 0}, 'b', '1')});
    scene(root, "street", '3', {object('1', "left", {-5, 0, 0}, 'c'), object('2', "right", {5, 0, 0}, 'c')},
          {edit('2', {"post", "lamp"}, "translation", {0, 2, 0}, {0, 0, 7})});
    scene(root, "start", '1', {object('1', "town", {100, 0, 0}, 'd'), object('2', "yard", {0, 0, 50}, 'f')},
          {edit('1', {"left", "post"}, "translation", {1, 0, 0}, {2, 0, 0}), edit('2', {"home", "post", "lamp#2"}, "translation", {0, 9, 0}, {0, 8, 0})});
}

void nested(const fs::path& root) {
    write(root, 2);
    put(root / "project.haniya", project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true).dump());
    put(root / "dist/main.js", modules);
    std::vector<std::string> warnings;
    auto s = ok(runtime::Session::open(root, 1, quiet(&warnings)));
    check(near(placeOf(*s, "town", "left/post"), {97, 0, 0}), "a change in the outer scene");
    check(near(placeOf(*s, "town", "left/post/lamp"), {97, 2, 0}), "two scenes deep");
    check(near(placeOf(*s, "town", "right/post/lamp"), {106, 0, 7}), "a change in the scene between");
    check(near(placeOf(*s, "town", "right/post/lamp#2"), {106, 9, 0}), "the second of a name");
    check(near(placeOf(*s, "yard", "home/post/lamp#2"), {11, 8, 50}), "a scene file in a map of the code, changed from a scene file");
    check(near(placeOf(*s, "yard", "gate/lamp"), {0, 3, 51}), "a map of the code in a scene file");
    check(warnings.empty(), warnings.empty() ? "" : "no warnings, not " + warnings[0]);
    const auto* mesh = s->world().find<render::MeshInstance>(*s->sceneEntity("town", "left/post"));
    check(!mesh, "what an object stands for hangs below it");
    check(s->world().count<render::MeshInstance>() == 10, "three houses of three posts and a gate, not " + std::to_string(s->world().count<render::MeshInstance>()));

    // The scene that others show changes: all of them follow, except where somebody changed them.
    write(root, 4);
    ok(s->refreshScenes());
    check(near(placeOf(*s, "town", "left/post/lamp"), {97, 4, 0}), "what nobody changed follows");
    check(near(placeOf(*s, "town", "right/post/lamp"), {106, 0, 7}), "what somebody changed stays");
    check(near(placeOf(*s, "yard", "home/post/lamp"), {11, 4, 50}), "also in maps of the code");
    check(s->host().reloads() == 0, "no module was loaded again for it");
    check(warnings.size() == 1 && warnings[0].find("right/post/lamp") != std::string::npos && warnings[0].find("changed by hand") != std::string::npos,
          "the difference is reported once, not " + std::to_string(warnings.size()) + (warnings.empty() ? "" : ": " + warnings[0]));

    // Something wrong leaves everything as it is.
    put(root / "Scenes/house.json", "{");
    check(s->refreshScenes().has_value(), "a damaged file is reported");
    scene(root, "house", '2', {object('1', "post", {1, 0, 0}, 'd')});
    const auto circle = s->refreshScenes();
    check(circle && circle->message.find("a scene shows itself") != std::string::npos && circle->message.find("house -> street") != std::string::npos, circle ? said(*circle) : "a circle is reported");
    check(near(placeOf(*s, "town", "left/post/lamp"), {97, 4, 0}), "after an error the scene is as before");
    (void)ok(s->step());
}

void wrong(const fs::path& root) {
    write(root, 2);
    put(root / "dist/main.js", modules);
    const auto fails = [&](const Json& doc, const std::string& what) {
        put(root / "project.haniya", doc.dump());
        const auto r = runtime::Session::open(root);
        const auto* e = std::get_if<base::Error>(&r);
        check(e && said(*e).find(what) != std::string::npos, "expected " + what + ", not " + (e ? said(*e) : "success"));
    };
    auto doc = project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true);
    doc["scenes"][1]["name"] = "start";
    fails(doc, "two scenes are called start");
    doc["scenes"][1]["name"] = "yard";
    fails(doc, "the scene is called yard, and so is content at");
    doc["scenes"][1].erase("name");
    scene(root, "start", '1', {object('1', "town", {0, 0, 0}, 'e')});
    scene(root, "house", '2', {object('1', "again", {0, 0, 0}, 'f')});
    fails(doc, "a scene shows itself: ");
}

// What a game does, one step after the other. `at` runs what belongs to a step and says what it sees.
std::string game(const std::string& body) {
    return modules + R"js(
let step = 0;
const seen = [];
const say = (what) => { seen.push(what); console.log(what); };
const count = (ctx, component) => { let n = 0; ctx.query([component], (b) => { n += b.count; }); return n; };
let a, b, c, extra;
defineSystem({ name: "game", reads: [Light, Door, Transform], writes: [Transform], run(ctx) {
  ++step;
)js" + body + "\n} });\n";
}

void opening(const fs::path& root) {
    write(root, 2);
    put(root / "project.haniya", project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true).dump());
    put(root / "dist/main.js", game(R"js(
  if (step === 1) {
    say(ctx.scenes.all.map((s) => s.name + ":" + s.state + ":" + s.root).join());
    a = ctx.scenes.open("house", { position: [0, 0, -10], scale: 2 });
    b = ctx.scenes.open("tower", { replace: "all" });
    say(`${a.state} ${b.state} ${b.progress} ${b.object("stone")} ${ctx.sceneObject("town") !== undefined}`);
  }
  if (step === 2) {
    say(`${a.state} ${b.state} ${b.progress} ${ctx.scenes.all.length}`);
    c = ctx.scenes.open(yard);
  }
  if (step === 3) {
    say(`${b.state} ${b.progress} ${ctx.sceneObject("town")} ${ctx.scenes.all.map((s) => s.name).join()} ${ctx.scenes.all[0] === b}`);
    const lamp = b.object("yard/gate/lamp"), gate = b.object("yard/gate");
    say(`${ctx.has(lamp, Light)} ${ctx.get(gate, Door).lamp === lamp} ${b.object("yard/home/post/lamp#2") !== undefined} ${b.object("nobody")}`);
    say(`${c.state} ${ctx.get(c.object("gate"), Door).lamp === c.object("gate/lamp")} ${c.object("gate") !== gate}`);
    extra = ctx.spawn();
    ctx.setParent(extra, b.root);
    ctx.setParent(c.object("home"), null);
    a = [ctx.scenes.open("house", { parent: c.object("gate"), position: [1, 1, 1] }), ctx.scenes.open("house")];
  }
  if (step === 4) {
    const [x, y] = a;
    say(`${x.state} ${y.state} ${x.object("post") !== y.object("post")} ${ctx.sceneObject("post") === x.object("post")}`);
    const save = ctx.capture([y.object("post"), x.object("post")], ["core.Transform"]);
    say(save.entities.map((e) => e.object.slice(0, 2) + e.object.slice(32)).join());
    b.close();
    say(`${b.state} ${b.root} ${ctx.alive(extra)}`);
  }
  if (step === 5) {
    say(`${b.state} ${ctx.alive(extra)} ${ctx.scenes.all.map((s) => s.name).join()}`);
    ctx.destroy(c.object("gate"));
  }
  if (step === 6) say(`${a[0].state} ${a[1].state}`);  // The first hung on the gate.
  if (step === 7) { say(`${a[0].state} ${ctx.scenes.all.length}`); c.close(); }
  if (step === 8) say(`${c.state} ${c.object("home")}`);
)js"));
    auto s = ok(runtime::Session::open(root, 1, quiet()));
    ok(s->recordStart());
    const auto town = *s->sceneEntity("town");
    std::optional<world::EntityHandle> home;
    for (int i = 0; i < 8; ++i) {
        (void)ok(s->step());
        if (i == 0) check(s->world().alive(town), "the old scene stays until the new one is there");
        if (i == 1) check(!s->world().alive(town) && s->sceneEntity("tower", "stone"), "one goes in the step the other comes");
        if (i == 2) home = s->sceneEntity("yard", "home");
    }
    // Half of the tower was there already, as the start shows the yard too.
    const std::string expected =
        "start:open:undefined\nclosed loading 0.5 undefined true\nclosed loading 1 2\n"
        "open 1 undefined tower,yard true\ntrue true true undefined\nopen true true\n"
        "open open true true\n11#2,11\nclosed undefined true\nclosed false yard,house,house\nclosed open\nclosed 2\nclosed undefined\n";
    check(s->host().log() == expected, "the game saw:\n" + s->host().log() + "instead of\n" + expected);
    check(home && s->world().alive(*home), "what the game put elsewhere stays when the scene goes");
    const auto recording = ok(s->recordFinish());
    const auto again = ok(s->verifyReplay(recording));
    check(again.matches(), "replays");
}

void failing(const fs::path& root) {
    write(root, 2);
    auto doc = project({{"start", '1'}, {"house", '2'}, {"street", '3'}, {"broken", '4'}}, true);
    doc["assets"].push_back({{"id", id('9')}, {"path", "Models/gone.obj"}});
    put(root / "project.haniya", doc.dump());
    scene(root, "broken", '4', {object('1', "gone", {0, 0, 0}, '9'), object('2', "tower", {0, 0, 0}, 'e')});
    put(root / "dist/main.js", game(R"js(
  if (step === 1) a = ctx.scenes.open("broken", { replace: "all" });
  if (step === 2) say(`${a.state} ${a.error.message.includes("Models/gone.obj")} ${ctx.scenes.all.map((s) => s.name).join()} ${ctx.assets.loaded("tower")}`);
  if (step === 3) for (const wrong of ["nothing", "Models/post.obj", 5, a]) try { ctx.scenes.open(wrong); } catch (e) { say(e.message); }
  if (step === 4) try { ctx.scenes.open("house", { replace: "start" }); } catch (e) { say(e.message); }
)js"));
    auto s = ok(runtime::Session::open(root, 1, quiet()));
    const auto town = *s->sceneEntity("town");
    const auto meshes = s->world().count<render::MeshInstance>(), bytes = s->resources().stats().bytes;
    for (int i = 0; i < 5; ++i) (void)ok(s->step());
    const auto log = s->host().log();
    check(log.starts_with("failed true start false\n"), "the failure is told: " + log);
    check(log.find("there is no scene \"nothing\"; scenes are yard, tower, broken, house, start, street") != std::string::npos, "wrong names are explained: " + log);
    check(log.find("replace takes what ctx.scenes.open returned") != std::string::npos, "wrong replacements are explained: " + log);
    check(s->world().alive(town) && s->world().count<render::MeshInstance>() == meshes && s->resources().stats().bytes == bytes, "a scene that fails changes nothing");

    const auto looked = s->examineScene("broken");
    check(std::holds_alternative<base::Error>(looked), "tools find it");
    check(ok(s->examineScene("street")).size() == 1, "and the changes by hand of the others");
}

// Going back and forth leaves nothing behind, in the world and in memory.
void memory(const fs::path& root) {
    write(root, 2);
    put(root / "project.haniya", project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true).dump());
    put(root / "dist/main.js", game(R"js(
  if (step % 3 === 0) ctx.scenes.open(step % 6 ? "tower" : "street", { replace: "all" });
  if (step % 6 === 5) say(ctx.scenes.all.map((s) => s.name + ":" + s.state).join());
)js"));
    auto s = ok(runtime::Session::open(root, 1, quiet()));
    struct Use {
        std::size_t entities, bytes, meshes, script;
        bool operator==(const Use&) const = default;
    };
    std::vector<Use> uses;
    for (int i = 0; i < 6 * 40; ++i) {
        (void)ok(s->step());
        if (i % 6 == 4) uses.push_back({s->world().size(), s->resources().stats().bytes, s->resources().stats().meshes, 0});
        if (i % 6 == 4) uses.back().script = s->host().scriptBytes() / 16384;
    }
    for (std::size_t i = 10; i < uses.size(); ++i)
        check(uses[i].entities == uses[9].entities && uses[i].bytes == uses[9].bytes && uses[i].meshes == uses[9].meshes && uses[i].script <= uses[9].script + 2,
              "after " + std::to_string(i) + " rounds: " + std::to_string(uses[i].entities) + " entities, " + std::to_string(uses[i].bytes) + " bytes, " + std::to_string(uses[i].script * 16) + " KiB of scripts, not " +
                  std::to_string(uses[9].entities) + ", " + std::to_string(uses[9].bytes) + ", " + std::to_string(uses[9].script * 16));
    (void)ok(s->step());  // The street is there, and the tower gone.
    check(s->host().openScenes().size() == 1 && s->host().openScenes()[0].name == "street", "only the street is open");
    check(!s->host().content("tower") && s->host().content("street"), "the content of closed scenes is gone");
}

void spawning(const fs::path& root) {
    write(root, 2);
    put(root / "project.haniya", project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true).dump());
    put(root / "dist/main.js", game(R"js(
  if (step === 1) {
    try { ctx.spawnModel(tower); } catch (e) { say(e.message); }
    const near = ctx.spawnModel(yard, { position: [0, 50, 0] });
    say(Object.keys(near.named).join() + " " + near.nodes.length);
    ctx.setTransform(near.named["home/post"], { position: [0, 1, 0] });
    a = near;
    b = ctx.assets.load(tower);
    extra = ctx.spawnModel("street", { member: "row", castShadows: false });
  }
  if (step === 2) {
    const door = ctx.get(a.named.gate, Door);
    say(`${door.width} ${door.lamp === a.named["gate/lamp"]} ${Mat4.decompose(ctx.worldMatrix(a.named["home/post"])).position}`);
    say(`${b.state} ${Mat4.decompose(ctx.worldMatrix(extra.named["right/post/lamp"])).position}`);
    ctx.spawnModel(tower);
  }
  if (step === 3) { ctx.destroy(a.root); ctx.destroy(extra.root); ctx.assets.unload(tower); }
  if (step === 4) say(`${ctx.assets.loaded(tower)} ${ctx.alive(a.named.gate)}`);
)js"));
    auto s = ok(runtime::Session::open(root, 1, quiet()));
    for (int i = 0; i < 5; ++i) (void)ok(s->step());
    const std::string expected =
        "is not loaded; it is declared with onDemand, so call ctx.assets.load(\"tower\") first and use it once that is done\n"
        "gate,gate/lamp,home,home/post,home/post/node/post,home/post/lamp,home/post/lamp/node/post,home/post/lamp#2,home/post/lamp#2/node/post 9\n"
        "3 true 10,51,0\ndone 6,0,7\nfalse false\n";
    check(s->host().log() == expected, "the game saw:\n" + s->host().log() + "instead of\n" + expected);
}

// Scripts change while scenes are open and while one is on its way.
void reloading(const fs::path& root) {
    write(root, 2);
    put(root / "project.haniya", project({{"start", '1'}, {"house", '2'}, {"street", '3'}}, true).dump());
    put(root / "dist/main.js", game("if (step === 1) ctx.scenes.open(yard, { position: [0, 20, 0] });\n  if (step === 3) ctx.scenes.open(\"tower\");"));
    std::vector<std::string> warnings;
    auto calls = quiet(&warnings);
    calls.waitForRequests = false;
    auto s = ok(runtime::Session::open(root, 1, calls));
    for (int i = 0; i < 3; ++i) (void)ok(s->step());
    auto text = game("say(ctx.scenes.all.map((s) => s.name + s.state).join());");
    text.replace(text.find("position: [0, 3, 0]"), 19, "position: [0, 5, 0]");
    ok(s->reload(std::vector<script::Source>{{"dist/main.js", text}}));
    check(near(placeOf(*s, "yard", "gate/lamp"), {0, 5, 51}), "the start follows the code");
    check(s->host().openScenes().size() == 3, "the scenes are still known");
    const auto open = s->host().openScenes()[1];
    check(open.name == "yard" && open.open, "the yard is open");
    float highest = 0;
    ok(s->world().each<const render::Light>([&](world::EntityHandle e, const render::Light&) { highest = std::max(highest, ok(s->world().worldTransform(e)).origin.y); }));
    check(highest == 25, "an open scene follows the code");
    for (int i = 0; i < 400 && !s->host().openScenes()[2].open; ++i) (void)ok(s->step()), std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check(s->host().openScenes()[2].open, "what was on its way arrives");
    // A scene that the code does not have any more.
    text = game("");
    text.replace(text.find("defineScene(\"tower\""), 19, "defineScene(\"castle\"");
    warnings.clear();
    ok(s->reload(std::vector<script::Source>{{"dist/main.js", text}}));
    check(s->host().openScenes().size() == 2, "scenes without code are closed");
    check(std::any_of(warnings.begin(), warnings.end(), [](const auto& w) { return w.find("tower is open and not a part of the project any more") != std::string::npos; }), "and that is said");
}
}

int main() try {
    const auto root = fs::temp_directory_path() / "haniya-open-scenes";
    fs::remove_all(root);
    nested(root / "nested");
    wrong(root / "wrong");
    opening(root / "opening");
    failing(root / "failing");
    memory(root / "memory");
    spawning(root / "spawning");
    reloading(root / "reloading");
    fs::remove_all(root);
    std::cout << "open scenes ok\n";
} catch (const std::exception& e) {
    std::cerr << "OpenSceneTests failed: " << e.what() << '\n';
    return 1;
}
