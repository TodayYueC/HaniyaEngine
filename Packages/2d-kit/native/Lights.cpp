#include "Lights.hpp"
#include "Maps.hpp"
#include <algorithm>
#include <chrono>
#include <numbers>

namespace kit {
using namespace haniya::ext;
namespace {
constexpr auto F = HANIYA_DTYPE_F32;
constexpr auto B = HANIYA_DTYPE_U8;
namespace Lamp { enum : std::size_t { Color, Intensity, Radius, Falloff, Angle, Soft, Size, Height, Into, Shadows, On }; }
namespace Block { enum : std::size_t { Shape, Size, Center }; }
constexpr float kPi = std::numbers::pi_v<float>;

V2 turned(const HaniyaPose& p, V2 v) {
    // Its x and y axes as they lie in the plane.
    const float x = p.rotation[0], y = p.rotation[1], z = p.rotation[2], w = p.rotation[3];
    return {(1 - 2 * (y * y + z * z)) * v.x + 2 * (x * y - z * w) * v.y, 2 * (x * y + z * w) * v.x + (1 - 2 * (x * x + z * z)) * v.y};
}
}

Lights::Lights(Kit& kit)
    : kit_(kit),
      lamps_("kit2d.Light2D", {{"color", F, 3}, {"intensity", F}, {"radius", F}, {"falloff", F}, {"angle", F}, {"soft", F}, {"size", F}, {"height", F}, {"into", F}, {"shadows", B}, {"on", B}}),
      blocks_("kit2d.Occluder2D", {textColumn("shape"), {"size", F, 2}, {"center", F, 2}}) {
    shapes_["box"] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    auto& circle = shapes_["circle"];
    for (int i = 0; i < 24; ++i) circle.push_back({0.5f * std::cos(float(i) * kPi / 12), 0.5f * std::sin(float(i) * kPi / 12)});
}

void Lights::shape(const std::string& name, std::span<const float> points) {
    std::vector<V2> out;
    float area = 0;
    for (std::size_t i = 0; i + 1 < points.size(); i += 2) out.push_back({points[i], points[i + 1]});
    for (std::size_t i = 0; i < out.size(); ++i) area += cross(out[i], out[(i + 1) % out.size()]);
    if (out.size() < 3 || area == 0) wrong("lights.shape: \"" + name + "\" needs three points or more that are not in a line");
    if (area < 0) std::ranges::reverse(out);
    shapes_[name] = std::move(out);
}

void Lights::gather(const HaniyaSystemCtx* ctx) {
    const auto start = std::chrono::steady_clock::now();
    lights.clear(), lines.clear();
    lamps_.read(ctx), blocks_.read(ctx);
    blocks = 0;
    if (!lamps_.size()) return void(milliseconds = 0);
    std::vector<HaniyaPose> at(lamps_.size()), standing(blocks_.size());
    call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, lamps_.entities().data(), at.size(), at.data(), err); });
    if (!standing.empty()) call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, blocks_.entities().data(), standing.size(), standing.data(), err); });

    // What stands around, as lines in the world.
    struct Standing { std::vector<V2> points; V2 low, high; };
    std::vector<Standing> all;
    for (std::size_t row = 0; row < blocks_.size(); ++row) {
        const auto name = blocks_.text(Block::Shape, row);
        const auto it = shapes_.find(name);
        if (it == shapes_.end()) wrong(nameOf(ctx, blocks_.entity(row)) + ": Occluder2D.shape is \"box\", \"circle\" or a name given to lights.shape, not \"" + std::string(name) + "\"");
        const auto* size = blocks_.at<float>(Block::Size, row);
        const auto* center = blocks_.at<float>(Block::Center, row);
        const auto& pose = standing[row];
        auto& s = all.emplace_back();
        s.low = {INFINITY, INFINITY}, s.high = {-INFINITY, -INFINITY};
        for (const auto p : it->second) {
            const V2 q = V2{pose.position[0], pose.position[1]} + turned(pose, {(p.x * size[0] + center[0]) * pose.scale[0], (p.y * size[1] + center[1]) * pose.scale[1]});
            s.points.push_back(q);
            s.low = {std::min(s.low.x, q.x), std::min(s.low.y, q.y)}, s.high = {std::max(s.high.x, q.x), std::max(s.high.y, q.y)};
        }
        if (size[0] * size[1] * pose.scale[0] * pose.scale[1] < 0) std::ranges::reverse(s.points);
    }
    blocks = all.size();
    struct Ground { Map* map; V2 offset, axis; float scale; };
    std::vector<Ground> maps;
    kit_.maps->all.each([&](Map& m) {
        HaniyaPose p{};
        call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, &m.entity, 1, &p, err); });
        maps.push_back({&m, {p.position[0], p.position[1]}, turned(p, {1, 0}), p.scale[0]});
    });

    for (std::size_t row = 0; row < lamps_.size(); ++row) {
        if (!lamps_.flag(Lamp::On, row)) continue;
        const float radius = lamps_.number(Lamp::Radius, row), intensity = lamps_.number(Lamp::Intensity, row);
        const V2 c{at[row].position[0], at[row].position[1]};
        if (!(radius > 0) || intensity == 0 || c.x + radius < seen[0] || c.y + radius < seen[1] || c.x - radius > seen[2] || c.y - radius > seen[3]) continue;
        const auto number = float(lights.size() / 16);
        const float into = std::max(lamps_.number(Lamp::Into, row), 0.f);
        const auto* color = lamps_.at<float>(Lamp::Color, row);
        const V2 along = turned(at[row], {1, 0});
        const bool shadows = lamps_.flag(Lamp::Shadows, row);
        lights.insert(lights.end(), {c.x, c.y, radius, std::max(lamps_.number(Lamp::Falloff, row), 0.01f), color[0] * intensity, color[1] * intensity, color[2] * intensity, std::atan2(along.y, along.x),
                                     lamps_.number(Lamp::Angle, row) / 2, lamps_.number(Lamp::Soft, row), lamps_.number(Lamp::Size, row), lamps_.number(Lamp::Height, row), shadows ? 1.f : 0.f, 0, 0, 0});
        if (!shadows) continue;
        const auto line = [&](V2 a, V2 b) {
            a = a - c, b = b - c;
            const float side = cross(a, b);  // Below 0 where light comes from outside, which is on its right.
            if (side == 0) return;
            // Near enough?
            const V2 d = b - a;
            const float t = std::clamp(-dot(a, d) / dot(d, d), 0.f, 1.f);
            const V2 nearest = a + d * t;
            if (dot(nearest, nearest) > radius * radius) return;
            const float more = side < 0 ? into : 0;
            float from = std::atan2(a.y, a.x), to = std::atan2(b.y, b.x);
            if (side < 0) std::swap(from, to);
            if (to < from) to += 2 * kPi;
            // Once more where it goes over the seam behind the light.
            lines.insert(lines.end(), {a.x, a.y, b.x, b.y, from, to, number, more});
            if (to > kPi) lines.insert(lines.end(), {a.x, a.y, b.x, b.y, from - 2 * kPi, to - 2 * kPi, number, more});
        };
        for (const auto& s : all) {
            if (s.high.x < c.x - radius || s.high.y < c.y - radius || s.low.x > c.x + radius || s.low.y > c.y + radius) continue;
            // A lamp in what would hide it shines out of that.
            bool within = true;
            for (std::size_t i = 0; i < s.points.size(); ++i) within = within && cross(s.points[(i + 1) % s.points.size()] - s.points[i], c - s.points[i]) >= 0;
            if (within) continue;
            for (std::size_t i = 0; i < s.points.size(); ++i) line(s.points[i], s.points[(i + 1) % s.points.size()]);
        }
        for (const auto& g : maps) {
            auto& m = *g.map;
            if (g.scale == 0) continue;
            const auto out = [&](V2 p) { return g.offset + V2{p.x * g.axis.x - p.y * g.axis.y, p.x * g.axis.y + p.y * g.axis.x} * g.scale; };
            const V2 d = (c - g.offset) * (1 / g.scale);
            const V2 here{d.x * g.axis.x + d.y * g.axis.y, d.y * g.axis.x - d.x * g.axis.y};
            const float reach = radius / std::abs(g.scale);
            // Pieces whose cells may be so near.
            Point low{1 << 30, 1 << 30}, high{-(1 << 30), -(1 << 30)};
            for (const auto corner : {V2{-reach, -reach}, V2{reach, -reach}, V2{reach, reach}, V2{-reach, reach}}) {
                const auto cell = m.cellAt(here + corner);
                low = {std::min(low.x, cell.x), std::min(low.y, cell.y)}, high = {std::max(high.x, cell.x), std::max(high.y, cell.y)};
            }
            const auto down = [](int v) { return v >= 0 ? v / kSide : -((-v + kSide - 1) / kSide); };
            for (std::uint32_t layer = 0; layer < m.layers.size(); ++layer)
                for (int y = down(low.y); y <= down(high.y); ++y)
                    for (int x = down(low.x); x <= down(high.x); ++x) {
                        const auto it = m.layers[layer].pieces.find({x, y});
                        if (it == m.layers[layer].pieces.end() || !it->second.count) continue;
                        for (const auto& [a, b] : kit_.maps->lightEdges(m, layer, {x, y}, it->second)) line(out(a), out(b));
                    }
        }
    }
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
}
