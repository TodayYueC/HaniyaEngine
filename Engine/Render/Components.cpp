#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <haniya/render/Projection.hpp>

#include <algorithm>
#include <cmath>

namespace haniya::render {
namespace {
bool positive(float v) { return std::isfinite(v) && v > 0; }
}

Status install(World& world) {
    if (auto error = world.registerComponent<MeshInstance>("core.MeshInstance")) return error;
    if (auto error = world.registerComponent<Light>("core.Light")) return error;
    if (auto error = world.registerComponent<Lens>("core.Lens")) return error;
    if (auto error = world.registerComponent<Pose>("core.Pose")) return error;
    if (auto error = world.registerComponent<Bone>("core.Bone")) return error;
    return world.registerComponent<Canvas>("core.Canvas");
}

std::string_view kindName(LightKind kind) noexcept {
    switch (kind) {
    case LightKind::Directional: return "directional";
    case LightKind::Point: return "point";
    case LightKind::Spot: return "spot";
    }
    return "unknown";
}

Status validate(const Light& l) {
    const auto& c = l.color;
    if (!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z) || c.x < 0 || c.y < 0 || c.z < 0)
        return Error{ErrorCode::InvalidValue, "core.Light.color", "must be finite and not negative"};
    if (!std::isfinite(l.intensity) || l.intensity < 0)
        return Error{ErrorCode::InvalidValue, "core.Light.intensity", "must be finite and not negative"};
    if (l.kind != LightKind::Directional && !positive(l.range))
        return Error{ErrorCode::OutOfRange, "core.Light.range", "must be above 0"};
    if (!(l.radius >= 0) || !std::isfinite(l.radius)) return Error{ErrorCode::OutOfRange, "core.Light.radius", "must be 0 or more"};
    if (l.kind == LightKind::Spot && !(l.inner >= 0 && l.inner <= l.outer && l.outer < 1.5707963f))
        return Error{ErrorCode::OutOfRange, "core.Light.outer", "spot angles need 0 <= inner <= outer < pi/2"};
    return {};
}

Status validate(const Lens& l) {
    if (!positive(l.nearPlane) || !std::isfinite(l.farPlane) || l.farPlane <= l.nearPlane)
        return Error{ErrorCode::OutOfRange, "core.Lens.far", "needs 0 < near < far"};
    if (l.orthographic ? !positive(l.height) : !(positive(l.fovY) && l.fovY < 3.1415926f))
        return Error{ErrorCode::OutOfRange, l.orthographic ? "core.Lens.height" : "core.Lens.fov",
                     l.orthographic ? "must be above 0" : "must be within 0..pi"};
    if (!l.layers) return Error{ErrorCode::InvalidValue, "core.Lens.layers", "sees no layer"};
    if (l.projection && !(std::ranges::all_of(*l.projection, [](float x) { return std::isfinite(x); }) && hasInverse(*l.projection)))
        return Error{ErrorCode::InvalidValue, "core.Lens.projection", "must be finite and have an inverse"};
    const auto& v = l.viewport;
    if (!(v[0] >= 0 && v[1] >= 0 && v[2] > 0 && v[3] > 0 && v[0] + v[2] <= 1.0001f && v[1] + v[3] <= 1.0001f))
        return Error{ErrorCode::OutOfRange, "core.Lens.viewport", "must be a non-empty rectangle inside 0..1"};
    return {};
}

Status validate(const MeshInstance& instance, const Resources& resources) {
    if (auto error = resources.check(instance.mesh)) {
        error->path = "core.MeshInstance.mesh";
        return error;
    }
    for (float p : instance.params)
        if (!std::isfinite(p)) return Error{ErrorCode::InvalidValue, "core.MeshInstance.params", "must be finite"};
    const auto& c = instance.tint;
    if (!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) || !std::isfinite(c.a) || c.a < 0 || c.a > 1)
        return Error{ErrorCode::InvalidValue, "core.MeshInstance.tint", "must be finite with alpha within 0..1"};
    const auto& mesh = *resources.mesh(instance.mesh);
    const auto usable = [&](std::uint32_t slot) -> Status {
        if (auto error = resources.check(instance.materials[slot])) {
            error->path = "core.MeshInstance.materials[" + std::to_string(slot) + "]";
            error->message = "slot used by the mesh: " + error->message;
            return error;
        }
        return {};
    };
    if (mesh.submeshes.empty()) return usable(0);
    for (const auto& s : mesh.submeshes)
        if (auto error = usable(s.slot)) return error;
    return {};
}
}
