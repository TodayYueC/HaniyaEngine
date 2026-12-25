// The life of the world: from the components to Box2D, a step, and back.
#include "Physics2D.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace physics2d {
using haniya::ext::Column;
using haniya::ext::textColumn;
namespace {
constexpr auto F = HANIYA_DTYPE_F32;
constexpr Column vec2(const char* name, bool write = false) { return {name, F, 2, write}; }
constexpr Column number(const char* name, bool write = false) { return {name, F, 1, write}; }
constexpr Column flag(const char* name, bool write = false) { return {name, HANIYA_DTYPE_U8, 1, write}; }

// The last two numbers of the quaternion that turns around z.
std::pair<float, float> halfOf(b2Rot q) {
    if (q.c >= 0) {
        const float w = std::sqrt((1 + q.c) * 0.5f);
        return {q.s / (2 * w), w};
    }
    const float z = std::copysign(std::sqrt((1 - q.c) * 0.5f), q.s);
    return {z, q.s / (2 * z)};
}

// Runs on the threads of Box2D: what comes from below passes a platform that is solid only from above.
void oneWay(b2ShapeId a, b2ShapeId b, b2Manifold* m, void* user) {
    const auto& p = *static_cast<const Physics2D*>(user);
    const auto stops = [&](b2ShapeId platform, b2ShapeId other, float sign) {
        const auto* info = p.infoOf(platform);
        if (!info || !info->oneWay) return true;
        const auto up = b2Rot_GetYAxis(b2Body_GetRotation(b2Shape_GetBody(platform)));
        float deepest = 0;
        for (int i = 0; i < m->pointCount; ++i) deepest = std::min(deepest, m->points[i].separation);
        // As deep as it can have come in one step from above, and not on its way up.
        const float falls = -b2Dot(b2Sub(b2Body_GetLinearVelocity(b2Shape_GetBody(other)), b2Body_GetLinearVelocity(b2Shape_GetBody(platform))), up);
        return sign * b2Dot(m->normal, up) > 0.7f && deepest > -(0.02f + 1.2f * p.seconds * std::max(falls, 0.f));
    };
    if (!stops(a, b, 1) || !stops(b, a, -1)) m->pointCount = 0;
}
// The same for one so fast that it would be on the other side within a step.
bool oneWayFast(b2ShapeId still, b2ShapeId, b2Pos, b2Vec2 normal, void* user) {
    const auto* info = static_cast<const Physics2D*>(user)->infoOf(still);
    return !info || !info->oneWay || b2Dot(normal, b2Rot_GetYAxis(b2Body_GetRotation(b2Shape_GetBody(still)))) > 0.7f;
}
}

Tables::Tables()
    : colliders("physics2d.Collider", {textColumn("shape"), textColumn("baked"), textColumn("layer"), vec2("size"), vec2("center"), number("turn"), number("friction"),
                                       number("bounce"), number("density"), flag("sensor"), number("surface"), number("rolling"), flag("oneWay")}),
      bodies("physics2d.Body", {textColumn("kind"), number("mass"), vec2("velocity", true), number("spin", true), number("gravity"), number("damping"),
                                number("spinDamping"), flag("bullet"), flag("sleeps"), flag("asleep", true), flag("turns")}),
      joints("physics2d.Joint", {textColumn("kind"), textColumn("motor"), {"to", HANIYA_DTYPE_U64, 1}, vec2("anchor"), vec2("toAnchor"), vec2("axis"), number("min"),
                                 number("max"), number("spring"), number("springDamping"), number("target"), number("strength"), flag("collide"), number("breaks"),
                                 flag("broken", true), number("force", true), number("at", true)}) {}

Physics2D::Physics2D(const HaniyaHostApi* api) : host(api) { start(); }
Physics2D::~Physics2D() { b2DestroyWorld(world); }

void Physics2D::start() {
    if (B2_IS_NON_NULL(world)) b2DestroyWorld(world);
    b2WorldDef def = b2DefaultWorldDef();
    def.gravity = gravity;
    def.workerCount = int(settings.threads);
    world = b2CreateWorld(&def);
    if (B2_IS_NULL(world)) wrong("Box2D cannot have more worlds at the same time", HANIYA_EXT_UNSUPPORTED);
    b2World_SetPreSolveCallback(world, oneWay, oneWayFast, this);
    const b2BodyDef still = b2DefaultBodyDef();
    ground = b2CreateBody(world, &still);
}

// Everything is made anew at the next look; the world is empty until then.
void Physics2D::clear() {
    things.clear(), placed.clear(), joints.clear(), infos.clear(), touching.clear(), pairs.clear();
    tables.each([](Table& t) { t.forget(); });
    seen = 0, structure = ~0ull;
}

std::vector<Pose> Physics2D::poses(const HaniyaSystemCtx* ctx, std::span<const Entity> list) const {
    std::vector<HaniyaPose> raw(list.size());
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, list.data(), list.size(), raw.data(), err); });
    std::vector<Pose> out(list.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const float *r = raw[i].rotation, x = r[0], y = r[1], z = r[2], w = r[3];
        const float c = 1 - 2 * (y * y + z * z), s = 2 * (x * y + w * z);  // Where its x axis points, seen from the front.
        const b2Rot q = std::abs(c) + std::abs(s) < 1e-4f ? b2Rot_identity : b2NormalizeRot({c, s});
        const auto [tz, tw] = halfOf(q);
        out[i] = {in(raw[i].position), q, {raw[i].scale[0], raw[i].scale[1]}, raw[i].position[2], {tw * x + tz * y, tw * y - tz * x, tw * z - tz * w, tw * w + tz * z}};
        if (std::abs(x) + std::abs(y) < 1e-6f) out[i].tilt = {0, 0, 0, 1};
    }
    return out;
}

void Physics2D::sync(const HaniyaSystemCtx* ctx) {
    if (remake) clear(), start(), remake = false;
    if (saved) applyRestore();
    b2World_SetGravity(world, gravity);
    tables.each([&](Table& t) { t.read(ctx); });
    for (const auto e : tables.joints.gone())
        if (const auto j = joints.take(e)) dropJoint(*j);
    syncBodies(ctx);
    syncJoints(ctx);
    structure = ctx->structure;
    seen = ctx->moves(ctx->ctx);
    resumed = false;
}

void Physics2D::push(const HaniyaSystemCtx* ctx) {
    for (const auto& p : pushes) {
        std::uint8_t alive = 0;
        if (ctx->changes(ctx->ctx, &p.entity, 1, 0, &alive, nullptr) != HANIYA_EXT_OK) continue;  // It is gone since.
        const auto* t = holderOf(ctx, p.entity);
        if (!t || t->role == Role::Fixed) wrong(haniya::ext::nameOf(ctx, p.entity) + " has no Body, so nothing can push it");
        switch (p.kind) {
        case Push::Impulse: p.hasPoint ? b2Body_ApplyLinearImpulse(t->id, p.value, p.at, true) : b2Body_ApplyLinearImpulseToCenter(t->id, p.value, true); break;
        case Push::Force: p.hasPoint ? b2Body_ApplyForce(t->id, p.value, p.at, true) : b2Body_ApplyForceToCenter(t->id, p.value, true); break;
        case Push::Twist: b2Body_ApplyAngularImpulse(t->id, p.value.x, true); break;
        case Push::Torque: b2Body_ApplyTorque(t->id, p.value.x, true); break;
        }
    }
    pushes.clear();
}

void Physics2D::step(const HaniyaSystemCtx* ctx) {
    if (saved && saved->tick == ctx->tick) return;  // What this step does is put back when it ends.
    const auto begin = std::chrono::steady_clock::now();
    sync(ctx);
    push(ctx);
    for (const auto e : tables.bodies.entities()) {
        auto& t = *things.find(e);
        if (t.moved) b2Body_SetTargetTransform(t.id, t.pose.transform(), ctx->dt, true);
        else if (t.carried) {  // It stands still again, or goes on as its velocity says.
            const auto row = std::size_t(tables.bodies.row(e));
            b2Body_SetLinearVelocity(t.id, in(tables.bodies.at<float>(body::Velocity, row)));
            b2Body_SetAngularVelocity(t.id, tables.bodies.number(body::Spin, row));
        }
        t.carried = t.moved;
    }
    seconds = ctx->dt;
    b2World_Step(world, ctx->dt, int(settings.steps));
    writeBodies(ctx);
    readJoints(ctx);
    emitContacts(ctx);
    seen = ctx->moves(ctx->ctx);
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    ctx->set_metric(ctx->ctx, "physics2d.ms", milliseconds);
    ctx->set_metric(ctx->ctx, "physics2d.bodies", b2World_GetCounters(world).bodyCount - 1);
    ctx->set_metric(ctx->ctx, "physics2d.awake", b2World_GetAwakeBodyCount(world));
}

void Physics2D::writeBodies(const HaniyaSystemCtx* ctx) {
    auto& B = tables.bodies;
    const auto events = b2World_GetBodyEvents(world);
    std::vector<std::pair<int, Entity>> all;
    bool nested = false;
    const auto depth = [&](Entity e) {
        int n = 0;
        for (Entity up = 0;; e = up, ++n) {
            haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &e, 1, &up, err); });
            if (!up) return n;
        }
    };
    for (int i = 0; i < events.moveCount; ++i) {
        const auto& t = *static_cast<const Thing*>(events.moveEvents[i].userData);
        if (t.role == Role::Body && !t.below) all.emplace_back(0, t.entity);
    }
    for (const auto e : B.entities())  // Carried along by others in the scene, but not in physics.
        if (things.find(e)->below) nested = true, all.emplace_back(0, e);
    std::sort(all.begin(), all.end());
    if (nested) {  // Parents first.
        for (auto& [n, e] : all) n = depth(e);
        std::sort(all.begin(), all.end());
    }
    std::vector<Entity> list;
    std::vector<HaniyaPose> places;
    for (const auto& [n, e] : all) {
        auto& t = *things.find(e);
        const auto row = std::size_t(B.row(e));
        if (!t.moved) {
            const auto v = b2MulSV(settings.unitsPerMetre, b2Body_GetLinearVelocity(t.id));
            B.set(body::Velocity, row, &v.x);
            B.set(body::Spin, row, b2Body_GetAngularVelocity(t.id));
        }
        B.set(body::Asleep, row, !b2Body_IsAwake(t.id));
        if (t.moved) {  // It is where the game put it.
            t.moved = false;
            continue;
        }
        const auto now = b2Body_GetTransform(t.id);
        t.pose.p = now.p, t.pose.q = now.q;
        const auto [z, w] = halfOf(now.q);
        const auto& r = t.pose.tilt;
        const auto at = b2MulSV(settings.unitsPerMetre, now.p);
        list.push_back(e);
        places.push_back({{at.x, at.y, t.pose.z}, {w * r[0] - z * r[1], w * r[1] + z * r[0], w * r[2] + z * r[3], w * r[3] - z * r[2]}, {1, 1, 1}});
    }
    for (const auto e : B.entities()) things.find(e)->moved = false;
    if (!list.empty()) haniya::ext::call([&](HaniyaExtError* err) { return ctx->set_poses(ctx->ctx, list.data(), list.size(), places.data(), err); });
}

void Physics2D::emitContacts(const HaniyaSystemCtx* ctx) {
    struct Change {
        Touch touch;
        int before, now;
        b2Vec2 point{0, 0}, normal{0, 0};
        float speed = 0;
    };
    // By part: a shape of several pieces begins with the first and ends with the last.
    std::map<Pair, Change> changes;
    const auto change = [&](const Touch& t, int by) -> Change& {
        auto& n = pairs[pairOf(t)];
        auto& c = changes.try_emplace(pairOf(t), Change{t, n, n}).first->second;
        c.now = n += by;
        return c;
    };
    const auto ends = [&](b2ShapeId a, b2ShapeId b) {
        const auto at = touching.find({packed(a), packed(b)});
        if (at == touching.end()) return;
        change(at->second, -1);
        touching.erase(at);
    };
    const auto begins = [&](b2ShapeId a, b2ShapeId b, bool sensor) -> Change* {
        const auto *ia = infoOf(a), *ib = infoOf(b);
        if (!ia || !ib || ia->owner == ib->owner) return nullptr;
        const Touch t{packed(a), packed(b), ia->owner, ib->owner, ia->part, ib->part, sensor};
        if (touching.contains({t.a, t.b})) return nullptr;
        auto& c = change(t, 1);
        touching.emplace(std::pair(t.a, t.b), t);
        return &c;
    };
    const auto contacts = b2World_GetContactEvents(world);
    const auto sensors = b2World_GetSensorEvents(world);
    for (int i = 0; i < contacts.endCount; ++i) ends(contacts.endEvents[i].shapeIdA, contacts.endEvents[i].shapeIdB);
    for (int i = 0; i < sensors.endCount; ++i) ends(sensors.endEvents[i].sensorShapeId, sensors.endEvents[i].visitorShapeId);
    for (int i = 0; i < contacts.beginCount; ++i) {
        const auto& e = contacts.beginEvents[i];
        auto* c = begins(e.shapeIdA, e.shapeIdB, false);
        if (!c || !b2Contact_IsValid(e.contactId)) continue;
        const auto data = b2Contact_GetData(e.contactId);
        const auto& m = data.manifold;
        if (!m.pointCount) continue;
        // How fast they met is what the hit took from both.
        const auto a = b2Shape_GetBody(e.shapeIdA);
        const auto speed = [&](b2BodyId id) { const auto mass = b2Body_GetMass(id); return mass > 0 ? 1 / mass : 0.f; };
        float impulse = 0;
        for (int k = 0; k < m.pointCount; ++k) impulse += m.points[k].totalNormalImpulse;
        const float met = impulse * (speed(a) + speed(b2Shape_GetBody(e.shapeIdB)));
        if (met < c->speed) continue;
        c->speed = met, c->normal = m.normal, c->point = b2Add(b2Body_GetWorldCenter(a), m.points[0].anchorA), c->touch = touching.at({packed(e.shapeIdA), packed(e.shapeIdB)});
    }
    for (int i = 0; i < sensors.beginCount; ++i) begins(sensors.beginEvents[i].sensorShapeId, sensors.beginEvents[i].visitorShapeId, true);
    using namespace haniya::ext;
    for (const auto& [key, c] : changes) {
        if (!c.now) pairs.erase(key);
        if ((c.now > 0) == (c.before > 0)) continue;
        const auto& t = c.touch;
        const auto point = b2MulSV(settings.unitsPerMetre, c.point);
        call([&](HaniyaExtError* err) {
            return emit(ctx, "physics2d.Contact", {{"a", makeU64(t.entityA)}, {"b", makeU64(t.entityB)}, {"aPart", makeU64(t.partA)}, {"bPart", makeU64(t.partB)}, {"begins", makeBool(c.now > 0)},
                                       {"sensor", makeBool(t.sensor)}, {"point", makeBuffer(std::span<const float>(&point.x, 2))}, {"normal", makeBuffer(std::span<const float>(&c.normal.x, 2))},
                                       {"speed", makeF64(c.speed * settings.unitsPerMetre)}}, err);
        });
    }
}
}
