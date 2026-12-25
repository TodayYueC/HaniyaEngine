// Settings, pushes, shapes made while the game runs, what the package tells about itself, and its registration.
#include "Functions.hpp"
#include <algorithm>
#include <cmath>

namespace physics2d {
namespace {
using namespace haniya::ext;
Physics2D& self(void* user) { return *static_cast<Physics2D*>(user); }

int32_t layers(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        std::vector<std::string> names;
        const auto text = a.text(0);
        for (std::size_t i = 0; i <= text.size();) {
            const auto end = std::min(text.find('\n', i), text.size());
            names.emplace_back(text.substr(i, end - i));
            i = end + 1;
        }
        if (names.size() > 64) wrong("Box2D has room for 64 layers");
        std::vector<std::uint64_t> meets(names.size(), ~0ull);
        const auto apart = a.span<std::uint32_t>(1);
        for (std::size_t i = 0; i + 1 < apart.size(); i += 2) meets[apart[i]] &= ~(1ull << apart[i + 1]), meets[apart[i + 1]] &= ~(1ull << apart[i]);
        auto& p = self(user);
        if (names == p.layers && meets == p.meets) return;
        p.layers = std::move(names), p.meets = std::move(meets), p.remake = true;
    });
}
// unitsPerMetre, steps, threads, sleepSpeed; below 0 leaves one as it is.
int32_t settings(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        const auto n = Args{args, count}.span<double>(0);
        auto next = p.settings;
        if (n[0] > 0) next.unitsPerMetre = float(n[0]);
        if (n[1] >= 1) next.steps = std::uint32_t(n[1]);
        if (n[2] >= 1) next.threads = std::uint32_t(std::min(n[2], double(B2_MAX_WORKERS)));
        if (n[3] >= 0) next.sleepSpeed = float(n[3]) / next.unitsPerMetre;
        p.remake = p.remake || next.unitsPerMetre != p.settings.unitsPerMetre || next.threads != p.settings.threads || next.sleepSpeed != p.settings.sleepSpeed;
        p.settings = next;
    });
}
int32_t gravity(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        if (count) p.gravity = p.in(Args{args, count}.span<float>(0).data());
        thread_local float now[2];
        now[0] = p.gravity.x * p.settings.unitsPerMetre, now[1] = p.gravity.y * p.settings.unitsPerMetre;
        *out = makeBuffer(std::span<const float>(now));
    });
}
int32_t push(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        auto& p = self(user);
        const auto n = a.span<float>(2);
        const auto kind = Push::Kind(std::uint32_t(a.number(1)));
        // Turning counts the arm in metres as well.
        const b2Vec2 value = kind == Push::Twist || kind == Push::Torque ? b2Vec2{n[0] * p.in() * p.in(), 0} : p.in(n.data());
        p.pushes.push_back({kind, a.entity(0), value, n.size() > 2 ? p.in(&n[2]) : b2Vec2{0, 0}, n.size() > 2});
    });
}
int32_t put(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        auto& p = self(user);
        const auto flat = a.span<float>(1);
        Points points;
        for (std::size_t i = 0; i + 1 < flat.size(); i += 2) points.push_back(p.in(&flat[i]));
        Outline o;
        o.version = ++p.outlineCount;
        if (a.number(2) == 0) o.pieces = piecesOfOutline(std::move(points));
        else {
            o.loop = a.number(2) == 2;
            for (const auto at : points)  // Box2D takes no steps below half a centimetre.
                if (o.line.empty() || b2Distance(o.line.back(), at) > 0.006f) o.line.push_back(at);
            if (o.line.size() < (o.loop ? 3u : 2u)) wrong("a line needs at least two points, and a closed one three");
        }
        p.outlines[std::string(a.text(0))] = std::move(o);
    });
}
int32_t drop(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& all = self(user).outlines;
        const auto at = all.find(Args{args, count}.text(0));
        *out = makeBool(at != all.end());
        if (at != all.end()) all.erase(at);
    });
}
int32_t counts(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) {
    auto& p = self(user);
    double still = 0, dynamic = 0, awake = 0, kinematic = 0, held = 0;
    p.things.each([&](Thing& t) {
        const auto type = b2Body_GetType(t.id);
        still += type == b2_staticBody, dynamic += type == b2_dynamicBody, kinematic += type == b2_kinematicBody, awake += type == b2_dynamicBody && b2Body_IsAwake(t.id);
    });
    p.joints.each([&](Hinged& j) { held += B2_IS_NON_NULL(j.id); });
    auto& all = p.answers.numbers;
    const double now[]{still, dynamic, awake, kinematic, held, double(p.pairs.size()), double(p.outlines.size()), p.milliseconds};
    all.assign(std::begin(now), std::end(now));
    return *out = makeBuffer(std::span<const double>(all)), HANIYA_EXT_OK;
}

// Edges of the shapes around a point, [x, y, radius]: from, to and what it is (0 still, 1 awake, 2 asleep, 3 sensor).
int32_t lines(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& p = self(user);
        const Args a{args, count};
        const auto n = a.span<float>(0);
        const auto only = a.entity(1);
        const float units = p.settings.unitsPerMetre;
        const b2Vec2 around = p.in(n.data());
        const float radius = n[2] * p.in();
        auto& edges = p.answers.rows;
        edges.clear();
        p.placed.each([&](Placed& one) {
            if (only && one.entity != only && one.owner != only) return;
            for (const auto id : one.shapes) {
                const auto box = b2Shape_GetBounds(id);
                if (box.lowerBound.x > around.x + radius || box.upperBound.x < around.x - radius || box.lowerBound.y > around.y + radius || box.upperBound.y < around.y - radius) continue;
                const auto body = b2Shape_GetBody(id);
                const auto t = b2Body_GetTransform(body);
                const float kind = b2Shape_IsSensor(id) ? 3.f : b2Body_GetType(body) == b2_staticBody ? 0.f : b2Body_IsAwake(body) ? 1.f : 2.f;
                const auto line = [&](b2Vec2 from, b2Vec2 to) {
                    from = b2TransformWorldPoint(t, from), to = b2TransformWorldPoint(t, to);
                    edges.insert(edges.end(), {from.x * units, from.y * units, to.x * units, to.y * units, kind});
                };
                const auto arc = [&](b2Vec2 c, float r, float from, float to) {
                    constexpr int kSteps = 12;
                    for (int i = 0; i < kSteps; ++i) {
                        const auto x = b2MakeRot(from + (to - from) * float(i) / kSteps), y = b2MakeRot(from + (to - from) * float(i + 1) / kSteps);
                        line({c.x + r * x.c, c.y + r * x.s}, {c.x + r * y.c, c.y + r * y.s});
                    }
                };
                switch (b2Shape_GetType(id)) {
                case b2_circleShape: {
                    const auto c = b2Shape_GetCircle(id);
                    arc(c.center, c.radius, 0, 2 * B2_PI), line(c.center, {c.center.x + c.radius, c.center.y});
                    break;
                }
                case b2_capsuleShape: {
                    const auto c = b2Shape_GetCapsule(id);
                    const auto d = b2Normalize(b2Sub(c.center2, c.center1));
                    const float angle = std::atan2(d.y, d.x);
                    const b2Vec2 side = b2MulSV(c.radius, b2LeftPerp(d));
                    line(b2Add(c.center1, side), b2Add(c.center2, side)), line(b2Sub(c.center1, side), b2Sub(c.center2, side));
                    arc(c.center2, c.radius, angle - B2_PI / 2, angle + B2_PI / 2), arc(c.center1, c.radius, angle + B2_PI / 2, angle + 3 * B2_PI / 2);
                    break;
                }
                case b2_polygonShape: {
                    const auto c = b2Shape_GetPolygon(id);
                    for (int i = 0; i < c.count; ++i) line(c.vertices[i], c.vertices[(i + 1) % c.count]);
                    break;
                }
                case b2_chainSegmentShape: {
                    const auto c = b2Shape_GetChainSegment(id);
                    line(c.segment.point1, c.segment.point2);
                    break;
                }
                default: break;
                }
            }
        });
        *out = makeBuffer(std::span<const float>(edges));
    });
}

int32_t save(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError* err) {
    return caught(err, [&] {
        auto& a = self(user).answers;
        a.saved.clear();
        a.text = toText(self(user).save(a.saved));
        *out = makeString(a.text);
    });
}
int32_t saved(void* user, const HaniyaValue*, uint32_t, HaniyaValue* out, HaniyaExtError*) { return *out = makeBuffer(std::span<const Entity>(self(user).answers.saved)), HANIYA_EXT_OK; }
int32_t restore(void* user, const HaniyaValue* args, uint32_t count, HaniyaValue*, HaniyaExtError* err) {
    return caught(err, [&] {
        const Args a{args, count};
        const auto entities = a.span<Entity>(1);
        self(user).restore(fromText(a.text(0)), {entities.begin(), entities.end()});
    });
}

constexpr const char* kReads[]{"core.MeshInstance", "physics2d.Collider"};
constexpr const char* kWrites[]{"core.Transform", "physics2d.Body", "physics2d.Joint", "physics2d.Contact", "physics2d.JointBroke"};
int32_t run(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] { self(user).step(ctx); });
}
// What came in the last step is there for the rays of the game before physics runs again.
int32_t ready(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    auto& p = self(user);
    p.tick = ctx->tick;
    if (p.structure == ctx->structure && (!p.saved || p.saved->tick == ctx->tick)) return HANIYA_EXT_OK;
    return caught(err, [&] { p.sync(ctx); });
}
}

int32_t registerFunctions(const Host& host, Physics2D* p, HaniyaExtError* err) {
    struct {
        const char* name;
        const char* type;
        HaniyaTsNativeFn fn;
    } const all[]{
        {"physics2d_layers", "(names: string, apart: Uint32Array) => void", layers},
        {"physics2d_settings", "(numbers: Float64Array) => void", settings},
        {"physics2d_gravity", "(gravity?: Float32Array) => Float32Array", gravity},
        {"physics2d_push", "(entity: bigint, kind: number, valueAndPoint: Float32Array) => void", push},
        {"physics2d_put", "(name: string, points: Float32Array, kind: 0 | 1 | 2) => void", put},
        {"physics2d_drop", "(name: string) => boolean", drop},
        {"physics2d_counts", "() => Float64Array", counts},
        {"physics2d_lines", "(around: Float32Array, entity: bigint | null) => Float32Array", lines},
        {"physics2d_save", "() => string", save},
        {"physics2d_saved", "() => BigUint64Array", saved},
        {"physics2d_restore", "(state: string, entities: BigUint64Array) => void", restore},
    };
    for (const auto& f : all)
        if (const auto code = host.registerFunction(f.name, f.type, f.fn, p, err)) return code;
    const HaniyaEventField contact[]{{"a", HANIYA_FIELD_ENTITY}, {"b", HANIYA_FIELD_ENTITY}, {"aPart", HANIYA_FIELD_ENTITY}, {"bPart", HANIYA_FIELD_ENTITY},
                                     {"begins", HANIYA_FIELD_BOOL}, {"sensor", HANIYA_FIELD_BOOL}, {"point", HANIYA_FIELD_VEC2}, {"normal", HANIYA_FIELD_VEC2}, {"speed", HANIYA_FIELD_F32}};
    const HaniyaEventField broke[]{{"joint", HANIYA_FIELD_ENTITY}, {"a", HANIYA_FIELD_ENTITY}, {"b", HANIYA_FIELD_ENTITY}, {"force", HANIYA_FIELD_F32}};
    if (const auto code = host.registerEvent("physics2d.Contact", contact, err)) return code;
    if (const auto code = host.registerEvent("physics2d.JointBroke", broke, err)) return code;
    if (const auto code = host.registerSystem("physics2d.ready", HANIYA_PHASE_BEGIN, kReads, kWrites, ready, p, {}, {}, err)) return code;
    return host.registerSystem("physics2d.step", HANIYA_PHASE_PHYSICS, kReads, kWrites, run, p, {}, {}, err);
}
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    using namespace physics2d;
    Physics2D* p = nullptr;
    const auto code = haniya::ext::caught(err, [&] { p = new Physics2D(api); });
    *desc = {sizeof(HaniyaExtensionDesc), "physics-box2d", "1.0.0", "MIT", p};
    if (code) return code;
    const Host host(api);
    int32_t failed = registerFunctions(host, p, err);
    if (!failed) failed = registerQueries(host, p, err);
    if (failed) delete p, desc->state = nullptr;
    return failed;
}
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<physics2d::Physics2D*>(state); }
