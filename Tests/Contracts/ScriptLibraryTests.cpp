// M2-D: the JavaScript half of @haniya/engine. Math against known answers, repeatable random
// numbers, curves, DataTexture and CanvasTexture, geometry made at once, and errors that point at
// the script's own line.
#include "ScriptRig.hpp"
#include <chrono>
#include <cstdio>

namespace {
void math() {
    Rig rig;
    rig.system(R"(
        const near = (a, b, what, t = 1e-6) => assert(a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) <= t), what + " " + a);
        near(Vec3.cross([1,0,0], [0,1,0]), [0,0,1], "cross");
        near(Vec3.reflect([1,-1,0], [0,1,0]), [1,1,0], "reflect");
        near(Vec3.normalize([0,0,0]), [0,0,0], "zero stays zero");
        near(Vec2.rotate([1,0], Math.PI / 2), [0,1], "rotate");
        near(Vec4.lerp([0,0,0,0], [2,4,6,8], .5), [1,2,3,4], "lerp");
        assert(Scalar.smoothstep(0, 2, 1) === .5 && Scalar.remap(5, 0, 10, 100, 200) === 150, "scalars");
        // Two damped half steps equal one whole one.
        near([Scalar.damp(Scalar.damp(1, 0, 3, .5), 0, 3, .5)], [Scalar.damp(1, 0, 3, 1)], "damp");

        const yaw = Quat.fromAxisAngle([0,1,0], Math.PI / 2);
        near(Quat.rotate(yaw, [0,0,-1]), [-1,0,0], "yaw left");
        near(Quat.rotate(Quat.look([1,2,-3]), [0,0,-1]), Vec3.normalize([1,2,-3]), "look");
        for (const up of [[0,1,0], [0,-1,0]]) near(Quat.rotate(Quat.look(up), [0,0,-1]), up, "look along up");
        near(Quat.rotate(Quat.fromTo([1,0,0], [-1,0,0]), [1,0,0]), [-1,0,0], "opposite");
        const rng = new SeededRng(4);
        for (let i = 0; i < 500; i++) {
            const angles = [rng.float(-1.5, 1.5), rng.float(-3, 3), rng.float(-3, 3)];
            near(Quat.toEuler(Quat.fromEuler(...angles)), angles, "euler", 1e-5);
            const q = Quat.normalize([rng.gaussian(), rng.gaussian(), rng.gaussian(), rng.gaussian()]);
            const t = { position: rng.inSphere(5), rotation: q, scale: [rng.float(.5, 2), rng.float(.5, 2), rng.float(.5, 2)] };
            const m = Mat4.fromTransform(t), p = rng.inSphere(3);
            near(Mat4.transformPoint(m, p), Vec3.add(t.position, Quat.rotate(q, Vec3.mul(p, t.scale))), "transform", 1e-9);
            near(Mat4.transformPoint(Mat4.invert(m), Mat4.transformPoint(m, p)), p, "inverse", 1e-9);
            const back = Mat4.decompose(m);
            near(back.scale, t.scale, "scale", 1e-9);
            assert(Quat.angle(back.rotation, q) < 1e-6, "rotation");
            near(Mat4.multiply(m, Mat4.invert(m)), Mat4.identity(), "identity", 1e-9);
        }
        assert(Mat4.invert(Mat4.compose([0,0,0], [0,0,0,1], [1,0,1])) === null, "flat matrix");
        near(Mat4.decompose(Mat4.compose([1,2,3], [0,0,0,1], [-1,1,1])).scale, [-1,1,1], "mirror");
        near(Mat4.transformPoint(Mat4.lookAt([0,0,5], [0,0,0]), [0,0,0]), [0,0,-5], "view");
        const persp = Mat4.perspective(Math.PI / 2, 1, 1, 100);
        near([Mat4.transformPoint(persp, [0,0,-1])[2], Mat4.transformPoint(persp, [0,0,-100])[2]], [0, 1], "depth");
        near(Mat4.transformPoint(Mat4.orthographic(4, 2, 0, 10), [2,1,-10]), [1,1,1], "orthographic");

        const ray = Ray.of([0,0,5], [0,0,-2]);
        assert(Ray.sphere(ray, [0,0,0], 1) === 4 && Ray.plane(ray, [0,0,1], [0,0,1]) === 4, "sphere, plane");
        assert(Ray.box(ray, { min: [-1,-1,-1], max: [1,1,1] }) === 4 && Ray.box(ray, { min: [2,2,2], max: [3,3,3] }) === null, "box");
        assert(Ray.triangle(ray, [-1,-1,0], [1,-1,0], [0,1,0]) === 5 && Ray.sphere(Ray.of([0,0,5], [0,0,1]), [0,0,0], 1) === null, "triangle");
        const corner = Ray.fromCamera({ position: [0,0,0] }, { fovY: Math.PI / 2 }, 1, 0, 2);
        near(corner.direction, Vec3.normalize([2,1,-1]), "camera ray");
        near(Ray.fromCamera({ position: [1,0,0] }, { orthographic: true, height: 4 }, 0, .5, 1).origin, [-1,0,0], "orthographic ray");
        for (const [lens, own] of [[{ fovY: 0.9 }, Mat4.perspective(0.9, 1.5, 0.1, 50)], [{ orthographic: true, height: 6 }, Mat4.orthographic(9, 6, 1, 20)]]) {
          const place = { position: [1,2,3], rotation: Quat.fromEuler(.3, .7, 0) };
          const usual = Ray.fromCamera(place, lens, .2, .9, 1.5), given = Ray.fromCamera(place, { projection: own }, .2, .9, 1);
          near(given.origin, usual.origin, "the origin with a matrix"); near(given.direction, usual.direction, "the direction with a matrix");
        }

        const box = Box3.fromPoints(new Float32Array([0,0,0, 1,2,3, -1,0,0]));
        near(Box3.size(box), [2,2,3], "size");
        near(Box3.size(Box3.transform(Box3.fromCenter([0,0,0], [2,2,2]), Mat4.compose([0,0,0], Quat.fromAxisAngle([0,0,1], Math.PI / 4)))), [2*Math.SQRT2, 2*Math.SQRT2, 2], "turned box");
        assert(Box3.isEmpty(Box3.empty()) && Box3.contains(box, [0,1,1]) && !Box3.intersects(box, Box3.fromCenter([9,9,9],[1,1,1])), "tests");
    )");
    rig.step();
}

void randomNumbers() {
    Rig rig;
    rig.system(R"(
        // Fixed answers: a change here breaks every generated world.
        const draw = (seed) => { const r = new SeededRng(seed); return [r.uint32(), r.uint32(), r.uint32()].join(); };
        for (const [seed, k] of [[1, "one"], [7n, "big"], ["level-3", "text"]]) ctx.metric(k, Number(draw(seed).split(",")[0]));
        assert(draw(1) === draw(1) && draw(1) !== draw(2) && draw(1.5) !== draw(1), "seeds");
        assert(draw(1n << 40n) !== draw(0n), "all 64 bits");
        const r = new SeededRng("stats");
        let sum = 0, squares = 0; const seen = new Set();
        for (let i = 0; i < 20000; i++) { const g = r.gaussian(); sum += g; squares += g * g; seen.add(r.int(1, 6)); }
        assert(Math.abs(sum / 20000) < .03 && Math.abs(squares / 20000 - 1) < .05 && seen.size === 6 && seen.has(1) && seen.has(6), "distributions");
        for (let i = 0; i < 200; i++) assert(Vec3.length(r.inSphere(2)) <= 2 && Math.abs(Vec3.length(r.onSphere(2)) - 2) < 1e-9 && Vec2.length(r.inCircle()) <= 1, "ball");
        const list = [1,2,3,4,5], mixed = r.shuffle(list);
        assert(list.join() === "1,2,3,4,5" && [...mixed].sort().join() === "1,2,3,4,5", "shuffle copies");
        const saved = r.state, a = [r.next(), r.next()]; r.state = saved;
        assert(a.join() === [r.next(), r.next()].join(), "state");
        const base = new SeededRng(5);
        assert(base.fork("trees").next() === base.fork("trees").next() && base.fork("trees").next() !== base.fork("rocks").next(), "fork");

        const arc = Curve.catmullRom([[0,0], [1,1], [2,0]], { segments: 8 });
        assert(arc.length === 17 && arc[8].join() === "1,1" && arc[16].join() === "2,0", "through every point");
        assert(Curve.catmullRom([[0,0,0], [1,0,0], [1,1,0]], { closed: true, segments: 4 }).length === 12, "closed 3D");
        const even = Curve.resample([[0,0], [1,0], [10,0]], 11);
        assert(even.every((p, i) => Math.abs(p[0] - i) < 1e-9), "even steps");
        const circle = Curve.bezier([[1,0],[1,.5523],[.5523,1],[0,1]], 64);
        assert(Math.abs(Curve.length(circle) - Math.PI / 2) < 1e-3, "quarter circle");
    )");
    rig.step();
    const auto m = rig.host->metrics();
    CHECK(m.at("one") == 2053628514. && m.at("big") == 1918316766. && m.at("text") == 3590371763.);
}

void textures() {
    Rig rig;
    rig.services.textOutline = [](const script::TextContent& content) -> base::Result<script::TextOutline> {
        // One box per byte, a third of the size apart.
        script::TextOutline out;
        const auto& text = content.spans.at(0).text;
        const auto& style = content.style;
        out.parts.push_back({0, {}});
        for (std::size_t i = 0; i < text.size(); ++i) {
            const double x = double(i) * style.size / 2, w = style.size / 4;
            for (double v : {0., x, 0., 1., x + w, 0., 1., x + w, double(style.size) / 2, 1., x, double(style.size) / 2, 4.}) out.parts[0].commands.push_back(v);
        }
        out.metrics = {float(text.size()) * style.size / 2, style.size, 0, 0, -style.size / 4, style.size / 2, 1, 0};
        return out;
    };
    rig.system(R"js(
        const at = (c, x, y) => [...c.pixels.subarray((y * c.width + x) * 4, (y * c.width + x) * 4 + 4)].join();
        const c = new CanvasTexture(64, 32);
        c.fillStyle = "#f00"; c.fillRect(0, 0, 32, 32);
        c.fillStyle = "rgba(0, 0, 255, 50%)"; c.fillRect(0, 0, 8, 8);
        assert(at(c, 20, 20) === "255,0,0,255" && at(c, 40, 5) === "0,0,0,0", "rect " + at(c, 20, 20));
        assert(["127,0,128,255", "128,0,128,255", "127,0,127,255"].includes(at(c, 4, 4)), "blend " + at(c, 4, 4));
        c.clearRect(0, 0, 4, 4); assert(at(c, 1, 1) === "0,0,0,0", "clear");
        for (const [text, want] of [["hsl(120, 100%, 50%)", "0,255,0,255"], ["#12345678", "18,52,86,120"], ["white", "255,255,255,255"]]) {
            const one = new CanvasTexture(1, 1); one.clear(text); assert(at(one, 0, 0) === want, text + at(one, 0, 0));
        }
        // Transforms, clipping and restore.
        const d = new CanvasTexture(32, 32); d.fillStyle = [0, 1, 0];
        d.save(); d.translate(16, 16); d.rotate(Math.PI / 2); d.fillRect(0, 0, 8, 4); d.restore();
        assert(at(d, 14, 20) === "0,255,0,255" && at(d, 20, 18) === "0,0,0,0", "rotate");
        d.save(); d.beginPath(); d.arc(8, 8, 4, 0, 7); d.clip(); d.fillStyle = "blue"; d.fillRect(0, 0, 32, 32); d.restore();
        assert(at(d, 8, 8) === "0,0,255,255" && at(d, 1, 1) === "0,0,0,0", "clip");
        d.fillStyle = "white"; d.fillRect(0, 0, 2, 2); assert(at(d, 1, 1) === "255,255,255,255", "restored clip");
        // Rounded corners, a hole, strokes and gradients.
        const e = new CanvasTexture(64, 64); e.fillStyle = "white";
        e.roundRect(4, 4, 56, 56, 16); e.rect(24, 24, 16, 16); e.fill("evenodd");
        assert(at(e, 5, 5) === "0,0,0,0" && at(e, 32, 10) === "255,255,255,255" && at(e, 32, 32) === "0,0,0,0", "round rect");
        const g = e.createLinearGradient(0, 0, 64, 0).addColorStop(1, "white").addColorStop(0, "black");
        e.fillStyle = g; e.fillRect(0, 0, 64, 64);
        assert(Math.abs(e.pixels[32 * 4] - 130) < 3 && e.pixels[63 * 4] > 250, "gradient " + e.pixels[32 * 4]);
        e.clear(); e.strokeStyle = "red"; e.lineWidth = 4; e.lineCap = "round"; e.beginPath(); e.moveTo(8, 32); e.lineTo(56, 32); e.stroke();
        assert(at(e, 30, 31) === "255,0,0,255" && at(e, 30, 36) === "0,0,0,0", "stroke");
        e.drawImage(c, 0, 0, 64, 32, 0, 0, 32, 16); assert(at(e, 13, 10) === "255,0,0,255", "image");
        // Text sits on its baseline, below its top, or around its middle.
        const f = new CanvasTexture(64, 64); f.fontSize = 32;
        f.fillText("a", 0, 40); assert(at(f, 4, 30) === "0,0,0,255" && at(f, 4, 42) === "0,0,0,0", "baseline");
        f.clear(); f.textBaseline = "top"; f.fillText("a", 0, 0); assert(at(f, 4, 1) === "0,0,0,255" && at(f, 4, 20) === "0,0,0,0", "top");
        assert(f.measureText("ab").width === 32 && f.measureText("ab").ascent === 16, "measure");
        // Mistakes are named.
        const fails = (fn, part) => { try { fn(); } catch (x) { assert(String(x).includes(part), part + " <- " + x); return; } throw new Error("accepted " + part); };
        fails(() => { f.fillStyle = "vermilion"; }, "unknown colour");
        fails(() => { f.lineCap = "flat"; }, "butt, round, square");
        fails(() => { f.lineWitdh = 3; }, "not extensible");
        fails(() => new CanvasTexture(0, 4), "positive integers");
        fails(() => f.moveTo(NaN, 1) ?? f.lineTo(1, 1) ?? f.fill(), "finite");

        const n = new DataTexture({ width: 4, height: 2, format: "rgba16f" }).fill((x, y) => [x, y, .5, 1]);
        assert(n.get(3, 1).join() === "3,1,0.5,1" && n.pixels instanceof Uint16Array, "half floats");
        for (const v of [1, -2, 65504, 1e-5, .333251953125]) { n.set(0, 0, [v, 0, 0]); assert(Math.abs(n.get(0, 0)[0] - v) <= Math.abs(v) * .1, "half " + v); }
        const b = new DataTexture({ width: 3, height: 3 }).fill([1, .5, 0]); assert(b.get(2, 2).map((v) => Math.round(v * 255)).join() === "255,128,0,255", "bytes");
        fails(() => b.set(3, 0, 1), "outside");
        fails(() => new DataTexture({ width: 2, height: 2, format: "r32f", pixels: new Uint8Array(4) }), "Float32Array");
        // Both go into textures as they are.
        const t = ctx.createTexture(c), u = ctx.createTexture({ ...n, filter: "nearest", wrap: "clamp" });
        ctx.createMaterial({ baseTexture: t, emissiveTexture: u, unlit: true });
    )js");
    rig.step();
    CHECK(rig.resources.stats().textures == 2);
}

void meshes() {
    Rig rig;
    const std::string before = R"(
        const sign = new CanvasTexture(8, 8); sign.clear("#ff8000");
        const picture = gen.image(sign);
        const star = geometry.extrude({ rings: [[[0,0],[4,0],[4,4],[0,4]], new Float32Array([1,1, 1,2, 2,2, 2,1])], depth: 1 });
        defineAsset("board", gen.paint(gen.mesh(star), picture));
    )";
    ok(rig.load(before + R"(defineSystem({ name: 'g.s', reads: [], writes: [Transform, MeshInstance], run(ctx) {
        for (const make of Object.keys(geometry)) assert(typeof geometry[make] === "function", make);
        const ball = geometry.sphere({ radius: 2, segments: 32, rings: 16 });
        const size = Box3.size(Box3.fromPoints(ball.positions));
        assert(ball.positions instanceof Float32Array && ball.indices instanceof Uint32Array && Math.abs(size[1] - 4) < 1e-5, "sphere");
        const hit = geometry.raycast(ball, Ray.of([0,0,10], [0,0,-1]));
        assert(hit && Math.abs(hit.distance - 8) < .05 && hit.normal[2] > .9, "raycast");
        assert(geometry.raycast(ball, Ray.of([0,5,10], [0,0,-1])) === null, "miss");
        assert(geometry.raycast(ball, Ray.of([0,0,10], [0,0,-1]), { maxDistance: 5 }) === null, "too far");
        const moved = geometry.transform(geometry.box({}), { position: [0,3,0], scale: [2,1,-1] });
        const box = Box3.fromPoints(moved.positions);
        assert(box.min[1] === 2.5 && box.max[0] === 1, "transform");
        const down = geometry.raycast(moved, Ray.of([0,9,0], [0,-1,0]));
        assert(down && down.normal[1] === 1, "mirroring keeps the outside out");
        const both = geometry.merge([ball, moved], { separateSlots: true });
        assert(both.positions.length === ball.positions.length + moved.positions.length && both.submeshes.length === 2 && both.submeshes[1].slot === 1, "merge");
        const bent = geometry.plane({ width: 4, depth: 4, segmentsX: 8, segmentsZ: 8 });
        for (let i = 0; i < bent.positions.length; i += 3) bent.positions[i + 1] = bent.positions[i];
        const smooth = geometry.tangents(geometry.normals(bent));
        assert(Math.abs(smooth.normals[0] + Math.SQRT1_2) < 1e-4 && smooth.tangents.length === smooth.positions.length / 3 * 4, "normals " + smooth.normals[0]);
        const e = ctx.spawn();
        ctx.add(e, MeshInstance, { mesh: ctx.createMesh(both), materials: [ctx.material("board"), ctx.material("board")] });
        let why = ""; try { geometry.polygon({ rings: [[0,0, 1,1, 1,0, 0,1]] }); } catch (x) { why = String(x); }
        assert(why.includes("self-intersection"), "bad outline: " + why);
    } });)") ? world::Status(base::Error{base::ErrorCode::Script, "load", "failed"}) : world::Status{});
    rig.step();
}

// Rays against what stands in the game, with changes of the same step; and what a run without pictures says to questions about them.
void raysAndReads() {
    Rig rig;
    std::vector<script::GpuRequest> asked;
    rig.services.gpu = [&](script::GpuRequest r) { asked.push_back(std::move(r)); };
    rig.system(R"(
        if (ctx.tick === 0n) {
          const mesh = ctx.createMesh(geometry.box({ width: 2, height: 2, depth: 2 })), material = ctx.createMaterial({});
          kept.a = ctx.spawn(); kept.b = ctx.spawn(); kept.child = ctx.spawn();
          ctx.add(kept.a, Transform, { position: [0, 0, 0] }); ctx.add(kept.b, Transform, { position: [0, 5, 0] }); ctx.add(kept.child, Transform, { position: [0, 3, 0] });
          for (const [e, layers] of [[kept.a, 1], [kept.b, 2], [kept.child, 4]]) ctx.add(e, MeshInstance, { mesh, material, layers });
          ctx.setParent(kept.child, kept.b);
          assert(ctx.raycast(Ray.of([0, 20, 0], [0, -1, 0])) === null, "spawned things come with the next step");
          kept.texture = ctx.createTexture({ width: 3, height: 2, srgb: false, pixels: new Uint8Array(24).map((_, i) => i) });
          kept.half = ctx.createTexture({ width: 2, height: 1, format: "rgba16f", pixels: new Uint16Array([0x3c00, 0x4000, 0, 0xc000, 0x3800, 0, 0, 0x7bff]) });
          kept.buffer = ctx.createBuffer({ size: 12, usage: ["storage"] });
          return;
        }
        const down = Ray.of([0.25, 20, 0.5], [0, -1, 0]);
        const order = (o) => ctx.raycastAll(down, o).map((h) => h.entity === kept.a ? "a" : h.entity === kept.b ? "b" : "c").join("");
        assert(order() === "cba", "nearest first: " + order());
        const top = ctx.raycast(down);
        assert(top.entity === kept.child && Math.abs(top.distance - 11) < 1e-5 && Vec3.distance(top.point, [0.25, 9, 0.5]) < 1e-5 && top.normal[1] === 1, "the child, carried by its parent");
        assert(top.weights.length === 3 && Math.abs(top.weights[0] + top.weights[1] + top.weights[2] - 1) < 1e-6 && top.slot === 0, "weights");
        assert(order({ layers: 3 }) === "ba" && order({ maxDistance: 15 }) === "cb" && order({ ignore: kept.b }) === "a" && order({ ignore: [kept.a, kept.child] }) === "b", "options");
        assert(ctx.raycast(Ray.of([0.25, 20, 0.5], [0, 1, 0])) === null, "away from everything");
        assert(ctx.raycast(Ray.of([0, 0, 0], [0, 1, 0]), { layers: 1 }) === null && ctx.raycast(Ray.of([0, 0, 0], [0, 1, 0]), { layers: 1, backFaces: true }).distance === 1, "from inside");
        ctx.set(kept.b, Transform, { position: [0, -10, 0] });
        assert(order() === "acb", "moved with set: " + order());
        ctx.query([Transform, MeshInstance], (q) => { for (let i = 0; i < q.count; i++) if (q.entities[i] === kept.a) q.Transform.position[i * 3] = 50; });
        assert(order() === "cb", "moved in a query: " + order());
        ctx.set(kept.child, MeshInstance, { pickable: false });
        assert(order({ pickable: true }) === "b", "pickable");
        ctx.set(kept.b, Transform, { position: [0, 5, 0] }); ctx.set(kept.a, Transform, { position: [0, 0, 0] }); ctx.set(kept.child, MeshInstance, { pickable: true });

        const refused = (run) => { try { run(); } catch (e) { return String(e); } return ""; };
        for (const [run, why] of [[() => ctx.raycast(), "a ray"], [() => ctx.raycast({ origin: [0, 0], direction: [0, 1, 0] }), "origin"], [() => ctx.raycast(Ray.of([0, 0, 0], [0, 0, 0])), "direction"],
            [() => ctx.raycast(down, { maxDistance: -1 }), "maxDistance"], [() => ctx.raycast(down, { ignore: [3] }), "ignore[0]"], [() => ctx.raycast(down, 5), "options"],
            [() => ctx.readTexture(kept.texture, { x: 3 }), "outside"], [() => ctx.readTexture(kept.texture, { width: 4 }), "outside"], [() => ctx.readBuffer(kept.buffer, { offset: 12 }), "outside"],
            [() => ctx.readTarget(5), "name of a target"], [() => ctx.pick("a", 1), "two numbers"]])
          assert(refused(run).includes(why) || refused(run).includes("expected") && why !== "outside", why + ": " + refused(run));

        const part = ctx.readTexture(kept.texture, { x: 1, y: 1 });
        assert(part.state === "done" && part.value.width === 2 && part.value.height === 1 && [...part.value.data].join() === "16,17,18,19,20,21,22,23", "a part of what the game made");
        const half = ctx.readTexture(kept.half).value;
        assert(half.data instanceof Float32Array && [...half.data].join() === "1,2,0,-2,0.5,0,0,65504", "halves " + [...half.data]);
        part.cancel();
        if (ctx.tick === 1n) { kept.pick = ctx.pick(10, 20); kept.sky = ctx.pick(1, 1); kept.read = ctx.readTarget("picture", { width: 1, height: 1 }); kept.bytes = ctx.readBuffer(kept.buffer, { offset: 4 }); }
        if (ctx.tick === 2n) {
          assert(kept.pick.state === "done" && kept.pick.value.entity === kept.a && kept.pick.value.point[1] === 2.5 && kept.sky.value === null, "picked");
          assert(kept.read.value.data[2] === 3 && kept.read.value.channels === 4, "pixels");
          assert(kept.bytes.state === "failed" && kept.bytes.error.code === "unavailable", "no answer");
          ctx.metric("done", 1);
        }
    )", {}, "const kept = {};");
    rig.step();
    CHECK(asked.empty());
    rig.step();
    CHECK(asked.size() == 4 && asked[0].kind == script::GpuRequest::Kind::Pick && asked[0].x == 10 && asked[2].target == "picture" && asked[2].width == 1 && asked[3].offset == 4);
    const auto first = [&] {
        world::EntityHandle e;
        ok(rig.world.each<const render::MeshInstance>([&](world::EntityHandle h, const render::MeshInstance& m) { if (m.layers == 1) e = h; }));
        return std::uint64_t(e.generation) << 32 | e.slot;
    }();
    using A = script::Arrival;
    std::vector<A> answers{{asked[0].id, A::Kind::Done, "", "{\"entity\":\"" + std::to_string(first) + "\",\"point\":[1,2.5,3],\"distance\":4}"}, {asked[1].id, A::Kind::Done, "", "null"},
                           {asked[2].id, A::Kind::Done, "", "{\"width\":1,\"height\":1,\"channels\":4,\"numbers\":\"Uint8\"}", std::make_shared<const script::Bytes>(script::Bytes{1, 2, 3, 4})},
                           {asked[3].id, A::Kind::Failed, "unavailable", "this run draws no pictures"}};
    ok(rig.host->deliver(answers));
    rig.step();
    CHECK(rig.host->metrics().at("done") == 1);

    // Looking is reading, and has to be declared like it.
    Rig strict;
    ok(strict.load("defineSystem({ name: 'g.blind', reads: [Transform], run(ctx) { ctx.raycast(Ray.of([0,0,0],[0,1,0])); } });"));
    const auto undeclared = strict.failStep();
    CHECK(has(undeclared.path + undeclared.message, "MeshInstance"));
}

// Errors thrown inside the library name the script's line, not the library's.
void places() {
    Rig rig;
    const auto e = rig.load("\nconst c = new CanvasTexture(4, 4);\nc.fillStyle = 'nope';\n");
    CHECK(e && has(e->path, "main.js:") && !has(e->path, "@haniya/engine/") && has(e->message, "unknown colour"));
}

// The library is evaluated for every script start, so it must cost next to nothing.
void startup() {
    Rig rig;
    const auto from = std::chrono::steady_clock::now();
    constexpr int rounds = 20;
    for (int i = 0; i < rounds; ++i) {
        Rig one;
        CHECK(!one.load(""));
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / rounds;
    std::printf("script start with library: %.2f ms\n", ms);
    CHECK(ms < 50);
}
}  // namespace

int main() try {
    math();
    randomNumbers();
    textures();
    meshes();
    raysAndReads();
    places();
    startup();
    std::puts("ok");
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
