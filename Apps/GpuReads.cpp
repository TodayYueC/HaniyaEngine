#include "GpuReads.hpp"
#include <haniya/render/Pixels.hpp>
#include <haniya/render/Projection.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstring>
#include <utility>

namespace haniya {
using base::Error;
using Kind = script::GpuRequest::Kind;
using Json = nlohmann::json;

GpuReads::~GpuReads() {
    for (const auto& o : open_) {
        if (o.read.buffer) (void)device_.destroy(o.read.buffer);
        if (o.id) (void)device_.destroy(o.id);
    }
    if (ids_) (void)device_.destroy(ids_);
}

void GpuReads::before(renderer::Options& options) {
    for (const auto& r : asked_) {
        if (r.kind == Kind::Pick) continue;
        renderer::ReadRequest want;
        want.target = r.target;
        const auto slot = std::uint32_t(r.resource), generation = std::uint32_t(r.resource >> 32);
        if (r.kind == Kind::Texture) want.texture = {slot, generation};
        if (r.kind == Kind::Buffer) want.buffer = {slot, generation};
        want.region = {r.mip, r.layer, r.left, r.top, r.width, r.height};
        want.offset = r.offset;
        want.bytes = r.bytes;
        options.reads.push_back(std::move(want));
    }
}

render::Status GpuReads::after(renderer::Renderer& renderer, gpu::CommandList& list, const std::shared_ptr<const render::Frame>& frame, const renderer::Options& drawn,
                               std::uint32_t width, std::uint32_t height, renderer::Stats& stats) {
    std::size_t next = 0;
    auto how = drawn;
    how.atmosphere.reset();
    how.pipeline = {};
    how.reads.clear();
    how.skyShader.clear();
    how.fogShader.clear();
    how.depthReadback = {};
    how.traceBatches = false;
    std::vector<std::size_t> picks;
    for (auto& request : std::exchange(asked_, {})) {
        Open o;
        o.frame = frame;
        o.width = width;
        o.height = height;
        if (request.kind != Kind::Pick) {
            o.read = std::move(stats.reads[next++]);
        } else if (request.x >= 0 && request.y >= 0 && request.x < width && request.y < height) {
            picks.push_back(open_.size());
            how.reads.push_back({"sceneDepth", {}, {0, 0, std::uint32_t(request.x), std::uint32_t(request.y), 1, 1}});
        }
        o.request = std::move(request);
        open_.push_back(std::move(o));
    }
    stats.reads.clear();
    if (picks.empty()) return {};
    if (!ids_ || idsWidth_ != width || idsHeight_ != height) {
        if (ids_) (void)device_.destroy(std::exchange(ids_, {}));
        auto made = device_.createTexture({width, height, gpu::Format::R32Uint, gpu::RenderTarget | gpu::CopySource, "picked"});
        if (auto* e = std::get_if<Error>(&made)) return *e;
        ids_ = std::get<gpu::TextureHandle>(made);
        idsWidth_ = width, idsHeight_ = height;
    }
    auto done = renderer.drawIds(*frame, list, ids_, how);
    if (auto* e = std::get_if<Error>(&done)) return *e;
    for (std::size_t i = 0; i < picks.size(); ++i) {
        auto& o = open_[picks[i]];
        auto made = device_.createBuffer({4, gpu::TransferDestination, gpu::Memory::Readback, "picked"});
        if (auto* e = std::get_if<Error>(&made)) return *e;
        o.id = std::get<gpu::BufferHandle>(made);
        o.read = std::move(std::get<renderer::Stats>(done).reads[i]);
        list.copyTextureToBuffer(ids_, o.id, how.reads[i].region);
    }
    return {};
}

void GpuReads::submitted(gpu::Ticket ticket) {
    for (auto& o : open_)
        if (!std::exchange(o.sent, true)) o.ticket = ticket;
}

std::vector<script::Arrival> GpuReads::take(bool wait) {
    std::vector<script::Arrival> out;
    std::size_t n = 0;
    for (; n < open_.size(); ++n) {
        auto& o = open_[n];
        if (!o.sent) break;
        if (wait) (void)device_.wait(o.ticket);
        if (!device_.done(o.ticket)) break;
        out.push_back(answer(o));
        if (o.read.buffer) (void)device_.destroy(o.read.buffer);
        if (o.id) (void)device_.destroy(o.id);
    }
    open_.erase(open_.begin(), open_.begin() + std::ptrdiff_t(n));
    return out;
}

script::Arrival GpuReads::answer(const Open& o) const {
    using A = script::Arrival;
    const auto failed = [&](const Error& e) { return A{o.request.id, A::Kind::Failed, "failed", e.path + ": " + e.message}; };
    if (o.request.kind == Kind::Pick) return picked(o);
    if (o.read.error) return failed(*o.read.error);
    auto bytes = o.read.bytes(device_);
    if (auto* e = std::get_if<Error>(&bytes)) return failed(*e);
    auto& data = std::get<std::vector<std::uint8_t>>(bytes);
    if (o.request.kind == Kind::Buffer) return {o.request.id, A::Kind::Done, {}, {}, std::make_shared<const script::Bytes>(std::move(data))};
    auto pixels = render::numbersOf(o.read.format, o.read.width, o.read.height, data);
    static constexpr const char* names[] = {"Uint8", "Uint16", "Uint32", "Int8", "Int16", "Int32", "Float32"};
    const Json text{{"width", pixels.width}, {"height", pixels.height}, {"channels", pixels.channels}, {"numbers", names[int(pixels.kind)]}};
    return {o.request.id, A::Kind::Done, {}, text.dump(), std::make_shared<const script::Bytes>(std::move(pixels.data))};
}

// The entity, and the point in the world that the depth of the pixel stands for.
script::Arrival GpuReads::picked(const Open& o) const {
    using A = script::Arrival;
    A out{o.request.id, A::Kind::Done, {}, "null"};
    if (!o.id) return out;  // Outside the window.
    auto got = device_.read(o.id);
    std::uint32_t id = 0;
    if (const auto* bytes = std::get_if<std::vector<std::byte>>(&got)) std::memcpy(&id, bytes->data(), 4);
    const auto* item = o.frame->item(id);
    if (!item) return out;
    Json text{{"entity", std::to_string(std::uint64_t(item->entity.generation) << 32 | item->entity.slot)}, {"point", nullptr}, {"distance", nullptr}};
    const double u = (std::floor(o.request.x) + .5) / o.width, v = (std::floor(o.request.y) + .5) / o.height;
    const render::ViewItem* view = nullptr;
    for (const auto& w : o.frame->views) {
        const auto& r = w.lens.viewport;
        if (u >= r[0] && u < r[0] + r[2] && v >= r[1] && v < r[1] + r[3] && (w.lens.layers & item->layers)) view = &w;  // Later ones are drawn on top.
    }
    auto depth = o.read.error ? base::Result<std::vector<std::uint8_t>>(*o.read.error) : o.read.bytes(device_);
    if (const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&depth); bytes && view && !item->canvas) {
        const auto& r = view->lens.viewport;
        float z = 0;
        std::memcpy(&z, bytes->data(), 4);
        const auto back = render::inverse(render::projectionOf(view->lens, float(double(r[2]) * o.width / (double(r[3]) * o.height))));
        const double at[4]{(u - r[0]) / r[2] * 2 - 1, 1 - (v - r[1]) / r[3] * 2, z, 1};
        double p[4]{};
        for (int row = 0; row < 4; ++row)
            for (int k = 0; k < 4; ++k) p[row] += back[std::size_t(row * 4 + k)] * at[k];
        const base::Vec3 point = view->world.point({float(p[0] / p[3]), float(p[1] / p[3]), float(p[2] / p[3])});
        text["point"] = {point.x, point.y, point.z};
        text["distance"] = base::length(point - view->world.origin);
    }
    out.text = text.dump();
    return out;
}
}  // namespace haniya
