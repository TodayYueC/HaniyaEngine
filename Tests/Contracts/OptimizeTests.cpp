// What saves drawing time must not show: shared copies, one call for many meshes, levels of detail and clusters,
// each switched off and on over the same scene, in colour and in pick ids, before and after the game edits single objects.
#include "RendererTestSupport.hpp"
#include <haniya/content/Geometry.hpp>
#include <haniya/content/Levels.hpp>

#include <cmath>
#include <cstring>
#include <map>
#include <string_view>

using namespace renderertest;

namespace {
constexpr std::uint32_t width = 320, height = 200;

// A ball with bumps, so that no two are alike and every triangle matters a little.
r::MeshData ball(std::uint32_t segments, float phase, bool painted = false) {
    auto m = value(haniya::content::sphere(1, segments, segments / 2, {}));
    for (auto& p : m.positions) {
        const float k = 1 + .08f * std::sin(p.x * 5 + phase) * std::cos(p.y * 4);
        p = {p.x * k, p.y * k, p.z * k};
    }
    m.normals.clear();
    ok(r::computeNormals(m));
    if (painted)
        for (const auto& p : m.positions) m.colors.push_back({.5f + .5f * p.x, .5f, .5f + .5f * p.z, 1});
    return m;
}

struct Scene {
    r::World world;
    r::Resources resources;
    std::vector<r::EntityHandle> small;
    std::vector<r::MeshHandle> meshes;
    r::EntityHandle large, camera;
    r::MeshHandle largeMesh;
    r::MaterialHandle red, blue;

    explicit Scene(bool share) : resources([&] { r::Limits l; l.shareEqual = share; return l; }()) {
        ok(r::install(world));
        auto tx = resources.begin();
        r::MaterialData m;
        m.baseColor = {.8f, .3f, .2f, 1};
        red = value(tx.material(m, "red"));
        m.baseColor = {.2f, .4f, .9f, 1};
        blue = value(tx.material(m, "blue"));
        // Forty objects with forty meshes, of which eight are different; every third one has vertex colours.
        for (int i = 0; i < 40; ++i) {
            auto data = ball(16, float(i % 8), i % 8 % 3 == 0);
            ok(haniya::content::addLevels(data));
            CHECK(data.levels.size() >= 2);
            meshes.push_back(value(tx.mesh(std::move(data), "ball " + std::to_string(i))));
        }
        auto big = ball(280, 3);
        ok(haniya::content::addLevels(big));
        CHECK(big.clusters.size() >= 4 && !big.levels.empty());
        largeMesh = value(tx.mesh(std::move(big), "large"));
        ok(tx.commit());
        for (int i = 0; i < 40; ++i) {
            small.push_back(value(world.create()));
            ok(world.add(small.back(), makeInst(meshes[std::size_t(i)], i % 2 ? red : blue)));
            ok(world.setTransform(small.back(), {{float(i % 10) * 1.6f - 7.2f, float(i / 10) * 1.6f - 2.4f, 0}, {}, {.6f, i % 5 ? .6f : -.6f, .6f}}));
        }
        large = value(world.create());
        ok(world.add(large, makeInst(largeMesh, red)));
        place(-6);
        camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 9}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.fovY = .9f;
        lens.farPlane = 2000;
        ok(world.add(camera, lens));
        const auto sun = value(world.create());
        ok(world.setTransform(sun, {{0, 0, 0}, haniya::base::axisAngle({1, 0, 0}, -.7f), {1, 1, 1}}));
        r::Light light;
        light.castShadows = true;
        ok(world.add(sun, light));
    }
    // Turned and stretched, partly outside the picture.
    void place(float z) { ok(world.setTransform(large, {{5, 1, z}, haniya::base::axisAngle({0, 1, 0}, .8f), {5, 3, 4}})); }
};

struct Picture {
    std::vector<std::uint8_t> color, ids;
    rr::Stats stats;
};

// A scene and all that a device holds of it.
struct Screen {
    Device& device;
    rr::Materials& materials;
    Scene s;
    rr::GpuDevice objects{device};
    r::DeviceCache cache{objects};
    rr::Renderer renderer{device, objects, cache, materials};
    std::uint64_t frame = 0;

    Screen(Device& d, rr::Materials& m, bool share) : device(d), materials(m), s(share) {}

    Picture draw(const rr::Options& options) {
        auto shot = value(r::extract(s.world, s.resources, ++frame));
        ok(cache.prepare(*shot));
        const auto color = value(device.createTexture({width, height, Format::RGBA8Unorm, RenderTarget | CopySource, "color"}));
        const auto ids = value(device.createTexture({width, height, Format::R32Uint, RenderTarget | CopySource, "ids"}));
        Picture out;
        auto list = device.commands();
        out.stats = value(renderer.draw(*shot, list, color, options));
        (void)value(renderer.drawIds(*shot, list, ids, options));
        ok(device.submit(std::move(list)));
        ok(device.waitIdle());
        out.color = value(device.read(color));
        out.ids = value(device.read(ids));
        // Numbers are given anew in each frame; what they name is what has to agree.
        std::map<std::uint32_t, std::uint32_t> names{{0, 0}};
        for (const auto& item : shot->items) names[item.pick] = item.entity.slot + 1;
        for (std::size_t i = 0; i < out.ids.size(); i += 4) {
            std::uint32_t id;
            std::memcpy(&id, &out.ids[i], 4);
            std::memcpy(&out.ids[i], &names.at(id), 4);
        }
        cache.complete(frame, s.resources);
        device.destroy(color);
        device.destroy(ids);
        return out;
    }
};

// Pixels that differ by more than `by` in some channel.
std::size_t differ(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int by) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < a.size(); i += 4) {
        bool off = false;
        for (int k = 0; k < 4; ++k) off |= std::abs(int(a[i + k]) - int(b[i + k])) > by;
        n += off;
    }
    return n;
}

std::map<std::uint32_t, int> pixelsOf(const Picture& p) {
    std::map<std::uint32_t, int> out;
    for (std::size_t i = 0; i < p.ids.size(); i += 4) {
        std::uint32_t id;
        std::memcpy(&id, &p.ids[i], 4);
        ++out[id];
    }
    return out;
}

rr::Options with(bool merge, float levels) {
    rr::Options o;
    o.clear = {0, 0, 0, 1};
    o.mergeDraws = merge;
    o.levelOfDetail = levels;
    return o;
}

// All that costs nothing to see: exactly the same picture. Levels may move an outline by a pixel.
void compare(Screen& shared, Screen& own, const char* what) {
    const auto plain = own.draw(with(false, 0));
    const auto merged = own.draw(with(true, 0));
    CHECK(merged.color == plain.color && merged.ids == plain.ids);
    const auto together = shared.draw(with(true, 0));
    CHECK(together.color == plain.color && together.ids == plain.ids);
    const auto all = shared.draw(with(true, 1));
    const auto off = differ(all.color, plain.color, 24), moved = differ(all.ids, plain.ids, 0);
    std::cout << what << ": calls " << plain.stats.drawCalls << " -> " << merged.stats.drawCalls << " -> " << together.stats.drawCalls << ", pixels off "
              << off << ", ids moved " << moved << "\n";
    CHECK(merged.stats.drawCalls < plain.stats.drawCalls && together.stats.drawCalls <= merged.stats.drawCalls);
    CHECK(off < width * height / 100 && moved < width * height / 100);
    // However coarse it gets, everything stays in the picture.
    const auto before = pixelsOf(plain), coarse = pixelsOf(shared.draw(with(true, 1000)));
    for (const auto& [entity, pixels] : before)
        if (pixels > 60) CHECK(coarse.contains(entity));
}

void scenes(Device& device, rr::Materials& materials) {
    Screen shared(device, materials, true), own(device, materials, false);
    compare(shared, own, "at first");
    CHECK(shared.cache.stats().live + 30 < own.cache.stats().live);
    std::cout << "bytes on the device: " << own.objects.uploadedBytes() << " -> " << shared.objects.uploadedBytes() << "\n";

    const auto both = [&](auto&& edit) { edit(shared.s), edit(own.s); };
    // One object of many that are drawn together: moved, painted, reshaped, gone.
    both([](Scene& s) { ok(s.world.setTransform(s.small[11], {{0, 0, 2}, {}, {1, 1, 1}})); });
    compare(shared, own, "moved");
    both([](Scene& s) { s.world.find<r::MeshInstance>(s.small[11])->materials[0] = s.blue; });
    compare(shared, own, "painted");
    both([](Scene& s) {
        auto tx = s.resources.begin();
        const haniya::base::Vec3 far{0, 2.5f, 0};
        ok(tx.updateVertices(s.meshes[11], 0, std::as_bytes(std::span(&far, 1))));
        ok(tx.commit());
    });
    compare(shared, own, "reshaped");  // Nineteen has the same shape, and keeps it.
    both([](Scene& s) { ok(s.world.destroy(s.small[11])); ok(s.world.destroy(s.small[12])); });
    compare(shared, own, "gone");

    // The large one from near to far: clusters, then levels of the whole.
    for (const float z : {-1.f, -20.f, -120.f, -900.f}) {
        both([z](Scene& s) { s.place(z); });
        compare(shared, own, "distance");
    }
    // Two pictures of one list between which the plan changes: what the first one reads stays until both are drawn.
    both([](Scene& s) { s.place(-6); });
    {
        const auto color = value(shared.device.createTexture({width, height, Format::RGBA8Unorm, RenderTarget | CopySource, "color"}));
        auto list = shared.device.commands();
        for (const std::size_t gone : {13u, 14u}) {
            auto shot = value(r::extract(shared.s.world, shared.s.resources, ++shared.frame));
            ok(shared.cache.prepare(*shot));
            (void)value(shared.renderer.draw(*shot, list, color, with(true, 1)));
            ok(shared.s.world.destroy(shared.s.small[gone]));
        }
        ok(shared.device.submit(std::move(list)));
        ok(own.s.world.destroy(own.s.small[13]));
        ok(own.s.world.destroy(own.s.small[14]));
        compare(shared, own, "one list");
    }
    // Edited by the game it is drawn in full again, exactly.
    both([](Scene& s) {
        s.place(-6);
        auto tx = s.resources.begin();
        const haniya::base::Vec3 point{0, 1.6f, 0};
        ok(tx.updateVertices(s.largeMesh, 0, std::as_bytes(std::span(&point, 1))));
        ok(tx.commit());
        CHECK(s.resources.mesh(s.largeMesh)->levels.empty() && s.resources.mesh(s.largeMesh)->clusters.empty());
    });
    const auto edited = shared.draw(with(true, 1)), full = own.draw(with(false, 0));
    CHECK(edited.color == full.color && edited.ids == full.ids);
}
}  // namespace

int main(int argc, char** argv) try {
    const bool requireValidation = argc == 2 && std::string_view(argv[1]) == "--require-validation";
    CHECK(argc == 1 || requireValidation);
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created); error && error->code == ErrorCode::GpuUnavailable) {
        std::cout << "SKIP: " << describe(*error) << '\n';
        return 77;
    }
    auto instance = value(std::move(created));
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        CHECK(!requireValidation || instance->validating());
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        auto device = value(instance->createDevice(adapter.index));
        scenes(*device, *materials);
        ++tested;
    }
    if (!tested) {
        std::cout << "SKIP: no usable Vulkan adapter\n";
        return 77;
    }
    requireClean(*instance);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
