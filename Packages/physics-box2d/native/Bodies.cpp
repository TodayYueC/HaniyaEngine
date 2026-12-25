// The components Body and Collider: which bodies there are, and what they are made of.
#include "Physics2D.hpp"
#include <algorithm>
#include <cmath>

namespace physics2d {
namespace {
struct Flat {  // A mesh seen from the front, in metres, in the space of the collider's entity with its scale.
    Entity entity;
    std::uint64_t mesh, version;
    Points points;
    std::span<const std::uint32_t> indices;
};
}

const ShapeInfo* Physics2D::infoOf(b2ShapeId id) const {
    const auto at = std::size_t(id.index1 - 1);
    return at < infos.size() && infos[at].generation == id.generation ? &infos[at] : nullptr;
}
std::uint32_t Physics2D::layerOf(std::string_view name) const {
    for (std::uint32_t i = 0; i < layers.size(); ++i) if (layers[i] == name) return i;
    std::string all;
    for (const auto& l : layers) all += (all.empty() ? "" : ", ") + l;
    wrong("there is no physics layer '" + std::string(name) + "'; there are " + all + ", and physics.configure({ layers }) names more");
}

Entity Physics2D::ownerOf(const HaniyaSystemCtx* ctx, Entity collider) const {
    for (Entity at = collider;;) {
        if (tables.bodies.row(at) >= 0) return at;
        Entity up = 0;
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
        if (!up) return collider;
        at = up;
    }
}
Thing* Physics2D::holderOf(const HaniyaSystemCtx* ctx, Entity entity) const {
    while (entity) {
        if (auto* thing = things.find(entity)) return thing;
        Entity up = 0;
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &entity, 1, &up, err); });
        entity = up;
    }
    return nullptr;
}

void Physics2D::unshape(Placed& one) {
    if (B2_IS_NON_NULL(one.chain)) b2DestroyChain(one.chain);
    else for (const auto id : one.shapes) b2DestroyShape(id, false);
    one.chain = b2_nullChainId, one.shapes.clear();
}

void Physics2D::destroy(Entity entity) {
    auto* t = things.find(entity);
    if (!t) return;
    for (const auto e : std::vector(t->held))
        if (auto* j = joints.find(e)) dropJoint(*j);
    if (B2_IS_NON_NULL(t->id)) {
        b2Body_WakeTouching(t->id);
        b2DestroyBody(t->id);  // With its shapes.
    }
    for (const auto e : t->colliders)
        if (auto* one = placed.find(e)) one->shapes.clear(), one->chain = b2_nullChainId;
    things.take(entity);
}

void Physics2D::shape(const HaniyaSystemCtx* ctx, Thing& t, Entity e) {
    const auto& C = tables.colliders;
    const auto row = std::size_t(C.row(e));
    auto& one = *placed.find(e);
    unshape(one);
    one.shows.clear(), one.meshes.clear(), one.versions.clear(), one.version = 0;

    b2ShapeDef def = b2DefaultShapeDef();
    const auto layer = layerOf(C.text(collider::Layer, row));
    def.filter = {1ull << layer, meets[layer], 0};
    def.density = C.number(collider::Density, row);
    if (!(def.density > 0)) wrong("Collider.density must be above 0");
    def.isSensor = C.flag(collider::Sensor, row);
    def.enableSensorEvents = true, def.enableContactEvents = true, def.enableHitEvents = false;
    def.enablePreSolveEvents = true;  // One-way platforms.
    def.invokeContactCreation = true;
    def.updateBodyMass = false;
    def.material.friction = C.number(collider::Friction, row), def.material.restitution = C.number(collider::Bounce, row);
    def.material.rollingResistance = C.number(collider::Rolling, row), def.material.tangentSpeed = C.number(collider::Surface, row) * in();
    const bool oneWay = C.flag(collider::OneWay, row);

    const b2Rot turn = b2MakeRot(C.number(collider::Turn, row));
    const b2Vec2 scale = one.pose.scale;
    // From the space of the shape into that of the body.
    const auto place = [&](b2Vec2 p) { return one.pose.to(b2Add(b2Mul(scale, in(C.at<float>(collider::Center, row))), b2RotateVector(turn, p))); };
    const auto keep = [&](b2ShapeId id) {
        const auto at = std::size_t(id.index1 - 1);
        if (at >= infos.size()) infos.resize(std::max(at + 1, infos.size() * 2));
        infos[at] = {id.generation, t.entity, e, def.isSensor, oneWay};
        one.shapes.push_back(id);
    };
    const auto polygon = [&](Points corners) {
        for (auto& p : corners) p = place(p);
        const auto hull = b2ComputeHull(corners.data(), int(corners.size()));
        if (!hull.count) return;  // A sliver without an inside.
        const auto shape = b2MakePolygon(&hull, 0);
        keep(b2CreatePolygonShape(t.id, &def, &shape));
    };
    const auto pieces = [&](const std::vector<Points>& all) {
        for (const auto& p : all) polygon(p);
        if (one.shapes.empty()) wrong("the shape has no area");
    };

    if (const auto name = C.text(collider::Baked, row); !name.empty()) {
        const auto found = outlines.find(name);
        if (found == outlines.end()) wrong("there is no shape '" + std::string(name) + "'; physics.putOutline and putLine make some");
        const auto& o = found->second;
        one.version = o.version;
        const auto scaled = [&](b2Vec2 p) { return b2Mul(scale, p); };
        if (o.line.empty()) {
            auto all = o.pieces;
            for (auto& piece : all) for (auto& p : piece) p = scaled(p);
            return pieces(all);
        }
        if (def.isSensor) wrong("a line has no inside, so it cannot be a sensor; put an outline");
        Points line = o.line;
        for (auto& p : line) p = place(scaled(p));
        if (scale.x * scale.y < 0) std::reverse(line.begin(), line.end());  // Solid on the same side as before.
        b2ChainDef chain = b2DefaultChainDef();
        chain.points = line.data(), chain.pointCount = int(line.size()), chain.isLoop = o.loop;
        if (!o.loop) {  // As if it went straight on.
            chain.ghost1 = b2Sub(b2MulSV(2, line[0]), line[1]);
            chain.ghost2 = b2Sub(b2MulSV(2, line.back()), line[line.size() - 2]);
        }
        chain.materials = &def.material, chain.materialCount = 1, chain.filter = def.filter, chain.enableSensorEvents = true;
        const auto id = b2CreateChain(t.id, &chain);
        std::vector<b2ShapeId> segments(std::size_t(b2Chain_GetSegmentCount(id)));
        b2Chain_GetSegments(id, segments.data(), int(segments.size()));
        for (const auto s : segments) keep(s);
        one.chain = id;
        return;
    }

    const auto kind = C.text(collider::Shape, row);
    const bool mesh = kind == "mesh", hull = kind == "hull";
    if (!mesh && !hull && kind != "box" && kind != "circle" && kind != "capsule")
        wrong("Collider.shape is '" + std::string(kind) + "'; expected box, circle, capsule, hull or mesh");
    b2Vec2 size = in(C.at<float>(collider::Size, row)), middle{0, 0};
    const bool fit = size.x == 0 && size.y == 0;
    if (!fit && !(size.x > 0 && size.y > 0)) wrong("Collider.size needs two numbers above 0, or [0, 0] to fit what the entity shows");
    size = b2Mul(size, b2Abs(scale));
    if (mesh || hull || fit) {
        struct Look {
            Physics2D& p;
            const HaniyaSystemCtx* ctx;
            Entity root;
            Pose back;
            b2Rot turn;
            std::vector<Flat> found{};
        } look{*this, ctx, e, poses(ctx, {&e, 1})[0], turn};
        haniya::ext::call([&](HaniyaExtError* err) {
            return ctx->shown(ctx->ctx, e, [](void* user, const HaniyaShown* shown) -> int32_t {
                auto& l = *static_cast<Look*>(user);
                if (shown->entity != l.root && (l.p.tables.colliders.row(shown->entity) >= 0 || l.p.tables.bodies.row(shown->entity) >= 0)) return HANIYA_EXT_MISSING;
                if (!shown->mesh) return HANIYA_EXT_OK;
                HaniyaMeshDesc g{};
                if (l.ctx->geometry(l.ctx->ctx, shown->mesh, &g, nullptr) != HANIYA_EXT_OK || g.topology != HANIYA_TRIANGLES) return HANIYA_EXT_OK;
                Flat flat{shown->entity, shown->mesh, shown->version, {}, {g.indices, g.index_count}};
                const float* m = shown->matrix;
                for (std::uint32_t i = 0; i < g.vertex_count; ++i) {
                    const float* v = g.positions + i * 3;
                    const b2Vec2 at{(m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12]) * l.p.in(), (m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13]) * l.p.in()};
                    flat.points.push_back(b2InvRotateVector(l.turn, l.back.from(at)));
                }
                l.found.push_back(std::move(flat));
                return HANIYA_EXT_OK;
            }, &look, err);
        });
        if (look.found.empty()) wrong(mesh || hull ? "Collider.shape is '" + std::string(kind) + "', but the entity shows no mesh" : std::string("Collider.size is 0, which fits the shape to what the entity shows, but it shows no mesh"));
        Points all;
        std::vector<std::uint32_t> triangles;
        for (const auto& f : look.found) {
            one.shows.push_back(f.entity), one.meshes.push_back(f.mesh), one.versions.push_back(f.version);
            for (const auto i : f.indices) triangles.push_back(std::uint32_t(all.size()) + i);
            all.insert(all.end(), f.points.begin(), f.points.end());
        }
        if (mesh) return pieces(piecesOf(all, std::move(triangles)));
        if (hull) {
            const auto ring = hullOf(all);
            if (ring.size() < 3) wrong("the shape has no area");
            std::vector<std::uint32_t> fan;
            for (std::uint32_t i = 2; i < ring.size(); ++i) fan.insert(fan.end(), {0, i - 1, i});
            return pieces(piecesOf(ring, std::move(fan)));
        }
        b2Vec2 low = all[0], high = all[0];
        for (const auto p : all) low = b2Min(low, p), high = b2Max(high, p);
        size = b2Max(b2Sub(high, low), {1e-3f, 1e-3f}), middle = b2Lerp(low, high, 0.5f);
    }
    const b2Vec2 half = b2MulSV(0.5f, size);
    if (kind == "box") return polygon({{middle.x - half.x, middle.y - half.y}, {middle.x + half.x, middle.y - half.y}, {middle.x + half.x, middle.y + half.y}, {middle.x - half.x, middle.y + half.y}});
    const float radius = kind == "circle" ? std::max(half.x, half.y) : std::min(half.x, half.y), rest = std::max(half.x, half.y) - radius;
    if (kind == "circle" || rest < 0.005f) {
        const b2Circle c{place(middle), radius};
        keep(b2CreateCircleShape(t.id, &def, &c));
        return;
    }
    const b2Vec2 along = half.x > half.y ? b2Vec2{rest, 0} : b2Vec2{0, rest};
    const b2Capsule c{place(b2Sub(middle, along)), place(b2Add(middle, along)), radius};
    keep(b2CreateCapsuleShape(t.id, &def, &c));
}

void Physics2D::build(const HaniyaSystemCtx* ctx, Thing& t) {
    const bool fresh = B2_IS_NULL(t.id);
    if (fresh) {
        b2BodyDef def = b2DefaultBodyDef();
        def.position = t.pose.p, def.rotation = t.pose.q;
        def.userData = &t;
        def.sleepThreshold = settings.sleepSpeed;
        t.id = b2CreateBody(world, &def);
    }
    if (t.todo & (kNew | kShape))
        for (const auto e : t.colliders) shape(ctx, t, e);
    if (t.role == Role::Fixed) {
        if (t.todo & kPose && !fresh) b2Body_SetTransform(t.id, t.pose.p, t.pose.q);
        return;
    }
    apply(t, std::size_t(tables.bodies.row(t.entity)), t.todo);
}

void Physics2D::apply(Thing& t, std::size_t row, std::uint8_t what) {
    const auto& B = tables.bodies;
    const auto n = [&](std::size_t column) { return B.number(column, row); };
    if (what & (kNew | kSettings)) {
        const auto kind = B.text(body::Kind, row);
        if (kind != "dynamic" && kind != "kinematic") wrong("Body.kind is '" + std::string(kind) + "'; expected dynamic or kinematic; what never moves needs only a Collider");
        b2Body_SetType(t.id, kind == "dynamic" ? b2_dynamicBody : b2_kinematicBody);
        b2Body_SetGravityScale(t.id, n(body::Gravity));
        b2Body_SetLinearDamping(t.id, n(body::Damping)), b2Body_SetAngularDamping(t.id, n(body::SpinDamping));
        b2Body_SetBullet(t.id, B.flag(body::Bullet, row));
        b2Body_EnableSleeping(t.id, B.flag(body::Sleeps, row));
        b2Body_SetMotionLocks(t.id, {false, false, !B.flag(body::Turns, row)});
    }
    const bool dynamic = b2Body_GetType(t.id) == b2_dynamicBody;
    if (what & (kNew | kShape | kSettings) && dynamic) {
        b2Body_UpdateMassFromShapes(t.id);
        auto mass = b2Body_GetMassData(t.id);
        const float wanted = n(body::Mass);
        if (wanted > 0) {
            mass.rotationalInertia = mass.mass > 0 ? mass.rotationalInertia * wanted / mass.mass : wanted * 0.1f, mass.mass = wanted;
            b2Body_SetMassData(t.id, mass);
        } else if (!(mass.mass > 0)) wrong("a dynamic Body needs a Collider, or a mass");
        b2Body_SetAwake(t.id, true);
    }
    if (what & kPose) {
        if (dynamic) b2Body_SetTransform(t.id, t.pose.p, t.pose.q), b2Body_SetAwake(t.id, true);
        else if (!(what & kNew)) t.moved = true;  // Goes there during the step, and pushes what is in the way.
    }
    if (what & (kNew | kVelocity)) {
        b2Body_SetLinearVelocity(t.id, in(B.at<float>(body::Velocity, row)));
        b2Body_SetAngularVelocity(t.id, n(body::Spin));
        t.carried = false;
    }
    if (what & (kNew | kSleep)) b2Body_SetAwake(t.id, !B.flag(body::Asleep, row));
}

void Physics2D::syncBodies(const HaniyaSystemCtx* ctx) {
    auto& C = tables.colliders;
    auto& B = tables.bodies;
    std::vector<Entity> todo;
    const auto mark = [&](Thing& t, std::uint8_t what) {
        if (!t.todo) todo.push_back(t.entity);
        t.todo |= what;
    };
    const auto leave = [&](Entity owner, Entity collider) {
        auto* t = things.find(owner);
        if (!t) return;
        std::erase(t->colliders, collider);
        if (t->role == Role::Fixed) destroy(owner);
        else mark(*t, kSettings);  // Weighs less.
    };
    for (const auto e : C.gone())
        if (const auto one = placed.take(e)) {
            if (things.find(one->owner)) unshape(*one);
            leave(one->owner, e);
        }
    const auto release = [&](Entity e) {  // Its colliders look for another owner below.
        const auto colliders = things.find(e) ? things.find(e)->colliders : std::vector<Entity>();
        destroy(e);
        for (const auto one : colliders) if (auto* p = placed.find(one)) p->owner = 0;
    };
    for (const auto e : B.gone()) release(e);
    bool regrouped = !B.gone().empty();
    for (std::size_t row = 0; row < B.size(); ++row) regrouped = regrouped || B.state(row) == Row::New;

    const auto flags = [&](const Table& t) {
        std::vector<std::uint8_t> bits(t.size());
        if (ctx->moves(ctx->ctx) != seen)
            haniya::ext::call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, t.entities().data(), t.size(), seen, bits.data(), err); });
        return bits;
    };
    const auto same = [&](const Pose& a, const Pose& b) { return resumed ? near(a, b) : a.p.x == b.p.x && a.p.y == b.p.y && a.q.c == b.q.c && a.q.s == b.q.s; };
    const auto bodyBits = flags(B);
    std::vector<Entity> moved;
    for (std::size_t row = 0; row < B.size(); ++row) {
        const auto e = B.entity(row);
        auto* t = things.find(e);
        if (t && t->role == Role::Fixed) release(e), t = nullptr;  // A collider that became one.
        if (!t) {
            t = &things.add(e);
            t->role = Role::Body;
            mark(*t, kNew);
        } else if (B.state(row) == Row::Changed) {
            if (B.changed(row, body::Kind, body::Mass, body::Gravity, body::Damping, body::SpinDamping, body::Bullet, body::Sleeps, body::Turns)) mark(*t, kSettings);
            if (B.changed(row, body::Velocity, body::Spin)) mark(*t, kVelocity);
            if (B.changed(row, body::Asleep)) mark(*t, kSleep);
        }
        if (t->todo & kNew || bodyBits[row] & 1) moved.push_back(e);
        if (t->todo & kNew || regrouped || bodyBits[row] & 1) {
            Entity up = 0;
            t->below = false;
            for (Entity at = e; !t->below; at = up) {
                haniya::ext::call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
                if (!up) break;
                t->below = B.row(up) >= 0;
            }
        }
    }
    const auto places = poses(ctx, moved);
    for (std::size_t i = 0; i < moved.size(); ++i) {
        auto& t = *things.find(moved[i]);
        if (!same(t.pose, places[i])) mark(t, kPose), t.pose = places[i];
        bool leans = !resumed || std::abs(t.pose.z - places[i].z) > 1e-5f;
        for (std::size_t k = 0; k < 4; ++k) leans = leans || std::abs(t.pose.tilt[k] - places[i].tilt[k]) > 1e-5f;
        if (leans) t.pose.z = places[i].z, t.pose.tilt = places[i].tilt;
        t.pose.scale = places[i].scale;
    }

    const auto bits = flags(C);
    for (std::size_t row = 0; row < C.size(); ++row) {
        const auto e = C.entity(row);
        auto* one = placed.find(e);
        if (!one) one = &placed.add(e);
        const bool fresh = !one->owner;
        if (fresh || regrouped || bits[row] & 1) {
            const auto owner = ownerOf(ctx, e);
            auto pose = poses(ctx, {&e, 1})[0];
            auto* t = things.find(owner);
            if (owner != one->owner) {
                if (one->owner) unshape(*one), leave(one->owner, e);
                if (!t) {
                    t = &things.add(owner);
                    t->pose = pose;
                    mark(*t, kNew);
                }
                if (std::find(t->colliders.begin(), t->colliders.end(), e) == t->colliders.end()) t->colliders.push_back(e);
                mark(*t, kShape);
                one->owner = owner;
            }
            if (owner == e) {
                if (t->role == Role::Fixed && !same(t->pose, pose)) mark(*t, kPose), t->pose = pose;
                pose.p = {0, 0}, pose.q = b2Rot_identity;
            } else pose.p = t->pose.from(pose.p), pose.q = b2InvMulRot(t->pose.q, pose.q);
            if (!near(pose, one->pose) || std::abs(pose.scale.x - one->pose.scale.x) > 1e-5f || std::abs(pose.scale.y - one->pose.scale.y) > 1e-5f) {
                mark(*t, kShape);
                one->pose = pose;
            }
        }
        auto& t = *things.find(one->owner);
        if (!fresh && C.state(row) == Row::Changed) mark(t, kShape);
        if (bits[row] & 2 && !resumed && !one->shows.empty()) mark(t, kShape);
        if (one->version) {
            const auto found = outlines.find(C.text(collider::Baked, row));
            if (found != outlines.end() && found->second.version != one->version) {
                if (resumed) one->version = found->second.version;  // Put again by another run.
                else mark(t, kShape);
            }
        }
        if (!one->shows.empty()) {
            std::vector<std::uint64_t> meshes(one->shows.size()), versions(one->shows.size());
            haniya::ext::call([&](HaniyaExtError* err) { return ctx->meshes(ctx->ctx, one->shows.data(), one->shows.size(), meshes.data(), versions.data(), err); });
            if (!resumed && (meshes != one->meshes || versions != one->versions)) mark(t, kShape);
            one->meshes = std::move(meshes), one->versions = std::move(versions);
        }
    }
    for (const auto e : todo) {
        auto* t = things.find(e);
        if (!t || !t->todo) continue;
        try {
            build(ctx, *t);
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
        t->todo = 0;
    }
}
}
