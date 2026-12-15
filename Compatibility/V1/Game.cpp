#include "Game.hpp"
#include "Engine/Hierarchy.hpp"
#include "Engine/Rotation.hpp"
#include "Engine/Script.hpp"
#include "Engine/Simulation.hpp"
#include <haniya/world/Replay.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace haniya::v1 {
namespace {
namespace w = haniya::world;
namespace s = haniya::systems;
using P = base::Vec3;
using w::EntityHandle;
using w::Status;
using w::StepContext;
constexpr float dt = static_cast<float>(tickSeconds);

struct Member { std::size_t index; };
struct Zone { std::size_t index; bool taken = false; };
struct Follow { EntityHandle parent; P local; std::size_t order; };
struct Progress {
    EntityHandle player{};
    bool active{};
    State state = State::Playing;
    std::size_t collected{}, required{};
    P start{};
    float right{}, forward{};
};

P vec(haniya::Vec3 v) { return {v[0], v[1], v[2]}; }
haniya::Vec3 arr(P v) { return {v.x, v.y, v.z}; }

// First normalized time at which the player center enters the closed volume. A negative result
// denotes a miss, including for a stationary player outside. Kept bit-for-bit from v1.
double entry(const Entity& zone, haniya::Vec3 start, haniya::Vec3 end) {
    const int dims = zone.flat() ? 2 : 3;
    if (zone.kind == "disc" || zone.kind == "sphere") {
        const double radius = zone.size[0] * .5;
        double a = 0, b = 0, c = -radius * radius;
        for (int i = 0; i < dims; ++i) {
            const double d = double(end[i]) - start[i];
            const double p = double(start[i]) - zone.position[i];
            a += d * d;
            b += p * d;
            c += p * p;
        }
        if (c <= 0) return 0;
        const double discriminant = b*b - a*c;
        if (b >= 0 || discriminant < 0) return -1;
        const double t = c / (-b + std::sqrt(discriminant));
        return t <= 1 ? t : -1;
    }
    const auto axes = rotation(zone.rotation).axes;
    double first = 0, last = 1;
    for (int i = 0; i < dims; ++i) {
        double p = 0, d = 0;
        for (int a = 0; a < dims; ++a) {
            p += (double(start[a]) - zone.position[a])*axes[i][a];
            d += (double(end[a]) - start[a])*axes[i][a];
        }
        const double half = .5 * zone.size[i];
        if (d == 0) {
            if (std::abs(p) > half) return -1;
            continue;
        }
        const double t1 = (-half - p) / d, t2 = (half - p) / d;
        first = std::max(first, std::min(t1,t2));
        last = std::min(last, std::max(t1,t2));
        if (first > last) return -1;
    }
    return first;
}

void require(const Status& status) {
    if (status) throw std::invalid_argument(status->path + ": " + status->message);
}
template<class T> T require(w::Result<T> result) {
    if (auto* error = std::get_if<w::Error>(&result)) throw std::invalid_argument(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
const char* triggerName(Trigger trigger) {
    return trigger == Trigger::Collect ? "collect" : trigger == Trigger::Finish ? "finish" : "hazard";
}
}

struct Game::Impl {
    Scene mirror;
    w::World world;
    w::Simulation simulation{world, dt};
    std::unique_ptr<s::Physics> physics;
    Script script{Scene{}};
    std::vector<EntityHandle> handles;
    EntityHandle progress{}, camera{};
    std::vector<Event> events;
    std::vector<s::AudioCue> sounds;
    s::AudioQueue audio;
    std::uint64_t ticks = 0;

    explicit Impl(const Scene& initial);
    P origin(StepContext& ctx, EntityHandle h) {
        auto result = ctx.worldTransform(h);
        return std::holds_alternative<w::Error>(result) ? P{} : std::get<base::Affine>(result).origin;
    }
    Status runScript(StepContext& ctx);
    Status control(StepContext& ctx);
    Status follow(StepContext& ctx);
    Status objectives(StepContext& ctx);
};

Game::Impl::Impl(const Scene& initial) {
    std::vector<haniya::Follow> followers;
    std::optional<CameraBinding> binding;
    mirror = worldSpace(initial, &followers, &binding);
    script = Script(mirror);
    physics = require(s::Physics::install(simulation));
    require(s::installPresentation(simulation));
    require(s::installAudio(simulation));
    require(world.registerComponent<Member>("v1.Entity"));
    require(world.registerComponent<Zone>("v1.Zone"));
    require(world.registerComponent<Follow>("v1.Follow"));
    require(world.registerComponent<Progress>("v1.State"));
    require(w::installOrigins(world));

    const auto n = mirror.entities.size();
    std::vector<bool> inherited(n);
    for (const auto& link : followers) inherited[link.child] = true;
    Progress state;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& e = mirror.entities[i];
        const auto h = require(world.create());
        handles.push_back(h);
        w::Transform t{vec(e.position)};
        if (e.rotation != haniya::Vec3{}) {
            base::Affine basis;
            const auto r = rotation(e.rotation);
            for (int a = 0; a < 3; ++a) basis.axis[a] = vec(r.axes[a]);
            if (auto decomposed = w::Transform::decompose(basis)) t.rotation = decomposed->rotation;
        }
        require(world.setTransform(h, t));
        require(world.add(h, Member{i}));
        w::Origin origin;
        origin.object = e.id;  // Legacy scenes name objects by id; queries find them with instancesOf.
        require(world.add(h, std::move(origin)));
        if (e.body != Body::None) {
            const bool round = e.kind == "disc" || e.kind == "sphere";
            s::Collider c{e.body == Body::Static ? s::Collider::Kind::Static : s::Collider::Kind::Kinematic};
            c.half = round ? P{.5f*e.size[0], .5f*e.size[0], .5f*e.size[0]}
                           : P{.5f*e.size[0], .5f*e.size[1], .5f*e.size[2]};
            c.flat = e.flat();
            c.round = round;
            require(world.add(h, c));
        }
        const bool player = e.id == "player";
        if (player || e.body == Body::Kinematic ||
            (e.body == Body::None && e.velocity != haniya::Vec3{} && !inherited[i]))
            require(world.add(h, s::Motion{vec(e.velocity)}));
        if (e.animation) {
            const auto& sheet = *e.animation;
            s::SpriteSheet copy{sheet.columns, sheet.rows, {sheet.idle.first, sheet.idle.count, sheet.idle.ticks}, {},
                                sheet.faceMotion};
            if (sheet.move) copy.move = s::Clip{sheet.move->first, sheet.move->count, sheet.move->ticks};
            if (e.texture.empty() || e.kind != "rect" || s::validate(copy))
                throw std::invalid_argument(e.id + ": invalid sprite animation");
            require(world.add(h, s::Sprite{std::make_shared<const s::SpriteSheet>(copy)}));
        }
        if (e.trigger != Trigger::None) {
            require(world.add(h, Zone{i}));
            state.active = true;
            if (e.trigger == Trigger::Collect) ++state.required;
        }
        if (player) state.player = h;
    }
    for (std::size_t k = 0; k < followers.size(); ++k)
        require(world.add(handles[followers[k].child], Follow{handles[followers[k].parent], vec(followers[k].local), k}));
    // Same checks and messages as the v1 constructor, in entity order.
    for (std::size_t i = 0; i < n; ++i) {
        const auto& e = mirror.entities[i];
        if (e.body == Body::Kinematic) {
            const auto inside = physics->overlaps(world, handles[i]);
            if (!inside.empty())
                throw std::invalid_argument(e.id + " starts inside " + mirror.entities[world.find<Member>(inside.front())->index].id);
        } else if (e.body == Body::Static && (e.velocity != haniya::Vec3{} || e.id == "player")) {
            throw std::invalid_argument("invalid static body: " + e.id);
        }
    }
    if (binding) {
        camera = require(world.create());
        require(world.setTransform(camera, w::Transform{vec(mirror.camera.position)}));
        const auto& rig = mirror.camera;
        require(world.add(camera, s::Camera{handles[binding->anchor], vec(binding->position), vec(binding->target),
                                            vec(rig.target), rig.fov, rig.span, rig.orthographic}));
    }
    progress = require(world.create());
    require(world.add(progress, state));

    std::vector<w::System> systems;
    const bool scripted = !mirror.script.empty();
    if (scripted)
        systems.push_back({"v1.script", w::Phase::PreGame, {"core.Transform"}, {"core.Motion", "v1.State"}, {}, {},
                           [this](StepContext& ctx) { return runScript(ctx); }});
    systems.push_back({"v1.control", w::Phase::PreGame, {"core.Transform"}, {"core.Motion", "v1.State"},
                       scripted ? std::vector<std::string>{"v1.script"} : std::vector<std::string>{}, {},
                       [this](StepContext& ctx) { return control(ctx); }});
    systems.push_back({"v1.follow", w::Phase::PostGame, {"v1.Entity"}, {"core.Transform", "v1.Follow"}, {},
                       {"core.camera", "core.sprite"}, [this](StepContext& ctx) { return follow(ctx); }});
    systems.push_back({"v1.objectives", w::Phase::PostGame, {"core.Transform", "core.Contact"},
                       {"v1.Zone", "v1.State", "core.Audio"}, {"v1.follow"}, {},
                       [this](StepContext& ctx) { return objectives(ctx); }});
    for (auto& system : systems) require(simulation.addSystem(std::move(system)));
    require(simulation.start());
}

Status Game::Impl::runScript(StepContext& ctx) {
    auto* state = ctx.write<Progress>(progress);
    for (std::size_t i = 0; i < handles.size(); ++i) mirror.entities[i].position = arr(origin(ctx, handles[i]));
    Input input{ctx.actions().value("right"), ctx.actions().value("forward")};
    try {
        script.step(mirror, ctx.tick().value + 1, input, state->collected);
    } catch (const std::exception& error) {
        return w::Error{w::ErrorCode::Unknown, "script", error.what()};
    }
    state->right = input.right;
    state->forward = input.forward;
    for (std::size_t i = 0; i < handles.size(); ++i)
        if (mirror.entities[i].body == Body::Kinematic)
            ctx.write<s::Motion>(handles[i])->velocity = vec(mirror.entities[i].velocity);
    return {};
}

Status Game::Impl::control(StepContext& ctx) {
    auto* state = ctx.write<Progress>(progress);
    if (mirror.script.empty()) {
        state->right = ctx.actions().value("right");
        state->forward = ctx.actions().value("forward");
    }
    state->start = state->active ? origin(ctx, state->player) : P{};
    if (!state->player.valid()) return {};
    const auto& e = mirror.entities[world.find<Member>(state->player)->index];
    // v1 control rules, unchanged: 240 units per second in 2D, 4 in 3D, diagonal normalized.
    const bool flat = e.flat();
    const float length = std::max(1.f, std::hypot(state->right, state->forward));
    const float distance = (flat ? 240.f : 4.f) * dt / length;
    P control{};
    control.x = state->right * distance;
    (flat ? control.y : control.z) = -state->forward * distance;
    ctx.write<s::Motion>(state->player)->displacement = control;
    return {};
}

Status Game::Impl::follow(StepContext& ctx) {
    std::vector<std::pair<std::size_t, EntityHandle>> order;
    if (auto error = ctx.each<const Follow>([&](EntityHandle h, const Follow& f) { order.emplace_back(f.order, h); }))
        return error;
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [index, h] : order) {
        auto* link = ctx.write<Follow>(h);
        const auto velocity = mirror.entities[ctx.read<Member>(h)->index].velocity;
        const auto parent = origin(ctx, link->parent);
        auto next = *ctx.read<w::Transform>(h);
        link->local = {link->local.x + dt * velocity[0], link->local.y + dt * velocity[1], link->local.z + dt * velocity[2]};
        next.position = {parent.x + link->local.x, parent.y + link->local.y, parent.z + link->local.z};
        if (auto error = ctx.setTransform(h, next)) return error;
    }
    return {};
}

Status Game::Impl::objectives(StepContext& ctx) {
    auto* state = ctx.write<Progress>(progress);
    if (!state->active || state->state != State::Playing) return {};
    std::vector<std::pair<std::size_t, EntityHandle>> zones;
    if (auto error = ctx.each<const Zone>([&](EntityHandle h, const Zone& z) { zones.emplace_back(z.index, h); }))
        return error;
    std::sort(zones.begin(), zones.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto tick = ctx.tick().value + 1;
    auto start = arr(state->start);
    struct Hit { double time; std::size_t zone; };
    std::vector<Hit> hits;
    auto segment = [&](haniya::Vec3 end) -> Status {
        hits.clear();
        for (std::size_t i = 0; i < zones.size(); ++i) {
            if (ctx.read<Zone>(zones[i].second)->taken) continue;
            const auto time = entry(mirror.entities[zones[i].first], start, end);
            if (time >= 0) hits.push_back({time, i});
        }
        std::sort(hits.begin(), hits.end(), [](Hit a, Hit b) { return a.time == b.time ? a.zone < b.zone : a.time < b.time; });
        for (auto hit : hits) {
            const auto [index, handle] = zones[hit.zone];
            auto& entity = mirror.entities[index];
            if (entity.trigger == Trigger::Finish && state->collected != state->required) continue;
            events.push_back({tick, index, entity.trigger});
            const auto& cue = mirror.audio[std::size_t(entity.trigger)];
            if (!cue.path.empty())
                if (auto error = ctx.emit(s::AudioRequest{triggerName(entity.trigger), handle, cue.gain, cue.pan}))
                    return error;
            if (entity.trigger == Trigger::Collect) {
                ++state->collected;
                ctx.write<Zone>(handle)->taken = true;
                entity.color = "#426078";
            } else {
                state->state = entity.trigger == Trigger::Finish ? State::Won : State::Lost;
                return {};
            }
        }
        start = end;
        return {};
    };
    // Sweeping the chord instead of these legs would cut through corners when sliding.
    for (const auto& contact : ctx.events<s::Contact>()) {
        if (contact.mover != state->player) continue;
        if (auto error = segment(arr(contact.position))) return error;
        if (state->state != State::Playing) return {};
    }
    return segment(arr(origin(ctx, state->player)));
}

Game::Game(const Scene& initial) : impl_(std::make_unique<Impl>(initial)) {}
Game::~Game() = default;

void Game::step(float right, float forward) {
    if (!std::isfinite(right) || !std::isfinite(forward)) throw std::invalid_argument("input axes must be finite");
    auto& sim = impl_->simulation;
    for (auto [name, value] : {std::pair{"right", right}, std::pair{"forward", forward}})
        if (auto error = sim.actions().queue(sim.tick(), name, value)) throw std::invalid_argument(error->message);
    auto result = sim.step();
    if (auto* error = std::get_if<w::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    impl_->sounds = impl_->audio.collect(std::get<w::StepReport>(result).tick, sim.read<s::AudioRequest>());
    ++impl_->ticks;
}

std::uint64_t Game::ticks() const noexcept { return impl_->ticks; }
const std::vector<Event>& Game::events() const noexcept { return impl_->events; }
const std::vector<systems::AudioCue>& Game::sounds() const noexcept { return impl_->sounds; }
world::World& Game::world() noexcept { return impl_->world; }
world::Simulation& Game::simulation() noexcept { return impl_->simulation; }
bool Game::active() const noexcept { return std::as_const(impl_->world).find<Progress>(impl_->progress)->active; }
State Game::state() const noexcept { return std::as_const(impl_->world).find<Progress>(impl_->progress)->state; }
std::size_t Game::collected() const noexcept { return std::as_const(impl_->world).find<Progress>(impl_->progress)->collected; }
std::size_t Game::required() const noexcept { return std::as_const(impl_->world).find<Progress>(impl_->progress)->required; }

Hud Game::hud() const {
    Hud hud;
    hud.active = active();
    if (!hud.active) return hud;
    hud.state = state();
    const bool ended = hud.state != State::Playing;
    hud.label = hud.state == State::Won ? "COMPLETE" : hud.state == State::Lost ? "TRY AGAIN" : "IN PLAY";
    char text[64];
    std::snprintf(text, sizeof text, "COLLECTED   %i / %i", int(collected()), int(required()));
    hud.collected = text;
    const auto tick = ended ? impl_->events.back().tick : impl_->ticks;
    std::snprintf(text, sizeof text, "%07.2f s", double(tick) * tickSeconds);
    hud.time = text;
    hud.hint = ended ? "R   PLAY AGAIN" : collected() < required() ? "COLLECT ALL ITEMS" : "REACH THE GOAL";
    return hud;
}

const Scene& Game::scene() {
    auto& m = impl_->mirror;
    auto& world = impl_->world;
    for (std::size_t i = 0; i < impl_->handles.size(); ++i) {
        const auto h = impl_->handles[i];
        m.entities[i].position = arr(std::get<base::Affine>(world.worldTransform(h)).origin);
        if (const auto* sprite = std::as_const(world).find<s::Sprite>(h))
            m.entities[i].pose = sprite->primed ? Pose{sprite->frame, sprite->moving, sprite->flipped}
                                                : Pose{sprite->sheet->idle.first};
    }
    if (impl_->camera.valid() && impl_->ticks) {
        m.camera.position = arr(std::get<base::Affine>(world.worldTransform(impl_->camera)).origin);
        m.camera.target = arr(std::as_const(world).find<s::Camera>(impl_->camera)->look);
    }
    return m;
}

nlohmann::json Game::snapshot() {
    const auto& current = scene();
    using Json = nlohmann::json;
    Json events = Json::array(), contacts = Json::array();
    for (const auto& e : impl_->events)
        events.push_back({{"tick", e.tick}, {"type", triggerName(e.trigger)}, {"id", current.entities.at(e.entity).id}});
    const auto& world = std::as_const(impl_->world);
    for (const auto& c : impl_->simulation.read<s::Contact>())
        contacts.push_back({{"mover", current.entities.at(world.find<Member>(c.mover)->index).id},
                            {"obstacle", current.entities.at(world.find<Member>(c.obstacle)->index).id},
                            {"normal", arr(c.normal)}});
    const auto value = state();
    const char* label = value == State::Won ? "won" : value == State::Lost ? "lost" : "playing";
    Json game = {{"active", active()}, {"state", label}, {"required", required()},
                 {"collected", collected()}, {"events", events}};
    return {{"scene", serialize(current)}, {"ticks", impl_->ticks}, {"game", game},
            {"contacts", contacts}, {"poses", spritePoses(current)}, {"metrics", impl_->script.metrics()}};
}
}
