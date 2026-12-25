#pragma once
#include <array>
#include <cmath>
#include <optional>

// Runtime math uses float. Authoring keeps double precision in schema values.
namespace haniya::base {
struct Vec3 {
    float x{}, y{}, z{};
    bool operator==(const Vec3&) const = default;
    constexpr Vec3 operator+(Vec3 o) const noexcept { return {x+o.x, y+o.y, z+o.z}; }
    constexpr Vec3 operator-(Vec3 o) const noexcept { return {x-o.x, y-o.y, z-o.z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x*s, y*s, z*s}; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
};

constexpr float dot(Vec3 a, Vec3 b) noexcept { return a.x*b.x + a.y*b.y + a.z*b.z; }
constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline float length(Vec3 v) noexcept { return std::sqrt(dot(v, v)); }
inline bool finite(Vec3 v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Unit quaternion (x, y, z, w). Composition a*b applies b first.
struct Quat {
    float x{}, y{}, z{}, w{1};
    bool operator==(const Quat&) const = default;
};

constexpr Quat operator*(Quat a, Quat b) noexcept {
    return {a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
            a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
            a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
            a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z};
}
inline float norm(Quat q) noexcept { return std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w); }
inline bool finite(Quat q) noexcept {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}
// The shorter way from one rotation to another at an even speed, within a thousandth of a degree. Only plain arithmetic, so that every
// machine gets the same bits. (Correction of the speed: A. Kapoulkine, "Approximating slerp".)
inline Quat slerp(Quat a, Quat b, float t) noexcept {
    const float c = a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w, d = c < 0 ? -c : c;
    const float p = 1.0904f + d*(-3.2452f + d*(3.55645f - d*1.43519f)), q = 0.848013f + d*(-1.06021f + d*0.215638f);
    const float k = p*(t - .5f)*(t - .5f) + q, even = t + t*(t - .5f)*(t - 1)*k;
    const float u = 1 - even, v = c < 0 ? -even : even;
    const Quat m{a.x*u + b.x*v, a.y*u + b.y*v, a.z*u + b.z*v, a.w*u + b.w*v};
    const float n = norm(m);
    return n > 0 ? Quat{m.x/n, m.y/n, m.z/n, m.w/n} : a;
}
inline Quat axisAngle(Vec3 axis, float radians) noexcept {
    const auto n = length(axis);
    if (!(n > 0)) return {};
    const auto s = std::sin(radians/2)/n;
    return {axis.x*s, axis.y*s, axis.z*s, std::cos(radians/2)};
}
inline Vec3 rotate(Quat q, Vec3 v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const auto t = cross(u, v)*2.f;
    return v + t*q.w + cross(u, t);
}

// Column basis plus origin. axis[i] is the image of unit vector i.
struct Affine {
    std::array<Vec3,3> axis{{{1,0,0},{0,1,0},{0,0,1}}};
    Vec3 origin{};
    bool operator==(const Affine&) const = default;

    constexpr Vec3 direction(Vec3 d) const noexcept { return axis[0]*d.x + axis[1]*d.y + axis[2]*d.z; }
    constexpr Vec3 point(Vec3 p) const noexcept { return direction(p) + origin; }
    constexpr Affine operator*(const Affine& child) const noexcept {
        return {{direction(child.axis[0]), direction(child.axis[1]), direction(child.axis[2])}, point(child.origin)};
    }
    constexpr float determinant() const noexcept { return dot(axis[0], cross(axis[1], axis[2])); }
    bool finite() const noexcept {
        return base::finite(axis[0]) && base::finite(axis[1]) && base::finite(axis[2]) && base::finite(origin);
    }
    std::optional<Affine> inverse() const noexcept {
        const auto det = determinant();
        if (!std::isfinite(det) || std::abs(det) < 1e-12f) return {};
        Affine r;
        const std::array<Vec3,3> rows{cross(axis[1], axis[2]), cross(axis[2], axis[0]), cross(axis[0], axis[1])};
        r.axis = {Vec3{rows[0].x, rows[1].x, rows[2].x}*(1/det),
                  Vec3{rows[0].y, rows[1].y, rows[2].y}*(1/det),
                  Vec3{rows[0].z, rows[1].z, rows[2].z}*(1/det)};
        r.origin = -r.direction(origin);
        if (!r.finite()) return {};
        return r;
    }
};
}
