// Options::reads: what a draw leaves in its textures and buffers, copied to where the CPU can look at it.
#include "FrameRecorder.hpp"
#include "PipelineGraph.hpp"
#include "TextureFormats.hpp"
#include <algorithm>
#include <cstring>
#include <utility>

namespace haniya::renderer {
using namespace detail;

namespace {
Result<gpu::BufferHandle> destination(gpu::Device& device, std::uint64_t bytes) {
    return device.createBuffer({bytes, gpu::TransferDestination, gpu::Memory::Readback, "read back"});
}

Result<Read> copyTexture(gpu::Device& device, gpu::CommandList& list, gpu::TextureHandle texture, const gpu::TextureDesc& desc, const ReadRequest& want) {
    const auto level = [&](std::uint32_t size) { return std::max(1u, size >> std::min(want.region.mip, 31u)); };
    const auto width = level(desc.width), height = level(desc.height), layers = desc.dimension == gpu::TextureDimension::Tex3D ? level(desc.layers) : desc.layers;
    const auto& r = want.region;
    if (r.mip >= desc.mips || r.layer >= layers || r.x >= width || r.y >= height || r.width > width - r.x || r.height > height - r.y)
        return Error{ErrorCode::OutOfRange, "read", "the region lies outside the " + std::to_string(width) + "x" + std::to_string(height) + " image, which has " +
                                                      std::to_string(desc.mips) + " mip levels and " + std::to_string(layers) + " layers"};
    Read out;
    out.width = r.width ? r.width : width - r.x;
    out.height = r.height ? r.height : height - r.y;
    out.format = pixelFormatOf(desc.format);
    out.swapped = desc.format == gpu::Format::BGRA8Unorm || desc.format == gpu::Format::BGRA8Srgb;
    HANIYA_TRY(buffer, destination(device, std::uint64_t(out.width) * out.height * render::bytesPerTexel(out.format)));
    out.buffer = buffer;
    list.copyTextureToBuffer(texture, buffer, {r.mip, r.layer, r.x, r.y, out.width, out.height});
    return out;
}
}  // namespace

Result<std::vector<std::uint8_t>> Read::bytes(gpu::Device& device) const {
    auto got = device.read(buffer);
    if (auto* e = std::get_if<Error>(&got)) return *e;
    const auto& from = std::get<std::vector<std::byte>>(got);
    std::vector<std::uint8_t> out(from.size());
    std::memcpy(out.data(), from.data(), from.size());
    for (std::size_t i = 0; swapped && i + 3 < out.size(); i += 4) std::swap(out[i], out[i + 2]);
    return out;
}

// Targets of the pipeline live no longer than the graph, which keeps `sceneColor` as it is before the effects.
void PipelineGraphBuilder::addReads(bool scene) {
    for (std::size_t i = 0; i < opt.reads.size(); ++i) {
        const auto& want = opt.reads[i];
        if (want.target.empty() || want.target == "picture" || want.target == "sceneDepth" || (want.target == "sceneColor") != scene) continue;
        const auto found = namedTargets.find(want.target);
        if (!scene && (found == namedTargets.end() || !graph.written(found->second))) {
            ctx.stats.reads[i].error = Error{ErrorCode::MissingInput, "read." + want.target, found == namedTargets.end() ? "the pipeline has no such target" : "no pass draws into this target"};
            continue;
        }
        const auto image = scene ? currentColor : found->second;
        graph.allow(image, gpu::CopySource);
        PassNode node;
        node.name = "read " + std::to_string(i);
        node.textures = {{image, GraphAccess::CopyRead}};
        node.after = barrierAfter;
        node.hasSideEffects = true;
        node.run = [this, i, image](gpu::CommandList& l) -> Status {
            auto read = copyTexture(*impl.device, l, graph.texture(image), graph.textureDesc(image), opt.reads[i]);
            if (auto* error = std::get_if<Error>(&read)) ctx.stats.reads[i].error = *error;
            else ctx.stats.reads[i] = std::get<Read>(std::move(read));
            return {};
        };
        graph.addPass(std::move(node));
    }
}

void FrameRecorder::recordReads() {
    bool settled = false;
    for (std::size_t i = 0; i < options.reads.size(); ++i) {
        const auto& want = options.reads[i];
        auto& out = stats.reads[i];
        const auto copy = [&](gpu::TextureHandle texture) -> Result<Read> {
            HANIYA_TRY(description, device->describe(texture));
            return copyTexture(*device, list, texture, description, want);
        };
        const auto read = [&]() -> Result<Read> {
            if (want.target == "picture") return copy(target);
            if (want.target == "sceneDepth") return copy(depth->texture);
            if (want.texture) {
                HANIYA_TRY(object, resolveResourceTex(impl, frame, options, want.texture, "read"));
                return copy(object->texture);
            }
            HANIYA_TRY(object, resolveResourceBuf(impl, frame, options, want.buffer, "read"));
            const auto size = std::uint64_t(options.resources && options.resources->buffer(want.buffer) ? options.resources->buffer(want.buffer)->bytes() : want.offset + want.bytes);
            if (want.offset >= size || want.bytes > size - want.offset)
                return Error{ErrorCode::OutOfRange, "read", "the range lies outside the buffer of " + std::to_string(size) + " bytes"};
            const auto bytes = want.bytes ? want.bytes : size - want.offset;
            Read buffer;
            HANIYA_TRY(to, destination(*device, bytes));
            buffer.buffer = to;
            list.copyBuffer(object->buffer, want.offset, to, 0, bytes);
            return buffer;
        };
        if (!want.target.empty() && want.target != "picture" && want.target != "sceneDepth") continue;
        if (!std::exchange(settled, true)) list.barrier();
        auto result = read();
        if (auto* error = std::get_if<Error>(&result)) out.error = *error;
        else out = std::get<Read>(std::move(result));
    }
}
}  // namespace haniya::renderer
