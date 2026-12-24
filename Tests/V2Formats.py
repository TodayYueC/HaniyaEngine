"""M3-G through the real renderer: picture formats that libraries beside the program read, block compression, and releases,
which have the converted pictures and only the libraries that the running game needs."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from Pictures import Picture, close

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT/"Tests/Fixtures/Formats"
# The same picture from every tool, how the project loads it, and how far off a colour may be.
RAMPS = [("ramps.png", {}, 2), ("ramps.png", {"compress": "auto"}, 14), ("ramps.png", {"compress": "bc1"}, 40), ("ramps.webp", {}, 2), ("ramps-lossy.webp", {}, 90),
         ("ramps-bgr.dds", {}, 2), ("ramps-bc3.dds", {}, 34), ("ramps-bc3.dds", {"compress": "bc7"}, 34)]
OTHERS = ["emblem.svg", "transparentbg-gimp.psd", "r8g8b8a8_srgb_mip_blze.ktx2", "r8g8b8a8_srgb_mip_astc.ktx2", "r8g8b8_srgb_mip.ktx", "testcard_bc2.dds", "ramps-dwab.exr"]
CODE = """
import { asset, bake, defineAsset, defineSystem, gen, geometry, Transform, MeshInstance, Lens } from "@haniya/engine";
const plain = { filter: "nearest", wrap: "clamp", mipmaps: false };
const ramps = RAMPS.map(([file, options], i) => asset.texture(`Art/${file}`, { ...plain, ...options, key: `ramps${i}` }));
const others = OTHERS.map((file) => asset.texture(`Art/${file}`, { wrap: "clamp" }));
const five = asset.texture("Art/five.webp", { ...plain, frames: "sheet" });
const stack = asset.texture("Art/five.gif", { ...plain, frames: "array", key: "stack" });
const checker = gen.compress(gen.checker({ width: 32, height: 32, tile: 8 }), { key: "checker" });
const drawn = defineAsset("drawn", bake.texture({ shader: "halves", width: 64, height: 64, compress: "bc7" }));
asset.font("Art/noto-few.woff2", { key: "few" });
asset.font("Art/DejaVu-sdf.fnt", { key: "far" });
defineSystem({ name: "a.main", reads: [], writes: [Transform, MeshInstance, Lens], run(ctx) {
  if (ctx.tick !== 0n) return;
  const cam = ctx.spawn(); ctx.setTransform(cam, { position: [0, 0, 10] }); ctx.add(cam, Lens, { orthographic: true, height: 8 }); ctx.setAtmosphere({ fog: { enabled: false }, bloom: { enabled: false }, toneMap: "none" });
  const quad = ctx.createMesh(geometry.panel({ width: 1.5, height: 1 }));
  const show = (node, x, y) => { const e = ctx.spawn(); ctx.setTransform(e, { position: [x, y, 0] });
    ctx.add(e, MeshInstance, { mesh: quad, materials: [ctx.createMaterial({ unlit: true, baseTexture: ctx.texture(node) })] }); };
  ramps.forEach((node, i) => show(node, -5.25 + (i % 8) * 1.5, 3));
  others.forEach((node, i) => show(node, -5.25 + i * 1.5, 1.5));
  [five, checker, drawn].forEach((node, i) => show(node, -5.25 + i * 1.5, 0));
  for (const [font, x] of [["few", -5.8], ["far", 0.5]]) { const e = ctx.spawn(); ctx.setTransform(e, { position: [x, -2.5, 0] }); ctx.setLabel(e, { text: "Wo8 T", size: 2, font }); }
  const { frames } = ctx.image(five), layers = ctx.image(stack);
  ctx.metric("sheet", frames.columns === 2 && frames.width === 20 && frames.height === 12 && Math.abs(frames.seconds[4] - 0.5) < 1e-6 ? 1 : 0);
  ctx.metric("stack", layers.layers === 5 && layers.frames.columns === undefined && layers.frames.seconds.length === 5 ? 1 : 0);
  ctx.metric("packed", [ctx.image(ramps[1]), ctx.image(checker), ctx.image(others[2])].every((image) => image.format === "bc7") && ctx.image(ramps[2]).format === "bc1" ? 1 : 0);
  ctx.metric("red", ctx.readTexture(ctx.texture(ramps[1]), { x: 46, y: 0, width: 1, height: 1 }).value.data[0]);
} });
"""
# Reads a file while the game loads.
LOADED = """
const late = defineAsset("late", () => gen.paint(gen.panel({ width: 1.5, height: 1 }), asset.texture("Art/late.webp")), { lifetime: "load" });
defineSystem({ name: "a.late", run(ctx) { if (ctx.tick === 0n) ctx.spawnModel(late, { position: [0.75, 0, 0] }); } });
"""


def run(args, code=0):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf8", timeout=600)
    assert r.returncode == code, f"{args}: exit {r.returncode}\n{r.stdout[-3000:]}{r.stderr[-3000:]}"
    return r.stdout


def haniya(exe, *args):
    data = json.loads(run([exe, *args]))
    assert data.get("ok", True), data
    return data.get("result", data)


def make(folder, code, **build):
    (folder/"dist").mkdir(parents=True, exist_ok=True)
    (folder/"Art").mkdir(exist_ok=True)
    (folder/"Shaders").mkdir(exist_ok=True)
    names = {name for name, *_ in RAMPS} | {*OTHERS, "five.webp", "five.gif", "noto-few.woff2", "DejaVu-sdf.fnt", "DejaVu-sdf.png"}
    for name in names:
        shutil.copy2(FIXTURES/name, folder/"Art"/name)
    shutil.copy2(FIXTURES/"ramps.webp", folder/"Art/late.webp")
    (folder/"dist/main.js").write_text(code.replace("RAMPS", json.dumps([r[:2] for r in RAMPS])).replace("OTHERS", json.dumps(OTHERS)), encoding="utf8")
    (folder/"Shaders/halves.slang").write_text("float4 effect(float2 uv) { return float4(uv.x < 0.5 ? 1 : 0, 0, 1, 1); }\n", encoding="utf8")
    (folder/"Shaders/halves.shader.json").write_text(json.dumps({"mode": "pass"}), encoding="utf8")
    (folder/"project.haniya").write_text(json.dumps({"format": 2, "id": "7" * 32, "name": "Formats", "entry": "dist/main.js", "build": build}), encoding="utf8")


def picture(exe, flags, project, d, name):
    request, png = d/f"{name}.json", d/f"{name}.png"
    request.write_text(json.dumps({"viewport": [1200, 800], "ops": [{"op": "settings", "settings": {"antialias": {}}}, {"op": "step", "count": 4}, {"op": "describe"},
                                                                    {"op": "capture", "path": str(png)}]}), encoding="utf8")
    results = haniya(exe, "v2", *flags, project, request)["results"]
    return results, Picture(png)


def shown(value):
    """How a stored colour looks: read with the curve of sRGB and written with gamma 2.2, see Renderer.md."""
    v = value / 255
    return round((v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4) ** (1 / 2.2) * 255)


def check(shot, late):
    """Every square is 150 by 100 pixels; its texture has 48 by 32 texels. Materials that do not blend leave no holes."""
    assert all(row[3::4].count(255) == shot.width for row in shot.rows)
    for i, (name, options, slack) in enumerate(RAMPS):
        for x, y in ((2, 1), (12, 4), (26, 12), (45, 2), (34, 30)):
            want = tuple(map(shown, (round(x * 255 / 47), round(y * 255 / 31), 255 if (x // 8 + y // 8) % 2 else 0)))
            have = shot.rgb(i % 8 * 150 + int((x + .5) * 150 / 48), 50 + int((y + .5) * 100 / 32))
            assert close(have, want, slack), f"{name} {options} at {x},{y}: {have}, not {want}"
    ring, middle = shot.rgb(4 + 75 + 37, 200 + 19), shot.rgb(2 * 150 + 40, 200 + 30)
    assert ring[1] > ring[0] + 60 and middle[0] > 200 and middle[1] < 60, (ring, middle)
    assert close(shot.rgb(3 * 150 + 40, 230), shot.rgb(4 * 150 + 40, 230), 3), "two files of one picture"
    assert close(shot.rgb(2 * 150 + 20, 400), (255, 0, 255), 8) and close(shot.rgb(2 * 150 + 130, 400), (0, 0, 255), 4), "the baked one"
    for left, right in ((0, 600), (600, 1200)):  # Text of a WOFF2 font and of one made of pictures.
        lit = sum(shot.rgb(x, y)[0] > 200 for y in range(500, 690, 3) for x in range(left, right, 3))
        assert 900 < lit < 6000, (left, lit)
    if late:
        red, green, blue = shot.rgb(4 * 150 + 142, 358)  # Lit, unlike the others.
        assert red > 4 * green and blue > 4 * green, (red, green, blue)


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe, build_dir, config = [a for a in sys.argv[1:] if not a.startswith("--")]
    exe = Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-formats-") as t:
        d = Path(t)
        for name, code, build, modules in (("static", CODE, {}, ["textures"]), ("late", CODE + LOADED, {"formats": ["svg"]}, ["svg", "textures", "webp"])):
            project = d/name
            make(project, code, **build)
            results, shot = picture(exe, flags, project, d, name)
            values = results[1]["metrics"]
            assert values["sheet"] == values["stack"] == values["packed"] == 1 and abs(values["red"] - 250) < 14, values
            check(shot, name == "late")

            out = d/f"{name}-release"
            report = haniya(exe, "build", *flags, "--cache", d/"cache", "--out", out, "--map", d/f"{name}.map.json", project)
            assert report["released"]["decoders"] == modules and not report["released"]["notes"], report["released"]
            assert sorted(p.stem for p in (out/"formats").glob("*.txt")) == modules  # "textures" for ctx.readTexture of a compressed one.
            files = {p.name for p in (out/"Art").iterdir()} if (out/"Art").exists() else set()
            assert files == ({"late.webp"} if name == "late" else set()), files
            _, released = picture(exe, flags, out, d, f"{name}-released")
            assert (d/f"{name}.png").read_bytes() == (d/f"{name}-released.png").read_bytes(), "the release looks different"

            # One picture changes, and nothing else is converted again.
            shutil.copy2(FIXTURES/"ramps-bgr.dds", project/"Art/ramps-bc3.dds")
            again = haniya(exe, "build", *flags, "--cache", d/"cache", project)
            built = {n["id"] for n in again["nodes"] if n["state"] != "reused" and n["id"].startswith("import:")}
            assert built == ({"import:ramps6", "import:ramps7"} if name == "static" else set()), built  # The second project finds them in the cache.
            # A clean folder with the player and nothing of the engine's tools.
            run([sys.executable, ROOT/"Tools/PackV2.py", project, "--build-dir", build_dir, "--config", config, "--cache", d/"cache", "--out", d/f"{name}-pack", "--verify"])
            assert sorted(p.stem for p in (d/f"{name}-pack/formats").glob("*.txt")) == modules
            print(f"  {name}: the release looks alike, libraries {modules}")

        # Without its library, a game says which one it lacks and what to do.
        shutil.rmtree(d/"late-pack/formats")
        player = d/"late-pack"/("player.exe" if sys.platform == "win32" else "player")
        lost = subprocess.run([str(player), "--smoke", str(d/"late-pack/project.haniya")], capture_output=True, text=True, encoding="utf8", timeout=60)
        assert lost.returncode and "formats/webp." in lost.stdout + lost.stderr and "build.formats" in lost.stdout + lost.stderr, lost
    print("formats, compression and releases passed")


if __name__ == "__main__":
    main()
