// Changes to scenes by command: what they write, that code made anew leaves them alone, and that no
// mistake or other program costs anybody's work.
#include <haniya/base/Paths.hpp>
#include <haniya/operations/SceneEditor.hpp>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;
using Json = nlohmann::json;
using operations::SceneEditor;
namespace fs = std::filesystem;

void check(bool cond, const std::string& what) {
    if (!cond) throw std::runtime_error(what);
}
std::string said(const base::Error& e) { return e.path + ": " + e.message; }
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(said(*e));
    return std::get<T>(std::move(r));
}
void ok(const render::Status& s) { if (s) throw std::runtime_error(said(*s)); }
void put(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    check(bool(in), base::pathText(p) + " exists");
    return {std::istreambuf_iterator<char>(in), {}};
}

const std::string manifest = R"({
  "format": 2,
  "id": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
  "name": "Town",
  "entry": "dist/main.js",
  "limits": {"scriptStackKiB": 2048}
})";
std::string town(double spacing) {
    return R"js(import { defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, entity, f32, gen } from "@haniya/engine";
export const Health = defineComponent("Health", { points: f32(10), friend: entity() });
const red = defineMaterial("red", { baseColor: [1, 0, 0, 1], shader: "" });
defineMaterial("blue", { baseColor: [0, 0, 1, 1] });
defineAsset("cart", () => gen.box({ width: 1, height: 1, depth: 2 }));
export const town = defineScene("town", (scene) => {
  const village = scene.add("village", { position: [0, 0, 5] });
  const box = gen.box({ width: 2, height: 3, depth: 2 });
  for (let i = 0; i < 4; ++i) {
    const house = village.add(`house${i}`, { mesh: box, material: red, position: [i * )js" + std::to_string(spacing) + R"js(, 0, 0], tint: [1, 1 - i / 8, 1, 1] });
    const roof = house.add("roof", { mesh: "cart", position: [0, 3, 0] });
    house.with(Health, { points: i, friend: roof });
  }
  scene.add("tree", { mesh: "cart", position: [9, 0, 0] });
  scene.add("lamp", { light: { kind: "point", range: 4, intensity: 2 }, position: [0, 6, 0] });
});
defineSystem({ name: "idle", run() {} });
)js";
}

struct Desk {
    std::unique_ptr<SceneEditor> editor;
    std::vector<std::string> warnings;
    std::unique_ptr<runtime::Session> session;
    explicit Desk(const fs::path& root) : editor(ok(SceneEditor::open(root))) {
        runtime::HostCallbacks callbacks;
        callbacks.warn = [this](const std::string& w) { warnings.push_back(w); };
        session = ok(runtime::Session::open(root, 1, editor->withFiles(std::move(callbacks))));
    }
    Json run(const Json& request) { return Json::parse(ok(editor->run(*session, request.dump()))); }
    void fails(const Json& request, const std::string& what) {
        const auto r = editor->run(*session, request.dump());
        const auto* e = std::get_if<base::Error>(&r);
        check(e && said(*e).find(what) != std::string::npos, request.dump() + " fails with " + what + ", not: " + (e ? said(*e) : std::get<std::string>(r)));
    }
    world::EntityHandle at(const std::string& object, const std::string& member = {}) {
        const auto e = session->sceneEntity(object, member);
        check(e.has_value(), object + "/" + member + " is there");
        return *e;
    }
    bool stands(const std::string& object, const std::string& member, world::Vec3 where) {
        const auto p = ok(session->world().worldTransform(at(object, member))).origin;
        return length(p - where) < 1e-4f;
    }
    const render::MeshInstance& mesh(const std::string& object, const std::string& member = {}) { return *session->world().find<render::MeshInstance>(at(object, member)); }
};
Json set(const std::string& member, Json values, const std::string& object = "town") { return {{"op", "set"}, {"object", object}, {"member", member}, {"values", std::move(values)}}; }
Json on(const char* op, const std::string& member, const std::string& object = "town") { return {{"op", op}, {"object", object}, {"member", member}}; }
std::string sceneFile(const fs::path& root) { return Json::parse(get(root / "project.haniya")).at("scenes").at(0).at("path").get<std::string>(); }

void changes(const fs::path& root) {
    put(root / "project.haniya", manifest);
    put(root / "dist/main.js", town(4));
    {
        Desk d(root);
        d.run({{"op", "list"}});
        check(!d.editor->dirty() && !d.editor->canUndo(), "looking changes nothing");
        d.run(set("village/house1", {{"translation", {4, 0, 20}}, {"visible", true}}));
        d.run(set("village/house2", {{"material", "blue"}, {"component:Health/points", 77}}));
        d.run(set("tree", {{"component:Health/points", 5}, {"component:Health", true}}));
        d.run(on("delete", "village/house3"));
        d.run(set("lamp", {{"component:core.Light/intensity", 9}}));
        check(d.stands("town", "village/house1", {4, 0, 25}) && d.stands("town", "village/house1/roof", {4, 3, 25}), "a house is moved at once, with its roof");
        check(!d.session->sceneEntity("town", "village/house3") && !d.session->sceneEntity("town", "village/house3/roof"), "a house is deleted with its roof");
        const auto copy = d.run({{"op", "copy"}, {"object", "town"}, {"member", "village/house2"}, {"translation", {0, 0, -30}}});
        check(copy.at("object") == "house2" && d.mesh("house2").materials[0] == *d.session->host().material("blue") && d.stands("house2", "", {0, 0, -30}), "a copy looks as the original does by now");
        check(d.mesh("house2").mesh == d.mesh("town", "village/house1").mesh, "and shares its mesh");
        const auto again = d.run({{"op", "copy"}, {"object", "house2"}});
        check(again.at("object") == "house3", "a copy of a copy has a name of its own, not " + again.dump());
        d.run(on("delete", "", "house3"));
        // Mistakes say what is wrong and change nothing.
        const auto before = d.run({{"op", "list"}});
        d.fails(set("village/house9", {{"visible", false}}), "no such member");
        d.fails(set("tree", {{"translation", {1, 2}}}), "expected 3 numbers");
        d.fails(set("tree", {{"component:Speed/x", 1}}), "set component:Speed to true first");
        d.fails(set("tree", {{"colour", 1}}), "no such field");
        d.fails(set("tree", {{"visible", false}, {"material", 3}}), "expected text");
        d.fails({{"op", "set"}, {"object", "town"}, {"menber", "tree"}, {"values", {{"visible", false}}}}, "menber");
        d.fails({{"op", "paint"}}, "is not one of");
        check(d.run({{"op", "list"}}) == before && before.at("changes").size() == 9, "nine changes, not " + before.dump(1));
        ok(d.editor->save());
        check(!d.editor->dirty(), "saved");
    }
    // The code is another one now: what was changed by hand stays, all else follows.
    put(root / "dist/main.js", town(5));
    Desk d(root);
    check(d.stands("town", "village/house1", {4, 0, 25}) && d.stands("town", "village/house2", {10, 0, 5}), "a moved house stays, others follow the code");
    check(d.mesh("town", "village/house2").materials[0] == *d.session->host().material("blue"), "the material stays");
    const auto list = d.run({{"op", "list"}}).at("changes");
    const auto moved = std::find_if(list.begin(), list.end(), [](const Json& c) { return c.at("member") == "village/house1"; });
    check(moved != list.end() && moved->at("state") == "codeChanged" && moved->at("code") == Json({5, 0, 0}) && moved->at("was") == Json({4, 0, 0}) && moved->at("value") == Json({4, 0, 20}) &&
          moved->at("source").get<std::string>().find("main.js:10") != std::string::npos, "the difference is listed with both values and the line, not " + moved->dump());
    d.run({{"op", "keep"}, {"object", "town"}, {"member", "village/house1"}, {"field", "translation"}});
    const auto kept = d.run({{"op", "list"}}).at("changes");
    check(std::all_of(kept.begin(), kept.end(), [](const Json& c) { return c.at("state") == "applied"; }), "settled");
    // Code that went away does not keep the project from opening, and what was changed is not lost.
    put(root / "dist/main.js", "import { defineSystem } from \"@haniya/engine\";\ndefineSystem({ name: \"idle\", run() {} });\n");
    {
        Desk gone(root);
        check(gone.warnings.at(0).find("no module defines any more") != std::string::npos && gone.run({{"op", "list"}}).at("changes").at(0).at("state") == "gone", "a map that is gone is said to be");
    }
    put(root / "dist/main.js", town(5));
    // One of them goes back to the code, then all below a member, then everything.
    d.run({{"op", "revert"}, {"object", "town"}, {"member", "village/house1"}, {"field", "translation"}});
    check(d.stands("town", "village/house1", {5, 0, 5}), "back to the code");
    d.fails({{"op", "revert"}, {"object", "town"}, {"member", "village/house1"}}, "nothing was changed");
    d.run({{"op", "revert"}, {"object", "town"}, {"member", "village"}});
    check(d.stands("town", "village/house3", {15, 0, 5}) && d.run({{"op", "list"}}).at("changes").size() == 5, "a whole group goes back");
    // Undo to the start and redo to the end.
    const auto end = d.run({{"op", "objects"}});
    int steps = 0;
    for (; d.editor->canUndo(); ++steps) d.run({{"op", "undo"}});
    check(steps == 3 && !d.editor->dirty() && d.stands("town", "village/house1", {4, 0, 25}), "undone to the start");
    while (d.editor->canRedo()) d.run({{"op", "redo"}});
    check(d.run({{"op", "objects"}}) == end, "and redone");
}

// Detached objects are files of their own that the code cannot change any more.
void detached(const fs::path& root) {
    put(root / "project.haniya", manifest);
    put(root / "dist/main.js", town(4));
    std::string file;
    {
        Desk d(root);
        d.run(set("village/house1", {{"material", "blue"}}));
        const auto look = d.mesh("town", "village/house1");
        const auto colour = d.session->resources().material(look.materials[0])->baseColor;
        const auto out = d.run(on("detach", "village/house1"));
        file = out.at("file");
        check(file == "Assets/house1.glb" && !fs::exists(root / file), "the file waits for the save");
        check(!out.at("losses").empty(), "what others cannot show is listed");
        check(d.stands("town", "village/house1", {4, 0, 5}) && d.stands("house1", "house1/roof", {4, 3, 5}), "it stands where it stood and answers to both names");
        const auto& now = d.mesh("town", "village/house1");
        check(now.tint == look.tint && d.session->resources().material(now.materials[0])->baseColor == colour, "it looks the same");
        const auto* health = d.session->host().component("Health");
        check(health && d.run({{"op", "objects"}, {"object", "house1"}}).at("objects")[0].at("members")[1].at("components") == Json({"Health"}), "it keeps its components");
        d.run({{"op", "undo"}});
        check(d.mesh("town", "village/house1").mesh == look.mesh, "undone");
        d.run({{"op", "redo"}});
        ok(d.editor->save());
        check(fs::exists(root / file), "the file is written with the scene");
    }
    put(root / "dist/main.js", town(7));
    {
        Desk d(root);
        check(d.stands("town", "village/house1", {4, 0, 5}) && d.stands("town", "village/house2", {14, 0, 5}), "the code moves the others only");
        check(d.warnings.empty(), "and nothing is odd about it: " + (d.warnings.empty() ? "" : d.warnings[0]));
        d.run({{"op", "revert"}, {"object", "town"}, {"member", "village/house1"}});
        check(d.stands("town", "village/house1", {7, 0, 5}), "attached again");
        ok(d.editor->save());
    }
    {
        // The whole map. Its code may go then.
        Desk d(root);
        d.run({{"op", "detach"}, {"object", "town"}, {"file", "Assets/Maps/town.glb"}});
        check(d.stands("town", "village/house1", {7, 0, 5}), "all of it stands as before");
        ok(d.editor->save());
        put(root / "dist/main.js", "import { defineComponent, defineSystem, entity, f32 } from \"@haniya/engine\";\ndefineComponent(\"Health\", { points: f32(10), friend: entity() });\ndefineSystem({ name: \"idle\", run() {} });\n");
        Desk alone(root);
        check(alone.stands("town", "village/house3/roof", {21, 3, 5}) && alone.warnings.empty(), "a detached map needs no code");
        const auto lost = root / "house.glb";
        const auto told = alone.run({{"op", "export"}, {"object", "town"}, {"member", "node/village/house2"}, {"file", lost.string()}});
        check(fs::file_size(lost) > 100 && !told.at("losses").empty(), "parts can be exported");
    }
}

// What two programs do to one project at the same time.
void together(const fs::path& root) {
    put(root / "project.haniya", manifest);
    put(root / "dist/main.js", town(4));
    Desk first(root), second(root);
    first.run(set("tree", {{"visible", false}}));
    second.run(set("village/house0", {{"translation", {0, 0, 9}}}));
    ok(first.editor->save());
    const auto disk = get(root / sceneFile(root));
    check(second.editor->changedOutside(), "it notices");
    const auto error = second.editor->save();
    check(error && error->message.find("somebody else") != std::string::npos && get(root / sceneFile(root)) == disk && second.editor->dirty(), "saving over it is refused and loses nothing");
    ok(second.editor->rebase(*second.session));
    check(second.stands("town", "village/house0", {0, 0, 14}) && second.mesh("town", "tree").layers == 0, "both changes hold");
    ok(second.editor->save());
    check(Desk(root).run({{"op", "list"}}).at("changes").size() == 2, "and both are saved");
    // The same changes make the same bytes, whoever makes them.
    const auto twin = root.parent_path() / "twin";
    put(twin / "project.haniya", manifest);
    put(twin / "dist/main.js", town(4));
    Desk d(twin);
    d.run(set("tree", {{"visible", false}}));
    ok(d.editor->save());
    d.run(set("village/house0", {{"translation", {0, 0, 9}}}));
    ok(d.editor->save());
    check(get(twin / sceneFile(twin)) == get(root / sceneFile(root)) && get(twin / "project.haniya") == get(root / "project.haniya"), "the files are the same");
}

// A scene file can have any name, also one that no single Windows code page holds.
void namedFile(const fs::path& root) {
    auto json = Json::parse(manifest);
    const auto id = std::string(32, '5');
    json["scenes"] = {{{"id", id}, {"path", "Maps/\u6e2f\u53e3 \ud56d\uad6c.json"}}};
    put(root / "project.haniya", json.dump());
    put(root / "dist/main.js", town(4));
    const auto file = root / "Maps" / fs::path(u8"\u6e2f\u53e3 \ud56d\uad6c.json");
    put(file, Json{{"version", 2}, {"sceneId", id}, {"revision", 0}, {"objects", Json::array()}}.dump());
    Desk d(root);
    d.run(set("tree", {{"visible", false}}));
    ok(d.editor->save());
    check(get(file).find("visible") != std::string::npos && Desk(root).run({{"op", "list"}}).at("changes").size() == 1, "it is saved where it was");
}

// Objects that no code makes: files, lights and groups, moved and copied as one.
void byHandAlone(const fs::path& root) {
    put(root / "project.haniya", manifest);
    put(root / "dist/main.js", town(4));
    Desk d(root);
    d.run({{"op", "export"}, {"object", "town"}, {"member", "tree"}, {"file", "tree.glb"}});  // Beside project.haniya.
    d.run({{"op", "add"}, {"name", "yard"}, {"translation", {0, 0, 50}}});
    d.run({{"op", "add"}, {"shows", "tree.glb"}, {"parent", "yard"}, {"translation", {1, 0, 0}}});
    d.run({{"op", "add"}, {"shows", "cart"}, {"parent", "yard"}, {"translation", {2, 0, 0}}});
    d.run({{"op", "add"}, {"name", "sun"}, {"components", {{"engine.Light", {{"kind", "directional"}, {"intensity", 3}}}}}});
    check(d.stands("tree", "", {1, 0, 50}) && d.stands("cart", "", {2, 0, 50}) && d.session->world().find<render::Light>(d.at("sun"))->intensity == 3, "added objects are there");
    d.run({{"op", "copy"}, {"object", "yard"}, {"translation", {0, 0, 80}}});
    check(d.stands("tree 2", "", {1, 0, 80}), "a group is copied with what is in it");
    d.run(set("", {{"translation", {0, 5, 0}}}, "yard 2"));
    d.run({{"op", "rename"}, {"object", "yard 2"}, {"name", "garden"}});
    check(d.stands("tree 2", "", {1, 5, 0}) && d.stands("garden", "", {0, 5, 0}), "moved and renamed");
    d.run(on("delete", "", "garden"));
    check(!d.session->sceneEntity("tree 2", "") && d.session->sceneEntity("tree", ""), "deleted with what is in it");
    d.run(on("delete", "", "town"));
    check(!d.session->sceneEntity("town", "tree"), "the map of the code can be deleted as a whole");
    d.run(on("revert", "", "town"));
    check(d.stands("town", "tree", {9, 0, 0}), "and comes back");
    d.fails({{"op", "add"}, {"shows", "nobody"}}, "neither content");
    ok(d.editor->save());
    check(Desk(root).stands("tree", "", {1, 0, 50}), "and they are there after opening it again");
}
}

int main() try {
    const auto root = fs::temp_directory_path() / ("haniya-editor-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        changes(root / "changes");
        detached(root / "detached");
        together(root / "together");
        byHandAlone(root / "alone");
        namedFile(root / "named");
    } catch (...) {
        std::error_code ec;
        fs::remove_all(root, ec);
        throw;
    }
    fs::remove_all(root);
    std::cout << "scene editing ok\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "SceneEditorTests: " << e.what() << '\n';
    return 1;
}
