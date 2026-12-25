#pragma once
// Only plain arithmetic and square roots, which every computer rounds alike: the same game shows the same poses everywhere.
#include <algorithm>
#include <cmath>

namespace anim {
struct V3 {
    float x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) noexcept { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a) noexcept { return std::sqrt(dot(a, a)); }
inline V3 unit(V3 a, V3 otherwise = {}) noexcept {
    const float n = length(a);
    return n > 1e-12f ? a * (1 / n) : otherwise;
}
inline V3 mix(V3 a, V3 b, float t) noexcept { return a + (b - a) * t; }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
inline Quat operator*(Quat a, Quat b) noexcept {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat back(Quat q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat unit(Quat q) noexcept {
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return n > 1e-12f ? Quat{q.x / n, q.y / n, q.z / n, q.w / n} : Quat{};
}
inline V3 turn(Quat q, V3 v) noexcept {
    const V3 u{q.x, q.y, q.z}, t = cross(u, v) * 2;
    return v + t * q.w + cross(u, t);
}
// The shorter way at an even speed, within a thousandth of a degree. (Correction of the speed: A. Kapoulkine, "Approximating slerp".)
inline Quat mix(Quat a, Quat b, float t) noexcept {
    const float c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w, d = std::abs(c);
    const float p = 1.0904f + d * (-3.2452f + d * (3.55645f - d * 1.43519f)), q = 0.848013f + d * (-1.06021f + d * 0.215638f);
    const float k = p * (t - .5f) * (t - .5f) + q, even = t + t * (t - .5f) * (t - 1) * k, u = 1 - even, v = c < 0 ? -even : even;
    return unit(Quat{a.x * u + b.x * v, a.y * u + b.y * v, a.z * u + b.z * v, a.w * u + b.w * v});
}
// The shortest turn from one direction to another.
inline Quat between(V3 from, V3 to) noexcept {
    const auto a = unit(from), b = unit(to);
    const float d = dot(a, b);
    if (d > -0.999999f) {
        const auto c = cross(a, b);
        return unit(Quat{c.x, c.y, c.z, 1 + d});
    }
    const auto side = unit(std::abs(a.x) < .9f ? cross(a, V3{1, 0, 0}) : cross(a, V3{0, 1, 0}));
    return {side.x, side.y, side.z, 0};
}
// The part of a rotation that is around an axis of length 1.
inline Quat around(Quat q, V3 axis) noexcept {
    const float d = q.x * axis.x + q.y * axis.y + q.z * axis.z;
    return unit(Quat{axis.x * d, axis.y * d, axis.z * d, q.w});
}

// As HaniyaPose: where a joint is in its parent.
struct Place {
    V3 at;
    Quat turn;
    V3 scale{1, 1, 1};
};
inline Place mix(const Place& a, const Place& b, float t) noexcept {
    return t <= 0 ? a : t >= 1 ? b : Place{mix(a.at, b.at, t), mix(a.turn, b.turn, t), mix(a.scale, b.scale, t)};
}

// Twelve numbers, as poses have them.
struct Matrix {
    V3 axis[3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    V3 origin;
    V3 direction(V3 v) const noexcept { return axis[0] * v.x + axis[1] * v.y + axis[2] * v.z; }
    V3 point(V3 v) const noexcept { return direction(v) + origin; }
};
inline Matrix operator*(const Matrix& a, const Matrix& b) noexcept { return {{a.direction(b.axis[0]), a.direction(b.axis[1]), a.direction(b.axis[2])}, a.point(b.origin)}; }
inline Matrix matrix(const Place& p) noexcept {
    return {{turn(p.turn, {p.scale.x, 0, 0}), turn(p.turn, {0, p.scale.y, 0}), turn(p.turn, {0, 0, p.scale.z})}, p.at};
}
// Of something without size there is none; what stands in it stays at its origin then.
inline Matrix inverse(const Matrix& m) noexcept {
    const auto a = cross(m.axis[1], m.axis[2]), b = cross(m.axis[2], m.axis[0]), c = cross(m.axis[0], m.axis[1]);
    const float d = dot(m.axis[0], a);
    if (std::abs(d) < 1e-30f) return {{{}, {}, {}}, {}};
    const float s = 1 / d;
    Matrix out{{V3{a.x, b.x, c.x} * s, V3{a.y, b.y, c.y} * s, V3{a.z, b.z, c.z} * s}, {}};
    out.origin = out.direction(m.origin) * -1;
    return out;
}
inline Quat rotationOf(const Matrix& m) noexcept {
    const auto x = unit(m.axis[0], V3{1, 0, 0}), side = m.axis[1] - x * dot(x, m.axis[1]);
    const auto y = unit(side, V3{0, 1, 0});
    const auto z = cross(x, y);
    const float t = x.x + y.y + z.z;
    if (t > 0) return unit(Quat{y.z - z.y, z.x - x.z, x.y - y.x, 1 + t});
    if (x.x >= y.y && x.x >= z.z) return unit(Quat{1 + x.x - y.y - z.z, x.y + y.x, z.x + x.z, y.z - z.y});
    if (y.y >= z.z) return unit(Quat{x.y + y.x, 1 + y.y - x.x - z.z, y.z + z.y, z.x - x.z});
    return unit(Quat{z.x + x.z, y.z + z.y, 1 + z.z - x.x - y.y, x.y - y.x});
}
inline Place placeOf(const Matrix& m) noexcept {
    const bool mirrored = dot(m.axis[0], cross(m.axis[1], m.axis[2])) < 0;
    Matrix straight = m;
    if (mirrored) straight.axis[0] = straight.axis[0] * -1;
    return {m.origin, rotationOf(straight), {length(m.axis[0]) * (mirrored ? -1.f : 1.f), length(m.axis[1]), length(m.axis[2])}};
}
}
