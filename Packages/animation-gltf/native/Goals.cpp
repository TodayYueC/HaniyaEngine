// What joints do beside the clips: reach for something, look at it, stand on the ground.
#include "Animation.hpp"

namespace anim {
namespace {
// Turns a joint where it is, in the model, and all that hangs on it along.
void swing(const Model& model, Pose& pose, std::vector<Matrix>& joints, std::size_t joint, Quat by) {
    const int up = model.joints[joint].parent;
    const auto parent = rotationOf(up < 0 ? model.base : joints[std::size_t(up)]);
    auto& turn = pose.joints[joint].turn;
    turn = unit(back(parent) * by * parent * turn);
    model.stand(pose, joints, joint);
}

// Bends two bones so that the last joint comes to a place. The middle one stays on the side where it is, or goes to that of `pole`.
void reach(const Model& model, Pose& pose, std::vector<Matrix>& joints, const int* chain, V3 target, const V3* pole) {
    const auto top = std::size_t(chain[0]), mid = std::size_t(chain[1]), end = std::size_t(chain[2]);
    const auto a = joints[top].origin, b = joints[mid].origin, c = joints[end].origin;
    const float upper = length(b - a), lower = length(c - b);
    if (upper < 1e-6f || lower < 1e-6f) return;
    const auto way = unit(target - a, unit(c - a, V3{0, -1, 0}));
    // Never quite straight, where the side it bends to would be lost.
    const float far = std::clamp(length(target - a), std::abs(upper - lower) + 1e-4f, (upper + lower) * 0.9995f);
    const auto aside = [&](V3 v) { return v - way * dot(v, way); };
    auto side = aside(pole ? *pole - a : b - a);
    if (length(side) < 1e-4f * upper) side = aside(b - (a + c) * .5f);
    if (length(side) < 1e-4f * upper) side = aside(std::abs(way.z) < .9f ? V3{0, 0, 1} : V3{0, 1, 0});
    side = unit(side);
    const float along = (upper * upper + far * far - lower * lower) / (2 * far);
    const auto knee = a + way * along + side * std::sqrt(std::max(0.f, upper * upper - along * along));
    swing(model, pose, joints, top, between(b - a, knee - a));
    swing(model, pose, joints, mid, between(joints[end].origin - joints[mid].origin, a + way * far - joints[mid].origin));
}
// Turns a joint to a rotation in the model.
void face(const Model& model, Pose& pose, std::vector<Matrix>& joints, std::size_t joint, Quat wanted) {
    swing(model, pose, joints, joint, wanted * back(rotationOf(joints[joint])));
}
}  // namespace

void pursue(const Model& model, const Goal& g, Pose& pose, std::vector<Matrix>& joints) {
    const auto& v = g.values;
    const auto vec = [&](std::size_t i) { return V3{v[i], v[i + 1], v[i + 2]}; };
    const auto quat = [&](std::size_t i) { return Quat{v[i], v[i + 1], v[i + 2], v[i + 3]}; };
    const auto joint = std::size_t(g.joints[0]);
    switch (g.kind) {
    case Goal::Reach: {  // target, weight, whether to turn, rotation, whether there is a pole, pole
        const auto end = std::size_t(g.joints[2]);
        const auto was = rotationOf(joints[end]);
        const auto pole = vec(10);
        reach(model, pose, joints, g.joints.data(), mix(joints[end].origin, vec(0), v[3]), v[9] != 0 ? &pole : nullptr);
        face(model, pose, joints, end, v[4] != 0 ? mix(was, quat(5), v[3]) : was);
        break;
    }
    case Goal::Look: {  // target, weight, forward at rest, cosine of the limit
        const auto last = std::size_t(g.joints.back());
        const auto own = turn(back(rotationOf(model.restJoints[last])), vec(4));
        const auto count = g.joints.size();
        const auto now = turn(rotationOf(joints[last]), own);
        auto by = between(now, vec(0) - joints[last].origin);
        // Not further from where the clips look than the limit.
        if (2 * by.w * by.w - 1 < v[7]) {
            const float half = std::sqrt(std::max(0.f, (1 + v[7]) / 2)), rest = std::sqrt(std::max(0.f, 1 - half * half));
            const auto axis = unit(V3{by.x, by.y, by.z});
            by = {axis.x * rest, axis.y * rest, axis.z * rest, half};
        }
        const auto wanted = turn(mix(Quat{}, by, v[3]), now);
        for (std::size_t i = 0; i < count; ++i)  // Each joint of the chain does its part.
            swing(model, pose, joints, std::size_t(g.joints[i]), mix(Quat{}, between(turn(rotationOf(joints[last]), own), wanted), 1 / float(count - i)));
        break;
    }
    case Goal::Move: {  // way in the model
        const int up = model.joints[joint].parent;
        auto& at = pose.joints[joint].at;
        const auto& parent = up < 0 ? model.base : joints[std::size_t(up)];
        at = at + inverse(parent).direction(vec(0));
        model.stand(pose, joints, joint);
        break;
    }
    case Goal::Turn:  // rotation, weight, whether it is in the model
        if (v[5] != 0) swing(model, pose, joints, joint, mix(Quat{}, quat(0), v[4]));
        else {
            auto& own = pose.joints[joint].turn;
            own = unit(own * mix(Quat{}, quat(0), v[4]));
            model.stand(pose, joints, joint);
        }
        break;
    case Goal::Place: {  // which of them, position, rotation, scale, weight
        auto& own = pose.joints[joint];
        auto next = own;
        const auto which = unsigned(v[0]);
        if (which & 1) next.at = vec(1);
        if (which & 2) next.turn = quat(4);
        if (which & 4) next.scale = vec(8);
        own = mix(own, next, v[11]);
        model.stand(pose, joints, joint);
        break;
    }
    }
}

void stand(Animator& a, float seconds, Pose& pose, std::vector<Matrix>& joints) {
    auto& f = a.feet;
    if (f.all.empty()) return;
    const auto toward = [](float from, float to, float most) { return from < to ? std::min(from + most, to) : std::max(from - most, to); };
    f.weight = toward(f.weight, f.toward, seconds * 5);
    if (f.weight <= 0 && f.toward <= 0) {
        f.all.clear();
        return;
    }
    const float k = seconds * f.speed / (1 + seconds * f.speed);
    float lowest = 1e30f;
    for (auto& foot : f.all) {
        foot.height += (foot.wanted - foot.height) * k;
        foot.normal = unit(mix(foot.normal, foot.wantedNormal, k), V3{0, 1, 0});
        lowest = std::min(lowest, foot.height);
    }
    // The hips go down until the lower foot stands; the other leg bends.
    f.drop += (lowest - f.drop) * k;
    const auto& model = a.model();
    std::vector<V3> places;
    std::vector<Quat> turns;
    for (const auto& foot : f.all) {
        const auto& m = joints[std::size_t(model.need(foot.joint))];
        places.push_back(m.origin), turns.push_back(rotationOf(m));
    }
    pursue(model, {Goal::Move, {model.need(f.hips)}, {0, f.drop * f.weight, 0}}, pose, joints);
    for (std::size_t i = 0; i < f.all.size(); ++i) {
        const auto& foot = f.all[i];
        const int end = model.need(foot.joint), mid = model.joints[std::size_t(end)].parent, top = mid < 0 ? -1 : model.joints[std::size_t(mid)].parent;
        if (top < 0) wrong(model.key + ": " + foot.joint + " has no two joints above it that could bend");
        const int chain[]{top, mid, end};
        reach(model, pose, joints, chain, places[i] + V3{0, foot.height * f.weight, 0}, nullptr);
        face(model, pose, joints, std::size_t(end), mix(Quat{}, between(V3{0, 1, 0}, foot.normal), f.weight) * turns[i]);
    }
}
}
