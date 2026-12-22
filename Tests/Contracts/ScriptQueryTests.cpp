// What a query writes back: the values its callback changed in the batch, and nothing else.
#include "ScriptRig.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>

namespace {
const std::string kinds = R"(
  import * as E from "@haniya/engine";
  const All = defineComponent("g.All", { f: E.f32(1), d: E.f64(2), i: E.i32(3), b: E.bool(false), v2: E.vec2([1, 2]),
    v3: E.vec3([1, 2, 3]), v4: E.vec4([1, 2, 3, 4]), e: E.entity(), s: E.str("old") });
  const Hp = defineComponent("g.Hp", { value: f32(10), max: f32(100) });
  const same = (a, b, what) => { const t = (v) => JSON.stringify(v, (_, x) => typeof x === "bigint" ? x + "n" :
    x && typeof x === "object" && !Array.isArray(x) ? Object.fromEntries(Object.entries(x).sort()) : x);
    if (t(a) !== t(b)) throw new Error("assert: " + what + ": " + t(a) + " is not " + t(b)); };
)";
// The body runs in the second step, when the entities a and b exist, and `later` in the third.
void run(const std::string& body, const std::string& later = {}) {
    Rig rig;
    rig.system("if (ctx.tick === 0n) { for (let i = 0; i < 2; i++) { const e = ctx.spawn(); ctx.setTransform(e, {}); ctx.add(e, All); ctx.add(e, Hp);"
               " ctx.add(e, Light, { kind: 'point' }); } return; }"
               "let a, b; ctx.query([Hp], (q) => { [a, b] = q.entities; }); if (ctx.tick === 2n) {" + later + "return; }" + body, {}, kinds, ", All, Hp");
    for (int i = 0; i < 3; ++i) rig.step();
}

const char* const fresh = "{ f: 5, d: 6, i: 7, b: true, v2: [8, 9], v3: [10, 11, 12], v4: [13, 14, 15, 16], e: b, s: 'new' }";

void setInsideQuery() {
    // The case of the review.
    run("ctx.query([Hp], (q) => { for (const e of q.entities) ctx.set(e, Hp, { value: 1 }); same(ctx.get(a, Hp).value, 1, 'inside'); });"
        "same(ctx.get(a, Hp).value, 1, 'afterwards'); same(ctx.get(b, Hp).value, 1, 'afterwards');");
    // Every kind of field, with an untouched batch and with one where another entity changed.
    for (const std::string other : {"", "q.All.f[1] = 50; q.All.d[1] = 50; q.All.i[1] = 50; q.All.b[1] = 1; q.All.v2[2] = 50; q.All.v3[3] = 50;"
                                        " q.All.v4[4] = 50; q.All.e[1] = a; q.All.s[1] = 'fifty';"})
        run(std::string("const want = ") + fresh + "; ctx.query([All], (q) => { ctx.set(a, All, want); " + other + " }); same(ctx.get(a, All), want, 'all kinds');" +
            (other.empty() ? "" : "same(ctx.get(b, All), { f: 50, d: 50, i: 50, b: true, v2: [50, 2], v3: [50, 2, 3], v4: [50, 2, 3, 4], e: a, s: 'fifty' }, 'batch');"));
}

void bothChange() {
    // Different fields, and different numbers of one vector: both stay.
    run("ctx.query([Hp, All], (q) => { q.Hp.max[0] = 7; q.All.v3[1] = 20; q.All.s[0] = 'batch'; ctx.set(a, Hp, { value: 1 }); ctx.set(a, All, { v3: [5, 6, 7], i: 9 }); });"
        "same(ctx.get(a, Hp), { value: 1, max: 7 }, 'fields'); const all = ctx.get(a, All); same([all.v3, all.i, all.s, all.f], [[5, 20, 7], 9, 'batch', 1], 'numbers');");
    // The same value: the batch wins, whichever came first.
    for (const std::string code : {"q.Hp.value[0] = 3; ctx.set(a, Hp, { value: 1 });", "ctx.set(a, Hp, { value: 1 }); q.Hp.value[0] = 3;"})
        run("ctx.query([Hp], (q) => { " + code + " }); same(ctx.get(a, Hp).value, 3, 'the batch wins');");
    run(std::string("const want = { f: 21, d: 22, i: 23, b: true, v2: [24, 25], v3: [26, 27, 28], v4: [29, 30, 31, 32], e: a, s: 'batch' };") +
        "ctx.query([All], ({ All: q }) => { q.f[0] = 21; q.d[0] = 22; q.i[0] = 23; q.b[0] = 1; q.v2.set([24, 25]); q.v3.set([26, 27, 28]); q.v4.set([29, 30, 31, 32]);"
        " q.e[0] = a; q.s[0] = 'batch'; ctx.set(a, All, " + fresh + "); }); same(ctx.get(a, All), { ...want }, 'the batch wins for every kind');");
    // Storing the value that was there is no change.
    run("ctx.query([Hp], (q) => { ctx.set(a, Hp, { value: 1 }); q.Hp.value[0] = 10; }); same(ctx.get(a, Hp).value, 1, 'an equal value');");
}

void nested() {
    run("ctx.query([Hp, All], (out) => { out.Hp.value[0] = 5; out.All.s[1] = 'outer';"
        " ctx.query([Hp, All], (q) => { same(q.Hp.value[0], 10, 'not stored yet'); q.Hp.max[0] = 6; q.Hp.value[1] = 7; q.All.s[0] = 'inner'; q.All.v2[1] = 8; });"
        " same(ctx.get(b, Hp).value, 7, 'the inner one is stored'); });"
        "same([ctx.get(a, Hp), ctx.get(b, Hp)], [{ value: 5, max: 6 }, { value: 7, max: 100 }], 'nested numbers');"
        "same([ctx.get(a, All).s, ctx.get(b, All).s, ctx.get(a, All).v2], ['inner', 'outer', [1, 8]], 'nested text');");
    run("ctx.query([Hp], (out) => { ctx.query([Hp], (q) => { q.Hp.value.fill(2); ctx.set(a, Hp, { max: 3 }); }); out.Hp.value[0] = 5; });"
        "same([ctx.get(a, Hp), ctx.get(b, Hp).value], [{ value: 5, max: 3 }, 2], 'the outer one ends last');");
}

void builtIn() {
    run("ctx.query([Light, Transform], (q) => { q.Light.intensity[0] = 4; q.Light.color[1] = 0.5; q.Transform.position[0] = 3; q.Transform.rotation.set([0, 1, 0, 0], 4);"
        " ctx.set(a, Light, { color: [0.25, 0.25, 0.25], range: 9 }); ctx.set(a, Transform, { position: [7, 8, 9], scale: [2, 2, 2] }); ctx.set(b, Transform, { position: [1, 1, 1] }); });"
        "const l = ctx.get(a, Light); same([l.kind, l.intensity, l.range, l.color], ['point', 4, 9, [0.25, 0.5, 0.25]], 'light');"
        "same(ctx.get(a, Transform), { position: [3, 8, 9], rotation: [0, 0, 0, 1], scale: [2, 2, 2] }, 'transform a');"
        "same(ctx.get(b, Transform), { position: [1, 1, 1], rotation: [0, 1, 0, 0], scale: [1, 1, 1] }, 'transform b');");
    // Half a quaternion makes no sense, so a rotation is one value.
    run("ctx.query([Transform], (q) => { q.Transform.rotation.set([0.6, 0, 0, 0.8]); ctx.set(a, Transform, { rotation: [0, 0, 1, 0] }); });"
        "same(ctx.get(a, Transform).rotation.map((v) => +v.toFixed(3)), [0.6, 0, 0, 0.8], 'rotation');");
    // ctx.set works at once, ctx.setTransform at the end of the step, after every batch.
    run("ctx.query([Transform], (q) => { ctx.setTransform(a, { position: [4, 4, 4] }); q.Transform.position[0] = 3; q.Transform.scale[0] = 2; });"
        "same(ctx.get(a, Transform).position, [3, 0, 0], 'the command waits');",
        "same(ctx.get(a, Transform), { position: [4, 4, 4], rotation: [0, 0, 0, 1], scale: [1, 1, 1] }, 'the command replaces all of it');");
}

void refusedWhole() {
    // One bad value in any column keeps the whole batch out.
    for (const std::string wrong : {"q.All.d[1] = NaN;", "q.All.v4[7] = Infinity;", "q.All.b[1] = 2;", "q.All.e[1] = 5n;", "q.All.s[1] = 5;",
                                    "q.Light.kind[1] = 'sun';", "q.Transform.scale[3] = NaN;"})
        run("let failed = false; try { ctx.query([Hp, All, Light, Transform], (q) => { q.Hp.value[0] = 3; q.All.f[0] = 3; q.Light.intensity[0] = 3; q.Transform.position[0] = 3;"
            " ctx.set(b, Hp, { max: 1 }); " + wrong + " }); } catch { failed = true; } assert(failed, 'refused');"
            "same([ctx.get(a, Hp).value, ctx.get(a, All).f, ctx.get(a, Light).intensity, ctx.get(a, Transform).position, ctx.get(b, Hp).max], [10, 1, 1, [0, 0, 0], 1], 'nothing written');");
}

// Native systems use the same columns; text is not among them and must stay as it is.
void nativeSystems() {
    int runs = 0;
    Rig rig;
    const auto edit = [&](world::StepContext& step, const char* field, float to, const std::function<void()>& inside) {
        return rig.host->query(step, {"g.All"}, [&](const script::NativeBatch& batch) -> world::Status {
            if (inside) inside();
            auto column = ok(batch.column("g.All", field));
            for (std::size_t i = 0; i < column.count; ++i) static_cast<float*>(column.data)[i] = to;
            return {};
        });
    };
    ok(rig.sim.addSystem({.name = "native", .phase = world::Phase::PostGame, .reads = {}, .writes = {"g.All"}, .after = {}, .before = {}, .run = [&](world::StepContext& step) -> world::Status {
        ok(edit(step, "f", 5, [&] { ok(edit(step, "v3", 6, {})); }));
        ++runs;
        return {};
    }}));
    rig.system("if (ctx.tick === 0n) { ctx.add(ctx.spawn(), All, { s: 'text' }); return; } if (ctx.tick === 1n) return;"
               "const all = ctx.get(first(ctx, All), All); same([all.f, all.v3, all.i, all.s], [5, [6, 6, 6], 3, 'text'], 'native');", {}, kinds, ", All");
    rig.step();
    rig.step();
    rig.step();
    CHECK(runs == 3);
}

// The typical time of one query that writes 10,000 entities.
void speed() {
    const std::pair<const char*, const char*> cases[] = {
        {"one number", "ctx.query([Hp], (q) => { const v = q.Hp.value; for (let i = 0; i < q.count; i++) v[i] += 1; });"},
        {"every kind but text", "ctx.query([Num], (q) => { const c = q.Num; for (let i = 0; i < q.count; i++) { c.f[i] += 1; c.d[i] += 1; c.i[i] += 1; c.b[i] ^= 1; c.v4[i * 4] += 1; c.e[i] = q.entities[i]; } });"},
        {"text", "ctx.query([Text], (q) => { const s = q.Text.s; for (let i = 0; i < q.count; i++) s[i] = q.count % 2 ? 'a' : 'b'; });"},
        {"no change", "ctx.query([Num], () => {});"}};
    for (const auto& [name, code] : cases) {
        Rig rig;
        rig.system(std::string("if (ctx.tick === 0n) { for (let i = 0; i < 10000; i++) { const e = ctx.spawn(); ctx.add(e, Hp); ctx.add(e, Num); ctx.add(e, Text); } return; }") + code, {},
                   kinds + "const Num = defineComponent('g.Num', { f: E.f32(1), d: E.f64(2), i: E.i32(3), b: E.bool(false), v4: E.vec4([1, 2, 3, 4]), e: E.entity() });"
                           "const Text = defineComponent('g.Text', { s: E.str('some text that is long') });", ", Hp, Num, Text");
        rig.step();
        std::vector<double> ms;
        for (int i = 0; i < 101; ++i) {
            const auto from = std::chrono::steady_clock::now();
            rig.step();
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        std::sort(ms.begin(), ms.end());
        std::printf("query and write 10000 entities, %s: median %.3f ms, fastest %.3f ms\n", name, ms[50], ms[0]);
    }
}
}  // namespace

int main(int argc, char**) {
    try {
        if (argc == 1) {
            setInsideQuery();
            bothChange();
            nested();
            builtIn();
            refusedWhole();
            nativeSystems();
        }
        speed();  // Alone with any argument.
        std::puts("script query tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: %s\n", e.what());
        return 1;
    }
}
