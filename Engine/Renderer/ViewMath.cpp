#include "ViewMath.hpp"

#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace haniya::renderer::detail {
namespace {
float dotOf(render::Vec3 a, render::Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
render::Vec3 crossOf(render::Vec3 a, render::Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
}

render::Vec3 normalized(render::Vec3 v) {
    const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return length > 0 ? render::Vec3{v.x / length, v.y / length, v.z / length} : render::Vec3{0, 0, -1};
}

// One cascade: an orthographic box along the light that holds the bounding sphere of the view
// slice [near, far], snapped to whole texels so it does not shimmer as the camera moves, and
// stretched towards the light to keep every caster in front of it.
CascadeGpu fitCascade(const render::ViewItem& view, float aspect, float near, float far, render::Vec3 forward, const render::Bounds* casters,
                      std::uint32_t size) {
    std::array<render::Vec3, 8> corners;
    for (int k = 0; k < 8; ++k) {
        const float d = k < 4 ? near : far;
        if (view.lens.projection) {
            corners[k] = view.world.point(render::seenAt(view.lens, aspect, k & 1 ? 1.f : -1.f, k & 2 ? 1.f : -1.f, d));
            continue;
        }
        float hh, hw;
        if (view.lens.orthographic) {
            hh = view.lens.height * .5f;
            hw = hh * aspect;
        } else {
            hh = d * std::tan(view.lens.fovY * .5f);
            hw = hh * aspect;
        }
        corners[k] = view.world.point({k & 1 ? hw : -hw, k & 2 ? hh : -hh, -d});
    }
    render::Vec3 center{};
    for (const auto& c : corners)
        center = center + c * (1.0f / 8);
    float radius = 0;
    for (const auto& c : corners) {
        const auto d = c - center;
        radius = std::max(radius, std::sqrt(dotOf(d, d)));
    }
    radius = std::ceil(radius * 16) / 16;
    forward = normalized(forward);
    const render::Vec3 hint = std::abs(forward.y) < .99f ? render::Vec3{0, 1, 0} : render::Vec3{1, 0, 0};
    const auto right = normalized(crossOf(forward, hint));
    const auto up = crossOf(right, forward);
    const float texel = 2 * radius / static_cast<float>(size);
    const float cx = std::floor(dotOf(center, right) / texel) * texel, cy = std::floor(dotOf(center, up) / texel) * texel;
    const float cz = dotOf(center, forward);
    float nearest = -radius;
    if (casters)
        for (int k = 0; k < 8; ++k) {
            const render::Vec3 p{k & 1 ? casters->high.x : casters->low.x, k & 2 ? casters->high.y : casters->low.y,
                                 k & 4 ? casters->high.z : casters->low.z};
            nearest = std::min(nearest, dotOf(p, forward) - cz);
        }
    const float depth = radius - nearest;
    CascadeGpu c{};
    const float rows[4][4] = {{right.x / radius, right.y / radius, right.z / radius, -cx / radius},
                              {up.x / radius, up.y / radius, up.z / radius, -cy / radius},
                              {forward.x / depth, forward.y / depth, forward.z / depth, (-cz - nearest) / depth},
                              {0, 0, 0, 1}};
    std::memcpy(c.rows, rows, sizeof rows);
    c.info[0] = texel;
    c.info[1] = radius;
    return c;
}

// The lens viewport in pixels, rounded like the CPU pick expects, clipped to the target.
Rect pixels(const render::Lens& lens, std::uint32_t w, std::uint32_t h) {
    const auto& v = lens.viewport;
    long x = std::lround(v[0] * static_cast<float>(w)), y = std::lround(v[1] * static_cast<float>(h));
    long width = std::lround(v[2] * static_cast<float>(w)), height = std::lround(v[3] * static_cast<float>(h));
    const long right = std::min<long>(x + width, w), bottom = std::min<long>(y + height, h);
    x = std::max<long>(x, 0);
    y = std::max<long>(y, 0);
    if (right <= x || bottom <= y)
        return {};
    return {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), static_cast<std::uint32_t>(right - x),
            static_cast<std::uint32_t>(bottom - y)};
}

// Rows of projection * view for Vulkan clip space (depth 0..1, +y up before the flipped viewport).
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]) {
    const auto p = render::projectionOf(view.lens, aspect);
    const auto inv = view.world.inverse().value_or(render::Affine{});
    const float v[4][4] = {{inv.axis[0].x, inv.axis[1].x, inv.axis[2].x, inv.origin.x},
                           {inv.axis[0].y, inv.axis[1].y, inv.axis[2].y, inv.origin.y},
                           {inv.axis[0].z, inv.axis[1].z, inv.axis[2].z, inv.origin.z},
                           {0, 0, 0, 1}};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += p[r * 4 + k] * v[k][c];
            out[r][c] = sum;
        }
}

Instance instanceOf(const render::DrawItem& item) {
    Instance o{};
    const auto& w = item.world;
    for (int r = 0; r < 3; ++r) {
        const float* axis0 = &w.axis[0].x;
        const float* axis1 = &w.axis[1].x;
        const float* axis2 = &w.axis[2].x;
        const float* origin = &w.origin.x;
        o.rows[r][0] = axis0[r];
        o.rows[r][1] = axis1[r];
        o.rows[r][2] = axis2[r];
        o.rows[r][3] = origin[r];
    }
    // Normals use the inverse transpose: its rows are the columns of the inverse.
    if (auto inv = w.inverse())
        for (int r = 0; r < 3; ++r) {
            o.normals[r][0] = inv->axis[r].x;
            o.normals[r][1] = inv->axis[r].y;
            o.normals[r][2] = inv->axis[r].z;
        }
    else
        for (int r = 0; r < 3; ++r)
            o.normals[r][r] = 1;
    const float tint[4] = {item.tint.r, item.tint.g, item.tint.b, item.tint.a};
    std::copy(tint, tint + 4, o.tint);
    std::copy(item.params.begin(), item.params.end(), o.params);
    o.layers = item.layers;
    const float low[4] = {item.bounds.low.x, item.bounds.low.y, item.bounds.low.z, 0};
    const float high[4] = {item.bounds.high.x, item.bounds.high.y, item.bounds.high.z, 0};
    std::copy(low, low + 4, o.low);
    std::copy(high, high + 4, o.high);
    return o;
}

SkyRays skyRays(const render::ViewItem& view, float aspect, std::array<float, 2> jitter) {
    SkyRays out;
    if (view.lens.projection && !render::isParallel(view.lens)) {
        const auto ray = [&](float x, float y) { return view.world.direction(render::seenAt(view.lens, aspect, x - jitter[0], y - jitter[1], 1)); };
        out.forward = ray(0, 0);
        out.right = ray(1, 0) - out.forward;
        out.up = ray(0, 1) - out.forward;
        return out;
    }
    out.right = normalized(view.world.axis[0]);
    out.up = normalized(view.world.axis[1]);
    out.forward = normalized(view.world.axis[2] * -1.0f);
    out.y = render::isParallel(view.lens) ? 0.0f : std::tan(view.lens.fovY * 0.5f);
    out.x = out.y * aspect;
    // The projection moves by the jitter; so must the directions seen through each pixel.
    out.forward = out.forward - (out.right * (out.x * jitter[0]) + out.up * (out.y * jitter[1]));
    return out;
}

// Clip-space planes (x, y, z) . p + w >= 0 of a view: left, right, bottom, top, near (z >= 0), far.
void planesOf(const float m[4][4], float out[6][4]) {
    for (int c = 0; c < 4; ++c) {
        out[0][c] = m[3][c] + m[0][c];
        out[1][c] = m[3][c] - m[0][c];
        out[2][c] = m[3][c] + m[1][c];
        out[3][c] = m[3][c] - m[1][c];
        out[4][c] = m[2][c];
        out[5][c] = m[3][c] - m[2][c];
    }
}
}  // namespace haniya::renderer::detail

void haniya::renderer::viewRows(const render::ViewItem& view, float aspect, float out[4][4]) { detail::viewRows(view, aspect, out); }
