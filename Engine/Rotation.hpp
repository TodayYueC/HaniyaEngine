#pragma once
#include "Scene.hpp"
#include <cmath>
#include <numbers>

namespace haniya {
// Right-handed orthonormal basis, stored as three column vectors. Matrix products
// compose parent * local. No dependency on a particular graphics math library.
struct Rotation {
    std::array<Vec3,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};

    Vec3 apply(Vec3 v) const noexcept {
        Vec3 result;
        for (int i = 0; i < 3; ++i)
            result[i] = axes[0][i]*v[0] + axes[1][i]*v[1] + axes[2][i]*v[2];
        return result;
    }
    Vec3 inverse(Vec3 v) const noexcept {
        Vec3 result;
        for (int i = 0; i < 3; ++i)
            result[i] = axes[i][0]*v[0] + axes[i][1]*v[1] + axes[i][2]*v[2];
        return result;
    }
    Vec3 extent(Vec3 half) const noexcept {
        Vec3 result;
        for (int i = 0; i < 3; ++i)
            result[i] = std::abs(axes[0][i])*half[0] + std::abs(axes[1][i])*half[1] +
                        std::abs(axes[2][i])*half[2];
        return result;
    }
    Rotation inverted() const noexcept {
        Rotation result;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) result.axes[i][j] = axes[j][i];
        return result;
    }
    Rotation operator*(const Rotation& rhs) const noexcept {
        Rotation result;
        for (int i = 0; i < 3; ++i) result.axes[i] = apply(rhs.axes[i]);
        return result;
    }
    Vec3 degrees() const noexcept {
        constexpr double toDegrees = 180/std::numbers::pi;
        const double cy = std::hypot(double(axes[0][0]),double(axes[0][1]));
        const auto angle = [](float a,float b) {
            return float(std::atan2(double(a),double(b))*toDegrees);
        };
        const float y = float(std::atan2(-double(axes[0][2]),cy)*toDegrees);
        // At the pole X and Z are coupled; choose X=0 for a stable representative.
        if (cy < 1e-6) return {0,y,angle(-axes[1][0],axes[1][1])};
        return {angle(axes[1][2],axes[2][2]),y,angle(axes[0][1],axes[0][0])};
    }
};

inline Rotation rotation(Vec3 degrees) noexcept {
    if (degrees == Vec3{}) return {};
    auto trig = [](float angle) {
        const auto d = std::remainder(double(angle),360.0);
        // Exact cardinal rotations keep adjacent grid cells flush.
        if (d == 0) return std::array{0.f,1.f};
        if (d == 90) return std::array{1.f,0.f};
        if (d == -90) return std::array{-1.f,0.f};
        if (std::abs(d) == 180) return std::array{0.f,-1.f};
        const double rad = d*std::numbers::pi/180;
        return std::array{float(std::sin(rad)),float(std::cos(rad))};
    };
    const auto [sx,cx] = trig(degrees[0]);
    const auto [sy,cy] = trig(degrees[1]);
    const auto [sz,cz] = trig(degrees[2]);
    Rotation r;
    r.axes[0] = {cz*cy,sz*cy,-sy};
    r.axes[1] = {cz*sy*sx-sz*cx,sz*sy*sx+cz*cx,cy*sx};
    r.axes[2] = {cz*sy*cx+sz*sx,sz*sy*cx-cz*sx,cy*cx};
    return r;
}
}
