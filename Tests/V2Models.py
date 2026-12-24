"""M3-G: models of FBX and COLLADA through the real renderer. The same scene from the same program looks the same as FBX
and as GLB; one changed picture imports only its model again; releases hold the converted models and nothing that reads them."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from Pictures import Picture, close
from V2Formats import FIXTURES, ROOT, haniya, picture, run

MODELS = FIXTURES/"models"
CODE = """
import { asset, defineAsset, defineSystem, Light, Lens } from "@haniya/engine";
const crate = asset.model("Art/FILE", { key: "crate" });
const box = asset.model("Art/max_pbr_metal_rough_material_7700_ascii.fbx", { key: "box", origin: "center", scale: 6, compress: "auto" });
const cube = asset.model("Art/cube_with_2UVs.DAE", { key: "cube", origin: "center", scale: 3 });
defineSystem({ name: "a.main", run(ctx) {
  if (ctx.tick !== 0n) return;
  const cam = ctx.spawn(); ctx.setTransform(cam, { position: [0, 0, 20] }); ctx.add(cam, Lens, { orthographic: true, height: 8 });
  const sun = ctx.spawn(); ctx.setTransform(sun, { rotation: [-0.6, 0, 0, 0.8] }); ctx.add(sun, Light, { intensity: 2 });
  ctx.setAtmosphere({ fog: { enabled: false }, bloom: { enabled: false }, toneMap: "none" });
  ctx.spawnModel(crate, { position: [-5, -4, 0] }); ctx.spawnModel(box, { position: [1.5, 0, 0] }); ctx.spawnModel(cube, { position: [4.5, 0, 0] });
} });
"""


# Reads a compressed model while the game loads.
LATE = """
const late = defineAsset("late", () => asset.model("Art/blender-draco.glb"), { lifetime: "load" });
defineSystem({ name: "a.late", run(ctx) { if (ctx.tick === 0n) ctx.spawnModel(late, { position: [-5, -4, 0] }); } });
"""


def make(folder, file):
    (folder/"dist").mkdir(parents=True)
    shutil.copytree(MODELS, folder/"Art")
    (folder/"dist/main.js").write_text(CODE.replace("FILE", file), encoding="utf8")
    (folder/"project.haniya").write_text(json.dumps({"format": 2, "id": "8" * 32, "name": "Models", "entry": "dist/main.js"}), encoding="utf8")


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe, build_dir, config = [a for a in sys.argv[1:] if not a.startswith("--")]
    exe = Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-models-") as t:
        d = Path(t)
        shots = {}
        for file in ("blender.fbx", "blender.glb"):
            make(d/file, file)
            _, shots[file] = picture(exe, flags, d/file, d, file)
        a, b = shots["blender.fbx"], shots["blender.glb"]
        far = [(x, y) for y in range(0, a.height, 5) for x in range(0, a.width, 5) if not close(a.rgb(x, y), b.rgb(x, y), 6)]
        assert len(far) < 20, f"FBX and GLB of one scene differ at {len(far)} places such as {far[:5]}"
        back = a.rgb(5, 5)
        for what, x, y in (("crate", 150, 500), ("its child", 150, 300), ("box", 750, 400), ("cube", 1050, 400)):
            assert not close(a.rgb(x, y), back, 12), f"no {what} at {x},{y}: {a.rgb(x, y)}"

        project, out = d/"blender.fbx", d/"release"
        report = haniya(exe, "build", *flags, "--cache", d/"cache", "--out", out, "--map", d/"map.json", project)
        assert report["released"]["decoders"] == [] and not (out/"Art").exists() and not (out/"formats").exists(), report["released"]
        picture(exe, flags, out, d, "released")
        assert (d/"blender.fbx.png").read_bytes() == (d/"released.png").read_bytes(), "the release looks different"
        shutil.copy2(MODELS/"textures/checkerboard_ambient.png", project/"Art/textures/checkerboard_diffuse.png")
        again = haniya(exe, "build", *flags, "--cache", d/"cache", project)
        assert {n["id"] for n in again["nodes"] if n["state"] != "reused" and n["id"].startswith("import:")} == {"import:box"}, again["nodes"]
        run([sys.executable, ROOT/"Tools/PackV2.py", project, "--build-dir", build_dir, "--config", config, "--cache", d/"cache", "--out", d/"pack", "--verify"])

        # The same picture with the first model read by the running game, which needs the library for it.
        late = d/"late"
        make(late, "blender.fbx")
        code = late/"dist/main.js"
        code.write_text(code.read_text(encoding="utf8").replace("ctx.spawnModel(crate, { position: [-5, -4, 0] }); ", "") + LATE, encoding="utf8")
        report = haniya(exe, "build", *flags, "--cache", d/"cache", "--out", d/"late-release", "--map", d/"late.json", late)
        assert report["released"]["decoders"] == ["draco"], report["released"]
        _, shot = picture(exe, flags, d/"late-release", d, "late-released")
        assert all(close(shot.rgb(x, y), a.rgb(x, y), 6) for y in range(203, a.height, 40) for x in range(3, a.width, 40)), "the model of Draco looks different"

        (project/"Art/textures/checkerboard_diffuse.png").unlink()
        lost = subprocess.run([str(exe), "build", *flags, "--cache", str(d/"cache"), str(project)], capture_output=True, text=True, encoding="utf8", timeout=300)
        assert lost.returncode and "checkerboard_diffuse.png" in lost.stdout and 'missing: \\"skip\\"' in lost.stdout, lost
    print("models of FBX and COLLADA passed")


if __name__ == "__main__":
    main()
