#include "Gizmo.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace haniya {
using base::Vec3;
namespace {
constexpr Vec3 units[]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
constexpr float reach = 8;   // Mouse units around a handle that still take hold of it.
constexpr int segments = 48;

Vec3 unit(Vec3 v) { return v * (1 / std::max(base::length(v), 1e-20f)); }
float distance(EditView::Point p, EditView::Point a, EditView::Point b) {
    const float dx = b.x - a.x, dy = b.y - a.y, square = dx * dx + dy * dy;
    const float t = square > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / square, 0.f, 1.f) : 0;
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}
// Two directions across an axis.
std::pair<Vec3, Vec3> across(Vec3 axis) {
    const auto side = unit(cross(axis, std::abs(axis.y) < .9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
    return {side, cross(axis, side)};
}
}  // namespace

EditView::Ray EditView::ray(float x, float y) const {
    const auto right = haniya::unit(camera.axis[0]), up = haniya::unit(camera.axis[1]), back = haniya::unit(camera.axis[2]);
    const float nx = 2 * x / width - 1, ny = 1 - 2 * y / height, aspect = width / height;
    if (lens.orthographic) return {camera.origin + right * (nx * lens.height * .5f * aspect) + up * (ny * lens.height * .5f), -back};
    const float t = std::tan(lens.fovY * .5f);
    return {camera.origin, haniya::unit(right * (nx * t * aspect) + up * (ny * t) - back)};
}

std::optional<EditView::Point> EditView::screen(Vec3 p) const {
    const auto d = p - camera.origin;
    const float x = dot(d, haniya::unit(camera.axis[0])), y = dot(d, haniya::unit(camera.axis[1])), depth = -dot(d, haniya::unit(camera.axis[2]));
    if (!lens.orthographic && depth < 1e-4f) return {};
    const float half = lens.orthographic ? lens.height * .5f : depth * std::tan(lens.fovY * .5f);
    return Point{(x / (half * width / height) + 1) * width * .5f, (1 - y / half) * height * .5f};
}

float EditView::unit(Vec3 p) const {
    const float depth = -dot(p - camera.origin, haniya::unit(camera.axis[2]));
    return (lens.orthographic ? lens.height : 2 * std::max(depth, 1e-4f) * std::tan(lens.fovY * .5f)) / height;
}

Vec3 Gizmo::axis(Grip grip) const {
    const auto i = std::size_t(grip) - 1;
    if (tool != Tool::Scale) return units[i];
    const auto own = at.axis[i];  // Only its own directions can be stretched.
    return length(own) > 1e-12f ? unit(own) : units[i];
}
float Gizmo::size(const EditView& view) const { return 90 * scale * view.unit(at.origin); }
Vec3 Gizmo::end(const EditView& view, Grip grip) const {
    if (grip == Grip::Whole) return at.origin;
    if (tool == Tool::Rotate) return at.origin + across(axis(grip)).first * size(view);
    return at.origin + axis(grip) * size(view);
}

namespace {
bool offered(const Gizmo& g, Grip grip) {
    if (!g.flat) return true;
    return (grip == Grip::Z) == (g.tool == Tool::Rotate);
}
}  // namespace

std::vector<script::DebugLine> Gizmo::lines(const EditView& view, Grip hot) const {
    std::vector<script::DebugLine> out;
    const float full = size(view);
    const auto away = [&](Vec3 p) { return dot(p - at.origin, unit(at.origin - view.camera.origin)) > .25f * full; };
    for (const auto grip : {Grip::X, Grip::Y, Grip::Z}) {
        if (!offered(*this, grip)) continue;
        render::Color color{grip == Grip::X ? 1.f : .25f, grip == Grip::Y ? .9f : .3f, grip == Grip::Z ? 1.f : .25f, 1};
        if (grip == hot) color = {1, .9f, .3f, 1};
        const auto a = axis(grip);
        const auto [u, v] = across(a);
        if (tool == Tool::Rotate) {
            const auto point = [&, u = u, v = v](int i) {
                const float t = float(i) * 2 * std::numbers::pi_v<float> / segments;
                return at.origin + (u * std::cos(t) + v * std::sin(t)) * full;
            };
            for (int i = 0; i < segments; ++i) {
                auto c = color;
                if (!flat && !view.lens.orthographic && away(point(i))) c.a = .25f;
                out.push_back({point(i), point(i + 1), c});
            }
            continue;
        }
        const auto tip = at.origin + a * full;
        out.push_back({at.origin, tip, color});
        const float wide = full * .045f, back = full * (tool == Tool::Move ? .16f : .09f);
        const Vec3 corners[]{u * wide + v * wide, v * wide - u * wide, -(u * wide) - v * wide, u * wide - v * wide};
        for (int i = 0; i < 4; ++i) {
            const auto low = tip - a * back;
            out.push_back({low + corners[i], low + corners[(i + 1) % 4], color});
            if (tool == Tool::Move) {
                out.push_back({low + corners[i], tip, color});
            } else {
                out.push_back({low + corners[i], tip + corners[i], color});
                out.push_back({tip + corners[i], tip + corners[(i + 1) % 4], color});
            }
        }
    }
    if (tool != Tool::Rotate) {
        const auto right = unit(view.camera.axis[0]) * (full * .08f), up = unit(view.camera.axis[1]) * (full * .08f);
        const render::Color color = hot == Grip::Whole ? render::Color{1, .9f, .3f, 1} : render::Color{.95f, .95f, .95f, 1};
        const Vec3 corners[]{right + up, up - right, -right - up, right - up};
        for (int i = 0; i < 4; ++i) out.push_back({at.origin + corners[i], at.origin + corners[(i + 1) % 4], color});
    }
    return out;
}

Grip Gizmo::under(const EditView& view, float x, float y) const {
    const auto center = view.screen(at.origin);
    if (!center) return Grip::None;
    if (tool != Tool::Rotate && std::max(std::abs(center->x - x), std::abs(center->y - y)) < 9 * scale) return Grip::Whole;
    auto best = Grip::None;
    float nearest = reach * scale;
    const auto consider = [&](Grip grip, Vec3 a, Vec3 b) {
        const auto from = view.screen(a), to = view.screen(b);
        if (!from || !to) return;
        const float d = distance({x, y}, *from, *to);
        if (d < nearest) nearest = d, best = grip;
    };
    const float full = size(view);
    for (const auto grip : {Grip::X, Grip::Y, Grip::Z}) {
        if (!offered(*this, grip)) continue;
        const auto a = axis(grip);
        if (tool != Tool::Rotate) {
            consider(grip, at.origin + a * (full * .12f), at.origin + a * full);
            continue;
        }
        const auto [u, v] = across(a);
        for (int i = 0; i < segments; ++i) {
            const float t = float(i) * 2 * std::numbers::pi_v<float> / segments, next = float(i + 1) * 2 * std::numbers::pi_v<float> / segments;
            consider(grip, at.origin + (u * std::cos(t) + v * std::sin(t)) * full, at.origin + (u * std::cos(next) + v * std::sin(next)) * full);
        }
    }
    return best;
}

Drag::Drag(const EditView& view, const Gizmo& gizmo, Grip grip, Vec3 held, float x, float y) : gizmo_(gizmo), grip_(grip), held_(held), start_{x, y} {
    if (grip == Grip::Whole) {
        // Along the ground. From its side a small move of the mouse would mean a very long way there, so that
        // is not taken literally: up is away from the eye.
        const auto look = view.ray(x, y).along;
        normal_ = gizmo.flat ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
        if (!gizmo.flat && std::abs(look.y) < .2f) {
            const auto right = view.camera.axis[0], back = view.camera.axis[2];
            side_ = unit({right.x, 0, right.z}) * view.unit(held);
            away_ = unit({-back.x, 0, -back.z}) * (view.unit(held) * 5);
        }
        from_ = onPlane(view, x, y).value_or(held);
        return;
    }
    if (gizmo.tool != Tool::Rotate) {
        begin_ = along(view, x, y);
        return;
    }
    normal_ = gizmo.axis(grip);
    held_ = gizmo.at.origin;
    last_.axis = normal_;
    const auto look = view.lens.orthographic ? view.ray(x, y).along : unit(gizmo.at.origin - view.camera.origin);
    const auto hit = onPlane(view, x, y);
    if (std::abs(dot(look, normal_)) > .15f && hit && length(*hit - held_) > 1e-6f) {
        from_ = *hit - held_;
        return;
    }
    // Seen from its side the ring is a line: along it turns.
    const auto toEye = -look;
    const auto front = gizmo.at.origin + unit(toEye - normal_ * dot(toEye, normal_)) * gizmo.size(view);
    const auto a = view.screen(front), b = view.screen(front + cross(normal_, front - gizmo.at.origin) * .01f);
    if (a && b) tangent_ = {(b->x - a->x) * 100, (b->y - a->y) * 100};
}

// Where on the axis the mouse points: the place of it that is nearest to the ray.
float Drag::along(const EditView& view, float x, float y) const {
    const auto ray = view.ray(x, y);
    const auto a = gizmo_.axis(grip_), w = gizmo_.at.origin - ray.from;
    const float b = dot(a, ray.along), rest = 1 - b * b;
    if (rest < 1e-4f) return std::numeric_limits<float>::quiet_NaN();  // It points at the eye.
    return (b * dot(ray.along, w) - dot(a, w)) / rest;
}

std::optional<Vec3> Drag::onPlane(const EditView& view, float x, float y) const {
    const auto ray = view.ray(x, y);
    const float down = dot(normal_, ray.along);
    if (std::abs(down) < 1e-3f) return {};
    const float t = dot(normal_, held_ - ray.from) / down;
    if (!view.lens.orthographic && t <= 0) return {};
    return ray.from + ray.along * t;
}

Drag::Change Drag::to(const EditView& view, float x, float y) {
    const float dx = x - start_.x, dy = y - start_.y;
    if (gizmo_.tool == Tool::Scale && grip_ == Grip::Whole) {
        const float s = std::exp2((dx - dy) / (150 * gizmo_.scale));
        last_.scale = {s, s, gizmo_.flat ? 1 : s};
    } else if (grip_ == Grip::Whole) {
        if (length(side_) > 0) last_.move = side_ * dx - away_ * dy;
        else if (const auto hit = onPlane(view, x, y)) last_.move = *hit - from_ - normal_ * dot(normal_, *hit - from_);  // Above the horizon it stays where it was.
    } else if (gizmo_.tool == Tool::Rotate) {
        const float square = tangent_.x * tangent_.x + tangent_.y * tangent_.y;
        if (square > 0) last_.angle = (dx * tangent_.x + dy * tangent_.y) / square;
        else if (const auto hit = onPlane(view, x, y)) last_.angle = std::atan2(dot(normal_, cross(from_, *hit - held_)), dot(from_, *hit - held_));
    } else {
        const float s = along(view, x, y);
        if (!std::isfinite(s) || !std::isfinite(begin_)) return last_;
        if (gizmo_.tool == Tool::Move) last_.move = gizmo_.axis(grip_) * (s - begin_);
        else if (std::abs(begin_) > 1e-12f) {
            float* const parts[]{&last_.scale.x, &last_.scale.y, &last_.scale.z};
            *parts[std::size_t(grip_) - 1] = std::max(s / begin_, .01f);
        }
    }
    return last_;
}
}  // namespace haniya
