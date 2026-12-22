#pragma once
// A world, resources and recorded services around one script, without a window or device.
#include <haniya/render/Components.hpp>
#include <haniya/script/Host.hpp>
#include <stdexcept>

using namespace haniya;
using script::Budget;
using script::Host;

namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void ok(const world::Status& s) {
    if (s) throw std::runtime_error(s->path + ": " + s->message);
}
bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

const std::string imports = R"(import { defineSystem, defineComponent, f32, vec3, bool, Transform, MeshInstance, Canvas, Light, Lens,
  gen, defineAsset, geometry, Scalar, Vec2, Vec3, Vec4, Quat, Mat4, Ray, Box3, SeededRng, Curve, CanvasTexture, DataTexture } from "@haniya/engine";
const tri = { positions: [0,0,0, 1,0,0, 0,1,0], indices: [0,1,2] };
// Spawned ids only last for their step; later steps look the entity up.
const first = (ctx, C) => { let e; ctx.query([C], (q) => { e = q.entities[0]; }); return e; };
const assert = (ok, what) => { if (!ok) throw new Error("assert: " + what); };
)";

struct Rig {
    world::World world;
    render::Resources resources;
    world::Simulation sim{world};
    script::Services services;
    std::vector<script::SoundPlay> sounds;
    std::vector<script::SoundControl> controls;
    std::vector<script::WindowRequest> windows;
    std::vector<script::RumbleRequest> rumbles;
    std::unique_ptr<Host> host;

    Rig() {
        ok(render::install(world));
        services.resources = &resources;
        services.playSound = [this](const auto& s) -> world::Status { sounds.push_back(s); return {}; };
        services.controlSound = [this](const auto& c) -> world::Status { controls.push_back(c); return {}; };
        services.setWindow = [this](const auto& r) -> world::Status { windows.push_back(r); return {}; };
        services.rumble = [this](const auto& r) -> world::Status { rumbles.push_back(r); return {}; };
    }
    std::optional<base::Error> load(const std::string& body, Budget budget = {}) {
        auto r = Host::load(sim, {{"main.js", imports + body}}, "main.js", budget, services);
        if (auto* e = std::get_if<base::Error>(&r)) return *e;
        host = std::get<std::unique_ptr<Host>>(std::move(r));
        ok(sim.start());
        return std::nullopt;
    }
    void system(const std::string& run, Budget budget = {}, const std::string& before = {}, const std::string& custom = {}) {
        const std::string all = "[Transform, MeshInstance, Canvas, Light, Lens" + custom + "]";
        ok(load(before + "defineSystem({ name: 'g.s', reads: " + all + ", writes: " + all + ", run(ctx) {" + run + "} });", budget));
    }
    void step() { (void)ok(sim.step()); }
    base::Error failStep() {
        auto r = sim.step();
        if (auto* e = std::get_if<base::Error>(&r)) return *e;
        throw std::runtime_error("step was expected to fail");
    }
};
}  // namespace
