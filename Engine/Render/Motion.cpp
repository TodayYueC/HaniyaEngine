#include <haniya/render/Motion.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::render {
namespace {
using world::Affine;
using world::Transform;

Vec3 mix(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
float mix(float a, float b, float t) { return a + (b - a) * t; }
}  // namespace

Affine blend(const Affine& a, const Affine& b, float alpha) {
    const auto from = Transform::decompose(a), to = Transform::decompose(b);
    if (!from || !to || (from->scale.x < 0) != (to->scale.x < 0)) {
        Affine out;
        for (int i = 0; i < 3; ++i) out.axis[i] = mix(a.axis[i], b.axis[i], alpha);
        out.origin = mix(a.origin, b.origin, alpha);
        return out;
    }
    Transform t;
    t.position = mix(from->position, to->position, alpha);
    t.scale = mix(from->scale, to->scale, alpha);
    const auto p = from->rotation;
    auto q = to->rotation;
    const float cosine = p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w;
    const float sign = cosine < 0 ? -1.f : 1.f, angle = std::acos(std::min(cosine * sign, 1.f));
    // Slerp keeps the speed even; below this angle its divisor vanishes and a straight blend is the same.
    float u = 1 - alpha, v = alpha;
    if (angle > 1e-3f) {
        u = std::sin(u * angle) / std::sin(angle);
        v = std::sin(v * angle) / std::sin(angle);
    }
    v *= sign;
    q = {p.x * u + q.x * v, p.y * u + q.y * v, p.z * u + q.z * v, p.w * u + q.w * v};
    const float n = base::norm(q);
    t.rotation = {q.x / n, q.y / n, q.z / n, q.w / n};
    return t.matrix();
}

std::uint64_t& Motion::jumpOf(std::uint32_t slot) {
    if (slot >= jumpOf_.size()) jumpOf_.resize(std::size_t(slot) + 1);
    return jumpOf_[slot];
}

// Whether the entity or something above it jumps in this step. The answer is kept for all it passes on
// the way up, so that every entity is looked at once however many jump and however deep they are.
bool Motion::jumpsNow(const world::World& world, EntityHandle entity) {
    bool jump = false;
    asked_.clear();
    for (std::optional<EntityHandle> at = entity; at; at = world.parent(*at)) {
        if (const auto known = jumpOf(at->slot); known / 2 == step_) {
            jump = known % 2;
            break;
        }
        asked_.push_back(at->slot);
    }
    for (const auto slot : asked_) jumpOf_[slot] = step_ * 2 + jump;
    return jump;
}

void Motion::visit(world::World& world, EntityHandle entity, bool anyJump) {
    if (entity.slot >= places_.size()) places_.resize(std::size_t(entity.slot) + 1);
    auto& p = places_[entity.slot];
    if (p.step == step_) return;
    const auto* now = world.cachedTransform(entity);
    if (!now) return;
    const bool known = p.generation == entity.generation && p.step + 1 == step_;
    p.generation = entity.generation;
    p.step = step_;
    if (known && *now == p.now) return;
    const bool skip = anyJump && jumpsNow(world, entity);
    if (skip && !p.jumped) {
        p.jumped = true;
        jumps_.push_back(entity.slot);
    }
    if (known && !skip) {
        p.past = p.now;
        p.moved = step_;
    }
    p.now = *now;
}

void Motion::record(world::World& world, std::span<const EntityHandle> jumped) {
    world.updateTransforms();
    ++step_;
    for (const auto entity : jumped)
        if (world.alive(entity)) jumpOf(entity.slot) = step_ * 2 + 1;  // It can be destroyed later in the step that moved it.
    const bool anyJump = !jumped.empty();
    const auto each = [&](const char* name, auto&& fn) {
        if (const auto type = world.typeNamed(name))
            for (const auto entity : world.pool(*type)->handles()) fn(entity);
    };
    each("core.MeshInstance", [&](EntityHandle e) { visit(world, e, anyJump); });
    each("core.Light", [&](EntityHandle e) { visit(world, e, anyJump); });
    each("core.Lens", [&](EntityHandle e) {
        visit(world, e, anyJump);
        const bool jump = e.slot < places_.size() && places_[e.slot].jumped;
        cameraJumped_ |= jump;
        const auto& lens = *world.find<Lens>(e);
        const auto it = std::find_if(cameras_.begin(), cameras_.end(), [&](const Camera& c) { return c.entity == e; });
        if (it == cameras_.end()) {
            cameras_.push_back({e, step_, lens, lens});
        } else {
            it->past = jump ? lens : it->now;
            it->now = lens;
            it->step = step_;
        }
    });
    each("core.Pose", [&](EntityHandle e) {
        if (e.slot >= bent_.size()) bent_.resize(std::size_t(e.slot) + 1);
        auto& b = bent_[e.slot];
        const auto& now = world.find<Pose>(e)->data;
        const bool known = b.generation == e.generation && b.step + 1 == step_;
        b.generation = e.generation;
        b.step = step_;
        if (known && now == b.now) return;
        b.past = b.now;
        b.between.reset();
        if (known && !(anyJump && jumpsNow(world, e))) b.changed = step_;
        b.now = now;
    });
    std::erase_if(cameras_, [&](const Camera& c) { return c.step != step_; });
}

const Motion::Place* Motion::find(EntityHandle entity) const {
    if (entity.slot >= places_.size() || places_[entity.slot].generation != entity.generation) return nullptr;
    return &places_[entity.slot];
}

std::optional<Affine> Motion::at(EntityHandle entity, float alpha) const {
    const auto* p = find(entity);
    if (!p || p->moved != step_ || alpha >= 1) return std::nullopt;
    return blend(p->past, p->now, alpha);
}

void Motion::lens(EntityHandle camera, float alpha, Lens& lens) const {
    const auto it = std::find_if(cameras_.begin(), cameras_.end(), [&](const Camera& c) { return c.entity == camera; });
    if (it == cameras_.end() || alpha >= 1 || it->past.orthographic != lens.orthographic || it->past.projection.has_value() != lens.projection.has_value()) return;
    lens.fovY = mix(it->past.fovY, lens.fovY, alpha);
    lens.height = mix(it->past.height, lens.height, alpha);
    lens.nearPlane = mix(it->past.nearPlane, lens.nearPlane, alpha);
    lens.farPlane = mix(it->past.farPlane, lens.farPlane, alpha);
    if (lens.projection)
        for (std::size_t i = 0; i < 16; ++i) (*lens.projection)[i] = mix((*it->past.projection)[i], (*lens.projection)[i], alpha);
}

std::shared_ptr<const PoseData> Motion::pose(EntityHandle entity, const std::shared_ptr<const PoseData>& now, float alpha) {
    if (alpha >= 1 || entity.slot >= bent_.size()) return now;
    auto& b = bent_[entity.slot];
    if (b.generation != entity.generation || b.changed != step_ || b.now != now) return now;
    if (!b.between || b.alpha != alpha) b.between = blend(b.past, b.now, alpha), b.alpha = alpha;
    return b.between;
}

bool Motion::jumped(EntityHandle entity) const {
    return entity.slot < places_.size() && places_[entity.slot].jumped && places_[entity.slot].generation == entity.generation;
}

void Motion::clearJumps() {
    for (const auto slot : jumps_) places_[slot].jumped = false;
    jumps_.clear();
    cameraJumped_ = false;
}

}  // namespace haniya::render
