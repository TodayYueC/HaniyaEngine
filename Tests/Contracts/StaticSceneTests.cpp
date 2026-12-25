// Maps that modules declare with defineScene: what is in the world, what scripts can do with it, and
// what stays of changes by hand when the code changes.
#include <haniya/runtime/Session.hpp>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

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
void put(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string id(char digit) { return std::string(32, digit); }
const std::string sceneFile = "Scenes/start.json";

Json project(bool scenes) {
    Json out{{"format", 2}, {"id", id('a')}, {"name", "Maps"}, {"entry", "dist/main.js"}, {"limits", {{"scriptStackKiB", 2048}}}};
    if (scenes) {
        out["startScene"] = id('1');
        out["scenes"] = {{{"id", id('1')}, {"path", sceneFile}}};
        out["assets"] = {{{"id", id('c')}, {"content", "town"}}, {{"id", id('d')}, {"content", "town"}, {"member", "village/house1"}}};
    }
    return out;
}

const std::string head = R"js(import { defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, entity, f32, gen, geometry, Light, MeshInstance, str, Transform } from "@haniya/engine";
const Health = defineComponent("Health", { points: f32(10), kind: str("wood"), friend: entity() });
const red = defineMaterial("red", { baseColor: [1, 0, 0, 1], roughness: 0.5 });
const blue = defineMaterial("blue", { baseColor: [0, 0, 1, 1] });
defineAsset("cart", () => gen.box({ width: 1, height: 1, depth: 2 }));
)js";
std::string town(double spacing, const std::string& extra = "") {
    return head + R"js(const spacing = )js" + std::to_string(spacing) + R"js(;
export const town = defineScene("town", (scene) => {
  const village = scene.add("village", { position: [0, 0, 5] });
  const box = gen.box({ width: 2, height: 3, depth: 2 });
  for (let i = 0; i < 3; ++i) {
    const house = village.add(`house${i}`, { mesh: box, material: red, position: [i * spacing, 0, 0] });
    house.add("window", { mesh: geometry.box({ width: 0.5, height: 0.5, depth: 0.1 }), material: { baseColor: [0.5, 0.8, 1, 1] }, position: [0, 1, 1] });
    if (i) house.with(Health, { points: i, friend: village });
  }
  village.add("tree", { mesh: "cart" });
  village.add("tree", { mesh: "cart", position: [9, 0, 0] });
  scene.add("lamp", { light: { kind: "point", range: 4, intensity: 2 }, position: [0, 6, 0] });
  scene.add("cart", { model: "cart", tint: [1, 0.5, 1, 1], position: [0, 0, -4] });
  )js" + extra + R"js(
});
)js";
}
const std::string idle = R"js(defineSystem({ name: "idle", run() {} });)js";

struct Game {
    std::vector<std::string> warnings;
    std::unique_ptr<runtime::Session> session;
    explicit Game(const fs::path& root) {
        runtime::HostCallbacks callbacks;
        callbacks.warn = [this](const std::string& w) { warnings.push_back(w); };
        session = ok(runtime::Session::open(root, 1, std::move(callbacks)));
    }
    world::EntityHandle at(const std::string& member, const std::string& object = "town") {
        const auto entity = session->sceneEntity(object, member);
        check(entity.has_value(), object + "/" + member + " is in the world");
        return *entity;
    }
    world::Vec3 place(const std::string& member, const std::string& object = "town") { return ok(session->world().worldTransform(at(member, object))).origin; }
    const render::MeshInstance& mesh(const std::string& member, const std::string& object = "town") {
        const auto* m = session->world().find<render::MeshInstance>(at(member, object));
        check(m, member + " has a mesh");
        return *m;
    }
    render::MaterialHandle material(const std::string& key) { return session->host().material(key).value(); }
    void step(int count = 1) { while (count--) (void)ok(session->step()); }
};
bool near(world::Vec3 a, world::Vec3 b) { return length(a - b) < 1e-4f; }
void fails(const fs::path& root, const std::string& code, const std::string& where, const std::string& what) {
    put(root / "dist/main.js", code);
    const auto r = runtime::Session::open(root);
    const auto* e = std::get_if<base::Error>(&r);
    check(e && said(*e).find(where) != std::string::npos && said(*e).find(what) != std::string::npos, where + " " + what + ", not: " + (e ? said(*e) : "success"));
}

// Ordinary entities from the first step on, which scripts find, move, dress and destroy.
void alone(const fs::path& root) {
    put(root / "project.haniya", project(false).dump());
    put(root / "dist/main.js", town(4) + R"js(defineSystem({ name: "play", reads: [Health], writes: [MeshInstance], run(ctx) {
  const house = ctx.sceneObject(town, "village/house1");
  if (ctx.tick === 0n || Number(ctx.tick) === 0) {
    if (ctx.get(house, Health).points !== 1 || ctx.get(house, Health).friend !== ctx.sceneObject("town", "village")) throw new Error("the component is there");
    ctx.setTransform(house, { position: [50, 0, 0] });
    ctx.set(ctx.sceneObject(town, "village/house2"), MeshInstance, { material: ctx.material("blue") });
    ctx.destroy(ctx.sceneObject(town, "village/tree"));
  } else if (ctx.sceneObject(town, "village/tree") !== undefined) throw new Error("the tree is gone");
} });
)js");
    Game g(root);
    check(near(g.place("village/house2"), {8, 0, 5}), "objects stand in their groups");
    check(near(g.place("village/house0/window"), {0, 1, 6}), "children stand on their parents");
    check(near(g.place("village/tree#2"), {9, 0, 5}), "repeated names are numbered");
    check(g.mesh("village/house0").materials[0] == g.material("red") && g.mesh("village/house0").mesh == g.mesh("village/house1").mesh, "equal objects share what they show");
    const auto* lamp = g.session->world().find<render::Light>(g.at("lamp"));
    check(lamp && lamp->kind == render::LightKind::Point && lamp->range == 4, "lights are placed");
    check(g.session->world().count<render::Lens>() == 0, "the camera belongs to the modules");
    const auto* origin = world::originOf(g.session->world(), g.at("village/house1"));
    check(origin && origin->member == "village/house1" && origin->object == runtime::mapObject("town").text() && origin->location.find("main.js:11") != std::string::npos,
          "entities say which object they are and which line made them, not " + (origin ? origin->location : ""));
    check(!g.session->recordStart(), "records");
    g.step(3);
    check(near(g.place("village/house1"), {50, 0, 5}) && g.mesh("village/house2").materials[0] == g.material("blue") && !g.session->sceneEntity("town", "village/tree"),
          "scripts move, dress and destroy what was placed");
    check(ok(g.session->verifyReplay(ok(g.session->recordFinish()))).matches(), "replays");
}

void mistakes(const fs::path& root) {
    put(root / "project.haniya", project(false).dump());
    fails(root, head + "defineScene(\"s\", (scene) => { scene.add(\"a\", { position: [Math.random(), 0, 0] }); });" + idle, "main.js:6", "random");
    fails(root, head + "defineScene(\"s\", (scene) => { scene.add(\"a\", { position: [Date.now(), 0, 0] }); });" + idle, "main.js:6", "Date.now()");
    fails(root, head + "defineScene(\"s\", (scene, g) => {\n scene.add(\"a\", { position: [Number(g.sessionSeed), 0, 0] }); });" + idle, "main.js:7", "sessionSeed");
    fails(root, head + "defineScene(\"s\", (scene) => {\n scene.add(\"a\", { colour: 1 }); });" + idle, "main.js", "a has no colour");
    fails(root, head + "defineScene(\"s\", (scene) => {\n scene.add(\"a\").with(Health, { pionts: 1 }); });" + idle, "main.js:7", "no such field");
    fails(root, head + "defineScene(\"s\", (scene) => {\n scene.add(\"a\", { material: red }); });" + idle, "a.material", "no mesh to wear it");
    fails(root, head + "defineScene(\"s\", (scene) => {\n scene.add(\"a\", { mesh: \"nobody\" }); });" + idle, "nobody", "");
}

Json edit(const std::string& member, const std::string& field, Json base, Json edited, const std::string& owner) {
    Json segments = Json::array();
    for (std::size_t at = 0; at <= member.size();) {
        const auto end = std::min(member.find('/', at), member.size());
        segments.push_back(member.substr(at, end - at));
        at = end + 1;
    }
    const auto typed = [](const Json& v) {
        const char* type = v.is_boolean() ? "bool" : v.is_number() ? "number" : v.is_string() ? "string" : v.size() == 3 ? "vec3" : "vec4";
        return Json{{"type", type}, {"value", v}};
    };
    return {{"generator", owner}, {"segments", segments}, {"field", field}, {"base", typed(base)}, {"edited", typed(edited)}, {"pinned", false}};
}

// Changes by hand stay when the code makes the map anew, and what the code changed there is reported.
void byHand(const fs::path& root) {
    put(root / "project.haniya", project(true).dump());
    put(root / "dist/main.js", town(4) + idle);
    const auto owner = runtime::mapObject("town").text();
    Json scene{{"version", 2}, {"sceneId", id('1')}, {"revision", 0}, {"objects", Json::array()}};
    scene["overrides"] = {{"version", 1}, {"extractions", Json::array()}, {"edits", {
        edit("village/house1", "translation", {4, 0, 0}, {4, 0, 20}, owner),
        edit("village/house2", "material", "red", "blue", owner),
        edit("village/tree", "deleted", false, true, owner),
        edit("village/house0", "component:Health", false, true, owner),
        edit("village/house0", "component:Health/points", 10, 77, owner),
        edit("village/house2", "component:Health/kind", "wood", "stone", owner),
        edit("lamp", "component:core.Light/intensity", 2, 9, owner)}}};
    // A copy of a house is an object that shows it, with changes of its own.
    scene["objects"] = {{{"id", id('2')}, {"name", "copy"}, {"parent", nullptr},
                         {"components", {{"engine.Transform3D", {{"version", 1}, {"data", {{"translation", {0, 0, 30}}}}}}, {"engine.Visual", {{"version", 1}, {"data", {{"asset", id('d')}}}}}}}}};
    scene["overrides"]["edits"].push_back(edit("village/house1", "material", "red", "blue", id('2')));
    put(root / sceneFile, scene.dump());
    const auto look = [&](Game& g, float spacing) {
        check(near(g.place("village/house1"), {4, 0, 25}), "a moved house stays where it was put");
        check(near(g.place("village/house2"), {2 * spacing, 0, 5}), "a house nobody moved follows the code");
        check(g.mesh("village/house2").materials[0] == g.material("blue") && g.mesh("village/house0").materials[0] == g.material("red"), "the material that was chosen stays");
        check(!g.session->sceneEntity("town", "village/tree") && g.session->sceneEntity("town", "village/tree#2"), "a deleted tree stays deleted");
        check(g.session->world().find<render::Light>(g.at("lamp"))->intensity == 9, "a lamp keeps its brightness");
        check(near(g.place("", "copy"), {0, 0, 30}) && near(g.place("village/house1/window", "copy"), {0, 1, 31}), "a copy has everything below it");
        check(g.mesh("", "copy").materials[0] == g.material("blue"), "a copy can be changed");
    };
    {
        Game g(root);
        look(g, 4);
        check(g.warnings.empty() && g.session->edits().size() == 8, "nothing to report while the code is the same" + (g.warnings.empty() ? "" : ": " + g.warnings[0]));
        // Running on, the code changes: only what it changed moves, and what the game did stays.
        check(!g.session->world().setTransform(g.at("village/house0"), {{0, 40, 0}}), "the game moves a house");
        put(root / "dist/main.js", town(6, "village.add(\"well\", { mesh: \"cart\" });") + idle);
        if (auto e = g.session->reload()) throw std::runtime_error(said(*e));
        look(g, 6);
        check(near(g.place("village/house0"), {0, 40, 5}) && near(g.place("village/well"), {0, 0, 5}), "a reload changes what the code changed and nothing else");
        put(root / "dist/main.js", town(6) + idle);
        if (auto e = g.session->reload()) throw std::runtime_error(said(*e));
        check(!g.session->sceneEntity("town", "village/well"), "what the code no longer makes goes");
        g.step(2);
    }
    Game g(root);
    look(g, 6);
    const auto& edits = g.session->edits();
    const auto moved = std::find_if(edits.begin(), edits.end(), [](const auto& e) { return e.field == "translation"; });
    check(moved != edits.end() && moved->state == runtime::EditState::State::CodeChanged && *moved->code == schema::Value{schema::Vec3{6, 0, 0}} && moved->member == "village/house1" &&
              std::count_if(edits.begin(), edits.end(), [](const auto& e) { return e.state != runtime::EditState::State::Applied; }) == 1,
          "what the code would have is reported");
    check(g.warnings.size() == 1 && g.warnings[0].find("town/village/house1: its translation was changed by hand and by its generator") != std::string::npos &&
              g.warnings[0].find(", not [6, 0, 0] as in dist/main.js:") != std::string::npos, "and said: " + (g.warnings.empty() ? "" : g.warnings[0]));
    put(root / "dist/main.js", head + "defineScene(\"town\", (scene) => { scene.add(\"lamp\"); });" + idle);
    Game gone(root);
    check(std::count_if(gone.session->edits().begin(), gone.session->edits().end(), [](const auto& e) { return e.state == runtime::EditState::State::Gone; }) == 8,
          "changes to what is gone are kept and reported");
}

// A map without place stays out of the world until an object of the scene file shows it.
void shown(const fs::path& root) {
    put(root / "project.haniya", project(true).dump());
    auto code = town(4) + idle;
    code.replace(code.rfind("});\n"), 4, "}, { place: false });\n");
    put(root / "dist/main.js", code);
    Json scene{{"version", 2}, {"sceneId", id('1')}, {"revision", 0}, {"objects", Json::array()}};
    put(root / sceneFile, scene.dump());
    check(!Game(root).session->sceneEntity("town", "lamp"), "place: false keeps a map out");
    scene["objects"] = {{{"id", id('2')}, {"name", "here"}, {"parent", nullptr},
                         {"components", {{"engine.Transform3D", {{"version", 1}, {"data", {{"translation", {100, 0, 0}}}}}}, {"engine.Visual", {{"version", 1}, {"data", {{"asset", id('c')}}}}}}}}};
    put(root / sceneFile, scene.dump());
    Game g(root);
    check(near(g.place("lamp", "here"), {100, 6, 0}) && near(g.place("lamp", "town"), {100, 6, 0}), "an object of the scene file shows it");
}

void many(const fs::path& root) {
    put(root / "project.haniya", project(false).dump());
    put(root / "dist/main.js", head + R"js(defineScene("field", (scene) => {
  for (let i = 0; i < 10000; ++i) scene.add("post", { mesh: "cart", material: red, position: [i % 100, 0, Math.floor(i / 100)] });
});
)js" + idle);
    const auto start = std::chrono::steady_clock::now();
    Game g(root);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    check(g.session->world().count<render::MeshInstance>() == 10000, "all are placed");
    const auto& first = g.mesh("post", "field");
    const auto& last = g.mesh("post#10000", "field");
    check(first.mesh == last.mesh && first.materials == last.materials, "and share what they show");
    std::cout << "10000 objects: " << ms << " ms with the generator\n";
}
}  // namespace

int main() try {
    const auto root = fs::temp_directory_path() / "haniya-static-scenes";
    fs::remove_all(root);
    alone(root / "alone");
    mistakes(root / "mistakes");
    byHand(root / "hand");
    shown(root / "shown");
    many(root / "many");
    fs::remove_all(root);
    std::cout << "static scenes ok\n";
} catch (const std::exception& e) {
    std::cerr << "StaticSceneTests failed: " << e.what() << '\n';
    return 1;
}
