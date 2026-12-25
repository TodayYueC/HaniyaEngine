"""M4-C: the package animation-gltf: characters from three formats and from code that walk, feet on a slope, layers, reaching, a
ragdoll, going back to the bit, a release, and a walk through the stylized bay with shadows and picking."""
import json
import pathlib
import shutil
import sys
import tempfile

from Pictures import Picture
from V2Physics import LOOK, close, hold, steps, told, traces
from V2Scenes import edit, haniya, play

ROOT = pathlib.Path(__file__).resolve().parents[1]
MODELS = ROOT / "Tests/Fixtures/Formats/models"
EXAMPLES = ROOT / "Packages/animation-gltf/examples"


def use(project, *packages):
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["packages"] = manifest.get("packages", {}) | {f"@haniya/{p}": "^1.0" for p in packages}
    (project / "project.haniya").write_text(json.dumps(manifest, indent=2), encoding="utf8")


def make(exe, d, case, *packages, formats=("glb",), examples=()):
    project = d / case
    haniya(exe, "new", project, "--name", case)
    (project / "src/main.test.ts").unlink()
    shutil.copy(ROOT / f"Tests/Fixtures/Animation/{case}.ts", project / "src/main.ts")
    for name in examples:
        shutil.copy(EXAMPLES / f"{name}.ts", project / "src")
    (project / "assets").mkdir(exist_ok=True)
    for each in formats:
        shutil.copy(MODELS / f"walker.{each}", project / "assets")
    use(project, "animation-gltf", *packages)
    haniya(exe, "scripts", project)
    return project


def heroes(exe, flags, project, d, name="heroes"):
    results = play(exe, flags, project, d, [steps(51, render=True), {"op": "capture", "path": str(d / f"{name}1.png")}, steps(50, render=True), {"op": "capture", "path": str(d / f"{name}2.png")},
                                            steps(250, render=True), {"op": "package", "name": "@haniya/animation-gltf"}], viewport=LOOK)["results"]
    _, first, second, *_ = told(results)
    for now in (first, second):
        # The three files hold the same character: every joint is where it is in the others, and it goes 1.2 metres in a second.
        for other in ("fbx", "dae"):
            for joint in ("hips", "left", "right"):
                assert close(now["glb"][joint], now[other][joint], 1e-3), (now["tick"], other, joint, now["glb"][joint], now[other][joint])
        assert close([now["fbx"]["at"][2]], [now["glb"]["at"][2]], 1e-3) and abs(now["borrows"]["at"][0] - 2.6) < 0.05, now
        # A hand that waves is above the head while the feet go on walking; the other hand is not.
        assert now["glb"]["hand"][1] > 1.7 > now["fbx"]["hand"][1], now
        assert min(now["borrows"]["left"][1], now["borrows"]["right"][1]) > 0.03, "a foot of the robot is in the ground"
    assert close([second["glb"]["at"][2] - first["glb"]["at"][2]], [1.0], 0.03) and close([second["robot"]["at"][2] - first["robot"]["at"][2]], [50 / 60], 0.02), (first, second)
    # With legs of 0.63 metres instead of 0.88 the same walk is shorter.
    assert 0.5 < second["borrows"]["at"][2] / second["glb"]["at"][2] < 0.8, second
    assert first["marks"] == ["left", "right"] and [p["clip"] for p in first["glb"]["playing"]] == ["Walk", "Wave"], first
    final, mixed = told(results)[-2:]
    now, plain = mixed["glb"], mixed["fbx"]
    assert sorted((p["layer"], p["clip"], p["weight"]) for p in now["playing"]) == [(0, "Idle", 0.5), (0, "Walk", 0.5), (2, "Wave", 1)] and now["shapes"] == {"Blink": 1}, now
    # A cycle takes as long as the mean of both, 1.5 seconds instead of 1, and half of it stands: a third of the way.
    assert now["hand"][1] > plain["hand"][1] + 0.5 and 0.3 < (now["at"][2] - final["glb"]["at"][2]) / (plain["at"][2] - final["fbx"]["at"][2]) < 0.38, (final, mixed)
    assert final["ended"] == 1 and [p["clip"] for p in final["glb"]["playing"]] == ["Walk"], final
    entities = results[-1]["answer"]["entities"]
    assert results[-1]["answer"]["animated"] == 5 and all(sum(p["weight"] for p in e["playing"] if p["layer"] == 0) == 1 for e in entities), results[-1]
    # Characters and their shadows are where they were not before.
    assert not any(r.get("skipped") or r.get("fallbacks") for r in results), results
    a, b = Picture(d / f"{name}1.png"), Picture(d / f"{name}2.png")
    assert a.rows != b.rows
    return first, second


def ground(exe, flags, project, d):
    ask = lambda wait: [hold(), steps(wait, render=True), hold("T"), steps(render=True)]
    at = lambda n: {"op": "capture", "path": str(d / f"ground{n}.png")}
    results = play(exe, flags, project, d, [*ask(120), at(1), *ask(85), at(2), *ask(100), at(3), *ask(100), at(4)], viewport=LOOK)["results"]
    walks, stands, lies, up = told(results)
    assert not any(r.get("skipped") for r in results), results
    assert walks["state"]["name"] == "walk" and [p["clip"] for p in walks["playing"] if p["weight"] > 0] == ["Walk"], walks
    # On the slope both ankles are as high above the ground below them as in the model.
    assert stands["at"][1] > 0.02 and stands["grounded"] and stands["state"]["name"] == "stand", stands
    assert close([f[1] - b for f, b in zip(stands["feet"], stands["below"])], [0.09, 0.09], 0.02), stands
    assert close(walks["reach"], [2.45, 1.5, 0.35], 2e-3) and close(stands["reach"], [2.45, 1.5, 0.35], 2e-3), stands["reach"]
    assert all(0.2 < sum((a - b) ** 2 for a, b in zip(now["hand"], now["sword"])) ** 0.5 < 0.4 for now in (walks, stands, lies)), "the sword left the hand"
    assert lies["head"][1] < 0.9 and lies["hips"][1] < 0.7 and up["head"][1] > 1.4, (lies, up)

    # Walking, falling and getting up again: gone on from before, every bit is the same, here and in another run.
    ops = []
    for wait in (60, 100, 130):
        ops += [steps(wait), hold("C", "L"), steps(), hold("L"), steps(90), hold("V"), steps(), hold("L"), steps(91), hold()]
    seen = traces(play(exe, flags, project, d, ops)["results"])
    assert len(seen) == 9, len(seen)
    for i in range(0, 9, 3):
        first, second = seen[i] | seen[i + 1], seen[i + 2]
        wrong = [int(k) for k in second if second[k] != first.get(k)]
        assert len(second) == 91 and not wrong, f"goes on differently after going back, first at step {min(wrong)}"
    first = traces(play(exe, flags, project, d, [steps(100), hold("C", "L"), steps(), hold("L", "S"), steps(90)], data=str(d / "kept"))["results"])
    second = traces(play(exe, flags, project, d, [steps(30), hold("O"), steps(), hold(), steps(20, render=True), hold("L"), steps(50)], data=str(d / "kept"))["results"])
    first = first[0] | first[1]
    assert len(second[0]) == 50 and second[0] == {k: first.get(k) for k in second[0]}, "goes on differently in another run"


def taken(exe, flags, project, d):
    """A character of a scene becomes a file of its own, which plays the same clips."""
    file = project / "assets/taken.glb"
    edit(exe, project, {"op": "export", "object": "main", "member": "guard", "file": str(file)})
    start = project / "src/main.ts"
    own = start.read_text(encoding="utf8")
    start.write_text(own.replace('asset.model("assets/walker.glb")', 'asset.model("assets/taken.glb")'), encoding="utf8")
    ops = [steps(100, render=True), hold("T"), steps(render=True)]
    again = told(play(exe, flags, project, d, ops)["results"])[0]
    start.write_text(own, encoding="utf8")
    before = told(play(exe, flags, project, d, ops)["results"])[0]
    assert again["playing"] == before["playing"] and all(close(again[n], before[n], 1e-3) for n in ("hips", "head", "hand", "reach", "sword")), (again, before)


VILLAGERS = """
import { Lens, MeshInstance, Quat, Transform, Vec3, asset, defineAsset, defineSystem, type EntityId } from "@haniya/engine";
import { anim } from "@haniya/animation-gltf";
import { Orbit } from "./camera";
import { height } from "./terrain";

const models = [defineAsset("glb", () => asset.model("assets/walker.glb")), defineAsset("fbx", () => asset.model("assets/walker.fbx"))];
const all: EntityId[] = [], from: [number, number] = [-5.5, -39.5];
defineSystem({
  name: "villagers", reads: [MeshInstance, Orbit], writes: [Transform, Lens], phase: "PostGame", before: ["animation.update"],
  run(ctx) {
    if (ctx.tick === 5n) models.forEach((model, i) => {
      const x = from[0] + i * 0.9, z = from[1];
      const { root } = ctx.spawnModel(model, { position: [x, height(x, z), z], member: `villager${i}` });
      anim.add(ctx, root, model, { play: "Walk", motion: "Root" });
      all.push(root);
    });
    for (const e of all) {
      if (!anim.ready(e)) continue;
      const { move } = anim.motion(ctx, e), p = Vec3.add(ctx.get(e, Transform)!.position, move);
      ctx.set(e, Transform, { position: [p[0], height(p[0], p[2]), p[2]] });
      anim.feet(ctx, e, { feet: ["Foot.L", "Foot.R"], hips: "Hips", ground: ([x, , z]) => ({ point: [x, height(x, z), z], normal: Vec3.normalize([height(x - 0.1, z) - height(x + 0.1, z), 0.2, height(x, z - 0.1) - height(x, z + 0.1)]) }) });
      if (ctx.tick % 20n === 0n) console.log("told " + JSON.stringify({ e: all.indexOf(e), feet: ["Foot.L", "Foot.R"].map((n) => anim.joint(ctx, e, n).position).map((q) => [q[1] - height(q[0], q[2]), q[2]]) }));
    }
    ctx.query([Orbit], ({ count, entities }) => {
      if (!count) return;
      const eye: Vec3 = [from[0] - 0.6, height(...from) + 1.3, from[1] + 6];
      ctx.set(entities[0] as EntityId, Transform, { position: eye, rotation: Quat.look(Vec3.sub([from[0] + 0.4, height(...from) + 0.8, from[1] + 1.2], eye)) });
      ctx.set(entities[0] as EntityId, Lens, { fovY: 0.7 });
    });
  },
});
"""


def bay(exe, flags, d):
    """The same characters in a finished game with its own look: they walk up and down its hills, cast shadows and can be picked."""
    project = d / "bay"
    shutil.copytree(ROOT / "Samples/Games/StylizedBay", project, ignore=shutil.ignore_patterns("dist", ".haniya"))
    use(project, "animation-gltf")
    (project / "assets").mkdir(exist_ok=True)
    for each in ("glb", "fbx"):
        shutil.copy(MODELS / f"walker.{each}", project / "assets")
    start = project / "src/main.ts"
    start.write_text('import "./villagers";\n' + start.read_text(encoding="utf8"), encoding="utf8")
    (project / "src/villagers.ts").write_text(VILLAGERS, encoding="utf8")
    haniya(exe, "scripts", project)
    grid = [(x, y) for y in range(12, LOOK[1], 24) for x in range(12, LOOK[0], 24)]
    ask = [{"op": "query", "x": x, "y": y} for x, y in grid]
    results = play(exe, flags, project, d, [{"op": "settings", "settings": {"antialias": {}}}, steps(60, render=True), {"op": "capture", "path": str(d / "bay1.png")}, *ask,
                                            steps(20, render=True), {"op": "capture", "path": str(d / "bay2.png")}, *ask], viewport=LOOK)["results"]
    assert not any(r.get("skipped") or r.get("fallbacks") for r in results), [r for r in results if r["op"] == "capture"]
    names = [((r["hit"] or {}).get("origin") or {}).get("member", "") if r["hit"] else "" for r in results if r["op"] == "query"]
    before, after = names[:len(grid)], names[len(grid):]
    for who in ("villager0", "villager1"):
        a, b = ({at for at, n in zip(grid, seen) if n.startswith(who)} for seen in (before, after))
        assert len(a) > 5 and len(b) > 5 and a != b, (who, a, b)
    # On the hills one foot stands at every moment, with the ankle as high over the ground as in the model.
    for now in told(results)[1:]:
        assert 0.075 < min(height for height, _ in now["feet"]) < 0.12, now


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = pathlib.Path(next(a for a in sys.argv[1:] if not a.startswith("--"))).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-animation-") as folder:
        d = pathlib.Path(folder)
        project = make(exe, d, "heroes", formats=("glb", "fbx", "dae"))
        played = heroes(exe, flags, project, d)
        release = d / "Release"
        haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
        assert heroes(exe, flags, release, d, "release") == played, "the release plays differently"
        names = [p.name for p in release.rglob("*") if p.is_file()]
        assert any("animation_gltf" in n for n in names) and not any(n.endswith((".fbx", ".dae")) for n in names), names

        project = make(exe, d, "ground", "physics-jolt", examples=("states", "ragdoll"))
        ground(exe, flags, project, d)
        taken(exe, flags, project, d)
        bay(exe, flags, d)
    print("animation ok")


if __name__ == "__main__":
    main()
