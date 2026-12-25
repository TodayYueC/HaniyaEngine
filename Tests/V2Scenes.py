"""M4-J: scenes made by command, shown by each other, opened and closed by the game, followed by the preview, and packed."""
import json
import os
import pathlib
import subprocess
import sys
import tempfile

from V2Preview import Preview

SIZE = [320, 180]
MODULE = """import { type OpenScene, Transform, defineAsset, defineComponent, defineScene, defineSystem, f32, gen } from "@haniya/engine";

defineAsset("post", () => gen.box({ width: 0.2, height: 2, depth: 0.2 }));
defineAsset("bulb", () => gen.sphere({ radius: 0.3 }), { onDemand: true });
defineAsset("floor", () => gen.box({ width: 12, height: 0.2, depth: 12 }));
const Swings = defineComponent("Swings", { by: f32(1) });

// Only the vault has this, and it is big.
const paint = gen.checker({ width: 2048, height: 2048, tile: 256 });
const vault = defineScene("vault", (s) => {
  s.add("block", { mesh: gen.box({ width: 3, height: 3, depth: 3 }), material: { baseTexture: paint }, position: [0, 0, 0] }).with(Swings, { by: 2 });
  s.add("lamp", { model: "lantern", position: [3, 0, 0] });
  s.add("eye", { lens: {}, position: [0, 1, 10] });
}, { onDemand: true });

let going: OpenScene | undefined;
defineSystem({
  name: "game", reads: [Swings], writes: [Transform],
  run(ctx) {
    if (ctx.input.keyPressed("Digit1")) going = ctx.scenes.open("town", { replace: "all" });
    if (ctx.input.keyPressed("Digit2")) going = ctx.scenes.open("cave", { replace: "all" });
    if (ctx.input.keyPressed("Digit3")) going = ctx.scenes.open(vault, { replace: "all" });
    if (ctx.input.keyPressed("Digit4")) ctx.scenes.open("lantern", { position: [0, 0, 4], scale: 2 });
    if (going && going.state !== "loading") {
      console.log(`${going.name} ${going.state}; ${ctx.scenes.all.map((s) => s.name).join()}`);
      going = undefined;
    }
    ctx.query([Swings, Transform], (q) => {
      for (let i = 0; i < q.count; ++i) q.Transform.position[i * 3 + 1] = Math.sin(Number(ctx.tick) / 30) * q.Swings.by[i];
    });
  },
});
"""


def why(output):
    """What failed in a long report, or its end."""
    try:
        answer = json.loads(output)
        result = answer.get("result", {})
        return json.dumps([answer.get("error") or result.get("error"), *(n for n in result.get("nodes", []) if n.get("state") not in ("built", "reused"))], ensure_ascii=False)[:4000]
    except (json.JSONDecodeError, AttributeError):
        return output[-3000:]


def haniya(exe, *args, code=0):
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=600)
    assert r.returncode == code, f"{args}: exit {r.returncode}\n{why(r.stdout)}{r.stderr[-3000:]}"
    data = json.loads(r.stdout)
    return data.get("result", data)


def edit(exe, project, *requests, scene=None):
    return haniya(exe, "edit", *(["--scene", scene] if scene else []), project, json.dumps(list(requests)))["results"]


def play(exe, flags, project, d, ops, **more):
    path = d / "request.json"
    path.write_text(json.dumps({"viewport": SIZE, "ops": ops, **more}), encoding="utf8")
    return haniya(exe, "v2", *flags, project, path)


def go(key, steps=1):
    """Presses a key, and waits until what it asked for is there: loading goes on beside the steps."""
    return [{"op": "input", "keysDown": [f"Digit{key}"]}, {"op": "step"}, {"op": "input", "keysDown": []}, {"op": "step", "count": steps, "render": True}]


def make(exe, project):
    haniya(exe, "new", project, "--name", "Worlds")
    (project / "src/main.ts").write_text(MODULE, encoding="utf8")
    (project / "src/main.test.ts").unlink()
    # The start scene comes with the first change; everything else is made beside it.
    camera = lambda *at: {"op": "add", "name": "eye", "translation": list(at), "components": {"engine.Camera": {}}}
    sun = {"op": "add", "name": "sun", "rotation": [-0.5, 0, 0, 0.866], "components": {"engine.Light": {"intensity": 2}}}
    edit(exe, project, {"op": "addScene", "name": "lantern"}, {"op": "addScene", "name": "cave"}, {"op": "addScene", "name": "town"})
    listed = edit(exe, project, {"op": "scenes"})[0]["scenes"]
    assert [s["name"] for s in listed if s["name"] in ("lantern", "cave", "town")] == ["lantern", "cave", "town"], listed
    edit(exe, project, {"op": "add", "shows": "post", "name": "post"}, {"op": "add", "shows": "bulb", "name": "bulb", "parent": "post", "translation": [0, 1.2, 0]}, scene="lantern")
    edit(exe, project, {"op": "add", "shows": "floor", "name": "floor", "translation": [0, -1, 0]}, {"op": "add", "shows": "lantern", "name": "left", "translation": [-2, 0, 0]},
         {"op": "add", "shows": "lantern", "name": "right", "translation": [2, 0, 0]}, {"op": "set", "object": "right", "member": "post/bulb", "values": {"translation": [0, 2, 0]}},
         camera(0, 1, 10), sun, scene="town")
    edit(exe, project, {"op": "add", "shows": "town", "name": "town", "translation": [0, -2, -10]}, {"op": "add", "shows": "lantern", "name": "near", "translation": [0, 0, 2]}, camera(0, 1, 8), scene="cave")
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["startScene"] = next(s["id"] for s in manifest["scenes"] if s["path"] == "Scenes/town.json")
    (project / "project.haniya").write_text(json.dumps(manifest, indent=2), encoding="utf8")


def tour(exe, flags, project, d, name):
    """Through all scenes, with a picture of each."""
    shot = lambda n: {"op": "capture", "path": str(d / f"{name}-{n}.png")}
    results = play(exe, flags, project, d, [{"op": "step", "count": 3}, shot("town"), *go(2, 60), shot("cave"), *go(3, 60), shot("vault"), *go(1, 60), shot("again"), *go(4, 60), shot("over"),
                                            {"op": "describe"}])
    results = results["results"]
    said = [r["log"] for r in results if r.get("log")]
    assert said == ["cave open; cave", "vault open; vault", "town open; town"], said
    assert [s["name"] for s in results[-1]["scenes"]["open"]] == ["town", "lantern"], results[-1]["scenes"]
    pictures = {n: (d / f"{name}-{n}.png").read_bytes() for n in ("town", "cave", "vault", "again", "over")}
    assert len({pictures[n] for n in ("town", "cave", "vault", "over")}) == 4, "scenes look the same"
    return pictures, results[-1]


def memory(exe, flags, project, d):
    """Going around again and again ends where it began, in memory and on the GPU."""
    # glibc keeps memory apart for each thread, and it takes many rounds until every thread has loaded the largest scene once.
    os.environ["MALLOC_ARENA_MAX"] = "1"
    around = [*go(2, 40), *go(3, 40), *go(1, 40)]
    results = play(exe, flags, project, d, [{"op": "step", "count": 3}, *(around + [{"op": "memory"}]) * 20])["results"]
    rounds = [r for r in results if "processBytes" in r]
    first, last = rounds[9], rounds[-1]  # A software driver takes several rounds to have what it keeps.
    print("  GPU MiB per round:", [round(r["gpuBytes"] / 2**20, 2) for r in rounds])
    print("  process MiB per round:", [round(r["processBytes"] / 2**20) for r in rounds])
    assert last["gpuBytes"] <= first["gpuBytes"] and last["resources"] == first["resources"], (first, last)
    assert last["processBytes"] < first["processBytes"] + 8 * 2**20 and last["scriptBytes"] < first["scriptBytes"] + 2**20, (first, last)


def preview(exe, flags, project, d):
    """A window on the town: what is saved of the lantern shows at once, on every lantern but where it was changed by hand."""
    with Preview(exe, project, d / "preview", 9, "--size", "320x180", *flags) as shown:
        def next(event):
            while (got := json.loads(shown.lines.get(timeout=30))).get("event") != event:
                assert got["event"] in ("checked", "warning"), f"waiting for {event}: {got}"
            return got
        assert "right/post/bulb: its translation was changed by hand" in next("warning")["text"]
        next("started")
        file = project / "Scenes/lantern.json"
        file.write_text(file.read_text(encoding="utf8").replace("0.8", "0.4"), encoding="utf8")
        assert next("reloaded").get("scene")
        file.write_text("{", encoding="utf8")
        assert "Scenes/lantern.json" in next("error")["text"]


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = pathlib.Path(next(a for a in sys.argv[1:] if not a.startswith("--"))).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-scenes-") as folder:
        d = pathlib.Path(folder)
        project = d / "Worlds"
        make(exe, project)
        before, _ = tour(exe, flags, project, d, "project")
        assert before["again"] == before["town"], "the town looks different the second time"

        # The lantern is lower now everywhere, but the one that somebody raised stays.
        edit(exe, project, {"op": "set", "object": "bulb", "values": {"translation": [0, 0.8, 0]}}, scene="lantern")
        members = {m["member"]: m["translation"] for o in edit(exe, project, {"op": "objects"})[0]["objects"] for m in o["members"] if m["member"].endswith("bulb")}
        assert sorted(members.values()) == [[0, 0.8, 0]] and len(members) == 1 or [0, 2, 0] in members.values(), members
        by = {o["object"]: {m["member"]: m["translation"] for m in o["members"]} for o in edit(exe, project, {"op": "objects"})[0]["objects"]}
        assert by["left"]["post/bulb"] == [0, 0.8, 0] and by["right"]["post/bulb"] == [0, 2, 0], by
        after, _ = tour(exe, flags, project, d, "changed")
        assert after["town"] != before["town"] and after["cave"] != before["cave"], "nothing changed"

        other = haniya(exe, "v2", *flags, project, write(d / "cave.json", {"scene": "cave", "viewport": SIZE, "ops": [{"op": "step"}, {"op": "describe"}]}))["results"]
        assert [s["name"] for s in other[-1]["scenes"]["open"]] == ["cave"], other[-1]["scenes"]
        wrong = subprocess.run([str(exe), "edit", "--scene", "moon", str(project), '{"op": "list"}'], capture_output=True, text=True, encoding="utf8")
        assert wrong.returncode and "there is no scene file with this name; the project has" in wrong.stdout + wrong.stderr, wrong

        release = d / "Release"
        report = haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
        assert set(report["released"]["scenes"]) >= {"town", "cave", "lantern"}, report["released"]
        assert not (release / "Scenes").exists() and not (release / "src").exists()
        packed, last = tour(exe, flags, release, d, "release")
        assert packed == after, [n for n in packed if packed[n] != after[n]]
        assert last["content"]["static"] == {"generators": 0, "evaluated": 0}, last["content"]
        for each in (project, release):
            memory(exe, flags, each, d)

        # A scene that nobody opens at first is examined all the same.
        cave = project / "Scenes/cave.json"
        text = cave.read_text(encoding="utf8")
        scene = json.loads(text)
        next(o for o in scene["objects"] if o["name"] == "near")["components"]["engine.Visual"]["data"]["asset"] = "9" * 32
        cave.write_text(json.dumps(scene), encoding="utf8")
        failed = subprocess.run([str(exe), "build", "--cache", str(d / "cache"), "--out", str(release), str(project)], capture_output=True, text=True, encoding="utf8")
        assert failed.returncode and "Scenes/cave.json" in failed.stdout + failed.stderr, failed.stdout + failed.stderr
        assert tour(exe, flags, release, d, "kept")[0] == packed, "a failed build changed the release"
        cave.write_text(text, encoding="utf8")

        preview(exe, flags, project, d)
    print("scenes ok")


def write(path, value):
    path.write_text(json.dumps(value), encoding="utf8")
    return path


if __name__ == "__main__":
    main()
