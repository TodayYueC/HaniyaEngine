"""M3-B: games before and after static content is taken out. Samples and projects made of scenes, of modules and of both give
the same pictures and picks on every GPU, play each other's recordings, lead back to their sources, and pack."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SIZE = [320, 180]
CALM = {"op": "settings", "settings": {"antialias": {}}}  # One frame is one picture, without a history.
MODULE = """import { defineAsset, defineSystem, gen, Canvas, Lens, Light, MeshInstance, Transform } from "@haniya/engine";
const secretWidth = 1.5;
defineAsset("tower", () => gen.paint(gen.combine(gen.box({ width: secretWidth, height: 2, depth: 1 }), gen.sphere({ radius: 0.9 })),
  gen.checker({ width: 32, height: 32, tile: 8 })));
const stone = defineAsset("stone", (g) => gen.box({ width: 1 }), { lifetime: "load" });
defineSystem({ name: "build", run(ctx) {
  if (ctx.tick !== 1n) return;
  ctx.spawnModel("tower", { position: [-1.5, 0, 0] });
  ctx.spawnModel(stone.key, { position: [1.5, 0, 0] });
} });
"""


def run(args, code=0):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf8", timeout=600)
    assert r.returncode == code, f"{args}: exit {r.returncode}\n{r.stdout[-3000:]}{r.stderr[-3000:]}"
    return r.stdout


def haniya(exe, *args):
    data = json.loads(run([exe, *args]))
    assert data.get("ok", True), data
    return data["result"] if "result" in data else data


def adapters(exe, flags, project, d):
    """Every GPU of this machine, by index."""
    names = []
    path = d/"none.json"
    path.write_text(json.dumps({"viewport": SIZE, "ops": []}), encoding="utf8")
    while True:
        r = subprocess.run([str(exe), "v2", *flags, "--gpu", str(len(names)), str(project), str(path)], capture_output=True, text=True, encoding="utf8", timeout=600)
        if r.returncode:
            assert names, r.stdout + r.stderr
            return names
        names.append(json.loads(r.stdout)["result"]["device"])


def play(exe, flags, gpu, project, d, ops):
    path = d/"request.json"
    path.write_text(json.dumps({"seed": 5, "viewport": SIZE, "ops": ops}), encoding="utf8")
    return haniya(exe, "v2", *flags, "--gpu", gpu, project, path)["results"]


def compare(exe, flags, gpus, project, release, trace, d, inputs):
    grid = [{"op": "query", "x": x, "y": y} for y in range(6, SIZE[1], 12) for x in range(6, SIZE[0], 12)]
    traced = {}
    picked = set()
    for gpu, name in enumerate(gpus):
        films = {}
        files = d/f"{project.name}-{gpu}"
        files.mkdir()
        for side, folder in (("project", project), ("release", release)):
            ops = [{"op": "describe"}, CALM, {"op": "recordStart"}, *inputs, {"op": "capture", "path": str(files/f"{side}.png")}, *grid,
                   {"op": "recordFinish", "path": str(files/f"{side}.replay")}, {"op": "replay", "path": str(files/"project.replay")}, {"op": "describe"}]
            films[side] = play(exe, flags, gpu, folder, d, ops)
        a, b = films["project"], films["release"]
        shot = 3 + len(inputs)
        assert a[shot]["colorHash"] == b[shot]["colorHash"], f"{name}: other pictures: {a[shot]} {b[shot]}"
        assert (files/"project.png").read_bytes() == (files/"release.png").read_bytes()
        for one, two in zip(a[shot + 1:shot + 1 + len(grid)], b[shot + 1:]):
            here, there = one["hit"], two["hit"]
            assert (here is None) == (there is None) and one["depth"] == two["depth"], (one, two)
            if not here:
                continue
            if here["origin"]:
                place = there["origin"].pop("location")
                if place not in traced and place.startswith("dist/"):
                    traced[place] = haniya(exe, "trace", trace, place)["source"]
                if not place and here["origin"]["location"]:  # An object of defineScene.
                    place = f"{here['origin']['object']}/{here['origin']['member']}"
                    if place not in traced:
                        traced[place] = haniya(exe, "trace", trace, place)["source"]
                assert traced.get(place, place) == here["origin"].pop("location"), (one, two)
            assert here == there, (one, two)
            picked.add(here["mesh"])
        for film in (a, b):
            assert film[-2]["matches"] and film[-2]["compared"] == film[-3]["ticks"], film[-2]
        static = [f[-1]["content"]["static"] for f in (a, b)]
        assert static[1] == {"generators": 0, "evaluated": 0} and static[0]["evaluated"] > 0 and b[-1]["content"]["packed"] > 0, [f[-1]["content"] for f in (a, b)]
        assert [f[-1]["content"][k]["generators"] for f in (a, b) for k in ("load", "dynamic")][:2] == [b[-1]["content"][k]["generators"] for k in ("load", "dynamic")]
    print(f"  {len(picked)} meshes picked, {len(traced)} places traced")
    return picked, traced


def release(exe, project, d, name):
    out, trace = d/f"{name}-release", d/f"{name}.map.json"
    report = haniya(exe, "build", "--cache", d/"cache", "--out", out, "--map", trace, project)
    assert report["ok"] and not report["released"]["notes"], report
    assert report["released"]["onLoad"]["generators"]["static"] == 0, report["released"]
    again = haniya(exe, "build", "--cache", d/"cache", "--out", out, "--map", trace, project)
    assert again["count"]["built"] == 0, [n for n in again["nodes"]]
    return out, trace


def scene_project(folder, module):
    ids = {k: k * 32 for k in "abcd123456"}
    path = f"Scenes/{ids['1']}.json"
    obj = lambda key, name, parts: {"id": ids[key], "name": name, "parent": None, "components": {t: {"version": 1, "data": v} for t, v in parts.items()}}
    at = lambda *p, **more: {"translation": list(p), **more}
    objects = [obj("2", "crate", {"engine.Transform3D": at(0, 0.8, 0), "engine.Visual": {"asset": ids["b"]}}),
               obj("3", "eye", {"engine.Transform3D": at(0, 1, 6), "engine.Camera": {"fov": 0.9}}),
               obj("4", "sun", {"engine.Transform3D": at(0, 4, 0, rotation=[-0.6, 0, 0, 0.8]), "engine.Light": {"intensity": 3}}),
               obj("5", "sign", {"engine.Transform3D": at(0, -1, 1), "engine.Visual": {"asset": ids["d"]}})]
    if module:
        objects.append(obj("6", "far tower", {"engine.Transform3D": at(3, 1, -2), "engine.Visual": {"asset": ids["c"]}}))
    assets = [{"id": ids["b"], "path": "Models/crate.glb"}, {"id": ids["d"], "path": "Art/pip.png"}, *([{"id": ids["c"], "content": "tower"}] if module else [])]
    manifest = {"format": 2, "id": ids["a"], "name": "Scene", "scenes": [{"id": ids["1"], "path": path}], "startScene": ids["1"], "assets": assets}
    if module:
        manifest["entry"] = "dist/main.js"
        (folder/"dist").mkdir(parents=True)
        (folder/"dist/main.js").write_text(MODULE, encoding="utf8")
    for source, target in ((ROOT/"Samples/Games/StylizedBay/Props/crate.glb", "Models/crate.glb"), (ROOT/"Samples/Art/pip.png", "Art/pip.png")):
        (folder/target).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, folder/target)
    (folder/"Scenes").mkdir()
    (folder/path).write_text(json.dumps({"version": 2, "sceneId": ids["1"], "revision": 0, "objects": objects}), encoding="utf8")
    (folder/"project.haniya").write_text(json.dumps(manifest), encoding="utf8")


def pack(exe, project, d, name):
    return haniya(exe, "pack", "--cache", d/"cache", "--out", d/f"{name}-pack", project)["released"]["package"]


def play_packed(exe, flags, project, d, info, software):
    """A game that a test played, in the program that players get; and what a player does, looked at with haniya. It is a whole game,
    unless the processor draws, which takes a quarter of a second for each of its 3207 pictures."""
    program = pathlib.Path(info["zip"]).with_suffix("")/info["program"]
    folder = d/"recordings"
    test = haniya(exe, "test", *flags, "--record", folder, project, "the menu stops time" if software else "a whole evening")["tests"][0]
    quiet = ["--hidden", "--ticks", "100000", "--data", d/"player"]
    said = json.loads(run([program, *quiet, "--gpu", "0", "--replay", test["replay"], "--times", d/"times.json"]).splitlines()[-1])["replay"]
    assert said["matches"] and not said["rebound"] and said["step"] == said["steps"] == test["steps"] and said["compared"] >= test["steps"] // 60 > 0, said
    assert len(json.loads((d/"times.json").read_text())["rows"]) == test["steps"]

    run([program, "--hidden", "--ticks", "90", "--data", d/"player", "--record", d/"player.replay"])
    request = d/"play.json"
    look = lambda *ops: json.dumps({"viewport": [320, 180], "play": str(d/"player.replay"), "ops": ops})
    request.write_text(look({"op": "step", "count": 40}, {"op": "capture", "path": str(d/"moment.png")}, {"op": "step", "count": 500}), encoding="utf8")
    results = haniya(exe, "v2", *flags, project, request)["results"]
    assert results[0]["tick"] == 40 and "replay" not in results[0] and results[2]["tick"] == 90 and results[2]["replay"]["matches"], results
    request.write_text(look({"op": "input", "keysDown": [7]}), encoding="utf8")
    assert "the recording" in run([exe, "v2", *flags, project, request], code=1)

    # A recording of another game does not fit: it goes on with the inputs, and the program says from where on it is another run.
    text = pathlib.Path(test["replay"]).read_text(encoding="utf8")
    first = next(line for line in text.splitlines() if line.startswith("digest 60 "))
    (d/"other.replay").write_text(text.replace(first, " ".join([*first.split()[:2], "0" * 16, first.split()[3]])), encoding="utf8", newline="\n")
    said = json.loads(run([program, *quiet, "--replay", d/"other.replay"], code=1).splitlines()[-1])["replay"]
    assert not said["matches"] and said["divergedAt"] == 60 and said["step"] == said["steps"] == test["steps"], said
    request.write_text(json.dumps({"viewport": [320, 180], "play": str(d/"other.replay"), "ops": [{"op": "step", "count": 50}, {"op": "step", "count": 50}]}), encoding="utf8")
    results = haniya(exe, "v2", *flags, project, request)["results"]
    assert results[1]["tick"] == 100 and results[1]["replay"]["divergedAt"] == 60, results


def freedom(exe, project, built=True):
    """A map that scripts change in every way after the build has made it, or the same map made and changed while the game runs."""
    shutil.copytree(ROOT/"Tests/Freedom", project, ignore=shutil.ignore_patterns("dist", ".haniya"))
    (project/"Models").mkdir()
    shutil.copy2(ROOT/"Samples/Games/StylizedBay/Props/crate.glb", project/"Models/crate.glb")
    data = (project/"Models/crate.glb").read_bytes()  # The same as two files.
    length = int.from_bytes(data[12:16], "little")
    model = json.loads(data[20:20 + length])
    model["buffers"][0]["uri"] = "box.bin"
    (project/"Models/box.gltf").write_text(json.dumps(model), encoding="utf8")
    (project/"Models/box.bin").write_bytes(data[28 + length:28 + length + model["buffers"][0]["byteLength"]])
    if not built:
        variant = project/"src/variant.ts"
        variant.write_text(variant.read_text(encoding="utf8").replace("BUILT = true", "BUILT = false"), encoding="utf8")
    haniya(exe, "scripts", project)


def told(exe, flags, project, d):
    """Who changes the code of something that was moved by hand hears why nothing moves, in the answer of the same run."""
    haniya(exe, "edit", project, json.dumps({"op": "set", "object": "yard", "member": "crate", "values": {"translation": [1, 0, 3]}}))
    code = project/"src/yard.ts"
    code.write_text(code.read_text(encoding="utf8").replace("asset: crate, position: [0, 0, 2.6]", "asset: crate, position: [0.5, 0, 2.6]"), encoding="utf8")
    request = d/"told.json"
    request.write_text(json.dumps({"viewport": [320, 180], "ops": [{"op": "step"}]}), encoding="utf8")
    warnings = haniya(exe, "v2", *flags, project, request)["warnings"]
    assert len(warnings) == 1 and "yard/crate: its translation was changed by hand and by its generator" in warnings[0], warnings
    assert "is used: [1, 0, 3], not [0.5, 0, 2.6] as in src/" in warnings[0], warnings


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe, extension, *only = [a for a in sys.argv[1:] if not a.startswith("--")]
    exe = pathlib.Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-release-") as folder:
        d = pathlib.Path(folder)
        gpus = None
        step = lambda n: {"op": "step", "count": n}
        for name in only or ("scene", "both", "Freedom", "Starter", "StylizedBay"):
            project = d/name
            if name in ("scene", "both"):
                project.mkdir()
                scene_project(project, name == "both")
                inputs = [step(3)]
            elif name == "Freedom":
                freedom(exe, project)
                inputs = [step(60)]
            else:
                shutil.copytree(ROOT/"Samples/Games"/name, project, ignore=shutil.ignore_patterns("node_modules"))
                inputs = [step(60)]
            if name == "Starter":
                shutil.copy2(extension, project/"Extensions")
                inputs = [step(2), {"op": "input", "keysDown": [44]}, step(1), {"op": "input", "keysDown": [7]}, step(20)]
            gpus = gpus or adapters(exe, flags, project, d)
            print(name, "on", ", ".join(gpus))
            out, trace = release(exe, project, d, name)
            picked, traced = compare(exe, flags, gpus, project, out, trace, d, inputs)
            text = b"".join(p.read_bytes() for p in out.rglob("*") if p.is_file())
            if name in ("scene", "both"):
                assert b"secretWidth" not in text and b"gen.paint" not in text and not (out/"Models").exists() and not (out/"Art").exists()
                hit = play(exe, flags, 0, out, d, [step(3), {"op": "query", "mesh": next(m for m in picked if "crate" in m)}])[1]["hit"]
                about = haniya(exe, "trace", trace, f"{hit['origin']['object']}/{hit['origin']['member']}")
                assert about["name"] == "crate" and about["asset"] == "file:Models/crate.glb" and about["memberRef"][1:] == hit["origin"]["member"].split("/"), (hit, about)
                info = pack(exe, project, d, name)
                assert info["start"]["firstPictureMs"] > 0 and zipfile.ZipFile(info["zip"]).testzip() is None, info
            if name == "both":
                assert "tower" in " ".join(picked) and "stone" in picked, picked
                assert traced, "nothing that the module placed was picked"
                about = haniya(exe, "trace", trace, "tower")
                assert about["source"].startswith("dist/main.js:3:") and about["memberRef"] == ["tower"], about
            if name == "Freedom":
                freedom(exe, d/"live", False)
                shots = [d/"built.png", d/"live.png"]
                for folder, shot in zip((out, d/"live"), shots):
                    play(exe, flags, 0, folder, d, [CALM, step(60), {"op": "capture", "path": str(shot)}])
                assert shots[0].read_bytes() == shots[1].read_bytes(), "the map that the build made ends up different"
                told(exe, flags, project, d)
            if name == "StylizedBay":
                assert not any((out/"Props").glob("*")) if (out/"Props").exists() else True
                bay = (out/"dist/buildings.js").read_text("utf8")
                assert "gen." not in bay and "geometry" not in bay, bay
                assert not (out/"Shaders").exists() and b"_haniya" not in (out/"built/shaders.bin").read_bytes()
                play_packed(exe, flags, project, d, pack(exe, project, d, name), "llvmpipe" in gpus[0])
    print("V2Release: all passed")


if __name__ == "__main__":
    main()
