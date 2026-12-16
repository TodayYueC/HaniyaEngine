// G04 workloads. Both backends consume the same World and extracted Frame.
#include "Engine/Glb.hpp"
#include "Graphics/FrameRenderer.hpp"
#include <haniya/text/Labels.hpp>
#include <haniya/renderer/Renderer.hpp>
#include <haniya/gpu/Shaders.hpp>
#include <nlohmann/json.hpp>
#include <raylib.h>
#include <external/glad.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <type_traits>

namespace r = haniya::render;
namespace rr = haniya::renderer;
namespace g = haniya::gpu;
namespace t = haniya::text;
namespace gl = haniya::gfx;
using Pose = haniya::world::Transform;
using Q = haniya::base::Quat;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using Path = std::filesystem::path;
constexpr unsigned width = 960, height = 540;
constexpr float tau = 2 * std::numbers::pi_v<float>;

void check(r::Status s) {
    if (s)
        throw std::runtime_error(s->path + ": " + s->message);
}
template <class T> T take(r::Result<T> v) {
    if (auto *e = std::get_if<r::Error>(&v))
        check(*e);
    return std::get<T>(std::move(v));
}
double ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}
Q pitch(float a) {
    return {std::sin(a / 2), 0, 0, std::cos(a / 2)};
}
Q yaw(float a) {
    return {0, std::sin(a / 2), 0, std::cos(a / 2)};
}

void quad(r::MeshData &m, float x, float y, r::Color color = {}) {
    const auto i = unsigned(m.positions.size());
    m.positions.insert(m.positions.end(), {{x, y, 0}, {x + 1, y, 0}, {x + 1, y + 1, 0}, {x, y + 1, 0}});
    m.uvs.insert(m.uvs.end(), {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
    m.colors.insert(m.colors.end(), 4, color);
    m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
}
template <class T> void readArray(std::ifstream &in, std::vector<T> &v, std::size_t count) {
    v.resize(count);
    in.read(reinterpret_cast<char *>(v.data()), std::streamsize(count * sizeof(T)));
}

struct Scene {
    int kind;
    r::World world;
    r::Resources resources;
    r::EntityHandle camera;
    r::MeshHandle plane;
    std::unique_ptr<t::Library> fonts;
    std::unique_ptr<t::Labels> labels;
    std::vector<r::EntityHandle> trains;
    std::ifstream stream;
    Json data;
    std::vector<r::TextureHandle> textures;
    std::vector<r::MaterialHandle> materials;
    std::vector<std::pair<r::EntityHandle, int>> props;
    std::size_t cursor = 0;

    Scene(int scene, const Path &path) : kind(scene) {
        check(r::install(world));
        camera = entity({});
        r::Lens lens;
        lens.orthographic = kind == 3;
        lens.height = 180;
        check(world.add(camera, lens));
        r::MeshData m;
        quad(m, -.5f, -.5f);
        plane = mesh(std::move(m));
        if (kind == 1)
            street();
        else if (kind == 3)
            transit();
        else
            bistro(path);
    }
    r::EntityHandle entity(Pose pose) {
        auto e = take(world.create());
        check(world.setTransform(e, pose));
        return e;
    }
    r::MeshHandle mesh(r::MeshData m) {
        auto tx = resources.begin();
        auto h = take(tx.mesh(std::move(m)));
        check(tx.commit());
        return h;
    }
    r::MaterialHandle material(r::Color c, bool unlit = false) {
        r::MaterialData m;
        m.baseColor = c;
        m.unlit = unlit;
        auto tx = resources.begin();
        auto h = take(tx.material(m));
        check(tx.commit());
        return h;
    }
    r::EntityHandle place(Pose p, r::MeshHandle h, r::MaterialHandle mat, int layer = -1, r::Color tint = {}) {
        auto e = entity(p);
        r::MeshInstance i;
        i.mesh = h;
        i.materials[0] = mat;
        i.tint = tint;
        i.castShadows = layer < 0;
        check(world.add(e, i));
        if (layer >= 0)
            check(world.add(e, r::Canvas{layer, 0}));
        return e;
    }
    void sun(bool shadow) {
        r::Light l;
        l.castShadows = shadow;
        l.intensity = 2;
        check(world.add(entity({{}, yaw(.55f) * pitch(-.95f)}), l));
    }
    void street() {
        // Street's painted avenues and box buildings, with tiled facades on both sides.
        r::MeshData box;
        for (int face = 0; face < 6; ++face) {
            auto q = face < 4 ? yaw(face * tau / 4) : pitch(face == 4 ? tau / 4 : -tau / 4);
            quad(box, -.5f, -.5f);
            for (auto j = box.positions.size() - 4; j < box.positions.size(); ++j) {
                box.positions[j].z = .5f;
                box.positions[j] = haniya::base::rotate(q, box.positions[j]);
            }
        }
        auto cube = mesh(std::move(box));
        auto wall = material({.44f, .49f, .55f}), glass = material({.09f, .27f, .48f});
        auto asphalt = material({.12f, .13f, .15f}), paint = material({1, .85f, .52f});
        place({{0, -.1f, 0}, {}, {230, .2f, 360}}, cube, asphalt);
        for (int lane = 0; lane < 5; ++lane) {
            const float x = (lane - 2) * 42.f;
            for (int k = -30; k < 30; ++k)
                place({{x, .01f, 6.f * k}, pitch(-tau / 4), {.16f, 3, 1}}, plane, paint);
            for (int k = 0; k < 20; ++k)
                for (int side : {-1, 1}) {
                    const float z = 16.f * k - 152, h = 27.f + (k * 13 + lane * 17 + side) % 10;
                    place({{x + side * 13.f, h / 2, z}, {}, {12, h, 14}}, cube, wall);
                    for (int j = 0; j < 250; ++j) {
                        auto e = place({{x + side * 6.98f, (j / 10 + .5f) * h / 25, z + (j % 10 - 4.5f) * 1.34f},
                                        yaw(-side * tau / 4),
                                        {1, .78f, 1}},
                                       plane, glass);
                        world.find<r::MeshInstance>(e)->castShadows = false;
                    }
                }
        }
        r::MeshData tree;
        const auto model = haniya::loadGlb(Path(HANIYA_SAMPLES) / "Models/spruce.glb");
        for (auto &v : model.vertices) {
            tree.indices.push_back(unsigned(tree.positions.size()));
            tree.positions.push_back({v.position[0], v.position[1], v.position[2]});
            tree.normals.push_back({v.normal[0], v.normal[1], v.normal[2]});
            tree.colors.push_back({v.color[0], v.color[1], v.color[2]});
        }
        auto spruce = mesh(std::move(tree));
        auto white = material({});
        for (int j = 0; j < 500; ++j)
            place({{(j % 5 - 2) * 42.f + (j % 2 ? 5.f : -5.f), 2, 3.f * (j / 5) - 150}, {}, {3, 4, 3}}, spruce, white);
        sun(true);
        for (int j = 0; j < 64; ++j) {
            r::Light l;
            l.kind = r::LightKind::Point;
            l.intensity = 8;
            l.color = {1, .57f, .23f};
            l.range = 18;
            check(world.add(entity({{(j % 5 - 2) * 42.f, 5, 23.f * (j / 5) - 138}}), l));
        }
    }
    void transit() {
        check(t::install(world));
        fonts = take(t::Library::create());
        const auto font = take(fonts->loadFile(HANIYA_FONT_SANS));
        labels = take(t::Labels::create(*fonts, resources));
        auto flat = material({}, true);
        // Chunked tiles share geometry. Four local lights per district are baked into tile colours.
        r::MeshData tiles;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                float dx = float(x % 16 - 8), dy = float(y % 16 - 8);
                float f = std::exp(-(dx * dx + dy * dy) / 28) + ((x + y) % 2) * .06f;
                quad(tiles, float(x), float(y), {.015f + f * .06f, .03f + f * .13f, .07f + f * .19f});
            }
        auto chunk = mesh(std::move(tiles));
        for (int i = 0; i < 256; ++i)
            place({{32.f * (i % 16) - 256, 32.f * (i / 16) - 256, 0}}, chunk, flat, 0);
        for (int i = 0; i < 100000; ++i)
            place({{float(i % 400) - 200, 2.f * (i / 400) - 250, 0}, {}, {.45f, .65f, 1}}, plane, flat, 1, {.14f, .34f, .44f});
        // Transit loops, with one moving train and four stops each.
        for (int i = 0; i < 500; ++i) {
            const float x = 16.f * (i % 25) - 192, y = 20.f * (i / 25) - 190;
            for (int j = 0; j < 4; ++j) {
                const float sx = j < 2 ? -6.f : 6.f, sy = j == 1 || j == 2 ? 3.f : -3.f;
                place({{x + (j % 2 ? 0 : sx), y + (j % 2 ? sy : 0), 0}, {}, j % 2 ? r::Vec3{12, .25f, 1} : r::Vec3{.25f, 6, 1}}, plane,
                      flat, 2, {.1f, .85f, .58f});
                auto e = entity({{x + sx - 1, y + sy + 1, 0}});
                t::Label label;
                label.font = font;
                label.text = "S" + std::to_string(i * 4 + j);
                label.size = 1.35f;
                check(world.add(e, label));
                check(world.add(e, r::Canvas{4, 0}));
            }
            trains.push_back(place({}, plane, flat, 3, {1, .42f, .06f}));
        }
        check(labels->update(world));
        if (labels->stats().labels != 2000)
            throw std::runtime_error("missing labels");
    }

    r::TextureData loadTexture(int id) {
        auto &spec = data.at("textures").at(id);
        r::TextureData d;
        d.width = spec.at(0);
        d.height = spec.at(1);
        d.srgb = spec.at(2);
        stream.seekg(spec.at(3).get<std::streamoff>());
        readArray(stream, d.pixels, std::size_t(d.width) * d.height * 4);
        return d;
    }
    r::MaterialData surface(int id, const std::vector<r::TextureHandle> &handles) {
        const auto &spec = data.at("materials").at(id);
        auto c = spec.at("color").get<std::array<float, 4>>();
        r::MaterialData m;
        m.baseColor = {c[0], c[1], c[2], c[3]};
        m.metallic = spec.at("metallic");
        m.roughness = spec.at("roughness");
        m.doubleSided = spec.at("double");
        m.cutoff = spec.at("cutoff");
        if (spec.at("alpha") == "BLEND")
            m.alpha = r::AlphaMode::Blend;
        if (spec.at("alpha") == "MASK")
            m.alpha = r::AlphaMode::Mask;
        int base = spec.at("base"), normal = spec.at("normal");
        if (base >= 0)
            m.baseTexture = handles.at(base);
        if (normal >= 0)
            m.normalTexture = handles.at(normal);
        return m;
    }
    void bistro(const Path &path) {
        std::ifstream(path / "scene.json") >> data;
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(path / "data.bin", std::ios::binary);
        std::vector<r::MeshHandle> meshes;
        auto tx = resources.begin();
        for (const auto &desc : data.at("meshes")) {
            r::MeshData m;
            std::size_t n = desc.at(0);
            readArray(stream, m.positions, n);
            readArray(stream, m.normals, n);
            readArray(stream, m.uvs, n);
            readArray(stream, m.indices, desc.at(1));
            meshes.push_back(take(tx.mesh(std::move(m))));
        }
        while (textures.size() < data.at("textures").size())
            textures.push_back(take(tx.texture(loadTexture(int(textures.size())))));
        while (materials.size() < data.at("materials").size())
            materials.push_back(take(tx.material(surface(int(materials.size()), textures))));
        check(tx.commit());
        std::vector<r::EntityHandle> nodes;
        for (const auto &node : data.at("nodes")) {
            auto pos = node.value("translation", std::array<float, 3>{});
            auto rot = node.value("rotation", std::array<float, 4>{0, 0, 0, 1});
            auto scale = node.value("scale", std::array<float, 3>{1, 1, 1});
            Pose p{{pos[0], pos[1], pos[2]}, {rot[0], rot[1], rot[2], rot[3]}, {scale[0], scale[1], scale[2]}};
            if (node.contains("mesh")) {
                int index = node.at("mesh"), mat = data.at("meshes").at(index).at(2);
                nodes.push_back(place(p, meshes.at(index), materials.at(mat)));
                props.emplace_back(nodes.back(), mat);
            } else
                nodes.push_back(entity(p));
        }
        for (std::size_t i = 0; i < nodes.size(); ++i)
            for (auto child : data.at("nodes").at(i).value("children", std::vector<int>{}))
                check(world.setParent(nodes.at(child), nodes[i], false));
        sun(false);
    }
    // Stage a new set before rebinding. Previous GPU objects retire on cache completion.
    void reload() {
        auto next = textures;
        auto tx = resources.begin();
        for (int j = 0; j < 16; ++j) {
            auto i = cursor++ % textures.size();
            next[i] = take(tx.texture(loadTexture(int(i))));
        }
        auto replacements = materials;
        for (std::size_t i = 0; i < materials.size(); ++i) {
            auto m = surface(int(i), next);
            const auto &prev = *resources.material(materials[i]);
            if (m.baseTexture != prev.baseTexture || m.normalTexture != prev.normalTexture)
                replacements[i] = take(tx.material(m));
        }
        check(tx.commit());
        for (auto [e, i] : props)
            world.find<r::MeshInstance>(e)->materials[0] = replacements[i];
        for (std::size_t i = 0; i < materials.size(); ++i)
            if (materials[i] != replacements[i])
                check(resources.release(materials[i]));
        for (std::size_t i = 0; i < textures.size(); ++i)
            if (textures[i] != next[i])
                check(resources.release(textures[i]));
        textures.swap(next);
        materials.swap(replacements);
    }
    void step(float phase) {
        Pose p;
        if (kind == 1) {
            p = {{2 * std::sin(phase * tau), 7 + 3 * std::sin(phase * tau), 165 - 320 * phase},
                 yaw(.16f * std::sin(phase * tau * 2)) * pitch(.08f)};
        } else if (kind == 3) {
            p.position = {29 * std::sin(phase * tau), 88 * std::cos(phase * tau), 10};
            for (int i = 0; i < int(trains.size()); ++i) {
                float d = std::fmod(phase * 144 + i * .69f, 36.f);
                float x = d < 6 ? -6 : d < 18 ? d - 12 : d < 24 ? 6 : 30 - d;
                float y = d < 6 ? d - 3 : d < 18 ? 3 : d < 24 ? 21 - d : -3;
                check(world.setTransform(trains[i], {{16.f * (i % 25) - 192 + x, 20.f * (i / 25) - 190 + y, 0}}));
            }
        } else {
            p = {{-26.43f + 4 * std::sin(phase * tau), 3.16f, 11.17f}, yaw(-1.86f + .32f * std::sin(phase * tau))};
        }
        check(world.setTransform(camera, p));
    }
};

struct Sample {
    double record{}, submit{}, wait{}, gpu{};
    std::size_t draws{}, dispatches{}, triangles{};
    std::uint64_t allocated{}, uploaded{};
};

struct Vulkan {
    std::unique_ptr<g::Instance> instance = take(g::Instance::create({}));
    std::unique_ptr<g::Device> device;
    std::unique_ptr<g::ShaderCompiler> compiler = take(g::ShaderCompiler::create());
    std::unique_ptr<rr::Materials> shaders = take(rr::Materials::create(*compiler));
    rr::GpuDevice objects;
    r::DeviceCache cache{objects};
    rr::Renderer renderer;
    g::TextureHandle target;
    bool stages, reference;
    std::vector<g::StageTime> intervals;
    Vulkan(int id, bool profile, bool supersample)
        : device(take(instance->createDevice(g::DeviceOptions{unsigned(id), 32ull << 20, {}, true, profile}))), objects(*device),
          renderer(*device, objects, cache, *shaders), stages(profile), reference(supersample) {
        const auto scale = reference ? 2u : 1u;
        target = take(
            device->createTexture({width * scale, height * scale, g::Format::RGBA8Unorm, g::RenderTarget | g::CopySource, "G04"}));
        std::cout << device->adapter().name << std::endl;
    }
    ~Vulkan() { (void)device->destroy(target); }
    std::uint64_t bytes() { return device->stats().uploadedBytes; }
    void draw(const r::Frame &frame, Sample &s) {
        const auto a = Clock::now();
        auto list = device->commands();
        rr::Options options;
        options.clusteredLights = !reference;
        auto stats = take(renderer.draw(frame, list, target, options));
        if (!stats.fallbacks.empty())
            throw std::runtime_error("Vulkan shader fallback");
        const auto b = Clock::now();
        auto ticket = take(device->submit(std::move(list)));
        const auto c = Clock::now();
        check(device->wait(ticket));
        const auto d = Clock::now();
        s.record = ms(b - a);
        s.submit = ms(c - b);
        s.wait = ms(d - c);
        s.gpu = take(device->gpuTime(ticket));
        if (stages)
            intervals = take(device->stageTimes(ticket));
        s.draws = stats.drawCalls;
        s.dispatches = stats.dispatches;
        s.triangles = stats.inputTriangles;
        for (auto heap : device->memory())
            if (heap.deviceLocal)
                s.allocated += heap.allocated;
    }
    void capture(std::ostream &out) {
        auto pixels = take(device->read(target));
        out.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
    }
};

struct Window {
    Window() {
        SetTraceLogLevel(LOG_WARNING);
        SetConfigFlags(FLAG_WINDOW_HIDDEN);
        InitWindow(64, 64, "G04");
        if (!IsWindowReady() || !glGetQueryObjectui64v)
            throw std::runtime_error("OpenGL timer unavailable");
        std::cout << glGetString(GL_RENDERER) << std::endl;
    }
    ~Window() { CloseWindow(); }
};
struct OpenGL {
    Window window;
    gl::RaylibDevice objects;
    r::DeviceCache cache{objects};
    gl::Shaders shaders;
    gl::Renderer renderer{objects, cache, shaders};
    RenderTexture target = LoadRenderTexture(width, height);
    GLuint query{};
    OpenGL() { glGenQueries(1, &query); }
    ~OpenGL() {
        glDeleteQueries(1, &query);
        UnloadRenderTexture(target);
    }
    std::uint64_t bytes() { return 0; }
    void draw(const r::Frame &frame, Sample &s) {
        const auto a = Clock::now();
        glBeginQuery(GL_TIME_ELAPSED, query);
        auto stats = take(renderer.draw(frame, target));
        glEndQuery(GL_TIME_ELAPSED);
        const auto b = Clock::now();
        glFlush();
        const auto c = Clock::now();
        glFinish();
        const auto d = Clock::now();
        GLuint64 elapsed{};
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &elapsed);
        if (glGetError() != GL_NO_ERROR || !stats.fallbacks.empty())
            throw std::runtime_error("OpenGL draw failed");
        s.record = ms(b - a);
        s.submit = ms(c - b);
        s.wait = ms(d - c);
        s.gpu = double(elapsed) / 1e6;
        s.draws = stats.drawCalls;
        for (const auto &i : frame.items)
            s.triangles += i.count / 3;
    }
    void capture(std::ostream &out) {
        Image image = LoadImageFromTexture(target.texture);
        if (!image.data)
            throw std::runtime_error("readback failed");
        for (unsigned y = height; y > 0; --y)
            out.write(static_cast<const char *>(image.data) + (y - 1) * width * 4, width * 4);
        UnloadImage(image);
    }
};

template <class Backend>
void run(Backend &backend, int kind, const Path &path, const Path &output, int frames, Clock::time_point start) {
    std::ofstream csv;
    csv.exceptions(std::ios::badbit | std::ios::failbit);
    csv.open(output);
    csv << "frame,phase,simulation_ms,stream_ms,extract_ms,prepare_ms,record_ms,submit_ms,wait_ms,gpu_ms,total_ms,draws,dispatches,"
           "input_triangles,device_bytes,uploaded_bytes,objects\n";
    std::ofstream stages;
    if constexpr (std::is_same_v<Backend, Vulkan>) {
        if (backend.stages) {
            stages.exceptions(std::ios::failbit | std::ios::badbit);
            stages.open(output.string() + ".stages");
            stages << "frame,stage,gpu_ms\n";
        }
    }
    auto ready = Clock::now();
    Scene scene(kind, path);
    auto loaded = Clock::now();
    std::cout << "backend_ms=" << ms(ready - start) << " scene_ms=" << ms(loaded - ready) << std::endl;
    auto tour = loaded;
    for (int i = -5;; ++i) {
        if (i == 0)
            tour = Clock::now();
        float phase = i <= 0 ? 0.f : frames ? float(i) / frames : float(ms(Clock::now() - tour) / 60000.);
        if (phase >= 1)
            break;
        Sample s;
        auto bytes = backend.bytes();
        auto a = Clock::now();
        scene.step(phase);
        auto b = Clock::now();
        if (kind == 4 && i >= 0 && i % 3 == 0)
            scene.reload();
        auto c = Clock::now();
        auto frame = take(r::extract(scene.world, scene.resources, std::uint64_t(i + 6)));
        if (!frame->skipped.empty() || frame->items.empty())
            throw std::runtime_error("incomplete frame");
        auto d = Clock::now();
        check(backend.cache.prepare(*frame));
        auto e = Clock::now();
        backend.draw(*frame, s);
        backend.cache.complete(frame->key.frame, scene.resources);
        auto end = Clock::now();
        if (!s.draws || !std::isfinite(s.gpu) || s.gpu <= 0)
            throw std::runtime_error("missing GPU work");
        csv << i << ',' << phase << ',' << ms(b - a) << ',' << ms(c - b) << ',' << ms(d - c) << ',' << ms(e - d) << ',' << s.record
            << ',' << s.submit << ',' << s.wait << ',' << s.gpu << ',' << ms(end - a) << ',' << s.draws << ',' << s.dispatches << ','
            << s.triangles << ',' << s.allocated << ',' << backend.bytes() - bytes << ',' << backend.cache.stats().live << '\n';
        if constexpr (std::is_same_v<Backend, Vulkan>)
            for (const auto &interval : backend.intervals)
                stages << i << ',' << interval.name << ',' << interval.milliseconds << '\n';
        if (i == -1) {
            std::ofstream image;
            image.exceptions(std::ios::badbit | std::ios::failbit);
            image.open(output.string() + ".rgba", std::ios::binary);
            backend.capture(image);
        }
    }
    csv.close();
}

int main(int argc, char **argv) try {
    const bool stages = argc == 7 && std::string(argv[6]) == "--stages";
    const bool reference = argc == 7 && std::string(argv[6]) == "--reference";
    if (argc != 6 && !((stages || reference) && std::string(argv[1]) != "GL"))
        throw std::runtime_error("RenderTrial GL|adapter scene(1-4) BistroDir output.csv frames(0=60s) [--stages|--reference]");
    int kind = std::stoi(argv[2]), frames = std::stoi(argv[5]);
    if (kind < 1 || kind > 4 || frames < 0 || std::filesystem::exists(argv[4]))
        throw std::runtime_error("bad scene, frame count or existing output");
    auto start = Clock::now();
    if (std::string(argv[1]) == "GL") {
        OpenGL gl;
        run(gl, kind, argv[3], argv[4], frames, start);
    } else {
        Vulkan vk(std::stoi(argv[1]), stages, reference);
        run(vk, kind, argv[3], argv[4], frames, start);
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
