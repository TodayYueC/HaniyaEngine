#include "Compatibility/V1/Presentation.hpp"
#include "Engine/Simulation.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
using namespace haniya;
using v1::Presentation;
using std::filesystem::path;

const render::DrawItem& item(const Presentation& p, const render::Frame& f, const std::string& id) {
    for (const auto& draw : f.items)
        if (p.entityId(draw.entity) == id) return draw;
    throw std::runtime_error("missing draw: " + id);
}

std::string pick(const Presentation& p, const render::Frame& f, float x, float y) {
    auto result = f.pick(0, x/480-1, 1-y/270, 960.f/540);
    if (const auto* hit = std::get_if<render::Hit>(&result)) {
        CHECK(hit->frame == f.key);
        CHECK(f.item(hit->pick)->entity == hit->entity);
        return p.entityId(hit->entity);
    }
    return {};
}

void orchard(const path& file) {
    const auto scene = load(file);
    Simulation sim(scene);
    Presentation p(scene, file);
    const auto idle = p.frame(sim, 51);
    CHECK(idle->views.size() == 1 && idle->views.front().lens.orthographic);
    CHECK(idle->canvasBegin == 0 && idle->items.size() == scene.entities.size());
    CHECK(pick(p, *idle, 96, 272) == "player");
    CHECK(item(p, *idle, "tree1").material == item(p, *idle, "tree9").material);
    const auto& first = item(p, *idle, "player");
    const auto& mat = idle->materials.at(first.materialIndex).second;
    CHECK(mat.unlit && mat.alpha == render::AlphaMode::Mask && mat.cutoff < 1.f/255);
    CHECK(p.resources().texture(mat.baseTexture)->filter == render::Filter::Nearest);
    CHECK(first.data->uvs.at(0) == render::Vec2{0,0});
    CHECK(first.data->uvs.at(2) == render::Vec2{.125f,.5f});
    const auto before = p.resources().stats();
    sim.step({-1,0});
    const auto left = p.frame(sim, 52);
    const auto& moving = item(p, *left, "player");
    CHECK(left->key.frame == 52 && left->key.tick == 1 && sim.ticks() == 1);
    CHECK(first.entity == moving.entity && first.material == moving.material);
    CHECK(moving.world.origin.x == first.world.origin.x - 4);
    CHECK(moving.data->uvs.at(0) == render::Vec2{.125f,.5f});
    CHECK(moving.data->uvs.at(2) == render::Vec2{0,1});
    const auto revision = p.resources().revision();
    const auto repeated = p.frame(sim, 53);
    CHECK(item(p, *repeated, "player").data == moving.data);
    CHECK(p.resources().revision() == revision);
    CHECK(p.resources().stats().textures == before.textures && p.resources().stats().materials == before.materials);
    CHECK(idle->key.frame == 51 && idle->key.tick == 0 && first.data->uvs.at(0) == render::Vec2{0,0});
    CHECK(p.entityId(idle->views.front().camera).empty());
    auto foreign = first.entity;
    ++foreign.world;
    CHECK(p.entityId(foreign).empty());
}

void valley(const path& file) {
    const auto scene = load(file);
    Simulation sim(scene);
    Presentation p(scene, file);
    const auto start = p.frame(sim, 0);
    CHECK(start->canvasBegin == scene.entities.size() && !start->lights.empty());
    const auto& view = start->views.at(0);
    CHECK(view.lens.orthographic && view.lens.height == 9);
    const auto& pine = item(p, *start, "pine0");
    CHECK(pine.data == item(p, *start, "pine1").data);
    CHECK(start->meshes.at(pine.meshIndex).second == "Models/spruce.glb");
    CHECK(!pine.data->colors.empty() && !pine.data->normals.empty());
    CHECK(!start->materials.at(pine.materialIndex).second.unlit);
    const auto revision = p.resources().revision();
    sim.step({1,0});
    const auto next = p.frame(sim, 1);
    const auto& camera = sim.world().camera;
    CHECK(next->views.at(0).world.origin.x == camera.position[0]);
    CHECK(next->views.at(0).world.origin.x > view.world.origin.x);
    CHECK(item(p, *next, "player").world.origin.x > item(p, *start, "player").world.origin.x);
    CHECK(p.resources().revision() == revision && item(p, *next, "pine0").data == pine.data);
}

void glide(const path& file) {
    const auto scene = load(file);
    Simulation sim(scene);
    Presentation p(scene, file);
    const auto start = p.frame(sim, 0);
    CHECK(pick(p, *start, 155, 384) == "shine");
    CHECK(pick(p, *start, 160, 390) == "player");
    CHECK(pick(p, *start, 179, 409) == "lower"); // Inside the bounding square, outside the disc.
    CHECK(pick(p, *start, 800, 150) == "socket");
    for (int i = 0; i < 12; ++i) sim.step({1,0});
    const auto next = p.frame(sim, 1);
    const auto player = item(p, *next, "player").world.origin;
    CHECK(player.x > item(p, *start, "player").world.origin.x);
    CHECK(item(p, *next, "shine").world.origin == player + base::Vec3{-5,6,0});
    CHECK(next->key.tick == 12 && next->key.frame == 1);
    CHECK(pick(p, *start, 155, 384) == "shine");
}

void mixed(const path& file) {
    Scene scene;
    scene.camera.position = {0,5,0};
    Entity e;
    e.id = "cube";
    e.kind = "box";
    e.size = {2,1,2};
    e.rotation = {0,30,0};
    scene.entities.push_back(e);
    e.id = "ball";
    e.kind = "sphere";
    e.position = {0,2,0};
    e.size = {1,0,0};
    scene.entities.push_back(e);
    e.id = "overlay";
    e.kind = "rect";
    e.position = {480,270,0};
    e.rotation = {0,0,90};
    e.size = {80,10,1};
    scene.entities.push_back(e);
    Presentation p(scene, file);
    const auto full = p.frame(Simulation(scene), 1);
    CHECK(!full->views.at(0).lens.orthographic && full->canvasBegin == 2);
    CHECK(pick(p, *full, 480, 290) == "overlay");
    CHECK(pick(p, *full, 500, 270) == "ball");
    scene.entities.back().size = {};
    const auto hidden = p.frame(Simulation(scene), 2);
    CHECK(hidden->items.size() == 2 && pick(p, *hidden, 480, 270) == "ball");
    scene.entities[1].size = {};
    CHECK(pick(p, *p.frame(Simulation(scene), 3), 480, 270) == "cube");
    CHECK(pick(p, *full, 480, 270) == "overlay");
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("usage: PresentationTests <Samples directory>");
    const path samples(argv[1]);
    orchard(samples / "Orchard.json");
    valley(samples / "Valley.json");
    glide(samples / "Glide.json");
    mixed(samples / "synthetic.json");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
