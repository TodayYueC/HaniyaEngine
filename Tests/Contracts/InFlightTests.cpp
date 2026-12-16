// G04-P5: replay the same snapshots serially and on a rebuilt Vulkan device
// without waiting between submissions. Each frame owns its colour and ID targets.
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cstring>
#include <memory>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace {
struct Step {
    std::uint32_t width, height;
    int x;
};
constexpr Step steps[] = {{96, 64, -1}, {96, 64, 1}, {144, 96, -1}, {96, 64, 1}};

struct Scene {
    r::World world;
    r::Resources resources;
    r::EntityHandle front, back;
    std::array<std::shared_ptr<const r::Frame>, std::size(steps)> frames;

    Scene() {
        ok(r::install(world));
        r::MeshData quad;
        quad.positions = {{-.5f, -.5f, 0}, {.5f, -.5f, 0}, {.5f, .5f, 0}, {-.5f, .5f, 0}};
        quad.indices = {0, 1, 2, 0, 2, 3};
        r::MaterialData material;
        material.shader = "flight";
        auto tx = resources.begin();
        r::MeshInstance pane;
        pane.mesh = value(tx.mesh(std::move(quad), "quad"));
        pane.materials[0] = value(tx.material(material, "flight"));
        ok(tx.commit());

        front = value(world.create());
        pane.params = {1, 0, 0, 0};
        ok(world.add(front, pane));
        back = value(world.create());
        pane.params = {0, 1, 0, 0};
        ok(world.add(back, pane));
        ok(world.setTransform(back, {{0, 0, 0}, {}, {4, 2, 1}}));
        const auto camera = value(world.create());
        ok(world.setTransform(camera, {{0, 0, 6}, {}, {1, 1, 1}}));
        r::Lens lens;
        lens.orthographic = true;
        lens.height = 4;
        ok(world.add(camera, lens));

        r::FrameExtractor extractor;
        for (std::size_t i = 0; i < frames.size(); ++i) {
            ok(world.setTransform(front, {{float(steps[i].x), 0, 1}, {}, {1, 1, 1}}));
            frames[i] = value(extractor.extract(world, resources, i + 1));
        }
    }
};

struct Targets {
    TextureHandle color, ids;
    Ticket ticket;
};
struct Picture {
    std::vector<std::uint8_t> color, ids;
    bool operator==(const Picture&) const = default;
};
using Pictures = std::array<Picture, std::size(steps)>;

void verify(const Scene& scene, std::size_t i, const Picture& image) {
    const auto [w, h, frontX] = steps[i];
    CHECK(image.color.size() == w * h * 4 && image.ids.size() == image.color.size());
    auto idAt = [&](std::uint32_t x, std::uint32_t y) {
        std::uint32_t id;
        std::memcpy(&id, image.ids.data() + (y * w + x) * 4, sizeof id);
        return id;
    };
    CHECK(idAt(1, 1) == 0 && near(pixel(image.color, w, 1, 1), {0, 0, 0, 255}));
    // The 6 x 4 view covers both probes. Only one is occluded by the moving pane.
    for (int x : {-1, 1}) {
        const auto px = x < 0 ? w / 3 : 2 * w / 3;
        const auto hit = value(scene.frames[i]->pick(0, float(x) / 3, 0, 1.5f));
        CHECK(hit.entity == (x == frontX ? scene.front : scene.back));
        CHECK(hit.pick != 0 && idAt(px, h / 2) == hit.pick);
        std::array<std::uint8_t, 4> expected{0, 0, 255, 255};
        if (x == frontX)
            expected = i < 2 ? std::array<std::uint8_t, 4>{255, 0, 0, 255}
                             : std::array<std::uint8_t, 4>{0, 255, 0, 255};
        CHECK(near(pixel(image.color, w, px, h / 2), expected));
    }
}

Pictures replay(Device& device, rr::Materials& materials, const Scene& scene, bool serial) {
    rr::GpuDevice objects(device);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(device, objects, cache, materials);
    rr::Options options;
    options.clear = {0, 0, 0, 1};
    std::array<Targets, std::size(steps)> targets{};
    Pictures pictures;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& s = steps[i];
        targets[i].color = value(device.createTexture({s.width, s.height, Format::RGBA8Unorm, RenderTarget | CopySource, "color"}));
        targets[i].ids = value(device.createTexture({s.width, s.height, Format::R32Uint, RenderTarget | CopySource, "ids"}));
    }
    auto finish = [&](std::size_t i) {
        const auto& t = targets[i];
        ok(device.wait(t.ticket));
        CHECK(device.done(t.ticket));
        cache.complete(scene.frames[i]->key.frame, scene.resources);
        pictures[i] = {value(device.read(t.color)), value(device.read(t.ids))};
        verify(scene, i, pictures[i]);
        ok(device.destroy(t.color));
        ok(device.destroy(t.ids));
    };

    ok(materials.compile({"flight", "float4 shade(Surface s) { return float4(s.instance.x, 0, s.instance.y, 1); }", {}}));
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& frame = *scene.frames[i];
        auto& t = targets[i];
        ok(cache.prepare(frame));
        if (i == 2) {
            ok(materials.compile({"flight", "float4 shade(Surface s) { return float4(0, s.instance.x, s.instance.y, 1); }", {}}));
        } else if (i == 3) {
            const auto error = materials.compile({"flight", "float4 shade(Surface s) { return missing; }", {}});
            CHECK(error && error->code == ErrorCode::Script && error->path == "shader.flight");
            CHECK(materials.has("flight"));
        }
        auto record = [&](CommandList& list) {
            const auto color = value(renderer.draw(frame, list, t.color, options));
            CHECK(color.fallbacks.empty() && color.instances == 2);
            CHECK(value(renderer.drawIds(frame, list, t.ids, options)).instances == 2);
            return color.uploadedInstances;
        };
        if (!serial && i == 1) {
            // Drop the moved instance's copy. Retrying the identical snapshot
            // must not assume that its new transform is already resident.
            auto abandoned = [&] {
                auto list = device.commands();
                CHECK(record(list) > 0);
                return list.submissionState();
            }();
            CHECK(abandoned && abandoned->load() == SubmissionState::Abandoned);
        }
        auto list = device.commands();
        const auto uploaded = record(list);
        if (!serial && i == 1)
            CHECK(uploaded > 0);
        t.ticket = value(device.submit(std::move(list)));
        CHECK(t.ticket && t.ticket.queue == Queue::Graphics);
        CHECK(i == 0 || t.ticket.value > targets[i - 1].ticket.value);
        if (serial)
            finish(i);
    }
    if (!serial) {
        CHECK(cache.stats().inFlight == targets.size());
        // No assumption about GPU speed: tickets may already be signalled.
        for (std::size_t i = 0; i < targets.size(); ++i)
            finish(i);
    }
    CHECK(cache.stats().inFlight == 0);
    return pictures;
}
}

int main(int argc, char** argv) try {
    const bool requireValidation = argc == 2 && std::string(argv[1]) == "--require-validation";
    CHECK(argc == 1 || requireValidation);
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created); error && error->code == ErrorCode::GpuUnavailable) {
        std::cout << "SKIP: " << describe(*error) << '\n';
        return 77;
    }
    auto instance = value(std::move(created));
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable())
            continue;
        CHECK(!requireValidation || instance->validating());
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        Scene scene;
        Pictures baseline;
        {
            auto device = value(instance->createDevice(adapter.index));
            baseline = replay(*device, *materials, scene, true);
        }
        {
            auto rebuilt = value(instance->createDevice(adapter.index));
            const auto delayed = replay(*rebuilt, *materials, scene, false);
            for (std::size_t i = 0; i < delayed.size(); ++i)
                CHECK(delayed[i] == baseline[i]);
        }
        ++tested;
    }
    if (!tested) {
        std::cout << "SKIP: no usable Vulkan adapter\n";
        return 77;
    }
    requireClean(*instance);
    std::cout << "in-flight: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
