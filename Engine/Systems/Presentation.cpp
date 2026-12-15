#include <haniya/systems/Presentation.hpp>
#include <algorithm>
#include <cmath>

namespace haniya::systems {
namespace {
Error invalid(EntityHandle h, std::string message) {
    return Error{ErrorCode::InvalidValue, "slot " + std::to_string(h.slot), std::move(message)};
}

Status prime(StepContext& ctx) {
    std::vector<EntityHandle> pending;
    if (auto error = ctx.each<const Sprite>([&](EntityHandle h, const Sprite& s) {
            if (!s.primed) pending.push_back(h);
        }))
        return error;
    for (auto h : pending) {
        auto* sprite = ctx.write<Sprite>(h);
        if (!sprite->sheet) return invalid(h, "sprite has no sheet");
        if (auto error = validate(*sprite->sheet)) return invalid(h, error->message);
        auto world = ctx.worldTransform(h);
        if (auto* error = std::get_if<Error>(&world)) return *error;
        sprite->previous = std::get<Affine>(world).origin;
        sprite->frame = sprite->sheet->idle.first;
        sprite->moving = sprite->flipped = false;
        sprite->age = 0;
        sprite->primed = true;
    }
    return {};
}

// Runs after physics so the pose reflects the displacement actually achieved.
Status animate(StepContext& ctx) {
    std::vector<EntityHandle> sprites;
    if (auto error = ctx.each<const Sprite>([&](EntityHandle h, const Sprite& s) {
            if (s.primed) sprites.push_back(h);
        }))
        return error;
    for (auto h : sprites) {
        auto world = ctx.worldTransform(h);
        if (auto* error = std::get_if<Error>(&world)) return *error;
        const auto position = std::get<Affine>(world).origin;
        auto& s = *ctx.write<Sprite>(h);
        const auto& sheet = *s.sheet;
        const bool horizontal = position.x != s.previous.x;
        const bool moving = sheet.move && (horizontal || position.y != s.previous.y);
        if (horizontal && sheet.faceMotion) s.flipped = position.x < s.previous.x;
        s.age = moving != s.moving ? 0 : s.age + 1;
        s.moving = moving;
        const auto& clip = moving ? *sheet.move : sheet.idle;
        s.frame = clip.first + unsigned((s.age / clip.ticks) % clip.count);
        s.previous = position;
    }
    return {};
}

Status follow(StepContext& ctx) {
    std::vector<EntityHandle> cameras;
    if (auto error = ctx.each<const Camera>([&](EntityHandle h, const Camera&) { cameras.push_back(h); }))
        return error;
    for (auto h : cameras) {
        auto& camera = *ctx.write<Camera>(h);
        if (auto error = validate(camera)) return invalid(h, error->message);
        if (!camera.follow.valid()) {
            camera.look = camera.target;
            continue;
        }
        auto anchor = ctx.worldTransform(camera.follow);
        if (std::holds_alternative<Error>(anchor)) {
            const auto lost = camera.follow;
            camera.follow = {};  // Keep the last pose and report once.
            if (auto error = ctx.emit(CameraTargetLost{h, lost})) return error;
            continue;
        }
        const auto point = std::get<Affine>(anchor).origin;
        const auto* local = ctx.read<Transform>(h);
        if (!local) return invalid(h, "camera needs core.Transform");
        if (ctx.parent(h)) return invalid(h, "a following camera must be a root");
        auto next = *local;
        next.position = point + camera.offset;
        camera.look = point + camera.target;
        if (auto error = ctx.setTransform(h, next)) return error;
    }
    return {};
}
}

Status validate(const SpriteSheet& sheet) {
    auto valid = [&](Clip clip) {
        return clip.ticks && clip.count &&
               std::uint64_t(clip.first) + clip.count <= std::uint64_t(sheet.columns) * sheet.rows;
    };
    if (!sheet.columns || !sheet.rows || sheet.columns > 8192 || sheet.rows > 8192)
        return Error{ErrorCode::InvalidValue, "core.Sprite", "sheet grid must be 1 to 8192 cells per side"};
    if (!valid(sheet.idle) || (sheet.move && !valid(*sheet.move)))
        return Error{ErrorCode::InvalidValue, "core.Sprite", "clip frames must lie inside the sheet"};
    return {};
}

Status validate(const Camera& camera) {
    if (!(camera.fov >= 1 && camera.fov <= 175 && camera.span >= .001f && camera.span <= 1000000))
        return Error{ErrorCode::InvalidValue, "core.Camera", "invalid camera fov or span"};
    const auto d = camera.offset - camera.target;
    const double distance2 = double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z;
    if (!base::finite(camera.offset) || !base::finite(camera.target) || !(distance2 >= 1e-8 && distance2 <= 1e30))
        return Error{ErrorCode::InvalidValue, "core.Camera", "offset and target must define a finite, nonzero view"};
    return {};
}

Status installPresentation(Simulation& simulation) {
    auto& world = simulation.world();
    if (auto error = world.registerComponent<Sprite>("core.Sprite")) return error;
    if (auto error = world.registerComponent<Camera>("core.Camera")) return error;
    if (auto error = simulation.registerStream<CameraTargetLost>("core.CameraTargetLost")) return error;
    for (auto system : {System{"core.sprite.prime", Phase::Begin, {"core.Transform"}, {"core.Sprite"}, {}, {}, prime},
                        System{"core.sprite", Phase::PostGame, {"core.Transform"}, {"core.Sprite"}, {}, {}, animate},
                        System{"core.camera", Phase::PostGame, {}, {"core.Camera", "core.Transform",
                                                                     "core.CameraTargetLost"}, {}, {}, follow}})
        if (auto error = simulation.addSystem(std::move(system))) return error;
    return {};
}
}
