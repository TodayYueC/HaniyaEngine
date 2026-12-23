"""M2-F: `haniya preview` builds TypeScript and shaders when they are saved, keeps the version that worked when they are
wrong and shows where, and starts a stopped game again after the next good change. It has its own camera."""
import json
from pathlib import Path
import queue
import re
import subprocess
import sys
import tempfile
import threading

from Pictures import Picture

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from V2Common import find_ts_tool

PROJECT = {"format": 2, "id": "99999999999999999999999999999999", "name": "Preview", "entry": "dist/main.js",
           "window": {"width": 1280, "height": 720}, "shadersDir": "Shaders"}

MAIN = """import { defineSystem, geometry, Transform, MeshInstance, Lens } from "@haniya/engine";
import { SPEED } from "./speed";
defineSystem({ name: "game.scene", writes: [Transform, MeshInstance, Lens], run(ctx) {
  if (ctx.tick !== 0n) return;
  const camera = ctx.spawn();
  ctx.setTransform(camera, { position: [0, 0, 10] });
  ctx.add(camera, Lens, { fovY: 0.8 });
  const wall = ctx.spawn();
  ctx.setTransform(wall, { position: [2, 0, 0] });
  ctx.add(wall, MeshInstance, { mesh: ctx.createMesh(geometry.box({ width: 4, height: 4, depth: 1 })),
    material: ctx.createMaterial({ shader: "paint", unlit: true }) });
} });
defineSystem({ name: "game.check", run(ctx) {
  if (SPEED > 100) throw new Error(`speed ${SPEED} at once`);
  ctx.debug.line([-3, -1, 0], [-1, -1, 0], { color: [1, 1, 0] });
} });
"""


def paint(color):
    return f"void surface(inout Surface s, SurfaceContext ctx) {{\n    s.emissive = {color};\n    s.albedo = float4(0, 0, 0, 1);\n}}\n"


class Preview:
    def __init__(self, exe, project, record, events, *args):
        self.process = subprocess.Popen([str(exe), "preview", "--hidden", "--record", str(record), "--events", str(events), *args, str(project)],
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf8")
        self.lines, self.errors, self.early = queue.Queue(), [], []
        threading.Thread(target=lambda: [self.lines.put(line) for line in self.process.stdout], daemon=True).start()
        threading.Thread(target=lambda: self.errors.extend(self.process.stderr), daemon=True).start()

    def next(self, event, **expected):
        """The next event, whatever the check of the types says meanwhile: that comes at its own time."""
        try:
            while (got := json.loads(self.lines.get(timeout=30))).get("event") == "checked" != event:
                self.early.append(got)
        except queue.Empty:
            raise AssertionError(f"no event, waiting for {event}: {''.join(self.errors)}")
        assert got.get("event") == event and all(got.get(k) == v for k, v in expected.items()), f"expected {event} {expected}, got {got}"
        return got, Picture(got["picture"])

    def checked(self):
        """The types of the scripts that run are right."""
        if self.early:
            return self.early.pop(0)
        return self.next("checked")[0]

    def __enter__(self):
        return self

    def __exit__(self, *failure):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()

    def finish(self):
        code = self.process.wait(timeout=60)
        rest = []
        while not self.lines.empty():
            rest.append(self.lines.get())
        assert code == 0, f"{rest}\n{''.join(self.errors)}"
        return json.loads("".join(rest))


def near(picture, x, y, color, tolerance=12):
    got = tuple(picture.rgb(x, y))
    return all(abs(a - b) <= tolerance for a, b in zip(got, color))


def lines_of_text(picture, x0, y0, x1, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if min(picture.rgb(x, y)) > 150)


def main():
    if not all(find_ts_tool(Path(__file__).resolve().parents[1], *tool, required=False) for tool in (("tsc", "HANIYA_TSC"), ("esbuild", "HANIYA_ESBUILD"))):
        print("SKIP: tsc and esbuild are not installed")
        return 77
    exe, extra = Path(sys.argv[1]).resolve(), sys.argv[2:]
    with tempfile.TemporaryDirectory(prefix="haniya-preview-test-") as folder:
        root = Path(folder)
        project = root / "game"
        (project / "src").mkdir(parents=True)
        (project / "Shaders").mkdir()
        (project / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        (project / "src/main.ts").write_text(MAIN, encoding="utf8")
        speed, shader = project / "src/speed.ts", project / "Shaders/paint.slang"
        speed.write_text("export const SPEED: number = 1;\n", encoding="utf8")
        shader.write_text(paint("float3(1, 0, 0)"), encoding="utf8")
        (project / "Shaders/paint.shader.json").write_text(json.dumps({"mode": "hooks", "hooks": ["surface"]}), encoding="utf8")
        red, green = (255, 0, 0), (0, 255, 0)

        with Preview(exe, project, root / "pictures", 15, *extra) as run:
            _, picture = run.next("started")
            assert near(picture, 800, 330, red), picture.rgb(800, 330)
            run.checked()
            assert any(near(picture, 480, y, (255, 255, 0), 60) for y in range(430, 460)), "the debug line is missing"

            shader.write_text(paint("float3(0, 1, 0)"), encoding="utf8")
            got, picture = run.next("reloaded", shaders=["paint.slang"])
            assert near(picture, 800, 330, green), picture.rgb(800, 330)
            shader_ms = got["ms"]

            # A mistake keeps the last version and says where it is, on the picture too.
            shader.write_text(paint("float3(0, 0, wrong)"), encoding="utf8")
            got, picture = run.next("error", source="Shaders/paint.slang")
            assert got["text"].startswith("Shaders/paint.slang:2:") and "wrong" in got["text"], got
            assert near(picture, 800, 330, green) and lines_of_text(picture, 0, 600, 640, 720) > 200, "the text over the picture is missing"
            shader.write_text(paint("float3(1, 0, 0)"), encoding="utf8")
            _, picture = run.next("reloaded")
            assert near(picture, 800, 330, red) and lines_of_text(picture, 0, 600, 640, 720) == 0, "the text stays"

            # What does not even parse is not run.
            speed.write_text("export const SPEED: = 1;\n", encoding="utf8")
            got, picture = run.next("error", source="scripts")
            assert "src/speed.ts:1:21" in got["text"], got
            assert near(picture, 800, 330, red)

            # The game goes on with new scripts at once; what their types say comes a moment later, over the picture too.
            speed.write_text("export const SPEED: number = 'fast';\n", encoding="utf8")
            run.next("reloaded", scripts=True)
            got, picture = run.next("error", source="types")
            assert got["text"].startswith("src/speed.ts:1:14: TS2322"), got
            assert near(picture, 800, 330, red) and lines_of_text(picture, 0, 600, 640, 720) > 200, "the text over the picture is missing"

            speed.write_text("export const SPEED: number = 2;\n", encoding="utf8")
            got, _ = run.next("reloaded", scripts=True)
            script_ms = got["ms"]
            types_ms = run.checked()["ms"]

            # An error while playing stops the game and names the TypeScript; a good change starts it again.
            speed.write_text("export const SPEED: number = 200;\n", encoding="utf8")
            run.next("reloaded", scripts=True)
            got, picture = run.next("error", source="game")
            assert "speed 200 at once" in got["text"] and re.search(r"src/main\.ts:14:\d+", got["text"]), got
            assert near(picture, 800, 330, red), "the last picture stays"
            run.checked()
            speed.write_text("export const SPEED: number = 3;\n", encoding="utf8")
            run.next("started")
            run.checked()
            assert run.finish()["result"]["events"] == 15 and not run.early

        # From its own camera, behind the wall; from its left side nothing of the wall is where it was.
        with Preview(exe, project, root / "away", 1, "--camera", "2,0,-20,3.14159265,0", *extra) as away:
            _, picture = away.next("started")
            assert near(picture, 640, 360, red) and not near(picture, 860, 360, red), "the camera is not where it was put"
            away.finish()

        # A project of scenes has no scripts to build, and follows a scene that another program saves.
        ids = {k: k * 32 for k in "1234"}
        place = lambda x: {"engine.Transform3D": {"version": 1, "data": {"translation": [x, 0, 0]}}}
        scene = lambda x: json.dumps({"version": 2, "sceneId": ids["1"], "revision": 0, "objects": [
            {"id": ids["2"], "name": "lamp", "parent": None, "components": {**place(x), "engine.Visual": {"version": 1, "data": {"asset": ids["3"]}}}},
            {"id": ids["4"], "name": "eye", "parent": None, "components": {"engine.Transform3D": {"version": 1, "data": {"translation": [0, 0, 5]}},
                                                                          "engine.Camera": {"version": 1, "data": {}}}}]})
        stage = root / "stage"
        (stage / "Scenes").mkdir(parents=True)
        (stage / "Models").mkdir()
        (stage / "Models/wall.obj").write_text("v -1 -1 0\nv 1 -1 0\nv 1 1 0\nv -1 1 0\nf 1 2 3 4\n", encoding="utf8")
        (stage / "Scenes/main.json").write_text(scene(-1.5), encoding="utf8")
        (stage / "project.haniya").write_text(json.dumps({"format": 2, "id": "9" * 32, "name": "Stage", "window": {"width": 1280, "height": 720},
            "scenes": [{"id": ids["1"], "path": "Scenes/main.json"}], "assets": [{"id": ids["3"], "path": "Models/wall.obj"}]}), encoding="utf8")
        with Preview(exe, stage, root / "stage-pictures", 3, *extra) as run:
            _, before = run.next("started")
            (stage / "Scenes/main.json").write_text(scene(1.5), encoding="utf8")
            _, after = run.next("reloaded", scene=True)
            left, right = [[max(picture.rgb(x, 360)) for x in (440, 840)] for picture in (before, after)]
            assert left[0] > left[1] + 40 and right[1] > right[0] + 40, f"the wall did not move: {left} {right}"
            (stage / "Scenes/main.json").write_text(scene(1.5).replace(ids["3"], "5" * 32), encoding="utf8")
            got, _ = run.next("error", source="scene")
            assert "lists no asset" in got["text"] and "Scenes/main.json" in got["text"], got
            run.finish()
    print(f"V2Preview: shader {shader_ms:.0f} ms, scripts {script_ms:.0f} ms, their types {types_ms:.0f} ms after the change was seen")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
