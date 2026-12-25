#include <haniya/script/ModelParts.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::script {
namespace {
using base::Vec3;

// A transform holds rotation and scale, but not the shear a parent's uneven scale can leave in a
// matrix. Any matrix is rotation * scale * rotation, which two nested entities can hold.
struct Pose {
    world::Transform outer;
    std::optional<world::Transform> inner;
};

world::Transform turned(const std::array<Vec3, 3>& columns) {
    return world::Transform::decompose({columns, {}}).value_or(world::Transform{});
}

Pose poseOf(const base::Affine& m) {
    if (auto simple = world::Transform::decompose(m)) return {*simple, {}};
    // One-sided Jacobi: turn columns against each other until all are perpendicular.
    std::array<Vec3, 3> a = m.axis, v{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    for (int sweep = 0; sweep < 32; ++sweep)
        for (const auto& [p, q] : {std::pair{0, 1}, std::pair{0, 2}, std::pair{1, 2}}) {
            const double x = dot(a[p], a[p]), y = dot(a[q], a[q]), z = dot(a[p], a[q]);
            if (std::abs(z) <= 1e-9 * std::sqrt(x * y)) continue;
            const double angle = .5 * std::atan2(2 * z, x - y);
            const float c = float(std::cos(angle)), s = float(std::sin(angle));
            for (auto* set : {&a, &v}) {
                const auto first = (*set)[p], second = (*set)[q];
                (*set)[p] = first * c + second * s;
                (*set)[q] = second * c - first * s;
            }
        }
    Pose pose;
    std::array<float, 3> size{length(a[0]), length(a[1]), length(a[2])};
    const float most = std::max({size[0], size[1], size[2]});
    // Directions a flattened model has lost can point anywhere perpendicular to the others.
    std::array<bool, 3> known{};
    for (int i = 0; i < 3; ++i)
        if ((known[i] = size[i] > most * 1e-6f)) a[i] = a[i] * (1 / size[i]);
        else size[i] = 0;
    for (int i = 0; i < 3; ++i) {
        if (known[i]) continue;
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        if (known[j] && known[k]) a[i] = cross(a[j], a[k]);
        else {
            const int other = known[j] ? j : known[k] ? k : -1;
            if (other < 0) a[i] = {i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f};
            else {
                const auto n = a[other];
                const auto side = cross(n, std::abs(n.x) < .9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
                a[i] = side * (1 / length(side));
            }
        }
        known[i] = true;
    }
    if (dot(a[0], cross(a[1], a[2])) < 0) {
        a[0] = -a[0];
        size[0] = -size[0];
    }
    // v holds a pure rotation: it started as one and was only turned.
    pose.outer = turned(a);
    pose.outer.position = m.origin;
    pose.outer.scale = {size[0], size[1], size[2]};
    pose.inner = turned({Vec3{v[0].x, v[1].x, v[2].x}, Vec3{v[0].y, v[1].y, v[2].y}, Vec3{v[0].z, v[1].z, v[2].z}});
    return pose;
}
}  // namespace

std::vector<ModelPart> modelParts(const content::ModelAsset& model) {
    std::vector<ModelPart> out;
    std::vector<int> insides;  // What children and meshes hang on; differs from the node only when it is sheared.
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& n = model.nodes[i];
        const auto pose = poseOf(n.local);
        out.push_back({n.key, pose.outer, n.parent < 0 ? -1 : insides[std::size_t(n.parent)], int(i), -1, true, n.joint});
        if (pose.inner) out.push_back({n.key + "/shear", *pose.inner, int(out.size()) - 1, int(i)});
        const int inside = int(out.size()) - 1;
        insides.push_back(inside);
        if (n.meshes.size() == 1) out.back().mesh = int(n.meshes[0]);
        else for (const auto mesh : n.meshes) out.push_back({n.key + "/" + model.meshes[mesh].key, {}, inside, int(i), int(mesh)});
    }
    return out;
}
}
