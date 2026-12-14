#pragma once
#include "raylib.h"
#include <array>
#include <cmath>
#include <limits>

namespace haniya {
// OpenGL clip inequalities: -w <= x,y,z <= w. Keep touching or uncertain
// bounds; rejecting a visible object is worse than submitting an extra one.
class Frustum {
    struct Plane {
        Vector3 n;
        float offset;
        Vector3 magnitude;
    };
    std::array<Plane,6> planes_;
public:
    explicit Frustum(Matrix clip) {
        const float rows[][4] = {
            {clip.m0, clip.m4, clip.m8,  clip.m12},
            {clip.m1, clip.m5, clip.m9,  clip.m13},
            {clip.m2, clip.m6, clip.m10, clip.m14},
            {clip.m3, clip.m7, clip.m11, clip.m15}
        };
        for (int i = 0; i < 6; ++i) {
            const auto row = rows[i/2];
            const auto w = rows[3];
            const float sign = (i % 2) ? -1.f : 1.f;
            const Vector3 n{w[0]+sign*row[0], w[1]+sign*row[1], w[2]+sign*row[2]};
            planes_[i] = {n, w[3]+sign*row[3], {std::abs(n.x),std::abs(n.y),std::abs(n.z)}};
        }
    }

    bool intersects(Vector3 center, Vector3 half) const noexcept {
        for (const auto& plane : planes_) {
            const auto n = plane.n, m = plane.magnitude;
            const float x = n.x*center.x, y = n.y*center.y, z = n.z*center.z;
            const float radius = m.x*half.x + m.y*half.y + m.z*half.z;
            const float distance = x + y + z + plane.offset;
            const float error = 16 * std::numeric_limits<float>::epsilon() *
                (1 + std::abs(x) + std::abs(y) + std::abs(z) + std::abs(plane.offset) + radius);
            if (distance + radius < -error) return false;
        }
        return true;
    }
};
}
