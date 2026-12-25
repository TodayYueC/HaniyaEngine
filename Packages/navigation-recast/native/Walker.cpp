// A step of everybody who walks. Each part looks at what the one before it left, so that it does not matter who is first.
#include "Navigation.hpp"
#include <chrono>

namespace nav {
using haniya::ext::call;
using haniya::ext::nameOf;
namespace {
constexpr auto F = HANIYA_DTYPE_F32;
constexpr int kLongest = 1024;  // Polygons of a way that a walker knows; it looks for the rest when it comes near the end.
// Of agents in src/components.ts, in the order of AgentColumn.
constexpr Column kColumns[]{textColumn("mesh"), textColumn("filter"), {"target", F, 3}, {"going", HANIYA_DTYPE_U8, 1, true}, {"speed", F}, {"acceleration", F}, {"radius", F},
                            {"near", F}, {"turns", F}, {"apart", F}, {"avoids", HANIYA_DTYPE_U8}, {"moves", HANIYA_DTYPE_U8}, {"velocity", F, 3, true}};
}

Crowd::Crowd(Navigation& all)
    : table("navigation.Agent", {kColumns[0], kColumns[1], kColumns[2], kColumns[3], kColumns[4], kColumns[5], kColumns[6], kColumns[7], kColumns[8], kColumns[9], kColumns[10], kColumns[11], kColumns[12]}),
      all_(all) {}

void Crowd::threads(std::size_t count) {
    avoidance_.clear();
    for (std::size_t i = 0; i < count; ++i) {
        avoidance_.push_back(std::make_unique<dtObstacleAvoidanceQuery>());
        if (!avoidance_.back()->init(kNeighbours, 8)) wrong("navigation: out of memory");
    }
}
void Crowd::leave(const Mesh& mesh) {
    walkers.each([&](Walker& w) { if (w.mesh == &mesh) w.mesh = nullptr, w.placed = false; });
}

Walker& Crowd::make(Entity entity) {
    auto& w = walkers.add(entity);
    if (!w.way.init(kLongest)) wrong("navigation: out of memory");
    return w;
}

void Crowd::look(const HaniyaSystemCtx* ctx) {
    table.read(ctx);
    for (const auto e : table.gone()) (void)walkers.take(e);
    list_.clear();
    for (std::size_t row = 0; row < table.size(); ++row) {
        auto* w = walkers.find(table.entity(row));
        if (!w) {
            w = &make(table.entity(row)), w->number = ++numbers;
        }
        list_.push_back(w);
        try {
            auto& mesh = all_.mesh(table.text(AgentColumn::Mesh, row));
            if (const auto was = std::move(w->resumed)) {
                w->mesh = &mesh;
                std::vector<dtPolyRef> way;
                for (const auto& p : was->way) way.push_back(mesh.polygon(p));
                w->way.reset(way.empty() ? 0 : way[0], raw(was->on));
                if (!way.empty()) w->way.setCorridor(raw(was->end), way.data(), int(way.size()));
                w->checked = was->checked ? mesh.version : 0;
            }
            if (w->mesh != &mesh) w->mesh = &mesh, w->placed = false;
            w->filter = &all_.filterOf(table.text(AgentColumn::Filter, row));
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, w->entity) + ": " + f.message, f.code);
        }
        const auto number = [&](std::size_t column) { return table.number(column, row); };
        w->speed = std::max(number(AgentColumn::Speed), 0.f), w->acceleration = number(AgentColumn::Acceleration), w->near = number(AgentColumn::Near);
        w->radius = number(AgentColumn::Radius) > 0 ? number(AgentColumn::Radius) : w->mesh->settings.radius, w->height = w->mesh->settings.height;
        w->turns = number(AgentColumn::Turns), w->apart = number(AgentColumn::Apart);
        w->avoids = table.flag(AgentColumn::Avoids, row), w->moves = table.flag(AgentColumn::Moves, row);
        const bool going = table.flag(AgentColumn::Going, row);
        const auto target = vec(table, AgentColumn::Target, row);
        if (going && (!w->going || !(target == w->target))) w->asks = true, w->arrived = false;
        if (!going && w->going && w->doing != Doing::Crossing) w->asks = false, w->doing = Doing::Idle;
        w->going = going, w->target = target, w->told = w->turning = false, w->began = 0, w->corners = 0, w->push = {};
    }
    std::sort(list_.begin(), list_.end(), [](const Walker* a, const Walker* b) { return a->number < b->number; });
}

void Crowd::locate(Walker& w, V3 place, float seconds, dtNavMeshQuery& query) {
    const auto& s = w.mesh->settings;
    // Others may move it: the physics, or the game that puts it somewhere else.
    const bool same = w.placed && place == w.shown;
    if (!w.moves && w.placed && seconds > 0) w.velocity = (place - w.at) * (1 / seconds);
    if (w.doing == Doing::Crossing) {
        if (!w.moves) w.at = place;
        return;
    }
    if (same && w.checked == w.mesh->version && w.doing != Doing::Lost) return;
    const V3 reach{w.radius * 2 + s.cell * 2, s.height, w.radius * 2 + s.cell * 2};
    const bool close = w.placed && w.doing != Doing::Lost && flat(place - w.at) < std::max(w.radius, w.speed * seconds * 2) && std::fabs(place.y - w.at.y) < s.height;
    if (close && query.isValidPolyRef(w.way.getFirstPoly(), w.filter)) {
        w.way.movePosition(raw(place), &query, w.filter);
        const V3 on{w.way.getPos()[0], w.way.getPos()[1], w.way.getPos()[2]};
        if (flat(on - place) < w.radius) {
            w.at = w.moves ? on : place;
            return;
        }
    }
    const auto spot = nearest(*w.mesh, query, place, reach, *w.filter);
    const bool jumped = !close;
    w.placed = true;
    if (!spot.polygon) {
        w.at = place, w.velocity = w.moves ? V3{} : w.velocity, w.doing = Doing::Lost, w.way.reset(0, raw(place));
        return;
    }
    if (w.doing == Doing::Lost) w.doing = Doing::Idle;
    if (jumped) w.velocity = w.moves ? V3{} : w.velocity;
    w.at = w.moves ? spot.point : place;
    w.way.reset(spot.polygon, raw(spot.point));
    w.asks |= w.going && !w.arrived;
}

// Whether its way still is one.
void Crowd::check(Walker& w, dtNavMeshQuery& query) {
    if (w.doing == Doing::Lost || w.doing == Doing::Crossing) return;
    if (w.checked != w.mesh->version) {
        w.checked = w.mesh->version;
        if (w.doing == Doing::Walking && (w.partial || !w.way.isValid(w.way.getPathCount(), &query, w.filter))) w.asks = true;
    }
    if (w.doing == Doing::Walking && w.cut && w.way.getPathCount() < kLongest / 4) w.asks = true;
}

void Crowd::plan(Walker& w, std::size_t thread) {
    w.asks = false, w.waits = 0;
    auto& query = w.mesh->query(thread);
    const auto& s = w.mesh->settings;
    const V3 around{s.radius * 4 + s.cell * 2, s.height * 2, s.radius * 4 + s.cell * 2};
    auto goal = nearest(*w.mesh, query, w.target, around, *w.filter);
    const bool off = !goal.polygon;
    if (off) {
        // Nowhere near it: as close as ground is, in a wider look around.
        const float far = std::max(flat(w.target - w.at), s.side());
        goal = nearest(*w.mesh, query, w.target, {far, far + s.height, far}, *w.filter);
    }
    const V3 here{w.way.getPos()[0], w.way.getPos()[1], w.way.getPos()[2]};
    if (!goal.polygon) {
        w.partial = true, w.goal = here, w.doing = Doing::Walking;
        w.way.reset(w.way.getFirstPoly(), raw(here));
        return;
    }
    const auto found = course(*w.mesh, thread, {w.way.getFirstPoly(), here}, goal, *w.filter, kLongest - 1);
    w.partial = off || !found.complete, w.cut = found.cut, w.goal = goal.point;
    if (!found.complete && !found.cut) w.mesh->query(thread).closestPointOnPoly(found.polygons.back(), raw(goal.point), raw(w.goal), nullptr);
    w.way.reset(w.way.getFirstPoly(), raw(here));
    w.way.setCorridor(raw(w.goal), found.polygons.data(), int(found.polygons.size()));
    w.doing = Doing::Walking, w.checked = w.mesh->version;
}

void Crowd::step(const HaniyaSystemCtx* ctx) {
    const auto start = std::chrono::steady_clock::now();
    look(ctx);
    planned = 0;
    if (list_.empty()) return void(milliseconds = 0);
    const float seconds = ctx->dt;
    std::vector<Entity> who;
    for (const auto* w : list_) who.push_back(w->entity);
    std::vector<HaniyaPose> places(who.size());
    call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, who.data(), who.size(), places.data(), err); });
    const auto each = [&](auto&& run) { all_.workers.all(list_.size(), 16, [&](std::size_t i, std::size_t thread) { run(*list_[i], thread, i); }); };

    each([&](Walker& w, std::size_t thread, std::size_t i) {
        auto& query = w.mesh->query(thread);
        const auto& [position, q, scale] = places[i];
        // Where its +z looks, seen from above. The game may turn it, too.
        const float x = 2 * (q[0] * q[2] + q[3] * q[1]), z = 1 - 2 * (q[0] * q[0] + q[1] * q[1]), n = std::sqrt(x * x + z * z);
        if (n > 1e-6f) w.turned = {x / n, 0, z / n};
        locate(w, {position[0], position[1], position[2]}, seconds, query), check(w, query);
    });
    // The ones that wait longest first. The others go on by the way they have.
    std::vector<Walker*> asking;
    for (auto* w : list_) if (w->asks && w->going && (w->doing == Doing::Idle || w->doing == Doing::Walking)) ++w->waits, asking.push_back(w);
    std::stable_sort(asking.begin(), asking.end(), [](const Walker* a, const Walker* b) { return a->waits > b->waits; });
    planned = std::uint32_t(std::min<std::size_t>(asking.size(), all_.options.ways));
    all_.workers.all(planned, 1, [&](std::size_t i, std::size_t thread) { plan(*asking[i], thread); });

    neighbours();
    each([&](Walker& w, std::size_t thread, std::size_t) { steer(w, w.mesh->query(thread)); });
    each([&](Walker& w, std::size_t thread, std::size_t) { avoid(w, thread, w.mesh->query(thread)); });
    each([&](Walker& w, std::size_t, std::size_t) { move(w, seconds); });
    for (int i = 0; i < 4; ++i) {
        each([&](Walker& w, std::size_t, std::size_t) { part(w); });
        for (auto* w : list_) if (w->moves && w->doing != Doing::Crossing) w->at = w->at + w->push;
    }
    each([&](Walker& w, std::size_t thread, std::size_t) { land(w, seconds, w.mesh->query(thread)); });
    for (auto* w : list_) arrive(*w, seconds);
    write(ctx);
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void Crowd::write(const HaniyaSystemCtx* ctx) {
    std::vector<Entity> moved;
    std::vector<HaniyaPose> places;
    for (auto* w : list_) {
        const auto row = std::size_t(table.row(w->entity));
        if (!(vec(table, AgentColumn::Velocity, row) == w->velocity)) table.set(AgentColumn::Velocity, row, raw(w->velocity));
        if (w->told) table.set(AgentColumn::Going, row, false), w->going = false;
        using namespace haniya::ext;
        call([&](HaniyaExtError* err) {
            if (w->told) return emit(ctx, "navigation.Arrived", {{"entity", makeU64(w->entity)}, {"reached", makeBool(!w->partial)}}, err);
            if (!w->began) return std::int32_t(HANIYA_EXT_OK);
            return emit(ctx, "navigation.Crossing", {{"entity", makeU64(w->entity)}, {"link", makeU64(all_.linkOf(w->began))}, {"from", makeBuffer(std::span<const float>(raw(w->from), 3))},
                                                     {"to", makeBuffer(std::span<const float>(raw(w->to), 3))}, {"seconds", makeF64(w->crossing)}}, err);
        });
        if (!w->moves) {
            w->shown = w->at;
            continue;
        }
        moved.push_back(w->entity);
    }
    if (moved.empty()) return;
    places.resize(moved.size());
    call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, moved.data(), moved.size(), places.data(), err); });
    std::size_t kept = 0;
    for (std::size_t i = 0; i < moved.size(); ++i) {
        auto& w = *walkers.find(moved[i]);
        auto pose = places[i];
        std::copy_n(raw(w.at), 3, pose.position);
        if (w.turning) {
            // Half of the turn from +z, by its cosine and sine.
            const float z = std::clamp(w.turned.z, -1.f, 1.f), half = std::sqrt((1 - z) * 0.5f);
            const float turn[4]{0, w.turned.x < 0 ? -half : half, 0, std::sqrt((1 + z) * 0.5f)};
            std::copy_n(turn, 4, pose.rotation);
        }
        w.shown = w.at;
        if (std::memcmp(&pose, &places[i], sizeof(pose)) == 0) continue;
        moved[kept] = moved[i], places[kept++] = pose;
    }
    if (kept) call([&](HaniyaExtError* err) { return ctx->set_poses(ctx->ctx, moved.data(), kept, places.data(), err); });
}
}
