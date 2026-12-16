#include "GpuSupport.hpp"
#include "Apps/VulkanObservation.hpp"
#include <haniya/renderer/Baked.hpp>
#include <cmath>

namespace r = haniya::render;
using namespace gputest;

int main(int argc, char** argv) try {
    const bool requireValidation = argc == 2 && std::string_view(argv[1]) == "--require-validation";
    auto created = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&created); error && error->code == ErrorCode::GpuUnavailable && !requireValidation)
        return 77;
    auto instance = value(std::move(created));
    if (requireValidation) CHECK(instance->validating());
    auto materials = value(haniya::renderer::bakedMaterials());
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        auto device = value(instance->createDevice(adapter.index));
        r::Resources resources;
        r::World world;
        ok(r::install(world));
        const auto camera = value(world.create());
        ok(world.setTransform(camera, {{0,0,5}}));
        ok(world.add(camera, r::Lens{}));
        const auto entity = value(world.create());
        r::MeshData mesh;
        mesh.positions = {{-1,-1,0}, {1,-1,0}, {0,1,0}};
        mesh.indices = {0,1,2};
        r::MaterialData material;
        material.unlit = true;
        auto tx = resources.begin();
        r::MeshInstance pane;
        pane.mesh = value(tx.mesh(std::move(mesh), "triangle"));
        pane.materials[0] = value(tx.material(material, "paint"));
        ok(tx.commit());
        ok(world.add(entity, pane));

        haniya::VulkanObservation view(*device, *materials, resources, 64, 64);
        r::FrameExtractor extractor;
        auto submit = [&](unsigned i) {
            world.find<r::MeshInstance>(entity)->tint = {float(i==1),float(i==2),float(i==3),1};
            auto frame = value(extractor.extract(world, resources, i, nullptr, 10*i));
            ok(view.enqueue(frame));
            return frame->key;
        };
        auto first = submit(1), second = submit(2), third = submit(3);
        auto wrong = second;
        ++wrong.tick;
        CHECK(codeOf(view.read(wrong)) == ErrorCode::Expired);
        CHECK(codeOf(view.enqueue(value(extractor.extract(world, resources, 4)))) == ErrorCode::Exhausted);
        ok(world.destroy(entity));
        for (auto key : {third, first, second}) {
            auto image = value(view.read(key));
            CHECK(image.frame->key == key);
            constexpr auto center = 32 * 64 + 32;
            CHECK(image.rgba.at(center * 4 + key.frame - 1) == 255);
            CHECK(image.depth.at(center) > 0 && image.depth.at(center) < 1 && image.depth.front() == 1);
            const auto* item = image.frame->item(image.ids.at(center));
            CHECK(item && item->entity == entity && image.frame->materialNames.at(item->materialIndex) == "paint");
            CHECK(codeOf(view.read(key)) == ErrorCode::Expired);
        }
        ++tested;
    }
    if (!tested) return requireValidation ? 1 : 77;
    requireClean(*instance);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
