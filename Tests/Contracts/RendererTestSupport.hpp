#pragma once
// Scene and render-to-pixels helpers shared by the M2-C renderer contract tests.
#include "GpuSupport.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

namespace renderertest {
namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

inline r::MeshData makeQuad(float halfW, float halfH) {
    r::MeshData m;
    m.positions = {{-halfW, -halfH, 0}, {halfW, -halfH, 0}, {halfW, halfH, 0}, {-halfW, halfH, 0}};
    m.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    m.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

inline r::MeshInstance makeInst(r::MeshHandle mesh, r::MaterialHandle mat) {
    r::MeshInstance mi;
    mi.mesh = mesh;
    mi.materials[0] = mat;
    return mi;
}

// An atmosphere with everything off except HDR and tone mapping.
inline rr::Atmosphere bareAtm() {
    rr::Atmosphere a;
    a.bloom.enabled = false;
    a.fog.enabled = false;
    a.sky.mode = rr::SkyMode::None;
    a.ibl.enabled = false;
    return a;
}

// Draws one frame and returns the target's raw texels in `format`.
inline std::vector<std::uint8_t> renderImg(Device& dev, rr::Renderer& renderer, r::DeviceCache& cache,
                                           r::World& w, r::Resources& res, std::uint32_t width, std::uint32_t height,
                                           rr::Options opt, std::uint64_t frameNum, rr::Stats* outStats = nullptr,
                                           Format format = Format::RGBA8Unorm) {
    opt.resources = &res;
    auto frame = value(r::extract(w, res, frameNum));
    ok(cache.prepare(*frame));
    auto target = value(dev.createTexture({width, height, format, RenderTarget | CopySource, "test target"}));
    auto list = dev.commands();
    auto stats = value(renderer.draw(*frame, list, target, opt));
    if (outStats) *outStats = stats;
    ok(dev.submit(std::move(list)));
    ok(dev.waitIdle());
    auto texels = value(dev.read(target));
    cache.complete(frameNum, res);
    dev.destroy(target);
    return texels;
}
}  // namespace renderertest
