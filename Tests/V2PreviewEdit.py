"""M3-L: people change the scene in the window of `haniya preview` with the mouse. The same request by command leaves the
same file, and neither a lost focus, undoing everything, another program's change nor closing the window loses work."""
import json
import math
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1]
WIDTH, HEIGHT, FOV, EYE = 1280, 720, 0.8, (0, 8, 24)
DOWN = 0.3  # The camera looks this far down.

MAIN = """import { defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, Lens, Light, MeshInstance, Transform } from "@haniya/engine";
const Spin = defineComponent("Spin", { speed: f32(1) });
const stone = defineMaterial("stone", { baseColor: [0.7, 0.7, 0.7, 1] });
defineMaterial("gold", { baseColor: [1, 0.7, 0.1, 1] });
const box = defineAsset("box", () => gen.box({ width: 2, height: 2, depth: 2 }));
export const town = defineScene("town", (scene) => {
  const row = scene.add("row", { position: [0, 1, 0] });
  for (let i = 0; i < 3; ++i) {
    const house = row.add(`house${i}`, { mesh: box, material: stone, position: [i * STEP - 6, 0, 0] });
    house.add("roof", { mesh: box, material: stone, position: [0, 1.4, 0], scale: [1.2, 0.4, 1.2], pickable: false });
  }
  const field = scene.add("field", { position: [0, 0.2, 12] });
  for (let i = 0; i < 10000; ++i) field.add("post", { mesh: box, material: stone, position: [(i % 100) * 0.3 - 15, 0, -40 - Math.floor(i / 100) * 0.4], scale: 0.1 });
});
defineSystem({ name: "start", run(ctx) {
  if (ctx.tick === 0n) {
    const eye = ctx.spawn({ member: ["eye"] });
    ctx.setTransform(eye, { position: [EYE], rotation: [Math.sin(-DOWN / 2), 0, 0, Math.cos(DOWN / 2)] });
    ctx.add(eye, Lens, { fovY: FOV });
    const sun = ctx.spawn({ member: ["sun"] });
    ctx.setTransform(sun, { rotation: [-0.5, 0, 0, 0.866] });
    ctx.add(sun, Light, { kind: "directional", intensity: 2 });
    const ball = ctx.spawn({ member: ["ball"] });
    ctx.setTransform(ball, { position: [0, 1, 8] });
    ctx.add(ball, MeshInstance, { mesh: ctx.mesh("box"), material: ctx.material("gold") });
  }
} });
"""


def script(step):
    return MAIN.replace("STEP", str(step)).replace("[EYE]", str(list(EYE))).replace("DOWN", str(DOWN)).replace("FOV", str(FOV))


def screen(x, y, z):
    """Where the camera of the game shows a point, in the window."""
    x, y, z = x - EYE[0], y - EYE[1], z - EYE[2]
    up = y * math.cos(DOWN) - z * math.sin(DOWN)
    depth = -(y * math.sin(DOWN) + z * math.cos(DOWN))
    half = depth * math.tan(FOV / 2)
    return [WIDTH / 2 * (1 + x / (half * WIDTH / HEIGHT)), HEIGHT / 2 * (1 - up / half)]


class Window:
    def __init__(self, exe, project, *args):
        self.process = subprocess.Popen([str(exe), "preview", "--hidden", "--control", *args, str(project)], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf8")
        self.lines, self.errors, self.edits, self.problems, self.seen = queue.Queue(), [], [], [], []
        threading.Thread(target=lambda: [self.lines.put(line) for line in self.process.stdout], daemon=True).start()
        threading.Thread(target=lambda: self.errors.extend(self.process.stderr), daemon=True).start()
        self.wait("started")

    def __enter__(self):
        return self

    def __exit__(self, *failure):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()

    def wait(self, event):
        while True:
            try:
                got = json.loads(self.lines.get(timeout=60))
            except queue.Empty:
                raise AssertionError(f"no {event}: {''.join(self.errors)}")
            self.seen.append(got["event"])
            if got["event"] == "edited":
                self.edits.append(got)
            if got["event"] == "error":
                self.problems.append(got["text"])
            if got["event"] == event:
                return got

    def ask(self, op, **fields):
        self.process.stdin.write(json.dumps({"op": op, **fields}) + "\n")
        self.process.stdin.flush()
        return self.wait("answer")

    def do(self, op, **fields):
        got = self.ask(op, **fields)
        assert "error" not in got, got
        return got["answer"]

    def input(self, *events):
        return self.do("input", events=list(events))

    def key(self, name, *held):
        return self.input(*({"keyDown": k} for k in (*held, name)), *({"keyUp": k} for k in (name, *held)))

    def click(self, at):
        return self.input({"move": at}, {"press": "left"}, {"release": "left"})

    def drag(self, a, b, let_go=True):
        steps = [{"move": [a[0] + (b[0] - a[0]) * i / 8, a[1] + (b[1] - a[1]) * i / 8]} for i in range(1, 9)]
        return self.input({"move": a}, {"press": "left"}, *steps, *([{"release": "left"}] if let_go else []))

    def values(self, member, thing="town"):
        for o in self.do("objects", object=thing)["objects"]:
            for m in o["members"]:
                if m["member"] == member:
                    return m
        return None

    def close(self):
        self.process.stdin.write('{"op": "close"}\n')
        self.process.stdin.flush()

    def end(self):
        rest = []
        code = self.process.wait(timeout=60)
        while not self.lines.empty():
            rest.append(self.lines.get())
        assert code == 0, f"{rest}\n{''.join(self.errors)}"
        text = "".join(rest)
        return json.loads(text[text.index('{"ok"'):])["result"]


def near(a, b, tolerance=0.05):
    return len(a) == len(b) and all(abs(x - y) <= tolerance for x, y in zip(a, b))


def files(project):
    return {p.relative_to(project).as_posix(): p.read_bytes() for p in sorted(project.rglob("*")) if p.is_file() and (p.suffix in (".json", ".glb") or p.name == "project.haniya")}


def make(folder, step=6):
    (folder / "dist").mkdir(parents=True)
    (folder / "dist/main.js").write_text(script(step), encoding="utf8")
    (folder / "project.haniya").write_text(json.dumps({"format": 2, "id": "7" * 32, "name": "Town", "entry": "dist/main.js",
                                                       "window": {"width": WIDTH, "height": HEIGHT}}), encoding="utf8")
    return folder


def edit(exe, project, request):
    run = subprocess.run([str(exe), "edit", str(project), "-"], input=json.dumps(request), capture_output=True, text=True, encoding="utf8")
    assert run.returncode == 0, run.stdout + run.stderr
    return json.loads(run.stdout)["result"]


def by_hand(exe, root, args):
    project, twin = make(root / "game"), make(root / "twin")
    house1, house2 = screen(0, 1, 1), screen(6, 1, 1)
    with Window(exe, project, *args) as w:
        assert w.key("F6")["editing"]
        # What the game makes while it runs is no part of the scene, and says so.
        assert w.click(screen(0, 1, 9))["selected"] is None and "while it runs" in w.problems[-1], w.problems
        # The first click takes the house, also through its roof that players cannot pick; the next one its part.
        roof = screen(6, 2.4, 1.2)
        assert w.click(roof)["selected"] == {"object": "town", "member": "row/house2"}
        assert w.click(roof)["selected"] == {"object": "town", "member": "row/house2/roof"}
        assert w.key("Escape")["selected"] is None
        # One gesture takes the house and drags it over the ground.
        w.drag(house2, screen(9, 1, 5))
        moved = w.values("row/house2")["translation"]
        assert near(moved, [9, 0, 4], 0.1) and moved[1] == 0, moved
        assert w.edits[-1]["request"]["values"] == {"translation": moved} and w.edits[-1]["unsaved"]
        # Along an axis, about one, and larger.
        at = w.click(house1)
        a, b = at["handles"]["center"], at["handles"]["x"]
        w.drag(b, [2 * b[0] - a[0], 2 * b[1] - a[1]])
        x, y, z = w.values("row/house1")["translation"]
        assert x > 1 and y == 0 and z == 0, (x, y, z)
        at = w.key("KeyR")
        a, b = at["handles"]["center"], at["handles"]["y"]
        w.drag(b, [b[0], 2 * b[1] - a[1]])
        scale = w.values("row/house1")["scale"]
        assert scale[0] == scale[2] == 1 and 1.7 < scale[1] < 2.3, scale
        at = w.key("KeyE")
        a = at["handles"]["center"]
        right, front = 0.7 * abs(at["handles"]["z"][0] - a[0]), 0.7 * (at["handles"]["x"][1] - a[1])
        from_, to = [a[0] + right, a[1] + front], [a[0] - right, a[1] + front]  # A quarter along the front of the level ring.
        w.drag(from_, to)
        turn = w.values("row/house1").get("rotation")
        assert turn and turn[0] == turn[2] == 0 and 0.5 < abs(turn[1]) < 0.85, turn
        w.key("KeyW")
        # A copy is an object of its own, selected at once; what is deleted is gone with its parts.
        copied = w.key("KeyD", "ControlLeft")["selected"]
        assert copied == {"object": "house1", "member": ""}, copied
        at = w.input()
        w.drag(at["handles"]["center"], [at["handles"]["center"][0], at["handles"]["center"][1] + 100])
        assert w.values("", "house1")["translation"][2] > 0.5
        w.click(screen(-6, 1, 1))
        assert w.key("Delete")["selected"] is None and w.values("row/house0") is None and w.values("row/house0/roof") is None
        # Only the one post that was taken moves among ten thousand.
        before = {m["member"]: m["translation"] for m in w.do("objects", object="town", member="field")["objects"][0]["members"]}
        w.do("set", object="town", member="field/post#5050", values={"translation": [1, 2, 3]})
        after = {m["member"]: m["translation"] for m in w.do("objects", object="town", member="field")["objects"][0]["members"]}
        assert len(after) == 10001 and [k for k in after if after[k] != before[k]] == ["field/post#5050"]
        assert w.input()["unsaved"] and not (project / "Scenes").exists()
        assert not w.key("KeyS", "ControlLeft")["unsaved"]
        requests = [e["request"] for e in w.edits if e["request"]["op"] not in ("save",)]
        requests.append({"op": "set", "object": "town", "member": "field/post#5050", "values": {"translation": [1, 2, 3]}})
        w.close()
        assert w.end()["unsaved"] is False
    # The same requests by command leave the same files.
    edit(exe, twin, requests)
    assert files(twin) == files(project), "a person and a command leave other files"
    # Opened again, and with other code, all of it is there; what nobody touched follows the code.
    (project / "dist/main.js").write_text(script(7), encoding="utf8")
    with Window(exe, project, *args) as w:
        assert w.values("row/house2")["translation"] == moved and w.values("row/house0") is None
        assert w.values("row/house1/roof")["translation"] == [0, 1.4, 0]
        # Undone to the start and saved, nothing is left of a new change.
        w.key("F6")
        w.drag(screen(9, 1, 5), screen(9, 1, 8))
        assert w.values("row/house2")["translation"] != moved
        w.key("KeyZ", "ControlLeft")
        w.key("KeyZ", "ControlLeft")
        assert "nothing to undo" in w.problems[-1] and w.values("row/house2")["translation"] == moved and not w.input()["unsaved"]
        w.close()
        w.end()
    return project, moved


def nothing_lost(exe, root, args, project, moved):
    scene = next((project / "Scenes").glob("*.json"))
    with Window(exe, project, *args) as w:
        w.key("F6")
        # The window loses the focus in the middle of a drag: what was dragged counts, and later moves do not.
        w.drag(screen(9, 1, 5), screen(9, 1, 8), let_go=False)
        assert w.input({"focus": False}, {"move": [5, 5]}, {"release": "left"}, {"focus": True})["unsaved"]
        kept = w.values("row/house2")["translation"]
        assert near(kept, [9, 0, 7], 0.1), kept
        # Escape puts it back.
        w.drag(screen(9, 1, 8), screen(0, 1, 8), let_go=False)
        w.key("Escape")
        assert w.values("row/house2")["translation"] == kept
        # Another program saves while a change here is not: both hold.
        edit(exe, project, {"op": "set", "object": "town", "member": "field/post", "values": {"translation": [0, 9, 0]}})
        w.wait("reloaded")
        assert w.input()["unsaved"] and w.values("row/house2")["translation"] == kept and w.values("field/post")["translation"] == [0, 9, 0]
        # A file that somebody breaks is said to be broken; nothing here is lost, and nothing is written over it.
        good = scene.read_bytes()
        scene.write_text("{", encoding="utf8")
        w.wait("error")
        assert w.input()["unsaved"] and w.values("row/house2")["translation"] == kept
        assert "error" in w.ask("save") and scene.read_text(encoding="utf8") == "{"
        scene.write_bytes(good)
        w.wait("reloaded")
        # A new start of the game keeps what is not saved, and so does the first try to close the window.
        w.seen.clear()
        w.key("F5")
        assert "started" in w.seen, w.seen
        assert w.values("row/house2")["translation"] == kept
        w.close()
        w.wait("error")
        assert "not saved" in w.problems[-1], w.problems
        assert not w.do("save") == {} and not w.input()["unsaved"]
        w.close()
        assert w.end()["unsaved"] is False
    with Window(exe, project, *args) as w:
        assert w.values("row/house2")["translation"] == kept and w.values("field/post")["translation"] == [0, 9, 0]
        w.do("set", object="town", member="row/house1", values={"visible": False})
        w.close()
        w.wait("error")
        w.close()
        assert w.end()["unsaved"] is True


def models(exe, root, args):
    """An imported model and its parts are handled as what code made; the release has the changes and no editor."""
    project = make(root / "models")
    (project / "Models").mkdir()
    edit(exe, project, {"op": "export", "object": "town", "member": "row", "file": str(project / "Models/row.glb")})
    edit(exe, project, [{"op": "delete", "object": "town"}, {"op": "add", "shows": "Models/row.glb", "name": "imported", "translation": [0, 1, 0]}])
    with Window(exe, project, *args) as w:
        w.key("F6")
        assert w.click(screen(0, 1, 1))["selected"] == {"object": "imported", "member": ""}
        part = w.click(screen(0, 1, 1))["selected"]
        while (deeper := w.click(screen(0, 1, 1))["selected"]) != part:
            part = deeper
        assert part["object"] == "imported" and part["member"].endswith("house1"), part
        w.drag(screen(-0.7, 1, 1), screen(2.3, 1, 6))  # Beside the handles, whose size on the house depends on the display.
        moved = w.values(part["member"], "imported")
        assert near(moved["translation"], [3, 0, 5], 0.1), (part, moved, w.values("", "imported"), w.problems)
        w.key("Escape")
        w.drag(screen(-6, 1, 1), screen(-6, 1, 3))
        moved = w.values("", "imported")
        assert near(moved["translation"], [0, 1, 2], 0.1), (moved, w.problems)
        w.key("KeyS", "ControlLeft")
        w.close()
        w.end()
    out = root / "release"
    run = subprocess.run([str(exe), "build", "--cache", str(root / "cache"), "--out", str(out), str(project)], capture_output=True, text=True, encoding="utf8")
    assert run.returncode == 0, run.stdout + run.stderr
    pictures = []
    for folder in (project, out):
        request = root / "request.json"
        picture = root / f"{folder.name}.png"
        request.write_text(json.dumps({"viewport": [WIDTH, HEIGHT], "ops": [{"op": "step", "count": 1}, {"op": "capture", "path": str(picture)}, *(
            {"op": "query", "x": int(p[0]), "y": int(p[1])} for p in (screen(3, 1, 8), screen(-6, 1, 3)))]}), encoding="utf8")
        got = subprocess.run([str(exe), "v2", str(folder), str(request)], capture_output=True, text=True, encoding="utf8")
        assert got.returncode == 0, got.stdout + got.stderr
        results = json.loads(got.stdout)["result"]["results"]
        assert [r["hit"]["origin"].get("member", "").rsplit("/")[-1] for r in results[2:]] == ["house1", "house0"], results[2:]
        pictures.append(picture.read_bytes())
    assert pictures[0] == pictures[1], "the release looks other than the project"


def flat(exe, root, args):
    """2D objects move by pixels and turn clockwise, as their file has it."""
    project = root / "flat"
    (project / "Scenes").mkdir(parents=True)
    shutil.copy2(ROOT / "Samples/Art/pip.png", project / "pip.png")
    ids = {k: k * 32 for k in "123"}
    (project / "Scenes/main.json").write_text(json.dumps({"version": 2, "sceneId": ids["1"], "revision": 0, "objects": [
        {"id": ids["2"], "name": "pip", "parent": None, "components": {"engine.Transform2D": {"version": 1, "data": {"translation": [400, 500], "scale": [4, 4]}},
                                                                       "engine.Visual": {"version": 1, "data": {"asset": ids["3"]}}}}]}), encoding="utf8")
    (project / "project.haniya").write_text(json.dumps({"format": 2, "id": "8" * 32, "name": "Flat", "window": {"width": WIDTH, "height": HEIGHT},
        "scenes": [{"id": ids["1"], "path": "Scenes/main.json"}], "assets": [{"id": ids["3"], "path": "pip.png"}]}), encoding="utf8")
    with Window(exe, project, *args) as w:
        w.key("F6")
        at = w.click([404, 496])
        assert at["selected"] == {"object": "pip", "member": ""} and near(at["handles"]["center"], [400, 500], 1), at
        w.drag([404, 496], [504, 446])
        value = lambda field: json.loads((project / "Scenes/main.json").read_text(encoding="utf8"))["objects"][0]["components"]["engine.Transform2D"]["data"][field]
        w.key("KeyS", "ControlLeft")
        assert near(value("translation"), [500, 450], 1), value("translation")
        at = w.key("KeyE")
        c, z = at["handles"]["center"], at["handles"]["z"]
        r = math.dist(c, z)
        w.drag([c[0] + r, c[1]], [c[0], c[1] + r])  # From the right to below: clockwise on the screen.
        w.key("KeyS", "ControlLeft")
        assert abs(value("rotation") - math.pi / 2) < 0.05, value("rotation")
        w.close()
        assert w.end()["unsaved"] is False


def main():
    exe, args = Path(sys.argv[1]).resolve(), sys.argv[2:]
    with tempfile.TemporaryDirectory(prefix="haniya-preview-edit-") as folder:
        root = Path(folder)
        project, moved = by_hand(exe, root, args)
        nothing_lost(exe, root, args, project, moved)
        models(exe, root, args)
        flat(exe, root, args)
    print("v2 preview editing ok")


if __name__ == "__main__":
    main()
