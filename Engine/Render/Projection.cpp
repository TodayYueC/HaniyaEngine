#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <cmath>

namespace haniya::render {
namespace {
// Gauss and Jordan with row pivots. The smallest pivot, in relation to the largest entry, is left in `least`.
std::array<double, 16> solve(const Matrix4& m, double& least) noexcept {
    double a[4][8]{}, largest = 0;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) a[r][c] = m[r * 4 + c], largest = std::max(largest, std::abs(a[r][c]));
        a[r][4 + r] = 1;
    }
    least = largest > 0 ? 1 : 0;
    for (int c = 0; c < 4 && least > 0; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(a[r][c]) > std::abs(a[pivot][c])) pivot = r;
        std::swap(a[c], a[pivot]);
        const double d = a[c][c];
        least = std::min(least, std::abs(d) / largest);
        if (!(least > 0)) break;
        for (double& v : a[c]) v /= d;
        for (int r = 0; r < 4; ++r)
            if (r != c)
                for (int k = 7; k >= c; --k) a[r][k] -= a[r][c] * a[c][k];
    }
    std::array<double, 16> out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[r * 4 + c] = a[r][4 + c];
    return out;
}
}  // namespace

std::array<double, 16> inverse(const Matrix4& m) noexcept {
    double least;
    return solve(m, least);
}

bool hasInverse(const Matrix4& m) noexcept {
    double least;
    solve(m, least);
    return least > 1e-12;
}

Matrix4 projectionOf(const Lens& lens, float aspect) noexcept {
    Matrix4 p{};
    if (const auto& own = lens.projection) {
        for (int i = 0; i < 16; ++i) p[i] = (*own)[i % 4 * 4 + i / 4];
        return p;
    }
    const float n = lens.nearPlane, f = lens.farPlane;
    if (lens.orthographic) {
        const float hh = lens.height * .5f, hw = hh * aspect;
        p[0] = 1 / hw;
        p[5] = 1 / hh;
        p[10] = 1 / (n - f);
        p[11] = n / (n - f);
        p[15] = 1;
    } else {
        const float t = 1 / std::tan(lens.fovY * .5f);
        p[0] = t / aspect;
        p[5] = t;
        p[10] = f / (n - f);
        p[11] = n * f / (n - f);
        p[14] = -1;
    }
    return p;
}

bool isParallel(const Lens& lens) noexcept {
    if (!lens.projection) return lens.orthographic;
    const auto& p = *lens.projection;
    return p[3] == 0 && p[7] == 0 && p[11] == 0;
}

Vec3 seenAt(const Lens& lens, float aspect, float x, float y, float distance) noexcept {
    const auto back = inverse(projectionOf(lens, aspect));
    const auto at = [&](double depth) {
        std::array<double, 4> p;
        for (int r = 0; r < 4; ++r) p[r] = back[r * 4] * x + back[r * 4 + 1] * y + back[r * 4 + 2] * depth + back[r * 4 + 3];
        return p;
    };
    // The line of sight through two depths.
    const auto a = at(.25), b = at(.5);
    std::array<double, 3> from, along;
    for (int i = 0; i < 3; ++i) from[i] = a[i] / a[3], along[i] = b[i] / b[3] - from[i];
    const double t = (-distance - from[2]) / along[2];
    return {float(from[0] + along[0] * t), float(from[1] + along[1] * t), -distance};
}
}  // namespace haniya::render
