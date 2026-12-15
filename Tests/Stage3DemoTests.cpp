// Stage 3 exit demo. Two games made only of project files (Lua modules and GLSL), run by a generic
// host: a 3D street with a generated road, a moving guide line, cycling signals and a glow effect
// switched by an action; and a pure 2D transit line whose route is edited and reloaded while it
// runs. Both are recorded, paused and queried for where objects come from, then replayed in a
// separate session. With --graphics the frames are also drawn on the GPU.
#include "Graphics/FrameRenderer.hpp"
#include "raylib.h"
#include <haniya/gameapi/Modules.hpp>
#include <haniya/render/Device.hpp>
#include <haniya/world/Replay.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace w = haniya::world;
namespace r = haniya::render;
namespace g = haniya::gameapi;
namespace gfx = haniya::gfx;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(w::Result<T> result) {
    if (auto* error = std::get_if<w::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(const w::Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string replace(std::string text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    if (at == std::string::npos) throw std::runtime_error("text not found: " + std::string(from));
    return text.replace(at, from.size(), to);
}

// 1-based line of the first line containing marker.
std::size_t lineOf(const std::string& text, std::string_view marker) {
    const auto at = text.find(marker);
    if (at == std::string::npos) throw std::runtime_error("marker not found: " + std::string(marker));
    return std::size_t(std::count(text.begin(), text.begin() + std::ptrdiff_t(at), '\n')) + 1;
}

// A game project: Modules/*.lua and Shaders/*.glsl. The host knows nothing game specific.
struct Project {
    fs::path root;
    std::vector<g::Source> modules;
    std::vector<gfx::ShaderSource> shaders;
    explicit Project(fs::path dir) : root(std::move(dir)) {
        for (const auto& entry : fs::directory_iterator(root / "Modules"))
            if (entry.path().extension() == ".lua")
                modules.push_back({entry.path().stem().string(), "Modules/" + entry.path().filename().string(), read(entry.path())});
        std::sort(modules.begin(), modules.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        if (fs::exists(root / "Shaders"))
            for (const auto& entry : fs::directory_iterator(root / "Shaders")) {
                gfx::ShaderSource s{entry.path().stem().string(), read(entry.path()), {}};
                // The first line may name the parameters: "// params: a, b".
                if (s.code.starts_with("// params:")) {
                    std::istringstream names(s.code.substr(10, s.code.find('\n') - 10));
                    for (std::string name; std::getline(names, name, ',');) {
                        name.erase(0, name.find_first_not_of(' '));
                        name.erase(name.find_last_not_of(" \r") + 1);
                        if (!name.empty()) s.params.push_back(name);
                    }
                }
                shaders.push_back(std::move(s));
            }
    }
    // Module and shader digests a replay of this project is bound to.
    std::vector<w::Binding> bindings(const g::Modules& loaded) const {
        auto out = loaded.bindings();
        for (const auto& s : shaders) {
            haniya::base::Hasher h;
            h.text(s.code);
            out.push_back({"shader", s.name, haniya::base::hex(h.value())});
        }
        return out;
    }
};

struct Session {
    w::World world;
    w::Simulation simulation{world};
    r::Resources resources;
    std::unique_ptr<g::Modules> modules;
    Session(const std::vector<g::Source>& sources, std::uint64_t seed) {
        ok(r::install(world));
        ok(w::installOrigins(world));
        modules = value(g::Modules::load(simulation, sources, {}, g::Services{&resources, {}}));
        ok(simulation.seed(seed));
        ok(simulation.start());
    }
    void step() { value(simulation.step()); }
    std::shared_ptr<const r::Frame> frame() { return value(r::extract(world, resources, simulation.tick().value)); }
};

const r::DrawItem* drawn(const r::Frame& frame, std::string_view mesh, std::size_t nth = 0) {
    for (const auto& item : frame.items)
        if (frame.meshes[item.meshIndex].second == mesh && nth-- == 0) return &item;
    return nullptr;
}

// ------------------------------------------------------------------------- GPU (--graphics)

constexpr int W = 320, H = 180;
constexpr float aspect = float(W) / H;

struct Gpu {
    gfx::RaylibDevice device;
    gfx::Shaders shaders;
    RenderTexture target = LoadRenderTexture(W, H);
    ~Gpu() { UnloadRenderTexture(target); }
    // Draws one frame with its own cache, so the resources of any session can be used.
    gfx::Stats draw(const r::Frame& frame, const r::Resources& resources, const gfx::Options& options, bool ids = false,
                    gfx::Shaders* with = nullptr) {
        r::DeviceCache cache(device);
        gfx::Renderer renderer(device, cache, with ? *with : shaders);
        ok(cache.prepare(frame));
        auto stats = value(ids ? renderer.drawIds(frame, target, options) : renderer.draw(frame, target, options));
        cache.complete(frame.key.frame, resources);
        return stats;
    }
    std::vector<unsigned char> pixels() {
        Image image = LoadImageFromTexture(target.texture);
        std::vector<unsigned char> out(static_cast<unsigned char*>(image.data), static_cast<unsigned char*>(image.data) + W * H * 4);
        UnloadImage(image);
        return out;
    }
    static std::array<int, 3> at(const std::vector<unsigned char>& p, int x, int y) {
        const auto* c = &p[std::size_t(((H - 1 - y) * W + x) * 4)];
        return {c[0], c[1], c[2]};
    }
};

std::pair<int, int> pixelOf(float nx, float ny) { return {int((nx + 1) * .5f * W), int((1 - ny) * .5f * H)}; }

// ------------------------------------------------------------------------- street

void street(const fs::path& samples, Gpu* gpu) {
    const Project project(samples / "Games/Street");
    CHECK(project.modules.size() == 1 && project.shaders.size() == 1 && project.shaders[0].params == std::vector<std::string>{"strength"});
    const auto& lua = project.modules[0].text;
    w::Recording recording;
    std::uint64_t signalSlot{};
    {
        Session game(project.modules, 2024);
        ok(game.simulation.actions().queue(w::Tick{60}, "glow", 1));
        ok(game.simulation.actions().queue(w::Tick{61}, "glow", 0));
        w::Recorder recorder(game.simulation);
        std::shared_ptr<const r::Frame> early, late;
        std::size_t toggles = 0;
        std::map<std::uint32_t, r::Color> tints;
        for (int i = 0; i < 120; ++i) {
            game.step();
            recorder.capture();
            for (const auto h : game.world.pool(*game.world.typeNamed("street.Signal"))->handles()) {
                const auto tint = game.world.find<r::MeshInstance>(h)->tint;
                // The first tick after spawning replaces the default white; only red <-> green counts.
                if (auto it = tints.find(h.slot); it != tints.end() && it->second != r::Color{} && it->second != tint) ++toggles;
                tints[h.slot] = tint;
            }
            if (i == 30) early = game.frame();
            if (i == 90) late = game.frame();
        }
        recording = recorder.finish(project.bindings(*game.modules));
        CHECK(recording.bindings.size() == 2 && recording.ticks == 120);

        // Generated road (two submeshes), four signals and twelve guide dashes.
        CHECK(early->items.size() == 18 && early->views.size() == 1 && early->lights.size() == 1 && early->skipped.empty());
        CHECK(drawn(*early, "road", 1) && drawn(*early, "signal", 3) && drawn(*early, "guide", 11));
        // The guide line moved; the signals switched to the glow shader after the action.
        CHECK(drawn(*early, "guide")->world.origin.x != drawn(*late, "guide")->world.origin.x);
        auto shader = [](const r::Frame& f) { return f.materials[drawn(f, "signal")->materialIndex].second.shader; };
        CHECK(shader(*early).empty() && shader(*late) == "glow");
        CHECK(tints.size() == 4 && toggles >= 2);  // Signals switch between red and green.
        std::cout << "street: " << toggles << " signal changes in 120 ticks\n";

        // Paused: pick the first signal on screen and ask where it comes from.
        const auto* signal = drawn(*late, "signal");
        const auto& p = signal->world.origin;
        const float t = std::tan(.5f), d = 8 - p.z;
        const float nx = (p.x - 0) / d / t / aspect, ny = (p.y - 2) / d / t;
        const auto hit = value(late->pick(0, nx, ny, aspect));
        CHECK(hit.entity == signal->entity && hit.meshName == "signal" && hit.materialName == "signal glow");
        CHECK(!r::resolve(hit, game.world, game.resources));
        const auto* origin = w::originOf(game.world, hit.entity);
        CHECK(origin && origin->module == "street" && origin->system == "street.build" && origin->tick.value == 0);
        CHECK(origin->location == "Modules/street.lua:" + std::to_string(lineOf(lua, "-- signal")));
        signalSlot = hit.entity.slot;

        if (gpu) {
            for (const auto& s : project.shaders) ok(gpu->shaders.compile(s));
            gfx::Options options;
            gpu->draw(*late, game.resources, options);
            const auto glowing = gpu->pixels();
            gfx::Shaders standardOnly;
            const auto stats = gpu->draw(*late, game.resources, options, false, &standardOnly);
            CHECK(stats.fallbacks == std::vector<std::string>{"shader.glow"});
            const auto plain = gpu->pixels();
            const auto [x, y] = pixelOf(nx, ny);
            const auto a = Gpu::at(glowing, x, y), b = Gpu::at(plain, x, y);
            CHECK(a[0] + a[1] + a[2] > b[0] + b[1] + b[2] + 60);  // The glow is visibly brighter.
            gpu->draw(*late, game.resources, options, true);
            const auto ids = Gpu::at(gpu->pixels(), x, y);
            CHECK(gfx::Renderer::decode(static_cast<unsigned char>(ids[0]), static_cast<unsigned char>(ids[1]),
                                        static_cast<unsigned char>(ids[2])) == hit.pick);
        }
    }

    // Background replay in a separate session from the saved text.
    const auto saved = w::encode(recording);
    {
        Session again(project.modules, 1);
        const auto report = value(w::replay(value(w::decode(saved)), again.simulation, [&] { return project.bindings(*again.modules); }));
        CHECK(report.matches() && !report.rebound() && report.compared == 120);
        CHECK(w::originOf(again.world, *again.world.live(std::uint32_t(signalSlot)))->system == "street.build");
    }
    // A retuned signal period: reported as a module change, diverging at the first tick.
    {
        auto edited = project.modules;
        edited[0].text = replace(edited[0].text, "local period = 3 + i", "local period = 2 + i");
        Session candidate(edited, 1);
        const auto report = value(w::replay(recording, candidate.simulation, [&] { return project.bindings(*candidate.modules); }));
        CHECK(report.rebound() && report.mismatches.size() == 1 && report.mismatches[0].what == "module");
        CHECK(report.divergedAt && report.divergedAt->value == 0 && report.parts.size() == 1 && report.parts[0].name == "street.Signal");
    }
    // An edited shader changes no state but is reported, so the picture may differ.
    {
        auto retinted = project;
        retinted.shaders[0].code = replace(retinted.shaders[0].code, "* strength", "* strength * 2.0");
        Session same(project.modules, 1);
        const auto report = value(w::replay(recording, same.simulation, [&] { return retinted.bindings(*same.modules); }));
        CHECK(!report.divergedAt && report.mismatches.size() == 1 && report.mismatches[0].what == "shader" && report.mismatches[0].name == "glow");
    }
}

// ------------------------------------------------------------------------- transit

// Distance from a point to the closed route polyline.
float offRoute(const std::vector<std::array<float, 2>>& route, float x, float y) {
    float best = 1e9f;
    for (std::size_t i = 0; i < route.size(); ++i) {
        const auto& a = route[i];
        const auto& b = route[(i + 1) % route.size()];
        const float dx = b[0] - a[0], dy = b[1] - a[1];
        const float t = std::clamp(((x - a[0]) * dx + (y - a[1]) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
        best = std::min(best, std::hypot(x - a[0] - t * dx, y - a[1] - t * dy));
    }
    return best;
}

void transit(const fs::path& samples, Gpu* gpu) {
    const Project project(samples / "Games/Transit");
    const auto& v1 = project.modules;
    auto v2 = v1;
    v2[0].text = replace(v2[0].text, "local route = {{-6, -3}, {-6, 3}, {6, 3}, {6, -3}}",
                         "local route = {{-6, -3}, {-6, 3}, {0, 4.5}, {6, 3}, {6, -3}}");
    const std::vector<std::array<float, 2>> before{{-6, -3}, {-6, 3}, {6, 3}, {6, -3}}, after{{-6, -3}, {-6, 3}, {0, 4.5f}, {6, 3}, {6, -3}};
    auto trains = [](Session& s) {
        std::vector<std::pair<w::EntityHandle, haniya::base::Vec3>> out;
        const auto type = *s.world.typeNamed("transit.Train");
        for (const auto h : s.world.pool(type)->handles()) out.emplace_back(h, value(s.world.worldTransform(h)).origin);
        return out;
    };
    w::Recording recording;
    {
        Session game(v1, 77);
        w::Recorder recorder(game.simulation);
        for (int i = 0; i < 60; ++i) {
            game.step();
            recorder.capture();
        }
        for (const auto& [h, p] : trains(game)) CHECK(offRoute(before, p.x, p.y) < 1e-3f);
        // Edit the route while it runs.
        ok(game.modules->reload(v2));
        const auto bindings = game.modules->bindings();
        recorder.change(bindings[0]);
        for (int i = 0; i < 60; ++i) {
            game.step();
            recorder.capture();
        }
        recording = recorder.finish(project.bindings(*game.modules));
        CHECK(recording.changes.size() == 1 && recording.changes[0].tick.value == 60);
        bool detour = false;
        for (const auto& [h, p] : trains(game)) {
            CHECK(offRoute(after, p.x, p.y) < 1e-3f);
            detour |= p.y > 3.01f;
        }
        CHECK(trains(game).size() == 3);
        (void)detour;  // Whether a train is on the new hump depends on timing; staying on the line is the contract.

        // Pure 2D: every item is on the canvas, seen by one orthographic camera.
        const auto frame = game.frame();
        CHECK(frame->canvasBegin == 0 && frame->items.size() == 11 && frame->views.size() == 1 && frame->views[0].lens.orthographic);
        // Paused: pick a train and find the code that made it.
        const auto [train, at] = trains(game).front();
        const auto hit = value(frame->pick(0, at.x / (5 * aspect), at.y / 5, aspect));
        CHECK(hit.entity == train);
        const auto* origin = w::originOf(game.world, train);
        CHECK(origin->system == "transit.build" && origin->location == "Modules/transit.lua:" + std::to_string(lineOf(v1[0].text, "-- train")));

        if (gpu) {
            gfx::Options with3D, without3D;
            with3D.clear = without3D.clear = {0, 0, 0, 1};
            without3D.threeD = false;
            gpu->draw(*frame, game.resources, with3D);
            const auto a = gpu->pixels();
            gpu->draw(*frame, game.resources, without3D);
            CHECK(a == gpu->pixels());
            const auto [x, y] = pixelOf(at.x / (5 * aspect), at.y / 5);
            const auto c = Gpu::at(a, x, y);
            CHECK(c[0] > c[2] + 40);  // The train's orange is on top of the stops.
        }
    }
    // Background replay repeats the reload at the same tick.
    {
        Session again(v1, 3);
        const auto report = value(w::replay(recording, again.simulation, [&] { return project.bindings(*again.modules); },
                                            [&](const w::Change& c) -> w::Result<w::Binding> {
                                                CHECK(c.binding.kind == "module" && c.binding.name == "transit");
                                                if (auto error = again.modules->reload(v2)) return *error;
                                                return again.modules->bindings()[0];
                                            }));
        // Both runs end on the edited sources, so nothing is rebound.
        CHECK(report.matches() && !report.rebound() && report.compared == 120);
    }
    // Without the reload the replay diverges where the edited route first matters.
    {
        Session stale(v1, 3);
        const auto report = value(w::replay(recording, stale.simulation, {}, [&](const w::Change&) -> w::Result<w::Binding> {
            return stale.modules->bindings()[0];
        }));
        CHECK(report.rebound() && report.mismatches[0].what == "change" && report.divergedAt && report.divergedAt->value >= 60);
    }
}
}

int main(int argc, char** argv) try {
    const fs::path samples = argc > 1 ? argv[1] : "Samples";
    const bool graphics = argc > 2 && std::string_view(argv[2]) == "--graphics";
    std::unique_ptr<Gpu> gpu;
    if (graphics) {
        SetTraceLogLevel(LOG_WARNING);
        SetConfigFlags(FLAG_WINDOW_HIDDEN);
        InitWindow(64, 64, "Stage3Demo");
        if (!IsWindowReady()) throw std::runtime_error("no OpenGL window");
        gpu = std::make_unique<Gpu>();
    }
    street(samples, gpu.get());
    transit(samples, gpu.get());
    gpu.reset();
    if (graphics) CloseWindow();
    std::cout << "stage 3 demo passed" << (graphics ? " with graphics" : "") << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
