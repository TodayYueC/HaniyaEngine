"""M2-H: antialiasing, shadow settings, render scale and pictures between steps, through `haniya v2`.

One scene has everything that antialiasing could disturb: instanced boxes, grass bent by a vertex hook,
glass, 20,000 compute particles, an outline made from depth, canvas text and shadows."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from Pictures import Picture

SCENE = r'''
import { defineSystem, geometry, Quat, Transform, MeshInstance, Canvas, Light, Lens } from "@haniya/engine";
const N = 20000;
let camera, mover;
defineSystem({ name: "display.scene", writes: [Transform, MeshInstance, Canvas, Light, Lens], run(ctx) {
  const D = 7;
  if (ctx.tick === 0n) {
    ctx.compileShader({ name: "grass", mode: "hooks", hooks: ["vertex"], code: `
void vertex(inout VertexInput v, DrawContext c) {
  float h = v.position.y; v.position.x += h * h * 0.4 * sin(c.time * 3.0 + c.model[0][3] * 2.0);
}` });
    ctx.compileShader({ name: "outline", mode: "pass", code: `
float4 effect(float2 uv) {
  float2 t = texel();
  float c = linearizeDepth(sceneDepth(uv));
  float e = abs(linearizeDepth(sceneDepth(uv + float2(t.x, 0))) + linearizeDepth(sceneDepth(uv - float2(t.x, 0))) - 2.0 * c)
          + abs(linearizeDepth(sceneDepth(uv + float2(0, t.y))) + linearizeDepth(sceneDepth(uv - float2(0, t.y))) - 2.0 * c);
  return float4(lerp(source(uv).rgb, float3(0.02, 0.02, 0.05), smoothstep(0.3, 0.6, e)), 1.0);
}` });
    ctx.compileShader({ name: "flow", mode: "compute", buffers: ["motes"], code: `
[shader("compute")] [numthreads(64, 1, 1)]
void csMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= 20000u) return;
  bindPass();
  float a = float(id.x) * 2.399963; float r = sqrt(float(id.x) / 20000.0) * 1.2;
  buffer_motes.Store4(id.x * 16u, asuint(float4(-3.0 + r * cos(a), 1.2 + 0.4 * sin(passTime() * 2.0 + r * 9.0), -1.0 + r * sin(a), 1.0)));
}` });
    ctx.compileShader({ name: "motes", mode: "raw", buffers: ["motes"], code: `
struct Mote { float4 position : SV_Position; };
[shader("vertex")] Mote vsMain(uint v : SV_VertexID, uint i : SV_VulkanInstanceID) {
  bindMaterial(0u);
  float2 c = float2(v == 1 || v == 2 || v == 4 ? 1.0 : -1.0, v == 2 || v == 4 || v == 5 ? 1.0 : -1.0);
  Mote o; o.position = project(asfloat(buffer_motes.Load4(i * 16u)).xyz);
  o.position.xy += c * 0.006 * o.position.w; return o;
}
[shader("fragment")] float4 fsMain(Mote i) : SV_Target { return float4(1.0, 0.55, 0.1, 0.35); }` });
    const box = ctx.createMesh(geometry.box({}));
    const floor = ctx.createMesh(geometry.plane({ width: 30, depth: 30 }));
    const blade = ctx.createMesh({ positions: [-0.03, 0, 0, 0.03, 0, 0, 0, 0.9, 0], indices: [0, 1, 2], normals: [0, 1, 0, 0, 1, 0, 0, 1, 0] });
    const plain = (r, g, b) => ctx.createMaterial({ baseColor: [r, g, b, 1], roughness: 0.8 });
    const put = (member, mesh, material, position, scale = [1, 1, 1], rotation = [0, 0, 0, 1], more = {}) => {
      const e = ctx.spawn({ member });
      ctx.setTransform(e, { position, rotation, scale });
      ctx.add(e, MeshInstance, { mesh, material, ...more });
      return e;
    };
    put("floor", floor, plain(0.5, 0.5, 0.48), [0, 0, 0]);
    const red = plain(0.7, 0.2, 0.15);
    for (let i = 0; i < 6; ++i) put("post", box, red, [-2.5 + i, 0.6, -3], [0.12, 1.2, 0.12], Quat.fromAxisAngle([0, 0, 1], 0.1 * i));
    const grass = ctx.createMaterial({ baseColor: [0.2, 0.5, 0.15, 1], shader: "grass", doubleSided: true, displacementBounds: [0.5, 0, 0] });
    for (let i = 0; i < 400; ++i) put("grass", blade, grass, [1 + (i % 20) * 0.12, 0, -2 + Math.floor(i / 20) * 0.12]);
    mover = put("mover", box, plain(0.2, 0.3, 0.8), [0, 0.5, 0], [0.5, 1, 0.5]);
    put("glass", box, ctx.createMaterial({ baseColor: [0.4, 0.8, 0.9, 0.35], alpha: "blend" }), [-1.2, 0.7, 1], [0.8, 1.2, 0.05]);
    const label = ctx.spawn({ member: "label" });
    ctx.setTransform(label, { position: [-220, 95, 0] });
    ctx.add(label, Canvas, { layer: 1 });
    ctx.setLabel(label, { text: "Score 1234", size: 24, color: [1, 1, 1, 1], layers: 2 });
    const flat = ctx.spawn();
    ctx.setTransform(flat, { position: [0, 0, 10] });
    ctx.add(flat, Lens, { orthographic: true, height: 270, near: 0.1, far: 20, order: 1, layers: 2 });
    const sun = ctx.spawn();
    ctx.setTransform(sun, { rotation: Quat.look([-0.5, -1, -0.4]) });
    ctx.add(sun, Light, { kind: "directional", intensity: 1.5, castShadows: true });
    camera = ctx.spawn();
    ctx.add(camera, Lens, { fovY: 0.8, layers: 1 });
    const motes = ctx.createBuffer({ size: N * 16, usage: ["storage"] });
    ctx.setAtmosphere({ toneMap: "agx", sky: { mode: "gradient" }, ibl: { envSize: 64, irradianceSize: 16, prefilterSize: 32 } });
    ctx.setRenderPipeline({ passes: [
      { name: "flow", kind: "compute", slot: "beforeShadow", shader: "flow", dispatch: [Math.ceil(N / 64), 1, 1], buffers: { motes: { buffer: motes, access: "write" } } },
      { name: "motes", slot: "afterTransparent", shader: "motes", draw: { vertices: 6, instances: N }, blend: "alpha", attachSceneDepth: true, depthTest: true, depthWrite: false, cull: "none", buffers: { motes } },
      { name: "outline", slot: "beforePost", shader: "outline" },
    ] });
  }
  const t = Number(ctx.tick);
  ctx.setTransform(mover, { position: [t * 0.2, 0.5, 0], scale: [0.5, 1, 0.5] });
  const cut = ctx.input.keyDown(4);
  const eye = cut ? [-6, 1.5, 2] : [0, 3, 6];
  ctx.setTransform(camera, { position: eye, rotation: Quat.look([-eye[0], 0.8 - eye[1], -eye[2] - 0.5]) });
  if (ctx.input.keyPressed(4)) ctx.skipInterpolation(camera);
} });
'''

# A sky and a fog that are the project's own shaders, named by setAtmosphere; the sky also lights what is under it.
OWN_AIR = r'''
import { defineSystem, geometry, Transform, MeshInstance, Lens } from "@haniya/engine";
defineSystem({ name: "air.scene", writes: [Transform, MeshInstance, Lens], run(ctx) {
  if (ctx.tick === 0n) {
    ctx.compileShader({ name: "greenSky", mode: "hooks", hooks: ["sky"], code: "float3 sky(float3 dir, EnvContext env) { return float3(0.0, 0.8, 0.0); }" });
    ctx.compileShader({ name: "blueFog", mode: "hooks", hooks: ["fog"], code: "float3 fog(float3 rgb, float dist, float3 pos, EnvContext env) { return dist > 40.0 ? float3(0.0, 0.0, 0.8) : rgb; }" });
    const floor = ctx.spawn();
    ctx.setTransform(floor, { position: [0, -1, 0] });
    ctx.add(floor, MeshInstance, { mesh: ctx.createMesh(geometry.plane({ width: 900, depth: 900 })), material: ctx.createMaterial({ baseColor: [1, 1, 1, 1], roughness: 1 }) });
    ctx.add(ctx.spawn(), Lens, { fovY: 1 });
  }
  const own = ctx.tick === 0n;
  ctx.setAtmosphere({ toneMap: "none", bloom: { enabled: false }, sky: { mode: "none", shader: own ? "greenSky" : "" }, ibl: { envSize: 64, irradianceSize: 16, prefilterSize: 32 },
    fog: { enabled: ctx.tick !== 1n, density: 0, shader: own || ctx.tick === 1n ? "blueFog" : "" } });
} });
'''
W, H = 480, 270


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya = Path([a for a in sys.argv[1:] if not a.startswith("--")][0]).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-v2-display-") as td:
        d = Path(td)
        (d / "dist").mkdir()
        (d / "project.haniya").write_text('{"format":2,"id":"66666666666666666666666666666666","name":"Display","entry":"dist/main.js"}', encoding="utf8")
        (d / "dist/main.js").write_text(SCENE, encoding="utf8")

        def run(ops, fails=False):
            request = d / "request.json"
            request.write_text(json.dumps({"seed": 1, "viewport": [W, H], "ops": ops}), encoding="utf8")
            r = subprocess.run([str(haniya), "v2", *flags, str(d), str(request)], capture_output=True, encoding="utf8", timeout=180)
            assert (r.returncode != 0) == fails, r.stdout[-3000:] + r.stderr[-3000:]
            return r.stdout + r.stderr if fails else json.loads(r.stdout)["result"]["results"]

        shot = lambda name, **more: {"op": "capture", "path": str(d / f"{name}.png"), **more}
        probe = [(240, 100), (60, 235), (150, 140), (330, 150), (30, 30), (240, 200)]
        looks = [{"op": "query", "x": x, "y": y} for x, y in probe]
        modes = {
            "off": {}, "msaa": {"antialias": {"msaa": 4}}, "taa": {"antialias": {"taa": True}}, "fxaa": {"antialias": {"fxaa": True}},
            "all": {"antialias": {"msaa": 4, "taa": True, "fxaa": True}},
            "half": {"renderScale": 0.5}, "double": {"renderScale": 2}, "again": {},
            "noShadows": {"shadows": {"enabled": False}}, "near": {"shadows": {"distance": 6}}, "fine": {"shadows": {"cascades": 2, "resolution": 4096}},
            "bright": {"ambient": [2, 2, 2]},
        }
        ops = [{"op": "step", "count": 3}]
        for name, settings in modes.items():
            ops += [{"op": "settings", "settings": settings}, shot(name), *looks]
        results = run(ops)
        each = 2 + len(looks)
        captured, ids = {}, {}
        for i, name in enumerate(modes):
            part = results[1 + i * each:1 + (i + 1) * each]
            captured[name] = part[1]
            ids[name] = [(q["id"], q["hit"] and q["hit"]["origin"]["member"]) for q in part[2:]]
        hashes = {name: c["colorHash"] for name, c in captured.items()}
        assert hashes["off"] == hashes["again"], "every setting is undone completely"
        assert hashes["off"] == hashes["bright"], "image based light takes the place of the ambient light"
        assert len(set(hashes.values())) == len(modes) - 2, hashes
        members = {m for _, m in ids["off"]}
        assert {"floor", "mover", "label"} & members, ids["off"]
        for name in modes:
            assert ids[name] == ids["off"], f"picking changed with {name}: {ids[name]} {ids['off']}"
            assert not captured[name]["skipped"] and not captured[name]["fallbacks"], captured[name]

        pictures = {name: Picture(d / f"{name}.png") for name in modes}

        def differs(a, b, box=(0, 0, W, H)):
            x0, y0, x1, y1 = box
            total = 0
            for y in range(y0, y1):
                ra, rb = pictures[a].rows[y], pictures[b].rows[y]
                total += sum(abs(ra[i] - rb[i]) for i in range(x0 * 4, x1 * 4))
            return total / ((x1 - x0) * (y1 - y0) * 3)

        # The text sits on plain sky: its strokes must be the same pixels whatever happens to the scene behind it.
        text = (20, 15, 170, 45)
        whites = [(x, y) for y in range(text[1], text[3]) for x in range(text[0], text[2]) if min(pictures["off"].rgb(x, y)) > 250]
        assert len(whites) > 100, "the label is drawn"
        for name in modes:
            assert all(min(pictures[name].rgb(x, y)) > 250 for x, y in whites), f"text changed with {name}"
        # Without the outline, whose width counts pixels, a picture of sixteen times the samples is the truth to compare with.
        truth = {"none": {}, "truth": {"renderScale": 4, "antialias": {"msaa": 4}}, **{f"bare {n}": modes[n] for n in ("msaa", "taa", "all", "double")}}
        run([{"op": "step", "count": 3}, {"op": "pipeline", "reset": True}] +
            [o for name, settings in truth.items() for o in ({"op": "settings", "settings": settings}, shot(name))])
        pictures.update({name: Picture(d / f"{name}.png") for name in truth})
        errors = {name: differs(name, "truth") for name in truth if name != "truth"}
        for name in ("bare msaa", "bare taa", "bare all", "bare double"):
            assert errors[name] < 0.8 * errors["none"], errors
        # What the passes drew is still there: particles left of the middle are orange.
        orange = lambda p: sum(1 for y in range(H) for x in range(W) for r, g, b in [p.rgb(x, y)] if r > 150 and r > b + 60 and g > b + 15)
        base = orange(pictures["off"])
        assert base > 200, base
        for name in ("msaa", "taa", "fxaa", "all"):
            assert abs(orange(pictures[name]) - base) < 0.25 * base, (name, orange(pictures[name]), base)
        # Within 6 units there is the box; the thin shadows of the posts are farther away.
        shade = differs("off", "noShadows"), differs("off", "near"), differs("noShadows", "near")
        assert shade[0] > 0.3 and shade[2] > 0.3 and 0.03 < shade[1] < 0.2, shade

        # Between steps: the box moves 0.2 a step; the picture halfway is neither the last nor the one before.
        between = run([{"op": "step", "count": 9}, shot("p0", alpha=0), shot("p5", alpha=.5), shot("p1"), {"op": "step", "count": 1}, shot("q0", alpha=0),
                       {"op": "input", "keysDown": [4]}, {"op": "step", "count": 1}, shot("cut0", alpha=.5), shot("cut1")])
        h = [r.get("colorHash") for r in between]
        assert len({h[1], h[2], h[3]}) == 3, "three moments, three pictures"

        def blue(name):  # the middle of the blue box
            p = Picture(d / f"{name}.png")
            xs = [x for y in range(H) for x in range(W) for r, g, b in [p.rgb(x, y)] if b > r + 50 and b > g + 30]
            return sum(xs) / len(xs)
        a, m, b, c = blue("p0"), blue("p5"), blue("p1"), blue("q0")
        assert b - a > 6 and abs(m - (a + b) / 2) < 1.5 and abs(c - b) < 1, (a, m, b, c)
        # The camera's jump is shown at once, so only the box and what depends on time differ between the moments.
        pictures.update({n: Picture(d / f"{n}.png") for n in ("p1", "cut0", "cut1")})
        assert differs("cut0", "cut1") < 0.4 * differs("p1", "cut1"), (differs("cut0", "cut1"), differs("p1", "cut1"))

        # Pictures drawn one after another, as a window does, and settled ones agree once things stand still.
        run([{"op": "settings", "settings": {"antialias": {"taa": True}}}, {"op": "step", "count": 12, "render": True}, shot("live")])

        for settings, says in (({"antialias": {"smaa": True}}, "smaa"), ({"shadow": {}}, "shadow"), ({"antialias": {"msaa": 3}}, "msaa")):
            out = run([{"op": "settings", "settings": settings}], fails=True)
            assert says in out, out
        # Tick 0: both shaders. Tick 1: neither, as fog that is off stays off whatever shader it names. Tick 2: none named.
        (d / "dist/main.js").write_text(OWN_AIR, encoding="utf8")
        air = run([o for i in range(3) for o in ({"op": "step", "count": 1}, shot(f"air{i}"))])
        assert not any(r.get("fallbacks") for r in air), air
        near, far, up = (240, 262), (240, 138), (240, 20)  # 2, 71 and no metres away
        own, off, none = (Picture(d / f"air{i}.png") for i in range(3))
        r, g, b = own.rgb(*up)
        assert g > 200 and r < 5 and b < 5, (r, g, b)
        r, g, b = own.rgb(*far)
        assert b > 200 and r < 5 and g < 5, (r, g, b)
        r, g, b = own.rgb(*near)
        assert g > 100 and r < 0.3 * g and b < 0.3 * g, f"the green sky lights the floor: {r, g, b}"
        for other in (off, none):
            assert other.rgb(*up)[1] < 200 and other.rgb(*far)[2] <= other.rgb(*far)[0] + 40, (other.rgb(*up), other.rgb(*far))
    print("V2Display passed")


if __name__ == "__main__":
    main()
