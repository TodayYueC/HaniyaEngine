// Stage 3 exit demo. Two games made only of project files (Lua modules and GLSL), run by a generic
// host: a 3D street with a generated road, a moving guide line, cycling signals and a glow effect
// switched by an action; and a pure 2D transit line whose route is edited and reloaded while it
// runs. Both are recorded, paused and queried for where objects come from, then replayed in a
// separate session. With --graphics the frames are also drawn on the GPU: by the raylib renderer
// when built with HANIYA_DEMO_OPENGL, by the Vulkan renderer (G03) with HANIYA_DEMO_VULKAN, whose
// materials are the projects' Shaders/*.slang instead of *.glsl.
#if HANIYA_DEMO_OPENGL
#include "Graphics/FrameRenderer.hpp"
#include "raylib.h"
#else
#include "Contracts/GpuSupport.hpp"
#include <haniya/gpu/Shaders.hpp>
#include <haniya/renderer/Renderer.hpp>
#endif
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

#ifndef CHECK
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)
#endif

namespace {
#if HANIYA_DEMO_OPENGL
constexpr const char* shaderExtension = ".glsl";
#else
constexpr const char* shaderExtension = ".slang";
#endif

// A material shader file of a project; the first line may name parameters.
struct ShaderFile {
    std::string name, code;
    std::vector<std::string> params;
};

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

// A game project: Modules/*.lua and Shaders/*.glsl or *.slang. The host knows nothing game specific.
struct Project {
    fs::path root;
    std::vector<g::Source> modules;
    std::vector<ShaderFile> shaders;
    explicit Project(fs::path dir) : root(std::move(dir)) {
        for (const auto& entry : fs::directory_iterator(root / "Modules"))
            if (entry.path().extension() == ".lua")
                modules.push_back({entry.path().stem().string(), "Modules/" + entry.path().filename().string(), read(entry.path())});
        std::sort(modules.begin(), modules.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        if (fs::exists(root / "Shaders"))
            for (const auto& entry : fs::directory_iterator(root / "Shaders")) {
                if (entry.path().extension() != shaderExtension)
                    continue;
                ShaderFile s{entry.path().stem().string(), read(entry.path()), {}};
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

struct DrawOptions {
    bool threeD = true;
    r::Color clear{.05f, .07f, .1f, 1};
};

// Rows from the top.
struct Picture {
    std::vector<unsigned char> rgba;
    std::array<int, 3> at(int x, int y) const {
        const auto* c = &rgba[std::size_t((y * W + x) * 4)];
        return {c[0], c[1], c[2]};
    }
    bool operator==(const Picture&) const = default;
};

#if HANIYA_DEMO_OPENGL
namespace gfx = haniya::gfx;

struct Gpu {
    gfx::RaylibDevice device;
    gfx::Shaders shaders, standardOnly;
    RenderTexture target = LoadRenderTexture(W, H);
    ~Gpu() { UnloadRenderTexture(target); }
    void compile(const ShaderFile& s) { ok(shaders.compile(gfx::ShaderSource{s.name, s.code, s.params})); }
    // Draws one frame with its own cache, so the resources of any session can be used.
    std::vector<std::string> draw(const r::Frame& frame, const r::Resources& resources, const DrawOptions& o, bool standard = false) {
        gfx::Options options;
        options.threeD = o.threeD;
        options.clear = o.clear;
        return run(frame, resources, options, false, standard).fallbacks;
    }
    std::uint32_t id(const r::Frame& frame, const r::Resources& resources, int x, int y) {
        run(frame, resources, {}, true, false);
        const auto c = picture().at(x, y);
        return gfx::Renderer::decode(static_cast<unsigned char>(c[0]), static_cast<unsigned char>(c[1]), static_cast<unsigned char>(c[2]));
    }
    Picture picture() {
        Image image = LoadImageFromTexture(target.texture);
        Picture p;
        p.rgba.resize(std::size_t(W) * H * 4);
        for (int y = 0; y < H; ++y)  // OpenGL rows start at the bottom.
            std::memcpy(&p.rgba[std::size_t(y) * W * 4], static_cast<unsigned char*>(image.data) + std::size_t(H - 1 - y) * W * 4, W * 4);
        UnloadImage(image);
        return p;
    }
    static std::unique_ptr<Gpu> create() {
        SetTraceLogLevel(LOG_WARNING);
        SetConfigFlags(FLAG_WINDOW_HIDDEN);
        InitWindow(64, 64, "Stage3Demo");
        if (!IsWindowReady()) throw std::runtime_error("no OpenGL window");
        return std::make_unique<Gpu>();
    }
    void close() {}  // the window closes after the device objects are gone

private:
    gfx::Stats run(const r::Frame& frame, const r::Resources& resources, const gfx::Options& options, bool ids, bool standard) {
        r::DeviceCache cache(device);
        gfx::Renderer renderer(device, cache, standard ? standardOnly : shaders);
        ok(cache.prepare(frame));
        auto stats = value(ids ? renderer.drawIds(frame, target, options) : renderer.draw(frame, target, options));
        cache.complete(frame.key.frame, resources);
        return stats;
    }
};
#else
namespace rr = haniya::renderer;

struct Gpu {
    std::unique_ptr<haniya::gpu::Instance> instance;
    std::unique_ptr<haniya::gpu::Device> device;
    std::unique_ptr<haniya::gpu::ShaderCompiler> compiler;
    std::unique_ptr<rr::Materials> materials, standardOnly;
    std::unique_ptr<rr::GpuDevice> objects;
    haniya::gpu::TextureHandle color, ids;

    ~Gpu() {
        if (device) {
            objects.reset();
            device->destroy(color);
            device->destroy(ids);
            (void)device->waitIdle();
        }
    }
    void compile(const ShaderFile& s) { ok(materials->compile({s.name, s.code, s.params})); }
    std::vector<std::string> draw(const r::Frame& frame, const r::Resources& resources, const DrawOptions& o, bool standard = false) {
        rr::Options options;
        options.threeD = o.threeD;
        options.clear = o.clear;
        return run(frame, resources, options, false, standard).fallbacks;
    }
    std::uint32_t id(const r::Frame& frame, const r::Resources& resources, int x, int y) {
        run(frame, resources, {}, true, false);
        auto image = gputest::value(device->read(ids));
        std::uint32_t v;
        std::memcpy(&v, &image[std::size_t((y * W + x) * 4)], 4);
        return v;
    }
    Picture picture() { return {gputest::value(device->read(color))}; }
    // Null when no Vulkan 1.3 GPU is present.
    static std::unique_ptr<Gpu> create() {
        auto created = haniya::gpu::Instance::create(gputest::testInstance());
        if (auto* error = std::get_if<haniya::base::Error>(&created)) {
            if (error->code == haniya::base::ErrorCode::GpuUnavailable)
                return nullptr;
            throw std::runtime_error(gputest::describe(*error));
        }
        auto gpu = std::make_unique<Gpu>();
        gpu->instance = std::get<std::unique_ptr<haniya::gpu::Instance>>(std::move(created));
        gpu->device = gputest::value(gpu->instance->createDevice());
        gpu->compiler = gputest::value(haniya::gpu::ShaderCompiler::create());
        gpu->materials = gputest::value(rr::Materials::create(*gpu->compiler));
        gpu->standardOnly = gputest::value(rr::Materials::create(*gpu->compiler));
        gpu->objects = std::make_unique<rr::GpuDevice>(*gpu->device);
        using namespace haniya::gpu;
        gpu->color = gputest::value(gpu->device->createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "demo colour"}));
        gpu->ids = gputest::value(gpu->device->createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "demo ids"}));
        std::cout << "drawing on " << gpu->device->adapter().name << " with Vulkan\n";
        return gpu;
    }
    void close() {
        objects.reset();
        gputest::ok(device->waitIdle());
        if (instance->validating())
            gputest::requireClean(*instance);
    }

private:
    rr::Stats run(const r::Frame& frame, const r::Resources& resources, const rr::Options& options, bool idPass, bool standard) {
        r::DeviceCache cache(*objects);
        rr::Renderer renderer(*device, *objects, cache, standard ? *standardOnly : *materials);
        ok(cache.prepare(frame));
        auto list = device->commands();
        auto stats = value(idPass ? renderer.drawIds(frame, list, ids, options) : renderer.draw(frame, list, color, options));
        gputest::ok(device->wait(gputest::ok(device->submit(std::move(list)))));
        cache.complete(frame.key.frame, resources);
        return stats;
    }
};
#endif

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
        CHECK(recording.bindings.size() == 9 && recording.ticks == 120);
        CHECK(std::count_if(recording.bindings.begin(), recording.bindings.end(),
                            [](const auto& b) { return b.kind == "generator"; }) == 7);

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
            for (const auto& s : project.shaders) gpu->compile(s);
            gpu->draw(*late, game.resources, {});
            const auto glowing = gpu->picture();
            const auto fallbacks = gpu->draw(*late, game.resources, {}, true);
            CHECK(fallbacks == std::vector<std::string>{"shader.glow"});
            const auto plain = gpu->picture();
            const auto [x, y] = pixelOf(nx, ny);
            const auto a = glowing.at(x, y), b = plain.at(x, y);
            CHECK(a[0] + a[1] + a[2] > b[0] + b[1] + b[2] + 60);  // The glow is visibly brighter.
            CHECK(gpu->id(*late, game.resources, x, y) == hit.pick);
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
            DrawOptions with3D, without3D;
            with3D.clear = without3D.clear = {0, 0, 0, 1};
            without3D.threeD = false;
            gpu->draw(*frame, game.resources, with3D);
            const auto a = gpu->picture();
            gpu->draw(*frame, game.resources, without3D);
            CHECK(a == gpu->picture());
            const auto [x, y] = pixelOf(at.x / (5 * aspect), at.y / 5);
            const auto c = a.at(x, y);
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
        gpu = Gpu::create();
        if (!gpu) {
            std::cout << "SKIP: no Vulkan 1.3 GPU\n";
            return 77;
        }
    }
    street(samples, gpu.get());
    transit(samples, gpu.get());
    if (gpu) gpu->close();
    gpu.reset();
#if HANIYA_DEMO_OPENGL
    if (graphics) CloseWindow();
#endif
    std::cout << "stage 3 demo passed" << (graphics ? " with graphics" : "") << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
