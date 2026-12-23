#pragma once
// Draws small scenes for tests of materials and passes.
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cstring>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace m2btest {
inline r::MeshData makeQuad(float half, float z = 0.0f) {
    r::MeshData m;
    m.positions = {{-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z}};
    m.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    m.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

inline r::TextureData makeSolidTex(std::uint8_t r0, std::uint8_t g0, std::uint8_t b0, std::uint8_t a0, bool srgb = false) {
    r::TextureData t;
    t.width = 2; t.height = 2;
    t.format = r::PixelFormat::RGBA8;
    t.srgb = srgb;
    t.pixels = {r0, g0, b0, a0, r0, g0, b0, a0, r0, g0, b0, a0, r0, g0, b0, a0};
    return t;
}

inline r::MeshInstance makeInst(r::MeshHandle m, r::MaterialHandle mat, bool castShadows = true) {
    r::MeshInstance mi;
    mi.mesh = m;
    mi.materials[0] = mat;
    mi.castShadows = castShadows;
    return mi;
}

struct Drawn {
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint32_t> ids;
    rr::Stats stats;
};

inline Drawn renderFrame(Device& dev, rr::Materials& materials, r::World& w, r::Resources& res,
                  std::uint32_t W, std::uint32_t H, rr::Options opt = {}, std::uint64_t frameNo = 1) {
    r::FrameExtractor ex;
    auto frame = value(ex.extract(w, res, frameNo, nullptr, frameNo));
    rr::GpuDevice gdev(dev);
    r::DeviceCache cache(gdev);
    rr::Renderer renderer(dev, gdev, cache, materials);
    auto color = value(dev.createTexture({W, H, Format::RGBA8Unorm, RenderTarget | CopySource, "m2b color"}));
    auto ids = value(dev.createTexture({W, H, Format::R32Uint, RenderTarget | CopySource, "m2b ids"}));
    ok(cache.prepare(*frame));
    auto list = dev.commands();
    auto st = value(renderer.draw(*frame, list, color, opt));
    rr::Options idOpt = opt;
    idOpt.skyShader.clear();
    idOpt.fogShader.clear();
    value(renderer.drawIds(*frame, list, ids, idOpt));
    const auto ticket = value(dev.submit(std::move(list)));
    ok(dev.wait(ticket));
    cache.complete(frame->key.frame, res);
    auto rgba = value(dev.read(color));
    auto rawIds = value(dev.read(ids));
    dev.destroy(color);
    dev.destroy(ids);
    Drawn out;
    out.rgba = std::move(rgba);
    out.ids.resize(rawIds.size() / 4);
    std::memcpy(out.ids.data(), rawIds.data(), rawIds.size());
    out.stats = std::move(st);
    return out;
}

inline std::array<std::uint8_t, 4> pxAt(const std::vector<std::uint8_t>& rgba, std::uint32_t W, std::uint32_t x, std::uint32_t y) {
    const std::size_t o = (std::size_t(y) * W + x) * 4;
    return {rgba[o], rgba[o + 1], rgba[o + 2], rgba[o + 3]};
}

// The whole of main: `run` on each GPU, without anything reported by the validation layer.
template<class F> int onEveryAdapter(const char* name, int argc, char** argv, F run) try {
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
        if (!adapter.usable()) continue;
        CHECK(!requireValidation || instance->validating());
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        auto compiler = value(ShaderCompiler::create());
        auto materials = value(rr::Materials::create(*compiler));
        auto dev = value(instance->createDevice(adapter.index));
        run(*dev, *materials);
        ok(dev->waitIdle());
        ++tested;
    }
    if (!tested) {
        std::cout << "SKIP: no usable Vulkan adapter\n";
        return 77;
    }
    requireClean(*instance);
    std::cout << name << ": " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << name << " FAILED: " << e.what() << '\n';
    return 1;
}
}  // namespace m2btest
