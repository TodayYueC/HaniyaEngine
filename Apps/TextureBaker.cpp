#include "TextureBaker.hpp"
#include <haniya/render/Half.hpp>
#include <algorithm>
#include <cstring>

namespace haniya {
namespace {
using render::PixelFormat;

// Four-channel pixels of the drawn target to the wanted layout.
std::vector<std::uint8_t> convert(std::span<const std::byte> drawn, gpu::Format from, const render::TextureData& shape) {
    const std::size_t texels = std::size_t(shape.width) * shape.height, bytes = render::bytesPerTexel(shape.format);
    std::vector<std::uint8_t> out(texels * bytes);
    const std::size_t step = from == gpu::Format::RGBA8Srgb ? 4 : from == gpu::Format::RGBA16Float ? 8 : 16;
    const int count = int(render::channels(shape.format));
    const bool sameUnit = step / 4 == bytes / std::size_t(count);
    for (std::size_t i = 0; i < texels; ++i) {
        const auto* source = drawn.data() + i * step;
        auto* target = out.data() + i * bytes;
        if (sameUnit) {
            std::memcpy(target, source, bytes);
            continue;
        }
        for (int c = 0; c < count; ++c) {  // Half floats to 8 bits.
            std::uint16_t half = 0;
            std::memcpy(&half, source + c * 2, 2);
            const float v = render::fromHalf(half);
            target[c] = std::uint8_t(v > 0 ? std::min(v, 1.f) * 255 + .5f : 0);
        }
    }
    return out;
}
}

render::Result<std::vector<std::uint8_t>> bakeTexture(gpu::Device& device, renderer::Materials& materials,
                                                      const render::Resources& resources, const render::TextureData& shape,
                                                      renderer::RenderPassDesc pass) {
    const bool bytes = render::bytesPerTexel(shape.format) == render::channels(shape.format);
    const bool wide = shape.format == PixelFormat::RGBA32F || shape.format == PixelFormat::R32F;
    const auto format = bytes && shape.srgb ? gpu::Format::RGBA8Srgb : wide ? gpu::Format::RGBA32Float : gpu::Format::RGBA16Float;
    const std::uint64_t size = std::uint64_t(shape.width) * shape.height * (format == gpu::Format::RGBA8Srgb ? 4 : wide ? 16 : 8);

    struct Images {
        gpu::Device& device;
        gpu::TextureHandle target;
        gpu::BufferHandle pixels;
        ~Images() {
            if (target) device.destroy(target);
            if (pixels) device.destroy(pixels);
        }
    } images{device, {}, {}};
    auto target = device.createTexture({shape.width, shape.height, format, gpu::RenderTarget | gpu::CopySource, "baked texture"});
    if (auto* error = std::get_if<base::Error>(&target)) return *error;
    images.target = std::get<gpu::TextureHandle>(target);
    auto buffer = device.createBuffer({size, gpu::TransferDestination, gpu::Memory::Readback, "baked pixels"});
    if (auto* error = std::get_if<base::Error>(&buffer)) return *error;
    images.pixels = std::get<gpu::BufferHandle>(buffer);

    renderer::GpuDevice objects(device);
    render::DeviceCache cache(objects);
    renderer::Renderer renderer(device, objects, cache, materials);
    render::Frame frame;
    frame.key.frame = 1;
    frame.store = resources.id();
    pass.kind = renderer::PassKind::Graphics;
    pass.slot = renderer::PassSlot::AfterPost;
    pass.outputTarget.clear();
    pass.outputTexture = {};
    renderer::Options options;
    options.resources = &resources;
    options.clear = {0, 0, 0, 0};
    options.pipeline.passes = {std::move(pass)};
    auto commands = device.commands();
    auto drawn = renderer.draw(frame, commands, images.target, options);
    if (auto* error = std::get_if<base::Error>(&drawn)) return *error;
    commands.copyTextureToBuffer(images.target, images.pixels);
    auto ticket = device.submit(std::move(commands));
    if (auto* error = std::get_if<base::Error>(&ticket)) return *error;
    if (auto error = device.wait(std::get<gpu::Ticket>(ticket))) return *error;
    auto pixels = device.read(images.pixels);
    if (auto* error = std::get_if<base::Error>(&pixels)) return *error;
    return convert(std::get<std::vector<std::byte>>(pixels), format, shape);
}
}
