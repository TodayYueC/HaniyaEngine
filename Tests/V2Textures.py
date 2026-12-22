"""M2-D through the real renderer: a canvas sign with Chinese text, a texture drawn by a shader, raw
pixels, and generated geometry whose picture agrees with its raycast."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from Pictures import Picture, close

PROJECT = {"format": 2, "id": "77777777777777777777777777777777", "name": "Textures", "entry": "dist/main.js",
           "fonts": {"sign": "sign.otf"}}

MAIN = """
import { defineSystem, defineAsset, gen, geometry, CanvasTexture, DataTexture, Ray, Vec3, Transform, MeshInstance, Lens } from "@haniya/engine";
const sign = new CanvasTexture(512, 256);
sign.fillStyle = sign.createLinearGradient(0, 0, 512, 0).addColorStop(0, "#0040a0").addColorStop(1, "#40a0ff");
sign.roundRect(4, 4, 504, 248, 48); sign.fill();
sign.strokeStyle = "white"; sign.lineWidth = 8; sign.stroke();
sign.fillStyle = "#ffe040"; sign.font = "sign"; sign.fontSize = 110; sign.textAlign = "center"; sign.textBaseline = "middle";
sign.fillText("\\u6cc9\\u6c34\\u9152\\u9986", 256, 128);
if (sign.measureText("\\u6cc9\\u6c34\\u9152\\u9986").missing) throw new Error("font lacks the sign's characters");
defineAsset("sign", gen.paint(gen.panel({ width: 4, height: 2 }), gen.image(sign)));
const blob = geometry.merge([geometry.sphere({ radius: 1, segments: 48, rings: 24 }),
  geometry.transform(geometry.torus({ radius: 1.5, tube: 0.25, segments: 64, tubeSegments: 16 }), { rotation: [Math.SQRT1_2, 0, 0, Math.SQRT1_2] })]);
let baked = 0n;
defineSystem({ name: "t.main", reads: [], writes: [Transform, MeshInstance, Lens], run(ctx) {
  const show = (mesh, material, x, y) => { const e = ctx.spawn(); ctx.setTransform(e, { position: [x, y, 0] }); ctx.add(e, MeshInstance, { mesh, materials: [material] }); };
  const pattern = (desc) => ctx.renderTexture({ width: 256, height: 256, shader: "stripes", ...desc });
  if (ctx.tick === 0n) {
    const cam = ctx.spawn(); ctx.setTransform(cam, { position: [0, 0, 10] }); ctx.add(cam, Lens, { orthographic: true, height: 8 });
    if (!ctx.material("sign")) throw new Error("gen.paint made no material");
    show(ctx.mesh("sign"), ctx.createMaterial({ unlit: true, alpha: "blend", baseTexture: ctx.texture("sign") }), -2, 2);
    ctx.compileShader({ name: "stripes", mode: "pass", uniforms: { bars: "float", tint: "vec3" }, textures: ["base"], code: `
      float4 effect(float2 uv) {
        float bar = frac(uv.x * u.bars) < 0.5 ? 1.0 : 0.0;
        return float4(lerp(sample_base(uv).rgb, u.tint, bar), 1.0);
      }` });
    // The input is released at once; the drawing still sees it.
    const base = ctx.createTexture(new DataTexture({ width: 2, height: 2, format: "rgba32f" }).fill([0, 0, 0.5, 1]));
    baked = pattern({ uniforms: { bars: 4, tint: [1, 0, 0] }, textures: { base } });
    ctx.releaseTexture(base);
    const quad = ctx.createMesh(geometry.panel({ width: 2, height: 2 }));
    show(quad, ctx.createMaterial({ unlit: true, baseTexture: baked }), 2, 2);
    show(ctx.createMesh(blob), ctx.createMaterial({ unlit: true, baseColor: [0, 1, 0, 1] }), 0, -2);
    const hit = (x, y) => geometry.raycast(blob, Ray.of([x, y, 10], [0, 0, -1])) ? 1 : 0;
    let mask = 0; [[0, 0], [1.2, 0], [1.5, 0], [0, 1.5], [1.2, 1.2], [1.8, 0]].forEach(([x, y], i) => { mask |= hit(x, y) << i; });
    ctx.metric("mask", mask);
  }
  if (ctx.action("redraw") > 0) pattern({ uniforms: { bars: 1, tint: [0, 1, 1] }, textures: { base: baked }, into: baked });
  if (ctx.action("missing") > 0) pattern({ shader: "absent" });
} });
"""


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya, font, *keep = [a for a in sys.argv[1:] if not a.startswith("--")]
    with tempfile.TemporaryDirectory(prefix="haniya-textures-") as td:
        root = Path(td)
        (root / "dist").mkdir()
        shutil.copy(font, root / "sign.otf")
        (root / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        (root / "dist/main.js").write_text(MAIN, encoding="utf8")
        images = [root / "first.png", root / "second.png"]

        def run(ops):
            request = root / "request.json"
            request.write_text(json.dumps({"viewport": [640, 512], "ops": ops}), encoding="utf8")
            return subprocess.run([haniya, "v2", *flags, str(root), str(request)], capture_output=True, text=True, encoding="utf8", timeout=120)

        step, press = {"op": "step"}, lambda name, value: {"op": "action", "name": name, "value": value}
        done = run([step, {"op": "capture", "path": str(images[0])}, press("redraw", 1), step, press("redraw", 0), step,
                    {"op": "capture", "path": str(images[1])}])
        assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]
        out = json.loads(done.stdout)["result"]["results"]
        for image in images if keep else []:
            shutil.copy(image, Path(keep[0]) / ("textures-" + image.name))
        first, second = (Picture(image) for image in images)

        def world(image, x, y):  # 64 pixels per unit, centre at 320, 256.
            return image.rgb(round(320 + x * 64), round(256 - y * 64))

        # The sign: gradient, white border, cut corners, and yellow strokes of the characters.
        assert close(world(first, -3.8, 1.3), (3, 68, 164), 8), world(first, -3.8, 1.3)
        assert world(first, -3.95, 2)[0] > 240 and world(first, -2, 1.03)[0] > 240
        yellow = sum(1 for x in range(64, 320) for y in range(80, 176) if close(first.rgb(x, y), (255, 224, 64), 24))
        assert 1500 < yellow < 9000, yellow
        # The shader's bars over its input. 0.5 linear is 188 in sRGB.
        assert close(world(first, 1.05, 2), (255, 0, 0)) and close(world(first, 1.35, 2), (0, 0, 188)), (world(first, 1.05, 2), world(first, 1.35, 2))
        # Drawn over itself: the old picture shows through the right half.
        assert close(world(second, 1.05, 2), (0, 255, 255)) and close(world(second, 2.05, 2), (255, 0, 0)) and close(world(second, 2.35, 2), (0, 0, 188))
        # The generated mesh covers exactly the points where its raycast hits.
        mask = int(out[0]["metrics"]["mask"])
        for i, (x, y) in enumerate([(0, 0), (1.2, 0), (1.5, 0), (0, 1.5), (1.2, 1.2), (1.8, 0)]):
            assert bool(mask >> i & 1) == close(world(first, x, y - 2), (0, 255, 0)), (i, mask, world(first, x, y - 2))
        assert mask == 0b011101, bin(mask)  # The gap at 1.2 and the outside at 1.8 are misses.

        done = run([step, press("missing", 1), step])
        text = done.stdout + done.stderr
        assert "renderTexture" in text and "absent" in text and "main.js:" in text, text
    print("textures passed")


if __name__ == "__main__":
    main()
