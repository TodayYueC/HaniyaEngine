// Links only the player-side library. The variant checks do not need a Vulkan driver.
#include "GpuSupport.hpp"
#include "../../Engine/Renderer/Materials.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Baked.hpp>

#include <algorithm>
#include <cstring>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace {
void variants() {
    CHECK(value(rr::bakedMaterials())->compilations() == 0);
    auto missing = [](const std::string& group, const std::string& name) {
        auto data = rr::detail::bakedShaders();
        auto& module = group == "standard"   ? data->entries.at("").shader
                     : group == "culling"    ? data->cull
                     : group == "clusters"   ? data->clusters
                     : group == "ibl"        ? data->ibl
                                             : data->atmosphere;
        CHECK(std::erase_if(module.entries, [&](const auto& e) { return e.name == name; }) == 1);
        auto error = failure(rr::Materials::Impl::load(std::move(data)));
        CHECK(error.path == "shader." + group + "." + name);
        CHECK(error.message.find("missing") != std::string::npos);
    };
    for (auto name : {"vertexMain", "fragmentMain", "idVertexMain", "idMain", "shadowVertexMain", "shadowMain", "unlitMain"})
        missing("standard", name);
    for (auto name : {"flagMain", "scanMain", "scatterMain"})
        missing("culling", name);
    missing("clusters", "clusterMain");
    for (auto name : {"envSkyMain", "envMipMain", "irradianceMain", "prefilterMain", "brdfLutMain"})
        missing("ibl", name);
    for (auto name : {"fsVert", "defaultSkyFrag", "bloomDownFrag", "bloomUpFrag", "tonemapFrag"})
        missing("atmosphere", name);

    auto data = rr::detail::bakedShaders();
    data->entries["custom"] = {};
    CHECK(failure(rr::Materials::Impl::load(std::move(data))).path == "shader.custom.vertexMain");
    data = rr::detail::bakedShaders();
    data->clusters.entries.front().stage = Stage::Vertex;
    CHECK(failure(rr::Materials::Impl::load(std::move(data))).path == "shader.clusters.clusterMain");
    data = rr::detail::bakedShaders();
    data->clusters.entries.front().spirv = data->cull.entries.front().spirv;
    CHECK(failure(rr::Materials::Impl::load(std::move(data))).path == "shader.clusters.clusterMain");
    data = rr::detail::bakedShaders();
    data->clusters.entries.front().spirv.clear();
    CHECK(failure(rr::Materials::Impl::load(std::move(data))).path == "shader.clusters.clusterMain");
}

void draw(Device& device) {
    auto materials = value(rr::bakedMaterials());
    r::World world;
    r::Resources resources;
    ok(r::install(world));
    r::MeshData triangle;
    triangle.positions = {{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}};
    triangle.indices = {0, 1, 2};
    r::MaterialData red;
    red.baseColor = {1, 0, 0, 1};
    red.unlit = true;
    auto txn = resources.begin();
    r::MeshInstance item;
    item.mesh = value(txn.mesh(std::move(triangle), "triangle"));
    item.materials[0] = value(txn.material(red, "red"));
    ok(txn.commit());
    ok(world.add(value(world.create()), item));
    auto camera = value(world.create());
    ok(world.setTransform(camera, haniya::world::Transform{{0, 0, 2}, {}, {1, 1, 1}}));
    ok(world.add(camera, r::Lens{}));
    r::Light sun;
    sun.castShadows = true;
    ok(world.add(value(world.create()), sun));
    r::Light point;
    point.kind = r::LightKind::Point;
    ok(world.add(value(world.create()), point));
    auto frame = value(r::extract(world, resources, 1));
    rr::GpuDevice objects(device);
    r::DeviceCache cache(objects);
    rr::Renderer renderer(device, objects, cache, *materials);
    ok(cache.prepare(*frame));
    constexpr std::uint32_t size = 64;
    auto color = value(device.createTexture({size, size, Format::RGBA8Unorm, RenderTarget | CopySource, "color"}));
    auto ids = value(device.createTexture({size, size, Format::R32Uint, RenderTarget | CopySource, "ids"}));
    auto list = device.commands();
    auto stats = value(renderer.draw(*frame, list, color));
    CHECK(stats.fallbacks.empty() && stats.dispatches >= 4);
    CHECK(std::find(stats.passes.begin(), stats.passes.end(), "shadows") != stats.passes.end());
    ok(device.submit(std::move(list)));
    CHECK(near(pixel(value(device.read(color)), size, 32, 32), {255, 0, 0, 255}));
    auto picks = device.commands();
    value(renderer.drawIds(*frame, picks, ids));
    ok(device.submit(std::move(picks)));
    auto bytes = value(device.read(ids));
    std::uint32_t id{};
    std::memcpy(&id, bytes.data() + (32 * size + 32) * 4, sizeof(id));
    CHECK(id && id == frame->items.at(0).pick);
    // Verify baked Atmosphere{} (default sky + IBL + Bloom + AgX + fog) runs with zero Slang compilations and caches IBL.
    rr::Options atmOpt;
    atmOpt.resources = &resources;
    atmOpt.atmosphere = rr::Atmosphere{};
    atmOpt.atmosphere->ibl.envSize = 32;
    atmOpt.atmosphere->ibl.irradianceSize = 16;
    atmOpt.atmosphere->ibl.prefilterSize = 32;
    {
        auto l1 = device.commands();
        auto s1 = value(renderer.draw(*frame, l1, color, atmOpt));
        CHECK(s1.fallbacks.empty() && s1.iblRebuilds == 1);
        ok(device.submit(std::move(l1)));
        ok(device.waitIdle());
        const auto skyPx = pixel(value(device.read(color)), size, 2, 2);
        CHECK(skyPx[0] > 0 || skyPx[1] > 0 || skyPx[2] > 0);
    }
    {
        auto l2 = device.commands();
        auto s2 = value(renderer.draw(*frame, l2, color, atmOpt));
        CHECK(s2.fallbacks.empty() && s2.iblRebuilds == 0);
        ok(device.submit(std::move(l2)));
        ok(device.waitIdle());
    }
    CHECK(materials->compilations() == 0);
    cache.complete(1, resources);
    device.destroy(ids);
    device.destroy(color);
}
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--variants") {
        variants();
        return 0;
    }
    const bool required = argc == 2 && std::string_view(argv[1]) == "--require-validation";
    CHECK(argc == 1 || required);
    auto result = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&result); error && error->code == ErrorCode::GpuUnavailable && !required) {
        std::cout << "SKIP: " << error->message << '\n';
        return 77;
    }
    auto instance = value(std::move(result));
    CHECK(!required || instance->validating());
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable())
            continue;
        DeviceOptions options;
        options.adapter = adapter.index;
        auto device = value(instance->createDevice(options));
        draw(*device);
        ok(device->waitIdle());
        ++tested;
    }
    CHECK(tested > 0);
    requireClean(*instance);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
