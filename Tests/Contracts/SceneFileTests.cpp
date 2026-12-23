// Scene files at run time, alone and together with modules, and what tools save of them.
#include <haniya/authoring/Journal.hpp>
#include <haniya/authoring/OverrideCodec.hpp>
#include <haniya/runtime/Session.hpp>
#include <nlohmann/json.hpp>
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
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void put(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string id(char digit) { return std::string(32, digit); }

const std::string sceneFile = "Scenes/" + id('1') + ".json";
Json object(char key, const std::string& name, Json components, Json parent = nullptr) {
    Json all = Json::object();
    for (auto& [type, data] : components.items()) all[type] = {{"version", 1}, {"data", data}};
    return {{"id", id(key)}, {"name", name}, {"parent", parent}, {"components", all}};
}
Json project(bool entry, bool scenes) {
    Json out{{"format", 2}, {"id", id('a')}, {"name", "Scenes"}, {"limits", {{"scriptStackKiB", 2048}}}};
    if (entry) out["entry"] = "dist/main.js";
    if (scenes) {
        out["startScene"] = id('1');
        out["scenes"] = {{{"id", id('1')}, {"path", sceneFile}}};
        out["assets"] = {{{"id", id('b')}, {"path", "Models/post.obj"}}, {{"id", id('c')}, {"content", "house"}}, {{"id", id('d')}, {"content", "house"}, {"member", "parts/window"}}};
    }
    return out;
}

// A house with a movable window, and a system that moves the lamp of the scene.
std::string modules(double height, double window) {
    return R"js(import { defineAsset, defineSystem, gen, geometry, Transform } from "@haniya/engine";
defineAsset("house", () => gen.box({ width: 4, height: )js" + std::to_string(height) + R"js(, depth: 3 }), { lifetime: "static" });
defineAsset("window", gen.box({ width: 1, height: )js" + std::to_string(window) + R"js(, depth: 0.1 }));
defineSystem({ name: "sway", run(ctx) {
  const lamp = ctx.sceneObject("lamp");
  if (!lamp || ctx.sceneObject("nobody") !== undefined) throw new Error("the lamp is missing");
  ctx.setTransform(lamp, { position: [Number(ctx.tick), 5, 0] });
} });
)js";
}

runtime::HostCallbacks listening(std::vector<std::string>& warnings) {
    runtime::HostCallbacks out;
    out.warn = [&](const std::string& w) { warnings.push_back(w); };
    return out;
}
world::Vec3 positionOf(runtime::Session& s, const std::string& object, const std::string& member = {}) {
    const auto entity = s.sceneEntity(object, member);
    check(entity.has_value(), object + "/" + member + " is in the world");
    return ok(s.world().worldTransform(*entity)).origin;
}
bool near(world::Vec3 a, world::Vec3 b) { return length(a - b) < 1e-4f; }

void alone(const fs::path& root) {
    put(root / "project.haniya", project(false, true).dump());
    put(root / "Models/post.obj", "o post\nv 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n");
    Json scene{{"version", 2}, {"sceneId", id('1')}, {"revision", 0}};
    // The child comes first in the file.
    scene["objects"] = {object('3', "arm", {{"engine.Transform3D", {{"translation", {0, 2, 0}}}}, {"engine.Visual", {{"asset", id('b')}}}}, id('2')),
                        object('2', "post", {{"engine.Transform3D", {{"translation", {3, 0, 0}}, {"scale", {2, 2, 2}}}}, {"engine.Visual", {{"asset", id('b')}}}})};
    put(root / sceneFile, scene.dump());
    const auto before = text(root / sceneFile);
    auto s = ok(runtime::Session::open(root));
    check(near(positionOf(*s, "arm"), {3, 4, 0}), "a child is placed in its parent");
    check(near(positionOf(*s, id('2')), {3, 0, 0}), "objects are found by id");
    check(s->world().count<render::MeshInstance>() == 2 && s->world().count<render::Lens>() == 1 && s->world().count<render::Light>() == 1, "a scene without a camera is shown");
    const auto* origin = world::originOf(s->world(), *s->sceneEntity("arm"));
    check(origin && origin->scene == id('1') && origin->object == id('3') && origin->location == sceneFile, "entities say which object they are");
    check(!s->recordStart(), "records");
    for (int i = 0; i < 3; ++i) (void)ok(s->step());
    const auto recording = ok(s->recordFinish());
    check(ok(s->verifyReplay(recording)).matches(), "replays");
    check(text(root / sceneFile) == before, "running a scene leaves its file alone");

    const auto wrong = [&](const Json& changed, const std::string& where, const std::string& what) {
        put(root / sceneFile, changed.dump());
        const auto r = runtime::Session::open(root);
        const auto* e = std::get_if<base::Error>(&r);
        check(e && (e->path + ": " + e->message).find(where) != std::string::npos && e->message.find(what) != std::string::npos,
              where + " " + what + ", not " + (e ? e->path + ": " + e->message : "success"));
    };
    auto bad = scene;
    bad["objects"][1]["components"]["game.Health"] = {{"version", 1}, {"data", Json::object()}};
    wrong(bad, "object \"post\" game.Health", "ctx.sceneObject");
    bad = scene;
    bad["objects"][1]["parent"] = id('3');
    wrong(bad, "object \"", "its own ancestor");
    bad = scene;
    bad["objects"][0]["components"]["engine.Visual"]["data"]["asset"] = id('e');
    wrong(bad, "object \"arm\" engine.Visual.asset", id('e').empty() ? "" : "lists no asset");
    bad = scene;
    bad["objects"][0]["components"]["engine.Transform3D"]["data"]["translation"] = {1, 2};
    wrong(bad, "engine.Transform3D.translation", "expected 3 numbers");
    put(root / sceneFile, before);
    // What tools wrote before there was one manifest still opens.
    put(root / "project.haniya", Json{{"version", 2}, {"projectId", id('a')}, {"limits", {{"scriptStackKiB", 2048}}}, {"entry", id('1')}, {"scenes", {{{"id", id('1')}, {"path", sceneFile}}}},
                                      {"assets", {{{"id", id('b')}, {"path", "Models/post.obj"}}}}}.dump());
    check(runtime::isV2Project(root), "the earlier manifest is a v2 project");
    check(near(positionOf(*ok(runtime::Session::open(root)), "arm"), {3, 4, 0}), "the earlier manifest opens");
}

void flat(const fs::path& root) {
    put(root / "project.haniya", project(false, true).dump());
    put(root / "Models/post.obj", "o post\nv 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n");
    Json scene{{"version", 2}, {"sceneId", id('1')}, {"revision", 0}};
    scene["objects"] = {object('2', "post", {{"engine.Transform2D", {{"translation", {30, 40}}, {"rotation", std::acos(0.0)}}}, {"engine.Visual", {{"asset", id('b')}}}}),
                        object('3', "tip", {{"engine.Transform2D", {{"translation", {10, 0}}}}}, id('2'))};
    put(root / sceneFile, scene.dump());
    auto s = ok(runtime::Session::open(root));
    // A quarter turn is clockwise as y points down: from the right to below.
    check(near(positionOf(*s, "tip"), {30, -50, 0}), "2D scenes use pixels with y down");
    check(s->world().count<render::Canvas>() == 1 && s->world().count<render::Light>() == 0, "2D objects are drawn on the canvas");
}

// People change a generated model; it is generated anew; what they changed stays.
void mixed(const fs::path& root) {
    put(root / "project.haniya", project(true, true).dump());
    put(root / "Models/post.obj", "o post\nv 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n");
    put(root / "dist/main.js", modules(3, 1));
    Json scene{{"version", 2}, {"sceneId", id('1')}, {"revision", 0}};
    scene["objects"] = {object('2', "house", {{"engine.Transform3D", {{"translation", {10, 0, 0}}}}, {"engine.Visual", {{"asset", id('c')}}}}),
                        object('3', "lamp", {{"engine.Transform3D", Json::object()}, {"engine.Visual", {{"asset", id('b')}}}})};
    put(root / sceneFile, scene.dump());

    std::string member;
    {
        std::vector<std::string> warnings;
        auto s = ok(runtime::Session::open(root, 1, listening(warnings)));
        (void)ok(s->step());
        (void)ok(s->step());
        check(near(positionOf(*s, "lamp"), {1, 5, 0}), "modules move objects of the scene");
        check(s->world().count<render::Lens>() == 0, "with modules the camera is theirs");
        const auto model = s->host().model("house");
        check(model && !model->model->nodes.empty(), "the house is a model like any other");
        member = model->model->nodes[0].key;
    }
    // An authoring tool saves the change with its own code.
    const auto owner = *authoring::ObjectId::decode(id('2'));
    std::vector<std::string> segments;
    for (std::size_t at = 0; at <= member.size();) {
        const auto end = std::min(member.find('/', at), member.size());
        segments.push_back(member.substr(at, end - at));
        at = end + 1;
    }
    const authoring::Generator rule{owner, "house", 1, 0, {}, false};
    const authoring::Collection made(rule, {{segments, *authoring::AssetId::decode(id('c')), {}, {{"translation", schema::Vec3{0, 0, 0}}, {"tint", schema::Vec4{1, 1, 1, 1}}}}});
    authoring::Overrides overrides;
    overrides.set(made, {{owner, segments}, "translation"}, schema::Vec3{0, 7, 0});
    overrides.set(made, {{owner, segments}, "tint"}, schema::Vec4{1, 0, 0, 1});
    auto saved = scene;
    saved["revision"] = 1;
    saved["overrides"] = Json::parse(authoring::encodeOverrides(overrides));
    {
        authoring::DocumentLock lock(root);
        lock.publish({{sceneFile, scene.dump()}}, {{sceneFile, saved.dump()}});
    }
    const auto look = [&](std::vector<std::string>& warnings) {
        auto s = ok(runtime::Session::open(root, 1, listening(warnings)));
        check(near(positionOf(*s, "house", member), {10, 7, 0}), "the member stays where it was put");
        const auto* mesh = s->world().find<render::MeshInstance>(*s->sceneEntity("house", member));
        check(mesh && mesh->tint == render::Color{1, 0, 0, 1}, "the member keeps its colour");
        const auto& bounds = s->resources().rangeBounds(mesh->mesh)[0];
        return bounds.high.y - bounds.low.y;
    };
    std::vector<std::string> warnings;
    check(std::abs(look(warnings) - 3) < 1e-4f && warnings.empty(), "the house is as generated");
    put(root / "dist/main.js", modules(5, 2));
    check(std::abs(look(warnings) - 5) < 1e-4f && warnings.empty(), "generating anew changes what nobody touched");
    check(Json::parse(text(root / sceneFile)) == saved, "the scene is what was saved");
    check(authoring::encodeOverrides(authoring::decodeOverrides(saved.at("overrides").dump())) == authoring::encodeOverrides(overrides), "tools read back what they saved");

    // The generator no longer makes the member: the change stays in the file and is reported.
    auto gone = saved;
    gone["overrides"]["edits"][0]["segments"] = {"attic"};
    put(root / sceneFile, gone.dump());
    auto s = ok(runtime::Session::open(root, 1, listening(warnings)));
    check(warnings.size() == 1 && warnings[0].find("house has no member attic any more") != std::string::npos, "changes without a member are reported");
}
}

int main() try {
    const auto root = fs::temp_directory_path() / "haniya-scene-files";
    fs::remove_all(root);
    alone(root / "alone");
    flat(root / "flat");
    mixed(root / "mixed");
    fs::remove_all(root);
    std::cout << "scene files ok\n";
} catch (const std::exception& e) {
    std::cerr << "SceneFileTests failed: " << e.what() << '\n';
    return 1;
}
